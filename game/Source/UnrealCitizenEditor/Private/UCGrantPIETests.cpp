// WP-N5b: the Authority gate (docs/04-persistent-universe.md section 6) with two PIE clients in one editor process, both
// arbitrating through the one shared test registrar, and an observer session on the same registrar:
//   UnrealCitizen.Grants.PIE.Authority  the arbiters of both clients race for one seat, one pad and one Garage
//       retrieval (the keys the seat runtime and the Garage derive); exactly one winning grant per resource; every request
//       one admission and exactly one terminal; a dropped acknowledgement and an exact retry return the same outcome
//       without a second grant; old-epoch commands after a seat handoff have no effect (and walking samples of the old pose
//       epoch are dropped or denied); a long-held lease is renewed with its fence; the two clients' views, the losing
//       client's Garage row and the observer agree. (The Garage rows are left out, with a note, while the C2 is not prepared.)
//   UnrealCitizen.Grants.PIE.Scenario   the same races through the real paths in a prepared scenario (the editor started
//       with -Scenario=c2_hangar): both first persons press E at the pilot seat in one frame; both Garages store, then
//       retrieve the C2 to the bay in one frame; then a pad race (one retrieves the C2, the other the Golem, to the bay).
//       Round two of the review adds, on the real C2: a door order against a stale presentation, a write keeping the
//       registrar's lock bit, the door correction race, an ad hoc ship kept local, lift queued stops and a denial, a
//       blocked follower's recovery, a lift holder lost mid-trip, and a seat's live change waiting for its release.
//       Skipped (with a note) without a scenario, or while the Golem is not prepared: the Garage lists prepared ships only.
// Each records its numbers (AddInfo, UCGRANT_GATE lines) for viewer/verification/WP-N5.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../../UnrealCitizen/Private/Sim/UCSimTestAccess.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "SCFirstPersonCharacter.h"
#include "SCGarageSubsystem.h"
#include "SCGrants.h"
#include "SCLift.h"
#include "SCShipLinkSubsystem.h"
#include "SCVehicleInstances.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Sim/UCGrantSubsystem.h"
#include "Sim/UCSimSubsystem.h"
#include "Tests/AutomationEditorCommon.h"
#include "UCScenario.h"
#include "UCScenarioSubsystem.h"
#include "UCSettings.h"

using namespace UCSimTest; // review r10 #1: the tests' access to the ledger, the session and the lane queue
namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* Map = TEXT("/Game/Maps/Viewer");
const TCHAR* C2 = TEXT("CRUS_Starlifter_C2");
const TCHAR* Golem = TEXT("DRAK_Golem");

/** The ship's own level is prepared in today's stamp format: without the archive the Garage lists no other ship. */
bool IsPrepared(const TCHAR* Ship) { return FUCPrepared::IsLevelCurrent(FUCPrepared::VehicleLevelPath(Ship, FString())); }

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
FString Hex(uint64 V) { return FString::Printf(TEXT("%016llx"), (unsigned long long)V); }

/** What the gate reads and counts across its steps. */
struct FGate
{
    TWeakObjectPtr<UWorld> W[2];
    TUniquePtr<FUCSimSession> Observer;
    uint64 Token = 0;
    FSCGrantKey Seat, Pad, Garage, Door;
    uint64 Ship = 0;
    struct FOutcome
    {
        uint64 Request = 0;
        bool bDone = false;
        FSCGrantOutcome O;
    };
    TMap<FString, FOutcome> Out;
    TArray<double> RaceLatencyMs;
    int32 Winner[3] = {-1, -1, -1};
    int32 Requests = 0, Admitted = 0, Terminals = 0, Granted = 0, Denied = 0;
    uint64 SeatExpires = 0;
    int32 Renewals0 = 0;
    bool bPoisonRead = false, bPoisonSeatActive = false, bPoisonPilotGone = false;
    int32 LostBefore = 0, SeatLossesBefore = 0;
    FSCGrantKey PoisonKey;
    /** Review r7 #3: the door and lift presentation delegates, counted with those called inside a lifecycle operation. */
    int32 DoorCalls = 0, DoorInside = 0, LiftCalls = 0, LiftInside = 0;
    FDelegateHandle DoorMotion;
    TArray<TFunction<void()>> Unsubscribe;
    TWeakObjectPtr<ASCFirstPersonCharacter> PoisonPilot;
    FSCSeatGrantState PoisonSeat;
    FString Notes;

    // Round-two review cases: door order results by name, the epoch before a case, the captured door correction.
    TMap<FString, FString> Said;
    uint64 EpochBefore = 0;
    int32 DeniedBefore = 0, CorrectionsDeniedBefore = 0;
    TFunction<void()> HeldCorrection;
    int32 LiftStop[2] = {INDEX_NONE, INDEX_NONE};

