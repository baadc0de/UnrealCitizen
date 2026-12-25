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
#   & scripts/ue_tests.ps1 -Filter SCBridge.Materials.PackageRules -RequireWitness -ExtraArgs @('-SCPackage=C:\export')
#                                                    # A DEDICATED GATE: fails if a selected test exits early again
#
# The gate (-Full) is what a PR's verification runs, once per push, after the last change: every library rebuilt (header
# drift checked first), every automation test of the game project (about 10 minutes), and of the viewer project too
# when anything under viewer/ changed or the engine is not a clean checkout of the commit that both -Base's pin and this
# checkout's name. Selection exists to iterate faster and is not a gate: it can miss a test.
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
# Result. Fails on a non-zero editor exit, on any result other than Success, on a selected test that did not run, on
# an editor still running after -TimeoutMin (killed), and on a prerequisite exit the table does not know.
# Prerequisite exits ("<TAG> skipped", "Supply -<switch>") are judged against scripts/lib/prerequisite_exits.psd1:
# such a test passed without checking, the verdict counts them and prints the dedicated gate of each
# (scripts/contact_gate.ps1, ...), which is the PR's to run; a new one must be added to the table with its gate.
# Tests no run here can reach (NonNullRHI under -nullrhi; a module the run projects do not load) are listed as
# outstanding gates. Logs: out/ue-tests/<stamp>-<project>/editor.log.
# -RequireWitness is for the dedicated gates the table prints: the run names its tests (-Filter) and what they need
# (-Extra / -ExtraArgs), and it FAILS when a selected test makes a prerequisite exit after all (a wrong path, a
# scenario that is not prepared: the test itself would pass again), or cannot run here.
#
# Freshness. Before the run it rebuilds what the change can make stale (all of it under -Full): ucsim.dll and
# scbridge.dll, each with its C header checked against the Rust ABI and the staged copy (build_ucsim.ps1 / build_ffi.ps1
# -NoHeaderWrite: drift fails, never repaired here), the pack writer (into <root>/target, where the prep tests look),
# and each project's editor target (Build.bat -WaitMutex, incremental; it also restages the corpus). One cargo build and
# one UE build at a time. Each step's seconds and their total are printed (`rebuild_seconds=`): the summary line's
# `seconds=` is the editor alone.
#
# A -Full that passes is recorded with the engine's commit (scripts/lib/engine_evidence.ps1): scripts/engine_sync.ps1
# -Promote accepts only an engine commit this gate passed on, or the one the committed pin names already. The record never
# changes the verdict here. -Full holds that script's locks for its whole run: it does not start beside a sync step, or beside another -Full of this checkout. Not
# recorded, though judged like any other, and the run says so: one with further switches (-Extra, -ExtraArgs, or from the
# environment: UE-CmdLineArgs, UBT_EXTRA_ARGS, SC_SPIKE*, those of cargo and the compilers; their names are printed, never a value), one without NVIDIA's DLSS as scripts/install_dlss.ps1 installs it, one of the game project
# alone, one on an engine whose files are not its commit's, and one during which the engine or this repository's files changed. Leave the
# checkout alone meanwhile: a file changed and put back during the run is not noticed.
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
    [switch]$RequireWitness,
    # With -RequireWitness: a regular expression the editor log of THIS run must match, the line a witness prints
    # when it really ran (a case that is passed by without a message leaves no prerequisite exit to catch).
    [string]$RequireLine = '',
    # An editor still running after this many minutes is killed and the run fails (the gate takes about 10; a cold
    # derived-data cache more). $env:UE_EDITOR_TIMEOUT_MIN overrides it.
    [double]$TimeoutMin = 90,
    [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' })
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
if (Test-Path -LiteralPath $Engine) { $Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath } # a relative one: from the caller's place, not from where this script goes
. "$PSScriptRoot\lib\affected.ps1"
. "$PSScriptRoot\lib\editor.ps1"
. "$PSScriptRoot\lib\engine_evidence.ps1"
. "$PSScriptRoot\lib\target.ps1"
if ($RequireWitness -and -not $Filter) { throw '-RequireWitness is for a dedicated gate: name its tests with -Filter' }
if ($RequireLine -and -not $RequireWitness) { throw '-RequireLine belongs to a dedicated gate: give it with -RequireWitness' }
if ($Full -and ($Filter -or $Fast -or $NoRebuild -or $RequireWitness -or $Project -ne 'game')) { throw '-Full runs every test of the game project (and of the viewer project when viewer/ or the engine changed) on freshly built libraries: it takes no -Filter, -Fast, -NoRebuild, -RequireWitness or -Project' }
# A gate runs under the locks (engine_evidence.ps1) from here to its end: nobody merges, builds or promotes the engine meanwhile, and
# no second -Full of this checkout replaces its binaries.
$locks = @(if ($Full -and -not $DryRun) { Enter-EngineLocks $root $Engine -Shared })
try { # to the end of the script, which is not indented for it: however it ends, the locks go
if ($locks.Count) { Clear-EngineEvidence $root 'tests' } # a new attempt: the last one's record goes before anything here can fail
if ($Full) { $engineBefore = Get-EngineState $Engine }
# What makes the run another than the gate's: further switches, given or from the environment. What is printed here goes into a pull request,
# and a value can be a password: of the editor's further arguments only the names are said.
$extraArgv = @($Extra -split ' ' | Where-Object { $_ }) + @($ExtraArgs | Where-Object { $_ } | ForEach-Object { Format-EditorArg $_ })
$extraShown = @($extraArgv | ForEach-Object { if ($_ -match '^"?(-[^=\s"]+)(=?)') { "$($Matches[1])$(if ($Matches[2]) { '=...' })" } else { '...' } })
$switches = ($extraShown + @(Get-EnvironmentSwitches)) -join ' '
if ($locks.Count) {
    $projectBefore = Get-ProjectState $root
    # Said now, not after the whole run. (The run is a gate all the same: the record is for engine_sync.ps1 -Promote.)
    $noRecord = if ($switches) { "further switches ($switches) make it another run than the gate" } else { $projectBefore.Problem }
    if ($noRecord) { Write-Host "this run will not be recorded for engine_sync.ps1 -Promote: $noRecord" }
}
# Before any change of location: a caller's relative CARGO_TARGET_DIR is relative to where the caller stands.
$targetDir = Get-CargoTargetDir -Root $root

function Get-Rel([string]$Full) { $Full.Substring($root.Length + 1).Replace('\', '/') }

$a = Get-AffectedCrates -Root $root -Base $Base
$rustModule = [ordered]@{ 'ucsim' = 'UcSimLib'; 'scbridge-ffi' = 'SCBridgeLib'; 'scviewer-cli' = 'UnrealCitizenEditor' }
$rebuild = @{}
foreach ($k in $rustModule.Keys) { if ($a.All -or ($a.Packages -contains $k)) { $rebuild[$k] = $true } }
# The corpus UcSimLib stages and the scripts that build and stage each library are inputs of that library too.
if ($a.Files | Where-Object { $_ -match '^(crates/uc-conformance/corpus/|game/scripts/build_ucsim\.ps1$|scripts/lib/target\.ps1$)' }) { $rebuild['ucsim'] = $true }
if ($a.Files | Where-Object { $_ -match '^scripts/(build_ffi\.(ps1|sh)|lib/target\.ps1)$' }) { $rebuild['scbridge-ffi'] = $true }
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
# project when anything under viewer/ changed (its configuration differs, and SCViewer's tests run only there), and unless
# the engine is the one that both the base's pin and this checkout's name: a new engine changes no file here and can break
# either project.
$projects = @($Project)
if ($Full) {
    $enginePin = ''
    $ErrorActionPreference = 'Continue' # (a base without the file: git says so on stderr)
    try { $enginePin = [string](((& git -C $root show "${Base}:scripts/engine_pin.json" 2>$null) -join "`n" | ConvertFrom-Json).commit) } catch { }
    $ErrorActionPreference = 'Stop'
    $ownPin = try { [string](([IO.File]::ReadAllText("$root\scripts\engine_pin.json") | ConvertFrom-Json).commit) } catch { '' }
    $sameEngine = $enginePin -and $enginePin -eq $ownPin -and $engineBefore -and $engineBefore.Commit -eq $enginePin -and -not $engineBefore.Differs
    if (-not $sameEngine -or ($a.Files | Where-Object { $_ -match '^viewer/' })) { $projects += 'viewer' }
    # The viewer project is left out only on the engine the pins name, which -Promote takes without a record, or when -Base hides a change.
    if ($locks.Count -and -not $noRecord -and $projects -notcontains 'viewer') {
        $noRecord = "it is the game project's run alone (nothing under viewer/ changed since $Base, and the engine is the one the pins name)"
        Write-Host "this run will not be recorded for engine_sync.ps1 -Promote: $noRecord"
    }
    if ($Why -and -not $sameEngine) { Write-Host "  the engine is not the one that both $Base's pin and this checkout's name: the viewer project too" }
}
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
    # -NoHeaderWrite: each library's header is checked, never regenerated: a PR that changes the ABI without its
    # headers fails here instead of being repaired locally, and nothing is staged from a drifted build.
    if ($rebuild['ucsim']) { $steps += ,@('ucsim.dll and the ucsim.h check', 'powershell', ($ps + @("$root\game\scripts\build_ucsim.ps1", '-NoHeaderWrite'))) }
    # build_ffi.ps1 builds the pack writer with the library, in one cargo call.
    if ($rebuild['scbridge-ffi']) { $steps += ,@('scbridge.dll, the pack writer and the scbridge.h check', 'powershell', ($ps + @("$root\scripts\build_ffi.ps1", '-NoHeaderWrite'))) }
    # The prep tests open <root>/target/debug/scviewer.exe: build exactly there, whatever CARGO_TARGET_DIR says (a
    # no-op after build_ffi.ps1 when that is the target directory, which is the default).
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
    # (An absent key indexed inside @() is one null element in Windows PowerShell, not an empty array.)
    $runnable = @(if ($runsIn.ContainsKey($proj)) { $runsIn[$proj] })
    if (-not $runnable.Count) { continue }
    # RunTests takes prefixes: one per test name (its first three segments), dropping prefixes another covers; every
    # test of a project is its top-level names.
    $prefixes = @($runnable | ForEach-Object { $p = $_.Name.Split('.'); $p[0..([Math]::Min(2, $p.Count - 1))] -join '.' } | Sort-Object -Unique)
    $prefixes = @($prefixes | Where-Object { $k = $_; -not ($prefixes | Where-Object { $_ -ne $k -and $k.StartsWith("$_.") }) })
    if ($everything) { $prefixes = @($runnable | ForEach-Object { $_.Name.Split('.')[0] } | Sort-Object -Unique) }
    # An explicit -Filter runs exactly its groups (each was checked to name a test): shortened to three segments,
    # `UnrealCitizen.Grants.PIE.Scenario` would run every UnrealCitizen.Grants.PIE test in the same editor, with the
    # dedicated gate's switches (-Scenario=...) applied to all of them and their state left for the one that was asked.
    if ($Filter) {
        $prefixes = @($Filter.Split('+') | Where-Object { $g = $_; $g -and ($runnable | Where-Object { $_.Name -eq $g -or $_.Name.StartsWith("$g.") }) } | Sort-Object -Unique)
    }
    # The engine takes a bare name as a substring (`UnrealCitizen.Sim.FpMode` also runs FpModeColdBootstrap and
    # FpModeWalking); `^` anchors the start and `$` the end (AutomationCommandline.cpp). So a name that is a test goes
    # as `^name$`, and one that is a group as `^name.`, the prefix ending at the dot; a name that is both, as both.
    $prefixes = @(foreach ($k in $prefixes) {
        if ($runnable | Where-Object { $_.Name -eq $k }) { "^$k`$" }
        if ($runnable | Where-Object { $_.Name.StartsWith("$k.") }) { "^$k." }
    })
    $uproject = if ($proj -eq 'game') { "$root\game\UnrealCitizen.uproject" } else { "$root\viewer\SCViewer.uproject" }
    $outDir = Join-Path $root "out\ue-tests\$stamp-$proj"
    $log = Join-Path $outDir 'editor.log'
    # Not -nosound: the audio tests decode BINKA, whose codec factory -nosound leaves unregistered.
    $argv = @("`"$uproject`"", "-ExecCmds=`"Automation RunTests $($prefixes -join '+')`"", '-TestExit="Automation Test Queue Empty"',
              '-unattended', '-nullrhi', '-nosplash', '-nopause', "-abslog=`"$log`"")
    Write-Host "$proj ($($runnable.Count) tests): $editor $(($argv + $extraShown) -join ' ')"
    [pscustomobject]@{ Project = $proj; Runnable = $runnable; OutDir = $outDir; Log = $log; Argv = $argv + $extraArgv }
}
if ($DryRun) { exit 0 }
if (-not @($plans).Count) { Write-Host 'nothing runnable in this session; the outstanding gates above remain'; exit 1 }
Push-Location $root
try {
    # The fixed cost before the editor starts, step by step (the summary line's seconds are the editor's alone).
    $rebuildStart = Get-Date
    # The rebuild steps' cargo calls use this checkout's target directory (or the caller's); put back after them.
    $savedEnv = Enter-ScriptEnvironment @{ CARGO_TARGET_DIR = $targetDir }
    foreach ($s in $steps) {
        $exe = $s[1]; $sargs = $s[2]
        $stepStart = Get-Date
        # A step reports through its exit code. cargo writes progress to stderr: when this script runs in-process
        # with its error stream redirected (`& scripts/ue_tests.ps1 ... 2>&1`), Windows PowerShell would turn the
        # first such line into a terminating error under Stop.
        $ErrorActionPreference = 'Continue'
        Reset-ExitCode # a step that cannot start must not pass on the one before it
        try { & $exe @sargs } finally { $ErrorActionPreference = 'Stop' }
        if ($global:LASTEXITCODE -ne 0) { throw "$($s[0]) failed ($global:LASTEXITCODE): the run would test stale or drifted artifacts" }
        Write-Host "rebuilt $($s[0]): seconds=$([int]((Get-Date) - $stepStart).TotalSeconds)"
    }
    if ($steps.Count) { Write-Host "rebuild_seconds=$([int]((Get-Date) - $rebuildStart).TotalSeconds) steps=$($steps.Count)" }
} finally { Exit-ScriptEnvironment $savedEnv; Pop-Location }

$failed = $false
$gates = @()
$allNames = @(foreach ($m in $names) { $modules[$m].Tests | ForEach-Object Name })
foreach ($plan in $plans) {
    New-Item -ItemType Directory -Force $plan.OutDir | Out-Null
    Push-Location $root
    # scripts/lib/editor.ps1: waits for the editor alone (not zenserver), kills it after -TimeoutMin.
    try { $p = Invoke-Editor -Editor $editor -Arguments $plan.Argv -Log $plan.Log -TimeoutMin $TimeoutMin } finally { Pop-Location }
    $text = $p.Text
    $tests = @(Get-AutomationResults $text)
    $bad = @($tests | Where-Object Result -ne 'Success')
    # Every selected runnable test must have run (a complex test reports its cases as "<name> <case>" or "<name>.<case>").
    $notRun = @($plan.Runnable | Where-Object { $n = $_.Name; -not ($tests | Where-Object { $_.Test -eq $n -or $_.Test.StartsWith("$n.") -or $_.Test.StartsWith("$n ") }) } | ForEach-Object Name)
    # Early exits for a missing prerequisite, judged against the checked-in table (scripts/lib/prerequisite_exits.psd1):
    # a known one is counted and named with its dedicated gate, which is the PR's to run; an unknown one fails the run
    # (a new early exit joins the table, with its gate, in the PR that adds it).
    $pre = Get-PrerequisiteExits $text -Engine $Engine
    Write-Host "== $($plan.Project)"
    $bad | Format-Table -AutoSize | Out-Host
    if ($notRun) { "selected tests that did not run:"; $notRun | ForEach-Object { "  $_" } }
    if ($pre.Gates) {
        "prerequisite exits (these tests passed without checking; run the dedicated gate of each one the PR touches, from the repository root):"
        $pre.Gates | ForEach-Object { "  $($_.Message)"; "      test: $($_.Test)"; "      gate: $($_.Gate)"; "      run:  $($_.Run)" }
    }
    # -RequireWitness: a prerequisite exit of a selected test is this run's failure (the test passed without checking
    # what the run was started to check). An exit whose test the table names but no module has counts too: it cannot
    # be told apart from a selected one. Exits of other tests the RunTests prefix happened to include do not.
    $missed = @()
    if ($RequireWitness) {
        $selectedNames = @($plan.Runnable | ForEach-Object Name)
        $missed = @($pre.Gates | Where-Object { $selectedNames -contains $_.Test -or $allNames -notcontains $_.Test })
        if ($missed) { "REQUIRED witnesses that exited early (-RequireWitness):"; $missed | ForEach-Object { "  $($_.Test): $($_.Message)" } }
        # Every requested group must have a result in THIS run: one that produced none (not loaded, not runnable
        # under -nullrhi, filtered out by the engine) was not witnessed, whatever the others did.
        $silent = @($Filter.Split('+') | Where-Object { $g = $_; $g -and -not ($tests | Where-Object { $_.Test -eq $g -or $_.Test.StartsWith("$g.") -or $_.Test.StartsWith("$g ") }) })
        if ($silent) { "REQUIRED groups without a result (-RequireWitness):"; $silent | ForEach-Object { "  $_" }; $missed += $silent }
        if ($RequireLine -and $text -notmatch $RequireLine) { "REQUIRED line missing from this run's log (-RequireLine): $RequireLine"; $missed += $RequireLine }
    }
    if ($pre.Unknown) {
        "UNKNOWN prerequisite exits (not in scripts/lib/prerequisite_exits.psd1: add each with its gate, or as a 'log' line):"
        $pre.Unknown | ForEach-Object { "  $_" }
    }
    if ($p.TimedOut) { "the editor was still running after $TimeoutMin minutes and was killed (-TimeoutMin, UE_EDITOR_TIMEOUT_MIN)" }
    "$($plan.Project): exit=$($p.ExitCode) tests=$($tests.Count) failed=$($bad.Count) not_run=$($notRun.Count) prerequisite_exits=$($pre.Gates.Count) unknown_prerequisite_exits=$($pre.Unknown.Count)$(if ($RequireWitness) { " required_witness_exits=$($missed.Count)" }) timed_out=$($p.TimedOut) seconds=$($p.Seconds) log=$($plan.Log)"
    if ($p.ExitCode -ne 0 -or $tests.Count -eq 0 -or $bad.Count -or $notRun.Count -or $pre.Unknown.Count -or $missed.Count) { $failed = $true }
    $gates += @($pre.Gates)
}
if ($outstanding) { "outstanding gates (not runnable here):"; $outstanding | ForEach-Object { "  $($_.Name)" } }
if ($RequireWitness -and $outstanding) { "-RequireWitness: $(@($outstanding).Count) selected test(s) cannot run here"; $failed = $true }
if ($failed) { 'FAIL'; exit 1 }
# The verdict says what it did not check: never a plain PASS beside early exits or unreachable tests.
$notes = @()
if ($gates.Count) { $notes += "$($gates.Count) prerequisite exits: $((@($gates | ForEach-Object Test) | Sort-Object -Unique) -join ', '); their dedicated gates are listed above" }
if ($outstanding) { $notes += "$(@($outstanding).Count) outstanding gates above" }
if ($Full) {
    # A note and no failure: a candidate is tested before -Promote names it in the pin.
    $engineIs = if (-not $engineBefore) { 'the engine is no git checkout that could be read' }
                elseif ($engineBefore.Commit -ne $ownPin) { "engine $($engineBefore.Commit) is not this checkout's pin$(if ($ownPin) { " $ownPin" })" }
                elseif ($engineBefore.Differs) { "the engine is not its commit's: $($engineBefore.Differs)" }
    if ($engineIs) { $notes += $engineIs }
    $dlssIs = Get-DlssProblem $root
    if ($dlssIs) { $notes += $dlssIs }
    if ($switches) { $notes += "with further switches: $switches" }
    $unrecorded = if ($noRecord) { $noRecord } else { Write-EngineEvidence $root $Engine 'tests' $engineBefore (@($plans | ForEach-Object Log) -join '; ') $projectBefore }
    if ($unrecorded) { "not recorded for engine_sync.ps1 -Promote: $unrecorded" }
}
if ($notes) { "PASS ($($notes -join '; '))" } else { 'PASS' }
exit 0
}
catch { throw } # else a program that is not there, or a .NET error, ends the script here with exit code 0
finally { foreach ($lock in $locks) { $lock.Dispose() } }
