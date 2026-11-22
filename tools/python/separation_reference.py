#!/usr/bin/env python3
"""Builds the layer-separation QA material and Spleeter's reference output.

    python separation_reference.py <qa_data dir> <spleeter-5stems.onnx>

Writes <qa_data>/generated/separation/:
    mix.wav                    17 s stereo mix of three real recordings, 44.1 kHz float
    true_vocals.wav            the singer alone   (Choral Singing Dataset, CSD_ND_soprano_1)
    true_drums.wav             the drum kit alone (IDMT-SMT-Drums, RealDrum01_00#MIX)
    true_piano.wav             the piano alone    (MAESTRO v3, first 2004 recording)
    ref_<stem>.wav             the five stems computed with TensorFlow's own stft / inverse_stft
                               (the functions Spleeter uses) and the ONNX masks, with the frame's
                               average mask above 11 kHz (Spleeter's "average" extension); HumScribe's
                               C++ STFT path must reproduce these (tests/qa/qa_separation.cpp)
"""
import glob
import pathlib
import sys

import numpy as np
import onnxruntime as ort
import soundfile as sf
import tensorflow as tf

STEMS = ["vocals", "piano", "drums", "bass", "other"]
SR, N, HOP, T, F = 44100, 4096, 1024, 512, 1024
SECONDS = 17.0


def load(path, start_s=0.0):
    x, sr = sf.read(str(path), dtype="float32", always_2d=True)
    assert sr == SR, (path, sr)
    n = int(SECONDS * SR)
    s = int(start_s * SR)
    x = x[s:s + n]
    if x.shape[1] == 1:
        x = np.repeat(x, 2, axis=1)
    x = x[:, :2]
    rms = np.sqrt(np.mean(x ** 2)) + 1e-12
    return x * (0.08 / rms)                # every source at the same loudness (about -22 dBFS RMS)


def separate(mix, onnx_path):
    sess = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    length = mix.shape[0]
    wave = tf.concat([tf.zeros((N, 2)), tf.constant(mix)], 0)
    window = lambda frame_length, dtype: tf.signal.hann_window(frame_length, periodic=True, dtype=dtype)
    stft = tf.signal.stft(tf.transpose(wave), N, HOP, window_fn=window, pad_end=True)    # (2, frames, 2049)
    stft = stft.numpy()
    frames = stft.shape[1]
    segs = (frames + T - 1) // T
    mag = np.zeros((2, segs * T, F), np.float32)
    mag[:, :frames] = np.abs(stft[:, :, :F])
    masks = sess.run(None, {"x": mag.reshape(2, segs, T, F)})[0]                       # (5, 2, S, T, F)
    out = {}
    for i, name in enumerate(STEMS):
        m = masks[i].reshape(2, segs * T, F)[:, :frames]
        full = np.repeat(m.mean(axis=2, keepdims=True), N // 2 + 1, axis=2)   # "average" mask extension
        full[:, :, :F] = m
        y = tf.signal.inverse_stft(stft * full, N, HOP,
                                   window_fn=tf.signal.inverse_stft_window_fn(HOP, forward_window_fn=window))
        out[name] = tf.transpose(y).numpy()[N:N + length]
    return out


def main(qa, onnx_path):
    qa = pathlib.Path(qa)
    out = qa / "generated" / "separation"
    out.mkdir(parents=True, exist_ok=True)
    vocals = load(qa / "csd" / "ChoralSingingDataset" / "CSD_ND_soprano_1.wav", 4.0)
    drums = load(qa / "idmt_smt_drums" / "audio" / "RealDrum01_00#MIX.wav")
    piano = load(sorted(glob.glob(str(qa / "maestro" / "maestro-v3.0.0" / "2004" / "*.wav")))[0], 10.0)
    mix = vocals + drums + piano
    for name, x in (("mix", mix), ("true_vocals", vocals), ("true_drums", drums), ("true_piano", piano)):
        sf.write(str(out / f"{name}.wav"), x, SR, subtype="FLOAT")
    for name, y in separate(mix, onnx_path).items():
        sf.write(str(out / f"ref_{name}.wav"), y, SR, subtype="FLOAT")
    print("wrote", out)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
