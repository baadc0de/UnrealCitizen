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
      [switch]$TravelDuringLoad, # first travel while a ship is still loading (needs -LoadEntity, or a load already running)
      [string]$LoadEntity = '', # with -TravelDuringLoad: start this load over /load, e.g. CRUS_Starlifter_C2
      [switch]$NoGrants) # run with -UCNoGrants: one session per game instance; otherwise the grant session must be open
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
Set-SCRpcPort $Port
if (-not $OutDir) { $OutDir = "$root\out\n1b\lifetime-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# Resolved as PowerShell does (relative, drive-relative or absolute, against the current location), not the process's.
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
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
# WP-F9 §2.2: a game instance holds one session (UUCSimSubsystem), bound to the process registrar; the grant arbiter
# submits through it and opens none of its own: one live session and two ucsim workers per instance, with and without
# -UCNoGrants (then unbound, and the grant arbiter is not open).
$grants = $null
try { $grants = Invoke-SC /grants/state } catch { }
$grantOpen = [bool]($grants -and $grants.open)
if (-not $NoGrants -and -not $grantOpen) { $fail += "the grant session is not open (/grants/state: $(if ($grants) { $grants | ConvertTo-Json -Compress -Depth 2 } else { 'no answer' }))" }
if ($NoGrants -and $grantOpen) { $fail += 'the grant session is open although -UCNoGrants was passed' }
$perInstance = 1
$simState = $null
try { $simState = Invoke-SC /sim/state } catch { }
if ($NoGrants -and $simState -and $simState.attachment -ne 'unbound') { $fail += "under -UCNoGrants the session is $($simState.attachment), not unbound" }
if (-not $NoGrants -and $simState -and $simState.attachment -eq 'unbound') { $fail += 'the session is unbound although grants run' }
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
function Answered($o, [string[]]$fields) {
    if (-not $o -or $o.ok -eq $false) { return $false }
    foreach ($n in $fields) { if ($null -eq $o.$n) { return $false } }
    $true
}
function Travel([string]$map) {
    # Proof of the travel: the state record's world is the target map under a new id (a travel to the same map
    # included; the id carries the object's serial number, never reused), then the session publishes again in the new
    # world. A refused command, a map that does not load (an uncooked one in a package) or a timeout fails the run.
    # Every sample must be a real answer: Invoke-SC returns {ok: false} on a transport error, whose missing fields would
    # read as null or 0 and could satisfy a comparison.
    $st = Invoke-SC /state
    if (-not (Answered $st 'world') -or -not $st.world.id) { $script:fail += "travel to ${map}: no world id before the travel"; return (Invoke-SC /sim/state) }
    $before = $st.world.id
    $c = Invoke-SC /console @{ cmd = "open $map" }
    if (-not $c.ok -or -not $c.handled) { $script:fail += "travel to ${map}: the console did not take the command"; return (Invoke-SC /sim/state) }
    # Then the session must publish in that world: the game reads publications from the world's tick, so the publication
    # serial (and the tick) must advance past their values when the new world was first seen.
    $deadline = (Get-Date).AddSeconds(120); $w = $null; $s = $null; $arrived = $null; $published = $false
    do {
        Start-Sleep -Milliseconds 500
        try { $st = Invoke-SC /state -TimeoutSec 30; $s = Invoke-SC /sim/state -TimeoutSec 30 } catch { $st = $null; $s = $null }
        $w = if (Answered $st 'world') { $st.world } else { $null }
        if (-not (Answered $s 'serial', 'tick')) { $s = $null }
        $inNew = $w -and $w.id -ne $before -and $w.map -eq $map
        if ($inNew -and $s -and -not $arrived) { $arrived = $s }
        elseif ($inNew -and $s -and $arrived) { $published = [uint64]$s.serial -gt [uint64]$arrived.serial -and [uint64]$s.tick -gt [uint64]$arrived.tick }
    } while ((Get-Date) -lt $deadline -and -not $published)
    if (-not $arrived) { $script:fail += "travel to ${map}: not in a new world of that map within 120 s (before $before, now $($w.map) $($w.id))" }
    elseif (-not $published) { $script:fail += "travel to ${map}: the session did not publish in the new world within 120 s (serial $($arrived.serial) -> $($s.serial), tick $($arrived.tick) -> $($s.tick))" }
    $script:travels++
    Start-Sleep -Seconds 1
    Invoke-SC /sim/state
}
$travels = 0
try {
    Start-Sleep -Seconds 1
    # A scenario run first proves the scenario loaded (its ship and its hangar): a game that starts without them must not
    # pass (the Phase 0 close once cancelled start-up requests at the engine's placeholder world, and nothing noticed).
    $scenario = [regex]::Match($ExeArgs, '-Scenario=(\S+)').Groups[1].Value
    if ($scenario) {
        # Running: the ship, the hangar and the prepared cargo are in (UCScenarioSubsystem).
        $deadline = (Get-Date).AddSeconds(300); $st = $null
        $ready = { $st -and (Answered $st 'load', 'scenario') -and $st.scenario.state -eq 'running' -and $st.load.phase -eq 'Succeeded' -and $st.load.environment_ready }
        do { Start-Sleep -Milliseconds 500; try { $st = Invoke-SC /state -TimeoutSec 30 } catch { $st = $null } }
        while ((Get-Date) -lt $deadline -and -not (& $ready))
        if (-not (& $ready)) { $fail += "scenario ${scenario} did not run within 300 s (scenario: $($st.scenario | ConvertTo-Json -Compress); load: $($st.load | ConvertTo-Json -Compress))" }
        "scenario ${scenario}: $($st.scenario.state); ship $($st.load.entity) $($st.load.phase), hangar ready $($st.load.environment_ready)"
    }
    if ($TravelDuringLoad) {
        # A travel while the scenario's ship is still loading into the world (WP-N0 Phase 0 close): the load ends as
        # cancelled and the process, its sessions and the next world stay sound.
        # Any phase of a load in progress (fetching from the archive, parsing or building into the world): the world's
        # cleanup cancels each.
        $loading = @('Exporting', 'Parsing', 'Importing')
        # -LoadEntity starts a load of its own (/load), after the scenario's: the scenario's start-up load is over before
        # the harness answers, so it cannot be caught.
        if ($LoadEntity) {
            # Unloaded first: a load of the ship in the scene reuses it, with no load phase to travel in.
            Invoke-SC /unload | Out-Null
            Start-Sleep -Seconds 2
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
    $epochs = @{ ([string]$first.epoch) = $true } # a restart must not come back with the starting epoch either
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
# WP-F9 §2.2: the arbiter opens no session of its own; it binds to each of the instance's sessions (one per restart).
if (-not $NoGrants -and ($grantOpened -ne $expectOpened -or $grantClosed -ne $grantOpened)) {
    $fail += "grant bindings opened=$grantOpened closed=$grantClosed (expected ${expectOpened}: one per session)"
}
# Nothing left at exit: the last session to close (sim or grant; both log the process's counts after closing) reports no
# live session and no ucsim worker.
$lastAny = [regex]::Matches($text, '(UCSIM|UCGRANT)_SESSION closed [^\r\n]*') | Select-Object -Last 1
$lastText = "$lastAny"
# threads=0 is a failed thread snapshot (the process has at least the game thread), not proof: it fails too.
if (-not ($lastText -match 'live_sessions=0( |$)' -and $lastText -match 'ucsim_threads=0( |$)' -and $lastText -match ' threads=[1-9]')) { $fail += "at exit: $(if ($lastText) { $lastText } else { 'no session closed' })" }
$report = [ordered]@{ cycles = $Cycles; travels = $travels; rounds = $rounds; quit = $stop; sessions_opened = $opened; sessions_closed = $closed; last_close = $lastText
                      grant_sessions_opened = $grantOpened; grant_sessions_closed = $grantClosed; checks = if ($fail) { $fail } else { @('pass') } }
$report | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\lifetime.json"
"quit: $stop; sessions opened=$opened closed=$closed; last: $last"
if ($fail) { $fail | ForEach-Object { "FAIL $_" }; exit 1 }
"PASS lifetime ($OutDir)"
