# WP-A1-6 viewport and main-submix witness.
param(
    [Parameter(Mandatory)][int]$Port,
    [Parameter(Mandatory)][string]$Out,
    [ValidateSet('CRUS_Starlifter_C2','AEGS_Gladius')][string[]]$Ship = @('CRUS_Starlifter_C2','AEGS_Gladius')
)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot\SCRpc.psm1" -Force
[void](New-Item -ItemType Directory -Force $Out)
$Out = (Resolve-Path $Out).Path

function Console([string]$Command) {
    $result = Invoke-SC /console @{ cmd = $Command }
    if ($result.ok -eq $false) { throw "$Command failed. $($result.error)" }
    $result.lines
}

function Capture([string]$Name, [string]$View) {
    $path = Join-Path $Out "$Name-$View"
    $marks = [ordered]@{}
    Console 'sc.Audio.Stop'
    Start-Sleep -Milliseconds 500
    Console 'sc.Audio.Health reset' | Select-String 'AUDIO_HEALTH'
    Console 'sc.Audio.Record start 120' | Select-String 'AUDIO_RECORD'
    $clock = [Diagnostics.Stopwatch]::StartNew()
    try {
        foreach ($mode in 'off','minimum','full','boosted','off') {
            $key = if ($marks.Contains($mode)) { 'shutdown' } else { $mode }
            $marks[$key] = $clock.Elapsed.TotalSeconds
            "$Name $View $key"
            $posted = @(Console "sc.Thrusters.Preview $mode" | Select-String 'THRUSTER_PREVIEW|AUDIO_ENGINE|AUDIO_PLAY')
            $posted | Select-Object -First 24
            if ($mode -eq 'minimum') {
                $contained = if ($View -eq 'inside') { 1 } else { 0 }
                if (($posted -join ' ') -notmatch "AUDIO_ENGINE[^\r\n]* inside=$contained ") {
                    throw "$Name $View did not report the expected listener containment"
                }
            }
            $hold = if ($mode -eq 'minimum') { 10 } else { 7 }
            Start-Sleep -Seconds $hold
            $voices = @(Console 'sc.Audio.List')
            $voices | Select-String 'AUDIO_LIST|engine:' | Select-Object -First 12
            $hasEngine = ($voices -join ' ') -match '"engine:'
            if ($key -eq 'off' -and $hasEngine) { throw "$Name $View posted engine voices while off" }
            if ($mode -ne 'off' -and !$hasEngine) { throw "$Name $View has no engine voices in $mode" }
            if ($key -eq 'shutdown') {
                $deadline = $clock.Elapsed.TotalSeconds + 75
                while (($voices -join ' ') -match '"engine:') {
                    if ($clock.Elapsed.TotalSeconds -ge $deadline) { throw "$Name $View still has engine voices after shutdown" }
                    Start-Sleep -Seconds 2
                    $voices = @(Console 'sc.Audio.List')
                }
                Start-Sleep -Seconds 2
                $voices | Select-String 'AUDIO_LIST'
            }
        }
    } finally {
        $marks['end'] = $clock.Elapsed.TotalSeconds
        $marks | ConvertTo-Json | Set-Content -Encoding utf8 "$path.json"
        Console "sc.Audio.Record stop `"$path.wav`"" | Select-String 'AUDIO_RECORD'
        Console 'sc.Audio.Health' | Select-String 'AUDIO_HEALTH'
    }
}

foreach ($name in $Ship) {
    $viewer = Start-SCViewer -Extra "-SCDefaults -SCMip=3 -SCLoad=$name -SCCamera=orbit" -Port $Port -Log "engine-audio-$name.log" -ResX 1280 -ResY 720
    try {
        Set-SCRpcPort $Port
        $settled = Invoke-SC /wait @{ until = 'settled'; timeout_s = 900 } -TimeoutSec 930
        if (!$settled.ok) { throw "$name did not settle. $($settled.error)" }
        Console 'sc.Audio.Unfocused 1'
        Console 'sc.Audio.Log 1'
        Console 'sc.Audio.Ambience 0'
        Capture $name 'outside'
        $inside = $false
        $spawns = @(Console 'sc.FP.Spawns' | Select-String 'FP_SPAWN_LIST.*kind=(Interior|Seat) ' | ForEach-Object Line)
        foreach ($spawn in $spawns) {
            $index = [int]($spawn -replace '.*index=(\d+).*','$1')
            $result = Console "sc.FP.Spawn $index" | Select-String 'FP_CMD spawn'
            $result
            if ($result -match 'ok=1') { $inside = $true; break }
        }
        if (!$inside) { throw "$name has no reachable interior or seat spawn" }
        Console 'sc.FP.Where'
        Capture $name 'inside'
    } finally {
        Stop-SCViewer $viewer
    }
}
