// WP-N5b review (out/review/n5b-terra.md): the delayed and teardown cases of the Authority gate, with two PIE clients on one
// shared registrar and an observer session:
//   UnrealCitizen.Grants.PIE.DelayedLatch       a claim granted while its client's latch stalls past the TTL, then taken
//                                               by the other client, is delivered as superseded: never held, no side effect.
//   UnrealCitizen.Grants.PIE.StalledDoorWriter  a door write granted while its client stalls, then overwritten by the other
//                                               client's later opposing write, is delivered as superseded with the latest
//                                               value; the stalled writer's state never wins.
//   UnrealCitizen.Grants.PIE.Abandon            a claim abandoned in flight (its requester gone: the vehicle, the character)
//                                               is released by the arbiter once granted, and its callback never runs;
//                                               ending PIE with a claim in flight hands its caller an unknown outcome.
//   UnrealCitizen.Grants.PIE.Conditional        (round two) a correction conditional on its write's terminal epoch loses to
//                                               a later write of the other client; a release without a cached grant goes
//                                               through the registrar's fence when held there, and is answered not granted
//                                               (with the walking pose) when nothing is held.
//   UnrealCitizen.Grants.PIE.SessionFailure     (round three) a terminal session error fails the session closed and answers
//                                               every outstanding caller once (unknown); the other client goes on.
//   UnrealCitizen.Grants.PIE.MidScanFailure     (round four) a good outcome read, then a poisoned one: the first is
//                                               unknown with the receipt of its grant, the second unknown, each once.
//   UnrealCitizen.Grants.PIE.AckPendingTeardown (round four) a claim whose acknowledgement was dropped, abandoned by its
//                                               owner: retried, granted and released at once (not discarded).
//   UnrealCitizen.Grants.PIE.CloseReleases      a session that closes gives back what its actor holds, had claimed or was
//                                               releasing: after a restart the same actor takes the same seat at once, and
//                                               after the game instance ends it is free, no lease run out.
//   UnrealCitizen.Grants.PIE.FailClosed         grant sessions that fail to open refuse every exclusive action (the denying
//                                               arbiter), never grant locally.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "SCGrants.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Sim/UCGrantSubsystem.h"
#include "Sim/UCSimSubsystem.h"
#include "Tests/AutomationEditorCommon.h"
#include "../../UnrealCitizen/Private/Sim/UCSimTestAccess.h"

using namespace UCSimTest; // the arbiter's hooks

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
UUCGrantSubsystem* GrantsOf(UWorld* W) { return W && W->GetGameInstance() ? W->GetGameInstance()->GetSubsystem<UUCGrantSubsystem>() : nullptr; }
UUCSimSubsystem* SimOf(UWorld* W) { return W && W->GetGameInstance() ? W->GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr; }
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
void Step(FAutomationTestBase* Test, const FString& What, double TimeoutS, TFunction<bool()> Until)
{
    const TSharedRef<double> Start = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, What, TimeoutS, Until, Start]() {
        if (*Start < 0) *Start = FPlatformTime::Seconds();
        if (Until()) return true;
        if (FPlatformTime::Seconds() - *Start > TimeoutS)
        {
            Test->AddError(FString::Printf(TEXT("timed out: %s"), *What));
            return true;
        }
        return false;
    }));
}
void Do(TFunction<void()> F)
{
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([F]() {
        F();
        return true;
    }));
}

void Wait(double Seconds)
{
    const TSharedRef<double> Until = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until, Seconds]() {
        if (*Until < 0) *Until = FPlatformTime::Seconds() + Seconds;
        return FPlatformTime::Seconds() >= *Until;
    }));
}

/** Two clients with open grant sessions and an observer on their registrar. */
struct FPair
{
    TWeakObjectPtr<UWorld> W[2];
    TUniquePtr<FUCSimSession> Observer;
    struct FOut
    {
        uint64 Request = 0;
        bool bDone = false;
        int32 Calls = 0;
        FSCGrantOutcome O;
    };
    TMap<FString, FOut> Out;
    uint64 EpochAfterClaim = 0;
    UUCGrantSubsystem* G(int32 I) const { return GrantsOf(W[I].Get()); }
    FSCGrantDone Into(const FString& Name)
    {
        Out.Add(Name);
        return [this, Name](const FSCGrantOutcome& O) {
            FOut& S = Out.FindOrAdd(Name);
            S.bDone = true;
            ++S.Calls;
            S.O = O;
        };
    }
    UcGrantView Observe(uint32 Kind, uint64 Resource, uint64 Actor = 99, uint64 Request = 0) const
    {
        UcGrantView V = UCSim::Record<UcGrantView>();
        uint32 Rc = UC_BUSY;
        for (int32 I = 0; I < 256 && Rc == UC_BUSY && Observer; ++I) Rc = Observer->GrantRead(Kind, Resource, Actor, Request, V);
        return V;
    }
};

