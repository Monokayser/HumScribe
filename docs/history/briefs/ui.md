# Brief — UI/UX engineer and designer

Design and implement the complete plugin editor (JUCE 9.0.5): workflow buttons, mode switch,
waveform, an editable piano roll, the collapsible Advanced panel and a first-run setup guide,
against a frozen processor header. A beginner must get MIDI out without reading a manual.

## Read first
1. `docs/history/AGENT_BRIEF.md` — environment, build commands, rules, how to finish.
2. `docs/design/Reference-Video-Analysis.md` — what the reference does well and requirements R1–R15.
3. `docs/developer/Architecture.md`.
4. **Contract:** `plugin/Source/PluginProcessor.h` (methods + threading notes), `Parameters.h/.cpp` (IDs, choices — use APVTS attachments), `NoteDocument.h/.cpp` (notes, undo/redo, gesture API), `core/include/hs/Types.h` (`hs::Note`, drum classes, `drumClassToMidi`, `drumClassName`), `core/include/hs/NoteOps.h`.

## You own (exclusive write)
`plugin/Source/PluginEditor.cpp` (replace the placeholder; add `PluginEditor.h` if wanted; keep `humscribe::createHumScribeEditor`), `plugin/Source/ui/**`, `tests/ui/**`.
**The processor may be an inert placeholder in your checkout** (check `PluginProcessor.cpp`): state always `Empty`, but `getDocument()` is real. Write for the behaviour the header describes; a follow-up pass against the real processor will come.

## Workflow
`RECORD → ANALYZE → REVIEW NOTES → EXPORT MIDI`. Exactly three primary actions, always visible, obviously sequential, enabled only when sensible, the next sensible one emphasised:
1. **Record** (toggles to Stop; elapsed time). In **Audio Import** mode this slot is **Open file…**. Dropping an audio file anywhere imports it in any mode.
2. **Analyze** (progress + Cancel while running).
3. **Export MIDI** — click = save dialog; **dragging from it drags a MIDI file into the DAW** (`performExternalDragDropOfFiles` with `createTempMidiFile()`); make the drag discoverable.
Four modes as one segmented control (`mode` parameter): Voice & Humming, Drums, Instrument, Audio Import.
Also on the main surface: play/stop with a moving playhead, input meter with clip light, take length, undo/redo, and a one-line status area that always says what to do next or what went wrong in plain words (from `SessionState` + `getStatusMessage()`; e.g. recording for a couple of seconds with `hasInputSignal() == false` → say no sound is arriving and what to check).
Everything else in a collapsible **Advanced** panel (closed by default; remember open state and window size via `setUiPreference`): Sensitivity first; Shortest note; Pitch smoothing and Split repeated notes (voice); One note at a time (instrument); Import content (import); Quantize grid + strength + "Quantize now"; Key and Scale; Octave shift (not drums); Tempo Auto/Manual with value, saying whether Auto means host or detected; Monitor input; Play recording / Play notes; Note preview level; velocity of selected notes. Show only what applies to the mode. Plain words; tooltips where non-obvious.

## Piano roll
* Time x, pitch y, keyboard strip (label Cs), beat/grid lines from `getEffectiveTempo()` / `getGridSeconds()`, clickable time ruler, waveform strip on the same time axis (`getWaveformPeaks`, live while recording).
* `document.getKind() == hs::Mode::Drums` → **named drum lanes** (Kick, Snare, Closed Hat, Open Hat, Tom, Cymbal, Perc → GM notes, plus any other pitches present); moving a hit between lanes corrects its class. Low-`confidence` hits drawn as uncertain (e.g. dashed outline).
* Editing: select (click, shift-click, rubber band, Ctrl+A), move in time/pitch (snap; Alt bypasses), resize from either edge, add (double-click empty space), delete (Delete/Backspace, right-click menu), velocity (colour intensity; modifier-drag and Advanced slider), arrows nudge (up/down semitone, Shift = octave, left/right = grid step), Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z, Space = play/stop. Audition on click and vertical drag (`auditionNote`). Every drag = one undo step (`beginGesture` / `setNotesLive` / `endGesture`). Keep selection stable across document changes where possible; clear it sensibly when notes are replaced.
* Navigation: wheel = vertical scroll, Shift+wheel = horizontal, Ctrl+wheel = zoom time at cursor, zoom-to-fit; auto-fit vertical range after analysis; follow the playhead.
* Smooth with 2,000 notes and a 10-minute timeline (draw only what is visible).
* Designed empty states with a short friendly hint per mode.

## First-run setup guide
In-window overlay when `isFirstRun()`, re-openable from a help button; never a blocking modal. Steps with live status: system (OS, 64-bit); **AI engine** (`checkAiAsync()` / `getAiStatus()`; if unavailable say Voice and Drums still work); **audio input** (Standalone: current input device + a button opening audio settings — see how JUCE 9's standalone wrapper exposes its `AudioDeviceManager` in `third_party/JUCE/modules/juce_audio_plugin_client/Standalone`; plugin: it listens to the track it is on, and how to route a mic to that track in a DAW such as FL Studio); **input test** (live meter; ticks on `hasInputSignal()`); Ready → Start (`markFirstRunDone()`). Short troubleshooting text per failing step (e.g. Windows microphone privacy for desktop apps). Skippable.

## Visual design
Minimal, modern, professional, dark; one accent colour guiding the eye along the workflow; consistent spacing on a clear grid; nothing below ~12 px at 100 %; vector icons drawn in code (no image files, no emoji); custom `LookAndFeel`; visible keyboard focus; good contrast; accessible titles. Resizable about 820×540 … 1600×1000, default about 980×640; holds together at every size and 100–200 % scaling. No clutter, no control that does nothing.

## Self-review loop (required, at most four design iterations)
`tests/ui/snapshot_main.cpp` → `HumScribeUiSnapshot`: headless; constructs processor + editor; drives states through the public processor API and the document (empty per mode; pitched notes; drum notes with low-confidence hits; Advanced open; setup guide; smallest and largest sizes; 2,000 notes); renders each with `createComponentSnapshot` to PNGs in a folder given on the command line; exits 0. Run it, **open the PNGs with the Read tool and critique them as a designer** (alignment, spacing, hierarchy, truncated/overlapping text, contrast), fix, repeat. It is also a test: no crash, assert or leak-detector output. Print average full-editor `paint` time with 2,000 notes. Add checks of pure logic (time↔x, pitch↔y, snapping, hit-testing, drum-lane mapping, selection after document changes).

## Deliverable
Committed code and the final report: layout and rationale, every visible control and what it is bound to, shortcuts, snapshot paths, paint timing, what could not be verified without the real processor or a mouse, contract-change requests.
