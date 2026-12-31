# WP-N1b: build the simulation session library (crates/ucsim, ucsim.dll) and stage it for the UnrealCitizen game's
# external module game/Source/ThirdParty/UcSimLib (the game counterpart of scripts/build_ffi.ps1). The DLL is built the
# canonical way of docs/04-persistent-universe.md section 3 (Canonical builds, N2): the committed lock, no default
# features, the explicit x86_64-pc-windows-msvc target and -Ctarget-cpu=x86-64, so the replay gate's digests compare
# with uc-bot's. The explicit target keeps these artifacts in target/x86_64-pc-windows-msvc, apart from host builds.
# Default: release (the DLL ships with the packaged game). Replacing a loaded DLL needs an editor restart.
# Usage: game/scripts/build_ucsim.ps1 [-Debug] [-CheckHeader] [-NoHeaderWrite]
#   -CheckHeader     only check: the committed header against cbindgen's output, and the staged copy against it
#   -NoHeaderWrite   build and stage, but check the header instead of regenerating it (drift fails before the build;
#                    scripts/ue_tests.ps1 uses this: a gate never repairs a header)
param([switch]$Debug, [switch]$CheckHeader, [switch]$NoHeaderWrite)
# Native tools report through exit codes (cargo writes progress to stderr); cmdlets below pass -ErrorAction Stop.
$PSDefaultParameterValues['*:ErrorAction'] = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
. "$root\scripts\lib\target.ps1"
# Before the location changes: a caller's relative CARGO_TARGET_DIR is relative to where the caller stands.
$target = Get-CargoTargetDir -Root $root
# The paths below are relative to the repository root; the caller's location comes back afterwards.
Push-Location $root
try {
    # cargo runs with this checkout's target directory (or the caller's), set for the call and put back after it
    # (scripts/lib/target.ps1): nothing is left in the environment of a caller that runs this script in-process.
    function Invoke-Checked {
        $saved = Enter-ScriptEnvironment @{ CARGO_TARGET_DIR = $target }
        try {
            # ($args[1..0] would be the two elements in reverse: a command without arguments gets none.)
            $rest = @(if ($args.Count -gt 1) { $args[1..($args.Count - 1)] })
            & $args[0] @rest
            if ($global:LASTEXITCODE -ne 0) { throw "failed ($global:LASTEXITCODE): $args" }
        }
        finally { Exit-ScriptEnvironment $saved }
    }
    $thirdParty = 'game/Source/ThirdParty/UcSimLib'
    $staged = "$thirdParty/include/ucsim.h"
    function Assert-Header {
        Invoke-Checked cargo run --locked -p ucsim --example header '--' --check
        if ((Get-FileHash crates/ucsim/include/ucsim.h).Hash -ne (Get-FileHash $staged).Hash) {
            throw "staged ucsim.h differs from crates/ucsim/include/ucsim.h"
        }
        'staged ucsim.h matches crates/ucsim/include/ucsim.h'
    }
    if ($CheckHeader) { Assert-Header; return }
    $profile = if ($Debug) { 'debug' } else { 'release' }
    $profileArgs = @(if (-not $Debug) { '--release' })
    $triple = 'x86_64-pc-windows-msvc'
    $cpu = '-Ctarget-cpu=x86-64'
    Write-Host "Building ucsim profile: $profile target: $triple flags: $cpu"
    if ($NoHeaderWrite) { Assert-Header } else { Invoke-Checked cargo run --locked -p ucsim --example header }
    $oldFlags = $env:CARGO_ENCODED_RUSTFLAGS
    try {
        $env:CARGO_ENCODED_RUSTFLAGS = $cpu
        Invoke-Checked cargo build --locked --no-default-features --target $triple @profileArgs -p ucsim
    } finally { $env:CARGO_ENCODED_RUSTFLAGS = $oldFlags }
    $out = Join-Path $target "$triple/$profile"
    $lib = "$thirdParty/lib/Win64"
    New-Item -ItemType Directory -Force "$thirdParty/include", $lib | Out-Null
    Copy-Item crates/ucsim/include/ucsim.h $staged
    Copy-Item "$out/ucsim.dll", "$out/ucsim.dll.lib" $lib
    if (Test-Path "$out/ucsim.pdb") { Copy-Item "$out/ucsim.pdb" $lib } elseif (Test-Path "$lib/ucsim.pdb") { Remove-Item "$lib/ucsim.pdb" }
    # The build identity the game reports beside its corpus digests (/sim/corpus): compiler, target, profile, flags, source.
    $rustc = (& rustc -V).Trim()
    $rev = (& git rev-parse --short HEAD).Trim()
    $dirty = if (& git status --porcelain -- crates/ucsim crates/uc-rules crates/uc-core crates/uc-protocol crates/uc-pack crates/uc-planet Cargo.lock Cargo.toml) { '+dirty' } else { '' }
    Set-Content -Encoding ascii "$lib/ucsim.build.txt" "$rustc $triple $profile flags=$cpu features=none source=$rev$dirty"
    # UBT copies the DLL beside the game module only when it builds; refresh a stale copy so a launch without a rebuild
    # loads the new library.
    foreach ($bin in 'game/Binaries/Win64') {
        foreach ($f in 'ucsim.dll', 'ucsim.build.txt') { if (Test-Path "$bin/$f") { Copy-Item "$lib/$f" $bin } }
    }
    Get-Item "$lib/ucsim.dll" | ForEach-Object { "{0}: {1} bytes" -f $_.FullName, $_.Length }
    Get-Content "$lib/ucsim.build.txt"
} catch { throw } # else a program that is not there, or a .NET error, ends the script here with exit code 0
finally { Pop-Location }
