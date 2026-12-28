# WP-P5 P5-2 verification: every lift of the loaded ship is called from every floor and ridden to every floor (RPC driver).
#   Import-Module ./viewer/scripts/rpc/SCRpc.psm1
#   $p = Start-SCViewer -Port 8771 -ShotDir <dir> -Extra '-SCLoad=AEGS_Reclaimer -SCCamera=first'
#   Invoke-SC /wait @{ until = 'idle'; timeout_s = 1500 }
#   viewer/scripts/rpc/ship-lifts.ps1 -Port $p.SCRpcPort [-Lift <id>] [-Shots]
# Nothing here names a ship: the stops, the call buttons and the floor buttons are read from the viewer (sc.Lift.List), and
# a button is pressed by sending an interaction that it offers to a player (offers=) along its exported links
# (sc.Lift.Send), as a press does. Per call one
# LIFT_CALL line, per ride one LIFT_RIDE line with the player's base and height over the carriage, and at the end
# SHIP_LIFTS with the number of failures, which is the exit code. A stop without a call button in the data is called with
# sc.Lift.Call and marked button=none. A closed door in the lift's way is opened first, as a player has to (LIFT_DOOR_OPENED).
param([int]$Port = 8771, [int]$Lift = -1, [int]$TimeoutS = 120, [switch]$Shots)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot\SCRpc.psm1" -Force
Set-SCRpcPort $Port
function C([string]$Cmd) { @((Invoke-SC /console @{ cmd = $Cmd }).lines) }
$script:Failures = 0
function Report([string]$Line, [bool]$Ok) { if (-not $Ok) { $script:Failures++ }; Write-Host "$Line ok=$([int]$Ok)" }

$stops = @{}; $panels = @()
foreach ($line in C 'sc.Lift.List') {
    if ($line -match 'LIFT_STOP lift=(\d+) index=(\d+) node=(\S+) .*name="([^"]*)"') {
        $id = [int]$Matches[1]
        if (-not $stops.ContainsKey($id)) { $stops[$id] = @() }
        $stops[$id] += [pscustomobject]@{ Index = [int]$Matches[2]; Name = $Matches[4] }
    }
    elseif ($line -match 'LIFT_PANEL entity=(\S+) label="([^"]*)" choices="[^"]*" offers="([^"]*)" rides=(-?\d+)') {
        $panels += [pscustomobject]@{ Entity = $Matches[1]; Label = $Matches[2]; Rides = [int]$Matches[4]; Choices = @($Matches[3] -split ', ' | ForEach-Object { ($_ -split '=')[0] }) }
    }
}
if (-not $stops.Count) { Write-Host 'SHIP_LIFTS lifts=0 failures=1 (the loaded ship has no lift)'; exit 1 }

function Where-Lift([int]$Id) {
    $lines = C 'sc.Lift.Where'
    $l = $lines | Where-Object { $_ -match "LIFT_WHERE lift=$Id " } | Select-Object -First 1
    if ($l -notmatch 'state=(\S+) .* at=(-?\d+) .*contact=(\d) carriage=V\(([^)]*)\)') { throw "no LIFT_WHERE of lift $Id" }
    $at = @{ State = $Matches[1]; Stop = [int]$Matches[2]; Contact = [int]$Matches[3]; Pos = Read-Vector $Matches[4] }
    $p = $lines | Where-Object { $_ -match 'LIFT_WHERE player' } | Select-Object -First 1
    $at.PlayerLift = if ($p -match ' lift=(-?\d+) ') { [int]$Matches[1] } else { -1 }
    $at.Player = if ($p -match 'pos=V\(([^)]*)\)') { Read-Vector $Matches[1] } else { @(0, 0, 0) }
    $at
}
function Read-Vector([string]$Text) {
    # FVector::ToCompactString leaves out components that are zero.
    foreach ($axis in 'X', 'Y', 'Z') { if ($Text -match "$axis=(-?[\d.]+)") { [double]$Matches[1] } else { 0.0 } }
}
function Wait-Stop([int]$Id, [int]$Stop) {
    # Until the lift stands at Stop with its doors settled. False when it rests somewhere else for three seconds.
    $end = (Get-Date).AddSeconds($TimeoutS); $rest = 0
    do {
        $l = (Invoke-SC /state).lifts[$Id]
        if ($l.at -eq $Stop -and $l.state -in 'Open', 'Idle') { [void](Invoke-SC /wait @{ until = 'lift_idle'; timeout_s = 30 }); return $true }
        if ($l.queue.Count -eq 0 -and $l.state -in 'Open', 'Idle', 'PoweredDown') { $rest++ } else { $rest = 0 }
        Start-Sleep -Milliseconds 150
    } while ($rest -lt 20 -and (Get-Date) -lt $end)
    $false
}
function Request-Of([string[]]$Lines, [int]$Id) {
    foreach ($line in $Lines) { if ($line -match "LIFT_REQUESTED lift=$Id stop=(\d+) ") { return [int]$Matches[1] } }
    -1
}

