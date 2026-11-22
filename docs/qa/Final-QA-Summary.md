# Final QA summary: HumScribe 1.0.0

Date: 2026-11-22 (first release build 2026-11-16). Release build `dist\HumScribe-1.0.0-Windows-x64-Setup.exe`, built from commit
`e81b381` plus a packaging-script fix, by `scripts\package-windows.ps1`.

**Verdict: release with known limitations.** All critical, high and medium defects found by the
two independent QA passes are fixed and covered by regression tests. QA pass 2 named three
conditions: QA-101 fixed (done), QA-010 fixed (done), and **a manual check in FL Studio, which is
still open** because no DAW is installed on the build machine.

## Release-build verification 1.3.0 (lead, 2026-11-23)

Built by `scripts\package-windows.ps1` from commit `3aad324`.

| Check | Result |
|---|---|
| Test suites on the release build | **189 tests, 0 failed**: core 15, AI 32, DSP 23, QA 20, processor 99 |
| UI snapshot checks (dev build of the same code) | 84/84 |
| pluginval strictness 10, staged VST3 and LV2 | SUCCESS (both; the LV2 run loaded the staged bundle) |
| Silent per-user install | Exit 0; separation model (53.6 MB) SHA-256 verified; app reports 1.3.0 |
| pluginval strictness 10, installed VST3 and LV2 | SUCCESS (both) |
| Installed standalone app | Runs (10 s), closes with exit 0 |
| Silent uninstall | Exit 0; no files or registry entries left |
| Separation quality with the smaller model (QA mix, SDR) | vocals 10.1, drums 9.8, piano 3.7 dB: unchanged |
| Installer size | 72.3 MB (1.2.0: 109.4 MB), 1 MB = 1,000,000 bytes |

```
e0c82464e096492ad6b2d1257d3a609f6ffafb40913427d3f5ad8fad64da0292  HumScribe-1.3.0-Windows-x64-Setup.exe
c32b1181ce9679f722239dd5f261ded9f6497b27043fb47e10291d6107a0ed85  HumScribe-1.3.0-Windows-x64.zip
```

## Release-build verification 1.2.0 (lead, 2026-11-22)

Built by `scripts\package-windows.ps1` from commit `65d24d2`.

| Check | Result |
|---|---|
| Test suites on the release build | **189 tests, 0 failed**: core 15, AI 32, DSP 23, QA 20, processor 99 |
| UI snapshot checks (dev build of the same code) | 84/84 |
| pluginval strictness 10, staged VST3 and installed VST3 | SUCCESS (both) |
| Silent per-user install next to the user's all-users 1.1.0 | Exit 0; model SHA-256 verified; app reports 1.2.0; manual updated |
| Installed standalone app | Runs (10 s), closes with exit 0 |
| Silent uninstall | Exit 0; no files or registry entries left |
| The user's all-users 1.1.0 install | Unchanged (22 files hashed before and after) |

Found by the full regression run and fixed before release: with automatic correction on by default, a
Key/Scale chosen by hand was ignored in Voice mode (`qa_workflow` test). A chosen key now always takes
priority, and "Use detected key" stays available.

```
a68c0be14e93054deefc5f62196c6000474db43ff46780f2018a3fa8af5d1bfc  HumScribe-1.2.0-Windows-x64-Setup.exe
d8c31f253c6881b6d571e32ae7a59458e959b56a4dde6e22db3fd5852028ecc1  HumScribe-1.2.0-Windows-x64.zip
```

## 1.2.0 changes (lead, 2026-11-22)

