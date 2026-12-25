# WP-F10 PR 1 §8, the refusals that need the commandlet (docs/work-packages/WP-F10-scenario.md), from the repository root:
#   1. Twins: two scenarios A and B whose definitions are byte-identical copies of -Base (default golem_showcase; its levels
#      are reused, so only packs are written), each prepared. Both pass -Check; A's vehicles[0].pack changed to B's
#      byte-identical copy is refused (-Check, scenario-verify); B's whole record copied over A.json is refused for the
#      embedded id by the shallow load (-Check reports it first), by -Check -Scenario=A and by a direct
#      `scviewer scenario-verify --scenario A --record A.json`. The twins (definitions, records, packs) are removed after.
#   2. Currency: the -Base scenario vehicle level's stamp with only its second line (the archive build) edited is refused by
#      -Check and by package_showcase.ps1 -ListOnly; the next ordinary prep rebuilds that level (it is not kept), then
#      -Check and -ListOnly pass.
# Every command's exit and the refusal it printed go to <OutDir>\checks.txt; any unexpected result fails the script.
#   powershell -ExecutionPolicy Bypass -File game/scripts/f10_record_checks.ps1 [-Base golem_showcase] [-OutDir out/f10/record-checks]
param([string]$Base = 'golem_showcase', [string]$OutDir = '', [switch]$SkipCurrency,
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (Test-Path -LiteralPath $Engine) { $Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath } # a relative one: from the caller's place, not from where this script goes
if (-not $OutDir) { $OutDir = "out\f10\record-checks-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = [System.IO.Path]::GetFullPath((Join-Path $root $OutDir))
New-Item -ItemType Directory -Force $OutDir | Out-Null
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$project = "$root\game\UnrealCitizen.uproject"
$writer = "$root\target\debug\scviewer.exe"
$report = "$OutDir\checks.txt"
$script:failures = 0
function Note([string]$Line) { $Line | Tee-Object -FilePath $report -Append | Out-Host }
function Expect([string]$What, [bool]$Ok, [string]$Detail) {
    Note ("{0} {1}: {2}" -f $(if ($Ok) { 'PASS' } else { 'FAIL' }), $What, $Detail)
    if (-not $Ok) { $script:failures++ }
}
$script:n = 0
function Run-Editor([string]$Name, [string[]]$Arguments) {
    $script:n++
    $log = "$OutDir\$($script:n)-$Name.log"
    $start = Get-Date
    $p = Start-Process -FilePath $editor -PassThru -NoNewWindow -Wait -ArgumentList (@("`"$project`"") + $Arguments + @('-unattended', '-nosplash', '-nopause', "-abslog=`"$log`""))
    $text = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
    $line = [regex]::Match($text, '(SC_PREPARE_CHECK|SC_PREPARE_FAILED|SC_PREPARE_DONE)[^\r\n]*').Value
    [pscustomobject]@{ Exit = $p.ExitCode; Line = $line; Log = $log; Text = $text; Seconds = [int]((Get-Date) - $start).TotalSeconds }
}
function Check([string]$Id) { Run-Editor "check-$Id" @('-run=SCPrepare', "-Scenario=$Id", '-Check') }
function Prepare([string]$Id) { Run-Editor "prep-$Id" @('-run=SCPrepare', "-Scenario=$Id", '-AllowCommandletRendering') }
function Verify([string]$Id, [string]$Record) {
    $ErrorActionPreference = 'Continue' # a refusal writes to stderr; its exit code is what is checked
    $out = & $writer scenario-verify --scenario $Id --record $Record 2>&1 | ForEach-Object { "$_" }
    [pscustomobject]@{ Exit = $global:LASTEXITCODE; Out = ($out -join ' | ') }
}
$records = "$root\game\Content\SCPrepared"
$definitions = "$root\game\Config\Scenarios"
Push-Location $root
try {
    # --- 1. Twins ---
    $a = 'f10_twin_a'; $b = 'f10_twin_b'
    foreach ($id in $a, $b) {
        if (Test-Path "$definitions\$id.json") { throw "$definitions\$id.json exists: remove it first" }
        Copy-Item "$definitions\$Base.json" "$definitions\$id.json"
    }
    try {
        Expect 'the twin definitions are byte-identical' ((Get-FileHash "$definitions\$a.json").Hash -eq (Get-FileHash "$definitions\$b.json").Hash) $Base
        foreach ($id in $a, $b) {
            $r = Prepare $id
            Expect "prep $id" ($r.Exit -eq 0) "$($r.Line) ($($r.Seconds) s)"
        }
        foreach ($id in $a, $b) {
            $r = Check $id
            Expect "-Check $id" ($r.Exit -eq 0) $r.Line
        }
        $aRecord = "$records\$a.json"
        $saved = [IO.File]::ReadAllBytes($aRecord)
        try {
            # Only vehicles[0].pack changed to B's byte-identical copy.
            $json = Get-Content $aRecord -Raw | ConvertFrom-Json
            $packA = $json.vehicles[0].pack
            $packB = $packA.Replace("SCPacks/$a/", "SCPacks/$b/")
            Expect 'the twins'' vehicle packs are byte-identical' ((Get-FileHash "$root\game\Content\$packA").Hash -eq (Get-FileHash "$root\game\Content\$packB").Hash) "$packA = $packB"
            [IO.File]::WriteAllText($aRecord, [Text.Encoding]::UTF8.GetString($saved).Replace("`"$packA`"", "`"$packB`""), (New-Object Text.UTF8Encoding($false)))
            $r = Check $a
            Expect "A's vehicles[0].pack at B's copy: -Check refuses" ($r.Exit -ne 0) $r.Line
            $v = Verify $a $aRecord
            Expect "... scenario-verify --scenario $a refuses" ($v.Exit -ne 0) $v.Out
            # B's whole record over A.json.
            Copy-Item "$records\$b.json" $aRecord -Force
            $r = Check $a
            Expect "B's record as A.json: -Check -Scenario=$a refuses (the shallow load, embedded id)" ($r.Exit -ne 0 -and $r.Line -match "is the record of scenario $b") $r.Line
            $v = Verify $a $aRecord
            Expect "... scenario-verify --scenario $a --record $a.json refuses" ($v.Exit -ne 0) $v.Out
        } finally { [IO.File]::WriteAllBytes($aRecord, $saved) }
        $r = Check $a
        Expect "A restored: -Check passes" ($r.Exit -eq 0) $r.Line
    } finally {
        foreach ($id in $a, $b) {
            Remove-Item "$definitions\$id.json", "$records\$id.json", "$records\$id.json.candidate" -Force -ErrorAction SilentlyContinue
            Remove-Item "$root\game\Content\SCPacks\$id" -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    if ($SkipCurrency) { return }
    # --- 2. Currency: a stamp's archive build edited (line 2 only) ---
    $record = Get-Content "$records\$Base.json" -Raw | ConvertFrom-Json
    $level = $record.vehicle_level
    $stamp = "$root\game\Content" + $level.Substring(5).Replace('/', '\') + '.cookformat'
    $lines = @(Get-Content $stamp)
    $build = $lines[1]
    $lines[1] = '00000000-0000-0000-0000-000000000000'
    [IO.File]::WriteAllText($stamp, ($lines -join "`n") + "`n", (New-Object Text.UTF8Encoding($false)))
    $r = Check $Base
    Expect "$level's stamp from another build: -Check refuses" ($r.Exit -ne 0 -and $r.Line -match 'was prepared from archive build 00000000') $r.Line
    $ErrorActionPreference = 'Continue' # the refusal is a throw in the child: its exit code is what is checked
    $list = & powershell -ExecutionPolicy Bypass -File "$root\game\scripts\package_showcase.ps1" -Engine $Engine -Scenario $Base -ListOnly 2>&1 | ForEach-Object { "$_" }
    $stale = ($list | Where-Object { $_ -like 'LEVEL STALE*' }) -join ' | '
    Expect '... package_showcase.ps1 -ListOnly refuses' ($global:LASTEXITCODE -ne 0 -and $stale -match [regex]::Escape($level)) $stale
    $r = Prepare $Base
    $kept = $r.Text -match ('SC_PREPARE kept ' + [regex]::Escape($level) + ' ')
    Expect "the next prep rebuilds $level (not kept)" ($r.Exit -eq 0 -and -not $kept -and (Get-Content $stamp)[1] -eq $build) "$($r.Line) ($($r.Seconds) s)"
    $r = Check $Base
    Expect "... then -Check passes" ($r.Exit -eq 0) $r.Line
    $list = & powershell -ExecutionPolicy Bypass -File "$root\game\scripts\package_showcase.ps1" -Engine $Engine -Scenario $Base -ListOnly 2>&1 | ForEach-Object { "$_" }
    Expect '... and -ListOnly' ($global:LASTEXITCODE -eq 0) (($list | Where-Object { $_ -like 'LISTED*' }) -join '')
} finally { Pop-Location }
if ($script:failures) { Note "FAIL $($script:failures) check(s) ($OutDir)"; exit 1 }
Note "PASS ($OutDir)"
