<p align="center">
  <img src="plugin/Resources/icon/icon_256.png" width="96" alt="HumScribe icon">
</p>

<h1 align="center">HumScribe</h1>

<p align="center">
  Turn humming, singing, beatboxing, drums and instrument recordings into editable MIDI.<br>
  <b>Record → Analyze → Export MIDI</b>, as a plugin in your DAW (FL Studio first) or as a standalone app.
</p>

<p align="center">
  <a href="../../releases/latest"><b>⬇ Download the latest installer</b></a> ·
  <a href="docs/user/User-Manual.html">User Manual</a> ·
  <a href="docs/user/Installation-Guide.md">Installation Guide</a> ·
  <a href="docs/Release-Notes.md">Release Notes</a>
</p>

![HumScribe: a song separated into layers, the vocal melody shown as notes](docs/images/screenshot-layers.png)

## Features

| | |
|---|---|
| **Voice & Humming** | Sing, hum or whistle a melody and get clean notes (pYIN pitch tracker; vibrato, scoops and drift handled). |
| **Drums** | Beatbox or record drums; hits become General MIDI kick, snare, hats, toms and cymbals. |
| **Instrument** | Polyphonic transcription of piano, guitar and more with Spotify's Basic Pitch model, fully offline. |
| **Audio Import** | WAV, AIFF, FLAC, OGG and MP3. |
| **Layer separation** | A full song is split into vocals, drums, bass, piano and other, and each layer gets its own notes (and its own MIDI track). **All tracks** shows the original song and every layer side by side. |
| **Piano roll** | Edit, undo/redo, quantize, octave shift, key and scale correction, mute single notes (**M**). |
| **Pitch & scale correction** | After analysis, finds the key and fixes notes you sang out of tune (Smart), only quick slips (Gentle) or every note (Strong). |
| **Note sounds** | Preview with Acoustic Piano (real samples), Piano, Guitar, Violin, Flute or Harmonium. |
| **Into your DAW** | Drag the whole take, one layer, or just the selected notes into a piano roll, or copy them with **Ctrl+C**. |
| **Full screen** | One click (or **F11**) for a full-screen editor. |
| **Private** | Everything runs on your computer; no account, no internet, no data sent anywhere. |

<p>
  <img src="docs/images/screenshot-drums.png" width="49%" alt="The drums layer of a separated song">
  <img src="docs/images/screenshot-all-tracks.png" width="49%" alt="All tracks: the original song and every layer side by side">
</p>

## Install

1. Download `HumScribe-1.3.0-Windows-x64-Setup.exe` from the [latest release](../../releases/latest).
2. Run it and choose **Install for all users** (or **only for me** if you are not an administrator).
3. **FL Studio:** *Options → Manage plugins → Find installed plugins*. On a **Mixer** track,
   open an empty effect slot and choose **HumScribe**; set that track's *Input* to your microphone.
4. Press **Record**, hum, press **Stop**, then **Analyze**.
5. Drag **Export MIDI** (or **Drag notes** for a selection) into FL Studio's piano roll or
   playlist. In the piano roll you can also paste with *Paste from MIDI clipboard* (Shift+Ctrl+V)
   after pressing Ctrl+C in HumScribe.

Formats: **VST3**, **LV2** and a **standalone app** for Windows 10/11 (64-bit). Other DAWs that
load VST3 or LV2 (REAPER, Cubase, Studio One, Bitwig, Ableton Live, SoundCraft, …) should work the
same way; only SoundCraft has been tested so far. See [DAW Compatibility](docs/user/DAW-Compatibility.md).

## Project status

Version 1.3.0. 189 automated tests, 84 UI checks and pluginval (strictness 10, VST3 and LV2) pass,
and every defect found by three independent QA passes is fixed. Tested inside SoundCraft; **not yet tested
inside FL Studio** (no DAW on the build machine). Details: [Final QA summary](docs/qa/Final-QA-Summary.md).

## Repository layout

```
core/          engine (C++17, no JUCE): voice (pYIN), drums, Basic Pitch and Spleeter layer separation
               on ONNX Runtime, pitch/scale correction, MIDI
plugin/        JUCE 9 plugin: processor, editor, piano roll, layers and All tracks views, preview
               instruments, resources (icon, piano samples)
tests/         core, DSP, AI, processor, UI snapshot and QA (real recordings) test suites
tools/         hs_cli command-line converter, model conversion and reference scripts (see tools/README.md)
installer/     Inno Setup script, icon, licence notices
scripts/       fetch-deps.ps1, package-windows.ps1, make-icon.py
models/        Basic Pitch model in git; the separation model is downloaded (see models/README.md)
docs/          user, developer, design, QA and history documents (see docs/README.md)
```

## For developers

```powershell
powershell -ExecutionPolicy Bypass -File scripts\fetch-deps.ps1
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release -- /m
```

Full steps, tests and packaging: [Build Instructions](docs/developer/Build-Instructions.md) ·
[Architecture](docs/developer/Architecture.md) · [Performance Report](docs/developer/Performance-Report.md) ·
[all documents](docs/README.md)

## Licence note
HumScribe is built on JUCE. JUCE is available under AGPLv3 or a commercial licence; a commercial
JUCE licence is required to distribute HumScribe closed-source. Third-party notices are in
[installer/THIRD-PARTY-NOTICES.txt](installer/THIRD-PARTY-NOTICES.txt).
