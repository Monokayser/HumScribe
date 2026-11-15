# Development log

## 2026-11-15

**Phase 1 — reference video.** Read the full auto-caption track and eleven frames of
<https://www.youtube.com/shorts/M2GHiD0HtUo> (noteGRABBER2 in FL Studio) and the product
site. Requirements written to `docs/01-reference-video-analysis.md`.

**Phase 2 — skills and research.** No relevant skills on the account or in the plugin
directory; community JUCE skills evaluated and not installed (unvetted, pre-JUCE-9). Stack
chosen: JUCE 9.0.5, VST3 + Standalone, pYIN for voice, Basic Pitch (ONNX Runtime 1.32) for
polyphonic, band-wise onset + rule classifier for drums. See `docs/02-research-and-skills.md`.

**Environment findings.** MSVC Build Tools 2022 present; CMake only inside Build Tools; no
DAW installed (FL Studio ASIO driver only); Inno Setup absent.

**Phase 3 — architecture.** Two-stage engine (analyse once, decode on every knob move),
JUCE-free `hs_core`, frozen contracts in `core/include/hs` and `plugin/Source/PluginProcessor.h`.
See `docs/03-architecture.md`.

**Skeleton.** Dependencies fetched by `scripts/fetch-deps.ps1` (model checksum verified).
Lead-owned code written: resampler, MIDI file writer/reader, note ops, engine facade, CLI,
test harness with synthetic hum/piano/drum generators, parameters, note document.
`hs_tests_core`: 10 tests. First run found a half/double-tempo error in
`estimateTempoFromNotes` (90 BPM pattern reported as 180); the tempo prior was tightened
and documented as an inherent ambiguity.

## Task checklist

- [x] Reference video analysis
- [x] Skill discovery and research report
- [x] Architecture and frozen contracts
- [x] Build skeleton compiles (engine + tests)
- [ ] Voice engine (pYIN) with accuracy tests
- [ ] Drum engine with accuracy tests
- [ ] Basic Pitch inference with Python parity test
- [ ] Processor: capture, import, analysis thread, playback, state, export
- [ ] Editor: workflow buttons, modes, waveform, piano roll, advanced panel, setup guide
- [ ] Integration build: VST3 + Standalone
- [ ] pluginval
- [ ] Independent QA pass and fix cycle
- [ ] Profiling and optimisation
- [ ] Installer and checksums
- [ ] User manual, install guide, build instructions, reports, release notes
