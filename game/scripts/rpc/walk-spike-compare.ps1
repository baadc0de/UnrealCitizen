# WP-N4 (spike): compares the corridor-loop runs of walk-spike.ps1 with their matched stationary controls, tick by tick
# (fixed 60 Hz, the same scripted inputs): the additional ship-relative capsule error, the root move's game-thread cost
# and the rendered frame time, against the Walking gate (docs/work-packages/WP-N4-walking-aboard-spike.md).
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/walk-spike-compare.ps1 -OutDir out/n4/<stamp>
# Writes <OutDir>/compare.json and prints one line per pair.
param([Parameter(Mandatory)][string]$OutDir,
      [string[]]$Pairs = @('loop_space:loop_control', 'loop_space:loop_control_b', 'loop_control_b:loop_control', 'loop_terrain:loop_control_terrain',
                            'loop_terrain:loop_control_terrain_b', 'loop_control_terrain_b:loop_control_terrain', 'loop_control_terrain:loop_control'))
$ErrorActionPreference = 'Stop'

function Read-Csv([string]$Path) {
    $lines = [System.IO.File]::ReadAllLines($Path)
    $head = $lines[0].Split(',')
    $cols = @{}; for ($i = 0; $i -lt $head.Count; $i++) { $cols[$head[$i]] = $i }
    $rows = New-Object 'System.Collections.Generic.List[double[]]'
    for ($r = 1; $r -lt $lines.Count; $r++) {
        if (-not $lines[$r]) { continue }
        $f = $lines[$r].Split(',')
        $v = New-Object double[] $f.Count
        for ($i = 0; $i -lt $f.Count; $i++) { $v[$i] = [double]::Parse($f[$i], [Globalization.CultureInfo]::InvariantCulture) }
        $rows.Add($v)
    }
    @{ cols = $cols; rows = $rows }
}
function Pct([double[]]$V, [double]$P) {
    if ($V.Count -eq 0) { return 0 }
    $s = [double[]]$V.Clone(); [Array]::Sort($s)
    $rank = [math]::Min($s.Count - 1, [math]::Max(0, [int][math]::Ceiling($P / 100 * $s.Count) - 1))
    $s[$rank]
}
function Col($Csv, [string]$Name) { $i = $Csv.cols[$Name]; [double[]]@($Csv.rows | ForEach-Object { $_[$i] }) }

