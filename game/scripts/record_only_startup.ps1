# WP-F10 §4 "Record-only startup" in the editor: each named scenario started from its prepared record alone, as a packaged
# game starts it. Hide the source definition and stage just the selected record's bundle under Content/SCPacks.
# Restore the definition and packs after each run, also on failure.
# The test requires Running with the streamed environment package equal to the record's environment_level.
# From the repository root:
#   powershell -ExecutionPolicy Bypass -File game/scripts/record_only_startup.ps1 [-Scenario c2_hangar,phase1_route] [-OutDir out/f10/record-only]
param([string[]]$Scenario = @('c2_hangar', 'phase1_route'), [string]$OutDir = '', [string[]]$ExtraArgs = @(),
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }))
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\lib\scenario_bundle.ps1"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath # from the caller's place, not from where this script goes; an error when it is not there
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
        $content = "$root\game\Content"
        $packs = "$content\SCPacks"
        $away = "$full\away-$id"
        $record = Get-Content -Raw -LiteralPath "$content\SCPrepared\$id.json" | ConvertFrom-Json
        $bundle = Get-ScenarioBundlePath $record $id
        if (Test-Path $away) { throw "$away exists: restore it first" }
        New-Item -ItemType Directory -Force $away | Out-Null
        $movedDefinition = $false
        $movedPacks = $false
        try {
            if (Test-Path $definition) { Move-Item $definition "$away\$id.json"; $movedDefinition = $true }
            Move-Item -LiteralPath $packs -Destination "$away\SCPacks"
            $movedPacks = $true
            Copy-ScenarioBundle $bundle $away $content
            Assert-ScenarioBundle $bundle $content $packs
            "scenario $id definition_away=$movedDefinition bundle=$bundle"
            $simArgs = @{
                Runs = 1; Filter = 'UnrealCitizen.Scenario.RecordOnly'; RequireWitness = $true
                OutDir = "$relative\$id"; Engine = $Engine
                Extra = "-Scenario=$id -ScenarioRecordOnly -SCNoArchive"; ExtraArgs = $ExtraArgs
            }
            & "$root\game\scripts\sim-tests.ps1" @simArgs | Out-Host
            if ($global:LASTEXITCODE -ne 0) { $failed += $id }
            $log = Get-Content "$full\$id\run1.log" -Raw
            $line = [regex]::Match($log, 'UCRECORDONLY scenario=[^\r\n]*').Value
            if (-not $line) { $failed += $id; "  no UCRECORDONLY line (the test skipped or did not reach Running)" } else { "  $line" }
        } finally {
            if ($movedDefinition) { Move-Item "$away\$id.json" $definition }
            if ($movedPacks) {
                if (Test-Path -LiteralPath $packs) { Move-Item -LiteralPath $packs -Destination "$away\staged" }
                Move-Item -LiteralPath "$away\SCPacks" -Destination $packs
            }
            Remove-Item -LiteralPath $away -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
} finally { Pop-Location }
if ($failed) { "FAIL: $($failed | Select-Object -Unique) (see $full)"; exit 1 }
"PASS $($Scenario -join ', ') ($full)"
