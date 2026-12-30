# Compare every ordered bot output line, including pack identities, contact probes and tick witnesses.
# -QuantumRoute <prepared scenario record> (WP-F6 §12 "The real route"): also run `uc-bot --quantum-route` on that
# record's bundle on both targets; every line must be equal and all five assertions pass (F0's exit check for F6; the
# fifth, the arrival tick against an independent oracle).
# -WalkC2 <prepared scenario record> (WP-F8 §9.3): also run `uc-bot --walk-c2` (the 10-minute walk in that record's
# ship, a state hash every 600 ticks) on both targets; every line must be equal.
# -Landing <prepared scenario record>[,<record>…] (WP-F7 §16 PR 1): also run `uc-bot --content-resources` on each record's bundle on
# both targets (its pads, frame apertures, environment boxes, clusters, S, depth margins, static carry charges and round
# trips); every line must be equal.
# The two targets of one mode run beside each other, each writing its lines to a file of its own; what is compared is
# the raw UTF-8 each program wrote, nothing decodes it in between. The builds run first, one after the other (the
# Windows perturbation test and the bot's build, then the Arch build and its tests): two builds at once have run the
# machine out of memory (a time-limited Linux test once failed for that), and the bots that run beside each other are
# the finished programs, with nothing left to build.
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
$utf8 = New-Object System.Text.UTF8Encoding($false)

