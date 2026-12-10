# The three "behaviour must not change" baselines (design 11, P0 section 2.1).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\dev\baselines.ps1 -Record
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\dev\baselines.ps1 -Check
#
# -Record writes build\baseline\expected\; -Check regenerates into build\baseline\run\
# and compares, printing OK/DIFF per artifact and exiting 1 on any difference. Every
# P1-P4 stage gate is this script plus the two ctest targets.
#
# The runs are isolated: a private copy of the two binaries lives in build\baseline\bin
# with its own projv_files\ and its own config.toml, so the developer's key, sessions
# and logs are never touched. Projected prompts and skills are re-copied from the build
# tree on every run, so a stage that changes what the model is told shows up as a diff.
$ErrorActionPreference = "Stop"
$record = $args -contains "-Record"
$check = $args -contains "-Check"
if (-not $record -and -not $check) { $record = $true }

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Resolve-Path (Join-Path $here "..\..")
$release = Join-Path $root "build\Release"
$base = Join-Path $root "build\baseline"
$bin = Join-Path $base "bin"
$ws = Join-Path $base "ws"
$port = 8795
$outDir = Join-Path $base "run"
# The REFERENCE copies live in the repository (tests\baseline): keeping them under
# build\ meant a clean build deleted them and every check reported "record first".
$ref = Join-Path $root "tests\baseline"

New-Item -ItemType Directory -Force -Path $bin, $ws, $outDir | Out-Null

# --- isolated binaries + their projv_files -------------------------------
foreach ($exe in "proJV_tui.exe", "proJV_studio.exe") {
    Copy-Item (Join-Path $release $exe) (Join-Path $bin $exe) -Force
}
$pf = Join-Path $bin "projv_files"
New-Item -ItemType Directory -Force -Path $pf | Out-Null
# Every run starts from the same state. sessions/, daily/, snapshots/ and logs/ are
# created by the binary and survive between runs otherwise, and the studio's demo
# state then depends on what the previous run left behind -- which showed up as a
# one-message drift in the view model, not as a code change.
foreach ($volatile in "sessions", "daily", "snapshots", "logs") {
    $stale = Join-Path $pf $volatile
    if (Test-Path $stale) { Remove-Item $stale -Recurse -Force }
}
foreach ($sub in "prompts", "squads", "skills", "theme", "pytool") {
    $src = Join-Path $release "projv_files\$sub"
    if (Test-Path $src) {
        # Clear the destination first: Copy-Item into an existing directory nests the
        # source inside it (theme\theme), which silently halves what the run sees.
        $dst = Join-Path $pf $sub
        if (Test-Path $dst) { Remove-Item $dst -Recurse -Force }
        Copy-Item $src $dst -Recurse -Force
    }
}
$cfg = @"
api_key = "baseline-dummy-key"
model = "deepseek-v4-flash"
base_url = "http://127.0.0.1:$port"
max_tokens = 4096
temperature = 0.0
reasoning_effort = "max"
context_window = 0
"@
Set-Content -Path (Join-Path $pf "config.toml") -Value $cfg -Encoding UTF8

# --- workspace: one 1x1 PNG, so the fake server's view_image call succeeds -
$png = [byte[]](0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A) +
       [byte[]](0x00,0x00,0x00,0x0D) +
       [System.Text.Encoding]::ASCII.GetBytes("IHDR") +
       [byte[]](0,0,0,1,0,0,0,1,8,6,0,0,0,0x1F,0x15,0xC4,0x89) +
       [byte[]](0,0,0,0) +
       [System.Text.Encoding]::ASCII.GetBytes("IEND") +
       [byte[]](0xAE,0x42,0x60,0x82)
[IO.File]::WriteAllBytes((Join-Path $ws "shot.png"), $png)

# --- artifact 1: the event stream, against the fake API ------------------
$captures = Join-Path $base "captures.jsonl"
$server = Start-Process -FilePath "py" `
    -ArgumentList @("-3", (Join-Path $root "tests\e2e\fake_server.py"), "$port", $captures) `
    -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 1200
