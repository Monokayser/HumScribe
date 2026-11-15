"""Classify transcription errors on the QA real-recording sets, using hs_cli at plugin defaults.

  python -I failure_modes.py <hs_cli.exe> <qa_data dir> <out dir>

False positives (estimated notes with no exact match at +-50 ms) are split into:
  fragment  - same pitch as a reference note that is sounding at that time (a held note split)
  late/early- same pitch as a reference onset 50..150 ms away (timing only)
  semitone  - +-1 semitone from a reference note sounding at that time
  octave    - +-12/24 from a reference note sounding at that time
  other     - anything else (spurious notes in rests, wrong pitch)
False negatives are split into: hit_other_pitch (some estimate starts within 50 ms) or no_onset.
"""
import glob
import math
import os
import subprocess
import sys


def run_cli(cli, wav, out_dir, extra):
    mid = os.path.join(out_dir, "tmp.mid")
    r = subprocess.run([cli, wav, mid] + extra, capture_output=True, text=True)
    notes = []
    for line in r.stdout.splitlines():
        p = line.split()
        if len(p) >= 3 and p[0][0].isdigit() and "vel" in line:
            notes.append((float(p[0]), float(p[1]), int(p[2])))
    return notes


def csd_ref(lab):
    out = []
    for line in open(lab):
        p = line.split()
        if len(p) == 3 and float(p[1]) > 0:
            s, f0, d = float(p[0]), float(p[1]), float(p[2])
            out.append((s, s + d, int(round(69 + 12 * math.log2(f0 / 440.0)))))
    return out


def match(ref, est, tol=0.05):
    used = [False] * len(est)
    matched_ref = [False] * len(ref)
    for i, (rs, re_, rp) in enumerate(ref):
        best, be = -1, tol
        for j, (es, ee, ep) in enumerate(est):
            if used[j] or ep != rp:
                continue
            e = abs(es - rs)
            if e <= be:
                be, best = e, j
        if best >= 0:
            used[best] = True
            matched_ref[i] = True
    return matched_ref, used


def classify(ref, est):
    mref, used = match(ref, est)
    fp = {"fragment": 0, "timing": 0, "semitone": 0, "octave": 0, "other": 0}
    for j, (es, ee, ep) in enumerate(est):
        if used[j]:
            continue
        sounding = [r for r in ref if r[0] - 0.02 <= es <= r[1]]
        if any(r[2] == ep for r in sounding) and not any(abs(r[0] - es) <= 0.15 and r[2] == ep for r in ref):
            fp["fragment"] += 1
        elif any(r[2] == ep and abs(r[0] - es) <= 0.15 for r in ref):
            fp["timing"] += 1
        elif any(abs(r[2] - ep) == 1 for r in sounding):
            fp["semitone"] += 1
        elif any(abs(r[2] - ep) in (12, 24) for r in sounding):
            fp["octave"] += 1
        else:
            fp["other"] += 1
    fn = {"hit_other_pitch": 0, "no_onset": 0}
    for i, (rs, re_, rp) in enumerate(ref):
        if mref[i]:
            continue
        if any(abs(e[0] - rs) <= 0.05 for e in est):
            fn["hit_other_pitch"] += 1
        else:
            fn["no_onset"] += 1
    return sum(mref), fp, fn


def main():
    cli, data, out = sys.argv[1], sys.argv[2], sys.argv[3]
    os.makedirs(out, exist_ok=True)
    total_fp, total_fn, n_ref, n_est, tp_all = {}, {}, 0, 0, 0
    print("== CSD singing, Voice mode, plugin defaults")
    for wav in sorted(glob.glob(os.path.join(data, "csd", "ChoralSingingDataset", "CSD_*_1.wav"))):
        base = os.path.basename(wav)
        piece, section = base.split("_")[1], base.split("_")[2]
        ref = csd_ref(os.path.join(os.path.dirname(wav), f"CSD_{piece}_{section}_notes.lab"))
        est = run_cli(cli, wav, out, ["--mode", "voice"])
        tp, fp, fn = classify(ref, est)
        print(f"{base:24s} ref {len(ref):4d} est {len(est):4d} tp {tp:4d}  FP {fp}  FN {fn}")
        for k, v in fp.items():
            total_fp[k] = total_fp.get(k, 0) + v
        for k, v in fn.items():
            total_fn[k] = total_fn.get(k, 0) + v
        n_ref += len(ref); n_est += len(est); tp_all += tp
    print(f"TOTAL ref {n_ref} est {n_est} tp {tp_all}  FP {total_fp}  FN {total_fn}")

    total_fp, total_fn, n_ref, n_est, tp_all = {}, {}, 0, 0, 0
    print("== MAESTRO piano, Instrument mode, plugin defaults (min note 90 ms)")
    for wav in sorted(glob.glob(os.path.join(data, "maestro", "maestro-v3.0.0", "*", "*.wav"))):
        midi = wav[:-4] + ".midi"
        ref = read_midi(midi)
        est = run_cli(cli, wav, out, ["--mode", "instrument", "--min-note-ms", "90"])
        tp, fp, fn = classify(ref, est)
        print(f"{os.path.basename(wav)[:40]:40s} ref {len(ref):4d} est {len(est):4d} tp {tp:4d}  FP {fp}  FN {fn}")
        for k, v in fp.items():
            total_fp[k] = total_fp.get(k, 0) + v
        for k, v in fn.items():
            total_fn[k] = total_fn.get(k, 0) + v
        n_ref += len(ref); n_est += len(est); tp_all += tp
    print(f"TOTAL ref {n_ref} est {n_est} tp {tp_all}  FP {total_fp}  FN {total_fn}")


def read_midi(path):
    b = open(path, "rb").read()
    ppq = int.from_bytes(b[12:14], "big")
    tempo = 500000
    events = []
    i = 14

    def vl(i):
        v = 0
        while True:
            c = b[i]; i += 1; v = (v << 7) | (c & 0x7F)
            if c < 0x80:
                return v, i

    while i < len(b):
        length = int.from_bytes(b[i + 4:i + 8], "big"); j = i + 8; e = j + length; tick = 0; rs = 0
        while j < e:
            d, j = vl(j); tick += d; s = b[j]
            if s == 0xFF:
                t = b[j + 1]; l, k = vl(j + 2)
                if t == 0x51:
                    tempo = int.from_bytes(b[k:k + 3], "big")
                j = k + l
            elif s in (0xF0, 0xF7):
                l, k = vl(j + 1); j = k + l
            else:
                if s & 0x80:
                    rs = s; j += 1
                hi = rs & 0xF0
                if hi in (0x80, 0x90):
                    events.append((tick, hi == 0x90 and b[j + 1] > 0, b[j]))
                j += 1 if hi in (0xC0, 0xD0) else 2
        i = e
    sec = tempo / 1e6 / ppq
    events.sort()
    open_notes, notes = {}, []
    for tick, on, p in events:
        if on:
            open_notes.setdefault(p, []).append(tick)
        elif open_notes.get(p):
            s = open_notes[p].pop(0)
            notes.append((s * sec, tick * sec, p))
    notes.sort()
    return notes


if __name__ == "__main__":
    main()
