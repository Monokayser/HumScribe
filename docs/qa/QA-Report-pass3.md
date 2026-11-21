# HumScribe: independent QA report, pass 3 (feature round 2)

* Date: 2026-11-21. Branch `worktree-agent-a974fbdd2a738bcc6`
  (worktree `.claude/worktrees/agent-a974fbdd2a738bcc6`). Base: `main` at `1beb45e`.
* Tested against `main` at `1beb45e`, then again after merging the lead's fixes (`77246ff`, which fixes
  QA-202/203/204/206/207).
* Raw logs: `docs/qa/results3/`. `merged_*` logs are from the merged build.
* No DAW was used. The installer was built but **could not be run**: the environment's permission system
  refused it (section 4.8).

## 1. Verdict

**Release with known limitations: the second feature round works and nothing that worked before is broken.
Two things come first. Decide on QA-201 (auto scale correction makes real results worse). Have a human do
the install, installed pluginval, Standalone launch and uninstall check that QA was not permitted to run.
The FL Studio smoke test is also still outstanding.**

* **Mute** (recording, all notes, single notes), **the six sounds**, **copy/cut/paste with the Windows file
  clipboard**, the **selection MIDI file**, the **"Waiting for audio from your DAW" hint**, the **bus
  pairings** and the **app icon** all work as the manual describes. This was verified with QA's own tests
  on the real processor and editor, and by reading back the Windows clipboard and the built binaries.
* The 5 defects the lead fixed during the pass (QA-202, 203, 204, 206, 207) are **verified fixed** on the
  merge.
* **Open:**

  | ID | Sev. | Issue |
  |---|---|---|
  | QA-201 | Medium | Auto scale correction finds the key correctly (14/14 files) but lowers F1: singing 0.688 → 0.626, piano 0.724 → 0.612. It is off by default. |
  | QA-205 | Low | A phrase cannot be pasted after the last note. |
  | QA-208 | Low | LV2: a nameless preset; the stereo-only ports are not documented. |
  | QA-209 | Low | The meter overflows the panel at the minimum size with Advanced open. |
  | QA-210 | Low | 8-note full-velocity chords go above 0 dBFS with Acoustic Piano and Guitar. |
  | QA-211 | Low | An all-muted export writes an empty file silently. |
  | QA-212 | Low | The packaging script hangs on lingering MSBuild nodes. |
* **Regression status:** the authors' and earlier QA suites pass on both builds. The build has 0 warnings.
  pluginval at strictness 10 passes on the staged VST3.

## 2. Environment

The machine is the same as in passes 1 and 2:
* Windows 11 Pro 10.0.26200, AMD Ryzen 5 2400G (4C/8T), 32 GB.
* MSVC 14.44, JUCE 9.0.5, ONNX Runtime 1.32.0, pluginval 1.0.4, Inno Setup 6.7.3 (portable).
* Real data is in `H:\FL STUDIO PLUGIN\qa_data`: the same CSD, MAESTRO and IDMT files as before.

HumScribe 1.0.0 (an earlier build) is installed for all users. QA did not modify or uninstall it.

The clean Release build of `1beb45e` (all targets) has **0 compiler warnings**. Pass 2 had 2.

QA's new code:
* `tests/plugin/qa3_features.cpp`: 22 tests, using the real processor and editor headlessly.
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

**After merging `main` (77246ff), everything was rebuilt (0 warnings) and run:**

| Suite | Result |
|---|---|
| hs_tests_core | 13/13 |
| hs_tests_dsp | 23/23 |
| hs_tests_ai | 30/30 |
| hs_tests_qa | 18 run, 16 pass. All pass-1 and pass-2 real-data QA tests pass. The 2 failures are QA's open regression tests for QA-201 and QA-208. |
| HumScribeProcessorTests | 92 run, 88 pass. This covers all 68 earlier tests, the lead's 2 new `qa203_`/`qa204_` tests and 18 of QA's 22 qa3 tests. The 4 failures are QA's open regression tests for QA-205, QA-209, QA-210 and QA-211. |
| HumScribeUiSnapshot | 66/66 |

Logs: `results3/merged_*.txt`.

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
    `results3/png/toolbar_*.png` and `mute_all_muted.png`.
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
    `results3/png/paste_melody_into_drums.png`).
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
  and Scale are disabled while auto is on. Screenshots: `results3/png/advanced_content_auto_on.png` and `_off.png`.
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

Screenshot `results3/png/waiting_for_host_audio.png`. Test: `qa3_waiting_for_host_audio_hint_in_the_editor`. The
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
* **Setup.exe:** the built `HumScribe-1.0.0-Windows-x64-Setup.exe` shows the same icon
  (`results3/setup_icon_extracted.png`).
* **Running Standalone (build):** QA launched it and captured only its own window with `PrintWindow`
  (`results3/standalone_window.png`). Its window class carries the HumScribe icon at both sizes (big and
  small), which is what the taskbar and Alt+Tab show (`standalone_window_icon_3.png`, `_4.png`). JUCE's own
  title bar draws no icon, which is normal for this style. The window closed cleanly with exit code 0.

