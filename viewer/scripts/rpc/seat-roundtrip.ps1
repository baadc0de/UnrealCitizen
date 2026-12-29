# Drive the real interaction from the floor, then wait for the seat and exit states.
# Launch with Start-SCViewer and a named -Log, then pass that log and an authored route from sc.Seat.List.
param(
    [Parameter(Mandatory)][string]$Log,
    [Parameter(Mandatory)][string]$Route,
    [ValidateSet('driver','crew')][string]$Role = 'driver',
    [int]$Port = 8785,
    [switch]$Shots,
    [double]$ViewYaw = 0,
    [switch]$FromCurrentPlace,
    [switch]$FootIKWitness,
    [ValidateSet("W","A","S","D")][string]$PedalKey,
    [double[]]$ApproachOffset
)

$ErrorActionPreference = 'Stop'
if ($PedalKey) { $FootIKWitness = $true }
Import-Module "$PSScriptRoot/SCRpc.psm1" -Force
Set-SCRpcPort $Port

function Call([string]$Path, [hashtable]$Body) {
    $reply = Invoke-SC $Path $Body
    if (!$reply.ok) { throw "$Path failed: $($reply.error)" }
    $reply
}
function C([string]$Command) { (Call /console @{ cmd = $Command }).lines }
function Wait-Seat([string]$Expected) {
    $deadline = (Get-Date).AddSeconds(45)
    do {
        $state = C 'sc.Seat.State'
        if ($state -match "SEAT_OCCUPANCY role=$Expected") { return }
        Start-Sleep -Milliseconds 250
    } while ((Get-Date) -lt $deadline)
    throw "Expected seat role $Expected, last state $state"
}
function Triplet([double[]]$Value) {
    ($Value | ForEach-Object { $_.ToString('F3', [cultureinfo]::InvariantCulture) }) -join ' '
}
function Shot([string]$Name, [switch]$Moving) {
    if ($Shots) { Call /screenshot @{ name = "$Route-$Name"; ui = $false; quality = $(if ($Moving) { 'session' } else { 'picture' }) } }
}

$pattern = 'SEAT_POINT route=' + [regex]::Escape($Route) + ' port=.* relative=V\((?<position>[^)]*)\) label="(?<label>.*)"'
$summary = Select-String -LiteralPath $Log -Pattern 'SEAT_ROUTES ready=(\d+)' | Select-Object -Last 1
if (!$summary) { throw "No seat routes in $Log" }
$seatPoints = @(Select-String -LiteralPath $Log -Pattern 'SEAT_POINT ' | Where-Object { $_.LineNumber -lt $summary.LineNumber } |
    Select-Object -Last ([int]$summary.Matches[0].Groups[1].Value))
$routeIndex = -1
for ($i = 0; $i -lt $seatPoints.Count; $i++) {
    $candidate = [regex]::Match($seatPoints[$i].Line, $pattern)
    if ($candidate.Success) {
        $routeIndex = $i
        $match = $candidate
        break
    }
}
if ($routeIndex -lt 0) { throw "No ready route $Route in $Log" }
$point = @(0.0, 0.0, 0.0)
foreach ($coord in [regex]::Matches($match.Groups['position'].Value, '([XYZ])=([-0-9.]+)')) {
    $point['XYZ'.IndexOf($coord.Groups[1].Value)] = [double]::Parse($coord.Groups[2].Value, [cultureinfo]::InvariantCulture)
}
$label = $match.Groups['label'].Value
if (!$label) { throw "No display label for $Route" }

$approaches = @()
if ($FromCurrentPlace) {
    $approaches += ,@(0, 0, 0)
} elseif ($ApproachOffset) {
    if ($ApproachOffset.Count -ne 3) { throw 'ApproachOffset must be X, Y, Z in cm' }
    $approaches += ,$ApproachOffset
} else {
    foreach ($height in -75, -15, -145) {
        foreach ($distance in 100, 65, 135, 40) {
            for ($i = 0; $i -lt 8; $i++) {
                $heading = $i * [math]::PI / 4
                $approaches += ,@(($distance * [math]::Cos($heading)), ($distance * [math]::Sin($heading)), $height)
            }
        }
    }
}
Wait-Seat 'none'
$aim = Triplet $point
$ready = $false
foreach ($offset in $approaches) {
    $position = Triplet @(($point[0] + $offset[0]), ($point[1] + $offset[1]), ($point[2] + $offset[2]))
    if (!$FromCurrentPlace -and -not ((C "sc.FP.Teleport $position") -match 'FP_CMD teleport ok=1')) { continue }
    [void](C "sc.FP.AimAt $aim")
    Start-Sleep -Milliseconds 160
    $prompt = C 'sc.FP.Prompt'
    $offered = [regex]::Match(($prompt -join ' '), 'key="seat:([0-9:]+)"')
    if ($routeIndex.ToString() -notin ($offered.Groups[1].Value -split ':')) { continue }
    $escaped = [regex]::Escape($label)
    if (-not ($prompt -match ('FP_PROMPT_NOW.*' + $escaped))) { continue }
    $selected = 'FP_PROMPT_NOW.*>' + $escaped + '(?:, |\])'
    for ($i = 1; $i -lt $seatPoints.Count -and -not ($prompt -match $selected); $i++) {
        [void](C 'sc.FP.Key MouseScrollDown 1')
        [void](C 'sc.FP.Key MouseScrollDown 0')
        $prompt = C 'sc.FP.Prompt'
    }
    if ($prompt -match $selected) {
        $prompt
        $ready = $true
        break
    }
}
if (!$ready) { throw "No approach reaches $label at $aim" }
$approach = C 'sc.FP.Where'
$standing = [regex]::Match(($approach -join ' '), 'floor=1 crouched=0 noclip=0 stuck=0 recover=(\d+)')
if (!$standing.Success) { throw "$Route needs a clear standing approach" }
$recoveries = $standing.Groups[1].Value
$approach

