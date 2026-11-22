# Brief — DSP & Audio engineer

Implement the monophonic **voice/humming** transcription engine (the highest-priority feature
of the product), the **drum** transcription engine, and **tempo estimation**, with real
accuracy tests.

## Read first
1. `docs/history/AGENT_BRIEF.md` — environment, build commands, rules, how to finish.
2. `docs/developer/Architecture.md` — two-stage engine (expensive `analyze*` once, cheap `decode*` on every knob move).
3. Contracts you implement: `core/include/hs/Voice.h`, `Drums.h`, `Tempo.h`, plus `Types.h`, `Settings.h`, `Analysis.h`, `Resampler.h` (`hs::resample` already exists).
4. `tests/harness/hs_test.h`, `tests/harness/TestSignals.h` — test macros, synthetic generators with ground truth (`synthHum`, `synthDrums`, `synthPiano`), `matchNotes` (onset ±50 ms + exact pitch).

## You own (exclusive write)
`core/src/dsp/**` (replace the placeholder `Voice.cpp`, `Drums.cpp`, `Tempo.cpp`; add helpers such as FFT, pYIN, onset envelope) and `tests/dsp/**`. Nothing else.

## 1. Voice / humming: `analyzeVoice` + `decodeVoice`
Target user: an ordinary person humming, singing "la/da" or whistling into a laptop/USB mic.
Expect vibrato, pitch scoops into notes, drift, the whole take 20–40 cents sharp or flat,
breath and room noise, legato transitions, re-articulated repeated notes.

`analyzeVoice` (expensive, no user settings):
* Resample to a fixed analysis rate (e.g. 22.05 kHz) with `hs::resample`.
* Implement **pYIN**: YIN difference + cumulative-mean-normalised difference, multiple thresholds with a beta prior giving candidate pitches with probabilities, parabolic interpolation, then an HMM over (pitch bin × voiced/unvoiced) decoded with Viterbi. Range: low male humming (~E2, 82 Hz) up to high singing/whistling (at least ~1.5 kHz). ~10–12 ms hop.
* Fill `VoiceAnalysis`: `midiPitch` (fractional MIDI, 0 = none), `voicedProb`, `levelDb`, `onsetStrength` (e.g. log-compressed half-wave-rectified spectral flux, normalised so a clear attack ≈ 1), `frameRate`.
* Poll `ctx.cancelled()`, report progress, be deterministic.

`decodeVoice` (cheap, pure function of analysis + `VoiceSettings`):
* Segment into notes. This is where humming transcription usually fails, so think carefully: voicing gaps; pitch changes sustained beyond a hysteresis that depends on `smoothing` (±50 cent vibrato must not split or flip a note; a real semitone step must); scoops at note starts (use a robust statistic over the stable part, not the scoop); legato steps without a level dip; re-articulation of the same pitch when `splitRepeated` (onset strength / level dip); `minNoteMs` (merge fragments into neighbours where sensible); `mergeGapMs`.
* **Global tuning compensation**: estimate the performance's offset from 12-TET (e.g. circular statistics of fractional pitch) and remove it before rounding.
* `sensitivity` monotonic: higher accepts quieter and less confidently voiced material.
* Velocity from note level relative to the clip (musical range, not all 127). `confidence` from mean voicing probability.
* Never emit notes for silence, steady noise, or breath/clicks only.

Accuracy gates on `synthHum` (tests in `tests/dsp/`, numbers printed with `HS_METRIC`): several melodies (stepwise, leaps up to an octave, repeated notes, legato with no gaps, 16ths at ~120 BPM, low range ~MIDI 45–57 and high ~72–84) with default `HumOptions`, plus stress variants: vibrato 60 cents, detune ±40 cents, noise floor −30 dB, scoop 200 cents, sample rates 16k/44.1k/48k/96k. Target note F1 ≥ 0.90 on the default set, ≥ 0.80 on stress variants, zero octave errors on the default set, no notes on silence / noise-only. If a target is missed, do not weaken the test silently: report the number and the cause.

## 2. Drums: `analyzeDrums` + `decodeDrums`
Target input: an isolated drum loop, recorded kit / finger drumming, or beatboxing — not a full mix.
* Onset detection able to report **simultaneous hits of different classes** (kick+hat, snare+hat), e.g. band-wise spectral flux (low/mid/high) with adaptive thresholds and peak picking; refine onset time to a few ms.
* Classify each hit into `hs::DrumClass` using interpretable features (band energy ratios, centroid, decay time, tonalness, noisiness). Fill `scores` (sum to 1), `cls`, `confidence` (low when the top two are close — the UI flags these as uncertain), `strength` (0..1 relative to the strongest hit), `velocity` (monotonic with level, musically scaled).
* `decodeDrums`: General MIDI notes via `hs::drumClassToMidi`, fixed short length (~100 ms, shortened if the next same-class hit is closer), filter by `sensitivity` (monotonic) and `minGapMs`. `Note::confidence` = classification confidence.
* Gates on `synthDrums`: basic rock beat, four-on-the-floor with off-beat hats, a pattern with open hats and a crash, a tom fill, 16th hats at 140 BPM, a velocity ramp (monotonic velocities), 44.1k/48k. Target F1 ≥ 0.90 at ±30 ms on kick/snare/closed-hat patterns; report per-class confusion honestly for open hat / tom / cymbal. No hits on silence. The synthetic kit is 808/909-like: prefer ratios and relative measures over absolute constants so acoustic drums are not obviously broken.

## 3. Tempo: `estimateTempo`
Autocorrelation or comb filter of an onset envelope with a prior, 60–200 BPM, 0 when there is no confident pulse (silence, < ~3 s, free-time humming). Test on synthetic drum loops at 80, 100, 120, 128, 140, 160 BPM: within 1.5 %; count exact half/double separately and report them.

## 4. Robustness and performance (tests required)
* Empty view, 1 sample, 50 ms, silence, DC offset, full-scale clipping square, NaN/Inf samples (sanitise; never crash or hang), 8 kHz and 192 kHz, a 5-minute clip (report time).
* Cancellation returns within ~100 ms from every `analyze*`.
* `HS_METRIC`: × real time of `analyzeVoice`, `analyzeDrums`, `estimateTempo` on a 30 s clip; `decodeVoice` / `decodeDrums` in ms (target < 5 ms for 30 s). Machine: Ryzen 5 2400G. Target `analyzeVoice` ≥ 20× real time (FFT-based difference function if needed).

## Deliverable
Committed code and the final report from the brief: accuracy tables per test, speeds, specific
expected weaknesses on real recordings, contract-change requests, and the real tail of the
`hs_tests_dsp.exe` output.
