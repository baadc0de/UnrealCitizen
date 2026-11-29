# WP-N4 (spike): checks the runs of walk-spike.ps1 against the Walking gate (docs/work-packages/WP-N4-walking-aboard-spike.md)
# and writes <OutDir>/compare.json with every measurement and a `failures` list (exit code 1 when it is not empty).
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/walk-spike-compare.ps1 -OutDir out/n4/<stamp> [-Phases loop,switch,...]
# - loop: each moving corridor run against its matched controls, tick by tick (same tick ids, same length, both complete):
#   ship-relative capsule error at the logged precision (0.000001 cm), the root move's cost, the frame time (from tick 60).
# - inject: runs with a known injected error (a 1 mm transform error, a one-tick steering delay) must differ from their
#   baseline from the injected tick on: proof that the comparison sees such errors.
# - timing: outward-facing views without screenshots, each moving run against the stationary controls frozen at in-flight
#   poses before and after it (settling ticks after a frozen pose jumps left out); which thread limited the slow frames.
# - collision: the root move's cost against the number of collidable terrain bodies.
# - switch: each crossing of the ramp's foot matched to one epoch change of the sender (missed and duplicate switches),
#   stale applications.
# - observer: the placement error of the linear (A) and Hermite (H) observers over continuous traversal in every run, the
#   display ticks next to a scripted setup teleport kept apart.
param([Parameter(Mandatory)][string]$OutDir,
      [string[]]$Phases = @('loop', 'collision', 'switch', 'inject', 'timing', 'traversal'),
      [double]$ObserverLimitMm = 50, [double]$CapsuleLimitMm = 10, [double]$RootLimitUs = 1000, [double]$FrameRatioLimit = 1.10)
