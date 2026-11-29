# WP-N1b, Lifetime gate in the running game (-game, the editor target; the packaged half waits for packaging): -Cycles
# rounds of a session restart (/sim/restart: stop, destroy joining the workers, create) and a map travel there and back
# (the session is the game instance's: the same epoch after travel), each checked for one live session, its two workers,
# no torn view or terminal error; thread count and memory high-water per round. Then /quit: the process must exit with 0
# and its log must close every session it opened. Writes <OutDir>/lifetime.json; exit 1 when a check fails.
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-lifetime.ps1 [-Cycles 10]
param([int]$Port = 8770, [int]$Cycles = 10, [string]$OutDir = '', [string]$TravelMap = '/Game/Maps/Presets/Viewer_Space', [string]$HomeMap = '/Game/Maps/Viewer',
      [switch]$NoRestart) # the travel-only control: the same travels with one session throughout
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
Set-SCRpcPort $Port
if (-not $OutDir) { $OutDir = "$root\out\n1b\lifetime-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $OutDir))
New-Item -ItemType Directory -Force $OutDir | Out-Null
$logName = 'UCSimLifetime.log'
$p = Start-SCViewer -Game -Log $logName
$rounds = @(); $fail = @()
function Check($state, [string]$what, [uint64]$epoch = 0) {
    $f = @()
    if ($state.process.live_sessions -ne 1) { $f += "$what live_sessions=$($state.process.live_sessions)" }
    if ($state.process.ucsim_threads -ne 2) { $f += "$what ucsim_threads=$($state.process.ucsim_threads)" }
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
$log = Get-ChildItem "$root\game\Saved\Logs\$logName" -ErrorAction SilentlyContinue
$text = if ($log) { Get-Content $log.FullName -Raw } else { '' }
$opened = ([regex]::Matches($text, 'UCSIM_SESSION open ')).Count
$closed = ([regex]::Matches($text, 'UCSIM_SESSION closed ')).Count
$last = [regex]::Matches($text, 'UCSIM_SESSION closed [^\r\n]*') | Select-Object -Last 1
if ($stop -ne 'exit=0') { $fail += "quit: $stop" }
$expectOpened = if ($NoRestart) { 1 } else { $Cycles + 1 }
if ($opened -ne $closed -or $opened -ne $expectOpened) { $fail += "sessions opened=$opened closed=$closed (expected $expectOpened)" }
$report = [ordered]@{ cycles = $Cycles; rounds = $rounds; quit = $stop; sessions_opened = $opened; sessions_closed = $closed; last_close = "$last"; checks = if ($fail) { $fail } else { @('pass') } }
$report | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\lifetime.json"
"quit: $stop; sessions opened=$opened closed=$closed; last: $last"
if ($fail) { $fail | ForEach-Object { "FAIL $_" }; exit 1 }
"PASS lifetime ($OutDir)"
