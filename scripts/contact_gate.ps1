# WP-N6b Contact gate (docs/04-persistent-universe.md section 6) for a prepared scenario, from the repository root:
#   1. the simulation packs the prep step wrote beside the scenario's levels (their digests checked against its record);
#   2. the contact script and the rules' outcomes from uc-bot on Windows and in Arch (WSL2), which must be byte-identical;
#      a pack with one byte flipped must be rejected on both;
#   3. (unless -RulesOnly) the same script through Unreal collision on the prepared levels (UnrealCitizen.Contact.Gate in the
#      editor, one PIE client) and the comparison under the registered tolerances (viewer/verification/WP-N6.md).
# Output goes to <OutDir> (default out/n6/gate-<scenario>-<stamp>), which must not exist yet or be empty.
#   powershell -ExecutionPolicy Bypass -File scripts/contact_gate.ps1 [-Scenario c2_hangar] [-RulesOnly]
[CmdletBinding()]
param([string]$Scenario = 'c2_hangar', [string]$OutDir = '', [switch]$RulesOnly,
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-5.9-src' }))
# Native tools report through their exit codes (checked below); Windows PowerShell would stop on their stderr lines.
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $OutDir) { $OutDir = "$root\out\n6\gate-$Scenario-$(Get-Date -Format yyyyMMdd-HHmmss)" }
# Resolved as PowerShell does (relative, drive-relative or absolute, against the current location), not the process's.
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
# A fresh directory per run: outcomes of an earlier run are never compared.
if (Test-Path $OutDir) { if (Get-ChildItem -Force $OutDir | Select-Object -First 1) { throw "$OutDir exists and is not empty: give a new -OutDir" } }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding($false)

