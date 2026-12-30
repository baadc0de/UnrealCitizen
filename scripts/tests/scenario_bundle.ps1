$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\..\game\scripts\lib\scenario_bundle.ps1"
$scratch = Join-Path (Resolve-Path "$PSScriptRoot\..\..") "out\codex\scenario-bundle-$PID"
$source = Join-Path $scratch 'source'
$archive = Join-Path $scratch 'archive'
$content = Join-Path $archive 'UnrealCitizen\Content'
$path = 'SCPacks/selected/bundle.ucpack'
try {
    foreach ($pack in $path, 'SCPacks/selected/env-0.ucpack', 'SCPacks/other/bundle.ucpack') {
        $file = Join-Path $source $pack
        New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
        Set-Content -LiteralPath $file $pack
    }
    $record = @{ scenario = 'selected'; bundle = @{ pack = $path } }
    $bundle = Get-ScenarioBundlePath $record 'selected'
    Copy-ScenarioBundle $bundle $source $content
    Assert-ScenarioBundle $bundle $content $archive
    if ((Get-Content -LiteralPath (Join-Path $content $path)) -cne $path) { throw 'Wrong bundle copied' }
    Copy-ScenarioBundle 'SCPacks/other/bundle.ucpack' $source $content
    $refused = $false
    try { Assert-ScenarioBundle $bundle $content $archive } catch { $refused = $_.Exception.Message -like 'Expected exactly *' }
    if (-not $refused) { throw 'The archive accepted a second pack' }
} finally {
    Remove-Item -LiteralPath $scratch -Recurse -Force
}
'PASS scenario bundle'
