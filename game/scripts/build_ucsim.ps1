# WP-N1b: build the simulation session library (crates/ucsim, ucsim.dll) and stage it for the UnrealCitizen game's
# external module game/Source/ThirdParty/UcSimLib (the game counterpart of scripts/build_ffi.ps1). The DLL is built the
# canonical way of docs/04-persistent-universe.md section 3 (Canonical builds, N2): the committed lock, no default
# features, the explicit x86_64-pc-windows-msvc target and -Ctarget-cpu=x86-64, so the replay gate's digests compare
# with uc-bot's. The explicit target keeps these artifacts in target/x86_64-pc-windows-msvc, apart from host builds.
# Default: release (the DLL ships with the packaged game). Replacing a loaded DLL needs an editor restart.
# Usage: game/scripts/build_ucsim.ps1 [-Debug] [-CheckHeader]
param([switch]$Debug, [switch]$CheckHeader)
# Native tools report through exit codes (cargo writes progress to stderr); cmdlets below pass -ErrorAction Stop.
$PSDefaultParameterValues['*:ErrorAction'] = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Set-Location $root
$env:CARGO_TARGET_DIR = (Join-Path $root 'target')
function Invoke-Checked { & $args[0] $args[1..($args.Count - 1)]; if ($LASTEXITCODE -ne 0) { throw "failed: $args" } }
$thirdParty = 'game/Source/ThirdParty/UcSimLib'
$staged = "$thirdParty/include/ucsim.h"
if ($CheckHeader) {
    Invoke-Checked cargo run --locked -p ucsim --example header '--' --check
    if ((Get-FileHash crates/ucsim/include/ucsim.h).Hash -ne (Get-FileHash $staged).Hash) {
        throw "staged ucsim.h differs from crates/ucsim/include/ucsim.h"
    }
    'staged ucsim.h matches crates/ucsim/include/ucsim.h'
    return
}
$profile = if ($Debug) { 'debug' } else { 'release' }
$profileArgs = @(if (-not $Debug) { '--release' })
$triple = 'x86_64-pc-windows-msvc'
$cpu = '-Ctarget-cpu=x86-64'
Write-Host "Building ucsim profile: $profile target: $triple flags: $cpu"
Invoke-Checked cargo run --locked -p ucsim --example header
$oldFlags = $env:CARGO_ENCODED_RUSTFLAGS
try {
    $env:CARGO_ENCODED_RUSTFLAGS = $cpu
    Invoke-Checked cargo build --locked --no-default-features --target $triple @profileArgs -p ucsim
} finally { $env:CARGO_ENCODED_RUSTFLAGS = $oldFlags }
$out = "target/$triple/$profile"
$lib = "$thirdParty/lib/Win64"
New-Item -ItemType Directory -Force "$thirdParty/include", $lib | Out-Null
Copy-Item crates/ucsim/include/ucsim.h $staged
Copy-Item "$out/ucsim.dll", "$out/ucsim.dll.lib" $lib
if (Test-Path "$out/ucsim.pdb") { Copy-Item "$out/ucsim.pdb" $lib } elseif (Test-Path "$lib/ucsim.pdb") { Remove-Item "$lib/ucsim.pdb" }
# The build identity the game reports beside its corpus digests (/sim/corpus): compiler, target, profile, flags, source.
$rustc = (& rustc -V).Trim()
$rev = (& git rev-parse --short HEAD).Trim()
$dirty = if (& git status --porcelain -- crates/ucsim crates/uc-rules crates/uc-core crates/uc-protocol crates/uc-pack Cargo.lock Cargo.toml) { '+dirty' } else { '' }
Set-Content -Encoding ascii "$lib/ucsim.build.txt" "$rustc $triple $profile flags=$cpu features=none source=$rev$dirty"
# UBT copies the DLL beside the game module only when it builds; refresh a stale copy so a launch without a rebuild
# loads the new library.
foreach ($bin in 'game/Binaries/Win64') {
    foreach ($f in 'ucsim.dll', 'ucsim.build.txt') { if (Test-Path "$bin/$f") { Copy-Item "$lib/$f" $bin } }
}
Get-Item "$lib/ucsim.dll" | ForEach-Object { "{0}: {1} bytes" -f $_.FullName, $_.Length }
Get-Content "$lib/ucsim.build.txt"
