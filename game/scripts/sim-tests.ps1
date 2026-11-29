# WP-N1b / WP-N5b: the ucsim automation tests (UnrealCitizen.Sim.*, and UnrealCitizen.Grants.*: the arbiter and the Authority gate in PIE; ABI, live session, repeated sessions, read buffers, the corpus
# through the DLL, interpolation, and in PIE the tick order, the Lifetime gate's editor half and two clients) in the
# UnrealCitizen editor, -Runs times in fresh editor processes (an editor restart between runs). Each run must report every
# test green, close every session it opened, exit with 0 and leave no ucsim thread behind. Logs and the parsed summary
# go to <OutDir> (default out/n1b/tests-<stamp>). From the repository root (the archive cache follows the working directory).
#   powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 [-Runs 2] [-Filter UnrealCitizen.Sim]
#   WP-N5b scenario races: -Filter UnrealCitizen.Grants.PIE.Scenario -Extra -Scenario=c2_hangar
param([int]$Runs = 2, [string]$Filter = 'UnrealCitizen.Sim+UnrealCitizen.Grants+SCBridge.Automation', [string]$OutDir = '', [string]$Extra = '',
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-5.9-src' }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $OutDir) { $OutDir = "$root\out\n1b\tests-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $OutDir))
New-Item -ItemType Directory -Force $OutDir | Out-Null
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$summary = @()
$failed = $false
Push-Location $root
try {
    for ($run = 1; $run -le $Runs; $run++) {
        $log = "$OutDir\run$run.log"
        $start = Get-Date
        $argv = @(
            "`"$root\game\UnrealCitizen.uproject`"", "-ExecCmds=`"Automation RunTests $Filter`"", '-TestExit="Automation Test Queue Empty"',
            '-unattended', '-nullrhi', '-nosplash', '-nopause', '-nosound', "-abslog=`"$log`"") + @($Extra -split ' ' | Where-Object { $_ })
        $p = Start-Process -FilePath $editor -PassThru -NoNewWindow -Wait -ArgumentList $argv
        $text = Get-Content $log -Raw
        # An array even for one test (Windows PowerShell gives a single object no Count).
        $tests = @([regex]::Matches($text, 'Test Completed\. Result=\{(\w+)\} Name=\{([^}]+)\} Path=\{([^}]+)\}') | ForEach-Object {
            [pscustomobject]@{ Run = $run; Result = $_.Groups[1].Value; Test = $_.Groups[3].Value }
        })
        $opened = ([regex]::Matches($text, 'UCSIM_SESSION open ')).Count
        $closed = ([regex]::Matches($text, 'UCSIM_SESSION closed ')).Count
        $lifetime = [regex]::Matches($text, '(UCSIM_(LIFETIME|REPEAT|TICK|RESTART|BUSY)|UCGRANT_GATE) [^\r\n]*') | ForEach-Object { $_.Value }
        $ok = $p.ExitCode -eq 0 -and $tests.Count -gt 0 -and -not ($tests | Where-Object Result -ne 'Success') -and $opened -eq $closed
        if (-not $ok) { $failed = $true }
        $summary += [pscustomobject]@{
            run = $run; exit = $p.ExitCode; seconds = [int]((Get-Date) - $start).TotalSeconds; tests = $tests.Count
            failed = @($tests | Where-Object Result -ne 'Success' | ForEach-Object Test); sessions_opened = $opened; sessions_closed = $closed
            lifetime = @($lifetime); pass = $ok
        }
        $tests | Format-Table -AutoSize | Out-Host
        "run $run exit=$($p.ExitCode) tests=$($tests.Count) sessions opened=$opened closed=$closed"
        $lifetime | ForEach-Object { "  $_" }
    }
} finally { Pop-Location }
$summary | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\summary.json"
if ($failed) { "FAIL (see $OutDir)"; exit 1 }
"PASS $Runs runs ($OutDir)"
