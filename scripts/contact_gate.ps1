# WP-N6b Contact gate (docs/04-persistent-universe.md section 6) for a prepared scenario, from the repository root:
#   1. the simulation packs the record names (WP-F10 section 5: environments[i].pack, default i the start environment, and
#      the pilot ship's vehicle pack; their digests checked against the record);
#   2. the contact script and the rules' outcomes from uc-bot on Windows and in Arch (WSL2), which must be byte-identical;
#      a pack with one byte flipped must be rejected on both;
#   3. (unless -RulesOnly) the same script through Unreal collision on the prepared levels (UnrealCitizen.Contact.Gate in the
#      editor, one PIE client) and the comparison under the registered tolerances (viewer/verification/WP-N6.md).
# Output goes to <OutDir> (default out/n6/gate-<scenario>-<stamp>), which must not exist yet or be empty.
# The record is Content/SCPrepared/<scenario>.json unless -ScenarioRecord names another (a prep's candidate); the PIE test
# runs that record (-ScenarioRecord=) and loads environments[i].level (-UCContactEnvironment=). Each run records the
# environment's source, level and level digest, the pad queries covered and the floor witness at its fixed pads (a trace
# from 1 m above each mapped pad origin, in PIE, against the live collision: within 2 cm of the authored floor under the pad,
# and on that floor placement; owner decision 2026-12-01) in environment.txt.
# The gate exits non-zero unless the comparison passes AND every expected fixed pad (pad-set: authored, not attached) has
# exactly one floor trace that hit its named authored floor within 2 cm of (pad plane - floor_drop) (pad-set --floor-witness).
# Paths may contain spaces (the editor arguments are passed whole).
#   powershell -ExecutionPolicy Bypass -File scripts/contact_gate.ps1 [-Scenario c2_hangar] [-Environment <i>] [-ScenarioRecord <path>] [-RulesOnly]
#     [-Vehicle <record>] [-Placement <id>] [-OverridePilotActor]
# WP-F8 §8: the probed ship is the selected vehicle's (see below); with a placement the PIE half checks, before any probe,
# the actor's placement binding and its pose against the placement's resting transform (uc-bot --resting); the clearance
# runs: -Scenario phase1_clearance -Vehicle CRUS_Starlifter_C2 -Environment 2 (and 1), -Vehicle DRAK_Golem -Environment 0.
# -OverridePilotActor (test only) hands the PIE half the pilot's actor whatever was selected: the negative case.
# Arch only builds and runs the bot here (scripts/build_linux.ps1 -BotOnly): the Linux unit tests of the replay workspace
# belong to scripts/check_determinism.ps1, which a rules change runs anyway.
[CmdletBinding()]
param([string]$Scenario = 'c2_hangar', [int]$Environment = -1, [string]$ScenarioRecord = '', [string]$OutDir = '', [switch]$RulesOnly,
      [string]$Vehicle = '', [int]$Placement = -1, [switch]$OverridePilotActor,
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }))
# Native tools report through their exit codes (checked below); Windows PowerShell would stop on their stderr lines.
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (Test-Path -LiteralPath $Engine) { $Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath } # a relative one: from the caller's place, not from where this script goes
. "$PSScriptRoot\lib\target.ps1"
$target = Get-CargoTargetDir -Root $root
if (-not $OutDir) { $OutDir = "$root\out\n6\gate-$Scenario-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# Resolved as PowerShell does (relative, drive-relative or absolute, against the current location), not the process's.
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
# A fresh directory per run: outcomes of an earlier run are never compared.
if (Test-Path $OutDir) { if (Get-ChildItem -Force $OutDir | Select-Object -First 1) { throw "$OutDir exists and is not empty: give a new -OutDir" } }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding($false)

if (-not $ScenarioRecord) { $ScenarioRecord = "$root\game\Content\SCPrepared\$Scenario.json" }
$ScenarioRecord = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ScenarioRecord)
$record = Get-Content $ScenarioRecord -Raw | ConvertFrom-Json
if ($record.scenario -cne $Scenario) { throw "$ScenarioRecord is the record of scenario $($record.scenario), not $Scenario" }
# Every reader resolves a pack from the record (WP-F10 section 3 "Files"), never by deriving a file name.
if ($record.format -lt 35 -or -not $record.environments) { throw "$ScenarioRecord is no format-35 record with environments: run the prep step" }
$start = 0
$definition = $record.definition | ConvertFrom-Json
if ($null -ne $definition.start_environment) { $start = [int]$definition.start_environment }
if ($Environment -lt 0) { $Environment = $start }
if ($Environment -ge @($record.environments).Count) { throw "$ScenarioRecord has no environments[$Environment]" }
$envEntry = @($record.environments)[$Environment]
# WP-F8 §8 (findings r9-3, r10-11, r11-11, r12-3): the probed vehicle, explicitly. -Vehicle <record> picks the record's
# vehicles[] entry by record name (required when the record has more than one); when that vehicle has placements, one is
# resolved: -Placement <id> when given, else the one placement of that vehicle in the selected environment; none or several
# is refused naming the candidates. A vehicle without placements (c2_hangar) needs neither.
$vehicles = @($record.vehicles)
if ($Vehicle) {
    $named = @(for ($i = 0; $i -lt $vehicles.Count; $i++) { if ($vehicles[$i].record -ieq $Vehicle) { $i } })
    if ($named.Count -ne 1) { throw "-Vehicle $Vehicle names $($named.Count) of the record's vehicles (its vehicles: $(($vehicles | ForEach-Object { $_.record }) -join ', '))" }
    $vehicleIndex = [int]$named[0]
} elseif ($vehicles.Count -eq 1) {
    $vehicleIndex = 0
} else {
    throw "$ScenarioRecord has $($vehicles.Count) vehicles: give -Vehicle (one of $(($vehicles | ForEach-Object { $_.record }) -join ', '))"
}
$vehEntry = $vehicles[$vehicleIndex]
$own = @($record.placements | Where-Object { [int]$_.vehicle_index -eq $vehicleIndex })
$placementId = -1
$placementEntry = $null
if ($own.Count -gt 0) {
    $candidates = @(if ($Placement -ge 0) { $own | Where-Object { [int]$_.id -eq $Placement } } else { $own | Where-Object { [int]$_.environment_index -eq $Environment } })
    if ($candidates.Count -ne 1) {
        throw "the placement of $($vehEntry.record) $(if ($Placement -ge 0) { "-Placement $Placement" } else { "in environment $Environment" }) resolves to $($candidates.Count) placements (its placements: $(($own | ForEach-Object { "$($_.id) (environment $($_.environment_index), $($_.landing_area))" }) -join '; '))"
    }
    $placementEntry = $candidates[0]
    $placementId = [int]$placementEntry.id
    if ([int]$placementEntry.environment_index -ne $Environment) { throw "placement $placementId is in environment $($placementEntry.environment_index), not the selected $Environment" }
} elseif ($Placement -ge 0) {
    throw "$($vehEntry.record) has no placements: -Placement $Placement names none"
}
$vehicle = Join-Path "$root\game\Content" $vehEntry.pack
$envPack = Join-Path "$root\game\Content" $envEntry.pack
$vehicleDigest = $vehEntry.pack_digest
$environmentDigest = $envEntry.pack_digest
$levelDigest = $record.level_digests.($envEntry.level)
"record $ScenarioRecord environment=$Environment (start $start) source=$($envEntry.source) level=$($envEntry.level) level_digest=$levelDigest pack=$($envEntry.pack) pack_digest=$environmentDigest vehicle=$($vehEntry.record) vehicle_index=$vehicleIndex placement=$placementId vehicle_level=$($vehEntry.level) vehicle_level_digest=$($record.level_digests.($vehEntry.level)) vehicle_pack=$($vehEntry.pack) vehicle_pack_digest=$vehicleDigest" |
    Tee-Object -FilePath "$OutDir\environment.txt"
