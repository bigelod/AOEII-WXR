# Draws the VD2XrAPI05 icon: a desktop PC (monitor + tower) on a wheeled cart,
# to read as "portable PCVR development". Writes assets/icon.ico with PNG
# entries at 16..256 px.
#
#   powershell -ExecutionPolicy Bypass -File .\assets\make_icon.ps1

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing

$outPath = Join-Path $PSScriptRoot "icon.ico"

function New-RoundedPath {
    param([float]$X, [float]$Y, [float]$W, [float]$H, [float]$R)
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $R * 2
    $p.AddArc($X, $Y, $d, $d, 180, 90)
    $p.AddArc($X + $W - $d, $Y, $d, $d, 270, 90)
    $p.AddArc($X + $W - $d, $Y + $H - $d, $d, $d, 0, 90)
    $p.AddArc($X, $Y + $H - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

function New-IconBitmap {
    param([int]$Size)

    $bmp = New-Object System.Drawing.Bitmap($Size, $Size,
        [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.Clear([System.Drawing.Color]::Transparent)
    $s = $Size / 256.0
    $g.ScaleTransform($s, $s)

    $navy   = [System.Drawing.Color]::FromArgb(255, 13, 22, 36)
    $panel  = [System.Drawing.Color]::FromArgb(255, 24, 38, 58)
    $cyan   = [System.Drawing.Color]::FromArgb(255, 70, 211, 242)
    $deep   = [System.Drawing.Color]::FromArgb(255, 9, 47, 63)
    $orange = [System.Drawing.Color]::FromArgb(255, 233, 145, 60)
    $steel  = [System.Drawing.Color]::FromArgb(255, 58, 82, 110)

    # Plate
    $plate = New-RoundedPath 6 6 244 244 34
    $g.FillPath((New-Object System.Drawing.SolidBrush($navy)), $plate)
    $g.DrawPath((New-Object System.Drawing.Pen($steel, 5)), $plate)

    # Monitor
    $screen = New-RoundedPath 38 50 106 74 8
    $g.FillPath((New-Object System.Drawing.SolidBrush($deep)), $screen)
    $g.DrawPath((New-Object System.Drawing.Pen($cyan, 6)), $screen)

    # Screen content: three skewed bars, like a compositor being fed frames
    $barBrush = New-Object System.Drawing.SolidBrush(
        [System.Drawing.Color]::FromArgb(190, 70, 211, 242))
    $g.FillRectangle($barBrush, 54, 66, 30, 8)
    $g.FillRectangle($barBrush, 54, 82, 52, 8)
    $g.FillRectangle($barBrush, 54, 98, 74, 8)

    # Tower
    $tower = New-RoundedPath 160 50 56 116 8
    $g.FillPath((New-Object System.Drawing.SolidBrush($panel)), $tower)
    $g.DrawPath((New-Object System.Drawing.Pen($orange, 5)), $tower)
    $g.FillRectangle((New-Object System.Drawing.SolidBrush($steel)), 172, 68, 32, 7)
    $g.FillRectangle((New-Object System.Drawing.SolidBrush($steel)), 172, 84, 32, 7)
    $g.FillRectangle((New-Object System.Drawing.SolidBrush($cyan)), 172, 100, 20, 7)
    $power = New-Object System.Drawing.SolidBrush($orange)
    $g.FillEllipse($power, 176, 136, 16, 16)
    $g.FillEllipse((New-Object System.Drawing.SolidBrush($cyan)), 198, 140, 8, 8)

    # Monitor stand
    $g.FillRectangle((New-Object System.Drawing.SolidBrush($steel)), 82, 124, 18, 14)

    # Cart platform
    $deck = New-RoundedPath 30 138 196 20 9
    $g.FillPath((New-Object System.Drawing.SolidBrush($panel)), $deck)
    $g.DrawPath((New-Object System.Drawing.Pen($cyan, 5)), $deck)

    # Casters
    $wheelBrush = New-Object System.Drawing.SolidBrush($navy)
    $rimPen = New-Object System.Drawing.Pen($cyan, 5)
    $forkBrush = New-Object System.Drawing.SolidBrush($steel)
    foreach ($cx in 58, 96, 160, 198) {
        $g.FillRectangle($forkBrush, $cx - 4, 156, 8, 16)
        $g.FillEllipse($wheelBrush, $cx - 15, 166, 30, 30)
        $g.DrawEllipse($rimPen, $cx - 15, 166, 30, 30)
        $g.FillEllipse((New-Object System.Drawing.SolidBrush($cyan)),
                       $cx - 4, 177, 8, 8)
    }

    $g.ResetTransform()
    $g.Dispose()
    return $bmp
}

$sizes = 32, 64, 128, 256
$pngs = @()
$bitmaps = @()

foreach ($size in $sizes) {
    $bmp = New-IconBitmap -Size $size
    $bitmaps += $bmp
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $pngs += , $ms.ToArray()
    $ms.Dispose()
}

$fs = [System.IO.File]::Create($outPath)
$bw = New-Object System.IO.BinaryWriter($fs)

$bw.Write([UInt16]0)              # reserved
$bw.Write([UInt16]1)              # type: icon
$bw.Write([UInt16]$sizes.Count)   # image count

$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $dim = if ($sizes[$i] -ge 256) { 0 } else { $sizes[$i] }
    $bw.Write([byte]$dim)   # width
    $bw.Write([byte]$dim)   # height
    $bw.Write([byte]0)      # palette
    $bw.Write([byte]0)      # reserved
    $bw.Write([UInt16]1)    # planes
    $bw.Write([UInt16]32)   # bits per pixel
    $bw.Write([UInt32]$pngs[$i].Length)
    $bw.Write([UInt32]$offset)
    $offset += $pngs[$i].Length
}

foreach ($png in $pngs) { $bw.Write($png) }

$bw.Flush()
$bw.Dispose()
$fs.Dispose()

foreach ($bmp in $bitmaps) { $bmp.Dispose() }

Write-Host "wrote $outPath ($([System.IO.FileInfo]::new($outPath).Length) bytes)"
