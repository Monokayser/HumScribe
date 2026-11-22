# Builds, tests, stages and packages HumScribe for Windows.
#
#   powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1 [-SkipTests] [-SkipPluginval]
#              [-BuildDir <dir>] [-ThirdPartyDir <dir with JUCE\ and onnxruntime\>] [-ToolsDir <dir with pluginval\, innosetup\>]
#
# Output: dist\HumScribe-<ver>-Windows-x64-Setup.exe, dist\HumScribe-<ver>-Windows-x64.zip,
#         dist\SHA256SUMS.txt, dist\test-logs\*.txt (UTF-8)
#
# Native tools are run through Start-Process with file redirection: under Windows PowerShell 5.1,
# a native program writing to stderr (for example ONNX Runtime's version warning in the AI tests)
# would otherwise become a terminating error. Success is judged by exit codes only.
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [string]$BuildDir = '',
    [string]$ThirdPartyDir = '',
    [string]$ToolsDir = '',
    [switch]$SkipTests,
    [switch]$SkipPluginval
)
$ErrorActionPreference = 'Stop'
if (-not $BuildDir) { $BuildDir = Join-Path $Root 'build\release' }
if (-not $ToolsDir) { $ToolsDir = Join-Path $Root 'tools' }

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
    foreach ($p in @((Join-Path $ToolsDir 'innosetup\ISCC.exe'),
                     "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
                     "$env:ProgramFiles\Inno Setup 6\ISCC.exe")) {
        if (Test-Path $p) { return $p }
    }
    throw 'Inno Setup 6 (ISCC.exe) not found. Install it or pass -ToolsDir.'
}

function Quote([string]$a) { if ($a -match '[\s"]') { '"' + ($a -replace '"', '\"') + '"' } else { $a } }

<# Runs a native program, writes stdout+stderr to $LogFile (UTF-8), returns the exit code. #>
function Invoke-Native([string]$Exe, [string[]]$Arguments, [string]$LogFile) {
    $out = "$LogFile.stdout"; $err = "$LogFile.stderr"
    $startArgs = @{ FilePath = $Exe; NoNewWindow = $true; Wait = $true; PassThru = $true
                    RedirectStandardOutput = $out; RedirectStandardError = $err }
    if ($Arguments -and $Arguments.Count -gt 0) {   # Start-Process rejects an empty -ArgumentList
        $startArgs.ArgumentList = ($Arguments | ForEach-Object { Quote $_ }) -join ' '
    }
    $p = Start-Process @startArgs
    $text = @()
    if (Test-Path $out) { $text += Get-Content $out -Raw; Remove-Item $out }
    if (Test-Path $err) { $e = Get-Content $err -Raw; if ($e) { $text += "`n--- stderr ---`n$e" }; Remove-Item $err }
    [IO.File]::WriteAllText($LogFile, ($text -join ''), (New-Object Text.UTF8Encoding $false))
    return $p.ExitCode
}

$cmake = Find-CMake
$version = (Select-String -Path (Join-Path $Root 'CMakeLists.txt') -Pattern 'project\(HumScribe VERSION ([0-9.]+)').Matches[0].Groups[1].Value
Write-Host "HumScribe $version"

$dist = Join-Path $Root 'dist'
$logs = Join-Path $dist 'test-logs'
New-Item -ItemType Directory -Force $dist, $logs | Out-Null

# --- Build ------------------------------------------------------------------
$configureArgs = @('-S', $Root, '-B', $BuildDir, '-G', 'Visual Studio 17 2022', '-A', 'x64')
if ($ThirdPartyDir) { $configureArgs += "-DHS_THIRD_PARTY_DIR=$ThirdPartyDir" }
if (Invoke-Native $cmake $configureArgs (Join-Path $logs 'configure.txt')) { throw 'CMake configure failed - see dist\test-logs\configure.txt' }
Write-Host 'Building (Release)...'
if (Invoke-Native $cmake @('--build', $BuildDir, '--config', 'Release', '--', '/m', '/v:m', '/nologo', '/nodeReuse:false') (Join-Path $logs 'build.txt')) {
    throw 'Build failed - see dist\test-logs\build.txt'
}