function Board-Lift([int]$Id, $Floors) {
    # Put the player on the carriage. The teleport takes the nearest floor to stand on, which can be the one beside the
    # carriage: then another spot, and at last another stop.
    foreach ($stop in @(-1) + @($Floors.Index)) {
        if ($stop -ge 0) { [void](Send-Lift $Id $stop "sc.Lift.Request $Id $stop") }
        foreach ($offset in @(0, 0), @(40, 40), @(-40, -40), @(40, -40), @(-40, 40)) {
            $l = Where-Lift $Id
            if ($l.PlayerLift -eq $Id) { return $l }
            [void](C ('sc.FP.Teleport {0} {1} {2}' -f ($l.Pos[0] + $offset[0]), ($l.Pos[1] + $offset[1]), ($l.Pos[2] + 20))); Start-Sleep 1
        }
    }
    Where-Lift $Id
}

function Send-Lift([int]$Id, [int]$Stop, [string]$Command) {
    # Send a request and wait for the arrival. A lift that stays because a closed door is in its way gets that door opened,
    # as a player has to, and the request once more.
    [void](C $Command)
    if (Wait-Stop $Id $Stop) { return $true }
    $way = C "sc.Lift.Way $Id $Stop" | Where-Object { $_ -match 'way=blocked door=(\d+)' } | Select-Object -First 1
    if (-not $way) { return $false }
    Write-Host "LIFT_DOOR_OPENED $($way -replace '^.*LIFT_WAY ', '')"
    [void](C "sc.FP.Door $($Matches[1])")
    [void](Invoke-SC /wait @{ until = 'idle'; timeout_s = 60 })
    [void](C $Command)
    Wait-Stop $Id $Stop
}

foreach ($id in ($stops.Keys | Sort-Object)) {
    if ($Lift -ge 0 -and $id -ne $Lift) { continue }
    $floors = $stops[$id]
    # Which button asks for which stop, by pressing it and taking the request back: a panel that rides on the carriage has
    # the floor buttons, any other the call buttons.
    $call = @{}; $ride = @{}; $pressed = @{}
    foreach ($panel in $panels) {
        foreach ($choice in $panel.Choices) {
            $command = "sc.Lift.Send $($panel.Entity) $choice"
            if ($pressed.ContainsKey($command)) { continue } # one button at several places
            $pressed[$command] = $true
            $stop = Request-Of (C $command) $id
            if ($stop -lt 0) { continue }
            $table = if ($panel.Rides -eq $id) { $ride } else { $call }
            if (-not $table.ContainsKey($stop)) { $table[$stop] = $command }
            [void](C "sc.Lift.Cancel $id $stop")
            [void](Invoke-SC /wait @{ until = 'lift_idle'; timeout_s = $TimeoutS } -TimeoutSec ($TimeoutS + 30))
        }
    }
    Write-Host "LIFT lift=$id stops=$($floors.Count) call_buttons=$($call.Count) floor_buttons=$($ride.Count)"
    foreach ($floor in $floors) {
        # The empty carriage waits at another floor and is called from this one.
        $away = @($floors | Where-Object { $_.Index -ne $floor.Index } | Sort-Object { [math]::Abs($_.Index - $floor.Index) })[0].Index
        $there = Send-Lift $id $away "sc.Lift.Request $id $away"
        $button = if ($call.ContainsKey($floor.Index)) { 'data' } else { 'none' }
        $came = Send-Lift $id $floor.Index $(if ($button -eq 'data') { $call[$floor.Index] } else { "sc.Lift.Call $id $($floor.Index)" })
        Report "LIFT_CALL lift=$id floor=$($floor.Index) name=""$($floor.Name)"" from=$away button=$button" ($there -and $came)
    }
    foreach ($floor in $floors) {
        $before = Board-Lift $id $floors
        if ($before.Stop -eq $floor.Index) {
            $away = @($floors | Where-Object { $_.Index -ne $floor.Index })[0].Index
            [void](Send-Lift $id $away "sc.Lift.Request $id $away"); $before = Where-Lift $id
        }
        $button = if ($ride.ContainsKey($floor.Index)) { 'data' } else { 'none' }
        $came = Send-Lift $id $floor.Index $(if ($button -eq 'data') { $ride[$floor.Index] } else { "sc.Lift.Request $id $($floor.Index)" })
        Start-Sleep -Milliseconds 300
        $after = Where-Lift $id
        $slip = ($after.Player[2] - $after.Pos[2]) - ($before.Player[2] - $before.Pos[2])
        Report ("LIFT_RIDE lift=$id from=$($before.Stop) to=$($floor.Index) name=""$($floor.Name)"" button=$button base_lift=$($before.PlayerLift)->$($after.PlayerLift) contact=$($after.Contact) slip_cm={0:F1}" -f $slip) `
            ($came -and $before.PlayerLift -eq $id -and [math]::Abs($slip) -lt 3) # at a landing the floor beside the carriage can become the base
        if ($Shots) { [void](Invoke-SC /screenshot @{ name = "lift$id-stop$($floor.Index)"; ui = $false }) }
    }
}
Write-Host "SHIP_LIFTS lifts=$($stops.Count) failures=$script:Failures"
exit $script:Failures
