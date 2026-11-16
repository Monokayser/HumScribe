# Trains the three per-onset detectors (low drum, snare, hat family) on the TUNING split only
# (WaveDrum + RealDrum01_00..06 + synthetic kit) and writes core/src/dsp/DrumModel.h.
# Reports per-onset precision / recall on every split, including the held-out RealDrum01_07..13.
import numpy as np, csv, sys
ROOT = r"H:/FL STUDIO PLUGIN/.claude/worktrees/agent-a10307849f5aa190a"
rows = list(csv.reader(open(ROOT + "/build/tests/output/dsp_drum_features.csv")))[1:]
B = 14
split = np.array([r[1] for r in rows])
sal = np.array([float(r[3]) for r in rows])
for sp in ('real_tune', 'wave_tune', 'synth', 'real_val'):
    print(sp, (split == sp).sum(), "candidates,", ((split == sp) & (sal >= 1)).sum(), "with salience >= 1")
labels = [set(int(x) for x in r[4].split(';') if x and x != '-') for r in rows]
X = np.array([[float(v) for v in r[5:]] for r in rows], dtype=np.float64)
pre, post, l1, l2 = X[:, :B], X[:, B:2*B], X[:, 2*B:3*B], X[:, 3*B:]
EPS = 1e-14
edges = np.array([30, 60, 100, 150, 250, 400, 600, 1000, 1600, 2500, 4000, 6000, 8000, 11000, 16000.])
G = [('L', 0, 3), ('M', 3, 6), ('N', 6, 10), ('H', 10, 14)]

def features(pre, post, l1, l2):
    inc = np.maximum(post - pre, 0); tot = inc.sum(1) + EPS
    incf = inc + 1e-6 * tot[:, None]
    f, names = [], []
    for b in range(B):
        f.append(np.log10(incf[:, b] + EPS) - np.log10(tot)); names.append(f'shape{b}')
    dec = {}
    for g, a, b in G:
        gi = incf[:, a:b].sum(1); gp = pre[:, a:b].sum(1); gpo = post[:, a:b].sum(1)
        f.append(np.log10(gi + EPS) - np.log10(tot)); names.append(f'share{g}')
        f.append(np.log10(gpo + EPS) - np.log10(gp + EPS)); names.append(f'rise{g}')
        d1 = np.log10(l1[:, a:b].sum(1) + EPS) - np.log10(gpo + EPS); dec['1' + g] = d1
        d2 = np.log10(l2[:, a:b].sum(1) + EPS) - np.log10(gpo + EPS); dec['2' + g] = d2
        f.append(d1); names.append(f'decay1{g}'); f.append(d2); names.append(f'decay2{g}')
    def dens(arr, gi):
        _, a, b = G[gi]; return np.log10(arr[:, a:b].sum(1) / (edges[b] - edges[a]) + EPS)
    for an, arr in (('inc', incf), ('l1', l1), ('l2', l2)):
        f.append(dens(arr, 3) - dens(arr, 2)); names.append(f'slopeHN_{an}')
        f.append(dens(arr, 2) - dens(arr, 1)); names.append(f'slopeNM_{an}')
        f.append(dens(arr, 1) - dens(arr, 0)); names.append(f'slopeML_{an}')
    f.append(dec['1H'] - dec['1N']); names.append('dHN1')
    f.append(dec['2H'] - dec['2N']); names.append('dHN2')
    f.append(dec['1H'] - dec['1M']); names.append('dHM1')
    return np.clip(np.stack(f, 1), -8, 8), names

F, names = features(pre, post, l1, l2)
targets = {
    'low':   np.array([bool(s & {36, 45}) for s in labels]),
    'snare': np.array([38 in s for s in labels]),
    'hat':   np.array([bool(s & {42, 46, 49}) for s in labels]),
}
tr = np.isin(split, ['wave_tune', 'real_tune', 'synth'])
SW = float(sys.argv[1]) if len(sys.argv) > 1 else 30.0
LAM = float(sys.argv[2]) if len(sys.argv) > 2 else 1e-2
w = np.where(split == 'real_tune', 4.0, np.where(split == 'synth', SW, 1.0))
mu = F[tr].mean(0); sd = F[tr].std(0) + 1e-6
Z = (F - mu) / sd

SWH = float(sys.argv[3]) if len(sys.argv) > 3 and not sys.argv[3].startswith('--') else SW
w_by = {'low': w, 'snare': w, 'hat': np.where(split == 'synth', SWH, w)}
def fit(y, iters=4000, lr=0.5, w=w):
    wv = np.zeros(Z.shape[1]); b = 0.0
    for _ in range(iters):
        p = 1 / (1 + np.exp(-(Z[tr] @ wv + b)))
        g = (p - y[tr]) * w[tr]
        wv -= lr * (Z[tr].T @ g / w[tr].sum() + LAM * wv); b -= lr * g.sum() / w[tr].sum()
    return wv, b

