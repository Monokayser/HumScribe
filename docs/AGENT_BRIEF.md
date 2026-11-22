# Working rules for implementation agents

Read this file, `docs/developer/Architecture.md` and the headers you implement before writing code.

## Environment
* Windows 11, PowerShell. Visual Studio **Build Tools 2022** (MSVC 14.44). No IDE.
* CMake is **not on PATH**. Prepend it in every shell:
  `$env:Path = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;" + $env:Path`
* Shared, already-downloaded dependencies live in the main checkout (do not download again,
  do not modify): `H:/FL STUDIO PLUGIN/third_party/JUCE` (9.0.5),
  `H:/FL STUDIO PLUGIN/third_party/onnxruntime` (1.32.0), and `models/nmp.onnx` (in git).
* Python 3.12 is available with **numpy and onnxruntime only**. Do not `pip install` anything.
* Do not install software, do not touch files outside your checkout, do not push.

## Build (run from the root of YOUR checkout / worktree)
```powershell
# engine + tests + CLI only (fast, no JUCE)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHS_BUILD_PLUGIN=OFF -DHS_THIRD_PARTY_DIR="H:/FL STUDIO PLUGIN/third_party"
cmake --build build --config Release -- /m /v:m /nologo
build\tests\Release\hs_tests_core.exe        # also hs_tests_dsp.exe, hs_tests_ai.exe once they have sources

# with the plugin (first build compiles JUCE: several minutes)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHS_THIRD_PARTY_DIR="H:/FL STUDIO PLUGIN/third_party"
cmake --build build --config Release --target HumScribe_Standalone HumScribe_VST3 -- /m /v:m /nologo
# artefacts: build\plugin\HumScribe_artefacts\Release\{Standalone\HumScribe.exe, VST3\HumScribe.vst3}
```
Sources are globbed (`CONFIGURE_DEPENDS`): add files in your folders freely; you do not need
to edit any `CMakeLists.txt`. Long builds: run them in the background.

Two headless tools link the plugin's shared code (processor + editor + JUCE) and appear
automatically when their folder has sources (re-run the `cmake -S . -B build ...` line once):
* `tests/plugin/*.cpp` → target `HumScribeProcessorTests` (uses `tests/harness/hs_test.h`; the
  harness `main` is added for you). Example: `tests/plugin/test_processor_smoke.cpp`.
  Run: `build\plugin\Release\HumScribeProcessorTests.exe`
* `tests/ui/*.cpp` → target `HumScribeUiSnapshot` (you provide `main`; render the editor to PNG).
Both get `HS_TEST_OUTPUT_DIR` and have `onnxruntime.dll` copied next to them.

Validator: `H:\FL STUDIO PLUGIN\tools\pluginval\pluginval.exe` (v1.0.4; see `--help`).

## Contracts are frozen
`core/include/hs/*.h`, `plugin/Source/PluginProcessor.h`, `Parameters.*`, `NoteDocument.*`,
all `CMakeLists.txt`, `cmake/`, `tests/harness/*` belong to the lead. If you believe a
contract must change, **do not edit it** — finish what you can and describe the needed
change precisely in your final report. Private helpers go in your own folders.

## Code standards
* C++17, warning level 4 clean in your files (`/W4`), no compiler-specific extensions.
* `hs_core` must stay free of JUCE and of platform headers outside `#ifdef` guards.
* No allocation, locking, logging or exceptions on the audio thread.
* Every analysis loop polls `ctx.cancelled()` at least every ~50 ms of work and calls
  `ctx.report()` with monotonic progress.
* Handle hostile input: empty, 1 sample, silence, DC, NaN/Inf, clipping, 8 kHz–192 kHz rates.
* JUCE is **9.0.5**. Your memory of JUCE 7/8 may be stale: when an API does not compile,
  read the header in `third_party/JUCE/modules`. Known changes: `MessageBoxOptions::withButton`
  needs a result code, `NativeMessageBox::show*` renamed, `Drawable` is no longer a `Component`.
  Prefer in-window status text over modal dialogs.
* Comments explain *why*, briefly. No placeholder or TODO functionality in what you hand over.

## Honesty rules (non-negotiable)
* Never report a test as passing unless you ran it and saw it pass. Quote real output.
* Never tune a test until it passes by weakening it without saying so. If a target is not
  met, report the measured number and why.
* Synthetic test audio is not real-world proof; say so where relevant.
* If something is not implemented or not verified, say exactly that.

## Save your work early (sessions can be interrupted by usage limits)
Commit to your branch **after every working milestone** (first compiling version, each
feature that passes its tests) with a `WIP:` message. Uncommitted work may be lost if the
session stops. Work economically: read only the files you need, do not re-read large JUCE
sources repeatedly, and avoid rebuilding more than necessary. If you are resumed, run
`git log --oneline -5` and `git status` first and continue from there.

## Finishing
1. Build clean and run the tests that cover your work.
2. `git add -A` and `git commit` on your branch with a descriptive message ending with:
   `Co-Authored-By: Claude Fable 5.2 <noreply@anthropic.com>`
3. Final report (concise, under ~400 words): what you built, files, measured results
   (numbers), known limitations, contract-change requests, and your branch name / worktree path.
