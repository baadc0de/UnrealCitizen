# WP-N1b, Scheduling gate (docs/04-persistent-universe.md section 6, gate 2): the game instance's ucsim session in the
# running game, with the 20 Hz loopback test sender and the input driver (one thrust sample per tick, sampled at the
# frame's TG_PrePhysics latch, submitted at its TG_PostPhysics sample, applied by the Rust scheduler). Three phases of
# -Seconds each: no stall, then 100 ms and then 250 ms game-thread-only stalls every -Every seconds (a sleep on the
# core ticker; the render thread and the session's workers keep running). Per phase /sim/metrics: p50/p95/p99/max of
# tick lateness, loopback send interval, game-thread bridge time per frame, frame time and input sample -> admission ->
# publication (apply tick) -> latch (display) -> end of that frame; counts (publications, resyncs, torn views, lost and
# duplicate receipts, dropped sends: absent when a window's edge stayed busy against the session, then reported as not
# measured). Writes <OutDir>/scheduling.json and prints the table; exit 1 when a check fails.
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-scheduling.ps1 [-Scenario c2_hangar] [-Seconds 60]
param([int]$Port = 8770, [double]$Seconds = 60, [double]$Every = 2, [string]$Scenario = '', [string]$OutDir = '', [switch]$NoStart,
      [switch]$KeepRunning, [switch]$Visible)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
