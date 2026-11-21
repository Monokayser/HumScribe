# HumScribe: independent QA report, pass 3 (feature round 2)

* Date: 2026-11-21. Branch `worktree-agent-a974fbdd2a738bcc6`
  (worktree `.claude/worktrees/agent-a974fbdd2a738bcc6`). Base: `main` at `1beb45e`.
* Raw logs: `docs/qa/results3/`.
* Status: IN PROGRESS (skeleton).

## 1. Verdict

(pending)

## 2. Environment

The machine is the same as in passes 1 and 2:
* Windows 11 Pro 10.0.26200, AMD Ryzen 5 2400G (4C/8T), 32 GB.
* MSVC 14.44, JUCE 9.0.5, ONNX Runtime 1.32.0, pluginval 1.0.4, Inno Setup 6.7.3 (portable).
* Real data is in `H:\FL STUDIO PLUGIN\qa_data`: the same CSD, MAESTRO and IDMT files as before.

HumScribe 1.0.0 (an earlier build) is installed for all users. QA did not modify or uninstall it.

The clean Release build of `1beb45e` (all targets) has **0 compiler warnings**. Pass 2 had 2.

QA's new code:
* `tests/plugin/qa3_features.cpp`: 23 tests, using the real processor and editor headlessly.
* `tests/plugin/qa3_win_clipboard.cpp`: reads the Win32 clipboard back.
* `tests/qa/qa3_autoscale.cpp`: synthetic and real-data key detection and auto scale.
* `tests/qa/qa3_lv2_ttl.cpp`: review of the generated LV2 TTL.

**Side effect:** the `qa3_clipboard_*` tests and every Ctrl+C test write to the real Windows clipboard of the
machine that runs them.

## 3. Baseline: the authors' suites, re-run by QA

All suites were run on `1beb45e` before any QA pass-3 code was added.

