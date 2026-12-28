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

[void](C 'sc.Audio.Unfocused 1')
[void](C 'sc.Audio.Ambience 0')
[void](C 'sc.Audio.Stop')
[void](C 'sc.Footsteps.Log 2')
try {
    C 'sc.Audio.Record start 120'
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

    C 'sc.FP.Teleport -300 -400 -887'
    [void](C 'sc.FP.Look 0 0')
    Mark 'hold_walk'
    Walk 2
    Mark 'standing_and_turning'
    [void](C 'sc.FP.Look 90 0')
    Start-Sleep 2
    [void](C 'sc.FP.Look 180 0')
    Start-Sleep 2

    C 'sc.Ladder.List'
    [void](C 'sc.FP.Noclip 1')
    C 'sc.FP.Place 175 -700 -783'
    [void](C 'sc.FP.Look 0 0')
    C 'sc.FP.Noclip 0'
    Mark 'ladder'
    $climbing = $false
    for ($attempt = 0; $attempt -lt 3; ++$attempt) {
        C 'sc.FP.Interact'
        Start-Sleep 2
        $status = C 'sc.Ladder.State'
        $status
        if ($status -match 'state=(climb|mount_)') { $climbing = $true; break }
    }
    if ($climbing) {
        Walk 7
        $status = C 'sc.Ladder.State'
        $status
        if ($status -match 'state=climb') { C 'sc.FP.Interact' }
    } else {
        Write-Warning 'The player could not mount the C2 ladder'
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
    Mark 'hangar_run'
    Walk 3 1
    Mark 'end'
} finally {
    [void](C 'sc.Footsteps.Log 0')
    C "sc.Audio.Record stop `"$Out/c2-footsteps.wav`""
    $marks | ConvertTo-Json | Set-Content -Encoding utf8 -LiteralPath "$Out/marks.json"
    $utc | ConvertTo-Json | Set-Content -Encoding utf8 -LiteralPath "$Out/marks-utc.json"
}