if ($NoStart) { Set-SCRpcPort $Port }
if (-not $OutDir) { $OutDir = "$root\out\n1b\scheduling-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# Resolved as PowerShell does (relative, drive-relative or absolute, against the current location): the default is absolute.
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
New-Item -ItemType Directory -Force $OutDir | Out-Null
function Log([string]$Text) { $line = "$(Get-Date -Format HH:mm:ss) $Text"; Write-Host $line; Add-Content "$OutDir\driver.log" $line }

$p = $null
if (-not $NoStart) {
    # WP-F9 §2.2: N1's toy content and driver run only under -UCSimToy.
    # A scenario keeps the legacy session (-UCSessionMode=Legacy): the driver runs on the toy session only (review r3 #12).
    $extra = if ($Scenario) { "-UCSimToy -UCSessionMode=Legacy -Scenario=$Scenario" } else { '-UCSimToy' }
    $p = Start-SCViewer -Game -Port $Port -Extra $extra -Log 'UCSimScheduling.log' -Visible:$Visible
}
try {
    # Settled before the first phase, also without a scenario: the game's start loads its default environment (an archive
    # export, cold minutes of every core, then its import on the game thread), which measured inside the phases is the
    # load's lateness, not the scheduler's (WP-F9 PR 1, the quiet-machine run of 2026-12-04).
    $w = Invoke-SC /wait @{ until = 'settled'; timeout_s = 900 } -TimeoutSec 960
    Log "$(if ($Scenario) { "scenario $Scenario" } else { 'start' }) settled: $($w.ok) after $($w.waited_s) s"
    if (-not $w.ok) { throw "the game did not settle before the phases: $($w | ConvertTo-Json -Compress -Depth 4)" }
    Invoke-SC /sim/debug @{ on = $true } | Out-Null
    $d = Invoke-SC /sim/driver @{ on = $true }
    if (-not $d.driver) { throw "the scheduling driver did not start (the toy session: -UCSimToy, no bundle): $($d | ConvertTo-Json -Compress)" }
    Start-Sleep -Seconds 2
    # Machine load beside the phases (total CPU, the busiest processes), one sample a second, for the record.
    $cpuJob = Start-Job -ArgumentList "$OutDir\cpu.txt" { param($Path) while ($true) { $t = (Get-Counter '\Processor(_Total)\% Processor Time').CounterSamples[0].CookedValue; $top = Get-Counter '\Process(*)\% Processor Time' -ErrorAction SilentlyContinue | ForEach-Object CounterSamples | Where-Object { $_.InstanceName -notin '_total', 'idle' } | Sort-Object CookedValue -Descending | Select-Object -First 3 | ForEach-Object { "{0}={1:N0}" -f $_.InstanceName, $_.CookedValue }; Add-Content $Path ("{0:HH:mm:ss} total={1:N0}% {2}" -f (Get-Date), $t, ($top -join ' ')) } }
    $phases = @(@{ name = 'no_stall'; ms = 0 }, @{ name = 'stall_100ms'; ms = 100 }, @{ name = 'stall_250ms'; ms = 250 })
    $results = [ordered]@{}
    foreach ($ph in $phases) {
        Invoke-SC /sim/metrics @{ action = 'reset' } | Out-Null
        $count = [int][math]::Floor($Seconds / $Every)
        if ($ph.ms -gt 0) { Invoke-SC /sim/stall @{ ms = $ph.ms; count = $count; every_s = $Every } | Out-Null }
        Log "phase $($ph.name): $Seconds s$(if ($ph.ms) { ", $count stalls of $($ph.ms) ms every $Every s" })"
        Start-Sleep -Milliseconds ([int](($Seconds + 0.5) * 1000))
        $m = Invoke-SC /sim/metrics
        $results[$ph.name] = $m
        $dropped = if ($null -ne $m.counts.dropped_sends) { $m.counts.dropped_sends } else { 'not measured' }
        Log ("  ticks={0} sends={1} stalls={2} lost={3} torn={4} resyncs={5} dropped={6}" -f $m.counts.new_ticks, $m.counts.sends, $m.counts.stalls,
             $m.counts.driver_lost, $m.counts.torn, $m.counts.resyncs, $dropped)
    }
    Invoke-SC /sim/driver @{ on = $false } | Out-Null
    Stop-Job $cpuJob; Remove-Job $cpuJob
    $state = Invoke-SC /sim/state
    $report = [ordered]@{ seconds = $Seconds; every_s = $Every; scenario = $Scenario; phases = $results; state = $state }
    $report | ConvertTo-Json -Depth 8 | Set-Content -Encoding utf8 "$OutDir\scheduling.json"

    $series = 'tick_lateness_ms', 'send_interval_ms', 'bridge_ms', 'latch_ms', 'sample_ms', 'frame_ms', 'input_to_admission_ms',
              'input_to_publication_ms', 'input_to_latch_ms', 'input_to_frame_end_ms', 'stall_ms'
    $table = foreach ($name in $results.Keys) {
        foreach ($s in $series) {
            $v = $results[$name].$s
            [pscustomobject]@{ Phase = $name; Series = $s; N = $v.count; P50 = '{0:N3}' -f $v.p50; P95 = '{0:N3}' -f $v.p95; P99 = '{0:N3}' -f $v.p99; Max = '{0:N3}' -f $v.max }
        }
    }
    $text = $table | Format-Table -AutoSize | Out-String -Width 200
    $text | Out-Host
    Set-Content -Encoding utf8 "$OutDir\table.txt" $text

    # Gate checks (section 6): the scheduler keeps ticking and the sender keeps its 20 Hz cadence through the stalls
    # (every tick and send happens; p99 tick lateness within 2 ms, p99 send interval within 50 +/- 5 ms), the bridge stays
    # within 1 ms p99, and no receipt or view is lost or torn and no send is dropped. Single outliers (max) are reported
    # with their session times (late_ticks, late_sends) and judged in the record, not here.
    $fail = @(); $notes = @()
    foreach ($name in $results.Keys) {
        $m = $results[$name]
        $expectTicks = $m.seconds * 60
        if ($m.counts.new_ticks -lt 0.97 * $expectTicks) { $fail += "$name ticks $($m.counts.new_ticks) < 97 % of $expectTicks" }
        if ($m.counts.sends -lt 0.97 * $m.seconds * 20) { $fail += "$name sends $($m.counts.sends) < 97 % of 20 Hz" }
        if ($m.tick_lateness_ms.p99 -gt 2) { $fail += "$name tick lateness p99 $($m.tick_lateness_ms.p99) ms > 2" }
        if ([math]::Abs($m.send_interval_ms.p99 - 50) -gt 5 -or [math]::Abs($m.send_interval_ms.p50 - 50) -gt 1) { $fail += "$name send interval p50 $($m.send_interval_ms.p50) / p99 $($m.send_interval_ms.p99) ms" }
        if ($m.bridge_ms.p99 -gt 1) { $fail += "$name bridge p99 $($m.bridge_ms.p99) ms > 1" }
        foreach ($k in 'driver_lost', 'torn', 'resyncs', 'duplicate_terminals', 'history_full', 'batch_full', 'outcome_unknown') {
            if ($m.counts.$k -ne 0) { $fail += "$name $k = $($m.counts.$k)" }
        }
        # A window whose edge stayed busy against the session reports no count: noted as not measured, never a number
        # (a $null here would otherwise read as a failing value in the loop above).
        if ($null -eq $m.counts.dropped_sends) { $notes += "$name dropped_sends not measured (the session stayed busy at the window's edge)" }
        elseif ($m.counts.dropped_sends -ne 0) { $fail += "$name dropped_sends = $($m.counts.dropped_sends)" }
        # The driver must have applied thrust in the phase (review r3 #12: a driver refused, or running against nothing, measures nothing).
        if (-not ($m.counts.driver_applied -gt 0)) { $fail += "$name the driver applied no thrust (driver_applied = $($m.counts.driver_applied))" }
        if ($m.counts.driver_unadmitted -ne 0) { $notes += "$name $($m.counts.driver_unadmitted) driver samples not admitted: $($m.dispositions | ConvertTo-Json -Compress)" }
        if ($m.send_interval_ms.max -gt 60) { $notes += "$name send interval max $($m.send_interval_ms.max) ms" }
        if ($m.tick_lateness_ms.max -gt 5) { $notes += "$name tick lateness max $($m.tick_lateness_ms.max) ms" }
        if ($m.counts.retargeted -ne 0) { $notes += "$name $($m.counts.retargeted) late admissions retargeted" }
        if ($m.counts.debt_resets -ne 0) { $notes += "$name scheduler debt resets so far: $($m.counts.debt_resets)" }
    }
    $notes | ForEach-Object { Log "NOTE $_" }
    $report['notes'] = $notes
    $report['checks'] = if ($fail) { $fail } else { @('pass') }
    $report | ConvertTo-Json -Depth 8 | Set-Content -Encoding utf8 "$OutDir\scheduling.json"
    if ($fail) { $fail | ForEach-Object { Log "FAIL $_" }; exit 1 }
    Log "PASS scheduling gate ($OutDir)"
} finally {
    if ($p -and -not $KeepRunning) { Stop-SCViewer $p | Out-Null }
}
