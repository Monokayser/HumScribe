# Brief — DSP accuracy fixes after QA pass 1

Independent QA measured the voice and drum engines on **real recordings** and found them much
weaker than the synthetic tests suggested. Read `docs/qa/QA-Report-pass1.md` sections 3 (defect
table), 5.1 and 5.2 first, then `docs/AGENT_BRIEF.md` for environment and rules.

Real data is already downloaded (do not download more): `H:\FL STUDIO PLUGIN\qa_data\`
(`csd/` Choral Singing Dataset, `idmt_smt_drums/`, `maestro/`). Set the environment variable
`HS_QA_DATA=H:\FL STUDIO PLUGIN\qa_data` so `hs_tests_qa` finds it. `tests/qa/qa_real_recordings.cpp`
contains QA's loaders and the evaluation; reuse its code.

## You own
`core/src/dsp/**`, `tests/dsp/**`, and new files `tests/qa/dsp_*.cpp`. Do **not** edit QA's
existing files (`tests/qa/qa_*.cpp`) or anything else.

## Goals (in priority order)
1. **QA-001 — drum classification on real kits** (IDMT-SMT-Drums RealDrum + WaveDrum). Today
   hits are found (onset F1 0.97) but most are labelled snare; hi-hat recall 5 %. The current
   classifier was tuned to an 808/909-style synthetic kit. Rework the features/decision so real
   acoustic kick, snare and hi-hat separate. Target: kit-class F1 ≥ 0.80 on RealDrum,
   hi-hat recall ≥ 0.80, with the synthetic `tests/dsp` drum tests still passing (adjust a
   synthetic test only if it encoded an 808-specific assumption, and say so).
2. **QA-004 — drum Sensitivity** must visibly change results on real recordings (keeps weaker
   hits / ghost notes as it rises, drops them as it falls; monotonic hit count).
3. **Voice on real singing** (CSD, 8 solo singers): mean F1 0.56 at defaults. Dominant errors:
   legato note changes merged (321 misses, worst on bass voices), held notes split into
   fragments (190), ±1 semitone errors from intonation (177). Improve segmentation: pitch-change
   detection without level dips (stable-pitch plateaus), stronger fragment absorption, and
   pitch rounding that is robust to per-note intonation drift. Target mean F1 ≥ 0.70 at the
   ±50 ms metric (≥ 0.80 at ±100 ms), no regression on the synthetic voice tests, no new
   octave errors, and **no notes on silence/noise**. Re-check the plugin default settings: if a
   different default `smoothing` / shortest-note is clearly better on real data, report the
   values (parameter defaults are lead-owned; do not change `Parameters.cpp`).
4. **QA-009 — cancellation** of `analyzeVoice` / `analyzeDrums` within ~50 ms even at 192 kHz
   on 600 s clips (QA's `qa_cancel_latency_600s_192k` reports these numbers).

## Avoid over-fitting (required)
Split each dataset: tune on one part, report on the other, and report both numbers.
* CSD: tune on *El Rossinyol* (ER) singers, validate on *Niño Dios* (ND), or the reverse.
* IDMT: tune on WaveDrum + half the RealDrum kits, validate on the other RealDrum kits.
Prefer general signal properties (spectral shape, decay, band ratios, pitch stability) over
dataset-specific constants. Keep decode times within the existing budgets (< 10 ms for 30 s).

## Finish
Commit `WIP:` after each improvement that passes tests (usage limits may stop you).
Final report (≤ 400 words): before/after tables on tuning and validation splits for drums and
voice, cancel latencies, synthetic test status (real test-output tails), recommended plugin
defaults, remaining weaknesses, branch and worktree path.
