# HumScribe: independent QA report, pass 2 (release candidate)

* Date: 2026-11-16. Branch `worktree-agent-a557160dac910d4b0` (worktree
  `.claude/worktrees/agent-a557160dac910d4b0`). Base: `main` at `a1c7f28`, plus `4318962` (Standalone input
  unmute, `JUCE_DIRECTSOUND=0`), merged in before the release build.
* Raw logs for every number: `docs/qa/results2/`. New QA code: `tests/qa/qa_drum_generalisation.cpp`,
  `tests/qa/tools/qa_drum_overfit.py`, `tests/plugin/qa_ui.cpp`, `tests/plugin/qa_import2.cpp`,
  `tests/plugin/qa_perf.cpp`.
* No DAW is installed on this machine. Nothing in this report was verified inside FL Studio or any other host.

## 1. Verdict

**Release with known limitations, conditional on three things first: fix QA-101 (a small bounds or selection fix),
fix QA-010 (move one line in the `.iss` file), and have a human run a smoke test in FL Studio.** QA could not run
any DAW, and FL Studio is the priority host. Until those three are done, the verdict is "not ready".

* **The pass-1 blockers are fixed and verified by QA's own tests:**
  * Real-kit drum classification (QA-001): hi-hat recall 4.8 % → 95.6 %, kit-class F1 0.35 → 0.89.
  * Instrument cancellation (QA-002): 4.6–14.2 s → ≤ 49 ms; closing mid-analysis 2.8 s → 31 ms.
  * MP3 timing, drum Sensitivity, stuck notes, hostile times and the manual shortcut are also fixed.
* **Singing accuracy improved** from F1 0.56 to 0.69, with a small tuning/validation gap. Piano is unchanged
  at 0.72.
* **Packaging and install:**
  * The release builds and pluginval passes at strictness 10, on the staged and on the installed bundle.
  * The checksums verify.
  * The per-user silent install and uninstall work, and the installed Standalone starts and exits cleanly.
  * The editor is complete: every visible control is bound, there is no placeholder text, and the layout holds
    from minimum to maximum size.
* **Open issues (no Critical or High):**

  | ID | Sev. | Issue |
  |---|---|---|
  | QA-101 | Medium | Piano-roll selection can point past the notes after a re-detect, so an edit in that window could index out of bounds and crash the host. |
  | QA-102 | Medium | The release script, run as documented, always aborts at the test step on Windows 11 (PowerShell stderr handling). |
  | QA-010 | Low | Not fixed: a registry key is left after uninstall (ordering bug). |
  | QA-007 | Low | Partially fixed: a truncated WAV is still rejected. |
  | QA-011 | Low | Defaults still disagree. |
  | QA-103 | Low | Test-harness exit crash. |
  | QA-104 | Low | 2 build warnings. |
  | QA-105 | Low | The unmute overrides JUCE's mute checkbox; the change itself is judged correct. |
* **Over-fitting:**
  * The drum model's own validation used the same physical kit as its training data.
  * Leave-one-kit-out retraining shows the detectors still work on an unseen kit, but snare precision drops to
    0.60–0.64.
  * QA's own synthetic kit shows quiet hi-hats lost under a −45 dB noise floor.
  * Real-kit accuracy on a user's kit will be lower than the 0.89 measured here.

## 2. Environment

Same machine as pass 1: Windows 11 Pro 10.0.26200, AMD Ryzen 5 2400G (4C/8T), 32 GB, MSVC 19.44, JUCE 9.0.5,
ONNX Runtime 1.32.0, pluginval 1.0.4, Inno Setup 6.7.3 (portable), ffmpeg 9.0.1. Real data in
`H:\FL STUDIO PLUGIN\qa_data` (same files as pass 1, nothing new downloaded).

The Release build has **2 compiler warnings**, both C4996 (`fopen`) from `core/include/hs/WavIO.h`, which the
plugin now includes for the RF64 fallback (QA-104).

## 3. Baseline: the authors' suites, re-run by QA

| Suite | Result |
|---|---|
| hs_tests_core | 10/10 pass |
| hs_tests_dsp | 23/23 pass |
| hs_tests_ai | 30/30 pass |
| HumScribeProcessorTests, authors' tests | 30/30 pass |
| HumScribeProcessorTests, all (with QA pass 1 + 2) | 44 run, 42 pass, 2 fail: both are new QA pass-2 regression tests (QA-101, QA-007) |
| hs_tests_qa (pass-1 QA, DSP split evaluation, pass-2 QA) | 13/13 pass |
| HumScribeUiSnapshot | 66/66 checks pass |

