# Compare every ordered bot output line, including pack identities, contact probes and tick witnesses.
# -QuantumRoute <prepared scenario record> (WP-F6 §12 "The real route"): also run `uc-bot --quantum-route` on that
# record's bundle on both targets; every line must be equal and all five assertions pass (F0's exit check for F6; the
# fifth, the arrival tick against an independent oracle).
# -WalkC2 <prepared scenario record> (WP-F8 §9.3): also run `uc-bot --walk-c2` (the 10-minute walk in that record's
# ship, a state hash every 600 ticks) on both targets; every line must be equal.
# -Landing <prepared scenario record>[,<record>…] (WP-F7 §16 PR 1): also run `uc-bot --content-resources` on each record's bundle on
# both targets (its pads, frame apertures, environment boxes, clusters, S, depth margins, static carry charges and round
# trips); every line must be equal.
[CmdletBinding()]
param([string]$QuantumRoute, [string]$WalkC2, [string[]]$Landing)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$oldFlags = $env:CARGO_ENCODED_RUSTFLAGS
$oldTargetDir = $env:CARGO_TARGET_DIR
$oldToolchain = $env:RUSTUP_TOOLCHAIN
# This checkout's own target directory unless CARGO_TARGET_DIR is set (scripts/lib/target.ps1: one rule for every
# script; a worktree no longer builds into the main checkout's). Resolved before the location changes: a caller's
# relative CARGO_TARGET_DIR is relative to where the caller stands.
. "$PSScriptRoot\lib\target.ps1"
$targetDir = Get-CargoTargetDir -Root $root
# A native call (cargo, the Arch build through build_linux.ps1) under a Continue of its own scope: its progress and
# warnings go to stderr, and when a caller runs this script in-process with the error stream redirected
# (`& scripts/check_determinism.ps1 2>&1`), Windows PowerShell would turn the first such line into a terminating error
# under Stop. The call is judged by its exit code, which stays in $LASTEXITCODE; only its standard output is returned
# (the bot's lines, which are compared), stderr stays on the error stream.
function Invoke-Native([scriptblock]$Call) {
    $ErrorActionPreference = 'Continue'
    & $Call
}
Push-Location $root
try {
    $env:CARGO_TARGET_DIR = $targetDir   # restored in the finally below
    $env:RUSTUP_TOOLCHAIN = $null
    $env:CARGO_ENCODED_RUSTFLAGS = '-Ctarget-cpu=x86-64'
    $flags = @('--locked', '--no-default-features', '--target', 'x86_64-pc-windows-msvc')
    Invoke-Native { cargo test @flags -p uc-bot --test cli } | Out-Host
    if ($global:LASTEXITCODE -ne 0) { throw 'Windows perturbation check failed' }
    $windows = @(Invoke-Native { cargo run -q @flags -p uc-bot })
    $windowsExit = $global:LASTEXITCODE
    $linux = @(Invoke-Native { & "$PSScriptRoot/build_linux.ps1" })
    $linuxExit = $global:LASTEXITCODE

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
    if ($QuantumRoute) {
        $record = (Resolve-Path -LiteralPath $QuantumRoute).Path
        # The bundle the record names (`bundle.pack`, relative to its content root), passed to both runs; the bot checks
        # its digest against the record's (code review r3, finding 8).
        $pack = (Get-Content -Raw -LiteralPath $record | ConvertFrom-Json).bundle.pack
        if (!$pack) { throw "The record $record names no bundle.pack" }
        $bundle = (Resolve-Path -LiteralPath (Join-Path (Split-Path -Parent (Split-Path -Parent $record)) $pack)).Path
        $winRoute = @(Invoke-Native { cargo run -q @flags -p uc-bot -- --quantum-route $record $bundle })
        $winRouteExit = $global:LASTEXITCODE
        $linRoute = @(Invoke-Native { & "$PSScriptRoot/build_linux.ps1" -BotOnly --quantum-route $record $bundle })
        $linRouteExit = $global:LASTEXITCODE
        $routeEqual = $winRoute.Count -eq $linRoute.Count
        for ($i = 0; $i -lt [Math]::Max($winRoute.Count, $linRoute.Count); $i++) {
            $same = [string]::Equals([string]$winRoute[$i], [string]$linRoute[$i], [StringComparison]::Ordinal)
            if (!$same) { $routeEqual = $false; Write-Host "Windows[$i] $($winRoute[$i])"; Write-Host "Linux[$i]   $($linRoute[$i])" }
        }
        $winRoute | Out-Host
        $checks = @($winRoute | Where-Object { $_ -match '^quantum-route check ' })
        if (!$routeEqual -or $winRouteExit -ne 0 -or $linRouteExit -ne 0 -or $checks.Count -ne 5 -or
            @($checks | Where-Object { $_ -notmatch ' PASS ' }).Count) {
            throw "Quantum route check failed (Windows exit $winRouteExit, Linux exit $linRouteExit, equal $routeEqual)"
        }
        Write-Host "QUANTUM ROUTE PASS: $($checks.Count) assertions on both targets, every line equal ($($winRoute.Count) lines)"
    }
    if ($WalkC2) {
        # WP-F8 §9.3 (Astra r4 of PR #107, finding 11): the 10-minute C2 walk on the record's bundle, a state hash every
        # 600 ticks, on both targets; every line must be equal (about six minutes a target in a debug build).
        $record = (Resolve-Path -LiteralPath $WalkC2).Path
        $pack = (Get-Content -Raw -LiteralPath $record | ConvertFrom-Json).bundle.pack
        if (!$pack) { throw "The record $record names no bundle.pack" }
        $bundle = (Resolve-Path -LiteralPath (Join-Path (Split-Path -Parent (Split-Path -Parent $record)) $pack)).Path
        $winWalk = @(Invoke-Native { cargo run -q @flags -p uc-bot -- --walk-c2 $record $bundle })
        $winWalkExit = $global:LASTEXITCODE
        $linWalk = @(Invoke-Native { & "$PSScriptRoot/build_linux.ps1" -BotOnly --walk-c2 $record $bundle })
        $linWalkExit = $global:LASTEXITCODE
        $walkEqual = $winWalk.Count -eq $linWalk.Count
        for ($i = 0; $i -lt [Math]::Max($winWalk.Count, $linWalk.Count); $i++) {
            $same = [string]::Equals([string]$winWalk[$i], [string]$linWalk[$i], [StringComparison]::Ordinal)
            if (!$same) { $walkEqual = $false; Write-Host "Windows[$i] $($winWalk[$i])"; Write-Host "Linux[$i]   $($linWalk[$i])" }
        }
        $winWalk | Out-Host
        $hashes = @($winWalk | Where-Object { $_ -match '^walk c2 \d+ [0-9a-f]{64}$' })
        if (!$walkEqual -or $winWalkExit -ne 0 -or $linWalkExit -ne 0 -or $hashes.Count -ne 60) {
            throw "C2 walk check failed (Windows exit $winWalkExit, Linux exit $linWalkExit, equal $walkEqual, $($hashes.Count) hashes)"
        }
        Write-Host "C2 WALK PASS: $($hashes.Count) state hashes on both targets, every line equal ($($winWalk.Count) lines)"
    }
    foreach ($landingRecord in @($Landing | Where-Object { $_ })) {
        $record = (Resolve-Path -LiteralPath $landingRecord).Path
        $pack = (Get-Content -Raw -LiteralPath $record | ConvertFrom-Json).bundle.pack
        if (!$pack) { throw "The record $record names no bundle.pack" }
        $bundle = (Resolve-Path -LiteralPath (Join-Path (Split-Path -Parent (Split-Path -Parent $record)) $pack)).Path
        $winLanding = @(Invoke-Native { cargo run -q @flags -p uc-bot -- --content-resources $record $bundle })
        $winLandingExit = $global:LASTEXITCODE
        $linLanding = @(Invoke-Native { & "$PSScriptRoot/build_linux.ps1" -BotOnly --content-resources $record $bundle })
        $linLandingExit = $global:LASTEXITCODE
        $landingEqual = $winLanding.Count -eq $linLanding.Count
        for ($i = 0; $i -lt [Math]::Max($winLanding.Count, $linLanding.Count); $i++) {
            $same = [string]::Equals([string]$winLanding[$i], [string]$linLanding[$i], [StringComparison]::Ordinal)
            if (!$same) { $landingEqual = $false; Write-Host "Windows[$i] $($winLanding[$i])"; Write-Host "Linux[$i]   $($linLanding[$i])" }
        }
        $winLanding | Out-Host
        # The witness ran when it printed the bundle's digest and its figures (review r3 of PR #111, finding 8): a scenario
        # without pads is valid, so the pad count is reported, not required.
        $pads = @($winLanding | Where-Object { $_ -match '^landing route pad ' })
        $ran = @($winLanding | Where-Object { $_ -match '^landing bundle [0-9a-f]{64}$' }).Count -eq 1 -and
            @($winLanding | Where-Object { $_ -match '^landing route figures ' }).Count -eq 1
        if (!$landingEqual -or $winLandingExit -ne 0 -or $linLandingExit -ne 0 -or !$ran) {
            throw "Landing check failed (Windows exit $winLandingExit, Linux exit $linLandingExit, equal $landingEqual, witness ran $ran)"
        }
        Write-Host "LANDING PASS ($landingRecord): $($pads.Count) pads, every line equal on both targets ($($winLanding.Count) lines)"
    }
} finally {
    $env:CARGO_ENCODED_RUSTFLAGS = $oldFlags
    $env:CARGO_TARGET_DIR = $oldTargetDir
    $env:RUSTUP_TOOLCHAIN = $oldToolchain
    Pop-Location
}