void Begin(FAutomationTestBase* Test, const TSharedRef<FPair>& S)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(2); });
    Step(Test, TEXT("two clients with grant sessions"), 180, [S] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2 || !SimOf(W[0]) || !SimOf(W[1]) || SimOf(W[0])->View().Tick < 30 || SimOf(W[1])->View().Tick < 30) return false;
        if (!GrantsOf(W[0]) || !GrantsOf(W[1]) || !GrantsOf(W[0])->IsOpen() || !GrantsOf(W[1])->IsOpen()) return false;
        S->W[0] = W[0];
        S->W[1] = W[1];
        return true;
    });
    Do([Test, S] {
        Of(S->G(0))->SetPoseSamples(false);
        Of(S->G(1))->SetPoseSamples(false);
        uint32 Code = 0;
        S->Observer = FUCSimSession::Create(UCSim::ToyConfig(UC_LIVE, UUCGrantSubsystem::RegistrarToken(), 99), Code);
        Test->TestNotNull(TEXT("observer attached"), S->Observer.Get());
    });
}
void End(FAutomationTestBase* Test, const TSharedRef<FPair>& S)
{
    Do([S] { S->Observer.Reset(); });
    Do([] { GEditor->RequestEndPlayMap(); });
    // WP-F9 §2.1: the registrar lives for the process; after PIE nothing is attached to it and no session is open.
    Step(Test, TEXT("PIE ended, registrar users zero"), 60, [] {
        return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 0 && UUCGrantSubsystem::RegistrarUsers() == 0;
    });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantDelayedLatchTest, "UnrealCitizen.Grants.PIE.DelayedLatch", Flags)
bool FUCGrantDelayedLatchTest::RunTest(const FString&)
{
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey Seat{ESCGrantKind::Seat, SCGrants::SeatId(SCGrants::Id(TEXT("ship"), TEXT("review:latch")), TEXT("seat_pilot"))};
    const uint64 Ship = SCGrants::Id(TEXT("ship"), TEXT("review:latch"));
    Begin(this, S);
    Do([S, Seat, Ship] {
        const FSCGrantSeat Spec{Seat.Id, Ship, true};
        S->G(0)->RegisterSeats({Spec});
        // Client A's game thread stalls (its latch reads nothing) right after it asks for the seat.
        Of(S->G(0))->PauseLatch(true);
        S->Out.Add(TEXT("A")).Request = 0;
        S->Out[TEXT("A")].Request = S->G(0)->Claim(Seat, S->Into(TEXT("A")), [S] { ++S->Out.FindOrAdd(TEXT("A.lost")).Calls; });
    });
    Step(this, TEXT("the registrar granted A's claim"), 10, [S, Seat] {
        return S->Observe(UC_SEAT, Seat.Id, S->G(0)->Actor(), S->Out[TEXT("A")].Request).terminal == UC_GRANTED;
    });
    // A never renews (it has not read its grant): the lease expires at its deadline, 600 ticks after the grant.
    Step(this, TEXT("A's unread lease expired"), 30, [S, Seat] { return S->Observe(UC_SEAT, Seat.Id).holder == 0; });
    Do([S, Seat] { S->Out[TEXT("B")].Request = S->G(1)->Claim(Seat, S->Into(TEXT("B"))); });
    Step(this, TEXT("B took the seat"), 10, [S] { return S->Out[TEXT("B")].bDone; });
    Do([S] { Of(S->G(0))->PauseLatch(false); });
    Step(this, TEXT("A read its late outcome"), 10, [S] { return S->Out[TEXT("A")].bDone; });
    Do([this, S, Seat] {
        const FPair::FOut& A = S->Out[TEXT("A")];
        TestTrue(TEXT("B's claim granted"), S->Out[TEXT("B")].O.bGranted);
        TestFalse(TEXT("A's late success is not delivered as a grant"), A.O.bGranted);
        TestTrue(TEXT("A's outcome is superseded"), A.O.bSuperseded);
        TestEqual(TEXT("its current holder is B"), A.O.Holder, S->G(1)->Actor());
        TestFalse(TEXT("A does not hold the seat"), S->G(0)->Holds(Seat));
        TestFalse(TEXT("A cannot verify it"), S->G(0)->Verify(Seat));
        TestEqual(TEXT("one callback"), A.Calls, 1);
        TestEqual(TEXT("A counted it superseded"), S->G(0)->Counts().Superseded, 1);
        const UcGrantView V = S->Observe(UC_SEAT, Seat.Id);
        TestTrue(TEXT("the observer: B holds the seat at epoch 3 (A's grant 1, its expiry 2, B's grant 3)"), V.holder == S->G(1)->Actor() && V.epoch == 3);
        const UcGrantView PoseA = S->Observe(UC_SEAT, Seat.Id, S->G(0)->Actor());
        TestTrue(TEXT("A's authoritative pose is walking again (the expiry installed it)"), PoseA.movement == UC_WALKING);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW delayed_latch a_granted_at=%llu a_superseded=%d holder=%llu epoch=%llu a_pose_epoch=%llu"),
                                (unsigned long long)A.O.Tick, A.O.bSuperseded, (unsigned long long)V.holder, (unsigned long long)V.epoch,
                                (unsigned long long)PoseA.pose_epoch));
        S->G(1)->Release(Seat);
    });
    End(this, S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantStalledDoorWriterTest, "UnrealCitizen.Grants.PIE.StalledDoorWriter", Flags)
