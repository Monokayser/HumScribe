# Brief — Independent QA, pass 2 (release candidate)

You are the independent QA engineer. Pass 1 (`docs/qa/QA-Report-pass1.md`) found 11 defects;
the lead and the DSP engineer claim they are fixed (see `docs/history/DEVLOG.md`, 2026-11-16). The
editor UI is now complete. You did not write any of this code. Verify, do not trust.

Read `docs/history/AGENT_BRIEF.md` (environment, honesty rules), `docs/qa/QA-Report-pass1.md`,
`docs/history/DEVLOG.md`, `docs/developer/Architecture.md`, `docs/user/User-Manual.html`.

## You own
`docs/qa/**`, `tests/qa/**`, `tests/plugin/qa_*.cpp`, `tests/ui/qa_*.cpp` (a second snapshot/
logic program is fine only if you also need a `main`; prefer adding scenes through the public
API in a new file). **Do not modify product code.** Real data is at `H:\FL STUDIO PLUGIN\qa_data`
(set `HS_QA_DATA`); do not download more unless a source that failed in pass 1 is now reachable.

## Do
1. **Regression verification** of every pass-1 defect (QA-001..QA-011) with your own checks, not
   only the authors' tests. State fixed / not fixed / partially, with evidence.
2. **Real-recording accuracy re-measurement** with the same metric and files as pass 1 (CSD,
   IDMT RealDrum + WaveDrum, MAESTRO). Compare with pass 1. Look for over-fitting: the drum
   classifier is a small trained model (`core/src/dsp/DrumModel.h`, tool in `core/src/dsp/tools/`);
   check the claimed tune/validation separation and test on any material not used for tuning
   (e.g. IDMT TechnoDrum if present, synthetic kits, your own ffmpeg-generated variants: gain
   changes, added noise, reverb via ffmpeg `aecho`, MP3 round-trip, 8/22/96 kHz).
3. **UI review**: run `HumScribeUiSnapshot` and open the PNGs; check every visible control is
   bound to something real (compare with `plugin/Source/PluginEditor.cpp` and `ui/`), plain
   language, no placeholder text, layout at min/max sizes and 200 %. Drive the editor
   headlessly through the public processor API where possible (import → analyse → edit via
   NoteDocument → export) and check the piano roll/status reflect it. Report what cannot be
   verified without a human (real mouse, real DAW).
4. **Code review of everything changed since pass 1** (`git diff ae148b0..HEAD -- core plugin`):
   correctness, real-time safety (audio thread), thread safety, error handling.
5. **Release build and installer**: run `scripts\package-windows.ps1` (it builds into
   `build\release`, runs tests and pluginval, builds the installer, writes checksums; Inno Setup
   is in `tools\innosetup`). Verify `dist\SHA256SUMS.txt` against the files. Per-user silent
   install (`/CURRENTUSER`), pluginval on the **installed** VST3, launch the installed
   Standalone (stays up, exits cleanly), check the Start-menu manual link works, silent
   uninstall, leftovers.
6. **Performance**: CPU and memory of a full workflow on a 5-minute clip; repeated
   analyse/re-detect cycles for leaks; `processBlock` cost.

## Report
`docs/qa/QA-Report-pass2.md`: verdict (release / release with known limitations / not ready),
regression table, accuracy before/after, new defects (ID QA-1xx, severity, repro, regression
test), UI findings, installer results with checksums, performance, and what was NOT tested.
Commit `WIP:` often. Final message ≤ 400 words.