function Pack-File([string]$Level) {
    # FUCPrepared::SimPackFile: <level>.ucpack beside the level's .umap.
    Join-Path "$root\game\Content" ($Level.Substring('/Game/'.Length) + '.ucpack')
}
$record = Get-Content "$root\game\Content\SCPrepared\$Scenario.json" -Raw | ConvertFrom-Json
if (-not $record.vehicle_pack_digest -or -not $record.environment_pack_digest) { throw "$Scenario was prepared without simulation packs: run the prep step" }
$vehicle = Pack-File $record.vehicle_level
$environment = Pack-File $record.environment_level
Push-Location $root
$oldFlags = $env:CARGO_ENCODED_RUSTFLAGS
try {
    $env:CARGO_ENCODED_RUSTFLAGS = '-Ctarget-cpu=x86-64'
    $flags = @('--locked', '--no-default-features', '--target', 'x86_64-pc-windows-msvc')
    & cargo build -q @flags -p uc-bot
    if ($LASTEXITCODE -ne 0) { throw 'uc-bot build failed' }
    $bot = "$root\target\x86_64-pc-windows-msvc\debug\uc-bot.exe"
    if ($env:CARGO_TARGET_DIR) { $bot = Join-Path $env:CARGO_TARGET_DIR 'x86_64-pc-windows-msvc\debug\uc-bot.exe' }

    # 1. The packs load and carry the digests the prep step recorded.
    $lines = @()
    foreach ($pack in @(@($vehicle, $record.vehicle_pack_digest), @($environment, $record.environment_pack_digest))) {
        $report = @(& $bot --pack $pack[0])
        if ($LASTEXITCODE -ne 0) { throw "uc-bot could not load $($pack[0])" }
        # uc-bot --pack: "pack-v2 digest=<bundle digest> sections=<n>" first (uc_conformance::contact::file).
        $digest = ($report[0] -replace '^pack-v2 digest=(\S+).*$', '$1')
        $ok = $digest -eq $pack[1]
        $lines += "pack $($pack[0]) bytes=$((Get-Item $pack[0]).Length) digest=$digest record=$($pack[1]) match=$ok"
        if (-not $ok) { throw "pack digest $digest differs from the record's $($pack[1])" }
    }
    # A pack with one byte flipped (mid-payload) is rejected.
    $bad = "$OutDir\flipped.ucpack"
    $bytes = [System.IO.File]::ReadAllBytes($vehicle)
    $bytes[[int]($bytes.Length / 2)] = $bytes[[int]($bytes.Length / 2)] -bxor 1
    [System.IO.File]::WriteAllBytes($bad, $bytes)

    # 2. The rules' outcomes on Windows and in Arch.
    $windowsRules = "$OutDir\rules-windows.json"
    $text = (& $bot --contact-gate $vehicle $environment) -join "`n"
    if ($LASTEXITCODE -ne 0) { throw 'uc-bot --contact-gate failed on Windows' }
    [System.IO.File]::WriteAllText($windowsRules, $text, $utf8)
    $flipped = &$bot --pack $bad 2>&1 | ForEach-Object { "$_" }
    $lines += "windows flipped pack exit=$LASTEXITCODE $flipped"
    if ($LASTEXITCODE -eq 0) { throw 'Windows accepted a flipped pack' }

    # The first Arch run builds and tests the replay workspace; the later ones only run the bot (UC_BOT_ONLY).
    $script:linuxRuns = 0
    $wsl = { param($a) $only = if ($script:linuxRuns++) { 'UC_BOT_ONLY=1 ' } else { '' }
             & wsl.exe -d archlinux -u root --cd $root -- bash -lc "${only}exec bash scripts/build_linux.sh $a" }
    $lp = { param($p) '/mnt/' + $p.Substring(0, 1).ToLower() + ($p.Substring(2) -replace '\\', '/') }
    $linuxRules = "$OutDir\rules-linux.json"
    $text = (& $wsl "--contact-gate '$(& $lp $vehicle)' '$(& $lp $environment)'" 2>$null) -join "`n"
    if ($LASTEXITCODE -ne 0) { throw 'uc-bot --contact-gate failed in Arch' }
    [System.IO.File]::WriteAllText($linuxRules, $text, $utf8)
    $flippedLinux = & $wsl "--pack '$(& $lp $bad)'" 2>&1 | ForEach-Object { "$_" } | Select-Object -Last 1
    $lines += "linux flipped pack exit=$LASTEXITCODE $flippedLinux"
    if ($LASTEXITCODE -eq 0) { throw 'Arch accepted a flipped pack' }
    # The session loads each pack under its recorded digest and refuses a mismatched digest or a flipped byte.
    foreach ($pack in @(@($vehicle, $record.vehicle_pack_digest), @($environment, $record.environment_pack_digest))) {
        $win = & $bot --session-pack $pack[0] $pack[1]
        if ($LASTEXITCODE -ne 0) { throw "Windows session check failed: $win" }
        $lin = & $wsl "--session-pack '$(& $lp $pack[0])' $($pack[1])" 2>$null
        if ($LASTEXITCODE -ne 0) { throw "Arch session check failed: $lin" }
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
    $launched = Get-Date
    & powershell -ExecutionPolicy Bypass -File "$root\game\scripts\sim-tests.ps1" -Runs 1 -Filter UnrealCitizen.Contact.Gate -OutDir $editorDir -Engine $Engine `
        -Extra "-Scenario=$Scenario -UCContactRules=$linuxRules -UCContactOut=$unreal -UCContactRun=$run" | Out-Host
    $testExit = $LASTEXITCODE
    if ($testExit -ne 0) { throw "the editor test run failed (exit $testExit, see $OutDir\editor)" }
    if (-not (Test-Path $unreal)) { throw "the editor wrote no Unreal outcomes (see $OutDir\editor)" }
    if ((Get-Item $unreal).LastWriteTime -lt $launched) { throw "$unreal predates this run" }
    $identity = Get-Content $unreal -Raw | ConvertFrom-Json
    if ($identity.run -ne $run -or $identity.vehicle_digest -ne $record.vehicle_pack_digest -or
        $identity.environment_digest -ne $record.environment_pack_digest) {
        throw "the Unreal outcomes are not this run's (run $($identity.run), packs $($identity.vehicle_digest) / $($identity.environment_digest))"
    }
    "unreal run=$run vehicle=$($identity.vehicle_digest) environment=$($identity.environment_digest) worst_endpoint_cm=$($identity.worst_endpoint_cm)" |
        Tee-Object -FilePath "$OutDir\packs.txt" -Append
    $report = & $bot --contact-compare $vehicle $environment $linuxRules $unreal
    $exit = $LASTEXITCODE
    $report | Set-Content -Encoding utf8 "$OutDir\compare.txt"
    $report | Select-Object -First 8 | Out-Host
    "full report: $OutDir\compare.txt"
    if ($exit -ne 0) { exit 1 }
} finally {
    $env:CARGO_ENCODED_RUSTFLAGS = $oldFlags
    Pop-Location
}
