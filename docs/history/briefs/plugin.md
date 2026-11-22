# Brief — Plugin & DAW Integration engineer

Implement the real `HumScribeProcessor` (JUCE 9.0.5, VST3 + Standalone, FL Studio is the
priority host): audio capture, file import, background analysis, instant re-detection,
playback/preview, MIDI output, MIDI export, state persistence — behind a frozen header, with
headless tests and a pluginval run.

## Read first
1. `docs/history/AGENT_BRIEF.md` — environment, build commands, rules, how to finish.
2. `docs/developer/Architecture.md` (threads, two-stage engine, failure containment); section 4 of `docs/design/Reference-Video-Analysis.md` (R1–R15).
3. **Contract:** `plugin/Source/PluginProcessor.h` — every public method and comment is a requirement. Also `Parameters.h/.cpp`, `NoteDocument.h/.cpp`. Frozen.
4. Engine API: `core/include/hs/Engine.h`, `Analysis.h`, `Settings.h`, `NoteOps.h`, `MidiFile.h`, `Types.h`.
5. `plugin/CMakeLists.txt` (model embedded as `HumScribeData::nmp_onnx` / `nmp_onnxSize`, header `HumScribeData.h`; `HS_ORT_RUNTIME_NAME` is the ONNX Runtime file copied next to each built binary) and `tests/plugin/test_processor_smoke.cpp`.

## You own (exclusive write)
`plugin/Source/PluginProcessor.cpp` (replace the placeholder; keep `createPluginFilter()`), `plugin/Source/engine/**`, `tests/plugin/**`. The editor is written by someone else against the same header.

**Engines may be placeholders in your checkout** (check `core/src/dsp/Voice.cpp`): then `hs::Engine::analyze` returns `ok` with no notes for Voice/Drums and an error for Instrument. Build for the real engines; test plumbing with notes you put in the document; write true end-to-end tests that detect a placeholder engine at run time and print `SKIPPED (placeholder engine)`.

## Behaviour
**Buses / audio:** mono or stereo, in = out. Output = input when `monitor` is on (default on as a plugin; as Standalone default it to off on first construction to avoid feedback, without breaking saved state), plus clip playback and the preview synth. Zero latency. Any block size (1 … 8192, varying), 8–192 kHz, repeated `prepareToPlay`, `processBlock` before any UI, bypass.

**Capture (real-time safe):** `startRecording()` begins a mono take (channels averaged) with no allocation, lock or blocking on the audio thread. Memory proportional to take length (do not preallocate five minutes; e.g. lock-free FIFO drained by a background thread into a growing buffer that also maintains waveform peaks). Auto-stop at `kMaxRecordSeconds` with a status message. A take under ~0.3 s leaves the state `Empty` with a helpful message. Input peak with smooth decay, clip flag, "has seen signal". The clip keeps its own sample rate; playback stays correct if the host rate changes.

**Import:** `juce::AudioFormatManager` (`registerBasicFormats`), mono mix-down, reject > `kMaxImportSeconds`, unreadable or empty files with plain-language reasons (also set as the status message). Unicode paths.

**Analysis:** one background thread runs `hs::Engine::analyze` with `getEngineMode()` (Import follows `importContent`: Polyphonic→Instrument, Melody→Voice, Drums→Drums). Progress/state via atomics; result delivered on the message thread; prompt `cancelAnalysis()`; recording, loading, clearing or destroying the processor during analysis must be safe. Configure the AI runtime with the ONNX Runtime library **next to this plugin binary** (`juce::File::currentExecutableFile` resolves to the plugin module on Windows — verify in JUCE source) and the embedded model. `checkAiAsync()` / `getAiStatus()` never block the message thread. Engine errors become plain-language status messages; session returns to `HasAudio`.

**Notes pipeline:** `Engine::decode` with settings from parameters (`sensitivity` → all engines, `minNoteMs`, `smoothing`, `splitRepeated`, `monophonic`); for pitched material octave shift → scale snap; quantize when not Off (effective tempo) → `document.setNotes (notes, engineMode, "Detect notes")`. `HasNotes` even with zero notes, with a message saying what to try.
**Instant re-detect:** when a detection/correction parameter changes and an analysis exists, re-run decode + post-processing (coalesced to ≤ one per ~30 ms). A continuous knob drag = **one** undo step (document gesture API).
**Tempo:** detected (fallback `hs::estimateTempoFromNotes`); host tempo read on the audio thread; `getEffectiveTempo()`, `quantizeNotes()`, `getGridSeconds()` per the header.

**Playback:** internal transport independent of the host's: clip (if `playAudio`) + document notes through a built-in preview synth (if `playNotes`, `previewLevel`) + the same notes as sample-accurate MIDI on/off on the MIDI output (drums channel 10, others channel 1). Edits during playback picked up without glitches or stuck notes; stop / seek / end / `releaseResources` send note-offs. Synth: small fixed-voice polyphonic, pleasant neutral tone for pitched notes, simple synthesized drums for GM drum notes, no audio-thread allocation, click-free. `auditionNote()` plays immediately. No playback while recording.

**Export:** `exportMidi`, `createTempMidiFile` via `hs::writeMidiFile` at the effective tempo (drums channel index 9). Temp files in a HumScribe folder in the system temp directory, readable name, old ones cleaned. Clear failure when there are no notes or the destination is not writable.

**State:** parameters + notes (`NoteDocument::toValueTree`) + kind + detected tempo + version; tolerate garbage/truncated/other-version data; restored notes ⇒ `HasNotes`. Per-user settings (`isFirstRun`, UI preferences) in a `juce::PropertiesFile` under the user application-data `HumScribe` folder, safe with several instances.

**Status messages:** short, plain, actionable; `serial` increments; `sendChangeMessage` per the header.

## Tests (`tests/plugin/*.cpp`, headless)
Record a synthetic signal through `processBlock` at several block sizes / rates and verify the clip sample-accurately; auto-stop (use an internal test hook, not five real minutes; no contract change); too-short take; waveform peaks; import of WAVs you generate (mono/stereo, 16-bit/float, 44.1k/96k, Unicode name) and rejections (missing, garbage, over-long); state round trip and hostile state data; export → `hs::parseMidiFile` → compare (one tick, pitch, velocity, drum channel); playback renders audio and ordered MIDI pairs with no stuck notes after stop; `monitor` on/off; start/cancel analysis races and destroy mid-analysis; re-detect coalescing = one undo step; empty-input message; a stress test of thousands of random-size blocks while the message thread toggles recording/playback/analysis. `HS_METRIC` for `processBlock` cost per 512-sample block idle / recording / playing 16 notes.

## Validation
Build `HumScribe_VST3` and `HumScribe_Standalone` (Release); run **pluginval** on the `.vst3` at strictness 10, in-process, with a timeout. Fix what it finds in your code; report the exact command and its final lines.

## Deliverable
Committed code and the final report: what is implemented, real test output tail, pluginval result, `processBlock` cost, real-time-safety caveats, limitations, contract-change requests.
