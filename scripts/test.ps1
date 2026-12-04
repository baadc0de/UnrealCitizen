# Fast, change-aware Rust tests with cargo-nextest (https://nexte.st; AGENTS.md "Testing: the fast loop").
#
#   powershell -ExecutionPolicy Bypass -File scripts/test.ps1               # the quick profile on the crates a change
#        since origin/main can affect: their own files, the files outside their src/ they read (fixtures, corpus,
#        game configuration, other crates' test data), and every workspace crate depending on them
#   ... -Expr 'binary(/^walk/)'                     # a nextest filterset within that scope
#   ... -Package uc-rules -Expr 'binary(=walk_exit)'   # an explicit build scope (comma-separated packages)
#   ... -Full                                       # every workspace test, the default profile (before a push)
#   ... -Base HEAD                                  # uncommitted changes only (another base: -Base HEAD~1)
#   ... -Why                                        # print why each crate was selected
#   ... -DryRun                                     # print the command only
#   ... -Profile archive -Package scviewer-core -Expr 'binary(=world_pack)' -Pass '--run-ignored only'   # real-pack tests
#
# -Filter <substring> narrows to matching test names; -Pass '<args>' hands further arguments to nextest, split on
# spaces. The shared CARGO_TARGET_DIR (./target) is set when unset. One cargo build at a time across agents.
param(
    [string]$Base = 'origin/main',
    [string]$Expr = '',
    [string]$Package = '',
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
if (-not $env:CARGO_TARGET_DIR) { $env:CARGO_TARGET_DIR = Join-Path $root 'target' }
if (-not (Get-Command cargo-nextest -ErrorAction SilentlyContinue)) {
    throw 'cargo-nextest is not installed: see AGENTS.md "Testing" (prebuilt binary from https://get.nexte.st)'
}

if ($Full) {
    # The gate runs everything, on the default profile: nothing may narrow it.
    $narrowing = @(@{ N = '-Package'; V = $Package }, @{ N = '-Expr'; V = $Expr }, @{ N = '-Filter'; V = $Filter },
                   @{ N = '-Pass'; V = $Pass }, @{ N = '-Profile'; V = $(if ($Profile -and $Profile -ne 'default') { $Profile }) }) |
        Where-Object { $_.V } | ForEach-Object { $_.N }
    if ($narrowing) { throw "-Full runs every workspace test on the default profile; it takes no $($narrowing -join ', ')" }
    # The viewer crates' archive tests return early without the installed Data.p4k: the gate requires it, so a
    # missing archive cannot certify them.
    if (-not $DryRun) {
        Push-Location $root
        try { $p4k = & cargo run -q --locked -p scbridge-ffi --example discover 2>$null; $found = $LASTEXITCODE } finally { Pop-Location }
        if ($found -ne 0) { throw "-Full needs the installed Data.p4k (scbridge-ffi's discover example exited $found): the archive tests would pass without checking" }
        Write-Host "archive: $p4k"
    }
}
$argv = @('nextest', 'run')
if ($Package) {
    # An explicit build scope: these packages' test binaries only.
    $argv += @($Package -split '[,\s]+' | Where-Object { $_ } | ForEach-Object { @('-p', $_) })
} elseif ($Full) {
    $argv += '--workspace'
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
Push-Location $root
try { & cargo @argv; $code = $LASTEXITCODE } finally { Pop-Location }
exit $code
