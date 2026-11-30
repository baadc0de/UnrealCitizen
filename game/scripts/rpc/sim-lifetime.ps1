# WP-N1b, Lifetime gate in the running game (-game, the editor target; the packaged half waits for packaging): -Cycles
# rounds of a session restart (/sim/restart: stop, destroy joining the workers, create) and a map travel there and back
# (the session is the game instance's: the same epoch after travel), each checked for one live session, its two workers,
# no torn view or terminal error; thread count and memory high-water per round. Then /quit: the process must exit with 0
# and its log must close every session it opened. Writes <OutDir>/lifetime.json; exit 1 when a check fails.
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-lifetime.ps1 [-Cycles 10]
# The packaged half: -Exe <package>\Windows\UnrealCitizen.exe [-ExeArgs '-Scenario=c2_hangar'] starts a packaged
# Development game (it has the RPC harness) instead of the editor target, and reads its log from the package's
# Saved\Logs. Pass -TravelMap / -HomeMap maps the package cooked.
param([int]$Port = 8770, [int]$Cycles = 10, [string]$OutDir = '', [string]$TravelMap = '/Game/Maps/Presets/Viewer_Space', [string]$HomeMap = '/Game/Maps/Viewer',
      [switch]$NoRestart, # the travel-only control: the same travels with one session throughout
      [string]$Exe = '', [string]$ExeArgs = '',
      [switch]$TravelDuringLoad) # first travel while the scenario's ship is still loading (needs -Scenario in ExeArgs)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
