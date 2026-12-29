# WP-P5-3 verification: the player rides every loading platform of the loaded hangar (ship elevator, freight pads) down and up.
#   Import-Module ./viewer/scripts/rpc/SCRpc.psm1
#   $p = Start-SCViewer -Port 8771 -ShotDir <dir> -Extra '-SCLoad=AEGS_Gladius -SCEnvironment=<hangar socpak> -SCCamera=first'
#   Invoke-SC /wait @{ until = 'idle'; timeout_s = 1500 }
#   viewer/scripts/rpc/hangar-platforms.ps1 -Port $p.SCRpcPort [-Platform <index>]
# Nothing here names a hangar: the platforms and their gates are read from the viewer (sc.Platform.Where). Each is ordered as a
# door is (sc.Doors.Play). Per ride one PLATFORM_RIDE line: ok when the player stays on the platform with the feet's height over
# it steady within 1 cm, no fall recovery fires, the gates move in their turn (closing: front gate, platform, loading gate;
# opening the other way round) and the light group is in another state on the way than at rest. At the end HANGAR_PLATFORMS with
# the number of failures, which is the exit code.
param([int]$Port = 8771, [int]$Platform = -1, [int]$TimeoutS = 120)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot\SCRpc.psm1" -Force
Set-SCRpcPort $Port
function C([string]$Cmd) { @((Invoke-SC /console @{ cmd = $Cmd }).lines) }
$script:Failures = 0

function Read-Platforms([string]$Index = '') {
    foreach ($line in C "sc.Platform.Where $Index") {
        if ($line -notmatch 'PLATFORM_WHERE index=(\d+) moving=(\d) open=(\d) platform=(\d+) loading_gate=(-?\d+) front_gate=(-?\d+) gate_open=(\d),(\d) light=(\S+) owner=(\S+) z=(\S+) feet_over=(\S+) on_it=(\d) floor=(\d) recover=(\d+)') { continue }
        [pscustomobject]@{ Index = [int]$Matches[1]; Moving = $Matches[2] -eq '1'; Open = $Matches[3] -eq '1'; HasLoading = $Matches[5] -ne '-1'; HasFront = $Matches[6] -ne '-1'
            Loading = $Matches[7]; Front = $Matches[8]; Light = $Matches[9]; Owner = $Matches[10]; Z = [double]$Matches[11]; Feet = [double]$Matches[12]
            OnIt = $Matches[13] -eq '1'; Recover = [int]$Matches[15]; T = $clock.Elapsed.TotalSeconds }
    }
}
function Move-Platform($P, [string]$Verb) {
    # Order it and sample until it rests: the state before the order first.
    $samples = @(Read-Platforms $P.Index)
    [void](C "sc.Doors.Play $($P.Owner) $Verb")
    $end = $clock.Elapsed.TotalSeconds + $TimeoutS
    do { $s = Read-Platforms $P.Index; $samples += $s } while ($s.Moving -and $s.T -lt $end)
    $samples
}
function Test-Ride($P, [string]$Verb) {
    $s = Move-Platform $P $Verb
    $feet = $s.Feet | Measure-Object -Minimum -Maximum
    $spread = $feet.Maximum - $feet.Minimum
    $off = @($s | Where-Object { -not $_.OnIt }).Count
    # When the platform started and stopped, and when each gate got its order.
    $start = $stop = $loading = $front = -1
    for ($i = 1; $i -lt $s.Count; $i++) {
        if ([math]::Abs($s[$i].Z - $s[$i - 1].Z) -gt 0.05) { if ($start -lt 0) { $start = $i }; $stop = $i }
        if ($s[$i].Loading -ne $s[$i - 1].Loading) { $loading = $i }
        if ($s[$i].Front -ne $s[$i - 1].Front) { $front = $i }
    }
    $first, $last = if ($Verb -eq 'close') { $front, $loading } else { $loading, $front }
    $hasFirst, $hasLast = if ($Verb -eq 'close') { $P.HasFront, $P.HasLoading } else { $P.HasLoading, $P.HasFront }
    $order = $start -gt 0 -and (-not $hasFirst -or ($first -gt 0 -and $first -lt $start)) -and (-not $hasLast -or $last -ge $stop)
    $way = @($s | Where-Object Moving | ForEach-Object Light | Sort-Object -Unique)
    $light = $s[-1].Light -eq '-' -or ($way.Count -eq 1 -and $way[0] -ne $s[-1].Light)
    $recovered = $s[-1].Recover - $s[0].Recover
    $ok = -not $s[-1].Moving -and $spread -le 1 -and -not $off -and -not $recovered -and $order -and $light
    if (-not $ok) { $script:Failures++ }
    Write-Host ('PLATFORM_RIDE index={0} owner={1} order={2} samples={3} seconds={4:F1} travel={5:F0}cm feet={6:F2}..{7:F2} off={8} recovered={9} gates_in_turn={10} light={11}->{12} ok={13}' -f
        $P.Index, $P.Owner, $Verb, $s.Count, ($s[-1].T - $s[0].T), ($s[-1].Z - $s[0].Z), $feet.Minimum, $feet.Maximum, $off, $recovered, [int]$order, ($way -join '+'), $s[-1].Light, [int]$ok)
}

$clock = [Diagnostics.Stopwatch]::StartNew()
$all = @(Read-Platforms)
if (-not $all.Count) { Write-Host 'HANGAR_PLATFORMS platforms=0 failures=1 (the loaded place has no loading platform)'; exit 1 }
foreach ($p in $all) {
    if ($Platform -ge 0 -and $p.Index -ne $Platform) { continue }
    [void](Move-Platform $p 'open') # raised, its front gate open: a hangar can load with the platform up and the gate closed
    foreach ($at in '0.5 0.5', '-0.5 0.5', '0.5 -0.5', '-0.5 -0.5', '0 0') {
        [void](C "sc.Platform.Stand $($p.Index) $at"); Start-Sleep 1
        if ((Read-Platforms $p.Index).OnIt) { break }
    }
    Test-Ride $p 'close'
    Test-Ride $p 'open'
}
Write-Host "HANGAR_PLATFORMS platforms=$($all.Count) failures=$script:Failures"
exit $script:Failures
