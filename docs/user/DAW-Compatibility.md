# DAW compatibility report

**Bottom line: no DAW has been tested.** No DAW is installed on the build machine. Only an
"FL Studio ASIO" driver is present, not FL Studio itself. HumScribe has been validated with the
industry-standard host simulator and as a standalone app. Everything below says which of those
two is the case.

## What was verified

| Check | Tool | Result |
|---|---|---|
| VST3 **and LV2** load, scan and pass host-behaviour tests at the strictest level (10): parameters, state save/restore, editor open/close while processing, automation, fuzzed parameters, buses, sample rates 44.1–192 kHz, block sizes 1–8192, threading | Tracktion **pluginval 1.0.4**, `--strictness-level 10` | **SUCCESS** on the built bundle (2026-11-16), and on the installed bundle in QA pass 1 |
| Steinberg's own `validator` | — | Not run (not shipped with JUCE; no SDK validator binary on this machine) |
| Mono and stereo buses, MIDI output, no latency, bypass releases notes | `HumScribeProcessorTests` | Pass |
| Project state restore, including damaged or hostile data | `HumScribeProcessorTests`, QA tests | Pass |
| Standalone app starts, shows its window, records from the default input, closes cleanly | Manual and QA | Pass (window after about 4.5 s, exit code 0) |
| Install / uninstall (per user) | QA pass 1, lead | Pass |

## How HumScribe reaches each kind of software

| Kind of software | Use | Format |
|---|---|---|
| DAWs that load VST3 (nearly all current Windows DAWs) | Insert HumScribe on an audio track | **VST3** |
| DAWs that load LV2 | Insert HumScribe on an audio track | **LV2** |
| Software with no plugin support: notation programs (MuseScore, Sibelius, Dorico), music apps, older DAWs, hardware workflows | Run the **standalone app** (Start menu), then **Export MIDI** to a `.mid` file and import it | Standalone + Standard MIDI File |
| Hardware mixers and audio interfaces (Soundcraft, Behringer, Focusrite, ...) | Not plugin hosts. Connect the mixer or interface to the computer and pick it as the input of the DAW track (or of the standalone app) | — |

## Target hosts (untested in the host itself)

pluginval strictness 10 passes for both VST3 and LV2. A host-specific session has not been run for
any host below.

| Host | Format to use | How HumScribe fits |
|---|---|---|
| **FL Studio 20, 21, 2024, 2025** | VST3 | Mixer insert; drag MIDI to the Playlist or a Channel's piano roll |
| Ableton Live 11, 12 | VST3 | Audio track insert; drag into a MIDI clip slot |
| Cubase / Nuendo 12+ | VST3 | Audio track insert; drag onto a MIDI/instrument track |
| Studio One 5, 6, 7 | VST3 | Audio track insert; drag onto an instrument track |
| REAPER 6, 7 | VST3 (or LV2) | Track FX; drag into the arrange view |
| Bitwig Studio 4, 5 | VST3 | Audio track device; drag into a clip |
| Cakewalk / Sonar | VST3 | Audio track FX; drag onto a MIDI track |
| Reason 12+ (rack plugin) | VST3 | Audio effect; export a MIDI file and import it |
| Mixcraft 9, 10, Waveform (Tracktion) 11+, Acid Pro 10+, Samplitude/Sequoia, MAGIX Music Maker | VST3 | Audio effect; export or drag a MIDI file |
| Audacity 3.2+ | VST3 | Real-time effect; use **Export MIDI** (Audacity has no MIDI tracks) |
| Ardour, Harrison Mixbus, Carla, Qtractor | LV2 (or VST3) | Audio track plugin |
| **SoundCraft** 0.20 (Rust DAW, pre-alpha) | VST3 | **Tested.** Press Record in HumScribe, then Play in SoundCraft; Export MIDI, then *Standard MIDI File import* (see below) |
| Logic Pro, GarageBand | AU (macOS) | **Not built** (macOS build not made yet) |
| Pro Tools | AAX | **Not supported** (needs an Avid developer agreement and PACE signing) |


## SoundCraft (storytold/soundcraft)

Not the Soundcraft mixer brand: this is the open-source DAW written in Rust. Its README (checked
2026-11-17) says it hosts **CLAP, VST3 and Audio Units** "with their own editors", runs on Windows
x64/arm64/x86, and has **Standard MIDI File import and export**. It is marked **pre-alpha**. Choosing
an audio interface and recording MIDI from a controller are listed as missing, and the README does not
say which folders it scans for plugins.

**Tested on 2026-11-17 with SoundCraft 0.20.1 (Windows x64):**
* SoundCraft finds the HumScribe VST3 in both the standard and the per-user VST3 folders.
* Insert, render (bounce) and reopening a saved session all work. Audio passes through bit-identically.
* SoundCraft's parameter panel shows all HumScribe parameters correctly, and **Open Plugin Editor** shows
  the full HumScribe window.
* Full workflow inside SoundCraft: Record, Play, Stop, Analyze found the 4 test notes exactly.

**Important:** SoundCraft only sends audio to plugins **while its transport plays**. Press **Record in
HumScribe first, then Play in SoundCraft**. HumScribe now says "Waiting for audio from your DAW" when
SoundCraft is stopped.

Workflow:
1. Put the audio on a SoundCraft track: record it, or import a WAV or MP3. For live humming, arm the
   track or turn on input monitoring. SoundCraft is pre-alpha and does not yet let you choose an audio
   interface, so live input depends on its default device.
2. Insert **HumScribe** on the track and open its editor (**Open Plugin Editor**).
3. Press **Record** in HumScribe, press **Play** in SoundCraft, stop SoundCraft, then press **Stop** in
   HumScribe. You can skip steps 1–3 by dragging an audio file into the HumScribe window instead.
4. **Analyze**, fix notes, click **Export MIDI**, then use SoundCraft's *Standard MIDI File import*.

For live humming without any DAW limits, the HumScribe standalone app (Start menu) records straight from
your microphone. Its MIDI file imports into SoundCraft the same way.

If SoundCraft does not list HumScribe, check its plugin settings for a VST3 folder and point it at
`C:\Program Files\Common Files\VST3`. The HumScribe standalone app plus MIDI export always works,
whatever the host supports.

### Formats not provided, and why
* **CLAP:** JUCE 9.0.5 has no CLAP target, and the community add-on officially supports JUCE 6–8.
  Every CLAP host on Windows (Bitwig, REAPER, Studio One) also loads VST3.
* **VST2:** Steinberg withdrew the VST2 SDK; it cannot be legally obtained for new products. Hosts that
  load only VST2 are now rare; use the standalone app with them.
* **AAX:** see Pro Tools above.

### Layer separation in a DAW
Layer separation runs inside the plugin like any other analysis (in the background, with a progress
bar and Cancel). Each layer's MIDI can be dragged out of its chip; **Export MIDI** gives a format-1
file with one track per layer; FL Studio's MIDI import makes one channel per track (documented FL behaviour, not yet tried with HumScribe). The
separated audio of a layer can be saved as a WAV file from the chip's right-click menu and then
dragged into the DAW like any audio file.

### Audio channel layouts
The VST3 plugin and the standalone app accept any mono/stereo input and output pairing: mono→mono,
stereo→stereo, mono→stereo (monitored on both sides) and stereo→mono (monitored as the mix). The
**LV2 plugin is stereo in, stereo out**, because LV2 port lists are fixed; on a mono track the host
feeds the same signal to both inputs. HumScribe always analyses a mono mix of the input.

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
