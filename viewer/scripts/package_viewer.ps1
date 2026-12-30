# Package the viewer (SCViewer game target) for Win64: a standalone directory that opens the viewer on a double click of
# SCViewer.exe. It imports from the user's own Star Citizen installation at run time (Data.p4k, found in the standard RSI
# install locations or chosen in the app), through the archive library (scbridge.dll, staged as a runtime dependency of
# SCBridgeImport). Eligible static meshes are promoted to Nanite at run time. The build receipt stages the mesh
# builder's Embree and TBB DLLs. Shipping keeps its cache in the user's SCViewer directory.
# -Release makes the public download (docs/viewer/USER_GUIDE.md): Shipping, no debug symbols, the Visual C++ runtime
# installer staged, and out/release/SCViewer-<Version>-win64.zip with one SCViewer folder (SCViewer.exe, README.txt).
# The engine is the SCViewer fork of UE 6 (ue6-main) built from source (plan D24): -Engine, else $env:UE_ENGINE_ROOT, else
# %USERPROFILE%\UnrealEngine-6-src. -Release builds the FFI library itself, as a release build: with a debug one a user's
# first load of a ship takes several times longer. Without -Release it must be there (scripts/build_ffi.ps1).
# Usage: viewer/scripts/package_viewer.ps1 [-Config Development|Shipping] [-Out <dir>] [-Engine <dir>]
#        viewer/scripts/package_viewer.ps1 -Release -Version 0.1.0
param(
    [string]$Config = 'Development',
    [string]$Out = '',
    [switch]$Release,
    [string]$Version = '',
    [string]$ReleaseDir = '',
    [switch]$PrebuiltFfi,
    [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' })
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Project = Join-Path $Root 'viewer\SCViewer.uproject'
if ($Release) {
    if (-not $Version) { throw '-Release needs -Version (for example 0.1.0).' }
    $Config = 'Shipping'
    $BuildYear = (Get-Date).Year
}
if (-not $Out) { $Out = Join-Path $Root "out\win64\viewer-$($Config.ToLower())" }
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
if (-not (Test-Path (Join-Path $Engine 'Engine\Build\BatchFiles\RunUAT.bat'))) {
    throw "No UE 6 source fork at $Engine (pass -Engine or set UE_ENGINE_ROOT)."
}
$Library = Join-Path $Root 'plugins\SCBridgeImport\Source\ThirdParty\SCBridgeLib\lib\Win64\scbridge.dll'
# cargo reports its progress on stderr: with Stop and redirected output that would end the script.
if ($Release -and -not $PrebuiltFfi) { & { $ErrorActionPreference = 'Continue'; & (Join-Path $Root 'scripts\build_ffi.ps1') -Release -NoHeaderWrite } }
if ($PrebuiltFfi) {
    . "$Root\scripts\lib\target.ps1"
    $Built = Join-Path (Get-CargoTargetDir -Root $Root) 'release\scbridge.dll'
    if (-not $Release -or (Get-FileHash -LiteralPath $Built).Hash -ne (Get-FileHash -LiteralPath $Library).Hash) {
        throw '-PrebuiltFfi needs a staged release build of scbridge.dll'
    }
}
if (-not (Test-Path $Library)) {
    throw 'No scbridge.dll: run scripts/build_ffi.ps1 first.'
}
$Extra = @()
if ($Release) { $Extra += @('-nodebuginfo', '-prereqs') }
& (Join-Path $Engine 'Engine\Build\BatchFiles\RunUAT.bat') BuildCookRun "-project=$Project" -platform=Win64 "-clientconfig=$Config" `
    -build -cook -stage -pak -iostore -package -archive "-archivedirectory=$Out" -map=/Game/Maps/Viewer -nocompileeditor -unattended -utf8output @Extra
if ($LASTEXITCODE -ne 0) { throw "BuildCookRun failed ($LASTEXITCODE)" }
$From = if (Test-Path (Join-Path $Out 'Windows\SCViewer.exe')) { Join-Path $Out 'Windows' } else { $Out }
foreach ($Dll in @('embree4.dll', 'tbb12.dll', 'tbbmalloc.dll')) {
    $Path = Join-Path $From "SCViewer\Binaries\Win64\$Dll"
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Missing mesh builder dependency: $Path" }
}
$Packaged = Join-Path $From 'SCViewer\Binaries\Win64\scbridge.dll'
if ((Get-FileHash -LiteralPath $Packaged).Hash -ne (Get-FileHash -LiteralPath $Library).Hash) { throw "The package has another scbridge.dll than $Library" }
Write-Output "PACKAGED $Out"
if (-not $Release) { return }

# The zip: the archived package without what a run leaves behind (the cache, Saved) or what users do not need.
if (-not $ReleaseDir) { $ReleaseDir = Join-Path $Root 'out\release' }
$ReleaseDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ReleaseDir)
$Stage = Join-Path $ReleaseDir 'stage\SCViewer'
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
New-Item -ItemType Directory -Force $Stage | Out-Null
robocopy $From $Stage /E /NFL /NDL /NJH /NJS /XD cache Saved /XF *.pdb Manifest_*.txt | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
$Readme = Get-Content -Raw (Join-Path $Root 'viewer\release\README.txt')
Set-Content -LiteralPath (Join-Path $Stage 'README.txt') -Value ($Readme.Replace('@BUILD_YEAR@', "$BuildYear")) -NoNewline -Encoding Ascii
Copy-Item (Join-Path $Root 'LICENSE') (Join-Path $Stage 'LICENSE.txt')
$Zip = Join-Path $ReleaseDir "SCViewer-$Version-win64.zip"
if (Test-Path $Zip) { Remove-Item -Force $Zip }
Push-Location (Split-Path $Stage)
try { & "$env:SystemRoot\System32\tar.exe" -a -c -f $Zip SCViewer; if ($LASTEXITCODE -ne 0) { throw "zip failed ($LASTEXITCODE)" } } finally { Pop-Location }
$MB = [math]::Round((Get-Item $Zip).Length / 1MB)
Write-Output "RELEASE_ZIP $Zip ${MB} MB"
