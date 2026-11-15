# HumScribe: independent QA report, pass 1

* Date: 2026-11-16. Branch `qa-pass1` (worktree `.claude/worktrees/qa-pass1`), base commit `970dfb8`.
* Scope: everything on `main` except the editor UI (still a placeholder): engines, processor, MIDI export, state,
  CLI and installer.
* Raw logs for every number in this report are in `docs/qa/results/`. The per-file and per-setting CSVs are written
  to `build/tests/output/qa_real_*.csv` by `hs_tests_qa`.

## 1. Verdict

**Not ready to release. The plumbing is solid, but drum transcription on real kits and Instrument-mode
cancellation need fixing first.**

* **Solid:**
  * The authors' 92 tests all pass on a clean build.
  * pluginval passes at strictness 10, both on the build output and on the installed bundle.
  * The Standalone app starts and closes cleanly.
  * The per-user silent install and uninstall work.
  * Corrupt files are rejected without crashing.
  * Repeated analysis shows no memory growth.
  * Capture stays sample-exact with host blocks larger than the size given to `prepareToPlay`.
* **Real-recording accuracy is mixed:**
  * Piano (Instrument mode): reasonable, mean note F1 0.72 at defaults on MAESTRO.
  * Singing (Voice mode): moderate, mean F1 0.56.
  * Drums: onsets are found almost perfectly (onset F1 0.97). Classification is poor: real hi-hats come out as
    snare (hi-hat recall 5 %, kit-class F1 0.35).
* **Main robustness defect:** the Instrument analysis cannot be cancelled during its resampling stage. Cancelling,
  re-analysing or closing the plugin on a long file blocks for seconds: 2.8 s measured on close, and up to 14 s at
  192 kHz.

## 2. Environment

| Item | Value |
|---|---|
| OS / CPU / RAM | Windows 11 Pro 10.0.26200, AMD Ryzen 5 2400G (4C/8T), 32 GB |
| Compiler / SDK | MSVC 19.44.35229, Windows SDK 10.0.26100, CMake (VS Build Tools 2022) |
| Libraries | JUCE 9.0.5, ONNX Runtime 1.32.0 (from the shared `third_party`) |
| Tools | pluginval 1.0.4 (JUCE 8.0.3 build), Inno Setup 6.7.3 (portable, main checkout `tools/innosetup`), ffmpeg 9.0.1 essentials |
| Host | No DAW installed. FL Studio was **not** available (see section 9). |

The Release build compiled with no warnings in our log, including `/W4` on the new QA sources.

## 3. Baseline: the authors' suites, re-run by QA

