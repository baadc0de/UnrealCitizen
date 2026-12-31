# Package the Win64 showcase: UnrealCitizen running one prepared scenario (game/Config/Scenarios/<name>.json), started
# with -Scenario=<name>, which streams the scenario's prepared levels. Prepare it first (WP-O1-4, the prep step):
#   UnrealEditor-Cmd <abs>\game\UnrealCitizen.uproject -run=SCPrepare -Scenario=<name> -AllowCommandletRendering -unattended
# A standalone directory (out/win64/<scenario>): Nanite, Lumen GI and reflections with hardware ray tracing at
# -SCMaxQuality (Cinematic, hit lighting; SCLook::ApplyMaxQuality) and DLAA (the NVIDIA DLSS plugin at 100 %,
# viewer/README.md). <Out>\Play_UnrealCitizen.bat starts it as the showcase (-SCShowcase: no viewer chrome; the scenario's
# camera; C third person, Z orbit, T teleport, F torch, LMB fire, RMB aim). The player character is prepared with the
# scenario (WP-O1-4b-2: its own level, named by the record): the definition's "player" block picks the gender, the game
# loadout, the weapons kept (entity class names) and whether their spare magazines are carried on the armour.
# The engine is the SCViewer fork of UE 6 (ue6-main) built from source (plan D24): -Engine, else $env:UE_ENGINE_ROOT, else
# %USERPROFILE%\UnrealEngine-6-src.
# Every level the record names is cooked (WP-F10: its level_digests' keys: all environments, all vehicles, the player,
# cargo, obstacles and the terrain level), each stamp checked against StampFormat and the record's provenance.archive.
# Only this scenario's bundle is staged as a loose pack. -ListOnly prints the bundle and the stamp results (no FX check, no -Check, no
# packaging); -SimPackCli <exe> is forwarded to the SCPrepare -Check run (a record prepared with an explicit writer) and, for a
# record with a terrain level, must be the writer provenance.writer names (its BLAKE3; checked also with -ListOnly).
# The stage-only mode (WP-W9 PR K, docs/work-packages/WP-W9-planet-in-unreal.md row K): the Development game staged for
# measuring, what the nightly gate `runtime-mesh` stages for the viewer (scripts/lib/nightly.ps1), but the game and no
# prepared scenario. A map given by -Map (default /Game/Maps/Presets/Viewer_Space, the smallest map of the game's
# project that starts) is cooked and staged as loose files (-NoDefaultMaps, AllowLooseCookedPackageWriter), nothing
# archived, nothing zipped, into a folder of its own under out/ (out\stage\<map>, or -Out). The planet's content
# folder (-PlanetContent, WP-W9 5.5: the prep step writes it under game/Content/SC/Planet) is cooked with the map
# (-COOKDIR); the piece library (-PieceLibrary, uc-planet's cut::write format, made by `cargo run -p uc-planet
# --example pieces`) is copied as loose files beside the game's other loose packs, under Content\SCPacks\PlanetPieces,
# where the game's planet routes will read it (WP-W9 PR J). Either folder, given and missing, refuses in one line.
# ucsim.dll must lie in the stage (UcSimLib.Build.cs stages it beside the game module): without it the script refuses in
# one line naming game/scripts/build_ucsim.ps1. Last, unless -NoStart, the staged game starts by itself (the map as its
# URL, -SCRpc=<-Port>), answers /health (Start-SCProcess waits for it) and ends (/quit); -StartOnly starts the game of a
# stage an earlier run finished (staged.txt, the last file written into it: a stage without it was never finished and
# refuses), without building anything. Hold the caller's lock: a cook and a stage under `ue`, a start under `run`.
# Usage: game/scripts/package_showcase.ps1 -Scenario golem_showcase
#        [-Config Development|Shipping] [-Out <dir>] [-Engine <UE 6 source fork>] [-ListOnly] [-SimPackCli <exe>]
#        game/scripts/package_showcase.ps1 -StageOnly [-Map /Game/Maps/Presets/Viewer_Space] [-PlanetContent <folder>]
#        [-PieceLibrary <folder>] [-Config Development] [-Out <dir>] [-Port 8770] [-NoStart | -StartOnly]
param(
    [ValidateSet('Win64')][string]$Platform = 'Win64',
    [string]$Scenario = '',
    [string]$Out = '',
    [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }),
    [string]$Config = 'Development',
    [switch]$ListOnly,
    [string]$SimPackCli = '',
    [switch]$StageOnly,
    [string]$Map = '/Game/Maps/Presets/Viewer_Space',
    [string]$PlanetContent = '',
    [string]$PieceLibrary = '',
    [int]$Port = 8770,
    [switch]$NoStart,
    [switch]$StartOnly
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
# Invoke-Editor (waits for the editor alone, not zenserver, and kills one that outlives its time limit;
# UE_EDITOR_TIMEOUT_MIN overrides every limit below) and Format-EditorArg.
. (Join-Path $Root 'scripts\lib\editor.ps1')
. (Join-Path $PSScriptRoot 'lib\scenario_bundle.ps1')
$Project = Join-Path $Root 'game\UnrealCitizen.uproject'
# The archive directory is UAT's (DeploymentContext): -Out itself when a part of its path starts with the platform's
# name (Windows / Win64), else -Out\Windows. The staging directory is not this: the engine always appends the platform's
# name to it (DeploymentContext: StageDirectory = Combine(BaseStageDirectory, FinalCookPlatform)).
function Get-DeployDir([string]$Out) {
    if ($Out.Split('\', [StringSplitOptions]::RemoveEmptyEntries) | Where-Object { $_ -like 'Windows*' -or $_ -like 'Win64*' }) { $Out } else { Join-Path $Out 'Windows' }
}
if (-not (Test-Path (Join-Path $Engine 'Engine\Build\BatchFiles\RunUAT.bat'))) {
    throw "No UE 6 source fork at $Engine (pass -Engine or set UE_ENGINE_ROOT)."
}
if (-not (Test-Path (Join-Path $Root 'plugins\NVIDIA\DLSS'))) {
    Write-Warning 'NVIDIA DLSS is not installed (scripts/install_dlss.ps1): the build anti-aliases with TSR instead of DLAA.'
}

if ($StageOnly) {
    if ($Scenario) { throw 'the stage-only mode stages no scenario: pass no -Scenario' }
    if ($ListOnly) { throw '-ListOnly lists the showcase mode''s bundle: not with -StageOnly' }
    if ($SimPackCli) { throw '-SimPackCli checks the showcase mode''s pack writer: not with -StageOnly' }
    if ($NoStart -and $StartOnly) { throw 'choose one: -NoStart (do not start) or -StartOnly (start without staging)' }
    if ($Map -notmatch '^/Game/[\w/]+$') { throw "a map goes as its package path (like /Game/Maps/Viewer), not: $Map" }
    $MapFile = Join-Path $Root ('game\Content' + $Map.Substring(5).Replace('/', '\') + '.umap')
    if (-not (Test-Path -LiteralPath $MapFile -PathType Leaf)) { throw "no map $Map ($MapFile)" }
    if (-not $Out) { $Out = Join-Path $Root ('out\stage\' + ($Map -split '/' | Select-Object -Last 1)) }
    # Absolute here: UAT resolves a relative -stagingdirectory against the engine root, not this directory.
    $Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
    # The stage is always <Out>\Windows: the engine appends the platform's name to -stagingdirectory whatever the path
    # (only the archive keeps its rule above, Get-DeployDir).
    $StageDir = Join-Path $Out 'Windows'
    $GameExe = Join-Path $StageDir 'UnrealCitizen\Binaries\Win64\UnrealCitizen.exe'
    $StagedFile = Join-Path $StageDir 'staged.txt'
    if ($StartOnly) {
        if ($PlanetContent -or $PieceLibrary) { throw '-StartOnly starts the stage as it stands: -PlanetContent and -PieceLibrary go with staging' }
        if (-not (Test-Path -LiteralPath $GameExe -PathType Leaf)) { throw "no staged game at $GameExe (stage one first: -StageOnly, without -StartOnly)" }
        if (-not (Test-Path -LiteralPath $StagedFile -PathType Leaf)) { throw "the stage at $StageDir was never finished (no staged.txt): stage again (-StageOnly, without -StartOnly)" }
    } else {
        if (Test-Path -LiteralPath $Out) { throw "the stage $Out is there already: remove it, or pass another -Out" }
        if ($PlanetContent) {
            $PlanetContent = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PlanetContent)
            if (-not (Test-Path -LiteralPath $PlanetContent -PathType Container)) { throw "the planet's content folder $PlanetContent is missing" }
            if ($PlanetContent -match '\s') { throw "the planet's content folder must have no spaces in its path (the cooker takes it as one word): $PlanetContent" }
        }
        if ($PieceLibrary) {
            $PieceLibrary = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PieceLibrary)
            if (-not (Test-Path -LiteralPath $PieceLibrary -PathType Container)) { throw "the piece library $PieceLibrary is missing" }
        }
        # No marker while a stage is being made: only a finished one may say so.
        if (Test-Path -LiteralPath $StagedFile) { Remove-Item -LiteralPath $StagedFile -Force }
        # Loose files, as the nightly runtime-mesh gate stages the viewer: -NoDefaultMaps cooks the one named map only.
        $Cooker = "-NoDefaultMaps -Cook.AllowLooseCookedPackageWriter=true$(if ($PlanetContent) { " -COOKDIR=$PlanetContent" })"
        $Begin = Get-Date
        & (Join-Path $Engine 'Engine\Build\BatchFiles\RunUAT.bat') BuildCookRun "-project=$Project" "-platform=$Platform" "-clientconfig=$Config" `
            -build -cook -stage -skipzenstore -nocompileeditor -nodebuginfo -unattended -utf8output `
            "-stagingdirectory=$Out" "-map=$Map" "-AdditionalCookerOptions=$Cooker"
        if ($LASTEXITCODE -ne 0) { throw "BuildCookRun failed ($LASTEXITCODE)" }
        # The piece library lies as loose files beside the game's other loose packs, for the game's planet routes.
        if ($PieceLibrary) {
            $Pieces = Join-Path $StageDir 'UnrealCitizen\Content\SCPacks\PlanetPieces'
            New-Item -ItemType Directory -Force $Pieces | Out-Null
            Get-ChildItem -LiteralPath $PieceLibrary -Force | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $Pieces -Recurse -Force }
        }
        # The game links the sim library in every target (UcSimLib.Build.cs): a stage without it is not the game.
        $UcSim = Join-Path $StageDir 'UnrealCitizen\Binaries\Win64\ucsim.dll'
        if (-not (Test-Path -LiteralPath $UcSim -PathType Leaf)) { throw "No ucsim.dll in the stage ($UcSim): run game/scripts/build_ucsim.ps1 and stage again" }
        # Last thing written into the stage: -StartOnly takes a stage only with it (a marker from a stage that was
        # interrupted half way says a wrong thing).
        [IO.File]::WriteAllText($StagedFile, "map=$Map config=$Config staged=$(Get-Date -Format s)")
        $Bytes = (Get-ChildItem -LiteralPath $StageDir -Recurse -File -Force | Measure-Object Length -Sum).Sum
        Write-Output ("STAGED {0} map={1} config={2} seconds={3} bytes={4}" -f $StageDir, $Map, $Config, [int]((Get-Date) - $Begin).TotalSeconds, $Bytes)
    }
    if (-not $NoStart) {
        # Start-SCProcess waits for /health on the port and ends one that does not come up (viewer/scripts/rpc/SCRpc.psm1).
        Import-Module (Join-Path $Root 'viewer\scripts\rpc\SCRpc.psm1') -Force
        $Argv = @($Map, '-windowed', '-resx=1920', '-resy=1080', '-nosplash', '-RenderOffScreen', '-unattended', '-nopause', "-SCRpc=$Port")
        $Game = Start-SCProcess -FilePath $GameExe -ArgumentList $Argv -Port $Port -WindowStyle Minimized -WorkingDirectory $StageDir -StartTimeoutSec 600
        Write-Output "STARTED map=$Map port=$Port (answered /health)"
        Stop-SCViewer $Game
    }
    return
}
if (-not $Scenario) { throw 'say what to do: -Scenario <name> (the showcase package) or -StageOnly (the game staged with no scenario)' }
if ($NoStart -or $StartOnly -or $PlanetContent -or $PieceLibrary) { throw '-PlanetContent, -PieceLibrary, -NoStart and -StartOnly belong to the stage-only mode (-StageOnly)' }
if (-not $Out) { $Out = Join-Path $Root "out\win64\$Scenario" }
# Absolute here: UAT resolves a relative -archivedirectory against the engine root, not this directory.
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
$ArchiveDir = Get-DeployDir $Out

# The scenario's record (FUCPrepared, Content/SCPrepared/<name>.json) names its prepared levels. The record carries its
# format (FUCPrepared::RecordFormat), each level its stamp format (FUCPrepared::StampFormat, in <level>.cookformat beside
# its .umap; split from the record's in WP-F10). An older preparation keeps outdated screens and pooled meshes, so it is
# refused rather than packaged.
$Prepare = "UnrealEditor-Cmd `"$Root\game\UnrealCitizen.uproject`" -run=SCPrepare -Scenario=$Scenario -AllowCommandletRendering -unattended"
$Header = Join-Path $Root 'game\Source\UnrealCitizen\Public\UCScenario.h'
$HeaderText = Get-Content -Raw $Header
$RecordFormat = [int]([regex]::Match($HeaderText, 'RecordFormat = (\d+);').Groups[1].Value)
$StampFormat = [int]([regex]::Match($HeaderText, 'StampFormat = (\d+);').Groups[1].Value)
if (-not $RecordFormat -or -not $StampFormat) { throw "No RecordFormat or StampFormat in $Header" }
$RecordFile = Join-Path $Root "game\Content\SCPrepared\$Scenario.json"
if (-not (Test-Path $RecordFile)) { throw "Scenario $Scenario is not prepared (no $RecordFile): run $Prepare" }
$Record = [IO.File]::ReadAllText($RecordFile) | ConvertFrom-Json
$Content = Join-Path $Root 'game\Content'
$Bundle = Get-ScenarioBundlePath $Record $Scenario
if (-not (Test-Path -LiteralPath (Join-Path $Content $Bundle) -PathType Leaf)) { throw "Missing ${Bundle}: run $Prepare" }
if ([int]$Record.format -ne $RecordFormat) { throw "Scenario $Scenario was prepared with format $($Record.format), current $RecordFormat`: run $Prepare" }
$Definition = Join-Path $Root "game\Config\Scenarios\$Scenario.json"
if (-not (Test-Path $Definition)) { throw "No scenario $Definition" }
# Character for character, line ends aside (a checkout can turn LF into CRLF), as the game compares (FUCPrepared::Problem).
function ConvertTo-Comparable([string]$Text) { $Text.Replace("`r`n", "`n") }
if ((ConvertTo-Comparable ([IO.File]::ReadAllText($Definition))) -cne (ConvertTo-Comparable $Record.definition)) { throw "Scenario $Scenario changed since it was prepared: run $Prepare" }
# Its cargo setup (Config/Cargo/<cargo>.json) as prepared: the packaged game has only the record's copy.
$CargoName = (ConvertFrom-Json $Record.definition).cargo
$CargoText = ''
if ($CargoName) {
    $CargoFile = Join-Path $Root "game\Config\Cargo\$CargoName.json"
    if (-not (Test-Path $CargoFile)) { throw "Scenario $Scenario names the cargo setup $CargoName, but there is no $CargoFile" }
    $CargoText = [IO.File]::ReadAllText($CargoFile)
}
if ((ConvertTo-Comparable $CargoText) -cne (ConvertTo-Comparable ([string]$Record.cargo_definition))) { throw "The cargo setup of scenario $Scenario changed since it was prepared: run $Prepare" }
if (-not $Record.player_level) { throw "Scenario $Scenario's record names no player body level: run $Prepare" }
if (-not $Record.traversal_clips) { throw "Scenario $Scenario's record names no traversal clips: run $Prepare" }
# Every level the record names (WP-F10 section 3: level_digests holds exactly them, each once: the environments, the
# vehicles, the player body, the cargo boxes and the obstacles; the shallow check refuses another key set).
if (-not $Record.level_digests) { throw "Scenario $Scenario's record names no level digests: run $Prepare" }
$Levels = @($Record.level_digests.PSObject.Properties | ForEach-Object { $_.Name } | Sort-Object -Unique)
foreach ($Named in @($Record.vehicle_level, $Record.player_level, $Record.environment_level) | Where-Object { $_ }) {
    if ($Levels -notcontains $Named) { throw "Scenario $Scenario's level_digests leave out $Named`: run $Prepare" }
}
$Build = [string]$Record.provenance.archive
if (-not $Build) { throw "Scenario $Scenario's record names no provenance.archive: run $Prepare" }
# The levels are cooked as maps; the traversal clips (an asset under /Game/SC/Players/Traversal, always cooked) and the music
# waves (assets under /Game/SC/Music, always cooked; WP-O1-4b-3c) are checked alike.
$Assets = @($Record.traversal_clips)
if ($Record.music_waves) { $Assets += @($Record.music_waves.PSObject.Properties | ForEach-Object { $_.Value }) }
$Stale = @()
foreach ($Level in $Levels + $Assets) {
    $Extension = if ($Assets -contains $Level) { '.uasset' } else { '.umap' }
    $File = Join-Path $Root ('game\Content' + $Level.Substring(5).Replace('/', '\') + $Extension)
    $Stamp = [IO.Path]::ChangeExtension($File, '.cookformat')
    # A complete stamp (FUCPrepared::IsLevelCurrent): the format on line 1, the archive build on line 2, the save's id on
    # line 3; the build must be the record's provenance.archive (WP-F10 section 4: a stamp from another build is refused).
    $Lines = if (Test-Path $Stamp) { @(Get-Content $Stamp) } else { @() }
    $Have = if ($Lines.Count -ge 1 -and $Lines[0].Trim() -match '^\d+$') { [int]$Lines[0].Trim() } else { 0 }
    $StampBuild = if ($Lines.Count -ge 2) { $Lines[1].Trim() } else { '' }
    $Why = if (-not (Test-Path $File)) { "not prepared ($File)" }
           elseif ($Have -ne $StampFormat -or $Lines.Count -lt 3 -or -not $StampBuild -or -not $Lines[2].Trim()) { "stale or not finished (stamp format $Have, current $StampFormat)" }
           elseif ($StampBuild -cne $Build) { "prepared from archive build $StampBuild, the record's is $Build" }
           else { '' }
    Write-Output ("LEVEL {0} {1} stamp_format={2} build={3}{4}" -f $(if ($Why) { 'STALE' } else { 'ok' }), $Level, $Have, $StampBuild, $(if ($Why) { ": $Why" } else { '' }))
    if ($Why) { $Stale += "$Level is $Why" }
}
if ($Stale) { throw "$($Stale[0]) ($($Stale.Count) stale): run $Prepare" }
# The traversal clips were read from these very levels (FUCPrepared::TraversalSources): their stamp's fourth line names the
# ids (third lines) of the body, vehicle and environment levels; a level saved again since makes them stale.
function Get-StampLine([string]$Package, [int]$Index) {
    if (-not $Package) { return '' }
    $Stamp = Join-Path $Root ('game\Content' + $Package.Substring(5).Replace('/', '\') + '.cookformat')
    $Lines = if (Test-Path $Stamp) { @(Get-Content $Stamp) } else { @() }
    if ($Lines.Count -gt $Index) { $Lines[$Index].Trim() } else { '' }
}
$Sources = (Get-StampLine $Record.player_level 2) + '|' + (Get-StampLine $Record.vehicle_level 2) + '|' + (Get-StampLine $Record.environment_level 2)
if ((Get-StampLine $Record.traversal_clips 3) -cne $Sources) { throw "The traversal clips $($Record.traversal_clips) were read from other levels than the record's: run $Prepare" }
# WP-F10 PR 2: a record with a terrain level was made by one writer (provenance.writer, the BLAKE3 of the executable prep
# ran; the terrain level's stamp records it too). An explicit -SimPackCli must be that very file: a rebuilt writer is
# another identity whatever its output would be, and -Check refuses it without regenerating (SCPrepareTerrain).
if ($Record.terrain_level -and $SimPackCli) {
    $Cli = (Resolve-Path -LiteralPath $SimPackCli).Path
    # The digest is the engine's BLAKE3 of the file's bytes (SCPrepare -WriterDigest), never the writer's own report: a
    # changed executable could print the recorded digest (WP-F10 PR 2 review r1).
    $DigestLog = Join-Path ([System.IO.Path]::GetTempPath()) ("sc-writer-digest-{0}.log" -f [guid]::NewGuid().ToString('N'))
    $DigestEditor = Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
    # One command line written out, the quote right after '=' as Unreal's FParse::Value reads a quoted value (a path with
    # spaces would otherwise be cut at the first space; review r2).
    $DigestArgs = "`"$Project`" -run=SCPrepare -WriterDigest=`"$Cli`" -unattended -nosplash -nopause -abslog=`"$DigestLog`""
    # 15 minutes for one digest; a timeout is exit -1.
    $DigestExit = (Invoke-Editor -Editor $DigestEditor -Arguments $DigestArgs -TimeoutMin 15).ExitCode
    $Line = if (Test-Path $DigestLog) { (Select-String -Path $DigestLog -Pattern 'SC_WRITER_DIGEST ([0-9a-f]{64}) ' | Select-Object -Last 1) } else { $null }
    Remove-Item $DigestLog -ErrorAction SilentlyContinue
    if ($DigestExit -ne 0 -or -not $Line) { throw "SCPrepare -WriterDigest=$Cli failed (exit $DigestExit)" }
    $WriterDigest = $Line.Matches[0].Groups[1].Value
    $Want = [string]$Record.provenance.writer
    Write-Output ("WRITER {0} {1} digest={2} provenance={3}" -f $(if ($WriterDigest -ceq $Want) { 'ok' } else { 'CHANGED' }), $Cli, $WriterDigest, $Want)
    if ($WriterDigest -cne $Want) { throw "The writer changed ($Cli is $WriterDigest, the record's provenance.writer $Want): prepare again: run $Prepare" }
}
Write-Output "LISTED scenario=$Scenario levels=$($Levels.Count) assets=$($Assets.Count) stamp_format=$StampFormat build=$Build bundle=$Bundle"
if ($ListOnly) { return }
$Maps = '/Game/Maps/Viewer+' + ($Levels -join '+')
$Extra = ' -SCMaxQuality'

# The built FX must carry the current generated contract (WP-E1 E1-6 review): systems built for an older runtime contract load but
# play with stale behaviour, so they are refused here (rebuild them with -run=SCFxBuild).
# Both editor runs go through Invoke-Editor: each argument one element, quoted here where it holds a space (the
# project path; -SimPackCli="<path>", the quote after '=' as FParse::Value reads it), and a time limit, so a stuck
# commandlet fails the packaging instead of holding it for ever.
$Editor = Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Fx = Invoke-Editor -Editor $Editor -TimeoutMin 60 -Arguments @("`"$Project`"", '-run=SCFxBuild', '-VerifyContract', '-unattended', '-nosplash', '-nopause')
if ($Fx.TimedOut) { throw "SCFxBuild -VerifyContract was still running after its time limit and was killed" }
if ($Fx.ExitCode -ne 0) { throw "Stale FX under /Game/SC/FX (SC_FX_STALE in the log; exit $($Fx.ExitCode)): rebuild them with -run=SCFxBuild first." }
# The record runs as the game decides it (FUCPrepared::Problem: every level, box, obstacle, music wave and Garage detail).
$CheckArgs = @("`"$Project`"", '-run=SCPrepare', "-Scenario=$Scenario", '-Check', '-unattended', '-nosplash', '-nopause')
if ($SimPackCli) { $CheckArgs += (Format-EditorArg "-SimPackCli=$((Resolve-Path -LiteralPath $SimPackCli).Path)") }
$Check = Invoke-Editor -Editor $Editor -TimeoutMin 120 -Arguments $CheckArgs
if ($Check.TimedOut) { throw "SCPrepare -Check -Scenario=$Scenario was still running after its time limit and was killed" }
if ($Check.ExitCode -ne 0) { throw "Scenario $Scenario's prepared record is stale (SC_PREPARE_CHECK in the log; exit $($Check.ExitCode)): run $Prepare" }

& (Join-Path $Engine 'Engine\Build\BatchFiles\RunUAT.bat') BuildCookRun "-project=$Project" "-platform=$Platform" "-clientconfig=$Config" `
    -build -cook -stage -pak -iostore -package -archive "-archivedirectory=$Out" "-map=$Maps" -nocompileeditor -unattended -utf8output `
    "-cmdline=-Scenario=$Scenario$Extra"
if ($LASTEXITCODE -ne 0) { throw "BuildCookRun failed ($LASTEXITCODE)" }
# The game has no archive library since WP-O1-4c-3b; archiving leaves files of an earlier package in place, so a
# scbridge.dll / .pdb from before the split would still ship: remove them from this game's binaries only (-Out may be
# shared with other packages, which need theirs).
foreach ($Stale in 'scbridge.dll', 'scbridge.pdb') {
    $Path = Join-Path $ArchiveDir "UnrealCitizen\Binaries\Win64\$Stale"
    if (Test-Path -LiteralPath $Path) { Remove-Item -LiteralPath $Path -Force; Write-Output "REMOVED_STALE $Path" }
}
# The sim opens the bundle through the filesystem, at its recorded path under Content.
$PackagedContent = Join-Path $ArchiveDir 'UnrealCitizen\Content'
Copy-ScenarioBundle $Bundle $Content $PackagedContent
Assert-ScenarioBundle $Bundle $PackagedContent $ArchiveDir
# A Windows build does not read the staged command line (UECommandLine.txt): the launcher passes it.
$Launcher = "@echo off`r`nrem UnrealCitizen showcase: scenario $Scenario ($Config).`r`nstart `"`" `"%~dp0UnrealCitizen.exe`" -Scenario=$Scenario$Extra -SCShowcase %*`r`n"
[IO.File]::WriteAllText((Join-Path $ArchiveDir 'Play_UnrealCitizen.bat'), $Launcher)
Write-Output "PACKAGED $ArchiveDir"