$logStart = @(Get-Content -LiteralPath $Log).Count
C 'sc.FP.Interact'
Wait-Seat $Role
$yaw = $ViewYaw.ToString('F3', [cultureinfo]::InvariantCulture)
[void](C "sc.FP.Look $yaw -12")
C 'sc.FP.Where'
C 'sc.Player.State'
$witnessError = $null
if ($FootIKWitness) {
    try {
        [void](C 'ShowFlag.Lighting 0')
        [void](C 'sc.Player.View tp 90 85 -80 55')
        [void](C 'sc.Seat.FootIK 0')
        $deadline = (Get-Date).AddSeconds(10)
        do {
            $before = @(C 'sc.Seat.Feet' | Where-Object { $_ -match 'SEAT_FOOT route=' })
            if ($before.Count -and !($before -notmatch 'weight=1\.000 ')) { break }
            Start-Sleep -Milliseconds 150
        } while ((Get-Date) -lt $deadline)
        if (!$before.Count -or ($before -notmatch 'weight=1\.000 ')) { $witnessError = "$Route has no fully blended foot target" }
        $before | ForEach-Object { "before $_" }
        Shot 'feet-before-side'
        [void](C 'sc.Seat.FootIK 1')
        Start-Sleep -Milliseconds 250
        $after = @(C 'sc.Seat.Feet' | Where-Object { $_ -match 'SEAT_FOOT route=' })
        $after | ForEach-Object { "after $_" }
        Shot 'feet-after-side'
        if (!$witnessError -and $PedalKey -and $after.Count) {
            try {
                [void](C "sc.FP.Key $PedalKey 1")
                Start-Sleep -Milliseconds 1100
                $moving = @(C 'sc.Seat.Feet' | Where-Object { $_ -match 'SEAT_FOOT route=' })
                $moving | ForEach-Object { "pedal $_" }
                Shot 'feet-after-pedal' -Moving
                if ($moving.Count -ne $after.Count -or
                        ($moving -notmatch 'weight=1\.000 contact_err_cm=(?:0\.[0-9]+|1\.0+) ')) {
                    $witnessError = "$Route lost foot contact with the moving pedal"
                } elseif (!(Compare-Object $after $moving -Property { ($_ -split 'world=', 2)[1] })) {
                    $witnessError = "$Route did not move its pedal target"
                }
            } finally { [void](C "sc.FP.Key $PedalKey 0") }
        }
        if (!$witnessError -and ($after.Count -ne $before.Count -or
                ($after -notmatch 'weight=1\.000 contact_err_cm=(?:0\.[0-9]+|1\.0+) '))) {
            $witnessError = "$Route did not place every heel or ankle contact within 1 cm of its target"
        }
    } finally {
        [void](C 'sc.Seat.FootIK 1')
        [void](C 'ShowFlag.Lighting 2')
        [void](C 'sc.Player.View fp')
    }
    [void](C "sc.FP.Look $yaw -40")
    C 'sc.Seat.Feet'
    try {
        [void](C 'ShowFlag.Lighting 0')
        Shot 'feet-after-first-person'
    } finally { [void](C 'ShowFlag.Lighting 2') }
    [void](C "sc.FP.Look $yaw -12")
}
Shot 'first-person'
if ($Shots) {
    try {
        # Inspect the silhouette inside dark cockpits as well as the normal first-person view.
        [void](C 'ShowFlag.Lighting 0')
        [void](C 'sc.Player.View tp 180 85')
        Shot 'body'
        [void](C 'sc.Player.View tp 100 85')
        Shot 'body-side'
    } finally {
        [void](C 'ShowFlag.Lighting 2')
        [void](C 'sc.Player.View fp')
    }
}
C 'sc.FP.Interact'
Wait-Seat 'none'
$deadline = (Get-Date).AddSeconds(20)
do {
    $where = C 'sc.FP.Where'
    if ($where -match 'floor=1') { break }
    Start-Sleep -Milliseconds 250
} while ((Get-Date) -lt $deadline)
$where
if (-not ($where -match "floor=1 crouched=0 noclip=0 stuck=0 recover=$recoveries$")) {
    throw "$Route did not return to a standing floor without a recovery"
}
$events = Get-Content -LiteralPath $Log | Select-Object -Skip $logStart
$attachment = $events | Select-String ('SEAT_ATTACH route=' + [regex]::Escape($Route) + ' err_cm=([0-9.]+)') | Select-Object -Last 1
if (!$attachment -or [double]::Parse($attachment.Matches[0].Groups[1].Value, [cultureinfo]::InvariantCulture) -ge 2) {
    throw "$Route did not attach within 2 cm of the seat"
}
if (-not ($events -match 'SEAT_STATE state=Walking')) { throw "$Route did not complete the exit" }
$events | Select-String 'SEAT_ATTACH|SEAT_GATEWAY route=|SEAT_STATE state=Walking'
Shot 'exit'
if ($witnessError) { throw $witnessError }