$result = [ordered]@{}
foreach ($pair in $Pairs) {
    $run, $ctl = $pair.Split(':')
    if (-not (Test-Path "$OutDir\$run\ticks.csv") -or -not (Test-Path "$OutDir\$ctl\ticks.csv")) { "skip $pair (missing)"; continue }
    $a = Read-Csv "$OutDir\$run\ticks.csv"; $b = Read-Csv "$OutDir\$ctl\ticks.csv"
    $n = [math]::Min($a.rows.Count, $b.rows.Count)
    $ix = $a.cols['ship_x_cm']; $iy = $a.cols['ship_y_cm']; $iz = $a.cols['ship_z_cm']; $iyaw = $a.cols['yaw_deg']
    $err = New-Object double[] $n; $yawErr = New-Object double[] $n
    $first = -1
    for ($t = 0; $t -lt $n; $t++) {
        $ra = $a.rows[$t]; $rb = $b.rows[$t]
        $dx = $ra[$ix] - $rb[$ix]; $dy = $ra[$iy] - $rb[$iy]; $dz = $ra[$iz] - $rb[$iz]
        $err[$t] = [math]::Sqrt($dx * $dx + $dy * $dy + $dz * $dz) * 10 # mm
        $d = ($ra[$iyaw] - $rb[$iyaw]) % 360; if ($d -gt 180) { $d -= 360 }; if ($d -lt -180) { $d += 360 }
        $yawErr[$t] = [math]::Abs($d)
        if ($first -lt 0 -and $err[$t] -gt 0) { $first = $t }
    }
    $fa = Read-Csv "$OutDir\$run\frames.csv"; $fb = Read-Csv "$OutDir\$ctl\frames.csv"
    # Frame times from tick 60 on (the first second holds the start's shader and streaming work in both runs).
    $skip = 60
    $wallA = (Col $fa 'wall_ms') | Select-Object -Skip $skip; $wallB = (Col $fb 'wall_ms') | Select-Object -Skip $skip
    $gpuA = (Col $fa 'gpu_ms') | Select-Object -Skip $skip; $gpuB = (Col $fb 'gpu_ms') | Select-Object -Skip $skip
    $gtA = (Col $fa 'game_ms') | Select-Object -Skip $skip; $gtB = (Col $fb 'game_ms') | Select-Object -Skip $skip
    $rtA = (Col $fa 'render_ms') | Select-Object -Skip $skip; $rtB = (Col $fb 'render_ms') | Select-Object -Skip $skip
    $root = Col $fa 'root_us'; $stream = Col $fa 'stream_us'
    $r = [ordered]@{
        run = $run; control = $ctl; ticks = $n
        capsule_error_mm = [ordered]@{ p50 = (Pct $err 50); p99 = (Pct $err 99); max = (Pct $err 100); first_tick_nonzero = $first }
        yaw_error_deg = [ordered]@{ p99 = (Pct $yawErr 99); max = (Pct $yawErr 100) }
        root_move_us = [ordered]@{ p50 = (Pct $root 50); p99 = (Pct $root 99); max = (Pct $root 100) }
        fixture_stream_us = [ordered]@{ p50 = (Pct $stream 50); p99 = (Pct $stream 99); max = (Pct $stream 100) }
        frame_wall_ms = [ordered]@{ run_p50 = (Pct $wallA 50); run_p99 = (Pct $wallA 99); control_p50 = (Pct $wallB 50); control_p99 = (Pct $wallB 99) }
        gpu_ms = [ordered]@{ run_p50 = (Pct $gpuA 50); run_p99 = (Pct $gpuA 99); control_p50 = (Pct $gpuB 50); control_p99 = (Pct $gpuB 99) }
        game_thread_ms = [ordered]@{ run_p99 = (Pct $gtA 99); control_p99 = (Pct $gtB 99) }
        render_thread_ms = [ordered]@{ run_p99 = (Pct $rtA 99); control_p99 = (Pct $rtB 99) }
    }
    $r.frame_wall_ms.p99_ratio = if ($r.frame_wall_ms.control_p99 -gt 0) { $r.frame_wall_ms.run_p99 / $r.frame_wall_ms.control_p99 } else { 0 }
    $r.gpu_ms.p99_ratio = if ($r.gpu_ms.control_p99 -gt 0) { $r.gpu_ms.run_p99 / $r.gpu_ms.control_p99 } else { 0 }
    $r.gate = [ordered]@{
        capsule_p99_le_10mm = $r.capsule_error_mm.p99 -le 10
        root_move_p99_le_1ms = $r.root_move_us.p99 -le 1000
        frame_time_p99_le_110pct = $r.frame_wall_ms.p99_ratio -le 1.10
    }
    $result[$pair] = $r
    ("{0} vs {1}: capsule mm p50/p99/max {2:N3}/{3:N3}/{4:N3} (first nonzero tick {5}); root us p50/p99 {6:N1}/{7:N1}; frame ms p99 {8:N2} vs {9:N2} ({10:P1}); gpu ms p99 {11:N2} vs {12:N2}" -f
        $run, $ctl, $r.capsule_error_mm.p50, $r.capsule_error_mm.p99, $r.capsule_error_mm.max, $first, $r.root_move_us.p50, $r.root_move_us.p99,
        $r.frame_wall_ms.run_p99, $r.frame_wall_ms.control_p99, ($r.frame_wall_ms.p99_ratio - 1), $r.gpu_ms.run_p99, $r.gpu_ms.control_p99)
}
# The frame switch: crossings of the ramp's foot counted from the walker's path alone (ship-relative x beyond -5300 cm is
# the station deck, before -5100 cm the ramp; the band between is the junction), against the sender's switches and the
# observers' transitions (a duplicate is one more switch than crossings).
if (Test-Path "$OutDir\switch\ticks.csv") {
    $s = Read-Csv "$OutDir\switch\ticks.csv"; $ix = $s.cols['ship_x_cm']
    $side = 0; $crossings = 0
    foreach ($row in $s.rows) {
        $now = if ($row[$ix] -lt -5300) { 2 } elseif ($row[$ix] -gt -5100) { 1 } else { $side }
        if ($side -ne 0 -and $now -ne $side) { $crossings++ }
        $side = $now
    }
    $sum = Get-Content "$OutDir\switch\summary.json" -Raw | ConvertFrom-Json
    $sw = [ordered]@{
        crossings = $crossings; sender_switches = $sum.frames.sender_switches
        observer_a = $sum.frames.observer_a; observer_b = $sum.frames.observer_b
        duplicates = [math]::Max(0, $sum.frames.sender_switches - $crossings); missed = [math]::Max(0, $crossings - $sum.frames.sender_switches)
        observer_a_error_mm = $sum.observer_error.observer_a_mm
    }
    $result['switch'] = $sw
    "switch: crossings $crossings, sender switches $($sw.sender_switches), observer transitions A/B $($sw.observer_a.transitions)/$($sw.observer_b.transitions), stale received A/B $($sw.observer_a.stale_received)/$($sw.observer_b.stale_received), stale applied A/B $($sw.observer_a.stale_applied)/$($sw.observer_b.stale_applied)"
}
$result | ConvertTo-Json -Depth 6 | Set-Content "$OutDir\compare.json" -Encoding utf8