    UUCGrantSubsystem* G(int32 I) const { return GrantsOf(W[I].Get()); }
    ASCVehicle* C2Of(int32 I) const { return USCViewerSubsystem::Get(W[I].Get())->GetVehicle(); }
    FSCLift& Lift(int32 I) const { return *C2Of(I)->Lifts[0]; }
    /** A door order's OnOutcome that records its result under Name. */
    TFunction<void(const FString&)> Answer(const FString& Name)
    {
        Out.Add(Name);
        Said.Remove(Name);
        return [this, Name](const FString& Result) {
            Out.FindOrAdd(Name).bDone = true;
            Said.Add(Name, Result);
        };
    }
    /** The registrar's view of a resource as an arbiter view (for ASCVehicle::ReconcileLift). */
    FSCGrantView View(uint32 Kind, uint64 Resource) const
    {
        const UcGrantView V = Observe(Kind, Resource);
        FSCGrantView R;
        R.Holder = V.holder;
        R.Epoch = V.epoch;
        R.Expires = V.expires;
        R.Tick = V.tick;
        R.Value = V.value;
        return R;
    }
    FSCGrantDone Into(const FString& Name)
    {
        FOutcome& Slot = Out.Add(Name);
        Slot.bDone = false;
        return [this, Name](const FSCGrantOutcome& O) {
            FOutcome& S = Out.FindOrAdd(Name);
            S.bDone = true;
            S.O = O;
        };
    }
    bool AllDone(std::initializer_list<const TCHAR*> Names) const
    {
        for (const TCHAR* N : Names)
            if (const FOutcome* S = Out.Find(N); !S || !S->bDone) return false;
        return true;
    }
    UcGrantView Observe(uint32 Kind, uint64 Resource, uint64 Actor = 99, uint64 Request = 0) const
    {
        UcGrantView V = UCSim::Record<UcGrantView>();
        uint32 Rc = UC_BUSY;
        for (int32 I = 0; I < 256 && Rc == UC_BUSY; ++I) Rc = Observer->GrantRead(Kind, Resource, Actor, Request, V);
        return V;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantPIEAuthorityTest, "UnrealCitizen.Grants.PIE.Authority", Flags)
bool FUCGrantPIEAuthorityTest::RunTest(const FString&)
{
    const TSharedRef<FGate> S = MakeShared<FGate>();
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(2); });
    Step(this, TEXT("two clients with grant sessions"), 180, [S] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2) return false;
        const UUCSimSubsystem* A = SimOf(W[0]);
        const UUCSimSubsystem* B = SimOf(W[1]);
        if (!A || !B || A->View().Tick < 30 || B->View().Tick < 30 || !GrantsOf(W[0]) || !GrantsOf(W[1])) return false;
        S->W[0] = W[0];
        S->W[1] = W[1];
        return GrantsOf(W[0])->IsOpen() && GrantsOf(W[1])->IsOpen();
    });
    Do([this, S] {
        UUCGrantSubsystem* A = S->G(0);
        UUCGrantSubsystem* B = S->G(1);
        if (!A || !B) return;
        Of(A)->SetPoseSamples(false);
        Of(B)->SetPoseSamples(false);
        S->Token = UUCGrantSubsystem::RegistrarToken();
        TestNotEqual(TEXT("one process registrar"), S->Token, uint64(0));
        TestEqual(TEXT("both clients attached to it"), UUCGrantSubsystem::RegistrarUsers(), 2);
        TestNotEqual(TEXT("distinct persistent actors"), A->Actor(), B->Actor());
        uint32 Code = 0;
        S->Observer = FUCSimSession::Create(UCSim::ToyConfig(UC_LIVE, S->Token, 99), Code);
        TestNotNull(TEXT("observer attached"), S->Observer.Get());
        // The keys as the production paths derive them; both game instances map them identically.
        S->Ship = SCGrants::Id(TEXT("ship"), FString::Printf(TEXT("you:%s:0"), C2));
        S->Seat = {ESCGrantKind::Seat, SCGrants::SeatId(S->Ship, TEXT("hardpoint_seat_pilot"))};
        S->Pad = {ESCGrantKind::Pad, SCGrants::PadId(TEXT("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_xltop_001.socpak"), TEXT("elevator"))};
        const USCGarageSubsystem* GA = USCGarageSubsystem::Get(S->W[0].Get());
        const USCGarageSubsystem* GB = USCGarageSubsystem::Get(S->W[1].Get());
        if (!TestTrue(TEXT("both Garages"), GA && GB)) return;
        S->Garage = GA->FleetKey(C2);
        TestEqual(TEXT("the fleet ship maps to one id in both clients"), GB->FleetKey(C2).Id, S->Garage.Id);
        S->Door = {ESCGrantKind::Door, SCGrants::Id(TEXT("door"), TEXT("gate:ramp"))};
        const FSCGrantSeat Seat{S->Seat.Id, S->Ship, true};
        A->RegisterSeats({Seat});
        B->RegisterSeats({Seat}); // the same mapping from the second client is accepted
        TestEqual(TEXT("seat registered by both"), A->Counts().SeatsRegistered + B->Counts().SeatsRegistered, 2);
        // The race: all six claims in one frame, alternating which client asks first.
        S->Out.Reset();
        auto Claim = [&](UUCGrantSubsystem* G, const FSCGrantKey& K, const FString& Name) {
            const FSCGrantDone Done = S->Into(Name);
            S->Out[Name].Request = G->Claim(K, Done);
            ++S->Requests;
        };
        Claim(A, S->Seat, TEXT("seat.A"));
        Claim(B, S->Seat, TEXT("seat.B"));
        Claim(B, S->Pad, TEXT("pad.B"));
        Claim(A, S->Pad, TEXT("pad.A"));
        Claim(A, S->Garage, TEXT("garage.A"));
        Claim(B, S->Garage, TEXT("garage.B"));
    });
    Step(this, TEXT("every race request decided"), 10,
         [S] { return S->AllDone({TEXT("seat.A"), TEXT("seat.B"), TEXT("pad.A"), TEXT("pad.B"), TEXT("garage.A"), TEXT("garage.B")}); });
    Do([this, S] {
        UUCGrantSubsystem* G[2] = {S->G(0), S->G(1)};
        if (!G[0] || !G[1]) return;
        const TCHAR* Names[3] = {TEXT("seat"), TEXT("pad"), TEXT("garage")};
        const FSCGrantKey Keys[3] = {S->Seat, S->Pad, S->Garage};
        for (int32 R = 0; R < 3; ++R)
        {
            int32 Wins = 0;
            for (int32 C = 0; C < 2; ++C)
            {
                const FGate::FOutcome& O = S->Out[FString::Printf(TEXT("%s.%s"), Names[R], C ? TEXT("B") : TEXT("A"))];
                const FUCGrantRecord* Rec = G[C]->FindRecord(O.Request);
                if (!TestNotNull(TEXT("record"), Rec)) continue;
                TestTrue(FString::Printf(TEXT("%s client %d: admitted"), Names[R], C), Rec->bAdmitted && Rec->Admission.code == UC_ACCEPTED);
                TestEqual(FString::Printf(TEXT("%s client %d: exactly one terminal"), Names[R], C), G[C]->TerminalsOf(Rec->Id), 1);
                TestTrue(FString::Printf(TEXT("%s client %d: granted or denied"), Names[R], C), Rec->Terminal == UC_GRANTED || Rec->Terminal == UC_DENIED);
                S->Admitted += Rec->bAdmitted;
                S->Terminals += Rec->Terminals;
                S->RaceLatencyMs.Add(Rec->LatencyMs);
                if (O.O.bGranted)
                {
                    ++Wins;
                    S->Winner[R] = C;
                    ++S->Granted;
                }
                else ++S->Denied;
            }
            TestEqual(FString::Printf(TEXT("%s: exactly one winning grant"), Names[R]), Wins, 1);
            if (S->Winner[R] < 0) continue;
            // Both clients and the observer see the same holder and fence.
            const uint64 Holder = G[S->Winner[R]]->Actor();
            FSCGrantView VA, VB;
            G[0]->Read(Keys[R], VA);
            G[1]->Read(Keys[R], VB);
            const UcGrantView VO = S->Observe(uint32(Keys[R].Kind), Keys[R].Id);
            TestTrue(FString::Printf(TEXT("%s: A, B and the observer agree (holder %llu epoch 1)"), Names[R], (unsigned long long)Holder),
                     VA.Holder == Holder && VB.Holder == Holder && VO.holder == Holder && VA.Epoch == 1 && VB.Epoch == 1 && VO.epoch == 1);
            TestTrue(FString::Printf(TEXT("%s: only the winner sees it as its own"), Names[R]), (S->Winner[R] == 0 ? VA.bMine && !VB.bMine : VB.bMine && !VA.bMine));
        }
        // The pilot seat's grant carries flight control, and the winner's pose moved to the seat's frame with a new epoch.
        if (S->Winner[0] >= 0)
        {
            const FSCGrantOutcome& Won = S->Out[S->Winner[0] ? TEXT("seat.B") : TEXT("seat.A")].O;
            TestEqual(TEXT("flight-control fence: the ship"), Won.FlightShip, S->Ship);
            TestEqual(TEXT("flight-control fence: epoch 1"), Won.FlightEpoch, uint64(1));
            TestEqual(TEXT("flight control held by the pilot"), S->Observe(UC_FLIGHT_CONTROL, S->Ship).holder, G[S->Winner[0]]->Actor());
            const UcGrantView Pose = S->Observe(UC_SEAT, S->Seat.Id, G[S->Winner[0]]->Actor());
            TestTrue(TEXT("winner seated: seat, ship frame, pose epoch 2"), Pose.movement == UC_SEATED && Pose.seat == S->Seat.Id && Pose.frame == S->Ship && Pose.pose_epoch == 2);
            TestEqual(TEXT("winner's own pose epoch"), G[S->Winner[0]]->PoseEpoch(), uint64(2));
            const UcGrantView Other = S->Observe(UC_SEAT, S->Seat.Id, G[1 - S->Winner[0]]->Actor());
            TestTrue(TEXT("loser still walking at pose epoch 1"), Other.movement == UC_WALKING && Other.pose_epoch == 1);
        }
        // The losing client's Garage shows the fleet ship as out in another session; the winner's does not.
        if (S->Winner[2] >= 0)
        {
            USCGarageSubsystem* Loser = USCGarageSubsystem::Get(S->W[1 - S->Winner[2]].Get());
            USCGarageSubsystem* Winner = USCGarageSubsystem::Get(S->W[S->Winner[2]].Get());
            Loser->RequestCatalog();
            Winner->RequestCatalog();
            const TArray<FSCGarageRow> LR = Loser->Rows(C2), WR = Winner->Rows(C2);
            if (!IsPrepared(C2))
                AddInfo(TEXT("UCGRANT_GATE the Garage rows skipped: CRUS_Starlifter_C2 has no prepared level in today's stamp format (prepare c2_hangar)"));
            else if (TestEqual(TEXT("the C2 row in both Garages"), LR.Num() + WR.Num(), 2))
            {
                TestTrue(TEXT("loser: out in another session, held by the winner"),
                         LR[0].Status == ESCGarageStatus::Unavailable && LR[0].HeldBy == G[S->Winner[2]]->Actor());
                TestEqual(TEXT("winner: not held elsewhere"), WR[0].HeldBy, uint64(0));
                S->Notes += FString::Printf(TEXT(" loser_row=\"%s\""), *LR[0].Error);
            }
        }
        // A dropped acknowledgement: the claim is retried with the same id and payload.
        Of(G[0])->DropNextAcks(1);
        const FSCGrantDone Done = S->Into(TEXT("door.A"));
        S->Out[TEXT("door.A")].Request = G[0]->Write(S->Door, SCGrants::DoorValue(true, false), Done);
    });
    Step(this, TEXT("the write with a dropped acknowledgement decided"), 10, [S] { return S->AllDone({TEXT("door.A")}); });
    Do([this, S] {
        UUCGrantSubsystem* A = S->G(0);
        if (!A) return;
        // One atomic fenced write (UC_SET): one request, its acknowledgement dropped once and retried.
        const FUCGrantRecord* Claim = A->FindRecord(S->Out[TEXT("door.A")].Request);
        if (!TestNotNull(TEXT("write record"), Claim)) return;


        TestTrue(TEXT("the write was granted"), S->Out[TEXT("door.A")].O.bGranted);
        TestEqual(TEXT("acknowledgement dropped once"), A->Counts().DroppedAcks, 1);
        TestEqual(TEXT("the retry returned the same admission"), A->Counts().RetriedSame, 1);
        TestEqual(TEXT("no retry with another admission"), A->Counts().RetriedDiffer, 0);
        TestEqual(TEXT("the write went twice"), Claim->Submits, 2);
        TestEqual(TEXT("one terminal for it (by request id)"), A->TerminalsOf(Claim->Id), 1);
        TestEqual(TEXT("one terminal for it"), Claim->Terminals, 1);
        UcGrantView Door = S->Observe(UC_DOOR, S->Door.Id);
        TestTrue(TEXT("one grant: the door's epoch moved once (0 -> 1), the value set"),
                 Door.epoch == 1 && Door.holder == 0 && Door.value == SCGrants::DoorValue(true, false));
        // An exact retry after the outcome (the caller lost it): the same admission and terminal, no second grant.
        UcGrantCommand C = UCSim::Record<UcGrantCommand>();
        C.operation = Claim->Operation;
        C.kind = Claim->Kind;
        C.resource = Claim->Resource;
        C.request_id = Claim->Id;
        C.epoch = Claim->Epoch;
        C.value = Claim->Value;
        UcGrantAdmission Again;
        uint32 Rc = UC_BUSY;
        for (int32 I = 0; I < 256 && Rc == UC_BUSY; ++I) Rc = SessionOf(A->GetGameInstance()->GetSubsystem<UUCSimSubsystem>())->GrantSubmit(C, Again);
        TestEqual(TEXT("retry admitted"), Rc, uint32(UC_OK));
        TestTrue(TEXT("retry: the original admission"), FMemory::Memcmp(&Again, &Claim->Admission, sizeof(Again)) == 0);
        const UcGrantView Replay = S->Observe(UC_DOOR, S->Door.Id, A->Actor(), Claim->Id);
        TestTrue(TEXT("retry: the original terminal"), Replay.terminal == Claim->Terminal && Replay.terminal_epoch == Claim->View.terminal_epoch &&
                                                          Replay.effective_tick == Claim->View.effective_tick);
        TestEqual(TEXT("retry: no second grant"), S->Observe(UC_DOOR, S->Door.Id).epoch, uint64(1));
        // The seat's handoff: the winner stands up (its walking samples queue behind the release under the seated epoch).
        const int32 W = S->Winner[0];
        if (W < 0) return;
        UUCGrantSubsystem* Win = S->G(W);
        Of(Win)->HoldQueue(true);
        S->Out[TEXT("release.W")].Request = Win->Release(S->Seat, S->Into(TEXT("release.W")));
        Of(Win)->QueuePoseSample(2, 222); // in flight with the seated epoch: denied once the release lands first
        Of(Win)->HoldQueue(false);
    });
    Step(this, TEXT("the seat released"), 10, [S] { return S->AllDone({TEXT("release.W")}); });
    Do([this, S] {
        const int32 W = S->Winner[0];
        if (W < 0) return;
        UUCGrantSubsystem* Win = S->G(W);
        UUCGrantSubsystem* Lose = S->G(1 - W);
        TestTrue(TEXT("release granted"), S->Out[TEXT("release.W")].O.bGranted);
        TestEqual(TEXT("walking again at pose epoch 3"), S->Out[TEXT("release.W")].O.PoseEpoch, uint64(3));
        S->Out[TEXT("claim.L")].Request = Lose->Claim(S->Seat, S->Into(TEXT("claim.L")));
        // A sample still queued under the seated epoch is dropped before it is sent.
        Of(Win)->HoldQueue(true);
        Of(Win)->QueuePoseSample(2, 444);
        Of(Win)->HoldQueue(false);
    });
    Step(this, TEXT("the loser took the seat"), 10, [S] { return S->AllDone({TEXT("claim.L")}); });
    Do([this, S] {
        const int32 W = S->Winner[0];
        if (W < 0) return;
        UUCGrantSubsystem* Win = S->G(W);
        TestTrue(TEXT("handoff: the other client's claim granted at epoch 3"), S->Out[TEXT("claim.L")].O.bGranted && S->Out[TEXT("claim.L")].O.Epoch == 3);
        // Old-epoch commands from the previous holder: a release, a renewal and a value under fence 1.
        S->Out[TEXT("old.release")].Request = Win->Submit(ESCGrantKind::Seat, S->Seat.Id, UC_RELEASE, 1, 0, S->Into(TEXT("old.release")));
        S->Out[TEXT("old.renew")].Request = Win->Submit(ESCGrantKind::Seat, S->Seat.Id, UC_RENEW, 1, 0, S->Into(TEXT("old.renew")));
        S->Out[TEXT("old.use")].Request = Win->Submit(ESCGrantKind::Seat, S->Seat.Id, UC_USE, 1, 5, S->Into(TEXT("old.use")));
        Of(Win)->QueuePoseSample(3, 333); // the current epoch: applied
    });
    Step(this, TEXT("old-epoch commands decided"), 10, [S] { return S->AllDone({TEXT("old.release"), TEXT("old.renew"), TEXT("old.use")}); });
    Wait(0.2); // the current-epoch sample lands
    Do([this, S] {
        const int32 W = S->Winner[0];
        if (W < 0) return;
        UUCGrantSubsystem* Win = S->G(W);
        UUCGrantSubsystem* Lose = S->G(1 - W);
        for (const TCHAR* N : {TEXT("old.release"), TEXT("old.renew"), TEXT("old.use")})
            TestFalse(FString::Printf(TEXT("%s after the handoff: denied"), N), S->Out[N].O.bGranted);
        const UcGrantView Seat = S->Observe(UC_SEAT, S->Seat.Id);
        TestTrue(TEXT("no effect: the new holder keeps the seat at epoch 3, value 0"), Seat.holder == Lose->Actor() && Seat.epoch == 3 && Seat.value == 0);
        TestEqual(TEXT("flight control moved with the seat"), S->Observe(UC_FLIGHT_CONTROL, S->Ship).holder, Lose->Actor());
        TestEqual(TEXT("a queued old-epoch sample dropped"), Win->Counts().StaleSamplesDropped, 1);
        TestEqual(TEXT("an in-flight old-epoch sample denied"), Win->Counts().StaleSamplesDenied, 1);
        const UcGrantView Pose = S->Observe(UC_SEAT, S->Seat.Id, Win->Actor());
        TestEqual(TEXT("only the current-epoch sample applied"), Pose.x_mm, int64(333));
        // Renewal: the new holder renews well before expiry (margin raised for the test), with its fence unchanged.
        S->SeatExpires = Seat.expires;
        S->Renewals0 = Lose->Counts().Renewals;
        IConsoleManager::Get().FindConsoleVariable(TEXT("uc.Grants.RenewMarginTicks"))->Set(598);
    });
    Step(this, TEXT("the held seat renewed twice"), 10, [S] {
        const UUCGrantSubsystem* L = S->Winner[0] >= 0 ? S->G(1 - S->Winner[0]) : nullptr;
        return !L || L->Counts().Renewals >= S->Renewals0 + 2;
    });
    Do([this, S] {
        IConsoleManager::Get().FindConsoleVariable(TEXT("uc.Grants.RenewMarginTicks"))->Set(300);
        if (S->Winner[0] < 0) return;
        UUCGrantSubsystem* Lose = S->G(1 - S->Winner[0]);
        const UcGrantView Seat = S->Observe(UC_SEAT, S->Seat.Id);
        TestTrue(TEXT("renewed: same holder and epoch, later expiry"), Seat.holder == Lose->Actor() && Seat.epoch == 3 && Seat.expires > S->SeatExpires);
        TestEqual(TEXT("no renewal denied"), Lose->Counts().RenewDenied, 0);
        // Everything goes back.
        for (int32 C = 0; C < 2; ++C)
            for (const FSCGrantKey& K : {S->Seat, S->Pad, S->Garage})
                if (S->G(C)->Holds(K)) S->G(C)->Release(K, S->Into(FString::Printf(TEXT("end.%d.%s.%016llx"), C, SCGrants::KindName(K.Kind), (unsigned long long)K.Id)));
    });
    // Totals only once every admitted request of both clients is decided (none queued or in flight).
    Step(this, TEXT("every request of both clients decided"), 10, [S] { return S->G(0) && S->G(1) && S->G(0)->Outstanding() == 0 && S->G(1)->Outstanding() == 0; });
    Do([this, S] {
        for (const FSCGrantKey& K : {S->Seat, S->Pad, S->Garage})
            TestEqual(FString::Printf(TEXT("%s released"), SCGrants::KindName(K.Kind)), S->Observe(uint32(K.Kind), K.Id).holder, uint64(0));
        int32 Duplicates = 0;
        for (int32 C = 0; C < 2; ++C) Duplicates += S->G(C) ? S->G(C)->Counts().DuplicateTerminals : 0;
        for (int32 C = 0; C < 2; ++C)
            if (const UUCGrantSubsystem* G = S->G(C))
                TestEqual(FString::Printf(TEXT("client %d: every admitted request decided once (granted + denied = admitted)"), C), G->Counts().Granted + G->Counts().Denied, G->Counts().Admitted);
        TestEqual(TEXT("no duplicate terminal anywhere"), Duplicates, 0);
        S->RaceLatencyMs.Sort();
        const UUCGrantSubsystem* A = S->G(0);
        const UUCGrantSubsystem* B = S->G(1);
        AddInfo(FString::Printf(TEXT("UCGRANT_GATE race requests=%d admitted=%d terminals=%d granted=%d denied=%d winners seat=%d pad=%d garage=%d latency_ms min=%.2f max=%.2f%s"),
                                S->Requests, S->Admitted, S->Terminals, S->Granted, S->Denied, S->Winner[0], S->Winner[1], S->Winner[2],
                                S->RaceLatencyMs.IsEmpty() ? 0.0 : S->RaceLatencyMs[0], S->RaceLatencyMs.IsEmpty() ? 0.0 : S->RaceLatencyMs.Last(), *S->Notes));
        for (const UUCGrantSubsystem* G : {A, B})
            if (G)
            {
                const auto& N = G->Counts();
                AddInfo(FString::Printf(TEXT("UCGRANT_GATE actor=%llu submitted=%d admitted=%d granted=%d denied=%d duplicate_terminals=%d dropped_acks=%d retried_same=%d renewals=%d stale_dropped=%d stale_denied=%d busy=%d full=%d"),
                                        (unsigned long long)G->Actor(), N.Submitted, N.Admitted, N.Granted, N.Denied, N.DuplicateTerminals, N.DroppedAcks,
                                        N.RetriedSame, N.Renewals, N.StaleSamplesDropped, N.StaleSamplesDenied, N.Busy, N.Full));
            }
        S->Observer.Reset();
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    // WP-F9 §9 (finding r5-11): the registrar lives for the process. After PIE: no attachment, no session, the workers
    // joined, and the original token still live (its destruction is the module shutdown's).
    Step(this, TEXT("PIE ended, registrar users zero, its token still live"), 60, [S] {
        return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 0 && UUCGrantSubsystem::RegistrarUsers() == 0 &&
               UUCGrantSubsystem::RegistrarToken() == S->Token && S->Token != 0;
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantPIEScenarioTest, "UnrealCitizen.Grants.PIE.Scenario", Flags)
bool FUCGrantPIEScenarioTest::RunTest(const FString&)
{
    // WP-F9 §2.2 (finding r4-12): the legacy fixture by switch keeps c2_hangar's ships on the shared arbiter, so the race
    // still has one shared pilot seat whether or not the record has a bundle.
    if (UUCSettings::Get()->ResolveScenario().IsEmpty() || !UUCSimSubsystem::LegacyFixture())
    {
        AddInfo(TEXT("UCGRANT_GATE scenario skipped: start the editor with -Scenario=c2_hangar -UCSessionMode=Legacy"));
        return true;
    }
    if (!IsPrepared(Golem))
    {
        AddInfo(TEXT("UCGRANT_GATE scenario skipped: DRAK_Golem has no prepared level in today's stamp format (prepare golem_showcase)"));
        return true;
    }
    const TSharedRef<FGate> S = MakeShared<FGate>();
    // The last case poisons one client's session: the failure surfaces as errors, as it must.
    AddExpectedError(TEXT("UCGRANT_SESSION_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    // WP-F9 §2.2: the grant failure closes the instance's one session: the sim subsystem fails closed with it.
    AddExpectedError(TEXT("UCSIM_FAIL_CLOSED"), EAutomationExpectedErrorFlags::Contains, 0);
    AddExpectedError(TEXT("GRANTS_UNAVAILABLE"), EAutomationExpectedErrorFlags::Contains, 0);
    // WP-F9 review r5 #8: the poisoned client's scenario (on its legacy session) fails with that session.
    AddExpectedError(TEXT("SCENARIO_FAILED"), EAutomationExpectedErrorFlags::Contains, 1);
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(2); });
    Step(this, TEXT("both clients' scenarios running"), 900, [S] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2) return false;
        for (int32 I = 0; I < 2; ++I)
        {
            const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(W[I]);
            const USCViewerSubsystem* V = USCViewerSubsystem::Get(W[I]);
            if (!Sc || Sc->GetState() != UUCScenarioSubsystem::EState::Running || !V || !V->GetFirstPerson() || !GrantsOf(W[I])) return false;
            S->W[I] = W[I];
        }
        return true;
    });
    Wait(5.0);
    // The seat race through the seat runtime: both first persons at the pilot seat's access point press E in one frame.
    Do([this, S] {
        S->Token = UUCGrantSubsystem::RegistrarToken();
        uint32 Code = 0;
        S->Observer = FUCSimSession::Create(UCSim::ToyConfig(UC_LIVE, S->Token, 99), Code);
        for (int32 I = 0; I < 2; ++I)
        {
            Of(GrantsOf(S->W[I].Get()))->SetPoseSamples(true);
            GEngine->Exec(S->W[I].Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
            GEngine->Exec(S->W[I].Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
        }
    });
    Wait(1.5);
    Do([this, S] {
        ASCFirstPersonCharacter* P[2] = {USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson(), USCViewerSubsystem::Get(S->W[1].Get())->GetFirstPerson()};
        const uint64 SeatA = P[0]->GetFocusedSeatId(), SeatB = P[1]->GetFocusedSeatId();
        TestTrue(TEXT("both focus the pilot seat, by the same persistent id"), SeatA != 0 && SeatA == SeatB);
        S->Seat = {ESCGrantKind::Seat, SeatA};
        P[0]->Interact();
        P[1]->Interact();
    });
    Step(this, TEXT("one first person seated, the other denied"), 60, [S] {
        int32 Held = 0, Denied = 0;
        for (int32 I = 0; I < 2; ++I)
        {
            const FSCSeatGrantState G = USCViewerSubsystem::Get(S->W[I].Get())->GetFirstPerson()->GetSeatGrant();
            Held += G.bHeld;
            Denied += G.Denials > 0;
        }
        return Held == 1 && Denied == 1;
    });
    Step(this, TEXT("the winner in the driver role"), 60, [S] {
        for (int32 I = 0; I < 2; ++I)
            if (USCViewerSubsystem::Get(S->W[I].Get())->GetFirstPerson()->GetOccupiedSeatRole() == ESCSeatRole::Driver) return (S->Winner[0] = I), true;
        return false;
    });
    Do([this, S] {
        const int32 W = S->Winner[0];
        ASCFirstPersonCharacter* Win = USCViewerSubsystem::Get(S->W[W].Get())->GetFirstPerson();
        ASCFirstPersonCharacter* Lose = USCViewerSubsystem::Get(S->W[1 - W].Get())->GetFirstPerson();
        const FSCSeatGrantState G = Win->GetSeatGrant();
        const UcGrantView V = S->Observe(UC_SEAT, S->Seat.Id);
        TestEqual(TEXT("the observer sees the winner hold the seat"), V.holder, GrantsOf(S->W[W].Get())->Actor());
        TestTrue(TEXT("the pilot's grant carries flight control"), G.FlightShip != 0 && G.FlightEpoch != 0 &&
                                                                     S->Observe(UC_FLIGHT_CONTROL, G.FlightShip).holder == V.holder);
        TestFalse(TEXT("the loser is walking"), Lose->IsSeatActive());
        const FString Prompt = Lose->BuildPrompt().Describe();
        TestTrue(FString::Printf(TEXT("the loser's prompt shows the seat taken (\"%s\")"), *Prompt), Prompt.Contains(TEXT("Seat occupied")));
        S->Notes += FString::Printf(TEXT(" seat_winner=%d pose_epoch=%llu flight_epoch=%llu loser_prompt=\"%s\""), W, (unsigned long long)G.PoseEpoch,
                                    (unsigned long long)G.FlightEpoch, *Prompt);
        Win->Interact(); // stand up: the release is granted before walking resumes
    });
    Step(this, TEXT("the winner walking again, the seat free"), 60, [S] {
        const ASCFirstPersonCharacter* Win = USCViewerSubsystem::Get(S->W[S->Winner[0]].Get())->GetFirstPerson();
        return !Win->IsSeatActive() && S->Observe(UC_SEAT, S->Seat.Id).holder == 0;
    });
    // Review r7 #3: from here every door motion and lift request or phase either client presents (the remote ones from the
    // arbiter's watch) is counted, with those called inside a lifecycle operation.
    Do([S] {
        S->DoorMotion = ASCVehicle::OnDoorMotion.AddLambda([S](ASCVehicle* V, int32, bool, ASCVehicle::EDoorMotion) {
            ++S->DoorCalls;
            if (const UUCSimSubsystem* Sim = V ? UUCSimSubsystem::Get(V) : nullptr; Sim && Sim->InLifecycleOperation()) ++S->DoorInside;
        });
        for (int32 C = 0; C < 2; ++C)
        {
            const TSharedPtr<FSCLift> L = S->C2Of(C)->Lifts.IsEmpty() ? nullptr : S->C2Of(C)->Lifts[0];
            if (!L) continue;
            const TWeakObjectPtr<UUCSimSubsystem> Sim = UUCSimSubsystem::Get(S->W[C].Get());
            auto Count = [S, Sim] {
                ++S->LiftCalls;
                if (Sim.IsValid() && Sim->InLifecycleOperation()) ++S->LiftInside;
            };
            const FDelegateHandle A = L->OnRequested.AddLambda([Count](int32, const FString&, FName) { Count(); });
            const FDelegateHandle B = L->OnRequestCleared.AddLambda([Count](int32) { Count(); });
            const FDelegateHandle Ph = L->OnPhase.AddLambda([Count](FName) { Count(); });
            S->Unsubscribe.Add([WeakL = TWeakPtr<FSCLift>(L), A, B, Ph] {
                if (const TSharedPtr<FSCLift> X = WeakL.Pin())
                {
                    X->OnRequested.Remove(A);
                    X->OnRequestCleared.Remove(B);
                    X->OnPhase.Remove(Ph);
                }
            });
        }
    });
    // A door race through Ship Link: both clients order the C2's rear ramp to the other state in one frame. One fenced
    // write wins; the other is denied, resolved again against the winner's value (which satisfies it) and presents it.
    Do([this, S] {
        ASCVehicle* Ship[2];
        int32 Ramp[2] = {INDEX_NONE, INDEX_NONE};
        for (int32 I = 0; I < 2; ++I)
        {
            Ship[I] = USCViewerSubsystem::Get(S->W[I].Get())->GetVehicle();
            for (int32 D = 0; Ship[I] && D < Ship[I]->Doors.Num(); ++D)
                if (Ship[I]->ShipDoorLabel(D).Contains(TEXT("Rear Ramp")) || Ship[I]->Doors[D].DisplayName.Contains(TEXT("Rear Ramp"))) Ramp[I] = D;
        }
        if (!TestTrue(TEXT("the rear ramp in both clients"), Ramp[0] != INDEX_NONE && Ramp[0] == Ramp[1])) return;
        S->Door = {ESCGrantKind::Door, SCGrants::DoorId(*Ship[0], Ramp[0])};
        TestEqual(TEXT("the ramp maps to one id in both clients"), SCGrants::DoorId(*Ship[1], Ramp[1]), S->Door.Id);
        S->Out.Add(TEXT("ramp.target")).O.Value = Ship[0]->IsDoorOpen(Ramp[0]) ? 0 : 1;
        S->Out[TEXT("ramp.target")].Request = uint64(Ramp[0]);
        S->Out[TEXT("ramp.target")].bDone = true;
        S->SeatExpires = S->Observe(UC_DOOR, S->Door.Id).epoch; // the epoch before the race
        S->Renewals0 = GrantsOf(S->W[0].Get())->Counts().RemoteDoors + GrantsOf(S->W[1].Get())->Counts().RemoteDoors;
        S->DeniedBefore = GrantsOf(S->W[0].Get())->Counts().Denied + GrantsOf(S->W[1].Get())->Counts().Denied;
        const ESCShipDoorAction Action = S->Out[TEXT("ramp.target")].O.Value ? ESCShipDoorAction::Open : ESCShipDoorAction::Close;
        for (int32 I = 0; I < 2; ++I)
        {
            const FString Name = FString::Printf(TEXT("ramp.%d"), I);
            S->Out.Add(Name);
            const FString Now = Ship[I]->OrderShipDoor(Ramp[I], Action, Ship[I]->ShipLinkPlayer(), {}, [S, Name](const FString& Result) {
                FGate::FOutcome& O = S->Out.FindOrAdd(Name);
                O.bDone = true;
                O.O.bGranted = Result.IsEmpty();
                S->Notes += FString::Printf(TEXT(" %s=\"%s\""), *Name, *Result);
            });
            TestTrue(FString::Printf(TEXT("client %d: the ramp order waits for its grant (\"%s\")"), I, *Now), Now.IsEmpty() && Ship[I]->IsDoorGrantPending(Ramp[I]));
        }
    });
    Step(this, TEXT("both ramp orders decided"), 10, [S] { return S->AllDone({TEXT("ramp.0"), TEXT("ramp.1")}); });
    Step(this, TEXT("both clients present the granted ramp state"), 60, [S] {
        const bool bOpen = S->Out[TEXT("ramp.target")].O.Value != 0;
        const int32 Ramp = int32(S->Out[TEXT("ramp.target")].Request);
        for (int32 I = 0; I < 2; ++I)
        {
            const ASCVehicle* Ship = USCViewerSubsystem::Get(S->W[I].Get())->GetVehicle();
            if (!Ship || Ship->IsDoorOpen(Ramp) != bOpen || Ship->IsDoorPlaying(Ramp)) return false;
        }
        return true;
    });
    Do([this, S] {
        const UcGrantView V = S->Observe(UC_DOOR, S->Door.Id);
        const bool bOpen = S->Out[TEXT("ramp.target")].O.Value != 0;
        // Exactly one write won the door: the epoch moved by one, and the other client's write was denied. That order was
        // then resolved against the winner's value, which satisfies it: both orders succeed, neither moved the door twice.
        TestEqual(TEXT("ramp: one atomic write (epoch + 1)"), V.epoch, S->SeatExpires + 1);
        TestEqual(TEXT("ramp: the granted value"), V.value, SCGrants::DoorValue(bOpen, false));
        const int32 Denied = GrantsOf(S->W[0].Get())->Counts().Denied + GrantsOf(S->W[1].Get())->Counts().Denied - S->DeniedBefore;
        TestTrue(FString::Printf(TEXT("ramp: the other write denied (%d denials)"), Denied), Denied >= 1);
        const int32 Wins = int32(S->Out[TEXT("ramp.0")].O.bGranted) + int32(S->Out[TEXT("ramp.1")].O.bGranted);
        TestEqual(TEXT("ramp: both orders satisfied (the loser by the winner's value)"), Wins, 2);
        const int32 Remote = GrantsOf(S->W[0].Get())->Counts().RemoteDoors + GrantsOf(S->W[1].Get())->Counts().RemoteDoors - S->Renewals0;
        S->Notes += FString::Printf(TEXT(" ramp_open=%d ramp_epoch=%llu ramp_denied=%d remote_doors=%d"), bOpen, (unsigned long long)V.epoch, Denied, Remote);
    });
    // Ship identity: the scenario's C2 is the fleet ship in both clients; client 1 spawns and removes an extra ship first and
    // its C2 changes owner and back: the C2's id, and the seat and door ids derived from it, do not change.
    Do([this, S] {
        ASCVehicle* Ship[2] = {USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle(), USCViewerSubsystem::Get(S->W[1].Get())->GetVehicle()};
        S->Ship = SCGrants::ShipId(*Ship[0]);
        TestEqual(TEXT("the C2's id is its fleet ship's"), S->Ship, SCGrants::FleetShipId(TEXT("you"), C2));
        TestEqual(TEXT("the same in both clients"), SCGrants::ShipId(*Ship[1]), S->Ship);
        S->Door = {ESCGrantKind::Door, SCGrants::DoorId(*Ship[1], 0)};
        // (At an explicit spot: the cargo-filled hangar has no free floor for the auto placement.)
        S->Out.FindOrAdd(TEXT("extra")).Request = uint64(USCViewerSubsystem::Get(S->W[1].Get())->SpawnVehicleInstance(Golem, FTransform(FVector(0, 6000, -5))));
        if (USCShipLinkSubsystem* Link = USCShipLinkSubsystem::Get(S->W[1].Get())) Link->SetOwner(0, TEXT("somebody-else"));
    });
    Step(this, TEXT("client 1's extra ship placed"), 300, [S] {
        for (const FSCVehicleInstanceInfo& I : USCViewerSubsystem::Get(S->W[1].Get())->GetVehicleInstances())
            if (I.Id == int32(S->Out[TEXT("extra")].Request)) return I.State == ESCVehicleInstanceState::Ready || I.State == ESCVehicleInstanceState::Failed;
        return false;
    });
    Do([this, S] {
        USCViewerSubsystem* V = USCViewerSubsystem::Get(S->W[1].Get());
        const int32 Extra = int32(S->Out[TEXT("extra")].Request);
        uint64 ExtraId = 0;
        bool bExtraLocal = false, bExtraShared = true, bExtraDoorPending = true;
        uint64 ExtraDoorEpoch = 1;
        for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
            if (I.Id == Extra && I.Actor.IsValid())
            {
                // Spawned ad hoc (no placer gave it an identity): local. Its resources never reach the shared arbiter, so
                // two clients with different spawn histories cannot meet on its keys.
                ASCVehicle* X = I.Actor.Get();
                ExtraId = SCGrants::ShipId(*X);
                bExtraLocal = SCGrants::IsLocal(*X);
                bExtraShared = SCGrants::For(X).IsShared();
                if (X->Doors.Num() > 0)
                {
                    X->OrderShipDoor(0, X->IsDoorOpen(0) ? ESCShipDoorAction::Close : ESCShipDoorAction::Open, X->ShipLinkPlayer());
                    bExtraDoorPending = X->IsDoorGrantPending(0);
                    ExtraDoorEpoch = S->Observe(UC_DOOR, SCGrants::DoorId(*X, 0)).epoch;
                }
                else bExtraDoorPending = false, ExtraDoorEpoch = 0;
            }
        TestTrue(TEXT("the ad hoc ship is local"), bExtraLocal);
        TestFalse(TEXT("its arbiter is the immediate one"), bExtraShared);
        TestTrue(TEXT("its door order is decided inside the call and never reaches the registrar"), !bExtraDoorPending && ExtraDoorEpoch == 0);
        TestFalse(TEXT("the scenario's C2 is not local"), SCGrants::IsLocal(*V->GetVehicle()));
        S->Notes += FString::Printf(TEXT(" extra_local=%d extra_shared=%d"), bExtraLocal, bExtraShared);
        V->DestroyVehicleInstance(Extra);
        if (USCShipLinkSubsystem* Link = USCShipLinkSubsystem::Get(S->W[1].Get())) Link->SetOwner(0, Link->GetPlayer());
        ASCVehicle* Ship = V->GetVehicle();
        TestEqual(TEXT("after a spawn, a removal and an owner change the C2 keeps its id"), SCGrants::ShipId(*Ship), S->Ship);
        TestEqual(TEXT("and its doors theirs"), SCGrants::DoorId(*Ship, 0), S->Door.Id);
        TestNotEqual(TEXT("the extra ship has its own id"), ExtraId, S->Ship);
        S->Notes += FString::Printf(TEXT(" ship_id=%016llx extra_id=%016llx"), (unsigned long long)S->Ship, (unsigned long long)ExtraId);
    });
    // The bay's occupant: a retrieval to the bay where the prepared C2 stands asks to store it first.
    Do([this, S] {
        const FSCGarageOrder O = USCGarageSubsystem::Get(S->W[0].Get())->Retrieve(Golem, ESCGaragePlacement::Bay, false);
        TestTrue(FString::Printf(TEXT("the prepared C2 on the bay is its occupant (refusal \"%s\", confirm %d, occupant %d)"), *O.Refusal, O.bConfirmStore, O.Occupant),
                 O.bConfirmStore && O.Occupant == 0);
        S->Notes += FString::Printf(TEXT(" occupant=%d confirm_store=%d"), O.Occupant, O.bConfirmStore);
    });
    // A lift race: both clients call the C2's lift to the top deck in one frame; one holds the lift, the other's call is
    // dropped and its lift follows the holder's target.
    Do([this, S] {
        for (int32 I = 0; I < 2; ++I)
        {
            ASCVehicle* Ship = USCViewerSubsystem::Get(S->W[I].Get())->GetVehicle();
            if (!TestTrue(TEXT("the C2 has its lift"), Ship && Ship->Lifts.Num() > 0)) return;
            S->Out.FindOrAdd(FString::Printf(TEXT("lift.%d"), I)).Request = Ship->LiftInput(0, [Ship] { return Ship->Lifts[0]->RequestStop(2, TEXT("test"), NAME_None); },
                                                                                            TEXT("test")) ? 1 : 0;
        }
    });
    Step(this, TEXT("one client holds the lift and both lifts go to the top deck"), 120, [S] {
        const uint64 Lift = SCGrants::LiftId(*USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle(), 0);
        const UcGrantView V = S->Observe(UC_LIFT, Lift);
        bool bBoth = true;
        for (int32 I = 0; I < 2; ++I)
        {
            const FSCLift& L = *USCViewerSubsystem::Get(S->W[I].Get())->GetVehicle()->Lifts[0];
            bBoth &= L.CurrentStop == 2 || L.TargetStop == 2;
        }
        FSCLiftIntent I;
        return bBoth && SCGrants::DecodeLift(V.value, I) && I.Final() == 2;
    });
    Do([this, S] {
        const uint64 Lift = SCGrants::LiftId(*USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle(), 0);
        TestEqual(TEXT("the lift maps to one id in both clients"), SCGrants::LiftId(*USCViewerSubsystem::Get(S->W[1].Get())->GetVehicle(), 0), Lift);
        const UcGrantView V = S->Observe(UC_LIFT, Lift);
        FSCLiftIntent I;
        TestTrue(TEXT("the lift's published state ends at the top deck"), SCGrants::DecodeLift(V.value, I) && I.Final() == 2);
        const int32 Remote = GrantsOf(S->W[0].Get())->Counts().RemoteLifts + GrantsOf(S->W[1].Get())->Counts().RemoteLifts;
        TestTrue(TEXT("the other client's lift followed the holder's state"), Remote >= 1);
        S->Notes += FString::Printf(TEXT(" lift_holder=%llu lift_epoch=%llu remote_lifts=%d"), (unsigned long long)V.holder, (unsigned long long)V.epoch, Remote);
    });
    Step(this, TEXT("both lifts idle and the lift grant released"), 120, [S] {
        const uint64 Lift = SCGrants::LiftId(*USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle(), 0);
        return USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle()->Lifts[0]->IsIdle() && USCViewerSubsystem::Get(S->W[1].Get())->GetVehicle()->Lifts[0]->IsIdle() &&
               S->Observe(UC_LIFT, Lift).holder == 0;
    });
    // ---- Round two of the review (out/review/n5b-terra-r2.md), on the real C2.
    // Doors 1: an order resolves against the registrar, not a stale presentation. Client 1's watch is paused (its ramp
    // shows what it last saw); client 0 closes the ramp; client 1's order to open it is not a no-op success from its stale
    // "open": it reads closed, writes open, and the epoch moves.
    auto Ramp = [S] { return int32(S->Out[TEXT("ramp.target")].Request); };
    auto Order = [S, Ramp](int32 C, ESCShipDoorAction Action, const TCHAR* Name) {
        ASCVehicle* Ship = S->C2Of(C);
        Ship->OrderShipDoor(Ramp(), Action, Ship->ShipLinkPlayer(), {}, S->Answer(Name));
    };
    auto Settled = [S, Ramp](int32 C) { return !S->C2Of(C)->IsDoorPlaying(Ramp()) && !S->C2Of(C)->IsDoorGrantPending(Ramp()); };
    Do([Order] { Order(0, ESCShipDoorAction::Open, TEXT("d.open")); });
    Step(this, TEXT("doors: the ramp open in both clients"), 60, [S, Ramp, Settled] {
        return S->AllDone({TEXT("d.open")}) && Settled(0) && Settled(1) && S->C2Of(0)->IsDoorOpen(Ramp()) && S->C2Of(1)->IsDoorOpen(Ramp());
    });
    Do([S, Order] {
        Of(S->G(1))->PauseWatch(true);
        Order(0, ESCShipDoorAction::Close, TEXT("d.close0"));
    });
    Step(this, TEXT("doors: client 0 closed the ramp"), 60, [S, Ramp, Settled] { return S->AllDone({TEXT("d.close0")}) && Settled(0) && !S->C2Of(0)->IsDoorOpen(Ramp()); });
    Do([this, S, Ramp, Order] {
        TestTrue(TEXT("doors: client 1's presentation is stale (still open)"), S->C2Of(1)->IsDoorOpen(Ramp()));
        S->EpochBefore = S->Observe(UC_DOOR, S->Door.Id).epoch;
        Order(1, ESCShipDoorAction::Open, TEXT("d.open1"));
    });
    Step(this, TEXT("doors: client 1's open decided"), 30, [S] { return S->AllDone({TEXT("d.open1")}); });
    Do([this, S] {
        const UcGrantView V = S->Observe(UC_DOOR, S->Door.Id);
        TestEqual(TEXT("doors: client 1's open succeeded"), S->Said.FindRef(TEXT("d.open1")), FString());
        TestTrue(TEXT("doors: it wrote (epoch + 1, value open): no no-op success from the stale presentation"),
                 V.epoch == S->EpochBefore + 1 && V.value == SCGrants::DoorValue(true, false));
        S->Notes += FString::Printf(TEXT(" stale_noop_epoch=%llu->%llu"), (unsigned long long)S->EpochBefore, (unsigned long long)V.epoch);
    });
    // Doors 2: a write keeps the registrar's other bit. Client 0 closes and locks the ramp; client 1 (watch still paused,
    // showing it open and unlocked) plays it open under its fence: the target keeps the lock the registrar holds.
    Do([Order] { Order(0, ESCShipDoorAction::Close, TEXT("d.close2")); });
    Step(this, TEXT("doors: client 0 closed the ramp again"), 60, [S, Settled] { return S->AllDone({TEXT("d.close2")}) && Settled(0); });
    Do([Order] { Order(0, ESCShipDoorAction::Lock, TEXT("d.lock")); });
    Step(this, TEXT("doors: client 0 locked the ramp"), 30, [S] { return S->AllDone({TEXT("d.lock")}); });
    Do([this, S, Ramp] {
        TestTrue(TEXT("doors: the registrar holds closed and locked"), S->Observe(UC_DOOR, S->Door.Id).value == SCGrants::DoorValue(false, true));
        TestTrue(TEXT("doors: client 1 still shows it unlocked"), !S->C2Of(1)->IsDoorLocked(Ramp()));
        S->EpochBefore = S->Observe(UC_DOOR, S->Door.Id).epoch;
        S->C2Of(1)->FencedDoorPlay(Ramp(), true, NAME_None, false, 0.f, S->Answer(TEXT("d.play1")));
    });
    Step(this, TEXT("doors: client 1's fenced play decided"), 30, [S] { return S->AllDone({TEXT("d.play1")}); });
    Do([this, S, Ramp, Order] {
        const UcGrantView V = S->Observe(UC_DOOR, S->Door.Id);
        bool bOpen = false, bLocked = false;
        SCGrants::DecodeDoor(V.value, bOpen, bLocked);
        TestTrue(TEXT("doors: the play wrote open and kept the registrar's lock"), V.epoch == S->EpochBefore + 1 && bOpen && bLocked);
        S->Notes += FString::Printf(TEXT(" kept_lock=%d"), bLocked);
        Of(S->G(1))->PauseWatch(false);
        Order(0, ESCShipDoorAction::Unlock, TEXT("d.unlock"));
    });
    Step(this, TEXT("doors: unlocked"), 30, [S] { return S->AllDone({TEXT("d.unlock")}); });
    Do([Order] { Order(0, ESCShipDoorAction::Close, TEXT("d.close3")); });
    Step(this, TEXT("doors: the ramp closed and unlocked in both clients"), 60, [S, Ramp, Settled] {
        return S->AllDone({TEXT("d.close3")}) && Settled(0) && Settled(1) && !S->C2Of(0)->IsDoorOpen(Ramp()) && !S->C2Of(1)->IsDoorOpen(Ramp()) &&
               !S->C2Of(1)->IsDoorLocked(Ramp());
    });
    // Doors 3: the correction race. With the ramp open, client 0's close is granted but refused when it comes to move (a
    // local access check: cargo reported in the doorway after the order was queued), so it corrects the registrar to what
    // its door shows. Before that correction is submitted, client 1's open lands. The correction is conditional on client
    // 0's write's terminal epoch: it is denied, client 1's value stands, and client 0 presents it.
    Do([Order] { Order(0, ESCShipDoorAction::Open, TEXT("d.open3")); });
    Step(this, TEXT("doors: the ramp open in both clients again"), 60, [S, Ramp, Settled] {
        return S->AllDone({TEXT("d.open3")}) && Settled(0) && Settled(1) && S->C2Of(0)->IsDoorOpen(Ramp()) && S->C2Of(1)->IsDoorOpen(Ramp());
    });
    Do([S, Ramp] {
        S->CorrectionsDeniedBefore = S->C2Of(0)->DoorCorrectionsDenied;
        ASCVehicle::DoorCorrectionTestHook = [S](TFunction<void()> Submit) { S->HeldCorrection = MoveTemp(Submit); };
        ASCVehicle* Ship = S->C2Of(0);
        Ship->OrderShipDoor(Ramp(), ESCShipDoorAction::Close, Ship->ShipLinkPlayer(), {}, S->Answer(TEXT("d.fix0")));
        // Queued (and its head check passed); from now on client 0's ship reports cargo in the ramp's doorway.
        const TWeakObjectPtr<ASCVehicle> Blocked(Ship);
        const int32 Door = Ramp();
        ASCVehicle::AddDoorUseQuery(TEXT("n5b_review"), [Blocked, Door](const ASCVehicle& V, int32 D) {
            return &V == Blocked.Get() && D == Door ? FString(TEXT("Cargo in the doorway (test)")) : FString();
        });
    });
    Step(this, TEXT("doors: client 0's write granted, its correction held"), 30, [S] { return bool(S->HeldCorrection); });
    Do([this, S, Order] {
        TestTrue(TEXT("doors: client 0's write stands for now (closed)"), S->Observe(UC_DOOR, S->Door.Id).value == SCGrants::DoorValue(false, false));
        S->EpochBefore = S->Observe(UC_DOOR, S->Door.Id).epoch;
        Order(1, ESCShipDoorAction::Open, TEXT("d.open1b"));
    });
    Step(this, TEXT("doors: client 1's later open decided"), 30, [S] { return S->AllDone({TEXT("d.open1b")}); });
    Do([this, S] {
        TestTrue(TEXT("doors: client 1's open written after it"), S->Observe(UC_DOOR, S->Door.Id).epoch == S->EpochBefore + 1);
        TFunction<void()> Submit = MoveTemp(S->HeldCorrection);
        ASCVehicle::DoorCorrectionTestHook = nullptr;
        Submit();
    });
    Step(this, TEXT("doors: client 0's order (and its correction) decided"), 30, [S] { return S->AllDone({TEXT("d.fix0")}); });
    Do([] { ASCVehicle::RemoveDoorUseQuery(TEXT("n5b_review")); });
    Step(this, TEXT("doors: client 0 presents client 1's value"), 30, [S, Ramp, Settled] {
        return Settled(0) && S->C2Of(0)->IsDoorOpen(Ramp()) && !S->C2Of(0)->IsDoorLocked(Ramp());
    });
    Do([this, S] {
        const UcGrantView V = S->Observe(UC_DOOR, S->Door.Id);
        TestEqual(TEXT("doors: its correction was denied"), S->C2Of(0)->DoorCorrectionsDenied - S->CorrectionsDeniedBefore, 1);
        TestTrue(TEXT("doors: client 1's value stands (open, unlocked), nothing after it"),
                 V.value == SCGrants::DoorValue(true, false) && V.epoch == S->EpochBefore + 1);
        S->Notes += FString::Printf(TEXT(" correction_denied=%d fix0=\"%s\" door_epoch=%llu"), S->C2Of(0)->DoorCorrectionsDenied - S->CorrectionsDeniedBefore,
                                    *S->Said.FindRef(TEXT("d.fix0")), (unsigned long long)V.epoch);
    });
    // Doors 4 (round four, 1): a lock order refused at grant time changes nothing. Client 0 closes the ramp and orders it
    // locked; before the grant arrives its owner changes, so the lock is refused ("Owner access required"). The lock was
    // checked before it changed, and the registrar is put back to the prior lock under the write's fence.
    Do([Order] { Order(0, ESCShipDoorAction::Close, TEXT("d.close4")); });
    Step(this, TEXT("doors: the ramp closed for the lock case"), 60, [S, Ramp, Settled] { return S->AllDone({TEXT("d.close4")}) && Settled(0) && !S->C2Of(0)->IsDoorOpen(Ramp()); });
    Do([S, Ramp] {
        S->EpochBefore = S->Observe(UC_DOOR, S->Door.Id).epoch;
        S->CorrectionsDeniedBefore = S->C2Of(0)->DoorCorrections;
        ASCVehicle* Ship = S->C2Of(0);
        Ship->OrderShipDoor(Ramp(), ESCShipDoorAction::Lock, Ship->ShipLinkPlayer(), {}, S->Answer(TEXT("d.lock4")));
        if (USCShipLinkSubsystem* Link = USCShipLinkSubsystem::Get(S->W[0].Get())) Link->SetOwner(0, TEXT("somebody-else"));
    });
    Step(this, TEXT("doors: the lock order decided"), 30, [S] { return S->AllDone({TEXT("d.lock4")}); });
    Do([this, S, Ramp] {
        if (USCShipLinkSubsystem* Link = USCShipLinkSubsystem::Get(S->W[0].Get())) Link->SetOwner(0, Link->GetPlayer());
        const UcGrantView V = S->Observe(UC_DOOR, S->Door.Id);
        TestEqual(TEXT("doors: the lock is refused at grant time"), S->Said.FindRef(TEXT("d.lock4")), FString(TEXT("Owner access required")));
        TestFalse(TEXT("doors: client 0's door never locked"), S->C2Of(0)->IsDoorLocked(Ramp()));
        TestTrue(TEXT("doors: the registrar is back to the prior lock (closed, unlocked): the write and its correction"),
                 V.value == SCGrants::DoorValue(false, false) && V.epoch == S->EpochBefore + 2);
        TestEqual(TEXT("doors: one correction"), S->C2Of(0)->DoorCorrections - S->CorrectionsDeniedBefore, 1);
        S->Notes += FString::Printf(TEXT(" lock_refused=\"%s\" lock_value=%lld lock_epoch=%llu->%llu"), *S->Said.FindRef(TEXT("d.lock4")), (long long)V.value,
                                    (unsigned long long)S->EpochBefore, (unsigned long long)V.epoch);
    });
    // Doors 5 (round four, 2): the owner's cargo open of a locked door is a two-bit transition in the registrar (open and
    // unlocked), seen by the other client; the relock afterwards is the door's own lock order. Cargo is reported in the
    // doorway meanwhile, so the relock waits until it is gone.
    Do([Order] { Order(0, ESCShipDoorAction::Lock, TEXT("d.lock5")); });
    Step(this, TEXT("doors: the ramp locked for the cargo case"), 30, [S] {
        return S->AllDone({TEXT("d.lock5")}) && S->Observe(UC_DOOR, S->Door.Id).value == SCGrants::DoorValue(false, true);
    });
    Do([S, Ramp] {
        const TWeakObjectPtr<ASCVehicle> Busy(S->C2Of(0));
        const int32 Door = Ramp();
        ASCVehicle::AddDoorUseQuery(TEXT("n5b_cargo"), [Busy, Door](const ASCVehicle& V, int32 D) {
            return &V == Busy.Get() && D == Door ? FString(TEXT("Cargo moving (test)")) : FString();
        });
        ASCVehicle* Ship = S->C2Of(0);
        Ship->FencedDoorPlay(Ramp(), true, Ship->ShipLinkPlayer(), true, 0.f, S->Answer(TEXT("d.cargo")));
    });
    Step(this, TEXT("doors: the cargo open decided"), 30, [S] { return S->AllDone({TEXT("d.cargo")}); });
    Do([this, S, Ramp] {
        const UcGrantView V = S->Observe(UC_DOOR, S->Door.Id);
        TestEqual(TEXT("doors: the cargo open succeeded"), S->Said.FindRef(TEXT("d.cargo")), FString());
        TestEqual(TEXT("doors: the registrar holds open and unlocked during the cargo access"), V.value, SCGrants::DoorValue(true, false));
        TestTrue(TEXT("doors: client 0 arms the relock"), S->C2Of(0)->HasCargoRelock(Ramp()));
        S->Notes += FString::Printf(TEXT(" cargo_value=%lld"), (long long)V.value);
    });
    Step(this, TEXT("doors: client 1 presents the cargo access (open, unlocked)"), 10, [S, Ramp] {
        return S->C2Of(1)->IsDoorOpen(Ramp()) && !S->C2Of(1)->IsDoorLocked(Ramp());
    });
    Do([] { ASCVehicle::RemoveDoorUseQuery(TEXT("n5b_cargo")); });
    Step(this, TEXT("doors: relocked after the cargo (registrar and client 1: closed, locked)"), 60, [S, Ramp] {
        return S->Observe(UC_DOOR, S->Door.Id).value == SCGrants::DoorValue(false, true) && !S->C2Of(1)->IsDoorOpen(Ramp()) &&
               S->C2Of(1)->IsDoorLocked(Ramp()) && !S->C2Of(0)->HasCargoRelock(Ramp());
    });
    Do([Order] { Order(0, ESCShipDoorAction::Unlock, TEXT("d.unlock5")); });
    Step(this, TEXT("doors: unlocked again"), 30, [S] { return S->AllDone({TEXT("d.unlock5")}); });
    Do([S] { S->Notes += TEXT(" cargo_relocked=1"); });
    // Lifts 1: queued stops and a denial. Client 0 calls the lift down to stop 0 and, once it holds the lift, queues stop 1
    // as well; client 1 presses meanwhile and is denied (its input dropped). Every transition the holder makes is
    // published; both lifts end at the same stop.
    auto LiftKey = [S] { return SCGrants::LiftId(*S->C2Of(0), 0); };
    auto LiftIdle = [S, LiftKey] { return S->Lift(0).IsIdle() && S->Lift(1).IsIdle() && S->Observe(UC_LIFT, LiftKey()).holder == 0; };
    Do([S] {
        S->Renewals0 = S->C2Of(0)->LiftPublishes;
        ASCVehicle* Ship = S->C2Of(0);
        Ship->LiftInput(0, [Ship] { return Ship->Lifts[0]->RequestStop(0, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 0 holds the lift"), 30, [S, LiftKey] { return S->Observe(UC_LIFT, LiftKey()).holder == S->G(0)->Actor(); });
    Do([S] {
        ASCVehicle* Ship = S->C2Of(0);
        Ship->LiftInput(0, [Ship] { return Ship->Lifts[0]->RequestStop(1, TEXT("test"), NAME_None); }, TEXT("test"));
        ASCVehicle* Other = S->C2Of(1);
        Other->LiftInput(0, [Other] { return Other->Lifts[0]->RequestStop(2, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 1's press denied"), 30, [S] { return !S->C2Of(1)->LiftGrantOf(0); });
    Step(this, TEXT("lifts: both lifts idle at one stop, the grant released"), 180, [S, LiftIdle] { return LiftIdle() && S->Lift(0).CurrentStop == S->Lift(1).CurrentStop; });
    Do([this, S, LiftKey] {
        FSCLiftIntent I;
        SCGrants::DecodeLift(S->Observe(UC_LIFT, LiftKey()).value, I);
        const int32 Published = S->C2Of(0)->LiftPublishes - S->Renewals0;
        TestTrue(FString::Printf(TEXT("lifts: the holder published each transition (%d)"), Published), Published >= 3);
        TestEqual(TEXT("lifts: both end where the holder's last state says"), S->Lift(1).CurrentStop, I.At);
        TestTrue(TEXT("lifts: at one of the two requested stops"), I.At == 0 || I.At == 1);
        S->Notes += FString::Printf(TEXT(" lift_queue_end=%d lift_publishes=%d"), I.At, Published);
    });
    // Lifts 2: a blocked follower recovers. Client 1's watch is paused while client 0 takes the lift to another stop and
    // releases it; client 1 then reconciles once (its stop requested by the recovery) and that leg is cancelled at once, as
    // a blocked leg is. The next watches send it to the authoritative final stop again.
    Do([S] {
        Of(S->G(1))->PauseWatch(true);
        S->LiftStop[0] = S->Lift(0).CurrentStop == 2 ? 1 : 2;
        S->LiftStop[1] = S->Lift(1).CurrentStop;
        ASCVehicle* Ship = S->C2Of(0);
        const int32 To = S->LiftStop[0];
        Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 0 at the new stop, released"), 180, [S, LiftKey] {
        return S->Lift(0).IsIdle() && S->Lift(0).CurrentStop == S->LiftStop[0] && S->Observe(UC_LIFT, LiftKey()).holder == 0;
    });
    Do([this, S, LiftKey] {
        TestEqual(TEXT("lifts: client 1 has not followed (watch paused)"), S->Lift(1).CurrentStop, S->LiftStop[1]);
        S->DeniedBefore = S->C2Of(1)->LiftRecoveries;
        S->C2Of(1)->ReconcileLift(0, S->View(UC_LIFT, LiftKey()));
        S->Lift(1).CancelStop(S->LiftStop[0]); // the leg is blocked: its stop cancelled, the lift idle where it is
        Of(S->G(1))->PauseWatch(false);
    });
    Step(this, TEXT("lifts: the blocked follower reached the final stop"), 120, [S] { return S->Lift(1).IsIdle() && S->Lift(1).CurrentStop == S->LiftStop[0]; });
    Do([this, S] {
        const int32 Recoveries = S->C2Of(1)->LiftRecoveries - S->DeniedBefore;
        TestTrue(FString::Printf(TEXT("lifts: sent again after the block (%d recoveries)"), Recoveries), Recoveries >= 2);
        S->Notes += FString::Printf(TEXT(" lift_recoveries=%d"), Recoveries);
    });
    // Lifts 2b (round four, 6): a stationary close with the follower one leg behind. Client 1's watch is paused while client
    // 0 takes the lift to the other deck and then closes its doors there (a stationary transition). Client 1 then follows:
    // it travels, its own arrival opens its doors, and the next watches close them to the published state.
    Do([S] {
        Of(S->G(1))->PauseWatch(true);
        S->LiftStop[0] = S->Lift(0).CurrentStop == 2 ? 1 : 2;
        ASCVehicle* Ship = S->C2Of(0);
        const int32 To = S->LiftStop[0];
        Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 0 arrived, released"), 120, [S, LiftKey] {
        return S->Lift(0).IsIdle() && S->Lift(0).CurrentStop == S->LiftStop[0] && S->Observe(UC_LIFT, LiftKey()).holder == 0;
    });
    Do([S] {
        ASCVehicle* Ship = S->C2Of(0);
        Ship->LiftInput(0, [Ship] { return Ship->Lifts[0]->CloseDoors(); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 0's doors closed and published, released"), 60, [S, LiftKey] {
        FSCLiftIntent I;
        const UcGrantView V = S->Observe(UC_LIFT, LiftKey());
        return S->Lift(0).IsIdle() && S->Lift(0).State != ESCLiftState::Open && V.holder == 0 && SCGrants::DecodeLift(V.value, I) && !I.bDoorsOpen &&
               I.At == S->LiftStop[0];
    });
    Do([S] {
        S->DeniedBefore = S->C2Of(1)->LiftDoorFollows;
        Of(S->G(1))->PauseWatch(false);
    });
    Step(this, TEXT("lifts: the follower arrived one leg behind, its doors closed"), 120, [S] {
        const FSCLift& L = S->Lift(1);
        return L.CurrentStop == S->LiftStop[0] && L.TargetStop == INDEX_NONE && L.Queue.IsEmpty() && L.State != ESCLiftState::Open &&
               L.State != ESCLiftState::Opening && L.State != ESCLiftState::Moving && S->C2Of(1)->LiftDoorFollows > S->DeniedBefore;
    });
    Do([this, S] {
        const FSCLift& L = S->Lift(1);
        const bool bGate = !L.Gate.IsEmpty() && S->C2Of(1)->IsRigOpen(L.Gate[0].Rig.Get());
        TestFalse(TEXT("lifts: the follower's gate is closed, as published"), bGate);
        S->Notes += FString::Printf(TEXT(" follower_doors_follow=%d follower_gate_open=%d"), S->C2Of(1)->LiftDoorFollows - S->DeniedBefore, bGate);
    });
    // Lifts 2c (round four, 10): the lift is not settled while its release is undecided. Client 0 takes the lift and its
    // latch stalls: the carriage arrives and goes idle, its release is sent, and its outcome is not read. Not settled
    // (what /wait lift_idle waits for) until the release is decided.
    Do([S] {
        ASCVehicle* Ship = S->C2Of(0);
        const int32 To = S->Lift(0).CurrentStop == 2 ? 1 : 2;
        Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 0 holds the lift and moves (settle case)"), 60, [S, LiftKey] {
        return S->Observe(UC_LIFT, LiftKey()).holder == S->G(0)->Actor() && S->Lift(0).State == ESCLiftState::Moving;
    });
    Do([S] { Of(S->G(0))->PauseLatch(true); });
    Step(this, TEXT("lifts: the carriage idle, its release undecided"), 60, [S] { return S->Lift(0).IsIdle() && !S->C2Of(0)->LiftGrantOf(0); });
    Wait(1.0);
    Do([this, S] {
        TestTrue(TEXT("lifts: idle"), S->Lift(0).IsIdle());
        TestFalse(TEXT("lifts: not settled while the release is undecided"), S->C2Of(0)->IsLiftSettled(0));
        Of(S->G(0))->PauseLatch(false);
    });
    Step(this, TEXT("lifts: settled once the release is decided"), 10, [S] { return S->C2Of(0)->IsLiftSettled(0); });
    Do([S, LiftKey] { S->Notes += FString::Printf(TEXT(" settled_after_release=1 lift_holder_after=%llu"), (unsigned long long)S->Observe(UC_LIFT, LiftKey()).holder); });
    // Lifts 3: the holder lost while its carriage moves. Client 0 takes the lift between the decks (no hatch on the way) and
    // stalls (its queue and latch held: no renewal, no release). While it believes it still holds the lift, it keeps it
    // moving. Its lease expires; client 1 takes the lift. Client 0 resumes with its carriage moving: its control ends, its
    // queued lift values are dropped, it sends no shared write, and it follows client 1's state. Both end at client 1's
    // stop with the same gate state.
    auto Other = [](int32 Stop) { return Stop == 2 ? 1 : 2; };
    Do([S, Other] {
        S->LiftStop[0] = Other(S->Lift(0).CurrentStop);
        ASCVehicle* Ship = S->C2Of(0);
        const int32 To = S->LiftStop[0];
        Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 0 holds the lift and its carriage moves"), 60, [S, LiftKey] {
        return S->Observe(UC_LIFT, LiftKey()).holder == S->G(0)->Actor() && S->Lift(0).State == ESCLiftState::Moving;
    });
    Do([S] {
        Of(S->G(0))->HoldQueue(true);
        Of(S->G(0))->PauseLatch(true);
        S->EpochBefore = S->G(0)->LastRequestId(); // client 0's writes from here on are counted
    });
    // Client 0 keeps its carriage moving between the decks while it believes it holds the lift (its cache says so).
    auto KeepMoving = [S, Other] {
        FSCLift& L = S->Lift(0);
        ASCVehicle* Ship = S->C2Of(0);
        if (L.State != ESCLiftState::Moving && L.TargetStop == INDEX_NONE && L.Queue.IsEmpty() && Ship->LiftGrantOf(0))
        {
            const int32 To = Other(L.CurrentStop);
            Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
        }
    };
    Step(this, TEXT("lifts: client 0's lease expired"), 30, [S, LiftKey, KeepMoving] {
        KeepMoving();
        return S->Observe(UC_LIFT, LiftKey()).holder == 0;
    });
    Do([S] {
        S->LiftStop[1] = S->Lift(1).CurrentStop == 1 ? 2 : 1;
        ASCVehicle* Ship = S->C2Of(1);
        const int32 To = S->LiftStop[1];
        Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("lifts: client 1 holds the lift, client 0's carriage moving"), 60, [S, LiftKey, KeepMoving] {
        KeepMoving();
        return S->Observe(UC_LIFT, LiftKey()).holder == S->G(1)->Actor() && S->Lift(0).State == ESCLiftState::Moving;
    });
    Do([this, S] {
        S->Renewals0 = S->C2Of(0)->LiftLossesWhileMoving;
        TestTrue(TEXT("lifts: client 0's carriage is moving when it resumes"), S->Lift(0).State == ESCLiftState::Moving);
        Of(S->G(0))->PauseLatch(false); // its next latch finds the lease gone (its queue still held: nothing goes out yet)
    });
    Step(this, TEXT("lifts: client 0's control ended while moving"), 10, [S] { return !S->C2Of(0)->LiftGrantOf(0); });
    Do([this, S] {
        TestEqual(TEXT("lifts: it ended while the carriage moved"), S->C2Of(0)->LiftLossesWhileMoving - S->Renewals0, 1);
        Of(S->G(0))->HoldQueue(false);
    });
    Step(this, TEXT("lifts: both at client 1's stop, released"), 180, [S, LiftIdle] {
        return LiftIdle() && S->Lift(0).CurrentStop == S->LiftStop[1] && S->Lift(1).CurrentStop == S->LiftStop[1];
    });
    // Both carriages present the same doors.
    Wait(2.0);
    Do([this, S] {
        const FSCLift& A = S->Lift(0);
        const FSCLift& B = S->Lift(1);
        const bool bGateA = !A.Gate.IsEmpty() && S->C2Of(0)->IsRigOpen(A.Gate[0].Rig.Get());
        const bool bGateB = !B.Gate.IsEmpty() && S->C2Of(1)->IsRigOpen(B.Gate[0].Rig.Get());
        TestEqual(TEXT("lifts: the same stop"), A.CurrentStop, B.CurrentStop);
        TestEqual(TEXT("lifts: the same door state at it"), int32(A.DoorState(A.CurrentStop)), int32(B.DoorState(B.CurrentStop)));
        TestEqual(TEXT("lifts: the same gate (open or closed)"), bGateA, bGateB);
        const int32 Writes = S->G(0)->CountWritesAfter(S->EpochBefore, true);
        TestEqual(TEXT("lifts: no shared write of client 0 took effect after its stall (its queued values dropped on loss)"), Writes, 0);
        TestFalse(TEXT("lifts: client 0's control ended"), S->C2Of(0)->LiftGrantOf(0) != nullptr);
        S->Notes += FString::Printf(TEXT(" lift_loss_end=%d,%d lift_loss_moving=1 gate=%d,%d old_writes=%d"), A.CurrentStop, B.CurrentStop, bGateA, bGateB,
                                    Writes);
    });
    // Seats: a live change waits for the release. Client 0's first person sits in the pilot seat; with its queue held it is
    // re-explored on the same ship twice (live vehicle changes): it stays seated while its release cannot go, and stands
    // up only once the registrar shows the seat free.
    Do([S] {
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
    });
    Wait(1.5);
    Do([S] { USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->Interact(); });
    Step(this, TEXT("seats: client 0 seated"), 60, [S] {
        return USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->GetOccupiedSeatRole() == ESCSeatRole::Driver;
    });
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        Of(S->G(0))->HoldQueue(true);
        P->Explore(S->C2Of(0)); // the live change: the runtime stops, under a held seat
        TestTrue(TEXT("seats: still seated while the release is pending"), P->IsSeatActive() && P->GetSeatGrant().bHeld);
        TestEqual(TEXT("seats: the registrar still shows it seated"), S->Observe(UC_SEAT, S->Seat.Id).holder, S->G(0)->Actor());
    });
    Wait(1.0);
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        TestTrue(TEXT("seats: a second later, still seated (the release cannot go)"), P->IsSeatActive());
        P->Explore(S->C2Of(0)); // a second live change while the release is pending: the same wait goes on
        TestTrue(TEXT("seats: after a second exploration, still seated"), P->IsSeatActive() && P->GetSeatGrant().bHeld);
    });
    Wait(1.0);
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        TestTrue(TEXT("seats: still seated a second after the second exploration"), P->IsSeatActive());
        TestEqual(TEXT("seats: the registrar still shows it seated"), S->Observe(UC_SEAT, S->Seat.Id).holder, S->G(0)->Actor());
        Of(S->G(0))->HoldQueue(false);
    });
    Step(this, TEXT("seats: standing again"), 30, [S] { return !USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->IsSeatActive(); });
    Do([this, S] {
        TestEqual(TEXT("seats: walking only after the registrar freed the seat"), S->Observe(UC_SEAT, S->Seat.Id).holder, uint64(0));
        TestTrue(TEXT("seats: the authoritative pose is walking"), S->Observe(UC_SEAT, S->Seat.Id, S->G(0)->Actor()).movement == UC_WALKING);
        S->Notes += TEXT(" seat_live_change=released_first explore_twice=1");
    });
    // Seats (round four, 4): a stalled release, in this order: expiry, the walking baseline, re-entry into the same seat,
    // then the old release's delayed completion. Client 0 sits; its queue is held and it is re-explored, so its release
    // cannot go. The lease expires and the registrar shows it walking: it stands up on that baseline, and the old release
    // is retired. It sits again in the same seat; the queue then resumes. The old release never acts on the new claim.
    Do([S] {
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
    });
    Wait(1.5);
    Do([S] { USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->Interact(); });
    Step(this, TEXT("stalled: client 0 seated"), 60, [S] {
        return USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->GetOccupiedSeatRole() == ESCSeatRole::Driver;
    });
    Do([S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        S->Renewals0 = P->GetSeatGrant().ReleaseBaselines;
        Of(S->G(0))->HoldQueue(true);
        P->Explore(S->C2Of(0)); // its release is queued and cannot go
    });
    Step(this, TEXT("stalled: the seat's lease expired"), 30, [S] { return S->Observe(UC_SEAT, S->Seat.Id).holder == 0; });
    Step(this, TEXT("stalled: standing on the walking baseline"), 15, [S] { return !USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->IsSeatActive(); });
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        TestEqual(TEXT("stalled: one walking baseline accepted"), P->GetSeatGrant().ReleaseBaselines - S->Renewals0, 1);
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
    });
    Wait(1.5);
    Do([S] { USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->Interact(); }); // the same seat again, queue still held
    Wait(1.0);
    Do([S] { Of(S->G(0))->HoldQueue(false); }); // the delayed completion: whatever the old release left goes now
    Step(this, TEXT("stalled: client 0 seated again"), 60, [S] {
        return USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->GetOccupiedSeatRole() == ESCSeatRole::Driver;
    });
    Wait(3.0);
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        TestTrue(TEXT("stalled: still seated 3 s after the queue resumed"), P->IsSeatActive() && P->GetSeatGrant().bHeld);
        TestEqual(TEXT("stalled: the registrar shows the new claim held"), S->Observe(UC_SEAT, S->Seat.Id).holder, S->G(0)->Actor());
        S->Notes += FString::Printf(TEXT(" stalled_reentry_held=%d"), S->Observe(UC_SEAT, S->Seat.Id).holder == S->G(0)->Actor());
        P->Interact(); // stand up normally
    });
    Step(this, TEXT("stalled: walking again, the seat free"), 60, [S] {
        return !USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->IsSeatActive() && S->Observe(UC_SEAT, S->Seat.Id).holder == 0;
    });
    // Seats (round five, 4): a deferred release, in this order: the release is uncached and finds the registrar busy, so
    // it is deferred; the lease expires and the walking baseline is accepted (it retires the deferred release by its
    // handle); client 0 enters the same seat again; then deferred releases are serviced. The new hold survives.
    Do([S] {
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
    });
    Wait(1.5);
    Do([S] { USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->Interact(); });
    Step(this, TEXT("deferred: client 0 seated"), 60, [S] {
        return USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->GetOccupiedSeatRole() == ESCSeatRole::Driver;
    });
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        S->Renewals0 = P->GetSeatGrant().ReleaseBaselines;
        S->DeniedBefore = S->G(0)->Counts().DeferredAbandoned;
        Of(S->G(0))->ForgetHeld(S->Seat); // the cache dropped the entry: the release reads the registrar (and no renewal goes)
        Of(S->G(0))->BusyNextReleaseReads(1);
        Of(S->G(0))->HoldDeferredReleases(true);
        P->Explore(S->C2Of(0)); // the release: uncached, the registrar busy, deferred
        TestEqual(TEXT("deferred: the release is deferred"), S->G(0)->DeferredReleaseCount(), 1);
    });
    Step(this, TEXT("deferred: the seat's lease expired"), 30, [S] { return S->Observe(UC_SEAT, S->Seat.Id).holder == 0; });
    Step(this, TEXT("deferred: standing on the walking baseline"), 15, [S] { return !USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->IsSeatActive(); });
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        TestEqual(TEXT("deferred: one walking baseline accepted"), P->GetSeatGrant().ReleaseBaselines - S->Renewals0, 1);
        TestEqual(TEXT("deferred: the baseline retired the deferred release"), S->G(0)->Counts().DeferredAbandoned - S->DeniedBefore, 1);
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
        GEngine->Exec(S->W[0].Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
    });
    Wait(1.5);
    Do([S] { USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->Interact(); }); // the same seat again
    Step(this, TEXT("deferred: client 0 seated again"), 60, [S] {
        return USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->GetOccupiedSeatRole() == ESCSeatRole::Driver;
    });
    Do([S] {
        S->EpochBefore = S->Observe(UC_SEAT, S->Seat.Id).epoch;
        Of(S->G(0))->HoldDeferredReleases(false); // deferred releases are serviced from now on
    });
    Wait(3.0);
    Do([this, S] {
        ASCFirstPersonCharacter* P = USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson();
        const UcGrantView V = S->Observe(UC_SEAT, S->Seat.Id);
        TestTrue(TEXT("deferred: still seated 3 s after deferred releases resumed"), P->IsSeatActive() && P->GetSeatGrant().bHeld);
        TestTrue(TEXT("deferred: the registrar shows the new hold, under its own fence"), V.holder == S->G(0)->Actor() && V.epoch == S->EpochBefore);
        TestEqual(TEXT("deferred: nothing deferred is left"), S->G(0)->DeferredReleaseCount(), 0);
        S->Notes += FString::Printf(TEXT(" deferred_retired=%d deferred_reentry_held=%d"), S->G(0)->Counts().DeferredAbandoned - S->DeniedBefore,
                                    V.holder == S->G(0)->Actor() && V.epoch == S->EpochBefore);
        P->Interact(); // stand up normally
    });
    Step(this, TEXT("deferred: walking again, the seat free"), 60, [S] {
        return !USCViewerSubsystem::Get(S->W[0].Get())->GetFirstPerson()->IsSeatActive() && S->Observe(UC_SEAT, S->Seat.Id).holder == 0;
    });
    // Lifts 4: the vehicle stored mid-leg. Client 0 takes the lift and, while its carriage moves, stores the ship. Its
    // teardown releases the lift (the handle kept with the grant): the lease is free well before an expiry would free it,
    // and client 1 claims the lift.
    Do([S, Other] {
        GEngine->Exec(S->W[0].Get(), TEXT("sc.Camera orbit")); // nobody aboard
        ASCVehicle* Ship = S->C2Of(0);
        const int32 To = Other(S->Lift(0).CurrentStop);
        Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("teardown: client 0 holds the lift and its carriage moves"), 60, [S, LiftKey] {
        return S->Observe(UC_LIFT, LiftKey()).holder == S->G(0)->Actor() && S->Lift(0).State == ESCLiftState::Moving;
    });
    Do([this, S] {
        S->Out.FindOrAdd(TEXT("stored_at")).O.Tick = S->Observe(UC_LIFT, SCGrants::LiftId(*S->C2Of(1), 0)).tick;
        USCGarageSubsystem* G = USCGarageSubsystem::Get(S->W[0].Get());
        const TArray<FSCGarageRow> Rows = G->Rows(C2);
        const FString Why = Rows.IsEmpty() ? FString(TEXT("no C2 in the hangar")) : G->Store(Rows[0].Ship);
        TestTrue(FString::Printf(TEXT("teardown: client 0 stores its C2 mid-leg (\"%s\")"), *Why), Why.IsEmpty());
    });
    Step(this, TEXT("teardown: the stored ship's lift lease released"), 30, [S] {
        return S->Observe(UC_LIFT, SCGrants::LiftId(*S->C2Of(1), 0)).holder == 0;
    });
    Do([this, S] {
        const uint64 Ticks = S->Observe(UC_LIFT, SCGrants::LiftId(*S->C2Of(1), 0)).tick - S->Out[TEXT("stored_at")].O.Tick;
        TestTrue(FString::Printf(TEXT("teardown: released, not expired (%llu ticks after the store; a lease runs 600)"), (unsigned long long)Ticks), Ticks < 300);
        S->Notes += FString::Printf(TEXT(" teardown_release_ticks=%llu"), (unsigned long long)Ticks);
        ASCVehicle* Ship = S->C2Of(1);
        const int32 To = S->Lift(1).CurrentStop == 1 ? 2 : 1;
        Ship->LiftInput(0, [Ship, To] { return Ship->Lifts[0]->RequestStop(To, TEXT("test"), NAME_None); }, TEXT("test"));
    });
    Step(this, TEXT("teardown: client 1 claims the lift"), 30, [S] {
        return S->Observe(UC_LIFT, SCGrants::LiftId(*S->C2Of(1), 0)).holder == S->G(1)->Actor();
    });
    Step(this, TEXT("teardown: client 1's lift idle and released"), 120, [S] {
        return S->Lift(1).IsIdle() && S->Observe(UC_LIFT, SCGrants::LiftId(*S->C2Of(1), 0)).holder == 0;
    });
    // The Garage race: each client stores its C2 (one after the other), then both retrieve it to the bay in one frame.
    for (int32 I = 0; I < 2; ++I)
    {
        Do([this, S, I] {
            GEngine->Exec(S->W[I].Get(), TEXT("sc.Camera orbit")); // nobody aboard
            USCGarageSubsystem* G = USCGarageSubsystem::Get(S->W[I].Get());
            const TArray<FSCGarageRow> Rows = G->Rows(C2);
            if (!Rows.IsEmpty() && Rows[0].Status == ESCGarageStatus::Stored) return; // stored already (the teardown case)
            const int32 Ship = Rows.IsEmpty() ? INDEX_NONE : Rows[0].Ship;
            const FString Why = Ship == INDEX_NONE ? FString(TEXT("no C2 in the hangar")) : G->Store(Ship);
            TestTrue(FString::Printf(TEXT("client %d stores its C2 (\"%s\")"), I, *Why), Why.IsEmpty());
        });
        Step(this, FString::Printf(TEXT("client %d's C2 stored"), I), 60, [S, I] {
            const TArray<FSCGarageRow> Rows = USCGarageSubsystem::Get(S->W[I].Get())->Rows(C2);
            return !Rows.IsEmpty() && Rows[0].Status == ESCGarageStatus::Stored;
        });
    }
    Do([this, S] {
        S->Garage = USCGarageSubsystem::Get(S->W[0].Get())->FleetKey(C2);
        USCGarageSubsystem::Get(S->W[0].Get())->BayKey(S->Pad);
        FSCGrantKey PadB;
        USCGarageSubsystem::Get(S->W[1].Get())->BayKey(PadB);
        TestEqual(TEXT("the bay maps to one id in both clients"), PadB.Id, S->Pad.Id);
        for (int32 I = 0; I < 2; ++I)
        {
            const FSCGarageOrder O = USCGarageSubsystem::Get(S->W[I].Get())->Retrieve(C2, ESCGaragePlacement::Bay, false);
            TestTrue(FString::Printf(TEXT("client %d: retrieval asked (\"%s\")"), I, *O.Refusal), O.Refusal.IsEmpty() && O.bGrantPending);
        }
    });
    Step(this, TEXT("one retrieval granted, the other refused"), 30, [S] {
        int32 Out = 0, Refused = 0;
        for (int32 I = 0; I < 2; ++I)
        {
            const TArray<FSCGarageRow> Rows = USCGarageSubsystem::Get(S->W[I].Get())->Rows(C2);
            if (Rows.IsEmpty()) return false;
            if (Rows[0].Status == ESCGarageStatus::Retrieving || Rows[0].Status == ESCGarageStatus::InHangar) ++Out, S->Winner[2] = I;
            if (Rows[0].Status == ESCGarageStatus::Unavailable) ++Refused;
        }
        return Out == 1 && Refused == 1 && !USCGarageSubsystem::Get(S->W[0].Get())->IsAwaitingGrants() && !USCGarageSubsystem::Get(S->W[1].Get())->IsAwaitingGrants();
    });
    Do([this, S] {
        const int32 W = S->Winner[2];
        const uint64 Holder = GrantsOf(S->W[W].Get())->Actor();
        TestEqual(TEXT("the observer: fleet grant held by the winner"), S->Observe(UC_GARAGE, S->Garage.Id).holder, Holder);
        TestEqual(TEXT("the observer: bay held by the winner"), S->Observe(UC_PAD, S->Pad.Id).holder, Holder);
        const TArray<FSCGarageRow> Lose = USCGarageSubsystem::Get(S->W[1 - W].Get())->Rows(C2);
        TestEqual(TEXT("the loser's Garage names the holder"), Lose[0].HeldBy, Holder);
        S->Notes += FString::Printf(TEXT(" garage_winner=%d loser_row=\"%s\""), W, *Lose[0].Error);
    });
    Step(this, TEXT("the winner's C2 in its hangar"), 300, [S] {
        const TArray<FSCGarageRow> Rows = USCGarageSubsystem::Get(S->W[S->Winner[2]].Get())->Rows(C2);
        return !Rows.IsEmpty() && Rows[0].Status == ESCGarageStatus::InHangar;
    });
    // The pad race: the winner stores the C2 and asks for the Golem on the bay while the other asks for the C2 on it.
    Do([this, S] {
        const int32 W = S->Winner[2];
        USCGarageSubsystem* G = USCGarageSubsystem::Get(S->W[W].Get());
        const TArray<FSCGarageRow> Rows = G->Rows(C2);
        TestTrue(TEXT("the winner stores its C2"), G->Store(Rows[0].Ship).IsEmpty());
    });
    Step(this, TEXT("the fleet grant and the bay free"), 60,
         [S] { return S->Observe(UC_GARAGE, S->Garage.Id).holder == 0 && S->Observe(UC_PAD, S->Pad.Id).holder == 0; });
    Do([this, S] {
        const int32 W = S->Winner[2];
        const FSCGarageOrder First = USCGarageSubsystem::Get(S->W[1 - W].Get())->Retrieve(C2, ESCGaragePlacement::Bay, false);
        const FSCGarageOrder Second = USCGarageSubsystem::Get(S->W[W].Get())->Retrieve(Golem, ESCGaragePlacement::Bay, false);
        TestTrue(FString::Printf(TEXT("both retrievals asked (\"%s\", \"%s\")"), *First.Refusal, *Second.Refusal), First.bGrantPending && Second.bGrantPending);
    });
    Step(this, TEXT("the pad race decided"), 30, [S] {
        return !USCGarageSubsystem::Get(S->W[0].Get())->IsAwaitingGrants() && !USCGarageSubsystem::Get(S->W[1].Get())->IsAwaitingGrants();
    });
    // The refused retrieval gives back the fleet grant it got (its release is one more round trip).
    Step(this, TEXT("the refused Golem retrieval's fleet grant released"), 10, [S] {
        return S->Observe(UC_GARAGE, USCGarageSubsystem::Get(S->W[S->Winner[2]].Get())->FleetKey(Golem).Id).holder == 0;
    });
    // Totals once nothing of either client is queued or in flight (walking samples keep coming: a moment with none).
    Do([S] {
        Of(GrantsOf(S->W[0].Get()))->SetPoseSamples(false);
        Of(GrantsOf(S->W[1].Get()))->SetPoseSamples(false);
    });
    Step(this, TEXT("every request of both clients decided"), 20, [S] { return GrantsOf(S->W[0].Get())->Outstanding() == 0 && GrantsOf(S->W[1].Get())->Outstanding() == 0; });
    Do([this, S] {
        const int32 W = S->Winner[2];
        const uint64 PadHolder = S->Observe(UC_PAD, S->Pad.Id).holder;
        const uint64 First = GrantsOf(S->W[1 - W].Get())->Actor();
        TestEqual(TEXT("the bay went to the first to ask"), PadHolder, First);
        const TArray<FSCGarageRow> Golems = USCGarageSubsystem::Get(S->W[W].Get())->Rows(Golem);
        TestTrue(TEXT("the other's Golem retrieval refused for the bay"), !Golems.IsEmpty() && Golems[0].Status == ESCGarageStatus::Unavailable &&
                                                                             Golems[0].Error.Contains(TEXT("bay")));
        S->Notes += FString::Printf(TEXT(" pad_holder=%llu golem_row=\"%s\""), (unsigned long long)PadHolder, Golems.IsEmpty() ? TEXT("") : *Golems[0].Error);
        int32 Duplicates = 0;
        for (int32 C = 0; C < 2; ++C) Duplicates += GrantsOf(S->W[C].Get())->Counts().DuplicateTerminals;
        TestEqual(TEXT("no duplicate terminal"), Duplicates, 0);
        for (int32 C = 0; C < 2; ++C)
        {
            const auto& N = GrantsOf(S->W[C].Get())->Counts();
            TestEqual(FString::Printf(TEXT("client %d: granted + denied = admitted"), C), N.Granted + N.Denied, N.Admitted);
        }
        for (int32 C = 0; C < 2; ++C)
        {
            const auto& N = GrantsOf(S->W[C].Get())->Counts();
            AddInfo(FString::Printf(TEXT("UCGRANT_GATE scenario actor=%llu submitted=%d admitted=%d granted=%d denied=%d duplicate_terminals=%d pose=%d pose_granted=%d stale_dropped=%d stale_denied=%d remote_doors=%d seats=%d"),
                                    (unsigned long long)GrantsOf(S->W[C].Get())->Actor(), N.Submitted, N.Admitted, N.Granted, N.Denied, N.DuplicateTerminals,
                                    N.PoseSamples, N.PoseGranted, N.StaleSamplesDropped, N.StaleSamplesDenied, N.RemoteDoors, N.SeatsRegistered));
        }
        AddInfo(TEXT("UCGRANT_GATE scenario") + S->Notes);
        S->Observer.Reset();
    });
    // Identity of slot 0 (round three, blocker 5): the scenario's and the Garage's primaries were given the C2's fleet
    // identity for their placement only. The client whose C2 is stored now loads a ship into slot 0 the ordinary way
    // (/load: LoadEntity): it has no placement identity, so it is local and can never address the fleet ship's keys.
    Do([this, S] {
        const int32 W = S->Winner[2];
        USCViewerSubsystem* V = USCViewerSubsystem::Get(S->W[W].Get());
        TestFalse(TEXT("identity: no primary in that client"), V->GetVehicle() != nullptr);
        TestEqual(TEXT("identity: no load identity left over"), V->GetLoadShipIdentity(), uint64(0));
        // A fleet load that fails before it starts (as a scenario whose environment failed never reaches its vehicle load):
        // its identity went with that request only, and nothing is left for the next load.
        TestFalse(TEXT("identity: a failing fleet load is refused"),
                  V->LoadPreparedEntity(Golem, TEXT("/Game/N5b/NoSuchLevel"), SCGrants::FleetShipId(TEXT("you"), C2)));
        TestEqual(TEXT("identity: the failed request left no identity"), V->GetLoadShipIdentity(), uint64(0));
        TestTrue(TEXT("identity: an ordinary load starts"), V->LoadEntity(Golem, nullptr));
        TestEqual(TEXT("identity: the ordinary load carries none"), V->GetLoadShipIdentity(), uint64(0));
    });
    Step(this, TEXT("identity: the ordinary primary loaded"), 600, [S] {
        const ASCVehicle* P = USCViewerSubsystem::Get(S->W[S->Winner[2]].Get())->GetVehicle();
        return P && !USCViewerSubsystem::Get(S->W[S->Winner[2]].Get())->IsBusy();
    });
    Do([this, S] {
        ASCVehicle* P = USCViewerSubsystem::Get(S->W[S->Winner[2]].Get())->GetVehicle();
        const uint64 Id = SCGrants::ShipId(*P);
        TestTrue(TEXT("identity: the ordinary primary is local"), SCGrants::IsLocal(*P));
        TestNotEqual(TEXT("identity: it does not take the C2's fleet identity"), Id, SCGrants::FleetShipId(TEXT("you"), C2));
        TestFalse(TEXT("identity: its arbiter is the immediate one"), SCGrants::For(P).IsShared());
        AddInfo(FString::Printf(TEXT("UCGRANT_GATE scenario identity slot0_reload_local=%d slot0_id=%016llx fleet_c2=%016llx"), SCGrants::IsLocal(*P),
                                (unsigned long long)Id, (unsigned long long)SCGrants::FleetShipId(TEXT("you"), C2)));
    });
    Do([this, S] {
        ASCVehicle::OnDoorMotion.Remove(S->DoorMotion);
        for (const TFunction<void()>& U : S->Unsubscribe) U();
        S->Unsubscribe.Reset();
        AddInfo(FString::Printf(TEXT("UCGRANT_GATE delegates door=%d door_inside=%d lift=%d lift_inside=%d"), S->DoorCalls, S->DoorInside, S->LiftCalls, S->LiftInside));
        TestTrue(TEXT("door motion delegates called"), S->DoorCalls > 0);
        TestEqual(TEXT("no door motion delegate inside a lifecycle operation (review r7 #3)"), S->DoorInside, 0);
        TestTrue(TEXT("lift delegates called"), S->LiftCalls > 0);
        TestEqual(TEXT("no lift delegate inside a lifecycle operation (review r7 #3)"), S->LiftInside, 0);
    });
    // Session failure with a seated pilot (round four, 3): the client whose C2 is on the bay seats its first person in the
    // pilot seat; its grant session is then poisoned. It fails closed, its held grants are lost with it, and the pilot
    // stands up. That client's C2 is the one the Garage placed on the bay: first it is wanted in the hangar.
    Step(this, TEXT("poison: the bay's C2 loaded"), 600, [S] {
        const int32 P = 1 - S->Winner[2];
        const TArray<FSCGarageRow> Rows = USCGarageSubsystem::Get(S->W[P].Get())->Rows(C2);
        const USCViewerSubsystem* V = USCViewerSubsystem::Get(S->W[P].Get());
        return !Rows.IsEmpty() && Rows[0].Status == ESCGarageStatus::InHangar && V->GetVehicle() && !V->IsBusy();
    });
    Do([S] {
        const int32 P = 1 - S->Winner[2];
        GEngine->Exec(S->W[P].Get(), TEXT("sc.FP.Spawn interior:0")); // enters first person aboard the C2
    });
    Step(this, TEXT("poison: first person aboard"), 30, [S] { return USCViewerSubsystem::Get(S->W[1 - S->Winner[2]].Get())->GetFirstPerson() != nullptr; });
    Wait(2.0);
    Do([S] {
        const int32 P = 1 - S->Winner[2];
        GEngine->Exec(S->W[P].Get(), TEXT("sc.FP.Teleport 3530 0 -162"));
        GEngine->Exec(S->W[P].Get(), TEXT("sc.FP.AimAt 3393 -72 -37"));
    });
    Wait(1.5);
    Do([S] {
        if (ASCFirstPersonCharacter* F = USCViewerSubsystem::Get(S->W[1 - S->Winner[2]].Get())->GetFirstPerson()) F->Interact();
    });
    Step(this, TEXT("poison: the pilot seated"), 60, [S] {
        const ASCFirstPersonCharacter* F = USCViewerSubsystem::Get(S->W[1 - S->Winner[2]].Get())->GetFirstPerson();
        return F && F->GetOccupiedSeatRole() == ESCSeatRole::Driver;
    });
    Do([S] {
        const int32 P = 1 - S->Winner[2];
        const ASCFirstPersonCharacter* F = USCViewerSubsystem::Get(S->W[P].Get())->GetFirstPerson();
        S->Renewals0 = F ? F->GetSeatGrant().Losses : 0;
        S->LostBefore = S->G(P)->Counts().Lost;
        if (F) S->PoisonKey = {F->GetSeatGrant().SeatKind, F->GetSeatGrant().Seat}; // the pilot's own seat, as its runtime holds it
        S->PoisonPilot = const_cast<ASCFirstPersonCharacter*>(F);
        S->SeatLossesBefore = S->G(P)->LossesDelivered(S->PoisonKey);
        Of(S->G(P))->InjectReadFailure(UC_POISONED);
    });
    // Read as soon as the session has failed: the client's scenario fails with its session (review r5 #8) and its ship goes
    // with the run's cleanup a moment later, the first person with it.
    // Review r6: the pilot followed as a character (the viewer drops its first-person pointer with the run's cleanup, while
    // the character still stands up once its release is answered at the next delivery point).
    Step(this, TEXT("poison: the session failed and the pilot stood up"), 15, [S] {
        const int32 P = 1 - S->Winner[2];
        const ASCFirstPersonCharacter* F = S->PoisonPilot.Get();
        if (!S->G(P)->HasFailed()) return false;
        if (!F)
        {
            S->bPoisonPilotGone = true; // gone with the run's cleanup, after it was read
            return S->bPoisonRead;
        }
        S->bPoisonRead = true;
        S->PoisonSeat = F->GetSeatGrant();
        S->bPoisonSeatActive = F->IsSeatActive();
        return !S->bPoisonSeatActive;
    });
    Do([this, S] {
        const int32 P = 1 - S->Winner[2];
        if (!TestTrue(TEXT("poison: the first person read when the session failed"), S->bPoisonRead)) return;
        const FSCSeatGrantState G = S->PoisonSeat;
        // Review r6: the run's cleanup (its failure is delivered at the same delivery point as the seat's loss) asks the seat to
        // release and removes the character at the end of that frame; the release is answered at the next delivery point.
        // So the pilot either stood up or went with the cleanup while seated; its own loss callback (below) is the witness
        // either way.
        TestTrue(TEXT("poison: the pilot stood up with the loss, or went with the run's cleanup"), !S->bPoisonSeatActive || S->bPoisonPilotGone);
        AddInfo(FString::Printf(TEXT("UCGRANT_GATE poison pilot_stood=%d pilot_gone=%d"), !S->bPoisonSeatActive, S->bPoisonPilotGone));
        const UUCScenarioSubsystem* Sc = UUCScenarioSubsystem::Get(S->W[P].Get());
        TestTrue(TEXT("poison: the client's scenario failed with its session (review r5 #8)"), Sc && Sc->GetState() == UUCScenarioSubsystem::EState::Failed);
        // The arbiter reports the seat's lease lost to its holder (the close's loss notices); the seat runtime then stands up,
        // through that loss or through the run's cleanup, whichever comes first now that the scenario fails too (r5 #8).
        TestTrue(TEXT("poison: the seat's lease reported lost by the arbiter"), S->G(P)->Counts().Lost - S->LostBefore >= 1);
        // Review r6 #15: the seat's own holder told once (its loss callback run once for the seat's key).
        TestEqual(TEXT("poison: the seat's loss callback ran once"), S->G(P)->LossesDelivered(S->PoisonKey) - S->SeatLossesBefore, 1);
        TestTrue(TEXT("poison: the seat runtime counted at most one loss"), G.Losses - S->Renewals0 <= 1);
        TestFalse(TEXT("poison: no seat held (when it stood up)"), G.bHeld && !S->bPoisonPilotGone);
        TestTrue(TEXT("poison: the world's arbiter is the denying one"), &SCGrants::For(S->W[P].Get()) == &SCGrants::Denying());
        int32 Refused = 0;
        SCGrants::For(S->W[P].Get()).Claim(S->Seat, [&Refused](const FSCGrantOutcome& O) { Refused += O.bUnknown && !O.bGranted; });
        TestEqual(TEXT("poison: a later claim is refused inside the call"), Refused, 1);
        AddInfo(FString::Printf(TEXT("UCGRANT_GATE scenario poison pilot_stood=1 losses=%d failed=%d"), G.Losses - S->Renewals0, S->G(P)->HasFailed()));
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    Step(this, TEXT("PIE ended, registrar users zero, its token still live"), 120, [S] {
        return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 0 && UUCGrantSubsystem::RegistrarUsers() == 0 &&
               UUCGrantSubsystem::RegistrarToken() == S->Token && S->Token != 0;
    });
    return true;
}
#endif
