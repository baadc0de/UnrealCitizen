# WP-N1b, Lifetime gate in the running game (-game, the editor target, or a package with -Exe): -Cycles
# rounds of a session restart (/sim/restart: stop, destroy joining the workers, create) and a map travel there and back
# (the session is the game instance's: the same epoch after travel), each checked for one live session, its two workers,
# no torn view or terminal error; thread count and memory high-water per round. Then /quit: the process must exit with 0
# and its log must close every session it opened. Writes <OutDir>/lifetime.json; exit 1 when a check fails.
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-lifetime.ps1 [-Cycles 10]
# The packaged half: -Exe <package>\Windows\UnrealCitizen.exe [-ExeArgs '-Scenario=c2_hangar'] starts a packaged
# Development game (it has the RPC harness) instead of the editor target, and reads its log from the package's
# Saved\Logs. The package cooks only /Game/Maps/Viewer and its scenario levels, so -TravelMap defaults to -HomeMap there
# (a travel to the same map: a new world, proven by its id); pass another map only if the package cooked it.
param([int]$Port = 8770, [int]$Cycles = 10, [string]$OutDir = '', [string]$TravelMap = '/Game/Maps/Presets/Viewer_Space', [string]$HomeMap = '/Game/Maps/Viewer',
      [switch]$NoRestart, # the travel-only control: the same travels with one session throughout
      [string]$Exe = '', [string]$ExeArgs = '',
      [switch]$TravelDuringLoad, # first travel while a ship is still loading (the scenario's at start, or -LoadEntity's)
      [string]$LoadEntity = '', # with -TravelDuringLoad: start this load over /load, e.g. CRUS_Starlifter_C2
      [switch]$NoGrants) # run with -UCNoGrants: one session per game instance; otherwise the grant session must be open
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
    if (-not $PSBoundParameters.ContainsKey('TravelMap')) { $TravelMap = $HomeMap }
    # The package keeps its logs under <package>\Windows\UnrealCitizen\Saved\Logs (beside the bootstrap executable).
    $logDir = Join-Path (Split-Path $Exe) 'UnrealCitizen\Saved\Logs'
    Remove-Item (Join-Path $logDir $logName) -ErrorAction SilentlyContinue
    $argv = @('-windowed', '-resx=1920', '-resy=1080', '-nosplash', "-SCRpc=$Port", "-log=$logName") + ($ExeArgs -split ' ' | Where-Object { $_ })
    if ($NoGrants) { $argv += '-UCNoGrants' }
    $p = Start-Process -FilePath $Exe -ArgumentList $argv -PassThru -WindowStyle Minimized
    $deadline = (Get-Date).AddSeconds(300)
    $up = $false
    while (-not $up -and (Get-Date) -lt $deadline) {
        if ($p.HasExited) { throw "packaged game exited during start (code $($p.ExitCode))" }
        try { $up = (Invoke-RestMethod -Uri "http://127.0.0.1:$Port/health" -TimeoutSec 15).ok } catch { Start-Sleep -Milliseconds 500 }
    }
    if (-not $up) { throw "packaged game did not answer /health within 300 s" }
} else {
    $p = Start-SCViewer -Game -Log $logName -Extra ($ExeArgs + $(if ($NoGrants) { ' -UCNoGrants' } else { '' }))
}
$rounds = @(); $fail = @()
# Since WP-N5b a game instance also holds its grant session (UUCGrantSubsystem): two live sessions and four ucsim
# workers per instance; the grant session is not restarted by /sim/restart. It must be open unless -NoGrants asked for
# a run without it.
$grants = $null
try { $grants = Invoke-SC /grants/state } catch { }
$grantOpen = [bool]($grants -and $grants.open)
if (-not $NoGrants -and -not $grantOpen) { $fail += "the grant session is not open (/grants/state: $(if ($grants) { $grants | ConvertTo-Json -Compress -Depth 2 } else { 'no answer' }))" }
if ($NoGrants -and $grantOpen) { $fail += 'the grant session is open although -UCNoGrants was passed' }
$perInstance = if ($NoGrants) { 1 } else { 2 }
"sessions per game instance: $perInstance (grant session open: $grantOpen)"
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
    # Proof of the travel: the state record's world is the target map under a new id (a travel to the same map
    # included; the id carries the object's serial number, never reused), then the session publishes again in the new
    # world. A refused command, a map that does not load (an uncooked one in a package) or a timeout fails the run.
    $before = (Invoke-SC /state).world.id
    $c = Invoke-SC /console @{ cmd = "open $map" }
    if (-not $c.ok -or -not $c.handled) { $script:fail += "travel to ${map}: the console did not take the command"; return (Invoke-SC /sim/state) }
    $deadline = (Get-Date).AddSeconds(120); $w = $null; $s = $null
    do {
        Start-Sleep -Milliseconds 500
        try { $w = (Invoke-SC /state -TimeoutSec 30).world; $s = Invoke-SC /sim/state -TimeoutSec 30 } catch { $s = $null }
    } while ((Get-Date) -lt $deadline -and -not ($w -and $w.id -ne $before -and $w.map -eq $map -and $s -and $s.tick -gt 0))
    if (-not $w -or $w.id -eq $before -or $w.map -ne $map) { $script:fail += "travel to ${map}: not in a new world of that map within 120 s (before $before, now $($w.map) $($w.id))" }
    $script:travels++
    Start-Sleep -Seconds 1
    Invoke-SC /sim/state
}
$travels = 0
try {
    Start-Sleep -Seconds 1
    if ($TravelDuringLoad) {
        # A travel while the scenario's ship is still loading into the world (WP-N0 Phase 0 close): the load ends as
        # cancelled and the process, its sessions and the next world stay sound.
        # Any phase of a load in progress (fetching from the archive, parsing or building into the world): the world's
        # cleanup cancels each.
        $loading = @('Exporting', 'Parsing', 'Importing')
        # -LoadEntity starts a load of its own (/load): in the editor the scenario's prepared ship is in place before the
        # first poll, so its start-up load cannot be caught.
        if ($LoadEntity) {
            $l = Invoke-SC /load @{ entity = $LoadEntity }
            if (-not $l.ok) { $fail += "travel during load: /load $LoadEntity refused ($($l | ConvertTo-Json -Compress))" }
        }
        $deadline = (Get-Date).AddSeconds(120); $phase = ''
        do { Start-Sleep -Milliseconds 20; try { $phase = (Invoke-SC /state -TimeoutSec 10).load.phase } catch { $phase = '' } } while ((Get-Date) -lt $deadline -and $loading -notcontains $phase)
        if ($loading -notcontains $phase) { $fail += "travel during load: the ship never started loading (phase '$phase')" }
        else {
            $mid = Travel $HomeMap
            $fail += Check $mid 'travel during load'
            $after = (Invoke-SC /state).load.phase
            if ($after -ne 'Cancelled') { $fail += "travel during load: load phase '$after' (expected Cancelled)" }
            "travel during load: from phase $phase to $after, live_sessions=$($mid.process.live_sessions) ucsim=$($mid.process.ucsim_threads)"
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
if (-not $NoGrants -and ($grantOpened -ne 1 -or $grantClosed -ne 1)) { $fail += "grant sessions opened=$grantOpened closed=$grantClosed (expected 1)" }
# Nothing left at exit: the last sim session closes with no live session and no worker, or with only the grant session
# left, which then closes after it.
$lastText = "$last"
$grantAfter = $last -and ([regex]::Match($text.Substring($last.Index), 'UCGRANT_SESSION closed ')).Success
$zero = $lastText -match 'live_sessions=0 ' -and $lastText -match 'ucsim_threads=0'
$grantLeft = -not $NoGrants -and $lastText -match 'live_sessions=1 ' -and $lastText -match 'ucsim_threads=2' -and $grantAfter
if (-not ($zero -or $grantLeft)) { $fail += "at exit: $lastText" }
$report = [ordered]@{ cycles = $Cycles; travels = $travels; rounds = $rounds; quit = $stop; sessions_opened = $opened; sessions_closed = $closed; last_close = $lastText
                      grant_sessions_opened = $grantOpened; grant_sessions_closed = $grantClosed; checks = if ($fail) { $fail } else { @('pass') } }
$report | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\lifetime.json"
"quit: $stop; sessions opened=$opened closed=$closed; last: $last"
if ($fail) { $fail | ForEach-Object { "FAIL $_" }; exit 1 }
"PASS lifetime ($OutDir)"
