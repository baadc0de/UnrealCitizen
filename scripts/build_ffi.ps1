# Build and stage the Win64 FFI library/header (Windows counterpart of scripts/build_ffi.sh). Default: debug.
# Usage: scripts/build_ffi.ps1 [-Release] [-CheckHeader] [-NoHeaderWrite]
#   -CheckHeader     only check: the committed header against cbindgen's output, and the staged copy against it
#   -NoHeaderWrite   build and stage, but check the header instead of regenerating it (drift fails before anything is
#                    staged; scripts/ue_tests.ps1 uses this: a gate never repairs a header)
# One cargo call builds the library, the pack writer and both examples; the header generator is then run from its
# built executable (it reads the crate through CARGO_MANIFEST_DIR, fixed at compile time).
param([switch]$Release, [switch]$CheckHeader, [switch]$NoHeaderWrite)
# Native tools report through exit codes (cargo writes progress to stderr, which Windows PowerShell 5.1 would turn
# into terminating errors under ErrorActionPreference=Stop); cmdlets below pass -ErrorAction Stop themselves.
$PSDefaultParameterValues['*:ErrorAction'] = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. "$PSScriptRoot\lib\target.ps1"
# Before the location changes: a caller's relative CARGO_TARGET_DIR is relative to where the caller stands.
$target = Get-CargoTargetDir -Root $root
# The paths below are relative to the repository root; the caller's location comes back afterwards.
Push-Location $root
try {
    $profileArgs = @(); $profile = 'debug'
    if ($Release) { $profileArgs = @('--release'); $profile = 'release' }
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
    $thirdParty = 'plugins/SCBridgeImport/Source/ThirdParty/SCBridgeLib'
    $out = Join-Path $target $profile
    function Assert-StagedHeader {
        if ((Get-FileHash crates/scbridge-ffi/include/scbridge.h).Hash -ne (Get-FileHash "$thirdParty/include/scbridge.h").Hash) {
            throw 'staged scbridge.h differs from crates/scbridge-ffi/include/scbridge.h'
        }
    }
    if ($CheckHeader) {
        Invoke-Checked cargo run --locked @profileArgs -p scbridge-ffi --example header '--' --check
        Assert-StagedHeader
        return
    }
    Write-Host "Building SCBridge FFI profile: $profile"
    # Build consumers together: a stale CLI embeds a different exporter/cache identity.
    Invoke-Checked cargo build --locked @profileArgs -p scbridge-ffi -p scviewer-cli --lib --bins --example header --example discover
    if ($NoHeaderWrite) {
        Invoke-Checked "$out/examples/header.exe" --check
        Assert-StagedHeader
    } else {
        Invoke-Checked "$out/examples/header.exe"
    }
    $lib = "$thirdParty/lib/Win64"
    New-Item -ItemType Directory -Force "$thirdParty/include", $lib | Out-Null
    Copy-Item crates/scbridge-ffi/include/scbridge.h "$thirdParty/include/scbridge.h"
    Copy-Item "$out/scbridge.dll", "$out/scbridge.dll.lib" $lib
    if (Test-Path "$out/scbridge.pdb") { Copy-Item "$out/scbridge.pdb" $lib }
    # UBT copies the DLL into the binaries only when it builds; refresh stale copies so a launch without a rebuild
    # picks up the new exporter (and its cache identity).
    foreach ($bin in 'viewer/Binaries/Win64', 'game/Binaries/Win64', 'plugins/SCBridgeImport/Binaries/Win64') {
        if (Test-Path "$bin/scbridge.dll") { Copy-Item "$out/scbridge.dll" $bin }
    }
    Get-Item "$lib/scbridge.dll" | ForEach-Object { "{0}: {1} bytes" -f $_.FullName, $_.Length }
} catch { throw } # else a program that is not there, or a .NET error, ends the script here with exit code 0
finally { Pop-Location }
