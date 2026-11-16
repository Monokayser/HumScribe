# Independent QA, pass 2: leave-one-kit-out check of the drum detectors (core/src/dsp/DrumModel.h).
#
# The authors' validation split (RealDrum01_07..13) is the same physical kit, room and microphones
# as half of the training data (RealDrum01_00..06), so it cannot show whether the detectors work on
# a kit they have not heard. This script retrains the same model (same features, weights and
# optimiser as core/src/dsp/tools/train_drum_model.py, copied here so the product tool is untouched)
# with whole kits held out, and reports per-onset detector precision / recall on the held-out kit.
#
#   set HS_QA_DATA=<qa_data>   & set HS_DSP_DUMP=1
#   build\tests\Release\hs_tests_qa.exe dsp_dump_drum_features
#   python -I tests\qa\tools\qa_drum_overfit.py [path\to\dsp_drum_features.csv]
import csv
import os
import sys

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
CSV = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "tests", "output", "dsp_drum_features.csv")
SYNTH_WEIGHT, SYNTH_WEIGHT_HAT, REAL_WEIGHT, L2 = 10.0, 3.0, 4.0, 1e-2
B = 14
EPS = 1e-14
edges = np.array([30, 60, 100, 150, 250, 400, 600, 1000, 1600, 2500, 4000, 6000, 8000, 11000, 16000.])
G = [('L', 0, 3), ('M', 3, 6), ('N', 6, 10), ('H', 10, 14)]

rows = list(csv.reader(open(CSV)))[1:]
files = np.array([r[0] for r in rows])
split = np.array([r[1] for r in rows])
sal = np.array([float(r[3]) for r in rows])
labels = [set(int(x) for x in r[4].split(';') if x and x != '-') for r in rows]
X = np.array([[float(v) for v in r[5:]] for r in rows], dtype=np.float64)
pre, post, l1, l2 = X[:, :B], X[:, B:2 * B], X[:, 2 * B:3 * B], X[:, 3 * B:]

# Kit identity from the file name: RealDrum01_*, WaveDrum01_*, WaveDrum02_*, synthetic.
kit = np.array(['synth' if s == 'synth' else f.split('_')[0] for f, s in zip(files, split)])


def features(pre, post, l1, l2):
    inc = np.maximum(post - pre, 0)
    tot = inc.sum(1) + EPS
    incf = inc + 1e-6 * tot[:, None]
    f, dec = [], {}
    for b in range(B):
        f.append(np.log10(incf[:, b] + EPS) - np.log10(tot))
    for g, a, b in G:
        gi, gp, gpo = incf[:, a:b].sum(1), pre[:, a:b].sum(1), post[:, a:b].sum(1)
        f.append(np.log10(gi + EPS) - np.log10(tot))
        f.append(np.log10(gpo + EPS) - np.log10(gp + EPS))
        dec['1' + g] = np.log10(l1[:, a:b].sum(1) + EPS) - np.log10(gpo + EPS)
        dec['2' + g] = np.log10(l2[:, a:b].sum(1) + EPS) - np.log10(gpo + EPS)
        f.append(dec['1' + g])
        f.append(dec['2' + g])

    def dens(arr, gi):
        _, a, b = G[gi]
        return np.log10(arr[:, a:b].sum(1) / (edges[b] - edges[a]) + EPS)

    for arr in (incf, l1, l2):
        f.append(dens(arr, 3) - dens(arr, 2))
        f.append(dens(arr, 2) - dens(arr, 1))
        f.append(dens(arr, 1) - dens(arr, 0))
    f.append(dec['1H'] - dec['1N'])
    f.append(dec['2H'] - dec['2N'])
    f.append(dec['1H'] - dec['1M'])
    return np.clip(np.stack(f, 1), -8, 8)


F = features(pre, post, l1, l2)
targets = {
    'low': np.array([bool(s & {36, 45}) for s in labels]),
    'snare': np.array([38 in s for s in labels]),
    'hat': np.array([bool(s & {42, 46, 49}) for s in labels]),
}


def train_and_eval(train_mask, test_masks):
    base = np.where(np.char.startswith(kit, 'RealDrum'), REAL_WEIGHT, 1.0)
    w_all = {
        'low': np.where(kit == 'synth', SYNTH_WEIGHT, base),
        'snare': np.where(kit == 'synth', SYNTH_WEIGHT, base),
        'hat': np.where(kit == 'synth', SYNTH_WEIGHT_HAT, base),
    }
    mu, sd = F[train_mask].mean(0), F[train_mask].std(0) + 1e-6
    Z = (F - mu) / sd
    res = {}
    for nm, y in targets.items():
        w = w_all[nm]
        wv, b = np.zeros(Z.shape[1]), 0.0
        for _ in range(4000):
            p = 1 / (1 + np.exp(-(Z[train_mask] @ wv + b)))
            g = (p - y[train_mask]) * w[train_mask]
            wv -= 0.5 * (Z[train_mask].T @ g / w[train_mask].sum() + L2 * wv)
            b -= 0.5 * g.sum() / w[train_mask].sum()
        p = 1 / (1 + np.exp(-(Z @ wv + b)))
        for tn, tm in test_masks.items():
            s = tm & (sal >= 1.0)
            d = p[s] > 0.5
            tp, fp, fn = (d & y[s]).sum(), (d & ~y[s]).sum(), (~d & y[s]).sum()
            P, R = tp / max(1, tp + fp), tp / max(1, tp + fn)
            res.setdefault(tn, {})[nm] = (P, R, 2 * P * R / max(1e-9, P + R), int(y[s].sum()))
    return res


def show(title, res):
    print(f"\n{title}")
    print("  test set          n(on) | low P/R/F1        | snare P/R/F1      | hat P/R/F1")
    for tn, r in res.items():
        n = int(((test_sets[tn]) & (sal >= 1.0)).sum())
        cells = " | ".join(f"{r[k][0]:.2f}/{r[k][1]:.2f}/{r[k][2]:.2f}" for k in ('low', 'snare', 'hat'))
        print(f"  {tn:17s} {n:5d} | {cells}")


real = np.char.startswith(kit, 'RealDrum')
real_idx = np.array([int(f.split('_')[1][:2]) if f.startswith('RealDrum') else -1 for f in files])
test_sets = {
    'RealDrum 00-06': real & (real_idx <= 6),
    'RealDrum 07-13': real & (real_idx >= 7),
    'WaveDrum01': kit == 'WaveDrum01',
    'WaveDrum02': kit == 'WaveDrum02',
}
print("onsets per kit:", {k: int((kit == k).sum()) for k in sorted(set(kit))})

show("A. Authors' split (train: WaveDrum01+02, RealDrum 00-06, synth). 07-13 = same kit as training.",
     train_and_eval((kit == 'synth') | (kit == 'WaveDrum01') | (kit == 'WaveDrum02') | (real & (real_idx <= 6)), test_sets))
show("B. RealDrum01 kit held out entirely (train: WaveDrum01+02, synth).",
     train_and_eval((kit == 'synth') | (kit == 'WaveDrum01') | (kit == 'WaveDrum02'), test_sets))
show("C. WaveDrum01 held out (train: WaveDrum02, RealDrum 00-06, synth).",
     train_and_eval((kit == 'synth') | (kit == 'WaveDrum02') | (real & (real_idx <= 6)), test_sets))
show("D. WaveDrum02 held out (train: WaveDrum01, RealDrum 00-06, synth).",
     train_and_eval((kit == 'synth') | (kit == 'WaveDrum01') | (real & (real_idx <= 6)), test_sets))
