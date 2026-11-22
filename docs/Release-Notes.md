# HumScribe 1.3.0 — release notes

Windows 10/11 x64: VST3 and LV2 plugins and a standalone app. Everything from 1.2.0, 1.1.0 and 1.0.0 is included.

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

## New in 1.3.0: smaller and faster
- **The separation model is 45% smaller** (98.4 MB → 53.6 MB) with the same quality: its large layers
  are stored as 8-bit numbers with a scale per kernel, the small sensitive ones stay 16-bit. Measured on
  the real QA mix: vocals 10.1, drums 9.8, piano 3.7 dB SDR, the same as before. The installer is
  72.3 MB instead of 109.4 MB (34% smaller).
- **Faster layer analysis:** a layer that holds only leakage from the others (more than 35 dB below the
  song) is marked silent and skipped. A 3-minute song now takes 33.0 s (1.2.0: 36.7 s, 1.1.0: 42.9 s).
- Less memory kept after separating (139 MB).

## New in 1.2.0
- **Smart pitch and scale correction (Voice mode), on by default.** After Analyze, HumScribe finds
  the key and fixes notes you sang out of tune. It looks at where each note was really sung
  (the pitch track, with the take's overall tuning removed): a note that leaned toward a note of
  the key is moved there, while a note sung squarely on an accidental is kept. Choose **Correction**
  under Advanced: Gentle (quick slips only), Smart (default), Strong (every note into the key).
  Measured on real melodies hummed out of tune: note F1 0.738 → 0.775 with Smart; on accurate
  real singers it does no harm (0.688 → 0.691). Strong lowers both (0.724 and 0.626) because real
  melodies have intended accidentals; use it only when you want everything in the key.
- **All tracks view.** The first layer chip, *All tracks*, shows the original song and every
  separated layer side by side, each with its waveform and its notes. A speaker and a note button
  per track choose what you hear (for example the original song with only the vocal and bass
  notes). Click a track's name to edit it in the piano roll.
- **Faster layer separation.** Separation uses all but one CPU core and the layers' notes are found
  in parallel: a 3-minute song takes 36.7 s instead of 42.9 s.
- **Fuller-sounding layers.** Separated audio now keeps the full bandwidth (above 11 kHz the layers
  share the frame's average mask, Spleeter's "average" setting), so they no longer sound dull and
  add back up to the original exactly. Drums separate slightly better (9.5 → 9.8 dB SDR).
- Only the layer you are looking at keeps its audio in memory.

## New in 1.1.0
- **Layer separation (Audio Import):** a full song is split automatically into **vocals, drums,
  bass, piano and other** (Deezer's Spleeter 5-stem model, MIT, on the same offline AI runtime),
  and the notes of every layer are found with the engine that suits it. A row of layer chips
  shows each layer's note count. Click a chip to see and hear that layer alone. Drag a chip into
  the DAW for that layer's MIDI, or right-click it to copy the notes or save the layer's audio as
  WAV. **Export MIDI** writes one track per layer. On a real mix of a singer, a drum kit and a
  piano, the sung melody's note F1 went from 0.11 (whole mix) to 0.60 (vocal layer). Separation
  runs at about 0.17x real time. It is an installer component of about 100 MB.
- **Full screen:** a button at the top right and **F11**. The standalone app covers the whole
  screen; inside a DAW the plugin window grows to fill its screen.

## In 1.0.0
- **Note sounds:** Acoustic Piano (real CC0 piano samples), Piano, Guitar, Violin, Flute and
  Harmonium for the preview. The exported MIDI file carries the matching General MIDI program.
  A peak limiter keeps big chords below −1 dBFS.
- **Muting:** a speaker button mutes the recording, another mutes all notes, and **M** mutes
  the selected notes. Muted notes are drawn hollow, are not played and are left out of exports.
- **Moving notes into your DAW:** **Drag notes** drags the selected notes as a MIDI file;
  **Ctrl+C** puts them on the Windows clipboard as a MIDI file and as MIDI clipboard data. In FL
  Studio, drop the file onto the piano roll or use *Paste from MIDI clipboard* (Shift+Ctrl+V).
  Ctrl+C, Ctrl+X and Ctrl+V also copy and paste inside HumScribe at the playhead.
- **Auto scale correction (Voice mode):** detects the key (shown as "Detected key: A minor (87 %
  sure)") and corrects short off-key slips. Held notes, accidentals the melody keeps using and a
  minor key's raised 6th/7th stay, and nothing changes when the key is unclear. On 8 real singers
  it raised note F1 from 0.688 to 0.695. **Use detected key** copies the key into Key and Scale
  (strict correction, also for Instrument mode).
- **Hints when no audio arrives:** "Waiting for audio from your DAW" while the host is stopped,
  and specific messages for silent or too-short takes. The standalone app no longer starts with
  the input muted.
- **Smaller install:** one shared AI runtime in `Common Files\HumScribe` instead of a copy in each
  plugin, and link-time optimisation. Upgrading removes the old copies.
- **Clearer icon** at taskbar and title-bar sizes.

## Verification summary
- 189 automated tests pass: 15 core, 23 DSP, 32 AI, 20 QA (with real recordings) and 99 processor.
- The headless UI snapshot tool passes 84 checks.
- pluginval at strictness 10: SUCCESS for VST3 and LV2, both as built and as installed.
- Per-user install, launch and uninstall verified; the uninstall leaves nothing behind.
- Three independent QA passes; all their defects are fixed. See `docs/qa/Final-QA-Summary.md`.

## Known limitations
- **Not yet tried in any DAW**, including FL Studio. It is validated with pluginval and as a
  standalone app. See `docs/user/DAW-Compatibility.md`.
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
- No macOS/AU, CLAP, VST2 or AAX builds in this release (see `docs/user/DAW-Compatibility.md` for why). macOS is configured in CMake/CI but has not
  been built or tested.
- Opus-in-Ogg files are not supported; convert them to WAV.
- Layer separation is an estimate: some sound leaks between layers, piano separates less cleanly
  than vocals and drums, and separated audio stops at about 11 kHz (notes are unaffected). The
  separated audio is not stored in the DAW project; every layer's notes are.
- The licence of Spleeter's trained weights is the MIT licence of the repository they are published
  in (Deezer states no separate terms). Demucs, which separates better, was not used because its
  author states that the licence of its weights is unclear.

## Licensing
- **JUCE** is dual-licensed (AGPLv3 or the commercial JUCE licence). Distributing HumScribe
  closed-source requires a commercial JUCE licence; distributing it under AGPLv3 does not.
- **Basic Pitch** (Spotify) is Apache-2.0. **ONNX Runtime** is MIT.
- Full notices are in `THIRD-PARTY-NOTICES.txt`.

## Checksums
SHA-256 of the installer and zip are in `SHA256SUMS.txt` next to the downloads.
