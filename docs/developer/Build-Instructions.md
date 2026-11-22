# Building HumScribe from source

End users do not need any of this: they run the installer. This page is for developers.

## Windows (tested: Windows 11, Visual Studio Build Tools 2022 / MSVC 14.44)

### Prerequisites
* Visual Studio 2022 or Build Tools 2022 with **Desktop development with C++**
  (includes CMake 3.31 and the Windows 11 SDK). CMake ≥ 3.22 is required.
* Git, PowerShell 5.1+.
* For packaging only: Inno Setup 6 (the script also accepts a portable copy in `tools\innosetup`).

### 1. Fetch dependencies (once)
```powershell
powershell -ExecutionPolicy Bypass -File scripts\fetch-deps.ps1
```
Downloads pinned versions into `third_party\`: JUCE 9.0.5 from GitHub and ONNX Runtime
1.32.0 from Microsoft's official NuGet package `Microsoft.ML.OnnxRuntime` (checked against a
pinned SHA-256; the GitHub release downloads are no longer reachable). It also verifies the
Basic Pitch model checksum and fetches pluginval 1.0.4 into `tools\` for validation. If you skip this step, CMake fetches what it
needs itself during configure.

#### The layer separation model
`models\spleeter-5stems.onnx` (about 54 MB) is not in git. `fetch-deps.ps1` downloads it from this
repository's `models-2` release when the GitHub CLI (`gh`) is installed and signed in with access to
the repository, and checks its SHA-256. To rebuild it from Deezer's original checkpoint instead
(Python 3.12 in a short folder path, because PyTorch's file names exceed Windows' default path limit):
```powershell
python -m venv build\pyenv
build\pyenv\Scripts\python -m pip install tensorflow-cpu torch onnx onnxruntime numpy soundfile --extra-index-url https://download.pytorch.org/whl/cpu
# download and extract https://github.com/deezer/spleeter/releases/download/v1.4.0/5stems.tar.gz, then:
build\pyenv\Scripts\python -I tools\python\convert_spleeter.py <extracted 5stems folder> models\spleeter-5stems.onnx int8
```
The converter rebuilds the five U-Nets in PyTorch, checks them against the original TensorFlow graph
(differences below 1e-5) and stores the large layers as 8-bit integers with a scale per kernel
and the small ones as 16-bit floats (same separation quality as all 16-bit, 45% smaller). Without the model the layer tests
are skipped and `package-windows.ps1` stops with a message. `tools\python\separation_reference.py`
builds the real-mix QA material for `qa_separation_*` and `layers_*` tests from `qa_data`.

### 2. Configure and build
If `cmake` is not on your PATH, use the copy inside Visual Studio:
`C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release -- /m
```

Options: `-DHS_BUILD_PLUGIN=OFF` (engine, CLI and engine tests only — fast, no JUCE),
`-DHS_BUILD_TESTS=OFF`, `-DHS_BUILD_TOOLS=OFF`, `-DHS_THIRD_PARTY_DIR=<path>` (share one
dependency download between several checkouts).

Outputs:
| File | What |
|---|---|
| `build\plugin\HumScribe_artefacts\Release\VST3\HumScribe.vst3` | VST3 bundle (with `onnxruntime.dll` inside) |
| `build\plugin\HumScribe_artefacts\Release\LV2\HumScribe.lv2` | LV2 bundle |
| `build\plugin\HumScribe_artefacts\Release\Standalone\HumScribe.exe` | Standalone app |
| `build\tools\hs_cli\Release\hs_cli.exe` | Command-line converter: `hs_cli in.wav out.mid --mode voice` |
| `build\tests\Release\hs_tests_*.exe` | Engine tests |
| `build\plugin\Release\HumScribeProcessorTests.exe` | Headless processor tests |
| `build\plugin\Release\HumScribeUiSnapshot.exe` | Renders the editor to PNG files |

To try a development build in a DAW, copy the whole `HumScribe.vst3` folder into
`C:\Program Files\Common Files\VST3` and rescan. Copy the four VC++ runtime DLLs next to
`onnxruntime.dll` as well if the target machine has no Visual C++ 2015–2022 runtime.

### 3. Test
```powershell
Get-ChildItem build\tests\Release\hs_tests_*.exe | ForEach-Object { & $_.FullName }
build\plugin\Release\HumScribeProcessorTests.exe
tools\pluginval\pluginval.exe --strictness-level 10 --validate-in-process build\plugin\HumScribe_artefacts\Release\VST3\HumScribe.vst3
```
Every test executable returns the number of failed tests as its exit code. A substring
argument runs a subset: `hs_tests_dsp.exe voice`.

### 4. Package
```powershell
powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1
```
Builds into `build\release`, runs all tests, stages the files (the AI runtime,
`onnxruntime.dll` plus the VC++ runtime DLLs, goes into one shared `Runtime` folder that the
installer puts in `Common Files\HumScribe`), runs pluginval on the staged VST3 and LV2 bundles,
builds the installer with Inno Setup, and writes `dist\HumScribe-<version>-Windows-x64-Setup.exe`, a zip of the same
files, `dist\SHA256SUMS.txt` and logs in `dist\test-logs\`.

The version comes from `project(HumScribe VERSION x.y.z)` in the top-level `CMakeLists.txt`.

### 5. Publish a release
Releases are built and verified locally (the installer is tested by installing it), then
uploaded with the GitHub CLI:
```powershell
gh release create v1.3.0 dist\HumScribe-1.3.0-Windows-x64-Setup.exe dist\HumScribe-1.3.0-Windows-x64.zip dist\SHA256SUMS.txt --title "HumScribe 1.3.0" --notes-file docs\Release-Notes.md
```
The CI workflow builds and tests every push to `main` on Windows and keeps the installer as a
workflow artifact; it does not publish releases.

## macOS (not built or tested yet)
CMake adds the AU format on macOS and builds a universal (arm64 + x86_64) binary for
macOS 11+. The ONNX Runtime NuGet package only has an arm64 macOS library, so Instrument mode
would work on Apple-silicon Macs only. The CI workflow (`.github/workflows/build.yml`) builds it unsigned on
`macos-14`. Signing, notarisation and a `.pkg` installer are still to do, and no macOS
build has been run on real hardware.

```bash
cmake -S . -B build -G Xcode
cmake --build build --config Release
```

## Layout
See [Architecture.md](Architecture.md).