bool FUCGrantStalledDoorWriterTest::RunTest(const FString&)
{
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey Door{ESCGrantKind::Door, SCGrants::Id(TEXT("door"), TEXT("review:stalled"))};
    Begin(this, S);
    Do([S, Door] {
        // A orders the door open and stalls before it reads the outcome.
        Of(S->G(0))->PauseLatch(true);
        S->Out.Add(TEXT("A"));
        S->Out[TEXT("A")].Request = S->G(0)->Write(Door, SCGrants::DoorValue(true, false), S->Into(TEXT("A")));
    });
    Step(this, TEXT("the registrar applied A's write"), 10, [S, Door] { return S->Observe(UC_DOOR, Door.Id).epoch == 1; });
    // B, later, orders it closed: its write is at the current epoch and wins; A's earlier success is history.
    Do([S, Door] { S->Out[TEXT("B")].Request = S->G(1)->Write(Door, SCGrants::DoorValue(false, false), S->Into(TEXT("B"))); });
    Step(this, TEXT("B's opposing write decided"), 10, [S] { return S->Out[TEXT("B")].bDone; });
    // And a stale write of A's (the epoch it saw before B's): denied.
    Do([S, Door] { S->Out[TEXT("A.stale")].Request = S->G(1)->Submit(ESCGrantKind::Door, Door.Id, UC_SET, 1, SCGrants::DoorValue(true, true), S->Into(TEXT("A.stale"))); });
    Step(this, TEXT("the stale write decided"), 10, [S] { return S->Out[TEXT("A.stale")].bDone; });
    Do([S] { Of(S->G(0))->PauseLatch(false); });
    Step(this, TEXT("A read its late outcome"), 10, [S] { return S->Out[TEXT("A")].bDone; });
    Do([this, S, Door] {
        const FPair::FOut& A = S->Out[TEXT("A")];
        TestTrue(TEXT("B's write granted"), S->Out[TEXT("B")].O.bGranted);
        TestFalse(TEXT("a write under the outdated fence denied"), S->Out[TEXT("A.stale")].O.bGranted);
        TestFalse(TEXT("A's earlier write is not delivered as current"), A.O.bGranted);
        TestTrue(TEXT("A's write is superseded"), A.O.bSuperseded);
        TestEqual(TEXT("A is handed the latest value (closed): it presents that, not its own"), A.O.Value, SCGrants::DoorValue(false, false));
        const UcGrantView V = S->Observe(UC_DOOR, Door.Id);
        TestTrue(TEXT("the observer: closed at epoch 2"), V.value == SCGrants::DoorValue(false, false) && V.epoch == 2);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW stalled_writer a_epoch=%llu current_epoch=%llu a_superseded=%d value=%lld stale_denied=%d"),
                                (unsigned long long)A.O.Epoch, (unsigned long long)A.O.CurrentEpoch, A.O.bSuperseded, (long long)V.value,
                                !S->Out[TEXT("A.stale")].O.bGranted));
    });
    End(this, S);
    return true;
}