New and extended tests: `smart_correction_uses_where_the_note_was_sung` (core: leaned note fixed,
accidental on pitch kept, no pitch track = no change, Strong, Gentle, octave shift),
`qa_scale_correction_recovers_out_of_tune_singing` (QA: Off/Gentle/Smart/Strong against the intended
melody; Smart must gain at least 0.02 F1), `qa3_autoscale_real_singing_csd` now also checks that
Smart does not lower F1 on accurate singing, `auto_scale_detects_the_key_and_corrects_notes`
(processor: Gentle, Smart and Strong switching live), `layers_all_tracks_plays_every_layer_together`
(note-ons on channels 1, 3, 4 and 10 at once; muting the drums removes channel 10; choosing a layer
leaves the view), 7 more UI checks (All tracks lanes and buttons at 980 px and 820 px, speaker click).
The fallback test now ignores an installed model (`HUMSCRIBE_SEPARATION_MODEL=none`), since the
machine now has HumScribe 1.1.0 installed with the model.

## Release-build verification 1.1.0 (lead, 2026-11-22)

Built by `scripts\package-windows.ps1` from commit `39bf4aa`.

| Check | Result |
|---|---|
| Test suites on the release build | **186 tests, 0 failed**: core 14, AI 32, DSP 23, QA 19, processor 98 |
| UI snapshot checks (dev build of the same code) | 77/77 |
| pluginval strictness 10, staged VST3 | SUCCESS |
| pluginval, staged LV2 | Skipped by the script: the user's installed 1.0.0 LV2 has the same URI and shadows it |
| Silent per-user install next to an existing all-users 1.0.0 | Exit 0; separation model installed beside the per-user runtime, SHA-256 verified; no DLL copies in the bundles |
| pluginval strictness 10, installed VST3 | SUCCESS |
| Installed standalone app | Window after 4.6 s; loads the AI runtime; runs and closes with exit 0 (one run ended early with exit 0 and no crash report; it was closed, not crashed) |
| Silent uninstall | Exit 0; VST3, LV2, runtime, model, app and registry entry removed |
| The user's all-users 1.0.0 install | Unchanged (21 files hashed before and after) |
| Installer size | 104.3 MB (the separation model is 93.8 MB of it) |

Found during this check and fixed before release: a "me only" install next to an older all-users install
took the AI runtime from the all-users folder and looked for the separation model only there, so layer
separation was unavailable. The model is now searched in every HumScribe runtime folder.

```
8ffbe463a6619a814aab8f500afbab28f8e0162c757aec22b8ac4a4656d9c718  HumScribe-1.1.0-Windows-x64-Setup.exe
0eda3c03047426130ae97ed8be994db4a2902b13b86dfc3985926a5d53b6b09f  HumScribe-1.1.0-Windows-x64.zip
```

## Layer separation and full screen (1.1.0, lead, 2026-11-22)

New tests: `separation_stems_add_up_to_the_mix` and `separation_handles_mono_48k_short_and_cancel`
(AI suite; the five stems add back up to the input at 51.8 dB, 48 kHz mono input, input shorter than
one frame, cancellation, missing model), `qa_separation_real_mix_matches_reference_and_separates`
(QA suite, real recordings; table in Performance-Report.md section 6b), `layers_full_song_end_to_end`
(processor: six layers in order, notes per layer, switching, per-layer undo, multi-track export with
drums on channel 10, per-layer drag file, project save and restore, clean-up),
`layers_without_the_model_fall_back_to_one_layer`, `full_screen_button_in_plugin_mode_grows_and_restores`,
and 11 UI snapshot checks (layer bar, chips inside the bar at 980 px and at the smallest size with
Advanced open, progress text). Not tested: true full screen of the standalone app (it would take over
the desktop during the test run), and layer separation inside FL Studio.

## Release-build verification after QA pass 3 (lead, 2026-11-22)

Built by `scripts\package-windows.ps1` from commit `9dfa1f7`.

