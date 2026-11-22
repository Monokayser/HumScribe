# Brief — Independent QA, pass 3 (feature round 2)

You are the independent QA engineer. Since pass 2 (`docs/qa/QA-Report-pass2.md`, `docs/qa/Final-QA-Summary.md`)
these features were added; verify them, and verify that nothing that worked before is broken.
Read `docs/history/AGENT_BRIEF.md`, `docs/history/DEVLOG.md`, `docs/user/User-Manual.html` first. Do not trust the authors.

## New since pass 2
1. **Mute**: recording mute (speaker under "Audio" in the piano roll, bound to `playAudio`), all-notes mute
   (toolbar speaker, `playNotes`), per-note mute (`hs::Note::muted`; key **M**, right-click). Muted notes:
   drawn hollow, never played (NotePlayer), never exported/dragged/copied as MIDI, saved in project state.
2. **Instrument sounds**: `instrument` parameter (Acoustic Piano [sampled], Soft Piano, Guitar, Violin,
   Flute, Harmonium) in the toolbar and Advanced > Playback; `PreviewSynth::setInstrument`; exported MIDI
   carries the matching GM program (not for drums).
3. **Selected notes out**: toolbar **Drag notes** (external drag of only the selection, shifted to start at
   the bar of the first note), **Ctrl+C / Ctrl+X / Ctrl+V** (internal clipboard; Ctrl+C also puts the .mid on
   the Windows clipboard as a copied file, CF_HDROP), paste at the playhead on the grid.
4. **Auto scale correction**: `hs::detectScale` (Krumhansl–Kessler), `autoScale` parameter, detected key
   display + "Use detected key" in Advanced > Pitch.
5. **Host audio hint**: "Waiting for audio from your DAW" when recording while the host does not call
   processBlock (found in SoundCraft, which processes only while playing).
6. **LV2** format in addition to VST3; any mono/stereo bus pairing.
7. **App icon** (exe, window, shortcuts, installer).

## Do
* Code review of `git diff 66cc7ff..HEAD -- core plugin` (correctness, real-time safety, thread safety).
* Exercise every feature headlessly through the public API and the editor (tests in `tests/plugin/qa3_*.cpp`
  and `tests/ui/` scenes if useful): mute edge cases (all muted, mute during playback, undo/redo of mute,
  re-detect replacing notes), copy/cut/paste (empty clipboard, paste twice, drums vs pitched), selection
  MIDI file contents/timing, instrument switching mid-playback (no stuck notes, no clicks/NaN, CPU),
  auto scale on real data (CSD singing in `H:\FL STUDIO PLUGIN\qa_data`, set `HS_QA_DATA`): does auto
  correction help or hurt F1? Report numbers.
* Render the editor snapshots and review them as a user: is everything visible, labelled, not truncated?
  Muted notes visible? Toolbar at the smallest size?
* Verify the Windows clipboard really holds a file after Ctrl+C (read it back with PowerShell
  `Get-Clipboard -Format FileDropList` or Win32), and that pasting it in Explorer would copy the .mid.
* Release build + installer (`scripts\package-windows.ps1`), per-user silent install, pluginval on the
  installed VST3 and LV2, launch the installed Standalone and check the exe/shortcut icon, uninstall.
* SoundCraft 0.20.1 is installed (`C:\Program Files\ArtCraft\SoundCraft`, CLI `soundcraft-cli.exe`,
  `soundcraft-cli app ...` controls a running app started detached with `--control 7979`). Re-run a short
  host check (VST3 found, insert, bounce) if time allows. **Never capture the whole screen** (the user's
  desktop is private); only capture HumScribe/SoundCraft windows.

## You own
`docs/qa/**`, `tests/qa/**`, `tests/plugin/qa3_*.cpp`, `tests/ui/qa_*.cpp`. Do not modify product code.

## Report
`docs/qa/QA-Report-pass3.md`: verdict, feature-by-feature results, defects (QA-2xx, severity, repro,
regression test), regression status of earlier features, what was not tested. Commit `WIP:` often.
Final message ≤ 400 words.

## Environment note (read before validating LV2)
The user has HumScribe 1.0.0 (an earlier build) **installed for all users** in
`C:\Program Files\Common Files\LV2\HumScribe.lv2` and `...\Common Files\VST3\HumScribe.vst3`.
**Do not modify, uninstall or overwrite that installation.** JUCE's LV2 host always scans the standard
LV2 folders, so the installed copy (same plugin URI) shadows any LV2 bundle you build or stage: pluginval
on a build/staged LV2 reports "No types found" on this machine. That is an environment conflict, not a
product defect. Validate VST3 normally; for LV2, review the generated TTL files and the LV2 tests instead,
and note that the post-install LV2 check is done by the lead. Per-user test installs (`/CURRENTUSER`) are
fine, but they put a second VST3 copy in the per-user folder; uninstall it when done.
