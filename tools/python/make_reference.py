#!/usr/bin/env python3
"""Builds the Basic Pitch reference data used by tests/ai/test_parity.cpp.

    python tools/python/make_reference.py            # writes tests/data/ai/basic_pitch_reference.bin
    python tools/python/make_reference.py --check    # recomputes and compares with the file on disk

Needs only numpy and onnxruntime (the `basic_pitch` package is deliberately NOT used:
it pulls in TensorFlow/librosa). The windowing, stitching and note creation below are
transliterations of Spotify's Basic Pitch (Apache-2.0):
    https://github.com/spotify/basic-pitch  basic_pitch/inference.py, note_creation.py
scipy.signal.argrelmax is replaced by an equivalent numpy expression.

The test signal is built with integer arithmetic only, so the C++ test can regenerate
it bit for bit (tests/ai/ReferenceSignal.h) without sharing a random generator or
depending on how a maths library rounds sin().

File layout (little endian):
    char[4] "HSBP", u32 version (=1), u32 numSamples, u32 signalChecksum,
    u32 numFrames, u32 numPitches (=88), u32 numNoteSets
    f32 note[numFrames * 88], f32 onset[numFrames * 88]            (row-major [frame][pitch])
    per note set: f32 sensitivity, f32 minNoteMs, u32 numNotes,
                  then per note: i32 startFrame, i32 endFrame, i32 midiPitch, f32 amplitude,
                                 f64 startSeconds, f64 endSeconds
"""
import argparse
import os
import struct
import sys

import numpy as np

# ----------------------------------------------------------------------------- constants
# basic_pitch/constants.py
FFT_HOP = 256
AUDIO_SAMPLE_RATE = 22050
AUDIO_WINDOW_LENGTH = 2
ANNOTATIONS_FPS = AUDIO_SAMPLE_RATE // FFT_HOP                           # 86
ANNOT_N_FRAMES = ANNOTATIONS_FPS * AUDIO_WINDOW_LENGTH                   # 172
AUDIO_N_SAMPLES = AUDIO_SAMPLE_RATE * AUDIO_WINDOW_LENGTH - FFT_HOP      # 43844
N_PITCHES = 88
MIDI_OFFSET = 21
MAX_FREQ_IDX = 87
DEFAULT_OVERLAPPING_FRAMES = 30
MAGIC_ALIGNMENT_OFFSET = 0.0018

MODEL_INPUT = "serving_default_input_2:0"
MODEL_NOTE = "StatefulPartitionedCall:1"
MODEL_ONSET = "StatefulPartitionedCall:2"

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
DEFAULT_MODEL = os.path.join(ROOT, "models", "nmp.onnx")
DEFAULT_OUTPUT = os.path.join(ROOT, "tests", "data", "ai", "basic_pitch_reference.bin")

# ----------------------------------------------------------------------------- test signal
# Keep in sync with tests/ai/ReferenceSignal.h. Everything is integer arithmetic.
SIGNAL_NUM_SAMPLES = 79380  # 3.6 s at 22050 Hz -> 3 model windows, 311 stitched frames

# (start sample, length in samples, frequency in millihertz, amplitude 0..255)
SIGNAL_NOTES = [
    (2205, 15435, 261626, 150),   # C4  \
    (2205, 15435, 329628, 140),   # E4   } triad
    (2205, 15435, 391995, 130),   # G4  /
    (19845, 11025, 220000, 200),  # A3
    (31973, 13230, 293665, 170),  # D4  \ sustained across the first window seam
    (31973, 13230, 349228, 160),  # F4  /
    (46305, 8820, 195998, 190),   # G3
    (48510, 11025, 493883, 150),  # B4
    (57330, 11025, 523251, 180),  # C5
    (68355, 9923, 164814, 200),   # E3  \ sustained across the second window seam
    (68355, 9923, 391995, 150),   # G4  /
]
SIGNAL_NUM_PARTIALS = 4
SIGNAL_SCALE = 262144.0  # 2^18


