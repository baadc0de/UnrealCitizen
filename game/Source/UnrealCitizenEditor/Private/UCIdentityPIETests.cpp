// WP-F9 PR 1 (§9 "Game automation"): the identity gates on the real phase1_route bundle in PIE (start the editor with
// -Scenario=phase1_route; skipped otherwise). The Golems are created by the RPC path (PlaceShipTyped: the content
// queries, the caller's pose, an Unreal actor from the prepared level) in Green Glade's exterior frame at test poses.
//   UnrealCitizen.Sim.Identity.PIE.Placed        matched APPLIED, stamped (id, 1), the actor's rows from the production
//                                                 builder, registered, its pilot seat claimed through the arbiter,
//                                                 UC_PILOT applied (UcActuation.pilot)
//   UnrealCitizen.Sim.Identity.PIE.Failed        the actor's load forced to fail after APPLIED: torn down, tombstoned,
//                                                 retired; a create refused (an invalid vehicle ordinal): Failed, nothing
//                                                 destroyed
//   UnrealCitizen.Sim.Identity.PIE.DeniedDestroy a body inside the ship's frame: DENIED; the body leaves: APPLIED
//   UnrealCitizen.Sim.Identity.PIE.LostReceipts  a create APPLIED across a resync stamped; a create DENIED for a live id
//                                                 recovered as denied
//   UnrealCitizen.Sim.Identity.PIE.Recreation    a seat and a door held on (X, 1); teardown; (X, 2) under a larger
//                                                 handle; a delayed seat claim and door write on the old handle denied, a
//                                                 demand and a quantum order with the old pilot epoch and a destroy naming
//                                                 generation 1 STALE; (X, 2)'s pilot seat granted at once
//   UnrealCitizen.Sim.Identity.PIE.NoWriteBack   §5's controls on the real grant path: per-resource dispatch on the
//                                                 environment, the legacy pose producer forced on (refused, the registrar
//                                                 pose and the admitted count unchanged), a strict door whose presentation
//                                                 refuses its granted target (no correction, reported, the registrar keeps
//                                                 the target), the secure order from both starting states (rendered state
//                                                 inverted) and a competing write defeating the observed-epoch lock
//   UnrealCitizen.Sim.Identity.PIE.FailClosed{Invariant,Read,Submit} (any start, the toy included) an invariant raised
//                                                 inside OnPublication, a terminal read, a terminal submit: the session
//                                                 fails closed after the processing returns (review r1 findings 1, 5)
//   UnrealCitizen.Sim.Identity.PIE.Leaving       a held pilot seat and a member aboard: the teardown releases the seat and
//                                                 reframes the member out, one destroy (review r1 finding 2)
//   UnrealCitizen.Sim.Identity.PIE.Restart       a restart removes the old placement's actor (review r1 finding 4)
//   UnrealCitizen.Sim.Identity.PIE.LiftControls  (-Scenario=c2_hangar) a registered C2's held strict lift (its gateway doors
//                                                 opened first, so the carriage travels): its runtime moved by a hook
//                                                 publishes nothing; idle, it stays held (§5 lift controls); the calls are
//                                                 the content's presses (one call mapping), a door-only input writes no
//                                                 call (review r4 #11)
//   UnrealCitizen.Sim.Identity.PIE.DoorFences    review r2 findings 3-5: a lock fenced at epoch zero fails once an open
//                                                 applies; a toggle refused when its snapshot is unavailable; a toggle's
//                                                 write fenced on the snapshot it decided from; secure behind a close locks
//   UnrealCitizen.Sim.Identity.PIE.Redraw        review r2 finding 6: an ad hoc id drawn live is redrawn, the replacement
//                                                 keeps its actor and production rows and is exposed (ReplacementOf)
//   UnrealCitizen.Sim.Identity.PIE.SeatedLeaving (-Scenario=c2_hangar) review r2 finding 2: the first person seated in a
//                                                 registered C2 stands up through its seat runtime before the destroy; a
//                                                 seat claim in flight at teardown is abandoned
//   UnrealCitizen.Sim.Identity.PIE.Dispatch      (-Scenario=c2_hangar, two clients) §5 per-resource dispatch: on one environment
//                                                 actor (the C2 registered as one) a lift call makes no grant request and
//                                                 a two-client race on its door has one winner and two registrar admissions
//   UnrealCitizen.Sim.Identity.PIE.LiftGateway   (-Scenario=c2_hangar, two clients) §5 lift consequences stay local: a blocked
//                                                 leg's retry and an arrival's emitted interaction write nothing to the
//                                                 shared gateway door; each client's admissions are its press alone
//   UnrealCitizen.Sim.Identity.PIE.PresentedValue §5: a grant value derived from presentation (a test-only constructor): the
//                                                 audit names its producer, the registrar differs from a control Golem's
//   UnrealCitizen.Sim.Identity.PIE.TerminalRelease review r3 #1: a teardown's release answered UC_POISONED inside the
//                                                 ledger: the close deferred until it returns; the scenario fails with it
//   UnrealCitizen.Sim.Identity.PIE.ReleaserEpoch review r3 #3: an old session's cleanup handle refused after a restart
//   UnrealCitizen.Sim.Identity.PIE.ScenarioTimeout review r3 #8: a load timeout cancels the bundle open in flight
//   UnrealCitizen.Sim.Identity.PIE.ScenarioFails review r3 #8: an invariant fails the running scenario; a restart opens
//   UnrealCitizen.Sim.Identity.PIE.DriverGate    review r3 #12: the scheduling driver refused on a strict bundle session
//   UnrealCitizen.Sim.Identity.PIE.SharedDoorFences (-Scenario=c2_hangar, two clients) review r3 #10, #4: the toggle,
//                                                 secure and cargo-relock fences against the second client's writes on a
//                                                 shared door; a real cargo open with its playback refused arms the relock;
//                                                 a superseding write consumes it, the competing reopen wins, a close
//                                                 satisfied by another's write does not lock (review r4 #9)
//   UnrealCitizen.Sim.Identity.PIE.RestartRefused review r4 #2: a restart's replacement bundle refused (on arrival, or at
//                                                 once after the old session closed) fails the scenario that owns it
//   UnrealCitizen.Sim.Identity.PIE.PendingFailEpoch review r4 #7, #8: a failure deferred inside the ledger, then a restart:
//                                                 discarded with the closed session; the replacement stays open; the old
//                                                 session's held seat reported lost once
//   UnrealCitizen.Sim.Identity.PIE.Despawn       review r4 #3: a placement's actor removed by /ship/despawn or a viewer reset
//                                                 is its teardown: Gone, the id placed again (generation 2)
//   UnrealCitizen.Sim.Identity.PIE.PendingSeat   (-Scenario=c2_hangar) review r4 #4, #15: a seat claim refused while the
//                                                 C2's registration is held busy, granted under the handle once registered;
//                                                 the focused seat and the diagnostics name the production keys
//   UnrealCitizen.Sim.Identity.PIE.LateClaim     (-Scenario=c2_hangar) review r4 #5: a seat claim made after the teardown
//                                                 started is refused; the teardown completes
//   UnrealCitizen.Sim.Identity.PIE.WorldLossSession (-Scenario=c2_hangar, two clients) review r4 #1: a run failing on its
//                                                 world's loss closes its session (the C2's handle retired for the other
//                                                 client, the instance back on the legacy session)
//   UnrealCitizen.Sim.Identity.PIE.LinkedCargo  (-Scenario=c2_hangar, two clients) review r4 #10: a strict cargo open arms
//                                                 only its own door's relock; its linked doors are presentation
//   UnrealCitizen.Sim.Identity.PIE.ShipRowsGladius the Gladius's rows from content: an outstanding gate while the writer
//                                                 refuses its vehicle pack (review r3 #13)
//   UnrealCitizen.Sim.Identity.PIE.ShipRows      the 256-row evidence (§7.1): the C2 and the Golem from their prepared
//                                                 levels and the Gladius by the ad hoc spawn path; the content seats from
//                                                 one bundle (the route's, with the C2's and the Gladius's vehicle packs
//                                                 the writer makes, merged by sim-pack-merge); the rows from the
//                                                 production builder, their length and per-kind totals, each <= 256. A
//                                                 ship the writer refuses is reported, its rows built from its routes'
//                                                 poses (no content join)
//   Review r6 (route): RestartFromCloseCallback, RestartFromTeardownLoss, PublicationSubscriber, CloseFromQueuedUse,
//                                                 AbandonInBatch, ClosedBeforeDelivery (callbacks delivered at the one delivery point, outside every
//                                                 lifecycle operation; a restart or abandon from one), TerminalStopsWork (#5),
//                                                 RawShipBusyRead (#6), RawShipSecondOccupancy (#7), RawShipQueuedGate (#8),
//                                                 RpcGrantSettles, RpcSimWaitSettles (#10), VehicleOrdinal (#13),
//                                                 NestedLifecycleRefused (a lifecycle request inside an operation refused);
//                                                 (legacy fixture) LegacyReplacementRefused (#11)
//   Review r7 (route): ShutdownDelivery (#1, #2), ViewerNotifications (#4), DestroyHookSnapshot (#5), FailNotPostponed (#7),
//                                                 DeferredReleaseHandle (#9), ReleaserOwnEpoch (#10),
//                                                 LedgerStopsOnFailure (#11), DoorOrderRestart (#12), SimWaitPins (#14),
//                                                 GrantReplyHistory (#15); (legacy fixture) LegacyRelockRestart (#13)
//   Review r8 (route): NestedLifecycleRefused, VehiclesChangedReentry (#1), SubscriberState (#12), TeardownWhileFailing (#11);
//                                                 (legacy fixture) DoorMotionReentry (#6), LiftClaimIdentity (#8),
//                                                 SecurePendingRestart (#5), DoorOrderNoSession (#7)
//   Review r9 (route): EntriesFromSubscriber, EntriesFromHook (S1: every lifecycle entry refused to a subscriber and a hook),
//                                                 GrantReceipt (#12), AdmittedUseKept (#13), MembersReadTerminal (#14),
//                                                 PlaceTerminalSubmit (#15), ViewWhileFailing (#16), WaitPinLifetime (#17),
//                                                 GatedRefusedLocally (#18); (legacy fixture) SecureIdentity (#5)
//   Review r10 (route): ShutdownForeignFail (#2), RegistrationAtClose (#5), AdmissionErrorNotTerminal (#7), GatedReplyLocal (#8),
//                                                 BusyReadNoFence (#9), DebugWhileFailing (#10), AuditTerminal (#11); (legacy fixture)
//                                                 TerminalCloseSettles (#3); (c2_hangar) LiftStopRefused (#16), LiftAuthorityExpired (#15),
//                                                 LiftGatedInput (#8)
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "UCSimTestAccess.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SCFirstPersonCharacter.h"
#include "SCGrants.h"
#include "SCLift.h"
#include "SCRpcExtension.h"
#include "SCRpcSubsystem.h"
#include "IPAddress.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "SCShipLinkSubsystem.h"
#include "SCVehicle.h"
#include "SCVehicleInstances.h"
#include "SCViewerSubsystem.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Sim/UCCanon.h"
#include "Sim/UCGrantSubsystem.h"
#include "Sim/UCShipRows.h"
#include "Sim/UCSimSubsystem.h"
#include "Tests/AutomationEditorCommon.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UCScenarioSubsystem.h"
#include "UCSettings.h"

using namespace UCSimTest; // review r10 #1: the tests' access to the ledger, the session and the lane queue

// Review r10 #1 (I1): the bypasses that no longer compile, checked here (this file is no friend of the entry's key): no entry
// from a bare (subsystem, name), none copied or moved, no key made outside its owners, and read-only views of the ledger,
// the session and the lane queue.
static_assert(!std::is_constructible_v<UUCSimSubsystem::FLifecycleEntry, UUCSimSubsystem&, const TCHAR*>, "an entry needs its owner's key");
static_assert(!std::is_copy_constructible_v<UUCSimSubsystem::FLifecycleEntry> && !std::is_move_constructible_v<UUCSimSubsystem::FLifecycleEntry>,
              "an entry is neither copied nor moved");
static_assert(!std::is_default_constructible_v<UUCSimSubsystem::FLifecycleKey>, "only the named owners make a key");
static_assert(std::is_const_v<std::remove_reference_t<decltype(std::declval<UUCSimSubsystem&>().Identity())>>, "the ledger is read-only outside");
static_assert(std::is_const_v<std::remove_pointer_t<decltype(std::declval<UUCSimSubsystem&>().GetSession())>>, "the session is read-only outside");
static_assert(std::is_const_v<std::remove_reference_t<decltype(std::declval<UUCSimSubsystem&>().Queue())>>, "the lane queue is read-only outside");
// The two bypasses the review named, checked directly: no close or stop through the session view, no teardown through the
// ledger view.
template <typename T> concept CanCloseSession = requires(T& S) { S.Close(); };
template <typename T> concept CanStopSession = requires(T& S) { S.Stop(); };
template <typename T> concept CanTeardown = requires(T& L, FString& E) { L.Teardown(uint64(1), E); };
using FSessionView = std::remove_pointer_t<decltype(std::declval<UUCSimSubsystem&>().GetSession())>;
using FLedgerView = std::remove_reference_t<decltype(std::declval<UUCSimSubsystem&>().Identity())>;
static_assert(CanCloseSession<FUCSimSession> && CanStopSession<FUCSimSession> && CanTeardown<FUCShipIdentity>, "the checks see the members");
static_assert(!CanCloseSession<FSessionView> && !CanStopSession<FSessionView>, "no close or stop through the session view");
static_assert(!CanTeardown<FLedgerView>, "no teardown through the ledger view");
namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* Map = TEXT("/Game/Maps/Viewer");

TArray<UWorld*> PieWorlds()
{
    TArray<UWorld*> Out;
    for (const FWorldContext& C : GEngine->GetWorldContexts())
        if (C.WorldType == EWorldType::PIE && C.World() && C.World()->HasBegunPlay()) Out.Add(C.World());
    return Out;
}
UUCSimSubsystem* SimOf(UWorld* W) { return W && W->GetGameInstance() ? W->GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr; }
UUCGrantSubsystem* GrantsOf(UWorld* W) { return W && W->GetGameInstance() ? W->GetGameInstance()->GetSubsystem<UUCGrantSubsystem>() : nullptr; }
void StartPIE(int32 Clients)
{
    FRequestPlaySessionParams Params;
    Params.WorldType = EPlaySessionWorldType::PlayInEditor;
    Params.SessionDestination = EPlaySessionDestinationType::InProcess;
    ULevelEditorPlaySettings* Settings = NewObject<ULevelEditorPlaySettings>(GetTransientPackage());
    Settings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
    Settings->SetPlayNumberOfClients(Clients);
    Settings->SetRunUnderOneProcess(true);
    Settings->bLaunchSeparateServer = false;
    Params.EditorPlaySettings = Settings;
    GEditor->RequestPlaySession(Params);
}
/** Set when a step timed out: the test's later steps are skipped (they would read what never came), End still runs. */
bool GAborted = false;
void Step(FAutomationTestBase* Test, const FString& What, double TimeoutS, TFunction<bool()> Until, bool bAlways = false)
{
    const TSharedRef<double> Start = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, What, TimeoutS, Until, Start, bAlways]() {
        if (GAborted && !bAlways) return true;
        if (*Start < 0) *Start = FPlatformTime::Seconds();
        if (Until()) return true;
        if (FPlatformTime::Seconds() - *Start > TimeoutS)
        {
            Test->AddError(FString::Printf(TEXT("timed out: %s"), *What));
            GAborted = true;
            return true;
        }
        return false;
    }));
}
void Do(TFunction<void()> F, bool bAlways = false)
{
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([F, bAlways]() {
        if (!GAborted || bAlways) F();
        return true;
    }));
}

/** One PIE client on phase1_route's strict bundle session. */
struct FRun
{
    TWeakObjectPtr<UWorld> W;
    UUCSimSubsystem* Sim() const { return SimOf(W.Get()); }
    UUCGrantSubsystem* G() const { return GrantsOf(W.Get()); }
    TMap<FString, uint64> Tokens;
    TMap<FString, uint64> Values;
    TMap<FString, FSCGrantOutcome> Outcomes;
    TMap<FString, bool> Done;
    uint32 Frame = 0;
};

/** Review r9 (S1): the tests' own top level is an allowed caller of a lifecycle entry, as the RPC routes and the scenario are;
 *  so is a callback standing in for the scenario's session handler. A subscriber that is neither calls the entry bare. */
bool EntryRestart(UUCSimSubsystem* S)
{
    auto Entry = FUCSimLifecycleTestAccess::Entry(*S);
    return S->Restart();
}
void EntryFail(UUCSimSubsystem* S, uint32 Code, const FString& Why)
{
    auto Entry = FUCSimLifecycleTestAccess::Entry(*S);
    S->FailSession(Code, Why);
}
bool NeedsRoute(FAutomationTestBase& T)
{
    if (UUCSettings::Get()->ResolveScenario() == TEXT("phase1_route")) return true;
    T.AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=phase1_route"));
    return false;
}

/** Start PIE on the scenario and wait for its strict bundle session; Frame: Green Glade's exterior (rs_ext_hur-l1). */
void Begin(FAutomationTestBase* T, const TSharedRef<FRun>& R)
{
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(T, TEXT("the strict bundle session open"), 900, [R] {
        const TArray<UWorld*> Worlds = PieWorlds();
        if (Worlds.Num() != 1) return false;
        R->W = Worlds[0];
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->IsBundle() && S->IsStrict() && S->View().Tick > 30;
    });
    // The scenario's own ship and environment loaded (an actor placed while they load waits for them in any case).
    Step(T, TEXT("the scenario running"), 900, [R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running;
    });
    Do([T, R] {
        FUCSimSession* S = SessionOf(R->Sim());
        uint32 N = 0;
        S->ContentCount(UC_CONTENT_ENVIRONMENT, N);
        for (uint32 I = 0; I < N; ++I)
        {
            FString Id;
            UcContentItem It;
            if (S->ContentId(UC_CONTENT_ENVIRONMENT, I, Id) == UC_OK && Id.Contains(TEXT("rs_ext_hur-l1")) && S->ContentItem(UC_CONTENT_ENVIRONMENT, I, It) == UC_OK)
                R->Frame = It.frame;
        }
        T->TestTrue(TEXT("Green Glade's exterior frame"), R->Frame != 0);
        T->AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE session_epoch=%llu actor=%llu frame=%u"), (unsigned long long)R->Sim()->SessionEpoch(),
                                   (unsigned long long)R->Sim()->Actor(), R->Frame));
    });
}
void End(FAutomationTestBase* T)
{
    Do([] { GEditor->RequestEndPlayMap(); }, true);
    // The PIE teardown gate (§9): no attachment, no session, the workers joined, the registrar's token still live.
    Step(
        T, TEXT("PIE ended: registrar users zero, no session, its token live"), 120,
        [] {
            return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 0 && UUCGrantSubsystem::RegistrarUsers() == 0 &&
                   UCSim::ProcessRegistrarToken() != 0;
        },
        true);
}

/** PIE on whatever the editor was started with (the toy's built-in content, or phase1_route's bundle): a session ticking. */
void BeginAny(FAutomationTestBase* T, const TSharedRef<FRun>& R)
{
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(T, TEXT("a session ticking"), 900, [R] {
        const TArray<UWorld*> Worlds = PieWorlds();
        if (Worlds.Num() != 1) return false;
        R->W = Worlds[0];
        UUCSimSubsystem* S = R->Sim();
        const bool bRoute = !UUCSettings::Get()->ResolveScenario().IsEmpty();
        return S && S->HasSession() && S->View().Tick > 30 && (!bRoute || S->IsBundle());
    });
}
/** Under a scenario, its session failing closed fails the scenario too (an error it logs once). */
void ExpectScenarioFailure(FAutomationTestBase& T)
{
    if (!UUCSettings::Get()->ResolveScenario().IsEmpty()) T.AddExpectedError(TEXT("SCENARIO_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
}
/** The instance failed closed: no session, the failure named. */
void ExpectFailedClosed(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& Cause)
{
    Step(T, TEXT("failed closed"), 30, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasFailed() && !S->HasSession();
    });
    Do([T, R, Cause] {
        UUCSimSubsystem* S = R->Sim();
        T->TestTrue(FString::Printf(TEXT("the failure names %s (%s)"), *Cause, S ? *S->FailureReason() : TEXT("-")), S && S->FailureReason().Contains(Cause));
        T->TestTrue(TEXT("a fresh frame latches nothing on the closed session"), S && !S->HasSession());
    });
}

/** Place a Golem with an actor at a test pose (x metres apart); Key names the placement. */
uint64 PlaceGolem(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& Key, int64 XMetres, uint64 RequestedId = 0, bool bFailActor = false,
                  const FString& Vehicle = TEXT("DRAK_Golem"), bool bEntry = true)
{
    // Review r9 (S1): from the tests' top level, as an allowed caller (bEntry); bare from a subscriber or hook.
    TOptional<UUCSimSubsystem::FLifecycleEntry> Entry;
    if (bEntry) FUCSimLifecycleTestAccess::EmplaceEntry(Entry, *R->Sim());
    FUCSimSession* S = SessionOf(R->Sim());
    const TOptional<UCCanon::FCanonContent> V = UCCanon::FContentReader::Vehicle(*S, Vehicle);
    const TOptional<UCCanon::FCanonContent> F = UCCanon::FContentReader::Frame(*S, R->Frame);
    const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetArrayField(TEXT("pos_mm"), {MakeShared<FJsonValueNumber>(double(XMetres * 1000)), MakeShared<FJsonValueNumber>(0.0), MakeShared<FJsonValueNumber>(400000.0)});
    FString Error;
    const TOptional<UCCanon::FCallerPose> Pose = UCCanon::FRpcPoseParser::Parse(Body, Error);
    if (!T->TestTrue(TEXT("the vehicle, frame and pose read"), V && F && Pose)) return 0;
    uint64 Id = 0;
    const uint64 Token = R->Sim()->PlaceShipTyped(*V, *F, *Pose, nullptr, RequestedId, FTransform(FVector(double(XMetres) * 100.0, 20000.0, 50000.0)), bFailActor, Error, Id);
    T->TestTrue(FString::Printf(TEXT("%s placed (%s)"), *Key, *Error), Token != 0);
    R->Tokens.Add(Key, Token);
    R->Values.Add(Key + TEXT(".id"), Id);
    return Token;
}
/** Review r9 (S1): a placement asked for bare (no allowed caller's entry), from a subscriber or a hook: its token (0: refused).
 *  Vehicle: the content's vehicle id (the route's Golem; "0" on the legacy built-in content, whatever its first vehicle is). */
uint64 PlaceBare(const TSharedRef<FRun>& R, int64 XMetres, const TCHAR* Vehicle = TEXT("DRAK_Golem"))
{
    UUCSimSubsystem* Sim = R->Sim();
    FUCSimSession* S = Sim ? SessionOf(Sim) : nullptr;
    if (!S) return 0;
    const TOptional<UCCanon::FCanonContent> V = UCCanon::FContentReader::Vehicle(*S, Vehicle);
    const TOptional<UCCanon::FCanonContent> F = UCCanon::FContentReader::Frame(*S, R->Frame);
    const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetArrayField(TEXT("pos_mm"), {MakeShared<FJsonValueNumber>(double(XMetres * 1000)), MakeShared<FJsonValueNumber>(0.0), MakeShared<FJsonValueNumber>(400000.0)});
    FString Error;
    const TOptional<UCCanon::FCallerPose> Pose = UCCanon::FRpcPoseParser::Parse(Body, Error);
    uint64 Id = 0;
    return V && F && Pose ? Sim->PlaceShipTyped(*V, *F, *Pose, nullptr, 0, {}, false, Error, Id) : 0;
}
const FUCPlacement* P(const TSharedRef<FRun>& R, const FString& Key) { return R->Sim() ? LedgerOf(R->Sim()).Find(R->Tokens.FindRef(Key)) : nullptr; }
bool Is(const TSharedRef<FRun>& R, const FString& Key, EUCPlacementState S) { const FUCPlacement* X = P(R, Key); return X && X->State == S; }
uint32 PilotLocal(const FUCPlacement& X)
{
    for (const UcShipResource& Row : X.Rows)
        if (Row.kind == UC_SHIP_SEAT && Row.pilot) return Row.index;
    return MAX_uint32;
}
/** A nonblocking session call, UC_BUSY waited out for up to a second (a step holds the session). */
uint32 Unbusy(TFunctionRef<uint32()> Call)
{
    uint32 Rc = UC_BUSY;
    for (const double End = FPlatformTime::Seconds() + 1.0; Rc == UC_BUSY && FPlatformTime::Seconds() < End;)
        if ((Rc = Call()) == UC_BUSY) FPlatformProcess::YieldThread();
    return Rc;
}
/** The session's sealed tick (uc_schedule), read directly: the latch's own view stops while its reads are skipped. */
uint64 SealedTick(const TSharedRef<FRun>& R)
{
    UcSchedule Sc = UCSim::Record<UcSchedule>();
    return Unbusy([&] { return SessionOf(R->Sim())->Schedule(Sc); }) == UC_OK ? Sc.sealed_tick : 0;
}
/** Skip the latch's reads from now until the session has sealed more ticks than its publication history holds, so
 *  the next read is a resync (a real bundle's tick rate varies with its step cost: a fixed time is not enough). */
void LoseHistory(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& What)
{
    Do([R] {
        R->Values.Add(TEXT("skip.from"), SealedTick(R));
        R->Sim()->SkipReadsFor(600.0);
    });
    Step(T, What, 120, [R] {
        if (SealedTick(R) < R->Values[TEXT("skip.from")] + UC_HISTORY_CAPACITY + 8) return false;
        R->Sim()->SkipReadsFor(0.0);
        return true;
    });
}
/** The latest publication, read fresh; a step holding the session (UC_BUSY) is waited out for up to a second. */
uint32 ReadNow(const TSharedRef<FRun>& R, FUCSimPublication& Out)
{
    uint32 Rc = UC_BUSY;
    for (const double End = FPlatformTime::Seconds() + 1.0; Rc == UC_BUSY && FPlatformTime::Seconds() < End;)
        if ((Rc = SessionOf(R->Sim())->Read(UCSim::FreshCursor(), Out)) == UC_BUSY) FPlatformProcess::YieldThread();
    return Rc == UC_RESYNC ? UC_OK : Rc;
}
const UcEntityView* Entity(const TSharedRef<FRun>& R, uint64 Id)
{
    static FUCSimPublication Last;
    if (ReadNow(R, Last) != UC_OK) return nullptr;
    return Last.Find(Id);
}
uint64 PublishedPilot(const TSharedRef<FRun>& R, uint64 Ship)
{
    static FUCSimPublication Last;
    if (ReadNow(R, Last) != UC_OK) return MAX_uint64;
    const UcActuation* A = Last.Actuations.FindByPredicate([Ship](const UcActuation& X) { return X.entity == Ship; });
    return A ? A->pilot : MAX_uint64;
}
/** A command of the test transport on Lane; its request id in Values[Key]. */
void Raw(const TSharedRef<FRun>& R, const FString& Key, uint32 Kind, uint64 Lane, uint64 Generation, const UcPayload& Payload, bool bFence = true)
{
    UcCommand C;
    FMemory::Memzero(C);
    C.header.size = sizeof(UcCommand);
    C.header.version = UC_ABI_VERSION;
    C.header.kind = Kind;
    C.header.entity = Lane;
    C.header.generation = Generation;
    C.header.authority_epoch = 1;
    C.header.target_tick = R->Sim()->NextTargetTick() + 2;
    if (bFence)
        if (const UcEntityView* E = Entity(R, Lane))
        {
            C.header.frame = E->frame;
            C.header.frame_epoch = E->membership_epoch;
        }
    C.payload = Payload;
    UcAdmission A;
    // A target the session passed while the frame ran (UC_LATE) is retried a little further ahead, as the queue does.
    for (int32 Try = 0; Try < 4; ++Try)
    {
        Unbusy([&] { return LanesOf(R->Sim()).SubmitRaw(C, A); });
        if (A.code != UC_LATE) break;
        C.header.target_tick = R->Sim()->NextTargetTick() + 4 + 4 * Try;
    }
    R->Values.Add(Key, A.code == UC_ACCEPTED ? C.header.request_id : 0);
    R->Values.Add(Key + TEXT(".code"), A.code);
}
/** The lane's receipt of the raw request Key, once it is there (0 until then). */
uint32 RawOutcome(const TSharedRef<FRun>& R, const FString& Key, uint64 Lane)
{
    UcReceipt Rc;
    return SessionOf(R->Sim())->LaneReceipt(Lane, Rc) == UC_OK && Rc.request_id == R->Values.FindRef(Key) && Rc.request_id ? Rc.code : 0;
}
void Claim(const TSharedRef<FRun>& R, const FString& Key, const FSCGrantKey& K)
{
    R->Done.Add(Key, false);
    R->G()->Claim(K, [R, Key](const FSCGrantOutcome& O) {
        R->Outcomes.Add(Key, O);
        R->Done.Add(Key, true);
    });
}
void Submit(const TSharedRef<FRun>& R, const FString& Key, ESCGrantKind Kind, uint64 Resource, uint32 Op, uint64 Epoch, int64 Value)
{
    R->Done.Add(Key, false);
    R->G()->Submit(Kind, Resource, Op, Epoch, Value, [R, Key](const FSCGrantOutcome& O) {
        R->Outcomes.Add(Key, O);
        R->Done.Add(Key, true);
    });
}
bool Decided(const TSharedRef<FRun>& R, const FString& Key) { return R->Done.FindRef(Key); }
/** A claim whose loss is counted (Values[Key + ".lost"]): the holder's loss callback (review r4 #8). */
void ClaimLost(const TSharedRef<FRun>& R, const FString& Key, const FSCGrantKey& K)
{
    R->Done.Add(Key, false);
    R->Values.Add(Key + TEXT(".lost"), 0);
    R->G()->Claim(
        K,
        [R, Key](const FSCGrantOutcome& O) {
            R->Outcomes.Add(Key, O);
            R->Done.Add(Key, true);
        },
        [R, Key] { ++R->Values.FindOrAdd(Key + TEXT(".lost")); });
}
/** The registrar's view of door Door of A (false: no read or no door state). */
bool DoorBits(const TSharedRef<FRun>& R, const ASCVehicle& A, int32 Door, bool& bOpen, bool& bLocked, uint64* OutEpoch = nullptr)
{
    FSCGrantView V;
    bOpen = bLocked = false;
    if (!R->G()->Read(SCGrants::DoorKey(A, Door), V) || !SCGrants::DecodeDoor(V.Value, bOpen, bLocked)) return false;
    if (OutEpoch) *OutEpoch = V.Epoch;
    return true;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEPlacedTest, "UnrealCitizen.Sim.Identity.PIE.Placed", Flags)
bool FUCIdentityPIEPlacedTest::RunTest(const FString&)
{
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 0); });
    Step(this, TEXT("stamped and registered"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live) || Is(R, TEXT("golem"), EUCPlacementState::Gone); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        if (!TestTrue(TEXT("live"), X && X->State == EUCPlacementState::Live)) return;
        TestEqual(TEXT("stamped (X, 1)"), X->Generation, uint64(1));
        TestTrue(TEXT("a handle"), X->Handle > 0);
        ASCVehicle* A = R->Sim()->PlacementActor(X->Token);
        if (TestNotNull(TEXT("its actor"), A))
        {
            TestEqual(TEXT("the actor carries the incarnation"), A->RegisteredGeneration(), uint64(1));
            TestEqual(TEXT("and its handle"), A->RegisteredHandle(), X->Handle);
            TestFalse(TEXT("a registered ship is not local"), SCGrants::IsLocal(*A));
        }
        const FUCShipRowsReport* Rows = R->Sim()->PlacementRows(X->Token);
        if (TestNotNull(TEXT("the production rows"), Rows))
            AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE golem %s"), *Rows->Summary()));
        const uint32 Local = PilotLocal(*X);
        if (!TestTrue(TEXT("a pilot seat row (the driver route joined on its pose id)"), Local != MAX_uint32)) return;
        Claim(R, TEXT("pilot"), {ESCGrantKind::ShipSeat, (X->Handle << 24) | Local});
    });
    Step(this, TEXT("the pilot claim decided"), 30, [R] { return Decided(R, TEXT("pilot")); });
    Do([this, R] {
        const FSCGrantOutcome& O = R->Outcomes[TEXT("pilot")];
        TestTrue(TEXT("granted"), O.bGranted);
        TestEqual(TEXT("the flight fence names X"), O.FlightShip, P(R, TEXT("golem"))->Id);
        TestEqual(TEXT("flight epoch 1"), O.FlightEpoch, uint64(1));
    });
    Step(this, TEXT("UC_PILOT applied (UcActuation.pilot is the actor)"), 30,
         [R] { return PublishedPilot(R, P(R, TEXT("golem"))->Id) == R->Sim()->Actor(); });
    Do([this, R] {
        FString Why;
        TestTrue(FString::Printf(TEXT("the audit holds (%s)"), *Why), R->Sim()->CheckAudit(Why));
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEFailedTest, "UnrealCitizen.Sim.Identity.PIE.Failed", Flags)
bool FUCIdentityPIEFailedTest::RunTest(const FString&)
{
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        PlaceGolem(this, R, TEXT("forced"), 40, 0, true);
        PlaceGolem(this, R, TEXT("refused"), 80, 0, false, TEXT("99"));
    });
    Step(this, TEXT("both resolved"), 120, [R] {
        return Is(R, TEXT("forced"), EUCPlacementState::Gone) && Is(R, TEXT("refused"), EUCPlacementState::Failed);
    });
    Do([this, R] {
        const FUCPlacement* F = P(R, TEXT("forced"));
        TestTrue(TEXT("forced: torn down after APPLIED (one destroy, retired)"), F->Generation == 1 && F->DestroyAttempts == 1 && F->Handle == 0);
        TestTrue(TEXT("forced: the failure named"), F->Failure.Contains(TEXT("forced")));
        TestNull(TEXT("forced: tombstoned"), Entity(R, F->Id));
        TestNull(TEXT("forced: no actor"), R->Sim()->PlacementActor(F->Token));
        const FUCPlacement* X = P(R, TEXT("refused"));
        TestTrue(TEXT("refused: nothing destroyed"), X->DestroyAttempts == 0 && X->Generation == 0);
        TestEqual(TEXT("refused: the reservation released"), LedgerOf(R->Sim()).Holder(X->Id), uint64(0));
        // Review r4 #14: denied with no live entity at its id (an invalid vehicle ordinal): not §3.1's collision, not drawn again.
        TestEqual(TEXT("refused: not drawn again (the id was not live)"), R->Sim()->ReplacementOf(X->Token), uint64(0));
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDeniedDestroyTest, "UnrealCitizen.Sim.Identity.PIE.DeniedDestroy", Flags)
bool FUCIdentityPIEDeniedDestroyTest::RunTest(const FString&)
{
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        // A member that cannot leave (its reframe not submitted): the destroy is DENIED and waits for the frame to empty.
        LedgerOf(R->Sim()).SkipMembersLeaving(true);
        PlaceGolem(this, R, TEXT("golem"), 120);
    });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        // A body reframed into the ship's own frame (created there by the test transport): a member aboard.
        static FUCSimPublication Pub;
        TestEqual(TEXT("the publication read"), ReadNow(R, Pub), uint32(UC_OK));
        const uint64 Ship = P(R, TEXT("golem"))->Id;
        const UcFrame* Own = Pub.Frames.FindByPredicate([Ship](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == Ship; });
        if (!TestNotNull(TEXT("the ship's frame"), Own)) return;
        UcPayload Body;
        FMemory::Memzero(Body);
        Body.create.kind = UC_KIND_BODY;
        Body.create.frame = Own->frame;
        Raw(R, TEXT("body"), UC_CREATE, 0xB0D1, 0, Body, false);
    });
    Step(this, TEXT("the member aboard"), 30, [R] { return Entity(R, 0xB0D1) != nullptr; });
    Do([this, R] {
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
    });
    Step(this, TEXT("DENIED: waiting for the frame to empty"), 30, [R] { return P(R, TEXT("golem"))->bWaitMembers; });
    Do([R] {
        UcPayload None;
        FMemory::Memzero(None);
        Raw(R, TEXT("body.leaves"), UC_DESTROY, 0xB0D1, Entity(R, 0xB0D1)->generation, None);
    });
    Step(this, TEXT("then APPLIED and Gone, no timer"), 60, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Gone); });
    Do([this, R] { TestEqual(TEXT("two destroys"), P(R, TEXT("golem"))->DestroyAttempts, 2); });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELostReceiptsTest, "UnrealCitizen.Sim.Identity.PIE.LostReceipts", Flags)
bool FUCIdentityPIELostReceiptsTest::RunTest(const FString&)
{
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    // APPLIED, its publication skipped past the history (the latch's reads skipped for three seconds, more than
    // UC_HISTORY_CAPACITY publications at the session's rate): recovered, stamped.
    Do([this, R] {
        R->Values.Add(TEXT("resyncs"), uint64(R->Sim()->Resyncs()));
        PlaceGolem(this, R, TEXT("applied"), 160, 0, false);
    });
    // The reads are skipped from the create's admission (the ledger submits it on a latch), so its receipt is lost.
    Step(this, TEXT("the create admitted"), 30, [R] {
        const FUCPlacement* X = P(R, TEXT("applied"));
        return X && X->bAdmitted;
    });
    LoseHistory(this, R, TEXT("the history passed (the create's receipt)"));
    Step(this, TEXT("recovered and stamped"), 300, [R] { return Is(R, TEXT("applied"), EUCPlacementState::Live); });
    Do([this, R] {
        TestTrue(TEXT("through a resync"), uint64(R->Sim()->Resyncs()) > R->Values[TEXT("resyncs")]);
        TestEqual(TEXT("recovered from the lane"), P(R, TEXT("applied"))->Recoveries, 1);
        // A create DENIED because the id is live (made live outside the reservation by the test transport).
        UcPayload C;
        FMemory::Memzero(C);
        C.create.kind = UC_KIND_SHIP;
        C.create.content = UCCanon::FContentReader::Vehicle(*SessionOf(R->Sim()), TEXT("DRAK_Golem"))->Ordinal();
        C.create.frame = R->Frame;
        C.create.pos_mm[0] = 200000;
        C.create.pos_mm[2] = 400000;
        Raw(R, TEXT("outside"), UC_CREATE, 0x77AA, 0, C, false);
        TestTrue(FString::Printf(TEXT("the outside create admitted (admission %llu)"), R->Values[TEXT("outside.code")]), R->Values[TEXT("outside")] != 0);
    });
    Step(this, TEXT("the outside create decided"), 30, [R] { return RawOutcome(R, TEXT("outside"), 0x77AA) != 0; });
    Do([this, R] {
        TestEqual(TEXT("the outside create APPLIED"), RawOutcome(R, TEXT("outside"), 0x77AA), uint32(UC_APPLIED));
        PlaceGolem(this, R, TEXT("denied"), 200, 0x77AA);
    });
    Step(this, TEXT("the second create admitted"), 30, [R] {
        const FUCPlacement* X = P(R, TEXT("denied"));
        return X && (X->bAdmitted || X->State != EUCPlacementState::Requested);
    });
    LoseHistory(this, R, TEXT("the history passed (the second create's receipt)"));
    Step(this, TEXT("recovered as denied"), 60, [R] { return Is(R, TEXT("denied"), EUCPlacementState::Failed); });
    Do([this, R] {
        TestTrue(TEXT("not taken as success"), P(R, TEXT("denied"))->Generation == 0 && P(R, TEXT("denied"))->Failure.Contains(TEXT("denied")));
        TestEqual(TEXT("no invariant"), LedgerOf(R->Sim()).Invariants(), 0);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERecreationTest, "UnrealCitizen.Sim.Identity.PIE.Recreation", Flags)
bool FUCIdentityPIERecreationTest::RunTest(const FString&)
{
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const uint64 X = 0x5A5A0001;
    Begin(this, R);
    Do([this, R, X] { PlaceGolem(this, R, TEXT("one"), 240, X); });
    Step(this, TEXT("(X, 1) live"), 300, [R] { return Is(R, TEXT("one"), EUCPlacementState::Live); });
    Do([this, R] {
        const FUCPlacement* One = P(R, TEXT("one"));
        R->Values.Add(TEXT("h1"), One->Handle);
        R->Values.Add(TEXT("pilot"), PilotLocal(*One));
        Claim(R, TEXT("seat1"), {ESCGrantKind::ShipSeat, (One->Handle << 24) | PilotLocal(*One)});
        Claim(R, TEXT("door1"), {ESCGrantKind::ShipDoor, (One->Handle << 24) | 0});
    });
    Step(this, TEXT("seat and door held"), 30, [R] { return Decided(R, TEXT("seat1")) && Decided(R, TEXT("door1")); });
    Do([this, R] {
        TestTrue(TEXT("seat held"), R->Outcomes[TEXT("seat1")].bGranted);
        TestTrue(TEXT("door held"), R->Outcomes[TEXT("door1")].bGranted);
        R->Values.Add(TEXT("e1"), R->Outcomes[TEXT("seat1")].FlightEpoch);
    });
    Step(this, TEXT("the pilot applied"), 30, [R, X] { return PublishedPilot(R, X) == R->Sim()->Actor(); });
    Do([this, R] {
        FString Error;
        TestTrue(TEXT("teardown of (X, 1) with the seat and the door held"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("one")], Error));
    });
    Step(this, TEXT("(X, 1) gone"), 120, [R] { return Is(R, TEXT("one"), EUCPlacementState::Gone); });
    Do([this, R, X] { PlaceGolem(this, R, TEXT("two"), 280, X); });
    Step(this, TEXT("(X, 2) live"), 300, [R] { return Is(R, TEXT("two"), EUCPlacementState::Live); });
    Do([this, R, X] {
        const FUCPlacement* Two = P(R, TEXT("two"));
        TestEqual(TEXT("generation 2"), Two->Generation, uint64(2));
        TestTrue(TEXT("a larger handle"), Two->Handle > R->Values[TEXT("h1")]);
        const uint64 H1 = R->Values[TEXT("h1")];
        const uint64 Pilot = R->Values[TEXT("pilot")];
        // Delayed operations of the old incarnation.
        Submit(R, TEXT("old.seat"), ESCGrantKind::ShipSeat, (H1 << 24) | Pilot, UC_CLAIM, 0, 0);
        Submit(R, TEXT("old.door"), ESCGrantKind::ShipDoor, (H1 << 24) | 0, UC_SET, 0, SCGrants::DoorValue(true, false));
        UcPayload D;
        FMemory::Memzero(D);
        D.demand.pilot = R->Sim()->Actor();
        D.demand.flight_epoch = R->Values[TEXT("e1")];
        D.demand.mode = UC_MODE_SCM;
        D.demand.hold_ticks = 30;
        Raw(R, TEXT("old.demand"), UC_DEMAND, X, 2, D, false);
    });
    Step(this, TEXT("the old seat claim and door write decided"), 30, [R] { return Decided(R, TEXT("old.seat")) && Decided(R, TEXT("old.door")); });
    Step(this, TEXT("the old demand decided"), 30, [R, X] { return RawOutcome(R, TEXT("old.demand"), X) != 0; });
    Do([this, R, X] {
        TestFalse(TEXT("the old seat claim denied"), R->Outcomes[TEXT("old.seat")].bGranted);
        TestFalse(TEXT("the old door write denied"), R->Outcomes[TEXT("old.door")].bGranted);
        TestEqual(TEXT("the old pilot epoch's demand STALE"), RawOutcome(R, TEXT("old.demand"), X), uint32(UC_STALE));
        UcPayload Q;
        FMemory::Memzero(Q);
        Q.quantum.pilot = R->Sim()->Actor();
        Q.quantum.flight_epoch = R->Values[TEXT("e1")];
        Q.quantum.action = UC_QT_SPOOL;
        Raw(R, TEXT("old.quantum"), UC_QUANTUM, X, 2, Q, false);
    });
    Step(this, TEXT("the old quantum order decided"), 30, [R, X] { return RawOutcome(R, TEXT("old.quantum"), X) != 0; });
    Do([this, R, X] {
        // A quantum order under a stale pilot fence: refused (STALE or DENIED with its refusal tag), never applied.
        const uint32 Q = RawOutcome(R, TEXT("old.quantum"), X);
        TestTrue(FString::Printf(TEXT("the old quantum order refused (%s)"), UCSim::DispositionName(Q)), Q == UC_STALE || Q == UC_DENIED);
        UcPayload None;
        FMemory::Memzero(None);
        Raw(R, TEXT("old.destroy"), UC_DESTROY, X, 1, None);
    });
    Step(this, TEXT("the destroy naming generation 1 decided"), 30, [R, X] { return RawOutcome(R, TEXT("old.destroy"), X) != 0; });
    Do([this, R, X] {
        TestEqual(TEXT("the destroy naming generation 1 STALE"), RawOutcome(R, TEXT("old.destroy"), X), uint32(UC_STALE));
        const UcEntityView* E = Entity(R, X);
        TestTrue(TEXT("(X, 2) still live"), E && E->generation == 2);
        const FUCPlacement* Two = P(R, TEXT("two"));
        Claim(R, TEXT("seat2"), {ESCGrantKind::ShipSeat, (Two->Handle << 24) | PilotLocal(*Two)});
    });
    Step(this, TEXT("(X, 2)'s seat decided"), 30, [R] { return Decided(R, TEXT("seat2")); });
    Do([this, R] {
        TestTrue(TEXT("(X, 2)'s pilot seat granted at once (the retirement stood the pilot)"), R->Outcomes[TEXT("seat2")].bGranted);
        TestEqual(TEXT("its own flight epoch 1"), R->Outcomes[TEXT("seat2")].FlightEpoch, uint64(1));
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIENoWriteBackTest, "UnrealCitizen.Sim.Identity.PIE.NoWriteBack", Flags)
bool FUCIdentityPIENoWriteBackTest::RunTest(const FString&)
{
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 320); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        if (!TestNotNull(TEXT("the Golem's actor"), A)) return;
        // Per-resource dispatch (finding r5-8): a registered ship's doors and lifts are shared; the environment's lift is
        // the immediate arbiter's and its door the world's.
        TestTrue(TEXT("the registered ship's doors shared"), SCGrants::For(*A, ESCGrantKind::Door).IsShared());
        TestTrue(TEXT("and strict"), A->Doors.IsEmpty() || A->IsStrictDoor(0));
        if (ASCVehicle* Env = USCViewerSubsystem::Get(R->W.Get())->GetEnvironment())
        {
            TestFalse(TEXT("the environment's lift is local"), SCGrants::For(*Env, ESCGrantKind::Lift).IsShared());
            TestTrue(TEXT("the environment's door is shared"), SCGrants::For(*Env, ESCGrantKind::Door).IsShared());
        }
        // The legacy pose producer forced on: the registrar refuses every UC_POSE from a strict actor.
        UcGrantView Pose;
        TestEqual(TEXT("the pose read"), Unbusy([&] { return SessionOf(R->Sim())->GrantRead(UC_POSE, R->Sim()->Actor(), R->Sim()->Actor(), 0, Pose); }), uint32(UC_OK));
        uint64 Commands = 0, Grants = 0;
        TestEqual(TEXT("the counts read"), Unbusy([&] { return SessionOf(R->Sim())->AdmittedCounts(Commands, Grants); }), uint32(UC_OK));
        R->Values.Add(TEXT("pose.x"), uint64(Pose.x_mm));
        R->Values.Add(TEXT("pose.epoch"), Pose.pose_epoch);
        R->Values.Add(TEXT("grants"), Grants);
        // Review r5 #11: the walking sampler itself (SamplePose), never a direct queue call: the first person walking aboard
        // the Golem, moved during each window. First the switch-off window (the control), then the forced one.
        ASCFirstPersonCharacter* Me = USCViewerSubsystem::Get(R->W.Get())->GetFirstPerson();
        if (!TestNotNull(TEXT("the first person"), Me)) return;
        TestTrue(TEXT("explored the Golem"), Me->Explore(A));
        // The sampler paces itself on the registrar's tick as the arbiter last read it: a held grant keeps that read going
        // (its held check), as any client's grants do.
        ClaimLost(R, TEXT("ticker"), {ESCGrantKind::Garage, 0x5EED00A500000031ull});
        GEngine->Exec(R->W.Get(), TEXT("sc.FP.Teleport 300 0 -100"));
        R->Values.Add(TEXT("off.samples"), uint64(R->G()->Counts().PoseSamples));
        R->Values.Add(TEXT("off.invalid"), uint64(R->G()->Counts().Invalid));
        R->Values.Add(TEXT("t0"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    Step(this, TEXT("the switch-off window: a second and a half walking"), 10, [R] { return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t0")] + 1500; });
    Do([this, R] {
        ASCFirstPersonCharacter* Me = USCViewerSubsystem::Get(R->W.Get())->GetFirstPerson();
        TestTrue(TEXT("walking (the sampler samples a walking player only)"), Me && !Me->IsSeatActive());
        TestEqual(TEXT("switch off: the sampler produced nothing"), uint64(R->G()->Counts().PoseSamples), R->Values[TEXT("off.samples")]);
        TestEqual(TEXT("switch off: nothing refused"), uint64(R->G()->Counts().Invalid), R->Values[TEXT("off.invalid")]);
        // The admitted grants before the forced window (the ticker's claim is in by now).
        uint64 Commands = 0, Grants = 0;
        TestEqual(TEXT("the counts read"), Unbusy([&] { return SessionOf(R->Sim())->AdmittedCounts(Commands, Grants); }), uint32(UC_OK));
        R->Values.Add(TEXT("grants"), Grants);
        R->Values.Add(TEXT("samples"), uint64(R->G()->Counts().PoseSamples));
        R->Values.Add(TEXT("invalid"), uint64(R->G()->Counts().Invalid));
        R->Values.Add(TEXT("t0"), uint64(FPlatformTime::Seconds() * 1000.0));
        R->G()->ForcePoseInStrict(true);
        GEngine->Exec(R->W.Get(), TEXT("sc.FP.Teleport 500 0 -100"));
    });
    Step(this, TEXT("the forced window: a second and a half walking"), 10, [R] { return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t0")] + 1500; });
    Do([this, R] {
        R->G()->ForcePoseInStrict(false);
        const uint64 Sampled = uint64(R->G()->Counts().PoseSamples) - R->Values[TEXT("samples")];
        AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE forced_pose sampled=%llu"), Sampled));
        TestTrue(TEXT("forced on: the walking sampler produced samples"), Sampled > 0);
        R->Values.Add(TEXT("sampled"), Sampled);
    });
    // Every sample decided before the counts are compared (the last one may still be in flight).
    Step(this, TEXT("the forced samples decided"), 10, [R] { return R->G()->Outstanding() == 0; });
    Do([this, R] {
        UcGrantView Pose;
        TestEqual(TEXT("the pose read"), Unbusy([&] { return SessionOf(R->Sim())->GrantRead(UC_POSE, R->Sim()->Actor(), R->Sim()->Actor(), 0, Pose); }), uint32(UC_OK));
        uint64 Commands = 0, Grants = 0;
        TestEqual(TEXT("the counts read"), Unbusy([&] { return SessionOf(R->Sim())->AdmittedCounts(Commands, Grants); }), uint32(UC_OK));
        TestEqual(TEXT("the registrar pose unchanged (x_mm)"), uint64(Pose.x_mm), R->Values[TEXT("pose.x")]);
        TestEqual(TEXT("and its epoch"), Pose.pose_epoch, R->Values[TEXT("pose.epoch")]);
        TestEqual(TEXT("no grant admitted"), Grants, R->Values[TEXT("grants")]);
        const uint64 Refused = uint64(R->G()->Counts().Invalid) - R->Values[TEXT("invalid")];
        AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE forced_pose refused=%llu"), Refused));
        TestTrue(TEXT("every sample the sampler produced reached the registrar and was refused"), Refused >= R->Values[TEXT("sampled")] && Refused > 0);
        R->G()->Release({ESCGrantKind::Garage, 0x5EED00A500000031ull});
        // A strict door whose presentation refuses its granted target: no correction, the failure reported.
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        int32 Door = INDEX_NONE;
        for (int32 I = 0; A && I < A->ShipDoors.Num() && Door == INDEX_NONE; ++I)
            if (A->ShipDoors[I].Group == ESCShipDoorGroup::Exterior && A->Doors.IsValidIndex(I) && !A->IsLiftDriven(A->Doors[I].Rig.Get())) Door = I;
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        // Review r5 #11: the door controls need their fixture: the prepared Golem's exterior door.
        if (!TestTrue(TEXT("the Golem's exterior door (the door controls' fixture)"), Door != INDEX_NONE)) return;
        R->Values.Add(TEXT("corrections"), uint64(A->DoorCorrections));
        R->Values.Add(TEXT("failures"), uint64(A->DoorPresentationFailures));
        ASCVehicle::PlayDoorRefuseTestHook = [A, Door](const ASCVehicle& V, int32 I) { return &V == A && I == Door; };
        A->RequestDoorGrant(Door, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("the open decided"), 30, [R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        return !A || int64(R->Values[TEXT("door")]) < 0 || !A->IsDoorGrantPending(int32(R->Values[TEXT("door")]));
    });
    Do([this, R] {
        ASCVehicle::PlayDoorRefuseTestHook = nullptr;
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        const int32 Door = int32(int64(R->Values[TEXT("door")]));
        if (!A || Door < 0) return;
        FSCGrantView V;
        bool bOpen = false, bLocked = false;
        TestTrue(TEXT("the registrar keeps the accepted target (open)"),
                 R->G()->Read(SCGrants::DoorKey(*A, Door), V) && SCGrants::DecodeDoor(V.Value, bOpen, bLocked) && bOpen);
        TestEqual(TEXT("no correction written"), uint64(A->DoorCorrections), R->Values[TEXT("corrections")]);
        TestEqual(TEXT("the presentation failure reported"), uint64(A->DoorPresentationFailures), R->Values[TEXT("failures")] + 1);
        // Secure from "open in the registrar, rendered closed": the close, then the lock at its terminal epoch.
        TestFalse(TEXT("rendered closed"), A->IsDoorOpen(Door));
        A->SecureShip(A->ShipLinkPlayer());
    });
    Step(this, TEXT("secured"), 30, [R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        const int32 Door = int32(int64(R->Values[TEXT("door")]));
        if (!A || Door < 0) return true;
        FSCGrantView V;
        bool bOpen = true, bLocked = false;
        return R->G()->Read(SCGrants::DoorKey(*A, Door), V) && SCGrants::DecodeDoor(V.Value, bOpen, bLocked) && !bOpen && bLocked;
    });
    // The door opened and unlocked again for the toggle control below. (The competing-write controls of secure and the
    // cargo relock run with a second client's write on a shared door: PIE.SharedDoorFences, review r3 #10.)
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        const int32 Door = int32(int64(R->Values[TEXT("door")]));
        if (!A || Door < 0) return;
        A->RequestDoorGrant(Door, ESCShipDoorAction::Unlock, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("opened and unlocked again"), 30, [R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        const int32 Door = int32(int64(R->Values[TEXT("door")]));
        return !A || Door < 0 || !A->IsDoorGrantPending(Door);
    });
    // --- The door controls of §5 the review asked for (the guard each checks is named; the PR body says how each failed
    // first with it broken). The door is open and unlocked in the registrar here.
    auto Golem = [R]() -> ASCVehicle* { return R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]); };
    auto DoorOf = [R]() { return int32(int64(R->Values[TEXT("door")])); };
    auto Settled = [Golem, DoorOf]() {
        ASCVehicle* A = Golem();
        return !A || DoorOf() < 0 || !A->IsDoorGrantPending(DoorOf());
    };
    // (1) A toggle press with the rendered state inverted (guard: the press resolves its action from the registrar's
    // snapshot, ToggleShipDoor): open in the registrar, rendered closed; the press closes it, as it does rendered
    // correctly (the same toggle target as the control).
    Do([this, R, Golem, DoorOf] {
        ASCVehicle* A = Golem();
        const int32 Door = DoorOf();
        if (!A || Door < 0) return;
        bool bOpen = false, bLocked = false;
        TestTrue(TEXT("toggle: open in the registrar"), DoorBits(R, *A, Door, bOpen, bLocked) && bOpen && !bLocked);
        A->PlayDoor(Door, false); // rendered closed (presentation only)
        A->ToggleDoor(Door);
    });
    Step(this, TEXT("the toggle decided"), 30, Settled);
    Do([this, R, Golem, DoorOf] {
        ASCVehicle* A = Golem();
        const int32 Door = DoorOf();
        if (!A || Door < 0) return;
        bool bOpen = true, bLocked = true;
        TestTrue(TEXT("toggle with the rendered state inverted: the registrar's door toggled (closed, unlocked)"),
                 DoorBits(R, *A, Door, bOpen, bLocked) && !bOpen && !bLocked);
    });
    Do([] { ASCVehicle::BeforeTerminalLockTestHook = nullptr; }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEFailClosedInvariantTest, "UnrealCitizen.Sim.Identity.PIE.FailClosedInvariant", Flags)
bool FUCIdentityPIEFailClosedInvariantTest::RunTest(const FString&)
{
    // Review r1 finding 1: an identity invariant broken inside the publication's processing closes the session only when
    // the ledger has returned; the latch stops at once (before: Close ran inside OnPublication and the read loop went on
    // with a null session).
    AddExpectedError(TEXT("UCSIM_IDENTITY_INVARIANT"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginAny(this, R);
    Do([R] { LedgerOf(R->Sim()).InjectInvariantOnPublication(); });
    ExpectFailedClosed(this, R, TEXT("identity invariant"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEFailClosedReadTest, "UnrealCitizen.Sim.Identity.PIE.FailClosedRead", Flags)
bool FUCIdentityPIEFailClosedReadTest::RunTest(const FString&)
{
    // Review r1 finding 5: a terminal read (a poisoned host) fails the session closed (before: logged, the session kept).
    AddExpectedError(TEXT("UCSIM_TERMINAL"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginAny(this, R);
    Do([R] { R->Sim()->InjectReadCode(UC_POISONED); });
    ExpectFailedClosed(this, R, TEXT("a read returned a terminal code"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEFailClosedSubmitTest, "UnrealCitizen.Sim.Identity.PIE.FailClosedSubmit", Flags)
bool FUCIdentityPIEFailClosedSubmitTest::RunTest(const FString&)
{
    // Review r1 finding 5: a terminal submit result fails the session closed (before: returned to the caller only).
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginAny(this, R);
    Do([R] {
        LanesOf(R->Sim()).InjectCall(UC_POISONED, 1);
        UcPayload Body;
        FMemory::Memzero(Body);
        Body.create.kind = UC_KIND_BODY;
        Raw(R, TEXT("body"), UC_CREATE, 0xB0D9, 0, Body, false);
    });
    ExpectFailedClosed(this, R, TEXT("a submit returned a terminal code"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELeavingTest, "UnrealCitizen.Sim.Identity.PIE.Leaving", Flags)
bool FUCIdentityPIELeavingTest::RunTest(const FString&)
{
    // Review r1 finding 2: the teardown's leaving steps on the real path. The pilot seat is held through the arbiter and
    // a member is aboard; the teardown releases the seat and reframes the member out (the test moves nothing), then the
    // destroy goes once: never DENIED for members.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 360); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        const FSCGrantKey Seat{ESCGrantKind::ShipSeat, (X->Handle << 24) | PilotLocal(*X)};
        R->Values.Add(TEXT("seat"), Seat.Id);
        Claim(R, TEXT("seat"), Seat);
        // Review r3 #7: a ship door held under the handle too (the registrar lets a ship door be claimed).
        uint32 DoorRow = MAX_uint32;
        for (const UcShipResource& Row : X->Rows)
            if (Row.kind == UC_SHIP_DOOR && DoorRow == MAX_uint32) DoorRow = Row.index;
        const FSCGrantKey Door{ESCGrantKind::ShipDoor, (X->Handle << 24) | DoorRow};
        R->Values.Add(TEXT("door"), Door.Id);
        Claim(R, TEXT("door"), Door);
    });
    Step(this, TEXT("the seat and the door decided"), 30, [R] { return Decided(R, TEXT("seat")) && Decided(R, TEXT("door")); });
    Do([this, R] {
        TestTrue(TEXT("the seat held"), R->Outcomes[TEXT("seat")].bGranted && R->G()->Holds({ESCGrantKind::ShipSeat, R->Values[TEXT("seat")]}));
        TestTrue(TEXT("the ship door held"), R->Outcomes[TEXT("door")].bGranted && R->G()->Holds({ESCGrantKind::ShipDoor, R->Values[TEXT("door")]}));
        FUCSimPublication Pub;
        TestEqual(TEXT("the publication read"), ReadNow(R, Pub), uint32(UC_OK));
        const uint64 Ship = P(R, TEXT("golem"))->Id;
        const UcFrame* Own = Pub.Frames.FindByPredicate([Ship](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == Ship; });
        if (!TestNotNull(TEXT("the ship's frame"), Own)) return;
        R->Values.Add(TEXT("own"), Own->frame);
        UcPayload Body;
        FMemory::Memzero(Body);
        Body.create.kind = UC_KIND_BODY;
        Body.create.frame = Own->frame;
        Raw(R, TEXT("body"), UC_CREATE, 0xB0D2, 0, Body, false);
    });
    Step(this, TEXT("the member aboard"), 30, [R] {
        const UcEntityView* M = Entity(R, 0xB0D2);
        return M && M->frame == uint32(R->Values[TEXT("own")]);
    });
    Do([this, R] {
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
    });
    Step(this, TEXT("Gone, the member never moved by the test"), 60, [R] {
        // The first frame the destroy has gone: what the registrar shows the ship's door as then.
        const FUCPlacement* X = P(R, TEXT("golem"));
        if (X && X->DestroyAttempts > 0 && !R->Values.Contains(TEXT("door.at_destroy")))
        {
            FSCGrantView V;
            const bool bRead = R->G()->Read({ESCGrantKind::ShipDoor, R->Values[TEXT("door")]}, V);
            R->Values.Add(TEXT("door.at_destroy"), !bRead ? 2 : (V.Holder != 0 || R->G()->Holds({ESCGrantKind::ShipDoor, R->Values[TEXT("door")]})) ? 1 : 0);
        }
        return Is(R, TEXT("golem"), EUCPlacementState::Gone);
    });
    Step(this, TEXT("the seat released"), 30, [R] { return !R->G()->Holds({ESCGrantKind::ShipSeat, R->Values[TEXT("seat")]}); });
    Do([this, R] {
        TestEqual(TEXT("the ship door released before the destroy went"), R->Values.FindRef(TEXT("door.at_destroy")), uint64(0));
        TestEqual(TEXT("one destroy (never DENIED for members)"), P(R, TEXT("golem"))->DestroyAttempts, 1);
        const UcEntityView* M = Entity(R, 0xB0D2);
        TestTrue(TEXT("the member lives on outside the ship's frame"), M && M->frame != uint32(R->Values[TEXT("own")]));
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERestartTest, "UnrealCitizen.Sim.Identity.PIE.Restart", Flags)
bool FUCIdentityPIERestartTest::RunTest(const FString&)
{
    // Review r1 finding 4: a restart removes the actors of the old session's placements (before: they stayed, stamped
    // with retired handles, and the jobs that could remove them were reset).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        PlaceGolem(this, R, TEXT("golem"), 400);
        ClaimLost(R, TEXT("held"), {ESCGrantKind::Garage, 0x5EED00A100000002ull}); // review r4 #8: a grant held across the restart
    });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live) && Decided(R, TEXT("held")); });
    Do([this, R] {
        TestTrue(TEXT("the grant held"), R->Outcomes[TEXT("held")].bGranted);
        R->Values.Add(TEXT("instance"), uint64(P(R, TEXT("golem"))->Presentation));
        R->Values.Add(TEXT("epoch"), R->Sim()->SessionEpoch());
        TestTrue(TEXT("the placement's actor listed"), R->Values[TEXT("instance")] > 0);
        TestTrue(TEXT("restart"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the replacement open"), 300, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->IsBundle() && S->SessionEpoch() != R->Values[TEXT("epoch")] && S->View().Tick > 30;
    });
    Do([this, R] {
        const int32 Old = int32(R->Values[TEXT("instance")]);
        const USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        TestFalse(TEXT("the old placement's actor removed"), V && V->GetVehicleInstances().ContainsByPredicate([Old](const FSCVehicleInstanceInfo& I) { return I.Id == Old; }));
        TestEqual(TEXT("no placement carried over"), LedgerOf(R->Sim()).All().Num(), 0);
        TestEqual(TEXT("review r4 #8: the held grant's holder told of its loss, once"), R->Values.FindRef(TEXT("held.lost")), uint64(1));
        // Review r5 #15: the scenario runs on in the replacement.
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        TestTrue(TEXT("the scenario still Running on the replacement"), Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running);
    });
    End(this);
    return true;
}

namespace
{
/** Review r4 #11: a press of A's interaction network (a panel's or a button's interaction, as the first person's presses
 *  send it) that reaches lift 0 and, through the one mapping (FSCInteractionNetwork::CallOf) over every delivery of that
 *  interaction, calls Stop — or, bDoorOnly, calls no stop (a door order at the carriage, or at Stop's node). */
bool FindLiftPress(const ASCVehicle& A, int32 Stop, bool bDoorOnly, FString& OutSource, FName& OutSlot)
{
    for (int32 In = 0; In < A.Interactions.Interiors.Num(); ++In)
        for (const auto& [Id, Ep] : A.Interactions.Interiors[In].Entities)
        {
            if (Ep.Lift != INDEX_NONE || Ep.LiftOfNode != INDEX_NONE) continue; // the lift's own entities are not presses
            TSet<FName> Slots;
            for (const FSCInteractionLink& L : Ep.Links) Slots.Add(L.SourceSlot);
            for (const FName Slot : Slots)
            {
                bool bReaches = false, bAtStop = false;
                int32 Call = INDEX_NONE;
                for (const FSCInteractionLink& L : Ep.Links)
                {
                    const FSCInteractionEndpoint* T = L.SourceSlot == Slot ? A.Interactions.Find(In, L.TargetEntityId) : nullptr;
                    if (!T || (T->Lift != 0 && T->LiftOfNode != 0)) continue;
                    bReaches = true;
                    bAtStop |= T->Lift == 0 || T->Stop == Stop;
                    if (const int32 S = FSCInteractionNetwork::CallOf(L.TargetSlot, T->Lift == 0 ? INDEX_NONE : T->Stop); S != INDEX_NONE) Call = S;
                }
                if (bReaches && (bDoorOnly ? Call == INDEX_NONE && bAtStop : Call == Stop))
                {
                    OutSource = Id;
                    OutSlot = Slot;
                    return true;
                }
            }
        }
    return false;
}
/** Review r5 #12: the prepared C2's authored press with source slot Slot that reaches lift 0, found by its name (not through
 *  the mapping under test); OutCall: what the mapping makes of its deliveries (CallOf), asserted by the caller. */
bool FindAuthoredPress(const ASCVehicle& A, FName Slot, FString& OutSource, int32& OutCall)
{
    for (int32 In = 0; In < A.Interactions.Interiors.Num(); ++In)
        for (const auto& [Id, Ep] : A.Interactions.Interiors[In].Entities)
        {
            if (Ep.Lift != INDEX_NONE || Ep.LiftOfNode != INDEX_NONE) continue;
            bool bReaches = false;
            int32 Call = INDEX_NONE;
            for (const FSCInteractionLink& L : Ep.Links)
            {
                const FSCInteractionEndpoint* T = L.SourceSlot == Slot ? A.Interactions.Find(In, L.TargetEntityId) : nullptr;
                if (!T || (T->Lift != 0 && T->LiftOfNode != 0)) continue;
                bReaches = true;
                if (const int32 S = FSCInteractionNetwork::CallOf(L.TargetSlot, T->Lift == 0 ? INDEX_NONE : T->Stop); S != INDEX_NONE) Call = S;
            }
            if (bReaches)
            {
                OutSource = Id;
                OutCall = Call;
                return true;
            }
        }
    return false;
}
/** The C2's RequestSurface button, which calls stop 0: required (no substitute), its call asserted. */
void PressRequestSurface(FAutomationTestBase& T, ASCVehicle& A)
{
    FString Source;
    int32 Call = INDEX_NONE;
    if (!T.TestTrue(TEXT("the prepared C2's authored RequestSurface press reaches its lift"), FindAuthoredPress(A, TEXT("RequestSurface"), Source, Call))) return;
    T.TestEqual(TEXT("RequestSurface calls stop 0 (CallOf over its deliveries)"), Call, 0);
    A.SendInteraction(Source, TEXT("RequestSurface"));
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELiftControlsTest, "UnrealCitizen.Sim.Identity.PIE.LiftControls", Flags)
bool FUCIdentityPIELiftControlsTest::RunTest(const FString&)
{
    // §5's lift controls on a registered C2 in c2_hangar's strict bundle session (start the editor with
    // -Scenario=c2_hangar; its bundle carries the C2). (L1) the held strict ship lift's Unreal runtime moved to another stop
    // by a test hook (no input): nothing is published, the registrar's value and the arbiter's writes unchanged (guard:
    // PublishHeldLifts publishes for legacy holders only). (L2) the carriage idle before any release point: the lift
    // stays held (guard: ReleaseIdleLifts releases on idle for legacy holders only; a strict holder releases on input or
    // expiry).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar"))
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginAny(this, R);
    Step(this, TEXT("the scenario running"), 900, [R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running;
    });
    Do([this, R] {
        TestTrue(TEXT("a strict bundle session"), R->Sim()->IsStrict() && R->Sim()->IsBundle());
        FUCSimSession* S = SessionOf(R->Sim());
        uint32 N = 0;
        S->ContentCount(UC_CONTENT_ENVIRONMENT, N);
        for (uint32 I = 0; I < N && !R->Frame; ++I)
        {
            UcContentItem It;
            if (S->ContentItem(UC_CONTENT_ENVIRONMENT, I, It) == UC_OK) R->Frame = It.frame;
        }
        TestTrue(TEXT("an environment's frame"), R->Frame != 0);
        PlaceGolem(this, R, TEXT("c2"), 440, 0, false, TEXT("CRUS_Starlifter_C2"));
    });
    Step(this, TEXT("the C2 live"), 600, [R] { return Is(R, TEXT("c2"), EUCPlacementState::Live); });
    auto C2 = [R]() -> ASCVehicle* { return R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]); };
    // The lift's leg passes its gateway doors (the belly hatch): opened first through their strict orders, so that the
    // carriage really travels (a closed gateway blocks the leg at once and the controls would check a lift at rest).
    auto Gateways = [](ASCVehicle& A) {
        TArray<int32> Out;
        for (const FSCLiftDoor& D : A.Lifts[0]->GatewayDoors)
            if (const int32 I = A.DoorForRig(D.Rig.Get()); I != INDEX_NONE) Out.AddUnique(I);
        return Out;
    };
    auto GatewaysOpen = [R, C2, Gateways] {
        ASCVehicle* A = C2();
        if (!A) return false;
        for (const int32 I : Gateways(*A))
            if (A->IsDoorGrantPending(I) || A->IsDoorPlaying(I) || !A->IsDoorOpen(I)) return false;
        return true;
    };
    Do([this, R, C2, Gateways] {
        ASCVehicle* A = C2();
        if (!TestTrue(TEXT("the C2's actor with a lift"), A && A->Lifts.Num() > 0 && A->Lifts[0]->Stops.Num() > 1)) return;
        const TArray<int32> G = Gateways(*A);
        AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE lift gateways=%d"), G.Num()));
        for (const int32 I : G) A->RequestDoorGrant(I, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("the lift's gateway doors open"), 60, GatewaysOpen);
    Do([this, R, C2] {
        ASCVehicle* A = C2();
        if (!A) return;
        const FSCGrantKey Key = SCGrants::LiftKey(*A, 0);
        TestTrue(TEXT("its lift is a ship lift under the handle"), Key.Kind == ESCGrantKind::ShipLift && (Key.Id >> 24) == P(R, TEXT("c2"))->Handle);
        R->Values.Add(TEXT("lift"), Key.Id);
        R->Values.Add(TEXT("from"), uint64(A->Lifts[0]->CurrentStop));
        // The press calls stop 0: the carriage starts at its other stop (the prepared C2's rest).
        TestEqual(TEXT("the carriage at its upper stop"), A->Lifts[0]->CurrentStop, 1);
        const int32 To = 0;
        R->Values.Add(TEXT("input.to"), uint64(To));
        R->Values.Add(TEXT("input.t"), uint64(FPlatformTime::Seconds() * 1000.0));
        // Review r4 #11, r5 #12: the authored press (the stop comes from its own deliveries: CallOf).
        PressRequestSurface(*this, *A);
    });
    Step(this, TEXT("the lift held and at rest"), 120, [R, C2] {
        ASCVehicle* A = C2();
        return A && R->G()->Holds({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}) && A->Lifts[0]->IsIdle() &&
               uint64(A->Lifts[0]->CurrentStop) != R->Values[TEXT("from")];
    });
    // The input's arrival may have closed the hatch again (its emitted interactions): opened again for the hook's leg.
    Do([this, R, C2, Gateways] {
        ASCVehicle* A = C2();
        if (!A) return;
        for (const int32 I : Gateways(*A))
            if (!A->IsDoorOpen(I)) A->RequestDoorGrant(I, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("the gateway doors open again"), 60, GatewaysOpen);
    // A fresh call of the stop the carriage is at, through its floor panel's mapping (review r4 #11: the stop comes from the
    // input), so that the hook's leg and the rest after it fall inside one lease: TTL_TICKS (10 s) after this last call.
    Do([this, R, C2] {
        ASCVehicle* A = C2();
        if (!A) return;
        const int32 At = A->Lifts[0]->CurrentStop;
        R->Values.Add(TEXT("input.to"), uint64(At));
        // Review r5 #12: the stored call's revision and the lease's expiry before the second press.
        FSCLiftIntent Before;
        FSCGrantView V;
        TestTrue(TEXT("the first call stored"), R->G()->Read({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}, V) && SCGrants::DecodeLift(V.Value, Before));
        R->Values.Add(TEXT("call.revision"), uint64(Before.Revision));
        R->Values.Add(TEXT("call.expires"), V.Expires);
        R->Values.Add(TEXT("input.t"), uint64(FPlatformTime::Seconds() * 1000.0));
        PressRequestSurface(*this, *A);
    });
    Step(this, TEXT("the second call written"), 10, [R, C2] {
        FSCLiftIntent Call;
        FSCGrantView V;
        return R->G()->Read({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}, V) && SCGrants::DecodeLift(V.Value, Call) &&
               uint64(Call.Revision) > R->Values[TEXT("call.revision")] && !R->G()->IsPending({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]});
    });
    Do([this, R] {
        FSCLiftIntent Call;
        FSCGrantView V;
        R->G()->Read({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}, V);
        SCGrants::DecodeLift(V.Value, Call);
        TestEqual(TEXT("the second press's call is its stop"), uint64(int64(Call.Target)), R->Values[TEXT("input.to")]);
        TestTrue(TEXT("the second press renewed the lease (a later expiry)"), V.Expires > R->Values[TEXT("call.expires")]);
    });
    Do([this, R, C2] {
        ASCVehicle* A = C2();
        if (!A) return;
        // (L0) review r4 #11: a door-only input (the doors' own order through its mapping, no stop) writes no call and does
        // not renew the lease.
        const int32 Calls = A->LiftCalls;
        FString Source;
        FName Slot;
        if (FindLiftPress(*A, A->Lifts[0]->CurrentStop, true, Source, Slot))
        {
            AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE lift door-only press %s \"%s\""), *Source, *Slot.ToString()));
            A->SendInteraction(Source, Slot);
        }
        else
        {
            AddInfo(TEXT("UCIDENTITY_PIE lift door-only: no such press in the content, the doors' mapping (LiftDoorsInput)"));
            A->LiftDoorsInput(0, false, TEXT("test"));
        }
        TestEqual(TEXT("L0: no call written for a door-only input"), A->LiftCalls, Calls);
        TestFalse(TEXT("L0: nothing queued for the lift (no use, no renewal)"), R->G()->IsPending({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}));
        FSCGrantView V;
        R->G()->Read({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}, V);
        // Review r3 #5: the input's call is the lift's registrar value, written under the held fence.
        FSCLiftIntent Call;
        TestTrue(TEXT("L1: the registrar stores the input's call (its stop)"),
                 SCGrants::DecodeLift(V.Value, Call) && uint64(int64(Call.Target)) == R->Values[TEXT("input.to")]);
        R->Values.Add(TEXT("value"), uint64(V.Value));
        R->Values.Add(TEXT("renewals"), uint64(R->G()->Counts().Renewals));
        R->Values.Add(TEXT("publishes"), uint64(A->LiftPublishes));
        R->Values.Add(TEXT("writes"), uint64(R->G()->CountWritesAfter(0)));
        // (L1) the runtime moved by the hook: another stop, no input, no grant.
        const int32 To = A->Lifts[0]->CurrentStop == 0 ? 1 : 0;
        R->Values.Add(TEXT("hook.to"), uint64(To));
        A->Lifts[0]->RequestStop(To, TEXT("test hook: the runtime moved"), NAME_None);
        R->Values.Add(TEXT("t0"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    // (L2) through the carriage's leg and past its rest: idle, and still held.
    Step(this, TEXT("the moved carriage at rest again, then a second"), 120, [R, C2] {
        ASCVehicle* A = C2();
        if (!A || !A->Lifts[0]->IsIdle() || uint64(A->Lifts[0]->CurrentStop) != R->Values[TEXT("hook.to")]) return false;
        if (!R->Values.Contains(TEXT("idle"))) R->Values.Add(TEXT("idle"), uint64(FPlatformTime::Seconds() * 1000.0));
        return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("idle")] + 1000;
    });
    Do([this, R, C2] {
        ASCVehicle* A = C2();
        if (!A) return;
        FSCGrantView V;
        R->G()->Read({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}, V);
        TestEqual(TEXT("L1: the hook moved the carriage to its stop"), uint64(A->Lifts[0]->CurrentStop), R->Values[TEXT("hook.to")]);
        TestEqual(TEXT("L1: nothing published for the moved runtime"), uint64(A->LiftPublishes), R->Values[TEXT("publishes")]);
        TestEqual(TEXT("L1: the registrar's lift value unchanged"), uint64(V.Value), R->Values[TEXT("value")]);
        TestEqual(TEXT("L1: no arbiter write since"), uint64(R->G()->CountWritesAfter(0)), R->Values[TEXT("writes")]);
        TestTrue(TEXT("L2: idle within the lease, the strict lift still held (released on input or expiry, never on idle)"),
                 R->G()->Holds({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}) &&
                     uint64(FPlatformTime::Seconds() * 1000.0) < R->Values[TEXT("input.t")] + 10000);
    });
    // (L2) no call since the input: the lease runs out TTL_TICKS (10 s) after it, never renewed for an idle holder.
    Step(this, TEXT("the lease's TTL after the last call, and four seconds"), 30, [R] {
        return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("input.t")] + 14000;
    });
    Do([this, R] {
        FSCGrantView V;
        const bool bRead = R->G()->Read({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}, V);
        TestEqual(TEXT("L2: no renewal without a call"), uint64(R->G()->Counts().Renewals), R->Values[TEXT("renewals")]);
        TestTrue(TEXT("L2: the lease expired after the last call (no holder, or past its expiry)"), bRead && (V.Holder == 0 || (V.Expires && V.Expires <= V.Tick)));
        TestFalse(TEXT("L2: the arbiter no longer holds it"), R->G()->Holds({ESCGrantKind::ShipLift, R->Values[TEXT("lift")]}));
    });
    End(this);
    return true;
}

namespace
{
uint64 DoorEpoch(const TSharedRef<FRun>& R, const ASCVehicle& A, int32 Door)
{
    FSCGrantView V;
    return R->G()->Read(SCGrants::DoorKey(A, Door), V) ? V.Epoch : MAX_uint64;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDoorFencesTest, "UnrealCitizen.Sim.Identity.PIE.DoorFences", Flags)
bool FUCIdentityPIEDoorFencesTest::RunTest(const FString&)
{
    // Review r2 findings 3, 4 and 5 on a registered Golem's exterior door (strict, shared):
    //   (Z) a fence at epoch zero is a fence: secure observes the never-written door (epoch 0, closed and unlocked) while an
    //       open is in flight; the lock queued at epoch 0 fails its fence once the open applies (never open and locked);
    //   (T1) a toggle whose registrar snapshot is unavailable is refused, never decided from the rendered rig;
    //   (T2) a toggle's decision and its write's fence are one snapshot: decided at E, two competing writes land (E + 2,
    //       the door shown as at E), and the toggle writes nothing;
    //   (S) a secure order queued behind a close that the close satisfies still locks, fenced on the epoch it observed.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 340); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    auto Golem = [R]() -> ASCVehicle* { return R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]); };
    auto DoorOf = [R]() { return int32(int64(R->Values[TEXT("door")])); };
    auto Settled = [R, Golem, DoorOf]() {
        ASCVehicle* A = Golem();
        const int32 Door = DoorOf();
        if (!A || Door < 0) return true;
        bool bOpen = false, bLocked = false;
        if (DoorBits(R, *A, Door, bOpen, bLocked) && bOpen && bLocked) R->Values.Add(TEXT("open_locked"), 1);
        return !A->IsDoorGrantPending(Door);
    };
    // (Z)
    Do([this, R, Golem] {
        ASCVehicle* A = Golem();
        int32 Door = INDEX_NONE;
        for (int32 I = 0; A && I < A->ShipDoors.Num() && Door == INDEX_NONE; ++I)
            if (A->ShipDoors[I].Group == ESCShipDoorGroup::Exterior && A->Doors.IsValidIndex(I) && !A->IsLiftDriven(A->Doors[I].Rig.Get()) &&
                !A->Doors[I].bStartsOpen)
                Door = I;
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("an exterior door of the Golem at rest closed"), A && Door != INDEX_NONE)) return;
        FSCGrantView V;
        TestTrue(TEXT("Z: the door never written (value 0, epoch 0)"), R->G()->Read(SCGrants::DoorKey(*A, Door), V) && V.Value == 0 && V.Epoch == 0);
        R->G()->HoldQueue(true);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false); // in flight, held
        A->SecureShip(A->ShipLinkPlayer()); // observes epoch 0, closed and unlocked: the lock at epoch 0, queued behind
        R->G()->HoldQueue(false);
    });
    Step(this, TEXT("Z: the open and the lock decided"), 30, Settled);
    Do([this, R, Golem, DoorOf] {
        ASCVehicle* A = Golem();
        const int32 Door = DoorOf();
        if (!A || Door < 0) return;
        bool bOpen = false, bLocked = true;
        TestEqual(TEXT("Z: never open and locked in the registrar"), R->Values.FindRef(TEXT("open_locked")), uint64(0));
        TestTrue(TEXT("Z: the lock at epoch 0 failed its fence: open and unlocked"), DoorBits(R, *A, Door, bOpen, bLocked) && bOpen && !bLocked);
        // (T1) the snapshot unavailable for the press: refused, nothing written.
        R->Values.Add(TEXT("t1.epoch"), DoorEpoch(R, *A, Door));
        A->PlayDoor(Door, true); // rendered open (as the registrar)
        ASCVehicle::FailDoorSnapshotReadsForTests = 1;
        R->Values.Add(TEXT("t1.toggled"), A->ToggleDoor(Door) ? 1 : 0);
        ASCVehicle::FailDoorSnapshotReadsForTests = 0;
    });
    Step(this, TEXT("T1: the press decided"), 30, Settled);
    Do([this, R, Golem, DoorOf] {
        ASCVehicle* A = Golem();
        const int32 Door = DoorOf();
        if (!A || Door < 0) return;
        TestEqual(TEXT("T1: the press refused (its snapshot unavailable)"), R->Values[TEXT("t1.toggled")], uint64(0));
        TestEqual(TEXT("T1: nothing written"), DoorEpoch(R, *A, Door), R->Values[TEXT("t1.epoch")]);
        // (T2, the toggle's fence against a competing write, runs with a second client: PIE.SharedDoorFences.)
        bool bOpen = false, bLocked = true;
        DoorBits(R, *A, Door, bOpen, bLocked);
        // (S) starts from the door open and unlocked.
        if (!bOpen) A->RequestDoorGrant(Door, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("S: the door open"), 30, Settled);
    Do([this, R, Golem, DoorOf] {
        ASCVehicle* A = Golem();
        const int32 Door = DoorOf();
        if (!A || Door < 0) return;
        bool bOpen = false, bLocked = true;
        TestTrue(TEXT("S: open and unlocked"), DoorBits(R, *A, Door, bOpen, bLocked) && bOpen && !bLocked);
        // (S) a close in flight, then secure (it observes the door open and queues its own close); the first close
        // satisfies the queued one, and the lock follows from the epoch that close observed.
        R->G()->HoldQueue(true);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, {}, false); // in flight, held
        A->SecureShip(A->ShipLinkPlayer());
        R->G()->HoldQueue(false);
    });
    Step(this, TEXT("S: the close, then the secure decided"), 30, Settled);
    Do([this, R, Golem, DoorOf] {
        ASCVehicle* A = Golem();
        const int32 Door = DoorOf();
        if (!A || Door < 0) return;
        bool bOpen = true, bLocked = false;
        TestTrue(TEXT("S: secure behind a close ends closed and locked"), DoorBits(R, *A, Door, bOpen, bLocked) && !bOpen && bLocked);
    });
    Do([] { ASCVehicle::FailDoorSnapshotReadsForTests = 0; }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERedrawTest, "UnrealCitizen.Sim.Identity.PIE.Redraw", Flags)
bool FUCIdentityPIERedrawTest::RunTest(const FString&)
{
    // Review r2 finding 6: an ad hoc placement whose fresh id is live (create DENIED) draws again (§3.1); the replacement
    // keeps the actor job (its Unreal actor and production rows) and is exposed to the caller by ReplacementOf.
    if (!NeedsRoute(*this)) return true;
    constexpr uint64 Taken = 0x5EED00F900000001ull;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    // The id live in the session under no reservation of the ledger (another producer's entity: a body of the test
    // transport), so the ad hoc create is admitted and DENIED for it.
    Do([this, R] {
        UcPayload Body;
        FMemory::Memzero(Body);
        Body.create.kind = UC_KIND_BODY;
        Body.create.frame = R->Frame;
        Raw(R, TEXT("taken"), UC_CREATE, Taken, 0, Body, false);
        TestEqual(TEXT("the body's create admitted"), R->Values[TEXT("taken.code")], uint64(UC_ACCEPTED));
    });
    Step(this, TEXT("the id live"), 30, [R] { return Entity(R, Taken) != nullptr; });
    Do([this, R] {
        UUCSimSubsystem::ForceShipIdsForTests({Taken});
        PlaceGolem(this, R, TEXT("adhoc"), 420);
        TestEqual(TEXT("the ad hoc draw is the live id"), R->Values[TEXT("adhoc.id")], Taken);
    });
    Step(this, TEXT("the replacement live"), 300, [R] {
        const uint64 Rep = R->Sim()->ReplacementOf(R->Tokens[TEXT("adhoc")]);
        const FUCPlacement* X = Rep ? LedgerOf(R->Sim()).Find(Rep) : nullptr;
        return X && (X->State == EUCPlacementState::Live || X->State == EUCPlacementState::Failed || X->State == EUCPlacementState::Gone);
    });
    Do([this, R] {
        const FUCPlacement* First = P(R, TEXT("adhoc"));
        TestTrue(TEXT("the first draw Failed: create denied"), First && First->State == EUCPlacementState::Failed && First->Failure.StartsWith(TEXT("create denied")));
        const uint64 Rep = R->Sim()->ReplacementOf(R->Tokens[TEXT("adhoc")]);
        const FUCPlacement* X = LedgerOf(R->Sim()).Find(Rep);
        TestTrue(TEXT("the replacement Live under another id"), X && X->State == EUCPlacementState::Live && X->Id != Taken && X->Handle != 0);
        TestNotNull(TEXT("the replacement presented by its actor"), R->Sim()->PlacementActor(Rep));
        TestNotNull(TEXT("its rows from the production builder"), R->Sim()->PlacementRows(Rep));
        UUCSimSubsystem::ForceShipIdsForTests({});
    });
    Do([] { UUCSimSubsystem::ForceShipIdsForTests({}); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIESeatedLeavingTest, "UnrealCitizen.Sim.Identity.PIE.SeatedLeaving", Flags)
bool FUCIdentityPIESeatedLeavingTest::RunTest(const FString&)
{
    // Review r2 finding 2, with the first person (not a direct claim), on registered C2s in c2_hangar's strict session:
    // (a) seated in the pilot seat, the ship torn down: the seat runtime releases its seat and the character stands up
    // before the destroy goes (released, not lost); (b) a seat claim in flight when the teardown starts: abandoned, the
    // character walking, the ship destroyed once.
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar"))
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (the seated teardown)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginAny(this, R);
    Step(this, TEXT("the scenario running"), 900, [R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        const USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running && V && V->GetFirstPerson();
    });
    Do([this, R] {
        TestTrue(TEXT("a strict bundle session"), R->Sim()->IsStrict() && R->Sim()->IsBundle());
        FUCSimSession* S = SessionOf(R->Sim());
        uint32 N = 0;
        S->ContentCount(UC_CONTENT_ENVIRONMENT, N);
        for (uint32 I = 0; I < N && !R->Frame; ++I)
        {
            UcContentItem It;
            if (S->ContentItem(UC_CONTENT_ENVIRONMENT, I, It) == UC_OK) R->Frame = It.frame;
        }
        PlaceGolem(this, R, TEXT("c2"), 440, 0, false, TEXT("CRUS_Starlifter_C2"));
        PlaceGolem(this, R, TEXT("c2b"), 640, 0, false, TEXT("CRUS_Starlifter_C2"));
        R->Values.Add(TEXT("legacy_seats"), uint64(R->G()->Counts().SeatsRegistered));
    });
    Step(this, TEXT("both C2s live"), 600, [R] { return Is(R, TEXT("c2"), EUCPlacementState::Live) && Is(R, TEXT("c2b"), EUCPlacementState::Live); });
    auto Me = [R]() { return USCViewerSubsystem::Get(R->W.Get())->GetFirstPerson(); };
    // The first person at the pilot seat's access point (vehicle-relative, as the grant tests' C2), aiming at it.
    auto Approach = [this, R, Me](const FString& Key) {
        Do([this, R, Me, Key] {
            ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[Key]);
            if (!TestNotNull(*(Key + TEXT(": the actor")), A)) return;
            TestTrue(*(Key + TEXT(": explored")), Me()->Explore(A));
            GEngine->Exec(R->W.Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
            GEngine->Exec(R->W.Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
            R->Values.Add(Key + TEXT(".t"), uint64(FPlatformTime::Seconds() * 1000.0));
        });
        Step(this, Key + TEXT(": aimed at the pilot seat"), 10, [R, Me, Key] {
            return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[Key + TEXT(".t")] + 1500 && Me()->GetFocusedSeatId() != 0;
        });
    };
    // (a)
    Approach(TEXT("c2"));
    Do([R, Me] { Me()->Interact(); });
    Step(this, TEXT("a: seated in the pilot seat"), 90, [Me] { return Me()->GetSeatGrant().bHeld && Me()->GetOccupiedSeatRole() == ESCSeatRole::Driver; });
    Do([this, R, Me] {
        const FSCSeatGrantState G = Me()->GetSeatGrant();
        TestTrue(TEXT("a: held as the registered ship's seat"), G.SeatKind == ESCGrantKind::ShipSeat && (G.Seat >> 24) == P(R, TEXT("c2"))->Handle);
        R->Values.Add(TEXT("a.losses"), uint64(G.Losses));
        FString Error;
        TestTrue(TEXT("a: teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("c2")], Error));
    });
    Step(this, TEXT("a: Gone"), 90, [R, Me] {
        const FUCPlacement* X = P(R, TEXT("c2"));
        if (X && X->DestroyAttempts > 0 && !R->Values.Contains(TEXT("a.at_destroy")))
            R->Values.Add(TEXT("a.at_destroy"), Me()->IsSeatActive() || Me()->GetSeatGrant().bHeld ? 1 : 0);
        return Is(R, TEXT("c2"), EUCPlacementState::Gone);
    });
    Do([this, R, Me] {
        TestEqual(TEXT("a: the character stood up (its seat released) before the destroy"), R->Values.FindRef(TEXT("a.at_destroy")), uint64(0));
        TestFalse(TEXT("a: walking"), Me()->IsSeatActive());
        TestEqual(TEXT("a: released, not lost"), uint64(Me()->GetSeatGrant().Losses), R->Values[TEXT("a.losses")]);
        TestEqual(TEXT("a: one destroy"), P(R, TEXT("c2"))->DestroyAttempts, 1);
    });
    // (b)
    Approach(TEXT("c2b"));
    Do([R, Me] {
        R->Values.Add(TEXT("b.claims"), uint64(Me()->GetSeatGrant().Claims));
        R->Values.Add(TEXT("b.abandoned"), uint64(Me()->GetSeatGrant().Abandoned));
        R->G()->HoldQueue(true);
        Me()->Interact();
    });
    Step(this, TEXT("b: the seat claim queued"), 60, [R, Me] { return uint64(Me()->GetSeatGrant().Claims) > R->Values[TEXT("b.claims")]; });
    Do([this, R] {
        FString Error;
        TestTrue(TEXT("b: teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("c2b")], Error));
        R->G()->HoldQueue(false);
    });
    Step(this, TEXT("b: Gone"), 90, [R] { return Is(R, TEXT("c2b"), EUCPlacementState::Gone); });
    Do([this, R, Me] {
        TestTrue(TEXT("b: the claim in flight abandoned"), uint64(Me()->GetSeatGrant().Abandoned) > R->Values[TEXT("b.abandoned")]);
        TestFalse(TEXT("b: walking"), Me()->IsSeatActive());
        TestFalse(TEXT("b: no seat held"), Me()->GetSeatGrant().bHeld);
        TestEqual(TEXT("b: one destroy"), P(R, TEXT("c2b"))->DestroyAttempts, 1);
        // Review r4 #6: a strict ship's seat setup publishes no legacy seat catalog (its seats are its handle's rows).
        TestEqual(TEXT("no legacy seat mapping registered for the registered C2s"), uint64(R->G()->Counts().SeatsRegistered), R->Values[TEXT("legacy_seats")]);
    });
    Do([R] { if (R->G()) R->G()->HoldQueue(false); }, true);
    End(this);
    return true;
}

namespace
{
/** Two PIE clients on c2_hangar's strict bundle sessions (one per game instance, both bound to the process registrar). The
 *  scenario's C2 of each client is registered as its world's environment (SCGrants::EnvironmentForTests: no prepared
 *  environment has a lift, so §5's fallback registers a fixture actor as one): its lift local, its doors shared (UC_DOOR,
 *  one key in both clients). */
struct FTwo
{
    TSharedRef<FRun> R[2] = {MakeShared<FRun>(), MakeShared<FRun>()};
    TMap<FString, uint64> Values;
    FString Button;
    ASCVehicle* Env(int32 I) const
    {
        const USCViewerSubsystem* V = R[I]->W.IsValid() ? USCViewerSubsystem::Get(R[I]->W.Get()) : nullptr;
        return V ? V->GetVehicle() : nullptr;
    }
};
bool NeedsC2(FAutomationTestBase& T, const TCHAR* What)
{
    if (UUCSettings::Get()->ResolveScenario() == TEXT("c2_hangar")) return true;
    T.AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (two clients: %s)"), What));
    return false;
}
void BeginTwo(FAutomationTestBase* T, const TSharedRef<FTwo>& S)
{
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(2); });
    Step(T, TEXT("both clients' strict sessions and scenarios running"), 900, [S] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2) return false;
        for (int32 I = 0; I < 2; ++I)
        {
            S->R[I]->W = W[I];
            UUCSimSubsystem* Sim = S->R[I]->Sim();
            const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(W[I]);
            if (!Sim || !Sim->HasSession() || !Sim->IsStrict() || !Sim->IsBundle() || !Sc || Sc->GetState() != UUCScenarioSubsystem::EState::Running ||
                !S->Env(I) || S->Env(I)->Lifts.IsEmpty() || !S->R[I]->G())
                return false;
        }
        return true;
    });
    Do([T, S] {
        // The two exact actors, held weakly: a later vehicle (another world, a reload) is never reclassified (review r3 #14).
        const TWeakObjectPtr<const ASCVehicle> E0 = S->Env(0), E1 = S->Env(1);
        SCGrants::EnvironmentForTests() = [E0, E1](const ASCVehicle& V) { return (E0.IsValid() && E0.Get() == &V) || (E1.IsValid() && E1.Get() == &V); };
        T->TestTrue(TEXT("two actors"), S->R[0]->Sim()->Actor() != S->R[1]->Sim()->Actor());
        for (int32 I = 0; I < 2; ++I)
        {
            const ASCVehicle& E = *S->Env(I);
            T->TestTrue(FString::Printf(TEXT("client %d: the environment's lift is local"), I), !SCGrants::For(E, ESCGrantKind::Lift).IsShared());
            T->TestTrue(FString::Printf(TEXT("client %d: the environment's doors are shared"), I), SCGrants::For(E, ESCGrantKind::Door).IsShared());
        }
    });
}
void EndTwo(FAutomationTestBase* T)
{
    Do([] {
        SCGrants::EnvironmentForTests() = nullptr;
        ASCVehicle::PlayDoorRefuseTestHook = nullptr;
    }, true);
    End(T);
}
uint64 DoorEpochOf(const TSharedRef<FRun>& R, const FSCGrantKey& K)
{
    FSCGrantView V;
    return R->G()->Read(K, V) ? V.Epoch : MAX_uint64;
}
bool DoorOpenOf(const TSharedRef<FRun>& R, const ASCVehicle& A, int32 Door, bool& bOpen)
{
    FSCGrantView V;
    bool bLocked = false;
    if (!R->G()->Read(SCGrants::DoorKey(A, Door), V)) return false;
    bOpen = A.Doors.IsValidIndex(Door) && A.Doors[Door].bStartsOpen; // never written: the authored rest
    return !V.Value || SCGrants::DecodeDoor(V.Value, bOpen, bLocked);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDispatchTest, "UnrealCitizen.Sim.Identity.PIE.Dispatch", Flags)
bool FUCIdentityPIEDispatchTest::RunTest(const FString&)
{
    // §5 per-resource dispatch, two PIE clients: on one environment actor with a door and a lift in a bundle session, a
    // lift call goes to the immediate arbiter (no grant request at all, no registrar admission) and a race of the two
    // clients on its door goes to the shared one (one winner, two registrar admissions).
    if (!NeedsC2(*this, TEXT("dispatch"))) return true;
    const TSharedRef<FTwo> S = MakeShared<FTwo>();
    BeginTwo(this, S);
    Do([this, S] {
        ASCVehicle* E[2] = {S->Env(0), S->Env(1)};
        // The lift call (each client its own), and nothing submitted for it.
        for (int32 I = 0; I < 2; ++I)
        {
            const int32 Before = S->R[I]->G()->Counts().Submitted;
            const int32 To = E[I]->Lifts[0]->CurrentStop == 0 ? 1 : 0;
            ASCVehicle* V = E[I];
            TestTrue(FString::Printf(TEXT("client %d: the lift call taken"), I), V->LiftInput(0, [V, To] { return V->Lifts[0]->RequestStop(To, TEXT("test input"), NAME_None); }, TEXT("test")));
            TestEqual(FString::Printf(TEXT("client %d: the lift call made no grant request (immediate)"), I), S->R[I]->G()->Counts().Submitted, Before);
        }
        // The door race: a door the lift does not drive and not its gateway, one key in both clients.
        int32 Door = INDEX_NONE;
        TSet<int32> Gateways;
        for (const FSCLiftDoor& G : E[0]->Lifts[0]->GatewayDoors) Gateways.Add(E[0]->DoorForRig(G.Rig.Get()));
        for (int32 D = 0; D < E[0]->Doors.Num() && Door == INDEX_NONE; ++D)
            if (!E[0]->IsLiftDriven(E[0]->Doors[D].Rig.Get()) && !Gateways.Contains(D)) Door = D;
        if (!TestTrue(TEXT("a door of the environment"), Door != INDEX_NONE)) return;
        const FSCGrantKey K = SCGrants::DoorKey(*E[0], Door);
        TestTrue(TEXT("a shared door key (UC_DOOR)"), K.Kind == ESCGrantKind::Door);
        TestEqual(TEXT("one key in both clients"), SCGrants::DoorKey(*E[1], Door).Id, K.Id);
        bool bOpen = false;
        TestTrue(TEXT("the door's registrar state read"), DoorOpenOf(S->R[0], *E[0], Door, bOpen));
        S->Values.Add(TEXT("epoch"), DoorEpochOf(S->R[0], K));
        S->Values.Add(TEXT("door"), uint64(Door));
        for (int32 I = 0; I < 2; ++I)
        {
            S->Values.Add(FString::Printf(TEXT("audit%d"), I), uint64(S->R[I]->G()->AuditCount()));
            E[I]->RequestDoorGrant(Door, bOpen ? ESCShipDoorAction::Close : ESCShipDoorAction::Open, E[I]->ShipLinkPlayer(), {}, {}, false);
        }
    });
    Step(this, TEXT("both door orders decided"), 30, [S] {
        const int32 Door = int32(S->Values.FindRef(TEXT("door")));
        return S->Env(0) && S->Env(1) && !S->Env(0)->IsDoorGrantPending(Door) && !S->Env(1)->IsDoorGrantPending(Door);
    });
    Do([this, S] {
        const int32 Door = int32(S->Values[TEXT("door")]);
        const FSCGrantKey K = SCGrants::DoorKey(*S->Env(0), Door);
        TestEqual(TEXT("one winner: the door written once"), DoorEpochOf(S->R[0], K), S->Values[TEXT("epoch")] + 1);
        for (int32 I = 0; I < 2; ++I)
            TestEqual(FString::Printf(TEXT("client %d: its door write admitted by the registrar"), I), uint64(S->R[I]->G()->AuditCount()),
                      S->Values[FString::Printf(TEXT("audit%d"), I)] + 1);
    });
    EndTwo(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELiftGatewayTest, "UnrealCitizen.Sim.Identity.PIE.LiftGateway", Flags)
bool FUCIdentityPIELiftGatewayTest::RunTest(const FString&)
{
    // §5 "lift consequences stay local", two PIE clients: an environment lift linked to a shared gateway door (the C2's
    // lift and its exterior elevator door, UC_DOOR in both clients).
    // (P) the gateway closed in the registrar; client 0 shows it closed, client 1 open (perturbed playback). The same lift
    //     input in both (a request whose links open the gateway): client 0's leg is blocked and retried, which re-delivers
    //     the gateway's opening as presentation only. No registrar admission in either client, the door unwritten.
    // (E) the original press (the exterior button) in both clients, then a ride up: the arrival emits its Close to the
    //     gateway, presentation only. Each client's admissions: its press only; the door written once, by the press.
    if (!NeedsC2(*this, TEXT("lift gateway"))) return true;
    const TSharedRef<FTwo> S = MakeShared<FTwo>();
    BeginTwo(this, S);
    Do([this, S] {
        ASCVehicle* E0 = S->Env(0);
        if (!TestTrue(TEXT("the lift has a gateway door"), E0->Lifts[0]->GatewayDoors.Num() > 0)) return;
        const int32 Gate = E0->DoorForRig(E0->Lifts[0]->GatewayDoors[0].Rig.Get());
        TestTrue(TEXT("the gateway is a door the lift does not drive"), Gate != INDEX_NONE && !E0->IsLiftDriven(E0->Doors[Gate].Rig.Get()));
        TestEqual(TEXT("one gateway key in both clients"), SCGrants::DoorKey(*S->Env(1), Gate).Id, SCGrants::DoorKey(*E0, Gate).Id);
        S->Values.Add(TEXT("gate"), uint64(Gate));
        // The press whose links open the gateway: the exterior button's "Descend".
        for (int32 In = 0; In < E0->Interactions.Interiors.Num(); ++In)
            for (const auto& [Id, Ep] : E0->Interactions.Interiors[In].Entities)
                for (const FSCInteractionLink& L : Ep.Links)
                    if (L.SourceSlot == TEXT("Descend") && Ep.Lift == INDEX_NONE)
                        if (const FSCInteractionEndpoint* T = E0->Interactions.Find(In, L.TargetEntityId); T && E0->DoorForRig(T->DoorRig.Get()) == Gate)
                            S->Button = Id;
        TestFalse(TEXT("a press linked to the gateway"), S->Button.IsEmpty());
        // The gateway closed in the registrar before the perturbed retry.
        bool bOpen = false;
        if (DoorOpenOf(S->R[0], *E0, Gate, bOpen) && bOpen)
            E0->RequestDoorGrant(Gate, ESCShipDoorAction::Close, E0->ShipLinkPlayer(), {}, {}, false);
    });
    auto Gate = [S]() { return int32(S->Values.FindRef(TEXT("gate"))); };
    Step(this, TEXT("the gateway closed in the registrar"), 30, [S, Gate] {
        bool bOpen = true;
        return S->Env(0) && !S->Env(0)->IsDoorGrantPending(Gate()) && DoorOpenOf(S->R[0], *S->Env(0), Gate(), bOpen) && !bOpen;
    });
    // (P)
    Do([this, S, Gate] {
        const FSCGrantKey K = SCGrants::DoorKey(*S->Env(0), Gate());
        S->Values.Add(TEXT("p.epoch"), DoorEpochOf(S->R[0], K));
        for (int32 I = 0; I < 2; ++I)
        {
            ASCVehicle* V = S->Env(I);
            TestEqual(FString::Printf(TEXT("client %d: the lift at its upper stop"), I), V->Lifts[0]->CurrentStop, 1);
            V->PlayDoor(Gate(), I == 1); // client 0 shows the registrar's closed gateway, client 1 shows it open
            S->Values.Add(FString::Printf(TEXT("p.audit%d"), I), uint64(S->R[I]->G()->AuditCount()));
            S->Values.Add(FString::Printf(TEXT("p.redeliveries%d"), I), uint64(V->LiftDoorRedeliveries));
        }
        const FString Src = S->Button;
        for (int32 I = 0; I < 2; ++I)
        {
            ASCVehicle* V = S->Env(I);
            V->LiftInput(0, [V, Src] { return V->Lifts[0]->RequestStop(0, Src, TEXT("Descend")); }, TEXT("test"));
        }
        S->Values.Add(TEXT("p.t"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    Step(this, TEXT("P: both lifts at rest, then six seconds"), 90, [S] {
        for (int32 I = 0; I < 2; ++I)
            if (!S->Env(I) || !S->Env(I)->Lifts[0]->IsIdle()) return false;
        return uint64(FPlatformTime::Seconds() * 1000.0) > S->Values[TEXT("p.t")] + 6000;
    });
    Do([this, S, Gate] {
        const FSCGrantKey K = SCGrants::DoorKey(*S->Env(0), Gate());
        TestTrue(TEXT("P: client 0's blocked leg was retried (its gateway re-delivered)"), uint64(S->Env(0)->LiftDoorRedeliveries) > S->Values[TEXT("p.redeliveries0")]);
        for (int32 I = 0; I < 2; ++I)
            TestEqual(FString::Printf(TEXT("P: client %d: the lift reached its lower stop"), I), S->Env(I)->Lifts[0]->CurrentStop, 0);
        for (int32 I = 0; I < 2; ++I)
            TestEqual(FString::Printf(TEXT("P: client %d: no registrar admission from the lift input or its retry"), I), uint64(S->R[I]->G()->AuditCount()),
                      S->Values[FString::Printf(TEXT("p.audit%d"), I)]);
        TestEqual(TEXT("P: the gateway unwritten by the retry"), DoorEpochOf(S->R[0], K), S->Values[TEXT("p.epoch")]);
        // (E) the original press in both clients, in one frame.
        S->Values.Add(TEXT("e.epoch"), DoorEpochOf(S->R[0], K));
        for (int32 I = 0; I < 2; ++I) S->Values.Add(FString::Printf(TEXT("e.audit%d"), I), uint64(S->R[I]->G()->AuditCount()));
        for (int32 I = 0; I < 2; ++I) S->Env(I)->SendInteraction(S->Button, TEXT("Descend"));
    });
    Step(this, TEXT("E: the presses decided"), 30, [S, Gate] { return !S->Env(0)->IsDoorGrantPending(Gate()) && !S->Env(1)->IsDoorGrantPending(Gate()); });
    Do([this, S, Gate] {
        const FSCGrantKey K = SCGrants::DoorKey(*S->Env(0), Gate());
        bool bOpen = false;
        TestTrue(TEXT("E: the press opened the gateway in the registrar"), DoorOpenOf(S->R[0], *S->Env(0), Gate(), bOpen) && bOpen);
        TestEqual(TEXT("E: written once by the presses (one winner)"), DoorEpochOf(S->R[0], K), S->Values[TEXT("e.epoch")] + 1);
        for (int32 I = 0; I < 2; ++I)
        {
            ASCVehicle* V = S->Env(I);
            S->Values.Add(FString::Printf(TEXT("e.emissions%d"), I), uint64(V->LiftDoorEmissions));
            V->LiftInput(0, [V] { return V->Lifts[0]->RequestStop(1, TEXT("test input"), NAME_None); }, TEXT("test"));
        }
        S->Values.Add(TEXT("e.t"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    Step(this, TEXT("E: both lifts back at the upper stop, then six seconds"), 90, [S] {
        for (int32 I = 0; I < 2; ++I)
            if (!S->Env(I) || !S->Env(I)->Lifts[0]->IsIdle() || S->Env(I)->Lifts[0]->CurrentStop != 1) return false;
        return uint64(FPlatformTime::Seconds() * 1000.0) > S->Values[TEXT("e.t")] + 6000;
    });
    Do([this, S, Gate] {
        const FSCGrantKey K = SCGrants::DoorKey(*S->Env(0), Gate());
        for (int32 I = 0; I < 2; ++I)
        {
            TestTrue(FString::Printf(TEXT("E: client %d: the arrival emitted its gateway interaction"), I),
                     uint64(S->Env(I)->LiftDoorEmissions) > S->Values[FString::Printf(TEXT("e.emissions%d"), I)]);
            TestEqual(FString::Printf(TEXT("E: client %d: its admissions are its press alone"), I), uint64(S->R[I]->G()->AuditCount()),
                      S->Values[FString::Printf(TEXT("e.audit%d"), I)] + 1);
        }
        TestEqual(TEXT("E: the gateway written only by the press"), DoorEpochOf(S->R[0], K), S->Values[TEXT("e.epoch")] + 1);
    });
    EndTwo(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEPresentedValueTest, "UnrealCitizen.Sim.Identity.PIE.PresentedValue", Flags)
bool FUCIdentityPIEPresentedValueTest::RunTest(const FString&)
{
    // §5 negative control, review r3 #9: at the production write site of a strict door order (IssueDoorGrant), a value
    // derived from presentation (the door as the test Golem shows it) replaces the order's target
    // (ASCVehicle::PresentedWriteTestHook). The audit names the producer of that write, and the registrar's view of the
    // door differs from a control Golem's given the same order.
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_AUDIT_PRESENTED_VALUE"), EAutomationExpectedErrorFlags::Contains, 0);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        PlaceGolem(this, R, TEXT("control"), 360);
        PlaceGolem(this, R, TEXT("test"), 400);
    });
    Step(this, TEXT("both live"), 300, [R] { return Is(R, TEXT("control"), EUCPlacementState::Live) && Is(R, TEXT("test"), EUCPlacementState::Live); });
    auto Of = [R](const TCHAR* Key) { return R->Sim()->PlacementActor(R->Tokens[Key]); };
    Do([this, R, Of] {
        ASCVehicle* A = Of(TEXT("control"));
        ASCVehicle* B = Of(TEXT("test"));
        if (!TestTrue(TEXT("both actors"), A && B)) return;
        int32 Door = INDEX_NONE;
        for (int32 I = 0; I < A->ShipDoors.Num() && Door == INDEX_NONE; ++I)
            if (A->ShipDoors[I].Group == ESCShipDoorGroup::Exterior && !A->IsLiftDriven(A->Doors[I].Rig.Get())) Door = I;
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("an exterior door"), Door != INDEX_NONE)) return;
        // The test Golem's door is shown closed; its open order's write carries that presented state.
        B->PlayDoor(Door, false);
        ASCVehicle::PresentedWriteTestHook = [B, Door](const ASCVehicle& V, int32 I) { return &V == B && I == Door; };
        for (ASCVehicle* V : {A, B}) V->RequestDoorGrant(Door, ESCShipDoorAction::Open, V->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("both orders decided"), 30, [R, Of] {
        const int32 Door = int32(int64(R->Values.FindRef(TEXT("door"))));
        ASCVehicle* A = Of(TEXT("control"));
        ASCVehicle* B = Of(TEXT("test"));
        return A && B && Door >= 0 && !A->IsDoorGrantPending(Door) && !B->IsDoorGrantPending(Door);
    });
    Do([this, R, Of] {
        ASCVehicle::PresentedWriteTestHook = nullptr;
        const int32 Door = int32(int64(R->Values[TEXT("door")]));
        bool bA = false, bB = false, bLA = false, bLB = false;
        TestTrue(TEXT("both read"), DoorBits(R, *Of(TEXT("control")), Door, bA, bLA) && DoorBits(R, *Of(TEXT("test")), Door, bB, bLB));
        TestTrue(TEXT("the control's door open"), bA);
        TestTrue(TEXT("the registrar's view differs from the control's (detected by comparison)"), bA != bB || bLA != bLB);
    });
    Step(this, TEXT("the audit names the producer of the presented write"), 10,
         [R] { return R->Sim()->AuditPresentedProducers().Contains(FName(TEXT("ship_door_order"))); });
    Do([] { ASCVehicle::PresentedWriteTestHook = nullptr; }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIETerminalReleaseTest, "UnrealCitizen.Sim.Identity.PIE.TerminalRelease", Flags)
bool FUCIdentityPIETerminalReleaseTest::RunTest(const FString&)
{
    // Review r3 #1: a teardown's grant release that the registrar answers with a terminal code (UC_POISONED) inside the
    // ledger operation: the session fails closed only after that operation has returned (the placement it holds stays
    // valid until then), and the scenario fails with it.
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 380); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        const FSCGrantKey Seat{ESCGrantKind::ShipSeat, (X->Handle << 24) | PilotLocal(*X)};
        R->Values.Add(TEXT("seat"), Seat.Id);
        Claim(R, TEXT("seat"), Seat);
    });
    Step(this, TEXT("the seat decided"), 30, [R] { return Decided(R, TEXT("seat")); });
    Do([this, R] {
        TestTrue(TEXT("the seat held"), R->Outcomes[TEXT("seat")].bGranted);
        R->G()->InjectSubmitCode(UC_POISONED, 1); // the teardown's release
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
        TestTrue(TEXT("the session still open when the ledger operation returns (its close deferred)"), R->Sim()->HasSession());
    });
    ExpectFailedClosed(this, R, TEXT("grant"));
    Do([this, R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        TestTrue(TEXT("the scenario failed with its session"), Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed);
        TestTrue(TEXT("the arbiter failed with it"), R->G()->HasFailed());
        R->Values.Add(TEXT("epoch"), R->Sim()->SessionEpoch());
        TestTrue(TEXT("a restart opens a replacement"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the replacement open, the arbiter bound to it"), 300, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->SessionEpoch() != R->Values[TEXT("epoch")] && S->View().Tick > 30 && R->G()->IsOpen();
    });
    // Review r4 #7: the arbiter's failed state was its failed session's: a rebind to the replacement clears it.
    Do([this, R] { TestFalse(TEXT("the arbiter bound to the replacement is not failed"), R->G()->HasFailed()); });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEReleaserEpochTest, "UnrealCitizen.Sim.Identity.PIE.ReleaserEpoch", Flags)
bool FUCIdentityPIEReleaserEpochTest::RunTest(const FString&)
{
    // Review r3 #3: a cleanup handle issued in one session, called after a restart, finds the same shared key held by the
    // replacement session: it is refused (unknown), and the replacement's occupancy stays.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FSCGrantReleaser> Old = MakeShared<FSCGrantReleaser>();
    const FSCGrantKey K{ESCGrantKind::Garage, 0x5EED00A100000001ull};
    Begin(this, R);
    Do([this, R, Old, K] {
        *Old = R->G()->Releaser();
        Claim(R, TEXT("first"), K);
    });
    Step(this, TEXT("held in the first session"), 30, [R] { return Decided(R, TEXT("first")); });
    // Released in the first session (the registrar keeps a shared lease past a detach until it expires): the key is free
    // for the replacement, while the first session's handle lives on.
    Do([this, R, K] {
        TestTrue(TEXT("the first claim granted"), R->Outcomes[TEXT("first")].bGranted);
        R->Done.Add(TEXT("release"), false);
        R->G()->Release(K, [R](const FSCGrantOutcome& O) {
            R->Outcomes.Add(TEXT("release"), O);
            R->Done.Add(TEXT("release"), true);
        });
    });
    Step(this, TEXT("released in the first session"), 30, [R] { return Decided(R, TEXT("release")); });
    Do([this, R] {
        TestTrue(TEXT("the first release granted"), R->Outcomes[TEXT("release")].bGranted);
        R->Values.Add(TEXT("epoch"), R->Sim()->SessionEpoch());
        TestTrue(TEXT("restart"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the replacement open"), 300, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->IsBundle() && S->SessionEpoch() != R->Values[TEXT("epoch")] && S->View().Tick > 30 && R->G()->IsOpen();
    });
    Do([R, K] { Claim(R, TEXT("second"), K); });
    Step(this, TEXT("held in the replacement"), 30, [R] { return Decided(R, TEXT("second")); });
    Do([this, R, Old, K] {
        TestTrue(TEXT("the replacement's claim granted"), R->Outcomes[TEXT("second")].bGranted);
        R->Values.Add(TEXT("unknown0"), uint64(R->G()->Counts().Unknown));
        R->Done.Add(TEXT("old"), false);
        (*Old)(K, [R](const FSCGrantOutcome& O) {
            R->Outcomes.Add(TEXT("old"), O);
            R->Done.Add(TEXT("old"), true);
        });
    });
    Step(this, TEXT("the old handle answered"), 30, [R] { return Decided(R, TEXT("old")); });
    Do([this, R, K] {
        TestTrue(TEXT("the old session's handle refused (unknown)"), R->Outcomes[TEXT("old")].bUnknown && !R->Outcomes[TEXT("old")].bGranted);
        // Review r8 #13: that unknown answer counted once.
        TestEqual(TEXT("the old handle's unknown answer counted once"), uint64(R->G()->Counts().Unknown) - R->Values[TEXT("unknown0")], uint64(1));
        FSCGrantView V;
        TestTrue(TEXT("the replacement still holds the key"), R->G()->Holds(K) && R->G()->Read(K, V) && V.Holder == R->Sim()->Actor());
        R->G()->Release(K);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEScenarioTimeoutTest, "UnrealCitizen.Sim.Identity.PIE.ScenarioTimeout", Flags)
bool FUCIdentityPIEScenarioTimeoutTest::RunTest(const FString&)
{
    // Review r3 #8: the scenario's load times out while its bundle open is in flight: the open is cancelled with it, and
    // no strict session is adopted for the failed scenario when it arrives.
    if (!NeedsRoute(*this)) return true;
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    UUCScenarioSubsystem::LoadingSecondsForTests = 0.001;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(this, TEXT("the scenario failed on its load timeout"), 300, [R] {
        const TArray<UWorld*> Worlds = PieWorlds();
        if (Worlds.Num() != 1) return false;
        R->W = Worlds[0];
        if (UUCSimSubsystem* S = R->Sim(); S && S->IsOpening()) R->Values.Add(TEXT("was_opening"), 1);
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed;
    });
    Do([] { UUCScenarioSubsystem::LoadingSecondsForTests = 0; }, true);
    Do([R] { R->Values.Add(TEXT("t"), uint64(FPlatformTime::Seconds() * 1000.0)); });
    Step(this, TEXT("the open resolved, then two seconds"), 120, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && !S->IsOpening() && uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t")] + 2000;
    });
    Do([this, R] {
        TestEqual(TEXT("the bundle open was in flight at the failure"), R->Values.FindRef(TEXT("was_opening")), uint64(1));
        UUCSimSubsystem* S = R->Sim();
        TestFalse(TEXT("no bundle session adopted for the failed scenario"), S && S->HasSession() && S->IsBundle());
        // Review r5 #15: the row's postcondition: the legacy session restored once the cancelled open has closed.
        TestTrue(TEXT("the legacy session restored"), S && S->HasSession() && !S->IsBundle() && !S->HasFailed());
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEScenarioFailsTest, "UnrealCitizen.Sim.Identity.PIE.ScenarioFails", Flags)
bool FUCIdentityPIEScenarioFailsTest::RunTest(const FString&)
{
    // Review r3 #8: an identity invariant fails a running scenario's session closed: the scenario fails with it; and a
    // restart opens a replacement, since the registrar detached cleanly (only a poisoned registrar waits for the process).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_IDENTITY_INVARIANT"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([R] { ClaimLost(R, TEXT("held"), {ESCGrantKind::Garage, 0x5EED00A100000003ull}); });
    Step(this, TEXT("a grant held"), 30, [R] { return Decided(R, TEXT("held")); });
    Do([R] {
        R->Values.Add(TEXT("epoch"), R->Sim()->SessionEpoch());
        LedgerOf(R->Sim()).InjectInvariantOnPublication();
    });
    ExpectFailedClosed(this, R, TEXT("identity invariant"));
    Do([this, R] { TestEqual(TEXT("review r4 #8: the held grant's holder told of its loss, once"), R->Values.FindRef(TEXT("held.lost")), uint64(1)); });
    Do([this, R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        TestTrue(TEXT("the running scenario failed with its session"), Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed);
        TestTrue(TEXT("a restart opens a replacement (the registrar is not poisoned)"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the replacement open"), 300, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->SessionEpoch() != R->Values[TEXT("epoch")] && S->View().Tick > 30;
    });
    Do([this, R] {
        TestFalse(TEXT("the replacement is not failed"), R->Sim()->HasFailed());
        // Review r4 #1: the failed run's session closed with it; a restart opens the legacy session, not the run's bundle.
        TestFalse(TEXT("the failed run's bundle is not reopened"), R->Sim()->IsBundle());
        // Review r4 #7: the arbiter bound to the replacement is not failed.
        TestTrue(TEXT("the arbiter bound again, not failed"), R->G()->IsOpen() && !R->G()->HasFailed());
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDriverGateTest, "UnrealCitizen.Sim.Identity.PIE.DriverGate", Flags)
bool FUCIdentityPIEDriverGateTest::RunTest(const FString&)
{
    // Review r3 #12: the scheduling driver (UC_THRUST to the toy's entity) runs only on the toy session: a strict bundle
    // session refuses it, and nothing it would sample is submitted.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        R->Values.Add(TEXT("accepted"), uint64(LanesOf(R->Sim()).AcceptedCount()));
        R->Sim()->SetDriver(true);
        TestFalse(TEXT("the driver refused on a strict bundle session"), R->Sim()->IsDriving());
        R->Values.Add(TEXT("t"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    Step(this, TEXT("a second of frames"), 10, [R] { return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t")] + 1000; });
    Do([this, R] {
        TestEqual(TEXT("nothing submitted for a driver"), uint64(LanesOf(R->Sim()).AcceptedCount()), R->Values[TEXT("accepted")]);
        R->Sim()->SetDriver(false);
    });
    End(this);
    return true;
}

namespace
{
/** Client 1's write of door K (a shared UC_DOOR) at Epoch through its own arbiter, waited for (two seconds) until the
 *  registrar has applied it: the second client of review r3 #10. */
void SecondClientWrites(const TSharedRef<FTwo>& S, const FSCGrantKey& K, bool bOpen, bool bLocked, uint64 Epoch, const FString& Tag)
{
    S->Values.Add(Tag + TEXT(".done"), 0);
    S->R[1]->G()->WriteAt(K, SCGrants::DoorValue(bOpen, bLocked), Epoch, [S, Tag](const FSCGrantOutcome& O) {
        S->Values.Add(Tag + TEXT(".done"), 1);
        S->Values.Add(Tag + TEXT(".granted"), O.bGranted ? 1 : 0);
    });
    for (const double End = FPlatformTime::Seconds() + 2.0; FPlatformTime::Seconds() < End;)
    {
        FSCGrantView V;
        if (S->R[0]->G()->Read(K, V) && V.Epoch > Epoch) break;
        FPlatformProcess::Sleep(0.005f);
    }
}
bool SharedBits(const TSharedRef<FTwo>& S, const FSCGrantKey& K, bool& bOpen, bool& bLocked, uint64* OutEpoch = nullptr)
{
    FSCGrantView V;
    bOpen = bLocked = false;
    if (!S->R[0]->G()->Read(K, V) || !SCGrants::DecodeDoor(V.Value, bOpen, bLocked)) return false;
    if (OutEpoch) *OutEpoch = V.Epoch;
    return true;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIESharedDoorFencesTest, "UnrealCitizen.Sim.Identity.PIE.SharedDoorFences", Flags)
bool FUCIdentityPIESharedDoorFencesTest::RunTest(const FString&)
{
    // Review r3 #10 (and #4): the fence controls on a shared environment door (UC_DOOR, one key in both clients), each
    // competing write made by the SECOND client through its own arbiter, between client 0's snapshot (or close) and its lock:
    //   T2 a toggle decided at E behind a lock in flight; client 1 flips the door and back (E + 2): the toggle writes nothing;
    //   SO secure from open: client 1 reopens at the close's terminal epoch: the lock fails its fence (open, unlocked);
    //   RA a real owner's cargo open (its playback refused: #4, the relock armed by the accepted transition), client 1
    //      closes the door; the relock locks at the observed epoch, client 1 reopens there first: the lock is denied;
    //   RB the relock from open: client 1 reopens at the relock close's terminal epoch: the lock is denied; the relock
    //      ends closed and locked from a fresh snapshot, never open and locked.
    if (!NeedsC2(*this, TEXT("shared door fences"))) return true;
    const TSharedRef<FTwo> S = MakeShared<FTwo>();
    BeginTwo(this, S);
    auto E0 = [S]() { return S->Env(0); };
    auto DoorOf = [S]() { return int32(int64(S->Values.FindRef(TEXT("door")))); };
    auto Key = [S, E0, DoorOf]() { return SCGrants::DoorKey(*E0(), DoorOf()); };
    auto Settled = [S, E0, DoorOf, Key]() {
        bool bOpen = false, bLocked = false;
        if (SharedBits(S, Key(), bOpen, bLocked) && bOpen && bLocked) S->Values.Add(TEXT("open_locked"), 1);
        return !E0()->IsDoorGrantPending(DoorOf());
    };
    Do([this, S, E0] {
        ASCVehicle* A = E0();
        TSet<int32> Gateways;
        for (const FSCLiftDoor& G : A->Lifts[0]->GatewayDoors) Gateways.Add(A->DoorForRig(G.Rig.Get()));
        int32 Door = INDEX_NONE;
        for (int32 I = 0; I < A->ShipDoors.Num() && Door == INDEX_NONE; ++I)
            if (A->ShipDoors[I].Group == ESCShipDoorGroup::Exterior && !A->IsLiftDriven(A->Doors[I].Rig.Get()) && !Gateways.Contains(I)) Door = I;
        S->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("an exterior door of the environment"), Door != INDEX_NONE)) return;
        TestTrue(TEXT("a shared key (UC_DOOR), one in both clients"), SCGrants::DoorKey(*A, Door).Kind == ESCGrantKind::Door &&
                                                                         SCGrants::DoorKey(*S->Env(1), Door).Id == SCGrants::DoorKey(*A, Door).Id);
        TestTrue(TEXT("the player owns the environment's ship"), USCShipLinkSubsystem::Get(A) &&
                                                                    USCShipLinkSubsystem::Get(A)->RoleOf(A->ShipLinkPlayer(), A) == ESCShipRole::Owner);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Unlock, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("open and unlocked"), 30, Settled);
    // (T2)
    Do([this, S, E0, DoorOf, Key] {
        ASCVehicle* A = E0();
        bool bOpenE = false, bLockedE = false;
        uint64 E = 0;
        TestTrue(TEXT("T2: read"), SharedBits(S, Key(), bOpenE, bLockedE, &E) && bOpenE && !bLockedE);
        S->Values.Add(TEXT("t2.epoch"), E);
        S->R[0]->G()->HoldQueue(true);
        A->RequestDoorGrant(DoorOf(), ESCShipDoorAction::Lock, A->ShipLinkPlayer(), {}, {}, false); // in flight, held
        A->ToggleDoor(DoorOf()); // decided at E: close
        SecondClientWrites(S, Key(), false, false, E, TEXT("t2.flip"));
        SecondClientWrites(S, Key(), true, false, E + 1, TEXT("t2.back"));
        S->R[0]->G()->HoldQueue(false);
    });
    Step(this, TEXT("T2: the lock and the toggle decided"), 30, Settled);
    Do([this, S, Key] {
        bool bOpen = false, bLocked = true;
        uint64 E = 0;
        TestTrue(TEXT("T2: read"), SharedBits(S, Key(), bOpen, bLocked, &E));
        TestEqual(TEXT("T2: client 1's two writes took effect, the toggle decided at E wrote nothing"), E, S->Values[TEXT("t2.epoch")] + 2);
        TestTrue(TEXT("T2: the door as client 1 left it (open, unlocked)"), bOpen && !bLocked);
    });
    // (SO)
    Do([this, S, E0, DoorOf, Key] {
        ASCVehicle* A = E0();
        S->Values.Add(TEXT("so.denied"), uint64(S->R[0]->G()->Counts().Denied));
        ASCVehicle::BeforeTerminalLockTestHook = [S, A, Key](const ASCVehicle& V, int32 I, uint64 Terminal) {
            if (&V != A || I != int32(int64(S->Values[TEXT("door")]))) return;
            // Once: the captures are copied out before the hook is cleared (clearing destroys this callable; review r3 #11).
            const TSharedRef<FTwo> S2 = S;
            const FSCGrantKey K = Key();
            ASCVehicle::BeforeTerminalLockTestHook = nullptr;
            SecondClientWrites(S2, K, true, false, Terminal, TEXT("so.reopen"));
        };
        A->SecureShip(A->ShipLinkPlayer());
    });
    Step(this, TEXT("SO: the secure decided"), 30, Settled);
    Do([this, S, Key] {
        bool bOpen = false, bLocked = true;
        TestTrue(TEXT("SO: client 1's reopen took effect, the lock failed its fence: open and unlocked"), SharedBits(S, Key(), bOpen, bLocked) && bOpen && !bLocked);
        TestTrue(TEXT("SO: client 0's lock denied"), uint64(S->R[0]->G()->Counts().Denied) > S->Values[TEXT("so.denied")]);
    });
    // (RA) a real owner's cargo open of the locked door, its playback refused (#4): the accepted transition arms the relock.
    // Client 1 then closes the door (a superseding write) while the relock is vetoed: the relock is consumed (review r4 #9),
    // and the door stays as client 1 left it, closed and unlocked, nothing written by client 0 since.
    auto CargoOpen = [this, S, E0, DoorOf, Key, Settled](const FString& Tag) {
        Do([S, E0, DoorOf] {
            ASCVehicle* A = E0();
            A->RequestDoorGrant(DoorOf(), ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, {}, false);
            A->RequestDoorGrant(DoorOf(), ESCShipDoorAction::Lock, A->ShipLinkPlayer(), {}, {}, false);
        });
        Step(this, Tag + TEXT(": closed and locked"), 30, [S, E0, DoorOf, Key] {
            bool bOpen = true, bLocked = false;
            return !E0()->IsDoorGrantPending(DoorOf()) && SharedBits(S, Key(), bOpen, bLocked) && !bOpen && bLocked;
        });
        Do([S, E0, DoorOf] {
            ASCVehicle* A = E0();
            A->SetCargoRelockForTests(DoorOf(), false);
            // The relock does not run on its own while the door is in use (a local veto), until the test lets it.
            const int32 Door = DoorOf();
            ASCVehicle::AddDoorUseQuery(TEXT("test"), [A, Door](const ASCVehicle& V, int32 I) { return &V == A && I == Door ? FString(TEXT("test")) : FString(); });
            ASCVehicle::PlayDoorRefuseTestHook = [A, DoorOf](const ASCVehicle& V, int32 I) { return &V == A && I == DoorOf(); };
            A->FencedDoorPlay(DoorOf(), true, A->ShipLinkPlayer(), true); // the owner's cargo access
        });
        Step(this, Tag + TEXT(": the cargo open decided"), 30, Settled);
        Do([this, S, E0, DoorOf, Key, Tag] {
            ASCVehicle::PlayDoorRefuseTestHook = nullptr;
            bool bOpen = false, bLocked = true;
            uint64 E = 0;
            TestTrue(*(Tag + TEXT(": the cargo open accepted: open and unlocked")), SharedBits(S, Key(), bOpen, bLocked, &E) && bOpen && !bLocked);
            TestTrue(*(Tag + TEXT(": the accepted cargo open armed the relock (its playback refused)")), E0()->HasCargoRelock(DoorOf()));
            S->Values.Add(Tag + TEXT(".epoch"), E);
        });
    };
    auto RestoreTicks = [this, S, Settled](const FString& Tag) {
        Do([S, Tag] { S->Values.Add(Tag + TEXT(".t"), uint64(FPlatformTime::Seconds() * 1000.0)); });
        Step(this, Tag + TEXT(": two seconds of restore ticks"), 10, [S, Settled, Tag] {
            return Settled() && uint64(FPlatformTime::Seconds() * 1000.0) > S->Values[Tag + TEXT(".t")] + 2000;
        });
    };
    CargoOpen(TEXT("RA"));
    Do([S, Key] {
        SecondClientWrites(S, Key(), false, false, S->Values[TEXT("RA.epoch")], TEXT("ra.close"));
        ASCVehicle::RemoveDoorUseQuery(TEXT("test"));
    });
    RestoreTicks(TEXT("RA"));
    Do([this, S, E0, DoorOf, Key] {
        bool bOpen = true, bLocked = true;
        uint64 E = 0;
        TestEqual(TEXT("RA: client 1's close granted"), S->Values.FindRef(TEXT("ra.close.granted")), uint64(1));
        TestFalse(TEXT("RA: the superseded relock consumed"), E0()->HasCargoRelock(DoorOf()));
        TestTrue(TEXT("RA: the door as client 1 left it (closed, unlocked)"), SharedBits(S, Key(), bOpen, bLocked, &E) && !bOpen && !bLocked);
        TestEqual(TEXT("RA: nothing written by client 0 since"), E, S->Values[TEXT("RA.epoch")] + 1);
    });
    // (RB) the relock from open: it closes the door, and client 1 reopens at the close's terminal epoch before the relock's
    // lock: the lock fails its fence, the relock is consumed (review r4 #9: the competing reopen wins, brief §9), and the door
    // stays open across the restore ticks after it, never open and locked.
    CargoOpen(TEXT("RB"));
    Do([S, E0, Key] {
        ASCVehicle* A = E0();
        ASCVehicle::BeforeTerminalLockTestHook = [S, A, Key](const ASCVehicle& V, int32 I, uint64 Terminal) {
            if (&V != A || I != int32(int64(S->Values[TEXT("door")]))) return;
            const TSharedRef<FTwo> S2 = S; // copied out before the hook is cleared (review r3 #11)
            const FSCGrantKey K = Key();
            ASCVehicle::BeforeTerminalLockTestHook = nullptr; // once
            S2->Values.Add(TEXT("rb.hooked"), 1);
            SecondClientWrites(S2, K, true, false, Terminal, TEXT("rb.reopen"));
        };
        ASCVehicle::RemoveDoorUseQuery(TEXT("test"));
    });
    Step(this, TEXT("RB: the relock's close and client 1's reopen"), 30, [S, E0, DoorOf, Settled] {
        Settled();
        return S->Values.FindRef(TEXT("rb.reopen.done")) == 1 && !E0()->IsDoorGrantPending(DoorOf());
    });
    RestoreTicks(TEXT("RB"));
    Do([this, S, E0, DoorOf, Key] {
        bool bOpen = false, bLocked = true;
        uint64 E = 0;
        TestEqual(TEXT("RB: client 1 reopened between the relock's close and its lock"), S->Values.FindRef(TEXT("rb.hooked")), uint64(1));
        TestEqual(TEXT("RB: client 1's reopen granted"), S->Values.FindRef(TEXT("rb.reopen.granted")), uint64(1));
        TestFalse(TEXT("RB: the relock consumed by the competing reopen"), E0()->HasCargoRelock(DoorOf()));
        TestTrue(TEXT("RB: the door stays open and unlocked after later restore ticks"), SharedBits(S, Key(), bOpen, bLocked, &E) && bOpen && !bLocked);
        TestEqual(TEXT("RB: nothing written since the reopen (the relock's close, then client 1's reopen)"), E, S->Values[TEXT("RB.epoch")] + 2);
        TestEqual(TEXT("never open and locked in the registrar"), S->Values.FindRef(TEXT("open_locked")), uint64(0));
    });
    // (RC) client 1 closes the door while the relock's own close is still queued: that close fails its fence and counts as
    // satisfied by client 1's write, which is not the relock's own: it does not go on to lock (review r4 #9, the window
    // the round's own pass found), the relock is consumed, and the door stays closed and unlocked as client 1 left it.
    CargoOpen(TEXT("RC"));
    Do([S] {
        S->R[0]->G()->HoldQueue(true);
        ASCVehicle::RemoveDoorUseQuery(TEXT("test"));
    });
    Step(this, TEXT("RC: the relock's close queued"), 30, [E0, DoorOf] { return E0()->IsDoorGrantPending(DoorOf()); });
    Do([S, Key] {
        SecondClientWrites(S, Key(), false, false, S->Values[TEXT("RC.epoch")], TEXT("rc.close"));
        S->R[0]->G()->HoldQueue(false);
    });
    RestoreTicks(TEXT("RC"));
    Do([this, S, E0, DoorOf, Key] {
        bool bOpen = true, bLocked = true;
        uint64 E = 0;
        TestEqual(TEXT("RC: client 1's close granted"), S->Values.FindRef(TEXT("rc.close.granted")), uint64(1));
        TestFalse(TEXT("RC: the relock consumed"), E0()->HasCargoRelock(DoorOf()));
        TestTrue(TEXT("RC: closed and unlocked, as client 1 left it"), SharedBits(S, Key(), bOpen, bLocked, &E) && !bOpen && !bLocked);
        TestEqual(TEXT("RC: nothing written by client 0 since client 1's close"), E, S->Values[TEXT("RC.epoch")] + 1);
    });
    // (RD) review r6 #12: the relock armed with its veto active, then client 0's session restarts; the veto is lifted on the
    // replacement: the relock belonged to the closed session and writes nothing through the new one (the door's value and
    // fence survive the detach, so the fence alone would accept it).
    CargoOpen(TEXT("RD"));
    Do([this, S] {
        S->Values.Add(TEXT("rd.session"), S->R[0]->Sim()->SessionEpoch());
        TestTrue(TEXT("RD: client 0 restarts"), EntryRestart(S->R[0]->Sim()));
    });
    Step(this, TEXT("RD: client 0's replacement session open"), 300, [S] {
        UUCSimSubsystem* Sim = S->R[0]->Sim();
        return Sim && Sim->HasSession() && Sim->SessionEpoch() != S->Values[TEXT("rd.session")] && Sim->View().Tick > 30 && S->R[0]->G() && S->R[0]->G()->IsOpen();
    });
    Do([] { ASCVehicle::RemoveDoorUseQuery(TEXT("test")); });
    RestoreTicks(TEXT("RD"));
    Do([this, S, E0, DoorOf, Key] {
        bool bOpen = false, bLocked = true;
        uint64 E = 0;
        TestFalse(TEXT("RD: the closed session's relock consumed"), E0()->HasCargoRelock(DoorOf()));
        TestTrue(TEXT("RD: open and unlocked, as the cargo open left it"), SharedBits(S, Key(), bOpen, bLocked, &E) && bOpen && !bLocked);
        TestEqual(TEXT("RD: nothing written through the replacement"), E, S->Values[TEXT("RD.epoch")]);
    });
    Do([S] {
        ASCVehicle::RemoveDoorUseQuery(TEXT("test"));
        ASCVehicle::BeforeTerminalLockTestHook = nullptr;
        ASCVehicle::PlayDoorRefuseTestHook = nullptr;
        if (S->R[0]->G()) S->R[0]->G()->HoldQueue(false);
    }, true);
    EndTwo(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEWorldLossSessionTest, "UnrealCitizen.Sim.Identity.PIE.WorldLossSession", Flags)
bool FUCIdentityPIEWorldLossSessionTest::RunTest(const FString&)
{
    // Review r4 #1 (P1): client 0 registers a C2, then its world is lost (it opens the map again) while client 1 plays on.
    // Its scenario fails, and the run's session closes with it: the bundle session's detach retires the C2's handle (the
    // registrar refuses another attachment's handle in any case, so client 1 cannot observe it: the closed session and the
    // empty ledger are the evidence), no placement remains, and the instance is back on the legacy session (the failed
    // run's bundle is not kept, nor reopened). Client 1's scenario keeps running and its claims are granted.
    if (!NeedsC2(*this, TEXT("world loss"))) return true;
    AddExpectedError(TEXT("SCENARIO_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    const TSharedRef<FTwo> S = MakeShared<FTwo>();
    const TSharedRef<TWeakObjectPtr<UGameInstance>> GI0 = MakeShared<TWeakObjectPtr<UGameInstance>>();
    BeginTwo(this, S);
    Do([this, S] {
        const TSharedRef<FRun>& R = S->R[0];
        FUCSimSession* Session = SessionOf(R->Sim());
        uint32 N = 0;
        Session->ContentCount(UC_CONTENT_ENVIRONMENT, N);
        for (uint32 I = 0; I < N && !R->Frame; ++I)
        {
            UcContentItem It;
            if (Session->ContentItem(UC_CONTENT_ENVIRONMENT, I, It) == UC_OK) R->Frame = It.frame;
        }
        PlaceGolem(this, R, TEXT("c2"), 440, 0, false, TEXT("CRUS_Starlifter_C2"));
    });
    Step(this, TEXT("client 0's C2 live"), 600, [S] { return Is(S->R[0], TEXT("c2"), EUCPlacementState::Live); });
    // Review r5 #10: before the travel, a grant held on each client and a value written under the departing handle.
    Do([this, S] {
        const FUCPlacement* X = P(S->R[0], TEXT("c2"));
        ASCVehicle* A = S->R[0]->Sim()->PlacementActor(X->Token);
        if (!TestNotNull(TEXT("client 0's C2 actor"), A)) return;
        ClaimLost(S->R[0], TEXT("seat"), {ESCGrantKind::ShipSeat, (X->Handle << 24) | PilotLocal(*X)});
        ClaimLost(S->R[1], TEXT("keep"), {ESCGrantKind::Garage, 0x5EED00A500000021ull});
        int32 Door = INDEX_NONE;
        for (int32 I = 0; I < A->Doors.Num() && Door == INDEX_NONE; ++I)
            if (A->Doors[I].Rig && !A->IsLiftDriven(A->Doors[I].Rig.Get())) Door = I;
        if (!TestTrue(TEXT("a door of client 0's C2"), Door != INDEX_NONE)) return;
        const FSCGrantKey K = SCGrants::DoorKey(*A, Door);
        TestTrue(TEXT("the door keyed under the handle"), K.Kind == ESCGrantKind::ShipDoor);
        S->Values.Add(TEXT("door.key"), K.Id);
        S->Values.Add(TEXT("door.done"), 0);
        A->RequestDoorGrant(Door, A->IsDoorOpen(Door) ? ESCShipDoorAction::Close : ESCShipDoorAction::Open, A->ShipLinkPlayer(), {},
                            [S](const FString&) { S->Values.Add(TEXT("door.done"), 1); }, false);
    });
    Step(this, TEXT("the grants held and the door written"), 30, [S] {
        FSCGrantView V;
        return Decided(S->R[0], TEXT("seat")) && Decided(S->R[1], TEXT("keep")) && S->Values.FindRef(TEXT("door.done")) == 1 &&
               S->R[1]->G()->Read({ESCGrantKind::ShipDoor, S->Values[TEXT("door.key")]}, V) && V.Value != 0;
    });
    Do([this, S] {
        TestTrue(TEXT("client 0 holds its C2's pilot seat"), S->R[0]->Outcomes[TEXT("seat")].bGranted);
        TestTrue(TEXT("client 1 holds its own grant"), S->R[1]->Outcomes[TEXT("keep")].bGranted);
    });
    Do([S, GI0] {
        S->Values.Add(TEXT("epoch"), S->R[0]->Sim()->SessionEpoch());
        *GI0 = S->R[0]->W->GetGameInstance();
        GEngine->Exec(S->R[0]->W.Get(), *FString::Printf(TEXT("open %s"), Map));
    });
    Step(this, TEXT("client 0's scenario failed for its world"), 120, [GI0] {
        const UUCScenarioSubsystem* Sc = GI0->IsValid() ? (*GI0)->GetSubsystem<UUCScenarioSubsystem>() : nullptr;
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed;
    });
    Step(this, TEXT("client 0's session settled"), 60, [GI0] {
        const UUCSimSubsystem* Sim = GI0->IsValid() ? (*GI0)->GetSubsystem<UUCSimSubsystem>() : nullptr;
        return Sim && !Sim->IsOpening();
    });
    Do([this, S, GI0] {
        const UUCScenarioSubsystem* Sc = (*GI0)->GetSubsystem<UUCScenarioSubsystem>();
        TestEqual(TEXT("client 0's run failed with what happened"), Sc->GetProblem(), FString(TEXT("the world changed while the scenario ran")));
        UUCSimSubsystem* Sim = (*GI0)->GetSubsystem<UUCSimSubsystem>();
        TestFalse(TEXT("client 0's bundle session closed with its run"), Sim->HasSession() && Sim->IsBundle());
        TestTrue(TEXT("client 0 back on the legacy session"), Sim->HasSession() && !Sim->IsBundle() && Sim->SessionEpoch() != S->Values[TEXT("epoch")]);
        TestEqual(TEXT("no placement of the failed run remains"), LedgerOf(Sim).All().Num(), 0);
        const UUCScenarioSubsystem* Other = UUCScenarioSubsystem::Get(S->R[1]->W.Get());
        TestTrue(TEXT("client 1's scenario still running"), Other && Other->GetState() == UUCScenarioSubsystem::EState::Running);
        // Review r5 #10: the departing handle's value removed (client 1 reads the lease as any observer), the holder of its
        // seat told of the loss once, and client 1's own grant held throughout.
        FSCGrantView V;
        TestTrue(TEXT("the value written under the retired handle is gone"), S->R[1]->G()->Read({ESCGrantKind::ShipDoor, S->Values[TEXT("door.key")]}, V) && V.Value == 0);
        TestEqual(TEXT("client 0's seat holder told of its loss once"), S->R[0]->Values.FindRef(TEXT("seat.lost")), uint64(1));
        FSCGrantView Keep;
        const FSCGrantKey KeepKey{ESCGrantKind::Garage, 0x5EED00A500000021ull};
        TestTrue(TEXT("client 1's grant still held"), S->R[1]->G()->Holds(KeepKey) && S->R[1]->G()->Read(KeepKey, Keep) && Keep.Holder == S->R[1]->Sim()->Actor());
        TestEqual(TEXT("client 1's grant never reported lost"), S->R[1]->Values.FindRef(TEXT("keep.lost")), uint64(0));
        Claim(S->R[1], TEXT("own"), {ESCGrantKind::Garage, 0x5EED00A100000005ull});
    });
    Step(this, TEXT("client 1's claim decided"), 30, [S] { return Decided(S->R[1], TEXT("own")); });
    Do([this, S] {
        TestTrue(TEXT("client 1 plays on: its own claim granted"), S->R[1]->Outcomes[TEXT("own")].bGranted);
        S->R[1]->G()->Release({ESCGrantKind::Garage, 0x5EED00A100000005ull});
        S->R[1]->G()->Release({ESCGrantKind::Garage, 0x5EED00A500000021ull});
    });
    EndTwo(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELinkedCargoTest, "UnrealCitizen.Sim.Identity.PIE.LinkedCargo", Flags)
bool FUCIdentityPIELinkedCargoTest::RunTest(const FString&)
{
    // Review r4 #10: a strict door's cargo open arms only the relock of the door its accepted transition names. The doors its
    // links play (the C2's front hatch reaches the front doors and the ramp) are presentation: a linked door rendered locked
    // while the registrar has it unlocked is not armed, and client 0 writes nothing to it.
    if (!NeedsC2(*this, TEXT("linked cargo"))) return true;
    const TSharedRef<FTwo> S = MakeShared<FTwo>();
    BeginTwo(this, S);
    auto E0 = [S]() { return S->Env(0); };
    auto Src = [S]() { return int32(int64(S->Values.FindRef(TEXT("src")))); };
    auto Dst = [S]() { return int32(int64(S->Values.FindRef(TEXT("dst")))); };
    Do([this, S, E0] {
        ASCVehicle* A = E0();
        int32 Source = INDEX_NONE, Target = INDEX_NONE;
        for (int32 I = 0; I < A->Doors.Num() && Source == INDEX_NONE; ++I)
        {
            if (!A->Doors[I].Rig || A->IsLiftDriven(A->Doors[I].Rig.Get()) || !A->IsStrictDoor(I)) continue;
            for (const FSCItemPortLink& L : A->Doors[I].PortLinks)
            {
                bool bOpen = false, bToggle = false, bTOpen = false, bTToggle = false;
                if (!FSCInteractionNetwork::DoorVerb(L.SourceSlot, bOpen, bToggle) || !bOpen || bToggle) continue;
                if (!FSCInteractionNetwork::DoorVerb(L.TargetSlot, bTOpen, bTToggle) || !bTOpen || bTToggle) continue;
                const TWeakObjectPtr<USCRigComponent>* Rig = A->PortRigs.Find(L.TargetPort);
                const int32 T = Rig ? A->DoorForRig(Rig->Get()) : INDEX_NONE;
                if (T == INDEX_NONE || T == I || A->IsLiftDriven(A->Doors[T].Rig.Get())) continue;
                Source = I;
                Target = T;
                break;
            }
        }
        S->Values.Add(TEXT("src"), uint64(int64(Source)));
        S->Values.Add(TEXT("dst"), uint64(int64(Target)));
        if (!TestTrue(TEXT("a strict door whose Open link plays another door"), Source != INDEX_NONE)) return;
        A->RequestDoorGrant(Source, ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Source, ESCShipDoorAction::Lock, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Target, ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Target, ESCShipDoorAction::Unlock, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("the source closed and locked, the linked door closed and unlocked"), 30, [S, E0, Src, Dst] {
        bool bOpen = true, bLocked = false, bTOpen = true, bTLocked = true;
        return !E0()->IsDoorGrantPending(Src()) && !E0()->IsDoorGrantPending(Dst()) && SharedBits(S, SCGrants::DoorKey(*E0(), Src()), bOpen, bLocked) &&
               !bOpen && bLocked && SharedBits(S, SCGrants::DoorKey(*E0(), Dst()), bTOpen, bTLocked) && !bTOpen && !bTLocked;
    });
    Do([S, E0, Src, Dst] {
        ASCVehicle* A = E0();
        A->SetDoorLocked(Dst(), true); // rendered locked, the registrar unlocked
        A->SetCargoRelockForTests(Dst(), false);
        // The source's own relock (armed by its accepted transition) waits while the test reads: a door in use is a local veto.
        const int32 Door = Src();
        ASCVehicle::AddDoorUseQuery(TEXT("linked"), [A, Door](const ASCVehicle& V, int32 I) { return &V == A && I == Door ? FString(TEXT("test")) : FString(); });
        // Client 0's own writes to the linked door, observed at the production write site (client 1's cargo access may
        // open the same shared door: the registrar's epoch alone would not say who wrote).
        const int32 Linked = Dst();
        S->Values.Add(TEXT("dst.writes"), 0);
        ASCVehicle::PresentedWriteTestHook = [S, A, Linked](const ASCVehicle& V, int32 I) {
            if (&V == A && I == Linked) ++S->Values.FindOrAdd(TEXT("dst.writes"));
            return false;
        };
        A->FencedDoorPlay(Src(), true, A->ShipLinkPlayer(), true); // the owner's cargo access
        S->Values.Add(TEXT("t"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    Step(this, TEXT("the cargo open decided, then two seconds"), 30, [S, E0, Src, Dst] {
        if (E0()->HasCargoRelock(Dst())) S->Values.Add(TEXT("dst.armed"), 1);
        return !E0()->IsDoorGrantPending(Src()) && uint64(FPlatformTime::Seconds() * 1000.0) > S->Values[TEXT("t")] + 2000;
    });
    Do([this, S, E0, Src] {
        ASCVehicle* A = E0();
        bool bOpen = false, bLocked = true;
        TestTrue(TEXT("the source's cargo open accepted (open and unlocked)"), SharedBits(S, SCGrants::DoorKey(*A, Src()), bOpen, bLocked) && bOpen && !bLocked);
        TestEqual(TEXT("the linked door's relock never armed by its playback"), S->Values.FindRef(TEXT("dst.armed")), uint64(0));
        TestEqual(TEXT("client 0 wrote nothing to the linked door (no relock of it)"), S->Values.FindRef(TEXT("dst.writes")), uint64(0));
    });
    Do([] {
        ASCVehicle::RemoveDoorUseQuery(TEXT("linked"));
        ASCVehicle::PresentedWriteTestHook = nullptr;
    }, true);
    EndTwo(this);
    return true;
}

namespace
{
/** The 256-row evidence (§7.1) for Entities: content seats from one bundle, rows from the production builder. A ship
 *  the writer refuses has no content seats: it is reported as an outstanding gate (UCSHIP_ROWS skipped: ...), never
 *  witnessed from its own routes (review r3 #13). */
bool ShipRowsFor(FAutomationTestBase* Test, const TArray<FString>& Entities)
{
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
    const FString Writer = FPaths::Combine(Root, TEXT("target/debug/scviewer.exe"));
    if (FParse::Param(FCommandLine::Get(), TEXT("SCNoArchive")) || !FPaths::FileExists(Writer))
    {
        Test->AddInfo(TEXT("UCSHIP_ROWS skipped: needs the archive and target/debug/scviewer.exe"));
        return true;
    }
    struct FShip
    {
        FString Entity;
        int32 Instance = 0;
        TArray<TPair<uint32, FString>> Seats;
        bool bPack = false;
        FString WriterError;
    };
    const TSharedRef<TArray<FShip>> Ships = MakeShared<TArray<FShip>>();
    for (const FString& E : Entities) Ships->Add({E});
    const TSharedRef<TWeakObjectPtr<UWorld>> World = MakeShared<TWeakObjectPtr<UWorld>>();
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    // The content: the route's bundle (the Golem and the sections the rules require; a vehicle pack alone does not open)
    // with the vehicle packs of the ships it lacks, merged by the writer's sim-pack-merge.
    const FString Dir = FPaths::Combine(Root, TEXT("out/f9/rows"));
    IFileManager::Get().MakeDirectory(*Dir, true);
    const FString RouteBundle = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("SCPacks/phase1_route/bundle.ucpack"));
    if (!FPaths::FileExists(RouteBundle))
    {
        Test->AddInfo(TEXT("UCSHIP_ROWS skipped: needs phase1_route prepared (its bundle)"));
        return true;
    }
    FString MergeArgs = FString::Printf(TEXT("sim-pack-merge \"%s\" \"%s\""), *FPaths::Combine(Dir, TEXT("rows.ucpack")), *FPaths::ConvertRelativePathToFull(RouteBundle));
    for (FShip& S : *Ships)
    {
        if (S.Entity == TEXT("DRAK_Golem")) continue; // in the route's bundle
        const FString Out = FPaths::Combine(Dir, S.Entity + TEXT(".ucpack"));
        int32 Code = -1;
        FString StdOut, StdErr;
        FPlatformProcess::ExecProcess(*Writer, *FString::Printf(TEXT("sim-pack \"%s\" \"%s\""), *S.Entity, *Out), &Code, &StdOut, &StdErr, *Root);
        if (Code != 0)
        {
            S.WriterError = (StdErr + StdOut).TrimStartAndEnd().Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" | "));
            Test->AddInfo(FString::Printf(TEXT("UCSHIP_ROWS skipped: %s: the writer refuses its vehicle pack: %s"), *S.Entity, *S.WriterError));
            continue;
        }
        MergeArgs += FString::Printf(TEXT(" \"%s\""), *Out);
    }
    {
        int32 Code = -1;
        FString StdOut, StdErr;
        FPlatformProcess::ExecProcess(*Writer, *MergeArgs, &Code, &StdOut, &StdErr, *Root);
        TArray<uint8> Bytes;
        if (Test->TestEqual(FString::Printf(TEXT("the merge (%s)"), *StdErr.TrimStartAndEnd()), Code, 0) &&
            FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(Dir, TEXT("rows.ucpack"))))
        {
            // The pack digest the writer states (its last line: "<path> <size> bytes <digest> sections=<n>").
            UcConfig Cfg = UCSim::ToyConfig(UC_OFFLINE);
            TArray<FString> Lines, Words;
            StdOut.ParseIntoArrayLines(Lines);
            if (Lines.Num()) Lines.Last().ParseIntoArrayWS(Words);
            const int32 At = Words.IndexOfByKey(TEXT("bytes"));
            const FString Hex = Words.IsValidIndex(At + 1) ? Words[At + 1] : FString();
            Test->TestTrue(FString::Printf(TEXT("the merged pack's digest (%s)"), *Hex), Hex.Len() == 64 && HexToBytes(Hex, Cfg.pack_digest) == 32);
            uint32 OpenCode = 0;
            TUniquePtr<FUCSimSession> Session = FUCSimSession::CreateWithPack(Cfg, Bytes, false, OpenCode);
            if (Test->TestEqual(FString::Printf(TEXT("the merged bundle opens (%s)"), UCSim::CodeName(OpenCode)), OpenCode, uint32(UC_OK)) && Session)
            {
                for (FShip& S : *Ships)
                    if (const TOptional<UCCanon::FCanonContent> V = UCCanon::FContentReader::Vehicle(*Session, S.Entity))
                        S.bPack = UCShipRows::ContentSeats(*Session, V->Ordinal(), S.Seats);
                Session->Close();
            }
        }
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(Test, TEXT("PIE"), 300, [World] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() == 1) *World = W[0];
        return W.Num() == 1;
    });
    // A scenario's own load resets the viewer's instances: the ships are spawned once it runs (or with none, the viewer idle).
    Step(Test, TEXT("the scenario running, the viewer idle"), 900, [World] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(World->Get());
        const USCViewerSubsystem* V = USCViewerSubsystem::Get(World->Get());
        const bool bScenario = !Sc || Sc->GetState() == UUCScenarioSubsystem::EState::None || Sc->GetState() == UUCScenarioSubsystem::EState::Running;
        return V && bScenario && !V->IsBusy();
    });
    // The C2 and the Golem from their prepared levels, the Gladius by the ad hoc spawn path (imported from the archive).
    Do([World, Ships] {
        USCViewerSubsystem* V = USCViewerSubsystem::Get(World->Get());
        double X = 0;
        for (FShip& S : *Ships)
        {
            S.Instance = V->SpawnVehicleInstance(S.Entity, FTransform(FVector(X, 40000.0, 20000.0)), true, USCViewerSubsystem::CookedShipLevel(S.Entity));
            X += 8000.0;
        }
    });
    Step(Test, TEXT("the ships loaded"), 1800, [World, Ships] {
        USCViewerSubsystem* V = USCViewerSubsystem::Get(World->Get());
        if (!V) return false;
        int32 Settled = 0;
        for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
            for (const FShip& S : *Ships)
                if (I.Id == S.Instance && (I.State == ESCVehicleInstanceState::Ready || I.State == ESCVehicleInstanceState::Failed)) ++Settled;
        return Settled == Ships->Num();
    });
    Do([Test, World, Ships] {
        USCViewerSubsystem* V = USCViewerSubsystem::Get(World->Get());
        for (const FShip& S : *Ships)
        {
            const ASCVehicle* A = nullptr;
            for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
                if (I.Id == S.Instance) A = I.Actor.Get();
            if (!Test->TestNotNull(FString::Printf(TEXT("%s: its actor"), *S.Entity), A)) continue;
            // A ship without content seats (the writer refused its pack) is an outstanding gate, reported above: its own
            // routes never stand in for its content.
            if (!S.bPack)
            {
                Test->TestFalse(FString::Printf(TEXT("%s: content seats, or a writer refusal reported"), *S.Entity), S.WriterError.IsEmpty());
                continue;
            }
            const TArray<TPair<uint32, FString>>& Seats = S.Seats;
            TArray<UcShipResource> Rows;
            TMap<FString, uint32> Local;
            FUCShipRowsReport Report;
            const bool bOk = UCShipRows::Build(*A, Seats, Rows, Local, Report);
            Test->AddInfo(FString::Printf(TEXT("UCSHIP_ROWS %s%s %s UC_SHIP_SEAT=%d UC_SHIP_DOOR=%d UC_SHIP_LIFT=%d unmatched=[%s] errors=[%s]"), *S.Entity,
                                    TEXT(""), *Report.Summary(),
                                    Report.Seats, Report.Doors, Report.Lifts, *FString::Join(Report.UnmatchedPoses, TEXT(", ")),
                                    *FString::Join(Report.Errors, TEXT("; "))));
            Test->TestTrue(FString::Printf(TEXT("%s: the builder accepts its actor"), *S.Entity), bOk);
            Test->TestTrue(FString::Printf(TEXT("%s: %d rows <= 256"), *S.Entity, Rows.Num()), Rows.Num() <= int32(UC_SHIP_ROWS_MAX));
            Test->TestEqual(FString::Printf(TEXT("%s: one pilot seat"), *S.Entity), Report.Pilots, 1);
        }
    });
    Do([] { GEditor->RequestEndPlayMap(); }, true);
    Step(Test, TEXT("PIE ended"), 120, [] { return !GEditor->PlayWorld && PieWorlds().IsEmpty(); }, true);
    return true;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEShipRowsTest, "UnrealCitizen.Sim.Identity.PIE.ShipRows", Flags)
bool FUCIdentityPIEShipRowsTest::RunTest(const FString&) { return ShipRowsFor(this, {TEXT("CRUS_Starlifter_C2"), TEXT("DRAK_Golem")}); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEShipRowsGladiusTest, "UnrealCitizen.Sim.Identity.PIE.ShipRowsGladius", Flags)
bool FUCIdentityPIEShipRowsGladiusTest::RunTest(const FString&) { return ShipRowsFor(this, {TEXT("AEGS_Gladius")}); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERestartRefusedTest, "UnrealCitizen.Sim.Identity.PIE.RestartRefused", Flags)
bool FUCIdentityPIERestartRefusedTest::RunTest(const FString&)
{
    // Review r4 #2: a restart's replacement bundle refused — on arrival (a missing or incompatible pack) or at once after the
    // old session closed (a configuration failure) — fails the scenario that owns the session: never Running without one.
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("SCENARIO_FAILED"), EAutomationExpectedErrorFlags::Contains, 2);
    AddExpectedError(TEXT("UCSIM_SESSION bundle refused"), EAutomationExpectedErrorFlags::Contains, 2);
    for (const bool bSync : {false, true})
    {
        const TSharedRef<FRun> R = MakeShared<FRun>();
        const FString Tag = bSync ? TEXT("at once") : TEXT("on arrival");
        Begin(this, R);
        Do([this, R, bSync, Tag] {
            R->Values.Add(TEXT("epoch"), R->Sim()->SessionEpoch());
            UUCSimSubsystem::RefuseNextOpenForTests(UC_INCOMPATIBLE, bSync);
            TestEqual(*(Tag + TEXT(": the restart's open started (refused later) or refused at once")), EntryRestart(R->Sim()), !bSync);
        });
        Step(this, Tag + TEXT(": the scenario failed with the refused open"), 60, [R] {
            const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
            return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed;
        });
        Do([this, R, Tag] {
            const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
            TestTrue(FString::Printf(TEXT("%s: the failure names the refused open (%s)"), *Tag, Sc ? *Sc->GetProblem() : TEXT("-")),
                     Sc && Sc->GetProblem().Contains(TEXT("did not open")) && Sc->GetProblem().Contains(TEXT("incompatible")));
            const UUCSimSubsystem* S = R->Sim();
            TestFalse(*(Tag + TEXT(": no bundle session")), S && S->HasSession() && S->IsBundle());
        });
        // Review r5 #15: the row's postcondition: the instance back on the legacy session.
        Step(this, Tag + TEXT(": the legacy session restored"), 30, [R] {
            const UUCSimSubsystem* S = R->Sim();
            return S && S->HasSession() && !S->IsBundle() && !S->HasFailed() && !S->IsOpening();
        });
        Do([] { UUCSimSubsystem::RefuseNextOpenForTests(0, false); }, true);
        End(this);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEPendingFailEpochTest, "UnrealCitizen.Sim.Identity.PIE.PendingFailEpoch", Flags)
bool FUCIdentityPIEPendingFailEpochTest::RunTest(const FString&)
{
    // Review r4 #7, #8: a failure requested inside a ledger operation (a teardown's release answered UC_POISONED: the
    // arbiter's deferred failure and the instance's pending one), then a restart before the next latch: both belong to the
    // closed session and are discarded; the replacement opens and stays open, its arbiter bound and not failed, a claim
    // granted; the seat held in the closed session is reported lost to its holder once.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 360); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        ClaimLost(R, TEXT("seat"), {ESCGrantKind::ShipSeat, (X->Handle << 24) | PilotLocal(*X)});
    });
    Step(this, TEXT("the seat decided"), 30, [R] { return Decided(R, TEXT("seat")); });
    Do([this, R] {
        TestTrue(TEXT("the seat held"), R->Outcomes[TEXT("seat")].bGranted);
        R->G()->InjectSubmitCode(UC_POISONED, 1); // the teardown's release
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
        TestTrue(TEXT("the arbiter's failure deferred (inside the ledger operation)"), R->G()->HasDeferredFail());
        R->Values.Add(TEXT("epoch"), R->Sim()->SessionEpoch());
        TestTrue(TEXT("restart before the next latch"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the replacement open"), 300, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->IsBundle() && S->SessionEpoch() != R->Values[TEXT("epoch")] && S->View().Tick > 30 && R->G()->IsOpen();
    });
    Do([R] { R->Values.Add(TEXT("t"), uint64(FPlatformTime::Seconds() * 1000.0)); });
    Step(this, TEXT("two seconds of latches"), 10, [R] { return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t")] + 2000; });
    Do([this, R] {
        const UUCSimSubsystem* S = R->Sim();
        TestTrue(TEXT("the replacement still open, not failed (the old session's failure discarded)"), S && S->HasSession() && !S->HasFailed());
        TestFalse(TEXT("the arbiter not failed"), R->G()->HasFailed());
        TestFalse(TEXT("no deferred failure carried over"), R->G()->HasDeferredFail());
        TestEqual(TEXT("the closed session's seat reported lost once"), R->Values.FindRef(TEXT("seat.lost")), uint64(1));
        ClaimLost(R, TEXT("after"), {ESCGrantKind::Garage, 0x5EED00A100000004ull});
    });
    Step(this, TEXT("a claim on the replacement decided"), 30, [R] { return Decided(R, TEXT("after")); });
    Do([this, R] {
        TestTrue(TEXT("granted on the replacement"), R->Outcomes[TEXT("after")].bGranted);
        R->G()->Release({ESCGrantKind::Garage, 0x5EED00A100000004ull});
    });
    End(this);
    return true;
}

namespace
{
/** Review r5 #14: one HTTP request to an RPC server this test starts on the PIE game instance (the game's routes, the
 *  server's responder): the status line as the client sees it. Sent and read without blocking the game thread. */
struct FHttpProbe
{
    TStrongObjectPtr<USCRpcSubsystem> Rpc;
    int32 Port = 0;
    FSocket* Socket = nullptr;
    TArray<uint8> Answer;
    double Started = 0, Finished = 0;
    int32 Code = 0;
    FString Text;
    ~FHttpProbe()
    {
        if (Socket) ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
        if (Rpc) Rpc->StopServer();
    }
};
bool StartProbeServer(FAutomationTestBase& T, const TSharedRef<FHttpProbe>& H, UWorld* World)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    TSharedRef<FInternetAddr> Addr = Sockets->CreateInternetAddr();
    Addr->SetLoopbackAddress();
    Addr->SetPort(0);
    if (FSocket* S = Sockets->CreateSocket(NAME_Stream, TEXT("UCIdentityPIE.Port"), Addr->GetProtocolType()))
    {
        if (S->Bind(*Addr)) H->Port = S->GetPortNo();
        Sockets->DestroySocket(S);
    }
    H->Rpc.Reset(NewObject<USCRpcSubsystem>(World->GetGameInstance()));
    return T.TestTrue(TEXT("an RPC server on the PIE game instance"), H->Port > 0 && H->Rpc->StartServer(H->Port, false));
}
/** POST Body to Path (sent now; HttpAwait reads the answer). */
void HttpSend(FAutomationTestBase* T, const TSharedRef<FHttpProbe>& H, TFunction<FString()> Path, TFunction<FString()> Body)
{
    Do([T, H, Path, Body] {
        ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
        TSharedRef<FInternetAddr> Addr = Sockets->CreateInternetAddr();
        Addr->SetLoopbackAddress();
        Addr->SetPort(H->Port);
        H->Code = 0;
        H->Answer.Reset();
        H->Socket = Sockets->CreateSocket(NAME_Stream, TEXT("UCIdentityPIE.Http"), Addr->GetProtocolType());
        if (!H->Socket || !H->Socket->Connect(*Addr))
        {
            T->AddError(TEXT("could not connect to the probe server"));
            return;
        }
        const FString B = Body();
        const FTCHARToUTF8 BodyUtf8(*B);
        const FString Req = FString::Printf(TEXT("POST %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n%s"),
                                            *Path(), H->Port, BodyUtf8.Length(), *B);
        const FTCHARToUTF8 Utf8(*Req);
        int32 Sent = 0;
        H->Socket->Send(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Sent);
        H->Socket->SetNonBlocking(true);
        H->Started = FPlatformTime::Seconds();
    });
}
/** The status lands in H->Code once the answer is complete (H->Finished: when). */
void HttpAwait(FAutomationTestBase* T, const TSharedRef<FHttpProbe>& H, const FString& What)
{
    Step(T, What, 20, [H] {
        if (!H->Socket) return true;
        uint32 Waiting = 0;
        while (H->Socket->HasPendingData(Waiting) && Waiting > 0)
        {
            uint8 Buffer[4096];
            int32 Read = 0;
            if (!H->Socket->Recv(Buffer, sizeof(Buffer), Read) || Read <= 0) break;
            H->Answer.Append(Buffer, Read);
        }
        const FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(H->Answer.GetData()), H->Answer.Num());
        H->Text = FString(Conv.Length(), Conv.Get());
        const int32 HeadEnd = H->Text.Find(TEXT("\r\n\r\n"));
        if (HeadEnd == INDEX_NONE) return false;
        int32 Length = 0;
        if (const int32 At = H->Text.Find(TEXT("content-length:"), ESearchCase::IgnoreCase); At != INDEX_NONE && At < HeadEnd) Length = FCString::Atoi(*H->Text.Mid(At + 15));
        if (H->Text.Len() - (HeadEnd + 4) < Length) return false;
        H->Code = FCString::Atoi(*H->Text.Mid(H->Text.Find(TEXT(" ")) + 1));
        H->Finished = FPlatformTime::Seconds();
        ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(H->Socket);
        H->Socket = nullptr;
        return true;
    });
}
/** POST Body to Path; the status lands in H->Code once the answer is complete (a Step waits for it). */
void HttpPost(FAutomationTestBase* T, const TSharedRef<FHttpProbe>& H, const FString& What, TFunction<FString()> Path, TFunction<FString()> Body)
{
    HttpSend(T, H, MoveTemp(Path), MoveTemp(Body));
    HttpAwait(T, H, What);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDespawnTest, "UnrealCitizen.Sim.Identity.PIE.Despawn", Flags)
bool FUCIdentityPIEDespawnTest::RunTest(const FString&)
{
    // Review r4 #3: a placement's actor removed by the viewer — /ship/despawn's DestroyVehicleInstance, or a viewer reset
    // (an unload) — is the placement's teardown: retired and Gone, the id free again (a new placement under it takes
    // generation 2). Before, the registered incarnation stayed live with its actor gone.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 420); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        R->Values.Add(TEXT("instance"), uint64(X->Presentation));
        USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        TestTrue(TEXT("the despawn route's call accepted"), V && V->DestroyVehicleInstance(X->Presentation));
    });
    Step(this, TEXT("despawn: Gone"), 60, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Gone); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        const int32 Old = int32(R->Values[TEXT("instance")]);
        const USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        TestFalse(TEXT("despawn: the actor removed"), V && V->GetVehicleInstances().ContainsByPredicate([Old](const FSCVehicleInstanceInfo& I) { return I.Id == Old; }));
        TestTrue(TEXT("despawn: retired (one destroy, no handle)"), X->DestroyAttempts == 1 && X->Handle == 0);
        TestEqual(TEXT("despawn: the id free"), LedgerOf(R->Sim()).Holder(X->Id), uint64(0));
        PlaceGolem(this, R, TEXT("again"), 420, X->Id);
    });
    Step(this, TEXT("the id placed again"), 300, [R] { return Is(R, TEXT("again"), EUCPlacementState::Live); });
    Do([this, R] {
        TestEqual(TEXT("the same id, generation 2"), P(R, TEXT("again"))->Generation, uint64(2));
        PlaceGolem(this, R, TEXT("direct"), 520);
    });
    // Review r5 #7: the actor destroyed directly while the viewer still lists its instance (Ready, its actor gone).
    Step(this, TEXT("direct: live"), 300, [R] { return Is(R, TEXT("direct"), EUCPlacementState::Live); });
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("direct")]);
        if (!TestNotNull(TEXT("direct: its actor"), A)) return;
        const int32 Instance = P(R, TEXT("direct"))->Presentation;
        A->Destroy();
        const USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        TestTrue(TEXT("direct: the viewer still lists the instance"), V && V->GetVehicleInstances().ContainsByPredicate([Instance](const FSCVehicleInstanceInfo& I) { return I.Id == Instance; }));
    });
    Step(this, TEXT("direct: Gone"), 60, [R] { return Is(R, TEXT("direct"), EUCPlacementState::Gone); });
    Do([this, R] { PlaceGolem(this, R, TEXT("reset"), 470); });
    Step(this, TEXT("reset: live"), 300, [R] { return Is(R, TEXT("reset"), EUCPlacementState::Live); });
    // Review r5 #14: a stale placement reference is 409 Conflict on the wire (a Gone token; another session epoch).
    const TSharedRef<FHttpProbe> H = MakeShared<FHttpProbe>();
    Do([this, R, H] { StartProbeServer(*this, H, R->W.Get()); });
    auto DestroyBody = [R](uint64 Epoch, const FString& Key) {
        return FString::Printf(TEXT("{\"session_epoch\":\"%llu\",\"placement\":\"%llu\"}"), (unsigned long long)Epoch, (unsigned long long)R->Tokens.FindRef(Key));
    };
    HttpPost(this, H, TEXT("409: a Gone token"), [] { return FString(TEXT("/sim/ship/destroy")); }, [R, DestroyBody] { return DestroyBody(R->Sim()->SessionEpoch(), TEXT("direct")); });
    Do([this, H] { TestEqual(FString::Printf(TEXT("a Gone token: HTTP 409 (%s)"), *H->Text.Left(200)), H->Code, 409); });
    HttpPost(this, H, TEXT("409: another session epoch"), [] { return FString(TEXT("/sim/ship/destroy")); }, [R, DestroyBody] { return DestroyBody(R->Sim()->SessionEpoch() + 1000, TEXT("reset")); });
    Do([this, H] { TestEqual(FString::Printf(TEXT("another epoch: HTTP 409 (%s)"), *H->Text.Left(200)), H->Code, 409); });
    Do([H] {
        if (H->Rpc) H->Rpc->StopServer();
        H->Rpc.Reset();
    }, true);
    Do([R] {
        if (USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get())) V->Unload(); // a viewer reset: every extra instance goes
    });
    Step(this, TEXT("reset: both Gone"), 60, [R] { return Is(R, TEXT("reset"), EUCPlacementState::Gone) && Is(R, TEXT("again"), EUCPlacementState::Gone); });
    Do([this, R] {
        // Review r5 #15: the run does not depend on its placements' actors.
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        TestTrue(TEXT("the scenario still Running after the unload"), Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running);
    });
    End(this);
    return true;
}

namespace
{
ASCFirstPersonCharacter* MeOf(const TSharedRef<FRun>& R)
{
    const USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
    return V ? V->GetFirstPerson() : nullptr;
}
/** One PIE client on c2_hangar's strict bundle session, its scenario running, the first person there and the frame of its
 *  environment in R->Frame. */
void BeginC2(FAutomationTestBase* T, const TSharedRef<FRun>& R)
{
    BeginAny(T, R);
    Step(T, TEXT("the scenario running"), 900, [R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running && MeOf(R);
    });
    Do([T, R] {
        T->TestTrue(TEXT("a strict bundle session"), R->Sim()->IsStrict() && R->Sim()->IsBundle());
        FUCSimSession* S = SessionOf(R->Sim());
        uint32 N = 0;
        S->ContentCount(UC_CONTENT_ENVIRONMENT, N);
        for (uint32 I = 0; I < N && !R->Frame; ++I)
        {
            UcContentItem It;
            if (S->ContentItem(UC_CONTENT_ENVIRONMENT, I, It) == UC_OK) R->Frame = It.frame;
        }
        T->TestTrue(TEXT("an environment's frame"), R->Frame != 0);
    });
}
/** The first person at a C2's pilot seat access point (vehicle-relative, as the grant tests' C2), aiming at it. */
void ApproachPilot(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& Key)
{
    Do([T, R, Key] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens.FindRef(Key));
        if (!T->TestNotNull(*(Key + TEXT(": the actor")), A)) return;
        T->TestTrue(*(Key + TEXT(": explored")), MeOf(R)->Explore(A));
        GEngine->Exec(R->W.Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
        GEngine->Exec(R->W.Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
        R->Values.Add(Key + TEXT(".aim"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    Step(T, Key + TEXT(": aimed at the pilot seat"), 10, [R, Key] {
        return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[Key + TEXT(".aim")] + 1500 && MeOf(R)->GetFocusedSeatId() != 0;
    });
}
/** A test host for the application's RPC routes (SCRpcExtension.h): the route's reply, answered inside the call. */
struct FRouteHost final : ISCRpcHost
{
    UWorld* W = nullptr;
    UWorld* World() const override { return W; }
    void Defer(const FString&, double, FPoll) override {}
};
TSharedPtr<FJsonObject> CallRoute(UWorld* World, const FString& Path, const TSharedPtr<FJsonObject>& Body)
{
    FRouteHost Host;
    Host.W = World;
    TSharedPtr<FJsonObject> Out;
    for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All())
    {
        TMap<FString, ISCRpcExtension::FRoute> Routes;
        X->Routes(Routes);
        if (const ISCRpcExtension::FRoute* Route = Routes.Find(Path)) (*Route)(Body, Host, [&Out](const TSharedPtr<FJsonObject>& B) { Out = B; });
    }
    return Out;
}
FString HexId(uint64 V) { return FString::Printf(TEXT("%016llx"), (unsigned long long)V); }
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEPendingSeatTest, "UnrealCitizen.Sim.Identity.PIE.PendingSeat", Flags)
bool FUCIdentityPIEPendingSeatTest::RunTest(const FString&)
{
    // Review r4 #4: a placed C2 whose registration is held busy (UC_BUSY retried, no handle yet) refuses the first person's
    // seat claim (before: its seats went to the immediate arbiter and the character sat down in an unregistered ship); once
    // registered, the same seat is claimed under the handle. Review r4 #15: the focused seat, /grants/keys and /grants/view
    // name the keys and kinds the interactions use (ShipSeat and ShipDoor under the handle).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar"))
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (pending registration)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginC2(this, R);
    Do([this, R] {
        LedgerOf(R->Sim()).InjectRegisterBusy(1000000);
        PlaceGolem(this, R, TEXT("c2"), 440, 0, false, TEXT("CRUS_Starlifter_C2"));
    });
    Step(this, TEXT("the actor ready, its registration held busy"), 600, [R] {
        const FUCPlacement* X = P(R, TEXT("c2"));
        return X && X->bAwaitingRegister && R->Sim()->PlacementActor(X->Token);
    });
    // Review r5 #2: the C2's own lift button pressed (the first person's press path) while the registration is held: the
    // press is refused whole (before: delivered with the immediate arbiter, the lift called and its gateway played).
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        if (!TestTrue(TEXT("the C2's lift"), A && A->Lifts.Num() > 0)) return;
        const FSCLift& L = *A->Lifts[0];
        R->Values.Add(TEXT("lift.at"), uint64(L.CurrentStop));
        R->Values.Add(TEXT("lift.target"), uint64(int64(L.TargetStop)));
        int32 Gate = INDEX_NONE;
        if (!L.GatewayDoors.IsEmpty()) Gate = A->DoorForRig(L.GatewayDoors[0].Rig.Get());
        R->Values.Add(TEXT("gate"), uint64(int64(Gate)));
        // Review r6 #15: the C2's lift has its gateway door (the witness needs it).
        if (!TestTrue(TEXT("the lift's gateway door resolved"), Gate != INDEX_NONE)) return;
        R->Values.Add(TEXT("gate.open"), A->IsDoorOpen(Gate) ? 1 : 0);
        FString Source;
        int32 Call = INDEX_NONE;
        if (!TestTrue(TEXT("the authored RequestSurface press"), FindAuthoredPress(*A, TEXT("RequestSurface"), Source, Call))) return;
        A->SendInteraction(Source, TEXT("RequestSurface"));
    });
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        if (!A) return;
        const FSCLift& L = *A->Lifts[0];
        const int32 Gate = int32(int64(R->Values[TEXT("gate")]));
        TestTrue(TEXT("still awaiting its registration"), P(R, TEXT("c2"))->bAwaitingRegister);
        TestTrue(TEXT("the press refused: the lift called nowhere (no target, nothing queued, idle)"),
                 L.Queue.IsEmpty() && uint64(int64(L.TargetStop)) == R->Values[TEXT("lift.target")] && L.IsIdle() && uint64(L.CurrentStop) == R->Values[TEXT("lift.at")]);
        TestTrue(TEXT("the press refused: its gateway door not played"),
                 Gate != INDEX_NONE && (A->IsDoorOpen(Gate) ? 1u : 0u) == R->Values[TEXT("gate.open")] && !A->IsDoorPlaying(Gate));
    });
    ApproachPilot(this, R, TEXT("c2"));
    Do([this, R] {
        TestTrue(TEXT("still awaiting its registration"), P(R, TEXT("c2"))->bAwaitingRegister);
        R->Values.Add(TEXT("claims"), uint64(MeOf(R)->GetSeatGrant().Claims));
        R->Values.Add(TEXT("denials"), uint64(MeOf(R)->GetSeatGrant().Denials));
        MeOf(R)->Interact();
    });
    // The entry claims its seat once its clips are in and the hands are free (FSCSeatRuntime's Holster phase).
    Step(this, TEXT("the seat claim decided"), 30, [R] {
        const FSCSeatGrantState G = MeOf(R)->GetSeatGrant();
        return uint64(G.Claims) > R->Values[TEXT("claims")] && (G.bHeld || uint64(G.Denials) > R->Values[TEXT("denials")]);
    });
    Do([this, R] {
        const ASCFirstPersonCharacter* Me = MeOf(R);
        TestTrue(TEXT("still awaiting its registration when the claim was decided"), P(R, TEXT("c2"))->bAwaitingRegister);
        TestFalse(TEXT("refused while unregistered: no seat held"), Me->GetSeatGrant().bHeld);
        TestTrue(TEXT("the claim denied"), uint64(Me->GetSeatGrant().Denials) > R->Values[TEXT("denials")]);
        LedgerOf(R->Sim()).InjectRegisterBusy(0);
    });
    Step(this, TEXT("standing again"), 30, [R] { return !MeOf(R)->IsSeatActive(); });
    Step(this, TEXT("registered"), 120, [R] { return Is(R, TEXT("c2"), EUCPlacementState::Live); });
    ApproachPilot(this, R, TEXT("c2"));
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("c2"));
        ASCVehicle* A = R->Sim()->PlacementActor(X->Token);
        const uint64 Pilot = (X->Handle << 24) | PilotLocal(*X);
        TestEqual(TEXT("#15: the focused seat is the key the claim uses (ShipSeat under the handle)"), MeOf(R)->GetFocusedSeatId(), Pilot);
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), SCGrants::KindName(ESCGrantKind::ShipSeat));
        Body->SetStringField(TEXT("id"), HexId(Pilot));
        const TSharedPtr<FJsonObject> View = CallRoute(R->W.Get(), TEXT("/grants/view"), Body);
        TestTrue(TEXT("#15: /grants/view takes ship_seat"), View && View->GetBoolField(TEXT("ok")));
        const TSharedPtr<FJsonObject> Keys = CallRoute(R->W.Get(), TEXT("/grants/keys"), MakeShared<FJsonObject>());
        bool bDoor = false;
        const TArray<TSharedPtr<FJsonValue>>* Ships = nullptr;
        if (A && Keys && Keys->TryGetArrayField(TEXT("ships"), Ships))
            for (const TSharedPtr<FJsonValue>& S : *Ships)
            {
                const TSharedPtr<FJsonObject> O = S->AsObject();
                const TArray<TSharedPtr<FJsonValue>>* Doors = nullptr;
                if (O && int32(O->GetNumberField(TEXT("instance"))) == X->Presentation && O->TryGetArrayField(TEXT("doors"), Doors) && Doors->Num() > 0)
                    bDoor = (*Doors)[0]->AsString() == HexId(SCGrants::DoorKey(*A, 0).Id) && O->GetStringField(TEXT("door_kind")) == TEXT("ship_door");
            }
        TestTrue(TEXT("#15: /grants/keys lists the C2's doors by their ShipDoor keys"), bDoor);
        // Review r5 #13: a known nonzero state read through /grants/view, then a failed read reported as one.
        int32 Door = INDEX_NONE;
        for (int32 I = 0; A && I < A->Doors.Num() && Door == INDEX_NONE; ++I)
            if (A->Doors[I].Rig && !A->IsLiftDriven(A->Doors[I].Rig.Get())) Door = I;
        R->Values.Add(TEXT("view.door"), uint64(int64(Door)));
        if (A && Door != INDEX_NONE)
            A->RequestDoorGrant(Door, A->IsDoorOpen(Door) ? ESCShipDoorAction::Close : ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
        R->Values.Add(TEXT("claims"), uint64(MeOf(R)->GetSeatGrant().Claims));
    });
    Step(this, TEXT("the door written"), 30, [R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        return !A || int64(R->Values[TEXT("view.door")]) < 0 || !A->IsDoorGrantPending(int32(int64(R->Values[TEXT("view.door")])));
    });
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        const int32 Door = int32(int64(R->Values[TEXT("view.door")]));
        if (!TestTrue(TEXT("#13: a door to read"), A && Door != INDEX_NONE)) return;
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), SCGrants::KindName(ESCGrantKind::ShipDoor));
        Body->SetStringField(TEXT("id"), HexId(SCGrants::DoorKey(*A, Door).Id));
        const TSharedPtr<FJsonObject> Good = CallRoute(R->W.Get(), TEXT("/grants/view"), Body);
        double Value = 0, Epoch = 0;
        TestTrue(TEXT("#13: /grants/view of a written door: ok, its value and epoch"), Good && Good->GetBoolField(TEXT("ok")) && Good->TryGetNumberField(TEXT("value"), Value) &&
                                                                                          Good->TryGetNumberField(TEXT("epoch"), Epoch) && Value != 0 && Epoch > 0);
        R->G()->InjectViewCode(UC_BUSY); // a read that did not happen (non-terminal: the session goes on)
        const TSharedPtr<FJsonObject> Bad = CallRoute(R->W.Get(), TEXT("/grants/view"), Body);
        TestTrue(TEXT("#13: a failed read is reported, not a zero view"), Bad && !Bad->GetBoolField(TEXT("ok")));
        MeOf(R)->Interact();
    });
    Step(this, TEXT("seated under the handle"), 90, [R] { return MeOf(R)->GetSeatGrant().bHeld && MeOf(R)->GetOccupiedSeatRole() == ESCSeatRole::Driver; });
    Do([this, R] {
        // Review r5 #17: the completed strict claim's kind in /grants/state's recent records.
        const TSharedPtr<FJsonObject> State = CallRoute(R->W.Get(), TEXT("/grants/state"), MakeShared<FJsonObject>());
        const TArray<TSharedPtr<FJsonValue>>* Recent = nullptr;
        bool bShipSeat = false;
        if (State && State->TryGetArrayField(TEXT("recent"), Recent))
            for (const TSharedPtr<FJsonValue>& V : *Recent)
                if (const TSharedPtr<FJsonObject> O = V->AsObject(); O && O->GetStringField(TEXT("kind")) == TEXT("ship_seat") && O->GetStringField(TEXT("op")) == TEXT("claim")) bShipSeat = true;
        TestTrue(TEXT("#17: the strict seat claim's recent record names its kind (ship_seat)"), bShipSeat);
    });
    Do([this, R] {
        const FSCSeatGrantState G = MeOf(R)->GetSeatGrant();
        TestTrue(TEXT("held as the registered ship's seat"), G.SeatKind == ESCGrantKind::ShipSeat && (G.Seat >> 24) == P(R, TEXT("c2"))->Handle);
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("c2")], Error));
    });
    Step(this, TEXT("Gone"), 90, [R] { return Is(R, TEXT("c2"), EUCPlacementState::Gone); });
    Do([R] { LedgerOf(R->Sim()).InjectRegisterBusy(0); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELateClaimTest, "UnrealCitizen.Sim.Identity.PIE.LateClaim", Flags)
bool FUCIdentityPIELateClaimTest::RunTest(const FString&)
{
    // Review r4 #5: the first person's seat entry started once the C2's teardown has started (its leaving step waiting for a
    // release under the handle) never seats: the teardown asks a seat runtime on the ship to leave at every latch (the entry
    // stops before its claim) and the gate refuses a claim made anyway, as it refuses a late door order at once. Before, the
    // claim was granted under the handle still registered, the character sat down, and the teardown waited for that seat
    // forever (OnLeaving asked a seat to leave once). One destroy, Gone.
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar"))
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (a late claim)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginC2(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("c2"), 440, 0, false, TEXT("CRUS_Starlifter_C2")); });
    Step(this, TEXT("live"), 600, [R] { return Is(R, TEXT("c2"), EUCPlacementState::Live); });
    ApproachPilot(this, R, TEXT("c2"));
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("c2"));
        uint32 Other = MAX_uint32;
        for (const UcShipResource& Row : X->Rows)
            if (Row.kind == UC_SHIP_SEAT && !Row.pilot && Other == MAX_uint32) Other = Row.index;
        if (!TestTrue(TEXT("another seat row"), Other != MAX_uint32)) return;
        ClaimLost(R, TEXT("other"), {ESCGrantKind::ShipSeat, (X->Handle << 24) | Other});
    });
    Step(this, TEXT("the other seat decided"), 30, [R] { return Decided(R, TEXT("other")); });
    Do([this, R] {
        TestTrue(TEXT("the other seat held (the teardown waits for its release)"), R->Outcomes[TEXT("other")].bGranted);
        R->Values.Add(TEXT("claims"), uint64(MeOf(R)->GetSeatGrant().Claims));
        R->G()->HoldQueue(true);
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("c2")], Error));
        MeOf(R)->Interact(); // the late entry: its claim is made once its clips are in and the hands are free
        TestTrue(TEXT("the late entry started"), MeOf(R)->IsSeatActive());
        // A late door order on the ship (a write under its handle): refused by the gate, never queued behind the held queue.
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        int32 Door = INDEX_NONE;
        for (int32 I = 0; A && I < A->Doors.Num() && Door == INDEX_NONE; ++I)
            if (A->Doors[I].Rig && !A->IsLiftDriven(A->Doors[I].Rig.Get())) Door = I;
        if (!TestTrue(TEXT("a door of the C2"), Door != INDEX_NONE)) return;
        R->Values.Add(TEXT("door.done"), 0);
        // The door's other end (never satisfied by its rest: a write would be needed).
        const ESCShipDoorAction Action = A->IsDoorOpen(Door) ? ESCShipDoorAction::Close : ESCShipDoorAction::Open;
        A->RequestDoorGrant(Door, Action, A->ShipLinkPlayer(), {}, [R](const FString& Result) {
            R->Values.Add(TEXT("door.done"), 1);
            R->Values.Add(TEXT("door.refused"), Result.IsEmpty() ? 0 : 1);
        }, false);
        TestEqual(TEXT("the late door order answered at once (the queue is held: a write would wait)"), R->Values[TEXT("door.done")], uint64(1));
        TestEqual(TEXT("the late door order refused"), R->Values.FindRef(TEXT("door.refused")), uint64(1));
    });
    // The queue (the other seat's release among it) is held until the late entry has claimed or ended, so the ship is still
    // registered then: the teardown asks a seat runtime on the ship to leave at every latch (an entry stops before its
    // claim), and a claim made anyway is refused by the gate.
    Step(this, TEXT("the late entry claimed or ended"), 30, [R] {
        return uint64(MeOf(R)->GetSeatGrant().Claims) > R->Values[TEXT("claims")] || !MeOf(R)->IsSeatActive();
    });
    Do([R] { R->G()->HoldQueue(false); });
    Step(this, TEXT("Gone"), 60, [R] {
        if (MeOf(R)->GetSeatGrant().bHeld) R->Values.Add(TEXT("sat"), 1);
        return Is(R, TEXT("c2"), EUCPlacementState::Gone);
    });
    Do([this, R] {
        const ASCFirstPersonCharacter* Me = MeOf(R);
        AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE late claim: claims %llu -> %d"), (unsigned long long)R->Values[TEXT("claims")], Me->GetSeatGrant().Claims));
        TestEqual(TEXT("never seated in the ship being torn down"), R->Values.FindRef(TEXT("sat")), uint64(0));
        TestFalse(TEXT("walking"), Me->IsSeatActive() || Me->GetSeatGrant().bHeld);
        TestEqual(TEXT("one destroy"), P(R, TEXT("c2"))->DestroyAttempts, 1);
        TestEqual(TEXT("the other seat's holder told once"), R->Values.FindRef(TEXT("other.lost")), uint64(1));
    });
    Do([R] { if (R->G()) R->G()->HoldQueue(false); }, true);
    End(this);
    return true;
}
namespace
{
/** A claim whose every callback is counted (Values[Key + ".calls"], ".granted", ".lost"); Then runs in its first callback. */
uint64 ClaimCounted(const TSharedRef<FRun>& R, const FString& Key, const FSCGrantKey& K, TFunction<void()> Then = {})
{
    R->Values.Add(Key + TEXT(".calls"), 0);
    R->Values.Add(Key + TEXT(".lost"), 0);
    const uint64 Id = R->G()->Claim(
        K,
        [R, Key, Then](const FSCGrantOutcome& O) {
            const uint64 Calls = ++R->Values.FindOrAdd(Key + TEXT(".calls"));
            R->Values.Add(Key + TEXT(".granted"), O.bGranted ? 1 : 0);
            R->Values.Add(Key + TEXT(".unknown"), O.bUnknown ? 1 : 0);
            if (Calls == 1 && Then) Then();
        },
        [R, Key] { ++R->Values.FindOrAdd(Key + TEXT(".lost")); });
    R->Values.Add(Key + TEXT(".request"), Id);
    return Id;
}
/** Review r6 #15: the registrar has decided request Request of this actor (read from the registrar, not the arbiter). */
bool RegistrarDecided(const TSharedRef<FRun>& R, const FSCGrantKey& K, uint64 Request)
{
    UcGrantView V = UCSim::Record<UcGrantView>();
    FUCSimSession* S = R->Sim() ? SessionOf(R->Sim()) : nullptr;
    return S && Unbusy([&] { return S->GrantRead(uint32(K.Kind), K.Id, R->Sim()->Actor(), Request, V); }) == UC_OK && V.terminal != 0;
}
uint64 NowMs() { return uint64(FPlatformTime::Seconds() * 1000.0); }
/** Wait Ms of frames (Tag names the step). */
void WaitMs(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& Tag, uint64 Ms)
{
    Do([R, Tag] { R->Values.Add(Tag + TEXT(".t"), NowMs()); });
    Step(T, Tag, 30, [R, Tag, Ms] { return NowMs() > R->Values[Tag + TEXT(".t")] + Ms; });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIECloseDuringDeliveryTest, "UnrealCitizen.Sim.Identity.PIE.CloseDuringDelivery", Flags)
bool FUCIdentityPIECloseDuringDeliveryTest::RunTest(const FString&)
{
    // Review r5 #1 (P1): two claims decided in one latch scan; the first one's completion makes a follow-up claim whose
    // submit is terminal, which fails the session closed inside the delivery loop. The second decision was read under the
    // closed session: it is answered once and never installed as a hold of it (before: the caller was told it acquired the
    // grant after the close had cleared every hold, and no loss notice ever came).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey KA{ESCGrantKind::Garage, 0x5EED00A500000001ull}, KB{ESCGrantKind::Garage, 0x5EED00A500000002ull},
        KC{ESCGrantKind::Garage, 0x5EED00A500000003ull};
    Begin(this, R);
    Do([R, KA, KB, KC] {
        R->G()->PauseLatch(true); // both decisions wait in the registrar, then one scan reads them
        ClaimCounted(R, TEXT("a"), KA, [R, KC] {
            R->G()->InjectSubmitCode(UC_POISONED, 1);
            ClaimCounted(R, TEXT("c"), KC); // its submit is terminal: the session fails closed inside this delivery
        });
        ClaimCounted(R, TEXT("b"), KB);
    });
    // Review r6 #15: both decisions are in the registrar before the scan that reads them (one scan, two decisions).
    Step(this, TEXT("both decided in the registrar"), 10, [R, KA, KB] {
        return RegistrarDecided(R, KA, R->Values[TEXT("a.request")]) && RegistrarDecided(R, KB, R->Values[TEXT("b.request")]);
    });
    Do([R] { R->G()->PauseLatch(false); });
    ExpectFailedClosed(this, R, TEXT("grant"));
    Do([R] { R->Values.Add(TEXT("t2"), uint64(FPlatformTime::Seconds() * 1000.0)); });
    Step(this, TEXT("a second more"), 10, [R] { return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t2")] + 1000; });
    Do([this, R, KB] {
        TestEqual(TEXT("the first claim answered once"), R->Values.FindRef(TEXT("a.calls")), uint64(1));
        TestEqual(TEXT("the follow-up answered once"), R->Values.FindRef(TEXT("c.calls")), uint64(1));
        TestEqual(TEXT("the second claim answered once"), R->Values.FindRef(TEXT("b.calls")), uint64(1));
        // Review r6: the failure the follow-up raised is applied at the delivery point after the decisions already read, so
        // the second claim is delivered as decided (granted) and then lost once with the session; never granted unreported.
        TestEqual(TEXT("the second claim delivered as decided (granted)"), R->Values.FindRef(TEXT("b.granted")), uint64(1));
        TestEqual(TEXT("the second claim's holder told of the loss once"), R->Values.FindRef(TEXT("b.lost")), uint64(1));
        TestEqual(TEXT("the first claim's holder told of the loss once"), R->Values.FindRef(TEXT("a.lost")), uint64(1));
        TestEqual(TEXT("the follow-up answered unknown (never submitted)"), R->Values.FindRef(TEXT("c.unknown")), uint64(1));
        TestFalse(TEXT("no hold of the closed session left"), R->G()->Holds(KB));
    });
    Do([R] { if (R->G()) R->G()->PauseLatch(false); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIECloseAnswersOnceTest, "UnrealCitizen.Sim.Identity.PIE.CloseAnswersOnce", Flags)
bool FUCIdentityPIECloseAnswersOnceTest::RunTest(const FString&)
{
    // Review r5 #16 (the table's witness): a restart with a request admitted and undecided (the latch paused), one queued
    // (the queue held) and a release deferred (the registrar busy for its read, the deferral held) answers each caller exactly
    // once, unknown, and nothing later answers again.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey KH{ESCGrantKind::Garage, 0x5EED00A500000011ull}, KA{ESCGrantKind::Garage, 0x5EED00A500000012ull},
        KQ{ESCGrantKind::Garage, 0x5EED00A500000013ull};
    Begin(this, R);
    Do([R, KH] { ClaimCounted(R, TEXT("held"), KH); });
    Step(this, TEXT("a grant held"), 30, [R] { return R->Values.FindRef(TEXT("held.calls")) == 1; });
    Do([this, R, KH, KA, KQ] {
        TestTrue(TEXT("held"), R->Values.FindRef(TEXT("held.granted")) == 1);
        R->G()->PauseLatch(true);
        ClaimCounted(R, TEXT("admitted"), KA); // submitted and admitted; its decision is never read before the close
        R->G()->HoldQueue(true);
        ClaimCounted(R, TEXT("queued"), KQ);
        R->G()->ForgetHeld(KH);
        R->G()->BusyNextReleaseReads(1);
        R->G()->HoldDeferredReleases(true);
        R->Values.Add(TEXT("deferred.calls"), 0);
        R->G()->Release(KH, [R](const FSCGrantOutcome& O) {
            ++R->Values.FindOrAdd(TEXT("deferred.calls"));
            R->Values.Add(TEXT("deferred.unknown"), O.bUnknown ? 1 : 0);
        });
        TestEqual(TEXT("the release deferred"), R->G()->DeferredReleaseCount(), 1);
        // Review r6 #15: the two requests in their distinct states (one admitted and in flight, one queued and never sent).
        const FUCGrantRecord* A = R->G()->FindRecord(R->Values[TEXT("admitted.request")]);
        const FUCGrantRecord* Q = R->G()->FindRecord(R->Values[TEXT("queued.request")]);
        TestTrue(TEXT("one admitted (in flight, undecided)"), A && A->bAdmitted && !A->Terminal);
        TestTrue(TEXT("one queued (never submitted)"), Q && !Q->bAdmitted && Q->Submits == 0);
        TestTrue(TEXT("one queued, one in flight"), R->G()->Outstanding() == 2);
        R->Values.Add(TEXT("unknown0"), uint64(R->G()->Counts().Unknown));
        R->Values.Add(TEXT("epoch"), R->Sim()->SessionEpoch());
        TestTrue(TEXT("restart"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the replacement open"), 300, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->SessionEpoch() != R->Values[TEXT("epoch")] && S->View().Tick > 30 && R->G()->IsOpen();
    });
    Do([R] {
        R->G()->PauseLatch(false);
        R->G()->HoldQueue(false);
        R->G()->HoldDeferredReleases(false);
        R->Values.Add(TEXT("t"), uint64(FPlatformTime::Seconds() * 1000.0));
    });
    Step(this, TEXT("two seconds on the replacement"), 10, [R] { return uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t")] + 2000; });
    Do([this, R] {
        for (const TCHAR* K : {TEXT("admitted"), TEXT("queued"), TEXT("deferred")})
        {
            TestEqual(FString::Printf(TEXT("%s: answered exactly once"), K), R->Values.FindRef(FString(K) + TEXT(".calls")), uint64(1));
            TestEqual(FString::Printf(TEXT("%s: unknown (the close decided nothing)"), K), R->Values.FindRef(FString(K) + TEXT(".unknown")), uint64(1));
        }
        // Review r7 #16: each unknown answer counted once (three).
        TestEqual(TEXT("the unknown answers counted once each"), uint64(R->G()->Counts().Unknown) - R->Values[TEXT("unknown0")], uint64(3));
        // (The held grant left the cache when its release was asked for: a release, not a loss.)
        TestEqual(TEXT("the released grant's holder never told of a loss"), R->Values.FindRef(TEXT("held.lost")), uint64(0));
    });
    Do([R] {
        if (!R->G()) return;
        R->G()->PauseLatch(false);
        R->G()->HoldQueue(false);
        R->G()->HoldDeferredReleases(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERawShipClaimTest, "UnrealCitizen.Sim.Identity.PIE.RawShipClaim", Flags)
bool FUCIdentityPIERawShipClaimTest::RunTest(const FString&)
{
    // Review r5 #3: /grants/submit's raw claims of a ship's resources. One made while the Golem is live holds its pilot seat
    // without the arbiter's cache knowing (a probe): the teardown finds it in the registrar and releases it before the destroy.
    // One made once the teardown has started is refused (the handle's placement is leaving).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 300); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    auto Submit = [R](const FString& Tag, uint64 Id) {
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), SCGrants::KindName(ESCGrantKind::ShipSeat));
        Body->SetStringField(TEXT("id"), FString::Printf(TEXT("%016llx"), (unsigned long long)Id));
        Body->SetStringField(TEXT("op"), TEXT("claim"));
        const TSharedPtr<FJsonObject> Reply = CallRoute(R->W.Get(), TEXT("/grants/submit"), Body);
        double Request = 0;
        const bool bOk = Reply && Reply->GetBoolField(TEXT("ok")) && Reply->TryGetNumberField(TEXT("request_id"), Request);
        R->Values.Add(Tag + TEXT(".ok"), bOk ? 1 : 0);
        R->Values.Add(Tag + TEXT(".request"), uint64(Request));
    };
    Do([this, R, Submit] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        R->Values.Add(TEXT("pilot"), (X->Handle << 24) | PilotLocal(*X));
        Submit(TEXT("live"), R->Values[TEXT("pilot")]);
        TestEqual(TEXT("the raw claim queued while live"), R->Values[TEXT("live.ok")], uint64(1));
    });
    Step(this, TEXT("the raw claim decided"), 30, [R] {
        const FUCGrantRecord* Rec = R->G()->FindRecord(R->Values[TEXT("live.request")]);
        return Rec && Rec->Terminal;
    });
    Do([this, R, Submit] {
        FSCGrantView V;
        TestTrue(TEXT("the raw claim holds the pilot seat"), R->G()->Read({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}, V) && V.Holder == R->Sim()->Actor());
        TestFalse(TEXT("the arbiter's cache does not know it (a probe)"), R->G()->Holds({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}));
        R->G()->HoldQueue(true); // the teardown's release waits: the placement stays Leaving
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
        const FUCPlacement* X = P(R, TEXT("golem"));
        uint64 Other = 0;
        for (const UcShipResource& Row : X->Rows)
            if (Row.kind == UC_SHIP_SEAT && !Row.pilot) Other = (X->Handle << 24) | Row.index;
        if (!Other) Other = R->Values[TEXT("pilot")];
        Submit(TEXT("leaving"), Other);
        TestEqual(TEXT("a raw claim during the teardown refused"), R->Values[TEXT("leaving.ok")], uint64(0));
        R->G()->HoldQueue(false);
    });
    Step(this, TEXT("Gone"), 90, [R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        if (X && X->DestroyAttempts > 0 && !R->Values.Contains(TEXT("holder.at_destroy")))
        {
            FSCGrantView V;
            R->G()->Read({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}, V);
            R->Values.Add(TEXT("holder.at_destroy"), V.Holder);
        }
        return Is(R, TEXT("golem"), EUCPlacementState::Gone);
    });
    Do([this, R] {
        TestEqual(TEXT("the raw claim released before the destroy (no holder of the pilot seat then)"), R->Values.FindRef(TEXT("holder.at_destroy")), uint64(0));
        TestEqual(TEXT("one destroy"), P(R, TEXT("golem"))->DestroyAttempts, 1);
    });
    Do([R] { if (R->G()) R->G()->HoldQueue(false); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIECancelledPoisonedCloseTest, "UnrealCitizen.Sim.Identity.PIE.CancelledPoisonedClose", Flags)
bool FUCIdentityPIECancelledPoisonedCloseTest::RunTest(const FString&)
{
    // Review r5 #4: a bundle open cancelled (its scenario failed on a 1 ms load timeout) arrives and is closed, and that close
    // reports UC_POISONED: the instance records it as any close (LastClose), fails closed for the process, opens no legacy
    // session on top of the poisoned registrar and refuses a restart.
    if (!NeedsRoute(*this)) return true;
    ExpectScenarioFailure(*this);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    UUCScenarioSubsystem::LoadingSecondsForTests = 0.001;
    UUCSimSubsystem::PoisonNextCancelledCloseForTests(true);
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(this, TEXT("the scenario failed on its load timeout"), 300, [R] {
        const TArray<UWorld*> Worlds = PieWorlds();
        if (Worlds.Num() != 1) return false;
        R->W = Worlds[0];
        if (UUCSimSubsystem* S = R->Sim(); S && S->IsOpening()) R->Values.Add(TEXT("was_opening"), 1);
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed;
    });
    Do([] { UUCScenarioSubsystem::LoadingSecondsForTests = 0; }, true);
    Do([R] { R->Values.Add(TEXT("t"), uint64(FPlatformTime::Seconds() * 1000.0)); });
    Step(this, TEXT("the open arrived and closed, then two seconds"), 120, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && !S->IsOpening() && uint64(FPlatformTime::Seconds() * 1000.0) > R->Values[TEXT("t")] + 2000;
    });
    Do([this, R] {
        UUCSimSubsystem* S = R->Sim();
        TestEqual(TEXT("the bundle open was in flight at the failure"), R->Values.FindRef(TEXT("was_opening")), uint64(1));
        TestEqual(TEXT("the cancelled session's poisoned close recorded"), S->LastClose().Stop, uint32(UC_POISONED));
        TestFalse(TEXT("no legacy session opened over the poisoned registrar"), S->HasSession());
        TestTrue(TEXT("failed closed"), S->HasFailed());
        TestFalse(TEXT("a restart refused"), EntryRestart(S));
    });
    Do([] { UUCSimSubsystem::PoisonNextCancelledCloseForTests(false); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELegacySessionFailureTest, "UnrealCitizen.Sim.Identity.PIE.LegacySessionFailure", Flags)
bool FUCIdentityPIELegacySessionFailureTest::RunTest(const FString&)
{
    // Review r5 #8: a scenario on the legacy session (the C2 fixture: -UCSessionMode=Legacy) whose session fails closed (a
    // terminal read) fails with it, as a bundle-backed run does; before, it went on reporting Running without a session.
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (legacy session failure)"));
        return true;
    }
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_TERMINAL"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("SCENARIO_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    // (Not BeginAny: under a scenario it waits for a bundle session, which the legacy fixture never opens.)
    Step(this, TEXT("the scenario running on the legacy session"), 900, [R] {
        const TArray<UWorld*> Worlds = PieWorlds();
        if (Worlds.Num() != 1) return false;
        R->W = Worlds[0];
        const UUCSimSubsystem* S = R->Sim();
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return S && S->HasSession() && S->View().Tick > 30 && Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running;
    });
    Do([this, R] {
        TestTrue(TEXT("a legacy session"), R->Sim()->HasSession() && !R->Sim()->IsBundle());
        R->Sim()->InjectReadCode(UC_POISONED);
    });
    ExpectFailedClosed(this, R, TEXT("terminal"));
    Step(this, TEXT("the scenario failed with its session"), 30, [R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed;
    });
    End(this);
    return true;
}

namespace
{
/** Review r6: from a callback, a restart when no lifecycle operation is on the stack (Tag.inside, Tag.restart, Tag.epoch).
 *  Inside one it records that and does not restart: there the old synchronous delivery would close the session under the
 *  operation still using it (a crash, not a failed assertion). */
void RestartFromCallback(const TSharedRef<FRun>& R, const FString& Tag)
{
    UUCSimSubsystem* S = R->Sim();
    const bool bInside = !S || S->InLifecycleOperation();
    R->Values.Add(Tag + TEXT(".inside"), bInside ? 1 : 0);
    if (bInside) return;
    R->Values.Add(Tag + TEXT(".restart"), EntryRestart(S) ? 1 : 0);
    R->Values.Add(Tag + TEXT(".epoch"), S->SessionEpoch());
}
/** The callback's restart took effect: its replacement session open and ticking, the arbiter bound to it. */
void ExpectRestartedFromCallback(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& Tag)
{
    Step(T, Tag + TEXT(": the callback's replacement open"), 300, [R, Tag] {
        if (!R->Values.Contains(Tag + TEXT(".epoch"))) return true; // never restarted: the assertions below say why
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->SessionEpoch() == R->Values[Tag + TEXT(".epoch")] && S->View().Tick > 30 && R->G() && R->G()->IsOpen();
    });
    Do([T, R, Tag] {
        T->TestTrue(*(Tag + TEXT(": the callback ran")), R->Values.Contains(Tag + TEXT(".inside")));
        T->TestEqual(*(Tag + TEXT(": the callback ran with no lifecycle operation on the stack")), R->Values.FindRef(Tag + TEXT(".inside")), uint64(0));
        T->TestEqual(*(Tag + TEXT(": the restart it asked for accepted")), R->Values.FindRef(Tag + TEXT(".restart")), uint64(1));
    });
}
/** A session open and ticking with the arbiter bound (after a restart). */
void ExpectSessionAgain(FAutomationTestBase* T, const TSharedRef<FRun>& R)
{
    Step(T, TEXT("a session again"), 300, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->View().Tick > 30 && R->G() && R->G()->IsOpen();
    });
}
/** /grants/submit's raw claim of a ship seat (Tag.ok, Tag.request). */
void RawShipSeatClaim(const TSharedRef<FRun>& R, const FString& Tag, uint64 Id)
{
    TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("kind"), SCGrants::KindName(ESCGrantKind::ShipSeat));
    Body->SetStringField(TEXT("id"), HexId(Id));
    Body->SetStringField(TEXT("op"), TEXT("claim"));
    const TSharedPtr<FJsonObject> Reply = CallRoute(R->W.Get(), TEXT("/grants/submit"), Body);
    double Request = 0;
    const bool bOk = Reply && Reply->GetBoolField(TEXT("ok")) && Reply->TryGetNumberField(TEXT("request_id"), Request);
    R->Values.Add(Tag + TEXT(".ok"), bOk ? 1 : 0);
    R->Values.Add(Tag + TEXT(".request"), uint64(Request));
}
bool RecordDecided(const TSharedRef<FRun>& R, const FString& Tag)
{
    const FUCGrantRecord* Rec = R->G()->FindRecord(R->Values.FindRef(Tag + TEXT(".request")));
    return Rec && Rec->Terminal;
}
/** The pilot seat's registrar holder as each destroy of placement Key is about to be submitted (holder.at_destroy: the
 *  first). */
void WatchDestroy(const TSharedRef<FRun>& R, const FString& Key)
{
    const uint64 Token = R->Tokens.FindRef(Key);
    LedgerOf(R->Sim()).BeforeDestroyForTests = [R, Token](const FUCPlacement& X) {
        if (X.Token != Token || R->Values.Contains(TEXT("holder.at_destroy"))) return;
        FSCGrantView V;
        R->Values.Add(TEXT("holder.read_at_destroy"), R->G()->Read({ESCGrantKind::ShipSeat, R->Values.FindRef(TEXT("pilot"))}, V) ? 1 : 0);
        R->Values.Add(TEXT("holder.at_destroy"), V.Holder);
    };
}
void UnwatchDestroy(const TSharedRef<FRun>& R)
{
    if (UUCSimSubsystem* S = R->Sim()) LedgerOf(S).BeforeDestroyForTests = nullptr;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERestartFromCloseCallbackTest, "UnrealCitizen.Sim.Identity.PIE.RestartFromCloseCallback", Flags)
bool FUCIdentityPIERestartFromCloseCallbackTest::RunTest(const FString&)
{
    // Review r6 #1 (P1): a held grant's loss callback, owed because a restart closes its session, restarts the session again.
    // It runs at the delivery point with no lifecycle operation on the stack (before: inside the close's OnSessionClosing,
    // where a bundle restart cleared the handle the outer close went on to dereference); the replacement of the replacement
    // opens, and the holder is told once.
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey K{ESCGrantKind::Garage, 0x5EED00A600000001ull};
    Begin(this, R);
    Do([R, K] {
        R->Values.Add(TEXT("lost"), 0);
        R->G()->Claim(K, [R](const FSCGrantOutcome& O) { R->Values.Add(TEXT("granted"), O.bGranted ? 1 : 0); },
                      [R] {
                          if (++R->Values.FindOrAdd(TEXT("lost")) == 1) RestartFromCallback(R, TEXT("close"));
                      });
    });
    Step(this, TEXT("held"), 30, [R] { return R->Values.FindRef(TEXT("granted")) == 1; });
    Do([this, R] { TestTrue(TEXT("restart"), EntryRestart(R->Sim())); });
    Step(this, TEXT("the loss reported"), 60, [R] { return R->Values.FindRef(TEXT("lost")) >= 1; });
    ExpectRestartedFromCallback(this, R, TEXT("close"));
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R] {
        TestEqual(TEXT("the holder told once"), R->Values.FindRef(TEXT("lost")), uint64(1));
        TestTrue(TEXT("every close so far clean (stop and destroy ok)"), R->Sim()->LastClose().Stop == UC_OK && R->Sim()->LastClose().Destroy == UC_OK);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERestartFromTeardownLossTest, "UnrealCitizen.Sim.Identity.PIE.RestartFromTeardownLoss", Flags)
bool FUCIdentityPIERestartFromTeardownLossTest::RunTest(const FString&)
{
    // Review r6 #2 (P1): a Golem's pilot seat held by a direct claim (no runtime releases it): the teardown releases it and
    // tells its holder, whose loss callback restarts the session. The callback runs at the delivery point, outside the
    // ledger's operation (before: inside it, where the restart cleared the placement the ledger went on writing).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 330); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        const FSCGrantKey K{ESCGrantKind::ShipSeat, (X->Handle << 24) | PilotLocal(*X)};
        R->Values.Add(TEXT("lost"), 0);
        R->G()->Claim(K, [R](const FSCGrantOutcome& O) { R->Values.Add(TEXT("granted"), O.bGranted ? 1 : 0); },
                      [R] {
                          if (++R->Values.FindOrAdd(TEXT("lost")) == 1) RestartFromCallback(R, TEXT("teardown"));
                      });
    });
    Step(this, TEXT("the pilot seat held"), 30, [R] { return R->Values.FindRef(TEXT("granted")) == 1; });
    Do([this, R] {
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
    });
    Step(this, TEXT("the holder told of the loss"), 60, [R] { return R->Values.FindRef(TEXT("lost")) >= 1; });
    ExpectRestartedFromCallback(this, R, TEXT("teardown"));
    Do([this, R] { TestEqual(TEXT("the holder told once"), R->Values.FindRef(TEXT("lost")), uint64(1)); });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEPublicationSubscriberTest, "UnrealCitizen.Sim.Identity.PIE.PublicationSubscriber", Flags)
bool FUCIdentityPIEPublicationSubscriberTest::RunTest(const FString&)
{
    // Review r6 #3 (P1): publication delivery. (A) an invariant raised in a publication's processing with a subscriber
    // attached: no publication reaches the subscriber once the session is failing, and none from inside the latch. (B) a
    // subscriber restarts the session from its first call: at the delivery point, and the replacement opens (before: inside
    // the latch's read loop, which went on to read the session the restart had closed).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_IDENTITY_INVARIANT"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FDelegateHandle> H = MakeShared<FDelegateHandle>(), H2 = MakeShared<FDelegateHandle>();
    Begin(this, R);
    Do([R, H] {
        *H = R->Sim()->OnPublication.AddLambda([R](const FUCSimView&) {
            ++R->Values.FindOrAdd(TEXT("pubs"));
            if (R->Sim()->IsFailPending() || LedgerOf(R->Sim()).IsHalted()) ++R->Values.FindOrAdd(TEXT("pubs.failing"));
            if (R->Sim()->InLifecycleOperation()) ++R->Values.FindOrAdd(TEXT("pubs.inside"));
        });
    });
    Step(this, TEXT("publications delivered"), 30, [R] { return R->Values.FindRef(TEXT("pubs")) > 10; });
    Do([R] { LedgerOf(R->Sim()).InjectInvariantOnPublication(); });
    ExpectFailedClosed(this, R, TEXT("identity invariant"));
    Do([this, R, H] {
        TestEqual(TEXT("A: no publication delivered once the session was failing"), R->Values.FindRef(TEXT("pubs.failing")), uint64(0));
        TestEqual(TEXT("A: every publication delivered outside a lifecycle operation"), R->Values.FindRef(TEXT("pubs.inside")), uint64(0));
        R->Sim()->OnPublication.Remove(*H);
        TestTrue(TEXT("restart after the failure"), EntryRestart(R->Sim()));
    });
    ExpectSessionAgain(this, R);
    Do([R, H, H2] {
        // Review r7 #6: two subscribers; whichever is called first for a publication restarts the session from it, and the
        // other is never handed that (now closed) session's view (each checks before anything else).
        auto Subscriber = [R](const FUCSimView& V) {
            ++R->Values.FindOrAdd(TEXT("b.calls"));
            ++R->Values.FindOrAdd(TEXT("c.calls"));
            UUCSimSubsystem* S = R->Sim();
            if (!S || !S->HasSession() || V.SessionEpoch != S->SessionEpoch()) ++R->Values.FindOrAdd(TEXT("c.stale"));
            if (!R->Values.Contains(TEXT("restarted")))
            {
                R->Values.Add(TEXT("restarted"), 1);
                RestartFromCallback(R, TEXT("subscriber"));
            }
        };
        *H = R->Sim()->OnPublication.AddLambda(Subscriber);
        *H2 = R->Sim()->OnPublication.AddLambda(Subscriber);
    });
    Step(this, TEXT("B: the subscriber called"), 30, [R] { return R->Values.FindRef(TEXT("b.calls")) >= 1; });
    ExpectRestartedFromCallback(this, R, TEXT("subscriber"));
    WaitMs(this, R, TEXT("C: a second more"), 1000);
    Do([this, R] {
        TestTrue(TEXT("C: the second subscriber called"), R->Values.FindRef(TEXT("c.calls")) > 0);
        TestEqual(TEXT("C: never a view of a session that is not the open one"), R->Values.FindRef(TEXT("c.stale")), uint64(0));
    });
    Do([R, H, H2] {
        if (R->Sim()) R->Sim()->OnPublication.Remove(*H);
        if (R->Sim()) R->Sim()->OnPublication.Remove(*H2);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIECloseFromQueuedUseTest, "UnrealCitizen.Sim.Identity.PIE.CloseFromQueuedUse", Flags)
bool FUCIdentityPIECloseFromQueuedUseTest::RunTest(const FString&)
{
    // Review r6 #4 (P1): a held grant is lost (the registrar let it go behind the cache) with two uses of it queued: both are
    // dropped and their callers answered, and the first of those callbacks restarts the session. Each caller is answered
    // once, at the delivery point (before: inside the walk of the live queue, which the close emptied under it).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey K{ESCGrantKind::Garage, 0x5EED00A600000004ull};
    Begin(this, R);
    Do([R, K] { ClaimCounted(R, TEXT("held"), K); });
    Step(this, TEXT("held"), 30, [R] { return R->Values.FindRef(TEXT("held.granted")) == 1; });
    Do([this, R, K] {
        FSCGrantView V;
        TestTrue(TEXT("the lease read"), R->G()->Read(K, V) && V.Holder == R->Sim()->Actor());
        R->G()->PauseLatch(true); // no held check until the uses are queued and the lease is gone
        Submit(R, TEXT("raw.release"), K.Kind, K.Id, UC_RELEASE, V.Epoch, 0);
        R->G()->HoldQueue(true);
        for (const TCHAR* Tag : {TEXT("use1"), TEXT("use2")})
        {
            const FString T(Tag);
            R->Values.Add(T + TEXT(".calls"), 0);
            R->G()->Use(K, 7, [R, T](const FSCGrantOutcome& O) {
                ++R->Values.FindOrAdd(T + TEXT(".calls"));
                R->Values.Add(T + TEXT(".granted"), O.bGranted ? 1 : 0);
                if (++R->Values.FindOrAdd(TEXT("uses.calls")) == 1) RestartFromCallback(R, TEXT("use"));
            });
        }
    });
    Step(this, TEXT("the lease gone in the registrar"), 10, [R, K] {
        FSCGrantView V;
        return R->G()->Read(K, V) && V.Holder != R->Sim()->Actor();
    });
    Do([R] { R->G()->PauseLatch(false); });
    Step(this, TEXT("both uses answered"), 30, [R] { return R->Values.FindRef(TEXT("use1.calls")) >= 1 && R->Values.FindRef(TEXT("use2.calls")) >= 1; });
    Do([R] { R->G()->HoldQueue(false); });
    ExpectRestartedFromCallback(this, R, TEXT("use"));
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R] {
        TestEqual(TEXT("the first use answered once"), R->Values.FindRef(TEXT("use1.calls")), uint64(1));
        TestEqual(TEXT("the second use answered once"), R->Values.FindRef(TEXT("use2.calls")), uint64(1));
        TestEqual(TEXT("neither use granted"), R->Values.FindRef(TEXT("use1.granted")) + R->Values.FindRef(TEXT("use2.granted")), uint64(0));
        TestEqual(TEXT("the holder told of the loss once"), R->Values.FindRef(TEXT("held.lost")), uint64(1));
    });
    Do([R] {
        if (!R->G()) return;
        R->G()->PauseLatch(false);
        R->G()->HoldQueue(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEAbandonInBatchTest, "UnrealCitizen.Sim.Identity.PIE.AbandonInBatch", Flags)
bool FUCIdentityPIEAbandonInBatchTest::RunTest(const FString&)
{
    // Review r6 #9: two claims decided in one scan; the first one's completion abandons the second. The second's callback
    // never runs and no hold of it stays (before: Abandon searched only the queue and the in-flight list, which the scan had
    // emptied already, so the cancelled completion ran and installed the hold).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey KA{ESCGrantKind::Garage, 0x5EED00A600000005ull}, KB{ESCGrantKind::Garage, 0x5EED00A600000006ull};
    Begin(this, R);
    Do([R, KA, KB] {
        R->G()->PauseLatch(true);
        ClaimCounted(R, TEXT("a"), KA, [R] { R->G()->Abandon(R->Values[TEXT("b.request")]); });
        ClaimCounted(R, TEXT("b"), KB);
    });
    Step(this, TEXT("both decided in the registrar"), 10, [R, KA, KB] {
        return RegistrarDecided(R, KA, R->Values[TEXT("a.request")]) && RegistrarDecided(R, KB, R->Values[TEXT("b.request")]);
    });
    Do([R] { R->G()->PauseLatch(false); });
    Step(this, TEXT("the first claim answered"), 30, [R] { return R->Values.FindRef(TEXT("a.calls")) == 1; });
    Step(this, TEXT("the abandoned grant let go in the registrar"), 30, [R, KB] {
        FSCGrantView V;
        return R->G()->Read(KB, V) && V.Holder != R->Sim()->Actor();
    });
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R, KB] {
        TestEqual(TEXT("the first claim granted"), R->Values.FindRef(TEXT("a.granted")), uint64(1));
        TestEqual(TEXT("the abandoned claim's callback never ran"), R->Values.FindRef(TEXT("b.calls")), uint64(0));
        TestFalse(TEXT("no hold of the abandoned claim"), R->G()->Holds(KB));
    });
    Do([R] {
        if (R->G()) R->G()->PauseLatch(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEClosedBeforeDeliveryTest, "UnrealCitizen.Sim.Identity.PIE.ClosedBeforeDelivery", Flags)
bool FUCIdentityPIEClosedBeforeDeliveryTest::RunTest(const FString&)
{
    // Review r6 (the witness of the held-grant row "granted, its session closed before the delivery"): two claims decided in
    // one scan; the first one's completion restarts the session at the delivery point. The second, granted by the closed
    // session, is answered exactly once, unknown (never a success), and no loss notice follows it (its holder never held).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey KA{ESCGrantKind::Garage, 0x5EED00A60000000Bull}, KB{ESCGrantKind::Garage, 0x5EED00A60000000Cull};
    Begin(this, R);
    Do([R, KA, KB] {
        R->G()->PauseLatch(true);
        ClaimCounted(R, TEXT("a"), KA, [R] { RestartFromCallback(R, TEXT("first")); });
        ClaimCounted(R, TEXT("b"), KB);
    });
    Step(this, TEXT("both decided in the registrar"), 10, [R, KA, KB] {
        return RegistrarDecided(R, KA, R->Values[TEXT("a.request")]) && RegistrarDecided(R, KB, R->Values[TEXT("b.request")]);
    });
    Do([R] { R->G()->PauseLatch(false); });
    Step(this, TEXT("both answered"), 30, [R] { return R->Values.FindRef(TEXT("a.calls")) == 1 && R->Values.FindRef(TEXT("b.calls")) >= 1; });
    ExpectRestartedFromCallback(this, R, TEXT("first"));
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R, KB] {
        TestEqual(TEXT("the second claim answered once"), R->Values.FindRef(TEXT("b.calls")), uint64(1));
        TestEqual(TEXT("unknown: its session closed before the delivery"), R->Values.FindRef(TEXT("b.unknown")), uint64(1));
        TestEqual(TEXT("never a success"), R->Values.FindRef(TEXT("b.granted")), uint64(0));
        TestEqual(TEXT("no loss notice for it"), R->Values.FindRef(TEXT("b.lost")), uint64(0));
        TestFalse(TEXT("no hold of it"), R->G()->Holds(KB));
    });
    Do([R] {
        if (R->G()) R->G()->PauseLatch(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIETerminalStopsWorkTest, "UnrealCitizen.Sim.Identity.PIE.TerminalStopsWork", Flags)
bool FUCIdentityPIETerminalStopsWorkTest::RunTest(const FString&)
{
    // Review r6 #5: a terminal grant read stops further work at once. (A) a terminal /grants/view read: the stop is published
    // to the instance at once (the lane queue and actor work see it), and a claim made right after is answered unknown and
    // never submitted. (B) a terminal read in the middle of a scan: the decision read before it is delivered as decided (then
    // lost with the session), and the follow-up its callback makes is answered unknown and never submitted.
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 2);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 2);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey K1{ESCGrantKind::Garage, 0x5EED00A600000007ull}, KA{ESCGrantKind::Garage, 0x5EED00A600000008ull},
        KB{ESCGrantKind::Garage, 0x5EED00A600000009ull}, KC{ESCGrantKind::Garage, 0x5EED00A60000000Aull};
    Begin(this, R);
    Do([this, R, K1] {
        R->G()->InjectViewCode(UC_POISONED);
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), TEXT("garage"));
        Body->SetStringField(TEXT("id"), HexId(K1.Id));
        const TSharedPtr<FJsonObject> View = CallRoute(R->W.Get(), TEXT("/grants/view"), Body);
        TestTrue(TEXT("A: the terminal view reported"), View && !View->GetBoolField(TEXT("ok")));
        TestTrue(TEXT("A: the stop published to the instance at once"), R->Sim()->IsFailPending());
        const int32 Submitted = R->G()->Counts().Submitted;
        ClaimCounted(R, TEXT("after"), K1);
        TestEqual(TEXT("A: the claim made after the terminal read never submitted"), R->G()->Counts().Submitted, Submitted);
    });
    ExpectFailedClosed(this, R, TEXT("grant"));
    Do([this, R] {
        TestEqual(TEXT("A: the claim answered once"), R->Values.FindRef(TEXT("after.calls")), uint64(1));
        TestEqual(TEXT("A: unknown"), R->Values.FindRef(TEXT("after.unknown")), uint64(1));
        TestTrue(TEXT("restart"), EntryRestart(R->Sim()));
    });
    ExpectSessionAgain(this, R);
    Do([R, KA, KB, KC] {
        R->G()->PauseLatch(true);
        ClaimCounted(R, TEXT("a"), KA, [R, KC] {
            R->Values.Add(TEXT("submitted.in"), uint64(R->G()->Counts().Submitted));
            ClaimCounted(R, TEXT("c"), KC);
            R->Values.Add(TEXT("submitted.out"), uint64(R->G()->Counts().Submitted));
        });
        ClaimCounted(R, TEXT("b"), KB);
    });
    Step(this, TEXT("B: both decided in the registrar"), 10, [R, KA, KB] {
        return RegistrarDecided(R, KA, R->Values[TEXT("a.request")]) && RegistrarDecided(R, KB, R->Values[TEXT("b.request")]);
    });
    Do([R] {
        R->G()->FailReadAfter(1); // the first decision reads, the second read is terminal
        R->G()->PauseLatch(false);
    });
    ExpectFailedClosed(this, R, TEXT("grant"));
    WaitMs(this, R, TEXT("B: a second more"), 1000);
    Do([this, R] {
        TestEqual(TEXT("B: the decision read before the terminal delivered once"), R->Values.FindRef(TEXT("a.calls")), uint64(1));
        TestEqual(TEXT("B: as decided (granted)"), R->Values.FindRef(TEXT("a.granted")), uint64(1));
        TestEqual(TEXT("B: then lost once with the session"), R->Values.FindRef(TEXT("a.lost")), uint64(1));
        TestTrue(TEXT("B: the follow-up answered once, unknown"), R->Values.FindRef(TEXT("c.calls")) == 1 && R->Values.FindRef(TEXT("c.unknown")) == 1);
        TestEqual(TEXT("B: the follow-up never submitted"), R->Values.FindRef(TEXT("submitted.out")), R->Values.FindRef(TEXT("submitted.in")));
        TestTrue(TEXT("B: the claim whose read failed answered once, unknown"), R->Values.FindRef(TEXT("b.calls")) == 1 && R->Values.FindRef(TEXT("b.unknown")) == 1);
    });
    Do([R] {
        if (R->G()) R->G()->PauseLatch(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERawShipBusyReadTest, "UnrealCitizen.Sim.Identity.PIE.RawShipBusyRead", Flags)
bool FUCIdentityPIERawShipBusyReadTest::RunTest(const FString&)
{
    // Review r6 #6: a raw pilot-seat hold (/grants/submit, unknown to the cache) and the teardown's reads of the ship's rows
    // busy: an unreadable row keeps the teardown waiting (before: read as clear, and the destroy went with the hold in
    // place); once the reads succeed the hold is released and the destroy goes with no holder (sampled as it is submitted).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 360); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        R->Values.Add(TEXT("pilot"), (X->Handle << 24) | PilotLocal(*X));
        RawShipSeatClaim(R, TEXT("raw"), R->Values[TEXT("pilot")]);
        TestEqual(TEXT("the raw claim queued"), R->Values[TEXT("raw.ok")], uint64(1));
    });
    Step(this, TEXT("the raw claim decided"), 30, [R] { return RecordDecided(R, TEXT("raw")); });
    Do([this, R] {
        FSCGrantView V;
        TestTrue(TEXT("the raw claim holds the pilot seat"), R->G()->Read({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}, V) && V.Holder == R->Sim()->Actor());
        TestFalse(TEXT("unknown to the cache"), R->G()->Holds({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}));
        WatchDestroy(R, TEXT("golem"));
        R->G()->BusyNextShipReads(100000000);
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
    });
    WaitMs(this, R, TEXT("two seconds of busy row reads"), 2000);
    Do([this, R] {
        TestEqual(TEXT("no destroy while a row of the ship could not be read"), P(R, TEXT("golem"))->DestroyAttempts, 0);
        R->G()->BusyNextShipReads(0);
    });
    Step(this, TEXT("Gone"), 90, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Gone); });
    Do([this, R] {
        TestEqual(TEXT("the pilot row read as the destroy was submitted"), R->Values.FindRef(TEXT("holder.read_at_destroy")), uint64(1));
        TestEqual(TEXT("no holder of the pilot seat at the destroy"), R->Values.FindRef(TEXT("holder.at_destroy")), uint64(0));
        TestEqual(TEXT("one destroy"), P(R, TEXT("golem"))->DestroyAttempts, 1);
    });
    Do([R] {
        if (R->G()) R->G()->BusyNextShipReads(0);
        UnwatchDestroy(R);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERawShipSecondOccupancyTest, "UnrealCitizen.Sim.Identity.PIE.RawShipSecondOccupancy", Flags)
bool FUCIdentityPIERawShipSecondOccupancyTest::RunTest(const FString&)
{
    // Review r6 #7: the pilot seat claimed and released through the arbiter, then held raw (a second occupancy, unknown to
    // the cache): the teardown releases the raw hold under the fence it read (before: under the first occupancy's, refused
    // as not held at every latch until the lease expired).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 390); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        R->Values.Add(TEXT("pilot"), (X->Handle << 24) | PilotLocal(*X));
        ClaimCounted(R, TEXT("first"), {ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]});
    });
    Step(this, TEXT("the first occupancy granted"), 30, [R] { return R->Values.FindRef(TEXT("first.granted")) == 1; });
    Do([R] {
        R->G()->Release({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}, [R](const FSCGrantOutcome& O) { R->Values.Add(TEXT("released"), O.bGranted ? 1 : 2); });
    });
    Step(this, TEXT("the first occupancy released"), 30, [R] { return R->Values.FindRef(TEXT("released")) != 0; });
    Do([this, R] {
        TestEqual(TEXT("the first release granted"), R->Values.FindRef(TEXT("released")), uint64(1));
        RawShipSeatClaim(R, TEXT("raw"), R->Values[TEXT("pilot")]);
        TestEqual(TEXT("the raw claim queued"), R->Values[TEXT("raw.ok")], uint64(1));
    });
    Step(this, TEXT("the raw claim decided"), 30, [R] { return RecordDecided(R, TEXT("raw")); });
    Do([this, R] {
        FSCGrantView V;
        TestTrue(TEXT("the second occupancy is the raw claim's"), R->G()->Read({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}, V) && V.Holder == R->Sim()->Actor());
        TestFalse(TEXT("unknown to the cache"), R->G()->Holds({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}));
        R->Values.Add(TEXT("not_held0"), uint64(R->G()->Counts().ReleasesNotHeld));
        R->Values.Add(TEXT("registrar0"), uint64(R->G()->Counts().RegistrarReleases));
        WatchDestroy(R, TEXT("golem"));
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
    });
    Step(this, TEXT("Gone"), 60, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Gone); });
    Do([this, R] {
        TestEqual(TEXT("never refused as not held (under the first occupancy's fence)"), uint64(R->G()->Counts().ReleasesNotHeld) - R->Values[TEXT("not_held0")], uint64(0));
        TestTrue(TEXT("released under the fence the registrar showed"), uint64(R->G()->Counts().RegistrarReleases) > R->Values[TEXT("registrar0")]);
        TestEqual(TEXT("no holder of the pilot seat at the destroy"), R->Values.FindRef(TEXT("holder.at_destroy")), uint64(0));
    });
    Do([R] { UnwatchDestroy(R); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERawShipQueuedGateTest, "UnrealCitizen.Sim.Identity.PIE.RawShipQueuedGate", Flags)
bool FUCIdentityPIERawShipQueuedGateTest::RunTest(const FString&)
{
    // Review r6 #8: a raw claim of a ship seat queued while the ship is live (the registrar busy: nothing admitted), then the
    // placement torn down: the gate is checked again before the claim's first admission and it is refused, never sent
    // (before: checked at the enqueue only, the claim reached the registrar after the teardown had started). Review r9 #18: a
    // local refusal, answered without a registrar terminal (its record leaves the queue unsent; none is made up).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 450); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        const FUCPlacement* X = P(R, TEXT("golem"));
        R->Values.Add(TEXT("pilot"), (X->Handle << 24) | PilotLocal(*X));
        R->Values.Add(TEXT("refused0"), uint64(R->G()->Counts().RefusedLocally));
        R->G()->InjectSubmitCode(UC_BUSY, 100000000);
        RawShipSeatClaim(R, TEXT("raw"), R->Values[TEXT("pilot")]);
        TestEqual(TEXT("the raw claim queued while live"), R->Values[TEXT("raw.ok")], uint64(1));
        const FUCGrantRecord* Rec = R->G()->FindRecord(R->Values[TEXT("raw.request")]);
        TestTrue(TEXT("queued, never admitted (the registrar busy)"), Rec && !Rec->bAdmitted && Rec->Submits == 0);
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
        R->G()->InjectSubmitCode(UC_BUSY, 0);
    });
    Step(this, TEXT("the raw claim refused"), 30, [R] { return uint64(R->G()->Counts().RefusedLocally) > R->Values[TEXT("refused0")]; });
    Do([this, R] {
        TestEqual(TEXT("refused locally at its first admission"), uint64(R->G()->Counts().RefusedLocally) - R->Values[TEXT("refused0")], uint64(1));
        TestTrue(TEXT("never sent, and no registrar terminal recorded for it"), !R->G()->FindRecord(R->Values[TEXT("raw.request")]));
        FSCGrantView V;
        TestTrue(TEXT("the pilot seat never held"), R->G()->Read({ESCGrantKind::ShipSeat, R->Values[TEXT("pilot")]}, V) && V.Holder != R->Sim()->Actor());
    });
    Step(this, TEXT("Gone"), 90, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Gone); });
    Do([R] {
        if (R->G()) R->G()->InjectSubmitCode(UC_BUSY, 0);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERpcGrantSettlesTest, "UnrealCitizen.Sim.Identity.PIE.RpcGrantSettles", Flags)
bool FUCIdentityPIERpcGrantSettlesTest::RunTest(const FString&)
{
    // Review r6 #10: /grants/submit's reply is bound to its session. (A) waiting for a claim's decision, the session restarts:
    // the reply says the session closed, at once (before: the record vanished and the caller waited out its timeout). (B) not
    // waiting, the submit itself terminal: the reply is not ok (before: ok, for a record that no longer existed).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FHttpProbe> H = MakeShared<FHttpProbe>();
    Begin(this, R);
    Do([this, R, H] {
        StartProbeServer(*this, H, R->W.Get());
        R->G()->PauseLatch(true);
    });
    HttpSend(this, H, [] { return FString(TEXT("/grants/submit")); },
             [] { return FString(TEXT("{\"kind\":\"garage\",\"id\":\"5eed00a600000011\",\"op\":\"claim\",\"wait\":true}")); });
    Step(this, TEXT("A: the claim submitted"), 10, [R] { return R->G()->Outstanding() > 0; });
    Do([this, R] { TestTrue(TEXT("A: restart"), EntryRestart(R->Sim())); });
    HttpAwait(this, H, TEXT("A: the reply"));
    Do([this, R, H] {
        R->G()->PauseLatch(false);
        // Settled by the close, not by the wait's timeout (wall time is no witness: an editor stall can hold the game thread).
        AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE grants submit answered after %.1f s"), H->Finished - H->Started));
        TestTrue(FString::Printf(TEXT("A: not ok: its session closed, not the timeout (%s)"), *H->Text.Right(200)),
                 H->Code != 200 && H->Text.Contains(TEXT("session closed")) && !H->Text.Contains(TEXT("in time")));
    });
    ExpectSessionAgain(this, R);
    Do([this, R] {
        R->G()->InjectSubmitCode(UC_POISONED, 1);
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), TEXT("garage"));
        Body->SetStringField(TEXT("id"), TEXT("5eed00a600000012"));
        Body->SetStringField(TEXT("op"), TEXT("claim"));
        const TSharedPtr<FJsonObject> Reply = CallRoute(R->W.Get(), TEXT("/grants/submit"), Body);
        TestTrue(TEXT("B: a terminal submit is not ok"), Reply && !Reply->GetBoolField(TEXT("ok")));
    });
    ExpectFailedClosed(this, R, TEXT("grant"));
    Do([R, H] {
        if (H->Rpc) H->Rpc->StopServer();
        H->Rpc.Reset();
        if (R->G())
        {
            R->G()->PauseLatch(false);
            R->G()->InjectSubmitCode(UC_POISONED, 0);
        }
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERpcSimWaitSettlesTest, "UnrealCitizen.Sim.Identity.PIE.RpcSimWaitSettles", Flags)
bool FUCIdentityPIERpcSimWaitSettlesTest::RunTest(const FString&)
{
    // Review r6 #10: /sim/wait is bound to its session: a fatal close (failed closed, nothing reopened, the generation
    // unchanged) settles a waiting reply at once (before: it waited out its timeout).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FHttpProbe> H = MakeShared<FHttpProbe>();
    Begin(this, R);
    Do([this, R, H] { StartProbeServer(*this, H, R->W.Get()); });
    HttpSend(this, H, [] { return FString(TEXT("/sim/wait")); },
             [R] { return FString::Printf(TEXT("{\"tick\":%lld,\"timeout_s\":10}"), (long long)(R->Sim()->View().Tick + 100000000)); });
    WaitMs(this, R, TEXT("the wait registered"), 500);
    Do([R] { EntryFail(R->Sim(), UC_POISONED, TEXT("test: a fatal close")); });
    HttpAwait(this, H, TEXT("the reply"));
    Do([this, H] {
        // Settled by the close, not by the wait's timeout (wall time is no witness: an editor stall can hold the game thread).
        AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE sim wait answered after %.1f s"), H->Finished - H->Started));
        TestTrue(FString::Printf(TEXT("not ok: its session closed, not the timeout (%s)"), *H->Text.Right(200)),
                 H->Code != 200 && H->Text.Contains(TEXT("session closed")) && !H->Text.Contains(TEXT("timed out")));
    });
    ExpectFailedClosed(this, R, TEXT("test: a fatal close"));
    Do([H] {
        if (H->Rpc) H->Rpc->StopServer();
        H->Rpc.Reset();
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEVehicleOrdinalTest, "UnrealCitizen.Sim.Identity.PIE.VehicleOrdinal", Flags)
bool FUCIdentityPIEVehicleOrdinalTest::RunTest(const FString&)
{
    // Review r6 #13: /sim/ship/create's vehicle given as a decimal ordinal is read as digits within uint32: an out-of-range,
    // fractional or signed one is refused, never narrowed to another vehicle (before: "4294967296" made ordinal 0).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        const int32 Before = LedgerOf(R->Sim()).Num();
        for (const TCHAR* Class : {TEXT("4294967296"), TEXT("1.5"), TEXT("18446744073709551617"), TEXT("-0")})
        {
            TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
            Body->SetStringField(TEXT("vehicle"), Class);
            Body->SetNumberField(TEXT("frame"), R->Frame);
            Body->SetArrayField(TEXT("pos_mm"), {MakeShared<FJsonValueNumber>(990000.0), MakeShared<FJsonValueNumber>(0.0), MakeShared<FJsonValueNumber>(400000.0)});
            Body->SetBoolField(TEXT("actor"), false);
            const TSharedPtr<FJsonObject> Reply = CallRoute(R->W.Get(), TEXT("/sim/ship/create"), Body);
            TestTrue(FString::Printf(TEXT("vehicle \"%s\" refused"), Class), Reply && !Reply->GetBoolField(TEXT("ok")));
        }
        TestEqual(TEXT("no placement made"), LedgerOf(R->Sim()).Num(), Before);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELegacyReplacementRefusedTest, "UnrealCitizen.Sim.Identity.PIE.LegacyReplacementRefused", Flags)
bool FUCIdentityPIELegacyReplacementRefusedTest::RunTest(const FString&)
{
    // Review r6 #11: a scenario on the legacy session whose restart's replacement does not open fails with it (before: the
    // failed open broadcast nothing, and the run went on reporting Running without a session).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (legacy replacement refused)"));
        return true;
    }
    AddExpectedError(TEXT("UCSIM_SESSION open"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("SCENARIO_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(this, TEXT("the scenario running on the legacy session"), 900, [R] {
        const TArray<UWorld*> Worlds = PieWorlds();
        if (Worlds.Num() != 1) return false;
        R->W = Worlds[0];
        const UUCSimSubsystem* S = R->Sim();
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return S && S->HasSession() && S->View().Tick > 30 && Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running;
    });
    Do([this, R] {
        TestTrue(TEXT("a legacy session"), R->Sim()->HasSession() && !R->Sim()->IsBundle());
        UUCSimSubsystem::FailNextLegacyOpenForTests(UC_INVALID);
        EntryRestart(R->Sim());
    });
    Step(this, TEXT("the scenario failed with its refused replacement"), 30, [R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed;
    });
    Do([this, R] {
        TestFalse(TEXT("no session"), R->Sim()->HasSession());
        TestTrue(TEXT("failed closed"), R->Sim()->HasFailed());
    });
    Do([] { UUCSimSubsystem::FailNextLegacyOpenForTests(0); }, true);
    End(this);
    return true;
}

namespace
{
/** Review r7: a host for one route whose deferred reply's poll the test runs itself. */
struct FCaptureHost final : ISCRpcHost
{
    UWorld* W = nullptr;
    FPoll Poll;
    UWorld* World() const override { return W; }
    void Defer(const FString&, double, FPoll InPoll) override { Poll = MoveTemp(InPoll); }
};
TSharedPtr<FJsonObject> CallRouteCaptured(FCaptureHost& Host, const FString& Path, const TSharedPtr<FJsonObject>& Body)
{
    TSharedPtr<FJsonObject> Out;
    for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All())
    {
        TMap<FString, ISCRpcExtension::FRoute> Routes;
        X->Routes(Routes);
        if (const ISCRpcExtension::FRoute* Route = Routes.Find(Path)) (*Route)(Body, Host, [&Out](const TSharedPtr<FJsonObject>& B) { Out = B; });
    }
    return Out;
}
/** PIE on the c2_hangar legacy fixture: the scenario running on the legacy session, its C2 loaded. */
void BeginLegacyC2(FAutomationTestBase* T, const TSharedRef<FRun>& R)
{
    UUCSimSubsystem::SetToyForTests(false);
    GAborted = false;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(T, TEXT("the scenario running on the legacy session"), 900, [R] {
        const TArray<UWorld*> Worlds = PieWorlds();
        if (Worlds.Num() != 1) return false;
        R->W = Worlds[0];
        const UUCSimSubsystem* S = R->Sim();
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return S && S->HasSession() && !S->IsBundle() && S->View().Tick > 30 && Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running &&
               USCViewerSubsystem::Get(R->W.Get())->GetVehicle() && R->G() && R->G()->IsOpen();
    });
}
/** An exterior door of A that no lift drives and no lift gateway uses (INDEX_NONE: none). */
int32 LegacyExteriorDoor(const ASCVehicle& A)
{
    TSet<int32> Gateways;
    for (const TSharedPtr<FSCLift>& L : A.Lifts)
        for (const FSCLiftDoor& G : L->GatewayDoors) Gateways.Add(A.DoorForRig(G.Rig.Get()));
    for (int32 I = 0; I < A.ShipDoors.Num(); ++I)
        if (A.ShipDoors[I].Group == ESCShipDoorGroup::Exterior && A.Doors.IsValidIndex(I) && A.Doors[I].Rig && !A.IsLiftDriven(A.Doors[I].Rig.Get()) && !Gateways.Contains(I))
            return I;
    return INDEX_NONE;
}
/** After the scenario's session failed closed and a restart: the instance on the legacy session (the run ended its bundle). */
void ToLegacy(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& Why)
{
    Do([R, Why] { EntryFail(R->Sim(), UC_POISONED, Why); });
    ExpectFailedClosed(T, R, Why);
    Do([T, R] { T->TestTrue(TEXT("restart onto the legacy session"), EntryRestart(R->Sim())); });
    ExpectSessionAgain(T, R);
    Do([T, R] { T->TestFalse(TEXT("a legacy session (the run ended its bundle)"), R->Sim()->IsBundle()); });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEShutdownDeliveryTest, "UnrealCitizen.Sim.Identity.PIE.ShutdownDelivery", Flags)
bool FUCIdentityPIEShutdownDeliveryTest::RunTest(const FString&)
{
    // Review r7 #1 (P1), #2: what is queued when PIE ends is settled by one shutdown drain over both queues in the order it was
    // queued: a held grant's loss, the instance's failure notice, an answer queued after it, and an answer a callback asks for
    // during that drain, each once. A restart asked for from those callbacks is refused (before: the arbiter flushed its queue
    // first, the sim its own after its final close; a restart there reopened a session, and an answer queued across the two
    // flushes was never delivered).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 2);
    ExpectScenarioFailure(*this); // the run fails at the first failure, delivered in a frame of its own
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey K{ESCGrantKind::Garage, 0x5EED00A700000001ull}, K2{ESCGrantKind::Garage, 0x5EED00A700000002ull},
        K3{ESCGrantKind::Garage, 0x5EED00A700000003ull};
    const TSharedRef<FString> Order = MakeShared<FString>();
    Begin(this, R);
    ToLegacy(this, R, TEXT("test: onto the legacy session"));
    Do([R, K, Order] {
        R->G()->Claim(K, [R](const FSCGrantOutcome& O) { R->Values.Add(TEXT("granted"), O.bGranted ? 1 : 0); },
                      [R, Order] {
                          *Order += TEXT("loss ");
                          R->Values.Add(TEXT("restart.loss"), R->Sim() && R->Sim()->Restart() ? 1 : 0);
                      });
    });
    Step(this, TEXT("held"), 30, [R] { return R->Values.FindRef(TEXT("granted")) == 1; });
    Do([R, K2, K3, Order] {
        UUCSimSubsystem* S = R->Sim();
        UUCGrantSubsystem* G = R->G();
        S->OnSessionFailed.AddLambda([R, K2, Order, G](UUCSimSubsystem& Sim) {
            *Order += TEXT("failed ");
            R->Values.Add(TEXT("restart.failed"), Sim.Restart() ? 1 : 0);
            G->Claim(K2, [R, Order](const FSCGrantOutcome&) {
                *Order += TEXT("late ");
                ++R->Values.FindOrAdd(TEXT("late.calls"));
            });
        });
        S->HoldDeliveriesForTests(true); // nothing delivered before PIE ends: the shutdown drain settles it all
        EntryFail(S, UC_POISONED, TEXT("test: shutdown")); // the loss, then the failure notice, queued
        G->Claim(K3, [R, Order](const FSCGrantOutcome&) {
            *Order += TEXT("after ");
            ++R->Values.FindOrAdd(TEXT("after.calls"));
        });
    });
    End(this);
    Do([this, R, Order] {
        TestEqual(TEXT("settled in the order queued, across both queues"), Order->TrimEnd(), FString(TEXT("loss failed after late")));
        TestEqual(TEXT("a restart from a loss callback at shutdown refused"), R->Values.FindRef(TEXT("restart.loss")), uint64(0));
        TestEqual(TEXT("a restart from a failure notice at shutdown refused"), R->Values.FindRef(TEXT("restart.failed")), uint64(0));
        TestEqual(TEXT("the answer queued after the notice delivered once"), R->Values.FindRef(TEXT("after.calls")), uint64(1));
        TestEqual(TEXT("the answer a callback asked for during the drain delivered once"), R->Values.FindRef(TEXT("late.calls")), uint64(1));
    }, true);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEViewerNotificationsTest, "UnrealCitizen.Sim.Identity.PIE.ViewerNotifications", Flags)
bool FUCIdentityPIEViewerNotificationsTest::RunTest(const FString&)
{
    // Review r7 #4: the viewer's OnVehiclesChanged for a placement's actor (spawned, removed when Gone, removed by a close) is
    // never broadcast inside a lifecycle operation (before: from the ledger's OnGone, from the close's walk, and the spawn
    // from the latch).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FDelegateHandle> H = MakeShared<FDelegateHandle>();
    Begin(this, R);
    Do([R, H] {
        *H = USCViewerSubsystem::Get(R->W.Get())->OnVehiclesChanged.AddLambda([R] {
            ++R->Values.FindOrAdd(TEXT("calls"));
            if (R->Sim() && R->Sim()->InLifecycleOperation()) ++R->Values.FindOrAdd(TEXT("inside"));
        });
    });
    Do([this, R] { PlaceGolem(this, R, TEXT("a"), 480); });
    Step(this, TEXT("a live"), 300, [R] { return Is(R, TEXT("a"), EUCPlacementState::Live); });
    Do([this, R] {
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("a")], Error));
    });
    Step(this, TEXT("a Gone"), 90, [R] { return Is(R, TEXT("a"), EUCPlacementState::Gone); });
    Do([this, R] { PlaceGolem(this, R, TEXT("b"), 510); });
    Step(this, TEXT("b live"), 300, [R] { return Is(R, TEXT("b"), EUCPlacementState::Live); });
    Do([this, R] { TestTrue(TEXT("restart (its close removes b's actor)"), EntryRestart(R->Sim())); });
    ExpectSessionAgain(this, R);
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R] {
        TestTrue(FString::Printf(TEXT("the viewer notified (%llu)"), (unsigned long long)R->Values.FindRef(TEXT("calls"))), R->Values.FindRef(TEXT("calls")) >= 3);
        TestEqual(TEXT("never inside a lifecycle operation"), R->Values.FindRef(TEXT("inside")), uint64(0));
    });
    Do([R, H] {
        if (USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get())) V->OnVehiclesChanged.Remove(*H);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDestroyHookSnapshotTest, "UnrealCitizen.Sim.Identity.PIE.DestroyHookSnapshot", Flags)
bool FUCIdentityPIEDestroyHookSnapshotTest::RunTest(const FString&)
{
    // Review r7 #5: the destroy observer gets a snapshot, not the ledger's storage, and cannot place a ship from inside (the
    // insertion would move the placement the ledger goes on submitting).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 540); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        const uint64 Token = R->Tokens[TEXT("golem")];
        LedgerOf(R->Sim()).BeforeDestroyForTests = [this, R, Token](const FUCPlacement& X) {
            if (X.Token != Token || R->Values.Contains(TEXT("live_ref"))) return;
            const bool bLive = &X == LedgerOf(R->Sim()).Find(Token);
            R->Values.Add(TEXT("live_ref"), bLive ? 1 : 0);
            if (bLive) return; // the old contract: a live reference (placing here would move it)
            FString Error;
            uint64 Id = 0;
            FUCSimSession* S = SessionOf(R->Sim());
            const TOptional<UCCanon::FCanonContent> V = UCCanon::FContentReader::Vehicle(*S, TEXT("DRAK_Golem"));
            const TOptional<UCCanon::FCanonContent> F = UCCanon::FContentReader::Frame(*S, R->Frame);
            const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
            Body->SetArrayField(TEXT("pos_mm"), {MakeShared<FJsonValueNumber>(570000.0), MakeShared<FJsonValueNumber>(0.0), MakeShared<FJsonValueNumber>(400000.0)});
            const TOptional<UCCanon::FCallerPose> Pose = UCCanon::FRpcPoseParser::Parse(Body, Error);
            const uint64 Placed = V && F && Pose ? R->Sim()->PlaceShipTyped(*V, *F, *Pose, nullptr, 0, {}, false, Error, Id) : 0;
            R->Values.Add(TEXT("placed_inside"), Placed);
        };
        FString Error;
        TestTrue(TEXT("teardown"), LedgerOf(R->Sim()).Teardown(Token, Error));
    });
    Step(this, TEXT("Gone"), 90, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Gone); });
    Do([this, R] {
        TestEqual(TEXT("the observer got a snapshot, not the ledger's placement"), R->Values.FindRef(TEXT("live_ref")), uint64(0));
        TestEqual(TEXT("no placement made from inside the observer"), R->Values.FindRef(TEXT("placed_inside")), uint64(0));
        TestEqual(TEXT("one destroy"), P(R, TEXT("golem"))->DestroyAttempts, 1);
    });
    Do([R] { UnwatchDestroy(R); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEFailNotPostponedTest, "UnrealCitizen.Sim.Identity.PIE.FailNotPostponed", Flags)
bool FUCIdentityPIEFailNotPostponedTest::RunTest(const FString&)
{
    // Review r7 #7: a failure pending, and a caller that asks again on every refusal: the failure is applied once what was
    // queued before it is delivered; the later refusals do not postpone it (before: it waited for both queues to be empty,
    // which the chain never let happen).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey K{ESCGrantKind::Garage, 0x5EED00A700000004ull};
    const TSharedRef<TFunction<void()>> Ask = MakeShared<TFunction<void()>>();
    Begin(this, R);
    Do([R, K, Ask] {
        TWeakPtr<TFunction<void()>> WeakAsk = Ask;
        *Ask = [R, K, WeakAsk] {
            R->G()->Claim(K, [R, WeakAsk](const FSCGrantOutcome&) {
                ++R->Values.FindOrAdd(TEXT("asks"));
                // Asks again on every answer until the session has failed closed (or the test lets go).
                if (R->Values.FindRef(TEXT("stop")) || !R->Sim() || R->Sim()->HasFailed()) return;
                if (const TSharedPtr<TFunction<void()>> Again = WeakAsk.Pin()) (*Again)();
            });
        };
        R->G()->InjectViewCode(UC_POISONED);
        uint32 Code = 0;
        R->G()->ViewJson(ESCGrantKind::Garage, K.Id, Code); // a terminal read: the failure pending
        (*Ask)();
    });
    ExpectFailedClosed(this, R, TEXT("grant"));
    Do([R, Ask] {
        R->Values.Add(TEXT("stop"), 1);
        *Ask = nullptr; // (held until here: the chain's strong reference)
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDeferredReleaseHandleTest, "UnrealCitizen.Sim.Identity.PIE.DeferredReleaseHandle", Flags)
bool FUCIdentityPIEDeferredReleaseHandleTest::RunTest(const FString&)
{
    // Review r7 #9: a deferred release's answer keeps the handle its caller holds. (A) its retry finds the key no longer held:
    // an earlier callback of the same delivery abandons the handle, and the release's callback never runs. (B) a close answers
    // it unknown: the same (before: a fresh handle, or a handle the close's queue was not searched for).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey KH{ESCGrantKind::Garage, 0x5EED00A700000011ull}, KC{ESCGrantKind::Garage, 0x5EED00A700000012ull},
        KH2{ESCGrantKind::Garage, 0x5EED00A700000013ull}, KD{ESCGrantKind::Garage, 0x5EED00A700000014ull};
    Begin(this, R);
    Do([R, KH, KH2] {
        ClaimCounted(R, TEXT("held"), KH);
        ClaimCounted(R, TEXT("held2"), KH2);
    });
    Step(this, TEXT("both held"), 30, [R] { return R->Values.FindRef(TEXT("held.granted")) == 1 && R->Values.FindRef(TEXT("held2.granted")) == 1; });
    Do([R, KH] {
        FSCGrantView V;
        R->G()->Read(KH, V);
        Submit(R, TEXT("raw.release"), KH.Kind, KH.Id, UC_RELEASE, V.Epoch, 0); // the registrar lets it go behind the cache
    });
    Step(this, TEXT("A: let go in the registrar"), 10, [R, KH] {
        FSCGrantView V;
        return R->G()->Read(KH, V) && V.Holder != R->Sim()->Actor();
    });
    Do([this, R, KH, KC] {
        R->G()->PauseLatch(true);
        R->G()->ForgetHeld(KH);
        ClaimCounted(R, TEXT("c"), KC, [R] { R->G()->Abandon(R->Values[TEXT("rel.handle")]); });
        R->G()->BusyNextReleaseReads(1);
        R->Values.Add(TEXT("rel.calls"), 0);
        R->Values.Add(TEXT("rel.handle"), R->G()->Release(KH, [R](const FSCGrantOutcome&) { ++R->Values.FindOrAdd(TEXT("rel.calls")); }));
        TestEqual(TEXT("A: the release deferred"), R->G()->DeferredReleaseCount(), 1);
    });
    Step(this, TEXT("A: c decided in the registrar"), 10, [R, KC] { return RegistrarDecided(R, KC, R->Values[TEXT("c.request")]); });
    Do([R] { R->G()->PauseLatch(false); }); // one latch: c's decision, then the deferred release's retry (not held)
    Step(this, TEXT("A: c answered"), 30, [R] { return R->Values.FindRef(TEXT("c.calls")) == 1; });
    WaitMs(this, R, TEXT("A: a second more"), 1000);
    Do([this, R] { TestEqual(TEXT("A: the abandoned deferred release never answered"), R->Values.FindRef(TEXT("rel.calls")), uint64(0)); });
    Do([this, R, KH2, KD] {
        R->G()->PauseLatch(true);
        ClaimCounted(R, TEXT("d"), KD, [R] { R->G()->Abandon(R->Values[TEXT("rel2.handle")]); }); // undecided at the close
        R->G()->ForgetHeld(KH2);
        R->G()->BusyNextReleaseReads(1);
        R->G()->HoldDeferredReleases(true);
        R->Values.Add(TEXT("rel2.calls"), 0);
        R->Values.Add(TEXT("rel2.handle"), R->G()->Release(KH2, [R](const FSCGrantOutcome&) { ++R->Values.FindOrAdd(TEXT("rel2.calls")); }));
        TestEqual(TEXT("B: the release deferred"), R->G()->DeferredReleaseCount(), 1);
        TestTrue(TEXT("B: restart"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("B: d answered"), 60, [R] { return R->Values.FindRef(TEXT("d.calls")) == 1; });
    WaitMs(this, R, TEXT("B: a second more"), 1000);
    Do([this, R] { TestEqual(TEXT("B: the abandoned deferred release never answered"), R->Values.FindRef(TEXT("rel2.calls")), uint64(0)); });
    Do([R] {
        if (!R->G()) return;
        R->G()->PauseLatch(false);
        R->G()->HoldDeferredReleases(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEReleaserOwnEpochTest, "UnrealCitizen.Sim.Identity.PIE.ReleaserOwnEpoch", Flags)
bool FUCIdentityPIEReleaserOwnEpochTest::RunTest(const FString&)
{
    // Review r7 #10: on the legacy session, claim A's callback restarts it (a synchronous replacement) and a cleanup handle of
    // the replacement releases claim B's key before B's answer is delivered: B's caller still gets its answer, once, unknown
    // (before: the handle abandoned B's queued answer, and its caller heard nothing).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey KA{ESCGrantKind::Garage, 0x5EED00A700000021ull}, KB{ESCGrantKind::Garage, 0x5EED00A700000022ull};
    Begin(this, R);
    ToLegacy(this, R, TEXT("test: onto the legacy session"));
    Do([R, KA, KB] {
        R->G()->PauseLatch(true);
        ClaimCounted(R, TEXT("a"), KA, [R, KB] {
            R->Values.Add(TEXT("restart"), EntryRestart(R->Sim()) ? 1 : 0);
            const FSCGrantReleaser Release = R->G()->Releaser(); // the replacement's
            Release(KB, {});
        });
        ClaimCounted(R, TEXT("b"), KB);
    });
    Step(this, TEXT("both decided in the registrar"), 10, [R, KA, KB] {
        return RegistrarDecided(R, KA, R->Values[TEXT("a.request")]) && RegistrarDecided(R, KB, R->Values[TEXT("b.request")]);
    });
    Do([R] { R->G()->PauseLatch(false); });
    Step(this, TEXT("a answered"), 30, [R] { return R->Values.FindRef(TEXT("a.calls")) == 1; });
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R] {
        TestEqual(TEXT("the legacy restart from a's callback done"), R->Values.FindRef(TEXT("restart")), uint64(1));
        TestEqual(TEXT("b answered once"), R->Values.FindRef(TEXT("b.calls")), uint64(1));
        TestEqual(TEXT("b unknown (its session closed)"), R->Values.FindRef(TEXT("b.unknown")), uint64(1));
    });
    Do([R] {
        if (R->G()) R->G()->PauseLatch(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELedgerStopsOnFailureTest, "UnrealCitizen.Sim.Identity.PIE.LedgerStopsOnFailure", Flags)
bool FUCIdentityPIELedgerStopsOnFailureTest::RunTest(const FString&)
{
    // Review r7 #11: a terminal registrar read in one placement's teardown wait stops the rest of that ledger pass: a second
    // placement awaiting its registration is not registered on the failing session (before: only a broken invariant stopped
    // the pass, and the registration went to the registrar directly).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("one"), 600); });
    Step(this, TEXT("one live"), 300, [R] { return Is(R, TEXT("one"), EUCPlacementState::Live); });
    Do([this, R] {
        LedgerOf(R->Sim()).InjectRegisterBusy(100000000);
        PlaceGolem(this, R, TEXT("two"), 630);
    });
    Step(this, TEXT("two awaiting its registration"), 300, [R] { const FUCPlacement* X = P(R, TEXT("two")); return X && X->bAwaitingRegister; });
    Do([this, R] {
        R->Values.Add(TEXT("registrations"), uint64(LedgerOf(R->Sim()).RegisterCalls()));
        R->G()->BusyNextShipReads(1); // the teardown's first wait: a busy row, waiting
        FString Error;
        TestTrue(TEXT("teardown of one"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("one")], Error));
        TestTrue(TEXT("one still leaving (its rows unread)"), P(R, TEXT("one"))->bLeavingPending);
        R->G()->TerminalNextShipRead(); // the next pass: one's row read is terminal
        LedgerOf(R->Sim()).InjectRegisterBusy(0); // and two's registration would go through
    });
    ExpectFailedClosed(this, R, TEXT("grant"));
    Do([this, R] {
        TestEqual(TEXT("no registrar call after the terminal read"), uint64(LedgerOf(R->Sim()).RegisterCalls()), R->Values[TEXT("registrations")]);
    });
    Do([R] {
        if (R->Sim()) LedgerOf(R->Sim()).InjectRegisterBusy(0);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDoorOrderRestartTest, "UnrealCitizen.Sim.Identity.PIE.DoorOrderRestart", Flags)
bool FUCIdentityPIEDoorOrderRestartTest::RunTest(const FString&)
{
    // Review r7 #12: on the legacy session (the c2_hangar legacy fixture), a shared door's order queued behind a write in
    // flight; the session restarts. The write is answered unknown, and the queued order is settled as its session's, never
    // written through the replacement (before: issued through the replacement's arbiter).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (door order restart)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginLegacyC2(this, R);
    Do([this, R] {
        ASCVehicle* A = USCViewerSubsystem::Get(R->W.Get())->GetVehicle();
        const int32 Door = LegacyExteriorDoor(*A);
        if (!TestTrue(TEXT("a shared exterior door of the C2"), Door != INDEX_NONE && SCGrants::DoorKey(*A, Door).Kind == ESCGrantKind::Door)) return;
        R->Values.Add(TEXT("door"), uint64(Door));
        FSCGrantView View;
        R->G()->Read(SCGrants::DoorKey(*A, Door), View);
        R->Values.Add(TEXT("epoch0"), View.Epoch);
        R->G()->HoldQueue(true); // the first write stays in flight
        const bool bOpen = A->IsDoorOpen(Door);
        A->RequestDoorGrant(Door, bOpen ? ESCShipDoorAction::Close : ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, [R](const FString&) { ++R->Values.FindOrAdd(TEXT("first.calls")); }, false);
        A->RequestDoorGrant(Door, bOpen ? ESCShipDoorAction::Open : ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, [R](const FString& Why) {
            ++R->Values.FindOrAdd(TEXT("second.calls"));
            R->Values.Add(TEXT("second.refused"), Why.IsEmpty() ? 0 : 1);
        }, false);
        TestTrue(TEXT("the second order queued behind the first"), A->IsDoorGrantPending(Door));
        TestTrue(TEXT("restart (legacy: the replacement at once)"), EntryRestart(R->Sim()));
        R->G()->HoldQueue(false);
    });
    Step(this, TEXT("both orders answered"), 30, [R] { return R->Values.FindRef(TEXT("first.calls")) >= 1 && R->Values.FindRef(TEXT("second.calls")) >= 1; });
    WaitMs(this, R, TEXT("two seconds more"), 2000);
    Do([this, R] {
        ASCVehicle* A = USCViewerSubsystem::Get(R->W.Get())->GetVehicle();
        FSCGrantView View;
        TestTrue(TEXT("read"), R->G()->Read(SCGrants::DoorKey(*A, int32(R->Values[TEXT("door")])), View));
        TestEqual(TEXT("nothing written through the replacement"), View.Epoch, R->Values[TEXT("epoch0")]);
        TestEqual(TEXT("the queued order answered once"), R->Values.FindRef(TEXT("second.calls")), uint64(1));
        TestEqual(TEXT("the queued order refused"), R->Values.FindRef(TEXT("second.refused")), uint64(1));
    });
    Do([R] {
        if (R->G()) R->G()->HoldQueue(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIESimWaitPinsTest, "UnrealCitizen.Sim.Identity.PIE.SimWaitPins", Flags)
bool FUCIdentityPIESimWaitPinsTest::RunTest(const FString&)
{
    // Review r7 #14: a /sim/wait of a restarted session settles without touching the replacement's requests: the replacement's
    // request with the same (entity, request) keeps its own waiter's pin (before: the old wait unpinned it).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H1 = MakeShared<FCaptureHost>(), H2 = MakeShared<FCaptureHost>();
    Begin(this, R);
    Do([] { UUCSimSubsystem::SetToyForTests(true); }); // the replacement carries the toy bodies (entity 1)
    ToLegacy(this, R, TEXT("test: onto the legacy session"));
    // One request of the toy body (entity 1) submitted (retried each frame until admitted: its lane opens once its create
    // applied), its receipt left unread, and a /sim/wait on it.
    auto WaitOn = [this, R](const TSharedRef<FCaptureHost>& H, const FString& Tag) {
        Do([R] { R->Sim()->SkipReadsFor(600.0); }); // its receipt is not read: the wait stays open
        Step(this, Tag + TEXT(": a request submitted and waited on"), 30, [R, H, Tag] {
            UcAdmission A;
            uint64 Request = 0;
            if (R->Sim()->Submit(UC_THRUST, 1, 10, 0, A, Request) != UC_OK || !Request || !R->Sim()->FindRequest(1, Request)) return false;
            R->Values.Add(Tag, Request);
            H->W = R->W.Get();
            TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
            // As the RPC reader hands them over: integer tokens as decimal strings.
            Body->SetStringField(TEXT("entity"), TEXT("1"));
            Body->SetStringField(TEXT("request"), FString::Printf(TEXT("%llu"), (unsigned long long)Request));
            Body->SetStringField(TEXT("timeout_s"), TEXT("30"));
            CallRouteCaptured(*H, TEXT("/sim/wait"), Body);
            return true;
        });
    };
    WaitOn(H1, TEXT("r1"));
    Do([this, R, H1] {
        const FUCSimRequest* Q = R->Sim()->FindRequest(1, R->Values[TEXT("r1")]);
        TestTrue(TEXT("the first wait pinned its request"), Q && Q->Waiters == 1 && H1->Poll);
        R->Sim()->SkipReadsFor(0.0);
        TestTrue(TEXT("restart"), EntryRestart(R->Sim()));
    });
    ExpectSessionAgain(this, R);
    WaitOn(H2, TEXT("r2"));
    Do([this, R, H1, H2] {
        AddInfo(FString::Printf(TEXT("UCIDENTITY_PIE request ids r1=%llu r2=%llu"), (unsigned long long)R->Values[TEXT("r1")], (unsigned long long)R->Values[TEXT("r2")]));
        TestEqual(TEXT("the replacement's request has the same (entity, request)"), R->Values[TEXT("r2")], R->Values[TEXT("r1")]);
        const TSharedPtr<FJsonObject> Old = H1->Poll ? H1->Poll(false) : nullptr;
        TestTrue(TEXT("the old wait settled: its session restarted"), Old && !Old->GetBoolField(TEXT("ok")));
        const FUCSimRequest* Q = R->Sim()->FindRequest(1, R->Values[TEXT("r2")]);
        TestTrue(FString::Printf(TEXT("the replacement's waiter keeps its pin (%d)"), Q ? Q->Waiters : -1), Q && Q->Waiters == 1);
        R->Sim()->SkipReadsFor(0.0);
    });
    Do([R] {
        UUCSimSubsystem::SetToyForTests(false);
        if (R->Sim()) R->Sim()->SkipReadsFor(0.0);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEGrantReplyHistoryTest, "UnrealCitizen.Sim.Identity.PIE.GrantReplyHistory", Flags)
bool FUCIdentityPIEGrantReplyHistoryTest::RunTest(const FString&)
{
    // Review r7 #15: a waiting /grants/submit replies from its settled answer, also once the record left the bounded history
    // (before: it read the record again and reported "its session closed" while the session was open).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H = MakeShared<FCaptureHost>();
    Begin(this, R);
    Do([this, R, H] {
        H->W = R->W.Get();
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), TEXT("garage"));
        Body->SetStringField(TEXT("id"), TEXT("5eed00a700000031"));
        Body->SetStringField(TEXT("op"), TEXT("claim"));
        Body->SetBoolField(TEXT("wait"), true);
        CallRouteCaptured(*H, TEXT("/grants/submit"), Body);
        TestTrue(TEXT("the reply deferred"), bool(H->Poll));
        R->Values.Add(TEXT("request"), R->G()->LastRequestId());
    });
    Step(this, TEXT("decided"), 30, [R] {
        const FUCGrantRecord* Rec = R->G()->FindRecord(R->Values[TEXT("request")]);
        return Rec && Rec->Terminal;
    });
    WaitMs(this, R, TEXT("delivered"), 500);
    Do([this, R, H] {
        R->G()->ForgetRecordForTests(R->Values[TEXT("request")]);
        const TSharedPtr<FJsonObject> Reply = H->Poll ? H->Poll(false) : nullptr;
        TestTrue(TEXT("answered from the settlement, ok"), Reply && Reply->GetBoolField(TEXT("ok")));
        FString Terminal;
        TestTrue(TEXT("with its terminal"), Reply && Reply->TryGetStringField(TEXT("terminal"), Terminal) && !Terminal.IsEmpty());
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELegacyRelockRestartTest, "UnrealCitizen.Sim.Identity.PIE.LegacyRelockRestart", Flags)
bool FUCIdentityPIELegacyRelockRestartTest::RunTest(const FString&)
{
    // Review r7 #13: on the legacy session (the c2_hangar legacy fixture), the owner's cargo open of a locked C2 door armed its
    // relock with a veto active; the session restarts; the veto is lifted on the replacement: the relock belonged to the
    // closed session and writes nothing (before: the session check covered strict doors only).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (legacy relock)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginLegacyC2(this, R);
    auto Ship = [R]() { return USCViewerSubsystem::Get(R->W.Get())->GetVehicle(); };
    auto DoorOf = [R]() { return int32(int64(R->Values.FindRef(TEXT("door")))); };
    Do([this, R, Ship] {
        ASCVehicle* A = Ship();
        const int32 Door = LegacyExteriorDoor(*A);
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("an exterior door of the C2"), Door != INDEX_NONE)) return;
        TestFalse(TEXT("a legacy (not strict) door"), A->IsStrictDoor(Door));
        A->RequestDoorGrant(Door, ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Lock, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("closed and locked"), 30, [Ship, DoorOf] {
        ASCVehicle* A = Ship();
        return !A->IsDoorGrantPending(DoorOf()) && !A->IsDoorPlaying(DoorOf()) && !A->IsDoorOpen(DoorOf()) && A->IsDoorLocked(DoorOf());
    });
    Do([Ship, DoorOf] {
        ASCVehicle* A = Ship();
        const int32 Door = DoorOf();
        A->SetCargoRelockForTests(Door, false);
        ASCVehicle::AddDoorUseQuery(TEXT("test_legacy"), [A, Door](const ASCVehicle& V, int32 I) { return &V == A && I == Door ? FString(TEXT("test")) : FString(); });
        A->FencedDoorPlay(Door, true, A->ShipLinkPlayer(), true); // the owner's cargo access: unlocked, played open, the relock armed
    });
    Step(this, TEXT("the cargo open played"), 30, [Ship, DoorOf] {
        ASCVehicle* A = Ship();
        return !A->IsDoorGrantPending(DoorOf()) && !A->IsDoorPlaying(DoorOf()) && A->IsDoorOpen(DoorOf());
    });
    Do([this, R, Ship, DoorOf] {
        TestTrue(TEXT("the relock armed"), Ship()->HasCargoRelock(DoorOf()));
        FSCGrantView View;
        TestTrue(TEXT("read"), R->G()->Read(SCGrants::DoorKey(*Ship(), DoorOf()), View));
        R->Values.Add(TEXT("epoch"), View.Epoch);
        R->Values.Add(TEXT("session"), R->Sim()->SessionEpoch());
        TestTrue(TEXT("restart (legacy: the replacement at once)"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the replacement session"), 120, [R] {
        UUCSimSubsystem* S = R->Sim();
        return S && S->HasSession() && S->SessionEpoch() != R->Values[TEXT("session")] && S->View().Tick > 30 && R->G() && R->G()->IsOpen();
    });
    Do([] { ASCVehicle::RemoveDoorUseQuery(TEXT("test_legacy")); });
    WaitMs(this, R, TEXT("two seconds of restore ticks"), 2000);
    Do([this, R, Ship, DoorOf] {
        FSCGrantView View;
        TestFalse(TEXT("the closed session's relock consumed"), Ship()->HasCargoRelock(DoorOf()));
        TestTrue(TEXT("read"), R->G()->Read(SCGrants::DoorKey(*Ship(), DoorOf()), View));
        TestEqual(TEXT("nothing written through the replacement"), View.Epoch, R->Values[TEXT("epoch")]);
        TestTrue(TEXT("still open, as the cargo open left it"), Ship()->IsDoorOpen(DoorOf()));
    });
    Do([] { ASCVehicle::RemoveDoorUseQuery(TEXT("test_legacy")); }, true);
    End(this);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIENestedLifecycleRefusedTest, "UnrealCitizen.Sim.Identity.PIE.NestedLifecycleRefused", Flags)
bool FUCIdentityPIENestedLifecycleRefusedTest::RunTest(const FString&)
{
    // Review r8 (I1): Restart, OpenBundle and EndBundle asked for while a lifecycle operation is on the stack are refused
    // (logged, the caller answered), never deferred: the session is the same inside and after the operation (before: each
    // was queued and applied later, in an order of its own, r7 #8, r8 #4).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        UUCSimSubsystem* S = R->Sim();
        R->Values.Add(TEXT("epoch0"), S->SessionEpoch());
        const FString Pack = S->BundlePackForTests(), Digest = S->BundleDigestForTests();
        auto Entry = FUCSimLifecycleTestAccess::Entry(*S); // an allowed caller, but an operation is on the stack
        UUCSimSubsystem::FLifecycleScope Scope(*S);
        FString Error;
        TestFalse(TEXT("a nested restart refused"), EntryRestart(S));
        TestFalse(TEXT("a nested bundle open refused"), S->OpenBundle(Pack, Digest, Error));
        S->EndBundle(TEXT("test: a nested bundle end"));
        TestTrue(TEXT("inside: the same session"), S->HasSession() && S->IsBundle() && !S->IsOpening() && S->SessionEpoch() == R->Values[TEXT("epoch0")]);
    });
    WaitMs(this, R, TEXT("two seconds more"), 2000);
    Do([this, R] {
        UUCSimSubsystem* S = R->Sim();
        TestTrue(TEXT("after: the same bundle session, nothing applied later"), S->HasSession() && S->IsBundle() && !S->IsOpening() && S->SessionEpoch() == R->Values[TEXT("epoch0")]);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEVehiclesChangedReentryTest, "UnrealCitizen.Sim.Identity.PIE.VehiclesChangedReentry", Flags)
bool FUCIdentityPIEVehiclesChangedReentryTest::RunTest(const FString&)
{
    // Review r8 #1 (P1; I1, I3), r9 (S1): the viewer's OnVehiclesChanged delivered synchronously inside a placement's actor
    // spawn (as a spawn that fails at once notifies). Its subscriber asks for a restart and a placement: the spawn runs inside
    // the post-latch operation and the subscriber is no allowed caller, so both are refused, and the spawning placement goes
    // on to Live (no entry it held moved under it). Before: r8 placed the ship from there (a placement was no lifecycle entry).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FDelegateHandle> H = MakeShared<FDelegateHandle>();
    Begin(this, R);
    Do([this, R, H] {
        USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        *H = V->OnVehiclesChanged.AddLambda([this, R] {
            if (!R->Values.Contains(TEXT("armed")) || R->Values.Contains(TEXT("inside"))) return;
            UUCSimSubsystem* S = R->Sim();
            const bool bInside = S && S->InLifecycleOperation();
            R->Values.Add(TEXT("inside"), bInside ? 1 : 0);
            if (!bInside) return;
            R->Values.Add(TEXT("restart"), S->Restart() ? 1 : 0);
            R->Values.Add(TEXT("placed"), PlaceBare(R, 720));
        });
        R->Sim()->DuringSpawnForTests = [V] { V->OnVehiclesChanged.Broadcast(); };
        R->Values.Add(TEXT("armed"), 1);
        PlaceGolem(this, R, TEXT("outer"), 690);
    });
    Step(this, TEXT("the outer placement live"), 300, [R] { return Is(R, TEXT("outer"), EUCPlacementState::Live) || R->Values.FindRef(TEXT("inside")) == 0 && R->Values.Contains(TEXT("inside")); });
    Do([this, R] {
        TestEqual(TEXT("the spawn's notification arrived inside the post-latch operation"), R->Values.FindRef(TEXT("inside")), uint64(1));
        TestEqual(TEXT("the restart it asked for refused"), R->Values.FindRef(TEXT("restart")), uint64(0));
        TestEqual(TEXT("the placement it asked for refused"), R->Values.FindRef(TEXT("placed")), uint64(0));
        TestEqual(TEXT("only the outer placement exists"), uint64(LedgerOf(R->Sim()).Num()), uint64(1));
    });
    Do([R, H] {
        if (UUCSimSubsystem* S = R->Sim()) S->DuringSpawnForTests = nullptr;
        if (USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get())) V->OnVehiclesChanged.Remove(*H);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIESubscriberStateTest, "UnrealCitizen.Sim.Identity.PIE.SubscriberState", Flags)
bool FUCIdentityPIESubscriberStateTest::RunTest(const FString&)
{
    // Review r8 #12 (I3): a publication subscriber keeps its own mutable state between calls (the registered callable itself is
    // invoked, held by a shared reference; before: a copy was invoked, so a mutable capture started over every publication).
    // Review r9 (S1): its placement is refused (a subscriber is no allowed caller of a lifecycle entry; before: placed).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FDelegateHandle> H = MakeShared<FDelegateHandle>();
    Begin(this, R);
    Do([this, R, H] {
        *H = R->Sim()->OnPublication.AddLambda([this, R, Calls = 0](const FUCSimView&) mutable {
            ++Calls;
            R->Values.Add(TEXT("max"), FMath::Max<uint64>(R->Values.FindRef(TEXT("max")), uint64(Calls)));
            if (Calls == 1) R->Values.Add(TEXT("placed"), PlaceBare(R, 750));
        });
    });
    Step(this, TEXT("several publications"), 30, [R] { return R->Values.FindRef(TEXT("max")) >= 10 || LedgerOf(R->Sim()).Num() > 3; });
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R, H] {
        R->Sim()->OnPublication.Remove(*H);
        TestTrue(FString::Printf(TEXT("the subscriber's own count grew (%llu)"), (unsigned long long)R->Values.FindRef(TEXT("max"))), R->Values.FindRef(TEXT("max")) >= 10);
        TestEqual(TEXT("its placement refused"), R->Values.FindRef(TEXT("placed")), uint64(0));
        TestEqual(TEXT("no ship placed from it"), uint64(LedgerOf(R->Sim()).Num()), uint64(0));
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIETeardownWhileFailingTest, "UnrealCitizen.Sim.Identity.PIE.TeardownWhileFailing", Flags)
bool FUCIdentityPIETeardownWhileFailingTest::RunTest(const FString&)
{
    // Review r8 #11 (I4): a failure pending (a terminal read) stops a new teardown at its entry: refused, nothing marked
    // Leaving, no hook run (before: only a broken invariant stopped it).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 780); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        R->G()->InjectViewCode(UC_POISONED);
        uint32 Code = 0;
        R->G()->ViewJson(ESCGrantKind::Garage, 1, Code); // a terminal read: the failure pending
        FString Error;
        TestFalse(TEXT("a teardown while the failure is pending refused"), LedgerOf(R->Sim()).Teardown(R->Tokens[TEXT("golem")], Error));
        TestTrue(TEXT("still Live (nothing marked Leaving)"), Is(R, TEXT("golem"), EUCPlacementState::Live));
    });
    ExpectFailedClosed(this, R, TEXT("grant"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDoorMotionReentryTest, "UnrealCitizen.Sim.Identity.PIE.DoorMotionReentry", Flags)
bool FUCIdentityPIEDoorMotionReentryTest::RunTest(const FString&)
{
    // Review r8 #6 (I1, I2), r9 (S1): on the legacy session, the owner's cargo open unlocks the door during its playback
    // (OnDoorMotion), and the subscriber asks for a restart and a placement from there. The subscriber is no allowed caller:
    // both are refused, the session is the same, and the relock is the playback's own (before: r8 restarted the session
    // from there, the chosen behaviour, and only kept the relock off the replacement).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (door motion re-entry)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FDelegateHandle> MH = MakeShared<FDelegateHandle>();
    BeginLegacyC2(this, R);
    auto Ship = [R]() { return USCViewerSubsystem::Get(R->W.Get())->GetVehicle(); };
    auto DoorOf = [R]() { return int32(int64(R->Values.FindRef(TEXT("door")))); };
    Do([this, R, Ship] {
        ASCVehicle* A = Ship();
        const int32 Door = LegacyExteriorDoor(*A);
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("an exterior door of the C2"), Door != INDEX_NONE)) return;
        A->RequestDoorGrant(Door, ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Lock, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("closed and locked"), 30, [Ship, DoorOf] {
        ASCVehicle* A = Ship();
        return !A->IsDoorGrantPending(DoorOf()) && !A->IsDoorPlaying(DoorOf()) && !A->IsDoorOpen(DoorOf()) && A->IsDoorLocked(DoorOf());
    });
    Do([this, R, MH, Ship, DoorOf] {
        ASCVehicle* A = Ship();
        const int32 Door = DoorOf();
        A->SetCargoRelockForTests(Door, false);
        R->Values.Add(TEXT("session"), R->Sim()->SessionEpoch());
        R->Values.Add(TEXT("refusals"), uint64(R->Sim()->LifecycleRefusals()));
        *MH = ASCVehicle::OnDoorMotion.AddLambda([this, R, A, Door](ASCVehicle* V, int32 I, bool, ASCVehicle::EDoorMotion M) {
            if (V != A || I != Door || M != ASCVehicle::EDoorMotion::Unlocked || R->Values.Contains(TEXT("restart"))) return;
            R->Values.Add(TEXT("restart"), R->Sim()->Restart() ? 1 : 0);
            R->Values.Add(TEXT("placed"), PlaceBare(R, 900, TEXT("0")));
        });
        A->FencedDoorPlay(Door, true, A->ShipLinkPlayer(), true); // the owner's cargo access: unlocked during its playback
    });
    Step(this, TEXT("the cargo open played"), 60, [R, Ship, DoorOf] { return R->Values.Contains(TEXT("restart")) && !Ship()->IsDoorPlaying(DoorOf()); });
    Do([this, R, Ship, DoorOf] {
        UUCSimSubsystem* S = R->Sim();
        TestEqual(TEXT("the subscriber's restart refused"), R->Values.FindRef(TEXT("restart")), uint64(0));
        TestEqual(TEXT("the subscriber's placement refused"), R->Values.FindRef(TEXT("placed")), uint64(0));
        TestEqual(TEXT("both counted as refusals"), uint64(S->LifecycleRefusals()) - R->Values[TEXT("refusals")], uint64(2));
        TestTrue(TEXT("the same session"), S->HasSession() && S->SessionEpoch() == R->Values[TEXT("session")]);
        TestTrue(TEXT("the playback's own relock armed in it"), Ship()->HasCargoRelock(DoorOf()));
    });
    Do([MH] { ASCVehicle::OnDoorMotion.Remove(*MH); }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELiftClaimIdentityTest, "UnrealCitizen.Sim.Identity.PIE.LiftClaimIdentity", Flags)
bool FUCIdentityPIELiftClaimIdentityTest::RunTest(const FString&)
{
    // Review r8 #8 (I2): on the legacy session, the C2 lift held by this actor; the session restarts (the old claim's loss is
    // queued, delivered at the next drain point) and the lift is pressed again at once, before that loss is delivered. The
    // old loss matches no current claim and ends nothing: the second claim stays pending until its own answer (before: the
    // old loss removed the entry by its lift index, and the second claim's answer found none). The second press is a
    // top-level one: a press made from inside the first one's granted delivery (its OnRequested) is part of that delivery
    // and claims nothing.
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (lift claim identity)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FString> Source = MakeShared<FString>();
    BeginLegacyC2(this, R);
    auto Ship = [R]() { return USCViewerSubsystem::Get(R->W.Get())->GetVehicle(); };
    Do([this, R, Source, Ship] {
        ASCVehicle* A = Ship();
        if (!TestTrue(TEXT("the C2 has a lift"), !A->Lifts.IsEmpty())) return;
        int32 Call = INDEX_NONE;
        if (!TestTrue(TEXT("the authored RequestSurface press"), FindAuthoredPress(*A, TEXT("RequestSurface"), *Source, Call))) return;
        A->SendInteraction(*Source, TEXT("RequestSurface"));
    });
    Step(this, TEXT("the first claim held"), 30, [Ship] {
        const ASCVehicle::FLiftGrant* G = Ship()->LiftGrantOf(0);
        return G && G->bHeld && !G->bPending;
    });
    Do([this, R, Source, Ship] {
        ASCVehicle* A = Ship();
        R->Values.Add(TEXT("session"), R->Sim()->SessionEpoch());
        TestTrue(TEXT("restart (legacy: the replacement at once; the old claim's loss queued)"), EntryRestart(R->Sim()));
        // The second claim's submission held, so the old loss is delivered while it is still in flight, whatever the
        // registrar would answer it (a legacy hold of the closed session may outlast the close: denied is a valid answer).
        R->G()->HoldQueue(true);
        A->SendInteraction(*Source, TEXT("RequestSurface")); // the second claim, before that loss is delivered
        const ASCVehicle::FLiftGrant* G = A->LiftGrantOf(0);
        TestTrue(TEXT("the second press made a claim (pending)"), G && G->bPending);
    });
    WaitMs(this, R, TEXT("the old loss delivered while the second claim is held back"), 1000);
    Do([this, R, Ship] {
        const ASCVehicle::FLiftGrant* G = Ship()->LiftGrantOf(0);
        TestTrue(TEXT("the session replaced"), R->Sim()->SessionEpoch() != R->Values[TEXT("session")]);
        TestTrue(TEXT("the second claim still pending (the old loss ended nothing)"), G && G->bPending);
        R->G()->HoldQueue(false);
    });
    Step(this, TEXT("the second claim decided by its own answer"), 30, [Ship] {
        const ASCVehicle::FLiftGrant* G = Ship()->LiftGrantOf(0);
        return !G || !G->bPending;
    });
    Do([R] {
        if (R->G()) R->G()->HoldQueue(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIESecurePendingRestartTest, "UnrealCitizen.Sim.Identity.PIE.SecurePendingRestart", Flags)
bool FUCIdentityPIESecurePendingRestartTest::RunTest(const FString&)
{
    // Review r8 #5 (I2): on the legacy session, the secure order's close is accepted and playing (its lock pending), and the
    // session restarts: the pending lock was the closed session's, settled at the replacement's adoption, and nothing is
    // written through the replacement when the playback ends (before: the lock went through the replacement's arbiter).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (secure pending restart)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginLegacyC2(this, R);
    auto Ship = [R]() { return USCViewerSubsystem::Get(R->W.Get())->GetVehicle(); };
    auto DoorOf = [R]() { return int32(int64(R->Values.FindRef(TEXT("door")))); };
    Do([this, R, Ship] {
        ASCVehicle* A = Ship();
        const int32 Door = LegacyExteriorDoor(*A);
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("an exterior door of the C2"), Door != INDEX_NONE)) return;
        A->RequestDoorGrant(Door, ESCShipDoorAction::Unlock, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("open and unlocked"), 60, [Ship, DoorOf] {
        ASCVehicle* A = Ship();
        return !A->IsDoorGrantPending(DoorOf()) && !A->IsDoorPlaying(DoorOf()) && A->IsDoorOpen(DoorOf()) && !A->IsDoorLocked(DoorOf());
    });
    Do([R, Ship] {
        R->Values.Add(TEXT("session"), R->Sim()->SessionEpoch());
        Ship()->SecureShip(Ship()->ShipLinkPlayer());
    });
    Step(this, TEXT("the close accepted and playing, its lock pending"), 30, [Ship, DoorOf] {
        ASCVehicle* A = Ship();
        return A->IsDoorPlaying(DoorOf()) && A->IsSecurePending(DoorOf());
    });
    Do([this, R, Ship, DoorOf] {
        FSCGrantView View;
        TestTrue(TEXT("read"), R->G()->Read(SCGrants::DoorKey(*Ship(), DoorOf()), View));
        R->Values.Add(TEXT("epoch"), View.Epoch);
        TestTrue(TEXT("restart (legacy: the replacement at once)"), EntryRestart(R->Sim()));
    });
    Step(this, TEXT("the playback ended"), 30, [Ship, DoorOf] { return !Ship()->IsDoorPlaying(DoorOf()); });
    WaitMs(this, R, TEXT("two seconds more"), 2000);
    Do([this, R, Ship, DoorOf] {
        FSCGrantView View;
        TestFalse(TEXT("the closed session's pending lock settled"), Ship()->IsSecurePending(DoorOf()));
        TestTrue(TEXT("read"), R->G()->Read(SCGrants::DoorKey(*Ship(), DoorOf()), View));
        TestEqual(TEXT("nothing written through the replacement"), View.Epoch, R->Values[TEXT("epoch")]);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDoorOrderNoSessionTest, "UnrealCitizen.Sim.Identity.PIE.DoorOrderNoSession", Flags)
bool FUCIdentityPIEDoorOrderNoSessionTest::RunTest(const FString&)
{
    // Review r8 #7 (I2): on the legacy session, a shared door's write in flight; the session fails closed and an order is made
    // while there is none; a restart opens the replacement before the first write's answer is delivered. The order made with
    // no session is refused at once, never written through the replacement (before: its stamp was zero, which the stale
    // check exempted). The session's failure fails the legacy run, which removes the vehicle: the door's key is kept from the
    // start, and the order's refusal is read from its own answer.
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (door order no session)"));
        return true;
    }
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("SCENARIO_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<TOptional<FSCGrantKey>> Key = MakeShared<TOptional<FSCGrantKey>>();
    BeginLegacyC2(this, R);
    Do([this, R, Key] {
        ASCVehicle* A = USCViewerSubsystem::Get(R->W.Get())->GetVehicle();
        const int32 Door = LegacyExteriorDoor(*A);
        if (!TestTrue(TEXT("a shared exterior door of the C2"), Door != INDEX_NONE)) return;
        *Key = SCGrants::DoorKey(*A, Door);
        FSCGrantView View;
        R->G()->Read(Key->GetValue(), View);
        R->Values.Add(TEXT("epoch0"), View.Epoch);
        R->G()->HoldQueue(true);
        const bool bOpen = A->IsDoorOpen(Door);
        A->RequestDoorGrant(Door, bOpen ? ESCShipDoorAction::Close : ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
        EntryFail(R->Sim(), UC_POISONED, TEXT("test: no session"));
        const FString Late = A->RequestDoorGrant(Door, bOpen ? ESCShipDoorAction::Open : ESCShipDoorAction::Close, A->ShipLinkPlayer(), {}, [R](const FString& Why) {
            ++R->Values.FindOrAdd(TEXT("late.calls"));
            R->Values.Add(TEXT("late.refused"), Why.IsEmpty() ? 0 : 1);
        }, false);
        R->Values.Add(TEXT("late.at_once"), Late.IsEmpty() ? 0 : 1);
        TestTrue(TEXT("restart (legacy: the replacement at once)"), EntryRestart(R->Sim()));
        R->G()->HoldQueue(false);
    });
    // Queued instead of refused (before): the answer may never come once the run removes the vehicle; the checks below say so.
    Step(this, TEXT("the late order answered"), 30, [R] { return R->Values.FindRef(TEXT("late.calls")) >= 1 || R->Values.FindRef(TEXT("late.at_once")) == 0; });
    WaitMs(this, R, TEXT("two seconds more"), 2000);
    Do([this, R, Key] {
        TestEqual(TEXT("the order made with no session refused at once"), R->Values.FindRef(TEXT("late.at_once")), uint64(1));
        TestEqual(TEXT("its waiter told so"), R->Values.FindRef(TEXT("late.refused")), uint64(1));
        FSCGrantView View;
        if (!TestTrue(TEXT("the door's key"), Key->IsSet())) return;
        TestTrue(TEXT("read"), R->G()->Read(Key->GetValue(), View));
        TestEqual(TEXT("nothing written through the replacement"), View.Epoch, R->Values[TEXT("epoch0")]);
    });
    Do([R] {
        if (R->G()) R->G()->HoldQueue(false);
    }, true);
    End(this);
    return true;
}
namespace
{
/** Review r9 (S1): every lifecycle entry once, asked for bare (no allowed caller's entry) from where the caller is; what
 *  each answered (Tag.*). The destructive ones last, so a code that takes them still records the others. */
void CallEveryEntry(const TSharedRef<FRun>& R, const FString& Tag)
{
    UUCSimSubsystem* S = R->Sim();
    if (!S) return;
    const int32 Before = S->LifecycleRefusals();
    const uint64 Epoch = S->SessionEpoch();
    FString Error;
    R->Values.Add(Tag + TEXT(".place"), PlaceBare(R, 810));
    R->Values.Add(Tag + TEXT(".destroy"), S->DestroyShip(Epoch, R->Tokens.FindRef(TEXT("golem")), Error) ? 1 : 0);
    S->EndBundle(TEXT("test: a bare bundle end"));
    R->Values.Add(Tag + TEXT(".bundle_after_end"), S->IsBundle() ? 1 : 0);
    R->Values.Add(Tag + TEXT(".open"), S->OpenBundle(S->BundlePackForTests(), S->BundleDigestForTests(), Error) ? 1 : 0);
    R->Values.Add(Tag + TEXT(".restart"), S->Restart() ? 1 : 0);
    S->ShutdownDrain();
    S->Shutdown();
    R->Values.Add(Tag + TEXT(".shutting_down"), S->IsShuttingDown() ? 1 : 0);
    R->Values.Add(Tag + TEXT(".refusals"), uint64(int64(S->LifecycleRefusals() - Before)));
    R->Values.Add(Tag + TEXT(".same"), S->SessionEpoch() == Epoch && S->HasSession() && S->IsBundle() && !S->IsOpening() ? 1 : 0);
    R->Values.Add(Tag + TEXT(".called"), 1);
}
void ExpectEveryEntryRefused(FAutomationTestBase* T, const TSharedRef<FRun>& R, const FString& Tag)
{
    auto V = [&](const TCHAR* K) { return R->Values.FindRef(Tag + K); };
    T->TestEqual(*(Tag + TEXT(": the entries were asked for")), V(TEXT(".called")), uint64(1));
    T->TestEqual(*(Tag + TEXT(": a placement refused")), V(TEXT(".place")), uint64(0));
    T->TestEqual(*(Tag + TEXT(": a teardown refused")), V(TEXT(".destroy")), uint64(0));
    T->TestEqual(*(Tag + TEXT(": a bundle end changed nothing")), V(TEXT(".bundle_after_end")), uint64(1));
    T->TestEqual(*(Tag + TEXT(": a bundle open refused")), V(TEXT(".open")), uint64(0));
    T->TestEqual(*(Tag + TEXT(": a restart refused")), V(TEXT(".restart")), uint64(0));
    T->TestEqual(*(Tag + TEXT(": a shutdown refused")), V(TEXT(".shutting_down")), uint64(0));
    T->TestEqual(*(Tag + TEXT(": seven refusals counted (placement, teardown, bundle end, bundle open, restart, drain, shutdown)")), V(TEXT(".refusals")), uint64(7));
    T->TestEqual(*(Tag + TEXT(": the same bundle session")), V(TEXT(".same")), uint64(1));
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEEntriesFromSubscriberTest, "UnrealCitizen.Sim.Identity.PIE.EntriesFromSubscriber", Flags)
bool FUCIdentityPIEEntriesFromSubscriberTest::RunTest(const FString&)
{
    // Review r9 (S1, I1 as an allow-list): a publication subscriber (outside code, at the delivery point, no operation on the
    // stack) asks for every lifecycle entry: each is refused (it is no allowed caller), counted and answered, and nothing
    // changes (before: each was taken, as no operation was on the stack). A failure it asks for is recorded as the pending
    // failure, never applied inside its call (I4), and applied at the delivery point.
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FDelegateHandle> H = MakeShared<FDelegateHandle>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 800); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([R, H] {
        *H = R->Sim()->OnPublication.AddLambda([R](const FUCSimView&) {
            if (R->Values.Contains(TEXT("sub.called"))) return;
            CallEveryEntry(R, TEXT("sub"));
        });
    });
    Step(this, TEXT("the subscriber called"), 30, [R] { return R->Values.Contains(TEXT("sub.called")); });
    Do([this, R, H] {
        R->Sim()->OnPublication.Remove(*H);
        ExpectEveryEntryRefused(this, R, TEXT("sub"));
        TestTrue(TEXT("sub: the golem still live"), Is(R, TEXT("golem"), EUCPlacementState::Live));
        *H = R->Sim()->OnPublication.AddLambda([R](const FUCSimView&) {
            if (R->Values.Contains(TEXT("fail.called"))) return;
            R->Values.Add(TEXT("fail.called"), 1);
            UUCSimSubsystem* S = R->Sim();
            S->FailSession(UC_POISONED, TEXT("test: a subscriber's failure"));
            R->Values.Add(TEXT("fail.inline"), !S->HasSession() || S->HasFailed() ? 1 : 0);
            R->Values.Add(TEXT("fail.pending"), S->IsFailPending() ? 1 : 0);
        });
    });
    Step(this, TEXT("the failure asked for"), 30, [R] { return R->Values.Contains(TEXT("fail.called")); });
    Do([this, R, H] {
        if (UUCSimSubsystem* S = R->Sim()) S->OnPublication.Remove(*H);
        TestEqual(TEXT("fail: not applied inside the subscriber's call"), R->Values.FindRef(TEXT("fail.inline")), uint64(0));
        TestEqual(TEXT("fail: recorded as the pending failure"), R->Values.FindRef(TEXT("fail.pending")), uint64(1));
    });
    ExpectFailedClosed(this, R, TEXT("a subscriber's failure"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEEntriesFromHookTest, "UnrealCitizen.Sim.Identity.PIE.EntriesFromHook", Flags)
bool FUCIdentityPIEEntriesFromHookTest::RunTest(const FString&)
{
    // Review r9 (S1): a hook inside a lifecycle operation (DuringSpawnForTests, inside PostLatch: a placement's actor spawn)
    // asks for every lifecycle entry: each is refused and counted, nothing changes, and the spawning placement goes on to
    // Live (before: a placement, a teardown, the drain and the shutdown were taken there, r9 #3).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 820); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        R->Sim()->DuringSpawnForTests = [R] {
            if (!R->Values.Contains(TEXT("hook.called"))) CallEveryEntry(R, TEXT("hook"));
        };
        PlaceGolem(this, R, TEXT("outer"), 840);
    });
    Step(this, TEXT("the outer placement live"), 300, [R] { return Is(R, TEXT("outer"), EUCPlacementState::Live) || R->Values.Contains(TEXT("hook.shutting_down")) && R->Values[TEXT("hook.shutting_down")]; });
    Do([this, R] {
        ExpectEveryEntryRefused(this, R, TEXT("hook"));
        TestTrue(TEXT("hook: the golem still live"), Is(R, TEXT("golem"), EUCPlacementState::Live));
    });
    Do([R] {
        if (UUCSimSubsystem* S = R->Sim()) S->DuringSpawnForTests = nullptr;
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEGrantReceiptTest, "UnrealCitizen.Sim.Identity.PIE.GrantReceipt", Flags)
bool FUCIdentityPIEGrantReceiptTest::RunTest(const FString&)
{
    // Review r9 #12 (I4): a waiting /grants/submit's reply is the immutable receipt taken at the decision: the deliveries held,
    // the decision observed, the record evicted, then the delivery released: admitted, both admission ticks and the
    // registrar's terminal are the decision's (before: copied from the record at delivery, gone by then: not admitted, zero).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H = MakeShared<FCaptureHost>();
    Begin(this, R);
    Do([this, R, H] {
        H->W = R->W.Get();
        R->Sim()->HoldDeliveriesForTests(true);
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), TEXT("garage"));
        Body->SetStringField(TEXT("id"), TEXT("5eed00a700000041"));
        Body->SetStringField(TEXT("op"), TEXT("claim"));
        Body->SetBoolField(TEXT("wait"), true);
        CallRouteCaptured(*H, TEXT("/grants/submit"), Body);
        TestTrue(TEXT("the reply deferred"), bool(H->Poll));
        R->Values.Add(TEXT("request"), R->G()->LastRequestId());
    });
    Step(this, TEXT("decided (its delivery held)"), 30, [R] {
        const FUCGrantRecord* Rec = R->G()->FindRecord(R->Values[TEXT("request")]);
        return Rec && Rec->Terminal;
    });
    Do([R] {
        R->G()->ForgetRecordForTests(R->Values[TEXT("request")]);
        R->Sim()->HoldDeliveriesForTests(false);
    });
    WaitMs(this, R, TEXT("delivered"), 500);
    Do([this, R, H] {
        const TSharedPtr<FJsonObject> Reply = H->Poll ? H->Poll(false) : nullptr;
        TestTrue(TEXT("answered, ok"), Reply && Reply->GetBoolField(TEXT("ok")));
        if (!Reply) return;
        bool bAdmitted = false;
        double Admission = 0, Due = 0;
        FString Terminal;
        Reply->TryGetBoolField(TEXT("admitted"), bAdmitted);
        Reply->TryGetNumberField(TEXT("admission_tick"), Admission);
        Reply->TryGetNumberField(TEXT("due_tick"), Due);
        Reply->TryGetStringField(TEXT("terminal"), Terminal);
        TestTrue(TEXT("admitted (the decision's)"), bAdmitted);
        TestTrue(TEXT("its admission tick"), Admission > 0);
        TestTrue(TEXT("its due tick"), Due > 0);
        TestEqual(TEXT("the registrar's terminal"), Terminal, FString(TEXT("granted")));
    });
    Do([R] {
        if (UUCSimSubsystem* S = R->Sim()) S->HoldDeliveriesForTests(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEAdmittedUseKeptTest, "UnrealCitizen.Sim.Identity.PIE.AdmittedUseKept", Flags)
bool FUCIdentityPIEAdmittedUseKeptTest::RunTest(const FString&)
{
    // Review r9 #13 (I4): on the legacy session, a held lift's use is admitted but its acknowledgement is lost, and the hold is
    // lost before the retry: that use is not dropped (the registrar may have applied it) but retried exactly, with its id and
    // payload, and answered once with the registrar's decision (before: dropped and answered not granted).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1); // ToLegacy's failure
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey K{ESCGrantKind::Lift, 0x5EED00A700000051ull};
    Begin(this, R);
    ToLegacy(this, R, TEXT("test: onto the legacy session"));
    Do([R, K] { Claim(R, TEXT("lift"), K); });
    Step(this, TEXT("held"), 30, [R] { return R->Done.FindRef(TEXT("lift")); });
    Do([this, R, K] {
        TestTrue(TEXT("the lift held"), R->Outcomes.FindRef(TEXT("lift")).bGranted);
        R->Values.Add(TEXT("retried0"), uint64(R->G()->Counts().RetriedSame));
        R->G()->DropNextAcks(1);
        R->G()->Use(K, 5, [R](const FSCGrantOutcome& O) {
            ++R->Values.FindOrAdd(TEXT("use.calls"));
            R->Outcomes.Add(TEXT("use"), O);
        });
        R->G()->LoseHoldForTests(K); // lost before the retry
    });
    Step(this, TEXT("the use answered"), 30, [R] { return R->Values.FindRef(TEXT("use.calls")) >= 1; });
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, R] {
        TestEqual(TEXT("answered once"), R->Values.FindRef(TEXT("use.calls")), uint64(1));
        TestEqual(TEXT("retried exactly (the same admission)"), uint64(R->G()->Counts().RetriedSame) - R->Values[TEXT("retried0")], uint64(1));
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEMembersReadTerminalTest, "UnrealCitizen.Sim.Identity.PIE.MembersReadTerminal", Flags)
bool FUCIdentityPIEMembersReadTerminalTest::RunTest(const FString&)
{
    // Review r9 #14 (I4): a teardown's membership read returns a terminal code: the session fails closed and the destroy is
    // never submitted (only a successful read establishes an empty frame; before: read as empty, and the destroy went).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 860); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        UUCSimSubsystem* S = R->Sim();
        LedgerOf(S).BeforeDestroyForTests = [R](const FUCPlacement&) { R->Values.Add(TEXT("destroyed"), 1); };
        LedgerOf(S).InjectMembersReadForTests = UC_POISONED;
        // Review r10 #6: the membership read inside the first step was terminal: the route's reply is the halt, with its cause
        // (never the asynchronous start's success, never the stale reference's 409).
        FCaptureHost H;
        H.W = R->W.Get();
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("session_epoch"), UCSim::IdString(S->SessionEpoch()));
        Body->SetStringField(TEXT("placement"), UCSim::IdString(R->Tokens[TEXT("golem")]));
        const TSharedPtr<FJsonObject> Reply = CallRouteCaptured(H, TEXT("/sim/ship/destroy"), Body);
        if (!TestTrue(TEXT("the route answered"), Reply.IsValid())) return;
        FString Error;
        bool bHalted = false;
        Reply->TryGetStringField(TEXT("error"), Error);
        Reply->TryGetBoolField(TEXT("halted"), bHalted);
        TestFalse(TEXT("the teardown answered as halted"), Reply->GetBoolField(TEXT("ok")));
        TestTrue(FString::Printf(TEXT("halted, with its cause (%s)"), *Error), bHalted && Error.StartsWith(TEXT("halted")));
        TestEqual(TEXT("status 503, not the stale reference's 409"), int32(Reply->GetNumberField(TEXT("status"))), 503);
    });
    ExpectFailedClosed(this, R, TEXT("membership read"));
    Do([this, R] { TestFalse(TEXT("no destroy submitted"), R->Values.Contains(TEXT("destroyed"))); });
    Do([R] {
        if (UUCSimSubsystem* S = R->Sim()) LedgerOf(S).BeforeDestroyForTests = nullptr;
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEPlaceTerminalSubmitTest, "UnrealCitizen.Sim.Identity.PIE.PlaceTerminalSubmit", Flags)
bool FUCIdentityPIEPlaceTerminalSubmitTest::RunTest(const FString&)
{
    // Review r9 #15 (I4): a placement's first create submit returns a terminal code: the placement fails (no token, the error
    // told) and the session fails closed (before: the token was returned as a successful placement).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([R] {
        UUCSimSubsystem* S = R->Sim();
        LanesOf(S).InjectCall(UC_POISONED, 1);
        auto Entry = FUCSimLifecycleTestAccess::Entry(*S);
        R->Values.Add(TEXT("token"), PlaceBare(R, 880));
    });
    Do([this, R] { TestEqual(TEXT("no placement for a terminal first submit"), R->Values.FindRef(TEXT("token")), uint64(0)); });
    ExpectFailedClosed(this, R, TEXT("terminal code"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEViewWhileFailingTest, "UnrealCitizen.Sim.Identity.PIE.ViewWhileFailing", Flags)
bool FUCIdentityPIEViewWhileFailingTest::RunTest(const FString&)
{
    // Review r9 #16 (I4): a failure the sim raised is pending: a registrar read (/grants/view) is refused at once, with the
    // stop's code (before: only the arbiter's own deferred failure stopped it, and the read went on).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] {
        UUCSimSubsystem* S = R->Sim();
        uint32 Before = 0;
        R->G()->ViewJson(ESCGrantKind::Garage, 0x5EED00A700000061ull, Before);
        TestEqual(TEXT("a read before the failure"), Before, uint32(UC_OK));
        UUCSimSubsystem::FLifecycleScope Scope(*S);
        S->RequestFailSession(UC_POISONED, TEXT("test: a sim-raised failure"));
        uint32 Code = UC_OK;
        R->G()->ViewJson(ESCGrantKind::Garage, 0x5EED00A700000061ull, Code);
        TestNotEqual(TEXT("a read while the failure is pending refused"), Code, uint32(UC_OK));
    });
    ExpectFailedClosed(this, R, TEXT("sim-raised failure"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEWaitPinLifetimeTest, "UnrealCitizen.Sim.Identity.PIE.WaitPinLifetime", Flags)
bool FUCIdentityPIEWaitPinLifetimeTest::RunTest(const FString&)
{
    // Review r9 #17 (I4): a /sim/wait's pin lives as long as its deferred wait: the RPC server dropping the wait unanswered
    // (its stop destroys the deferred closures) unpins the request (before: pinned for the session's life).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H = MakeShared<FCaptureHost>();
    Begin(this, R);
    Step(this, TEXT("a request submitted"), 30, [this, R, H] {
        H->W = R->W.Get();
        UcAdmission A;
        uint64 Request = 0;
        if (R->Sim()->Submit(UC_THRUST, 1, 10, 0, A, Request) != UC_OK || !Request || !R->Sim()->FindRequest(1, Request)) return false;
        R->Values.Add(TEXT("request"), Request);
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("entity"), TEXT("1"));
        Body->SetStringField(TEXT("request"), FString::Printf(TEXT("%llu"), (unsigned long long)Request));
        Body->SetNumberField(TEXT("timeout_s"), 30);
        CallRouteCaptured(*H, TEXT("/sim/wait"), Body);
        return true;
    });
    Do([this, R, H] {
        const FUCSimRequest* Q = R->Sim()->FindRequest(1, R->Values[TEXT("request")]);
        TestTrue(TEXT("the wait pinned its request"), Q && Q->Waiters == 1 && H->Poll);
        H->Poll = nullptr; // the server's stop: the deferred wait destroyed, never polled
        Q = R->Sim()->FindRequest(1, R->Values[TEXT("request")]);
        TestTrue(TEXT("its pin released with it"), Q && Q->Waiters == 0);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEGatedRefusedLocallyTest, "UnrealCitizen.Sim.Identity.PIE.GatedRefusedLocally", Flags)
bool FUCIdentityPIEGatedRefusedLocallyTest::RunTest(const FString&)
{
    // Review r9 #18 (I4, I5): a claim under the handle of a ship whose teardown has started is refused by the admission gate:
    // a local refusal, with no registrar terminal and no registrar denial counted (before: counted as denied and answered as
    // an ordinary denial).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 900); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        UUCSimSubsystem* S = R->Sim();
        const FUCPlacement* X = P(R, TEXT("golem"));
        if (!TestTrue(TEXT("a handle"), X && X->Handle)) return;
        const uint64 Handle = X->Handle;
        R->Values.Add(TEXT("denied0"), uint64(R->G()->Counts().Denied));
        auto Entry = FUCSimLifecycleTestAccess::Entry(*S);
        FString Error;
        TestTrue(TEXT("the teardown starts"), S->DestroyShip(S->SessionEpoch(), R->Tokens[TEXT("golem")], Error));
        Claim(R, TEXT("gated"), {ESCGrantKind::ShipSeat, (Handle << 24) | 0});
    });
    Step(this, TEXT("answered"), 30, [R] { return R->Done.FindRef(TEXT("gated")); });
    Do([this, R] {
        const FSCGrantOutcome O = R->Outcomes.FindRef(TEXT("gated"));
        TestFalse(TEXT("not granted"), O.bGranted);
        TestTrue(TEXT("refused locally (the admission gate)"), O.bRefusedLocally);
        TestEqual(TEXT("no registrar denial counted"), uint64(R->G()->Counts().Denied), R->Values[TEXT("denied0")]);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIESecureIdentityTest, "UnrealCitizen.Sim.Identity.PIE.SecureIdentity", Flags)
bool FUCIdentityPIESecureIdentityTest::RunTest(const FString&)
{
    // Review r9 #5 (I2): on the legacy session, a secure close's write is held; the session restarts (its waiter answered
    // "Grant session ended", queued) and the ship is secured again before that answer is delivered. The old waiter matches
    // only its own secure operation: the new one's lock follows its close (before: the old waiter cleared the new pending
    // lock by door index, and the door stayed unlocked).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (secure identity)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginLegacyC2(this, R);
    auto Ship = [R]() { return USCViewerSubsystem::Get(R->W.Get())->GetVehicle(); };
    auto DoorOf = [R]() { return int32(int64(R->Values.FindRef(TEXT("door")))); };
    Do([this, R, Ship] {
        ASCVehicle* A = Ship();
        const int32 Door = LegacyExteriorDoor(*A);
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("an exterior door of the C2"), Door != INDEX_NONE)) return;
        A->RequestDoorGrant(Door, ESCShipDoorAction::Unlock, A->ShipLinkPlayer(), {}, {}, false);
        A->RequestDoorGrant(Door, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    Step(this, TEXT("open and unlocked"), 60, [Ship, DoorOf] {
        ASCVehicle* A = Ship();
        return !A->IsDoorGrantPending(DoorOf()) && !A->IsDoorPlaying(DoorOf()) && A->IsDoorOpen(DoorOf()) && !A->IsDoorLocked(DoorOf());
    });
    Do([this, R, Ship, DoorOf] {
        ASCVehicle* A = Ship();
        R->G()->HoldQueue(true); // the secure close's write held: its waiter is the old session's when it restarts
        A->SecureShip(A->ShipLinkPlayer());
        TestTrue(TEXT("the first secure pending"), A->IsSecurePending(DoorOf()));
        TestTrue(TEXT("restart (legacy: the replacement at once)"), EntryRestart(R->Sim()));
        R->G()->HoldQueue(false);
        A->SecureShip(A->ShipLinkPlayer()); // again, before the old waiter's answer is delivered
        TestTrue(TEXT("the second secure pending"), A->IsSecurePending(DoorOf()));
    });
    Step(this, TEXT("closed and settled"), 60, [Ship, DoorOf] {
        ASCVehicle* A = Ship();
        return !A->IsDoorGrantPending(DoorOf()) && !A->IsDoorPlaying(DoorOf()) && !A->IsDoorOpen(DoorOf()) && !A->IsSecurePending(DoorOf());
    });
    WaitMs(this, R, TEXT("a second more"), 1000);
    Do([this, Ship, DoorOf] { TestTrue(TEXT("locked by the second secure"), Ship()->IsDoorLocked(DoorOf())); });
    Do([R] {
        if (R->G()) R->G()->HoldQueue(false);
    }, true);
    End(this);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEShutdownForeignFailTest, "UnrealCitizen.Sim.Identity.PIE.ShutdownForeignFail", Flags)
bool FUCIdentityPIEShutdownForeignFailTest::RunTest(const FString&)
{
    // Review r10 #2 (I1): a callback the shutdown drain delivers (a grant's answer, queued while deliveries were held) asks for
    // a failure. It is no allowed caller: the drain's coordinator holds an entry, but a delivered callback runs without it, so
    // the failure is recorded as pending, never applied inside its call (before: it inherited the coordinator's entry, and the
    // instance failed closed during an ordinary shutdown).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const FSCGrantKey K{ESCGrantKind::Garage, 0x5EED00A700000071ull};
    Begin(this, R);
    Do([R, K] {
        UUCSimSubsystem* S = R->Sim();
        S->HoldDeliveriesForTests(true); // nothing delivered before PIE ends: the shutdown drain delivers it
        R->G()->Claim(K, [R](const FSCGrantOutcome&) {
            UUCSimSubsystem* Sim = R->Sim();
            if (!Sim) return;
            R->Values.Add(TEXT("called"), 1);
            Sim->FailSession(UC_POISONED, TEXT("test: a delivered callback's failure"));
            R->Values.Add(TEXT("failed_inline"), Sim->HasFailed() ? 1 : 0);
        });
    });
    WaitMs(this, R, TEXT("the claim decided (its answer held)"), 1000);
    End(this);
    Do([this, R] {
        TestEqual(TEXT("the callback ran in the shutdown drain"), R->Values.FindRef(TEXT("called")), uint64(1));
        TestEqual(TEXT("its failure not applied inside its call"), R->Values.FindRef(TEXT("failed_inline")), uint64(0));
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIETerminalCloseSettlesTest, "UnrealCitizen.Sim.Identity.PIE.TerminalCloseSettles", Flags)
bool FUCIdentityPIETerminalCloseSettlesTest::RunTest(const FString&)
{
    // Review r10 #3 (I2, I4): on the legacy session, a second C2 the viewer placed (no scenario owns it) has a shared door write
    // in flight with a waiter; the session fails closed and nothing replaces it. The arbiter's unbind settles what the vehicle
    // holds for that session: the waiter answered once, the vehicle still there (before: only an adoption, new work or the
    // actor's end settled it, and none came).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy (terminal close settles)"));
        return true;
    }
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<TWeakObjectPtr<ASCVehicle>> Second = MakeShared<TWeakObjectPtr<ASCVehicle>>();
    BeginLegacyC2(this, R);
    Do([R] {
        USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        const FString Entity = V->GetLoadedEntity();
        const int32 Id = V->SpawnVehicleInstance(Entity, FTransform(FVector(0, 6000, 0)), true, USCViewerSubsystem::CookedShipLevel(Entity));
        // A placer's persistent identity, as the Garage gives one (an ad-hoc spawn is local: never on the shared arbiter).
        V->SetPlacementShipId(Id, SCGrants::Id(TEXT("ship"), TEXT("test:terminal-close-second-c2")));
        R->Values.Add(TEXT("instance"), uint64(int64(Id)));
    });
    Step(this, TEXT("the second C2 ready"), 300, [R, Second] {
        USCViewerSubsystem* V = USCViewerSubsystem::Get(R->W.Get());
        for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
            if (I.Id == int32(int64(R->Values[TEXT("instance")])) && I.State == ESCVehicleInstanceState::Ready && I.Actor.IsValid()) *Second = I.Actor;
        return Second->IsValid();
    });
    Do([this, R, Second] {
        ASCVehicle* A = Second->Get();
        const int32 Door = LegacyExteriorDoor(*A);
        R->Values.Add(TEXT("door"), uint64(int64(Door)));
        if (!TestTrue(TEXT("a shared exterior door of the second C2"), Door != INDEX_NONE && SCGrants::For(A).IsShared())) return;
        R->G()->HoldQueue(true); // its write held in flight
        A->RequestDoorGrant(Door, A->IsDoorOpen(Door) ? ESCShipDoorAction::Close : ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, [R, Second](const FString& Why) {
            ++R->Values.FindOrAdd(TEXT("calls"));
            if (Second->IsValid() && !Second->Get()->IsActorBeingDestroyed()) ++R->Values.FindOrAdd(TEXT("alive_at_answer"));
        }, false);
        TestTrue(TEXT("pending"), A->IsDoorGrantPending(Door));
        // The scenario's run no longer depends on the session (a failure would fail it and reset the viewer, whose removal of
        // the second C2 would settle it at its end instead): the vehicle survives the close, as a fleet ship does.
        UUCScenarioSubsystem::Get(R->W.Get())->SetStateForTest(UUCScenarioSubsystem::EState::None);
        EntryFail(R->Sim(), UC_POISONED, TEXT("test: a terminal close, no replacement"));
        R->G()->HoldQueue(false);
    });
    WaitMs(this, R, TEXT("two seconds of deliveries"), 2000);
    Do([this, R, Second] {
        TestTrue(TEXT("the second C2 still there"), Second->IsValid());
        TestTrue(TEXT("no session replaced it"), !R->Sim()->HasSession());
        TestEqual(TEXT("its waiter answered once"), R->Values.FindRef(TEXT("calls")), uint64(1));
        TestEqual(TEXT("answered with the vehicle alive"), R->Values.FindRef(TEXT("alive_at_answer")), uint64(1));
    });
    Do([R] {
        if (R->G()) R->G()->HoldQueue(false);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIERegistrationAtCloseTest, "UnrealCitizen.Sim.Identity.PIE.RegistrationAtClose", Flags)
bool FUCIdentityPIERegistrationAtCloseTest::RunTest(const FString&)
{
    // Review r10 #5 (I2, I5): a registered Golem's session closes (a restart; its actor's removal deferred to the delivery
    // point): from the close on, the actor exposes no registration (no handle, no ship-kind keys) and its gate takes no new
    // work (before: the retired handle stayed on the actor, its keys built from it, its gate open until the actor went).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 920); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("golem")]);
        if (!TestTrue(TEXT("the Golem's actor, registered"), A && A->RegisteredHandle() != 0)) return;
        TestTrue(TEXT("restart (its close now, the bundle reopening)"), EntryRestart(R->Sim()));
        TestEqual(TEXT("no handle after the close"), A->RegisteredHandle(), uint64(0));
        TestTrue(TEXT("its gate takes no new work"), A->GrantGate != ESCGrantGate::Open);
        TestTrue(TEXT("no ship-kind key"), A->Doors.IsEmpty() || SCGrants::DoorKey(*A, 0).Kind != ESCGrantKind::ShipDoor);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEAdmissionErrorTest, "UnrealCitizen.Sim.Identity.PIE.AdmissionErrorNotTerminal", Flags)
bool FUCIdentityPIEAdmissionErrorTest::RunTest(const FString&)
{
    // Review r10 #7 (I4): a legacy seat claim in the strict session is rejected before admission (UC_INVALID): the reply says
    // so, with no registrar terminal and no registrar denial counted (before: a fabricated UC_DENIED decision).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H = MakeShared<FCaptureHost>();
    Begin(this, R);
    Do([this, R, H] {
        H->W = R->W.Get();
        R->Values.Add(TEXT("denied0"), uint64(R->G()->Counts().Denied));
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), TEXT("seat"));
        Body->SetStringField(TEXT("id"), TEXT("5eed00a700000081"));
        Body->SetStringField(TEXT("op"), TEXT("claim"));
        Body->SetBoolField(TEXT("wait"), true);
        CallRouteCaptured(*H, TEXT("/grants/submit"), Body);
        TestTrue(TEXT("the reply deferred"), bool(H->Poll));
    });
    WaitMs(this, R, TEXT("decided"), 1000);
    Do([this, R, H] {
        const TSharedPtr<FJsonObject> Reply = H->Poll ? H->Poll(false) : nullptr;
        if (!TestTrue(TEXT("answered"), Reply.IsValid())) return;
        FString Terminal, Admission;
        Reply->TryGetStringField(TEXT("terminal"), Terminal);
        Reply->TryGetStringField(TEXT("admission_error"), Admission);
        TestFalse(TEXT("not ok"), Reply->GetBoolField(TEXT("ok")));
        TestEqual(TEXT("no registrar terminal"), Terminal, FString(TEXT("none")));
        TestFalse(TEXT("the admission's code told"), Admission.IsEmpty());
        TestEqual(TEXT("no registrar denial counted"), uint64(R->G()->Counts().Denied), R->Values[TEXT("denied0")]);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEGatedReplyTest, "UnrealCitizen.Sim.Identity.PIE.GatedReplyLocal", Flags)
bool FUCIdentityPIEGatedReplyTest::RunTest(const FString&)
{
    // Review r10 #8 (I4, I5): /grants/submit of a claim under the handle of a ship whose teardown has started: the reply tells
    // the local refusal (refused_locally, no registrar terminal) once its answer is delivered (before: "not queued").
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H = MakeShared<FCaptureHost>();
    Begin(this, R);
    Do([this, R] { PlaceGolem(this, R, TEXT("golem"), 940); });
    Step(this, TEXT("live"), 300, [R] { return Is(R, TEXT("golem"), EUCPlacementState::Live); });
    Do([this, R, H] {
        H->W = R->W.Get();
        UUCSimSubsystem* S = R->Sim();
        const FUCPlacement* X = P(R, TEXT("golem"));
        if (!TestTrue(TEXT("a handle"), X && X->Handle)) return;
        const uint64 Handle = X->Handle;
        {
            auto Entry = FUCSimLifecycleTestAccess::Entry(*S);
            FString Error;
            TestTrue(TEXT("the teardown starts"), S->DestroyShip(S->SessionEpoch(), R->Tokens[TEXT("golem")], Error));
        }
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), TEXT("ship_seat"));
        Body->SetStringField(TEXT("id"), FString::Printf(TEXT("%016llx"), (unsigned long long)((Handle << 24) | 0)));
        Body->SetStringField(TEXT("op"), TEXT("claim"));
        R->Values.Add(TEXT("immediate"), 0);
        if (const TSharedPtr<FJsonObject> Now = CallRouteCaptured(*H, TEXT("/grants/submit"), Body)) H->Poll = [Now](bool) { return Now; };
    });
    WaitMs(this, R, TEXT("delivered"), 500);
    Do([this, R, H] {
        const TSharedPtr<FJsonObject> Reply = H->Poll ? H->Poll(false) : nullptr;
        if (!TestTrue(TEXT("answered"), Reply.IsValid())) return;
        bool bLocal = false;
        Reply->TryGetBoolField(TEXT("refused_locally"), bLocal);
        FString Terminal;
        Reply->TryGetStringField(TEXT("terminal"), Terminal);
        TestTrue(TEXT("told as a local refusal"), bLocal);
        TestEqual(TEXT("no registrar terminal"), Terminal, FString(TEXT("none")));
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEBusyReadNoFenceTest, "UnrealCitizen.Sim.Identity.PIE.BusyReadNoFence", Flags)
bool FUCIdentityPIEBusyReadNoFenceTest::RunTest(const FString&)
{
    // Review r10 #9 (I4): the registrar read a request takes its fence from is busy: a claim and a write are answered unknown,
    // and /grants/submit without an epoch fails; none is submitted at a guessed epoch zero (before: each was submitted at
    // zero, the claim granted on the unwritten resource).
    if (!NeedsRoute(*this)) return true;
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H = MakeShared<FCaptureHost>();
    const FSCGrantKey K{ESCGrantKind::Garage, 0x5EED00A700000091ull};
    const FSCGrantKey KW{ESCGrantKind::Garage, 0x5EED00A700000092ull};
    Begin(this, R);
    Do([R, K, KW, H] {
        R->Values.Add(TEXT("submitted0"), uint64(R->G()->Counts().Submitted));
        R->G()->InjectReadViewCodeForTests(UC_BUSY, 1);
        Claim(R, TEXT("busy"), K);
        R->G()->InjectReadViewCodeForTests(UC_BUSY, 1);
        R->G()->Write(KW, 5, [R](const FSCGrantOutcome& O) {
            R->Outcomes.Add(TEXT("write"), O);
            R->Done.Add(TEXT("write"), true);
        });
        R->G()->InjectReadViewCodeForTests(UC_BUSY, 1);
        H->W = R->W.Get();
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("kind"), TEXT("garage"));
        Body->SetStringField(TEXT("id"), TEXT("5eed00a700000093"));
        Body->SetStringField(TEXT("op"), TEXT("claim"));
        const TSharedPtr<FJsonObject> Reply = CallRouteCaptured(*H, TEXT("/grants/submit"), Body);
        R->Values.Add(TEXT("rpc_ok"), Reply.IsValid() && Reply->GetBoolField(TEXT("ok")) ? 1 : 0);
    });
    Step(this, TEXT("answered"), 30, [R] { return R->Done.FindRef(TEXT("busy")) && R->Done.FindRef(TEXT("write")); });
    Do([this, R] {
        const FSCGrantOutcome O = R->Outcomes.FindRef(TEXT("busy"));
        TestFalse(TEXT("not granted"), O.bGranted);
        TestTrue(TEXT("answered unknown (no observed epoch)"), O.bUnknown);
        TestTrue(TEXT("the write answered unknown"), R->Outcomes.FindRef(TEXT("write")).bUnknown);
        TestEqual(TEXT("the epoch-less submit failed"), R->Values.FindRef(TEXT("rpc_ok")), uint64(0));
        TestEqual(TEXT("never submitted"), uint64(R->G()->Counts().Submitted), R->Values[TEXT("submitted0")]);
    });
    Do([R] {
        if (R->G()) R->G()->InjectReadViewCodeForTests(0, 0);
    }, true);
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEDebugWhileFailingTest, "UnrealCitizen.Sim.Identity.PIE.DebugWhileFailing", Flags)
bool FUCIdentityPIEDebugWhileFailingTest::RunTest(const FString&)
{
    // Review r10 #10 (I4): a failure the sim raised is pending: /sim/debug neither spawns nor moves the debug actor (before:
    // spawned for a failing session).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    const TSharedRef<FCaptureHost> H = MakeShared<FCaptureHost>();
    Begin(this, R);
    Do([this, R, H] {
        H->W = R->W.Get();
        UUCSimSubsystem* S = R->Sim();
        TestTrue(TEXT("no debug actor yet"), S->DebugActor() == nullptr);
        UUCSimSubsystem::FLifecycleScope Scope(*S);
        S->RequestFailSession(UC_POISONED, TEXT("test: a sim-raised failure (debug)"));
        TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetBoolField(TEXT("on"), true);
        CallRouteCaptured(*H, TEXT("/sim/debug"), Body);
        TestTrue(TEXT("no debug actor for a failing session"), S->DebugActor() == nullptr);
    });
    ExpectFailedClosed(this, R, TEXT("sim-raised failure (debug)"));
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIEAuditTerminalTest, "UnrealCitizen.Sim.Identity.PIE.AuditTerminal", Flags)
bool FUCIdentityPIEAuditTerminalTest::RunTest(const FString&)
{
    // Review r10 #11 (I4): the per-frame audit's read returns a terminal code: the session's stop is published and the
    // instance fails closed (before: read as a passed audit).
    if (!NeedsRoute(*this)) return true;
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 1);
    ExpectScenarioFailure(*this);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    Begin(this, R);
    Do([R] {
        R->Sim()->SetAuditEveryFrame(true);
        R->Sim()->InjectAuditCodeForTests(UC_POISONED);
    });
    ExpectFailedClosed(this, R, TEXT("audit read"));
    Do([R] {
        if (UUCSimSubsystem* S = R->Sim()) S->SetAuditEveryFrame(false);
    }, true);
    End(this);
    return true;
}

namespace
{
/** The c2_hangar strict scenario's registered C2 placed by the RPC path, its lift's gateway doors open (as LiftControls). */
void BeginC2Lift(FAutomationTestBase* T, const TSharedRef<FRun>& R, bool bHold = true)
{
    BeginAny(T, R);
    Step(T, TEXT("the scenario running"), 900, [R] {
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(R->W.Get());
        return Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Running;
    });
    Do([T, R] {
        FUCSimSession* S = SessionOf(R->Sim());
        uint32 N = 0;
        S->ContentCount(UC_CONTENT_ENVIRONMENT, N);
        for (uint32 I = 0; I < N && !R->Frame; ++I)
        {
            UcContentItem It;
            if (S->ContentItem(UC_CONTENT_ENVIRONMENT, I, It) == UC_OK) R->Frame = It.frame;
        }
        PlaceGolem(T, R, TEXT("c2"), 440, 0, false, TEXT("CRUS_Starlifter_C2"));
    });
    Step(T, TEXT("the C2 live"), 600, [R] { return Is(R, TEXT("c2"), EUCPlacementState::Live); });
    Do([R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        if (!A || A->Lifts.IsEmpty()) return;
        for (const FSCLiftDoor& D : A->Lifts[0]->GatewayDoors)
            if (const int32 I = A->DoorForRig(D.Rig.Get()); I != INDEX_NONE) A->RequestDoorGrant(I, ESCShipDoorAction::Open, A->ShipLinkPlayer(), {}, {}, false);
    });
    WaitMs(T, R, TEXT("the gateways opening"), 3000);
    if (!bHold) return;
    Do([R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        if (A && !A->Lifts.IsEmpty()) A->LiftInput(0, [] { return true; }, TEXT("test"), A->Lifts[0]->CurrentStop); // claimed and held
    });
    Step(T, TEXT("the lift held"), 30, [R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        const ASCVehicle::FLiftGrant* G = A ? A->LiftGrantOf(0) : nullptr;
        return G && G->bHeld && !G->bPending;
    });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELiftStopRefusedTest, "UnrealCitizen.Sim.Identity.PIE.LiftStopRefused", Flags)
bool FUCIdentityPIELiftStopRefusedTest::RunTest(const FString&)
{
    // Review r10 #16: on the registered C2's held strict lift, a call to a stop the lift does not have is refused before any
    // call is written or the lease renewed (before: the input failed in the runtime, but its call was still published).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (lift stop refused)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginC2Lift(this, R);
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        if (!TestTrue(TEXT("the C2 with its lift"), A && !A->Lifts.IsEmpty())) return;
        const int32 Calls = A->LiftCalls;
        const int32 NoSuchStop = A->Lifts[0]->Stops.Num() + 3;
        TestFalse(TEXT("a call to a stop the lift does not have refused"), A->LiftInput(0, [] { return false; }, TEXT("test"), NoSuchStop));
        TestEqual(TEXT("no call written"), A->LiftCalls, Calls);
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELiftGatedInputTest, "UnrealCitizen.Sim.Identity.PIE.LiftGatedInput", Flags)
bool FUCIdentityPIELiftGatedInputTest::RunTest(const FString&)
{
    // Review r10 #8 (I4, I5): the registered C2's strict lift, not held, its ship's gate taking no new work (as while it leaves):
    // the press's claim is refused locally at once, and LiftInput says so (false; sc.Lift.Call logs ok=0), with no call
    // written (before: true, as if the input were queued behind a claim).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (lift gated input)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginC2Lift(this, R, false);
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        if (!TestTrue(TEXT("the C2 with its lift"), A && !A->Lifts.IsEmpty())) return;
        const int32 Calls = A->LiftCalls;
        const ESCGrantGate Was = A->GrantGate;
        A->GrantGate = ESCGrantGate::Leaving;
        TestFalse(TEXT("the refused press reported as refused"), A->LiftInput(0, [] { return true; }, TEXT("test"), A->Lifts[0]->CurrentStop));
        TestEqual(TEXT("no call written"), A->LiftCalls, Calls);
        A->GrantGate = Was;
    });
    End(this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPIELiftAuthorityExpiredTest, "UnrealCitizen.Sim.Identity.PIE.LiftAuthorityExpired", Flags)
bool FUCIdentityPIELiftAuthorityExpiredTest::RunTest(const FString&)
{
    // Review r10 #15 (§5): the registered C2's strict lift held, its lease left to run out (the arbiter's latch paused: no
    // renewal, no refresh of the cached hold): a press is not applied on the cached hold; the registrar says the lease ended,
    // so the lift is claimed again first (before: applied at once on the cached hold).
    if (UUCSettings::Get()->ResolveScenario() != TEXT("c2_hangar") || UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCIDENTITY_PIE skipped: start the editor with -Scenario=c2_hangar (lift authority expired)"));
        return true;
    }
    const TSharedRef<FRun> R = MakeShared<FRun>();
    BeginC2Lift(this, R);
    Do([R] { R->G()->PauseLatch(true); });
    WaitMs(this, R, TEXT("past the lift lease"), 13000);
    Do([this, R] {
        ASCVehicle* A = R->Sim()->PlacementActor(R->Tokens[TEXT("c2")]);
        if (!TestTrue(TEXT("the C2 with its lift"), A && !A->Lifts.IsEmpty())) return;
        TestTrue(TEXT("the cached hold still says held"), A->LiftGrantOf(0) && A->LiftGrantOf(0)->bHeld);
        A->LiftInput(0, [R] { R->Values.Add(TEXT("applied"), 1); return true; }, TEXT("test"), A->Lifts[0]->CurrentStop);
        TestFalse(TEXT("not applied on the expired hold"), R->Values.Contains(TEXT("applied")));
    });
    Do([R] {
        if (R->G()) R->G()->PauseLatch(false);
    }, true);
    End(this);
    return true;
}
#endif
