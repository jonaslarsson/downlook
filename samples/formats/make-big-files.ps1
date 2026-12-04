# Makes big files in a "generated" folder next to this script, to test how Downlook handles them:
# big.log (about 6 MB, Downlook shows its last 4 MB) and big.csv (100 000 rows, it shows the first 20 000).
$dir = Join-Path $PSScriptRoot "generated"
New-Item -ItemType Directory -Force $dir | Out-Null

$lines = [System.Collections.Generic.List[string]]::new()
for ($i = 1; $i -le 80000; $i++) {
    $lines.Add(("2026-12-04 09:{0:00}:{1:00}.000 INFO  Line {2} of the big log, with some text to make it longer" -f (($i / 60) % 60), ($i % 60), $i))
}
[System.IO.File]::WriteAllLines((Join-Path $dir "big.log"), $lines)

$rows = [System.Collections.Generic.List[string]]::new()
$rows.Add("Id,Name,City,Amount")
$cities = "Stockholm", "Oslo", "Copenhagen", "Helsinki", "Reykjavik"
for ($i = 1; $i -le 100000; $i++) {
    $rows.Add("$i,Person $i,$($cities[$i % 5]),$([math]::Round($i * 1.37, 2))")
}
[System.IO.File]::WriteAllLines((Join-Path $dir "big.csv"), $rows)
"Made big.log and big.csv in $dir"