namespace
{
FSCGrantOutcome GEndedOutcome;
bool bGEndedCalled = false;
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantAbandonTest, "UnrealCitizen.Grants.PIE.Abandon", Flags)
bool FUCGrantAbandonTest::RunTest(const FString&)
{
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey Pad{ESCGrantKind::Pad, SCGrants::Id(TEXT("pad"), TEXT("review:abandon"))};
    const FSCGrantKey Lift{ESCGrantKind::Lift, SCGrants::Id(TEXT("lift"), TEXT("review:pie-stop"))};
    Begin(this, S);
    Do([S, Pad] {
        // A asks; before the outcome arrives the asker is gone (a vehicle destroyed, a character torn down): its cleanup
        // handle abandons the claim.
        Of(S->G(0))->PauseLatch(true);
        S->Out.Add(TEXT("A"));
        S->Out[TEXT("A")].Request = S->G(0)->Claim(Pad, S->Into(TEXT("A")));
        FSCGrantReleaser Release = S->G(0)->Releaser();
        Release(Pad, {});
    });
    Step(this, TEXT("the registrar granted the abandoned claim"), 10, [S, Pad] {
        return S->Observe(UC_PAD, Pad.Id, S->G(0)->Actor(), S->Out[TEXT("A")].Request).terminal == UC_GRANTED;
    });
    Do([S] { Of(S->G(0))->PauseLatch(false); });
    Step(this, TEXT("the arbiter released it"), 10, [S, Pad] { return S->Observe(UC_PAD, Pad.Id).holder == 0 && S->Observe(UC_PAD, Pad.Id).epoch == 2; });
    Do([this, S, Pad] {
        TestEqual(TEXT("the abandoned claim's callback never ran"), S->Out[TEXT("A")].Calls, 0);
        TestFalse(TEXT("not held"), S->G(0)->Holds(Pad));
        TestEqual(TEXT("counted abandoned"), S->G(0)->Counts().Abandoned, 1);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW abandoned epoch=%llu holder=%llu callbacks=%d"), (unsigned long long)S->Observe(UC_PAD, Pad.Id).epoch,
                                (unsigned long long)S->Observe(UC_PAD, Pad.Id).holder, S->Out[TEXT("A")].Calls));
    });
    // PIE ends while a claim is in flight: its caller learns the outcome is unknown (no callback after the end, none lost).
    Do([S, Lift] {
        bGEndedCalled = false;
        Of(S->G(1))->PauseLatch(true);
        S->G(1)->Claim(Lift, [](const FSCGrantOutcome& O) {
            bGEndedCalled = true;
            GEndedOutcome = O;
        });
    });
    End(this, S);
    Do([this] {
        TestTrue(TEXT("the in-flight claim's caller was answered at the end"), bGEndedCalled);
        TestTrue(TEXT("with an unknown outcome, not a grant"), GEndedOutcome.bUnknown && !GEndedOutcome.bGranted);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW pie_stop answered=%d unknown=%d granted=%d"), bGEndedCalled, GEndedOutcome.bUnknown, GEndedOutcome.bGranted));
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantConditionalTest, "UnrealCitizen.Grants.PIE.Conditional", Flags)
bool FUCGrantConditionalTest::RunTest(const FString&)
{
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey Door{ESCGrantKind::Door, SCGrants::Id(TEXT("door"), TEXT("review:conditional"))};
    const FSCGrantKey Pad{ESCGrantKind::Pad, SCGrants::PadId(TEXT("review"), TEXT("conditional"))};
    const uint64 Ship = SCGrants::Id(TEXT("ship"), TEXT("review:conditional"));
    const FSCGrantKey Seat{ESCGrantKind::Seat, SCGrants::SeatId(Ship, TEXT("seat_review"))};
    Begin(this, S);
    // A correction must not overwrite a newer actor: A's write at epoch 0 is granted (terminal epoch 1); B writes after it
    // (epoch 2); A's correction conditional on its own terminal epoch 1 is denied and B's value stands.
    Do([S, Door] { S->Out[TEXT("A")].Request = S->G(0)->Write(Door, SCGrants::DoorValue(true, false), S->Into(TEXT("A"))); });
    Step(this, TEXT("A's write granted"), 10, [S] { return S->Out[TEXT("A")].bDone; });
    Do([S, Door] { S->Out[TEXT("B")].Request = S->G(1)->Write(Door, SCGrants::DoorValue(false, false), S->Into(TEXT("B"))); });
    Step(this, TEXT("B's later write granted"), 10, [S] { return S->Out[TEXT("B")].bDone; });
    Do([S, Door] {
        S->Out[TEXT("A.fix")].Request = S->G(0)->WriteAt(Door, SCGrants::DoorValue(false, true), S->Out[TEXT("A")].O.Epoch, S->Into(TEXT("A.fix")));
    });
    Step(this, TEXT("A's correction decided"), 10, [S] { return S->Out[TEXT("A.fix")].bDone; });
    Do([this, S, Door] {
        const FSCGrantOutcome& A = S->Out[TEXT("A")].O;
        const FSCGrantOutcome& Fix = S->Out[TEXT("A.fix")].O;
        TestTrue(TEXT("A's write granted at terminal epoch 1, B's at 2"), A.bGranted && A.Epoch == 1 && S->Out[TEXT("B")].O.bGranted && S->Out[TEXT("B")].O.Epoch == 2);
        TestTrue(TEXT("A's correction at its terminal epoch is denied"), !Fix.bGranted && !Fix.bSuperseded);
        TestEqual(TEXT("and carries B's newer value for A to present"), Fix.Value, SCGrants::DoorValue(false, false));
        const UcGrantView V = S->Observe(UC_DOOR, Door.Id);
        TestTrue(TEXT("the observer: B's value stands at epoch 2"), V.epoch == 2 && V.value == SCGrants::DoorValue(false, false));
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW correction a_epoch=%llu b_epoch=%llu fix_granted=%d value=%lld epoch=%llu"), (unsigned long long)A.Epoch,
                                (unsigned long long)S->Out[TEXT("B")].O.Epoch, Fix.bGranted, (long long)V.value, (unsigned long long)V.epoch));
    });
    // A release without a cached grant: held in the registrar (claimed past the cache), it is released under the registrar's
    // fence; not held, it is answered not granted, never a success for "nothing held". The seat answer carries the pose.
    Do([S, Pad, Seat, Ship] {
        S->G(0)->RegisterSeats({FSCGrantSeat{Seat.Id, Ship, false}});
        S->Out[TEXT("raw.pad")].Request = S->G(0)->Submit(ESCGrantKind::Pad, Pad.Id, UC_CLAIM, 0, 0, S->Into(TEXT("raw.pad")));
        S->Out[TEXT("raw.seat")].Request = S->G(0)->Submit(ESCGrantKind::Seat, Seat.Id, UC_CLAIM, 0, 0, S->Into(TEXT("raw.seat")));
    });
    Step(this, TEXT("both raw claims granted"), 10, [S] { return S->Out[TEXT("raw.pad")].bDone && S->Out[TEXT("raw.seat")].bDone; });
    Do([this, S, Pad, Seat] {
        TestFalse(TEXT("the cache does not hold them"), S->G(0)->Holds(Pad) || S->G(0)->Holds(Seat));
        S->G(0)->Release(Pad, S->Into(TEXT("rel.pad")));
        S->G(0)->Release(Seat, S->Into(TEXT("rel.seat")));
    });
    Step(this, TEXT("both registrar releases decided"), 10, [S] { return S->Out[TEXT("rel.pad")].bDone && S->Out[TEXT("rel.seat")].bDone; });
    Do([this, S, Pad, Seat] {
        TestTrue(TEXT("released under the registrar's fence"), S->Out[TEXT("rel.pad")].O.bGranted && S->Out[TEXT("rel.seat")].O.bGranted);
        TestTrue(TEXT("the observer: both free"), S->Observe(UC_PAD, Pad.Id).holder == 0 && S->Observe(UC_SEAT, Seat.Id).holder == 0);
        TestFalse(TEXT("the seat release returns walking"), S->Out[TEXT("rel.seat")].O.bSeated);
        // Again, now that nothing is held: not granted, answered at once from the registrar's view (review r6: at the
        // delivery point of this frame, never inside the call).
        S->G(0)->Release(Pad, S->Into(TEXT("again.pad")));
        S->G(0)->Release(Seat, S->Into(TEXT("again.seat")));
        TestFalse(TEXT("never answered inside the call"), S->Out[TEXT("again.pad")].bDone || S->Out[TEXT("again.seat")].bDone);
        TestEqual(TEXT("nothing sent for them"), S->G(0)->Outstanding(), 0);
    });
    Step(this, TEXT("the releases of keys not held answered"), 10, [S] { return S->Out[TEXT("again.pad")].bDone && S->Out[TEXT("again.seat")].bDone; });
    Do([this, S] {
        const auto& P = S->Out[TEXT("again.pad")];
        const auto& Q = S->Out[TEXT("again.seat")];
        TestTrue(TEXT("not granted"), !P.O.bGranted && !Q.O.bGranted && !P.O.bUnknown);
        TestFalse(TEXT("with the authoritative pose: walking"), Q.O.bSeated);
        TestEqual(TEXT("counted"), S->G(0)->Counts().ReleasesNotHeld, 2);
        TestEqual(TEXT("registrar releases counted"), S->G(0)->Counts().RegistrarReleases, 2);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW release registrar_releases=%d not_held=%d not_held_granted=%d seated=%d"), S->G(0)->Counts().RegistrarReleases,
                                S->G(0)->Counts().ReleasesNotHeld, P.O.bGranted || Q.O.bGranted, Q.O.bSeated));
    });
    End(this, S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantSessionFailureTest, "UnrealCitizen.Grants.PIE.SessionFailure", Flags)
