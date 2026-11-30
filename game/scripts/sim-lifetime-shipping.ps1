# WP-N1b, the Shipping half of the Lifetime gate: a Shipping package has no RPC harness, so the check reads its log
# (a Shipping UnrealCitizen keeps one: UnrealCitizen.Target.cs). Each of -Rounds launches starts the packaged game on its
# scenario, waits until the scenario runs and both of the game instance's sessions (sim and grant) are open with the
# library loaded (code=ok) and the sim session has published, lets it run -HoldSec, then closes the game window as a
# player would (WM_CLOSE, no kill). The process must exit with 0, and its log must close every session it opened, the
# last close reporting no live session and no ucsim worker. Writes <OutDir>/lifetime-shipping.json; exit 1 when a check
# fails.
#   powershell -ExecutionPolicy Bypass -File game/scripts/sim-lifetime-shipping.ps1 `
#     -Exe out\win64\c2_hangar-shipping\Windows\UnrealCitizen.exe [-Scenario c2_hangar] [-Rounds 3] [-HoldSec 30]
param([Parameter(Mandatory = $true)][string]$Exe, [string]$Scenario = 'c2_hangar', [int]$Rounds = 3, [int]$HoldSec = 30,
      [int]$StartSec = 300, [int]$ExitSec = 120, [string]$OutDir = '')
