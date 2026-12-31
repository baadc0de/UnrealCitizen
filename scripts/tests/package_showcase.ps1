# game/scripts/package_showcase.ps1 (WP-W9 K): -StageOnly refuses in one line a planet content folder or a piece
# library that is given and missing, and a stage without ucsim.dll (naming game/scripts/build_ucsim.ps1, which builds
# it); -StartOnly refuses in one line without a stage or without the staged.txt that a finished stage writes last. The
# stage is always <Out>\Windows, also when -Out names Windows (the staging directory is not the archive). The showcase
# mode passes the engine's tool the arguments it always had. In a scratch checkout with a stand-in engine (RunUAT.bat
# records its arguments and writes the layout its caller expects; the editor runs are stubbed): nothing cooks, nothing
# starts.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$scratch = Join-Path $root "out\codex\package-showcase-$PID"
$game = Join-Path $scratch 'game'
$engineOld = Join-Path $scratch 'engine-old'
$engineNew = Join-Path $scratch 'engine-new'
$engineWin = Join-Path $scratch 'engine-win'
$outOld = Join-Path $scratch 'out-old'
$outNew = Join-Path $scratch 'out-new'
$outWin = Join-Path $scratch 'Windows-measure'
$uatOld = Join-Path $scratch 'uat-old.txt'
$uatNew = Join-Path $scratch 'uat-new.txt'
$uatWin = Join-Path $scratch 'uat-win.txt'
$showcase = Join-Path $game 'scripts\package_showcase.ps1'
function New-File([string]$Path, [string[]]$Text) {
    New-Item -ItemType Directory -Force (Split-Path $Path) | Out-Null
    [IO.File]::WriteAllLines($Path, [string[]]$Text)
}
# A stand-in of the engine's tool: the raw command line into $ArgsFile (as the engine's RunUAT.bat hands it to
# DotNet; cmd would split an unquoted -x=y over its %1 %2), then the layout its caller expects. NOUCSIM leaves ucsim.dll
# out (case 4).
function New-RunUat([string]$Engine, [string]$ArgsFile, [string]$BinDir, [string]$ContentDir) {
    # (Each concatenation parenthesized: in an array literal the comma binds tighter than the plus.)
    $lines = @('@echo off')
    if ($BinDir) {
        $lines += @(("mkdir `"$BinDir`" 2>nul"), ("echo game> `"$BinDir\UnrealCitizen.exe`""), ('if not defined NOUCSIM echo dll> "' + $BinDir + '\ucsim.dll"'))
    }
    if ($ContentDir) { $lines += @("mkdir `"$ContentDir`" 2>nul") }
    $lines += @(('>>"' + $ArgsFile + '" echo %*'), 'exit /b 0')
    New-File (Join-Path $Engine 'Engine\Build\BatchFiles\RunUAT.bat') $lines
}
# The command line as PowerShell hands it to a native tool: an argument with spaces goes in quotes.
function Join-ToolArgs([string[]]$ToolArgs) { ($ToolArgs | ForEach-Object { if ($_ -match '\s') { '"{0}"' -f $_ } else { $_ } }) -join ' ' }
try {
    if (-not (Test-Path "$root\game\Content\Maps\Presets\Viewer_Space.umap")) { throw 'the default stage map /Game/Maps/Presets/Viewer_Space is not in the game project' }
    New-Item -ItemType Directory -Force "$game\scripts\lib" | Out-Null
    Copy-Item "$root\game\scripts\package_showcase.ps1" $showcase
    Copy-Item "$root\game\scripts\lib\scenario_bundle.ps1" "$game\scripts\lib\scenario_bundle.ps1"
    # The stub of scripts/lib/editor.ps1: the two editor runs of the showcase mode end at once and well; nothing starts.
    $stub = @'
function Format-EditorArg([string]$Arg) {
    if ($Arg -match '"') { throw "an editor argument with a double quote cannot be passed whole: $($Arg -replace '=.*', '=...')" }
    if ($Arg -notmatch '\s') { return $Arg }
    if ($Arg -match '^(-[^=\s]+=)(.*)$') { return "$($Matches[1])`"$($Matches[2])`"" }
    return "`"$Arg`""
}
function Invoke-Editor {
    param([Parameter(Mandatory)][string]$Editor, $Arguments, [string]$Log = '', [double]$TimeoutMin = 60)
    if (-not (Test-Path -LiteralPath $Editor -PathType Leaf)) { throw "no editor at $Editor" }
    [pscustomobject]@{ ExitCode = 0; TimedOut = $false; Seconds = 0; Log = $Log; Text = '' }
}
'@
    New-Item -ItemType Directory -Force "$scratch\scripts\lib" | Out-Null
    [IO.File]::WriteAllText("$scratch\scripts\lib\editor.ps1", $stub)
    New-RunUat $engineOld $uatOld '' (Join-Path $outOld 'Windows\UnrealCitizen\Content')
    New-RunUat $engineNew $uatNew (Join-Path $outNew 'Windows\UnrealCitizen\Binaries\Win64') (Join-Path $outNew 'Windows\UnrealCitizen\Content')
    # The stand-in of a -Out whose path names Windows: the engine appends Windows to the staging directory all the same.
    New-RunUat $engineWin $uatWin (Join-Path $outWin 'Windows\UnrealCitizen\Binaries\Win64') (Join-Path $outWin 'Windows\UnrealCitizen\Content')
    New-File "$engineOld\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" @('editor') # the stub checks the path the script names
    # The showcase mode's scenario, as prepared as it checks: record, definition, one level, the traversal clips, a bundle.
    New-Item -ItemType Directory -Force "$game\Content\SCPrepared", "$game\Config\Scenarios" | Out-Null
    $definition = '{"cargo": ""}'
    [ordered]@{
        format = 7; scenario = 'stage_test'; definition = $definition
        player_level = '/Game/SCPrepared/test_level'; traversal_clips = '/Game/SC/Players/Traversal/Traversal_test'
        level_digests = @{ '/Game/SCPrepared/test_level' = '0f0f' }
        provenance = @{ archive = 'testbuild' }
        bundle = @{ pack = 'SCPacks/stage_test/bundle.ucpack' }
    } | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$game\Content\SCPrepared\stage_test.json" -Encoding ascii
    [IO.File]::WriteAllText("$game\Config\Scenarios\stage_test.json", $definition)
    New-File "$game\Content\SCPrepared\test_level.umap" @('level')
    New-File "$game\Content\SCPrepared\test_level.cookformat" @('3', 'testbuild', 'testid')
    New-File "$game\Content\SC\Players\Traversal\Traversal_test.uasset" @('clips')
    New-File "$game\Content\SC\Players\Traversal\Traversal_test.cookformat" @('3', 'testbuild', 'testid', 'testid||')
    New-File "$game\Content\SCPacks\stage_test\bundle.ucpack" @('bundle')
    New-File "$game\Source\UnrealCitizen\Public\UCScenario.h" @('static const int32 RecordFormat = 7;', 'static const int32 StampFormat = 3;')
    New-File "$game\Content\Maps\StageTest.umap" @('map')
    New-File "$scratch\planet\Ground.uasset" @('ground')
    New-File "$scratch\pieces\sheets.json" @('{"digest": "0f0f"}')
    New-File "$scratch\pieces\sheets.i16" @('sheets')

    # 1. The showcase mode: the arguments to the engine's tool are the ones it always had, and it reaches its end.
    $said = @(& $showcase -Scenario stage_test -Engine $engineOld -Out $outOld)
    if (-not ($said | Where-Object { $_ -like 'PACKAGED *' })) { throw 'the showcase mode did not reach its end' }
    $expectedOld = @(
        'BuildCookRun',
        "-project=$game\UnrealCitizen.uproject",
        '-platform=Win64',
        '-clientconfig=Development',
        '-build', '-cook', '-stage', '-pak', '-iostore', '-package', '-archive',
        "-archivedirectory=$outOld",
        '-map=/Game/Maps/Viewer+/Game/SCPrepared/test_level',
        '-nocompileeditor', '-unattended', '-utf8output',
        '-cmdline=-Scenario=stage_test -SCMaxQuality'
    )
    $got = @(Get-Content -LiteralPath $uatOld)
    if ($got.Count -ne 1 -or $got[0] -cne (Join-ToolArgs $expectedOld)) { throw "the showcase mode's arguments to the engine's tool changed: $($got -join ' ')" }

    # 2. The stage-only mode: a folder that is given and missing refuses in one line, before anything is built.
    $refused = $false
    try { & $showcase -StageOnly -NoStart -Map /Game/Maps/StageTest -PlanetContent "$scratch\no-planet" -Engine $engineNew -Out $outNew | Out-Null }
    catch { $refused = $_.Exception.Message -like "the planet's content folder * is missing" }
    if (-not $refused) { throw 'a missing planet content folder was accepted' }
    $refused = $false
    try { & $showcase -StageOnly -NoStart -Map /Game/Maps/StageTest -PieceLibrary "$scratch\no-pieces" -Engine $engineNew -Out $outNew | Out-Null }
    catch { $refused = $_.Exception.Message -like 'the piece library * is missing' }
    if (-not $refused) { throw 'a missing piece library was accepted' }

    # 3. The stage: the planet's content folder is cooked with the map, the piece library lies as loose files, the
    #    staged game and ucsim.dll are there, and the stage's size and time are said.
    $said = @(& $showcase -StageOnly -NoStart -Map /Game/Maps/StageTest -PlanetContent "$scratch\planet" -PieceLibrary "$scratch\pieces" -Engine $engineNew -Out $outNew)
    if (-not ($said | Where-Object { $_ -like 'STAGED * seconds=* bytes=*' })) { throw 'the stage-only mode did not reach its end' }
    $expectedNew = @(
        'BuildCookRun',
        "-project=$game\UnrealCitizen.uproject",
        '-platform=Win64',
        '-clientconfig=Development',
        '-build', '-cook', '-stage', '-skipzenstore', '-nocompileeditor', '-nodebuginfo', '-unattended', '-utf8output',
        "-stagingdirectory=$outNew",
        '-map=/Game/Maps/StageTest',
        "-AdditionalCookerOptions=-NoDefaultMaps -Cook.AllowLooseCookedPackageWriter=true -COOKDIR=$scratch\planet"
    )
    $got = @(Get-Content -LiteralPath $uatNew)
    if ($got.Count -ne 1 -or $got[0] -cne (Join-ToolArgs $expectedNew)) { throw "the stage-only mode's arguments to the engine's tool changed: $($got -join ' ')" }
    foreach ($file in 'sheets.json', 'sheets.i16') { if (-not (Test-Path "$outNew\Windows\UnrealCitizen\Content\SCPacks\PlanetPieces\$file")) { throw "the piece library was not staged: $file" } }
    foreach ($file in 'UnrealCitizen.exe', 'ucsim.dll') { if (-not (Test-Path "$outNew\Windows\UnrealCitizen\Binaries\Win64\$file")) { throw "the stand-in engine did not stage $file" } }
    if (-not (Test-Path "$outNew\Windows\staged.txt")) { throw 'the finished stage has no staged.txt marker' }

    # 4. A stage without ucsim.dll refuses in one line that names the script which builds it.
    Remove-Item -LiteralPath $outNew -Recurse -Force
    Remove-Item -LiteralPath $uatNew -Force
    $env:NOUCSIM = '1'
    try {
        $refused = $false
        try { & $showcase -StageOnly -NoStart -Map /Game/Maps/StageTest -Engine $engineNew -Out $outNew | Out-Null }
        catch { $refused = $_.Exception.Message -like 'No ucsim.dll in the stage (*): run game/scripts/build_ucsim.ps1*' }
        if (-not $refused) { throw 'a stage without ucsim.dll was accepted' }
    } finally { Remove-Item Env:NOUCSIM -ErrorAction SilentlyContinue }

    # 5. -StartOnly refuses in one line a stage that was never finished (case 4 left one: a game, no ucsim, no marker).
    $refused = $false
    try { & $showcase -StageOnly -StartOnly -Map /Game/Maps/StageTest -Engine $engineNew -Out $outNew | Out-Null }
    catch { $refused = $_.Exception.Message -like 'the stage at * was never finished (no staged.txt)*' }
    if (-not $refused) { throw '-StartOnly accepted a stage that was never finished' }

    # 6. -StartOnly refuses in one line when no stage is there.
    $refused = $false
    try { & $showcase -StageOnly -StartOnly -Map /Game/Maps/StageTest -Engine $engineNew -Out "$outNew-2" | Out-Null }
    catch { $refused = $_.Exception.Message -like 'no staged game at *' }
    if (-not $refused) { throw '-StartOnly without a stage was accepted' }

    # 7. The stage is always <Out>\Windows: a part of -Out's path that starts with Windows changes nothing (unlike the
    #    archive, whose rule the stage does not follow).
    $said = @(& $showcase -StageOnly -NoStart -Map /Game/Maps/StageTest -PieceLibrary "$scratch\pieces" -Engine $engineWin -Out $outWin)
    if (-not ($said | Where-Object { $_ -like "STAGED $outWin\Windows *" })) { throw 'a -Out naming Windows did not stage into <Out>\Windows' }
    $expectedWin = @(
        'BuildCookRun',
        "-project=$game\UnrealCitizen.uproject",
        '-platform=Win64',
        '-clientconfig=Development',
        '-build', '-cook', '-stage', '-skipzenstore', '-nocompileeditor', '-nodebuginfo', '-unattended', '-utf8output',
        "-stagingdirectory=$outWin",
        '-map=/Game/Maps/StageTest',
        '-AdditionalCookerOptions=-NoDefaultMaps -Cook.AllowLooseCookedPackageWriter=true'
    )
    $got = @(Get-Content -LiteralPath $uatWin)
    if ($got.Count -ne 1 -or $got[0] -cne (Join-ToolArgs $expectedWin)) { throw "the stage-only mode's arguments to the engine's tool changed: $($got -join ' ')" }
    if (Test-Path "$outWin\UnrealCitizen") { throw 'the stage went into <Out> itself (the archive rule), not <Out>\Windows' }
    if (-not (Test-Path "$outWin\Windows\UnrealCitizen\Content\SCPacks\PlanetPieces\sheets.json")) { throw 'the piece library did not land in <Out>\Windows' }
    if (-not (Test-Path "$outWin\Windows\staged.txt")) { throw 'the finished stage has no staged.txt marker' }
} finally {
    Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue
}
'PASS package showcase'
