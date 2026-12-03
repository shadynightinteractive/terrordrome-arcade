# Makes rsrc/arcade.ico: the plain icon Terrordrome_Arcade.exe is built with (a "T" in the Creepster font,
# SIL OFL, on a red glow - nothing of Terrordrome's artwork).  Install.exe later replaces it, on the
# player's PC, with the one made from the game's own logo (src/icon.c).  Same layout as that one:
# 256, 48, 32 and 16 pixels, 32-bit bitmaps, so the pictures can be swapped one for one.
#   pwsh tools/make_plain_icon.ps1
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$ttf = Join-Path (Split-Path -Parent $root) 'arcade_art\fonts\Creepster-Regular.ttf'
$pfc = New-Object System.Drawing.Text.PrivateFontCollection
$pfc.AddFontFile($ttf)
$big = New-Object System.Drawing.Bitmap 256, 256, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($big)
$g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAlias'
$path = New-Object System.Drawing.Drawing2D.GraphicsPath
$r = 44; $s = 256
$path.AddArc(0, 0, $r * 2, $r * 2, 180, 90); $path.AddArc($s - $r * 2, 0, $r * 2, $r * 2, 270, 90)
$path.AddArc($s - $r * 2, $s - $r * 2, $r * 2, $r * 2, 0, 90); $path.AddArc(0, $s - $r * 2, $r * 2, $r * 2, 90, 90); $path.CloseFigure()
$g.FillPath([System.Drawing.Brushes]::Black, $path)
$g.SetClip($path)
$glow = New-Object System.Drawing.Drawing2D.GraphicsPath; $glow.AddEllipse(-80, -80, 416, 416)
$br = New-Object System.Drawing.Drawing2D.PathGradientBrush $glow
$br.CenterColor = [System.Drawing.Color]::FromArgb(170, 8, 8); $br.SurroundColors = @([System.Drawing.Color]::FromArgb(20, 0, 0))
$g.FillRectangle($br, 0, 0, 256, 256)
$font = New-Object System.Drawing.Font $pfc.Families[0], 200, ([System.Drawing.FontStyle]::Regular), ([System.Drawing.GraphicsUnit]::Pixel)
$fmt = New-Object System.Drawing.StringFormat; $fmt.Alignment = 'Center'; $fmt.LineAlignment = 'Center'
$g.DrawString('T', $font, (New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(180, 0, 0, 0))), (New-Object System.Drawing.RectangleF 6, 16, 256, 256), $fmt)
$g.DrawString('T', $font, (New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(245, 245, 240))), (New-Object System.Drawing.RectangleF 0, 10, 256, 256), $fmt)
$g.Dispose()

$sizes = 256, 48, 32, 16
$ms = New-Object System.IO.MemoryStream; $bw = New-Object System.IO.BinaryWriter $ms
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]4)
$ofs = 6 + 16 * 4; $blobs = @()
foreach ($n in $sizes) {
    $bm = New-Object System.Drawing.Bitmap $n, $n, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $gg = [System.Drawing.Graphics]::FromImage($bm); $gg.InterpolationMode = 'HighQualityBicubic'; $gg.PixelOffsetMode = 'HighQuality'
    $gg.DrawImage($big, 0, 0, $n, $n); $gg.Dispose()
    $b = New-Object System.IO.MemoryStream; $w = New-Object System.IO.BinaryWriter $b
    $maskRow = [int]([math]::Floor(($n + 31) / 32)) * 4
    $w.Write([uint32]40); $w.Write([int32]$n); $w.Write([int32]($n * 2)); $w.Write([uint16]1); $w.Write([uint16]32)
    $w.Write([uint32]0); $w.Write([uint32]($n * $n * 4 + $maskRow * $n)); $w.Write([int32]0); $w.Write([int32]0); $w.Write([uint32]0); $w.Write([uint32]0)
    for ($y = $n - 1; $y -ge 0; $y--) { for ($x = 0; $x -lt $n; $x++) { $c = $bm.GetPixel($x, $y); $w.Write([byte]$c.B); $w.Write([byte]$c.G); $w.Write([byte]$c.R); $w.Write([byte]$c.A) } }
    $w.Write((New-Object byte[] ($maskRow * $n)))
    $blobs += , $b.ToArray(); $bm.Dispose()
}
for ($i = 0; $i -lt 4; $i++) {
    $n = $sizes[$i]; $d = if ($n -eq 256) { 0 } else { $n }
    $bw.Write([byte]$d); $bw.Write([byte]$d); $bw.Write([byte]0); $bw.Write([byte]0); $bw.Write([uint16]1); $bw.Write([uint16]32)
    $bw.Write([uint32]$blobs[$i].Length); $bw.Write([uint32]$ofs); $ofs += $blobs[$i].Length
}
foreach ($b in $blobs) { $bw.Write($b) }
[System.IO.File]::WriteAllBytes((Join-Path $root 'rsrc\arcade.ico'), $ms.ToArray())
$big.Save((Join-Path $root 'build\arcade_ico_preview.png'))
"rsrc\arcade.ico written ($($ms.Length) bytes)"
