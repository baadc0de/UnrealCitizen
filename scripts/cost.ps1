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
$null = Set-CargoTargetDir -Root $root
if (-not (Get-Command cargo-nextest -ErrorAction SilentlyContinue)) {
    throw 'cargo-nextest is not installed: see AGENTS.md "Testing" (prebuilt binary from https://get.nexte.st)'
}

# The deterministic crates: workspace members without a path dependency (direct or through another member) into vendor/.
$meta = (& cargo metadata --format-version 1 --no-deps --manifest-path (Join-Path $root 'Cargo.toml')) | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw 'cargo metadata failed (is the StarBreaker submodule checked out?)' }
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

$expr = 'test(/cost/) | binary(/cost/)'
if ($Timing) { $expr += ' | test(/live_deadline_extremes/)' }
if ($Filter) { $expr = "($expr) & (test(/$Filter/) | binary(/$Filter/))" }
$argv = @('nextest', 'run', '--locked', '--cargo-profile', 'release') +
    @($select.Package | Sort-Object -Unique | ForEach-Object { @('-p', $_) }) +
    @($select.Binary | Sort-Object -Unique | ForEach-Object { @('--test', $_) }) +
    # The archive profile: one test at a time, never cut off; --no-capture shows each test's own lines as it runs.
    @('--profile', 'archive', '--run-ignored', 'all', '--no-capture', '-E', $expr)
Write-Host "cost binaries: $(($select | ForEach-Object { "$($_.Package)::$($_.Binary)" }) -join ', ')"
Write-Host "cargo $($argv -join ' ')"
if ($DryRun) { exit 0 }

$start = Get-Date
Push-Location $root
# cargo and nextest report on stderr; under Stop, Windows PowerShell would turn the first such line into an error.
$ErrorActionPreference = 'Continue'
try { $lines = @(& cargo @argv 2>&1 | ForEach-Object { "$_" } | ForEach-Object { Write-Host $_; $_ }); $code = $LASTEXITCODE } finally { Pop-Location }
$ErrorActionPreference = 'Stop'

# The table: each cost line under the test that printed it (nextest announces a test with START before its output).
$rows = @(); $current = ''
foreach ($l in $lines) {
    if ($l -match '^\s*START\s+(.*\S)\s*$') { $current = $Matches[1] -replace '\s+', ' '; continue }
    if ($l -match '^(\S*COST\S*)\s+(.*)$') { $rows += [pscustomobject]@{ Test = $current; Measure = $Matches[1]; Result = $Matches[2] } }
    elseif ($l -match '\bskipped\b' -and $current) { $rows += [pscustomobject]@{ Test = $current; Measure = '(skipped)'; Result = $l.Trim() } }
}
$rustc = (& rustc -V)
$table = @("COST TABLE  $(Get-Date -Format 'yyyy-MM-dd HH:mm')  $rustc  release  head=$((& git -C $root rev-parse --short HEAD))  cpus=$([Environment]::ProcessorCount)")
$table += $rows | ForEach-Object { '{0,-34} {1}   [{2}]' -f $_.Measure, $_.Result, $_.Test }
$table += "COST exit=$code measures=$(@($rows | Where-Object Measure -ne '(skipped)').Count) seconds=$([int]((Get-Date) - $start).TotalSeconds)"
''
$table
if ($Out) {
    $path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
    New-Item -ItemType Directory -Force (Split-Path -Parent $path) | Out-Null
    Set-Content -LiteralPath $path -Value $table -Encoding utf8
}
exit $code
