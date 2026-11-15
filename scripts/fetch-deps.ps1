# Fetches the pinned third-party dependencies into third_party/ and models/.
# Everything comes from the projects' official GitHub locations.
#   JUCE 9.0.5            (AGPLv3 / commercial)   -> third_party/JUCE
#   ONNX Runtime 1.32.0   (MIT)                   -> third_party/onnxruntime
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
$ort = Join-Path $tp 'onnxruntime'
if (-not (Test-Path (Join-Path $ort 'include\onnxruntime_c_api.h'))) {
    $zip = Join-Path $tp "onnxruntime-win-x64-$OrtVersion.zip"
    Get-File "https://github.com/microsoft/onnxruntime/releases/download/v$OrtVersion/onnxruntime-win-x64-$OrtVersion.zip" $zip
    $tmp = Join-Path $tp '_ort_extract'
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    Expand-Archive -Path $zip -DestinationPath $tmp
    $inner = Get-ChildItem $tmp -Directory | Select-Object -First 1
    if (Test-Path $ort) { Remove-Item -Recurse -Force $ort }
    Move-Item $inner.FullName $ort
    Remove-Item -Recurse -Force $tmp
    Remove-Item -Force $zip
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
