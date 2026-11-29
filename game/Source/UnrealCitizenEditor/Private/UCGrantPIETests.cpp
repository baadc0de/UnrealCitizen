// WP-N5b: the Authority gate (docs/04-persistent-universe.md section 6) with two PIE clients in one editor process, both
// arbitrating through the one shared test registrar, and an observer session on the same registrar:
//   UnrealCitizen.Grants.PIE.Authority  the arbiters of both clients race for one seat, one pad and one Garage
//       retrieval (the keys the seat runtime and the Garage derive); exactly one winning grant per resource; every request
//       one admission and exactly one terminal; a dropped acknowledgement and an exact retry return the same outcome
//       without a second grant; old-epoch commands after a seat handoff have no effect (and walking samples of the old pose
//       epoch are dropped or denied); a long-held lease is renewed with its fence; the two clients' views, the losing
//       client's Garage row and the observer agree.
//   UnrealCitizen.Grants.PIE.Scenario   the same races through the real paths in a prepared scenario (the editor started
//       with -Scenario=c2_hangar): both first persons press E at the pilot seat in one frame; both Garages store, then
//       retrieve the C2 to the bay in one frame; then a pad race (one retrieves the C2, the other the Golem, to the bay).
//       Skipped (with a note) without a scenario.
// Each records its numbers (AddInfo, UCGRANT_GATE lines) for viewer/verification/WP-N5.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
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
#include "UCScenarioSubsystem.h"
#include "UCSettings.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* Map = TEXT("/Game/Maps/Viewer");
const TCHAR* C2 = TEXT("CRUS_Starlifter_C2");
const TCHAR* Golem = TEXT("DRAK_Golem");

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
    FString Notes;

    UUCGrantSubsystem* G(int32 I) const { return GrantsOf(W[I].Get()); }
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
        A->SetPoseSamples(false);
        B->SetPoseSamples(false);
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
            if (TestEqual(TEXT("the C2 row in both Garages"), LR.Num() + WR.Num(), 2))
            {
                TestTrue(TEXT("loser: out in another session, held by the winner"),
                         LR[0].Status == ESCGarageStatus::Unavailable && LR[0].HeldBy == G[S->Winner[2]]->Actor());
                TestEqual(TEXT("winner: not held elsewhere"), WR[0].HeldBy, uint64(0));
                S->Notes += FString::Printf(TEXT(" loser_row=\"%s\""), *LR[0].Error);
            }
        }
        // A dropped acknowledgement: the claim is retried with the same id and payload.
        G[0]->DropNextAcks(1);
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
        for (int32 I = 0; I < 256 && Rc == UC_BUSY; ++I) Rc = A->GetSession()->GrantSubmit(C, Again);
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
        Win->HoldQueue(true);
        S->Out[TEXT("release.W")].Request = Win->Release(S->Seat, S->Into(TEXT("release.W")));
        Win->QueuePoseSample(2, 222); // in flight with the seated epoch: denied once the release lands first
        Win->HoldQueue(false);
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
        Win->HoldQueue(true);
        Win->QueuePoseSample(2, 444);
        Win->HoldQueue(false);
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
        Win->QueuePoseSample(3, 333); // the current epoch: applied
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
    Step(this, TEXT("PIE ended, registrar destroyed"), 60, [] {
        return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 0 && UUCGrantSubsystem::RegistrarToken() == 0;
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantPIEScenarioTest, "UnrealCitizen.Grants.PIE.Scenario", Flags)
bool FUCGrantPIEScenarioTest::RunTest(const FString&)
{
    if (UUCSettings::Get()->ResolveScenario().IsEmpty())
    {
        AddInfo(TEXT("UCGRANT_GATE scenario skipped: start the editor with -Scenario=c2_hangar"));
        return true;
    }
    const TSharedRef<FGate> S = MakeShared<FGate>();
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
            GrantsOf(S->W[I].Get())->SetPoseSamples(true);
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
    // A door race through Ship Link: both clients order the C2's rear ramp to the other state in one frame. One fenced
    // write wins; the other answers "Door in use", and its client then presents the granted state (remote door).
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
        const int32 Wins = int32(S->Out[TEXT("ramp.0")].O.bGranted) + int32(S->Out[TEXT("ramp.1")].O.bGranted);
        TestEqual(TEXT("ramp: exactly one order won"), Wins, 1);
        const UcGrantView V = S->Observe(UC_DOOR, S->Door.Id);
        const bool bOpen = S->Out[TEXT("ramp.target")].O.Value != 0;
        TestEqual(TEXT("ramp: one atomic write (epoch + 1)"), V.epoch, S->SeatExpires + 1);
        TestEqual(TEXT("ramp: the granted value"), V.value, SCGrants::DoorValue(bOpen, false));
        const int32 Remote = GrantsOf(S->W[0].Get())->Counts().RemoteDoors + GrantsOf(S->W[1].Get())->Counts().RemoteDoors - S->Renewals0;
        TestTrue(TEXT("ramp: the losing order answered \"Door in use\" (and its client presented the granted state: both ramps open, above)"),
                 S->Out[TEXT("ramp.0")].O.bGranted != S->Out[TEXT("ramp.1")].O.bGranted);
        S->Notes += FString::Printf(TEXT(" ramp_open=%d ramp_epoch=%llu remote_doors=%d"), bOpen, (unsigned long long)V.epoch, Remote);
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
        for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
            if (I.Id == Extra && I.Actor.IsValid()) ExtraId = SCGrants::ShipId(*I.Actor.Get());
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
        return bBoth && (V.holder != 0 || V.value == 3);
    });
    Do([this, S] {
        const uint64 Lift = SCGrants::LiftId(*USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle(), 0);
        TestEqual(TEXT("the lift maps to one id in both clients"), SCGrants::LiftId(*USCViewerSubsystem::Get(S->W[1].Get())->GetVehicle(), 0), Lift);
        const UcGrantView V = S->Observe(UC_LIFT, Lift);
        TestEqual(TEXT("the lift's granted target is the top deck"), V.value, int64(3));
        const int32 Remote = GrantsOf(S->W[0].Get())->Counts().RemoteLifts + GrantsOf(S->W[1].Get())->Counts().RemoteLifts;
        TestEqual(TEXT("the other client's lift followed the holder's target"), Remote, 1);
        S->Notes += FString::Printf(TEXT(" lift_holder=%llu lift_epoch=%llu remote_lifts=%d"), (unsigned long long)V.holder, (unsigned long long)V.epoch, Remote);
    });
    Step(this, TEXT("both lifts idle and the lift grant released"), 120, [S] {
        const uint64 Lift = SCGrants::LiftId(*USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle(), 0);
        return USCViewerSubsystem::Get(S->W[0].Get())->GetVehicle()->Lifts[0]->IsIdle() && USCViewerSubsystem::Get(S->W[1].Get())->GetVehicle()->Lifts[0]->IsIdle() &&
               S->Observe(UC_LIFT, Lift).holder == 0;
    });
    // The Garage race: each client stores its C2 (one after the other), then both retrieve it to the bay in one frame.
    for (int32 I = 0; I < 2; ++I)
    {
        Do([this, S, I] {
            GEngine->Exec(S->W[I].Get(), TEXT("sc.Camera orbit")); // nobody aboard
            USCGarageSubsystem* G = USCGarageSubsystem::Get(S->W[I].Get());
            const TArray<FSCGarageRow> Rows = G->Rows(C2);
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
        GrantsOf(S->W[0].Get())->SetPoseSamples(false);
        GrantsOf(S->W[1].Get())->SetPoseSamples(false);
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
    Do([] { GEditor->RequestEndPlayMap(); });
    Step(this, TEXT("PIE ended, registrar destroyed"), 120,
         [] { return !GEditor->PlayWorld && PieWorlds().IsEmpty() && UCSim::LiveSessions() == 0 && UUCGrantSubsystem::RegistrarToken() == 0; });
    return true;
}
#endif