| Suite | Result |
|---|---|
| hs_tests_core | 10/10 pass |
| hs_tests_dsp | 23/23 pass |
| hs_tests_ai | 30/30 pass |
| HumScribeProcessorTests (authors' 29) | 29/29 pass |

Log: `results/` and `build/qa_baseline_tests.log`. With the QA tests added, HumScribeProcessorTests runs 37 tests:
33 pass and 4 QA regression tests fail as expected (`results/processor_tests_full.txt`).

## 4. Defects

Severity scale:
* **Critical:** crash or data loss in normal use.
* **High:** a main feature is wrong, or the host is blocked.
* **Medium:** a visible functional error with a workaround.
* **Low:** an edge case, wording, or cosmetic issue.

Every regression test below **fails on the current `main`** and should pass once the defect is fixed.

| ID | Sev. | Component | Reproduction | Expected | Actual | Regression test |
|---|---|---|---|---|---|---|
| QA-001 | **High** | Drum engine (`core/src/dsp/Drums.cpp`, classifier) | Drums mode on the 14 IDMT-SMT-Drums *RealDrum* loops (real acoustic kits), default settings | Kick, snare and hi-hat are told apart | Closed hi-hat is reported as snare. Of 722 annotated hats, 1 became GM 42, 34 became open hat 46, and **622 became snare 38**. Of 302 kicks, 200 also produced a snare. Hi-hat recall (42 or 46) is **4.8 %**. Kit-class F1 is 0.348 strict and 0.381 with hats merged, while onset-only F1 is 0.969. The engine emitted 712 snares for 265 real snares. | `hs_tests_qa qa_drums_real_hihat_classification` (needs `qa_data/idmt_smt_drums`) |
| QA-002 | **High** | AI path: `BasicPitchModel::analyze` calls `hs::resample` (`core/src/util/Resampler.cpp`), which never polls cancellation | Instrument analysis of a 600 s clip; set cancel, start another analysis, start a recording, or destroy the processor | Returns within ~50 ms (brief rule) | Cancel latency is **4.6 s at 48 kHz** and **14.2 s at 192 kHz**. Destroying the processor 1 s into the analysis blocked the message thread for **2.8 s** (48 kHz file). `AnalysisWorker::shutdown()` uses `stopThread(20000)`, and JUCE force-kills the thread after that ("very bad karma"). On a slower PC, a 192 kHz file can therefore cross 20 s and the thread is killed inside ONNX Runtime or the heap. | `hs_tests_qa qa_cancel_latency_600s_48k`, `qa_cancel_latency_600s_192k`; `HumScribeProcessorTests qa_destroy_during_long_instrument_analysis_is_prompt` |
| QA-003 | Medium | Import (JUCE MP3 reader via `loadFile`) | Import an MP3 made from a WAV (LAME, 44.1 or 48 kHz) and analyse it | Same audio timing as the WAV | The audio is delayed by **1105 samples (25.1 ms)**, the LAME encoder delay, which is not removed. Detected notes are **+23 to +25 ms late** against the WAV. Clip playback and the exported MIDI are offset by the same amount. The duration also grows by 24 to 34 ms. | `HumScribeProcessorTests qa_import_ffmpeg_formats_and_alignment` |
| QA-004 | Medium | Drum decode: sensitivity mapping (`decodeDrums`) | Sweep Sensitivity 0.2 to 0.95 on 84 real and sampled IDMT kits | The knob visibly changes how many hits are kept | Mean recall moves only 0.487 to 0.499 and mean F1 0.574 to 0.579 (WaveDrum). On RealDrum, F1 is 0.351 to 0.348. The knob does nearly nothing on real recordings. | None (a pass criterion would be a design choice). Measured by `hs_tests_qa qa_real_drums_idmt`. |
| QA-005 | Low | `NotePlayer::process` and `NoteEventBuffer` (1024 events) | More than 1024 note events fall in one processing chunk (block 8192, dense re-struck keys) | No stuck notes | When the buffer is full, a note-off is dropped but the note is still removed from `active`. **4 keys stayed held** on the MIDI output. This needs very dense notes and large blocks, so it is unlikely from analysis output but possible from edits or hostile state. | `HumScribeProcessorTests qa_playback_dense_notes_never_leave_stuck_notes` |
| QA-006 | Low | `NoteDocument::sanitise`, `buildMidiFile` | Restore a state whose note starts at 1e12 s | Times are clamped or rejected | The timeline becomes 1e12 s long. In export, the 32-bit tick truncates and that note **silently disappears** from the `.mid`. The `llround` casts to int64 in NotePlayer are at the edge of overflow. | `HumScribeProcessorTests qa_state_hostile_huge_times_are_clamped` |
| QA-007 | Low | Import (JUCE readers) and its messages | ffmpeg files: RF64 WAV; 8 kHz MPEG-2.5 MP3; WAV truncated to 40 % (header longer than the file); 0-byte file | Load the available audio, or give an accurate message | RF64: "contains no audio". MPEG-2.5 MP3: "could not be read completely. The file may be damaged". The truncated WAV is rejected ("contains no audio") although 2.4 s are recoverable, a common result of a recorder crash. A 0-byte file says "could not be found" although it exists. A 50 % truncated MP3 is rejected outright, while a 50 % truncated FLAC loads, with zero padding. | `qa_import_ffmpeg_formats_and_alignment` covers RF64 and MPEG-2.5. The corrupt cases are logged by `qa_import_corrupt_and_odd_files_fail_cleanly`, which passes because the failures are clean. |
| QA-008 | Low (blocks release) | Installer `[Icons]`, staging | Silent per-user install | Every shortcut works | The "HumScribe User Manual" Start-menu shortcut points to `{app}\Docs\User-Manual.html`, which is not staged (the manual and release notes do not exist yet). The result is a broken shortcut. | Manual check in section 7 |
| QA-009 | Low | Voice and drum analysis at 192 kHz | Cancel 50 ms after starting a 600 s / 192 kHz analysis | ≤ ~50 ms | Up to **0.40 s** (voice) and **0.42 s** (drums) in the first stage. Later stages: 16 to 50 ms. | Same tests as QA-002 (`qa_cancel_latency_600s_192k` reports these too) |
| QA-010 | Low | Uninstaller | Silent per-user uninstall | No leftovers except user settings | The empty key `HKCU\Software\HumScribe Audio` remains (only the `HumScribe` subkey is removed), and so does an empty `%LOCALAPPDATA%\Programs\Common\VST3`. That folder is a shared standard location, so keeping it is defensible, and it may have existed before this test. | Manual check in section 7 |
| QA-011 | Low (docs/defaults) | `Settings.h` vs `Parameters.cpp` | Read the defaults | One documented default | `InstrumentSettings::minNoteMs` documents 110 ms (also the CLI default). The plugin passes its shared "Shortest note" parameter, which defaults to **90 ms**, so the plugin and the CLI disagree. On MAESTRO, 50 ms is better than either (section 5.3). | None (documentation) |

### Code-review observations (no failing test)

* **ONNX Runtime inside hosts.**
  * `onnxruntime.dll` is opened by absolute path with `LOAD_WITH_ALTERED_SEARCH_PATH`, and app-local VC runtime
    DLLs are shipped. This is good.
  * Risk: if the host process has already loaded an *older* `msvcp140.dll`, Windows reuses it by name. Recent MSVC
    builds of ONNX Runtime are known to crash in `std::mutex` against old `msvcp140`.
  * This was not testable here (no DAW). It is the top item for the FL Studio check.
* **Shutdown waits.**
  * `~Impl` calls `aiThread.stopThread(60000)`. A first AI check that is still loading ONNX Runtime (36 to 119 ms
    measured by the authors) blocks closing; this is acceptable.
  * The analysis worker's 20 s force-kill is the real risk (QA-002).
* **`MidiBuffer::addEvent` on the audio thread can allocate.** The authors already raised this; JUCE 9 still
  allocates when the host buffer is small.
* **Host bypass:** note-offs can be late when a host bypasses during playback (the authors' open item). Not
  re-tested, because no host was available.
* **Checked and found sound:**
  * `RtHandoff`: single producer, single consumer; retired objects are freed on the message thread.
  * `captureChunk` and `finishRecording`: the seq-cst flag handshake is correct.
  * `AnalysisWorker::post`, `cancel` and job IDs: stale results are dropped.
  * State restore of garbage XML and parameters.
  * `loadFile` mono mixdown, non-finite scrubbing and the 600 s limit.
  * Block sizes larger than `prepareToPlay`: process works in chunks of scratch size.
  * Sample-rate change mid-take: the take is stopped and its own rate kept.

## 5. Real-recording accuracy

**Method:**
* The metric is the authors' own `hs_test::matchNotes`: greedy one-to-one matching, onset ±50 ms, exact pitch,
  offsets ignored. For context we also report onset ±100 ms and pitch ±1 semitone.
* **Octave error rate:** the share of reference notes that have no exact-pitch match but have an estimate ±12 or ±24
  semitones away within ±50 ms.
* F1 is computed per file, then averaged over files.
* Each file is analysed once, and every setting is a re-decode, exactly like a knob move in the plugin.
* **"Default"** means the plugin's parameter defaults: Sensitivity 0.5, Shortest note 90 ms, Smoothing 0.5,
  One-note-at-a-time off.
* Code: `tests/qa/qa_real_recordings.cpp`. Error classification: `tests/qa/tools/failure_modes.py`, using `hs_cli`
  at the same defaults.

### Datasets

All come from official sources and were fetched with HTTP range requests (`tests/qa/tools/zip_range.py`), so only
the needed members of each archive were downloaded.
* About 345 MB was transferred in total (389 MB on disk), stored in the git-ignored `qa_data/`.
* No audio was committed.

| Set | Source | Licence | Used |
|---|---|---|---|
| **Choral Singing Dataset (CSD)**: H. Cuesta, E. Gómez, A. Martorell, F. Loáiciga, "Analysis of Intonation in Unison Choir Singing", ICMPC15/ESCOM10, 2018 | Zenodo record 2649950, `ChoralSingingDataset.zip` (1.07 GB archive) | CC BY-NC 4.0 | Singer 1 of each section (S/A/T/B) of *El Rossinyol* and *Niño Dios*: 8 tracks, 16.0 min of real solo singing, 1120 reference notes. Note annotations come from Tony and were corrected by hand. 162 MB on disk. |
| **IDMT-SMT-Drums V2**: C. Dittmar, D. Gärtner, "Real-time transcription and separation of drum recordings based on NMF decomposition", DAFx 2014 | Zenodo record 7544164, `IDMT-SMT-DRUMS-V2.zip` (287 MB archive) | CC BY-NC-ND 4.0 | All 14 *RealDrum* mixes (real acoustic kits, 4.1 min, 1289 hits) and all 70 *WaveDrum* mixes (sample-library kits) with XML annotations. *TechnoDrum* (synthesised) was skipped. 106 MB on disk. |
| **MAESTRO v3.0.0**: C. Hawthorne et al., "Enabling Factorized Piano Music Modeling and Generation with the MAESTRO Dataset", ICLR 2019 | `storage.googleapis.com/magentadata/datasets/maestro/v3.0.0/maestro-v3.0.0.zip` (108 GB archive) | CC BY-NC-SA 4.0 | The shortest **test-split** recording from each of six years (2004, 2008, 2009, 2011, 2014, 2015): 12.0 min, 7594 notes. The test split was chosen because Basic Pitch was trained on MAESTRO. Note counts were checked against an independent MIDI parser. 121 MB on disk. |
| Molina et al. 2014 singing-transcription set | RIUMA (Univ. Málaga) item `5256d1cf-…` / bitstream `a1038e3a-…` | CC BY-NC-ND 4.0 | **Not obtained.** At 21:04 to 21:18 UTC on 15 Nov 2026 the RIUMA DSpace REST API returned HTTP 500 for the item, bundle and bitstream endpoints. The download link returned HTTP 502 or the HTML app shell. A retry at 02:40 UTC timed out. The old `atic.uma.es/ismir2014singing` page now redirects to the group home page. |
| MIR-QBSH, MTG-QBH | Not used | n/a | MIR-QBSH has frame pitch only, not note onsets, and MTG-QBH has no note annotations. Budget went to note-annotated sets. |

### 5.1 Singing: Voice mode on CSD (8 real solo singers)

| File | Ref notes | P | R | **F1** | F1 ±100 ms | F1 pitch ±1 | Octave err. |
|---|---|---|---|---|---|---|---|
| ER soprano | 128 | 0.541 | 0.727 | 0.620 | 0.760 | 0.673 | 0 % |
| ER alto | 114 | 0.639 | 0.746 | 0.688 | 0.753 | 0.745 | 0 % |
| ER tenor | 120 | 0.497 | 0.742 | 0.595 | 0.662 | 0.669 | 0 % |
| ER bass | 104 | 0.425 | 0.519 | 0.468 | 0.580 | 0.563 | 0 % |
| ND soprano | 166 | 0.594 | 0.759 | 0.667 | 0.820 | 0.720 | 0 % |
| ND alto | 164 | 0.562 | 0.634 | 0.596 | 0.739 | 0.682 | 0 % |
| ND tenor | 166 | 0.561 | 0.639 | 0.597 | 0.654 | 0.710 | 0 % |
| ND bass | 158 | 0.269 | 0.247 | 0.257 | 0.396 | 0.330 | 0 % |
| **Mean, default** | | 0.511 | 0.626 | **0.561** | 0.671 | 0.636 | 0 % |
| **Best single setting** (sens 0.65, min 150 ms, smoothing 0.75) | | | | **0.610** | | | |

**Comparison:** the same singing through Instrument mode (Basic Pitch) scores mean F1 **0.349** at defaults, and
0.487 at best (sens 0.30, one note at a time). Voice mode is the right default for singing.

**Failure modes** (default settings, all 8 files: 1342 estimates against 1120 references, 696 matched):
* False positives:
  * 230 are timing errors: right pitch, 50 to 150 ms off. Part of this is annotation alignment; see the caveat below.
  * 190 are held notes split into fragments.
  * 177 are ±1 semitone (intonation or rounding).
  * 49 are other.
  * None are octave errors.
* Missed notes:
  * 321 have no estimated onset nearby: legato note changes are merged.
  * 103 were found at the wrong pitch.
* The two bass tracks are worst. ND bass has R 0.25: 108 of its 158 notes have no onset nearby, so legato low notes
  are merged.

**Caveat:** CSD annotates each *section*, not each singer: one note file per choir section. Small per-singer timing
differences therefore count against the ±50 ms metric. F1 at ±100 ms (0.671) shows the size of this effect. This is
choir singing, not humming. A real humming set with note annotations could not be obtained (see the Molina row).

### 5.2 Drums: Drums mode on IDMT-SMT-Drums

| Set | View | P | R | **F1 (default)** | Best (sens) |
|---|---|---|---|---|---|
| RealDrum (14 real kits) | Strict GM class (36/38/42) | 0.419 | 0.298 | **0.348** | 0.351 (0.20) |
| RealDrum | Open hat counted as hi-hat | 0.460 | 0.326 | 0.381 | 0.385 (0.20) |
| RealDrum | **Onset only** (class ignored) | 0.996 | 0.945 | **0.969** | 0.969 (0.50) |
| WaveDrum (70 sampled kits) | Open hat counted as hi-hat | 0.705 | 0.500 | 0.578 | 0.578 (0.65) |

**Confusion on real kits at defaults.** Rows are the reference; columns are the engine output within 50 ms. One
reference hit can count in more than one column.

| Ref | n | Kick 36 | Snare 38 | CHH 42 | OHH 46 | Tom 45 | None |
|---|---|---|---|---|---|---|---|
| Kick | 302 | 130 | 200 | 1 | 4 | 28 | 1 |
| Snare | 265 | 0 | 260 | 1 | 4 | 7 | 3 |
| Hi-hat | 722 | 99 | 622 | 1 | 34 | 30 | 1 |

**Failure mode:**
* Hits are detected almost perfectly, but each onset is labelled mostly "snare".
* Hi-hats are essentially never labelled hi-hat (QA-001), and kick plus hat combinations come out as kick plus snare.
* Octave error does not apply to drums.

### 5.3 Piano: Instrument mode on MAESTRO (test split)

| Recording (year, piece) | Ref notes | P | R | **F1** | F1 ±100 ms | F1 pitch ±1 | Octave err. |
|---|---|---|---|---|---|---|---|
| 2004 Debussy, Étude 7 (chromatic) | 1897 | 0.702 | 0.479 | 0.570 | 0.616 | 0.614 | 3.1 % |
| 2008 Scarlatti, K. 525 | 882 | 0.785 | 0.688 | 0.734 | 0.746 | 0.742 | 8.8 % |
| 2009 Scriabin, Op. 42 Nos. 4 & 5 | 783 | 0.614 | 0.816 | 0.701 | 0.748 | 0.710 | 2.8 % |
| 2011 Chopin, Op. 10 No. 9 | 1256 | 0.693 | 0.744 | 0.717 | 0.774 | 0.721 | 8.4 % |
| 2014 Scarlatti, K. 118 | 1376 | 0.803 | 0.866 | 0.833 | 0.869 | 0.840 | 1.6 % |
| 2015 Rachmaninoff, Op. 32 No. 8 | 1400 | 0.826 | 0.754 | 0.788 | 0.799 | 0.790 | 6.4 % |
| **Mean, plugin default** (sens 0.5, min 90 ms) | | 0.737 | 0.724 | **0.724** | 0.759 | 0.736 | 5.2 % |
| Engine/CLI default (min 110 ms) | | 0.745 | 0.695 | 0.711 | 0.750 | 0.723 | 5.3 % |
| **Best single setting** (sens 0.40, min 50 ms) | | 0.792 | 0.773 | **0.778** | 0.789 | 0.784 | 5.1 % |

**Failure modes** (plugin defaults, 7217 estimates against 7594 references):
* False positives:
  * 654 are timing errors (50 to 150 ms).
  * 520 are octave or harmonic errors.
  * 535 are other wrong notes.
  * 139 are fragments.
* Missed notes:
  * 1349 had an onset found but at another pitch, mostly in chords.
  * 909 had no onset found, mostly fast passages. The Debussy chromatic étude has recall 0.48.
* Shortest note at 90 or 110 ms drops fast repeated notes. 50 ms is better throughout the sweep.

## 6. Workflow tests through the processor (headless)

All in `tests/plugin/qa_*.cpp`, run by `HumScribeProcessorTests`. Logs: `results/plugin_qa_*.txt`.

| Test | Result |
|---|---|
| `qa_workflow_import_analyse_redetect_quantize_scale_export`: block size 441 → import → analyse → sensitivity 0 / 1 / 0.5 → C-major snap → 1/8 quantize at 120 BPM → undo/redo → export → parse → temp drag file | **Pass.** F1 1.0 on the synthetic melody. Every pitch was in the scale after the snap and every start was on the grid. 6 undo steps. The exported MIDI matches the document to tick resolution at 120 BPM on channel 1. |
| `qa_import_ffmpeg_formats_and_alignment`: 12 ffmpeg variants, each imported and analysed | **Fails (QA-003, QA-007).** Load, length (exact to one sample) and F1 1.000 were correct for 8-bit 22 kHz, 24-bit 5.1 at 48 kHz, 16-bit 8 kHz, 32-bit float 192 kHz stereo, 32-bit int 96 kHz, 16-bit big-endian AIFF, FLAC (24-bit, 48 kHz stereo) and Ogg Vorbis. MP3 (CBR and VBR) is 23 to 25 ms late. RF64 and the 8 kHz MPEG-2.5 MP3 are rejected. |
| `qa_import_corrupt_and_odd_files_fail_cleanly`: 13 cases (truncated, garbled or 0-byte WAV/MP3/FLAC, MP3 named `.wav`, Opus in `.ogg`, a folder named `.wav`, MP3 and FLAC at a Cyrillic and CJK path) | **Pass**: no crash or hang, every case under 20 ms, the previous session is kept on failure, and the Unicode paths load. The wording issues are in QA-007. |
| `qa_oversized_host_blocks_capture_and_playback`: prepared at 256, then random blocks of 1 to 20000 samples | **Pass**: the 3 s take is sample-exact, with 0 stuck notes. |
| `qa_playback_dense_notes_never_leave_stuck_notes` | **Fails (QA-005)**: 4 stuck keys. |
| `qa_state_hostile_huge_times_are_clamped` | **Fails (QA-006)**. |
| `qa_destroy_during_long_instrument_analysis_is_prompt` | **Fails (QA-002)**: 35 ms when destroyed 100 ms in (before resampling), **2819 ms** when destroyed 1 s in. |
| `qa_repeated_analyse_cycles_do_not_grow_memory`: 40 cycles × 3 modes of import, analyse and knob move on a 30 s clip | **Pass**: private bytes were 29.1 MB after 5 cycles and 22.9 MB after 40 cycles plus `clearSession`. The second reading is taken with the session cleared, so the comparison is slightly favourable; there is still no sign of a leak. |

The authors' own suites already cover recording at odd block sizes and rate changes, state round trips across
instances, cancel and start races, and destroying the processor mid-analysis with short clips. All of these pass
(section 3).

## 7. Plugin validation, Standalone, installer

* **pluginval 1.0.4, strictness 10:**
  * Build output `HumScribe.vst3`: **SUCCESS** (exit 0, 17 s). The 25 test groups ran, including editor,
    automation, state restoration, parameter thread safety and parameter fuzzing. The Steinberg VST3 validator group
    was skipped by pluginval because no validator path was given; none is available here.
  * Installed per-user bundle: **SUCCESS** (exit 0).
  * Logs: `results/pluginval/`, `results/pluginval_installed/`.
* **Standalone, 3 launches of the build:**
  * The main window appeared after 4.1 to 4.2 s. The delay comes from audio device opening: DirectSound and WASAPI
    windows exist before the main window.
  * It stayed up for 5 s and responded, at 68 to 70 MB private memory.
  * `CloseMainWindow` exited cleanly in 0.13 to 0.21 s with exit code 0.
  * The installed copy also launched and closed with exit code 0.
* **Installer:**
  * Build: `scripts/package-windows.ps1 -BuildDir build -SkipTests -SkipPluginval` staged correctly, then stopped at
    `Find-Iscc` because Inno Setup only exists in the main checkout. ISCC was then run directly: 18.2 MB setup in 19 s.
  * Install: `/VERYSILENT /SUPPRESSMSGBOXES /CURRENTUSER /NORESTART /TASKS=desktopicon` exited 0 in 3.7 s, with no
    admin rights. Results:
    * The VST3 bundle went to `%LOCALAPPDATA%\Programs\Common\VST3\HumScribe.vst3`, with `onnxruntime.dll` and the
      4 VC runtime DLLs in `x86_64-win`.
    * The app, the DLLs and `Docs` went to `%LOCALAPPDATA%\Programs\HumScribe`.
    * `HKCU\Software\HumScribe Audio\HumScribe` was written (Vst3Dir, Version), plus an HKCU uninstall entry.
    * Start-menu "HumScribe" works. Start-menu "User Manual" is **broken (QA-008)**. The desktop shortcut was created
      on the OneDrive-redirected desktop.
  * Uninstall: silent, exit 0.
    * The app folder, VST3 bundle, shortcuts, uninstall entry and `HumScribe` key were removed.
    * `%APPDATA%\HumScribe` (settings plus our marker file) was **kept**, as designed.
    * Leftovers are in QA-010.

## 8. Performance and leaks

* **Analysis cost on 600 s synthetic clips** (`hs_cli`; `results/long_clip_cost.txt`). This is the CLI path; the
  plugin's JUCE reader path was not profiled for peak memory.

| Clip | Voice | Drums | Instrument |
|---|---|---|---|
| 48 kHz | 12.2 s (49× real time), peak 375 MB | 15.7 s (38×), 346 MB | 20.4 s (29×), 341 MB |
| 192 kHz | 30.1 s (20×), 1035 MB | 32.6 s (18×), 1005 MB | 36.9 s (16×), 1000 MB |

* **Decode (knob move) on 600 s:** voice 6.6 to 8.5 ms, drums 0.2 ms, instrument 90 to 101 ms. Instrument
  re-decode at 100 ms per knob step is borderline for a "live" knob on long files.
* **processBlock per 512 samples at 48 kHz** (authors' metric test, re-run by QA):

| State | Mean | Max |
|---|---|---|
| Idle | 8 µs | 1.04 ms (one outlier) |
| Recording | 7 µs | 0.28 ms |
| Playing 16 notes plus the clip | 0.28 ms | 2.5 ms |

  The budget is 10.7 ms per block.
* **Cancellation latency:** see QA-002 and QA-009 (`results/cancel_latency.txt`).
* **Leaks:** none seen over 120 analyse cycles (section 6). This is a private-bytes measurement only. JUCE's leak
  detector is not active in Release builds, and no Debug build was run.

## 9. Not tested, and why

* **FL Studio and any other DAW:** none is installed on this machine. Not tested:
  * FL-specific behaviour: plugin scanning of the per-user VST3 folder, "smart disable", which stops `processBlock`,
    so preview and playback would not run, and the MIDI-out routing workflow.
  * Host bypass.
  * Loading ONNX Runtime next to a host's own VC runtime.
  * Drag and drop into a DAW.
* **Editor UI:** a placeholder on `main`, so out of scope. pluginval only opened it.
* **Real humming with note annotations:** the Molina 2014 set was unreachable (section 5). Singing accuracy is
  measured on choir singers, not hummers or whistlers.
* **Real-time recording through an audio interface:** not tested. Capture was tested with synthetic input through
  `processBlock`.
* **All-users (admin) install, upgrade over an older version, and a custom VST3 folder:** not tested. Only the
  per-user silent path was run.
* **Peak memory of the plugin's import path, and very long sessions** (hours of `processBlock` in a host): not
  profiled.
* **Hosts other than Windows; AU and CLAP:** not built here.

## 10. Reproducing

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHS_THIRD_PARTY_DIR="H:/FL STUDIO PLUGIN/third_party"
cmake --build build --config Release -- /m /v:m /nologo
# datasets (range requests, about 345 MB) into qa_data\ - see section 5 for the member lists
python -I tests\qa\tools\zip_range.py list <archive URL> [filter]
python -I tests\qa\tools\zip_range.py extract <archive URL> qa_data\<set> <member> ...
build\tests\Release\hs_tests_qa.exe qa_real            # accuracy tables (skip if qa_data is missing)
build\tests\Release\hs_tests_qa.exe qa_cancel          # cancellation latency (about 5 min)
build\plugin\Release\HumScribeProcessorTests.exe qa_   # processor QA tests (ffmpeg on PATH for the format tests)
```
