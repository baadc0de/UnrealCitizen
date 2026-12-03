# Unreal automation tests (AGENTS.md "Testing: the fast loop"), -nullrhi, one editor process per project.
# From the repository root.
#
#   powershell -ExecutionPolicy Bypass -File scripts/ue_tests.ps1 -Full     # THE GATE: rebuild everything, run every test
#   ... (no switch)                                  # iteration: the modules a change since -Base reaches
#   ... -Fast                                        # iteration: the test files a changed file reaches through includes
#   ... -Base HEAD                                   # uncommitted changes only
#   ... -Filter 'SCBridge.Scenario+UnrealCitizen.Sim'   # explicit groups (RunTests prefixes; each must name a test)
#   ... -DryRun -Why                                 # print the selection, the reasons, the rebuilds and the commands
#   ... -Project viewer                              # the viewer project (default: the game)
#   ... -Extra '-UCDeepScenario=phase1_clearance'    # further editor switches, split on spaces
#   & scripts/ue_tests.ps1 -ExtraArgs @('-SimPackCli=C:\a b\scviewer.exe')   # in-process: one argument per element, kept whole
#   ... -NoRebuild                                   # skip the rebuilds (you just built)
#
# The gate (-Full) is what a PR's verification runs, once per push, after the last change: every library rebuilt (header
# drift checked first), every automation test of the game project (about 10 minutes), and of the viewer project too
# when anything under viewer/ changed. Selection exists to iterate faster and is not a gate: it can miss a test.
#
# Iteration selection. Modules are the *.Build.cs under plugins/, game/Source/, viewer/Source/; a module depends on
# another its rules name (and SCBridge on SCBridgeImport, whose archive provider its viewer opens at run time). A changed
# file inside a module selects it; a Rust crate the editor loads selects its external module through the workspace graph
# (scripts/lib/affected.ps1: ucsim -> UcSimLib, scbridge-ffi -> SCBridgeLib, the pack writer scviewer-cli ->
# UnrealCitizenEditor), and so do the corpus UcSimLib stages and the scripts that build each library. Every module
# depending on a selected one is selected too, and every test in a selected module runs. Anything else under game/,
# plugins/ or viewer/ (assets, Config, *.Target.cs, descriptors) and any workspace-wide Rust change selects every test.
# -Fast follows includes from the changed C++ to test files instead (a .cpp also seeds its own header and every project
# header it includes).
#
# Result. Fails on a non-zero editor exit, on any result other than Success, and on a selected test that did not run.
# Prerequisite exits ("<TAG> skipped", "Supply -<switch>", "start the editor with") are reported: such a test passed
# without checking, and its dedicated gate (scripts/contact_gate.ps1, ...) is the PR's to run. Tests no run here can
# reach (NonNullRHI under -nullrhi; a module the run projects do not load) are listed as outstanding gates. Logs:
# out/ue-tests/<stamp>-<project>/editor.log.
#
# Freshness. Before the run it checks the staged C headers against the Rust ABI (build_ucsim.ps1 / build_ffi.ps1
# -CheckHeader: drift fails, never repaired here), then rebuilds what the change can make stale (all of it under -Full):
# ucsim.dll, scbridge.dll, the pack writer (into <root>/target, where the prep tests look), and each project's editor
# target (Build.bat -WaitMutex, incremental; it also restages the corpus). One cargo build and one UE build at a time.
param(
    [string]$Base = 'origin/main',
    [string]$Filter = '',
    [ValidateSet('game', 'viewer')][string]$Project = 'game',
    [string]$Extra = '',
    [string[]]$ExtraArgs = @(),
    [switch]$Full,
    [switch]$Fast,
    [switch]$DryRun,
    [switch]$Why,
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
# The corpus UcSimLib stages and the scripts that build and stage each library are inputs of that library too.
if ($a.Files | Where-Object { $_ -match '^(crates/uc-conformance/corpus/|game/scripts/build_ucsim\.ps1$)' }) { $rebuild['ucsim'] = $true }
if ($a.Files | Where-Object { $_ -match '^scripts/build_ffi\.(ps1|sh)$' }) { $rebuild['scbridge-ffi'] = $true }
if ($Full) { foreach ($k in $rustModule.Keys) { $rebuild[$k] = $true } }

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
# Runtime edges the rules do not name: SCBridgeImport registers the archive provider SCBridge's viewer opens
# (headless viewer tests exercise it), so SCBridge's tests depend on it at run time.
if ($modules['SCBridgeImport'] -and $modules['SCBridge']) {
    if (-not $dependents['SCBridgeImport']) { $dependents['SCBridgeImport'] = @() }
    $dependents['SCBridgeImport'] += 'SCBridge'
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
if ($Full) {
    if ($Filter -or $Fast -or $NoRebuild -or $Project -ne 'game') { throw '-Full runs every test of the game project (and of the viewer project when viewer/ changed) on freshly built libraries: it takes no -Filter, -Fast, -NoRebuild or -Project' }
    $everything = $true
    foreach ($m in $names) { $selectedTests += @($modules[$m].Tests) }
    $selectedTests = @($selectedTests | Sort-Object Name -Unique)
} elseif (-not $Filter) {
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
    # Each group on its own: one that names no test fails now (another group's results would hide it after the run).
    $all = @(foreach ($m in $names) { $modules[$m].Tests })
    foreach ($g in @($Filter.Split('+') | Where-Object { $_ })) {
        $hit = @($all | Where-Object { $_.Name -eq $g -or $_.Name.StartsWith("$g.") })
        if (-not $hit.Count) { Write-Host "-Filter group '$g' names no automation test"; exit 1 }
        $selectedTests += $hit
    }
    $selectedTests = @($selectedTests | Sort-Object Name -Unique)
}


# The projects to run. The game project loads every module but the viewer's; the gate (-Full) also runs the viewer
# project when anything under viewer/ changed (its configuration differs, and SCViewer's tests run only there).
$projects = @($Project)
if ($Full -and $Project -eq 'game' -and ($a.Files | Where-Object { $_ -match '^viewer/' })) { $projects += 'viewer' }
function Get-Loaded([string]$Proj) {
    if ($Proj -eq 'game') { @($names | Where-Object { $_ -ne 'SCViewer' }) }
    else { @($names | Where-Object { $_ -notmatch '^(UnrealCitizen|UnrealCitizenEditor|UcSimLib)$' }) }
}
$runsIn = @{}
foreach ($t in $selectedTests) {
    foreach ($proj in $projects) {
        if ($t.Flags -notmatch 'NonNullRHI' -and (Get-Loaded $proj) -contains $t.Module) { if (-not $runsIn[$proj]) { $runsIn[$proj] = @() }; $runsIn[$proj] += $t }
    }
}
$outstanding = @($selectedTests | Where-Object { $t = $_; -not ($projects | Where-Object { $runsIn[$_] -contains $t }) })
Write-Host "tests selected: $($selectedTests.Count) (outstanding: $($outstanding.Count))"
foreach ($o in $outstanding) {
    $reason = if ($o.Flags -match 'NonNullRHI') { 'needs a GPU session, not -nullrhi' } else { "module $($o.Module) is not loaded by: $($projects -join ', ')" }
    Write-Host "  outstanding: $($o.Name) ($reason)"
}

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
    foreach ($proj in $projects) {
        $target = if ($proj -eq 'game') { 'UnrealCitizenEditor' } else { 'SCViewerEditor' }
        $uproject = if ($proj -eq 'game') { "$root\game\UnrealCitizen.uproject" } else { "$root\viewer\SCViewer.uproject" }
        $steps += ,@("the $target target", "$Engine\Engine\Build\BatchFiles\Build.bat", @($target, 'Win64', 'Development', "-Project=$uproject", '-WaitMutex'))
    }
}
foreach ($s in $steps) { Write-Host "rebuild $($s[0]): $($s[1]) $($s[2] -join ' ')" }
$stamp = Get-Date -Format yyyyMMdd-HHmmss
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$plans = foreach ($proj in $projects) {
    $runnable = @($runsIn[$proj])
    if (-not $runnable.Count) { continue }
    # RunTests takes prefixes: one per test name (its first three segments), dropping prefixes another covers; every
    # test of a project is its top-level names.
    $prefixes = @($runnable | ForEach-Object { $p = $_.Name.Split('.'); $p[0..([Math]::Min(2, $p.Count - 1))] -join '.' } | Sort-Object -Unique)
    $prefixes = @($prefixes | Where-Object { $k = $_; -not ($prefixes | Where-Object { $_ -ne $k -and $k.StartsWith("$_.") }) })
    if ($everything) { $prefixes = @($runnable | ForEach-Object { $_.Name.Split('.')[0] } | Sort-Object -Unique) }
    $uproject = if ($proj -eq 'game') { "$root\game\UnrealCitizen.uproject" } else { "$root\viewer\SCViewer.uproject" }
    $outDir = Join-Path $root "out\ue-tests\$stamp-$proj"
    $log = Join-Path $outDir 'editor.log'
    # Not -nosound: the audio tests decode BINKA, whose codec factory -nosound leaves unregistered.
    $argv = @("`"$uproject`"", "-ExecCmds=`"Automation RunTests $($prefixes -join '+')`"", '-TestExit="Automation Test Queue Empty"',
              '-unattended', '-nullrhi', '-nosplash', '-nopause', "-abslog=`"$log`"") +
            @($Extra -split ' ' | Where-Object { $_ }) + @($ExtraArgs | Where-Object { $_ } | ForEach-Object { Format-EditorArg $_ })
    Write-Host "$proj ($($runnable.Count) tests): $editor $($argv -join ' ')"
    [pscustomobject]@{ Project = $proj; Runnable = $runnable; OutDir = $outDir; Log = $log; Argv = $argv }
}
if ($DryRun) { exit 0 }
if (-not @($plans).Count) { Write-Host 'nothing runnable in this session; the outstanding gates above remain'; exit 1 }
Push-Location $root
try {
    foreach ($s in $steps) {
        $exe = $s[1]; $sargs = $s[2]
        & $exe @sargs
        if ($LASTEXITCODE -ne 0) { throw "$($s[0]) failed ($LASTEXITCODE): the run would test stale or drifted artifacts" }
    }
} finally { Pop-Location }

$failed = $false
foreach ($plan in $plans) {
    New-Item -ItemType Directory -Force $plan.OutDir | Out-Null
    $start = Get-Date
    Push-Location $root
    # Wait for the editor alone: Start-Process -Wait also waits for its descendants, and the editor leaves zenserver.exe
    # (the shared derived-data server) running after it exits. Reading Handle keeps the exit code available.
    try { $p = Start-Process -FilePath $editor -PassThru -NoNewWindow -ArgumentList $plan.Argv; $null = $p.Handle; $p.WaitForExit() } finally { Pop-Location }
    $text = Get-Content $plan.Log -Raw
    if ($null -eq $text) { $text = '' }
    $tests = @([regex]::Matches($text, 'Test Completed\. Result=\{(\w+)\} Name=\{([^}]+)\} Path=\{([^}]+)\}') | ForEach-Object {
        [pscustomobject]@{ Result = $_.Groups[1].Value; Test = $_.Groups[3].Value } })
    $bad = @($tests | Where-Object Result -ne 'Success')
    # Every selected runnable test must have run (a complex test reports its cases as "<name> <case>" or "<name>.<case>").
    $notRun = @($plan.Runnable | Where-Object { $n = $_.Name; -not ($tests | Where-Object { $_.Test -eq $n -or $_.Test.StartsWith("$n.") -or $_.Test.StartsWith("$n ") }) } | ForEach-Object Name)
    # Early exits for a missing prerequisite, reported (not judged: a test may also log "skipped" on purpose):
    # "<TAG> skipped" (UCCONTACT, UCDEEP, UCTERRAIN, UCWITNESS, UCGRANT_GATE, UCRECORDONLY, PACKAGE_RULES),
    # "Supply -<switch>", "start the editor with". Their dedicated gates are the PR's to run.
    # A tag, then within the same clause "skipped" ("UCGRANT_GATE scenario skipped: ...", "UCDEEP the vehicle-change
    # input-identity case skipped: ..."; no '=' or ':' between, so importer lines like "nanite=skipped:translucent" are
    # not caught), or "Supply -<switch>"; one entry per message (the log repeats each with " [log]" and a source path).
    $skips = @([regex]::Matches($text, '(\b[A-Z][A-Z0-9_]{3,}\b[^\r\n=:\[\]]{0,60}?\bskipped\b|\bSupply -[A-Za-z])[^\r\n]*') | ForEach-Object { ($_.Value -replace '\s*\[log\]\s*$', '') -replace '\s*\[[A-Z]:\\[^\]]*\]\s*$', '' } | Sort-Object -Unique)
    Write-Host "== $($plan.Project)"
    $bad | Format-Table -AutoSize | Out-Host
    if ($notRun) { "selected tests that did not run:"; $notRun | ForEach-Object { "  $_" } }
    if ($skips) { "prerequisite exits (run their dedicated gates):"; $skips | ForEach-Object { "  $_" } }
    "$($plan.Project): exit=$($p.ExitCode) tests=$($tests.Count) failed=$($bad.Count) not_run=$($notRun.Count) prerequisite_exits=$($skips.Count) seconds=$([int]((Get-Date) - $start).TotalSeconds) log=$($plan.Log)"
    if ($p.ExitCode -ne 0 -or $tests.Count -eq 0 -or $bad.Count -or $notRun.Count) { $failed = $true }
}
if ($outstanding) { "outstanding gates (not runnable here):"; $outstanding | ForEach-Object { "  $($_.Name)" } }
if ($failed) { 'FAIL'; exit 1 }
if ($outstanding) { 'PASS (with the outstanding gates above)' } else { 'PASS' }
exit 0
