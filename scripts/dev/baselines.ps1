# The baseline gate, from PowerShell: one line, because the implementation is cross-platform.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\dev\baselines.ps1 -Check
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\dev\baselines.ps1 -Record
#
# The gate itself lives in baselines.py: a check that only runs on one of the two platforms
# protects only one developer, and the shell was the only thing keeping it there. PowerShell
# spells the switches with one dash, Python with two, so they are translated here rather than
# teaching both tools two dialects.
$ErrorActionPreference = "Stop"
$mapped = @()
foreach ($a in $args) {
    switch ($a) {
        "-Record" { $mapped += "--record" }
        "-Check" { $mapped += "--check" }
        default { $mapped += $a }
    }
}
& py -3 (Join-Path $PSScriptRoot "baselines.py") @mapped
exit $LASTEXITCODE
