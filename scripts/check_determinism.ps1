# Compare every ordered bot output line, including pack identities, contact probes and tick witnesses.
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$oldFlags = $env:CARGO_ENCODED_RUSTFLAGS
$oldTargetDir = $env:CARGO_TARGET_DIR
$oldToolchain = $env:RUSTUP_TOOLCHAIN
Push-Location $root
try {
    if (!$env:CARGO_TARGET_DIR) {
        # Worktrees share the main checkout's Cargo artifacts.
        $gitDir = git rev-parse --path-format=absolute --git-common-dir
        if ($LASTEXITCODE -ne 0) { throw 'Cannot locate the shared Cargo target directory' }
        $env:CARGO_TARGET_DIR = Join-Path (Split-Path -Parent $gitDir) 'target'
    }
    $env:RUSTUP_TOOLCHAIN = $null
    $env:CARGO_ENCODED_RUSTFLAGS = '-Ctarget-cpu=x86-64'
    $flags = @('--locked', '--no-default-features', '--target', 'x86_64-pc-windows-msvc')
    & cargo test @flags -p uc-bot --test cli | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Windows perturbation check failed' }
    $windows = @(& cargo run -q @flags -p uc-bot)
    $windowsExit = $LASTEXITCODE
    $linux = @(& "$PSScriptRoot/build_linux.ps1")
    $linuxExit = $LASTEXITCODE

    $equal = $true
    $rows = for ($i = 0; $i -lt [Math]::Max($windows.Count, $linux.Count); $i++) {
        $win = [string]$windows[$i]
        $lin = [string]$linux[$i]
        $match = $i -lt $windows.Count -and $i -lt $linux.Count -and
            [string]::Equals($win, $lin, [StringComparison]::Ordinal)
        if (!$match) {
            $equal = $false
            Write-Host "Windows[$i] $win"
            Write-Host "Linux[$i]   $lin"
        }
        $record = $win
        if (!$record) { $record = $lin }
        if ($record -match '^(\S+) (\d+) ([0-9a-f]{64}) ([0-9a-f]{64})( [0-9a-f]{64})?$') {
            [pscustomobject]@{ Case=$Matches[1]; Tick=$Matches[2]; State=$Matches[3].Substring(0,12); Receipts=$Matches[4].Substring(0,12); Equal=$match }
        } else {
            $label = if ($i -eq 0) { 'identities' } else { $record }
            [pscustomobject]@{ Case=$label; Tick=''; State=''; Receipts=''; Equal=$match }
        }
    }
    $rows | Format-Table -AutoSize | Out-Host
    if (!$equal -or $windowsExit -ne 0 -or $linuxExit -ne 0 -or
        !$windows.Count -or $windows[-1] -cnotmatch '^PASS [1-9]\d* cases [1-9]\d* ticks$') {
        throw "Determinism check failed (Windows exit $windowsExit, Linux exit $linuxExit)"
    }
} finally {
    $env:CARGO_ENCODED_RUSTFLAGS = $oldFlags
    $env:CARGO_TARGET_DIR = $oldTargetDir
    $env:RUSTUP_TOOLCHAIN = $oldToolchain
    Pop-Location
}
