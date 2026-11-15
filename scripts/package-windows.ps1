# Builds, tests, stages and packages HumScribe for Windows.
#
#   powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1 [-SkipTests] [-SkipPluginval]
#
# Output: dist\HumScribe-<ver>-Windows-x64-Setup.exe, dist\HumScribe-<ver>-Windows-x64.zip,
#         dist\SHA256SUMS.txt, dist\test-logs\*.txt
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [string]$BuildDir = '',
    [switch]$SkipTests,
    [switch]$SkipPluginval
)
$ErrorActionPreference = 'Stop'
if (-not $BuildDir) { $BuildDir = Join-Path $Root 'build\release' }

function Find-CMake {
    $c = Get-Command cmake -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vs = & $vswhere -latest -products * -property installationPath
        $p = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if (Test-Path $p) { return $p }
    }
    throw 'CMake not found. Install Visual Studio 2022 (or Build Tools) with the C++ workload.'
}

function Find-VcRedistDir {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -property installationPath
    $dir = Get-ChildItem (Join-Path $vs 'VC\Redist\MSVC') -Directory |
        Where-Object { Test-Path (Join-Path $_.FullName 'x64\Microsoft.VC143.CRT\msvcp140.dll') } |
        Sort-Object Name -Descending | Select-Object -First 1
    if (-not $dir) { throw 'VC++ redistributable files not found in the Visual Studio installation.' }
    return Join-Path $dir.FullName 'x64\Microsoft.VC143.CRT'
}

function Find-Iscc {
    foreach ($p in @((Join-Path $Root 'tools\innosetup\ISCC.exe'),
                     "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
                     "$env:ProgramFiles\Inno Setup 6\ISCC.exe")) {
        if (Test-Path $p) { return $p }
    }
    throw 'Inno Setup 6 (ISCC.exe) not found.'
}

$cmake = Find-CMake
$version = (Select-String -Path (Join-Path $Root 'CMakeLists.txt') -Pattern 'project\(HumScribe VERSION ([0-9.]+)').Matches[0].Groups[1].Value
Write-Host "HumScribe $version"

# --- Build ------------------------------------------------------------------
& $cmake -S $Root -B $BuildDir -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE) { throw 'CMake configure failed' }
& $cmake --build $BuildDir --config Release -- /m /v:m /nologo
if ($LASTEXITCODE) { throw 'Build failed' }

$art = Join-Path $BuildDir 'plugin\HumScribe_artefacts\Release'
$dist = Join-Path $Root 'dist'
$logs = Join-Path $dist 'test-logs'
New-Item -ItemType Directory -Force $dist, $logs | Out-Null

# --- Tests ------------------------------------------------------------------
if (-not $SkipTests) {
    $suites = @(Get-ChildItem (Join-Path $BuildDir 'tests\Release') -Filter 'hs_tests_*.exe' -ErrorAction SilentlyContinue)
    $suites += @(Get-ChildItem (Join-Path $BuildDir 'plugin\Release') -Filter 'HumScribeProcessorTests.exe' -ErrorAction SilentlyContinue)
    foreach ($t in $suites) {
        Write-Host "Running $($t.Name)"
        & $t.FullName *> (Join-Path $logs "$($t.BaseName).txt")
        if ($LASTEXITCODE) { throw "$($t.Name) failed - see dist\test-logs\$($t.BaseName).txt" }
    }
}

# --- Stage ------------------------------------------------------------------
$stage = Join-Path $dist 'stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force "$stage\VST3", "$stage\Standalone", "$stage\Docs" | Out-Null

$redist = Find-VcRedistDir
$runtimeDlls = 'msvcp140.dll', 'msvcp140_1.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'

Copy-Item -Recurse (Join-Path $art 'VST3\HumScribe.vst3') "$stage\VST3\"
$vstBin = "$stage\VST3\HumScribe.vst3\Contents\x86_64-win"
Copy-Item (Join-Path $art 'Standalone\HumScribe.exe') "$stage\Standalone\"
Copy-Item (Join-Path $art 'Standalone\onnxruntime.dll') "$stage\Standalone\"
foreach ($d in $runtimeDlls) {
    Copy-Item (Join-Path $redist $d) $vstBin
    Copy-Item (Join-Path $redist $d) "$stage\Standalone\"
}
foreach ($bin in @($vstBin, "$stage\Standalone")) {
    if (-not (Test-Path (Join-Path $bin 'onnxruntime.dll'))) { throw "onnxruntime.dll missing in $bin" }
}

# Documentation: markdown files are shipped as-is; the user manual also as HTML for double-click.
foreach ($f in 'User-Manual.md', 'Installation-Guide.md', 'Release-Notes.md') {
    $src = Join-Path $Root "docs\$f"
    if (Test-Path $src) { Copy-Item $src "$stage\Docs\" }
}
$manualHtml = Join-Path $Root 'docs\User-Manual.html'
if (Test-Path $manualHtml) { Copy-Item $manualHtml "$stage\Docs\" }
Copy-Item (Join-Path $Root 'installer\LICENSE-NOTICE.txt') "$stage\Docs\"
Copy-Item (Join-Path $Root 'installer\THIRD-PARTY-NOTICES.txt') "$stage\Docs\"

# --- pluginval on the staged bundle (exactly what ships) ----------------------
if (-not $SkipPluginval) {
    $pv = Join-Path $Root 'tools\pluginval\pluginval.exe'
    if (Test-Path $pv) {
        Write-Host 'Running pluginval (strictness 10)'
        & $pv --strictness-level 10 --validate-in-process --timeout-ms 600000 --output-dir $logs "$stage\VST3\HumScribe.vst3" *> (Join-Path $logs 'pluginval.txt')
        if ($LASTEXITCODE) { throw 'pluginval failed - see dist\test-logs\pluginval.txt' }
    } else { Write-Warning 'pluginval not found; skipped' }
}

# --- Installer + zip + checksums -------------------------------------------
$iscc = Find-Iscc
& $iscc "/DAppVersion=$version" "/DStageDir=$stage" "/DOutputDir=$dist" (Join-Path $Root 'installer\HumScribe.iss')
if ($LASTEXITCODE) { throw 'Inno Setup failed' }

$zip = Join-Path $dist "HumScribe-$version-Windows-x64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path "$stage\*" -DestinationPath $zip

$sums = Get-ChildItem $dist -File | Where-Object { $_.Extension -in '.exe', '.zip' } | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.Name
}
$sums | Set-Content -Encoding ascii (Join-Path $dist 'SHA256SUMS.txt')
$sums
Write-Host "Done: $dist"
