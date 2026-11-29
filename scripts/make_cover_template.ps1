# Generates assets/cover_templates/template_01.png (1080x1440).
# Requires Windows PowerShell + System.Drawing. The binary template is also
# committed, so this script is only needed to regenerate it.
param(
    [string]$Output = (Join-Path $PSScriptRoot "..\assets\cover_templates\template_01.png")
)

Add-Type -AssemblyName System.Drawing

$width = 1080
$height = 1440
$bmp = New-Object System.Drawing.Bitmap($width, $height)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality

$rect = New-Object System.Drawing.Rectangle(0, 0, $width, $height)
$bg = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
    $rect,
    [System.Drawing.Color]::FromArgb(255, 24, 12, 36),
    [System.Drawing.Color]::FromArgb(255, 7, 7, 13),
    90.0)
$g.FillRectangle($bg, $rect)

# Soft TikTok glows.
$cyan = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(54, 37, 244, 238))
$pink = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(64, 254, 44, 85))
$violet = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(46, 122, 80, 255))
$g.FillEllipse($cyan, -360, -420, 980, 980)
$g.FillEllipse($pink, 620, -280, 760, 760)
$g.FillEllipse($violet, 240, 760, 980, 980)

# Subtle grid.
$gridPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(16, 255, 255, 255), 2)
for ($x = 0; $x -le $width; $x += 90) { $g.DrawLine($gridPen, $x, 0, $x, 1080) }
for ($y = 0; $y -le 1080; $y += 90) { $g.DrawLine($gridPen, 0, $y, $width, $y) }

# Bottom readable panel.
$bottomRect = New-Object System.Drawing.Rectangle(0, 980, $width, 460)
$bottom = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
    $bottomRect,
    [System.Drawing.Color]::FromArgb(0, 0, 0, 0),
    [System.Drawing.Color]::FromArgb(246, 5, 5, 10),
    90.0)
$g.FillRectangle($bottom, $bottomRect)

# Accent bars.
$cyanPen = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 37, 244, 238))
$pinkPen = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 254, 44, 85))
$g.FillRectangle($cyanPen, 64, 1360, 190, 8)
$g.FillRectangle($pinkPen, 270, 1360, 120, 8)

# Small decorative dots.
$dotBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(120, 255, 255, 255))
$g.FillEllipse($dotBrush, 934, 1322, 12, 12)
$g.FillEllipse($dotBrush, 962, 1322, 12, 12)
$g.FillEllipse($dotBrush, 990, 1322, 12, 12)

# Border.
$borderPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(28, 255, 255, 255), 4)
$g.DrawRectangle($borderPen, 8, 8, $width - 16, $height - 16)

$directory = Split-Path -Parent $Output
if (-not (Test-Path $directory)) { New-Item -ItemType Directory -Path $directory -Force | Out-Null }
$bmp.Save($Output, [System.Drawing.Imaging.ImageFormat]::Png)

$g.Dispose()
$bmp.Dispose()
$bg.Dispose()
$bottom.Dispose()
$cyan.Dispose()
$pink.Dispose()
$violet.Dispose()
$gridPen.Dispose()
$cyanPen.Dispose()
$pinkPen.Dispose()
$dotBrush.Dispose()
$borderPen.Dispose()

Write-Host "Cover template written to $Output"
