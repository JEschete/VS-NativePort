<#
.SYNOPSIS
    Live ending route (#62): credits, results, the clear-save offer, the return to Title and the next game, driven
    by scripted controller input, with frame captures and expectations checked per route.

.DESCRIPTION
    No save reaches the ending, so each route starts from the first save point (Worker's Breakroom, zone 9 room 16)
    and uses VS.Desktop's --debug-zone-jump to take the scripted zone transition of MAP136's handoff into zone 66
    room 0 (MAP137). From there the original entry events of MAP137, MAP138 and MAP178 play the ending, the credits,
    the results and the title's clear-save offer unchanged; Circle presses answer the dialogue, then the routes
    drive the menus. Flags, HP, inventory and progress are those of the first save: no state is edited.

    Routes (all run unless -Route names some):
      credits-decline-reset  unskipped credits to fin, results, clear save declined, Continue of slot 1: Title -> Game
      skip-accept-continue   Start skips the credits, results, clear save accepted into slot 2, Continue of that save

    Every run uses --fixed-frame-ticks 7, --scripted input and debug-level logging. Each route copies the binaries from -BinRoot into
    <Out>\<route>\bin (so logs and saves stay per route), writes frame_<tick>.bmp captures and PNG copies named by
    checkpoint, and <Out>\summary.json. Debug builds also check log lines; Release has logging compiled out, so it
    is checked by captures, written saves and the exit code. Exits 1 when any expectation fails.

.EXAMPLE
    powershell -NoProfile -File tools\test\verify_ending.ps1 -Config Debug
    powershell -NoProfile -File tools\test\verify_ending.ps1 -Config Release -Route skip-accept-continue
#>
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Debug',
    [string]$BinRoot = '',
    [string]$Out = '',
    [string]$FirstSave = '',
    [string[]]$Route = @(),
    [int]$Speed = 32,
    [int]$TimeoutSeconds = 1800
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
function Resolve-Full([string]$path) {
    if ([IO.Path]::IsPathRooted($path)) { return $path }
    return [IO.Path]::GetFullPath((Join-Path $repo $path))
}
if (-not $BinRoot) { $BinRoot = "build\$Config" }
if (-not $Out) { $Out = "build\verify62\ending-$Config" }
if (-not $FirstSave) { $FirstSave = 'build\Debug\replay-saves\first-save\slot00.vssave' }
$BinRoot = Resolve-Full $BinRoot
$Out = Resolve-Full $Out
$FirstSave = Resolve-Full $FirstSave
if ($Config -eq 'Debug' -or -not (Test-Path (Join-Path $BinRoot 'VS.Desktop.exe'))) {
    $desktopBin = Join-Path $BinRoot 'Desktop'
    if (Test-Path (Join-Path $desktopBin 'VS.Desktop.exe')) { $BinRoot = $desktopBin }
}
if (-not (Test-Path (Join-Path $BinRoot 'VS.Desktop.exe'))) { throw "No VS.Desktop.exe in $BinRoot" }
if (-not (Test-Path $FirstSave)) {
    throw "First save not found: $FirstSave (recreate it as described in .github\copilot-instructions.md)"
}
if (-not $Out.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) {
    throw "-Out must lie inside the repository so VS.Desktop finds Native\data and disks\"
}

# The first save's route to free control on the save point (tick ~1966), then the jump into the ending.
$loadFirstSave = @('1000:Start', '1300:Circle', '1600:Circle', '1800:Up', '1900:Circle')
$jump = '2100:66:0:4:2'
function Repeat-Press([string]$button, [int]$first, [int]$last, [int]$step) {
    $presses = @()
    for ($t = $first; $t -le $last; $t += $step) { $presses += "${t}:$button" }
    return $presses
}

# Circle answers the ending events' dialogue every 30 ticks until the ending starts (tick ~16190).
$dialogue = Repeat-Press 'Circle' 2610 16080 30
function Shot([int]$tick, [string]$label, [switch]$Dark) {
    return [pscustomobject]@{ tick = $tick; label = $label; dark = [bool]$Dark }
}
$chain = @('debug\.jump: zone jump to zone 66 room 0 tile 4,2', 'field: room room\.untitled-137: converted records',
           'field: room room\.untitled-138: converted records', 'field: room room\.untitled-178: converted records',
           'boot: session mode: ending', 'XA start: .*ENDING\.XA')
$story = @((Shot 2000 'first-save-field'), (Shot 2400 'map137-opening'), (Shot 4500 'map137-dialogue'),
           (Shot 6300 'map137-sunrise'), (Shot 12900 'map178-town'), (Shot 15900 'epilogue-text' -Dark),
           (Shot 16500 'phantom-pain-ripple' -Dark), (Shot 16800 'credits-logo'),
           (Shot 17100 'credits-illustration'))
$routes = @(
    [pscustomobject]@{
        name = 'credits-decline-reset'
        description = 'Unskipped credits to fin, results, clear save declined (Cross, then No at "Save now?"), ' +
                      'Start skips the boot movie, Continue loads slot 1 again: a second Title -> Game.'
        frames = 50500
        presses = $loadFirstSave + $dialogue + @('45150:Circle', '45650:Cross', '45950:Down', '46050:Circle',
                  '47075:Start', '47450:Circle', '47750:Circle', '47950:Up', '48050:Circle')
        captures = $story + @((Shot 24000 'credits-scroll'), (Shot 33000 'credits-late'),
                   (Shot 42600 'credits-copyright' -Dark), (Shot 43200 'credits-fin' -Dark),
                   (Shot 44000 'results-counting'), (Shot 45000 'results'), (Shot 45500 'clear-save-list'),
                   (Shot 45850 'save-now-reminder'), (Shot 46000 'save-now-no'), (Shot 46400 'boot-publisher' -Dark),
                   (Shot 47300 'title-continue'), (Shot 47850 'load-confirm-no'), (Shot 48000 'load-confirm-yes'),
                   (Shot 48400 'field-again'), (Shot 50400 'field-again-late'))
        log = $chain + @('input: pressed Circle', 'boot: session mode: title', 'save: Staged original ending clear save',
              'input: pressed Cross', 'movie: .*TITLE\.STR', 'input: pressed Start',
              'save: Native load request: slot=0 status=1', 'boot: session mode: gameplay',
              'save: Native resume applied before room-event dispatch')
        absent = @('save: Native save request')
        saves = @([pscustomobject]@{ file = 'slot00.vssave'; clear = 0; zone = 'zone/9' },
                  [pscustomobject]@{ file = 'slot01.vssave'; absent = $true })
    },
    [pscustomobject]@{
        name = 'skip-accept-continue'
        description = 'Start skips the credits, results, clear save accepted into slot 2 (Down, Circle, Up, ' +
                      'Circle), Cross leaves, Start skips the boot movie, Continue (the cursor starts on the ' +
                      'newest save, slot 2), loads slot 2 (the clear save).'
        frames = 27000
        presses = $loadFirstSave + $dialogue + @('20000:Start', '21500:Circle', '22000:Down', '22100:Circle',
                  '22300:Up', '22400:Circle', '22700:Cross', '23700:Start', '24100:Circle', '24400:Circle',
                  '24600:Up', '24700:Circle')
        captures = $story + @((Shot 19950 'credits-before-skip'), (Shot 20400 'results-counting'),
                   (Shot 21400 'results'), (Shot 21800 'clear-save-list'), (Shot 22050 'slot2-selected'),
                   (Shot 22200 'overwrite-confirm-no'), (Shot 22350 'overwrite-confirm-yes'),
                   (Shot 22600 'save-complete'), (Shot 22900 'boot-publisher' -Dark), (Shot 23900 'title-continue'),
                   (Shot 24250 'load-list-cursor-slot2'), (Shot 24500 'load-confirm-no'),
                   (Shot 24650 'load-confirm-yes'), (Shot 25000 'cleared-game-field'),
                   (Shot 26900 'cleared-game-field-late'))
        log = $chain + @('input: pressed Start', 'boot: session mode: title', 'save: Staged original ending clear save',
              'save: Native save request: slot=1 status=0', 'save: Saved native slot 1 generation 1 zone 1 room 0',
              'input: pressed Cross', 'movie: .*TITLE\.STR', 'input: pressed Start',
              'save: Native load request: slot=1 status=1', 'boot: session mode: gameplay',
              'save: Native resume applied before room-event dispatch')
        saves = @([pscustomobject]@{ file = 'slot00.vssave'; clear = 0; zone = 'zone/9' },
                  [pscustomobject]@{ file = 'slot01.vssave'; clear = 1; zone = 'zone/1' })
    }
)
if ($Route.Count -gt 0) {
    $unknown = $Route | Where-Object { $routes.name -notcontains $_ }
    if ($unknown) { throw "Unknown route(s): $($unknown -join ', ')" }
    $routes = $routes | Where-Object { $Route -contains $_.name }
}

function Get-FrameStats([string]$path) {
    $bmp = [System.Drawing.Bitmap]::FromFile($path)
    try {
        $sum = 0.0; $sq = 0.0; $n = 0
        for ($y = 4; $y -lt $bmp.Height; $y += 8) {
            for ($x = 4; $x -lt $bmp.Width; $x += 8) {
                $c = $bmp.GetPixel($x, $y)
                $l = 0.299 * $c.R + 0.587 * $c.G + 0.114 * $c.B
                $sum += $l; $sq += $l * $l; $n++
            }
        }
        $mean = $sum / $n
        return [pscustomobject]@{
            mean = [Math]::Round($mean, 1)
            stddev = [Math]::Round([Math]::Sqrt([Math]::Max(0, $sq / $n - $mean * $mean)), 1)
        }
    } finally { $bmp.Dispose() }
}

function Read-Save([string]$path) {
    if (-not (Test-Path $path)) { return $null }
    $save = Get-Content $path -Raw | ConvertFrom-Json
    return [pscustomobject]@{
        file = Split-Path $path -Leaf
        # The file list's CLEAR count reads script flag 0 (stateFlags.clear_count), not the score record.
        clear_count = [int]$save.state.script_flags[0]
        zone = $save.state.location.zone
        room = $save.state.location.room
        map_completion = $save.state.score.map_completion
        generation = $save.generation
    }
}

$results = @()
$failures = 0
New-Item -ItemType Directory -Force $Out | Out-Null
foreach ($r in $routes) {
    $dir = Join-Path $Out $r.name
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    $bin = Join-Path $dir 'bin'
    $saves = Join-Path $dir 'saves'
    $frames = Join-Path $dir 'frames'
    New-Item -ItemType Directory -Force $bin, $saves, $frames | Out-Null
    Get-ChildItem $BinRoot -File | Where-Object { $_.Extension -in '.exe', '.dll', '.pdb' } |
        Copy-Item -Destination $bin
    $config = Join-Path $BinRoot 'config'
    if (-not (Test-Path $config) -and (Split-Path $BinRoot -Leaf) -eq 'Desktop') {
        $config = Join-Path (Split-Path $BinRoot -Parent) 'config'
    }
    if (Test-Path $config) { Copy-Item $config $bin -Recurse }
    Copy-Item $FirstSave (Join-Path $saves 'slot00.vssave')

    $ticks = @($r.captures | ForEach-Object { $_.tick }) | Sort-Object -Unique
    $argv = @('--scripted', '--fixed-frame-ticks', '7', '--log-level', 'debug', '--speed', "$Speed", '--frames', "$($r.frames)",
              '--save-dir', "`"$saves`"", '--capture', "`"$frames`"", '--at', ($ticks -join ','),
              '--press', ($r.presses -join ','), '--debug-zone-jump', $jump)
    $started = Get-Date
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo.FileName = Join-Path $bin 'VS.Desktop.exe'
    $p.StartInfo.WorkingDirectory = $bin
    $p.StartInfo.UseShellExecute = $false
    $p.StartInfo.RedirectStandardOutput = $true
    $p.StartInfo.RedirectStandardError = $true
    $p.StartInfo.Arguments = $argv -join ' '
    Set-Content (Join-Path $dir 'command.txt') "`"$($p.StartInfo.FileName)`" $($p.StartInfo.Arguments)"
    if (-not $p.Start()) { throw "VS.Desktop did not start for $($r.name)" }
    $stdout = $p.StandardOutput.ReadToEndAsync()
    $stderr = $p.StandardError.ReadToEndAsync()
    $timedOut = -not $p.WaitForExit($TimeoutSeconds * 1000)
    if ($timedOut) { $p.Kill(); $p.WaitForExit() }
    $exitCode = $p.ExitCode
    $p.Dispose()
    Set-Content (Join-Path $dir 'stdout.txt') ($stdout.Result + $stderr.Result)
    $checks = @()
    function Add-Check([string]$name, [bool]$ok, [string]$detail) {
        $script:checks += [pscustomobject]@{ check = $name; ok = $ok; detail = $detail }
    }
    Add-Check 'exit' ((-not $timedOut) -and $exitCode -eq 0) "exit $exitCode$(if ($timedOut) { ' (timed out)' })"

    foreach ($c in $r.captures) {
        $bmp = Join-Path $frames "frame_$($c.tick).bmp"
        if (-not (Test-Path $bmp)) {
            Add-Check "capture $($c.tick) $($c.label)" $false 'missing'
            continue
        }
        $png = Join-Path $frames ('{0:D5}-{1}.png' -f $c.tick, $c.label)
        $image = [System.Drawing.Image]::FromFile($bmp)
        try { $image.Save($png, [System.Drawing.Imaging.ImageFormat]::Png) } finally { $image.Dispose() }
        $stats = Get-FrameStats $bmp
        # Dark frames (fades, black backgrounds with small text) only need to exist.
        $ok = if ($c.dark) { $true } else { $stats.stddev -ge 6 }
        Add-Check "capture $($c.tick) $($c.label)" $ok "mean $($stats.mean) stddev $($stats.stddev)"
    }

    $logPath = Join-Path $bin 'vs-native.log'
    $log = if (Test-Path $logPath) { Get-Content $logPath } else { @() }
    if ($Config -eq 'Debug') {
        Add-Check 'log present' ($log.Count -gt 0) $logPath
        # Log expectations are ordered: each must match a line after the previous one's match.
        $next = 0
        foreach ($pattern in $r.log) {
            $found = -1
            for ($i = $next; $i -lt $log.Count; $i++) {
                if ($log[$i] -match $pattern) { $found = $i; break }
            }
            $detail = if ($found -ge 0) { $log[$found].Trim() } else { "not found after line $next" }
            Add-Check "log /$pattern/" ($found -ge 0) $detail
            if ($found -ge 0) { $next = $found + 1 }
        }
        foreach ($pattern in @($r.absent | Where-Object { $_ })) {
            $hits = @($log | Select-String -Pattern $pattern)
            Add-Check "log absent /$pattern/" ($hits.Count -eq 0) $(if ($hits) { $hits[0].Line.Trim() } else { '' })
        }
        $crash = @($log | Select-String -Pattern '\[error\].*crash:')
        Add-Check 'no crash' ($crash.Count -eq 0) $(if ($crash) { $crash[0].Line } else { '' })
    }

    $saveFiles = Get-ChildItem $saves -Filter *.vssave | Sort-Object Name | ForEach-Object { Read-Save $_.FullName }
    foreach ($expect in $r.saves) {
        $save = $saveFiles | Where-Object { $_.file -eq $expect.file }
        if ($expect.absent) {
            Add-Check "save $($expect.file) absent" ($null -eq $save) $(if ($save) { 'written' } else { 'not written' })
            continue
        }
        $ok = $null -ne $save -and $save.clear_count -eq $expect.clear
        if ($ok -and $expect.zone) { $ok = $save.zone -eq $expect.zone }
        $detail = if ($save) { "clear_count $($save.clear_count) zone $($save.zone) room $($save.room)" } else { 'missing' }
        Add-Check "save $($expect.file)" $ok $detail
    }
    $failed = @($checks | Where-Object { -not $_.ok }).Count
    $failures += $failed
    $results += [pscustomobject]@{
        route = $r.name
        description = $r.description
        status = $(if ($failed -eq 0) { 'passed' } else { 'failed' })
        exit_code = $exitCode
        seconds = [Math]::Round(((Get-Date) - $started).TotalSeconds)
        saves = @($saveFiles)
        checks = $checks
    }
    $color = if ($failed -eq 0) { 'Green' } else { 'Red' }
    Write-Host ("{0}: {1} ({2} checks, {3} failed)" -f $r.name, $results[-1].status, $checks.Count, $failed) -ForegroundColor $color
    $checks | Where-Object { -not $_.ok } | ForEach-Object { Write-Host "  FAIL $($_.check): $($_.detail)" }
}

$revision = (git -C $repo rev-parse HEAD 2>$null)
$dirty = @(git -C $repo status --porcelain --untracked-files=no 2>$null).Count -gt 0
$summary = [pscustomobject]@{
    schema = 1
    config = $Config
    bin_root = $BinRoot
    first_save = $FirstSave
    revision = $revision
    dirty = $dirty
    speed = $Speed
    fixed_frame_ticks = 7
    jump = $jump
    status = $(if ($failures -eq 0) { 'passed' } else { 'failed' })
    routes = $results
}
$summary | ConvertTo-Json -Depth 6 | Set-Content (Join-Path $Out 'summary.json') -Encoding utf8
Write-Host "summary: $(Join-Path $Out 'summary.json')"
if ($failures -ne 0) { exit 1 }
exit 0
