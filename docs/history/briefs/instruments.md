# Brief — Preview instruments (audio DSP)

HumScribe's built-in preview synth plays the detected notes. The user wants to choose the sound:
**Acoustic Piano (realistic), Soft Piano, Guitar, Violin, Flute, Harmonium** (`plugin/Source/engine/Instruments.h`).
Read `docs/history/AGENT_BRIEF.md` first (environment, build, rules, commit-early, honesty).

## You own
`plugin/Source/engine/PreviewSynth.h/.cpp` (keep the public API; you may add private members and
helpers), new files under `plugin/Source/engine/instruments/**`, `plugin/Resources/samples/**`, and new
tests `tests/plugin/test_instruments*.cpp`. Do not edit other files. `Instruments.h` is frozen.

Already done by the lead: `PreviewSynth::setInstrument (int)` is declared (placeholder body at the end of
`PreviewSynth.cpp`); the processor will call it from the audio thread with the `instrument` parameter
(index into `humscribe::Instrument`). Drum notes (`drum == true`) keep using the existing drum synthesis.
Any file you put in `plugin/Resources/samples/` (except README/LICENSE/.md/.txt) is embedded with JUCE binary
data (`HumScribeData.h`, namespace `HumScribeData`, `getNamedResource` / `namedResourceList`); re-run CMake
configure after adding files.

## Requirements
* **Acoustic Piano must sound realistic → use real recorded samples.** Use a freely redistributable piano
  sample set: prefer CC0 / public domain (e.g. FreePats "Upright Piano KW", CC0) or CC-BY (e.g. Salamander
  Grand Piano by Alexander Holm, CC-BY 3.0). Download only from the official source; check the licence text;
  record source URL, licence and attribution in `plugin/Resources/samples/README.md` (and give the lead the
  exact notice text for THIRD-PARTY-NOTICES in your report). **Embedded size budget ≤ 8 MB**: pick a subset
  (e.g. every minor third, 2 velocity layers), mono or stereo, trimmed, compressed (FLAC or Ogg Vorbis — JUCE
  decodes both). Decode into memory in `prepare()` or lazily off the audio thread (never decode/allocate on
  the audio thread). Pitch-shift between sampled notes with good interpolation; release with a natural fade;
  velocity → layer + gain. If no acceptable sample set can be obtained, say so and build the best modelled
  piano instead — do not pretend.
* **Guitar**: plucked string (e.g. extended Karplus-Strong with body resonance, pick-position comb, slight
  detune), natural decay and release damping.
* **Violin**: bowed tone (e.g. band-limited sawtooth / waveguide with body formant filters, delayed vibrato,
  bow noise, soft attack), sustains while the note is held.
* **Flute**: breathy sine-dominant tone with air noise, soft attack, gentle delayed vibrato.
* **Harmonium**: reed organ — bright, slightly detuned reed pair, bellows swell, sustains while held.
* **Soft Piano**: keep the current additive tone exactly (existing behaviour, regression-safe).
* All voices: polyphony stays within `kNumVoices` (24); no allocation, locks or file I/O on the audio thread;
  click-free starts/ends; sensible loudness matching between instruments (RMS within ~3 dB at the same
  velocity); band-limited (no audible aliasing at 44.1–192 kHz); CPU: 16 simultaneous voices of the most
  expensive instrument well under 20 % of a 512-sample block at 48 kHz on this machine (measure).
* `setInstrument` mid-playback: sounding notes finish with their own instrument, new notes use the new one.

## Tests (`tests/plugin/test_instruments*.cpp`, harness `hs_test.h`; executable `HumScribeProcessorTests`)
Render each instrument: non-silent, no NaN/Inf, peak < 1.0, pitch accuracy (fundamental within ±10 cents for
A3, C5, G6 where the instrument's range allows), clean release (silence within a reasonable time after
noteOff), loudness match, CPU metric (`HS_METRIC`), setInstrument while sounding, sample rates 44.1/48/96 k.
The existing processor tests must still pass.

## Finish
Commit `WIP:` milestones (usage limits can stop you). Final report ≤ 300 words: what each instrument uses,
sample source/licence/size, measured CPU and loudness, test output tail, THIRD-PARTY notice text,
limitations, branch and worktree path.
