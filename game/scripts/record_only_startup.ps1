# WP-F10 §4 "Record-only startup" in the editor: each named scenario started from its prepared record alone, as a packaged
# game starts it. For each scenario its source definition (game/Config/Scenarios/<id>.json) is renamed away and its packs
# (game/Content/SCPacks/<id>) are moved away, then UnrealCitizen.Scenario.RecordOnly runs in a fresh editor with
# -Scenario=<id> -ScenarioRecordOnly -SCNoArchive (no archive opened); both are restored afterwards, also on failure.
# The test requires Running with the streamed environment package equal to the record's environment_level.
# From the repository root:
#   powershell -ExecutionPolicy Bypass -File game/scripts/record_only_startup.ps1 [-Scenario c2_hangar,phase1_route] [-OutDir out/f10/record-only]
param([string[]]$Scenario = @('c2_hangar', 'phase1_route'), [string]$OutDir = '',
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (Test-Path -LiteralPath $Engine) { $Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath } # a relative one: from the caller's place, not from where this script goes
if (-not $OutDir) { $OutDir = "out\f10\record-only-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# sim-tests.ps1 takes its output directory relative to the working directory (the repository root).
$full = [System.IO.Path]::GetFullPath((Join-Path $root $OutDir))
if (-not $full.StartsWith("$root\", [StringComparison]::OrdinalIgnoreCase)) { throw "-OutDir must lie under $root" }
$relative = $full.Substring($root.Length + 1)
New-Item -ItemType Directory -Force $full | Out-Null
$failed = @()
Push-Location $root
try {
    foreach ($id in $Scenario) {
        $definition = "$root\game\Config\Scenarios\$id.json"
        $packs = "$root\game\Content\SCPacks\$id"
        $away = "$full\away-$id"
        if (-not (Test-Path "$root\game\Content\SCPrepared\$id.json")) { throw "$id has no prepared record" }
        if (Test-Path $away) { throw "$away exists: restore it first" }
        New-Item -ItemType Directory -Force $away | Out-Null
        $movedDefinition = $false
        $movedPacks = $false
        try {
            if (Test-Path $definition) { Move-Item $definition "$away\$id.json"; $movedDefinition = $true }
            if (Test-Path $packs) { Move-Item $packs "$away\SCPacks"; $movedPacks = $true }
            "scenario $id definition_away=$movedDefinition packs_away=$movedPacks"
            & powershell -ExecutionPolicy Bypass -File "$root\game\scripts\sim-tests.ps1" -Runs 1 -Filter UnrealCitizen.Scenario.RecordOnly `
                -OutDir "$relative\$id" -Engine $Engine -Extra "-Scenario=$id -ScenarioRecordOnly -SCNoArchive" | Out-Host
            if ($global:LASTEXITCODE -ne 0) { $failed += $id }
            $log = Get-Content "$full\$id\run1.log" -Raw
            $line = [regex]::Match($log, 'UCRECORDONLY scenario=[^\r\n]*').Value
            if (-not $line) { $failed += $id; "  no UCRECORDONLY line (the test skipped or did not reach Running)" } else { "  $line" }
        } finally {
            if ($movedDefinition) { Move-Item "$away\$id.json" $definition }
            if ($movedPacks) { Move-Item "$away\SCPacks" $packs }
            Remove-Item $away -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
} finally { Pop-Location }
if ($failed) { "FAIL: $($failed | Select-Object -Unique) (see $full)"; exit 1 }
"PASS $($Scenario -join ', ') ($full)"