$art = Join-Path $BuildDir 'plugin\HumScribe_artefacts\Release'

# --- Tests ------------------------------------------------------------------
if (-not $SkipTests) {
    $suites = @(Get-ChildItem (Join-Path $BuildDir 'tests\Release') -Filter 'hs_tests_*.exe' -ErrorAction SilentlyContinue)
    $suites += @(Get-ChildItem (Join-Path $BuildDir 'plugin\Release') -Filter 'HumScribeProcessorTests.exe' -ErrorAction SilentlyContinue)
    foreach ($t in $suites) {
        Write-Host "Running $($t.Name)"
        $log = Join-Path $logs "$($t.BaseName).txt"
        $code = Invoke-Native $t.FullName @() $log
        Write-Host ("  " + ((Get-Content $log | Select-String 'test\(s\) run' | Select-Object -Last 1) -as [string]))
        if ($code -ne 0) { throw "$($t.Name) failed (exit $code) - see dist\test-logs\$($t.BaseName).txt" }
    }
}

# --- Stage ------------------------------------------------------------------
$stage = Join-Path $dist 'stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force "$stage\VST3", "$stage\LV2", "$stage\Standalone", "$stage\Runtime", "$stage\Models", "$stage\Docs" | Out-Null

$redist = Find-VcRedistDir
$runtimeDlls = 'msvcp140.dll', 'msvcp140_1.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'

Copy-Item -Recurse (Join-Path $art 'VST3\HumScribe.vst3') "$stage\VST3\"
Copy-Item -Recurse (Join-Path $art 'LV2\HumScribe.lv2') "$stage\LV2\"
Copy-Item (Join-Path $art 'Standalone\HumScribe.exe') "$stage\Standalone\"