| Check | Result |
|---|---|
| Test suites on the release build | **178 tests, 0 failed**: core 14, DSP 23, AI 30, QA 18, processor 93 |
| Real-recording QA suite (`HS_QA_DATA`), dev build of the same code | 18/18 |
| UI snapshot checks | 66/66 |
| pluginval strictness 10, staged VST3 and LV2 | SUCCESS (both; the LV2 run loaded the staged bundle) |
| Silent per-user install (`/CURRENTUSER`) | Exit 0; AI runtime only in `%LOCALAPPDATA%\Programs\Common\HumScribe`, no DLL copies in the plugin bundles |
| pluginval strictness 10, **installed** VST3 and LV2 | SUCCESS (both) |
| Installed standalone app | Window after 4.4 s; loads `onnxruntime.dll` from the shared runtime folder; closes with exit 0 |
| Silent uninstall | Exit 0; VST3, LV2, runtime, app, uninstall and publisher registry keys all removed |
| SHA-256 checksums | Both files match `SHA256SUMS.txt` |

```
3b69bb6acfd9fd9b5f74f6114dd884bfda5aa43ffd50c24676e2a19989a381ca  HumScribe-1.0.0-Windows-x64-Setup.exe
1f7af4de9f7a8ca89d78ba90e56799836fa92971f7678c6abe79d280588dff4d  HumScribe-1.0.0-Windows-x64.zip
```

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
| QA-201 auto scale correction lowered F1 on real recordings | Medium | Fixed: only short out-of-key slips (< 0.2 s) are corrected; held notes, frequent accidentals and a minor key's raised 6th/7th are kept; nothing changes below 50 % key confidence. Singing F1 with auto on: 0.626 → 0.695 (off: 0.688). On piano it still lowered F1 (0.724 → 0.698), so auto correction applies in Voice mode only | `qa3_autoscale_real_singing_csd`, `stray_note_correction_keeps_intentional_accidentals`, `auto_scale_detects_the_key_and_corrects_notes` |
| QA-202 paste ignored drums/pitched kind | Low | Fixed (refused with a message; an empty take adopts the kind) | `qa3_paste_between_drums_and_pitched` |
| QA-203 "mute all notes" left sounding notes playing | Low | Fixed (all notes off, no MIDI note-ons while muted) | `qa3_all_notes_mute_button_mid_playback`, `qa203_*` |
| QA-204 recording mute clicked | Low | Fixed (10 ms ramp) | `qa3_recording_mute_mid_playback_click`, `qa204_*` |
| QA-205 no paste after the last note | Low | Fixed (playhead may go past the end, as far as the piano roll shows) | `qa3_paste_after_the_last_note_is_possible` |
| QA-206 muted-only copy gave two messages | Low | Fixed | `qa3_copy_muted_only_selection` |
| QA-207 mute buttons without change gestures | Low | Fixed | `qa3_toolbar_mute_buttons_send_change_gestures` |
| QA-208 nameless LV2 preset; LV2 stereo-only not documented | Low | Fixed (preset "Default"; DAW-Compatibility.md) | `qa3_lv2_bundle_ttl_review` |
| QA-209 meter overflowed at the smallest size | Low | Fixed | `qa3_toolbar_at_smallest_size` |
| QA-210 big chords above 0 dBFS | Low | Fixed (peak limiter at −1 dBFS on the preview) | `qa3_instrument_peak_levels_by_chord_size` |
| QA-211 all-muted export wrote an empty file | Low | Fixed (refused with a message) | `qa3_export_with_every_note_muted_explains` |
| QA-212 packaging script hung on MSBuild nodes | Low | Fixed (`/nodeReuse:false`) | Release run |
| Flaky `decode_speed_30s` under CPU load | — | Fixed (checks the best of 15 runs) | `decode_speed_30s` |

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
  Playlist or piano roll, project reload. A checklist is in `docs/user/DAW-Compatibility.md`.
* Real mouse, keyboard and DPI interaction; recording through an audio interface; real humming
  (no annotated humming set could be downloaded); beatboxing; a second real drum kit.
* All-users (admin) install and upgrade-over-previous; Steinberg's own VST3 validator; macOS.
* The installer is not code-signed, so Windows SmartScreen may warn on first run.
