# Draws src\app.ico. Run this again after changing the design.
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot
$sizes = 16, 20, 24, 32, 40, 48, 64, 128, 256
$images = @()

foreach ($s in $sizes) {
    $bmp = New-Object Drawing.Bitmap $s, $s
    $g = [Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $u = $s / 32.0
    $pt = { param($x, $y) New-Object Drawing.PointF ([single]($x * $u)), ([single]($y * $u)) }

    # Page with a folded corner
    $page = New-Object Drawing.Drawing2D.GraphicsPath
    $page.AddPolygon([Drawing.PointF[]]@((& $pt 4 1), (& $pt 20 1), (& $pt 28 9), (& $pt 28 31), (& $pt 4 31)))
    $g.FillPath((New-Object Drawing.SolidBrush ([Drawing.Color]::White)), $page)
    $g.DrawPath((New-Object Drawing.Pen ([Drawing.Color]::FromArgb(120, 130, 145)), ([single][math]::Max(1, 1.2 * $u))), $page)
    $g.FillPolygon((New-Object Drawing.SolidBrush ([Drawing.Color]::FromArgb(190, 200, 212))),
        [Drawing.PointF[]]@((& $pt 20 1), (& $pt 20 9), (& $pt 28 9)))

    # Blue band with a white M
    $g.FillRectangle((New-Object Drawing.SolidBrush ([Drawing.Color]::FromArgb(9, 105, 218))),
        [single](1 * $u), [single](12 * $u), [single](30 * $u), [single](15 * $u))
    $pen = New-Object Drawing.Pen ([Drawing.Color]::White), ([single](3 * $u))
    $pen.LineJoin = 'Miter'
    $g.DrawLines($pen, [Drawing.PointF[]]@((& $pt 9 25), (& $pt 9 15.5), (& $pt 16 22), (& $pt 23 15.5), (& $pt 23 25)))
    $g.Dispose()

    $ms = New-Object IO.MemoryStream
    $bmp.Save($ms, [Drawing.Imaging.ImageFormat]::Png)
    $images += , $ms.ToArray()
    $bmp.Dispose()
}

$out = New-Object IO.MemoryStream
$w = New-Object IO.BinaryWriter $out
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $dim = [byte]($sizes[$i] % 256)
    $w.Write($dim); $w.Write($dim); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([uint16]1); $w.Write([uint16]32)
    $w.Write([uint32]$images[$i].Length); $w.Write([uint32]$offset)
    $offset += $images[$i].Length
}
foreach ($img in $images) { $w.Write([byte[]]$img) }
[IO.File]::WriteAllBytes("$root\src\app.ico", $out.ToArray())