# One shared copy of the AI runtime (ONNX Runtime + the VC++ runtime it needs) for all three builds;
# the build copies onnxruntime.dll next to each binary for development, so remove those copies here.
Copy-Item (Join-Path $art 'Standalone\onnxruntime.dll') "$stage\Runtime\"
foreach ($d in $runtimeDlls) { Copy-Item (Join-Path $redist $d) "$stage\Runtime\" }
foreach ($bin in @("$stage\VST3\HumScribe.vst3\Contents\x86_64-win", "$stage\LV2\HumScribe.lv2")) {
    foreach ($d in @('onnxruntime.dll') + $runtimeDlls) {
        $f = Join-Path $bin $d
        if (Test-Path $f) { Remove-Item -Force $f }
    }
}
foreach ($d in @('onnxruntime.dll') + $runtimeDlls) {
    if (-not (Test-Path (Join-Path "$stage\Runtime" $d))) { throw "$d missing in the staged Runtime folder" }
}

# Layer separation model (installer component "layers"), checked against the pinned hash.
$separationModel = Join-Path $Root 'models\spleeter-5stems.onnx'
$separationSha256 = '72dc59ebf6f5d706559f790f41c3578c933682724ffdc3062c2eaae35df56801'
if (-not (Test-Path $separationModel)) { throw 'models\spleeter-5stems.onnx is missing - run scripts\fetch-deps.ps1 first' }
if ((Get-FileHash $separationModel -Algorithm SHA256).Hash.ToLower() -ne $separationSha256) {
    throw 'models\spleeter-5stems.onnx does not match the pinned SHA-256 - run scripts\fetch-deps.ps1 again'
}
Copy-Item $separationModel "$stage\Models\"

foreach ($f in 'user\User-Manual.html', 'user\Installation-Guide.md', 'Release-Notes.md') {
    $src = Join-Path $Root "docs\$f"
    if (-not (Test-Path $src)) { throw "Missing documentation file docs\$f" }
    Copy-Item $src "$stage\Docs\"
}
Copy-Item (Join-Path $Root 'installer\LICENSE-NOTICE.txt') "$stage\Docs\"
Copy-Item (Join-Path $Root 'installer\THIRD-PARTY-NOTICES.txt') "$stage\Docs\"

# --- pluginval on the staged bundle (exactly what ships) ----------------------
if (-not $SkipPluginval) {
    $pv = Join-Path $ToolsDir 'pluginval\pluginval.exe'
    if (-not (Test-Path $pv)) { throw "pluginval not found at $pv (run scripts\fetch-deps.ps1, pass -ToolsDir, or use -SkipPluginval)" }
    # JUCE's LV2 host always scans the standard LV2 folders (LV2_PATH does not stop that). An installed
    # HumScribe there has the same plugin URI and shadows the staged bundle, so the staged LV2 cannot be
    # validated in isolation on such a machine: validate it after installing the new version instead.
    $installedLv2 = @("$env:CommonProgramFiles\LV2\HumScribe.lv2", "$env:APPDATA\LV2\HumScribe.lv2") | Where-Object { Test-Path $_ }
    $bundles = @(@{ Name = 'VST3'; Path = "$stage\VST3\HumScribe.vst3" })
    if ($installedLv2) {
        Write-Warning "HumScribe LV2 is installed at $($installedLv2 -join ', '); skipping the pre-install LV2 check. Run pluginval on the LV2 bundle after installing this build."
        "SKIPPED: an installed HumScribe LV2 ($($installedLv2 -join ', ')) shadows the staged bundle. Validate after installing." |
            Set-Content -Encoding utf8 (Join-Path $logs 'pluginval-LV2.txt')
    } else {
        $bundles += @{ Name = 'LV2'; Path = "$stage\LV2\HumScribe.lv2" }
    }
    foreach ($bundle in $bundles) {
        Write-Host "Running pluginval on $($bundle.Name) (strictness 10)"
        $log = Join-Path $logs "pluginval-$($bundle.Name).txt"
        # LV2 hosts (lilv) also scan the system LV2 folders; an installed HumScribe there has the same
        # plugin URI and would shadow the staged bundle. Restrict the search to the staged folder.
        $savedLv2Path = $env:LV2_PATH
        if ($bundle.Name -eq 'LV2') { $env:LV2_PATH = Split-Path -Parent $bundle.Path }
        try {
            $code = Invoke-Native $pv @('--strictness-level', '10', '--timeout-ms', '600000', '--output-dir', $logs, '--validate', $bundle.Path) $log
        } finally { $env:LV2_PATH = $savedLv2Path }
        if ($code -ne 0) { throw "pluginval failed on $($bundle.Name) - see $log" }
    }
}

# --- Installer + zip + checksums -------------------------------------------
$iscc = Find-Iscc
Write-Host 'Building installer'
if (Invoke-Native $iscc @("/DAppVersion=$version", "/DStageDir=$stage", "/DOutputDir=$dist", (Join-Path $Root 'installer\HumScribe.iss')) (Join-Path $logs 'installer.txt')) {
    throw 'Inno Setup failed - see dist\test-logs\installer.txt'
}

# Zip with forward-slash entry names (Compress-Archive in PowerShell 5.1 writes backslashes).
$zip = Join-Path $dist "HumScribe-$version-Windows-x64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    $prefix = (Resolve-Path $stage).Path.TrimEnd('\') + '\'
    foreach ($file in Get-ChildItem $stage -Recurse -File) {
        $entry = $file.FullName.Substring($prefix.Length).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $entry, [IO.Compression.CompressionLevel]::Optimal)
    }
} finally { $archive.Dispose() }

$targets = @((Get-Item (Join-Path $dist "HumScribe-$version-Windows-x64-Setup.exe")), (Get-Item $zip))
$sums = $targets | ForEach-Object { '{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.Name }
[IO.File]::WriteAllLines((Join-Path $dist 'SHA256SUMS.txt'), [string[]]$sums, (New-Object Text.UTF8Encoding $false))
$sums
Write-Host "Done: $dist"
