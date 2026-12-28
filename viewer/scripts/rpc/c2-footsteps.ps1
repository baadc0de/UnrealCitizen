# Run against a settled C2 in the extra-large high-tech hangar in first person.
param(
    [Parameter(Mandatory)][int]$Port,
    [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/SCRpc.psm1" -Force
Set-SCRpcPort $Port
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path -LiteralPath $Out).Path

function C([string]$Command) {
    (Invoke-SC /console @{ cmd = $Command }).lines
}

$marks = [ordered]@{}
$utc = [ordered]@{}
$clock = [Diagnostics.Stopwatch]::StartNew()
function Mark([string]$Name) {
    $marks[$Name] = $clock.Elapsed.TotalSeconds
    $utc[$Name] = [DateTime]::UtcNow.ToString('o')
    "$Name at $($marks[$Name]) s ($($utc[$Name]))"
    C 'sc.FP.Where'
}

function Walk([double]$Seconds, [int]$Run = 0) {
    [void](C "sc.FP.Move 1 0 $Seconds $Run")
    Start-Sleep -Milliseconds ([int](1000 * $Seconds + 500))
    C 'sc.FP.Where'
}

function ToHold {
    C 'sc.FP.Teleport -1400 -400 -887'
    [void](C 'sc.FP.Look 0 0')
    Start-Sleep -Milliseconds 500
}

function Offsets([double]$Seconds) {
    $start = (Invoke-SC /state).vehicles[0].pos -join ','
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $cm = 0
    while ($timer.Elapsed.TotalSeconds -lt $Seconds) {
        [void](C 'sc.FP.ShipOffset 0 4 0')
        $cm += 4
        Start-Sleep -Milliseconds 40
    }
    $finish = (Invoke-SC /state).vehicles[0].pos -join ','
    "Ship position in metres: [$start] to [$finish], requested Y offset $cm cm"
    C 'sc.FP.Where'
}

function XYZ([string]$Text) {
    $v = [double[]]@(0, 0, 0)
    foreach ($match in [regex]::Matches($Text, '([XYZ])=([-+.\deE]+)')) {
        $v['XYZ'.IndexOf($match.Groups[1].Value)] = [double]::Parse($match.Groups[2].Value, [cultureinfo]::InvariantCulture)
    }
    ,$v
}

function MountLadder {
    $lines = C 'sc.Ladder.List'
    $lines | Out-Host
    $ladder = [regex]::Match(($lines -join ' '), 'base=V\(([^)]*)\) facing=V\(([^)]*)\)')
    if (!$ladder.Success) { return $false }
    $base = XYZ $ladder.Groups[1].Value
    $facing = XYZ $ladder.Groups[2].Value
    $nativeYaw = [math]::Atan2($facing[1], $facing[0]) * 180 / [math]::PI
    foreach ($distance in -75, 75, -88, 88, -60, 60) {
        [void](C 'sc.FP.Noclip 1')
        C "sc.FP.Place $($base[0] - $facing[0] * $distance) $($base[1] - $facing[1] * $distance) $($base[2] + 104)" | Out-Host
        $yaw = if ($distance -lt 0) { $nativeYaw + 180 } else { $nativeYaw }
        [void](C "sc.FP.Look $yaw 0")
        $placed = C 'sc.FP.Noclip 0'
        $placed | Out-Host
        if ($placed -match 'refused=1') { continue }
        Start-Sleep -Milliseconds 450
        $answer = C 'sc.FP.Interact'
        $answer | Out-Host
        if ($answer -and ($answer -join ' ') -notmatch 'ok=1') { continue }
        $until = (Get-Date).AddSeconds(26)
        do {
            $state = C 'sc.Ladder.State' | Select-String 'LADDER_STATUS' | Select-Object -Last 1
            if ($state -match 'state=climb') { $state | Out-Host; return $true }
            Start-Sleep -Milliseconds 140
        } while ((Get-Date) -lt $until)
        $state | Out-Host
    }
    return $false
}

function WaitLift([int]$Stop, [string]$State = 'Open') {
    $until = (Get-Date).AddSeconds(40)
    do {
        $lift = (Invoke-SC /state).lifts[0]
        if ($lift.at -eq $Stop -and $lift.state -eq $State) { return $true }
        Start-Sleep -Milliseconds 200
    } while ((Get-Date) -lt $until)
    Write-Warning "Lift at $($lift.at) in state $($lift.state), expected $Stop $State"
    return $false
}

[void](C 'sc.Audio.Unfocused 1')
[void](C 'sc.Audio.Ambience 0')
[void](C 'sc.Audio.Stop')
[void](C 'sc.Audio.Log 1')
[void](C 'sc.Footsteps.Log 2')
try {
    C 'sc.Audio.Record start 240'
    $clock.Restart()
    $ramp = C 'sc.FP.Spawns' | Select-String 'FP_DOOR_LIST.*Rear Ramp' | Select-Object -First 1
    if ($ramp -and "$ramp" -match 'index=(\d+)') {
        C "sc.FP.Door $($Matches[1])"
        Start-Sleep -Seconds 14
        # Rear deck floor at the head of the ramp, vehicle-relative centimetres.
        C 'sc.FP.Teleport -3000 0 -890'
        [void](C 'sc.FP.Look 180 0')
        Mark 'ramp'
        Walk 3
    } else {
        Write-Warning 'The loaded vessel did not list its rear ramp'
    }

    ToHold
    [void](C 'sc.Audio.Ambience 1')
    Start-Sleep 3
    Mark 'hold_ambience'
    Start-Sleep 4
    [void](C 'sc.Audio.Ambience 0')
    [void](C 'sc.Audio.Stop')
    Mark 'hold_zero_speed'
    [void](C 'sc.Footsteps.ActorSpeedOverride 0')
    Walk 5
    ToHold
    [void](C 'sc.Footsteps.ActorSpeedOverride -1')
    Mark 'hold_walk'
    Walk 5
    Mark 'standing_and_turning'
    foreach ($yaw in (45..360 | Where-Object { $_ % 45 -eq 0 })) {
        [void](C "sc.FP.Look $yaw 0")
        Start-Sleep -Milliseconds 230
    }
    Start-Sleep 1

    ToHold
    Mark 'hold_run'
    Walk 2 1
    ToHold
    Mark 'moving_ship_standing'
    Offsets 2
    Mark 'moving_ship_walking'
    [void](C 'sc.FP.Move 1 0 3')
    Offsets 4

    ToHold
    [void](C 'sc.Footsteps.Log 0')
    [void](C 'sc.Audio.Log 0')
    Mark 'profile_near'
    [void](C 'sc.Footsteps.Profile start')
    Walk 3
    C 'sc.Footsteps.Profile stop'
    ToHold
    [void](C 'sc.Footsteps.ListenerDistance 10000')
    Mark 'profile_far'
    [void](C 'sc.Footsteps.Profile start')
    Walk 3
    C 'sc.Footsteps.Profile stop'
    [void](C 'sc.Footsteps.ListenerDistance -1')
    [void](C 'sc.Footsteps.Log 2')
    [void](C 'sc.Audio.Log 1')

    Mark 'ladder_mount'
    $climbing = MountLadder
    Mark 'ladder'
    if ($climbing) {
        Walk 3
        $status = C 'sc.Ladder.State'
        $status
        if ($status -match 'state=climb') { C 'sc.FP.Interact' }
    } else {
        Write-Warning 'The player could not mount the C2 ladder'
    }

    Mark 'lift_setup'
    C 'sc.FP.Teleport -300 -400 -887'
    C 'sc.Lift.Request 0 1'
    C 'sc.Lift.Doors 0 open'
    if (WaitLift 1) {
        $line = C 'sc.Lift.Where' | Select-String 'LIFT_WHERE lift=0' | Select-Object -First 1
        $z = [regex]::Match("$line", 'z_cm=(-?[\d.]+)')
        if ($z.Success) {
            C "sc.FP.Teleport -300 -784 $([double]$z.Groups[1].Value - 40)"
            C 'sc.Lift.Where'
            Mark 'lift_standing'
            C 'sc.Lift.Request 0 2'
            [void](WaitLift 2)
            C 'sc.Lift.Where'
            Mark 'lift_return_setup'
            C 'sc.Lift.Request 0 1'
            $until = (Get-Date).AddSeconds(22)
            while ((Get-Date) -lt $until -and (Invoke-SC /state).lifts[0].state -ne 'Moving') { Start-Sleep -Milliseconds 120 }
            if ((Invoke-SC /state).lifts[0].state -eq 'Moving') {
                Mark 'lift_walking'
                [void](C 'sc.FP.Crouch 1')
                [void](C 'sc.FP.Look 0 0')
                Walk 0.6
                [void](C 'sc.FP.Look 180 0')
                Walk 0.6
                [void](C 'sc.FP.Crouch 0')
                C 'sc.Lift.Where'
            }
            [void](WaitLift 1)
        }
    }

    C 'sc.FP.Teleport -300 -450 -150'
    [void](C 'sc.FP.Look 0 0')
    Mark 'top_deck'
    Walk 2
    [void](C 'sc.FP.Crouch 1')
    Mark 'top_deck_crouched'
    Walk 2
    [void](C 'sc.FP.Crouch 0')
    Start-Sleep -Milliseconds 400
    Mark 'jump_landing'
    [void](C 'sc.FP.Jump')
    Start-Sleep 2

    C 'sc.FP.Spawn hangar:0'
    # Run across the bay behind the ship.
    C 'sc.FP.Teleport -7000 0 -1498'
    [void](C 'sc.FP.Look 180 0')
    [void](C 'sc.Player.View tp')
    C 'sc.Player.State'
    Mark 'hangar_run'
    Walk 3 1
    Mark 'end'
} finally {
    [void](C 'sc.Footsteps.ActorSpeedOverride -1')
    [void](C 'sc.Footsteps.ListenerDistance -1')
    [void](C 'sc.Footsteps.Log 0')
    [void](C 'sc.Audio.Log 0')
    C "sc.Audio.Record stop `"$Out/c2-footsteps.wav`""
    $marks | ConvertTo-Json | Set-Content -Encoding utf8 -LiteralPath "$Out/marks.json"
    $utc | ConvertTo-Json | Set-Content -Encoding utf8 -LiteralPath "$Out/marks-utc.json"
}
