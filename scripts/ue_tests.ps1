# Change-aware Unreal automation tests (AGENTS.md "Testing"): runs only the automation groups whose test files are, or
# include, the C++ files changed since a base, in one editor process (-nullrhi). From the repository root.
#
#   powershell -ExecutionPolicy Bypass -File scripts/ue_tests.ps1                    # groups touched since origin/main
#   powershell -ExecutionPolicy Bypass -File scripts/ue_tests.ps1 -Base HEAD         # uncommitted changes only
#   powershell -ExecutionPolicy Bypass -File scripts/ue_tests.ps1 -Filter 'SCBridge.Scenario+UnrealCitizen.Sim'
#   powershell -ExecutionPolicy Bypass -File scripts/ue_tests.ps1 -DryRun            # print the groups and the command
#   -Project viewer   the viewer project (default: the game, UnrealCitizen.uproject; it carries every plugin's tests)
#   -Extra '-UCDeepScenario=phase1_clearance -SimPackCli=<exe>'   further editor switches (split on spaces)
#
# A group is a test name's first three segments (`SCBridge.Scenario.PreparedStart` for
# `SCBridge.Scenario.PreparedStart.Seated`); RunTests matches it as a prefix. A test file is selected when it is a changed
# file, or includes a changed header, or is in the same directory as a changed .cpp and names its stem (`SCSeatRuntime`).
# The editor must be built first (Build.bat ... -WaitMutex; one UE build at a time). The run writes
# out/ue-tests/<stamp>/editor.log and fails on any test result other than Success or on a non-zero editor exit.
param(
    [string]$Base = 'origin/main',
    [string]$Filter = '',
    [ValidateSet('game', 'viewer')][string]$Project = 'game',
    [string]$Extra = '',
    [switch]$DryRun,
    [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-5.9-src' })
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
$sourceDirs = @('plugins', 'game/Source', 'viewer/Source')

if (-not $Filter) {
    $mergeBase = (git -C $root merge-base $Base HEAD).Trim()
    $changed = @(git -C $root diff --name-only $mergeBase) + @(git -C $root ls-files --others --exclude-standard)
    $all = @($changed | Where-Object { $_ } | Sort-Object -Unique)
    $changed = @($all | Where-Object { $_ -match '\.(cpp|h)$' -and $_ -match '^(plugins|game/Source|viewer/Source)/' })
    $groups = @{}
    # Rust the editor loads: the rules in ucsim.dll (staged by game/scripts/build_ucsim.ps1), the pack writer prep runs,
    # the archive library behind the importer (scripts/build_ffi.ps1).
    $rustGroups = [ordered]@{
        '^crates/(ucsim|uc-rules|uc-core|uc-pack|uc-protocol)/' = @('UnrealCitizen.Sim', 'UnrealCitizen.Grants')
        '^crates/(scviewer-core|scviewer-cli|uc-pack|uc-rules)/' = @('UnrealCitizen.Prepare', 'SCBridge.Scenario')
        '^crates/scbridge-ffi/' = @('SCBridge.Import', 'SCBridge.Archive', 'SCBridge.Reader')
    }
    foreach ($f in $all) { foreach ($k in $rustGroups.Keys) { if ($f -match $k) { $rustGroups[$k] | ForEach-Object { $groups[$_] = $true } } } }
    if ($groups.Count) { Write-Host "Rust the editor loads changed: $(($groups.Keys | Sort-Object) -join ', ') (rebuild ucsim.dll / the FFI first)" }
    if (-not $changed -and -not $groups.Count) { Write-Host "no C++ changed since $Base ($mergeBase): nothing to run (use -Filter)"; exit 0 }
    $testFiles = foreach ($d in $sourceDirs) {
        $p = Join-Path $root $d
        if (Test-Path $p) { Get-ChildItem -Path $p -Recurse -Filter *.cpp -File | Where-Object { $_.FullName -notmatch '\\(Intermediate|Binaries|ThirdParty)\\' } }
    }
    $testFiles = @($testFiles | Where-Object { Select-String -Path $_.FullName -Pattern 'AUTOMATION_TEST' -Quiet })
    foreach ($t in $testFiles) {
        $rel = $t.FullName.Substring($root.Length + 1).Replace('\', '/')
        $text = Get-Content $t.FullName -Raw
        $hit = $false
        foreach ($c in $changed) {
            $leaf = Split-Path $c -Leaf
            $stem = [System.IO.Path]::GetFileNameWithoutExtension($c)
            if ($rel -eq $c) { $hit = $true; break }
            if ($c -like '*.h' -and $text -match ('#include\s+"([^"]*/)?' + [regex]::Escape($leaf) + '"')) { $hit = $true; break }
            if ($c -like '*.cpp' -and (Split-Path $c -Parent) -eq (Split-Path $rel -Parent) -and $text -match ('\b' + [regex]::Escape($stem) + '\b')) { $hit = $true; break }
        }
        if (-not $hit) { continue }
        foreach ($m in [regex]::Matches($text, 'AUTOMATION_TEST\w*\(\s*\w+\s*,\s*"([^"]+)"')) {
            $parts = $m.Groups[1].Value.Split('.')
            $groups[($parts[0..([Math]::Min(2, $parts.Count - 1))] -join '.')] = $true
        }
    }
    if (-not $groups.Count) { Write-Host "changed C++ ($($changed.Count) files) has no automation test touching it: nothing to run (use -Filter)"; exit 0 }
    # A group that another selected group's prefix already covers is dropped (RunTests matches prefixes).
    $keys = @($groups.Keys | Sort-Object)
    $keys = @($keys | Where-Object { $k = $_; -not ($keys | Where-Object { $_ -ne $k -and $k.StartsWith("$_.") }) })
    $Filter = $keys -join '+'
    Write-Host "changed C++: $($changed.Count) files"
}
Write-Host "groups: $($Filter -replace '\+', ', ')"

$uproject = if ($Project -eq 'game') { "$root\game\UnrealCitizen.uproject" } else { "$root\viewer\SCViewer.uproject" }
$outDir = Join-Path $root ("out\ue-tests\" + (Get-Date -Format yyyyMMdd-HHmmss))
$log = Join-Path $outDir 'editor.log'
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$argv = @("`"$uproject`"", "-ExecCmds=`"Automation RunTests $Filter`"", '-TestExit="Automation Test Queue Empty"',
          '-unattended', '-nullrhi', '-nosplash', '-nopause', '-nosound', "-abslog=`"$log`"") + @($Extra -split ' ' | Where-Object { $_ })
Write-Host "$editor $($argv -join ' ')"
if ($DryRun) { exit 0 }
New-Item -ItemType Directory -Force $outDir | Out-Null
$start = Get-Date
Push-Location $root
try { $p = Start-Process -FilePath $editor -PassThru -NoNewWindow -Wait -ArgumentList $argv } finally { Pop-Location }
$text = Get-Content $log -Raw
$tests = @([regex]::Matches($text, 'Test Completed\. Result=\{(\w+)\} Name=\{([^}]+)\} Path=\{([^}]+)\}') | ForEach-Object {
    [pscustomobject]@{ Result = $_.Groups[1].Value; Test = $_.Groups[3].Value } })
$bad = @($tests | Where-Object Result -ne 'Success')
$bad | Format-Table -AutoSize | Out-Host
"exit=$($p.ExitCode) tests=$($tests.Count) failed=$($bad.Count) seconds=$([int]((Get-Date) - $start).TotalSeconds) log=$log"
if ($p.ExitCode -ne 0 -or $tests.Count -eq 0 -or $bad.Count) { 'FAIL'; exit 1 }
'PASS'
exit 0
