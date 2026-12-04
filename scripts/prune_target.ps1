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
# Only a recognised cargo profile is pruned: a directory directly under the target, or under a target-triple directory
# there, that holds cargo's own `.cargo-lock` beside a `build` directory. Its cargo locks are taken first and held
# while it is pruned; a profile a build holds is skipped and the script exits 2, and a directory without the lock
# file (a scratch directory, a restored copy) is not a profile and is left alone. Nothing is reached through a
# junction or a symbolic link: a profile, `build`, `incremental`, package or variant directory that is one, or that
# holds one, is skipped and reported (it is another directory's content, under locks this run does not hold).
# Never the whole target, never `cargo clean`.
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

function Test-Reparse([string]$Path) {
    [bool]((Get-Item -LiteralPath $Path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)
}
function Get-DirStat([string]$Path) {
    # Size and newest write time of a directory tree, and whether it is or holds a reparse point (a junction, a
    # symbolic link). A reparse point is never entered.
    $size = [long]0; $newest = [DateTime]::MinValue; $reparse = Test-Reparse $Path
    $stack = New-Object System.Collections.Stack
    if (-not $reparse) { $stack.Push((New-Object IO.DirectoryInfo $Path)) }
    while ($stack.Count) {
        foreach ($e in $stack.Pop().EnumerateFileSystemInfos()) {
            if ($e.Attributes -band [IO.FileAttributes]::ReparsePoint) { $reparse = $true }
            elseif ($e.Attributes -band [IO.FileAttributes]::Directory) { $stack.Push($e) }
            else {
                $size += $e.Length
                if ($e.LastWriteTimeUtc -gt $newest) { $newest = $e.LastWriteTimeUtc }
            }
        }
    }
    [pscustomobject]@{ Size = $size; Newest = $newest; Reparse = $reparse }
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

# Profile directories: <target>/<profile> and <target>/<triple>/<profile> (debug, release, writer, ...), recognised by
# cargo's own lock file beside a `build` directory. No link on the way to one, and none followed while looking.
$skipped = @()
$profiles = @()
foreach ($top in Get-ChildItem -LiteralPath $Target -Directory -Force) {
    if (Test-Reparse $top.FullName) { $skipped += "$($top.Name) (a link)"; continue }
    $candidates = @($top) + @(Get-ChildItem -LiteralPath $top.FullName -Directory -Force | Where-Object { $_.Name -ne 'build' })
    foreach ($c in $candidates) {
        $build = Join-Path $c.FullName 'build'
        if (-not (Test-Path -LiteralPath $build -PathType Container)) { continue }
        $name = $c.FullName.Substring($Target.Length).TrimStart('\')
        if (Test-Reparse $c.FullName) { $skipped += "$name (a link)" }
        elseif (Test-Reparse $build) { $skipped += "$name\build (a link)" }
        elseif (-not (Test-Path -LiteralPath (Join-Path $c.FullName '.cargo-lock') -PathType Leaf)) { $skipped += "$name (no .cargo-lock: not a cargo profile)" }
        else { $profiles += $c.FullName }
    }
}

$total = [long]0; $removedBytes = [long]0; $removedCount = 0; $failed = 0; $busy = @()
$rows = @()
foreach ($profileDir in $profiles) {
    $rel = $profileDir.Substring($Target.Length).TrimStart('\')
    # cargo locks the whole file; an exclusive byte-range lock on the same file conflicts with it, and makes a build
    # that starts meanwhile wait ("Blocking waiting for file lock") instead of reading half-removed directories.
    # `.cargo-lock` is there (the profile was recognised by it); the finer locks are taken where cargo made them.
    $locks = @(); $held = $false
    foreach ($name in '.cargo-lock', '.cargo-build-lock', '.cargo-artifact-lock') {
        $lockPath = Join-Path $profileDir $name
        if (-not (Test-Path -LiteralPath $lockPath -PathType Leaf)) { if ($name -eq '.cargo-lock') { $held = $true; break }; continue }
        try {
            $fs = [IO.File]::Open($lockPath, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::ReadWrite)
            try { $fs.Lock(0, [long]::MaxValue); $locks += $fs } catch { $fs.Dispose(); throw }
        } catch { $held = $true; break }
    }
    try {
        if ($held -or -not $locks.Count) {
            $busy += $rel
            Write-Host "BUSY $rel : its cargo lock could not be taken (a build holds it, or it is gone); skipped"
            continue
        }
        $incremental = Join-Path $profileDir 'incremental'
        $s = if (Test-Path -LiteralPath $incremental -PathType Container) { Get-DirStat $incremental } else { $null }
        if ($s -and $s.Reparse) { $skipped += "$rel\incremental (is or holds a link)" }
        elseif ($s) {
            $total += $s.Size
            $rows += [pscustomobject]@{ Profile = $rel; Package = '(incremental)'; Variants = 1; Remove = 1; Bytes = $s.Size; RemoveBytes = $s.Size }
            if ($Apply) {
                try { [IO.Directory]::Delete($incremental, $true); $removedBytes += $s.Size; $removedCount++ }
                catch { $failed++; Write-Host "  could not remove $incremental : $($_.Exception.Message)" }
            } else { $removedBytes += $s.Size; $removedCount++ }
        }
        foreach ($pkg in Get-ChildItem -LiteralPath (Join-Path $profileDir 'build') -Directory -Force) {
            # A package directory that is a link holds another target's variants, under that target's locks.
            if (Test-Reparse $pkg.FullName) { $skipped += "$rel\build\$($pkg.Name) (a link)"; continue }
            $variants = @()
            foreach ($v in Get-ChildItem -LiteralPath $pkg.FullName -Directory -Force) {
                $s = Get-DirStat $v.FullName
                if ($s.Reparse) { $skipped += "$rel\build\$($pkg.Name)\$($v.Name) (is or holds a link)"; continue }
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
foreach ($s in $skipped) { Write-Host "SKIPPED $s : left alone" }
# `build` and `incremental` are what grows; the uplifted artifacts beside them are not measured.
Write-Host ("PRUNE_TARGET target={0} mode={1} build_gb_before={2} {3}_gb={4} build_gb_after={5} directories={6} failed={7} busy={8} skipped={11} hours={9} max_age_days={10}" -f `
    $Target, $(if ($Apply) { 'apply' } else { 'dry-run' }), (Format-GB $total), $verb.Replace(' ', '_'), (Format-GB $removedBytes),
    (Format-GB ($total - $removedBytes)), $removedCount, $failed, $busy.Count, $Hours, $MaxAgeDays, $skipped.Count)
if (-not $Apply) { Write-Host 'dry run: nothing was removed (-Apply removes)' }
if ($busy.Count -or $failed) { exit 2 }
