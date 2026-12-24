$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $PSScriptRoot 'wizard'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$icon = [System.Drawing.Image]::FromFile((Join-Path $root 'assets\icons\fragman_256.png'))

$bg = [System.Drawing.ColorTranslator]::FromHtml('#0b0b0c')
$accent = [System.Drawing.ColorTranslator]::FromHtml('#ffd84a')

$fonts = New-Object System.Drawing.Text.PrivateFontCollection
$fonts.AddFontFile((Join-Path $root 'assets\fonts\BarlowCondensed-SemiBold.ttf'))
$fonts.AddFontFile((Join-Path $root 'assets\fonts\Barlow-Regular.ttf'))
$titleFont = $fonts.Families | Where-Object Name -like 'Barlow Condensed*' | Select-Object -First 1
$textFont = $fonts.Families | Where-Object Name -eq 'Barlow' | Select-Object -First 1

function New-Canvas([int]$w, [int]$h) {
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $g.InterpolationMode = 'HighQualityBicubic'
    $g.TextRenderingHint = 'AntiAliasGridFit'
    $g.Clear($bg)
    return @($bmp, $g)
}

foreach ($scale in 1, 2) {
    $w = 164 * $scale; $h = 314 * $scale
    $bmp, $g = New-Canvas $w $h

    $iconSize = [int](72 * $scale)
    $g.DrawImage($icon, [int](($w - $iconSize) / 2), [int](0.30 * $h - $iconSize / 2), $iconSize, $iconSize)

    $font = New-Object System.Drawing.Font($titleFont, [single](26 * $scale), [System.Drawing.FontStyle]::Regular, [System.Drawing.GraphicsUnit]::Pixel)
    $sf = New-Object System.Drawing.StringFormat
    $sf.Alignment = 'Center'
    $g.DrawString('Fragman', $font, [System.Drawing.Brushes]::White, [single]($w / 2), [single](0.30 * $h + $iconSize / 2 + 10 * $scale), $sf)

    $sub = New-Object System.Drawing.Font($textFont, [single](12 * $scale), [System.Drawing.FontStyle]::Regular, [System.Drawing.GraphicsUnit]::Pixel)
    $muted = New-Object System.Drawing.SolidBrush([System.Drawing.ColorTranslator]::FromHtml('#b5b2a9'))
    $g.DrawString('Replay · Clip · Edit', $sub, $muted, [single]($w / 2), [single](0.30 * $h + $iconSize / 2 + 42 * $scale), $sf)

    $g.FillRectangle((New-Object System.Drawing.SolidBrush($accent)), 0, $h - [int](3 * $scale), $w, [int](3 * $scale))

    $g.Dispose()
    $bmp.Save((Join-Path $outDir ("large_{0}x.bmp" -f $scale)), [System.Drawing.Imaging.ImageFormat]::Bmp)
    $bmp.Dispose()
}

foreach ($scale in 1, 2) {
    $s = 55 * $scale
    $bmp, $g = New-Canvas $s $s
    $pad = [int](6 * $scale)
    $g.DrawImage($icon, $pad, $pad, $s - 2 * $pad, $s - 2 * $pad)
    $g.Dispose()
    $bmp.Save((Join-Path $outDir ("small_{0}x.bmp" -f $scale)), [System.Drawing.Imaging.ImageFormat]::Bmp)
    $bmp.Dispose()
}

$icon.Dispose()
Write-Host "Wizard images written to $outDir"
