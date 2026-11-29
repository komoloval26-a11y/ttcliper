# Runs the newest built TiktokCliper executable from the project root.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$exe = Get-ChildItem -Path (Join-Path $root "build") -Recurse -Filter "TiktokCliper.exe" -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending |
    Select-Object -First 1
if (-not $exe) {
    throw "TiktokCliper.exe not found. Build the project first (see README.md)."
}
Write-Host "Running $($exe.FullName)"
& $exe.FullName @args
