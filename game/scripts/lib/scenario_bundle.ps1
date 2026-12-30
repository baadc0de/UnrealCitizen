# The only loose simulation pack a scenario opens at startup (UCScenarioSubsystem).
function Get-ScenarioBundlePath($Record, [string]$Scenario) {
    $path = [string]$Record.bundle.pack
    if ($Scenario -notmatch '^[\w-]+$' -or $Record.scenario -cne $Scenario -or $path -cne "SCPacks/$Scenario/bundle.ucpack") {
        throw "Unexpected bundle path in the prepared record for ${Scenario}: $path"
    }
    $path
}

function Copy-ScenarioBundle([string]$Path, [string]$SourceContent, [string]$TargetContent) {
    $target = Join-Path $TargetContent $Path
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    Copy-Item -LiteralPath (Join-Path $SourceContent $Path) -Destination $target -Force
}

function Assert-ScenarioBundle([string]$Path, [string]$TargetContent, [string]$SearchRoot) {
    $expected = Join-Path $TargetContent ($Path.Replace('/', '\'))
    $packs = @(Get-ChildItem -LiteralPath $SearchRoot -File -Recurse -Filter '*.ucpack' -Force)
    if ($packs.Count -ne 1 -or $packs[0].FullName -ne $expected) {
        throw "Expected exactly $expected in $SearchRoot, found: $($packs.FullName -join ', ')"
    }
}
