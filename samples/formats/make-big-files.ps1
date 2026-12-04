# Makes big files in a "generated" folder next to this script, to test how Downlook handles them:
# big.log (about 6 MB, Downlook shows its last 4 MB), big.csv (100 000 rows, it shows the first 20 000),
# big.bin (64 MB of bytes, shown as hex) and big.s19 (an S-record file with 16 MB in 40 segments).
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
$random = [byte[]]::new(64MB)
[System.Random]::new(1).NextBytes($random)
[System.IO.File]::WriteAllBytes((Join-Path $dir "big.bin"), $random)

Add-Type -TypeDefinition @'
using System; using System.IO; using System.Text;
public static class SRecords {
    public static void Write(string path, byte[] bytes) {
        using (var w = new StreamWriter(path, false, Encoding.ASCII)) {
            int at = 0;
            for (int seg = 0; seg < 40; seg++) {
                uint address = 0x08000000u + (uint)seg * 0x100000u;
                for (int i = 0; i < 0x66666; i += 32, at += 32) {
                    var sb = new StringBuilder("S3");
                    int n = Math.Min(32, 0x66666 - i), sum = n + 5;
                    sb.Append((n + 5).ToString("X2"));
                    uint a = address + (uint)i;
                    sb.Append(a.ToString("X8"));
                    sum += (int)(a & 0xFF) + (int)((a >> 8) & 0xFF) + (int)((a >> 16) & 0xFF) + (int)(a >> 24);
                    for (int j = 0; j < n; j++) { byte b = bytes[(at + j) % bytes.Length]; sb.Append(b.ToString("X2")); sum += b; }
                    sb.Append((0xFF - (sum & 0xFF)).ToString("X2"));
                    w.Write(sb.Append("\r\n").ToString());
                }
            }
            w.Write("S70508000000F2\r\n");
        }
    }
}
'@
[SRecords]::Write((Join-Path $dir "big.s19"), $random)
"Made big.log, big.csv, big.bin and big.s19 in $dir"
