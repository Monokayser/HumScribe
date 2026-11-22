#!/usr/bin/env python3
"""Converts Meta's Demucs v4 "htdemucs" (4 sources: drums, bass, other, vocals) into one ONNX file for
HumScribe's "High quality" layer separation, and writes Demucs' own output for the QA mix.

    python convert_demucs.py <demucs-for-onnx folder> <output.onnx> [qa_data folder]

<demucs-for-onnx> is the copy of Demucs in https://github.com/sevagh/demucs.onnx (MIT), where the STFT
and inverse STFT are moved out of the network so it can be exported. The network is unchanged. Inputs:
    mix  float32 [1, 2, 343980]          the normalised stereo segment (7.8 s at 44.1 kHz)
    spec float32 [1, 4, 2048, 336]       its spectrogram, complex as channels (L re, L im, R re, R im)
Outputs:
    x    float32 [1, 4, 4, 2048, 336]    frequency branch per source (complex as channels)
    xt   float32 [1, 4, 2, 343980]       time branch per source
The STFT, the inverse STFT, the overlap-add of segments and the normalisation are done in C++
(core/src/ai/DemucsSeparation.cpp). Weights are stored as float16 with a Cast to float32.

Licence note: Demucs' code is MIT; its author states that the licence of the trained weights is not
clear (MusDB training data is for research). HumScribe offers this model as an optional download.
"""
import pathlib
import sys

import numpy as np
import torch


def to_fp16_weights(path):
    import onnx
    from onnx import helper, numpy_helper

    m = onnx.load(str(path))
    g = m.graph
    new_inits, casts = [], []
    for init in g.initializer:
        arr = numpy_helper.to_array(init)
        if arr.dtype == np.float32 and arr.size >= 16:
            half = init.name + "_fp16"
            new_inits.append(numpy_helper.from_array(arr.astype(np.float16), half))
            casts.append(helper.make_node("Cast", [half], [init.name], to=onnx.TensorProto.FLOAT))
        else:
            new_inits.append(init)
    del g.initializer[:]
    g.initializer.extend(new_inits)
    nodes = list(g.node)
    del g.node[:]
    g.node.extend(casts + nodes)
    onnx.save(m, str(path))


@torch.no_grad()
def main(vendored, out_path, qa=None):
    sys.path.insert(0, str(vendored))
    from demucs.apply import apply_model
    from demucs.htdemucs import HTDemucs, standalone_magnitude, standalone_spec
    from demucs.pretrained import get_model

    out_path = pathlib.Path(out_path)
    bag = get_model("htdemucs")
    core = bag if isinstance(bag, HTDemucs) else bag.models[0]
    core.eval()
    print("sources:", core.sources, "segment:", float(core.segment), "rate:", core.samplerate)

    length = int(float(core.segment) * core.samplerate)
    torch.manual_seed(0)
    mix = torch.randn(1, 2, length) * 0.5
    spec = standalone_magnitude(standalone_spec(mix))
    x_ref, xt_ref = core(mix, spec)
    print("shapes: spec", tuple(spec.shape), "x", tuple(x_ref.shape), "xt", tuple(xt_ref.shape))

    tmp = out_path.with_suffix(".fp32.onnx")
    torch.onnx.export(core, (mix, spec), str(tmp), export_params=True, opset_version=17, do_constant_folding=True,
                      input_names=["mix", "spec"], output_names=["x", "xt"], dynamo=False)

    import onnx
    import onnxruntime as ort

    def check(path, label):
        sess = ort.InferenceSession(str(path), providers=["CPUExecutionProvider"])
        x, xt = sess.run(None, {"mix": mix.numpy(), "spec": spec.numpy()})
        ex = np.abs(x - x_ref.numpy()).max() / np.abs(x_ref.numpy()).max()
        et = np.abs(xt - xt_ref.numpy()).max() / np.abs(xt_ref.numpy()).max()
        print(f"{label}: relative max diff x {ex:.2e}, xt {et:.2e}")
        return max(ex, et)

    if check(tmp, "ONNX float32 vs PyTorch") > 1e-3:
        sys.exit("export does not match PyTorch")
    m = onnx.load(str(tmp))
    for k, v in {"model_type": "htdemucs", "stems": ",".join(core.sources), "sample_rate": str(core.samplerate),
                 "segment_samples": str(length),
                 "source": "https://dl.fbaipublicfiles.com/demucs/hybrid_transformer/955717e8-8726e21a.th",
                 "license": "code MIT (Meta); weights: licence not stated by the author"}.items():
        p = m.metadata_props.add()
        p.key, p.value = k, v
    onnx.save(m, str(out_path))
    tmp.unlink()
    to_fp16_weights(out_path)
    if check(out_path, "ONNX float16 weights vs PyTorch") > 0.05:
        sys.exit("float16 weights changed the output too much")
    print(f"wrote {out_path} ({out_path.stat().st_size / 1e6:.1f} MB)")

    if qa is None:
        return
    import soundfile as sf

    sep = pathlib.Path(qa) / "generated" / "separation"
    wav, sr = sf.read(str(sep / "mix.wav"), dtype="float32", always_2d=True)
    assert sr == 44100
    x = torch.from_numpy(wav.T.copy())
    ref = x.mean(0)
    xn = (x - ref.mean()) / ref.std()
    out = apply_model(bag, xn[None], shifts=0, split=True, overlap=0.25, progress=False)[0]
    out = out * ref.std() + ref.mean()
    for name, y in zip(core.sources, out):
        sf.write(str(sep / f"ref_demucs_{name}.wav"), y.numpy().T, sr, subtype="FLOAT")
    for name in ("vocals", "drums"):
        truth, _ = sf.read(str(sep / f"true_{name}.wav"), dtype="float32", always_2d=True)
        est = out[core.sources.index(name)].numpy().T
        n = min(len(truth), len(est))
        sdr = 10 * np.log10(np.sum(truth[:n] ** 2) / np.sum((truth[:n] - est[:n]) ** 2))
        print(f"Demucs (PyTorch) {name} SDR on the QA mix: {sdr:.1f} dB")


if __name__ == "__main__":
    main(*sys.argv[1:])
