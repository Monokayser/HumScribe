# Development log

## 2026-11-15

**Phase 1 — reference video.** Read the full auto-caption track and eleven frames of
<https://www.youtube.com/shorts/M2GHiD0HtUo> (noteGRABBER2 in FL Studio) and the product
site. Requirements written to `docs/design/Reference-Video-Analysis.md`.

**Phase 2 — skills and research.** No relevant skills on the account or in the plugin
directory; community JUCE skills evaluated and not installed (unvetted, pre-JUCE-9). Stack
chosen: JUCE 9.0.5, VST3 + Standalone, pYIN for voice, Basic Pitch (ONNX Runtime 1.32) for
polyphonic, band-wise onset + rule classifier for drums. See `docs/design/Research-and-Skills.md`.

**Environment findings.** MSVC Build Tools 2022 present; CMake only inside Build Tools; no
DAW installed (FL Studio ASIO driver only); Inno Setup absent.

**Phase 3 — architecture.** Two-stage engine (analyse once, decode on every knob move),
JUCE-free `hs_core`, frozen contracts in `core/include/hs` and `plugin/Source/PluginProcessor.h`.
See `docs/developer/Architecture.md`.

**Skeleton.** Dependencies fetched by `scripts/fetch-deps.ps1` (model checksum verified).
Lead-owned code written: resampler, MIDI file writer/reader, note ops, engine facade, CLI,
test harness with synthetic hum/piano/drum generators, parameters, note document.
`hs_tests_core`: 10 tests. First run found a half/double-tempo error in
`estimateTempoFromNotes` (90 BPM pattern reported as 180); the tempo prior was tightened
and documented as an inherent ambiguity.

**Agent interruptions.** The first four implementation agents (on Fable 5.2) were stopped
twice by account usage limits, first the 5-hour limit and then the Fable weekly limit,
before saving more than the AI agent's Python reference script and data. That work was merged.
Agent briefs were moved into `docs/history/briefs/` and a commit-early rule was added. The session
switched to Opus 5.5 and all four agents were restarted on it.

**Installer.** Inno Setup 6.7.3 downloaded with its SHA-256 and Authenticode signature
checked, then installed in portable mode under `tools\innosetup`, which is git-ignored.
`installer\HumScribe.iss`: VST3 always installed, standalone optional, a VST3 folder page,
"all users" (admin) or "me only" (no admin) install, and %APPDATA% settings kept on uninstall.
Verified with a placeholder build: a silent per-user install placed the bundle,
`onnxruntime.dll`, the app and the docs; a silent uninstall removed them and the registry key,
and a marker file in `%APPDATA%\HumScribe` survived. Fixed one ISPP error, where a line that
began with `#13#10` was parsed as a directive.

**Runtime dependencies.** The plugin links the C runtime statically and imports only
system DLLs, but `onnxruntime.dll` imports MSVCP140, MSVCP140_1, VCRUNTIME140 and
VCRUNTIME140_1. Packaging therefore places app-local copies of these four DLLs next to it.

## 2026-11-16

**Limit stop #3 (Opus 5-hour).** All four agents stopped again, this time with real code but
mostly uncommitted. The lead committed each worktree before resuming. From here at most two
heavy agents run at a time.

**AI merged.** Basic Pitch on ONNX Runtime 1.32 loaded dynamically: posteriorgrams
bit-exact with Python at batch 1, identical notes, 41× real time, load 36–119 ms, idle
+1.3 MB with the CPU arena off. Lead re-ran `hs_tests_ai`: 30/30. The sensitivity mapping
was widened to onset 0.85→0.5→0.15 and frame 0.55→0.3→0.15 (documented in `Settings.h`).

**Processor merged.** Lead re-ran `HumScribeProcessorTests`: 29/29. Instrument mode
end-to-end gives F1 1.0 on synthetic piano. `processBlock` per 512 samples: idle about 6 µs,
recording about 8 µs, playing 16 notes plus the clip about 0.2 ms mean and 0.6 ms max. The
agent reported pluginval strictness 10 SUCCESS.

Open items it raised, for the QA phase:
- Host bypass uses JUCE's default, so note-offs are delayed if a host bypasses during
  playback. Fix: add a bypass parameter, which is a lead-owned header change.
- `MidiBuffer::addEvent` may allocate if the host's MIDI buffer is small.
- The capture FIFO holds about 11 s at 48 kHz; if the drain thread stalls longer than
  that, audio is dropped and the user gets a warning.