| Suite | Result |
|---|---|
| hs_tests_core | 13/13 pass |
| hs_tests_dsp | 23/23 pass |
| hs_tests_ai | 29/30 on the first run. `decode_speed_30s` measured a median of 10.83 ms against a 10 ms limit. Three isolated re-runs passed: medians 6.2–8.4 ms, 15 runs each. The decode code is unchanged since 66cc7ff. This is a timing flake, not a regression. |
| HumScribeProcessorTests (authors' tests plus QA pass 1 and 2) | **68/68 pass** |
| HumScribeUiSnapshot | **66/66 checks pass**. Paint takes 7.98 ms with 2,000 notes. |

Logs: `results3/hs_tests_*.txt`, `processor_tests_baseline.txt`, `ui_snapshot.txt`.

## 4. Feature-by-feature results

QA pass-3 test logs: `results3/processor_qa3*.txt`, `results3/hs_tests_qa_qa3*.txt`. Each failing QA test
is a regression test for a defect in section 6.

### 4.1 Mute: works. Four Low defects.
* **Per-note mute (M, right-click):**
  * M mutes the selection, and a mixed selection becomes all muted. M again unmutes. Shift+M does nothing.
    With no selection, M is not consumed.
  * The undo names are "Mute notes" / "Unmute notes". Undo and redo walk the history correctly.
  * The selection is kept.
  * Muted notes are drawn hollow and grey, with a speaker-off icon when the note is tall enough. They stay
    clearly visible and the selected ones have a white outline. Reviewed in
    `qa3/toolbar_*.png` and `mute_all_muted.png`.
  * Muted notes are not played, not exported, not in the selection file and not on the clipboard file.
    Mute flags survive the saved state and an undo after a re-detect.
  * Tests: `qa3_mute_key_m_toggles_and_is_undoable`, `qa3_redetect_replaces_muted_notes_and_undo_restores_them`.
* **Muting a note while it sounds:** its note-off is sent in the very next block, 0 samples after the
  change reaches the processor. The other notes are unaffected and nothing is left stuck. Unmuting mid-note
  does not restart the note, which is acceptable. Test: `qa3_mute_during_playback_ends_the_sounding_note`.
* **Re-detect:** it replaces muted notes with fresh, unmuted ones. One Ctrl+Z restores them exactly,
  including the mute flags.
* **All notes muted:** playback plays nothing. However, **Export MIDI still "succeeds" and writes a MIDI
  file with 0 notes, without a message** (QA-211).
* **"Mute all notes" (toolbar, `playNotes`):** notes already sounding keep playing to their end. The RMS
  was 0.060 before the click and still 0.060 0.2–1.2 s after it. MIDI note-ons are still sent to the host
  (QA-203).
* **Recording mute (`playAudio`):** the speaker under "Audio" works and the waveform dims. Toggling it during
  playback is a hard cut: the largest sample step was 0.43 against 0.014 in normal playback, which is an
  audible click. Unmuting gives the same: 0.44 (QA-204).
* **Clicks on both mute buttons** change the parameter without `begin/endChangeGesture` (QA-207, see the
  test result in section 6).

### 4.2 Instrument sounds: works. One Low defect.
* **Parameter and export:** all 6 sounds are in the toolbar and in Advanced > Playback. Export writes GM
  programs 0, 1, 24, 40, 73 and 20, and drums get none. The selection and clipboard files carry the same
  program (Flute = 73 was checked), and channel 10 / no program for drums. The parameters survive the saved
  state.
* **Switching mid-playback:** QA played 96 notes in 4-note chords over 6 s and switched the sound every
  0.2 s. Result: no NaN/Inf, a peak of 0.83, no stuck MIDI, and the output decayed to exactly 0 after stop
  (the RMS of the last 0.5 s is 0). Test: `qa3_instrument_switching_mid_playback_is_clean`.
* **CPU (processBlock, 512 samples at 48 kHz, budget 10,667 µs):** 16-note chords per sound, mean / max:
  * Acoustic Piano 111–131 / 225–320 µs
  * Soft Piano 244–309 / 443–951 µs
  * Guitar 103–141 / 228–369 µs
  * Violin 472–789 / 646–1,015 µs
  * Flute 245–558 / 473–626 µs
  * Harmonium 240–650 / 426–745 µs

  The first run had one-off spikes: Violin 4.5 ms, Flute 6.7 ms and Harmonium **11.2 ms**, while the whole
  suite was running. They did not reproduce in 4 more runs (max ≤ 1.0 ms). This is wall-clock
  measurement, so the spikes are most likely OS preemption, but it is recorded. The authors'
  `instruments_cpu_16_voices` gives a worst case of 2.7 % CPU.
* **Peak level** (default preview level 70 %, velocity 1.0):
  * 1-note chords: 0.11–0.30.
  * 4-note chords: up to 0.89.
  * 8-note chords: Acoustic Piano 1.03 and Guitar 1.15, both above 0 dBFS. The old Soft Piano reaches 0.64.
  * 16-note chords: up to 1.38.

  The new sounds are calibrated for equal RMS on a held note, but their attacks are peakier, and there is no
  limiter (QA-210).
* **Sampled piano:** the samples decode in the background and the soft piano plays until they are ready.
  This was reviewed, and the authors' `instruments_piano_samples_decode` passes. Memory is about 29 MB per
  process (the code comment says so; QA did not measure it separately).
* **Not verified:** how the sounds sound. QA has no listening test. The authors' pitch, release and
  loop-seam tests pass.

### 4.3 Selected notes out (drag, copy/cut/paste, Windows clipboard): works. Three Low defects.
* **Windows clipboard:** after Ctrl+C, the Win32 read-back finds CF_HDROP with 1 file,
  `%TEMP%\HumScribe\HumScribe Melody 120 BPM copied notes.mid`, and `Preferred DropEffect` = 1 (COPY).
  After the test process had exited, PowerShell `Get-Clipboard -Format FileDropList` still returned that
  file (113 bytes, effect 1). Copying it the way Explorer does produced an identical .mid. **The MSDN
  concern about `OpenClipboard(nullptr)` does not apply in practice here.** Explorer's own Paste was not
  driven (QA does not automate the user's desktop). With an empty selection, Ctrl+C leaves the clipboard
  unchanged. Test: `qa3_clipboard_copy_puts_a_midi_file_on_the_windows_clipboard`.
* **Selection MIDI file:** it starts at the bar holding the first note. At 120 BPM, a note at 2.5 s is
  0.5 s into the file; at 90 BPM, a note exactly on a bar line is at 0.0. Its relative timing, pitches,
  program and channel are right. A first note at 1e-7 s before a bar line lands a full bar into the file,
  at 2.6667 s, which is musically correct. Repeated names do not collide. Test:
  `qa3_selection_file_shift_and_drums`.
* **Paste:**
  * It pastes at the playhead snapped to the grid (2.42 s → 2.375 s, grid 0.125), and the pasted notes
    become the selection.
  * Pasting twice stacks exact duplicates: 2 duplicate pairs, all 8 exported. Playback of stacked
    duplicates leaves no stuck notes (3 on / 3 off).
  * Cut, paste and two undos restore the original exactly.
  * Tests: `qa3_paste_at_playhead_twice_and_cut`, `qa3_paste_duplicates_play_without_stuck_notes`.
* **Paste defects:**
  * The playhead is clamped to the timeline (the audio length or the last note end), so a phrase cannot be
    pasted after the end of the take. Asking for 2.0 s gives 1.9 s, and the paste overlaps the original's
    last note (QA-205).
  * Drum hits pasted into a melody become C2/D2/F#2 notes. A melody pasted into a drum take becomes
    "Low Conga" / "High Agogo" lanes and is exported on channel 10 (QA-202, screenshot
    `qa3/paste_melody_into_drums.png`).
  * Copying only muted notes says "1 note copied" and shows the error "Select some notes that are not
    muted first." at the same time (QA-206).
* **Drag notes (toolbar):** it is disabled with no selection and enabled with one. The label "Drag notes" is
  shown only when the toolbar is at least 560 px wide. At the minimum size, and at the default size with
  Advanced open, it is an unlabeled icon. Its tooltip explains it, and the manual refers to it by its label.
  This is a usability note, not a defect. The real OS drag (`performExternalDragDropOfFiles`) was not
  exercised: it is modal and needs a drop target.

### 4.4 Auto scale correction: key detection is good, but **correction makes real results worse** (Medium).
* **Synthetic:** the C major scale gives C major (0.91), an A harmonic-minor phrase gives A minor (0.91),
  and "Twinkle" in G gives G major (0.93), also 5 octaves down. Edge cases: fewer than 4 notes or fewer than
  3 pitch classes give no key. Muted notes are ignored. NaN, zero-length, reversed and 1e9-s notes are safe.
* **"Use detected key":** it copies the key, turns auto off, and is one undo step.
* **Advanced > Pitch:** it shows "Detected key: C major (95 % sure). Notes are moved into this scale." Key
  and Scale are disabled while auto is on. Screenshots: `qa3/advanced_content_auto_on.png` and `_off.png`.
* **Real data:** QA used the plugin defaults and applied exactly the processor's code path. Detected key =
  key of the reference notes in **14/14** files.

  | Data | F1 raw | F1 with auto scale | Δ | Notes moved / fixed / broken |
  |---|---|---|---|---|
  | CSD singing, 8 takes (Voice) | 0.688 | **0.626** | **−0.063** | 148 / 21 / 92 |
  | MAESTRO piano, 6 files (Instrument) | 0.724 | **0.612** | **−0.112** | 691 / 8 / 534 |

  Snapping to the *reference* key ("oracle") gives the same numbers. The loss is therefore not caused by
  wrong keys: real melodies contain accidentals and passing tones. Most notes that auto scale moves were
  already right. On singing it helped 1 of 8 takes (+0.007) and hurt 7, by up to −0.13.

  The correction is applied at any confidence: a chromatic cluster gives "C major (18 % sure)" and would
  still be snapped. The manual promises that "off-key notes are corrected automatically". On real
  recordings the feature removes more correct notes than it fixes (QA-201). It is off by default.

### 4.5 Host audio hint: works.
* The editor shows "**Waiting for audio from your DAW.** Press Play in your DAW now…" in the warning style
  after about 0.7 s without `processBlock`.
* It disappears as soon as blocks arrive ("Recording - press Stop…").
* It comes back if the host stops during the take, and the take is kept.

Screenshot `qa3/waiting_for_host_audio.png`. Test: `qa3_waiting_for_host_audio_hint_in_the_editor`. The
authors' two tests also pass.

### 4.6 LV2 and bus pairing: works (VST3/app), with one doc/cosmetic Low.
* **Bus pairings:** mono→mono, mono→stereo, stereo→mono and stereo→stereo each record 1.16 s of a 330 Hz
  input. Surround and a disabled input are refused. Test: `qa3_bus_pairings_record_and_play`. The authors'
  3 layout tests also pass.
* **LV2 TTL (static review):**
  * The URI is `urn:humscribe:plugin:humscribe`, with a Windows UI.
  * All 20 parameters are declared, including `instrument` (6 named scale points), `autoScale`,
    `playAudio` and `playNotes`, each readable and writable.
  * There is MIDI out (atom `midi:MidiEvent`), a latency port, `hardRTCapable` and the state interface.
* **LV2 findings:**
  * The LV2 port list is fixed at **2 audio in / 2 audio out**, so "any mono/stereo pairing" applies to
    VST3 and the app only. `DAW-Compatibility.md` does not say so.
  * The manifest declares one preset with an empty name (`rdfs:label ""`), which hosts list as a nameless
    preset (QA-208).
  * Test: `qa3_lv2_bundle_ttl_review`.
* **pluginval on LV2:** not run by QA. The installed 1.0.0 bundle shadows the build, as the brief says, and
  the post-install LV2 check is done by the lead.

### 4.7 App icon: present.
* **Built exe:** `HumScribe.exe` contains an icon resource. The extracted 32×32 is a teal rounded square
  with a black eighth note (`results3/exe_icon_extracted.png`), and it matches `icon_256.png`.
* **Installer:** `installer/HumScribe.ico` contains 256, 64, 48, 32, 24 and 16 px, all 32-bit. The `.iss`
  sets `SetupIconFile` and `IconFilename` on the Start-menu and desktop shortcuts.
* Results for the installer, the installed exe and the shortcuts are in section 4.8.

## 5. Code review (66cc7ff..HEAD)

Reviewed `git diff --ignore-all-space 66cc7ff..HEAD -- core plugin` (about 2,500 changed lines after
whitespace; most of the raw diff is line-ending churn) plus the LV2 commit `3958436` and the host-hint
commit `dbecdf5`, which predate 66cc7ff but are in scope.

**Real-time safety: no problems found.** `processBlock` only reads the `instrument` parameter and calls
`PreviewSynth::setInstrument` (an integer clamp). The new voices (sampled piano, guitar, violin, flute,
harmonium) allocate nothing: the guitar delay lines are sized in `prepare()` for 20 Hz at the prepared
rate, and the piano samples are decoded once per process on a background thread and published with an
acquire/release flag. Until they are ready, Acoustic Piano plays the soft piano (by design). Muted notes
are left out of `NoteList` on the message thread, so the audio thread does no extra work for mute.
`ScopedNoDenormals` was added to `PreviewSynth::render`.

**Thread safety: fine, with one cosmetic note.** The detected key is three separate atomics that are read
one at a time. A reader racing a re-detect could pair the new root with the old scale for one UI frame.
This is display-only and is not filed as a defect.

**Correctness findings (each is verified by a test in section 6):**
* `PianoRoll::paste` ignores `NoteClipboard::kind`. Drum hits pasted into a melody become low
  pitched notes, and a melody pasted into a drum take becomes GM percussion (QA-202).
* `playNotes` (the toolbar "mute all notes" button) only gates new note-ons to the preview synth, so
  notes already sounding keep playing. MIDI to the host is not muted (QA-203).
* `playAudio` (recording mute) switches `renderClip` on or off at a block boundary with no fade (QA-204).
* Copying a selection of only muted notes fills the internal clipboard, shows "1 note copied", and
  sets the error status "Select some notes that are not muted first." at the same time. The toolbar
  "Drag notes" button is enabled for such a selection (QA-206).
* The toolbar mute buttons and `applyDetectedScale` call `setValueNotifyingHost` without
  `beginChangeGesture`/`endChangeGesture`. Hosts that record automation or keep their own undo history
  for plugin parameters may not register these clicks as user gestures (QA-207, Low, not testable without
  a host).
* `FileClipboard`: `OpenClipboard(nullptr)` followed by `EmptyClipboard` makes the clipboard owner NULL.
  MSDN warns that `SetClipboardData` can then fail. QA read the clipboard back to check this (section 4.3).
* `createTempMidiFileForNotes` bar alignment: it uses `floor(first / bar + 1e-9)` at the effective tempo
  in 4/4, which matches the piano-roll ruler. Edge cases were tested (section 4.3).
* `detectScale`: the Krumhansl–Kessler correlation is implemented correctly (profile index i compared
  with pitch class i + root). The duration weight is capped at 2 s. NaN, zero-length and reversed notes are
  skipped. Ties prefer major and the lower root. It is applied before the octave shift, which does not
  matter because the octave shift keeps the pitch class.

## 6. Defects

## 7. Regression status of earlier features

## 8. Not tested
