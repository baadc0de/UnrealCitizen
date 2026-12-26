# WP-N4 (spike) driver: walking aboard a moving ship, over the RPC harness (docs/work-packages/WP-N4-walking-aboard-spike.md).
# Starts UnrealCitizen on the prepared c2_hangar scenario with -UCWalkSpike, opens the C2's rear ramp and runs the phases:
#   loop       the 10-minute corridor loop in the hold, each moving run between two matched controls: control, space,
#              control again, control_terrain, terrain, control_terrain again (matched ticks, fixed 60 Hz steps)
#   inject     known errors (a 1 mm transform error, a one-tick steering delay) the comparison must detect
#   collision  1-minute terrain runs with the terrain's collision on at 144, 576, 1,296 and 2,304 bodies (cost; not gate runs)
#   timing     outward views without screenshots: moving minutes between stationary controls frozen at in-flight poses
#   switch     the scripted frame switch: hold -> ramp -> station deck -> back, docked (epochs, stale samples), with
#              consecutive frames across the first switch
#   visual     the walker at the aft end of the hold looking out of the open ramp: screenshot bursts, each mode
#   continuity consecutive outward frames across a terrain rebase
#   traversal  the existing door, lift, ladder and seat automation while the universe moves (terrain) and in the control
# then walk-spike-compare.ps1 (acceptance checks). Results under -OutDir (default out/n4/<stamp>; resolved to an absolute
# path here, before it goes to the game): one folder per run (summary.json, ticks.csv, frames.csv, shots/),
# traversal.json, compare.json, report.json, driver.log. Exit code 1 when a run, a check or the driver failed.
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/walk-spike.ps1 [-Phases loop,inject,...] [-Seconds 600]
# Positions are C2 ship-relative centimetres found with sc.FP.Where / sc.FP.Probe on LIVE 4.10.2 (as c2-lift.ps1's):
# fixture inputs of the test, not values the game code reads. Holds out/locks/ue.lock unless -NoLock.
param(
    [string[]]$Phases = @('loop', 'inject', 'collision', 'timing', 'switch', 'visual', 'continuity', 'traversal'),
    [double]$Seconds = 600,
    [double]$SwitchSeconds = 300,
    [double]$VisualSeconds = 90,
    [string]$OutDir = '',
    [int]$Port = 8770,
    [switch]$NoStart,     # attach to a running game (started with -Scenario=c2_hangar -UCWalkSpike -SCRpc)
    [switch]$NoLock,
    [switch]$KeepRunning,
    [switch]$Visible
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
if ($NoStart) { Set-SCRpcPort $Port }
if (-not $OutDir) { $OutDir = "$root\out\n4\$(Get-Date -Format yyyyMMdd-HHmmss)" }
# Absolute once, here: PowerShell and the game would resolve a relative path against different directories.
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
$Phases = @($Phases | ForEach-Object { $_ -split ',' } | Where-Object { $_ }) # -File passes "a,b" as one string
New-Item -ItemType Directory -Force $OutDir | Out-Null
function C([string]$Cmd) { (Invoke-SC /console @{ cmd = $Cmd }).lines }
function Log([string]$Text) { $line = "$(Get-Date -Format HH:mm:ss) $Text"; Write-Host $line; Add-Content "$OutDir\driver.log" $line }

# The corridor loop: the hold's floor (z -887), a rectangle 21 m x 8 m clear of the lift (y < -600) and the ramp
# (x < -2180), walked and run, with a jump each lap. The frame switch: from the hold aft down the open rear ramp onto
# the station deck (the hangar floor's height, behind the tail) and back.
$HoldFloor = -887
$Loop = '-1700,-400;400,-400,r;400,400;-1700,400,j'
$Switch = '-1500,0;-6500,0;-6500,250;-1500,250'

function Start-Run([string]$Mode, [double]$Secs, [string]$Label, [string]$Waypoints, [double]$Shots = 0, [hashtable]$More = @{}) {
    $out = "$OutDir\$Label"
    $b = @{ mode = $Mode; seconds = "$Secs"; label = $Label; out = $out; waypoints = $Waypoints; floor = "$HoldFloor"; shots = "$Shots" }
    foreach ($k in $More.Keys) { $b[$k] = "$($More[$k])" }
    $r = Invoke-SC /walkspike/start $b
    if (-not $r.ok) { throw "start $Label : $($r.error)" }
    Log "run $Label mode=$Mode seconds=$Secs started"
}
function Wait-Run([string]$Label, [double]$Secs, [string]$Reason = 'done') {
    $w = Invoke-SC /wait @{ until = 'walk_spike_done'; label = $Label; timeout_s = [math]::Max(600, $Secs * 3) } -TimeoutSec ([int]([math]::Max(600, $Secs * 3)) + 60)
    if (-not $w.ok) { throw "run $Label did not finish: $($w | ConvertTo-Json -Compress -Depth 4)" }
    $s = Get-Content "$OutDir\$Label\summary.json" -Raw | ConvertFrom-Json
    if ($s.end -ne $Reason) { throw "run $Label ended '$($s.end)', not '$Reason'" }
    Log ("run $Label done: ticks=$($s.ticks) laps=$($s.laps) timeouts=$($s.waypoint_timeouts) root_us_p99=$([math]::Round($s.costs.root_move_us.p99,1)) " +
         "wall_ms_p99=$([math]::Round($s.costs.frame_wall_ms.p99,2)) obsA_mm_p99/max=$([math]::Round($s.observer_error.observer_a_mm.p99,2))/$([math]::Round($s.observer_error.observer_a_mm.max,2)) " +
         "obsH_mm_max=$([math]::Round($s.observer_error.observer_h_mm.max,2)) teleports=$($s.teleports) switches=$($s.frames.sender_switches)")
    $s
}
function Run([string]$Mode, [double]$Secs, [string]$Label, [string]$Waypoints, [double]$Shots = 0, [hashtable]$More = @{}) {
    Start-Run $Mode $Secs $Label $Waypoints $Shots $More
    Wait-Run $Label $Secs
}
function Door-Index([string]$Pattern) {
    $line = C 'sc.FP.Spawns' | Where-Object { $_ -match '^FP_DOOR_LIST' -and $_ -match $Pattern } | Select-Object -First 1
    if (-not $line) { throw "no door matches $Pattern" }
    [int]($line -replace '.*index=(\d+) .*', '$1')
}
function Door-Open([int]$Index) { [bool]((C 'sc.FP.Spawns' | Where-Object { $_ -match "^FP_DOOR_LIST index=$Index " }) -match 'open=1') }
function Set-Door([int]$Index, [bool]$Open, [int]$TimeoutS = 40) {
    if ((Door-Open $Index) -ne $Open) { [void](C "sc.FP.Door $Index") }
    $deadline = (Get-Date).AddSeconds($TimeoutS)
    while ((Get-Date) -lt $deadline) { if ((Door-Open $Index) -eq $Open) { Start-Sleep 3; return $true }; Start-Sleep 1 }
    $false
}

# --- the existing traversal automation (unchanged commands; c2-lift.ps1, WP-P6's seat and ladder checks) -------------
function Where-Pos { $w = C 'sc.FP.Where' | Select-Object -First 1; if ($w -match 'pos=V\(([^)]*)\)') { $w } else { '' } }
function Pos-Z([string]$Where) { if ($Where -match 'Z=(-?[\d.]+)') { [double]$Matches[1] } else { [double]::NaN } }
function Check-Door([int]$Ramp) {
    $closed = Set-Door $Ramp $false
    $opened = Set-Door $Ramp $true
    @{ name = 'door'; ok = ($closed -and $opened); closed = $closed; reopened = $opened }
}
function Check-Lift {
    # c2-lift.ps1 steps 2-5: the hold's real call button, walk in, the floor panel's Top Deck row, ride, walk out.
    $CallHold = '4d52b73d-3b67-9a88-213d-f4c8017747a4'
    [void](C 'sc.FP.Teleport -300 -400 -887'); Start-Sleep 1
    $aimed = $false
    foreach ($p in -6, -8.5, -10, -12, -14, -16) {
        [void](C "sc.FP.Look -58.9 $p"); Start-Sleep -Milliseconds 300
        if ((C 'sc.FP.Probe' | Select-Object -First 1) -match "panel=$CallHold") { $aimed = $true; break }
    }
    $press = C 'sc.FP.Interact' | Select-String 'FP_PANEL_PRESS' | Select-Object -First 1
    $w1 = Invoke-SC /wait @{ until = 'lift_idle'; timeout_s = 90 } -TimeoutSec 120
    [void](C 'sc.FP.Look -90 0'); [void](C 'sc.FP.Move 1 0 1.2'); Start-Sleep 2.5
    [void](C 'sc.Lift.PanelAim 0 0'); Start-Sleep 2.5
    $row = C 'sc.FP.Interact' | Select-String 'FLOOR_PANEL_PRESS' | Select-Object -First 1
    [void](C 'sc.FP.Look 90 0')
    $deadline = (Get-Date).AddSeconds(90); $arrived = $false
    while ((Get-Date) -lt $deadline) { $l = (Invoke-SC /state).lifts[0]; if ($l.state -eq 'Open' -and $l.at -eq 2) { $arrived = $true; break }; Start-Sleep -Milliseconds 200 }
    Start-Sleep 0.5
    [void](C 'sc.FP.Look 90 0'); [void](C 'sc.FP.Move 1 0 1.3'); Start-Sleep 2.5
    $where = Where-Pos
    $top = (Pos-Z $where) -gt -200
    # Send the empty carriage back to the hold for the next check.
    [void](C 'sc.Lift.Request 0 1'); [void](Invoke-SC /wait @{ until = 'lift_idle'; timeout_s = 90 } -TimeoutSec 120)
    @{ name = 'lift'; ok = ($aimed -and $press -and $row -and $arrived -and $top); aimed = $aimed; press = "$press"; row = "$row"; arrived_top = $arrived; where = $where }
}
function Check-Ladder {
    # WP-P6: walking at the C2 ladder's foot mounts it, forward climbs, the authored top exit ends standing on the top deck.
    [void](C 'sc.FP.Teleport 100 -700 -887'); [void](C 'sc.FP.Look 0 0'); [void](C 'sc.FP.Move 1 0 1.5'); Start-Sleep 2
    $mounted = C 'sc.Ladder.State' | Select-Object -First 1
    [void](C 'sc.FP.Move 1 0 8'); Start-Sleep 10
    $after = C 'sc.Ladder.State' | Select-Object -First 1
    $where = Where-Pos
    $ok = ($mounted -match 'state=climb') -and ($after -match 'state=walking') -and ((Pos-Z $where) -gt -200) -and ($where -match 'floor=1')
    @{ name = 'ladder'; ok = $ok; mounted = "$mounted"; after = "$after"; where = $where }
}
function Check-Seat {
    # WP-P6: E at the pilot seat's access point sits (driver), E again stands up on the bridge floor.
    [void](C 'sc.FP.Teleport 3530 0 -162'); [void](C 'sc.FP.AimAt 3393 -72 -37'); Start-Sleep 1
    $before = Where-Pos
    $prompt = C 'sc.FP.Prompt' | Select-Object -First 1
    [void](C 'sc.FP.Interact')
    $sat = ''
    for ($i = 0; $i -lt 30; $i++) { Start-Sleep 1; $sat = C 'sc.Seat.State' | Select-Object -First 1; if ($sat -match 'driver') { break } }
    Start-Sleep 2
    [void](C 'sc.FP.Interact')
    $stood = ''
    for ($i = 0; $i -lt 30; $i++) { Start-Sleep 1; $stood = C 'sc.Seat.State' | Select-Object -First 1; if ($stood -match 'none') { break } }
    Start-Sleep 3
    $where = Where-Pos
    # No fall recovery during the check (the count is the walker's total since the start).
    $recBefore = if ($before -match 'recover=(\d+)') { [int]$Matches[1] } else { -1 }
    $recAfter = if ($where -match 'recover=(\d+)') { [int]$Matches[1] } else { -2 }
    $ok = ($prompt -match 'Enter Pilot Seat') -and ($sat -match 'driver') -and ($stood -match 'none') -and ($where -match 'floor=1') -and ($recAfter -eq $recBefore)
    @{ name = 'seat'; ok = $ok; prompt = "$prompt"; seated = "$sat"; stood = "$stood"; where = $where }
}

$lockDir = "$root\out\locks\ue.lock"
if (-not $NoLock) {
    while ($true) { try { New-Item -ItemType Directory $lockDir -ErrorAction Stop | Out-Null; break } catch { Start-Sleep 20 } }
    "walk-spike.ps1 (pid $PID)" | Out-File "$lockDir\owner" -Encoding ascii
}
$p = $null
$report = [ordered]@{ out = $OutDir; phases = $Phases; seconds = $Seconds; runs = @{}; traversal = @{}; failures = @() }
try {
    if (-not $NoStart) {
        $p = Start-SCViewer -Game -Extra '-Scenario=c2_hangar -UCWalkSpike' -Port $Port -Log 'N4_walk_spike.log' -ShotDir $OutDir -Visible:$Visible
        $w = Invoke-SC /wait @{ until = 'settled'; timeout_s = 1200 } -TimeoutSec 1300
        Log "scenario settled ok=$($w.ok) in $($w.waited_s) s"
    }
    [void](C 'uc.WalkSpike.Enable 1')
    $ramp = Door-Index 'Rear Ramp'
    Log "rear ramp door=$ramp open=$(Set-Door $ramp $true)"

    # The outward view of the visual, timing and continuity runs: the hold's aft end, looking out of the open ramp.
    function Look-Out { [void](C 'sc.FP.Teleport -1900 0 -887'); [void](C 'sc.FP.Look 180 -4'); Start-Sleep 1 }
    if ($Phases -contains 'loop') {
        # Each moving run between two matched controls (A B A): the second control gives the run-to-run noise of the frame time.
        foreach ($r in @(@('control', 'loop_control'), @('space', 'loop_space'), @('control', 'loop_control_b'), @('control_terrain', 'loop_control_terrain'),
                         @('terrain', 'loop_terrain'), @('control_terrain', 'loop_control_terrain_b'))) {
            $report.runs[$r[1]] = Run $r[0] $Seconds $r[1] $Loop 60
        }
    }
    if ($Phases -contains 'inject') {
        # Known errors the comparison must see from tick 1800 on: a 1 mm transform error in the held frame, a one-tick
        # delay of the walker's steering (tick order). Against a baseline of the same length.
        $report.runs['inject_base'] = Run 'control' 60 'inject_base' $Loop 0
        $report.runs['inject_transform'] = Run 'control' 60 'inject_transform' $Loop 0 @{ inject = 'transform@1800' }
        $report.runs['inject_order'] = Run 'control' 60 'inject_order' $Loop 0 @{ inject = 'order@1800' }
    }
    if ($Phases -contains 'collision') {
        # Not gate runs: the terrain with collision on (every instance a physics body under the moving root) at four sizes.
        foreach ($n in 12, 24, 36, 48) { $report.runs["collision_n$n"] = Run 'terrain' 60 "collision_n$n" $Loop 0 @{ terrain_collision = 'true'; terrain_n = $n } }
    }
    if ($Phases -contains 'timing') {
        # Outward views without screenshots: from 60 s into the flight (cruise, rolling), each moving minute between
        # stationary controls frozen at the same flight's poses (8 poses, 45 degrees of roll apart, 9 s each).
        foreach ($m in 'terrain', 'space') {
            foreach ($k in 1..3) {
                Look-Out; $report.runs["timing_${m}_frozen$k"] = Run $m 72 "timing_${m}_frozen$k" '' 0 @{ t0 = 60; freeze_step = 9 }
                if ($k -lt 3) { Look-Out; $report.runs["timing_${m}_moving$k"] = Run $m 72 "timing_${m}_moving$k" '' 0 @{ t0 = 60 } }
            }
        }
    }
    if ($Phases -contains 'switch') {
        # Consecutive frames across the first arrival on the station deck (tick 646) and its frame switch (15 ticks later).
        $report.runs['switch'] = Run 'control' $SwitchSeconds 'switch' $Switch 0 @{ shot_ticks = '630-680' }
    }
    if ($Phases -contains 'visual') {
        foreach ($m in 'control_terrain', 'terrain', 'space') {
            Look-Out; $report.runs["visual_$m"] = Run $m $VisualSeconds "visual_$m" '' 10 @{ burst = 6; burst_ticks = 2 }
        }
    }
    if ($Phases -contains 'continuity') {
        # Consecutive frames across a terrain rebase (the terrain component moves to its next base at tick 486 of the terrain
        # run: ship 1.6 km past its start, accelerating, rolled 15 degrees).
        Look-Out; $report.runs['continuity_terrain'] = Run 'terrain' 10 'continuity_terrain' '' 0 @{ shot_ticks = '466-506' }
    }
    if ($Phases -contains 'traversal') {
        foreach ($m in 'terrain', 'control_terrain') {
            Start-Run $m 3600 "traversal_$m" ''
            $checks = @((Check-Door $ramp), (Check-Lift), (Check-Ladder), (Check-Seat))
            $st = Invoke-SC /walkspike/status
            [void](Invoke-SC /walkspike/stop)
            $s = Wait-Run "traversal_$m" 60 'stopped'
            $report.traversal[$m] = @{ checks = $checks; moving_at_end = @{ speed_ms = $st.speed_ms; roll_deg = $st.roll_deg; sim_s = $st.sim_s }; summary_ship_drift_cm = $s.ship_drift_max_cm }
            foreach ($c in $checks) { Log "traversal $m $($c.name) ok=$($c.ok)"; if (-not $c.ok) { $report.failures += "traversal $m $($c.name)" } }
            [void](Set-Door $ramp $true)
        }
        $report.traversal | ConvertTo-Json -Depth 6 | Set-Content "$OutDir\traversal.json" -Encoding utf8
    }
    # The acceptance checks: their failures go to the report and the exit code.
    & "$PSScriptRoot\walk-spike-compare.ps1" -OutDir $OutDir -Phases $Phases | ForEach-Object { Log $_ }
    $cmp = Get-Content "$OutDir\compare.json" -Raw | ConvertFrom-Json
    foreach ($f in @($cmp.failures)) { if ($f) { $report.failures += "compare: $f"; Log "FAIL compare: $f" } }
    if (-not $KeepRunning -and $p) { $report.stop = Stop-SCViewer $p }
} catch {
    $report.failures += "driver: $($_.Exception.Message)"
    Log "FAILED: $($_.Exception.Message)"
} finally {
    if ($p -and -not $p.HasExited -and -not $KeepRunning) { $p.Kill(); $report.stop = 'killed' }
    if (-not $NoLock) { Remove-Item -Recurse -Force $lockDir -ErrorAction SilentlyContinue }
    $report | ConvertTo-Json -Depth 8 | Set-Content "$OutDir\report.json" -Encoding utf8
}
# Any failed acceptance check, run or driver step: a non-zero exit code.
if ($report.failures.Count) { Write-Host "walk-spike: $($report.failures.Count) failure(s)"; exit 1 }
exit 0