$ErrorActionPreference = 'Stop'
$Phases = @($Phases | ForEach-Object { $_ -split ',' } | Where-Object { $_ }) # -File passes "a,b" as one string
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
$failures = New-Object System.Collections.Generic.List[string]
$result = [ordered]@{ out = $OutDir; limits = @{ observer_mm = $ObserverLimitMm; capsule_mm = $CapsuleLimitMm; root_us = $RootLimitUs; frame_ratio = $FrameRatioLimit } }
function Fail([string]$Why) { $failures.Add($Why); Write-Host "FAIL $Why" } # not in the output: callers return values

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
    if (-not $V -or $V.Count -eq 0) { return [double]::NaN }
    $s = [double[]]$V.Clone(); [Array]::Sort($s)
    $s[[math]::Min($s.Count - 1, [math]::Max(0, [int][math]::Ceiling($P / 100 * $s.Count) - 1))]
}
function Col($Csv, [string]$Name, [int]$Skip = 0, [string]$Unless = '') {
    $i = $Csv.cols[$Name]; $u = if ($Unless) { $Csv.cols[$Unless] } else { -1 }
    $out = New-Object System.Collections.Generic.List[double]
    for ($r = $Skip; $r -lt $Csv.rows.Count; $r++) { $row = $Csv.rows[$r]; if ($u -ge 0 -and $row[$u] -ne 0) { continue }; $out.Add($row[$i]) }
    [double[]]$out.ToArray()
}
# A run that exists and finished as expected (reason, ticks = seconds x 60 + 1 at fixed 60 Hz).
function Get-Run([string]$Name, [string[]]$Reasons = @('done')) {
    $dir = Join-Path $OutDir $Name
    if (-not (Test-Path "$dir\summary.json") -or -not (Test-Path "$dir\ticks.csv") -or -not (Test-Path "$dir\frames.csv")) { Fail "$Name : missing run"; return $null }
    $s = Get-Content "$dir\summary.json" -Raw | ConvertFrom-Json
    if ($Reasons -notcontains $s.end) { Fail "$Name : ended '$($s.end)', not $($Reasons -join '/')"; return $null }
    $t = Read-Csv "$dir\ticks.csv"; $f = Read-Csv "$dir\frames.csv"
    if ($s.end -eq 'done' -and $s.fixed_fps -gt 0 -and $t.rows.Count -ne [int]($s.seconds * $s.fixed_fps) + 1) { Fail "$Name : $($t.rows.Count) ticks for $($s.seconds) s"; return $null }
    if ($t.rows.Count -ne $f.rows.Count) { Fail "$Name : ticks.csv and frames.csv lengths differ"; return $null }
    @{ name = $Name; s = $s; t = $t; f = $f }
}
function Frame-Stats($Run, [int]$Skip = 60) {
    $wall = Col $Run.f 'wall_ms' $Skip 'settling'; $gpu = Col $Run.f 'gpu_ms' $Skip 'settling'
    $gt = Col $Run.f 'game_ms' $Skip 'settling'; $rt = Col $Run.f 'render_ms' $Skip 'settling'
    # The slow frames (above the run's wall p99): which of game thread, render thread and GPU took longest.
    $p99 = Pct $wall 99; $lim = @{ game = 0; render = 0; gpu = 0 }
    for ($i = 0; $i -lt $wall.Count; $i++) {
        if ($wall[$i] -lt $p99) { continue }
        $m = [math]::Max($gt[$i], [math]::Max($rt[$i], $gpu[$i]))
        if ($m -eq $gpu[$i]) { $lim.gpu++ } elseif ($m -eq $rt[$i]) { $lim.render++ } else { $lim.game++ }
    }
    [ordered]@{ n = $wall.Count; wall_p50 = (Pct $wall 50); wall_p99 = $p99; gpu_p50 = (Pct $gpu 50); gpu_p99 = (Pct $gpu 99); game_p99 = (Pct $gt 99); render_p99 = (Pct $rt 99); slow_frames_limited_by = $lim }
}
# Ship-relative capsule error between two runs, tick by tick: same tick ids, same length.
function Capsule-Error($A, $B) {
    $n = $A.t.rows.Count
    if ($n -ne $B.t.rows.Count) { Fail "$($A.name) vs $($B.name): $n vs $($B.t.rows.Count) ticks"; return $null }
    $it = $A.t.cols['tick']; $ix = $A.t.cols['ship_x_cm']; $iy = $A.t.cols['ship_y_cm']; $iz = $A.t.cols['ship_z_cm']; $iw = $A.t.cols['yaw_deg']
    $err = New-Object double[] $n; $first = -1; $yawMax = 0
    for ($k = 0; $k -lt $n; $k++) {
        $ra = $A.t.rows[$k]; $rb = $B.t.rows[$k]
        if ($ra[$it] -ne $rb[$it] -or $ra[$it] -ne $k) { Fail "$($A.name) vs $($B.name): tick id $($ra[$it]) / $($rb[$it]) at row $k"; return $null }
        $dx = $ra[$ix] - $rb[$ix]; $dy = $ra[$iy] - $rb[$iy]; $dz = $ra[$iz] - $rb[$iz]
        $err[$k] = [math]::Sqrt($dx * $dx + $dy * $dy + $dz * $dz) * 10
        $d = [math]::Abs(($ra[$iw] - $rb[$iw] + 540) % 360 - 180); if ($d -gt $yawMax) { $yawMax = $d }
        if ($first -lt 0 -and $err[$k] -gt 0) { $first = $k }
    }
    [ordered]@{ ticks = $n; p50_mm = (Pct $err 50); p99_mm = (Pct $err 99); max_mm = (Pct $err 100); first_tick_nonzero = $first; yaw_max_deg = $yawMax }
}