def make_signal_int():
    """Returns the test signal as int64 samples (divide by SIGNAL_SCALE for float audio)."""
    total = np.zeros(SIGNAL_NUM_SAMPLES, dtype=np.int64)

    for start, length, millihertz, amplitude in SIGNAL_NOTES:
        inc = (millihertz << 32) // (AUDIO_SAMPLE_RATE * 1000)          # phase increment, 32-bit phase
        t = np.arange(length, dtype=np.int64)
        partial_sum = np.zeros(length, dtype=np.int64)
        for h in range(1, SIGNAL_NUM_PARTIALS + 1):
            phase = (h * inc * t) & 0xFFFFFFFF
            x = (phase >> 16) - 32768                                   # -32768..32767
            ax = np.abs(x)
            mag = (ax * (32768 - ax)) >> (13 + h - 1)                   # parabolic "sine", 1/2^(h-1) roll-off
            partial_sum += np.where(x < 0, -mag, mag)
        env = 4096 - (3072 * t) // length                               # linear decay to 25 %
        attack = np.minimum(t, 64)
        release = np.minimum(length - 1 - t, 256)
        mag = (np.abs(partial_sum) * env * attack * release * amplitude) >> 34
        total[start:start + length] += np.where(partial_sum < 0, -mag, mag)

    # Low-level deterministic noise floor (about -66 dBFS peak) from a 32-bit LCG.
    state = 12345
    noise = np.empty(SIGNAL_NUM_SAMPLES, dtype=np.int64)
    for n in range(SIGNAL_NUM_SAMPLES):
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        noise[n] = ((state >> 16) & 0xFF) - 128
    return total + noise


def signal_checksum(samples_int):
    c = 0
    for v in samples_int.tolist():
        c = (c * 31 + (v + (1 << 20))) & 0xFFFFFFFF
    return c


# ----------------------------------------------------------------------------- inference
def run_model(audio, model_path):
    """basic_pitch.inference.run_inference for the note and onset outputs."""
    import onnxruntime as ort

    options = ort.SessionOptions()
    options.log_severity_level = 3
    session = ort.InferenceSession(model_path, options, providers=["CPUExecutionProvider"])

    n_overlapping_frames = DEFAULT_OVERLAPPING_FRAMES
    overlap_len = n_overlapping_frames * FFT_HOP
    hop_size = AUDIO_N_SAMPLES - overlap_len

    original_length = audio.shape[0]
    padded = np.concatenate([np.zeros((int(overlap_len / 2),), dtype=np.float32), audio])

    outputs = {"note": [], "onset": []}
    for i in range(0, padded.shape[0], hop_size):
        window = padded[i:i + AUDIO_N_SAMPLES]
        if len(window) < AUDIO_N_SAMPLES:
            window = np.pad(window, pad_width=[[0, AUDIO_N_SAMPLES - len(window)]])
        note, onset = session.run([MODEL_NOTE, MODEL_ONSET], {MODEL_INPUT: window[None, :, None].astype(np.float32)})
        outputs["note"].append(note)
        outputs["onset"].append(onset)

    def unwrap(output):
        n_olap = int(0.5 * n_overlapping_frames)
        output = output[:, n_olap:-n_olap, :]
        shape = output.shape
        unwrapped = output.reshape(shape[0] * shape[1], shape[2])
        n_expected_windows = original_length / hop_size
        n_frames_per_window = (AUDIO_WINDOW_LENGTH * ANNOTATIONS_FPS) - n_overlapping_frames
        return unwrapped[: int(n_expected_windows * n_frames_per_window), :]

    return unwrap(np.concatenate(outputs["note"])), unwrap(np.concatenate(outputs["onset"]))


# ----------------------------------------------------------------------------- note creation
def get_infered_onsets(onsets, frames, n_diff=2):
    diffs = []
    for n in range(1, n_diff + 1):
        frames_appended = np.concatenate([np.zeros((n, frames.shape[1])), frames])
        diffs.append(frames_appended[n:, :] - frames_appended[:-n, :])
    frame_diff = np.min(diffs, axis=0)
    frame_diff[frame_diff < 0] = 0
    frame_diff[:n_diff, :] = 0
    frame_diff = np.max(onsets) * frame_diff / np.max(frame_diff)
    return np.max([onsets, frame_diff], axis=0)


