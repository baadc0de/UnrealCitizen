$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$engine = $root
. "$root\scripts\lib\nightly.ps1"
$scratch = "$root\out\codex\sim-witness-$PID"
New-Item -ItemType Directory -Force $scratch | Out-Null
try {
    $runs = 1..2 | ForEach-Object {
        @{ run = $_; groups_without_result = @(); prerequisite_exits = @(
            'UCGRANT_GATE scenario skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy',
            'UCIDENTITY_PIE skipped: start the editor with -Scenario=phase1_route',
            'UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (lift gated input)',
            'UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (secure identity)'
        ) }
    }
    $runs | ConvertTo-Json | Set-Content "$scratch\summary.json"
    Assert-SimWitness $scratch
    foreach ($case in @(
        @{ Gate = 'identity-route'; Name = 'Placed'; Count = 65 },
        @{ Gate = 'identity-c2'; Name = 'LiftGatedInput'; Count = 12 },
        @{ Gate = 'identity-legacy'; Name = 'SecureIdentity'; Count = 10 }
    )) {
        $tests = (Get-SimIdentityFilter $case.Gate).Split('+')
        if ($tests.Count -ne $case.Count -or $tests -cnotcontains "UnrealCitizen.Sim.Identity.PIE.$($case.Name)") {
            throw "Wrong tests selected for $($case.Gate)"
        }
    }
    $runs[0].prerequisite_exits += 'UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (unregistered prerequisite)'
    $runs | ConvertTo-Json | Set-Content "$scratch\summary.json"
    $refused = $false
    try { Assert-SimWitness $scratch } catch { $refused = $_.Exception.Message -like '*unregistered prerequisite*' }
    if (-not $refused) { throw 'The general sim gate accepted an unrouted prerequisite exit' }
} finally {
    Remove-Item -LiteralPath $scratch -Recurse -Force
}
'PASS sim witnesses'
