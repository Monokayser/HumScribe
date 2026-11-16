# Embedded instrument samples

Every file in this folder except README / LICENSE / `.md` / `.txt` files is compiled into the
plugin as JUCE binary data (`HumScribeData`). Re-run the CMake configure step after adding files.

## `piano/` — Acoustic Piano

* **Source:** FreePats project, "Upright Piano KW", version 2022-02-21,
  file `UprightPianoKW-SFZ+FLAC-20220221.7z` (33,294,287 bytes,
  SHA-256 `3a66da3b25a2fd9499d90bcf09f1aee4431825796e249361b48af59b1201e703`), downloaded
  2026-11-17 from the official page
  <https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html#UprightKW>
  (direct link <https://freepats.zenvoid.org/Piano/UprightPianoKW/UprightPianoKW-SFZ+FLAC-20220221.7z>).
* **Licence:** Creative Commons CC0 1.0 Universal (public domain dedication),
  <https://creativecommons.org/publicdomain/zero/1.0/>. The full legal text shipped with the set is
  kept here as `piano/LICENSE-CC0.txt`. No attribution is required; we credit the authors anyway.
* **Credits:** Kawai upright piano recorded by Gonzalo and Roberto (FreePats) in January 2017 with a
  Zoom H1; samples cropped, edited and processed by Roberto.

### What was changed
The 66 samples referenced by the set's SFZ map (two velocity layers, one sample about every minor
third, A0–C8) were converted with FFmpeg:

* stereo 44.1 kHz / 24-bit FLAC → mono (`0.5·L + 0.5·R`; the X/Y recording sums without phase problems),
* the three soft samples that the SFZ low-passes (C3, D#3, C4 soft) have that filter baked in
  (`lowpass=f=<cutoff>:p=2:t=q:w=0.707`, cutoffs 2500 / 1500 / 2200 Hz as in the SFZ),
* looped samples were cut after their loop end (nothing after it is ever played),
* encoded as Ogg Vorbis, `libvorbis -q:a 8`, metadata stripped.

The recording itself is not tuned to A4 = 440 Hz equal temperament (the bass is flat, up to
-90 cents at B0; the top octave up to +34 cents sharp). We measured every sample (FFT of its first
second: partial 1 from C3 up, partial 2 below) and store a per-sample fine-tuning correction
(`tuneCents`) that brings it to equal temperament with a mild stretch (-0.4 cent per semitone below
C3, +0.5 cent per semitone above C6). The audio files themselves are not re-pitched.

Total embedded size: 1,955,594 bytes (66 files). Key ranges, root keys and loop points are kept in
`plugin/Source/engine/instruments/PianoSampleMap.h`, generated from the SFZ file. File names are
`piano_<root MIDI note>_<L|H>.ogg` (L = velocity 1–80, H = 81–127).
