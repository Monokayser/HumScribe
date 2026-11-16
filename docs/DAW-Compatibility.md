# DAW compatibility report

**Bottom line: no DAW has been tested.** No DAW is installed on the build machine. Only an
"FL Studio ASIO" driver is present, not FL Studio itself. HumScribe has been validated with the
industry-standard host simulator and as a standalone app. Everything below says which of those
two is the case.

## What was verified

| Check | Tool | Result |
|---|---|---|
| VST3 loads, scans and passes host-behaviour tests at the strictest level (10): parameters, state save/restore, editor open/close while processing, automation, fuzzed parameters, buses, sample rates 44.1–192 kHz, block sizes 1–8192, threading | Tracktion **pluginval 1.0.4**, `--strictness-level 10` | **SUCCESS** on the built bundle (2026-11-16), and on the installed bundle in QA pass 1 |
| Steinberg's own `validator` | — | Not run (not shipped with JUCE; no SDK validator binary on this machine) |
| Mono and stereo buses, MIDI output, no latency, bypass releases notes | `HumScribeProcessorTests` | Pass |
| Project state restore, including damaged or hostile data | `HumScribeProcessorTests`, QA tests | Pass |
| Standalone app starts, shows its window, records from the default input, closes cleanly | Manual and QA | Pass (window after about 4.5 s, exit code 0) |
| Install / uninstall (per user) | QA pass 1, lead | Pass |

## Target hosts (untested)

| Host | Format | Expected integration | Status |
|---|---|---|---|
| **FL Studio 21/2024/2025** (Windows) | VST3 effect on a Mixer insert | Audio from the mixer track's input; drag MIDI from **Export MIDI** onto the Playlist, a Channel's piano roll or the Channel rack; or save a `.mid` file and drag it in from Explorer | **Untested** |
| Ableton Live 11/12 | VST3 audio effect | Audio track input, monitoring *In*; drag into a MIDI clip slot | Untested |
| Cubase / Nuendo 12+ | VST3 insert | Audio track; drag MIDI onto a MIDI or instrument track | Untested |
| REAPER 6/7 | VST3 FX | Audio track; drag MIDI into the arrange view | Untested |
| Studio One, Bitwig, Reason 12+ | VST3 | Same pattern | Untested |
| Logic Pro / GarageBand | AU (macOS build) | — | **Not built or tested** (macOS) |
| Pro Tools | AAX | — | **Not supported** (AAX not built) |

## Known integration notes and risks

* **MIDI output routing:** HumScribe sends its preview notes as MIDI from an audio effect. Some
  hosts ignore MIDI from audio-effect plugins. The built-in preview synth, MIDI file export and
  drag-and-drop work in every case, so nothing depends on host MIDI routing.
* **Drag-and-drop** uses the OS file drag (a temporary `.mid` file in `%TEMP%\HumScribe`). Every
  host above accepts dropped MIDI files from Explorer, so it should work. It has not been tried.
* **ONNX Runtime inside a host:** the AI engine loads `onnxruntime.dll` by absolute path from the
  plugin folder and checks that it got the file it asked for. Windows' own copy in System32 (1.17)
  is detected and rejected with a clear message. Another plugin that loaded a different ORT
  version first is handled the same way. If the AI engine still cannot start, Voice and Drums
  are unaffected.
* **VC++ runtime:** the plugin itself links the C runtime statically. ONNX Runtime's runtime DLLs
  ship next to it. A host that already loaded an *older* `msvcp140.dll` could in principle clash.
  This has not been observed and has not been tested.
* **FL Studio specifics to check first:** plugin scanning ("Find installed plugins"), Smart Disable
  (could stop processing while recording; turn it off for HumScribe if recording stops), the
  wrapper's "Process inputs"/buffering options, and dragging the Export MIDI button onto the
  Playlist.

## FL Studio test checklist (for the first manual run)

1. Install; *Options → Manage plugins → Find installed plugins*; HumScribe appears under Effects.
2. Insert on a Mixer track with a microphone input; meter moves; Record → Stop → Analyze.
3. Edit notes; Space plays them; the built-in preview is audible.
4. Drag **Export MIDI** onto the Playlist and onto a Channel's piano roll; notes land at the right tempo.
5. Save the project, close FL Studio, reopen: settings and notes are restored.
6. Change the sample rate / buffer size while the plugin is open; no crash, recording still correct.
7. Play the project with several instances; CPU stays low; no dropouts.
8. Remove the plugin and uninstall; FL Studio still starts cleanly.
