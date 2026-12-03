# Change-aware Unreal automation tests (AGENTS.md "Testing: the fast loop"): runs, in one editor process (-nullrhi),
# only the automation groups a change since a base can affect. From the repository root.
#
#   powershell -ExecutionPolicy Bypass -File scripts/ue_tests.ps1                    # groups affected since origin/main
#   ... -Base HEAD                                   # uncommitted changes only
#   ... -Filter 'SCBridge.Scenario+UnrealCitizen.Sim'   # explicit groups (RunTests prefixes)
#   ... -DryRun                                      # print the selection and the command
#   ... -Why                                         # print why each test file was selected
#   ... -Project viewer                              # the viewer project (default: the game, which loads every plugin)
#   ... -Extra '-UCDeepScenario=phase1_clearance'    # further editor switches, split on spaces
#   & scripts/ue_tests.ps1 -ExtraArgs @('-SimPackCli=C:\a b\scviewer.exe')   # in-process: one argument per element, kept whole
#   ... -AllowSkips                                  # accept tests that log "<TAG> skipped" (missing prerequisites)
#
# Selection. A C++ file's change reaches every file that includes it, transitively (by header name); a .cpp or .h change
# also counts as a change to the header of the same stem, so callers in other modules that include that header are
# reached. A test file reached that way contributes its tests' groups (a test name's first three segments). Rust the
# editor loads selects groups through the workspace dependency graph (scripts/lib/affected.ps1): ucsim.dll (staged by
# game/scripts/build_ucsim.ps1), the pack writer prep runs (scviewer-cli), the archive library (scbridge-ffi, staged by
# scripts/build_ffi.ps1). A workspace-wide Rust change selects every group.
#
# Result. Fails on a non-zero editor exit, on any result other than Success, on a requested group that ran no test, and
# on a test that logged "<TAG> skipped" (it passed without checking: run its dedicated gate with its prerequisites, e.g.
# scripts/contact_gate.ps1, or pass -AllowSkips). The log is out/ue-tests/<stamp>/editor.log.
#
# Freshness. Before the run it rebuilds what the change can make stale: ucsim.dll (game/scripts/build_ucsim.ps1) when
# ucsim, its dependencies or the staged corpus changed; scbridge.dll (scripts/build_ffi.ps1); the pack writer
# (cargo build -p scviewer-cli); then always the editor target (Build.bat -WaitMutex, incremental: it also restages the
# corpus). One cargo build and one UE build at a time (AGENTS.md); -NoRebuild skips this when you just built.
param(
    [string]$Base = 'origin/main',
    [string]$Filter = '',
    [ValidateSet('game', 'viewer')][string]$Project = 'game',
    [string]$Extra = '',
    [string[]]$ExtraArgs = @(),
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

$a = Get-AffectedCrates -Root $root -Base $Base
# The artifacts the editor loads that a change can make stale, rebuilt before the run (-NoRebuild skips): ucsim.dll,
# the archive library, the pack writer; and always the editor target (incremental; it also restages the DLL's corpus).
$rebuild = @{}
foreach ($k in @('ucsim', 'scbridge-ffi', 'scviewer-cli')) { if ($a.All -or ($a.Packages -contains $k)) { $rebuild[$k] = $true } }
if ($a.Files | Where-Object { $_ -match '^(crates/uc-conformance/corpus/|game/Source/ThirdParty/UcSimLib/)' }) { $rebuild['ucsim'] = $true }

if (-not $Filter) {
    $groups = @{}
    # Rust the editor loads, through the dependency graph.
    $rustGroups = [ordered]@{
        'ucsim'        = @('UnrealCitizen.Sim', 'UnrealCitizen.Grants', 'UnrealCitizen.Contact')
        'scviewer-cli' = @('UnrealCitizen.Prepare', 'UnrealCitizen.Scenario', 'SCBridge.Scenario')
        'scbridge-ffi' = @('SCBridge')
    }
    foreach ($k in $rustGroups.Keys) {
        if ($a.All -or ($a.Packages -contains $k)) {
            $rustGroups[$k] | ForEach-Object { $groups[$_] = $true }
            if ($Why) { Write-Host "  Rust: $k affected -> $($rustGroups[$k] -join ', ')" }
        }
    }
    # Data the editor build stages beside the DLL (UcSimLib.Build.cs RuntimeDependencies: the replay corpus the
    # /sim/corpus runner and UnrealCitizen.Sim.Corpus read), and the external modules' own build rules.
    foreach ($f in $a.Files) {
        if ($f -match '^(crates/uc-conformance/corpus/|game/Source/ThirdParty/UcSimLib/)') {
            $rustGroups['ucsim'] | ForEach-Object { $groups[$_] = $true }
            if ($Why) { Write-Host "  staged: $f -> $($rustGroups['ucsim'] -join ', ')" }
        } elseif ($f -match '^plugins/SCBridgeImport/Source/ThirdParty/SCBridgeLib/') {
            $rustGroups['scbridge-ffi'] | ForEach-Object { $groups[$_] = $true }
            if ($Why) { Write-Host "  staged: $f -> SCBridge" }
        }
    }

    $sourceDirs = @('plugins', 'game/Source', 'viewer/Source')
    $sources = foreach ($d in $sourceDirs) {
        $p = Join-Path $root $d
        if (Test-Path $p) { Get-ChildItem -Path $p -Recurse -File -Include *.cpp, *.h, *.inl | Where-Object { $_.FullName -notmatch '\\(Intermediate|Binaries)\\' } }
    }
    $info = @{}
    $byName = @{}
    foreach ($s in $sources) {
        $rel = $s.FullName.Substring($root.Length + 1).Replace('\', '/')
        $text = Get-Content $s.FullName -Raw
        if ($null -eq $text) { $text = '' }
        $includes = @([regex]::Matches($text, '#\s*include\s+"([^"]+)"') | ForEach-Object { Split-Path $_.Groups[1].Value -Leaf })
        $info[$rel] = @{ Text = $text; Includes = $includes; Leaf = $s.Name }
        if (-not $byName[$s.Name]) { $byName[$s.Name] = @() }
        $byName[$s.Name] += $rel
    }
    $changedCpp = @($a.Files | Where-Object { $_ -match '\.(cpp|h|inl)$' -and $_ -match '^(plugins|game/Source|viewer/Source)/' })
    # Seeds: the changed files; for each, the header of the same stem; and for a changed .cpp every project header it
    # includes (a .cpp may define what another header declares: SCVehicleLifts.cpp implements ASCVehicle's lift
    # methods declared in SCVehicle.h, whose callers never include SCVehicleLifts.h).
    $reached = @{}
    $queue = New-Object System.Collections.Queue
    foreach ($c in $changedCpp) {
        $queue.Enqueue($c)
        $h = [System.IO.Path]::GetFileNameWithoutExtension($c) + '.h'
        foreach ($r in @($byName[$h])) { if ($r) { $queue.Enqueue($r) } }
        if ($c -like '*.cpp' -and $info[$c]) {
            foreach ($i in $info[$c].Includes) { foreach ($r in @($byName[$i])) { if ($r) { $queue.Enqueue($r) } } }
        }
    }
    # Every file that includes a reached file, transitively (by header name: include paths are module-relative).
    $includers = @{}
    foreach ($rel in $info.Keys) { foreach ($i in $info[$rel].Includes) { if (-not $includers[$i]) { $includers[$i] = @() }; $includers[$i] += $rel } }
    while ($queue.Count) {
        $n = $queue.Dequeue()
        if ($reached[$n]) { continue }
        $reached[$n] = $true
        $leaf = Split-Path $n -Leaf
        if ($leaf -like '*.h' -or $leaf -like '*.inl') { foreach ($u in @($includers[$leaf])) { if ($u -and -not $reached[$u]) { $queue.Enqueue($u) } } }
    }
    foreach ($rel in $reached.Keys) {
        if (-not $info[$rel]) { continue }   # a deleted file
        $ms = [regex]::Matches($info[$rel].Text, 'AUTOMATION_TEST\w*\(\s*\w+\s*,\s*"([^"]+)"')
        if (-not $ms.Count) { continue }
        foreach ($m in $ms) {
            $parts = $m.Groups[1].Value.Split('.')
            $g = $parts[0..([Math]::Min(2, $parts.Count - 1))] -join '.'
            $groups[$g] = $true
        }
        if ($Why) { Write-Host "  C++: $rel" }
    }
    if (-not $groups.Count) {
        Write-Host "no change since $Base ($($a.MergeBase)) reaches an automation test: nothing to run (use -Filter)"
        exit 0
    }
    # A group that another selected group's prefix already covers is dropped (RunTests matches prefixes).
    $keys = @($groups.Keys | Sort-Object)
    $keys = @($keys | Where-Object { $k = $_; -not ($keys | Where-Object { $_ -ne $k -and $k.StartsWith("$_.") }) })
    $Filter = $keys -join '+'
    Write-Host "changed C++: $($changedCpp.Count) files, reaching $($reached.Count)"
}
$requested = @($Filter.Split('+') | Where-Object { $_ })
Write-Host "groups: $($requested -join ', ')"

$uproject = if ($Project -eq 'game') { "$root\game\UnrealCitizen.uproject" } else { "$root\viewer\SCViewer.uproject" }
$outDir = Join-Path $root ("out\ue-tests\" + (Get-Date -Format yyyyMMdd-HHmmss))
$log = Join-Path $outDir 'editor.log'
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$argv = @("`"$uproject`"", "-ExecCmds=`"Automation RunTests $Filter`"", '-TestExit="Automation Test Queue Empty"',
          '-unattended', '-nullrhi', '-nosplash', '-nopause', '-nosound', "-abslog=`"$log`"") +
        @($Extra -split ' ' | Where-Object { $_ }) + @($ExtraArgs | Where-Object { $_ } | ForEach-Object { Format-EditorArg $_ })
$target = if ($Project -eq 'game') { 'UnrealCitizenEditor' } else { 'SCViewerEditor' }
$steps = @()
if (-not $NoRebuild) {
    if ($rebuild['ucsim']) { $steps += ,@('ucsim.dll', 'powershell', @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "$root\game\scripts\build_ucsim.ps1")) }
    if ($rebuild['scbridge-ffi']) { $steps += ,@('scbridge.dll', 'powershell', @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "$root\scripts\build_ffi.ps1")) }
    if ($rebuild['scviewer-cli']) { $steps += ,@('the pack writer', 'cargo', @('build', '--locked', '-q', '-p', 'scviewer-cli', '--bin', 'scviewer')) }
    $steps += ,@("the $target target", "$Engine\Engine\Build\BatchFiles\Build.bat", @($target, 'Win64', 'Development', "-Project=$uproject", '-WaitMutex'))
}
foreach ($s in $steps) { Write-Host "rebuild $($s[0]): $($s[1]) $($s[2] -join ' ')" }
Write-Host "$editor $($argv -join ' ')"
if ($DryRun) { exit 0 }
if (-not $env:CARGO_TARGET_DIR) { $env:CARGO_TARGET_DIR = Join-Path $root 'target' }
Push-Location $root
try {
    foreach ($s in $steps) {
        $exe = $s[1]; $sargs = $s[2]
        & $exe @sargs
        if ($LASTEXITCODE -ne 0) { throw "rebuilding $($s[0]) failed ($LASTEXITCODE): the run would test stale artifacts" }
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
$empty = @($requested | Where-Object { $g = $_; -not ($tests | Where-Object { $_.Test -eq $g -or $_.Test.StartsWith("$g.") }) })
# "<TAG> skipped" (UCCONTACT, UCDEEP, UCTERRAIN, UCWITNESS, UCGRANT_GATE, UCRECORDONLY, PACKAGE_RULES, ...).
$skips = @([regex]::Matches($text, '\b([A-Z][A-Z0-9_]{3,})\b[^\r\n]{0,80}?\bskipped\b[^\r\n]*') | ForEach-Object { $_.Value } | Sort-Object -Unique)
$bad | Format-Table -AutoSize | Out-Host
if ($empty) { "requested groups that ran no test: $($empty -join ', ')" }
if ($skips) { "tests that skipped their checks:"; $skips | ForEach-Object { "  $_" } }
"exit=$($p.ExitCode) tests=$($tests.Count) failed=$($bad.Count) empty_groups=$($empty.Count) skipped=$($skips.Count) seconds=$([int]((Get-Date) - $start).TotalSeconds) log=$log"
if ($p.ExitCode -ne 0 -or $tests.Count -eq 0 -or $bad.Count -or $empty.Count -or ($skips.Count -and -not $AllowSkips)) { 'FAIL'; exit 1 }
'PASS'
exit 0