# --- loop: corridor runs, each moving run between two controls ----------------------------------------------------------
if ($Phases -contains 'loop') {
    $runs = @{}; foreach ($n in 'loop_control', 'loop_space', 'loop_control_b', 'loop_control_terrain', 'loop_terrain', 'loop_control_terrain_b') { $runs[$n] = Get-Run $n }
    $loop = [ordered]@{}
    foreach ($pair in 'loop_space:loop_control', 'loop_space:loop_control_b', 'loop_control_b:loop_control', 'loop_terrain:loop_control_terrain',
                      'loop_terrain:loop_control_terrain_b', 'loop_control_terrain_b:loop_control_terrain', 'loop_control_terrain:loop_control') {
        $a, $b = $pair.Split(':')
        if (-not $runs[$a] -or -not $runs[$b]) { Fail "loop $pair : a run is missing"; continue }
        $c = Capsule-Error $runs[$a] $runs[$b]
        $fa = Frame-Stats $runs[$a]; $fb = Frame-Stats $runs[$b]
        $r = [ordered]@{ capsule = $c; run = $fa; control = $fb; wall_p99_ratio = $fa.wall_p99 / $fb.wall_p99; gpu_p99_ratio = $fa.gpu_p99 / $fb.gpu_p99
                         root_move_us = [ordered]@{ p50 = $runs[$a].s.costs.root_move_us.p50; p99 = $runs[$a].s.costs.root_move_us.p99; max = $runs[$a].s.costs.root_move_us.max } }
        $loop[$pair] = $r
        "loop $pair : capsule mm p50/p99/max {0}/{1}/{2} (first nonzero tick {3}, yaw max {4}); root us p99 {5:N1}; wall p99 {6:N2} vs {7:N2} ({8:+0.0%;-0.0%}); gpu p99 {9:N2} vs {10:N2} ({11:+0.0%;-0.0%})" -f `
            $c.p50_mm, $c.p99_mm, $c.max_mm, $c.first_tick_nonzero, $c.yaw_max_deg, $r.root_move_us.p99, $fa.wall_p99, $fb.wall_p99, ($r.wall_p99_ratio - 1), $fa.gpu_p99, $fb.gpu_p99, ($r.gpu_p99_ratio - 1)
        if ($a -in 'loop_space', 'loop_terrain') {
            if ($c.p99_mm -gt $CapsuleLimitMm) { Fail "loop $pair : capsule p99 $($c.p99_mm) mm" }
            if ($r.root_move_us.p99 -gt $RootLimitUs) { Fail "loop $pair : root move p99 $($r.root_move_us.p99) us" }
            if ($r.wall_p99_ratio -gt $FrameRatioLimit) { Fail ("loop $pair : corridor frame time p99 {0:+0.0%}" -f ($r.wall_p99_ratio - 1)) }
        }
    }
    $result.loop = $loop
}

# --- visual: the outward-facing screenshot runs (reported, not a gate: screenshot bursts, and the control looks at the dock
# while the moving runs look over terrain or into space) -------------------------------------------------------------------
if ($Phases -contains 'visual') {
    $vc = Get-Run 'visual_control_terrain'; $vis = [ordered]@{}
    foreach ($n in 'visual_terrain', 'visual_space') {
        $x = Get-Run $n
        if (-not $vc -or -not $x) { continue }
        $a = Frame-Stats $x; $b = Frame-Stats $vc
        $vis[$n] = [ordered]@{ run = $a; control = $b; wall_p99_ratio = $a.wall_p99 / $b.wall_p99; gpu_p99_ratio = $a.gpu_p99 / $b.gpu_p99 }
        "visual $n vs visual_control_terrain (screenshots, different views; not a gate): wall p99 {0:N2} vs {1:N2} ({2:+0.0%;-0.0%}); gpu p99 {3:N2} vs {4:N2} ({5:+0.0%;-0.0%})" -f `
            $a.wall_p99, $b.wall_p99, ($vis[$n].wall_p99_ratio - 1), $a.gpu_p99, $b.gpu_p99, ($vis[$n].gpu_p99_ratio - 1)
    }
    $result.visual = $vis
}

# --- inject: the comparison must see a known error from the injected tick on --------------------------------------------
if ($Phases -contains 'inject') {
    $base = Get-Run 'inject_base'; $inj = [ordered]@{}
    foreach ($n in 'inject_transform', 'inject_order') {
        $x = Get-Run $n
        if (-not $base -or -not $x) { Fail "inject $n : a run is missing"; continue }
        $c = Capsule-Error $x $base
        $at = [int]($x.s.inject -replace '.*@', '')
        $inj[$n] = [ordered]@{ injected = $x.s.inject; capsule = $c }
        "inject $n ($($x.s.inject)): first nonzero tick $($c.first_tick_nonzero), max $($c.max_mm) mm, p99 $($c.p99_mm) mm"
        if ($c.first_tick_nonzero -lt $at -or $c.max_mm -le 0) { Fail "inject $n : the comparison did not see the injected error (first nonzero tick $($c.first_tick_nonzero), injected at $at)" }
    }
    $result.inject = $inj
}

