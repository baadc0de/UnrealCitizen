# Bounds a cargo target directory by removing stale build variants (AGENTS.md "Building").
#
# cargo 1.100 keeps every unit of a package under <target>/<profile>/build/<package>/<hash>/ (fingerprint + out);
# `cargo sweep --maxsize` does not know that layout and cleans nothing. A package collects one <hash> directory per
# unit (the library, each test binary, the build script) and per variant of it: another checkout's path, another
# feature set, other flags, another lock file. Only the newest variant of a unit is ever `Fresh` again.
#
#   powershell -ExecutionPolicy Bypass -File scripts/prune_target.ps1            # dry run on this checkout's ./target
#   ... -Apply                                   # remove what the dry run lists
#   ... -Target C:\path\to\target -Apply         # another target directory
#   ... -Hours 48                                # keep everything written in the last 48 hours (default 24)
#   ... -AllPackages                             # registry dependencies as well (default: workspace packages only;
#                                                # two versions of one dependency share a directory and would
#                                                # evict each other)
#
# A variant directory is removed when BOTH hold:
#   - no file in it was written in the last -Hours hours (a build in use today is never touched), and
#   - it is not the newest variant of its unit (same fingerprint name, features, target kind, profile, flags), or it
#     is older than -MaxAgeDays (default 14; 0 disables).
# Directories without a fingerprint (build scripts' OUT_DIRs) are kept. `incremental` directories are removed whole
# (incremental compilation is off in the dev profile). Uplifted artifacts (<profile>/*.exe, *.dll, examples) stay.
# Removing a variant can only cost a rebuild: cargo checks fingerprints before it uses anything.
#
# Each profile directory's cargo locks are taken for the time it is pruned; a profile a build holds is skipped and
# the script exits 2. Never the whole target, never `cargo clean`.
param(
    [string]$Target = '',
    [double]$Hours = 24,
    [int]$MaxAgeDays = 14,
    [switch]$Apply,
    [switch]$AllPackages,
    [switch]$Quiet
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
if (-not $Target) { $Target = Join-Path $root 'target' }
if (-not (Test-Path -LiteralPath $Target -PathType Container)) { throw "no target directory at $Target" }
$Target = (Resolve-Path -LiteralPath $Target).Path
if (-not (Test-Path -LiteralPath (Join-Path $Target 'CACHEDIR.TAG'))) {
    throw "$Target has no CACHEDIR.TAG: not a cargo target directory, nothing is removed"
}
$now = [DateTime]::UtcNow
$recent = $now.AddHours(-$Hours)
$oldest = if ($MaxAgeDays -gt 0) { $now.AddDays(-$MaxAgeDays) } else { [DateTime]::MinValue }

function Get-DirStat([string]$Path) {
    # Size and newest write time of a directory tree.
    $size = [long]0; $newest = [DateTime]::MinValue
    foreach ($f in [IO.Directory]::EnumerateFiles($Path, '*', [IO.SearchOption]::AllDirectories)) {
        $i = New-Object IO.FileInfo $f
        $size += $i.Length
        if ($i.LastWriteTimeUtc -gt $newest) { $newest = $i.LastWriteTimeUtc }
    }
    [pscustomobject]@{ Size = $size; Newest = $newest }
}
function Format-GB([long]$Bytes) { '{0:N2}' -f ($Bytes / 1GB) }

# The workspace's package names (cargo's directory names are the package names).
$workspace = @{}
if (-not $AllPackages) {
    Push-Location $root
    try { $meta = & cargo metadata --no-deps --format-version 1 --offline 2>$null | ConvertFrom-Json } finally { Pop-Location }
    if (-not $meta) { throw 'cargo metadata failed: cannot tell workspace packages from dependencies (use -AllPackages to prune both)' }
    $meta.packages | ForEach-Object { $workspace[$_.name] = $true }
}

# Profile directories: every directory under the target that holds a `build` directory (debug, release, writer,
# <triple>/debug, ...).
$profiles = @(Get-ChildItem -LiteralPath $Target -Directory -Recurse -Depth 2 -Filter build |
    Where-Object { $_.Parent.FullName -ne $Target -and $_.Parent.Name -ne 'build' } | ForEach-Object { $_.Parent.FullName })

$total = [long]0; $removedBytes = [long]0; $removedCount = 0; $failed = 0; $busy = @()
$rows = @()
foreach ($profileDir in $profiles) {
    $rel = $profileDir.Substring($Target.Length).TrimStart('\')
    # cargo locks the whole file; an exclusive byte-range lock on the same file conflicts with it, and makes a build
    # that starts meanwhile wait ("Blocking waiting for file lock") instead of reading half-removed directories.
    $locks = @(); $held = $false
    foreach ($name in '.cargo-lock', '.cargo-build-lock', '.cargo-artifact-lock') {
        $lockPath = Join-Path $profileDir $name
        if (-not (Test-Path -LiteralPath $lockPath)) { continue }
        try {
            $fs = [IO.File]::Open($lockPath, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::ReadWrite)
            try { $fs.Lock(0, [long]::MaxValue); $locks += $fs } catch { $fs.Dispose(); throw }
        } catch { $held = $true; break }
    }
    try {
        if ($held) {
            $busy += $rel
            Write-Host "BUSY $rel : a cargo build holds its lock; skipped"
            continue
        }
        $incremental = Join-Path $profileDir 'incremental'
        if (Test-Path -LiteralPath $incremental) {
            $s = Get-DirStat $incremental
            $total += $s.Size
            $rows += [pscustomobject]@{ Profile = $rel; Package = '(incremental)'; Variants = 1; Remove = 1; Bytes = $s.Size; RemoveBytes = $s.Size }
            if ($Apply) {
                try { [IO.Directory]::Delete($incremental, $true); $removedBytes += $s.Size; $removedCount++ }
                catch { $failed++; Write-Host "  could not remove $incremental : $($_.Exception.Message)" }
            } else { $removedBytes += $s.Size; $removedCount++ }
        }
        foreach ($pkg in Get-ChildItem -LiteralPath (Join-Path $profileDir 'build') -Directory) {
            $variants = @()
            foreach ($v in Get-ChildItem -LiteralPath $pkg.FullName -Directory) {
                $s = Get-DirStat $v.FullName
                $key = $null
                $fp = Join-Path $v.FullName 'fingerprint'
                if (Test-Path -LiteralPath $fp) {
                    $parts = foreach ($j in Get-ChildItem -LiteralPath $fp -Filter *.json | Sort-Object Name) {
                        $unit = $j.BaseName
                        try {
                            $d = Get-Content -LiteralPath $j.FullName -Raw | ConvertFrom-Json
                            "$unit|$($d.features)|$($d.target)|$($d.profile)|$($d.rustflags -join ' ')|$($d.compile_kind)"
                        } catch { "$unit|?" }
                    }
                    if ($parts) { $key = $parts -join ';' }
                }
                $variants += [pscustomobject]@{ Path = $v.FullName; Size = $s.Size; Newest = $s.Newest; Key = $key }
            }
            $pkgBytes = ($variants | Measure-Object Size -Sum).Sum
            if (-not $pkgBytes) { $pkgBytes = 0 }
            $total += $pkgBytes
            if (-not $AllPackages -and -not $workspace.ContainsKey($pkg.Name)) { continue }
            $remove = @()
            foreach ($g in $variants | Where-Object { $_.Key } | Group-Object Key) {
                $ordered = @($g.Group | Sort-Object Newest -Descending)
                for ($i = 0; $i -lt $ordered.Count; $i++) {
                    $v = $ordered[$i]
                    if ($v.Newest -ge $recent) { continue }                    # written today: in use
                    if ($i -gt 0 -or $v.Newest -lt $oldest) { $remove += $v }  # superseded, or past the age cap
                }
            }
            $bytes = [long]0
            foreach ($v in $remove) {
                if ($Apply) {
                    try { [IO.Directory]::Delete($v.Path, $true); $bytes += $v.Size; $removedCount++ }
                    catch { $failed++; Write-Host "  could not remove $($v.Path) : $($_.Exception.Message)" }
                } else { $bytes += $v.Size; $removedCount++ }
            }
            $removedBytes += $bytes
            if ($remove.Count) {
                $rows += [pscustomobject]@{ Profile = $rel; Package = $pkg.Name; Variants = $variants.Count; Remove = $remove.Count; Bytes = $pkgBytes; RemoveBytes = $bytes }
            }
        }
    } finally {
        foreach ($fs in $locks) { try { $fs.Unlock(0, [long]::MaxValue) } catch {}; $fs.Dispose() }
    }
}

$verb = if ($Apply) { 'removed' } else { 'would remove' }
if (-not $Quiet) {
    $rows | Sort-Object RemoveBytes -Descending | Select-Object -First 40 | ForEach-Object {
        Write-Host ('  {0,-34} {1,-22} {2,4} of {3,4} variants  {4,7} of {5,7} GB' -f $_.Profile, $_.Package, $_.Remove, $_.Variants, (Format-GB $_.RemoveBytes), (Format-GB $_.Bytes))
    }
    if ($rows.Count -gt 40) { Write-Host "  ... and $($rows.Count - 40) smaller rows" }
}
# `build` and `incremental` are what grows; the uplifted artifacts beside them are not measured.
Write-Host ("PRUNE_TARGET target={0} mode={1} build_gb_before={2} {3}_gb={4} build_gb_after={5} directories={6} failed={7} busy={8} hours={9} max_age_days={10}" -f `
    $Target, $(if ($Apply) { 'apply' } else { 'dry-run' }), (Format-GB $total), $verb.Replace(' ', '_'), (Format-GB $removedBytes),
    (Format-GB ($total - $removedBytes)), $removedCount, $failed, $busy.Count, $Hours, $MaxAgeDays)
if (-not $Apply) { Write-Host 'dry run: nothing was removed (-Apply removes)' }
if ($busy.Count -or $failed) { exit 2 }