- A re-detect gesture and an editor drag gesture can fold into one undo step. The UI agent
  was told to guard against this.

**UI merged.** The lead re-ran the snapshot tool: 66/66 checks pass. Paint takes 7.8 ms
with 2,000 notes over 10 minutes. Real-processor screens (`20_real_loaded`, `21_real_analyzed`)
were reviewed. pluginval strictness 10 passes with the real editor. Host bypass now releases
sounding notes immediately (`processBlockBypassed`, test `bypass_during_playback_...`).

**QA pass 1** (independent agent, real recordings) verdict: not ready.
Real-data F1 values:
- singing (CSD): 0.56
- piano (MAESTRO): 0.72
- drum kit-class (IDMT): 0.35; onsets alone 0.97

Defects found: 2 High, 2 Medium, 7 Low.

Lead fixes:
- QA-002/009: the shared resampler is now polyphase for integer rate pairs and cancellable,
  and DSP sanitize is cancellable. Worst cancel latency went from 4.6 s to 17 ms at 48 kHz and
  from 14.2 s to 50 ms at 192 kHz; 192 kHz analysis is 1.2 to 2.2x faster.
- QA-003: MP3 gapless tag (LAME/Lavc). Encoder delay plus the 529-sample decoder delay and the
  padding are trimmed, and the Xing frame count caps the length. MP3s are now sample-aligned
  with the WAV.
- QA-005: a note-on is only started when every sounding note can still get its note-off in
  the block, and an off that cannot be queued is retried.
- QA-006: notes starting after 1 h are dropped and longer ones clipped; MIDI ticks that would
  overflow 32 bits are skipped.
- QA-007: RF64 fallback reader; short or over-estimated reads keep what decodes (truncated
  files and 8 kHz MPEG-2.5 MP3 now load); empty files get a specific message.
- QA-008: the manual is now shipped. QA-010: the publisher registry key is removed if empty.

