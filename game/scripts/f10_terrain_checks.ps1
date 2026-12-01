# WP-F10 PR 2 §8, the writer checks of a terrain record that need the commandlet and the packaging script
# (docs/work-packages/WP-F10-scenario.md §4), from the repository root, on a prepared scenario with terrain_mesh:
#   1. A genuinely rebuilt writer: target/debug/scviewer.exe (the record's provenance.writer) kept aside, the CLI's main.rs
#      touched and `cargo build -p scviewer-cli --bin scviewer` run (a relink: another BLAKE3), that build kept aside too,
#      and the original put back with a current time (cargo then holds it fresh, so the next `cargo build` keeps it).
#   2. -Check -SimPackCli=<rebuilt> is refused ("the writer changed") without regenerating: the log has no terrain-mesh and
#      no scenario-verify child. -Check -SimPackCli=<prep's writer> and a plain -Check pass.
#   3. package_showcase.ps1 -ListOnly -SimPackCli <prep's writer> passes; with the rebuilt one it fails.
# Every command's exit and the line it printed go to <OutDir>\checks.txt; any unexpected result fails the script.
#   powershell -ExecutionPolicy Bypass -File game/scripts/f10_terrain_checks.ps1 [-Scenario phase1_route] [-OutDir out/f10pr2/terrain-checks]
param([string]$Scenario = 'phase1_route', [string]$OutDir = '',
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-5.9-src' }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $OutDir) { $OutDir = "out\f10pr2\terrain-checks-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = [System.IO.Path]::GetFullPath((Join-Path $root $OutDir))
New-Item -ItemType Directory -Force $OutDir | Out-Null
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
    $start = Get-Date
    $p = Start-Process -FilePath $editor -PassThru -NoNewWindow -Wait -ArgumentList (@("`"$project`"", '-run=SCPrepare', "-Scenario=$Scenario", '-Check') + $Extra + @('-unattended', '-nosplash', '-nopause', "-abslog=`"$log`""))
    $text = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
    [pscustomobject]@{
        Exit = $p.ExitCode; Line = [regex]::Match($text, 'SC_PREPARE_CHECK[^\r\n]*').Value; Seconds = [int]((Get-Date) - $start).TotalSeconds
        Children = @([regex]::Matches($text, 'SC_PREPARE_CHILD (\S+)') | ForEach-Object { $_.Groups[1].Value })
    }
}
function List([string]$Cli) {
    $ErrorActionPreference = 'Continue'
    $out = & powershell -NoProfile -ExecutionPolicy Bypass -File "$root\game\scripts\package_showcase.ps1" -Scenario $Scenario -ListOnly -SimPackCli $Cli -Engine $Engine 2>&1 | ForEach-Object { "$_" }
    [pscustomobject]@{ Exit = $LASTEXITCODE; Writer = ($out | Where-Object { $_ -match '^WRITER|writer changed' }) -join ' | '; Listed = ($out | Where-Object { $_ -match '^LISTED' }) -join '' }
}
Push-Location $root
try {
    $record = Get-Content "$root\game\Content\SCPrepared\$Scenario.json" -Raw | ConvertFrom-Json
    if (-not $record.terrain_level) { throw "$Scenario's record has no terrain_level: prepare it with terrain_mesh first" }
    $provenance = [string]$record.provenance.writer
    $prepWriter = "$OutDir\writer-prep.exe"
    $rebuilt = "$OutDir\writer-rebuilt.exe"
    Copy-Item $writer $prepWriter -Force
    Expect "target/debug/scviewer.exe is the record's writer" ((Digest $prepWriter) -ceq $provenance) "provenance.writer=$provenance"
    # --- 1. A genuinely rebuilt writer ---
    $main = "$root\crates\scviewer-cli\src\main.rs"
    (Get-Item $main).LastWriteTime = Get-Date
    $env:CARGO_TARGET_DIR = "$root\target"
    & cargo build --locked -q -p scviewer-cli --bin scviewer
    Expect 'cargo build after touching main.rs' ($LASTEXITCODE -eq 0) "exit $LASTEXITCODE"
    Copy-Item $writer $rebuilt -Force
    Copy-Item $prepWriter $writer -Force
    # Newer than every source (Copy-Item keeps the old time, and the file is the hard link cargo checks): cargo keeps it.
    (Get-Item $writer).LastWriteTime = Get-Date
    $rebuiltDigest = Digest $rebuilt
    Expect 'the rebuilt writer is another identity' ($rebuiltDigest -cne $provenance) "rebuilt=$rebuiltDigest"
    Expect "the prep's writer is back in target/debug" ((Digest $writer) -ceq $provenance) $writer
    # --- 2. -Check ---
    $r = Check 'rebuilt-writer' @("-SimPackCli=$rebuilt")
    Expect '-Check with the rebuilt writer is refused' ($r.Exit -ne 0 -and $r.Line -match 'the writer changed') "$($r.Line) ($($r.Seconds) s)"
    Expect '... without regenerating (no writer child ran)' ($r.Children.Count -eq 0) "children: $($r.Children -join ', ')"
    $r = Check 'prep-writer' @("-SimPackCli=$prepWriter")
    Expect "-Check with the prep's writer passes" ($r.Exit -eq 0 -and $r.Line -match 'current') "$($r.Line) ($($r.Seconds) s; children: $($r.Children -join ', '))"
    $r = Check 'plain' @()
    Expect '-Check with the built target (cargo keeps the restored writer) passes' ($r.Exit -eq 0 -and $r.Line -match 'current') "$($r.Line) ($($r.Seconds) s)"
    # --- 3. package_showcase.ps1 -ListOnly ---
    $l = List $prepWriter
    Expect "-ListOnly -SimPackCli <the prep's writer> passes" ($l.Exit -eq 0 -and $l.Listed) "$($l.Writer) $($l.Listed)"
    $l = List $rebuilt
    Expect '-ListOnly -SimPackCli <a rebuilt writer> fails' ($l.Exit -ne 0 -and $l.Writer -match 'writer changed|CHANGED') $l.Writer
} finally { Pop-Location }
Note "failures=$($script:failures)"
if ($script:failures) { exit 1 }
exit 0
