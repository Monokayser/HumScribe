# Phase 3 — Architecture

## 1. Layout

```
core/                 hs_core static library — the transcription engine
  include/hs/         public API (the contract; change only via the lead)
  src/dsp/            pYIN, voice segmentation, drum engine, tempo        [DSP agent]
  src/ai/             ONNX Runtime loader, Basic Pitch, polyphonic decode [AI agent]
  src/midi/, util/    MIDI file, note ops, resampler, Engine facade       [lead]
plugin/Source/        JUCE plugin
  PluginProcessor.*   capture, analysis thread, playback, state, export   [Plugin agent]
  Parameters.*, NoteDocument.*   shared contract                          [lead]
  PluginEditor.*, ui/ editor, piano roll, waveform, setup guide           [UI agent]
tools/hs_cli/         wav -> mid command line tool (tests, benchmarks)
tests/harness/        dependency-free test harness + synthetic signals with ground truth
tests/core|dsp|ai/    one test executable per ownership area
installer/            Inno Setup script                                   [lead]
.github/workflows/    CI
docs/                 this documentation
```

`hs_core` knows nothing about JUCE or any DAW. The plugin, the CLI and the tests are three
independent consumers of the same API.

## 2. Components requested in the brief → where they live

| # | Component | Implementation |
|---|---|---|
| 1 | Audio Capture Engine | `HumScribeProcessor::processBlock` → preallocated mono buffer, atomic write index |
| 2 | Audio Preprocessing | `hs::resample` (Kaiser sinc), DC/level handling inside each analyser |
| 3 | Voice/Humming Transcription | `hs::analyzeVoice` (pYIN) + `hs::decodeVoice` |
| 4 | Drum Detection | `hs::analyzeDrums` + `hs::decodeDrums` |
| 5 | General Audio-to-MIDI | `hs::BasicPitchModel` + `hs::decodePoly` |
| 6 | AI Inference | ONNX Runtime opened dynamically inside `core/src/ai` |
| 7 | MIDI Generation | `hs::buildMidiFile` / `writeMidiFile`, `hs::quantize`, `snapToScale`, … |
| 8 | Piano Roll & Visualization | `plugin/Source/ui` |
| 9 | DAW Integration | JUCE VST3/AU/Standalone wrappers, host tempo, MIDI out, drag-and-drop |
| 10 | Configuration & Presets | `AudioProcessorValueTreeState` (project/preset state) + per-user settings file |

## 3. The two-stage engine

```
audio ──analyze (seconds, background thread)──▶ hs::Analysis ──decode (ms)──▶ notes
                                                     ▲                          │
                                      kept by the processor            post-processing:
                                                     │                 octave → scale → quantize
                                   any detection knob moves ───────────────────┘
```

* `Analysis` holds frame-wise evidence, not decisions: pitch/voicing/level/onset tracks
  (voice), scored hits (drums), note/onset posteriorgrams (polyphonic).
* `Engine::decode(analysis, settings)` is pure and cheap, so Sensitivity, Shortest note,
  Smoothing etc. update the piano roll while the knob is moving — the behaviour the reference
  video shows — without touching the audio again.
* A re-detect replaces the document as **one undo step**, so manual edits are never lost
  irrecoverably.

## 4. Threads

| Thread | Does | Never does |
|---|---|---|
| Audio | copy input into the capture buffer, meter, mix clip playback + preview synth, emit MIDI | allocate, lock, log, touch the document |
| Analysis (1 background thread) | `Engine::analyze`, progress via atomics | touch UI or document directly |
| Message | UI, document edits, re-decode, file import/export, state save/load | block on analysis |

Hand-offs: capture buffer is preallocated for the maximum take and only its atomic length
changes; the audio thread receives the playback note list through a try-lock'd pointer swap
(if the lock is busy for one block it keeps the previous list); analysis results arrive on
the message thread via `AsyncUpdater`.

## 5. Plugin contract (summary — see `PluginProcessor.h`)

`SessionState`: Empty → Recording → HasAudio → Analyzing → HasNotes.
The editor never reaches into engine internals; it uses the processor's public methods,
the `apvts` parameters (`Parameters.h`) and the `NoteDocument` (`NoteDocument.h`, snapshot
undo, drag gestures as single undo steps).

State saved in the project: all parameters, notes, detected tempo. Recorded audio is not
saved in v1 (documented limitation); per-user preferences (first-run flag, window size) go
to `%APPDATA%/HumScribe`.

## 6. Failure containment

* ONNX Runtime missing/incompatible → Instrument mode reports a plain-language error; Voice
  and Drums are unaffected (they do not use it).
* Out of memory / exception in analysis → caught in `Engine::analyze`, surfaced as a status message.
* Unsupported or over-long file → rejected before decoding with the reason.
* No input signal while recording → the UI says so instead of producing an empty result.

## 7. Parallel work plan

| Agent | Owns (exclusive write) | Verifies with |
|---|---|---|
| Lead | `core/include`, `core/src/{midi,util,Engine.cpp}`, `Parameters.*`, `NoteDocument.*`, `PluginProcessor.h`, CMake, CI, installer, docs, integration | `hs_tests_core` |
| DSP & Audio | `core/src/dsp/**`, `tests/dsp/**` | `hs_tests_dsp` accuracy metrics on synthetic voice and drums |
| AI & Transcription | `core/src/ai/**`, `tests/ai/**`, `tools/python/**` | `hs_tests_ai`, comparison against Python onnxruntime |
| Plugin & DAW | `plugin/Source/PluginProcessor.cpp`, `plugin/Source/engine/**`, `tests/plugin/**` | headless processor tests, pluginval |
| UI/UX | `plugin/Source/PluginEditor.*`, `plugin/Source/ui/**` | offscreen snapshot renders |
| Independent QA | read-only on source; writes `docs/qa/**` and new tests | everything above + installed build |

Each implementation agent works in its own git worktree on its own branch; the lead merges
into `main`. Shared headers are frozen; an agent that needs a contract change reports it
instead of editing.

## 8. Milestones

1. Skeleton builds; contracts frozen. ✔
2. Engines pass accuracy gates on synthetic data (voice F1, drum F1, polyphonic parity with Python).
3. Plugin end-to-end: record/import → analyse → edit → export, VST3 + Standalone.
4. pluginval passes at strictness 10; independent QA pass; fix cycle.
5. Profiling and optimisation with before/after numbers.
6. Installer, checksums, documentation, release notes.

## 9. Main risks

| Risk | Mitigation |
|---|---|
| FL Studio not installed here | pluginval + standalone now; FL test checklist in the QA report; nothing claimed untested |
| Real humming differs from synthetic test audio | Test signals include vibrato, scoops, breath noise, detune; limits documented; a real-recording test slot is left open |
| ONNX Runtime DLL clashes inside hosts | Absolute-path dynamic load, API-version check, graceful fallback |
| JUCE 9 API drift from older knowledge | Agents consult `third_party/JUCE` sources; avoid the changed message-box APIs |
| Drum classification is heuristic | Per-hit confidence, drum-lane editing, honest capability statement |
| macOS / AU / CLAP unbuildable here | CI job for macOS; CLAP deferred and documented |
