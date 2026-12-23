$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $PSScriptRoot 'wizard'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$icon = [System.Drawing.Image]::FromFile((Join-Path $root 'assets\icons\clipstudio_256.png'))

$bg = [System.Drawing.ColorTranslator]::FromHtml('#121212')
$accent = [System.Drawing.ColorTranslator]::FromHtml('#1ED760')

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

    $glow = New-Object System.Drawing.Drawing2D.GraphicsPath
    $glow.AddEllipse([int](-0.35 * $w), [int](0.05 * $h), [int](1.7 * $w), [int](0.62 * $h))
    $pgb = New-Object System.Drawing.Drawing2D.PathGradientBrush($glow)
    $pgb.CenterColor = [System.Drawing.Color]::FromArgb(70, $accent)
    $pgb.SurroundColors = @([System.Drawing.Color]::FromArgb(0, $accent))
    $g.FillPath($pgb, $glow)

    $iconSize = [int](72 * $scale)
    $g.DrawImage($icon, [int](($w - $iconSize) / 2), [int](0.30 * $h - $iconSize / 2), $iconSize, $iconSize)

    $font = New-Object System.Drawing.Font('Segoe UI Semibold', [single](15 * $scale), [System.Drawing.FontStyle]::Regular, [System.Drawing.GraphicsUnit]::Pixel)
    $sf = New-Object System.Drawing.StringFormat
    $sf.Alignment = 'Center'
    $g.DrawString('ClipStudio', $font, [System.Drawing.Brushes]::White, [single]($w / 2), [single](0.30 * $h + $iconSize / 2 + 12 * $scale), $sf)

    $sub = New-Object System.Drawing.Font('Segoe UI', [single](10.5 * $scale), [System.Drawing.FontStyle]::Regular, [System.Drawing.GraphicsUnit]::Pixel)
    $muted = New-Object System.Drawing.SolidBrush([System.Drawing.ColorTranslator]::FromHtml('#9AA4B2'))
    $g.DrawString('Replay · Clip · Edit', $sub, $muted, [single]($w / 2), [single](0.30 * $h + $iconSize / 2 + 34 * $scale), $sf)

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
