# Generates the button images used by cid.iss (installer and uninstaller), in CID's colours.
# They are committed, so this only needs to run again after changing a button.
# Usage: powershell -ExecutionPolicy Bypass -File packaging\windows\make-images.ps1
Add-Type -AssemblyName System.Drawing
$dir = Join-Path $PSScriptRoot 'images'
New-Item -ItemType Directory -Force $dir | Out-Null
$scale = 3 # drawn at 3x and scaled down by Setup, so they stay sharp up to 300 % DPI

$accent = [System.Drawing.Color]::FromArgb(0xef, 0x3b, 0x14)
$surface = [System.Drawing.Color]::FromArgb(0x2a, 0x2b, 0x30)
$text = [System.Drawing.Color]::FromArgb(0xec, 0xec, 0xef)
$muted = [System.Drawing.Color]::FromArgb(0x9a, 0x9b, 0xa3)

function New-Canvas([int]$w, [int]$h) {
    $bmp = New-Object System.Drawing.Bitmap ($w * $scale), ($h * $scale), ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $g.TextRenderingHint = 'AntiAliasGridFit'
    $g.Clear([System.Drawing.Color]::Transparent)
    return $bmp, $g
}

function Save([System.Drawing.Bitmap]$bmp, [System.Drawing.Graphics]$g, [string]$name) {
    $bmp.Save((Join-Path $dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
}

# Pill-shaped button with centred text.
function New-Pill([string]$label, [string]$name, [int]$w, [int]$h, $bg, $fg) {
    $bmp, $g = New-Canvas $w $h
    $W = $w * $scale; $H = $h * $scale; $d = $H - 1
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc(0, 0, $d, $d, 90, 180)
    $path.AddArc($W - $d - 1, 0, $d, $d, 270, 180)
    $path.CloseFigure()
    $g.FillPath((New-Object System.Drawing.SolidBrush $bg), $path)
    $font = New-Object System.Drawing.Font 'Segoe UI Semibold', (10.5 * $scale), ([System.Drawing.FontStyle]::Regular), ([System.Drawing.GraphicsUnit]::Point)
    $format = New-Object System.Drawing.StringFormat
    $format.Alignment = 'Center'; $format.LineAlignment = 'Center'
    $g.DrawString($label, $font, (New-Object System.Drawing.SolidBrush $fg), (New-Object System.Drawing.RectangleF 0, 0, $W, $H), $format)
    Save $bmp $g $name
}

# Window buttons (minimise / close), 46x32 like Windows' own.
function New-WindowButton([string]$kind, [string]$name) {
    $bmp, $g = New-Canvas 46 32
    $pen = New-Object System.Drawing.Pen $muted, (1.2 * $scale)
    $cx = 23 * $scale; $cy = 16 * $scale; $r = 5 * $scale
    if ($kind -eq 'close') {
        $g.DrawLine($pen, $cx - $r, $cy - $r, $cx + $r, $cy + $r)
        $g.DrawLine($pen, $cx - $r, $cy + $r, $cx + $r, $cy - $r)
    } else {
        $g.DrawLine($pen, $cx - $r, $cy, $cx + $r, $cy)
    }
    Save $bmp $g $name
}

New-Pill 'Instalar' 'button-install.png' 160 40 $accent ([System.Drawing.Color]::White)
New-Pill 'Actualizar' 'button-update.png' 160 40 $accent ([System.Drawing.Color]::White)
New-Pill 'Desinstalar' 'button-uninstall.png' 160 40 $accent ([System.Drawing.Color]::White)
New-Pill 'Cancelar' 'button-cancel.png' 120 34 $surface $text
New-WindowButton 'minimize' 'window-minimize.png'
New-WindowButton 'close' 'window-close.png'
Get-ChildItem $dir | Select-Object Name, Length
