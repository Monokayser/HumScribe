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

**Agent interruptions.** The first four implementation agents (on Fable 5.2) were stopped
twice by account usage limits, first the 5-hour limit and then the Fable weekly limit,
before saving more than the AI agent's Python reference script and data. That work was merged.
Agent briefs were moved into `docs/briefs/` and a commit-early rule was added. The session
switched to Opus 5.5 and all four agents were restarted on it.

**Installer.** Inno Setup 6.7.3 downloaded with its SHA-256 and Authenticode signature
checked, then installed in portable mode under `tools\innosetup`, which is git-ignored.
`installer\HumScribe.iss`: VST3 always installed, standalone optional, a VST3 folder page,
"all users" (admin) or "me only" (no admin) install, and %APPDATA% settings kept on uninstall.
Verified with a placeholder build: a silent per-user install placed the bundle,
`onnxruntime.dll`, the app and the docs; a silent uninstall removed them and the registry key,
and a marker file in `%APPDATA%\HumScribe` survived. Fixed one ISPP error, where a line that
began with `#13#10` was parsed as a directive.

**Runtime dependencies.** The plugin links the C runtime statically and imports only
system DLLs, but `onnxruntime.dll` imports MSVCP140, MSVCP140_1, VCRUNTIME140 and
VCRUNTIME140_1. Packaging therefore places app-local copies of these four DLLs next to it.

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
- [x] Installer script, packaging script, CI workflow (verified with placeholder build)
- [ ] Installer built from the release build, with checksums
- [ ] User manual, install guide, build instructions, reports, release notes