$ErrorActionPreference = 'Stop'
if ($Rounds -lt 1) { throw "-Rounds must be at least 1 (got $Rounds): no launch is no evidence" }
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$Exe = (Resolve-Path $Exe).Path
if (-not $OutDir) { $OutDir = "$root\out\n1b\lifetime-shipping-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# Resolved as PowerShell does (relative, drive-relative or absolute, against the current location), not the process's.
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
New-Item -ItemType Directory -Force $OutDir | Out-Null
# The bootstrap (UnrealCitizen.exe) starts the game executable as its child and returns its exit code; the game's window
# belongs to the child.
$gameName = 'UnrealCitizen-Win64-Shipping'
if (-not (Test-Path (Join-Path (Split-Path $Exe) "UnrealCitizen\Binaries\Win64\$gameName.exe"))) { throw "$Exe is not a Shipping package (no $gameName.exe)" }
function Read-Log([string]$Path) {
    # The game holds the file open for writing: read it shared.
    if (-not (Test-Path $Path)) { return '' }
    $fs = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
    try { (New-Object IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Dispose() }
}
function Count([string]$Text, [string]$Pattern) { ([regex]::Matches($Text, $Pattern)).Count }
$results = @(); $fail = @()
for ($i = 1; $i -le $Rounds; $i++) {
    $log = Join-Path $OutDir "round$i.log"
    # Start-Process joins the arguments with spaces: quote the log path, which may contain them.
    $argv = @("-Scenario=$Scenario", '-windowed', '-resx=1920', '-resy=1080', '-nosplash', "-abslog=`"$log`"")
    $boot = Start-Process -FilePath $Exe -ArgumentList $argv -PassThru
    $f = @(); $game = $null; $text = ''
    $ready = $false
    $deadline = (Get-Date).AddSeconds($StartSec)
    while ((Get-Date) -lt $deadline) {
        if (-not $game) {
            $child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($boot.Id)" | Where-Object { $_.Name -eq "$gameName.exe" } | Select-Object -First 1
            if ($child) { $game = Get-Process -Id $child.ProcessId -ErrorAction SilentlyContinue }
        }
        if ($boot.HasExited) { break }
        $text = Read-Log $log
        if ($text -match "SCENARIO running id=$([regex]::Escape($Scenario)) " -and $text -match 'UCSIM_SESSION open [^\r\n]*code=ok ' -and
            $text -match 'UCSIM_SESSION first publication ' -and $text -match 'UCGRANT_SESSION open ' -and $game -and $game.MainWindowHandle -ne 0) { $ready = $true; break }
        Start-Sleep -Milliseconds 500
        if ($game) { $game.Refresh() }
    }
    if ($boot.HasExited) { $f += "round ${i}: the game exited during start (code $($boot.ExitCode))" }
    elseif (-not $ready) { $f += "round ${i}: not ready within $StartSec s (scenario running, sim session open code=ok and published, grant session open, a game window)" }
    $stop = 'not run'
    if (-not $boot.HasExited) {
        if ($ready) { Start-Sleep -Seconds $HoldSec }
        if ($game -and -not $game.HasExited) {
            $game.Refresh()
            [void]$game.CloseMainWindow()
            if ($game.WaitForExit($ExitSec * 1000) -and $boot.WaitForExit(30 * 1000)) { $stop = "exit=$($boot.ExitCode)" }
            else { $stop = 'killed'; if (-not $game.HasExited) { $game.Kill() }; if (-not $boot.HasExited) { $boot.Kill() } }
        } else { $stop = 'killed (no game window)'; $boot.Kill() }
    } else { $stop = "exit=$($boot.ExitCode) (during start)" }
    if ($stop -ne 'exit=0') { $f += "round ${i}: close $stop" }
    $text = Read-Log $log
    $simOpen = Count $text 'UCSIM_SESSION open [^\r\n]*code=ok '; $simClosed = Count $text 'UCSIM_SESSION closed '
    $grantOpen = Count $text 'UCGRANT_SESSION open '; $grantClosed = Count $text 'UCGRANT_SESSION closed '
    if ($simOpen -ne 1 -or $simClosed -ne 1) { $f += "round ${i}: sim sessions opened=$simOpen closed=$simClosed (expected 1)" }
    if ($grantOpen -ne 1 -or $grantClosed -ne 1) { $f += "round ${i}: grant sessions opened=$grantOpen closed=$grantClosed (expected 1)" }
    $simClose = "$([regex]::Matches($text, 'UCSIM_SESSION closed [^\r\n]*') | Select-Object -Last 1)"
    if ($simClose -notmatch ' torn=0 ') { $f += "round ${i}: torn view: $simClose" }
    $publications = [regex]::Match($simClose, 'publications=(\d+)').Groups[1].Value
    if (-not $publications -or [int64]$publications -le 0) { $f += "round ${i}: no publication at close: $simClose" }
    # Nothing left at exit: the last session to close logs the process's counts after closing. threads=0 is a failed
    # thread snapshot (the process has at least the game thread), not proof.
    $lastAny = "$([regex]::Matches($text, '(UCSIM|UCGRANT)_SESSION closed [^\r\n]*') | Select-Object -Last 1)"
    if (-not ($lastAny -match 'live_sessions=0( |$)' -and $lastAny -match 'ucsim_threads=0( |$)' -and $lastAny -match ' threads=[1-9]')) { $f += "round ${i}: at exit: $(if ($lastAny) { $lastAny } else { 'no session closed' })" }
    foreach ($bad in 'UCSIM_TERMINAL', 'UCSIM_DESTROY failed', 'UCGRANT_SESSION_FAILED', 'UCGRANT_SESSION open failed', 'UCGRANT_SESSION unavailable', 'UCGRANT_SESSION attach failed', 'Fatal error', 'Unhandled Exception') {
        if ($text -match [regex]::Escape($bad)) { $f += "round ${i}: log has '$bad'" }
    }
    # Any error the simulation's or the grants' log categories report (a terminal read, a failed destroy, a failed grant
    # session), named above or not, fails the round.
    $simErrors = [regex]::Matches($text, '(?m)Log(UCSim\w*|UCGrant): Error: [^\r\n]*')
    if ($simErrors.Count) { $f += "round ${i}: $($simErrors.Count) sim or grant error(s), first: $($simErrors[0].Value)" }
    $line = { param($p) "$([regex]::Matches($text, $p + '[^\r\n]*') | Select-Object -First 1)" -replace '^\[[^\]]*\]\[[^\]]*\]', '' }
    $results += [pscustomobject]@{ round = $i; close = $stop; sim_opened = $simOpen; sim_closed = $simClosed; grant_opened = $grantOpen; grant_closed = $grantClosed
                                   scenario = (& $line 'SCENARIO running '); sim_open = (& $line 'UCSIM_SESSION open '); sim_close = ($simClose -replace '^\[[^\]]*\]\[[^\]]*\]', '')
                                   last_close = ($lastAny -replace '^\[[^\]]*\]\[[^\]]*\]', ''); checks = if ($f) { $f } else { @('pass') } }
    "round $i close=$stop sim=$simOpen/$simClosed grant=$grantOpen/$grantClosed publications=$publications last: $($lastAny -replace '^\[[^\]]*\]\[[^\]]*\]', '')"
    $fail += $f
}
[ordered]@{ exe = $Exe; scenario = $Scenario; rounds = $results; checks = if ($fail) { $fail } else { @('pass') } } |
    ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\lifetime-shipping.json"
if ($fail) { $fail | ForEach-Object { "FAIL $_" }; exit 1 }
"PASS lifetime shipping ($OutDir)"
