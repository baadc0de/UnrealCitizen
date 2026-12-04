# The prerequisite exits scripts/ue_tests.ps1 knows (AGENTS.md "Testing: the fast loop"): lines an editor log prints
# when a test returned early because something it needs was not supplied ("<TAG> ... skipped", "Supply -<switch>").
# Such a test passed without checking; the run's verdict names each one with the command that does check it.
#
# One entry per message, first match wins. Match is a regular expression on the message (case-sensitive), anchored
# to that message's fixed text so that a new early exit under a known tag is unknown until it is entered here.
#   Kind = 'gate'  a test exited early; Gate is the command that runs it for real, Test the automation test.
#   Kind = 'log'   an ordinary log line that happens to say "skipped": not a test exit, not counted.
# A message no entry matches FAILS the run: a new early exit is added here, with its gate, in the PR that adds it.
# In a Gate, {editor} is the engine fork's UnrealEditor-Cmd.exe and {project} the game's .uproject, both absolute
# (Get-PrerequisiteExits fills them in): the editor resolves a relative project against its own directory.
@{
    Entries = @(
        @{ Match = '^UCCONTACT skipped: start the editor with -Scenario=c2_hangar -UCContactRules='; Kind = 'gate'; Test = 'UnrealCitizen.Contact.Gate'
           Gate = 'scripts/contact_gate.ps1 -Scenario c2_hangar   (and the clearance placements: -Scenario phase1_clearance -Vehicle <record> -Environment <i>)' }
        @{ Match = '^UCGRANT_GATE scenario skipped: start the editor with -Scenario=c2_hangar'; Kind = 'gate'; Test = 'UnrealCitizen.Grants.PIE.Scenario'
           Gate = 'game/scripts/sim-tests.ps1 -Runs 1 -Filter UnrealCitizen.Grants.PIE.Scenario -Extra -Scenario=c2_hangar' }
        @{ Match = '^UCRECORDONLY skipped: start the editor with -Scenario=<id> -ScenarioRecordOnly -SCNoArchive'; Kind = 'gate'; Test = 'UnrealCitizen.Scenario.RecordOnly'
           Gate = 'game/scripts/record_only_startup.ps1' }
        @{ Match = '^UCTERRAIN view skipped: no -UCTerrainView=<png>, or \S+ has no terrain level, or no writer '; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.TerrainView'
           Gate = 'a GPU session (ue_tests.ps1 always passes -nullrhi), on a prepared scenario with a terrain level (phase1_route) and the pack writer built: "{editor}" "{project}" -ExecCmds="Automation RunTests UnrealCitizen.Prepare.TerrainView" -TestExit="Automation Test Queue Empty" -unattended -nosplash -nopause -nosound -UCTerrainView=<abs png> [-UCTerrainViewScenario=<id>] -abslog=<abs log>   It counts only if that log has no "UCTERRAIN view skipped" and both "UCTERRAIN view <name> ... ok=1" lines of this run (the test passes without them when the writer or the prepared terrain is missing); game/scripts/f10_terrain_checks.ps1 for the refusals' }
        # The writer path the test names (SCPrepareTerrainTests.cpp Writer()): <repository>/target/debug/scviewer.exe.
        @{ Match = '^UCTERRAIN basis witness skipped: no \S.*[\\/]target[\\/]debug[\\/]scviewer\.exe$'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.TerrainBasis'
           Gate = 'build the pack writer (cargo build -p scviewer-cli --bin scviewer), then scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare' }
        @{ Match = '^UCWITNESS skipped: no -UCWitnessDoor=<placement entity name> for \S+ \(the dedicated witness gate names it\)'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.Witnesses'
           Gate = "scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.Witnesses -Extra '-UCWitnessDoor=<placement entity name>'   (phase1_route: HangarDoor_LargeFront-005)" }
        @{ Match = '^UCWITNESS skipped: \S+ has no prepared record with a world, or no '; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.Witnesses'
           Gate = 'build the pack writer (cargo build --locked -p scviewer-cli --bin scviewer) and prepare the scenario, from the repository root: "{editor}" "{project}" -run=SCPrepare -Scenario=<name> -AllowCommandletRendering -unattended   then the Witnesses gate (scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.Witnesses -Extra ''-UCWitnessDoor=<placement entity name>'')' }
        @{ Match = '^UCDEEP skipped: \S+ not prepared or no '; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.DeepRefusals'
           Gate = "prepare the scenario and build the pack writer, then scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.DeepRefusals -Extra '-UCDeepScenario=<name>'" }
        @{ Match = '^UCDEEP the vehicle-change input-identity case skipped: no packs in '; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.DeepRefusals'
           Gate = "prepare the scenario and build the pack writer, then scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.DeepRefusals -Extra '-UCDeepScenario=<name>'" }
        @{ Match = '^Supply -SCGangwayPackage=<export root> for the package-level ground-contact test'; Kind = 'gate'; Test = 'SCBridge.Gangway.PackageContact'
           Gate = "scripts/ue_tests.ps1 -Filter SCBridge.Gangway.PackageContact -ExtraArgs @('-SCGangwayPackage=<export root>')" }
        @{ Match = '^PACKAGE_RULES skipped: no -SCPackage export root'; Kind = 'gate'; Test = 'SCBridge.Materials.PackageRules'
           Gate = "scripts/ue_tests.ps1 -Filter SCBridge.Materials.PackageRules -ExtraArgs @('-SCPackage=<export root>')" }
        @{ Match = '^VIEWER_OWNERSHIP skipped: a viewer is running in this process; the ownership sequence needs none'; Kind = 'gate'; Test = 'SCBridge.Automation.CommandOwnership'
           Gate = 'scripts/ue_tests.ps1 -Filter SCBridge.Automation.CommandOwnership   (alone: no viewer running in the process)' }
        # Ordinary log lines, not test exits.
        # SCBridge.Look.QualityCapAtEpic calls ApplyMaxQuality() without ray tracing on purpose and then checks both
        # quality levels (SCQualityCapTests.cpp): this line is that call's expected output, an exercised assertion.
        @{ Match = '^LOOK max_quality skipped: no hardware ray tracing$'; Kind = 'log' }
        @{ Match = '^LIFT_SAVE skipped: the vehicle is not at rest '; Kind = 'log' }                # a vehicle not at rest is not saved, by design
        @{ Match = '^CARGO_GRID skipped entity='; Kind = 'log' }       # cargo discovery: a container without a grid
        @{ Match = '^EFFECT_ONLY_PLACEMENTS skipped='; Kind = 'log' }  # importer count
        @{ Match = '^AUTOMATION skipped \S+: this build has no archive reader and the ship is not prepared'; Kind = 'log' }              # logged as an Error: the run fails on it by itself
    )
}
