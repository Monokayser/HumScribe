# HumScribe 1.0.0 — release notes

First release. Windows 10/11 x64: VST3 and LV2 plugins and a standalone app.

## What it does
Records or imports audio and turns it into editable MIDI in three steps:
**Record → Analyze → Export MIDI** (click to save a `.mid`, or drag it straight into your DAW).

| Mode | Engine | Measured on real recordings (default settings) |
|---|---|---|
| Voice & Humming | pYIN pitch tracker + note segmentation for singing and humming (vibrato, scoops and tuning drift handled) | Solo singing (Choral Singing Dataset, 8 singers): note F1 **0.69** at ±50 ms onset, **0.80** at ±100 ms; no octave errors |
| Drums | Band-wise onset detection + small trained classifier → General MIDI drums, unsure hits marked | Real acoustic kits (IDMT-SMT-Drums, 14 kits): kick/snare/hi-hat F1 **0.89** (held-out kits 0.86); hit detection 0.97 |
| Instrument | Spotify Basic Pitch neural network on ONNX Runtime, fully offline | Solo piano (MAESTRO, 6 recordings): note F1 **0.72**; best setting 0.78 |
| Audio Import | WAV, AIFF, FLAC, OGG Vorbis, MP3 (sample-accurate) | — |

F1 is the standard note-transcription score: 1.0 means every note is found with the right pitch
and timing, with nothing extra. Results on your own material will vary (see Known limitations).

Also included:
- piano-roll editing with undo/redo, quantize, key and scale correction, octave shift, and
  tempo from the host, from the recording or set by hand
- a built-in preview synth
- settings and notes saved with the DAW project
- a first-run setup guide
- an installer with per-user (no administrator) and all-users modes

## Verification summary
- 121 automated tests pass on the release build: 10 core, 23 DSP, 30 AI, 13 QA and 45 processor.
- The headless UI snapshot tool passes 66 checks.
- pluginval at strictness 10: SUCCESS for VST3 and LV2.
- Two independent QA passes; all their defects are fixed. See `docs/qa/Final-QA-Summary.md`.

## Known limitations
- **Not yet tried in any DAW**, including FL Studio. It is validated with pluginval and as a
  standalone app. See `DAW-Compatibility.md`.
- Voice mode handles one voice at a time. Reverb, background music and same-pitch legato without
  a consonant reduce accuracy. Bass voices are weaker (F1 about 0.58).
- Drums mode is for beatboxing and isolated drums, not full mixes. Toms and open hats were not
  measured on real kits. A hi-hat hit together with a loud snare may be missed.
- Instrument mode on dense or low-register material produces extra "ghost" notes; lowering
  Sensitivity helps.
- Tempo detection can return half or double the real tempo.
- Analysis runs after recording, not live.
- The recorded audio is not stored in the DAW project; the notes and settings are.
- The standalone app takes about 4–5 s to open while Windows audio devices are scanned.
- No macOS/AU, CLAP, VST2 or AAX builds in this release (see `DAW-Compatibility.md` for why). macOS is configured in CMake/CI but has not
  been built or tested.
- Opus-in-Ogg files are not supported; convert them to WAV.

## Licensing
- **JUCE** is dual-licensed (AGPLv3 or the commercial JUCE licence). Distributing HumScribe
  closed-source requires a commercial JUCE licence; distributing it under AGPLv3 does not.
- **Basic Pitch** (Spotify) is Apache-2.0. **ONNX Runtime** is MIT.
- Full notices are in `THIRD-PARTY-NOTICES.txt`.

## Checksums
SHA-256 of the installer and zip are in `SHA256SUMS.txt` next to the downloads.