bool FUCGrantSessionFailureTest::RunTest(const FString&)
{
    // Round three (Astra, blocker 6): a terminal session error (UC_POISONED) is handled once, centrally: the session fails
    // closed, every outstanding caller is answered exactly once with an unknown outcome, nothing is retried forever, and
    // the other client keeps arbitrating.
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey Pad{ESCGrantKind::Pad, SCGrants::PadId(TEXT("review"), TEXT("poisoned"))};
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    // WP-F9 §2.2: the grant failure closes the instance's one session: the sim subsystem fails closed with it.
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 0);
    AddExpectedError(TEXT("GRANTS_UNAVAILABLE"), EAutomationExpectedErrorFlags::Contains, 0);
    Begin(this, S);
    Do([S, Pad] {
        Of(S->G(0))->PauseLatch(true); // the claim is admitted but its outcome not yet read when the session breaks
        S->Out[TEXT("A")].Request = S->G(0)->Claim(Pad, S->Into(TEXT("A")));
        S->Out[TEXT("A.door")].Request = S->G(0)->Write({ESCGrantKind::Door, SCGrants::Id(TEXT("door"), TEXT("review:poisoned"))},
                                                       SCGrants::DoorValue(true, false), S->Into(TEXT("A.door")));
    });
    Step(this, TEXT("A's requests admitted"), 10, [S] { return S->G(0)->Outstanding() > 0; });
    Do([S] {
        Of(S->G(0))->InjectReadFailure(UC_POISONED);
        Of(S->G(0))->PauseLatch(false);
    });
    Step(this, TEXT("A's callers answered"), 10, [S] { return S->Out[TEXT("A")].bDone && S->Out[TEXT("A.door")].bDone; });
    Do([S, Pad] { S->Out[TEXT("B")].Request = S->G(1)->Claim(Pad, S->Into(TEXT("B"))); });
    Step(this, TEXT("B still arbitrates"), 10, [S] { return S->Out[TEXT("B")].bDone; });
    Do([this, S, Pad] {
        const auto& A = S->Out[TEXT("A")];
        const auto& D = S->Out[TEXT("A.door")];
        TestTrue(TEXT("A's claim answered once, unknown"), A.Calls == 1 && A.O.bUnknown && !A.O.bGranted);
        TestTrue(TEXT("A's write answered once, unknown"), D.Calls == 1 && D.O.bUnknown && !D.O.bGranted);
        TestTrue(TEXT("A's session failed closed"), !S->G(0)->IsOpen() && S->G(0)->HasFailed() && S->G(0)->Counts().SessionFailures == 1);
        ISCArbiter& Arbiter = SCGrants::For(S->W[0].Get());
        TestTrue(TEXT("A's worlds now use the denying arbiter"), &Arbiter == &SCGrants::Denying());
        int32 Later = 0;
        Arbiter.Claim(Pad, [&Later](const FSCGrantOutcome& O) { Later += O.bUnknown && !O.bGranted; });
        TestEqual(TEXT("a later request is refused inside the call"), Later, 1);
        TestTrue(TEXT("B's claim was decided by the registrar"), S->Out[TEXT("B")].O.bGranted || S->Out[TEXT("B")].O.Holder != 0);
        TestEqual(TEXT("nothing left outstanding in A"), S->G(0)->Outstanding(), 0);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW session_failure calls=%d,%d unknown=%d,%d failed=%d denying=%d b_granted=%d"), A.Calls, D.Calls, A.O.bUnknown,
                                D.O.bUnknown, S->G(0)->HasFailed(), &Arbiter == &SCGrants::Denying(), S->Out[TEXT("B")].O.bGranted));
        S->G(1)->Release(Pad);
    });
    Wait(1.0);
    Do([this, S] { TestTrue(TEXT("still answered exactly once"), S->Out[TEXT("A")].Calls == 1 && S->Out[TEXT("A.door")].Calls == 1); });
    End(this, S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantMidScanFailureTest, "UnrealCitizen.Grants.PIE.MidScanFailure", Flags)
