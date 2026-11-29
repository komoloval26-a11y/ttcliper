# Fetches the UI font and regenerates the cover template when missing.
# The repository already contains both files; this script is for clean clones.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$fonts = Join-Path $root "assets\fonts"
New-Item -ItemType Directory -Force -Path $fonts | Out-Null

$font = Join-Path $fonts "Montserrat-Bold.ttf"
if (-not (Test-Path $font)) {
    Write-Host "Downloading Montserrat-Bold.ttf ..."
    & curl.exe -L --fail --retry 3 -o $font "https://github.com/JulietaUla/Montserrat/raw/master/fonts/ttf/Montserrat-Bold.ttf"
    if ($LASTEXITCODE -ne 0) { throw "Font download failed" }
}

$license = Join-Path $fonts "OFL.txt"
if (-not (Test-Path $license)) {
    & curl.exe -L --fail -o $license "https://raw.githubusercontent.com/JulietaUla/Montserrat/master/OFL.txt"
}

$template = Join-Path $root "assets\cover_templates\template_01.png"
if (-not (Test-Path $template)) {
    & (Join-Path $PSScriptRoot "make_cover_template.ps1") -Output $template
}

Write-Host "Assets are ready."
