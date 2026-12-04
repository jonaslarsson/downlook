# Adds a line to app.log every second, to test that Downlook follows the end of a log.
# Open app.log in Downlook first, then run this. Stop it with Ctrl+C.
$log = Join-Path $PSScriptRoot "app.log"
$levels = "INFO ", "INFO ", "INFO ", "DEBUG", "WARN "
$n = 0
while ($true) {
    $n++
    $time = Get-Date -Format "yyyy-MM-dd HH:mm:ss.fff"
    Add-Content -Path $log -Value "$time $($levels[$n % $levels.Count]) Test line $n" -Encoding utf8
    Start-Sleep -Seconds 1
}
