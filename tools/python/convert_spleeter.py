#!/usr/bin/env python3
"""Converts Deezer's Spleeter 5-stem model (MIT, https://github.com/deezer/spleeter, release v1.4.0,
5stems.tar.gz) into one ONNX file for HumScribe's layer separation.

    python convert_spleeter.py <extracted 5stems dir> <output.onnx>

Needs tensorflow-cpu (only to read the checkpoint and run the original graph for comparison), torch,
onnx and onnxruntime. Not used at build time; the resulting model is fetched or installed separately.

The network is rebuilt in PyTorch (5 U-Nets, ELU activations, softmax across instruments, as in
spleeter/model/functions/unet.py:softmax_unet) and checked against the original TensorFlow graph on
the same spectrogram. The exported graph also applies Spleeter's ratio masks (separation exponent 2,
spleeter/model/__init__.py:_build_masks), so it maps

    x: float32 [2 channels, S segments, 512 frames, 1024 bins]   magnitude spectrogram of the mix
 -> masks: float32 [5 stems, 2, S, 512, 1024]                     in 0..1, summing to ~1 over stems

Stems: vocals, piano, drums, bass, other. STFT (4096 / hop 1024, periodic Hann, 4096 zeros prepended),
the zero mask above bin 1024 and the inverse STFT are done in C++ (core/src/ai/Separation.cpp).
Weights are stored as float16 with a Cast to float32 (half the file size, float32 inference).
"""
import pathlib
import sys

import numpy as np
import tensorflow as tf
import torch

INSTRUMENTS = ["vocals", "piano", "drums", "bass", "other"]
EPS = 1e-10


class UNet(torch.nn.Module):
    """One Spleeter U-Net (5x5 stride-2 convs 16..512, 'same' padding, logit output)."""

    def __init__(self):
        super().__init__()
        enc = [2, 16, 32, 64, 128, 256, 512]
        self.convs = torch.nn.ModuleList([torch.nn.Conv2d(enc[i], enc[i + 1], 5, stride=2) for i in range(6)])
        self.enc_bn = torch.nn.ModuleList([torch.nn.BatchNorm2d(enc[i + 1], eps=1e-3) for i in range(5)])
        dec_in = [512, 512, 256, 128, 64, 32]
        dec_out = [256, 128, 64, 32, 16, 1]
        self.ups = torch.nn.ModuleList([torch.nn.ConvTranspose2d(dec_in[i], dec_out[i], 5, stride=2) for i in range(6)])
        self.dec_bn = torch.nn.ModuleList([torch.nn.BatchNorm2d(dec_out[i], eps=1e-3) for i in range(6)])
        self.last = torch.nn.Conv2d(1, 2, 4, dilation=2, padding=3)

    def forward(self, x):  # x: (N, 2, 512, 1024)
        skips = []
        h = x
        for i in range(6):
            h = self.convs[i](torch.nn.functional.pad(h, (1, 2, 1, 2)))   # TF 'same' for k5 s2, even size
            skips.append(h)
            if i < 5:
                h = torch.nn.functional.elu(self.enc_bn[i](h))
        h = skips[5]                                                     # conv6 feeds the decoder directly
        for i in range(6):
            h = self.ups[i](h)[:, :, 1:-2, 1:-2]                          # TF 'same' transpose conv
            h = self.dec_bn[i](torch.nn.functional.elu(h))
            if i < 5:
                h = torch.cat([skips[4 - i], h], dim=1)
        return self.last(h)                                              # logits (N, 2, 512, 1024)


class Spleeter5(torch.nn.Module):
    def __init__(self):
        super().__init__()
        self.nets = torch.nn.ModuleList([UNet() for _ in INSTRUMENTS])

    def spectrograms(self, x):  # x: (2, S, 512, 1024) -> list of (2, S, 512, 1024)
        xs = x.permute(1, 0, 2, 3)                                       # (S, 2, T, F)
        logits = torch.stack([net(xs) for net in self.nets], dim=0)       # (5, S, 2, T, F)
        masks = torch.softmax(logits, dim=0)
        return [(masks[i] * xs).permute(1, 0, 2, 3) for i in range(len(INSTRUMENTS))]

    def forward(self, x):
        est = torch.stack(self.spectrograms(x), dim=0)                    # (5, 2, S, T, F)
        power = est * est
        return (power + EPS / len(INSTRUMENTS)) / (power.sum(dim=0, keepdim=True) + EPS)


def load_weights(model, reader):
    def get(name):
        return torch.from_numpy(reader.get_tensor(name))

    def kernel(name):          # TF (kh, kw, in, out) -> torch (out, in, kh, kw)
        return get(name).permute(3, 2, 0, 1).contiguous()

    def tkernel(name):         # TF transpose (kh, kw, out, in) -> torch (in, out, kh, kw)
        return get(name).permute(3, 2, 0, 1).contiguous()

    def suffix(base, n):
        return base if n == 0 else f"{base}_{n}"

    def bn(module, n):
        b = suffix("batch_normalization", n)
        module.weight.data = get(f"{b}/gamma")
        module.bias.data = get(f"{b}/beta")
        module.running_mean.data = get(f"{b}/moving_mean")
        module.running_var.data = get(f"{b}/moving_variance")

    for k, net in enumerate(model.nets):
        c0, t0, b0 = 7 * k, 6 * k, 12 * k
        for i in range(6):
            name = suffix("conv2d", c0 + i)
            net.convs[i].weight.data = kernel(f"{name}/kernel")
            net.convs[i].bias.data = get(f"{name}/bias")
        for i in range(5):
            bn(net.enc_bn[i], b0 + i)                                     # batch_normalization_{b0+5} is unused
        for i in range(6):
            name = suffix("conv2d_transpose", t0 + i)
            net.ups[i].weight.data = tkernel(f"{name}/kernel")
            net.ups[i].bias.data = get(f"{name}/bias")
            bn(net.dec_bn[i], b0 + 6 + i)
        name = suffix("conv2d", c0 + 6)
        net.last.weight.data = kernel(f"{name}/kernel")
        net.last.bias.data = get(f"{name}/bias")


