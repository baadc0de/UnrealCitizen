# The gates of docs/development/testing.md, each once, one after the other, and a report of them. From the repository root:
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts/nightly.ps1 -Here [-Only viewer-package,viewer-check]
#       the gates in this checkout as it stands: all, or those named and nothing that they need, so name the build too. Work on nothing here meanwhile.
#   ... -Register [-At 02:17]     makes a clone beside this checkout, "<name>-nightly", and the task of the Windows Task Scheduler that runs -Night in it, each night
#   ... -Unregister               takes the task away; the clone stays until somebody deletes it
#
# out/nightly/<time>/report.md says how it went, with a log for each gate beside it. The exit code is 1 when a gate failed or did not run.
# After the gates, -Night can publish a verified viewer as a date-stamped GitHub prerelease. A publication failure also exits 1. -Here runs the checks locally.
#
# -Night runs only in that clone, which is the night's alone: it throws away all that is not committed there, brings the clone to origin/main, runs the gates, and writes the
# report on the card "Nightly gates" of the board "Engine and Tooling", after a failure with a triage at its head (Get-Triage); the exit code is 1 when that could not be written, too. It runs while the user is logged on (the
# tests need the desktop's GPU), does not wake the computer, and does not make up for a night on which that was off. Leave the engine checkout alone while it runs: its
# commit has to be the pin's, at the first gate and at the last.
# When main has a version of this file that does not run: repair it, then -Register again.
[CmdletBinding()]
param([switch]$Here, [string[]]$Only = @(), [switch]$Night, [switch]$Register, [string]$At = '02:17', [switch]$Unregister, [switch]$Updated, # (-Updated: from -Night alone)
      [string]$ViewerLockScript, # local proof: build and stage release FFI under the cargo lock first
      [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$nightly = "$root\out\nightly"
$marker = '.git\nightly-clone' # -Register writes it into the clone
$own = Test-Path -LiteralPath "$root\$marker"
$taskName = 'UnrealCitizen nightly gates'
$board = @('4', '--owner', 'baadc0de')
$day = Get-Date -Format 'yyyy-MM-dd'

# In the order in which they run. Needs: gates without whose success this one says nothing. Do: PowerShell, run by itself from the repository root with
# scripts/lib/nightly.ps1 loaded. Hours: after so many the night ends it (2 unless said).
$gates = @(
    @{ Name = 'engine'; Do = 'Assert-EngineAtPin; Assert-Dlss' }
    @{ Name = 'game'; Do = 'Assert-GameAtPin' } # (nothing waits for it: what a new version of the game breaks shows in the others)
    @{ Name = 'build'; Needs = 'engine'; Hours = 6; Do = 'Build-Engine' }
    @{ Name = 'game-editor'; Needs = 'build'; Do = "Build-Target UnrealCitizenEditor 'game\UnrealCitizen.uproject'" }
    @{ Name = 'engine-tests'; Needs = 'game-editor'; Do = "Invoke-Tests engine-tests 'game\UnrealCitizen.uproject' 'System.Renderer.SCViewer' '-nullrhi'" }
    # A prep keeps every level that is there, also one that a failed prep has saved: each needs those before it whose ships or places it has too.
    @{ Name = 'prep-golem_showcase'; Needs = 'game-editor'; Hours = 4; Do = 'Invoke-Prep golem_showcase' }
    @{ Name = 'prep-c2_hangar'; Needs = 'game-editor'; Hours = 4; Do = 'Invoke-Prep c2_hangar' }
    @{ Name = 'prep-phase1_clearance'; Needs = 'prep-golem_showcase', 'prep-c2_hangar'; Hours = 4; Do = 'Invoke-Prep phase1_clearance' }
    @{ Name = 'prep-phase1_route'; Needs = 'prep-golem_showcase', 'prep-phase1_clearance'; Hours = 4; Do = 'Invoke-Prep phase1_route' }
    @{ Name = 'documents'; Do = '. scripts/lib/tools.ps1; & (Resolve-Tool python3) scripts/check_docs.py' }
    @{ Name = 'rust'; Needs = 'engine'; Hours = 3; Do = '& scripts/test.ps1 -Full' }
    @{ Name = 'planet'; Do = 'Invoke-PlanetGate' }
    @{ Name = 'valley'; Do = "& scripts/test.ps1 -Profile archive -Package uc-valley -Test valley -Pass '--run-ignored all'" }
    @{ Name = 'determinism'; Needs = 'prep-phase1_route', 'prep-c2_hangar', 'prep-phase1_clearance'; Hours = 3
       Do = '$at = "game/Content/SCPrepared"; & scripts/check_determinism.ps1 -QuantumRoute "$at/phase1_route.json" -WalkC2 "$at/c2_hangar.json" -Landing "$at/phase1_route.json", "$at/phase1_clearance.json"' }
    @{ Name = 'cost'; Needs = 'prep-c2_hangar', 'planet'; Do = 'Invoke-Checked { & scripts/cost.ps1 -Out "$out\cost.txt" }; Assert-WalkerCost' }
    # Includes whole_body_kit_archive_counts. Leaves out measurements, quantum_data, and the deep-route test.
    @{ Name = 'archive'; Needs = 'prep-golem_showcase', 'prep-c2_hangar', 'prep-phase1_clearance', 'prep-phase1_route'; Hours = 4
       Do = "& scripts/test.ps1 -Profile archive -Package scbridge-ffi,scviewer-core -Expr 'not test(=phase1_bundle_with_a_vehicle_section_changed) and not binary(=quantum_data)' -Pass '--run-ignored only'" }
    @{ Name = 'real-packs'; Needs = 'prep-c2_hangar', 'prep-phase1_clearance', 'prep-phase1_route'
       Do = "Invoke-Checked { & scripts/test.ps1 -Profile archive -Package scviewer-core -Test quantum_data -Pass '--run-ignored only' }; & scripts/test.ps1 -Profile archive -Package uc-rules -Expr 'not test(/cost/)' -Pass '--run-ignored only'" }
    # Two that the whole run of the editor's tests cannot give what they need, and one that ends early without the pack writer (scripts/lib/prerequisite_exits.psd1).
    @{ Name = 'ownership'; Needs = 'game-editor'; Do = '& scripts/ue_tests.ps1 -Filter SCBridge.Automation.CommandOwnership -RequireWitness' }
    @{ Name = 'rpc-server'; Needs = 'game-editor'; Do = '& scripts/ue_tests.ps1 -Filter SCBridge.Rpc.Server -RequireWitness' }
    @{ Name = 'terrain-basis'; Needs = 'game-editor'; Do = 'Invoke-Checked { & cargo build --locked -q -p scviewer-cli --bin scviewer --target-dir target }; & scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.TerrainBasis -RequireWitness' }
    @{ Name = 'witnesses'; Needs = 'prep-phase1_route'; Do = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.Witnesses -RequireWitness -Extra '-UCWitnessDoor=HangarDoor_LargeFront-005'" }
    @{ Name = 'cleanup'; Needs = 'prep-c2_hangar'; Do = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Scenario.PIE.WorldCleanup -RequireWitness -Extra '-Scenario=c2_hangar'" }
    @{ Name = 'grants'; Needs = 'prep-c2_hangar', 'prep-golem_showcase'; Do = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Grants.PIE.Scenario -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
    @{ Name = 'sim-tests'; Needs = 'game-editor'; Do = 'Invoke-Checked { & game/scripts/sim-tests.ps1 -OutDir "$out\sim-tests" }; Assert-SimWitness "$out\sim-tests"' }
    @{ Name = 'identity-c2'; Needs = 'prep-c2_hangar'; Do = "Invoke-SimIdentityGate identity-c2 '-Scenario=c2_hangar'" }
    @{ Name = 'identity-legacy'; Needs = 'prep-c2_hangar'; Do = "Invoke-SimIdentityGate identity-legacy '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
    @{ Name = 'identity-route'; Needs = 'prep-phase1_route'; Hours = 3; Do = "Invoke-SimIdentityGate identity-route '-Scenario=phase1_route'" }
    @{ Name = 'package-rules'; Needs = 'game-editor'; Do = 'Use-ExportedShip DRAK_Cutlass_Black { & scripts/ue_tests.ps1 -Filter SCBridge.Materials.PackageRules -RequireWitness -ExtraArgs @("-SCPackage=$package") }' }
    @{ Name = 'gangway'; Needs = 'game-editor'; Do = 'Use-ExportedShip CRUS_Starlifter_C2 { & scripts/ue_tests.ps1 -Filter SCBridge.Gangway.PackageContact -RequireWitness -ExtraArgs @("-SCGangwayPackage=$package") }' }
    @{ Name = 'contact'; Needs = 'prep-c2_hangar'; Do = '& scripts/contact_gate.ps1 -Scenario c2_hangar -OutDir "$out\contact"' }
    # The clearance scenario's ships do not spawn at rest on their gear: a finding that is open (docs/work-packages/WP-F7). These pass when the gate refuses for that and nothing else.
    @{ Name = 'clearance-c2-2-refuses'; Needs = 'prep-phase1_clearance'; Do = 'Assert-ClearanceRefusal CRUS_Starlifter_C2 2 "959.7 mm and 0.000"' }
    @{ Name = 'clearance-c2-1-refuses'; Needs = 'prep-phase1_clearance'; Do = 'Assert-ClearanceRefusal CRUS_Starlifter_C2 1 "959.2 mm and 0.000"' }
    @{ Name = 'clearance-golem-0-refuses'; Needs = 'prep-phase1_clearance'; Do = 'Assert-ClearanceRefusal DRAK_Golem 0 "4147015.6 mm and 170.000"' }
    @{ Name = 'terrain-view'; Needs = 'prep-phase1_route'; Do = "Invoke-Tests terrain-view 'game\UnrealCitizen.uproject' '^UnrealCitizen.Prepare.TerrainView$' `"-UCTerrainView=`$out\terrain.png`"; Assert-TerrainViews" }
    @{ Name = 'launch-route'; Needs = 'prep-phase1_route'; Do = '& game/scripts/rpc/scenario-launch.ps1 -Scenario phase1_route' }
    @{ Name = 'launch-c2'; Needs = 'prep-c2_hangar'; Do = '& game/scripts/rpc/scenario-launch.ps1 -Scenario c2_hangar' }
    @{ Name = 'viewer-editor'; Needs = 'build'; Do = "Build-Target SCViewerEditor 'viewer\SCViewer.uproject'" }
    @{ Name = 'gpu-window'; Needs = 'viewer-editor'; Do = "Invoke-Tests gpu-window 'viewer\SCViewer.uproject' 'SCBridge.RenderGpu.FrozenOutputDevice', 'SCBridge.RenderGpu.PathTracerProbe' '-game', '-windowed', '-resx=1280', '-resy=720', '-RenderOffScreen' UnrealEditor.exe" }
    @{ Name = 'gpu-editor'; Needs = 'viewer-editor'; Do = "Invoke-Tests gpu-editor 'viewer\SCViewer.uproject' '^Nvidia.DLSS.', '^SCBridge.Lights.', '^SCBridge.Lights.PlanarLuminance$' '-RenderOffScreen'" }
    @{ Name = 'gpu-sea'; Needs = 'game-editor'; Do = "Invoke-Tests gpu-sea 'game\UnrealCitizen.uproject' '^SCBridge.Planet.SeaSpectrumGpu$' '-RenderOffScreen'" }
    @{ Name = 'gpu-route'; Needs = 'viewer-editor'; Do = "Invoke-Route pathtraced-waitpt '-SCLoad=DRAK_Cutlass_Black', '-SCCamera=first' 'SCRIPT_WAITPT samples=64 target=64 seconds=[\d.]+[\r\n]', 'VEHICLE_SPAWN idx=1 \S+ ok=1 ', 'SCRIPT_WAITPT samples=64 target=64 seconds=[\d.]+[\r\n]', 'SCRIPT_WAITPT samples=64 target=64 seconds=[\d.]+[\r\n]', 'SCRIPT_DONE '" }
    @{ Name = 'ue-viewer'; Needs = 'viewer-editor'; Hours = 4; Do = '& scripts/ue_tests.ps1 -Full -Project viewer -NoRebuild' }
    @{ Name = 'game-targets'; Needs = 'build'; Hours = 4; Do = "Build-Target UnrealCitizen 'game\UnrealCitizen.uproject'; Build-Target SCViewer 'viewer\SCViewer.uproject'" }
    @{ Name = 'runtime-mesh'; Needs = 'viewer-editor', 'game-targets'; Do = 'Invoke-RuntimeMeshTests' }
    @{ Name = 'viewer-package'; Needs = 'viewer-editor', 'game-targets'; Hours = 4; Lock = 'ue'; Do = 'Invoke-ViewerPackage' }
    @{ Name = 'viewer-check'; Needs = 'viewer-package'; Lock = 'run'; Do = 'Invoke-ViewerCheck' }
    # Not run at all: two cases of DeepRefusals (a placement moved to another environment, a second vehicle that points at another ship's level), which only phase1_clearance could
    # give, where the test cannot pass with -RequireWitness.
    # Last, those whose tests change prepared files or a scenario's definition for a check and put them back: one that is cut off leaves them changed, and no other gate reads them then.
    # Restore the debug FFI after Shipping and leave the shared editor plugins built for the game. The pack writer is built by itself after it, as prep builds it: built together with
    # the library it is another file, and the deep checks refuse a level whose writer changed.
    @{ Name = 'game-editor-last'; Needs = 'build'; Do = 'Invoke-Checked { & powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/build_ffi.ps1 -NoHeaderWrite }; Invoke-Checked { & cargo build --locked -q -p scviewer-cli --bin scviewer --target-dir target }; Build-Target UnrealCitizenEditor "game\UnrealCitizen.uproject"' }
    @{ Name = 'ue-game'; Needs = 'game-editor-last'; Hours = 4; Do = '& scripts/ue_tests.ps1 -Full -Project game -NoRebuild' }
    @{ Name = 'record-only'; Needs = 'prep-golem_showcase', 'prep-c2_hangar', 'prep-phase1_clearance', 'prep-phase1_route', 'game-editor-last'
       Do = '& game/scripts/record_only_startup.ps1 -Scenario golem_showcase, c2_hangar, phase1_clearance, phase1_route' }
    @{ Name = 'deep-golem'; Needs = 'prep-golem_showcase', 'game-editor-last'; Do = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.DeepRefusals -RequireWitness -Extra '-UCDeepScenario=golem_showcase'" }
    @{ Name = 'deep-route'; Needs = 'prep-phase1_route', 'game-editor-last' # (with a bundle made from the prepared one, but for its vehicle)
       Do = "Invoke-Checked { & scripts/test.ps1 -Profile archive -Package scviewer-core -Test terrain_mesh -Filter phase1_bundle_with_a_vehicle_section_changed -Pass '--run-ignored only' }; & scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.DeepRefusals -RequireWitness -RequireLine 'UCDEEP vehicle change: bundle ' -Extra '-UCDeepScenario=phase1_route'" }
    @{ Name = 'terrain-checks'; Needs = 'prep-phase1_route', 'game-editor-last'; Do = '& game/scripts/f10_terrain_checks.ps1 -OutDir "$out\terrain-checks"' }
    # (The last of them all: it has the Golem's level made anew, and the records of the other scenarios name that as it was.)
    @{ Name = 'record-checks'; Needs = 'prep-golem_showcase', 'game-editor-last'; Hours = 4; Do = '& game/scripts/f10_record_checks.ps1 -OutDir "$out\record-checks"' }
    @{ Name = 'engine-last'; Do = 'Assert-EngineAtPin' } # (moved meanwhile, the engine says nothing about the pin's)
)

function Invoke-Git([string]$At, [string[]]$GitArgs) {
    $ErrorActionPreference = 'Continue' # (git writes to its error stream what is no error)
    $global:LASTEXITCODE = 9009
    $said = @(& git -C $At -c core.longpaths=true @GitArgs 2>&1 | ForEach-Object { "$_" })
    if ($global:LASTEXITCODE -ne 0) { throw "git $($GitArgs -join ' '): $($said -join ' ')" }
    return , $said
}

# The one card of the board that says how the last night ended. Returns whether it does now.
function Set-Card([string]$Title, [string]$Body) {
    $ErrorActionPreference = 'Continue'
    try {
        $Body = $Body.Replace($env:USERPROFILE, '~')
        if ($Body.Length -gt 15000) { $Body = $Body.Substring(0, 15000) + "`n(cut; the rest is in the report)" }
        $Body = $Body -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1' # (as a program's command line takes it)
        $items = & gh project item-list @board --limit 1000 --format json | Out-String
        if ($global:LASTEXITCODE -ne 0) { throw 'the board cannot be read' }
        $card = ($items | ConvertFrom-Json).items | Where-Object { $_.content.type -eq 'DraftIssue' -and $_.title -like 'Nightly gates:*' } | Select-Object -First 1
        if ($card) { $null = & gh project item-edit --id $card.content.id --title $Title --body $Body } else { $null = & gh project item-create @board --title $Title --body $Body }
        if ($global:LASTEXITCODE -ne 0) { throw "gh ended with $global:LASTEXITCODE" }
        return $true
    }
    catch { Write-Host "NIGHTLY the card was not written: $_"; return $false }
}

# What the failures mean and which commit they came with, by an agent that only reads (scripts/nightly_triage.md). The report stands without it: what goes wrong here is a line in it.
function Get-Triage([string]$Out, [string]$Passed) {
    try {
        $codex = "$((Get-AppxPackage OpenAI.Codex | Select-Object -Last 1).InstallLocation)\app\resources\codex.exe"
        if (-not (Test-Path -LiteralPath $codex)) { throw 'Codex is not installed' }
        $brief = [IO.File]::ReadAllText("$root\scripts\nightly_triage.md") + "`nThe night's folder: $Out`nThe commit on which every gate last passed: $(if ($Passed) { $Passed } else { 'not known' })`n"
        [IO.File]::WriteAllText("$Out\triage.prompt", $brief)
        $process = Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -PassThru -WindowStyle Hidden -WorkingDirectory $root -ArgumentList "/d /c `"`"$codex`" exec -m gpt-6.1-terra --effort high -s read-only -o `"$Out\triage.md`" - < `"$Out\triage.prompt`" > `"$Out\triage.log`" 2>&1`""
        $null = $process.Handle
        if (-not $process.WaitForExit(1800000)) { $null = & "$env:SystemRoot\System32\taskkill.exe" /T /F /PID $process.Id; throw 'no answer after 30 minutes' }
        if ($process.ExitCode -ne 0) { throw "Codex ended with $($process.ExitCode), see triage.log" }
        $said = [IO.File]::ReadAllText("$Out\triage.md").Trim()
        # The card holds 15,000 characters, and the report comes after this.
        if ($said.Length -gt 6000) { $said = $said.Substring(0, 6000) + "`n(cut; the rest is in triage.md)" }
        return $said
    }
    catch { return "No triage: $_" }
}

# One gate in a PowerShell of its own. Returns its exit code, or why it has none. (In the night's clone, variables that lead to another checkout's files do not count.)
function Invoke-Gate([hashtable]$Gate, [string]$Out) {
    $quote = { "'" + $args[0].Replace("'", "''") + "'" }
    $file = "$Out\$($Gate.Name).ps1"
    $other = if ($own) { 'Remove-Item Env:CARGO_TARGET_DIR, Env:UC_* -ErrorAction SilentlyContinue' }
    $locked = $Here -and $ViewerLockScript -and $Gate.Lock
    [IO.File]::WriteAllLines($file, [string[]]@("`$ErrorActionPreference = 'Stop'", $other, "`$root = $(& $quote $root); `$engine = $(& $quote $Engine); `$out = $(& $quote $Out); `$env:UE_ENGINE_ROOT = `$engine",
        "`$day = '$day'; `$prebuiltViewerFfi = `$$locked",
        'Set-Location -LiteralPath $root', '. "$root\scripts\lib\nightly.ps1"', '$global:LASTEXITCODE = 0', $Gate.Do, 'exit $global:LASTEXITCODE'), (New-Object Text.UTF8Encoding $true))
    # (cmd writes the log: Windows PowerShell would make errors of what a program writes to its error stream.)
    $command = if ($locked) { "-File `"$ViewerLockScript`" -Lock $($Gate.Lock) -WaitMin 180 -Command `"& $(& $quote $file)`"" } else { "-File `"$file`"" }
    $process = Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -PassThru -WindowStyle Hidden -WorkingDirectory $root -ArgumentList "/d /c `"powershell.exe -NoProfile -ExecutionPolicy Bypass $command > `"$Out\$($Gate.Name).log`" 2>&1`""
    $null = $process.Handle
    # (By hand a gate has the time it takes: ended, it could leave somebody's files as a test had changed them.)
    $hours = if ($Gate.Hours) { $Gate.Hours } else { 2 }
    if ($process.WaitForExit($(if ($own) { $hours * 3600000 } else { -1 }))) { return $process.ExitCode }
    $null = & "$env:SystemRoot\System32\taskkill.exe" /T /F /PID $process.Id
    Remove-Item -LiteralPath "$root\out\locks" -Recurse -Force -ErrorAction SilentlyContinue # (its own: the next gate would wait for it for ever)
    return "none, ended after $hours h"
}

# Runs the gates and writes the report. Returns the verdict's text and whether every gate passed.
function Invoke-Gates([string]$Out, [string[]]$Chosen) {
    $null = New-Item -ItemType Directory -Path $Out # (an error when it is there)
    $start = Get-Date
    $results = @()
    foreach ($gate in $gates) {
        if ($Chosen -and $gate.Name -notin $Chosen) { continue }
        $without = @($gate.Needs | Where-Object { $_ -and (-not $Chosen -or $_ -in $Chosen) -and $_ -notin @($results | Where-Object Result -eq 'passed' | ForEach-Object Gate) })
        $begin = Get-Date
        $exit = if (-not $without) { Invoke-Gate $gate $Out }
        $result = if ($without) { 'not run' } elseif ($exit -eq 0) { 'passed' } else { 'failed' }
        $results += [pscustomobject]@{ Gate = $gate.Name; Result = $result; Seconds = [int]((Get-Date) - $begin).TotalSeconds; Note = $(if ($without) { "needs $($without -join ', ')" } elseif ($exit -ne 0) { "exit $exit" }) }
        Write-Host "NIGHTLY $($gate.Name): $result $($results[-1].Seconds) s $($results[-1].Note)"
    }
    $bad = @($results | Where-Object Result -ne 'passed')
    $verdict = if ($bad) { "$(@($bad | Where-Object Result -eq 'failed').Count) failed, $(@($bad | Where-Object Result -eq 'not run').Count) not run" } else { "all $($results.Count) passed" }
    $lines = @("Tested: $((Invoke-Git $root 'log', '-1', '--format=%h %s')[0]). $($start.ToString('yyyy-MM-dd HH:mm')) to $((Get-Date).ToString('HH:mm')), $verdict$(if ($Chosen) { ' (only some gates were run)' }).", "Logs: $Out", '',
        '| Gate | Result | Seconds | |', '|---|---|---|---|') + @($results | ForEach-Object { "| $($_.Gate) | $($_.Result) | $($_.Seconds) | $($_.Note) |" })
    foreach ($failed in ($results | Where-Object Result -eq 'failed')) {
        $lines += @('', "### $($failed.Gate)", '', '```') + @(Get-Content -LiteralPath "$Out\$($failed.Gate).log" -Tail 25 | ForEach-Object { $_.Substring(0, [Math]::Min(300, $_.Length)) }) + '```'
    }
    [IO.File]::WriteAllLines("$Out\report.md", [string[]]$lines)
    Write-Host "NIGHTLY verdict: $verdict; $Out\report.md"
    return [pscustomobject]@{ Verdict = $verdict; Good = -not $bad; Passed = @($results | Where-Object Result -eq 'passed' | ForEach-Object Gate) }
}

# Builds and editors, also what an earlier night has left running. Waits for them for an hour.
# One that has ended but that Windows cannot clear away does not count (a cook of 2026-12-29 stayed in the list for hours).
function Wait-ForQuiet {
    $until = (Get-Date).AddHours(1)
    while ($busy = @(Get-CimInstance Win32_Process | Where-Object { $_.Name -match '^(UnrealEditor.*|cargo|cargo-nextest|rustc|cl|link|ShaderCompileWorker|UnrealCitizen.*|SCViewer.*)\.exe$' -or $_.CommandLine -match 'UnrealBuildTool\.dll' } |
            Where-Object { -not (Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue).HasExited } | ForEach-Object Name | Sort-Object -Unique)) {
        if ((Get-Date) -gt $until) { throw "still running after an hour: $($busy -join ', ')" }
        Start-Sleep 20
    }
}

# Held while gates run in a checkout.
function Lock-Checkout([string]$At) {
    $null = New-Item -ItemType Directory -Force -Path "$At\out\nightly"
    try { return [IO.File]::Open("$At\out\nightly\lock", 'OpenOrCreate', 'ReadWrite', 'None') } catch { throw "gates are running in $At" }
}

if (-not $Here -and (Test-Path Env:GIT_DIR, Env:GIT_WORK_TREE, Env:GIT_INDEX_FILE) -contains $true) { throw 'GIT_DIR, GIT_WORK_TREE or GIT_INDEX_FILE is set: git would work in another checkout' }
if ($Unregister) { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false; "the task '$taskName' is gone"; exit 0 }

if ($Register) {
    if ($own) { throw 'this is the clone that the task runs in: call -Register in an ordinary checkout' }
    $clone = "$root-nightly"
    if (-not (Test-Path -LiteralPath $clone)) {
        $nvidia = "$root\plugins\NVIDIA" # (NVIDIA's plugins are in no repository)
        if (-not (Test-Path -LiteralPath $nvidia)) { throw "$nvidia is missing: scripts/install_dlss.ps1 first" }
        $null = Invoke-Git $root 'clone', '-q', (Invoke-Git $root 'remote', 'get-url', 'origin')[0], $clone
        Copy-Item -LiteralPath $nvidia -Destination "$clone\plugins\NVIDIA" -Recurse
        [IO.File]::WriteAllText("$clone\$marker", '')
    }
    if (-not (Test-Path -LiteralPath "$clone\$marker")) { throw "$clone is there, and it is not a clone that this script made" }
    $lock = Lock-Checkout $clone
    try {
        $null = Invoke-Git $clone 'fetch', '-q', 'origin', 'main'
        $null = Invoke-Git $clone 'checkout', '-q', '-f', '--detach', 'origin/main'
    }
    finally { $lock.Dispose() }
    if (-not (Test-Path -LiteralPath "$clone\scripts\nightly.ps1")) { throw 'main has no scripts/nightly.ps1 yet' }
    # Priority 5 is a program's ordinary one; a task's default is below it, for its disk accesses too. No -WakeToRun and no -StartWhenAvailable, on purpose.
    $null = Register-ScheduledTask -TaskName $taskName -Force -Description "The gates of UnrealCitizen, once per night on main ($clone\scripts\nightly.ps1)" `
        -Action (New-ScheduledTaskAction -Execute 'powershell.exe' -WorkingDirectory $clone -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$clone\scripts\nightly.ps1`" -Night") `
        -Trigger (New-ScheduledTaskTrigger -Daily -At $At) -Principal (New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited) `
        -Settings (New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -ExecutionTimeLimit (New-TimeSpan -Hours 18) -Priority 5)
    "the task '$taskName' starts every day at $At in $clone"
    exit 0
}

if ([bool]$Here -eq [bool]$Night) { throw 'say what to do: -Here runs the gates in this checkout as it stands, -Register makes the task for each night' }
if ($Night -and $Only) { throw '-Night runs every gate: -Only goes with -Here' }
if ($ViewerLockScript) {
    if (-not $Here) { throw '-ViewerLockScript goes with -Here' }
    $ViewerLockScript = (Resolve-Path -LiteralPath $ViewerLockScript).Path
}
if ($Night -and -not $own) { throw '-Night throws away what is not committed: it runs only in the clone that -Register makes' }
$chosen = @($Only -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$unknown = @($chosen | Where-Object { $_ -notin $gates.Name })
if ($unknown) { throw "no gate has the name $($unknown -join ', '). There are: $($gates.Name -join ', ')" }
$lock = Lock-Checkout $root
$passed = if (Test-Path -LiteralPath "$nightly\passed") { [IO.File]::ReadAllText("$nightly\passed") } # the commit on which every gate last passed
$out = "$nightly\$(Get-Date -Format 'yyyyMMdd-HHmmss')"
$exit = 1
try {
    if ($Here) { $exit = [int](-not (Invoke-Gates $out $chosen).Good) }
    elseif (-not $Updated) {
        $null = Start-Transcript -LiteralPath "$nightly\night.log" -Force
        Wait-ForQuiet
        Get-ChildItem -LiteralPath "$root\.git" -Recurse -Force -File -Filter '*.lock' | Remove-Item -Force # (git's own, of one that was cut off with the computer)
        $null = Invoke-Git $root 'fetch', '-q', '--tags', 'origin', 'main'
        $null = Invoke-Git $root 'checkout', '-q', '-f', '--detach', 'origin/main'
        $null = Invoke-Git $root 'submodule', 'update', '-q', '--init', '--force'
        # What stays is what makes the next night faster, and the reports: what was built, the archive cache, and NVIDIA's plugins, which are in no repository.
        # (cache/processed goes: what is in it was made by the engine of the night before, and its keys do not name every change of that.)
        $null = Invoke-Git $root 'submodule', 'foreach', '-q', 'git -c core.longpaths=true clean -ffdxq'
        $null = Invoke-Git $root 'clean', '-ffdxq', '-e', '/target/', '-e', '/cache/v2/', '-e', '/out/nightly/', '-e', '/plugins/NVIDIA/', '-e', 'Binaries/', '-e', 'Intermediate/', '-e', 'DerivedDataCache/'
        $lock.Dispose()
        & "$root\scripts\nightly.ps1" -Night -Updated -Engine $Engine # main's version of this file
        $exit = $global:LASTEXITCODE
    }
    else {
        $main = (Invoke-Git $root 'rev-parse', 'HEAD')[0]
        # Thirty nights are kept (each some hundred MB). Some paths in them are longer than Remove-Item knows.
        Get-ChildItem -LiteralPath $nightly -Directory | Where-Object Name -match '^\d{8}-\d{6}$' | Sort-Object Name -Descending | Select-Object -Skip 29 | ForEach-Object { [IO.Directory]::Delete("\\?\$($_.FullName)", $true) }
        if (Test-Path -LiteralPath "$root\target") { & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$root\scripts\prune_target.ps1" -Apply -Quiet | Out-Host }
        $end = Invoke-Gates $out @()
        . "$root\scripts\lib\nightly.ps1"
        $zip = Get-ViewerZip $out $day
        $release = Invoke-ViewerRelease $end.Passed $day $main $root $out $zip 'gh'
        Write-Host $release.Line
        $report = "$($release.Line)`n`n" + [IO.File]::ReadAllText("$out\report.md")
        [IO.File]::WriteAllText("$out\report.md", $report)
        if ('viewer-package' -in $end.Passed) {
            Get-ChildItem -LiteralPath $nightly -Directory | Where-Object { $_.Name -match '^\d{8}-\d{6}$' -and $_.FullName -ne $out } |
                ForEach-Object { Get-ChildItem -LiteralPath $_.FullName -File -Filter 'SCViewer-nightly-*-win64.zip' } |
                ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force -ErrorAction Continue }
        }
        if ($passed -and $passed -ne $main) { $report += "`n### On main since every gate passed`n`n$((Invoke-Git $root 'log', '-50', '--format=- %h %s', "$passed..$main") -join "`n")`n" }
        if ($end.Good) { [IO.File]::WriteAllText("$nightly\passed", $main) } else { $report = "$(Get-Triage $out $passed)`n`n---`n$report" }
        $exit = [int](-not ((Set-Card "Nightly gates: $($end.Verdict) on $day ($($main.Substring(0, 8)))" $report) -and $end.Good -and -not $release.Failed))
    }
}
catch {
    if ($Here) { throw }
    Write-Host "NIGHTLY not run: $_"
    $null = Set-Card "Nightly gates: not run on $day" "$_`n`nEvery gate last passed on: $(if ($passed) { $passed } else { 'no commit yet' })."
}
finally { $lock.Dispose(); if ($Night -and -not $Updated) { try { $null = Stop-Transcript } catch { } } }
exit $exit
