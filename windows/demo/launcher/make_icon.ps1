# make_icon.ps1 OUTDIR : draw the MTL Live Demo icon (mtl.ico with 16-256 px, favicon.png 64 px).
# A rounded square in a blue gradient, a 3x3 "video wall" with one live (orange) tile, and "MTL".
param([string]$Out = $PSScriptRoot)
Add-Type -AssemblyName System.Drawing
function New-Rounded([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object Drawing.Drawing2D.GraphicsPath
    $p.AddArc($x, $y, 2 * $r, 2 * $r, 180, 90); $p.AddArc($x + $w - 2 * $r, $y, 2 * $r, 2 * $r, 270, 90)
    $p.AddArc($x + $w - 2 * $r, $y + $h - 2 * $r, 2 * $r, 2 * $r, 0, 90); $p.AddArc($x, $y + $h - 2 * $r, 2 * $r, 2 * $r, 90, 90)
    $p.CloseFigure(); return $p
}
function Draw([int]$n) {
    $bmp = New-Object Drawing.Bitmap $n, $n, ([Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAliasGridFit'; $g.InterpolationMode = 'HighQualityBicubic'
    $m = $n * 0.04
    $rect = New-Object Drawing.RectangleF $m, $m, ($n - 2 * $m), ($n - 2 * $m)
    $bg = New-Object Drawing.Drawing2D.LinearGradientBrush $rect, ([Drawing.Color]::FromArgb(255, 11, 42, 91)), ([Drawing.Color]::FromArgb(255, 51, 140, 237)), 45.0
    $g.FillPath($bg, (New-Rounded $m $m ($n - 2 * $m) ($n - 2 * $m) ($n * 0.2)))
    # 3x3 video wall in the upper part
    $gx = $n * 0.2; $gy = $n * 0.17; $gw = $n * 0.6; $gh = $n * 0.36; $gap = [Math]::Max(1, $n * 0.03)
    $tw = ($gw - 2 * $gap) / 3; $th = ($gh - 2 * $gap) / 3
    for ($r = 0; $r -lt 3; $r++) {
        for ($c = 0; $c -lt 3; $c++) {
            $col = if ($r -eq 1 -and $c -eq 2) { [Drawing.Color]::FromArgb(255, 231, 102, 36) } else { [Drawing.Color]::FromArgb(220, 255, 255, 255) }
            $b = New-Object Drawing.SolidBrush $col
            $x = $gx + $c * ($tw + $gap); $y = $gy + $r * ($th + $gap)
            if ($n -ge 32) { $g.FillPath($b, (New-Rounded $x $y $tw $th ([Math]::Max(0.5, $n * 0.012)))) } else { $g.FillRectangle($b, $x, $y, $tw, $th) }
        }
    }
    if ($n -ge 32) {
        $font = New-Object Drawing.Font 'Segoe UI', ($n * 0.24), ([Drawing.FontStyle]::Bold), ([Drawing.GraphicsUnit]::Pixel)
        $sf = New-Object Drawing.StringFormat; $sf.Alignment = 'Center'; $sf.LineAlignment = 'Center'
        $g.DrawString('MTL', $font, [Drawing.Brushes]::White, (New-Object Drawing.RectangleF 0, ($n * 0.55), $n, ($n * 0.34)), $sf)
    } else {
        $g.FillRectangle([Drawing.Brushes]::White, $n * 0.2, $n * 0.66, $n * 0.6, [Math]::Max(1, $n * 0.12))
    }
    $g.Dispose(); return $bmp
}
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$sizes = 16, 24, 32, 48, 64, 128, 256
$pngs = @()
foreach ($s in $sizes) {
    $ms = New-Object IO.MemoryStream; $b = Draw $s; $b.Save($ms, [Drawing.Imaging.ImageFormat]::Png)
    if ($s -eq 64) { $b.Save((Join-Path $Out 'favicon.png'), [Drawing.Imaging.ImageFormat]::Png) }
    if ($s -eq 256) { $b.Save((Join-Path $Out 'mtl-256.png'), [Drawing.Imaging.ImageFormat]::Png) }
    $b.Dispose(); $pngs += , $ms.ToArray()
}
# ICO with PNG entries (Vista and later).
$fs = [IO.File]::Create((Join-Path $Out 'mtl.ico')); $w = New-Object IO.BinaryWriter $fs
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$off = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $d = if ($sizes[$i] -ge 256) { 0 } else { $sizes[$i] }
    $w.Write([byte]$d); $w.Write([byte]$d); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([uint16]1); $w.Write([uint16]32); $w.Write([uint32]$pngs[$i].Length); $w.Write([uint32]$off)
    $off += $pngs[$i].Length
}
foreach ($p in $pngs) { $w.Write($p) }
$w.Close()
"icon: $(Join-Path $Out 'mtl.ico')"