Open: QA-001/004 and voice accuracy on real singing (DSP agent), QA-011 (defaults, pending
that agent's recommendation).

**QA pass 3 fixes (2026-11-22).** QA pass 3 verdict: release with known limitations; no regressions,
and the lead's fixes for QA-202/203/204/206/207 were verified. Fixed the rest:
- QA-201 (Medium): strict snapping to the detected key lowered note F1 on real singing (0.688 →
  0.626) even though the key was right in 8/8 files, because almost every out-of-key note was really
  sung. A dump of the moved notes showed that every note it fixed was shorter than 0.2 s, and most
  it broke were held notes or a minor key's raised 6th/7th. New `hs::correctStrayNotes`: only
  out-of-key notes shorter than 0.2 s, in a pitch class with under 8 % of the performance, when the
  key confidence is at least 0.5; minor keys accept the raised 6th and 7th. Singing F1 with auto on:
  0.695 (off 0.688; 8 notes fixed, 1 broken). On piano it still lowered F1 (0.724 → 0.698), so auto
  correction now applies in Voice mode only; Instrument mode shows the key and keeps manual Key/Scale.
- QA-205: the playhead may go past the end (as far as the piano roll shows), so a phrase can be
  pasted after the last note. QA-208: LV2 preset named "Default"; LV2 documented as stereo only.
  QA-209: the meter never grows past the space left. QA-210: peak limiter (−1 dBFS, ~150 ms
  release) on the preview synth. QA-211: an all-muted export is refused with a message.
  QA-212: `/nodeReuse:false` in the packaging build. `decode_speed_30s` checks the best of 15 runs.

**1.1.0: layer separation and full screen (2026-11-22).** Request: separate imported songs into
vocals, background music and individual layers automatically, then find the notes of each; add a
full-screen button. Model choice: Demucs separates best, but its author states that the licence of
its weights is unclear (research-only training data; the 6-stem model likely non-commercial), so it
was not shipped. Spleeter (Deezer, MIT, trained on Deezer's own data) 5 stems was used instead. No
trustworthy 5-stem ONNX export existed, so `tools/python/convert_spleeter.py` rebuilds the five
U-Nets in PyTorch from Deezer's checkpoint, checks them against the original TensorFlow graph
(relative difference below 1.2e-5) and exports one ONNX graph that outputs the final ratio masks
(98 MB with 16-bit weights). `hs::StemSeparator` does the STFT, masking and inverse STFT in C++ and
streams the output; it matches Spleeter's TensorFlow pipeline to 107-117 dB. On a real mix (CSD
singer + IDMT drums + MAESTRO piano) the SDR gains are +13.1 dB vocals, +12.5 dB drums, +6.7 dB
piano, and the sung melody's F1 rises from 0.109 (Voice mode on the mix) to 0.600 (vocal layer).
The processor keeps one note document per layer (with its own undo history), swaps the shown layer's
audio and notes, exports one MIDI track per layer (drums on channel 10), and saves every layer's notes
in the project. Layer audio lives in a per-session temp folder, deleted with the session. The model
is an installer component, downloaded by `fetch-deps.ps1` from the `models-1` release because it is
too large for git. Also: the GitHub CI build was broken because ONNX Runtime's GitHub release
downloads disappeared; dependencies now come from Microsoft's NuGet package (byte-identical DLL).
Version bumped to 1.1.0.

**1.2.0: smart correction, All tracks, faster and fuller separation (2026-11-22).** The user asked for
a better automatic pitch and scale correction, better and faster separation, and the original song
visible next to the separated tracks. Correction: an out-of-tune singing benchmark was added (the 8
real CSD melodies as the intended notes, hummed by the test synthesizer with per-note errors of sd
30 cents, one note in five missed by 50-95 cents, the take 20 cents flat). The old Gentle rule never
fired on it: a 30 s melody with accidentals gives key confidence 0.30-0.50, below its 0.5 gate.
Smart uses the pitch track: for an off-key note it takes the median sung deviation (tuning removed)
and moves the note to the in-key neighbour it leaned toward by at least 0.3 semitone; gate 0.2.
Sweeps over gate 0.2/0.3 and lean 0.25-0.4: best balance at 0.2 / 0.3 (out-of-tune 0.738 → 0.775,
real CSD 0.688 → 0.691). Smart is now on by default in Voice mode. Separation: the user chose to
offer both an improved Spleeter and Demucs v4. The Demucs conversion (downloading Meta's weights and
loading them with PyTorch) was blocked by the session's safety check, so Demucs is waiting for the
user's decision; Spleeter got the speed and quality work. All tracks: NoteList items now carry their
own channel and drum flag so several layers play together; a TracksView draws one lane per track.

**1.3.0: size and speed (2026-11-23).** Request: optimise size and performance, run every test,
rebuild. 94 of the installer's 104 MB were the separation model, already behind solid LZMA2/max
compression. Measured options on the real QA mix: all convolutions int8 with per-channel scales:
49.3 MB but vocals 10.14 → 8.77 dB SDR; per-kernel scales: 53.2 MB, still 8.58 dB; int8 only for layers
with 200k+ / 120k+ / 60k+ / 20k+ weights: 54.1 / 54.1 / 53.6 / 53.3 MB, all at full quality. The loss came
from the tiny first/last layers. Chosen: 60k+ (53.6 MB). Batching 2 or 4 segments per Run: no gain.
Layers 35 dB below the mix are treated as silent (the empty bass layer of the QA mix is -42.3 dB, real
parts -4.8 to -9.2 dB): 3 minutes 36.7 → 33.0 s. The new model is published as release "models-2".

## Task checklist

- [x] Reference video analysis
- [x] Skill discovery and research report
- [x] Architecture and frozen contracts
- [x] Voice engine (pYIN), drum engine, Basic Pitch inference, with accuracy tests
- [x] Processor: capture, import, analysis thread, playback, state, export
- [x] Editor: workflow, modes, waveform, piano roll, advanced panel, setup guide
- [x] pluginval strictness 10 (built and installed bundles)
- [x] Independent QA pass 1, fixes, real-recording accuracy work
- [x] Independent QA pass 2, fixes
- [x] Profiling and optimisation (docs/developer/Performance-Report.md)
- [x] Installer, release package, checksums, install/uninstall verified
- [x] User manual, install guide, build instructions, reports, release notes
- [ ] Manual smoke test inside FL Studio (no DAW on the build machine)

**QA pass 2 and release.** Verdict: release with known limitations, after QA-101, QA-010 and an FL Studio check. Fixed QA-101 (document revision plus selection re-sync), QA-102 (packaging script), QA-103 (harness shutdown), QA-104, QA-007 (truncated WAV), QA-009, QA-010 (registry order) and QA-011 (90 ms default). The release was built with the packaging script: 121 tests pass, pluginval SUCCESS on the staged and installed bundles, checksums verified, and per-user install, launch and uninstall verified. See `docs/qa/Final-QA-Summary.md`. Still open: a manual FL Studio check.

