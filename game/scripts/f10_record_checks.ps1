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
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-5.9-src' }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
. "$root\scripts\lib\editor.ps1"
if (-not $OutDir) { $OutDir = "out\f10\record-checks-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# Relative to the repository root; an absolute one is taken as it is (Windows PowerShell's Join-Path would prefix it).
if (-not [System.IO.Path]::IsPathRooted($OutDir)) { $OutDir = Join-Path $root $OutDir }
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force $OutDir | Out-Null
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$project = "$root\game\UnrealCitizen.uproject"
$writer = "$root\target\debug\scviewer.exe"
foreach ($needed in $editor, $writer) { if (-not (Test-Path -LiteralPath $needed -PathType Leaf)) { throw "f10_record_checks needs $needed" } }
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
    # scripts/lib/editor.ps1: waits for the editor alone (not zenserver); a prep or check still running after two hours
    # is killed and reported as exit -1 (UE_EDITOR_TIMEOUT_MIN overrides).
    $p = Invoke-Editor -Editor $editor -Log $log -TimeoutMin 120 -Arguments (@("`"$project`"") + $Arguments + @('-unattended', '-nosplash', '-nopause', "-abslog=`"$log`""))
    $text = $p.Text
    $line = [regex]::Match($text, '(SC_PREPARE_CHECK|SC_PREPARE_FAILED|SC_PREPARE_DONE)[^\r\n]*').Value
    # A timeout is no result: several checks below expect a refusal (any non-zero exit), which a killed editor's -1
    # would satisfy. The gate fails here, before anything is judged (the finally blocks still restore the files).
    if ($p.TimedOut) {
        $script:failures++
        Note "FAIL $Name`: EDITOR_TIMEOUT after $($p.Seconds) s, the editor was killed ($log); nothing after it was checked"
        throw "f10_record_checks: the editor timed out in $Name ($log)"
    }
    [pscustomobject]@{ Exit = $p.ExitCode; Line = $line; Log = $log; Text = $text; Seconds = $p.Seconds }
}
function Check([string]$Id) { Run-Editor "check-$Id" @('-run=SCPrepare', "-Scenario=$Id", '-Check') }
function Prepare([string]$Id) { Run-Editor "prep-$Id" @('-run=SCPrepare', "-Scenario=$Id", '-AllowCommandletRendering') }
function Verify([string]$Id, [string]$Record) {
    $ErrorActionPreference = 'Continue' # a refusal writes to stderr; its exit code is what is checked
    $global:LASTEXITCODE = 0            # a writer that could not start leaves no exit code: that is not a refusal
    $out = & $writer scenario-verify --scenario $Id --record $Record 2>&1 | ForEach-Object { "$_" }
    [pscustomobject]@{ Exit = $LASTEXITCODE; Out = ($out -join ' | ') }
}
$records = "$root\game\Content\SCPrepared"
$definitions = "$root\game\Config\Scenarios"
Push-Location $root
try {
    # --- 1. Twins ---
    $a = 'f10_twin_a'; $b = 'f10_twin_b'
    # Nothing of a twin may exist before the run: everything named after one is removed at the end.
    foreach ($id in $a, $b) {
        foreach ($mine in "$definitions\$id.json", "$records\$id.json", "$records\$id.json.candidate", "$root\game\Content\SCPacks\$id") {
            if (Test-Path -LiteralPath $mine) { throw "$mine exists: remove it first (this run would delete it at its end)" }
        }
    }
    try {
        foreach ($id in $a, $b) { Copy-Item "$definitions\$Base.json" "$definitions\$id.json" }
        Expect 'the twin definitions are byte-identical' ((Get-FileHash "$definitions\$a.json").Hash -eq (Get-FileHash "$definitions\$b.json").Hash) $Base
        foreach ($id in $a, $b) {
            $r = Prepare $id
            # A pass is the commandlet's own verdict too: exit 0 from an editor that never ran it proves nothing.
            Expect "prep $id" ($r.Exit -eq 0 -and $r.Text -match 'SC_PREPARE_DONE') "$($r.Line) ($($r.Seconds) s)"
        }
        foreach ($id in $a, $b) {
            $r = Check $id
            Expect "-Check $id" ($r.Exit -eq 0 -and $r.Text -match 'SC_PREPARE_CHECK scenario=\S+ current') $r.Line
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
            # A refusal is the commandlet's own verdict (its SC_PREPARE line) or the writer's own message: a bare
            # non-zero exit is also what a crash or a missing library gives.
            Expect "A's vehicles[0].pack at B's copy: -Check refuses" ($r.Exit -ne 0 -and $r.Line -match '^SC_PREPARE_(CHECK|FAILED)') $r.Line
            $v = Verify $a $aRecord
            Expect "... scenario-verify --scenario $a refuses" ($v.Exit -ne 0 -and $v.Out) $v.Out
            # B's whole record over A.json.
            Copy-Item "$records\$b.json" $aRecord -Force
            $r = Check $a
            Expect "B's record as A.json: -Check -Scenario=$a refuses (the shallow load, embedded id)" ($r.Exit -ne 0 -and $r.Line -match "is the record of scenario $b") $r.Line
            $v = Verify $a $aRecord
            Expect "... scenario-verify --scenario $a --record $a.json refuses" ($v.Exit -ne 0 -and $v.Out) $v.Out
        } finally { [IO.File]::WriteAllBytes($aRecord, $saved) }
        $r = Check $a
        Expect "A restored: -Check passes" ($r.Exit -eq 0 -and $r.Text -match 'SC_PREPARE_CHECK scenario=\S+ current') $r.Line
    } finally {
        foreach ($id in $a, $b) {
            Remove-Item "$definitions\$id.json", "$records\$id.json", "$records\$id.json.candidate" -Force -ErrorAction SilentlyContinue
            Remove-Item "$root\game\Content\SCPacks\$id" -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    # --- 2. Currency: a stamp's archive build edited (line 2 only) --- (-SkipCurrency leaves only this block out: the
    # verdict below counts the twin checks' failures either way.)
    if (-not $SkipCurrency) {
        $record = Get-Content "$records\$Base.json" -Raw | ConvertFrom-Json
        $level = $record.vehicle_level
        $stamp = "$root\game\Content" + $level.Substring(5).Replace('/', '\') + '.cookformat'
        $stampBytes = [IO.File]::ReadAllBytes($stamp)
        $lines = @(Get-Content $stamp)
        $build = $lines[1]
        $zero = '00000000-0000-0000-0000-000000000000'
        $lines[1] = $zero
        try {
            [IO.File]::WriteAllText($stamp, ($lines -join "`n") + "`n", (New-Object Text.UTF8Encoding($false)))
            $r = Check $Base
            Expect "$level's stamp from another build: -Check refuses" ($r.Exit -ne 0 -and $r.Line -match 'was prepared from archive build 00000000') $r.Line
            $ErrorActionPreference = 'Continue' # the refusal is a throw in the child: its exit code is what is checked
            $list = & powershell -ExecutionPolicy Bypass -File "$root\game\scripts\package_showcase.ps1" -Scenario $Base -ListOnly -Engine $Engine 2>&1 | ForEach-Object { "$_" }
            $stale = ($list | Where-Object { $_ -like 'LEVEL STALE*' }) -join ' | '
            Expect '... package_showcase.ps1 -ListOnly refuses' ($LASTEXITCODE -ne 0 -and $stale -match [regex]::Escape($level)) $stale
            $r = Prepare $Base
            $kept = $r.Text -match ('SC_PREPARE kept ' + [regex]::Escape($level) + ' ')
            Expect "the next prep rebuilds $level (not kept)" ($r.Exit -eq 0 -and $r.Text -match 'SC_PREPARE_DONE' -and -not $kept -and (Get-Content $stamp)[1] -eq $build) "$($r.Line) ($($r.Seconds) s)"
        } finally {
            # Whatever happened (a timeout, a failed prep, an interruption): the injected build must not stay in the
            # prepared level's stamp. While it is still there, the stamp's original bytes come back; a stamp the prep
            # has rewritten is the prep's and stays.
            $now = @(Get-Content $stamp -ErrorAction SilentlyContinue)
            if ($now.Count -lt 2 -or $now[1].Trim() -eq $zero) {
                [IO.File]::WriteAllBytes($stamp, $stampBytes)
                Note "RESTORED $stamp (the injected archive build was still in it)"
            }
        }
        $r = Check $Base
        Expect "... then -Check passes" ($r.Exit -eq 0 -and $r.Text -match 'SC_PREPARE_CHECK scenario=\S+ current') $r.Line
        $list = & powershell -ExecutionPolicy Bypass -File "$root\game\scripts\package_showcase.ps1" -Scenario $Base -ListOnly -Engine $Engine 2>&1 | ForEach-Object { "$_" }
        Expect '... and -ListOnly' ($LASTEXITCODE -eq 0) (($list | Where-Object { $_ -like 'LISTED*' }) -join '')
    }
} finally { Pop-Location }
if ($script:failures) { Note "FAIL $($script:failures) check(s) ($OutDir)"; exit 1 }
Note "PASS ($OutDir)"
exit 0
