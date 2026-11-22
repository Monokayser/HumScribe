# Fetches the pinned third-party dependencies into third_party/ and models/.
# Everything comes from the projects' official locations (GitHub, NuGet for ONNX Runtime).
#   JUCE 9.0.5            (AGPLv3 / commercial)   -> third_party/JUCE
#   ONNX Runtime 1.32.0   (MIT, NuGet package)    -> third_party/onnxruntime
#   Basic Pitch nmp.onnx  (Apache-2.0, Spotify)   -> models/nmp.onnx
#   pluginval 1.0.4       (GPLv3, test tool only) -> tools/pluginval
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [switch]$SkipPluginval
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$JuceTag      = '9.0.5'
$OrtVersion   = '1.32.0'
$OrtNugetSha256 = 'a9150bc2992cbbb6722070da9910e1ffa989a8bfc67bdd5bb8e745ca755641db'
$ModelSha256  = '2c3c1d144bfa61ad236e92e169c13535c880469a12a047d4e73451f2c059a0ec'
$PluginvalTag = 'v1.0.4'

$tp = Join-Path $Root 'third_party'
$models = Join-Path $Root 'models'
$tools = Join-Path $Root 'tools'
New-Item -ItemType Directory -Force $tp, $models, $tools | Out-Null

function Get-File($url, $dest) {
    Write-Host "Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $dest -UseBasicParsing -Headers @{ 'User-Agent' = 'build-script' }
}

# --- JUCE -------------------------------------------------------------------
$juce = Join-Path $tp 'JUCE'
if (-not (Test-Path (Join-Path $juce 'CMakeLists.txt'))) {
    git clone --depth 1 --branch $JuceTag https://github.com/juce-framework/JUCE.git $juce
    if ($LASTEXITCODE -ne 0) { throw 'JUCE clone failed' }
} else { Write-Host 'JUCE already present' }

# --- ONNX Runtime -----------------------------------------------------------
# From Microsoft's official NuGet package (the GitHub release downloads are no longer
# reachable). Pinned by SHA-256; laid out as include/ and lib/ like the old zip.
$ort = Join-Path $tp 'onnxruntime'
if (-not (Test-Path (Join-Path $ort 'include\onnxruntime_c_api.h'))) {
    $pkg = Join-Path $tp "microsoft.ml.onnxruntime.$OrtVersion.nupkg"
    Get-File "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/$OrtVersion/microsoft.ml.onnxruntime.$OrtVersion.nupkg" $pkg
    $got = (Get-FileHash $pkg -Algorithm SHA256).Hash.ToLower()
    if ($got -ne $OrtNugetSha256) { Remove-Item -Force $pkg; throw "ONNX Runtime package SHA-256 is $got, expected $OrtNugetSha256" }
    $tmp = Join-Path $tp '_ort_extract'
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($pkg, $tmp)
    if (Test-Path $ort) { Remove-Item -Recurse -Force $ort }
    New-Item -ItemType Directory -Force (Join-Path $ort 'include'), (Join-Path $ort 'lib') | Out-Null
    Copy-Item (Join-Path $tmp 'build\native\include\*') (Join-Path $ort 'include') -Recurse
    Copy-Item (Join-Path $tmp 'runtimes\win-x64\native\*') (Join-Path $ort 'lib')
    Copy-Item (Join-Path $tmp 'LICENSE'), (Join-Path $tmp 'ThirdPartyNotices.txt') $ort
    Set-Content (Join-Path $ort 'VERSION_NUMBER') $OrtVersion
    Remove-Item -Recurse -Force $tmp
    Remove-Item -Force $pkg
} else { Write-Host 'ONNX Runtime already present' }

# --- Basic Pitch model ------------------------------------------------------
$model = Join-Path $models 'nmp.onnx'
if (-not (Test-Path $model)) {
    Get-File 'https://raw.githubusercontent.com/spotify/basic-pitch/main/basic_pitch/saved_models/icassp_2022/nmp.onnx' $model
}
$hash = (Get-FileHash $model -Algorithm SHA256).Hash.ToLower()
if ($hash -ne $ModelSha256) {
    Write-Warning "nmp.onnx SHA-256 is $hash, expected $ModelSha256"
} else { Write-Host 'nmp.onnx checksum OK' }

# --- Layer separation model (Spleeter 5 stems, MIT) ---------------------------
# About 54 MB, so it is not in git. It is published as an asset of this repository's "models-2"
# release (gh CLI with access to the repository; "models-1" holds the 98 MB float16 version used by
# 1.1.0 and 1.2.0), or can be rebuilt from Deezer's checkpoint with
# tools/python/convert_spleeter.py. Without it, layer separation tests are skipped and packaging stops.
$separation = Join-Path $models 'spleeter-5stems.onnx'
$SeparationSha256 = '097277f91a9e5833bc80dff79152919c07ca62f3033245fc54baf49c1f248753'
$haveSeparation = (Test-Path $separation) -and ((Get-FileHash $separation -Algorithm SHA256).Hash.ToLower() -eq $SeparationSha256)
if (-not $haveSeparation) {
    $gh = Get-Command gh -ErrorAction SilentlyContinue
    if ($gh) {
        Write-Host 'Downloading spleeter-5stems.onnx (release models-1)'
        & $gh.Source release download models-2 --repo Monokayser/HumScribe --pattern 'spleeter-5stems.onnx' --dir $models --clobber
    }
    $haveSeparation = (Test-Path $separation) -and ((Get-FileHash $separation -Algorithm SHA256).Hash.ToLower() -eq $SeparationSha256)
}
if ($haveSeparation) { Write-Host 'spleeter-5stems.onnx checksum OK' }
else { Write-Warning 'spleeter-5stems.onnx is missing or does not match. Install the gh CLI with access to the repository, or run tools/python/convert_spleeter.py (see docs/developer/Build-Instructions.md).' }

# --- pluginval (validation tool, not shipped) -------------------------------
if (-not $SkipPluginval) {
    $pv = Join-Path $tools 'pluginval'
    if (-not (Test-Path (Join-Path $pv 'pluginval.exe'))) {
        New-Item -ItemType Directory -Force $pv | Out-Null
        $zip = Join-Path $pv 'pluginval_Windows.zip'
        Get-File "https://github.com/Tracktion/pluginval/releases/download/$PluginvalTag/pluginval_Windows.zip" $zip
        Expand-Archive -Path $zip -DestinationPath $pv -Force
        Remove-Item -Force $zip
    } else { Write-Host 'pluginval already present' }
}

Write-Host 'Dependencies ready.'