bool FUCGrantMidScanFailureTest::RunTest(const FString&)
{
    // Round four (Astra, 3): a good first outcome read followed by a poisoned second read. The session fails closed; the
    // decision already read is answered once without authority (unknown: nobody moves a door or starts a follow-up on it),
    // with the receipt of what the registrar decided; the rest is answered unknown (once), without a receipt.
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey P1{ESCGrantKind::Pad, SCGrants::PadId(TEXT("review"), TEXT("scan-1"))};
    const FSCGrantKey P2{ESCGrantKind::Pad, SCGrants::PadId(TEXT("review"), TEXT("scan-2"))};
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    // WP-F9 §2.2: the grant failure closes the instance's one session: the sim subsystem fails closed with it.
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 0);
    AddExpectedError(TEXT("GRANTS_UNAVAILABLE"), EAutomationExpectedErrorFlags::Contains, 0);
    Begin(this, S);
    Do([S, P1, P2] {
        Of(S->G(0))->PauseLatch(true); // both admitted and decided before A reads either
        S->Out[TEXT("first")].Request = S->G(0)->Claim(P1, S->Into(TEXT("first")));
        S->Out[TEXT("second")].Request = S->G(0)->Claim(P2, S->Into(TEXT("second")));
    });
    Step(this, TEXT("both claims decided in the registrar"), 10, [S, P1, P2] {
        return S->Observe(UC_PAD, P1.Id, S->G(0)->Actor(), S->Out[TEXT("first")].Request).terminal != 0 &&
               S->Observe(UC_PAD, P2.Id, S->G(0)->Actor(), S->Out[TEXT("second")].Request).terminal != 0;
    });
    Do([S] {
        Of(S->G(0))->FailReadAfter(1); // the first outcome read succeeds, the second is poisoned
        Of(S->G(0))->PauseLatch(false);
    });
    Step(this, TEXT("both callers answered"), 10, [S] { return S->Out[TEXT("first")].bDone && S->Out[TEXT("second")].bDone; });
    Wait(1.0);
    Do([this, S, P1] {
        const auto& A = S->Out[TEXT("first")];
        const auto& B = S->Out[TEXT("second")];
        TestTrue(TEXT("the decision read before the failure is answered once, without authority"), A.Calls == 1 && A.O.bUnknown && !A.O.bGranted);
        TestTrue(TEXT("its receipt says granted"), A.O.bAdmitted && A.O.RegistrarTerminal == UC_GRANTED);
        TestTrue(TEXT("the one after it is answered unknown, once, without a receipt"), B.Calls == 1 && B.O.bUnknown && !B.O.bGranted && !B.O.RegistrarTerminal);
        TestTrue(TEXT("the session failed closed"), S->G(0)->HasFailed() && !S->G(0)->IsOpen());
        TestEqual(TEXT("its held grant (the first pad) is lost with the session"), S->G(0)->Counts().Lost, 1);
        int32 Refused = 0;
        SCGrants::For(S->W[0].Get()).Claim(P1, [&Refused](const FSCGrantOutcome& O) { Refused += O.bUnknown && !O.bGranted; });
        TestEqual(TEXT("a later claim is refused by the denying arbiter"), Refused, 1);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW mid_scan first_unknown=%d first_calls=%d second_unknown=%d second_calls=%d lost=%d"), A.O.bUnknown, A.Calls,
                                B.O.bUnknown, B.Calls, S->G(0)->Counts().Lost));
    });
    End(this, S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantDeferredReleaseTest, "UnrealCitizen.Grants.PIE.DeferredRelease", Flags)
bool FUCGrantDeferredReleaseTest::RunTest(const FString&)
{
    // Round five (Astra, 4): an uncached release that found the registrar busy is deferred bound to the occupancy it was
    // asked for. Serviced after a later claim of the same key by the same actor, it never releases that later hold. Its
    // handle cancels it while it waits.
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey Pad{ESCGrantKind::Pad, SCGrants::PadId(TEXT("review"), TEXT("deferred-release"))};
    Begin(this, S);
    Do([S, Pad] { S->G(0)->Claim(Pad, S->Into(TEXT("c1"))); });
    Step(this, TEXT("the first occupancy granted"), 10, [S] { return S->Out[TEXT("c1")].bDone; });
    Do([S, Pad] { S->G(0)->Release(Pad, S->Into(TEXT("r1"))); });
    Step(this, TEXT("the first occupancy released"), 10, [S] { return S->Out[TEXT("r1")].bDone; });
    Do([this, S, Pad] {
        // A release of that occupancy again, uncached (the cache no longer has it) and with the registrar busy: deferred.
        Of(S->G(0))->BusyNextReleaseReads(1);
        Of(S->G(0))->HoldDeferredReleases(true);
        S->Out.Add(TEXT("old"));
        S->Out[TEXT("old")].Request = S->G(0)->Release(Pad, S->Into(TEXT("old")));
        TestEqual(TEXT("the release is deferred"), S->G(0)->DeferredReleaseCount(), 1);
        TestTrue(TEXT("with a cancellation handle"), S->Out[TEXT("old")].Request != 0);
        S->G(0)->Claim(Pad, S->Into(TEXT("c2"))); // the same actor claims the same key again
    });
    Step(this, TEXT("the second occupancy granted"), 10, [S] { return S->Out[TEXT("c2")].bDone; });
    Do([this, S] {
        TestTrue(TEXT("the second occupancy is held"), S->Out[TEXT("c2")].O.bGranted);
        S->EpochAfterClaim = S->Out[TEXT("c2")].O.Epoch;
        Of(S->G(0))->HoldDeferredReleases(false); // the deferred release is serviced now
    });
    Step(this, TEXT("the deferred release answered"), 10, [S] { return S->Out[TEXT("old")].bDone; });
    Wait(1.0);
    Do([this, S, Pad] {
        const UcGrantView V = S->Observe(UC_PAD, Pad.Id);
        TestFalse(TEXT("the deferred release did not release the later hold"), S->Out[TEXT("old")].O.bGranted);
        TestTrue(TEXT("the later hold survives (cached)"), S->G(0)->Holds(Pad));
        TestTrue(TEXT("the later hold survives (registrar)"), V.holder == S->G(0)->Actor() && V.epoch == S->EpochAfterClaim);
        // A second deferred release, retired by its handle while it waits: never serviced, its callback never run.
        Of(S->G(0))->BusyNextReleaseReads(1);
        Of(S->G(0))->HoldDeferredReleases(true);
        Of(S->G(0))->ForgetHeld(Pad);
        S->Out.Add(TEXT("retired"));
        const uint64 Handle = S->G(0)->Release(Pad, S->Into(TEXT("retired")));
        S->G(0)->Abandon(Handle);
        TestEqual(TEXT("the retired release is no longer deferred"), S->G(0)->DeferredReleaseCount(), 0);
        Of(S->G(0))->HoldDeferredReleases(false);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW deferred_release old_granted=%d holder_is_a=%d epoch=%llu deferred=%d deferred_abandoned=%d"),
                                S->Out[TEXT("old")].O.bGranted, V.holder == S->G(0)->Actor(), (unsigned long long)V.epoch, S->G(0)->Counts().DeferredReleases,
                                S->G(0)->Counts().DeferredAbandoned));
    });
    Wait(1.0);
    Do([this, S, Pad] {
        TestEqual(TEXT("the retired release's callback never ran"), S->Out[TEXT("retired")].Calls, 0);
        TestEqual(TEXT("the registrar still shows the later hold"), S->Observe(UC_PAD, Pad.Id).holder, S->G(0)->Actor());
    });
    End(this, S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantAckPendingTeardownTest, "UnrealCitizen.Grants.PIE.AckPendingTeardown", Flags)
