# Final QA summary: HumScribe 1.0.0

Date: 2026-11-16. Release build `dist\HumScribe-1.0.0-Windows-x64-Setup.exe`, built from commit
`e81b381` plus a packaging-script fix, by `scripts\package-windows.ps1`.

**Verdict: release with known limitations.** All critical, high and medium defects found by the
two independent QA passes are fixed and covered by regression tests. QA pass 2 named three
conditions: QA-101 fixed (done), QA-010 fixed (done), and **a manual check in FL Studio, which is
still open** because no DAW is installed on the build machine.

## Release-build verification (lead, 2026-11-16)

| Check | Result |
|---|---|
| Test suites run by the packaging script on the release build | **126 tests, 0 failed**: core 10, DSP 23, AI 30, QA 13 (real-data tests skipped without `HS_QA_DATA`), processor 50 |
| Real-recording suite with data (dev build, same code) | 13/13 pass |
| UI snapshot checks | 66/66 |
| pluginval strictness 10 on the staged VST3 and LV2 bundles | SUCCESS (both) |
| SHA-256 checksums | Both files match `SHA256SUMS.txt` |
| Zip uses forward-slash paths | Yes (18 entries) |
| Silent per-user install | Exit 0; bundle, `onnxruntime.dll` and four VC runtime DLLs, app and manual in place |
| pluginval strictness 10 on the **installed** VST3 and LV2 | SUCCESS (both) |
| Installed standalone app | Window after 4.2 s; WM_CLOSE gives exit 0 |
| Silent uninstall | Exit 0; plugin, app and both registry keys removed; `%APPDATA%\HumScribe` kept |

### Checksums
```
6d5a30275ee9538c5fcac12ac3e73e8379430043877cd0fa93d5df0d2757dcc7  HumScribe-1.0.0-Windows-x64-Setup.exe
7fc34382b5a4913cf1dd0f044761cf1b1572ea21f4c1a5bb0cd5e2abb1acabb2  HumScribe-1.0.0-Windows-x64.zip
```

## First real-host test: SoundCraft 0.20.1 (2026-11-17)
SoundCraft found the VST3, inserted it, rendered audio bit-identically, reopened the saved session, showed all
parameters, and opened the HumScribe editor. The full Record → Play → Stop → Analyze workflow found the 4
test notes exactly.

**Defect found:** SoundCraft calls plugins only while its transport plays. Pressing Record in HumScribe with
SoundCraft stopped captured nothing, and HumScribe only showed a generic "Nothing was recorded" message.
**Fixed:** HumScribe now shows "Waiting for audio from your DAW, press Play…" while recording without audio,
and gives specific empty-take messages. Regression tests: `recording_while_host_sends_no_audio_explains_what_to_do`,
`recording_while_host_processes_is_not_flagged`. Verified live in SoundCraft.

## Defect status

| ID | Sev. | Status | Regression test or check |
|---|---|---|---|
| QA-001 hi-hats labelled as snare on real kits | High | Fixed (hat recall 0.05 → 0.96) | `qa_drums_real_hihat_classification` |
| QA-002 Instrument analysis not cancellable while resampling | High | Fixed (≤ 49 ms) | `qa_cancel_latency_600s_*`, `qa_destroy_during_long_instrument_analysis_is_prompt` |
| QA-003 MP3 imports 25 ms late | Medium | Fixed (0 samples) | `qa_import_ffmpeg_formats_and_alignment` |
| QA-004 drum Sensitivity had no effect | Medium | Fixed | DSP tests; QA pass 2 measurement |
| QA-101 stale piano-roll selection after re-detect | Medium | Fixed: document revision; `getSelection()` and every edit re-sync; bounds checks | `qa_ui_selection_never_points_past_the_document` |
| QA-102 packaging script aborted on PowerShell 5.1 | Medium | Fixed; this release was built with it | Release run above |
| QA-005 stuck notes in very dense blocks | Low | Fixed | `qa_playback_dense_notes_never_leave_stuck_notes` |
| QA-006 hostile note times | Low | Fixed | `qa_state_hostile_huge_times_are_clamped` |
| QA-007 RF64, 8 kHz MP3, truncated and empty files | Low | Fixed | `qa_import_*` |
| QA-008 manual shortcut | Low | Fixed | Install check |
| QA-009 cancel latency at 192 kHz | Low | Fixed (poll interval halved) | `qa_cancel_latency_600s_192k` |
| QA-010 registry key left after uninstall | Low | Fixed | Uninstall check above |
| QA-011 inconsistent shortest-note default | Low | Fixed (90 ms everywhere) | — |
| QA-103 test-harness crash on exit | Low | Fixed (JUCE shut down at the end of `main`) | `qa_ui_*` with `HS_QA_NO_ATEXIT_SHUTDOWN=1`, exit 0 |
| QA-104 `fopen` warnings | Low | Fixed (UTF-8 aware `_wfopen_s`) | Build clean |
| QA-105 standalone always unmutes the input | Low | Kept by design (QA agrees): HumScribe's own monitoring is off by default in the standalone app | — |
| Standalone Record captured silence (found by the lead) | High | Fixed | Settings check after close |

## Accuracy on real recordings (default settings, onset ±50 ms, exact pitch)

| Material | Before QA | Release |
|---|---|---|
| Singing, Voice mode (CSD, 8 singers) | 0.561 | 0.688 (±100 ms: 0.797) |
| Drums, real kits, kick/snare/hat (IDMT, 14 kits) | 0.348 | 0.885 (kits held out of training: 0.86) |
| Drums, 70 sampled kits (hats merged) | 0.578 | 0.926 |
| Piano, Instrument mode (MAESTRO, 6 pieces) | 0.724 | 0.724 |

QA pass 2 caveat: the drum model's held-out files come from the same physical recording set as
its training files. With that set left out entirely, snare precision drops to 0.60–0.64.

## Not tested
* Any DAW except SoundCraft, FL Studio included: plugin scan, Smart Disable, MIDI routing, drag-and-drop into the
  Playlist or piano roll, project reload. A checklist is in `docs/DAW-Compatibility.md`.
* Real mouse, keyboard and DPI interaction; recording through an audio interface; real humming
  (no annotated humming set could be downloaded); beatboxing; a second real drum kit.
* All-users (admin) install and upgrade-over-previous; Steinberg's own VST3 validator; macOS.
* The installer is not code-signed, so Windows SmartScreen may warn on first run.
