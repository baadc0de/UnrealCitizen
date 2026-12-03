# Fast, change-aware Rust tests with cargo-nextest (https://nexte.st; AGENTS.md "Testing").
#
#   powershell -File scripts/test.ps1                       # tests of the crates changed since origin/main, and of every
#                                                           # crate depending on them (nextest's rdeps), quick profile
#   powershell -File scripts/test.ps1 -Expr 'binary(/^walk/)'        # a nextest filterset within the changed crates
#   powershell -File scripts/test.ps1 -Package uc-rules -Expr 'binary(=walk_exit)'   # an explicit build scope
#   powershell -File scripts/test.ps1 -Full                 # every workspace test, default profile (before a push)
#   powershell -File scripts/test.ps1 -Base HEAD~1          # changed since another base
#   powershell -File scripts/test.ps1 -DryRun               # print the command only
#
# -Filter <substring> narrows to matching test names; -Pass '<args>' hands further arguments to nextest, split on spaces
# (`--run-ignored`, `only`, `--no-capture`, ...).
# The shared CARGO_TARGET_DIR (./target) is set when unset. One cargo build at a time across agents (AGENTS.md).
param(
    [string]$Base = 'origin/main',
    [string]$Expr = '',
    [string]$Package = '',
    [string]$Profile = '',
    [switch]$Full,
    [switch]$DryRun,
    [string]$Filter = '',
    [string]$Pass = ''
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
if (-not $env:CARGO_TARGET_DIR) { $env:CARGO_TARGET_DIR = Join-Path $root 'target' }
if (-not (Get-Command cargo-nextest -ErrorAction SilentlyContinue)) {
    throw 'cargo-nextest is not installed: see AGENTS.md "Testing" (prebuilt binary from https://get.nexte.st)'
}

$argv = @('nextest', 'run')
if ($Package) {
    # An explicit build scope: these packages' test binaries only.
    $argv += @($Package -split '[,\s]+' | Where-Object { $_ } | ForEach-Object { @('-p', $_) })
} elseif ($Full) {
    $argv += '--workspace'
} else {
    # The crates whose files changed (committed since the merge base, staged, unstaged or untracked).
    $mergeBase = (git -C $root merge-base $Base HEAD).Trim()
    $files = @(git -C $root diff --name-only $mergeBase) + @(git -C $root ls-files --others --exclude-standard)
    $files = $files | Where-Object { $_ } | Sort-Object -Unique
    $crates = @()
    $everything = $false
    $lock = $false
    foreach ($f in $files) {
        if ($f -match '^crates/([^/]+)/') { $crates += $Matches[1] }
        elseif ($f -eq 'Cargo.lock') { $lock = $true }
        elseif ($f -match '^(Cargo\.toml|\.cargo/|\.config/nextest\.toml|rust-toolchain)') { $everything = $true }
        elseif ($f -match '^vendor/StarBreaker') { $everything = $true }
    }
    # A lock file change that comes with a crate manifest change is that crate's; alone it may move any crate.
    if ($lock -and -not ($files | Where-Object { $_ -match '^crates/[^/]+/Cargo\.toml$' })) { $everything = $true }
    $crates = @($crates | Sort-Object -Unique)
    if ($everything) {
        Write-Host 'workspace-wide files changed: every crate'
        $argv += '--workspace'
    } elseif (-not $crates) {
        Write-Host "no Rust crate changed since $Base ($mergeBase): nothing to test (use -Full or -Package)"
        exit 0
    } else {
        # The changed crates and every workspace crate that depends on them (normal, build or dev dependency),
        # transitively. Only these packages' test binaries are built: `--workspace` with a filterset would still
        # build every test binary, the viewer's (StarBreaker) among them.
        $meta = (& cargo metadata --format-version 1 --no-deps --manifest-path (Join-Path $root 'Cargo.toml')) | ConvertFrom-Json
        $byDir = @{}; $users = @{}
        foreach ($p in $meta.packages) {
            $byDir[(Split-Path (Split-Path $p.manifest_path -Parent) -Leaf)] = $p.name
            foreach ($d in $p.dependencies) { if ($d.path) { if (-not $users[$d.name]) { $users[$d.name] = @() }; $users[$d.name] += $p.name } }
        }
        $selected = @{}
        $queue = New-Object System.Collections.Queue
        foreach ($c in $crates) { if ($byDir[$c]) { $queue.Enqueue($byDir[$c]) } }
        while ($queue.Count) {
            $n = $queue.Dequeue()
            if ($selected[$n]) { continue }
            $selected[$n] = $true
            foreach ($u in @($users[$n])) { if ($u -and -not $selected[$u]) { $queue.Enqueue($u) } }
        }
        $packages = @($selected.Keys | Sort-Object)
        Write-Host "changed crates: $($crates -join ', ')"
        Write-Host "testing: $($packages -join ', ')"
        $argv += @($packages | ForEach-Object { @('-p', $_) })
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
