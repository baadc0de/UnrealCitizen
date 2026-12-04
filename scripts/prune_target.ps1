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
#   - it is not the newest variant of its unit (same fingerprint name, features, target kind, profile, flags). The
#     newest variant of a unit is never removed, however old it is.
# Only what cargo made is a variant: a directory named by a unit hash (16 hex digits) whose `fingerprint` holds only
# cargo's unit fingerprints. Any other directory in a package directory is reported and left alone, and directories
# without a fingerprint (build scripts' OUT_DIRs) are kept. rustc's incremental caches
# (`incremental\<crate>-<id>\s-...`; incremental compilation is off in the dev profile) are removed when the whole
# directory is rustc's session layout; one holding any other file or directory, at any level, is kept. Uplifted artifacts (<profile>/*.exe, *.dll, examples) stay.
# Removing a variant can only cost a rebuild: cargo checks fingerprints before it uses anything.
#
# The target itself must be a real directory: a `target` that is a junction to another checkout's is refused.
# Only a recognised cargo profile is pruned: a directory directly under the target, or under a target-triple directory
# there, that holds cargo's own `.cargo-lock` beside a `build` directory. Its cargo locks are taken first and held
# while it is pruned; a profile a build holds is skipped and the script exits 2, and a directory without the lock
# file (a scratch directory, a restored copy) is not a profile and is left alone. Nothing is reached through a
# junction or a symbolic link: a profile, `build`, `incremental`, package or variant directory that is one, or that
# holds one, is skipped and reported (it is another directory's content, under locks this run does not hold).
# Never the whole target, never `cargo clean`.
param(
    [string]$Target = '',
    [ValidateRange(0, 100000)][double]$Hours = 24,
    [switch]$Apply,
    [switch]$AllPackages,
    [switch]$Quiet
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
if (-not $Target) { $Target = Join-Path $root 'target' }
if (-not (Test-Path -LiteralPath $Target -PathType Container)) { throw "no target directory at $Target" }
$Target = (Resolve-Path -LiteralPath $Target).Path.TrimEnd('\')
# A target that is itself a junction or a symbolic link is another checkout's directory (older worktrees link `target`
# to the main checkout's): pruning "this" target would prune that one. Refused before anything is read through it;
# name the real directory to prune it.
if ((Get-Item -LiteralPath $Target -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw "$Target is a link to another directory: nothing is read or removed through it (give -Target the real directory)"
}
if (-not (Test-Path -LiteralPath (Join-Path $Target 'CACHEDIR.TAG'))) {
    throw "$Target has no CACHEDIR.TAG: not a cargo target directory, nothing is removed"
}
$now = [DateTime]::UtcNow
$recent = $now.AddHours(-$Hours)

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

# rustc's incremental cache of one crate, wholly: `<crate>-<id>` holds session directories `s-<time>-<id>-<hash>`
# (or `...-working`) and their `s-<time>-<id>.lock` files, nothing else; a session directory holds files only, each
# one rustc writes there (the dependency graph, the query cache, work products, metadata, object and bitcode files).
# One name that is not of that layout, at either level, and the directory is not a cache: it is kept.
function Test-IncrementalCache([string]$Dir) {
    $sessionFile = '^(dep-graph(\.part)?\.bin|query-cache\.bin|work-products\.bin|thin-lto-past-keys\.bin|metadata\.rmeta|[0-9a-z]+(\.[0-9a-z-]+)?\.(o|obj|bc|dwo))$'
    $sessions = 0
    foreach ($e in Get-ChildItem -LiteralPath $Dir -Force) {
        if (-not $e.PSIsContainer) { if ($e.Name -cnotmatch '^s-[0-9a-z]+-[0-9a-z]+\.lock$') { return $false }; continue }
        if ($e.Name -cnotmatch '^s-[0-9a-z]+-[0-9a-z]+(-[0-9a-z]+)?(-working)?$') { return $false }
        $sessions++
        foreach ($f in Get-ChildItem -LiteralPath $e.FullName -Force) {
            if ($f.PSIsContainer -or $f.Name -cnotmatch $sessionFile) { return $false }
        }
    }
    return ($sessions -gt 0)
}

# cargo names a unit's directory by its 16-hex-digit metadata hash, and a unit's fingerprint file
# `[<flavor>-]<target kind>-<target name>` (`lib-uc_rules`, `test-integration-test-walk_exit`,
# `run-build-script-build-script-build`), with a `.json` beside it that holds the fingerprint's fields.
$hashName = '^[0-9a-f]{16}$'
$unitName = '^(?:(?:test|doc|bench|run)-)?(?:lib|bin|example|integration-test|bench|build-script)-[\w.+-]+$'
# The grouping key of a variant directory's fingerprints, or $null when the directory is not recognisably cargo's:
# every .json there must be a unit fingerprint (the name's form, the hash file beside it, cargo's fields).
function Get-UnitKey([string]$FingerprintDir) {
    $parts = @()
    foreach ($j in Get-ChildItem -LiteralPath $FingerprintDir -File -Filter *.json -Force | Sort-Object Name) {
        if ($j.BaseName -cnotmatch $unitName) { return $null }
        if (-not (Test-Path -LiteralPath (Join-Path $FingerprintDir $j.BaseName) -PathType Leaf)) { return $null }
        try { $d = Get-Content -LiteralPath $j.FullName -Raw | ConvertFrom-Json } catch { return $null }
        if ($null -eq $d) { return $null }
        $names = @($d.PSObject.Properties.Name)
        foreach ($field in 'rustc', 'features', 'target', 'profile', 'deps', 'local') { if ($names -notcontains $field) { return $null } }
        $parts += "$($j.BaseName)|$($d.features)|$($d.target)|$($d.profile)|$($d.rustflags -join ' ')|$($d.compile_kind)"
    }
    return ($parts -join ';')   # empty: no fingerprint written yet (an interrupted build), nothing to group by
}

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
        # rustc's incremental caches: <profile>\incremental\<crate>-<id>\s-<session>... Each such directory is removed;
        # anything else found there (another name, other content, a link) is left alone, and so is `incremental` itself.
        $incremental = Join-Path $profileDir 'incremental'
        if ((Test-Path -LiteralPath $incremental -PathType Container) -and (Test-Reparse $incremental)) { $skipped += "$rel\incremental (a link)" }
        elseif (Test-Path -LiteralPath $incremental -PathType Container) {
            $incBytes = [long]0; $incRemoved = [long]0; $incCount = 0; $incAll = 0
            foreach ($c in Get-ChildItem -LiteralPath $incremental -Directory -Force) {
                $incAll++
                $s = Get-DirStat $c.FullName
                $incBytes += $s.Size
                if ($s.Reparse) { $skipped += "$rel\incremental\$($c.Name) (is or holds a link)"; continue }
                if ($c.Name -cnotmatch '^[A-Za-z0-9_]+-[0-9a-z]+$' -or -not (Test-IncrementalCache $c.FullName)) { $skipped += "$rel\incremental\$($c.Name) (not an incremental cache)"; continue }
                if ($Apply) {
                    try { [IO.Directory]::Delete($c.FullName, $true); $incRemoved += $s.Size; $incCount++ }
                    catch { $failed++; Write-Host "  could not remove $($c.FullName) : $($_.Exception.Message)" }
                } else { $incRemoved += $s.Size; $incCount++ }
            }
            $total += $incBytes; $removedBytes += $incRemoved; $removedCount += $incCount
            if ($incCount) { $rows += [pscustomobject]@{ Profile = $rel; Package = '(incremental)'; Variants = $incAll; Remove = $incCount; Bytes = $incBytes; RemoveBytes = $incRemoved } }
        }
        foreach ($pkg in Get-ChildItem -LiteralPath (Join-Path $profileDir 'build') -Directory -Force) {
            # A package directory that is a link holds another target's variants, under that target's locks.
            if (Test-Reparse $pkg.FullName) { $skipped += "$rel\build\$($pkg.Name) (a link)"; continue }
            $variants = @(); $pkgBytes = [long]0
            foreach ($v in Get-ChildItem -LiteralPath $pkg.FullName -Directory -Force) {
                $s = Get-DirStat $v.FullName
                if ($s.Reparse) { $skipped += "$rel\build\$($pkg.Name)\$($v.Name) (is or holds a link)"; continue }
                $pkgBytes += $s.Size
                # Only what cargo made is a candidate: a directory named by a unit hash (16 hex digits) whose
                # `fingerprint` holds nothing but cargo's unit fingerprints. Anything else (a backup, notes, a
                # directory someone put there) is not a variant and is left alone, whatever its age.
                if ($v.Name -cnotmatch $hashName) { $skipped += "$rel\build\$($pkg.Name)\$($v.Name) (not a cargo unit directory)"; continue }
                $fp = Join-Path $v.FullName 'fingerprint'
                if (-not (Test-Path -LiteralPath $fp -PathType Container)) { continue }   # a build script's OUT_DIR: kept
                $key = Get-UnitKey $fp
                if ($key -eq '') { continue }   # cargo's, but without a fingerprint yet: kept
                if (-not $key) { $skipped += "$rel\build\$($pkg.Name)\$($v.Name) (no recognisable unit fingerprint)"; continue }
                $variants += [pscustomobject]@{ Path = $v.FullName; Size = $s.Size; Newest = $s.Newest; Key = $key }
            }
            $total += $pkgBytes
            if (-not $AllPackages -and -not $workspace.ContainsKey($pkg.Name)) { continue }
            $remove = @()
            foreach ($g in $variants | Group-Object Key) {
                # The newest variant of a unit is never removed, however old: it is the one cargo finds `Fresh`.
                $ordered = @($g.Group | Sort-Object Newest -Descending)
                for ($i = 1; $i -lt $ordered.Count; $i++) {
                    if ($ordered[$i].Newest -lt $recent) { $remove += $ordered[$i] }   # superseded, and not written today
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
Write-Host ("PRUNE_TARGET target={0} mode={1} build_gb_before={2} {3}_gb={4} build_gb_after={5} directories={6} failed={7} busy={8} skipped={10} hours={9}" -f `
    $Target, $(if ($Apply) { 'apply' } else { 'dry-run' }), (Format-GB $total), $verb.Replace(' ', '_'), (Format-GB $removedBytes),
    (Format-GB ($total - $removedBytes)), $removedCount, $failed, $busy.Count, $Hours, $skipped.Count)
if (-not $Apply) { Write-Host 'dry run: nothing was removed (-Apply removes)' }
if ($busy.Count -or $failed) { exit 2 }
