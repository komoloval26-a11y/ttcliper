# Downloads a whisper.cpp GGML model into models/.
# Usage:
#   .\scripts\fetch_model.ps1
#   .\scripts\fetch_model.ps1 -Model ggml-medium.bin
#   .\scripts\fetch_model.ps1 -Model ggml-large-v3.bin -Force
param(
    [string]$Model = "ggml-large-v3.bin",
    [string]$OutDir = (Join-Path $PSScriptRoot "..\models"),
    [switch]$Force
)

$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$target = Join-Path $OutDir $Model
$url = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/$Model"

if ((Test-Path $target) -and -not $Force) {
    $size = (Get-Item $target).Length
    if ($size -gt 50MB) {
        Write-Host "Model already exists: $target ($([math]::Round($size / 1MB, 1)) MB)"
        exit 0
    }
}

Write-Host "Downloading $Model ..."
Write-Host "  $url"
$temp = "$target.part"
if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
    & curl.exe -L --fail --retry 5 --retry-delay 3 -o $temp $url
    if ($LASTEXITCODE -ne 0) { throw "curl failed with exit code $LASTEXITCODE" }
} else {
    Invoke-WebRequest -Uri $url -OutFile $temp -UseBasicParsing
}

if (-not (Test-Path $temp) -or (Get-Item $temp).Length -lt 10MB) {
    throw "Downloaded file is too small; check the network and the model name."
}
Move-Item -Force $temp $target
$size = (Get-Item $target).Length
Write-Host "Saved $target ($([math]::Round($size / 1MB, 1)) MB)"
Write-Host ""
Write-Host "The default config.json expects models/ggml-large-v3.bin."
Write-Host "If you downloaded another model, update whisper.model in config.json."
