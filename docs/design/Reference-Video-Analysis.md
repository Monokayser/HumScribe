# Phase 1 — Reference video analysis and functional requirements

**Source:** <https://www.youtube.com/shorts/M2GHiD0HtUo> — "How To Turn Samples Into MIDI Notes FAST"
by Navie D (@naviethenotegrabber), 34 s, published 2025-09-23. Description links to
<https://notegrabber.com>. Analysed on 2026-11-15 from the auto-generated captions (full
track) and eleven still frames between 0:01 and 0:33. The video is a phone recording of a
monitor, so small UI labels are low-resolution; anything marked *(uncertain)* could not be
read with confidence.

## 1. What the video shows

The product is **noteGRABBER2**, a commercial plugin, running inside **FL Studio on Windows**.
The plugin window title reads "(Master)", i.e. it is loaded as an **audio effect on a mixer
track** and listens to whatever plays through that track.

| Time | Narration (paraphrased) | On screen |
|---|---|---|
| 0:00–0:08 | For producers who sample and want a fast way to get MIDI notes. | Empty plugin: dark piano-roll canvas, vertical piano keyboard on the left, light control strip on the right. |
| 0:09–0:13 | It maps every note in the sample in real time. | As the sample plays, a heat-map of pitch energy scrolls in (white/pink/blue streaks along pitch rows). This is a display of *where energy is*, not yet notes. |
| 0:14–0:19 | Turn one control up and it grabs the notes. | The presenter raises a control on the right strip; solid teal note blocks appear on top of the strongest streaks. The "Drag MIDI" button turns orange. |
| 0:19–0:24 | Add, remove or change notes. | Cross-hair cursor over the canvas; notes are edited directly on the map. |
| 0:25–0:29 | Drag the pattern into your beat. | The orange **Drag MIDI** button is dragged onto FL Studio's piano roll; the notes appear there. |
| 0:30–0:33 | Free trial at the website. | — |

### Controls visible on the right strip

Two rotary knobs (labels read as "GAIN" and "RANGE" *(uncertain)*), a small stepper labelled
"SPEED" *(uncertain)*, a horizontal slider *(label unreadable)*, one round button
*(probably record/capture)*, and three text buttons: **Reset**, **Preview**, **Drag MIDI**.
Four small round buttons sit at the top-right of the canvas *(function unknown)*, and the
host's "Presets" menu is visible in the title bar.

### Facts from the product site (not from the video)

USD 69 one-off, 7-day trial, Windows 10+/macOS 10.12+, works in "every major DAW" except
Pro Tools, needs internet once for activation, 2 devices. Positioning: the *note map* is a
visual guide for building your own parts, explicitly contrasted with automatic audio-to-MIDI
tools that "give you a rough MIDI guess you must fix".

## 2. What can and cannot be inferred technically

* **Audio capture:** real-time capture of the host track's audio (effect plugin). No file
  import, microphone workflow, or standalone app is shown.
* **Analysis:** a continuously updating pitch-energy display at semitone resolution. Whether
  this is a constant-Q transform, a filter bank or a neural network cannot be determined from
  the video. It runs live, so it is causal and cheap.
* **Note extraction:** a threshold-style control turns map energy into discrete notes
  instantly, with no visible "analysing…" step. This implies a **two-stage design**: keep the
  per-pitch activation, then re-threshold on demand.
* **MIDI generation:** OS-level drag-and-drop of a temporary MIDI file into the host.
* **Not shown / unknown:** tempo handling, quantize behaviour, velocity, drums, monophonic
  voice tracking, undo, accuracy on dense material, CPU use.

## 3. Strengths, weaknesses, gaps

**Strengths worth keeping**
1. One window, almost no controls, no menus.
2. The user *sees the evidence* (the map) behind every note, so wrong notes are obvious.
3. A single "how much to grab" control with instant feedback.
4. Editing happens on the same canvas as detection.
5. Drag MIDI straight into the DAW.

**Weaknesses / gaps relative to this project's goals**
1. Built for sampled, polyphonic material only — nothing for **humming or singing**, which is
   this project's top priority and needs different handling (vibrato, scoops, breath noise).
2. No **drum** transcription.
3. No **microphone / standalone** workflow, no **audio file import** shown.
4. No visible **Export to file**, **undo/redo**, **scale correction** or **quantize** controls.
5. Requires online activation.

## 4. Functional requirements for HumScribe

Derived from the brief, using the video as a functional reference rather than a template.

### Workflow
`RECORD → ANALYZE → REVIEW NOTES → EXPORT MIDI`, three primary buttons, four input modes
(Voice & Humming, Drums, Instrument, Audio Import).

### Must have (v1.0)
| # | Requirement | Taken from |
|---|---|---|
| R1 | Record from the DAW track (plugin) or sound card (standalone); import wav/aiff/flac/ogg/mp3 by button or drag-and-drop | brief |
| R2 | Waveform, input meter with clip warning, recording time | brief |
| R3 | **Voice/humming → notes**: f0 tracking, onset/offset, repeated-note splitting, vibrato and drift tolerance | brief (priority 1) |
| R4 | **Two-stage detection**: analyse once, then every detection control re-decodes notes instantly | video strength 3 |
| R5 | Polyphonic instrument/sample transcription with a neural model, labelled honestly as less reliable on dense mixes | brief + video |
| R6 | Drum hits → General MIDI notes (kick, snare, closed/open hat, tom, cymbal, other) with velocity; uncertain hits flagged and correctable | brief |
| R7 | Piano roll: move, re-pitch, resize, add, delete, velocity, multi-select, snap, undo/redo | brief + video strength 4 |
| R8 | Quantize, key/scale correction, octave shift, tempo (auto / host / manual) | brief |
| R9 | **Drag MIDI into the DAW** and **Export .mid**; timing, pitch, length, velocity preserved | video strength 5 + brief |
| R10 | Note preview (built-in synth) and playback of the recording with a moving playhead | video "Preview" |
| R11 | Advanced controls hidden in a collapsible panel; plain-language labels | brief |
| R12 | Works offline, no activation, model embedded | improvement over reference |
| R13 | State saved with the DAW project (settings + notes) | brief |
| R14 | Windows installer (VST3 + standalone), clean uninstall that keeps user settings | brief |
| R15 | First-run check: AI engine, audio input, input level | brief |

### Deliberately out of scope for v1.0 (documented, not hidden)
* Live "note map" while audio is still playing — analysis runs after capture. The map is
  shown *after* analysis in Instrument mode as the evidence layer behind the notes.
* Chord-name recognition, multi-instrument separation, pitch-bend export.
* CLAP (JUCE 9 has no native CLAP target), AAX.
* macOS builds are configured in CMake and CI but cannot be built or tested on this Windows machine.

### Improvements over the reference
Humming-first monophonic engine; drums; file import; standalone app; export button in addition
to drag; undo/redo; key/scale snapping; no activation; open, documented accuracy limits.