# --- timing: outward views, moving vs stationary controls frozen at in-flight poses (no screenshots) --------------------
if ($Phases -contains 'timing') {
    $timing = [ordered]@{}
    foreach ($m in 'terrain', 'space') {
        $f = @(); foreach ($k in 1..3) { $f += , (Get-Run "timing_${m}_frozen$k") }
        $mv = @(); foreach ($k in 1..2) { $mv += , (Get-Run "timing_${m}_moving$k") }
        if (@($f + $mv | Where-Object { -not $_ }).Count) { Fail "timing $m : a run is missing"; continue }
        $rows = @()
        foreach ($k in 0..1) {
            foreach ($c in $f[$k], $f[$k + 1]) {
                $a = Frame-Stats $mv[$k]; $b = Frame-Stats $c
                $r = [ordered]@{ run = $mv[$k].name; control = $c.name; moving = $a; frozen = $b; wall_p99_ratio = $a.wall_p99 / $b.wall_p99; gpu_p99_ratio = $a.gpu_p99 / $b.gpu_p99
                                 root_move_us_p99 = $mv[$k].s.costs.root_move_us.p99 }
                $rows += $r
                "timing $($mv[$k].name) vs $($c.name): wall p99 {0:N2} vs {1:N2} ({2:+0.0%;-0.0%}); gpu p99 {3:N2} vs {4:N2} ({5:+0.0%;-0.0%}); slow frames limited by moving {6} / frozen {7}" -f `
                    $a.wall_p99, $b.wall_p99, ($r.wall_p99_ratio - 1), $a.gpu_p99, $b.gpu_p99, ($r.gpu_p99_ratio - 1), (($a.slow_frames_limited_by.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ','), (($b.slow_frames_limited_by.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ',')
                if ($r.wall_p99_ratio -gt $FrameRatioLimit) { Fail ("timing $($mv[$k].name) vs $($c.name): outward frame time p99 {0:+0.0%}" -f ($r.wall_p99_ratio - 1)) }
            }
        }
        $ff = @($f | ForEach-Object { Frame-Stats $_ }); $fm = @($mv | ForEach-Object { Frame-Stats $_ })
        "timing $m frozen-vs-frozen wall p99: $(($ff | ForEach-Object { '{0:N2}' -f $_.wall_p99 }) -join ' / '); moving: $(($fm | ForEach-Object { '{0:N2}' -f $_.wall_p99 }) -join ' / ')"
        $timing[$m] = $rows
    }
    $result.timing = $timing
}

# --- collision: root move against collidable terrain bodies -------------------------------------------------------------
if ($Phases -contains 'collision') {
    $col = @()
    foreach ($n in 12, 24, 36, 48) {
        $x = Get-Run "collision_n$n"
        if (-not $x) { continue }
        $col += [ordered]@{ bodies = $x.s.terrain.instances; collision = $x.s.terrain.collision; root_us_p50 = $x.s.costs.root_move_us.p50; root_us_p99 = $x.s.costs.root_move_us.p99; wall_p99 = (Frame-Stats $x).wall_p99 }
        "collision n=$n bodies=$($x.s.terrain.instances): root move us p50/p99 $($x.s.costs.root_move_us.p50) / $($x.s.costs.root_move_us.p99)"
    }
    $result.collision = $col
}

# --- switch: each crossing matched to one sender switch ------------------------------------------------------------------
if ($Phases -contains 'switch') {
    $s = Get-Run 'switch'
    if ($s) {
        $ix = $s.t.cols['ship_x_cm']; $ie = $s.t.cols['epoch']
        $side = 0; $cross = @(); $epochs = @(); $prevE = $s.t.rows[0][$ie]
        for ($k = 0; $k -lt $s.t.rows.Count; $k++) {
            $row = $s.t.rows[$k]
            $now = if ($row[$ix] -lt -5300) { 2 } elseif ($row[$ix] -gt -5100) { 1 } else { $side }
            if ($side -ne 0 -and $now -ne $side) { $cross += $k }
            $side = $now
            if ($row[$ie] -ne $prevE) { $epochs += $k; $prevE = $row[$ie] }
        }
        # A crossing's switch comes after it, within 2 s (the 15-tick hysteresis plus the walk over the junction band).
        $used = @{}; $missed = 0; $pairs = @()
        foreach ($c in $cross) {
            $e = $epochs | Where-Object { $_ -ge $c - 30 -and $_ -le $c + 120 -and -not $used.ContainsKey($_) } | Select-Object -First 1
            if ($null -eq $e) { $missed++ } else { $used[$e] = $true; $pairs += "$c->$e" }
        }
        $dup = @($epochs | Where-Object { -not $used.ContainsKey($_) }).Count
        $sw = [ordered]@{ crossings = $cross.Count; sender_switches = $s.s.frames.sender_switches; epoch_changes = $epochs.Count; matched = $pairs.Count; missed = $missed; duplicates = $dup
                          observer_a = $s.s.frames.observer_a; observer_h = $s.s.frames.observer_h; observer_b = $s.s.frames.observer_b; pairs = $pairs }
        $result.switch = $sw
        "switch: crossings $($cross.Count), epoch changes $($epochs.Count), matched $($pairs.Count), missed $missed, duplicates $dup; stale received A/B $($sw.observer_a.stale_received)/$($sw.observer_b.stale_received), applied A/H/B $($sw.observer_a.stale_applied)/$($sw.observer_h.stale_applied)/$($sw.observer_b.stale_applied); transitions A/H/B $($sw.observer_a.transitions)/$($sw.observer_h.transitions)/$($sw.observer_b.transitions)"
        if ($missed -or $dup -or $cross.Count -eq 0) { Fail "switch: $missed missed, $dup duplicate switches over $($cross.Count) crossings" }
        foreach ($o in 'observer_a', 'observer_h', 'observer_b') {
            if ($sw[$o].stale_applied -ne 0) { Fail "switch: $o applied $($sw[$o].stale_applied) stale samples" }
            if ($sw[$o].transitions -ne $epochs.Count) { Fail "switch: $o made $($sw[$o].transitions) transitions for $($epochs.Count) switches" }
        }
    }
}

# --- observer placement over continuous traversal in every run (teleport-adjacent display ticks apart) ------------------
$obs = [ordered]@{}
foreach ($dir in Get-ChildItem $OutDir -Directory | Where-Object { Test-Path "$($_.FullName)\summary.json" } | Sort-Object Name) {
    $s = Get-Content "$($dir.FullName)\summary.json" -Raw | ConvertFrom-Json
    $e = $s.observer_error
    if (-not $e.observer_h_mm) { continue }
    $obs[$dir.Name] = [ordered]@{ a = $e.observer_a_mm; h = $e.observer_h_mm; a_at_samples = $e.observer_a_at_samples_mm; h_at_samples = $e.observer_h_at_samples_mm
                                  near_teleport_a = $e.observer_a_near_teleport_mm; near_teleport_h = $e.observer_h_near_teleport_mm; teleports = $s.teleports }
    if ($e.observer_h_mm.n -gt 0 -and $e.observer_h_mm.max -gt $ObserverLimitMm) { Fail ("observer H in $($dir.Name): max {0:N2} mm" -f $e.observer_h_mm.max) }
    if ($e.observer_a_mm.n -gt 0 -and $e.observer_a_mm.max -gt $ObserverLimitMm) { "note: linear observer A in $($dir.Name): max {0:N2} mm over continuous traversal" -f $e.observer_a_mm.max }
}
$result.observer = $obs

$result.failures = @($failures)
$result | ConvertTo-Json -Depth 8 | Set-Content "$OutDir\compare.json" -Encoding utf8
"failures: $($failures.Count)"
if ($failures.Count) { exit 1 }