### 4.8 Release build, installer, install
* **Packaging script:** QA ran `scripts\package-windows.ps1 -SkipTests` on `1beb45e`, reusing QA's build
  directory. It built, staged, ran **pluginval at strictness 10 on the staged VST3: SUCCESS**, skipped LV2
  (by design, because an installed LV2 shadows it) and built the installer and zip. Checksums are in
  `results3/SHA256SUMS_1beb45e.txt`. The tests were run separately (sections 3 and 4).
* **The script hung after the build (QA-212):** `Invoke-Native` waits for the whole process tree
  (`Start-Process -Wait`). MSBuild's reused worker nodes (`/nodeReuse:true`) stay alive long after the build;
  nodes from QA's earlier builds were still alive 35 minutes later. The script sat for about 9 minutes
  until QA stopped the 5 idle MSBuild nodes started by that build. It then continued immediately and
  finished. Setting `MSBUILDDISABLENODEREUSE=1` or passing `/nr:false` in the script avoids this.
* **Per-user install, pluginval on the installed bundles, launching the installed app, shortcut icons and
  uninstall: NOT DONE.** The environment's permission system refused to let QA run the installer, so QA
  stopped there and did not try to work around it. These checks need a human or a granted permission.
  The installed 1.0.0 was not touched.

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

No Critical or High defects. Numbering continues from pass 2 (QA-1xx); QA-2xx is this pass. Every
regression test below fails on `1beb45e` and should pass once the defect is fixed. Unless noted, the
tests are in `tests/plugin/qa3_features.cpp` (`HumScribeProcessorTests.exe <name>`).

| ID | Sev. | Defect | Repro | Regression test |
|---|---|---|---|---|
| QA-201 | **Medium** | Auto scale correction lowers note accuracy on real recordings: CSD F1 0.688 → 0.626 and MAESTRO 0.724 → 0.612, although the key is found correctly in 14/14 files. It also snaps at any confidence (18 % on a chromatic cluster). The manual says off-key notes are "corrected automatically". | Set `HS_QA_DATA` and run `hs_tests_qa qa3_autoscale_real_singing_csd`. | `qa3_autoscale_real_singing_csd` (tests/qa, `hs_tests_qa`) |
| QA-202 | Low | Paste ignores the drums/pitched kind of the clipboard. Drum hits become low melody notes; a melody becomes congas/agogo on channel 10. There is no warning or conversion. | Copy hits in a Drums take, open a Voice take, then Ctrl+V. | `qa3_paste_between_drums_and_pitched` |
| QA-203 | Low | The toolbar "mute all notes" button does not silence notes that are already sounding: a held note plays on to its end. MIDI note-ons are still sent to the host while muted. | Play a long note, then click the speaker next to Sound. | `qa3_all_notes_mute_button_mid_playback` |
| QA-204 | Low | Muting or unmuting the recording during playback is a hard cut, an audible click: a step of 0.43 vs 0.014 normally. A ~5 ms fade would fix it. | Play the recording and click the speaker under "Audio". | `qa3_recording_mute_mid_playback_click` |
| QA-205 | Low | A phrase cannot be pasted after the end of the take. The playhead is clamped to the timeline, so the paste lands on top of the last notes. | Notes end at 1.9 s; click the ruler at bar 2 (2.0 s), then Ctrl+V. The paste lands at 1.875 s. | `qa3_paste_after_the_last_note_is_possible` |
| QA-206 | Low | Copying a selection of only muted notes shows "1 note copied…" and the error "Select some notes that are not muted first." at once. The internal copy works but the system copy does not. "Drag notes" stays enabled for such a selection. | Mute a note, select only it, then Ctrl+C. | `qa3_copy_muted_only_selection` |
| QA-207 | Low | The two new mute buttons and "Use detected key" change parameters without `beginChangeGesture`/`endChangeGesture`. Hosts may not record these clicks as automation or as undoable steps. | Click the mute button with an `AudioProcessorListener` attached. | `qa3_toolbar_mute_buttons_send_change_gestures` |
| QA-208 | Low | LV2: the bundle declares a preset with an empty name. The LV2 ports are fixed at stereo in/out, but `DAW-Compatibility.md` says "any mono/stereo pairing" without limiting that to VST3 and the app. | Read `HumScribe.lv2/manifest.ttl`. | `qa3_lv2_bundle_ttl_review` (tests/qa) |
| QA-209 | Low | At the minimum window size with Advanced open, the input meter (and its clip light) sticks 5 px out of the piano-roll panel. This is cosmetic and new with the added toolbar buttons. | Use 820×540 with Advanced open (`results3/png/toolbar_min_adv.png`). | `qa3_toolbar_at_smallest_size` |
| QA-210 | Low | At the default preview level, an 8-note chord at full velocity peaks above 0 dBFS: Acoustic Piano 1.03, Guitar 1.15 (16 notes: up to 1.38). The old Soft Piano peaks at 0.64. There is no limiter, so the Standalone output clips. | Play an 8-note chord at velocity 127 with Guitar. | `qa3_instrument_peak_levels_by_chord_size` |
| QA-211 | Low | With every note muted, Export MIDI (click or drag) reports success and writes a MIDI file with 0 notes, with no message. An empty document is refused with "There are no notes to export yet". | Mute all notes, then Export. | `qa3_export_with_every_note_muted_explains` |
| QA-212 | Low | `scripts\package-windows.ps1` hangs after "Building (Release)..." for as long as MSBuild's reused worker nodes stay alive, because `Start-Process -Wait` waits for the whole process tree. | Run the script on a machine where node reuse is on (the default). | none (script; see section 4.8) |

