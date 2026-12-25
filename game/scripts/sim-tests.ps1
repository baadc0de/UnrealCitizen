# WP-N1b / WP-N5b: the ucsim automation tests (UnrealCitizen.Sim.*, and UnrealCitizen.Grants.*: the arbiter and the Authority gate in PIE; ABI, live session, repeated sessions, read buffers, the corpus
# through the DLL, interpolation, and in PIE the tick order, the Lifetime gate's editor half and two clients) in the
# UnrealCitizen editor, -Runs times in fresh editor processes (an editor restart between runs). Each run must report every
# test green, close every session it opened, exit with 0 and leave no ucsim thread behind. Logs and the parsed summary
# go to <OutDir> (default out/n1b/tests-<stamp>). From the repository root (the archive cache follows the working directory).
#   powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 [-Runs 2] [-Filter UnrealCitizen.Sim]
#   WP-N5b scenario races: -Filter UnrealCitizen.Grants.PIE.Scenario -Extra -Scenario=c2_hangar
# -Extra is split on spaces (switches without spaces). -ExtraArgs takes one editor argument per element, kept whole: a value
# with spaces is quoted (-Key="C:\a b\c.json"), so paths with spaces survive (call the script in-process to pass an array:
# & game/scripts/sim-tests.ps1 -ExtraArgs @('-ScenarioRecord=C:\a b\c.json')).
param([int]$Runs = 2, [string]$Filter = 'UnrealCitizen.Sim+UnrealCitizen.Grants+SCBridge.Automation', [string]$OutDir = '', [string]$Extra = '',
      [string[]]$ExtraArgs = @(),
      # Per run: an editor still running after this many minutes is killed and the run fails (UE_EDITOR_TIMEOUT_MIN overrides).
      [double]$TimeoutMin = 45,
      # A dedicated gate's run: fail when a test exits early for a missing prerequisite (scripts/lib/prerequisite_exits.psd1)
      # instead of passing without checking. Without it such exits are listed, and an unknown one still fails.
      [switch]$RequireWitness,
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }))
$ErrorActionPreference = 'Stop'
# Format-EditorArg, Invoke-Editor (waits for the editor alone, with the time limit), Get-AutomationResults.
. "$PSScriptRoot\..\..\scripts\lib\editor.ps1"
$extraArgv = @($Extra -split ' ' | Where-Object { $_ }) + @($ExtraArgs | Where-Object { $_ } | ForEach-Object { Format-EditorArg $_ })
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (Test-Path -LiteralPath $Engine) { $Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath } # a relative one: from the caller's place, not from where this script goes
if (-not $OutDir) { $OutDir = "$root\out\n1b\tests-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# An absolute OutDir (the default among them) is taken as it is: Windows PowerShell 5.1's Join-Path would prefix it with
# the current directory, which GetFullPath refuses. A relative one is relative to the current directory.
if (-not [System.IO.Path]::IsPathRooted($OutDir)) { $OutDir = Join-Path (Get-Location).Path $OutDir }
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force $OutDir | Out-Null
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$summary = @()
$failed = $false
Push-Location $root
try {
    for ($run = 1; $run -le $Runs; $run++) {
        $log = "$OutDir\run$run.log"
        $argv = @(
            "`"$root\game\UnrealCitizen.uproject`"", "-ExecCmds=`"Automation RunTests $Filter`"", '-TestExit="Automation Test Queue Empty"',
            '-unattended', '-nullrhi', '-nosplash', '-nopause', '-nosound', "-abslog=`"$log`"") + $extraArgv
        $p = Invoke-Editor -Editor $editor -Arguments $argv -Log $log -TimeoutMin $TimeoutMin
        $text = $p.Text
        # An array even for one test (Windows PowerShell gives a single object no Count).
        $tests = @(Get-AutomationResults $text | ForEach-Object { [pscustomobject]@{ Run = $run; Result = $_.Result; Test = $_.Test } })
        $opened = ([regex]::Matches($text, 'UCSIM_SESSION open ')).Count
        $closed = ([regex]::Matches($text, 'UCSIM_SESSION closed ')).Count
        $lifetime = [regex]::Matches($text, '(UCSIM_(LIFETIME|REPEAT|TICK|RESTART|BUSY)|UCGRANT_GATE) [^\r\n]*') | ForEach-Object { $_.Value }
        # Early exits (scripts/lib/editor.ps1): a known one is listed with its gate, and fails the run under
        # -RequireWitness; one the table does not know always fails it.
        $pre = Get-PrerequisiteExits $text -Engine $Engine
        # Every requested group (the `+`-separated names of -Filter) and its results in THIS run: a group without one
        # (a test that is not loaded, or cannot run under -nullrhi) was not witnessed, whatever the others did.
        $silent = @($Filter.Split('+') | Where-Object { $g = $_; $g -and -not ($tests | Where-Object { $_.Test -eq $g -or $_.Test.StartsWith("$g.") -or $_.Test.StartsWith("$g ") }) })
        $ok = $p.ExitCode -eq 0 -and $tests.Count -gt 0 -and -not ($tests | Where-Object Result -ne 'Success') -and $opened -eq $closed -and
            -not $pre.Unknown.Count -and -not ($RequireWitness -and ($pre.Gates.Count -or $silent.Count))
        if (-not $ok) { $failed = $true }
        $summary += [pscustomobject]@{
            run = $run; exit = $p.ExitCode; timed_out = $p.TimedOut; seconds = $p.Seconds; tests = $tests.Count
            failed = @($tests | Where-Object Result -ne 'Success' | ForEach-Object Test); sessions_opened = $opened; sessions_closed = $closed
            lifetime = @($lifetime); prerequisite_exits = @($pre.Gates | ForEach-Object Message); unknown_prerequisite_exits = @($pre.Unknown); groups_without_result = @($silent); pass = $ok
        }
        $tests | Format-Table -AutoSize | Out-Host
        "run $run exit=$($p.ExitCode) timed_out=$($p.TimedOut) tests=$($tests.Count) sessions opened=$opened closed=$closed prerequisite_exits=$($pre.Gates.Count) unknown_prerequisite_exits=$($pre.Unknown.Count)"
        $pre.Gates | ForEach-Object { "  prerequisite exit$(if ($RequireWitness) { ' (FAILS: -RequireWitness)' }): $($_.Message)"; "      run: $($_.Run)" }
        $pre.Unknown | ForEach-Object { "  UNKNOWN prerequisite exit (FAILS; add it to scripts/lib/prerequisite_exits.psd1): $_" }
        $silent | ForEach-Object { "  requested group without a result$(if ($RequireWitness) { ' (FAILS: -RequireWitness)' }): $_" }
        $lifetime | ForEach-Object { "  $_" }
    }
} finally { Pop-Location }
$summary | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\summary.json"
if ($failed) { "FAIL (see $OutDir)"; exit 1 }
"PASS $Runs runs ($OutDir)"
exit 0
