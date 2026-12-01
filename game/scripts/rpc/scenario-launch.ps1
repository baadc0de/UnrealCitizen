# A prepared scenario launched in the game (UnrealCitizen -game with the RPC harness) until it runs: the RPC snapshot's
# scenario section (WP-F10 §5: environment_level, environments, bundle) checked against the scenario's record, the
# streamed environment and vehicle named, and a screenshot. Writes <OutDir>/state.json, launch.json and start.png.
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/scenario-launch.ps1 -Scenario phase1_route [-OutDir out/f10/launch]
# Holds out/locks/ue.lock (one UE build or game at a time) for the run.
param([string]$Scenario = 'phase1_route', [string]$OutDir = '', [int]$Port = 8770, [switch]$Visible, [string]$ExtraArgs = '', [int]$TimeoutSec = 1200)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
if (-not $OutDir) { $OutDir = "out\f10\launch-$Scenario-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = [System.IO.Path]::GetFullPath((Join-Path $root $OutDir))
New-Item -ItemType Directory -Force $OutDir | Out-Null
$record = Get-Content "$root\game\Content\SCPrepared\$Scenario.json" -Raw | ConvertFrom-Json
while ($true) { try { New-Item -ItemType Directory "$root\out\locks\ue.lock" -ErrorAction Stop | Out-Null; break } catch { Start-Sleep 20 } }
"scenario-launch.ps1 $Scenario (pid $PID)" | Out-File "$root\out\locks\ue.lock\owner" -Encoding ascii
$p = $null
$failures = @()
try {
    $t0 = Get-Date
    $p = Start-SCViewer -Game -Extra "-Scenario=$Scenario $ExtraArgs" -Port $Port -Log "F10_launch_$Scenario.log" -ShotDir $OutDir -Visible:$Visible
    $w = Invoke-SC /wait @{ until = 'scenario'; timeout_s = $TimeoutSec } -TimeoutSec ($TimeoutSec + 60)
    $seconds = [int]((Get-Date) - $t0).TotalSeconds
    $s = Invoke-SC /state
    $s | ConvertTo-Json -Depth 12 | Set-Content -Encoding utf8 "$OutDir\state.json"
    $sc = $s.scenario
    if (-not $sc -or $sc.state -ne 'running') { $failures += "the scenario is $($sc.state): $($sc.problem)" }
    # The snapshot names the record's levels: the start environment (the one loaded), every environment, the bundle.
    if ($sc.environment_level -ne $record.environment_level) { $failures += "environment_level $($sc.environment_level), the record's $($record.environment_level)" }
    $levels = @($record.environments | ForEach-Object { $_.level })
    if ((@($sc.environments) -join '|') -ne ($levels -join '|')) { $failures += "environments $(@($sc.environments) -join ', '), the record's $($levels -join ', ')" }
    $bundle = if ($record.bundle) { $record.bundle.digest } else { $null }
    if ($sc.bundle -ne $bundle) { $failures += "bundle $($sc.bundle), the record's $bundle" }
    if ($sc.vehicle_level -ne $record.vehicle_level) { $failures += "vehicle_level $($sc.vehicle_level), the record's $($record.vehicle_level)" }
    Start-Sleep -Seconds 10 # the first-person view and the lighting settle
    $shot = Invoke-SC /screenshot @{ name = 'start'; timeout_s = 120 } -TimeoutSec 180
    [ordered]@{
        scenario = $Scenario; state = $sc.state; seconds_to_state = $seconds; waited = $w; environment_level = $sc.environment_level
        environments = $sc.environments; bundle = $sc.bundle; vehicle_level = $sc.vehicle_level; vehicle = @($s.vehicles)[0].entity; screenshot = $shot.path; failures = $failures
    } | ConvertTo-Json -Depth 8 | Set-Content -Encoding utf8 "$OutDir\launch.json"
    "scenario=$Scenario state=$($sc.state) seconds=$seconds environment_level=$($sc.environment_level) environments=$(@($sc.environments).Count) bundle=$($sc.bundle) screenshot=$($shot.path)"
} finally {
    if ($p) { "viewer $(Stop-SCViewer $p)" }
    Remove-Item "$root\out\locks\ue.lock" -Recurse -Force -ErrorAction SilentlyContinue
}
if ($failures) { $failures | ForEach-Object { "FAIL $_" }; exit 1 }
"PASS ($OutDir)"