Push-Location $root
$oldFlags = $env:CARGO_ENCODED_RUSTFLAGS
# The gate's cargo calls build into $target; the caller's CARGO_TARGET_DIR comes back in the finally below.
$savedEnv = Enter-ScriptEnvironment @{ CARGO_TARGET_DIR = $target }
try {
    $env:CARGO_ENCODED_RUSTFLAGS = '-Ctarget-cpu=x86-64'
    $flags = @('--locked', '--no-default-features', '--target', 'x86_64-pc-windows-msvc')
    & cargo build -q @flags -p uc-bot
    if ($global:LASTEXITCODE -ne 0) { throw 'uc-bot build failed' }
    # The canonical flags are the bot's alone: the pack writer below is a host build, and with the flags still set
    # cargo would compile it and its StarBreaker graph a second time.
    $env:CARGO_ENCODED_RUSTFLAGS = $oldFlags
    $bot = Join-Path $target 'x86_64-pc-windows-msvc\debug\uc-bot.exe'

    # 1. The packs load and carry the digests the prep step recorded.
    $lines = @()
    foreach ($pack in @(@($vehicle, $vehicleDigest), @($envPack, $environmentDigest))) {
        $report = @(& $bot --pack $pack[0])
        if ($global:LASTEXITCODE -ne 0) { throw "uc-bot could not load $($pack[0])" }
        # uc-bot --pack: "pack-v2 digest=<bundle digest> sections=<n>" first (uc_conformance::contact::file).
        $digest = ($report[0] -replace '^pack-v2 digest=(\S+).*$', '$1')
        $ok = $digest -eq $pack[1]
        $lines += "pack $($pack[0]) bytes=$((Get-Item $pack[0]).Length) digest=$digest record=$($pack[1]) match=$ok"
        if (-not $ok) { throw "pack digest $digest differs from the record's $($pack[1])" }
    }
    # WP-F8 §8 (finding r12-3): the selected placement's resting transform and every other placement's of the same vehicle
    # (uc-bot --resting on its own environment pack), for the PIE half's pose witness.
    $restingFile = ''
    if ($placementEntry) {
        $others = @()
        foreach ($p in @($record.placements | Where-Object { [int]$_.vehicle_index -eq $vehicleIndex })) {
            $pEnv = Join-Path "$root\game\Content" (@($record.environments)[[int]$p.environment_index]).pack
            $r = (& $bot --resting $vehicle $pEnv $p.pad) | ConvertFrom-Json
            if ($global:LASTEXITCODE -ne 0) { throw "uc-bot --resting refused placement $($p.id) on $($p.pad)" }
            $r | Add-Member -NotePropertyName placement -NotePropertyValue ([int]$p.id)
            if ([int]$p.id -eq $placementId) { $selected = $r } else { $others += $r }
        }
        $restingFile = "$OutDir\resting.json"
        [System.IO.File]::WriteAllText($restingFile, (@{ placement = $placementId; resting = $selected; others = $others } | ConvertTo-Json -Depth 8), $utf8)
        $lines += "resting placement=$placementId pad=$($placementEntry.pad) t_mm=$($selected.t_mm -join ',') q=$($selected.q -join ',') clearance_um=$($selected.clearance_um -join ',')"
    }
    # A pack with one byte flipped (mid-payload) is rejected.
    $bad = "$OutDir\flipped.ucpack"
    $bytes = [System.IO.File]::ReadAllBytes($vehicle)
    $bytes[[int]($bytes.Length / 2)] = $bytes[[int]($bytes.Length / 2)] -bxor 1
    [System.IO.File]::WriteAllBytes($bad, $bytes)

    # 2. The rules' outcomes on Windows and in Arch.
    $windowsRules = "$OutDir\rules-windows.json"
    $text = (& $bot --contact-gate $vehicle $envPack) -join "`n"
    if ($global:LASTEXITCODE -ne 0) { throw 'uc-bot --contact-gate failed on Windows' }
    [System.IO.File]::WriteAllText($windowsRules, $text, $utf8)
    # A refusal is the bot's own: its rejection exit (1) with the checksum diagnostic for this very file. Any other
    # non-zero exit (the file not copied into Arch, a build that failed, a crash) is a setup failure, not a refusal.
    function Assert-FlippedRefusal([string]$Where, [int]$Exit, [string[]]$Output) {
        if ($Exit -eq 0) { throw "$Where accepted a flipped pack" }
        $diagnostic = @($Output | Where-Object { $_ -match 'flipped\.ucpack: simulation pack checksum mismatch' })
        if ($Exit -ne 1 -or -not $diagnostic.Count) {
            throw "$Where did not refuse the flipped pack as such (exit $Exit, expected 1 with 'flipped.ucpack: simulation pack checksum mismatch'): $($Output -join ' | ')"
        }
    }
    $flipped = @(& $bot --pack $bad 2>&1 | ForEach-Object { "$_" })
    $flippedExit = $global:LASTEXITCODE
    $lines += "windows flipped pack exit=$flippedExit $flipped"
    Assert-FlippedRefusal 'Windows' $flippedExit $flipped

    # Every Arch run builds the bot and runs it, nothing else (build_linux.ps1 -BotOnly; it passes each argument whole
    # and an existing Windows file as its WSL path). The replay workspace's Linux tests are check_determinism.ps1's.
    $linux = "$PSScriptRoot\build_linux.ps1"
    $linuxRules = "$OutDir\rules-linux.json"
    $text = (& $linux -BotOnly --contact-gate $vehicle $envPack 2>$null) -join "`n"
    if ($global:LASTEXITCODE -ne 0) { throw 'uc-bot --contact-gate failed in Arch' }
    [System.IO.File]::WriteAllText($linuxRules, $text, $utf8)
    $flippedLinux = @(& $linux -BotOnly --pack $bad 2>&1 | ForEach-Object { "$_" })
    $flippedExit = $global:LASTEXITCODE
    $lines += "linux flipped pack exit=$flippedExit $($flippedLinux | Select-Object -Last 1)"
    Assert-FlippedRefusal 'Arch' $flippedExit $flippedLinux
    # The session loads each pack under its recorded digest and refuses a mismatched digest or a flipped byte.
    foreach ($pack in @(@($vehicle, $vehicleDigest), @($envPack, $environmentDigest))) {
        $win = & $bot --session-pack $pack[0] $pack[1]
        if ($global:LASTEXITCODE -ne 0) { throw "Windows session check failed: $win" }
        $lin = & $linux -BotOnly --session-pack $pack[0] $pack[1] 2>$null
        if ($global:LASTEXITCODE -ne 0) { throw "Arch session check failed: $lin" }
        $lines += "windows $win"
        $lines += "linux   $lin"
    }
    $same = (Get-FileHash $windowsRules).Hash -eq (Get-FileHash $linuxRules).Hash
    $lines += "rules windows=$((Get-FileHash $windowsRules).Hash) linux=$((Get-FileHash $linuxRules).Hash) identical=$same"
    if (-not $same) { throw 'the rules outcomes differ between Windows and Arch' }
    $lines | ForEach-Object { $_ } | Tee-Object -FilePath "$OutDir\packs.txt"
    if ($RulesOnly) { return }

    # 3. Unreal's outcomes for the same script, and the comparison.
    $unreal = "$OutDir\unreal.json"
    # sim-tests.ps1 takes its output directory relative to the working directory (the repository root).
    if (-not $OutDir.StartsWith("$root\", [StringComparison]::OrdinalIgnoreCase)) { throw "-OutDir must lie under $root" }
    $editorDir = "$OutDir\editor".Substring($root.Length + 1)
    # The run's identity: Unreal writes it back with the script's pack digests; only this run's outcomes are compared.
    $run = [guid]::NewGuid().ToString('N')
    if (Test-Path $unreal) { throw "$unreal exists before the run" }
    # The floor witness (WP-F10 section 6 step 1): the environment's fixed pads (scviewer pad-set: not attached), their
    # pack origin and up axis; the PIE run traces each from 1 m above its mapped origin against the live collision.
    & cargo build -q --locked -p scviewer-cli --bin scviewer
    if ($global:LASTEXITCODE -ne 0) { throw 'scviewer build failed' }
    $writer = Join-Path $target 'debug\scviewer.exe'
    $packPads = (& $writer pack-json $envPack --part pads) | ConvertFrom-Json
    if ($global:LASTEXITCODE -ne 0) { throw "pack-json could not read $envPack" }
    $padSet = @(& $writer pad-set $packPads.id --pack $envPack 2>&1 | ForEach-Object { "$_" })
    if ($global:LASTEXITCODE -ne 0) { throw "pad-set refused the environment pack: $($padSet -join ' | ')" }
    # The archive pad-set read must be the one the record was prepared from (review r2): a game update or another install
    # would judge the prepared level against another build's floors.
    function Assert-RecordArchive([string[]]$Lines, [string]$What, [string]$Expected) {
        $line = @($Lines | Where-Object { $_ -match '(^| )archive=([^ ]+)' }) | Select-Object -Last 1
        if (-not $line -or $line -notmatch '(^| )archive=([^ ]+)') { throw "$What reported no archive build" }
        $build = $Matches[2]
        if (-not $Expected) { throw "the record names no provenance.archive" }
        if ($build -cne $Expected) { throw "$What read archive build $build, the record was prepared from $Expected" }
    }
    Assert-RecordArchive $padSet 'pad-set' ([string]$record.provenance.archive)
    $attached = @($padSet | Where-Object { $_ -match '^interior/\S+ \S+ 1' } | ForEach-Object { $p = $_ -split ' '; "$($p[0])/$($p[1])" })
    # The expected fixed pads are the authored ones (pad-set, from the SOC), not the pack's: pad-set --pack has already
    # required exactly one Pad pose per authored pad.
    $expectedFixed = @($padSet | Where-Object { $_ -match '^interior/\S+ \S+ 0( |$)' } | ForEach-Object { $p = $_ -split ' '; "$($p[0])/$($p[1])" })
    $fixed = @($packPads.pads | Where-Object { $expectedFixed -contains $_.id } | ForEach-Object { [ordered]@{ id = $_.id; origin_mm = $_.initial.origin; up_ppm = $_.initial.axes[2] } })
    $padsFile = "$OutDir\pads.json"
    [System.IO.File]::WriteAllText($padsFile, (@{ pads = $fixed } | ConvertTo-Json -Depth 6), $utf8)
    "pads pack=$(@($packPads.pads).Count) fixed=$($expectedFixed.Count) attached=$($attached.Count) $($attached -join ' ')" | Tee-Object -FilePath "$OutDir\environment.txt" -Append
    $launched = Get-Date
    # In-process, one editor argument per element (sim-tests quotes a value with spaces): paths with spaces stay whole.
    $global:LASTEXITCODE = 0
    & "$root\game\scripts\sim-tests.ps1" -Runs 1 -Filter UnrealCitizen.Contact.Gate -RequireWitness -OutDir $editorDir -Engine $Engine -ExtraArgs @(
        "-Scenario=$Scenario", "-ScenarioRecord=$ScenarioRecord", "-UCContactEnvironment=$Environment", "-UCContactRules=$linuxRules",
        "-UCContactOut=$unreal", "-UCContactRun=$run", "-UCContactPads=$padsFile", "-UCContactVehicle=$vehicleIndex", "-UCContactPlacement=$placementId",
        "-UCContactResting=$restingFile", $(if ($OverridePilotActor) { "-UCContactActorOverride=pilot" } else { "-UCContactActorOverride=none" })) | Out-Host
    $testExit = $global:LASTEXITCODE
    if ($testExit -ne 0) { throw "the editor test run failed (exit $testExit, see $OutDir\editor)" }
    if (-not (Test-Path $unreal)) { throw "the editor wrote no Unreal outcomes (see $OutDir\editor)" }
    if ((Get-Item $unreal).LastWriteTime -lt $launched) { throw "$unreal predates this run" }
    $identity = Get-Content $unreal -Raw | ConvertFrom-Json
    if ($identity.run -ne $run -or $identity.vehicle_digest -ne $vehicleDigest -or $identity.environment_digest -ne $environmentDigest -or
        $identity.environment.level -ne $envEntry.level -or $identity.environment.streamed_package -ne $envEntry.level -or
        $identity.vehicle.streamed_package -ne $vehEntry.level -or [int]$identity.vehicle_index -ne $vehicleIndex -or [int]$identity.placement -ne $placementId) {
        throw "the Unreal outcomes are not this run's (run $($identity.run), packs $($identity.vehicle_digest) / $($identity.environment_digest))"
    }
    "unreal run=$run vehicle=$($identity.vehicle_digest) environment=$($identity.environment_digest) worst_endpoint_cm=$($identity.worst_endpoint_cm)" |
        Tee-Object -FilePath "$OutDir\packs.txt" -Append
    # The floor witness (WP-F10 section 6 step 1), part of the gate's verdict. Owner decision (2026-12-01): each expected
    # fixed pad is measured against the authored floor under it (pad-set: the highest placement under the pad origin,
    # its floor_drop_mm below the pad plane), not the pad plane. pad-set --floor-witness passes a pad when it has exactly
    # one trace, the trace hit within 2 cm of (pad plane - floor_drop), and the component it hit is the named authored
    # floor placement (a tag naming its geometry, the hit instance's origin within 2 cm of the placement's); a pad with
    # no authored floor, or a trace of any other pad, fails.
    $floor = @($identity.pad_floor)
    $witness = @(& $writer pad-set $packPads.id --pack $envPack --floor-witness $unreal 2>&1 | ForEach-Object { "$_" })
    $witnessExit = $global:LASTEXITCODE
    Assert-RecordArchive $witness 'pad-set --floor-witness' ([string]$record.provenance.archive)
    $witness | Where-Object { $_ -match '^(floor |floor-witness |FAIL )' } | Tee-Object -FilePath "$OutDir\environment.txt" -Append
    $floorFailures = @($witness | Where-Object { $_ -match '^floor-witness ' -and $_ -notmatch ' pass=true$' } | ForEach-Object { ($_ -replace '^floor-witness pad=(\S+).*$', '$1') })
    if ($witnessExit -ne 0 -and -not $floorFailures.Count) { $floorFailures = @("pad-set exit $($witnessExit): $($witness | Select-Object -Last 3)") }
    $floorVerdict = if ($witnessExit -eq 0 -and -not $floorFailures.Count) { 'PASS' } else { 'FAIL' }
    "floor_witness expected_fixed=$($expectedFixed.Count) traced=$($floor.Count) passed=$(@($witness | Where-Object { $_ -match '^floor-witness .* pass=true$' }).Count) verdict=$floorVerdict $($floorFailures -join ' ')" |
        Tee-Object -FilePath "$OutDir\environment.txt" -Append
    $report = & $bot --contact-compare $vehicle $envPack $linuxRules $unreal
    $exit = $global:LASTEXITCODE
    $report | Set-Content -Encoding utf8 "$OutDir\compare.txt"
    $report | Select-Object -First 8 | Out-Host
    # The pad queries (e/pad/...) of the script and how many of them were compared (not uncovered).
    $rules = Get-Content $linuxRules -Raw | ConvertFrom-Json
    $padQueries = @($rules.script.queries | Where-Object { $_.id -like 'e/pad/*' }).Count
    $padUncovered = @($report | Where-Object { $_ -like 'UNCOVERED e/pad/*' }).Count
    "run environment=$Environment source=$($envEntry.source) level=$($envEntry.level) level_digest=$levelDigest streamed=$($identity.environment.streamed_package) pad_queries=$padQueries covered=$($padQueries - $padUncovered) compare_exit=$exit" |
        Tee-Object -FilePath "$OutDir\environment.txt" -Append
    "full report: $OutDir\compare.txt"
    "gate contact_compare_exit=$exit floor_witness=$floorVerdict" | Tee-Object -FilePath "$OutDir\environment.txt" -Append
    if ($exit -ne 0) { exit 1 }
    if ($floorFailures.Count) { "FAIL the floor witness at $($floorFailures -join ', ') (see $OutDir\environment.txt)"; exit 1 }
} catch { throw } # else a program that is not there, or a .NET error, ends the gate here with exit code 0
finally {
    $env:CARGO_ENCODED_RUSTFLAGS = $oldFlags
    Exit-ScriptEnvironment $savedEnv
    Pop-Location
}
