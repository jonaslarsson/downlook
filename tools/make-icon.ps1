# Makes src\app.ico from an SVG drawing, using Inkscape to draw each size.
#   .\make-icon.ps1                  draws tools\icon.svg
#   .\make-icon.ps1 -Svg other.svg   draws another design, and keeps it as tools\icon.svg
param([string]$Svg = "$PSScriptRoot\icon.svg")
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$sizes = 16, 20, 24, 32, 40, 48, 64, 128, 256

$inkscape = (Get-Command inkscape -ErrorAction SilentlyContinue).Source
if (-not $inkscape) { $inkscape = "$env:ProgramFiles\Inkscape\bin\inkscape.exe" }
if (-not (Test-Path $inkscape)) { throw "Inkscape is needed to draw the icon: https://inkscape.org" }

$Svg = (Resolve-Path $Svg).Path
if ($Svg -ne (Join-Path $PSScriptRoot "icon.svg")) { Copy-Item $Svg (Join-Path $PSScriptRoot "icon.svg") }

$tmp = Join-Path ([IO.Path]::GetTempPath()) "downlook-icon"
New-Item -ItemType Directory -Force $tmp | Out-Null
$images = @()
foreach ($s in $sizes) {
    $png = Join-Path $tmp "$s.png"
    & $inkscape $Svg --export-type=png "--export-filename=$png" -w $s -h $s 2>$null | Out-Null
    if (-not (Test-Path $png)) { throw "Inkscape did not draw the $s x $s image" }
    $images += , [IO.File]::ReadAllBytes($png)
}
Remove-Item -Recurse -Force $tmp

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
"Wrote src\app.ico from $Svg"