if ($server.HasExited) { throw "fake DeepSeek API exited immediately on port $port" }
$streamPath = Join-Path $outDir "event_stream.jsonl"
try {
    Push-Location $ws
    try {
        $lines = & (Join-Path $bin "proJV_tui.exe") run -p "baseline probe: describe shot.png" `
            --jsonl --no-ts --max-turns 4 2>&1
    } finally {
        Pop-Location
    }
} finally {
    if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force }
}
# A session id carries the wall clock (session_YYYYMMDD_HHMMSS); everything else in
# the stream is a function of the request. Pin the id, keep the bytes.
$utf8 = New-Object System.Text.UTF8Encoding($false)
$stream = [regex]::Replace(($lines | Out-String), "session_\d{8}_\d{6}", "session_FIXED")
[IO.File]::WriteAllText($streamPath, $stream, $utf8)

# --- artifact 2: the view model ------------------------------------------
$vmPath = Join-Path $outDir "view_model.json"
& (Join-Path $bin "proJV_studio.exe") --demo-chat --dump-view-model $vmPath | Out-Null
if (-not (Test-Path $vmPath)) { throw "the studio did not write $vmPath" }
# The daily pane's prompt and output path carry TODAY: a date (2026-12-08) and an
# ISO week (2026-W50). Both are a function of when the baseline ran, so a run on
# Monday and a run on Tuesday would differ in every byte after it. Pin them, the
# same way the session id is pinned in the event stream above.
$vmText = [IO.File]::ReadAllText($vmPath)
$vmText = [regex]::Replace($vmText, "\d{4}-\d{2}-\d{2}", "DATE")
$vmText = [regex]::Replace($vmText, "\d{4}-W\d{2}", "WEEK")
# WHICH routine task is due is a function of the weekday (the weekly brief on Monday,
# the daily one otherwise), and how many lines are queued follows from it. That made
# this artifact flip at midnight -- measured: green all evening, red at 00:02 -- so the
# seed text and the queue depth are pinned the same way the date is. The shape of the
# pane, the labels and the derivation around them stay in the comparison.
$vmText = [regex]::Replace($vmText, '"text": "\[news-[^"]*"', '"text": "DAILY_SEED"')
$vmText = [regex]::Replace($vmText, '"queued": \d+', '"queued": Q')
[IO.File]::WriteAllText($vmPath, $vmText, $utf8)

# --- artifact 2b: the shape of the requests the model was given ----------
# The bodies themselves carry the workspace path, the date and the repository state,
# so they cannot be a baseline. The shape can: the model, the sampling parameters,
# the tool names offered and the role sequence. A rename or a per-turn injection
# shows up here and nowhere else.
$shapePath = Join-Path $outDir "request_shape.jsonl"
& "py" -3 (Join-Path $root "scripts\dev\request_shape.py") $captures $shapePath | Out-Null
if (-not (Test-Path $shapePath)) { throw "request_shape.py wrote nothing" }

# --- artifact 3: the case counts -----------------------------------------
$ctestOut = & ctest --test-dir (Join-Path $root "build") -C Release -N
$entries = ([regex]::Match(($ctestOut -join "`n"), "Total Tests:\s*(\d+)")).Groups[1].Value
# Five test executables since design 11 P5: the case count is their sum, so a test
# that moves between modules cannot look like a test that disappeared.
$cases = 0
foreach ($t in "engine", "tools", "client", "view", "studio") {
    $exe = Join-Path $root "build\tests\Release\proJV_tests_$t.exe"
    $out = & $exe --count 2>&1 | Out-String
    $m = [regex]::Match($out, "test cases passing the current filters:\s*(\d+)")
    if ($m.Success) { $cases += [int]$m.Groups[1].Value }
}
[IO.File]::WriteAllText((Join-Path $outDir "counts.txt"),
    ("ctest_entries: $entries`ndoctest_cases: $cases`n"),
    (New-Object System.Text.UTF8Encoding($false)))

# --- record or compare ---------------------------------------------------
$names = "event_stream.jsonl", "view_model.json", "request_shape.jsonl", "counts.txt"
if ($record) {
    Get-ChildItem -Path $outDir -File | ForEach-Object {
        Copy-Item $_.FullName (Join-Path $ref $_.Name) -Force
    }
    Write-Output "recorded baselines -> tests\baseline"
    foreach ($n in $names) {
        $p = Join-Path $outDir $n
        $size = if (Test-Path $p) { (Get-Item $p).Length } else { 0 }
        Write-Output ("  {0,-20} {1,8} bytes" -f $n, $size)
    }
    exit 0
}

$failed = 0
foreach ($n in $names) {
    $want = Join-Path $ref $n
    $got = Join-Path $outDir $n
    if (-not (Test-Path $want)) { Write-Output "MISSING  $n (record first)"; $failed++; continue }
    $a = (Get-FileHash $want -Algorithm SHA256).Hash
    $b = (Get-FileHash $got -Algorithm SHA256).Hash
    if ($a -eq $b) {
        Write-Output "OK       $n"
    } else {
        Write-Output "DIFF     $n"
        $failed++
        if ($n -ne "counts.txt") {
            $d = Compare-Object (Get-Content $want) (Get-Content $got) |
                 Select-Object -First 6
            $d | ForEach-Object { Write-Output ("         {0} {1}" -f $_.SideIndicator, $_.InputObject) }
        } else {
            Write-Output ("         expected: " + ((Get-Content $want) -join "; "))
            Write-Output ("         got:      " + ((Get-Content $got) -join "; "))
        }
    }
}
if ($failed) { Write-Output "$failed baseline(s) differ"; exit 1 }
Write-Output "all baselines identical"
exit 0