Set-SCRpcPort $Port
if (-not $OutDir) { $OutDir = "$root\out\n1b\lifetime-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $OutDir))
New-Item -ItemType Directory -Force $OutDir | Out-Null
$logName = 'UCSimLifetime.log'
$logDir = "$root\game\Saved\Logs"
if ($Exe) {
    $Exe = (Resolve-Path $Exe).Path
    # The package keeps its logs under <package>\Windows\UnrealCitizen\Saved\Logs (beside the bootstrap executable).
    $logDir = Join-Path (Split-Path $Exe) 'UnrealCitizen\Saved\Logs'
    Remove-Item (Join-Path $logDir $logName) -ErrorAction SilentlyContinue
    $argv = @('-windowed', '-resx=1920', '-resy=1080', '-nosplash', "-SCRpc=$Port", "-log=$logName") + ($ExeArgs -split ' ' | Where-Object { $_ })
    $p = Start-Process -FilePath $Exe -ArgumentList $argv -PassThru -WindowStyle Minimized
    $deadline = (Get-Date).AddSeconds(300)
    $up = $false
    while (-not $up -and (Get-Date) -lt $deadline) {
        if ($p.HasExited) { throw "packaged game exited during start (code $($p.ExitCode))" }
        try { $up = (Invoke-RestMethod -Uri "http://127.0.0.1:$Port/health" -TimeoutSec 15).ok } catch { Start-Sleep -Milliseconds 500 }
    }
    if (-not $up) { throw "packaged game did not answer /health within 300 s" }
} else {
    $p = Start-SCViewer -Game -Log $logName -Extra $ExeArgs
}
$rounds = @(); $fail = @()
# Since WP-N5b a game instance also holds its grant session (UUCGrantSubsystem, unless -UCNoGrants): two live sessions
# and four ucsim workers per instance then; the grant session is not restarted by /sim/restart.
$grants = $null
try { $grants = Invoke-SC /grants/state } catch { }
$perInstance = if ($grants -and $grants.open) { 2 } else { 1 }
"sessions per game instance: $perInstance (grant session open: $([bool]($grants -and $grants.open)))"
function Check($state, [string]$what, [uint64]$epoch = 0) {
    $f = @()
    if ($state.process.live_sessions -ne $perInstance) { $f += "$what live_sessions=$($state.process.live_sessions)" }
    if ($state.process.ucsim_threads -ne 2 * $perInstance) { $f += "$what ucsim_threads=$($state.process.ucsim_threads)" }
    if ($state.torn -ne 0) { $f += "$what torn=$($state.torn)" }
    if ($state.terminal_error -ne 'ok') { $f += "$what terminal=$($state.terminal_error)" }
    if ($epoch -and [uint64]$state.epoch -ne $epoch) { $f += "$what epoch $($state.epoch) != $epoch" }
    $f
}
function Travel([string]$map) {
    Invoke-SC /console @{ cmd = "open $map" } | Out-Null
    $deadline = (Get-Date).AddSeconds(120)
    do { Start-Sleep -Milliseconds 500; try { $s = Invoke-SC /sim/state -TimeoutSec 30 } catch { $s = $null } } while ((Get-Date) -lt $deadline -and -not ($s -and $s.tick -gt 0))
    Start-Sleep -Seconds 1
    Invoke-SC /sim/state
}
try {
    Start-Sleep -Seconds 1
    if ($TravelDuringLoad) {
        # A travel while the scenario's ship is still loading into the world (WP-N0 Phase 0 close): the load ends as
        # cancelled and the process, its sessions and the next world stay sound.
        $deadline = (Get-Date).AddSeconds(120); $phase = ''
        do { Start-Sleep -Milliseconds 50; try { $phase = (Invoke-SC /state -TimeoutSec 10).load.phase } catch { $phase = '' } } while ((Get-Date) -lt $deadline -and $phase -ne 'Importing')
        if ($phase -ne 'Importing') { $fail += "travel during load: the ship never started loading (phase '$phase')" }
        else {
            $mid = Travel $HomeMap
            $fail += Check $mid 'travel during load'
            $after = (Invoke-SC /state).load.phase
            if ($after -ne 'Cancelled') { $fail += "travel during load: load phase '$after' (expected Cancelled)" }
            "travel during load: phase $after, live_sessions=$($mid.process.live_sessions) ucsim=$($mid.process.ucsim_threads)"
        }
    }
    $first = Invoke-SC /sim/state
    $fail += Check $first 'start'
    $epochs = @{}
    for ($i = 1; $i -le $Cycles; $i++) {
        if (-not $NoRestart) { $r = Invoke-SC /sim/restart }
        Start-Sleep -Milliseconds 500
        $s = Invoke-SC /sim/state
        if (-not $NoRestart -and $epochs.ContainsKey([string]$s.epoch)) { $fail += "round $i reused epoch $($s.epoch)" }
        $epochs[[string]$s.epoch] = $true
        $fail += Check $s "round $i restart"
        $away = Travel $TravelMap
        $fail += Check $away "round $i travel" ([uint64]$s.epoch)
        $back = Travel $HomeMap
        $fail += Check $back "round $i back" ([uint64]$s.epoch)
        $rounds += [pscustomobject]@{ round = $i; epoch = $s.epoch; tick = $back.tick; resyncs = $back.resyncs; torn = $back.torn
                                      threads = $back.process.threads; ucsim_threads = $back.process.ucsim_threads
                                      used_mb = [math]::Round($back.process.used_physical_mb, 1); peak_mb = [math]::Round($back.process.peak_used_physical_mb, 1) }
        "round $i epoch=$($s.epoch) tick=$($back.tick) threads=$($back.process.threads) ucsim=$($back.process.ucsim_threads) used=$([math]::Round($back.process.used_physical_mb)) MB peak=$([math]::Round($back.process.peak_used_physical_mb)) MB resyncs=$($back.resyncs)"
    }
} finally {
    $stop = Stop-SCViewer $p -GraceSec 120
}
$log = Get-ChildItem (Join-Path $logDir $logName) -ErrorAction SilentlyContinue
$text = if ($log) { Get-Content $log.FullName -Raw } else { '' }
$opened = ([regex]::Matches($text, 'UCSIM_SESSION open ')).Count
$closed = ([regex]::Matches($text, 'UCSIM_SESSION closed ')).Count
$last = [regex]::Matches($text, 'UCSIM_SESSION closed [^\r\n]*') | Select-Object -Last 1
if ($stop -ne 'exit=0') { $fail += "quit: $stop" }
$expectOpened = if ($NoRestart) { 1 } else { $Cycles + 1 }
if ($opened -ne $closed -or $opened -ne $expectOpened) { $fail += "sessions opened=$opened closed=$closed (expected $expectOpened)" }
$grantOpened = ([regex]::Matches($text, 'UCGRANT_SESSION open ')).Count
$grantClosed = ([regex]::Matches($text, 'UCGRANT_SESSION closed ')).Count
if ($perInstance -eq 2 -and ($grantOpened -ne 1 -or $grantClosed -ne 1)) { $fail += "grant sessions opened=$grantOpened closed=$grantClosed (expected 1)" }
$report = [ordered]@{ cycles = $Cycles; rounds = $rounds; quit = $stop; sessions_opened = $opened; sessions_closed = $closed; last_close = "$last"
                      grant_sessions_opened = $grantOpened; grant_sessions_closed = $grantClosed; checks = if ($fail) { $fail } else { @('pass') } }
$report | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\lifetime.json"
"quit: $stop; sessions opened=$opened closed=$closed; last: $last"
if ($fail) { $fail | ForEach-Object { "FAIL $_" }; exit 1 }
"PASS lifetime ($OutDir)"