bool FUCGrantAckPendingTeardownTest::RunTest(const FString&)
{
    // Round four (Astra, 9): a claim sent whose acknowledgement was dropped is abandoned by its owner's teardown. It is not
    // discarded as "never sent": it is retried, admitted, decided, and the claim it grants is released at once.
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const FSCGrantKey Pad{ESCGrantKind::Pad, SCGrants::PadId(TEXT("review"), TEXT("ack-pending"))};
    Begin(this, S);
    Do([S, Pad] {
        Of(S->G(0))->DropNextAcks(1);
        S->Out[TEXT("A")].Request = S->G(0)->Claim(Pad, S->Into(TEXT("A")));
        FSCGrantReleaser Release = S->G(0)->Releaser(); // the owner goes while the acknowledgement is pending
        Release(Pad, {});
    });
    Step(this, TEXT("the claim granted, then released"), 10, [S, Pad] { return S->Observe(UC_PAD, Pad.Id).epoch == 2 && S->Observe(UC_PAD, Pad.Id).holder == 0; });
    Do([this, S, Pad] {
        TestEqual(TEXT("the abandoned claim's callback never ran"), S->Out[TEXT("A")].Calls, 0);
        TestEqual(TEXT("its acknowledgement was dropped and the same request retried"), S->G(0)->Counts().RetriedSame, 1);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW ack_pending_teardown epoch=%llu holder=%llu retried_same=%d callbacks=%d"),
                                (unsigned long long)S->Observe(UC_PAD, Pad.Id).epoch, (unsigned long long)S->Observe(UC_PAD, Pad.Id).holder,
                                S->G(0)->Counts().RetriedSame, S->Out[TEXT("A")].Calls));
    });
    End(this, S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantCloseReleasesTest, "UnrealCitizen.Grants.PIE.CloseReleases", Flags)
