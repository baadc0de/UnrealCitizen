# WP-F10 PR 2 §8, the writer checks of a terrain record that need the commandlet and the packaging script
# (docs/work-packages/WP-F10-scenario.md §4), from the repository root, on a prepared scenario with terrain_mesh:
#   1. A genuinely rebuilt writer: target/debug/scviewer.exe (the record's provenance.writer), built as prep builds it and
#      kept aside, and the same `cargo build -p scviewer-cli --bin scviewer` in a target directory of its own (another
#      executable: another BLAKE3), which is deleted afterwards.
#   2. -Check -SimPackCli=<rebuilt> is refused ("the writer changed") without regenerating: the log has no terrain-mesh and
#      no scenario-verify child. -Check -SimPackCli=<prep's writer> and a plain -Check pass.
#   3. package_showcase.ps1 -ListOnly -SimPackCli <prep's writer> passes; with the rebuilt one it fails, and so does a file
#      that would report the recorded digest (the engine hashes the bytes, SCPrepare -WriterDigest).
# Each editor has a time limit (scripts/lib/editor.ps1): -TimeoutMin.
# Every command's exit and the line it printed go to <OutDir>\checks.txt; any unexpected result fails the script.
#   powershell -ExecutionPolicy Bypass -File game/scripts/f10_terrain_checks.ps1 [-Scenario phase1_route] [-OutDir out/f10pr2/terrain-checks] [-TimeoutMin 30]
param([string]$Scenario = 'phase1_route', [string]$OutDir = '', [double]$TimeoutMin = 30,
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
. "$root\scripts\lib\editor.ps1"
$Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath # from the caller's place, not from where this script goes; an error when it is not there
if (-not $OutDir) { $OutDir = "out\f10pr2\terrain-checks-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = [System.IO.Path]::GetFullPath([System.IO.Path]::Combine($root, $OutDir))
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).ProviderPath.TrimEnd('\') # as package_showcase.ps1 will name it: no separator at the end, the drive's own letter
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$project = "$root\game\UnrealCitizen.uproject"
$writer = "$root\target\debug\scviewer.exe"
$report = "$OutDir\checks.txt"
$script:failures = 0
function Note([string]$Line) { $Line | Out-File -FilePath $report -Append -Encoding utf8; $Line | Out-Host }
function Expect([string]$What, [bool]$Ok, [string]$Detail) {
    Note ("{0} {1}: {2}" -f $(if ($Ok) { 'PASS' } else { 'FAIL' }), $What, $Detail)
    if (-not $Ok) { $script:failures++ }
}
function Digest([string]$File) { ((& $writer digest $File) -split ' ')[0] }
$script:n = 0
function Check([string]$Name, [string[]]$Extra) {
    $script:n++
    $log = "$OutDir\$($script:n)-$Name.log"
    $r = Invoke-Editor -Editor $editor -Log $log -TimeoutMin $TimeoutMin -Arguments (@($project, '-run=SCPrepare', "-Scenario=$Scenario", '-Check') + $Extra + @('-unattended', '-nosplash',
        '-nopause', "-abslog=$log") | ForEach-Object { Format-EditorArg $_ })
    [pscustomobject]@{
        Exit = $r.ExitCode; Line = $(if ($r.TimedOut) { "ended at its time limit" } else { [regex]::Match($r.Text, 'SC_PREPARE_CHECK[^\r\n]*').Value }); Seconds = $r.Seconds
        Children = @([regex]::Matches($r.Text, 'SC_PREPARE_CHILD (\S+)') | ForEach-Object { $_.Groups[1].Value })
    }
}
function List([string]$Cli) {
    $ErrorActionPreference = 'Continue'
    $out = & powershell -NoProfile -ExecutionPolicy Bypass -File "$root\game\scripts\package_showcase.ps1" -Scenario $Scenario -ListOnly -SimPackCli $Cli -Engine $Engine 2>&1 | ForEach-Object { "$_" }
    [pscustomobject]@{ Exit = $global:LASTEXITCODE; Writer = ($out | Where-Object { $_ -match '^WRITER|writer changed' }) -join ' | '; Listed = ($out | Where-Object { $_ -match '^LISTED' }) -join '' }
}
Push-Location $root
try {
    $record = Get-Content "$root\game\Content\SCPrepared\$Scenario.json" -Raw | ConvertFrom-Json
    if (-not $record.terrain_level) { throw "$Scenario's record has no terrain_level: prepare it with terrain_mesh first" }
    $provenance = [string]$record.provenance.writer
    $prepWriter = "$OutDir\writer-prep.exe"
    $rebuilt = "$OutDir\writer-rebuilt.exe"
    # The very build that prep makes (SCPrepareDeep::ResolveWriter): scripts/build_ffi.ps1 builds the writer together with the library,
    # which is another file under the same name.
    & cargo build --locked -q -p scviewer-cli --bin scviewer --target-dir "$root\target"
    if ($global:LASTEXITCODE -ne 0) { throw "the writer does not build: exit $global:LASTEXITCODE" }
    Copy-Item $writer $prepWriter -Force
    Expect "target/debug/scviewer.exe is the record's writer" ((Digest $prepWriter) -ceq $provenance) "provenance.writer=$provenance"
    # --- 1. A genuinely rebuilt writer, in its own target directory (review r1): the prep's writer stays where it is, so
    # nothing needs restoring after an interruption.
    $rebuildTarget = "$OutDir\target-rebuilt"
    $savedTarget = $env:CARGO_TARGET_DIR
    try {
        $env:CARGO_TARGET_DIR = $rebuildTarget
        & cargo build --locked -q -p scviewer-cli --bin scviewer
        Expect 'cargo build in a separate target directory' ($global:LASTEXITCODE -eq 0) "exit $global:LASTEXITCODE"
        Copy-Item "$rebuildTarget\debug\scviewer.exe" $rebuilt -Force
    } finally {
        $env:CARGO_TARGET_DIR = $savedTarget
        if ([IO.Directory]::Exists("\\?\$rebuildTarget")) { [IO.Directory]::Delete("\\?\$rebuildTarget", $true) } # (gigabytes, with paths too long for Remove-Item)
    }
    $rebuiltDigest = Digest $rebuilt
    Expect 'the rebuilt writer is another identity' ($rebuiltDigest -cne $provenance) "rebuilt=$rebuiltDigest"
    Expect "target/debug still holds the prep's writer" ((Digest $writer) -ceq $provenance) $writer
    # --- 2. -Check ---
    $current = "SC_PREPARE_CHECK scenario=$Scenario current"
    $r = Check 'rebuilt-writer' @("-SimPackCli=$rebuilt")
    Expect '-Check with the rebuilt writer is refused' ($r.Exit -eq 1 -and $r.Line.StartsWith("SC_PREPARE_CHECK scenario=$Scenario stale: scenario ${Scenario}: the writer changed (") -and $r.Line.Contains("writer-rebuilt.exe is $rebuiltDigest, the record's provenance.writer $provenance)")) "$($r.Line) ($($r.Seconds) s)"
    Expect '... without regenerating (no writer child ran)' ($r.Exit -eq 1 -and $r.Children.Count -eq 0) "children: $($r.Children -join ', ')"
    $r = Check 'prep-writer' @("-SimPackCli=$prepWriter")
    Expect "-Check with the prep's writer passes" ($r.Exit -eq 0 -and $r.Line -ceq $current) "$($r.Line) ($($r.Seconds) s; children: $($r.Children -join ', '))"
    $r = Check 'plain' @()
    Expect '-Check with the built target (untouched) passes' ($r.Exit -eq 0 -and $r.Line -ceq $current) "$($r.Line) ($($r.Seconds) s)"
    # --- 3. package_showcase.ps1 -ListOnly ---
    $l = List $prepWriter
    Expect "-ListOnly -SimPackCli <the prep's writer> passes" ($l.Exit -eq 0 -and $l.Listed.StartsWith("LISTED scenario=$Scenario ") -and $l.Writer.StartsWith("WRITER ok $prepWriter digest=")) "$($l.Writer) $($l.Listed)"
    $l = List $rebuilt
    Expect '-ListOnly -SimPackCli <a rebuilt writer> fails' ($l.Exit -ne 0 -and $l.Writer.StartsWith("WRITER CHANGED $rebuilt digest=$rebuiltDigest provenance=$provenance")) $l.Writer
    # A file that would claim the recorded digest if asked (review r1): -ListOnly never asks it, it hashes the bytes.
    $liar = "$OutDir\writer-liar.cmd"
    [System.IO.File]::WriteAllText($liar, "@echo $provenance %2`r`n")
    $l = List $liar
    Expect '-ListOnly -SimPackCli <a file that reports the recorded digest> fails' ($l.Exit -ne 0 -and $l.Writer.StartsWith("WRITER CHANGED $liar digest=")) $l.Writer
    # The prep's writer under a path with spaces (review r2): -WriterDigest="<path>" reaches the engine whole.
    $spaced = "$OutDir\writer path with spaces"
    New-Item -ItemType Directory -Force $spaced | Out-Null
    Copy-Item $prepWriter "$spaced\writer prep.exe" -Force
    $l = List "$spaced\writer prep.exe"
    Expect "-ListOnly -SimPackCli <the prep's writer under a path with spaces> passes" ($l.Exit -eq 0 -and $l.Listed.StartsWith("LISTED scenario=$Scenario ") -and $l.Writer.StartsWith("WRITER ok $spaced\writer prep.exe digest=")) "$($l.Writer) $($l.Listed)"
} finally { Pop-Location }
Note "failures=$($script:failures)"
if ($script:failures) { exit 1 }
exit 0