Logs: `results2/hs_tests_*.txt`, `processor_tests_full.txt`, `hs_tests_qa_full.txt`, `ui_snapshot.txt`.

Two synthetic tests were relaxed by the DSP fix, and the change is disclosed in their comments:
`drums_velocity_ramp_is_monotonic` now ignores extra notes and checks only snares, and
`robust_sample_rates_8k_to_192k` now accepts up to 2 extra non-kick/snare notes. The reason given is that the
harness's white-noise snare looks like a snare plus a hi-hat to the new classifier. That is plausible, but see
section 7: these synthetic drum tests now run on the same generator the classifier was trained on, so they are no
longer an independent check of the classifier.

## 4. Regression status of QA-001 .. QA-011

| ID | Pass-1 sev. | Status | Evidence (QA's own checks) |
|---|---|---|---|
| QA-001 drums: real hi-hats labelled snare | High | **Fixed** (on the tested kits) | Hi-hat recall 4.8 % → **95.6 %**; RealDrum kit-class F1 strict 0.348 → **0.885**, hat-merged 0.381 → 0.910 (`qa_drums_real_hihat_classification` passes: recall 0.956, F1 0.910). Generalisation caveats in section 7. |
| QA-002 Instrument cancel/close blocks for seconds | High | **Fixed** | Cancel latency, 600 s clip, worst case: 48 kHz instrument 4.6 s → **49 ms**; 192 kHz 14.2 s → **32 ms**. Destroying the processor 1 s into a 600 s analysis: 2819 ms → **31 ms** (`qa_cancel_latency_600s_*`, `qa_destroy_during_long_instrument_analysis_is_prompt` pass). |
| QA-003 MP3 25 ms late | Medium | **Fixed** | CBR 192k, VBR 48 kHz stereo and 8 kHz MPEG-2.5 MP3: lag 0 samples against the WAV, same onset offset (+5.4 ms) as the WAV, length exact (`qa_import_ffmpeg_formats_and_alignment` passes). |
| QA-004 drum Sensitivity does nothing | Medium | **Fixed** | RealDrum, sens 0.20 → 0.95: precision 0.943 → 0.732, recall 0.815 → 0.919; hit count 493 → 818 on the tuning files, monotonic. Pass 1: F1 moved 0.351 → 0.348. |
| QA-005 stuck notes when the event buffer is full | Low | **Fixed** | 1024 events emitted, 0 keys held (`qa_playback_dense_notes_never_leave_stuck_notes`). Code reviewed: offs are retried, a note-on needs room for every pending off. |
| QA-006 hostile huge note times | Low | **Fixed** | A note at 1e12 s is dropped; timeline 1 s; export intact (`qa_state_hostile_huge_times_are_clamped`). |
| QA-007 import edge cases and messages | Low | **Partially fixed** | Fixed: RF64 loads, 8 kHz MPEG-2.5 MP3 loads, a 50 %-truncated MP3 loads its first 3.0 s with an "ends early" message, a real 0-byte WAV/MP3/FLAC says "is empty (0 bytes)" (`qa_import_real_zero_byte_files_say_empty`). **Not fixed: a truncated WAV is still rejected as "contains no audio" even when cut at 95 %** (2.4 / 4.2 / 5.7 s present, 0 loaded; `qa_import_truncated_wav_keeps_the_audio_that_is_there` fails). The DEVLOG claim "truncated files now load" holds for MP3, not WAV. Correction to pass 1: its "0-byte file says could not be found" case was a QA test artefact. `File::replaceWithData (…, 0)` deletes the file, so that case tested a missing file. |
| QA-008 broken Start-menu manual shortcut | Low (blocks release) | **Fixed** | After the silent per-user install, "HumScribe User Manual.lnk" points to `…\Programs\HumScribe\Docs\User-Manual.html`, which exists. The manual is self-contained: no external `src`/`href`, no scripts. |
| QA-009 voice/drum cancel up to 0.4 s at 192 kHz | Low | **Fixed** (63 ms worst) | 192 kHz worst: voice 0.40 s → 63 ms, drums 0.42 s → 50 ms. The 63 ms (voice, cancel 50 ms after start) is slightly above the ~50 ms brief rule but well inside the test's 250 ms limit. |
| QA-010 uninstall leftovers | Low | **Not fixed** | `HKCU\Software\HumScribe Audio` is still left behind (0 values, 0 subkeys). The uninstall log shows why: Inno Setup undoes `[Registry]` entries in reverse order, so the new `uninsdeletekeyifempty` line, which is listed last, runs first. `21:41:06.214 Deleting empty registry key: HKEY_CURRENT_USER\Software\HumScribe Audio` comes **before** `Deleting registry key: …\HumScribe Audio\HumScribe`, so at that moment the key is not empty. Fix: move the publisher line above the two `HumScribe` lines in `installer/HumScribe.iss`. The key already existed (empty) before this test, left by an earlier run. Check: `results2/uninstall.log`. |
| QA-011 Shortest-note default 110 ms (engine/CLI) vs 90 ms (plugin) | Low (docs) | **Not fixed** | `InstrumentSettings::minNoteMs` is still 110 ms, the plugin parameter still defaults to 90 ms. MAESTRO still prefers 50 ms (F1 0.778 at sens 0.40 / 50 ms vs 0.724 at defaults); CSD prefers 150 ms (0.704 vs 0.688). The DEVLOG lists it as open. |

## 5. New defects

Severity scale as in pass 1. Every listed regression test fails on this release candidate.

| ID | Sev. | Component | Reproduction | Expected | Actual | Regression test |
|---|---|---|---|---|---|---|
| QA-101 | **Medium** | Piano roll selection (`ui/PianoRoll.cpp`) | Select the last notes; the document is then replaced with fewer notes by a re-detect. The processor does this from its timer whenever a detection parameter changes, including host automation. A key press or velocity drag is handled before the document's async change message. | The selection is re-mapped or cleared before any edit uses it | The selection keeps indices past the end: **3 of 3 indices point past the 5 remaining notes.** `deleteSelected`, `nudgeSelection`, `markSelectionChecked`, `getSelectedVelocity` and `setSelectedVelocityLive` index `notes[(size_t) i]` without a bounds check. That is an out-of-bounds read or **write** (heap corruption, so a host crash) if an edit lands in that window. It needs automation or a knob move racing a key or mouse edit, so it is unlikely, but the consequence is a DAW crash. | `HumScribeProcessorTests qa_ui_selection_never_points_past_the_document` |
| QA-102 | **Medium** | Release script (`scripts/package-windows.ps1`) | `powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1`, the documented command, without `-SkipTests` | Builds, runs the suites, runs pluginval, packages | **Aborts on the first test suite every time on this machine**, whatever the test results. `hs_tests_ai`'s test `failure_other_onnxruntime_versions` deliberately loads `C:\Windows\System32\onnxruntime.dll`, which Windows 11 ships as ORT 1.17.1. That ORT writes "The requested API version [..] Current ORT Version is: 1.17.1" to stderr. Under Windows PowerShell 5.1 with `$ErrorActionPreference = 'Stop'`, native stderr redirected with `*>` becomes a terminating `NativeCommandError` (`results2/package_run1.log`). The release can only be built with `-SkipTests`, which also skips the test gate. Smaller issues: (1) the script does not pass `HS_THIRD_PARTY_DIR` and looks for pluginval and Inno Setup under the checkout, so in a worktree or clean clone it fails until you pre-configure and copy or link `tools/` (QA did both); (2) it runs `hs_tests_qa` unfiltered (cancel-latency tests about 2.5 min; with `HS_QA_DATA` set, the whole real-data evaluation); (3) the test logs are UTF-16; (4) `Compress-Archive` (PS 5.1) writes `\` path separators into the zip, which non-Windows unzip tools turn into file names like `Docs\User-Manual.html`. | `results2/package_run1.log` (manual) |
| QA-103 | Low | Test harness (`tests/plugin/PluginTestUtils.h`, lead-owned) | Any `HumScribeProcessorTests` test that creates the editor | Clean exit | The process ends with **STATUS_HEAP_CORRUPTION (0xC0000374)** after all tests passed. `HeapValidate` shows the heap is intact after every editor and processor lifecycle step (`qa_ui_editor_lifecycle_keeps_the_heap_valid`). The corruption happens only in static teardown: `pt::initJuce()` keeps JUCE in a function-local static, so JUCE shuts down after the statics JUCE created later have already been destroyed. Registering `shutdownJuce_GUI` with `atexit` after the first editor exists removes it (exit 0); with the env var `HS_QA_NO_ATEXIT_SHUTDOWN=1` it comes back. This is a harness issue, not a product one: the snapshot tool and the Standalone use a scoped initialiser and exit cleanly. The QA tests carry the workaround; any future editor test written by the authors will hit it. | `qa_ui_editor_lifecycle_keeps_the_heap_valid` with `HS_QA_NO_ATEXIT_SHUTDOWN=1` (exit code) |
| QA-104 | Low | Build (`core/include/hs/WavIO.h`) | Release build | `/W4`-clean (brief rule) | 2 × C4996 `fopen` in the plugin target, since the plugin now includes WavIO.h | Build log |
| QA-105 | Low (judgement) | Standalone input unmute (`4318962`, `ui/StandaloneAccess::unmuteInput`) | Open JUCE's audio settings in the Standalone, tick "Mute audio input" (shown under "Feedback Loop:"), restart | The user's choice is either respected or the checkbox is not offered | Every editor construction resets `shouldMuteInput` to 0. Verified on the installed app: with a fresh settings file, and with `shouldMuteInput` preset to 1, the value is 0 after a clean WM_CLOSE in all 3 launches. The checkbox therefore stays visible but is silently undone on the next launch. **Judgement: unmuting is the right call.** With JUCE's mute on, Record captures silence, and the feedback protection is really HumScribe's own Monitor parameter, off by default in the Standalone; `monitor_on_passes_input_and_off_mutes_it` confirms that with Monitor off the input does not reach the output. Remaining risks: (a) the JUCE checkbox contradicts the behaviour (hide it, or explain it in the manual); (b) a user who turns Monitor on with speakers next to the mic gets feedback. That is the user's choice, and the tooltip warns about it. | Manual (settings file after launch) |

## 6. Real-recording accuracy, pass 1 vs pass 2

Same files, metric and code as pass 1 (`tests/qa/qa_real_recordings.cpp`): onset ±50 ms, exact pitch, F1 averaged
over files, plugin defaults (Sensitivity 0.5, Shortest note 90 ms, Smoothing 0.5).

| Set | Metric | Pass 1 | Pass 2 | Best setting, pass 2 |
|---|---|---|---|---|
| CSD singing (8 singers), Voice mode | F1 / F1 ±100 ms / P / R | 0.561 / 0.671 / 0.511 / 0.626 | **0.688** / 0.797 / 0.693 / 0.685 | 0.706 (sens 0.35, min 150 ms) |
| CSD, by split (DSP agent's ER tune / ND validation) | F1 | ER 0.593, ND 0.529 | ER **0.696**, ND **0.681** | |
| CSD in Instrument mode (for comparison) | F1 | 0.349 | 0.349 (unchanged) | 0.487 |
| IDMT RealDrum (14 loops, one kit) | kit-class F1 strict | 0.348 | **0.885** | 0.887 (sens 0.35) |
| IDMT RealDrum | hat-merged F1 / onset-only F1 | 0.381 / 0.969 | **0.910** / 0.970 | |
| IDMT RealDrum | hi-hat recall | 4.8 % | **95.6 %** | |
| IDMT WaveDrum (70 loops), hat-merged | F1 | 0.578 | **0.926** (training data, see section 7) | |
| MAESTRO piano (6 test-split pieces), Instrument | F1 | 0.724 | 0.724 (unchanged; the engine did not change) | 0.778 (sens 0.40, min 50 ms) |

* Voice: octave errors are still 0. The DSP brief's target (F1 ≥ 0.70 at ±50 ms, ≥ 0.80 at ±100 ms) is **not
  quite met**: 0.688 and 0.797. The tuning/validation gap is small (0.696 vs 0.681), so this does not look
  over-fitted to ER. ND bass is still the weakest file (0.579).
* Correction to pass 1: the IDMT file names show **one** real kit (`RealDrum01_00..13`, 14 loops) and **two**
  sample sets (`WaveDrum01_*`, 10 loops; `WaveDrum02_*`, 60 loops). Pass 1 wrote "14 real kits" and "70 sampled
  kits", which overstated the kit diversity. This matters for section 7.

## 7. Drum classifier over-fitting check

The classifier is three logistic detectors with 42 features each (`core/src/dsp/DrumModel.h`). It was trained on
WaveDrum01 + WaveDrum02, RealDrum01_00..06 and the harness's synthetic kit (weight 10). The authors validate on
RealDrum01_07..13.

**Finding: the authors' validation split is not independent.** RealDrum01_07..13 is the same drum kit, room and
microphones as the training files 00..06. The small tune/validation gap the DSP agent reports (strict F1 0.910 vs
0.860) therefore shows generalisation to new *patterns* on a known kit, not to a new kit. In addition, the
synthetic drum unit tests (`tests/dsp/test_drums.cpp`) use the same generator as the synthetic training data,
so they no longer test the classifier independently.

QA ran three checks on material the shipped model has not seen:

**(a) Leave-one-kit-out retraining** (`tests/qa/tools/qa_drum_overfit.py`). This reuses the authors' features,
weights and optimiser, holds whole kits out, and measures per-onset detector P/R/F1 at 0.5 on onsets with
salience ≥ 1 (`results2/drum_leave_kit_out.txt`):

| Detector F1 on RealDrum01 (00-06 / 07-13) | low drum | snare | hat family |
|---|---|---|---|
| Authors' split (RealDrum 00-06 in training) | 0.86 / 0.90 | 0.82 / 0.86 | 0.97 / 0.97 |
| **RealDrum01 never seen** (train: WaveDrum + synth) | 0.87 / 0.93 | **0.72 / 0.77** (P 0.60 / 0.64) | 0.93 / 0.92 |
| WaveDrum01 held out: F1 on WaveDrum01 (low / snare / hat) | 0.92 | 0.93 | 0.91 (in training: 0.92 / 0.93 / 0.93) |
| WaveDrum02 held out: F1 on WaveDrum02 | 0.87 | 0.83 | 0.95 (in training: 0.92 / 0.86 / 0.96) |

On an unseen real kit the detectors still work. Hi-hat drops a little (0.97 → 0.92). The snare detector loses the
most: on that kit it fires on many non-snare onsets (precision 0.60–0.64). Expect real-kit F1 on a user's own kit
to land noticeably below the 0.885 measured on RealDrum01. This is a per-onset proxy, not the end-to-end F1.

**(b) A synthetic kit built by QA** with different recipes from the harness: a 140→48 Hz sine kick, a
185/330 Hz tone with band-limited noise snare, and 808-style detuned square partials for the hats. It was run at
44.1/48/96 kHz, 96/128 BPM, and −70/−45 dB noise (`qa_drums_independent_synthetic_kit`, a bar of 0.80 fixed in
advance): mean hat-merged F1 **0.849** (pass). Kick and snare recall are 1.00 everywhere. **Hi-hat recall is the
weak point: 0.64 overall, and 0.39–0.47 at 44.1/48 kHz with a −45 dB noise floor** (0.70–0.78 with a −70 dB
floor; 0.81–0.95 at 96 kHz). Quiet hats in a hissy home recording are likely to be lost. This is a limitation,
not a filed defect: no real noisy data was available to confirm it.

**(c) Degraded copies of the held-out RealDrum01_07..13** made with ffmpeg (`qa_drums_real_degraded_variants`,
pass bar: no drop > 0.15 F1 against clean, fixed in advance; hat-merged F1):

| clean | −18 dB | +6 dB (clipped) | pink noise −40 dB | reverb (`aecho`) | MP3 128k | 22.05 kHz | 96 kHz | 8 kHz |
|---|---|---|---|---|---|---|---|---|
| 0.891 | 0.895 | 0.890 | 0.903 | 0.878 (kick R 0.78 → 0.68) | 0.895 | 0.857 (hat R 0.94 → 0.82) | 0.891 | 0.425 (no hats: content above 4 kHz is gone; expected) |

The classifier is robust to level, clipping, moderate noise, MP3 and rate changes on a kit it knows. Reverb costs
kicks; 22.05 kHz costs hats.

**Summary:** QA-001 is fixed for the tested material, and the model is not grossly over-fitted. Accuracy on an
unseen acoustic kit is untested end to end, and the leave-kit-out proxy suggests snare precision is the first thing
to suffer. A second real kit (for example IDMT TechnoDrum or another dataset) is needed before claiming real-kit
accuracy in the manual.

## 8. UI review

Tools: the authors' `HumScribeUiSnapshot` (66/66 checks; 23 scenes reviewed as PNG) and QA's `qa_ui.cpp`, which
drives the editor with the **real** processor.

* **Every visible control is bound** (`qa_ui_every_visible_control_is_bound`, pass). The test walks the component
  tree in all 4 modes × Advanced open/closed × 820×540 / 980×640 / 1600×1000. That is 480 control checks: buttons
  have an action or toggle a parameter, sliders and combo boxes move a parameter (or have a value callback). It
  found **0 unbound, 0 without an accessible name, 0 outside their parent, 0 overlapping, 0 placeholder texts**.
  Code reading matches: all 17 APVTS parameters have a control (mode in the header; the rest in Advanced). The mode
  switch, the Tempo Auto/Manual control and the Octave stepper use `ParameterAttachment`. The clip light is
  clickable.
* **Real workflow through the editor** (`qa_ui_real_workflow_through_the_editor`, pass). Run on a real IDMT drum loop
  (Drums mode) and a real CSD singer (Voice mode):
  * Import makes Analyze the emphasised step. Clicking the Analyze step button analyses ("Found 111 notes." /
    "Found 162 notes."; the count matches the document), and Export becomes emphasised.
  * A synthetic double-click on the empty grid adds 1 note. A synthetic drag moves a note one row (Kick → Snare
    lane; one semitone down). The start snaps to the 1/16 grid during the move, 45–57 ms here, which is the
    designed snap behaviour.
  * Two clicks on the toolbar's Undo button restore the original count. The exported MIDI note count equals the
    document.
  * PNGs: `build/tests/output/plugin/qa_ui/flow_*.png`. Drum lanes, "unsure" markers, waveform, tempo (120.2 BPM
    found) and status line all reflect the real analysis.
* Language is plain throughout ("Found 111 notes. Step 3: drag Export MIDI into your DAW, or click it to save.").
  Layout holds at min size, max size and 200 % render scale (`12_min_size`, `13_max_size`, `14_scale_200`).
  Cosmetic: a nested parenthesis in the setup guide's AI error line ("Not available (The AI runtime
  (onnxruntime.dll) could not be loaded).").
* Paint with 2,000 notes over 10 minutes: 7.5 ms (fit) / 3.2 ms (zoomed).
* **Defect found:** stale selection after an async document change (QA-101).
* **Cannot be verified without a human or a host:** real mouse and keyboard behaviour (focus, key handling, the
  host eating Space or Delete), real 200 % DPI windows, drag-and-drop of the MIDI file into FL Studio, file
  choosers (Record in Import mode and Export open native dialogs; QA did not click them), tooltips, and the look
  on a real display.

## 9. Code review since pass 1

Scope: `git diff ae148b0..HEAD -- core plugin` (whitespace-insensitive: about 6,700 lines added, mostly the UI)
plus `4318962`.

* **Resampler (QA-002/009).** The polyphase path for integer rate pairs is correct: kernel phase = fractional
  position, taps `base−L..base+L`, edges handled. It polls cancellation every 16,384 outputs. The filter bank is at
  most about 2.4 M floats (10 MB) for the supported 8–192 kHz range. The DSP engines now share this resampler
  (16 zero crossings, β 8.6, cutoff 0.94; the old DSP copy was 12 / 7.5 / 0.92); the DSP tuning was done after
  that change. Sound.
* **Import (QA-003/007).** The MP3 gapless parser handles ID3v2, Xing/Info, LAME/Lavc/GOGO, plausibility limits,
  and the frame-count length. The tolerant short-read loop keeps decodable audio. Issues:
  * Truncated WAV is still rejected: JUCE reports length 0, so the new fallback never runs (QA-007).
  * `loadRf64` loads the whole file and then copies it into a `std::vector` on the message thread (2× memory, up
    to 4 GB).
  * Files over 2 GB are refused with "Files up to 10:00 can be imported", which is misleading for a short
    multichannel file.
* **NotePlayer (QA-005), NoteDocument (QA-006), MidiFile tick guard.** Correct.
* **Bypass (`processBlockBypassed`).** Audio-thread safe apart from the known `MidiBuffer::addEvent` allocation.
* **Drums.** The new per-onset 1024-point band FFTs run without a cancellation poll inside the peak loop. At about
  10 onsets per second this is milliseconds, so it is fine. Strength is the minimum of three cues and is monotonic
  in Sensitivity (QA-004 confirmed).
* **Voice.** The pitch-stability voicing could admit steady tonal background (hum, a held synth pad) as voice. That
  is not measured here (no such data); the authors' "no notes on noise" tests pass. The new merge loops are
  O(n²) in segments in the worst case; for 10-minute takes that is negligible.
* **Editor and threads.** UI state is read on the message thread. File-chooser callbacks use `SafePointer`. Timer
  at 30 Hz. No audio-thread work in the UI. The one real issue is QA-101.
* **`4318962` Standalone unmute and `JUCE_DIRECTSOUND=0`.** `unmuteInput()` only acts when a
  `StandalonePluginHolder` exists, so it is a no-op in the VST3. It runs on the message thread in the editor
  constructor; `Value::setValue` triggers the holder's `valueChanged`, which writes the atomic `muteInput`. That is
  thread-safe. Judgement in QA-105. `JUCE_DIRECTSOUND=0` leaves the Standalone with WASAPI only (no ASIO in this
  build either). That is fine on Windows 10/11, but users of old DirectSound-only drivers lose them. Untested: no
  such hardware.
* **Installer.** The `[Registry]` ordering bug behind the remaining QA-010 leftover is described in section 4.
* **Packaging script.** See QA-102.

## 10. Release build, checksums, installer

* **Package script.**
  * Run 1, as documented: aborted at `hs_tests_ai` (QA-102), in 236 s including the build.
  * Run 2, `-SkipTests`: exit 0 in 43 s. It ran pluginval strictness 10 on the staged bundle (**SUCCESS**,
    `results2/pluginval_staged.txt`) and built the installer with ISCC (19.3 s) plus the zip.
  * Preparation: `build\release` was pre-configured with `HS_THIRD_PARTY_DIR`, and `tools\pluginval` and
    `tools\innosetup` were linked (git-ignored junctions) to the main checkout's copies.
* **Release-build suites, run by QA without the script's PowerShell wrapper**
  (`results2/release/*.txt`): core 10/10, dsp 23/23, ai 30/30, HumScribeProcessorTests 45 run / 43 pass. The 2
  failures are the QA-101 and QA-007 regression tests, the same as in the dev build; all 30 authors' tests pass.
* **Checksums.** `dist\SHA256SUMS.txt` verified independently with `sha256sum -c` (after stripping CRLF): both
  **OK**.

  | File | Size | SHA-256 |
  |---|---|---|
  | HumScribe-1.0.0-Windows-x64-Setup.exe | 18,421,982 | `62b0ff0d70f598a925c1320e21181e00abab2ce94785c1500f46875e25d57c96` |
  | HumScribe-1.0.0-Windows-x64.zip | 24,758,008 | `923c29a0c0d6e327ae75a644c4eb1e98287609a3640376130a347229c9692bc3` |

  **These checksums are for `4318962`.** `main` has since gained `a9bc5da`, a docs-only commit: README, release
  notes, performance and DAW reports, VERSION, and a one-line manual change about Shortest note (QA-011). The
  script stages `docs/Release-Notes.md` and the manual into the installer, so the final installer's checksums will
  differ. The product sources are unchanged by that commit. QA did not rebuild or review it.

  The plugin binary is identical in the build output, the stage and the installed bundle (SHA-256 `3de0fc5c…`).
  The installed `HumScribe.exe` matches the stage (`6364d59d…`). The installer and binaries are **not
  code-signed**, so Windows SmartScreen will warn.
* **Per-user silent install** (`/VERYSILENT /SUPPRESSMSGBOXES /CURRENTUSER /NORESTART /TASKS=desktopicon`, no admin):
  exit 0 in 4.8 s.
  * VST3 bundle installed to `%LOCALAPPDATA%\Programs\Common\VST3\HumScribe.vst3`, with `onnxruntime.dll` and the
    4 VC runtime DLLs in `x86_64-win` and `moduleinfo.json`.
  * App, DLLs and `Docs` (manual, install guide, licences) installed to `%LOCALAPPDATA%\Programs\HumScribe`.
  * Registry: `HKCU\Software\HumScribe Audio\HumScribe` (Vst3Dir, Version) and an HKCU uninstall entry
    "HumScribe 1.0.0".
  * Shortcuts: Start-menu "HumScribe" and "HumScribe User Manual", and the desktop shortcut (OneDrive desktop).
    All 3 targets exist (QA-008 fixed).
* **pluginval on the installed VST3:** strictness 10, in-process, **SUCCESS**, exit 0 in 18 s, 25 test groups. The
  Steinberg validator group is skipped because no validator path is available (`results2/pluginval_installed/`).
* **Installed Standalone, 3 launches:**
  * Main window after 5.7 / 5.1 / 5.0 s. A release-build test run was using the CPU at the same time, so these
    times are pessimistic. The lead measured 4.1–4.9 s.
  * Responding after 5 s; private memory 89–92 MB.
  * `CloseMainWindow` (WM_CLOSE) exits in 0.18–0.19 s with **exit code 0**.
  * `shouldMuteInput` = 0 after every clean close, including when it was preset to 1 (QA-105).
  * The user's `%APPDATA%\HumScribe\HumScribe.settings` was backed up before these runs and restored after.
* **Silent uninstall:** exit 0 in 2.3 s.
  * Removed: the app folder, the VST3 bundle, all 3 shortcuts, the uninstall entry and the `HumScribe` key.
  * Kept, as designed: `%APPDATA%\HumScribe`.
  * **Left over:** `HKCU\Software\HumScribe Audio` (QA-010 not fixed, ordering bug), and the empty shared
    `%LOCALAPPDATA%\Programs\Common\VST3`, which existed before the test.

## 11. Performance and leaks

* processBlock per 512 samples at 48 kHz (authors' metric test, re-run): idle 6.4 µs mean / 144 µs max; recording
  4.8 µs / 15 µs; playing 16 notes plus the clip 251 µs / 1013 µs. Budget 10.7 ms.
* Cancellation and destroy latency: section 4 (QA-002/009).
  Release build: 5.6 / 47 µs, 6.1 / 41 µs, 200 / 598 µs.
* Repeated analysis (pass-1 test, 40 cycles × 3 modes on 30 s): private bytes 56.4 MB after 5 cycles, 45.4 MB after
  40 cycles (release build: 54.1 → 43.3 MB). No growth.
* **5-minute workflow through the real processor** (`qa_perf_5min_workflow_all_modes`, release build,
  `results2/release/processor_tests.txt`). Input: a 300 s, 48 kHz stereo 24-bit WAV (hummed melody over a drum loop).
  Steps: import, then analyse, then 20 Sensitivity moves with re-detect, then export.

  | Mode | Import | Analyse (CPU) | Per knob move | Export | Notes |
  |---|---|---|---|---|---|
  | Voice | 0.19 s | 5.2 s (5.2 s) | 43 ms | 0.8 ms | 600 |
  | Drums | 0.18 s | 6.8 s (6.8 s) | 71 ms | 0.8 ms | 846 |
  | Instrument | 0.18 s | 7.3 s (15.3 s, multi-threaded ONNX Runtime) | **148 ms** | 0.7 ms | 600 |

  * This ran while the install, pluginval and Standalone checks were using the machine, so the times are upper
    bounds.
  * The re-detect cost includes building the note list, the document update and the change messages, not only the
    engine decode.
  * 148 ms per Instrument knob step on a 5-minute clip means the knob visibly lags (pass 1 measured 90–101 ms for
    the decode alone on 600 s).
  * Process private bytes rose by 94 MB while working on the 5-minute clip, from a baseline of 171 MB left by
    earlier tests. The peak working set of the test process was 455 MB, set by earlier 600 s tests.
  * **30 further analyse and re-detect cycles on the 5-minute clip: +1.7 MB.** No leak seen.
* Leak detection is private-bytes based only. JUCE's leak detector is inactive in Release, and no Debug build of
  the plugin tests was run. The snapshot tool's Debug assertion and leak capture exists but was not run by QA.

## 12. Not tested

* **FL Studio and every other DAW.** None is installed. Not tested:
  * plugin scan of the per-user VST3 folder;
  * FL's "smart disable";
  * MIDI-out routing;
  * drag and drop of the MIDI file into FL;
  * host bypass and automation, including the QA-101 race in a real host;
  * Space and Delete key handling inside a host window;
  * loading `onnxruntime.dll` next to a host's VC runtime.

  This machine has `C:\Windows\System32\onnxruntime.dll` 1.17.1 (shipped with Windows 11). The plugin loads its
  own copy by absolute path, and the authors' AI tests cover the wrong-version case, but behaviour inside a host
  process that already loaded the system copy was not tested.
* **A real mouse, keyboard, display and DPI.** All UI interaction was synthetic (component-level events) or code
  reading. File choosers were not opened.
* **Real-time recording through an audio interface** in the Standalone or a host. The unmute fix was verified only
  through the settings file, not by recording a microphone.
* **Accuracy on an acoustic drum kit other than IDMT RealDrum01, on beatboxing (the manual names it), on real
  humming or whistling** (CSD is choir singing), and on noisy home recordings. Drum hats under hiss are weak on
  synthetic audio (section 7b).
* **The Steinberg VST3 validator** (pluginval skips it without a validator path).
* **All-users (admin) install, upgrade over an older version, a custom VST3 folder, and the interactive installer
  pages.**
* **Debug-build leak and assertion runs; hours-long host sessions.**
* **Licensing.** JUCE is dual-licensed (AGPLv3 or commercial). A closed-source commercial release needs a
  commercial JUCE licence. That is not a QA check, but it is noted for the release decision.

## 13. Reproducing

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHS_THIRD_PARTY_DIR="H:/FL STUDIO PLUGIN/third_party"
cmake --build build --config Release -- /m /v:m /nologo
$env:HS_QA_DATA = "H:\FL STUDIO PLUGIN\qa_data"; $env:HS_DSP_DUMP = "1"
build\tests\Release\hs_tests_qa.exe                     # accuracy, drum generalisation, cancel latency, feature dump
python -I tests\qa\tools\qa_drum_overfit.py             # leave-one-kit-out (reads build\tests\output\dsp_drum_features.csv)
build\plugin\Release\HumScribeProcessorTests.exe qa_    # processor + editor QA tests (ffmpeg on PATH)
build\plugin\Release\HumScribeUiSnapshot.exe            # PNGs in build\tests\output\ui
# Release: pre-configure build\release with HS_THIRD_PARTY_DIR, link tools\pluginval and tools\innosetup, then:
powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1 -SkipTests   # without -SkipTests: QA-102
```
