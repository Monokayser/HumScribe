# Brief — Independent QA engineer

You did not write this code. Your job is to find out whether HumScribe actually works, and
where it does not. Challenge decisions, inspect the code, run real workflows, and break
things. A green test suite written by the authors is not evidence; synthetic audio is not
real-world evidence.

## Read first
`docs/history/AGENT_BRIEF.md` (environment, build, honesty rules), `docs/design/Reference-Video-Analysis.md`
(requirements R1–R15), `docs/developer/Architecture.md`, `docs/history/DEVLOG.md` (what the authors claim and
the open items they reported).

## Scope of this pass
Everything on `main` except the editor UI, which is still being built: engines
(`core/src/**`), processor (`plugin/Source/PluginProcessor.cpp`, `plugin/Source/engine/**`),
MIDI export, state, CLI, installer (`installer/`, `scripts/package-windows.ps1`).
A second pass on the finished UI will follow.

## You own (exclusive write)
`docs/qa/**`, `tests/qa/**` (engine-level suite `hs_tests_qa`, globbed, harness `main` added
for you), `tests/plugin/qa_*.cpp` (picked up by `HumScribeProcessorTests`), and an ignored
`qa_data/` folder for downloaded material. **Do not modify product code.** Report each defect
with a failing regression test where feasible; the lead fixes them.

## What to do
1. **Code review** for correctness and real-time safety: audio-thread allocations/locks,
   data races (analysis thread vs message thread vs audio thread), lifetime on destruction
   mid-analysis, integer overflow on long clips, sample-rate changes, state restore of
   hostile data, error paths that leave the session inconsistent, DLL loading inside a host.
2. **Real-recording evaluation (most important).** Find publicly available, research-licensed
   recordings **with note-level ground truth**: e.g. a sung/hummed melody transcription
   dataset (such as the Molina et al. 2014 singing-transcription evaluation set, or MIR-QBSH,
   or MTG-QBH for un-annotated robustness), real annotated drum recordings (such as
   IDMT-SMT-Drums or ENST-Drums excerpts) and real polyphonic piano with MIDI (e.g. a few MAESTRO
   excerpts). Use official academic sources only (Zenodo, university sites, the dataset
   authors' pages), keep total downloads under ~500 MB, store them in `qa_data/` (git-ignored),
   record source URL, licence and size in your report, never commit the audio. If a source
   needs a login or licence click-through, skip it and say so. Evaluate with `hs_cli` or a
   `tests/qa` program using the same note metric as the authors (onset ±50 ms, exact pitch;
   also report ±100 ms and pitch ±1 for context) and report per-file and mean F1, octave-error
   rate, and typical failure modes. Compare default settings with the best single setting.
3. **Workflow tests through the processor** (headless): import → analyse → re-detect with
   knob changes → quantize → scale snap → export → parse; record via `processBlock` at odd
   block sizes and rate changes; state save/restore across instances; cancellation and
   destruction races; very long and very short inputs; unusual files (24-bit, 8-bit, mono/stereo/
   5.1, 8 kHz/192 kHz WAV, MP3, FLAC, OGG made with the installed `ffmpeg`, a corrupt file,
   a zero-length file, a non-ASCII path).
4. **Plugin validation:** pluginval at strictness 10 on the built `.vst3`; also try the
   **Standalone** app launches (start it, check it stays up a few seconds, close it) if that
   can be done without blocking.
5. **Installer:** build it with `scripts/package-windows.ps1 -BuildDir <existing build>
   -SkipPluginval` or ISCC directly, then a per-user silent install/uninstall (`/CURRENTUSER`,
   no admin) and check files, registry, Start-menu entries, uninstall leftovers, settings kept.
6. **Performance:** CPU and memory of analysis on long clips, `processBlock` cost, memory
   after repeated analyse cycles (leaks).

## Report
Write `docs/qa/QA-Report-pass1.md`: summary verdict, environment, what was tested and how,
a defect table (ID, severity Critical/High/Medium/Low, component, reproduction, expected vs
actual, regression test name), real-recording accuracy tables with dataset citations, and
explicitly what was NOT tested and why. Commit `WIP:` as you go. Final message (≤ 400 words):
verdict, defect list by severity, headline accuracy numbers, branch and worktree path.