def argrelmax_axis0(x):
    """Same result as scipy.signal.argrelmax(x, axis=0): strict maxima, never the first/last row."""
    peaks = np.zeros(x.shape, dtype=bool)
    peaks[1:-1, :] = (x[1:-1, :] > x[:-2, :]) & (x[1:-1, :] > x[2:, :])
    return np.nonzero(peaks)


def model_frames_to_time(n_frames):
    original_times = np.arange(n_frames) * FFT_HOP / AUDIO_SAMPLE_RATE   # librosa.frames_to_time
    window_numbers = np.floor(np.arange(n_frames) / ANNOT_N_FRAMES)
    window_offset = (FFT_HOP / AUDIO_SAMPLE_RATE) * (ANNOT_N_FRAMES - (AUDIO_N_SAMPLES / FFT_HOP)) + MAGIC_ALIGNMENT_OFFSET
    return original_times - (window_offset * window_numbers)


def output_to_notes_polyphonic(frames, onsets, onset_thresh, frame_thresh, min_note_len,
                               infer_onsets=True, melodia_trick=True, energy_tol=11):
    frames = frames.copy()
    onsets = onsets.copy()
    n_frames = frames.shape[0]

    if infer_onsets:
        onsets = get_infered_onsets(onsets, frames)

    peak_thresh_mat = np.zeros(onsets.shape)
    peaks = argrelmax_axis0(onsets)
    peak_thresh_mat[peaks] = onsets[peaks]

    onset_idx = np.where(peak_thresh_mat >= onset_thresh)
    onset_time_idx = onset_idx[0][::-1]
    onset_freq_idx = onset_idx[1][::-1]

    remaining_energy = np.zeros(frames.shape)
    remaining_energy[:, :] = frames[:, :]

    note_events = []
    for note_start_idx, freq_idx in zip(onset_time_idx, onset_freq_idx):
        if note_start_idx >= n_frames - 1:
            continue

        i = note_start_idx + 1
        k = 0
        while i < n_frames - 1 and k < energy_tol:
            if remaining_energy[i, freq_idx] < frame_thresh:
                k += 1
            else:
                k = 0
            i += 1

        i -= k

        if i - note_start_idx <= min_note_len:
            continue

        remaining_energy[note_start_idx:i, freq_idx] = 0
        if freq_idx < MAX_FREQ_IDX:
            remaining_energy[note_start_idx:i, freq_idx + 1] = 0
        if freq_idx > 0:
            remaining_energy[note_start_idx:i, freq_idx - 1] = 0

        amplitude = np.mean(frames[note_start_idx:i, freq_idx])
        note_events.append((int(note_start_idx), int(i), int(freq_idx + MIDI_OFFSET), float(amplitude)))

    if melodia_trick:
        energy_shape = remaining_energy.shape

        while np.max(remaining_energy) > frame_thresh:
            i_mid, freq_idx = np.unravel_index(np.argmax(remaining_energy), energy_shape)
            remaining_energy[i_mid, freq_idx] = 0

            i = i_mid + 1
            k = 0
            while i < n_frames - 1 and k < energy_tol:
                if remaining_energy[i, freq_idx] < frame_thresh:
                    k += 1
                else:
                    k = 0

                remaining_energy[i, freq_idx] = 0
                if freq_idx < MAX_FREQ_IDX:
                    remaining_energy[i, freq_idx + 1] = 0
                if freq_idx > 0:
                    remaining_energy[i, freq_idx - 1] = 0

                i += 1

            i_end = i - 1 - k

            i = i_mid - 1
            k = 0
            while i > 0 and k < energy_tol:
                if remaining_energy[i, freq_idx] < frame_thresh:
                    k += 1
                else:
                    k = 0

                remaining_energy[i, freq_idx] = 0
                if freq_idx < MAX_FREQ_IDX:
                    remaining_energy[i, freq_idx + 1] = 0
                if freq_idx > 0:
                    remaining_energy[i, freq_idx - 1] = 0

                i -= 1

            i_start = i + 1 + k
            assert i_start >= 0
            assert i_end < n_frames

            if i_end - i_start <= min_note_len:
                continue

            amplitude = np.mean(frames[i_start:i_end, freq_idx])
            note_events.append((int(i_start), int(i_end), int(freq_idx + MIDI_OFFSET), float(amplitude)))

    return note_events


