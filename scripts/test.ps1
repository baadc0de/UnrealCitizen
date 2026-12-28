# Fast, change-aware Rust tests with cargo-nextest (https://nexte.st; docs/development/testing.md).
#
#   powershell -ExecutionPolicy Bypass -File scripts/test.ps1               # the quick profile on the crates a change
#        since origin/main can affect: their own files, the files outside their src/ they read (fixtures, corpus,
#        game configuration, other crates' test data), and every workspace crate depending on them
#   ... -Package uc-rules -Test walk_exit           # THE INNER LOOP: build and run one integration test binary
#   ... -Package uc-rules -Test walk_exit,walk_start -Lib    # several, and the crate's unit tests
#   ... -Package uc-rules -Expr 'binary(=walk_exit)'   # the same as -Test walk_exit (derived; see below)
#   ... -Expr 'binary(/^walk/)'                     # a nextest filterset within the selected scope
#   ... -Full                                       # every workspace test, the default profile (before a push)
#   ... -Base HEAD                                  # uncommitted changes only (another base: -Base HEAD~1)
#   ... -Why                                        # print why each crate was selected
#   ... -DryRun                                     # print the command only
#   ... -Profile archive -Package scviewer-core -Test world_pack -Pass '--run-ignored only'   # real-pack tests
#
# -Test <name>[,<name>] and -Lib go to nextest as `--test <name>` / `--lib`, with -Package: cargo then BUILDS only
# those test binaries. A filterset alone (-Expr) only chooses what runs: nextest still builds every test binary of
# every selected package (uc-rules has 30). When -Expr is exactly `binary(=<name>)` and -Package names one crate,
# the build is narrowed the same way, from the cargo target of that name in the crate (cargo metadata): `--test <name>`
# for an integration test, `--lib` for the library's unit tests, `--bin <name>` for an executable's (scviewer-cli has
# two executables and no library).
# -Filter <substring> narrows to matching test names; -Pass '<args>' hands further arguments to nextest, split on
# spaces. CARGO_TARGET_DIR is this checkout's ./target unless already set (scripts/lib/target.ps1); it and the tool
# variables below are set for the script's cargo calls only and put back afterwards. At most two cargo builds
# at a time across agents (AGENTS.md, "Building").
#
# Tools. The scbridge-ffi C-runner test launches python3, Git's bash and rg. The script resolves each to a full path
# (scripts/lib/tools.ps1: never the Store stub or the WSL launcher under WindowsApps / System32) and hands them to
# the test, so the result does not depend on the launching shell. -Full refuses to start without them; an iteration
# run only warns.
param(
    [string]$Base = 'origin/main',
    [string]$Expr = '',
    [string]$Package = '',
    [string]$Test = '',
    [switch]$Lib,
    [string]$Profile = '',
    [switch]$Full,
    [switch]$DryRun,
    [switch]$Why,
    [string]$Filter = '',
    [string]$Pass = ''
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
. "$PSScriptRoot\lib\affected.ps1"
. "$PSScriptRoot\lib\target.ps1"
. "$PSScriptRoot\lib\tools.ps1"
# What the script's cargo calls run with; the caller's environment is restored after each (scripts/lib/target.ps1).
$cargoEnv = @{ CARGO_TARGET_DIR = (Get-CargoTargetDir -Root $root) }
if (-not (Get-Command cargo-nextest -ErrorAction SilentlyContinue)) {
    throw 'cargo-nextest is not installed: see docs/development/testing.md (prebuilt binary from https://get.nexte.st)'
}
$packages = @($Package -split '[,\s]+' | Where-Object { $_ })
$tests = @($Test -split '[,\s]+' | Where-Object { $_ })

# The tools the C-runner test launches, by full path (the gate requires them; iterating only warns).
try {
    $tools = Get-CTestTools
    $cargoEnv['SCBRIDGE_CTEST_PYTHON'] = $tools.Python
    $cargoEnv['SCBRIDGE_CTEST_BASH'] = $tools.Bash
    $cargoEnv['SCBRIDGE_CTEST_PATH'] = $tools.PathPrefix
    if ($Full -or $Why) { Write-Host "tools: python3=$($tools.Python) bash=$($tools.Bash) rg=$($tools.Rg)" }
} catch {
    if ($Full) { throw "-Full: $($_.Exception.Message)" }
    Write-Host "warning: $($_.Exception.Message) scbridge-ffi's shell test will fail if it is selected."
}

if ($Full) {
    # The gate runs everything, on the default profile: nothing may narrow it.
    $narrowing = @(@{ N = '-Package'; V = $Package }, @{ N = '-Expr'; V = $Expr }, @{ N = '-Filter'; V = $Filter },
                   @{ N = '-Test'; V = $Test }, @{ N = '-Lib'; V = $Lib.IsPresent },
                   @{ N = '-Pass'; V = $Pass }, @{ N = '-Profile'; V = $(if ($Profile -and $Profile -ne 'default') { $Profile }) }) |
        Where-Object { $_.V } | ForEach-Object { $_.N }
    if ($narrowing) { throw "-Full runs every workspace test on the default profile; it takes no $($narrowing -join ', ')" }
    # The viewer crates' archive tests return early without the installed Data.p4k: the gate requires it, so a
    # missing archive cannot certify them.
    if (-not $DryRun) {
        Push-Location $root
        $saved = Enter-ScriptEnvironment $cargoEnv
        # Judged by its exit code (a stderr line under Stop would be a terminating error in Windows PowerShell).
        $ErrorActionPreference = 'Continue'
        try { $p4k = & cargo run -q --locked -p scbridge-ffi --example discover 2>$null; $found = $global:LASTEXITCODE } finally { $ErrorActionPreference = 'Stop'; Exit-ScriptEnvironment $saved; Pop-Location }
        if ($found -ne 0) { throw "-Full needs the installed Data.p4k (scbridge-ffi's discover example exited $found): the archive tests would pass without checking" }
        Write-Host "archive: $p4k"
    }
} elseif (($tests -or $Lib) -and -not $packages) {
    throw '-Test and -Lib narrow the build of the crates -Package names: give -Package <crate>'
}

# A filterset that names exactly one binary of one crate narrows the build too: to the crate's cargo targets of that
# name, by their kind (a name no target has narrows nothing; nextest then reports the filter).
$bins = @()
if (-not $tests -and -not $Lib -and $packages.Count -eq 1 -and $Expr -match '^\s*binary\(\s*=\s*([\w-]+)\s*\)\s*$') {
    $binary = $Matches[1]
    $meta = (& { $ErrorActionPreference = 'Continue'; & cargo metadata --format-version 1 --no-deps --manifest-path (Join-Path $root 'Cargo.toml') }) | ConvertFrom-Json
    if ($global:LASTEXITCODE -ne 0) { throw 'cargo metadata failed (is the StarBreaker submodule checked out?)' }
    $derived = @()
    foreach ($t in @(($meta.packages | Where-Object { $_.name -eq $packages[0] }).targets)) {
        $kinds = @($t.kind)
        # A library's unit-test binary is named after the crate with underscores, whichever way the target is written.
        if (($kinds | Where-Object { $_ -match '^(lib|rlib|dylib|cdylib|staticlib|proc-macro)$' }) -and ($t.name -replace '-', '_') -eq ($binary -replace '-', '_')) {
            if (-not $Lib) { $Lib = $true; $derived += '--lib' }
        } elseif ($t.name -ne $binary) { continue }
        elseif ($kinds -contains 'test') { $tests += $t.name; $derived += "--test $($t.name)" }
        elseif ($kinds -contains 'bin') { $bins += $t.name; $derived += "--bin $($t.name)" }
    }
    if ($derived) { Write-Host "build narrowed to $($derived -join ' ') (from -Expr '$Expr')" }
}

$argv = @('nextest', 'run')
if ($packages) {
    # An explicit build scope: these packages' test binaries only.
    $argv += @($packages | ForEach-Object { @('-p', $_) })
    # ... and of those, only the named binaries.
    if ($Lib) { $argv += '--lib' }
    $argv += @($tests | ForEach-Object { @('--test', $_) })
    $argv += @($bins | ForEach-Object { @('--bin', $_) })
} elseif ($Full) {
    # --locked: the gate never resolves a lock the build scripts would refuse.
    $argv += @('--workspace', '--locked')
} else {
    $a = Get-AffectedCrates -Root $root -Base $Base
    if ($Why) { $a.Reasons | ForEach-Object { Write-Host "  $_" } }
    if ($a.All) {
        Write-Host 'workspace-wide files changed: every crate'
        $argv += '--workspace'
    } elseif (-not $a.Packages.Count) {
        Write-Host "no change since $Base ($($a.MergeBase)) reaches a Rust crate: nothing to test (use -Full or -Package)"
        exit 0
    } else {
        # Only these packages' test binaries are built: `--workspace` with a filterset would still build every test
        # binary, the viewer's (StarBreaker) among them.
        Write-Host "changed crates: $($a.Changed -join ', ')"
        Write-Host "testing: $($a.Packages -join ', ')"
        $argv += @($a.Packages | ForEach-Object { @('-p', $_) })
    }
}
if (-not $Profile) { $Profile = if ($Full) { 'default' } else { 'quick' } }
$argv += @('--profile', $Profile)
if ($Expr) { $argv += @('-E', $Expr) }
if ($Filter) { $argv += $Filter }
$argv += @($Pass -split ' ' | Where-Object { $_ })
Write-Host "cargo $($argv -join ' ')"
if ($DryRun) { exit 0 }
$start = Get-Date
Push-Location $root
$saved = Enter-ScriptEnvironment $cargoEnv
# cargo and nextest report on stderr and through the exit code: with this script's error stream redirected by an
# in-process caller, Windows PowerShell would turn the first such line into a terminating error under Stop.
$ErrorActionPreference = 'Continue'
try { & cargo @argv; $code = $global:LASTEXITCODE } finally { $ErrorActionPreference = 'Stop'; Exit-ScriptEnvironment $saved; Pop-Location }
Write-Host "test.ps1: exit=$code seconds=$([int]((Get-Date) - $start).TotalSeconds) (build and run)"
exit $code
