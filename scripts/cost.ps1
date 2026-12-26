# The cost measurement (AGENTS.md "Testing: the fast loop", wide gates): every cost test of the rules crates, in ONE
# release build, one at a time, and one table of what they printed.
#
#   powershell -ExecutionPolicy Bypass -File scripts/cost.ps1              # build, run, print the table
#   ... -Filter flight                           # only cost tests whose name or binary matches
#   ... -Timing                                  # also the live-timing extremes (ucsim; idle machine only)
#   ... -DryRun                                  # print the selection and the command
#   ... -Out out/cost/before.txt                 # also write the table there (compare two runs with a diff)
#
# What a cost test is, by convention (nothing is listed here by file name):
#   - a test whose name contains `cost` (`step_cost_with_1000_flying_ships`, `contact_cost`), `#[ignore]`d or not, or
#   - any test of an integration-test file whose name contains `cost` (crates/<crate>/tests/cost.rs, cost_*.rs),
# in the deterministic crates (the workspace crates that do not depend on the vendored StarBreaker). Each prints its
# result on a line whose first word ends in `COST` (`UCRULES_FLIGHT_STEP_COST ships=1000 ... mean=... p99=...`);
# those lines are the table. A cost test that needs prepared packs prints `skipped` without them and is listed so.
#
# Only the test binaries that hold a cost test are built (--test <file>), with the release profile (thin LTO): the
# numbers are meaningless in a debug build. Run it on an otherwise idle machine; it is a measurement, not a pass/fail
# gate, though a failing cost test fails the script.
param(
    [string]$Filter = '',
    [switch]$Timing,
    [switch]$DryRun,
    [string]$Out = ''
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
. "$PSScriptRoot\lib\target.ps1"
# Before any change of location: a caller's relative CARGO_TARGET_DIR is relative to where the caller stands.
$targetDir = Get-CargoTargetDir -Root $root
if (-not (Get-Command cargo-nextest -ErrorAction SilentlyContinue)) {
    throw 'cargo-nextest is not installed: see AGENTS.md "Testing" (prebuilt binary from https://get.nexte.st)'
}

# The deterministic crates: workspace members without a path dependency (direct or through another member) into vendor/.
$meta = (& { $ErrorActionPreference = 'Continue'; & cargo metadata --format-version 1 --no-deps --manifest-path (Join-Path $root 'Cargo.toml') }) | ConvertFrom-Json
if ($global:LASTEXITCODE -ne 0) { throw 'cargo metadata failed (is the StarBreaker submodule checked out?)' }
$members = @{}; foreach ($p in $meta.packages) { $members[$p.name] = $p }
$vendored = @{}
do {
    $grew = $false
    foreach ($p in $meta.packages) {
        if ($vendored[$p.name]) { continue }
        foreach ($d in $p.dependencies) {
            if (-not $d.path) { continue }
            if ($d.path -match '[\\/]vendor[\\/]' -or $vendored[$d.name]) { $vendored[$p.name] = $true; $grew = $true; break }
        }
    }
} while ($grew)

$select = @()   # package, binary
foreach ($p in $meta.packages | Where-Object { -not $vendored[$_.name] } | Sort-Object name) {
    $tests = Join-Path (Split-Path -Parent $p.manifest_path) 'tests'
    if (-not (Test-Path $tests)) { continue }
    foreach ($f in Get-ChildItem -LiteralPath $tests -File -Filter *.rs | Sort-Object Name) {
        $text = Get-Content -LiteralPath $f.FullName -Raw
        $wanted = $f.BaseName -match 'cost' -or $text -match '(?m)^\s*(pub\s+)?fn\s+\w*cost\w*\s*\('
        if ($Timing -and $text -match 'fn\s+live_deadline_extremes') { $wanted = $true }
        if ($wanted) { $select += [pscustomobject]@{ Package = $p.name; Binary = $f.BaseName } }
    }
}
if (-not $select.Count) { throw 'no cost test found (a test named *cost*, or tests/cost*.rs, in a deterministic crate)' }

# nextest refuses a binary() matcher that matches nothing, so the cost binaries are named one by one.
$terms = @('test(/cost/)') + @($select.Binary | Where-Object { $_ -match 'cost' } | Sort-Object -Unique | ForEach-Object { "binary(=$_)" })
if ($Timing) { $terms += 'test(/live_deadline_extremes/)' }
$expr = $terms -join ' | '
if ($Filter) {
    $named = @("test(/$Filter/)") + @($select.Binary | Where-Object { $_ -match $Filter } | Sort-Object -Unique | ForEach-Object { "binary(=$_)" })
    $expr = "($expr) & ($($named -join ' | '))"
}
$argv = @('nextest', 'run', '--locked', '--cargo-profile', 'release') +
    @($select.Package | Sort-Object -Unique | ForEach-Object { @('-p', $_) }) +
    @($select.Binary | Sort-Object -Unique | ForEach-Object { @('--test', $_) }) +
    # The archive profile: one test at a time, never cut off; --no-capture shows each test's own lines as it runs.
    @('--profile', 'archive', '--run-ignored', 'all', '--no-capture', '-E', $expr)
Write-Host "cost binaries: $(($select | ForEach-Object { "$($_.Package)::$($_.Binary)" }) -join ', ')"
Write-Host "cargo $($argv -join ' ')"
if ($DryRun) { exit 0 }

# Prepared packs come from THIS checkout's prep (game/Content/SCPacks/<scenario>), never from another checkout's
# scratch: uc-rules' walk_real cost test otherwise falls back to a path outside the repository that an older prep
# left behind (packs of another schema fail admission). Without a prep here the test prints `skipped`.
# A caller's own UC_C2_HANGAR_PACKS is kept. Both variables are set for this cargo call only and put back after it
# (scripts/lib/target.ps1): left behind, a later in-process run in another checkout would take this checkout's packs
# and target for the caller's choice, and label their numbers with its own head.
$packs = if ($env:UC_C2_HANGAR_PACKS) { $env:UC_C2_HANGAR_PACKS } else { Join-Path $root 'game\Content\SCPacks\c2_hangar' }
Write-Host "UC_C2_HANGAR_PACKS=$packs$(if (-not (Test-Path $packs)) { ' (not prepared here: that test skips)' })"
$start = Get-Date
Push-Location $root
$saved = Enter-ScriptEnvironment @{ CARGO_TARGET_DIR = $targetDir; UC_C2_HANGAR_PACKS = $packs }
# cargo and nextest report on stderr; under Stop, Windows PowerShell would turn the first such line into an error.
$ErrorActionPreference = 'Continue'
try { $lines = @(& cargo @argv 2>&1 | ForEach-Object { "$_" } | ForEach-Object { Write-Host $_; $_ }); $code = $global:LASTEXITCODE }
finally { Exit-ScriptEnvironment $saved; Pop-Location }
$ErrorActionPreference = 'Stop'

# The table: each cost line under the test that printed it (nextest announces a test with START before its output).
$rows = @(); $current = ''
foreach ($l in $lines) {
    if ($l -match '^\s*START\s+(?:\[[^\]]*\]\s*)?(?:\(\s*\d+/\d+\)\s*)?(.*\S)\s*$') { $current = $Matches[1] -replace '\s+', ' '; continue }
    if ($l -match '^\s*(Summary|PASS|FAIL|SLOW|Starting|Finished|Cancelling)\b') { continue }   # nextest's own lines
    if ($l -match '^(\S*COST\S*)\s+(.*)$') { $rows += [pscustomobject]@{ Test = $current; Measure = $Matches[1]; Result = $Matches[2] } }
    # The walker gate's line (WP-F8 §10 "Cost"; crates/uc-rules/tests/walk_real.rs) predates the COST convention.
    # Matched without its leading micro sign, which the console code page may not carry.
    elseif ($l -match '^\S*\s*per walker-tick\b(.*)$') { $rows += [pscustomobject]@{ Test = $current; Measure = 'WALKER_TICK_COST_US'; Result = $Matches[1].Trim() } }
    # -Timing: ucsim's live-timing extremes (crates/ucsim/tests/session.rs, live_deadline_extremes_on_an_idle_machine):
    # "<n> ticks, worst lateness <ms> ms; <n> intervals, worst error <ms> ms".
    elseif ($l -match '^\s*(\d+ ticks, worst lateness [\d.]+ ms; \d+ intervals, worst error [\d.]+ ms)\s*$') { $rows += [pscustomobject]@{ Test = $current; Measure = 'LIVE_TIMING_EXTREMES'; Result = $Matches[1] } }
    elseif ($l -match '\bskipped\b' -and $current) { $rows += [pscustomobject]@{ Test = $current; Measure = '(skipped)'; Result = $l.Trim() } }
}
$rustc = (& rustc -V)
# The head the numbers belong to, marked when the measured sources are not that commit's. (git's warnings go to
# stderr: the probes run under a Continue of their own scope; Stop is back for the table's file below, whose failure
# to be written must fail the script.)
$head = & { $ErrorActionPreference = 'Continue'; "$((& git -C $root rev-parse --short HEAD))$(if (& git -C $root status --porcelain -- crates Cargo.lock Cargo.toml) { '+dirty' })" }
$measures = @($rows | Where-Object Measure -ne '(skipped)').Count
# A run that measured nothing is not a measurement, whatever the tests' exit (every selected test skipped, or printed
# no line this table knows).
if ($code -eq 0 -and $measures -eq 0) { $code = 1 }
$table = @("COST TABLE  $(Get-Date -Format 'yyyy-MM-dd HH:mm')  $rustc  release  head=$head  cpus=$([Environment]::ProcessorCount)")
$table += $rows | ForEach-Object { '{0,-34} {1}   [{2}]' -f $_.Measure, $_.Result, $_.Test }
$table += "COST exit=$code measures=$measures skipped=$(@($rows | Where-Object Measure -eq '(skipped)').Count) seconds=$([int]((Get-Date) - $start).TotalSeconds)"
''
$table
if ($Out) {
    $path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
    New-Item -ItemType Directory -Force (Split-Path -Parent $path) -ErrorAction Stop | Out-Null
    Set-Content -LiteralPath $path -Value $table -Encoding utf8 -ErrorAction Stop
}
exit $code
