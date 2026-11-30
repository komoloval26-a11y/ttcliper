# Builds a portable Windows x64 zip for a GitHub Release.
# Does NOT include secrets, source, build trees, output, work, cache, or any
# downloaded repository content. The Whisper model (ggml-base.bin) is included
# when present in the build's models directory, but is never committed to git.
param(
    [string]$Tag = "v1.0.0",
    [string]$BuildDir = "C:\tiktokcliper-build\Release",
    [string]$OutDir = (Join-Path $PSScriptRoot "..\dist"),
    [string]$SrcRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path,
    [switch]$IncludeModel
)
$ErrorActionPreference = "Stop"

$stageName = "TiktokCliper"
$stage = Join-Path $OutDir $stageName
$zip = Join-Path $OutDir "TiktokCliper-windows-x64.zip"

if (-not (Test-Path (Join-Path $BuildDir "TiktokCliper.exe"))) {
    throw "TiktokCliper.exe not found in $BuildDir. Build first."
}

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

# Application + config + docs
Copy-Item (Join-Path $BuildDir "TiktokCliper.exe") $stage
Copy-Item (Join-Path $SrcRoot "config.json") $stage
Copy-Item (Join-Path $SrcRoot "README.md") $stage
Copy-Item (Join-Path $SrcRoot "LICENSE") $stage
Copy-Item (Join-Path $SrcRoot "docs\ARCHITECTURE.md") (Join-Path $stage "ARCHITECTURE.md") -ErrorAction SilentlyContinue

# Runtime DLLs produced next to the exe (FFmpeg, OpenCV, whisper, curl, ...)
Get-ChildItem $BuildDir -Filter *.dll | Copy-Item -Destination $stage

# MSVC runtime for portability (optional, skipped if absent)
$crtCandidates = @(
    "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT",
    "$env:ProgramFiles\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT"
)
foreach ($pattern in $crtCandidates) {
    $crt = Resolve-Path $pattern -ErrorAction SilentlyContinue | Select-Object -Last 1
    if ($crt) { Get-ChildItem $crt.Path -Filter *.dll | Copy-Item -Destination $stage; break }
}

# Assets (fonts, cover templates) and helper scripts
Copy-Item -Recurse (Join-Path $SrcRoot "assets") $stage
Copy-Item -Recurse (Join-Path $SrcRoot "scripts") $stage

# Runtime directories
foreach ($dir in @("output", "output\logs", "work", "cache", "models")) {
    New-Item -ItemType Directory -Force -Path (Join-Path $stage $dir) | Out-Null
}

# Optional model inclusion (kept out of git; only bundled into the release zip)
if ($IncludeModel -or (Test-Path (Join-Path $BuildDir "models\ggml-base.bin"))) {
    $model = Join-Path $BuildDir "models\ggml-base.bin"
    if (Test-Path $model) {
        Copy-Item $model (Join-Path $stage "models\ggml-base.bin")
    } else {
        Write-Warning "ggml-base.bin not found in $BuildDir\models; release will not bundle it. Run scripts\fetch_model."
    }
}

# Sanity: never ship secrets
$forbidden = Get-ChildItem $stage -Recurse -File |
    Where-Object { $_.Name -match '\.(env|key|pem|pfx)$' -or $_.Name -eq 'config.local.json' }
if ($forbidden) { throw "Refusing to package secret-like files: $($forbidden.FullName -join ', ')" }

if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -CompressionLevel Optimal

$files = Get-ChildItem $stage -Recurse -File
$sizeMb = [math]::Round((Get-Item $zip).Length / 1MB, 1)
Write-Host ("Staged {0} files -> {1} ({2} MB)" -f $files.Count, $zip, $sizeMb)
Write-Output $zip
