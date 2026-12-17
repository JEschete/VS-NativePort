<#
.SYNOPSIS
    Run the configured PS1 disc in RetroArch using CLI and Remote RetroPad input.
.DESCRIPTION
    Uses an isolated configuration, saves and screenshots below -Out. Input and
    capture times are wall-clock seconds, not native-port ticks. -Record also
    writes video and audio to recordings\*.mkv; RetroArch starts a new file,
    named by its wall-clock start, whenever the core changes its video timing.
    Keep the output local: it includes disc-derived captures and core
    diagnostics.
#>
param(
    [string]$Out = 'build\reference-capture',
    [string]$Press = '48:Start,62:Circle',
    [string]$At = '84,88,92',
    [ValidateRange(1, 3600)]
    [int]$Seconds = 100,
    [switch]$Record,
    [string]$RetroArchRoot = 'F:\Emulators\LaunchBox\Emulators\RetroArch'
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$output = [IO.Path]::GetFullPath((Join-Path $repo $Out))
$commandPort = 56509
$inputPort = 56519
$buttons = @{ Cross = 0; Circle = 8; Square = 1; Triangle = 9
              Select = 2; Start = 3; Up = 4; Down = 5; Left = 6; Right = 7 }
$schedule = @()
if ($Press) {
    foreach ($entry in ($Press -split ',')) {
        $parts = $entry -split ':'
        if ($parts.Count -ne 2 -or -not $buttons.ContainsKey($parts[1])) {
            throw "Invalid press: $entry"
        }
        $schedule += @{ at = [double]$parts[0]; button = $buttons[$parts[1]] }
    }
}
foreach ($time in ($At -split ',')) {
    $schedule += @{ at = [double]$time; command = 'SCREENSHOT' }
}
foreach ($event in $schedule) {
    if ($event.at -lt 0 -or $event.at -gt $Seconds) {
        throw "Action time $($event.at) is outside the run's 0-$Seconds seconds"
    }
}
if (Test-Path -LiteralPath $output) { throw "Output already exists: $output" }
foreach ($port in @($commandPort, $inputPort)) {
    $probe = New-Object Net.Sockets.UdpClient($port)
    $probe.Dispose()
}
New-Item -ItemType Directory -Path $output | Out-Null
foreach ($name in @('captures', 'saves', 'states', 'config', 'recordings')) {
    New-Item -ItemType Directory -Path (Join-Path $output $name) | Out-Null
}
$config = @"
config_save_on_exit = "false"
quit_press_twice = "false"
history_list_enable = "false"
content_runtime_log = "false"
content_runtime_log_aggregate = "false"
global_core_options = "true"
game_specific_options = "false"
video_driver = "gl"
video_fullscreen = "false"
video_vsync = "true"
video_swap_interval = "2"
video_refresh_rate = "120.0"
video_smooth = "false"
video_scale = "2"
video_gpu_screenshot = "false"
video_font_enable = "false"
fps_show = "false"
audio_enable = "true"
audio_driver = "wasapi"
audio_sync = "true"
audio_mute_enable = "true"
pause_nonactive = "false"
input_overlay_enable = "false"
input_driver = "null"
network_cmd_enable = "true"
network_cmd_port = "$commandPort"
network_remote_enable = "true"
network_remote_enable_user_p1 = "true"
network_remote_base_port = "$inputPort"
system_directory = "$RetroArchRoot\system"
screenshot_directory = "$output\captures"
recording_output_directory = "$output\recordings"
savefile_directory = "$output\saves"
savestate_directory = "$output\states"
rgui_config_directory = "$output\config"
core_options_path = "$output\core-options.cfg"
savestate_auto_load = "false"
savestate_auto_save = "false"
"@
$configPath = Join-Path $output 'reference.cfg'
[IO.File]::WriteAllText($configPath, $config, [Text.Encoding]::ASCII)
$commands = New-Object Net.Sockets.UdpClient
$commands.Connect('127.0.0.1', $commandPort)
$commands.Client.ReceiveTimeout = 1000
$pad = New-Object Net.Sockets.UdpClient
$pad.Connect('127.0.0.1', $inputPort)
$clock = [Diagnostics.Stopwatch]::StartNew()
$actions = New-Object 'Collections.Generic.List[object]'
function Send-Command([string]$Text) {
    $bytes = [Text.Encoding]::ASCII.GetBytes($Text)
    [void]$commands.Send($bytes, $bytes.Length)
    $actions.Add(@{ seconds = $clock.Elapsed.TotalSeconds; command = $Text })
}
function Send-Button([int]$Id, [uint16]$Value) {
    # remote_message: four little-endian int32s, uint16 state, two pad bytes.
    $bytes = New-Object byte[] 20
    [BitConverter]::GetBytes([int]1).CopyTo($bytes, 4)
    [BitConverter]::GetBytes($Id).CopyTo($bytes, 12)
    [BitConverter]::GetBytes($Value).CopyTo($bytes, 16)
    [void]$pad.Send($bytes, $bytes.Length)
    $actions.Add(@{
        seconds = $clock.Elapsed.TotalSeconds
        button = $Id
        value = $Value
    })
}
$process = New-Object Diagnostics.Process
$process.StartInfo.FileName = Join-Path $RetroArchRoot 'retroarch.exe'
$process.StartInfo.WorkingDirectory = $repo
$process.StartInfo.UseShellExecute = $false
$process.StartInfo.RedirectStandardOutput = $true
$process.StartInfo.RedirectStandardError = $true
$process.StartInfo.Arguments = (
    '--verbose --config "{0}" -L "{1}" --sram-mode noload-nosave --max-frames {2} "{3}"' -f
    $configPath, (Join-Path $RetroArchRoot 'cores\mednafen_psx_libretro.dll'),
    (($Seconds + 15) * 60), (Join-Path $repo 'disks\SLUS-01040.cue')
)
if ($Record) {
    $process.StartInfo.Arguments += ' --record "{0}"' -f (
        Join-Path $output 'recordings\capture.mkv')
}
$started = $false
$stdout = $null
$stderr = $null
try {
    $started = $process.Start()
    if (-not $started) { throw 'RetroArch did not start' }
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $ready = $false
    while ($clock.Elapsed.TotalSeconds -lt 15 -and -not $process.HasExited) {
        Send-Command 'GET_STATUS'
        try {
            $peer = New-Object Net.IPEndPoint([Net.IPAddress]::Any, 0)
            $reply = [Text.Encoding]::ASCII.GetString($commands.Receive([ref]$peer))
            if ($reply -match 'GET_STATUS PLAYING.*SLUS-01040') {
                $ready = $true
                $actions.Add(@{ seconds = $clock.Elapsed.TotalSeconds; status = $reply })
                break
            }
        } catch [Net.Sockets.SocketException] {
            $errorCode = $_.Exception.GetBaseException().SocketErrorCode
            if ($errorCode -notin @([Net.Sockets.SocketError]::TimedOut,
                                    [Net.Sockets.SocketError]::ConnectionReset)) {
                throw
            }
            Start-Sleep -Milliseconds 100
        }
    }
    if (-not $ready) { throw 'RetroArch did not report SLUS-01040 as PLAYING' }
    "RetroArch PID $($process.Id): $reply"
    foreach ($event in ($schedule | Sort-Object { $_.at })) {
        while ($clock.Elapsed.TotalSeconds -lt $event.at) {
            if ($process.HasExited) { throw 'RetroArch exited before a scheduled action' }
            Start-Sleep -Milliseconds 10
        }
        if ($event.ContainsKey('button')) {
            $heldUntil = $clock.Elapsed.TotalSeconds + 0.35
            while ($clock.Elapsed.TotalSeconds -lt $heldUntil) {
                Send-Button $event.button 1
                Start-Sleep -Milliseconds 4
            }
            Send-Button $event.button 0
        } else {
            Send-Command $event.command
        }
    }
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) {
        if ($process.HasExited) { throw 'RetroArch exited before the end of the run' }
        Start-Sleep -Milliseconds 100
    }
    if (-not $process.WaitForExit(35000)) {
        throw 'RetroArch exceeded the configured frame-limit deadline'
    }
    if ($process.ExitCode -ne 0) { throw "RetroArch exited $($process.ExitCode)" }
} finally {
    if ($started -and -not $process.HasExited) {
        Send-Command 'QUIT'
        if (-not $process.WaitForExit(5000)) { Stop-Process -Id $process.Id }
    }
    if ($stdout) {
        [IO.File]::WriteAllText((Join-Path $output 'stdout.log'), $stdout.Result)
        [IO.File]::WriteAllText((Join-Path $output 'stderr.log'), $stderr.Result)
    }
    [IO.File]::WriteAllText((Join-Path $output 'actions.json'),
                          ($actions | ConvertTo-Json -Depth 4))
    $commands.Dispose()
    $pad.Dispose()
    $process.Dispose()
}
$captures = @(Get-ChildItem (Join-Path $output 'captures') -Filter '*.png')
if ($captures.Count -ne ($At -split ',').Count) {
    throw "Expected $(($At -split ',').Count) captures, got $($captures.Count)"
}
"Produced $($captures.Count) captures in $output"