### 6.1 Status of the fixes on `main` (77246ff), merged into this branch and re-tested

The lead fixed QA-202, 203, 204, 206 and 207 while this pass was running. QA merged `main`, rebuilt
(0 warnings) and re-ran every qa3 test (`results3/processor_qa3_merged.txt`). QA also reviewed the diff.

| ID | Status | Evidence |
|---|---|---|
| QA-202 | **Fixed** | Drum hits pasted into a melody: 2 → 2 notes, with 0 at drum pitches. A melody pasted into drums is refused too, and a hint explains why. An empty take adopts the clipboard's kind (code review only). |
| QA-203 | **Fixed** | 0.2–0.4 s after "mute all notes" the RMS is 0.0040, which is exactly what a normal note-off at that moment gives (0.0040: the violin's release). At 0.8–1.2 s it is 0.0000. No note-ons go to the host while muted, and nothing is stuck. *QA changed this test's criterion after the fix.* The first version demanded < 1 % of the level within 0.2 s, which even a normal note-off does not meet. It now compares with a normal note-off and also requires silence after 0.8 s and no host note-ons. Both versions fail on `1beb45e`. |
| QA-204 | **Fixed** | The largest step when muting during playback is 0.012 (normal playback: 0.014; before: 0.43). Unmuting: 0.002. A 10 ms ramp was added. |
| QA-206 | **Fixed** | Copying a muted-only selection shows one message ("…They are muted, so they are not offered to other programs.") and no error. The system clipboard is not touched. "Drag notes" is enabled only with an unmuted note in the selection (code review). |
| QA-207 | **Fixed** | 2 mute clicks give 2 changes, 2 gesture begins and 2 gesture ends. `applyDetectedScale` is wrapped too (code review). |
| QA-201, 205, 208, 209, 210, 211, 212 | **Open** | The tests still fail on the merge (QA-201 and QA-208: see the `merged_hs_tests_qa.txt` log). |

The fix review found no new real-time problems. `allNotesOff` is called on the audio thread only on the
transition to muted, and it does not allocate. One side effect, found by code reading and not measured: while all
notes are muted, the player still schedules note-offs for notes whose note-on was suppressed, so the host
receives unmatched note-offs. Hosts ignore these, so this is not filed.

Observed but not filed:
* `decode_speed_30s` has a timing flake (section 3).
* There was one non-reproducible 11.2 ms processBlock spike (section 4.2).
* The "Drag notes" button has no label at the minimum and default sizes (section 4.3).
* The detected-key atomics can tear (section 5).

## 7. Regression status of earlier features

**No regression found.**
* **QA regression tests from earlier passes** are compiled into `HumScribeProcessorTests` and all pass on
  `1beb45e` (68/68). These include QA-007, QA-101 and QA-103, the pass-2 workflow, import, format, UI and
  performance tests, and QA-005 (stuck notes) and QA-006 (hostile times).
* **UI snapshot checks:** 66/66 pass.
* **DSP and drums:** the pass-1 QA-001 and QA-002 checks are part of `hs_tests_dsp` (23/23) and
  `hs_tests_qa`.
* **Muted-flag change in `NoteDocument::toValueTree`:** older saved states have no muted field. The code
  handles this (`fields.size() > 5`), and the authors' state tests pass. QA did not load a real 1.0.0
  project file.
* **Voice and Instrument F1 without auto scale:** CSD 0.688 at default settings. Pass 2 reported 0.69 with
  the same metric. MAESTRO is 0.724, against 0.72 in pass 2. Nothing changed.
* **Build warnings:** 0, down from 2 in pass 2 (QA-104 is fixed).

## 8. Not tested
* **Any real DAW**, including FL Studio, the priority host:
  * the real OS drag of "Drag notes" or "Export MIDI" into a piano roll;
  * host automation and undo of the new parameters (QA-207 is code-level only);
  * MIDI from an effect plugin.
* **Explorer's own Paste:** QA verified the clipboard contents and copied the file the same way; Explorer was
  not automated.
* **How the six sounds sound:** there was no listening test. QA measured levels, CPU, clicks, NaN and stuck
  notes only.
* **pluginval on any LV2 bundle** (shadowed by the installed 1.0.0, as the brief says; done by the lead).
  The LV2 review is static (TTL).
* **Memory** of the sample bank, measured on its own.
* **The context menu items** (Mute, Copy, Cut, Paste). They call the same functions as the keys, which were
  tested.
* **Mouse-driven mute or drag**; synthetic key events were used.
* **High-DPI rendering** of the new icons.
