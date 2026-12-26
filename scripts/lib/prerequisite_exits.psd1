# The prerequisite exits scripts/ue_tests.ps1 knows (AGENTS.md "Testing: the fast loop"): lines an editor log prints
# when a test returned early, or left a check out, because something it needs was not supplied ("<TAG> ... skipped",
# "Supply -<switch>", and the untagged lines scripts/lib/editor.ps1 lists). Such a test passed without checking; the
# run's verdict names each one with the command that does check it.
#
# One entry per message, first match wins. Match is a regular expression on the WHOLE message (case-sensitive,
# anchored at both ends, the variable parts in their producer's form), so that another early exit under a known tag
# is unknown until it is entered here.
#   Kind = 'gate'  a test exited early. Test is the automation test, Gate says what the real check needs, and Run is
#                  the command that makes it: a PowerShell command line for the repository root, as it stands (a
#                  <placeholder> is inside quotes, or after `--%`, which hands the rest to the program untouched).
#   Kind = 'log'   an ordinary log line that happens to say "skipped": not a test exit, not counted.
# A message no entry matches FAILS the run: a new early exit is added here, with its gate, in the PR that adds it.
#
# Run commands that go through scripts/ue_tests.ps1 pass -RequireWitness: the named test passes when its
# prerequisite is missing again, and that switch turns such an exit into a failure. The other scripts named here
# fail by themselves when their test does not produce its witness.
# In a Run, {editor} is the engine fork's UnrealEditor-Cmd.exe and {project} the game's .uproject, both absolute
# (Get-PrerequisiteExits fills them in): the editor resolves a relative project against its own directory.
# The writer the tests open is <repository>/target/debug/scviewer.exe, whatever CARGO_TARGET_DIR says: hence
# `--target-dir target`.
@{
    Entries = @(
        @{ Match = '^UCCONTACT skipped: start the editor with -Scenario=c2_hangar -UCContactRules=<rules\.json> -UCContactOut=<unreal\.json> .*$'; Kind = 'gate'; Test = 'UnrealCitizen.Contact.Gate'
           Gate = 'the contact gate, on the prepared scenario (it fails unless this run''s Unreal outcomes are written and compared); the clearance placements add -Scenario phase1_clearance -Vehicle <record> -Environment <i>'
           Run = '& scripts/contact_gate.ps1 -Scenario c2_hangar' }
        @{ Match = '^UCGRANT_GATE scenario skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy$'; Kind = 'gate'; Test = 'UnrealCitizen.Grants.PIE.Scenario'
           Gate = 'the scenario races, on the prepared c2_hangar with the legacy session fixture (WP-F9 2.2: a bundle scenario otherwise opens a strict session), with golem_showcase prepared too (the test also retrieves a Golem from the Garage, which lists prepared ships only)'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Grants.PIE.Scenario -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCGRANT_GATE scenario skipped: DRAK_Golem has no prepared level in today''s stamp format \(prepare golem_showcase\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Grants.PIE.Scenario'
           Gate = 'the Golem prepared first (this command, from the repository root: the archive cache follows the working directory), then the scenario races: & scripts/ue_tests.ps1 -Filter UnrealCitizen.Grants.PIE.Scenario -RequireWitness -Extra ''-Scenario=c2_hangar -UCSessionMode=Legacy'''
           Run = '& "{editor}" --% "{project}" -run=SCPrepare -Scenario=golem_showcase -AllowCommandletRendering -unattended' }
        # A part left out: the races for the seat, the pad and the ship itself need no prepared ship.
        @{ Match = '^UCGRANT_GATE the Garage rows skipped: CRUS_Starlifter_C2 has no prepared level in today''s stamp format \(prepare c2_hangar\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Grants.PIE.Authority'
           Gate = 'the C2 prepared first (this command, from the repository root: the archive cache follows the working directory), then the test: & scripts/ue_tests.ps1 -Filter UnrealCitizen.Grants.PIE.Authority -RequireWitness'
           Run = '& "{editor}" --% "{project}" -run=SCPrepare -Scenario=c2_hangar -AllowCommandletRendering -unattended' }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=phase1_route$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.Placed'
           Gate = 'the PIE identity gates (WP-F9 9) on the prepared phase1_route: its strict bundle session, Golems placed by the RPC path with actors from the prepared level (every UnrealCitizen.Sim.Identity.PIE test that needs the route prints this line). The run names the route''s PIE tests one by one: the c2_hangar ones (LiftControls, SeatedLeaving) exit under the route by design and are witnessed by their own entries'' runs'
           Run = "& scripts/ue_tests.ps1 -Filter 'UnrealCitizen.Sim.Identity.PIE.AbandonInBatch+UnrealCitizen.Sim.Identity.PIE.AdmissionErrorNotTerminal+UnrealCitizen.Sim.Identity.PIE.AdmittedUseKept+UnrealCitizen.Sim.Identity.PIE.AuditTerminal+UnrealCitizen.Sim.Identity.PIE.BusyReadNoFence+UnrealCitizen.Sim.Identity.PIE.CancelledPoisonedClose+UnrealCitizen.Sim.Identity.PIE.CloseAnswersOnce+UnrealCitizen.Sim.Identity.PIE.CloseDuringDelivery+UnrealCitizen.Sim.Identity.PIE.CloseFromQueuedUse+UnrealCitizen.Sim.Identity.PIE.ClosedBeforeDelivery+UnrealCitizen.Sim.Identity.PIE.DebugWhileFailing+UnrealCitizen.Sim.Identity.PIE.DeferredReleaseHandle+UnrealCitizen.Sim.Identity.PIE.DeniedDestroy+UnrealCitizen.Sim.Identity.PIE.Despawn+UnrealCitizen.Sim.Identity.PIE.DestroyHookSnapshot+UnrealCitizen.Sim.Identity.PIE.DoorFences+UnrealCitizen.Sim.Identity.PIE.DriverGate+UnrealCitizen.Sim.Identity.PIE.EntriesFromHook+UnrealCitizen.Sim.Identity.PIE.EntriesFromSubscriber+UnrealCitizen.Sim.Identity.PIE.FailClosedInvariant+UnrealCitizen.Sim.Identity.PIE.FailClosedRead+UnrealCitizen.Sim.Identity.PIE.FailClosedSubmit+UnrealCitizen.Sim.Identity.PIE.FailNotPostponed+UnrealCitizen.Sim.Identity.PIE.Failed+UnrealCitizen.Sim.Identity.PIE.GatedRefusedLocally+UnrealCitizen.Sim.Identity.PIE.GatedReplyLocal+UnrealCitizen.Sim.Identity.PIE.GrantReceipt+UnrealCitizen.Sim.Identity.PIE.GrantReplyHistory+UnrealCitizen.Sim.Identity.PIE.Leaving+UnrealCitizen.Sim.Identity.PIE.LedgerStopsOnFailure+UnrealCitizen.Sim.Identity.PIE.LostReceipts+UnrealCitizen.Sim.Identity.PIE.MembersReadTerminal+UnrealCitizen.Sim.Identity.PIE.NestedLifecycleRefused+UnrealCitizen.Sim.Identity.PIE.NoWriteBack+UnrealCitizen.Sim.Identity.PIE.PendingFailEpoch+UnrealCitizen.Sim.Identity.PIE.PlaceTerminalSubmit+UnrealCitizen.Sim.Identity.PIE.Placed+UnrealCitizen.Sim.Identity.PIE.PresentedValue+UnrealCitizen.Sim.Identity.PIE.PublicationSubscriber+UnrealCitizen.Sim.Identity.PIE.RawShipBusyRead+UnrealCitizen.Sim.Identity.PIE.RawShipClaim+UnrealCitizen.Sim.Identity.PIE.RawShipQueuedGate+UnrealCitizen.Sim.Identity.PIE.RawShipSecondOccupancy+UnrealCitizen.Sim.Identity.PIE.Recreation+UnrealCitizen.Sim.Identity.PIE.Redraw+UnrealCitizen.Sim.Identity.PIE.RegistrationAtClose+UnrealCitizen.Sim.Identity.PIE.ReleaserEpoch+UnrealCitizen.Sim.Identity.PIE.ReleaserOwnEpoch+UnrealCitizen.Sim.Identity.PIE.Restart+UnrealCitizen.Sim.Identity.PIE.RestartFromCloseCallback+UnrealCitizen.Sim.Identity.PIE.RestartFromTeardownLoss+UnrealCitizen.Sim.Identity.PIE.RestartRefused+UnrealCitizen.Sim.Identity.PIE.RpcGrantSettles+UnrealCitizen.Sim.Identity.PIE.RpcSimWaitSettles+UnrealCitizen.Sim.Identity.PIE.ScenarioFails+UnrealCitizen.Sim.Identity.PIE.ScenarioTimeout+UnrealCitizen.Sim.Identity.PIE.ShipRows+UnrealCitizen.Sim.Identity.PIE.ShutdownDelivery+UnrealCitizen.Sim.Identity.PIE.ShutdownForeignFail+UnrealCitizen.Sim.Identity.PIE.SimWaitPins+UnrealCitizen.Sim.Identity.PIE.SubscriberState+UnrealCitizen.Sim.Identity.PIE.TeardownWhileFailing+UnrealCitizen.Sim.Identity.PIE.TerminalRelease+UnrealCitizen.Sim.Identity.PIE.TerminalStopsWork+UnrealCitizen.Sim.Identity.PIE.VehicleOrdinal+UnrealCitizen.Sim.Identity.PIE.VehiclesChangedReentry+UnrealCitizen.Sim.Identity.PIE.ViewWhileFailing+UnrealCitizen.Sim.Identity.PIE.ViewerNotifications+UnrealCitizen.Sim.Identity.PIE.WaitPinLifetime' -RequireWitness -TimeoutMin 300 -Extra '-Scenario=phase1_route'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LiftControls'
           Gate = 'the lift controls (WP-F9 5) on a registered C2 in c2_hangar''s strict bundle session: c2_hangar prepared on a head with WP-F7''s landing sections (an older bundle is refused, incompatible)'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LiftControls -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(two clients: dispatch\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.Dispatch'
           Gate = 'per-resource dispatch (WP-F9 5): two PIE clients on c2_hangar''s strict bundle sessions, the scenario''s C2 registered as each world''s environment (no prepared environment has a lift)'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.Dispatch -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(two clients: lift gateway\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LiftGateway'
           Gate = 'lift consequences on a shared gateway door (WP-F9 5): two PIE clients on c2_hangar, the scenario''s C2 registered as each world''s environment, its lift local and its elevator door shared'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LiftGateway -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(the seated teardown\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.SeatedLeaving'
           Gate = 'the seated teardown (WP-F9 review r2 finding 2): the first person in a registered C2''s pilot seat, and a seat claim in flight, at the ship''s teardown, in c2_hangar''s strict bundle session'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.SeatedLeaving -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCSHIP_ROWS skipped: AEGS_Gladius: the writer refuses its vehicle pack: .*$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.ShipRowsGladius'
           Gate = 'the Gladius''s 256-row evidence from its content seats (WP-F9 7.1): the pack writer must accept its vehicle pack (sim-pack AEGS_Gladius; the sim-pack owner''s follow-up). Its own routes never stand in for its content (review r3 #13)'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.ShipRowsGladius -RequireWitness -Extra '-Scenario=phase1_route'" }
        @{ Match = '^UCSHIP_ROWS skipped: (CRUS_Starlifter_C2|DRAK_Golem): the writer refuses its vehicle pack: .*$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.ShipRows'
           Gate = 'the C2''s and the Golem''s 256-row evidence from their content seats (WP-F9 7.1): the pack writer must accept their vehicle packs'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.ShipRows -RequireWitness -Extra '-Scenario=phase1_route'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(legacy session failure\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LegacySessionFailure'
           Gate = 'a scenario on the legacy session fails when that session fails closed (WP-F9 review r5 #8): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LegacySessionFailure -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(legacy replacement refused\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LegacyReplacementRefused'
           Gate = 'a scenario on the legacy session fails when its restart''s replacement does not open (WP-F9 review r6 #11): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LegacyReplacementRefused -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(legacy relock\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LegacyRelockRestart'
           Gate = 'a legacy cargo relock armed before a restart writes nothing through the replacement (WP-F9 review r7 #13): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LegacyRelockRestart -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(door order restart\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.DoorOrderRestart'
           Gate = 'a shared door order queued behind a write is settled, never written through a restart''s replacement (WP-F9 review r7 #12): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.DoorOrderRestart -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(door motion re-entry\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.DoorMotionReentry'
           Gate = 'a door-motion subscriber that restarts leaves no relock of the closed session (WP-F9 review r8 #6): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.DoorMotionReentry -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(lift claim identity\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LiftClaimIdentity'
           Gate = 'an old lift loss ends no later claim (WP-F9 review r8 #8): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LiftClaimIdentity -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(secure pending restart\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.SecurePendingRestart'
           Gate = 'a pending secure lock settles with its session (WP-F9 review r8 #5): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.SecurePendingRestart -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(secure identity\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.SecureIdentity'
           Gate = 'an old secure operation''s waiter clears only its own operation (WP-F9 review r9 #5): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.SecureIdentity -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(terminal close settles\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.TerminalCloseSettles'
           Gate = 'a terminal close with no replacement settles a surviving vehicle''s door waiters (WP-F9 review r10 #3): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.TerminalCloseSettles -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(lift stop refused\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LiftStopRefused'
           Gate = 'a lift call to a stop the lift does not have is refused before any call (WP-F9 review r10 #16): the c2_hangar strict scenario'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LiftStopRefused -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(lift authority expired\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LiftAuthorityExpired'
           Gate = 'a held lift input is applied only on the registrar''s current authority (WP-F9 review r10 #15): the c2_hangar strict scenario'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LiftAuthorityExpired -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(lift gated input\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LiftGatedInput'
           Gate = 'a lift press whose claim the admission gate refuses is reported as refused (WP-F9 review r10 #8): the c2_hangar strict scenario'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LiftGatedInput -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy \(door order no session\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.DoorOrderNoSession'
           Gate = 'a door order made with no session is refused (WP-F9 review r8 #7): the c2_hangar legacy fixture'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.DoorOrderNoSession -RequireWitness -Extra '-Scenario=c2_hangar -UCSessionMode=Legacy'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(pending registration\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.PendingSeat'
           Gate = 'a seat claim on a placed C2 whose registration is held busy is refused, then granted under the handle; the diagnostics name the production keys (WP-F9 review r4 #4, #15), in c2_hangar''s strict bundle session'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.PendingSeat -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(a late claim\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LateClaim'
           Gate = 'a seat claim made after a registered C2''s teardown started is refused, and the teardown completes (WP-F9 review r4 #5), in c2_hangar''s strict bundle session'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LateClaim -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(two clients: world loss\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.WorldLossSession'
           Gate = 'a scenario run that fails on its world''s loss closes its session (WP-F9 review r4 #1): two PIE clients on c2_hangar, the first registers a C2 and opens the map again, the second plays on'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.WorldLossSession -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(two clients: linked cargo\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.LinkedCargo'
           Gate = 'a strict cargo open arms only its own door''s relock, its linked doors are presentation (WP-F9 review r4 #10): the scenario''s C2 registered as the environment, its doors shared'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.LinkedCargo -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar \(two clients: shared door fences\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.SharedDoorFences'
           Gate = 'the fence controls with a second client''s competing writes (WP-F9 5, review r3 #10): two PIE clients on c2_hangar, the scenario''s C2 registered as each world''s environment, its doors shared'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.SharedDoorFences -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCSHIP_ROWS skipped: needs the archive and target/debug/scviewer\.exe$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.ShipRows'
           Gate = 'the 256-row evidence (WP-F9 7.1): the pack writer built where the test opens it, and the archive'
           Run = "cargo build --locked -p scviewer-cli --bin scviewer --target-dir target; & scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.ShipRows -RequireWitness -Extra '-Scenario=phase1_route'" }
        @{ Match = '^UCSHIP_ROWS skipped: needs phase1_route prepared \(its bundle\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Sim.Identity.PIE.ShipRows'
           Gate = 'the 256-row evidence: phase1_route prepared (its bundle is the content the C2''s vehicle pack is merged into)'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Sim.Identity.PIE.ShipRows -RequireWitness -Extra '-Scenario=phase1_route'" }
        @{ Match = '^UCSCENARIO_PIE skipped: start the editor with -Scenario=c2_hangar$'; Kind = 'gate'; Test = 'UnrealCitizen.Scenario.PIE.WorldCleanup'
           Gate = 'two PIE clients on the prepared c2_hangar: one client''s world goes while the other loads; the other keeps its cargo setup and runs with every box from its prepared level'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Scenario.PIE.WorldCleanup -RequireWitness -Extra '-Scenario=c2_hangar'" }
        @{ Match = '^UCRECORDONLY skipped: start the editor with -Scenario=<id> -ScenarioRecordOnly -SCNoArchive$'; Kind = 'gate'; Test = 'UnrealCitizen.Scenario.RecordOnly'
           Gate = 'the record-only startup of each prepared scenario (it fails without the test''s UCRECORDONLY line)'
           Run = '& game/scripts/record_only_startup.ps1' }
        @{ Match = '^UCTERRAIN view skipped: no -UCTerrainView=<png>, or \S+ has no terrain level, or no writer \(.*\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.TerrainView'
           Gate = 'a GPU session (ue_tests.ps1 always passes -nullrhi), on a prepared scenario with a terrain level (phase1_route) and the pack writer built. Both paths are quoted after the "=" (a space would cut the value, and the two views are named from it). It counts only if THIS run wrote both pictures, <abs dir>\terrain-wide.png and <abs dir>\terrain-near.png (remove older ones first), and its log has no "UCTERRAIN view skipped" line and both "UCTERRAIN view wide ... ok=1" and "UCTERRAIN view near ... ok=1" lines naming those two files: the test passes without them when the writer or the prepared terrain is missing. (game/scripts/f10_terrain_checks.ps1 has the refusals.)'
           Run = '& "{editor}" --% "{project}" -ExecCmds="Automation RunTests ^UnrealCitizen.Prepare.TerrainView$" -TestExit="Automation Test Queue Empty" -unattended -nosplash -nopause -nosound -UCTerrainView="<abs dir>\terrain.png" -abslog="<abs dir>\terrain.log"' }
        # The writer path the tests name (Writer()): <repository>/target/debug/scviewer.exe, either separator.
        @{ Match = '^UCTERRAIN basis witness skipped: no \S.*[\\/]target[\\/]debug[\\/]scviewer\.exe$'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.TerrainBasis'
           Gate = 'the pack writer, built where the tests open it, then the test'
           Run = 'cargo build --locked -p scviewer-cli --bin scviewer --target-dir target; & scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.TerrainBasis -RequireWitness' }
        @{ Match = '^UCWITNESS skipped: no -UCWitnessDoor=<placement entity name> for \S+ \(the dedicated witness gate names it\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.Witnesses'
           Gate = 'the witness gate, naming the door placement (phase1_route: HangarDoor_LargeFront-005)'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.Witnesses -RequireWitness -Extra '-UCWitnessDoor=<placement entity name>'" }
        @{ Match = '^UCWITNESS skipped: \S+ has no prepared record with a world, or no \S.*[\\/]target[\\/]debug[\\/]scviewer\.exe \(.*\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.Witnesses'
           Gate = 'the pack writer and the prepared scenario first (this command, from the repository root: the archive cache follows the working directory), then the witness gate: & scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.Witnesses -RequireWitness -Extra ''-UCWitnessDoor=<placement entity name>'''
           Run = 'cargo build --locked -p scviewer-cli --bin scviewer --target-dir target; & "{editor}" --% "{project}" -run=SCPrepare -Scenario=<name> -AllowCommandletRendering -unattended' }
        @{ Match = '^UCDEEP skipped: \S+ not prepared or no \S.*[\\/]target[\\/]debug[\\/]scviewer\.exe \(.*\)$'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.DeepRefusals'
           Gate = 'the deep refusals of a prepared scenario, with the pack writer built (cargo build --locked -p scviewer-cli --bin scviewer --target-dir target; prep as for the Witnesses gate)'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.DeepRefusals -RequireWitness -Extra '-UCDeepScenario=<name>'" }
        @{ Match = '^UCDEEP the vehicle-change input-identity case skipped: no packs in \S.*[\\/]out[\\/]f10pr2[\\/]vehicle-change$'; Kind = 'gate'; Test = 'UnrealCitizen.Prepare.DeepRefusals'
           Gate = 'the deep refusals on phase1_route (prepared, with its terrain level: the case is inside the terrain block, which another scenario passes by without a word), with the changed-vehicle bundle in out/f10pr2/vehicle-change (written from phase1_route by the ignored Rust test phase1_bundle_with_a_vehicle_section_changed). -RequireLine makes this run fail unless its own log has the case''s result line'
           Run = "& scripts/ue_tests.ps1 -Filter UnrealCitizen.Prepare.DeepRefusals -RequireWitness -RequireLine 'UCDEEP vehicle change: bundle ' -Extra '-UCDeepScenario=phase1_route'" }
        @{ Match = '^Supply -SCGangwayPackage=<export root> for the package-level ground-contact test$'; Kind = 'gate'; Test = 'SCBridge.Gangway.PackageContact'
           Gate = 'the test on an exported ship package'
           Run = "& scripts/ue_tests.ps1 -Filter SCBridge.Gangway.PackageContact -RequireWitness -ExtraArgs @('-SCGangwayPackage=<export root>')" }
        @{ Match = '^PACKAGE_RULES skipped: no -SCPackage export root$'; Kind = 'gate'; Test = 'SCBridge.Materials.PackageRules'
           Gate = 'the test on an exported package (a missing directory skips again: -RequireWitness fails that)'
           Run = "& scripts/ue_tests.ps1 -Filter SCBridge.Materials.PackageRules -RequireWitness -ExtraArgs @('-SCPackage=<export root>')" }
        @{ Match = '^VIEWER_OWNERSHIP skipped: a viewer is running in this process; the ownership sequence needs none$'; Kind = 'gate'; Test = 'SCBridge.Automation.CommandOwnership'
           Gate = 'the test alone, with no viewer running in the process'
           Run = '& scripts/ue_tests.ps1 -Filter SCBridge.Automation.CommandOwnership -RequireWitness' }
        # A partial skip (SCRpcServerTests.cpp): the listener's loopback-only bind was probed from no other address.
        @{ Match = '^no IPv4 adapter address besides loopback: the bind address was not probed from outside$'; Kind = 'gate'; Test = 'SCBridge.Rpc.Server'
           Gate = 'the test on a machine with a non-loopback IPv4 adapter address up (a connected network adapter): without one the bind restriction is not exercised'
           Run = '& scripts/ue_tests.ps1 -Filter SCBridge.Rpc.Server -RequireWitness' }
        # Ordinary log lines, not test exits.
        # SCBridge.Look.QualityCapAtEpic calls ApplyMaxQuality() without ray tracing on purpose and then checks both
        # quality levels (SCQualityCapTests.cpp): this line is that call's expected output, an exercised assertion.
        @{ Match = '^LOOK max_quality skipped: no hardware ray tracing$'; Kind = 'log' }
        # A vehicle not at rest is not saved, by design.
        @{ Match = '^LIFT_SAVE skipped: the vehicle is not at rest \(a lift moving, or a clip playing\); its lifts are not saved$'; Kind = 'log' }
        # Cargo discovery: a container without a grid.
        @{ Match = '^CARGO_GRID skipped entity=\S* port=\S* type=\S* reason=".*"$'; Kind = 'log' }
        # An importer count.
        @{ Match = '^EFFECT_ONLY_PLACEMENTS skipped=\d+$'; Kind = 'log' }
        # Logged as an Error: the run fails on it by itself.
        @{ Match = '^AUTOMATION skipped \S+: this build has no archive reader and the ship is not prepared$'; Kind = 'log' }
    )
}