# One mode's two targets beside each other: the Windows bot (the finished uc-bot.exe, as scripts/contact_gate.ps1
# runs it, so a kill ends the bot itself) and the Arch bot (build_linux.ps1 -BotOnly) start at the same time. Each
# writes its lines to a file of its own, read back as the UTF-8 the program wrote — so a byte that differs is a real
# difference, whatever the console's code page is — and its errors to the error files beside them, printed when a
# side has something to say. Neither side is left behind: every path reaps both processes, and a side that has not
# ended after 45 minutes — a hang; the walk, the longest mode, is about six minutes a target, and a wait for another
# checkout's Linux build fits too — has both killed and is reported with what it wrote until then; a killed wsl.exe
# takes the Linux process it started with it (tried again with a silent one holding a lock: gone), so no Arch build
# lock stays behind.
function Invoke-BothTargets([string]$Name, [string[]]$BotArgs) {
    $folder = Join-Path ([IO.Path]::GetTempPath()) "check-determinism-$PID-$Name"
    $null = New-Item -ItemType Directory -Force -Path $folder
    $windows = $null
    $linux = $null
    try {
        # PS 5.1's Start-Process joins -ArgumentList itself and quotes nothing, so an argument with a space would be
        # split (none of them holds a quote), and it refuses an empty one: quote each argument here, and give the
        # parameter only when the mode has bot arguments.
        $start = @{ FilePath = $bot; RedirectStandardOutput = "$folder\windows.out"; RedirectStandardError = "$folder\windows.err"; NoNewWindow = $true; PassThru = $true }
        if ($BotArgs) {
            $start['ArgumentList'] = (@($BotArgs | ForEach-Object { if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ } }) -join ' ')
        }
        $windows = Start-Process @start
        $null = $windows.Handle
        $linux = & "$PSScriptRoot/build_linux.ps1" -BotOnly -Redirect "$folder\linux" @BotArgs
        $null = $linux.Handle
        $deadline = (Get-Date).AddMinutes(45)
        while (-not ($windows.HasExited -and $linux.HasExited)) {
            if ((Get-Date) -ge $deadline) {
                Write-Host "DETERMINISM ${Name}: a target has not ended after 45 minutes; both are stopped and reported below"
                break
            }
            Start-Sleep -Milliseconds 250
        }
        foreach ($side in @($windows, $linux)) {
            if (-not $side.HasExited) { try { $side.Kill() } catch {} }
            # WaitForExit without an argument also waits for the end of the redirected output: PS 5.1 pumps it
            # itself, and the files stay open until the pump has ended (review r2, P2 3).
            $null = $side.WaitForExit()
        }
        $winExit = $windows.ExitCode
        $linExit = $linux.ExitCode
        $win = [IO.File]::ReadAllLines("$folder\windows.out", $utf8)
        $lin = [IO.File]::ReadAllLines("$folder\linux.out", $utf8)
        foreach ($side in @(
            [pscustomobject]@{ Label = 'Windows'; Exit = $winExit; Lines = $win; ErrorFile = "$folder\windows.err" }
            [pscustomobject]@{ Label = 'Arch'; Exit = $linExit; Lines = $lin; ErrorFile = "$folder\linux.err" })) {
            $said = @([IO.File]::ReadAllLines($side.ErrorFile, $utf8) | Where-Object { $_ })
            if ($side.Exit -ne 0) {
                Write-Host "DETERMINISM ${Name}: the $($side.Label) side ended with exit $($side.Exit); its lines:"
                $side.Lines | Write-Host
            }
            if ($said.Count) {
                Write-Host "DETERMINISM ${Name}: the $($side.Label) side's stderr:"
                $said | Write-Host
            }
        }
        return [pscustomobject]@{ Windows = $win; WindowsExit = $winExit; Linux = $lin; LinuxExit = $linExit }
    }
    finally {
        foreach ($side in @($windows, $linux)) {
            if ($side) {
                if (-not $side.HasExited) { try { $side.Kill() } catch {} }
                $null = $side.WaitForExit()
                $side.Dispose()
            }
        }
        Remove-Item -LiteralPath $folder -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Push-Location $root
try {
    $env:CARGO_TARGET_DIR = $targetDir   # restored in the finally below
    $env:RUSTUP_TOOLCHAIN = $null
    $env:CARGO_ENCODED_RUSTFLAGS = '-Ctarget-cpu=x86-64'
    $flags = @('--locked', '--no-default-features', '--target', 'x86_64-pc-windows-msvc')
    # The builds, one after the other (two at once have run the machine out of memory): the Windows perturbation
    # test and the bot's build, then the Arch build and its tests; the finished bots above then run beside each other.
    Invoke-Native { cargo test @flags -p uc-bot --test cli } | Out-Host
    if ($global:LASTEXITCODE -ne 0) { throw 'Windows perturbation check failed' }
    Invoke-Native { cargo build -q @flags -p uc-bot }
    if ($global:LASTEXITCODE -ne 0) { throw "uc-bot build failed (exit $global:LASTEXITCODE)" }
    $bot = Join-Path $targetDir 'x86_64-pc-windows-msvc\debug\uc-bot.exe'
    Invoke-Native { & "$PSScriptRoot/build_linux.ps1" -NoBot }
    if ($global:LASTEXITCODE -ne 0) { throw "Linux build and tests failed (exit $global:LASTEXITCODE)" }
    $corpus = Invoke-BothTargets 'corpus' @()
    $windows = @($corpus.Windows)
    $windowsExit = $corpus.WindowsExit
    $linux = @($corpus.Linux)
    $linuxExit = $corpus.LinuxExit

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
        $route = Invoke-BothTargets 'route' @('--quantum-route', $record, $bundle)
        $winRoute = @($route.Windows)
        $winRouteExit = $route.WindowsExit
        $linRoute = @($route.Linux)
        $linRouteExit = $route.LinuxExit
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
        $walk = Invoke-BothTargets 'walk' @('--walk-c2', $record, $bundle)
        $winWalk = @($walk.Windows)
        $winWalkExit = $walk.WindowsExit
        $linWalk = @($walk.Linux)
        $linWalkExit = $walk.LinuxExit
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
        $name = 'landing-' + [IO.Path]::GetFileNameWithoutExtension($record)
        $landingPair = Invoke-BothTargets $name @('--content-resources', $record, $bundle)
        $winLanding = @($landingPair.Windows)
        $winLandingExit = $landingPair.WindowsExit
        $linLanding = @($landingPair.Linux)
        $linLandingExit = $landingPair.LinuxExit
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