if '--mlp' in sys.argv:
    H = int(sys.argv[sys.argv.index('--mlp') + 1])
    Y = np.stack([targets[k] for k in ('low', 'snare', 'hat')], 1).astype(float)
    rng = np.random.default_rng(1)
    W1 = rng.normal(0, 0.3, (Z.shape[1], H)); b1 = np.zeros(H); W2 = rng.normal(0, 0.3, (H, 3)); b2 = np.zeros(3)
    params = [W1, b1, W2, b2]; m = [np.zeros_like(p) for p in params]; v = [np.zeros_like(p) for p in params]
    Zt, Yt, wt = Z[tr], Y[tr], w[tr] / w[tr].mean()
    for it in range(1, 3001):
        h = np.tanh(Zt @ W1 + b1); o = 1 / (1 + np.exp(-(h @ W2 + b2)))
        go = (o - Yt) * wt[:, None] / len(Zt)
        gW2 = h.T @ go + LAM * W2; gb2 = go.sum(0)
        gh = go @ W2.T * (1 - h * h); gW1 = Zt.T @ gh + LAM * W1; gb1 = gh.sum(0)
        for k, (p, g) in enumerate(zip(params, [gW1, gb1, gW2, gb2])):
            m[k] = 0.9 * m[k] + 0.1 * g; v[k] = 0.999 * v[k] + 0.001 * g * g
            p -= 0.01 * (m[k] / (1 - 0.9 ** it)) / (np.sqrt(v[k] / (1 - 0.999 ** it)) + 1e-8)
    P = 1 / (1 + np.exp(-(np.tanh(Z @ W1 + b1) @ W2 + b2)))
    for d, nm in enumerate(('low', 'snare', 'hat')):
        y = Y[:, d] > 0.5
        for sp in ('real_tune', 'wave_tune', 'synth', 'real_val'):
            s = (split == sp) & (sal >= 1.0); dd = P[s, d] > 0.5
            tp = (dd & y[s]).sum(); fp = (dd & ~y[s]).sum(); fn = (~dd & y[s]).sum()
            print(f"MLP {nm:5s} {sp:9s} P={tp/max(1,tp+fp):.3f} R={tp/max(1,tp+fn):.3f}")
    sys.exit(0)

out = []
probs = {}
for nm, y in targets.items():
    wv, b = fit(y, w=w_by[nm])
    p = 1 / (1 + np.exp(-(Z @ wv + b)))
    probs[nm] = p
    for sp in ('real_tune', 'wave_tune', 'synth', 'real_val'):
        s = (split == sp) & (sal >= 1.0); d = p[s] > 0.5
        tp = (d & y[s]).sum(); fp = (d & ~y[s]).sum(); fn = (~d & y[s]).sum()
        print(f"{nm:5s} {sp:9s} P={tp/max(1,tp+fp):.3f} R={tp/max(1,tp+fn):.3f}")
    # fold the standardisation into the weights
    wr = wv / sd; br = b - (wv * mu / sd).sum()
    out.append((nm, wr, br))

if '--hatsnare' in sys.argv:
    pS, pH = probs['snare'], probs['hat']
    for sp in ('real_tune', 'real_val', 'wave_tune', 'synth'):
        for lab, cond in (('snare+hat', lambda s: 38 in s and bool(s & {42, 46, 49})), ('snare only', lambda s: 38 in s and not (s & {42, 46, 49}))):
            idx = np.array([i for i in range(len(labels)) if split[i] == sp and sal[i] >= 1 and cond(labels[i]) and pS[i] >= 0.5])
            if len(idx) == 0: continue
            print(f"{sp:9s} {lab:10s} n={len(idx):4d} pHat>=0.5: {np.mean(pH[idx] >= .5):.2f}  >=0.7: {np.mean(pH[idx] >= .7):.2f}  >=0.8: {np.mean(pH[idx] >= .8):.2f}")

if '--write' in sys.argv:
    with open(ROOT + "/core/src/dsp/DrumModel.h", "w") as fh:
        fh.write("// HumScribe engine - per-onset drum detectors (generated; see DrumFeatures.h for the features).\n")
        fh.write("//\n// Three logistic detectors over spectral-shape, rise and decay features of each onset:\n")
        fh.write("// low drum (kick / tom), snare, hat family (closed / open hat, cymbal). Trained only on the tuning\n")
        fh.write("// split of docs/briefs/dsp-fix1.md: IDMT-SMT-Drums WaveDrum (70 sampled kits), RealDrum01_00..06\n")
        fh.write("// and the synthetic test kit. RealDrum01_07..13 is held out for validation.\n")
        fh.write("// Feature order:\n")
        for i in range(0, len(names), 8):
            fh.write("//   " + ", ".join(names[i:i+8]) + "\n")
        fh.write("#pragma once\n\nnamespace hs\n{\nnamespace dsp\n{\n\n")
        fh.write(f"constexpr int kDrumModelFeatures = {len(names)};\n\n")
        for nm, wr, br in out:
            fh.write(f"constexpr double kDrumModel_{nm}_bias = {br:.6g};\n")
            fh.write(f"constexpr double kDrumModel_{nm}[kDrumModelFeatures] = {{\n")
            for i in range(0, len(wr), 6):
                fh.write("    " + ", ".join(f"{v:.6g}" for v in wr[i:i+6]) + ",\n")
            fh.write("};\n\n")
        fh.write("} // namespace dsp\n} // namespace hs\n")
    print("wrote DrumModel.h")