# ----------------------------------------------------------------------------- HumScribe settings
def thresholds_for_sensitivity(sensitivity):
    """Mirror of hs::decodePoly's mapping (core/src/ai/PolyDecode.cpp). 0.5 = Basic Pitch defaults."""
    s = float(np.float32(sensitivity))
    onset = 0.5 + (0.5 - s) * 0.8
    frame = 0.3 + (0.5 - s) * 0.5 if s <= 0.5 else 0.3 - (s - 0.5) * 0.4
    return onset, frame


def min_note_frames(min_note_ms):
    ms = float(np.float32(min_note_ms))
    return int(np.round(ms / 1000 * (AUDIO_SAMPLE_RATE / FFT_HOP)))


# (sensitivity, minNoteMs). The first set is exactly Basic Pitch's defaults (0.5 / 0.3 / 127.7 ms).
NOTE_SETS = [(0.5, 127.7), (0.85, 58.0), (0.2, 127.7)]


def build(model_path):
    samples_int = make_signal_int()
    checksum = signal_checksum(samples_int)
    audio = samples_int.astype(np.float32) / np.float32(SIGNAL_SCALE)

    note, onset = run_model(audio, model_path)
    note = np.ascontiguousarray(note, dtype=np.float32)
    onset = np.ascontiguousarray(onset, dtype=np.float32)
    n_frames = note.shape[0]
    times = model_frames_to_time(n_frames)

    blob = bytearray()
    blob += b"HSBP"
    blob += struct.pack("<6I", 1, SIGNAL_NUM_SAMPLES, checksum, n_frames, N_PITCHES, len(NOTE_SETS))
    blob += note.astype("<f4").tobytes()
    blob += onset.astype("<f4").tobytes()

    summary = []
    for sensitivity, min_note_ms in NOTE_SETS:
        onset_thresh, frame_thresh = thresholds_for_sensitivity(sensitivity)
        events = output_to_notes_polyphonic(note, onset, onset_thresh, frame_thresh, min_note_frames(min_note_ms))
        blob += struct.pack("<ffI", sensitivity, min_note_ms, len(events))
        for start, end, pitch, amplitude in events:
            blob += struct.pack("<iiifdd", start, end, pitch, amplitude, float(times[start]), float(times[end]))
        summary.append((sensitivity, min_note_ms, onset_thresh, frame_thresh, events))

    return bytes(blob), note, onset, checksum, summary


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", default=DEFAULT_MODEL)
    parser.add_argument("--output", default=DEFAULT_OUTPUT)
    parser.add_argument("--check", action="store_true", help="compare with the existing file instead of writing")
    args = parser.parse_args()

    blob, note, onset, checksum, summary = build(args.model)
    print(f"signal: {SIGNAL_NUM_SAMPLES} samples, checksum 0x{checksum:08x}")
    print(f"posteriorgrams: {note.shape[0]} frames x {note.shape[1]} pitches, "
          f"note max {note.max():.4f}, onset max {onset.max():.4f}")
    for sensitivity, min_note_ms, onset_thresh, frame_thresh, events in summary:
        print(f"sensitivity {sensitivity} (onset {onset_thresh:.3f}, frame {frame_thresh:.3f}), "
              f"min {min_note_ms} ms: {len(events)} notes "
              f"{sorted((e[0], e[2]) for e in events)}")

    if args.check:
        with open(args.output, "rb") as f:
            existing = f.read()
        if existing == blob:
            print("check: identical to", args.output)
            return 0
        header = 4 + 6 * 4
        n = note.size * 4
        if len(existing) >= header + 2 * n:
            old_note = np.frombuffer(existing, dtype="<f4", count=note.size, offset=header)
            old_onset = np.frombuffer(existing, dtype="<f4", count=onset.size, offset=header + n)
            print("check: differs; max abs difference note",
                  float(np.abs(old_note - note.ravel()).max()), "onset",
                  float(np.abs(old_onset - onset.ravel()).max()))
        else:
            print("check: differs (different size)")
        return 1

    os.makedirs(os.path.dirname(args.output), exist_ok=True)
    with open(args.output, "wb") as f:
        f.write(blob)
    print(f"wrote {args.output} ({len(blob)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