def reference_outputs(model_dir, waveform):
    """Runs the original TensorFlow graph: returns the U-Net input spectrogram and each
    instrument's estimated spectrogram (before the ratio masks)."""
    ckpt = tf.train.get_checkpoint_state(str(model_dir)).model_checkpoint_path
    with tf.compat.v1.Session(graph=tf.Graph()) as sess:
        saver = tf.compat.v1.train.import_meta_graph(ckpt + ".meta", clear_devices=True)
        saver.restore(sess, ckpt)
        g = sess.graph
        spec_in = None
        for cand in ("strided_slice_3:0", "strided_slice_2:0", "strided_slice_4:0"):
            try:
                t = g.get_tensor_by_name(cand)
                if t.shape.rank == 4 and t.shape[-1] == 2:
                    spec_in = t
                    break
            except KeyError:
                pass
        outs = [g.get_tensor_by_name(f"{inst}_spectrogram/mul:0") for inst in INSTRUMENTS]
        feed = {g.get_tensor_by_name("waveform:0"): waveform}
        values = sess.run([spec_in] + outs, feed_dict=feed)
    return values[0], values[1:], spec_in.name


def to_fp16_weights(path):
    """Stores float32 initializers as float16 followed by a Cast back to float32."""
    import onnx
    from onnx import helper, numpy_helper

    m = onnx.load(str(path))
    g = m.graph
    new_inits, casts = [], []
    for init in g.initializer:
        arr = numpy_helper.to_array(init)
        if arr.dtype == np.float32 and arr.size >= 16:
            half_name = init.name + "_fp16"
            new_inits.append(numpy_helper.from_array(arr.astype(np.float16), half_name))
            casts.append(helper.make_node("Cast", [half_name], [init.name], to=onnx.TensorProto.FLOAT))
        else:
            new_inits.append(init)
    del g.initializer[:]
    g.initializer.extend(new_inits)
    nodes = list(g.node)
    del g.node[:]
    g.node.extend(casts + nodes)
    onnx.checker.check_model(m)
    onnx.save(m, str(path))


@torch.no_grad()
def main(model_dir, out_path):
    model_dir = pathlib.Path(model_dir)
    out_path = pathlib.Path(out_path)
    reader = tf.train.load_checkpoint(str(model_dir))
    model = Spleeter5().eval()
    load_weights(model, reader)

    rng = np.random.default_rng(20261122)
    waveform = (rng.standard_normal((44100 * 14, 2)) * 0.1).astype(np.float32)
    spec_in, ref_specs, spec_name = reference_outputs(model_dir, waveform)
    print("TF spectrogram input", spec_name, spec_in.shape)   # (S, 512, 1024, 2)

    x = torch.from_numpy(spec_in).permute(3, 0, 1, 2).contiguous()   # (2, S, 512, 1024)
    ours = model.spectrograms(x)
    worst = 0.0
    for inst, ref, est in zip(INSTRUMENTS, ref_specs, ours):
        ref_t = torch.from_numpy(ref).permute(3, 0, 1, 2)
        err = (est - ref_t).abs().max().item()
        rel = err / max(ref_t.abs().max().item(), 1e-9)
        print(f"  {inst:7s} max abs diff {err:.3e}  relative {rel:.3e}")
        worst = max(worst, rel)
    if worst > 1e-3:
        sys.exit(f"PyTorch rebuild does not match TensorFlow (worst relative diff {worst:.3e})")

    tmp = out_path.with_suffix(".fp32.onnx")
    torch.onnx.export(model, torch.rand(2, 1, 512, 1024), str(tmp), input_names=["x"], output_names=["masks"],
                      dynamic_axes={"x": {1: "segments"}, "masks": {2: "segments"}}, opset_version=17,
                      dynamo=False)

    import onnx
    import onnxruntime as ort

    m = onnx.load(str(tmp))
    meta = {"model_type": "spleeter-5stems", "stems": ",".join(INSTRUMENTS), "sample_rate": "44100",
            "frame_length": "4096", "frame_step": "1024", "T": "512", "F": "1024",
            "source": "https://github.com/deezer/spleeter/releases/download/v1.4.0/5stems.tar.gz",
            "license": "MIT (Deezer SA)"}
    for k, v in meta.items():
        p = m.metadata_props.add()
        p.key, p.value = k, v
    onnx.save(m, str(out_path))
    to_fp16_weights(out_path)
    tmp.unlink()

    # The ONNX file (float16 weights) against the float32 PyTorch masks.
    sess = ort.InferenceSession(str(out_path), providers=["CPUExecutionProvider"])
    got = sess.run(None, {"x": x.numpy()})[0]
    want = model(x).numpy()
    diff = np.abs(got - want)
    print(f"ONNX masks vs PyTorch: max {diff.max():.3e}, mean {diff.mean():.3e}; shape {got.shape}")
    print(f"wrote {out_path} ({out_path.stat().st_size / 1e6:.1f} MB)")
    if diff.max() > 0.05:
        sys.exit("float16 weights changed the masks too much")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