bool FUCGrantCloseReleasesTest::RunTest(const FString&)
{
    // Review of part 1c: a legacy session's leases outlive its detach. The close releases them through the session first.
    const TSharedRef<FPair> S = MakeShared<FPair>();
    const uint64 Ship = SCGrants::Id(TEXT("ship"), TEXT("review:close"));
    const FSCGrantKey Seat{ESCGrantKind::Seat, SCGrants::SeatId(Ship, TEXT("seat_pilot"))}, Other{ESCGrantKind::Seat, SCGrants::SeatId(Ship, TEXT("seat_copilot"))};
    auto Restart = [S] {
        auto Entry = FUCSimTestAccess::Entry(*SimOf(S->W[0].Get()));
        return SimOf(S->W[0].Get())->Restart();
    };
    auto Free = [this, S](const TCHAR* What, const FSCGrantKey& Key) {
        const UcGrantView V = S->Observe(UC_SEAT, Key.Id, S->G(0)->Actor());
        TestEqual(FString::Printf(TEXT("%s: no holder in the registrar"), What), V.holder, uint64(0));
        TestEqual(FString::Printf(TEXT("%s: the actor walks"), What), V.movement, uint32(UC_WALKING));
    };
    Begin(this, S);
    Do([S, Seat, Other, Ship] {
        S->G(0)->RegisterSeats({FSCGrantSeat{Seat.Id, Ship, true}, FSCGrantSeat{Other.Id, Ship, false}});
        S->G(0)->Claim(Seat, S->Into(TEXT("seated")), [S] { ++S->Out.FindOrAdd(TEXT("lost")).Calls; });
    });
    Step(this, TEXT("seated"), 10, [S] { return S->Out[TEXT("seated")].bDone; });
    Do([this, S, Seat, Restart, Free] {
        TestTrue(TEXT("the seat granted"), S->Out[TEXT("seated")].O.bGranted);
        TestTrue(TEXT("restarted"), Restart());
        Free(TEXT("restarted while seated"), Seat);
        S->G(0)->Claim(Seat, S->Into(TEXT("again")));
    });
    Step(this, TEXT("the same seat claimed again"), 5, [S] { return S->Out[TEXT("again")].bDone; });
    Do([this, S, Seat, Other, Restart, Free] {
        TestTrue(TEXT("the same actor has the same seat at once"), S->Out[TEXT("again")].O.bGranted);
        TestEqual(TEXT("the holder heard of the loss once"), S->Out[TEXT("lost")].Calls, 1);
        // A release, then a claim, that the registrar has not decided when the session closes.
        S->G(0)->Release(Seat);
        TestTrue(TEXT("restarted"), Restart());
        Free(TEXT("restarted while leaving"), Seat);
        S->G(0)->Claim(Other, S->Into(TEXT("claiming")));
        TestTrue(TEXT("restarted"), Restart());
        Free(TEXT("restarted while claiming"), Other);
        S->G(0)->Claim(Other, S->Into(TEXT("other")));
    });
    Step(this, TEXT("the other seat claimed"), 5, [S] { return S->Out[TEXT("claiming")].bDone && S->Out[TEXT("other")].bDone; });
    Do([this, S, Other] {
        TestTrue(TEXT("the claim of the closed session answered unknown"), S->Out[TEXT("claiming")].O.bUnknown);
        TestTrue(TEXT("the other seat granted"), S->Out[TEXT("other")].O.bGranted);
        S->EpochAfterClaim = S->Observe(UC_SEAT, Other.Id).expires; // the lease's end, if nobody gives it back
        GEditor->RequestEndPlayMap();
    });
    Step(this, TEXT("PIE ended"), 60, [] { return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 1; });
    Do([this, S, Other] {
        const UcGrantView V = S->Observe(UC_SEAT, Other.Id);
        TestTrue(TEXT("ended while seated: free before its lease ran out"), V.holder == 0 && V.tick < S->EpochAfterClaim);
    });
    End(this, S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantFailClosedTest, "UnrealCitizen.Grants.PIE.FailClosed", Flags)
bool FUCGrantFailClosedTest::RunTest(const FString&)
{
    struct FState
    {
        TWeakObjectPtr<UWorld> W[2];
        int32 Calls = 0;
        FSCGrantOutcome O;
    };
    const TSharedRef<FState> S = MakeShared<FState>();
    // The failure is surfaced as errors, as it must be in a real run.
    AddExpectedError(TEXT("UCGRANT_SESSION open failed"), EAutomationExpectedErrorFlags::Contains, 2);
    AddExpectedError(TEXT("UCGRANT_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 2);
    AddExpectedError(TEXT("GRANTS_UNAVAILABLE"), EAutomationExpectedErrorFlags::Contains, 0);
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] {
        FUCSimTestAccess::FailNextGrantOpens(2); // both clients' grant sessions fail to open
        StartPIE(2);
    });
    Step(this, TEXT("two clients"), 180, [S] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2 || !SimOf(W[0]) || !SimOf(W[1]) || SimOf(W[0])->View().Tick < 30 || SimOf(W[1])->View().Tick < 30) return false;
        S->W[0] = W[0];
        S->W[1] = W[1];
        return true;
    });
    Do([this, S] {
        for (int32 I = 0; I < 2; ++I)
        {
            UUCGrantSubsystem* G = GrantsOf(S->W[I].Get());
            if (!TestNotNull(TEXT("grant subsystem (grants are configured)"), G)) return;
            TestTrue(TEXT("its session failed"), G->HasFailed() && !G->IsOpen());
            ISCArbiter& A = SCGrants::For(S->W[I].Get());
            TestTrue(TEXT("the world's arbiter is the denying one, not the immediate one"), &A == &SCGrants::Denying() && A.IsShared());
            const FSCGrantKey Seat{ESCGrantKind::Seat, SCGrants::Id(TEXT("seat"), TEXT("review:fail"))};
            A.Claim(Seat, [S](const FSCGrantOutcome& O) {
                ++S->Calls;
                S->O = O;
            });
            TestTrue(TEXT("a claim is refused inside the call, unknown"), !S->O.bGranted && S->O.bUnknown);
            TestFalse(TEXT("nothing held"), A.Holds(Seat));
            int64 Written = -1;
            A.Write({ESCGrantKind::Door, 7}, SCGrants::DoorValue(true, false), [&Written](const FSCGrantOutcome& O) { Written = O.bGranted ? 1 : 0; });
            TestEqual(TEXT("a door write is refused"), Written, int64(0));
        }
        // WP-F9 §2.2: each instance's one session is open; no arbiter attached through it.
        TestEqual(TEXT("no arbiter attached"), UUCGrantSubsystem::RegistrarUsers(), 0);
        TestEqual(TEXT("one session per instance"), UCSim::LiveSessions(), 2);
        AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW fail_closed refusals=%d registrar=%llu live_sessions=%d"), S->Calls,
                                (unsigned long long)UUCGrantSubsystem::RegistrarToken(), UCSim::LiveSessions()));
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    Step(this, TEXT("PIE ended"), 60, [] { return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 0; });
    return true;
}
#endif
