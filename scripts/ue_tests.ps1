# Change-aware Unreal automation tests (AGENTS.md "Testing: the fast loop"): runs, in one editor process (-nullrhi),
# the automation tests a change since a base can affect. From the repository root.
#
#   powershell -ExecutionPolicy Bypass -File scripts/ue_tests.ps1           # the gate: modules a change reaches
#   ... -Fast                                        # iteration: test files a changed file reaches through includes
#   ... -Base HEAD                                   # uncommitted changes only
#   ... -Filter 'SCBridge.Scenario+UnrealCitizen.Sim'   # explicit groups (RunTests prefixes)
#   ... -DryRun -Why                                 # print the selection, the reasons, the rebuilds and the command
#   ... -Project viewer                              # the viewer project (default: the game; SCViewer's tests run here)
#   ... -Extra '-UCDeepScenario=phase1_clearance'    # further editor switches, split on spaces
#   & scripts/ue_tests.ps1 -ExtraArgs @('-SimPackCli=C:\a b\scviewer.exe')   # in-process: one argument per element, kept whole
#   ... -AllowSkips                                  # accept tests that exit early for a missing prerequisite
#   ... -NoRebuild                                   # skip the rebuilds (you just built)
#
# Selection (the default, for gates). Modules are the *.Build.cs under plugins/, game/Source/, viewer/Source/; a module
# depends on another its rules name. A changed file inside a module selects it; a Rust crate the editor loads selects
# its external module through the workspace graph (scripts/lib/affected.ps1: ucsim -> UcSimLib, scbridge-ffi ->
# SCBridgeLib, the pack writer scviewer-cli -> UnrealCitizenEditor, whose prep tests run it), and so does the corpus
# UcSimLib stages. Every module depending on a selected one, transitively, is selected too, and every automation test
# in a selected module runs. Anything else under game/, plugins/ or viewer/ (assets, Config, *.Target.cs, project and
# plugin descriptors, resources) and any workspace-wide Rust change selects every test.
# -Fast instead follows includes from the changed C++ to test files (a .cpp also seeds its own header and every project
# header it includes): quicker, and it can miss a test that reaches the change through another implementation file.
#
# Result. Fails on a non-zero editor exit, on any result other than Success, on a selected test that did not run, and
# on a test that exits early for a missing prerequisite ("<TAG> skipped", "Supply -<switch>", "start the editor with"):
# it passed without checking, so run its dedicated gate with its prerequisites (scripts/contact_gate.ps1, ...), or pass
# -AllowSkips. Tests that cannot run in this session (NonNullRHI under -nullrhi; another project's module) are listed as
# outstanding gates. The log is out/ue-tests/<stamp>/editor.log.
#
# Freshness. Before the run it checks the staged C headers against the Rust ABI (build_ucsim.ps1 / build_ffi.ps1
# -CheckHeader: drift fails, never repaired here), then rebuilds what the change can make stale: ucsim.dll, scbridge.dll,
# the pack writer (into <root>/target, where the prep tests look), and always the editor target (Build.bat -WaitMutex,
# incremental; it also restages the corpus). One cargo build and one UE build at a time (AGENTS.md).
param(
    [string]$Base = 'origin/main',
    [string]$Filter = '',
    [ValidateSet('game', 'viewer')][string]$Project = 'game',
    [string]$Extra = '',
    [string[]]$ExtraArgs = @(),
    [switch]$Fast,
    [switch]$DryRun,
    [switch]$Why,
    [switch]$AllowSkips,
    [switch]$NoRebuild,
    [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-5.9-src' })
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
. "$PSScriptRoot\lib\affected.ps1"

# One editor argument per element: Start-Process joins its argument list with spaces and quotes nothing.
function Format-EditorArg([string]$Arg) {
    if ($Arg -match '"') { throw "an editor argument with a double quote cannot be passed whole: $Arg" }
    if ($Arg -notmatch '\s') { return $Arg }
    if ($Arg -match '^(-[^=\s]+=)(.*)$') { return "$($Matches[1])`"$($Matches[2])`"" }
    return "`"$Arg`""
}
function Get-Rel([string]$Full) { $Full.Substring($root.Length + 1).Replace('\', '/') }

$a = Get-AffectedCrates -Root $root -Base $Base
$rustModule = [ordered]@{ 'ucsim' = 'UcSimLib'; 'scbridge-ffi' = 'SCBridgeLib'; 'scviewer-cli' = 'UnrealCitizenEditor' }
$rebuild = @{}
foreach ($k in $rustModule.Keys) { if ($a.All -or ($a.Packages -contains $k)) { $rebuild[$k] = $true } }
$stagedCorpus = @($a.Files | Where-Object { $_ -match '^crates/uc-conformance/corpus/' })
if ($stagedCorpus) { $rebuild['ucsim'] = $true }

# Modules, their rules' dependencies on each other, and their automation tests (full name, flags).
$modules = [ordered]@{}
foreach ($d in @('plugins', 'game/Source', 'viewer/Source')) {
    $p = Join-Path $root $d
    if (-not (Test-Path $p)) { continue }
    foreach ($b in Get-ChildItem -Path $p -Recurse -File -Filter *.Build.cs | Where-Object { $_.FullName -notmatch '\\(Intermediate|Binaries)\\' }) {
        $modules[$b.Name -replace '\.Build\.cs$', ''] = @{ Dir = (Get-Rel $b.DirectoryName); Rules = (Get-Content $b.FullName -Raw); Tests = @() }
    }
}
$names = @($modules.Keys)
$dependents = @{}
foreach ($m in $names) {
    foreach ($dep in $names) {
        if ($dep -ne $m -and $modules[$m].Rules -match ('"' + [regex]::Escape($dep) + '"')) {
            if (-not $dependents[$dep]) { $dependents[$dep] = @() }
            $dependents[$dep] += $m
        }
    }
}
function Get-Module([string]$Rel) {
    $best = $null
    foreach ($m in $names) { $d = $modules[$m].Dir; if ($Rel.StartsWith("$d/") -and (-not $best -or $d.Length -gt $modules[$best].Dir.Length)) { $best = $m } }
    return $best
}
$sources = @{}
foreach ($m in $names) {
    foreach ($s in Get-ChildItem -Path (Join-Path $root $modules[$m].Dir) -Recurse -File -Include *.cpp, *.h, *.inl) {
        $rel = Get-Rel $s.FullName
        if ((Get-Module $rel) -ne $m) { continue }
        $text = Get-Content $s.FullName -Raw
        if ($null -eq $text) { $text = '' }
        $sources[$rel] = @{ Module = $m; Text = $text; Leaf = $s.Name
            Includes = @([regex]::Matches($text, '#\s*include\s+"([^"]+)"') | ForEach-Object { Split-Path $_.Groups[1].Value -Leaf }) }
        foreach ($t in [regex]::Matches($text, 'IMPLEMENT_\w*AUTOMATION_TEST\w*\(\s*\w+\s*,\s*"([^"]+)"\s*,([^)]*)\)')) {
            $modules[$m].Tests += [pscustomobject]@{ Name = $t.Groups[1].Value; Flags = $t.Groups[2].Value; File = $rel; Module = $m }
        }
    }
}

$selectedTests = @()
$everything = $false
if (-not $Filter) {
    if ($Fast) {
        $byName = @{}; $includers = @{}
        foreach ($rel in $sources.Keys) {
            $l = $sources[$rel].Leaf; if (-not $byName[$l]) { $byName[$l] = @() }; $byName[$l] += $rel
            foreach ($i in $sources[$rel].Includes) { if (-not $includers[$i]) { $includers[$i] = @() }; $includers[$i] += $rel }
        }
        $queue = New-Object System.Collections.Queue
        foreach ($c in @($a.Files | Where-Object { $sources[$_] })) {
            $queue.Enqueue($c)
            foreach ($h in @([System.IO.Path]::GetFileNameWithoutExtension($c) + '.h')) { foreach ($r in @($byName[$h])) { if ($r) { $queue.Enqueue($r) } } }
            if ($c -like '*.cpp') { foreach ($i in $sources[$c].Includes) { foreach ($r in @($byName[$i])) { if ($r) { $queue.Enqueue($r) } } } }
        }
        $reached = @{}
        while ($queue.Count) {
            $n = $queue.Dequeue(); if ($reached[$n]) { continue }; $reached[$n] = $true
            $leaf = $sources[$n].Leaf
            if ($leaf -like '*.h' -or $leaf -like '*.inl') { foreach ($u in @($includers[$leaf])) { if ($u -and -not $reached[$u]) { $queue.Enqueue($u) } } }
        }
        $files = @{}; foreach ($r in $reached.Keys) { $files[$r] = $true }
        foreach ($m in $names) { $selectedTests += @($modules[$m].Tests | Where-Object { $files[$_.File] }) }
        # Rust and staged data still reach their whole modules in -Fast: there is no include to follow.
        $seed = @(foreach ($k in $rebuild.Keys) { $rustModule[$k] })
        foreach ($m in $seed) { $selectedTests += @($modules[$m].Tests); foreach ($u in @($dependents[$m])) { if ($u) { $selectedTests += @($modules[$u].Tests) } } }
        if ($Why) { $reached.Keys | Where-Object { $sources[$_].Text -match 'AUTOMATION_TEST' } | Sort-Object | ForEach-Object { Write-Host "  include: $_" } }
    } else {
        $selected = @{}
        $queue = New-Object System.Collections.Queue
        if ($a.All) { $everything = $true; if ($Why) { Write-Host '  workspace-wide Rust change: every test' } }
        foreach ($k in $rebuild.Keys) { $queue.Enqueue($rustModule[$k]); if ($Why) { Write-Host "  Rust/staged: $k -> $($rustModule[$k])" } }
        foreach ($f in $a.Files) {
            if ($f -notmatch '^(game|plugins|viewer)/') { continue }
            $m = Get-Module $f

            if ($m -and $f -notmatch '\.Target\.cs$') { $queue.Enqueue($m); if ($Why) { Write-Host "  $f -> $m" } }
            else { $everything = $true; if ($Why) { Write-Host "  $f -> every test (not inside a module)" } }
        }
        while ($queue.Count) {
            $n = $queue.Dequeue(); if ($selected[$n]) { continue }; $selected[$n] = $true
            foreach ($u in @($dependents[$n])) { if ($u -and -not $selected[$u]) { $queue.Enqueue($u) } }
        }
        if ($everything) { foreach ($m in $names) { $selected[$m] = $true } }
        foreach ($m in $selected.Keys) { $selectedTests += @($modules[$m].Tests) }
        Write-Host "modules: $((@($selected.Keys) | Sort-Object) -join ', ')"
    }
    $selectedTests = @($selectedTests | Sort-Object Name -Unique)
    if (-not $selectedTests.Count) {
        Write-Host "no change since $Base ($($a.MergeBase)) reaches an automation test: nothing to run (use -Filter)"
        exit 0
    }
} else {
    foreach ($m in $names) {
        $selectedTests += @($modules[$m].Tests | Where-Object { $t = $_; @($Filter.Split('+')) | Where-Object { $_ -and ($t.Name -eq $_ -or $t.Name.StartsWith("$_.")) } })
    }
    $selectedTests = @($selectedTests | Sort-Object Name -Unique)
}

# What this session can run: the project's modules (the viewer's SCViewer only in the viewer project), not NonNullRHI
# tests under -nullrhi. The rest are outstanding gates, reported, not run.
$loaded = if ($Project -eq 'game') { @($names | Where-Object { $_ -ne 'SCViewer' }) } else { @($names | Where-Object { $_ -notmatch '^(UnrealCitizen|UnrealCitizenEditor|UcSimLib)$' }) }
$outstanding = @($selectedTests | Where-Object { $_.Flags -match 'NonNullRHI' -or $loaded -notcontains $_.Module })
$runnable = @($selectedTests | Where-Object { $outstanding -notcontains $_ })
if (-not $Filter) {
    # RunTests takes prefixes: one per test name (its first three segments), dropping prefixes another covers.
    $prefixes = @($runnable | ForEach-Object { $p = $_.Name.Split('.'); $p[0..([Math]::Min(2, $p.Count - 1))] -join '.' } | Sort-Object -Unique)
    $prefixes = @($prefixes | Where-Object { $k = $_; -not ($prefixes | Where-Object { $_ -ne $k -and $k.StartsWith("$_.") }) })
    if ($everything) { $prefixes = @($runnable | ForEach-Object { $_.Name.Split('.')[0] } | Sort-Object -Unique) }
    $Filter = $prefixes -join '+'
}
Write-Host "tests selected: $($selectedTests.Count) (runnable here: $($runnable.Count); outstanding: $($outstanding.Count))"
Write-Host "groups: $($Filter -replace '\+', ', ')"
foreach ($o in $outstanding) { Write-Host "  outstanding: $($o.Name) ($(if ($o.Flags -match 'NonNullRHI') { 'needs a GPU session, not -nullrhi' } else { "module $($o.Module) is not in the $Project project" }))" }

$uproject = if ($Project -eq 'game') { "$root\game\UnrealCitizen.uproject" } else { "$root\viewer\SCViewer.uproject" }
$outDir = Join-Path $root ("out\ue-tests\" + (Get-Date -Format yyyyMMdd-HHmmss))
$log = Join-Path $outDir 'editor.log'
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$argv = @("`"$uproject`"", "-ExecCmds=`"Automation RunTests $Filter`"", '-TestExit="Automation Test Queue Empty"',
          '-unattended', '-nullrhi', '-nosplash', '-nopause', '-nosound', "-abslog=`"$log`"") +
        @($Extra -split ' ' | Where-Object { $_ }) + @($ExtraArgs | Where-Object { $_ } | ForEach-Object { Format-EditorArg $_ })
$target = if ($Project -eq 'game') { 'UnrealCitizenEditor' } else { 'SCViewerEditor' }
$ps = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File')
$steps = @()
if (-not $NoRebuild) {
    # Header drift first: a PR that changes the ABI without its headers fails here instead of being repaired locally.
    if ($rebuild['ucsim']) { $steps += ,@('the ucsim.h check', 'powershell', ($ps + @("$root\game\scripts\build_ucsim.ps1", '-CheckHeader'))) }
    if ($rebuild['scbridge-ffi']) { $steps += ,@('the scbridge.h check', 'powershell', ($ps + @("$root\scripts\build_ffi.ps1", '-CheckHeader'))) }
    if ($rebuild['ucsim']) { $steps += ,@('ucsim.dll', 'powershell', ($ps + @("$root\game\scripts\build_ucsim.ps1"))) }
    if ($rebuild['scbridge-ffi']) { $steps += ,@('scbridge.dll', 'powershell', ($ps + @("$root\scripts\build_ffi.ps1"))) }
    # The prep tests open <root>/target/debug/scviewer.exe: build exactly there, whatever CARGO_TARGET_DIR says.
    if ($rebuild['scviewer-cli']) { $steps += ,@('the pack writer', 'cargo', @('build', '--locked', '-q', '-p', 'scviewer-cli', '--bin', 'scviewer', '--target-dir', "$root\target")) }
    $steps += ,@("the $target target", "$Engine\Engine\Build\BatchFiles\Build.bat", @($target, 'Win64', 'Development', "-Project=$uproject", '-WaitMutex'))
}
foreach ($s in $steps) { Write-Host "rebuild $($s[0]): $($s[1]) $($s[2] -join ' ')" }
Write-Host "$editor $($argv -join ' ')"
if ($DryRun) { exit 0 }
if (-not $runnable.Count) { Write-Host 'nothing runnable in this session; the outstanding gates above remain'; exit 1 }
Push-Location $root
try {
    foreach ($s in $steps) {
        $exe = $s[1]; $sargs = $s[2]
        & $exe @sargs
        if ($LASTEXITCODE -ne 0) { throw "$($s[0]) failed ($LASTEXITCODE): the run would test stale or drifted artifacts" }
    }
} finally { Pop-Location }
New-Item -ItemType Directory -Force $outDir | Out-Null
$start = Get-Date
Push-Location $root
try { $p = Start-Process -FilePath $editor -PassThru -NoNewWindow -Wait -ArgumentList $argv } finally { Pop-Location }
$text = Get-Content $log -Raw
if ($null -eq $text) { $text = '' }
$tests = @([regex]::Matches($text, 'Test Completed\. Result=\{(\w+)\} Name=\{([^}]+)\} Path=\{([^}]+)\}') | ForEach-Object {
    [pscustomobject]@{ Result = $_.Groups[1].Value; Test = $_.Groups[3].Value } })
$bad = @($tests | Where-Object Result -ne 'Success')
# Every selected runnable test must have run (a complex test reports its cases as "<name> <case>" or "<name>.<case>").
$notRun = @($runnable | Where-Object { $n = $_.Name; -not ($tests | Where-Object { $_.Test -eq $n -or $_.Test.StartsWith("$n.") -or $_.Test.StartsWith("$n ") }) } | ForEach-Object Name)
# Early exits for a missing prerequisite: "<TAG> skipped" (UCCONTACT, UCDEEP, UCTERRAIN, UCWITNESS, UCGRANT_GATE,
# UCRECORDONLY, PACKAGE_RULES), "Supply -<switch>" (the gangway package test), "start the editor with".
$skips = @([regex]::Matches($text, '(\b[A-Z][A-Z0-9_]{3,}\b[^\r\n]{0,80}?\bskipped\b|\bSupply -[A-Za-z]|start the editor with)[^\r\n]*') | ForEach-Object { $_.Value } | Sort-Object -Unique)
$bad | Format-Table -AutoSize | Out-Host
if ($notRun) { "selected tests that did not run:"; $notRun | ForEach-Object { "  $_" } }
if ($skips) { "tests that exited early for a missing prerequisite:"; $skips | ForEach-Object { "  $_" } }
if ($outstanding) { "outstanding gates (not runnable here):"; $outstanding | ForEach-Object { "  $($_.Name)" } }
"exit=$($p.ExitCode) tests=$($tests.Count) failed=$($bad.Count) not_run=$($notRun.Count) prerequisite_exits=$($skips.Count) outstanding=$($outstanding.Count) seconds=$([int]((Get-Date) - $start).TotalSeconds) log=$log"
if ($p.ExitCode -ne 0 -or $tests.Count -eq 0 -or $bad.Count -or $notRun.Count -or ($skips.Count -and -not $AllowSkips)) { 'FAIL'; exit 1 }
if ($outstanding) { 'PASS (with the outstanding gates above)' } else { 'PASS' }
exit 0
