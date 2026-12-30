// WP-N1b: the Lifetime gate's editor half and the tick hooks' order, in PIE:
//   UnrealCitizen.Sim.PIE.TickOrder   the latch runs before a pawn's tick and the sample after it, every frame; the
//                                     pawn, its movement and post-physics ticks are bound as prerequisites.
//   UnrealCitizen.Sim.PIE.Lifetime    three rounds of start PIE, map travel, end PIE: one session per game instance
//                                     that survives travel (same epoch), no torn view, no surviving worker or session.
//   UnrealCitizen.Sim.PIE.TwoClients  two standalone PIE clients in one process own separate sessions: distinct
//                                     epochs, a command on one changes only that one.
// Each records thread counts and the memory high-water (AddInfo, UCSIM_LIFETIME lines).
#include "UCSimOrderProbe.h"
#include <atomic>

namespace UCSimOrder
{
std::atomic<uint64> GSeq{0};
}

void AUCSimOrderProbe::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    Seq = ++UCSimOrder::GSeq;
    Frame = GFrameCounter;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../../UnrealCitizen/Private/Sim/UCSimTestAccess.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "SCSimTickHooks.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Sim/UCSimSubsystem.h"
#include "Sim/UCGrantSubsystem.h"
#include "SCViewerSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Tests/AutomationEditorCommon.h"

using namespace UCSimTest; // review r10 #1: the tests' access to the ledger, the session and the lane queue
namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* Map = TEXT("/Game/Maps/Viewer");
const TCHAR* TravelMap = TEXT("/Game/Maps/Presets/Viewer_Space");
using UCSimOrder::GSeq;

TArray<UWorld*> PieWorlds()
{
    TArray<UWorld*> Out;
    for (const FWorldContext& C : GEngine->GetWorldContexts())
        if (C.WorldType == EWorldType::PIE && C.World() && C.World()->HasBegunPlay()) Out.Add(C.World());
    return Out;
}
UUCSimSubsystem* SimOf(UWorld* W) { return W && W->GetGameInstance() ? W->GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr; }
/** Review r9 (S1): the tests' own top level is an allowed caller of a lifecycle entry. */
bool EntryRestart(UUCSimSubsystem* S)
{
    auto Entry = FUCSimTestAccess::Entry(*S);
    return S->Restart();
}
void Threads(int32& Process, int32& Sim) { UCSim::CountThreads(Process, Sim); }
/** WP-F9 §2.2: each game instance holds one session (bound to the process registrar; the toy content in it in these
 *  tests), and the arbiter submits through it. */
int32 PerClient() { return 1 + UUCGrantSubsystem::SessionsPerGameInstance(); }

void StartPIE(int32 Clients)
{
    // WP-F9 §2.2: N1's toy content runs only under -UCSimToy and in its tests.
    FUCSimTestAccess::SetToy(true);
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

/** A latent step: Until() each frame, failing the test after TimeoutS. */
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
/** All sessions of the previous PIE gone: none held, the workers joined. */
void ExpectClean(FAutomationTestBase* Test, const TSharedRef<int32>& BaseSim, const FString& When)
{
    Step(Test, When + TEXT(": PIE ended"), 60, [] { return !GEditor->PlayWorld && PieWorlds().IsEmpty(); });
    Step(Test, When + TEXT(": sessions released"), 10, [Test, BaseSim, When] {
        int32 P = 0, S = 0;
        Threads(P, S);
        if (UCSim::LiveSessions() != 0 || S != *BaseSim) return false;
        Test->AddInfo(FString::Printf(TEXT("UCSIM_LIFETIME %s live_sessions=0 threads=%d ucsim_threads=%d peak_used_mb=%.1f"), *When, P, S,
                                      double(FPlatformMemory::GetStats().PeakUsedPhysical) / 1048576.0));
        return true;
    });
}

class FOrderHook final : public ISCSimTickHook
{
public:
    uint64 Latch1 = 0, Sample1 = 0, Frame = 0;
    void Latch(UWorld&, float) override
    {
        Frame = GFrameCounter;
        Latch1 = ++GSeq;
    }
    void Sample(UWorld&, float) override { Sample1 = ++GSeq; }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIEOrderTest, "UnrealCitizen.Sim.PIE.TickOrder", Flags)
bool FUCSimPIEOrderTest::RunTest(const FString&)
{
    const TSharedRef<FOrderHook> Hook = MakeShared<FOrderHook>();
    const TSharedRef<TWeakObjectPtr<AUCSimOrderProbe>> Probe = MakeShared<TWeakObjectPtr<AUCSimOrderProbe>>();
    const TSharedRef<int32> Frames = MakeShared<int32>(0);
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    // Registered before PIE starts: the world subsystem is created only with hooks present (UnrealCitizen's are).
    Do([Hook, BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
        SCSimTickHooks::Add(TEXT("UCSimOrderTest"), Hook);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(this, TEXT("PIE world"), 120, [] { return PieWorlds().Num() == 1; });
    Do([this, Probe] {
        UWorld* W = PieWorlds()[0];
        USCSimTickSubsystem* Ticks = W->GetSubsystem<USCSimTickSubsystem>();
        if (!TestNotNull(TEXT("tick hook subsystem in the PIE world"), Ticks)) return;
        FActorSpawnParameters P;
        P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AUCSimOrderProbe* A = W->SpawnActor<AUCSimOrderProbe>(FVector(0, 0, 100000), FRotator::ZeroRotator, P);
        if (!TestNotNull(TEXT("probe"), A)) return;
        *Probe = A;
        A->GetCharacterMovement()->GravityScale = 0; // it hovers where it spawned
        TestTrue(TEXT("probe bound as it spawned"), Ticks->IsBound(A));
        auto Has = [](const FTickFunction& T, const FTickFunction& Pre) {
            return T.GetPrerequisites().ContainsByPredicate([&](const FTickPrerequisite& R) { return R.PrerequisiteTickFunction == &Pre; });
        };
        TestTrue(TEXT("pawn tick after the latch"), Has(A->PrimaryActorTick, Ticks->LatchTick()));
        TestTrue(TEXT("movement after the latch"), Has(A->GetCharacterMovement()->PrimaryComponentTick, Ticks->LatchTick()));
        TestTrue(TEXT("sample after the pawn tick"), Has(Ticks->SampleTick(), A->PrimaryActorTick));
        TestTrue(TEXT("sample after the movement"), Has(Ticks->SampleTick(), A->GetCharacterMovement()->PrimaryComponentTick));
        TestTrue(TEXT("sample after the deferred post-physics movement"), Has(Ticks->SampleTick(), A->GetCharacterMovement()->PostPhysicsTickFunction));
        TestEqual(TEXT("latch group"), Ticks->LatchTick().TickGroup.GetValue(), TG_PrePhysics);
        TestEqual(TEXT("sample group"), Ticks->SampleTick().TickGroup.GetValue(), TG_PostPhysics);
        AddInfo(FString::Printf(TEXT("UCSIM_TICK movers bound=%d"), Ticks->BoundCount()));
    });
    // Thirty frames: in each, latch < probe < sample.
    Step(this, TEXT("thirty ordered frames"), 60, [this, Hook, Probe, Frames] {
        const AUCSimOrderProbe* A = Probe->Get();
        if (!A) return true;
        if (A->Frame != Hook->Frame || A->Frame == 0) return false;
        // The sample of this frame runs after the probe; check the previous frame's triple once the next latch ran.
        if (Hook->Sample1 > A->Seq)
        {
            if (!(Hook->Latch1 < A->Seq && A->Seq < Hook->Sample1))
            {
                AddError(FString::Printf(TEXT("frame %llu: latch %llu probe %llu sample %llu"), (unsigned long long)A->Frame, (unsigned long long)Hook->Latch1,
                                         (unsigned long long)A->Seq, (unsigned long long)Hook->Sample1));
                return true;
            }
            ++*Frames;
        }
        return *Frames >= 30;
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("tick order"));
    Do([] { SCSimTickHooks::Remove(TEXT("UCSimOrderTest")); });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIELifetimeTest, "UnrealCitizen.Sim.PIE.Lifetime", Flags)
bool FUCSimPIELifetimeTest::RunTest(const FString&)
{
    struct FRound
    {
        uint64 Epoch = 0;
        int64 TicksBefore = 0;
        TWeakObjectPtr<UWorld> First;
        TSet<uint64> Epochs;
    };
    const TSharedRef<FRound> R = MakeShared<FRound>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    Do([this, BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
        TestEqual(TEXT("no session before PIE"), UCSim::LiveSessions(), 0);
        AddInfo(FString::Printf(TEXT("UCSIM_LIFETIME before threads=%d ucsim_threads=%d peak_used_mb=%.1f"), P, *BaseSim,
                                double(FPlatformMemory::GetStats().PeakUsedPhysical) / 1048576.0));
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    for (int32 Round = 1; Round <= 3; ++Round)
    {
        Do([] { StartPIE(1); });
        Step(this, TEXT("session ticking"), 120, [R] {
            const TArray<UWorld*> W = PieWorlds();
            const UUCSimSubsystem* S = W.Num() == 1 ? SimOf(W[0]) : nullptr;
            if (!S || S->View().Tick < 30) return false;
            R->First = W[0];
            R->Epoch = S->Epoch();
            return true;
        });
        Do([this, R, BaseSim, Round] {
            const UUCSimSubsystem* S = SimOf(R->First.Get());
            if (!S) return;
            int32 P = 0, Sim = 0;
            Threads(P, Sim);
            TestEqual(TEXT("one session per game instance"), UCSim::LiveSessions(), PerClient());
            TestEqual(TEXT("two workers per session"), Sim, *BaseSim + 2 * PerClient());
            TestFalse(TEXT("a new session each PIE"), R->Epochs.Contains(R->Epoch));
            R->Epochs.Add(R->Epoch);
            R->TicksBefore = S->View().Tick;
            AddInfo(FString::Printf(TEXT("UCSIM_LIFETIME round=%d pie epoch=%llu tick=%lld threads=%d ucsim_threads=%d"), Round, (unsigned long long)R->Epoch,
                                    S->View().Tick, P, Sim));
            // Map travel inside the game instance.
            UGameplayStatics::OpenLevel(R->First.Get(), FName(TravelMap));
        });
        Step(this, TEXT("travelled"), 180, [R] {
            const TArray<UWorld*> W = PieWorlds();
            if (W.Num() != 1 || W[0] == R->First.Get() || !W[0]->GetName().Contains(TEXT("Viewer_Space"))) return false;
            const UUCSimSubsystem* S = SimOf(W[0]);
            return S && S->View().Tick > R->TicksBefore + 30;
        });
        Do([this, R, Round] {
            const TArray<UWorld*> W = PieWorlds();
            const UUCSimSubsystem* S = W.Num() == 1 ? SimOf(W[0]) : nullptr;
            if (!TestNotNull(TEXT("session after travel"), S)) return;
            TestEqual(TEXT("the same session after travel"), S->Epoch(), R->Epoch);
            TestEqual(TEXT("the same sessions after travel"), UCSim::LiveSessions(), PerClient());
            TestNotNull(TEXT("hooks in the new world"), W[0]->GetSubsystem<USCSimTickSubsystem>());
            TestEqual(TEXT("no torn view"), S->TornViews(), 0);
            TestEqual(TEXT("no terminal error"), S->TerminalError(), uint32(0));
            AddInfo(FString::Printf(TEXT("UCSIM_LIFETIME round=%d travel tick=%lld publications=%lld resyncs=%d torn=%d"), Round, S->View().Tick,
                                    S->PublicationsRead(), S->Resyncs(), S->TornViews()));
        });
        Do([] { GEditor->RequestEndPlayMap(); });
        ExpectClean(this, BaseSim, FString::Printf(TEXT("round=%d end"), Round));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIETwoClientsTest, "UnrealCitizen.Sim.PIE.TwoClients", Flags)
bool FUCSimPIETwoClientsTest::RunTest(const FString&)
{
    struct FState
    {
        TWeakObjectPtr<UWorld> A, B;
        uint64 Request = 0;
    };
    const TSharedRef<FState> St = MakeShared<FState>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(2); });
    Step(this, TEXT("two clients ticking"), 180, [St] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2) return false;
        const UUCSimSubsystem* A = SimOf(W[0]);
        const UUCSimSubsystem* B = SimOf(W[1]);
        if (!A || !B || A->View().Tick < 30 || B->View().Tick < 30) return false;
        St->A = W[0];
        St->B = W[1];
        return true;
    });
    Do([this, St, BaseSim] {
        UUCSimSubsystem* A = SimOf(St->A.Get());
        UUCSimSubsystem* B = SimOf(St->B.Get());
        if (!A || !B) return;
        int32 P = 0, Sim = 0;
        Threads(P, Sim);
        TestNotEqual(TEXT("separate game instances"), St->A->GetGameInstance(), St->B->GetGameInstance());
        TestNotEqual(TEXT("separate sessions"), SessionOf(A)->Handle(), SessionOf(B)->Handle());
        TestNotEqual(TEXT("separate publication epochs"), A->Epoch(), B->Epoch());
        TestEqual(TEXT("one session per client"), UCSim::LiveSessions(), 2 * PerClient());
        TestEqual(TEXT("a scheduler and a sender per session"), Sim, *BaseSim + 4 * PerClient());
        AddInfo(FString::Printf(TEXT("UCSIM_LIFETIME two_clients epochs=%llu,%llu threads=%d ucsim_threads=%d"), (unsigned long long)A->Epoch(),
                                (unsigned long long)B->Epoch(), P, Sim));
        UcAdmission Adm = UCSim::Record<UcAdmission>();
        TestEqual(TEXT("submit on A"), A->Submit(UC_THRUST, 1, 500, 0, Adm, St->Request), uint32(UC_OK));
        TestEqual(TEXT("admitted on A"), Adm.code, uint32(UC_ACCEPTED));
    });
    Step(this, TEXT("A applied its thrust"), 30, [St] {
        const UUCSimSubsystem* A = SimOf(St->A.Get());
        const FUCSimRequest* Q = A ? A->FindRequest(1, St->Request) : nullptr;
        return Q && Q->Terminals > 0 && A->View().Tick > int64(Q->TerminalTick);
    });
    Do([this, St] {
        const UUCSimSubsystem* A = SimOf(St->A.Get());
        const UUCSimSubsystem* B = SimOf(St->B.Get());
        if (!A || !B) return;
        TestEqual(TEXT("A's receipt"), A->FindRequest(1, St->Request)->Terminal, uint32(UC_APPLIED));
        TestEqual(TEXT("A's body 1 took the thrust"), A->View().Bodies[0].VxMmS, int64(560));
        TestEqual(TEXT("B's body 1 untouched"), B->View().Bodies[0].VxMmS, int64(60));
        TestNull(TEXT("B never saw A's request"), B->FindRequest(1, St->Request));
        TestEqual(TEXT("no torn view in A"), A->TornViews(), 0);
        TestEqual(TEXT("no torn view in B"), B->TornViews(), 0);
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("two clients end"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIERestartAfterBusyTest, "UnrealCitizen.Sim.PIE.RestartAfterBusy", Flags)
bool FUCSimPIERestartAfterBusyTest::RunTest(const FString&)
{
    // A frame batch kept after busy submits must not reach the next session, whose request ids start again at one.
    struct FState
    {
        TWeakObjectPtr<UWorld> World;
        uint64 Generation = 0;
    };
    const TSharedRef<FState> St = MakeShared<FState>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(this, TEXT("session ticking"), 120, [St] {
        const TArray<UWorld*> W = PieWorlds();
        const UUCSimSubsystem* S = W.Num() == 1 ? SimOf(W[0]) : nullptr;
        if (!S || S->View().Tick < 30) return false;
        St->World = W[0];
        return true;
    });
    Do([St] {
        UUCSimSubsystem* S = SimOf(St->World.Get());
        Of(S)->InjectBusySubmits(1000000);
        S->SetDriver(true);
    });
    Step(this, TEXT("a batch kept by busy submits"), 30, [St] {
        const UUCSimSubsystem* S = SimOf(St->World.Get());
        return S && S->PendingFrameCommands() >= 5;
    });
    Do([this, St] {
        UUCSimSubsystem* S = SimOf(St->World.Get());
        if (!S) return;
        const int32 Kept = S->PendingFrameCommands();
        St->Generation = S->Generation();
        TestEqual(TEXT("nothing recorded while busy but the toy content's creates"), S->RequestCount(), 3);
        TestTrue(TEXT("restart"), EntryRestart(S));
        // The old batch is discarded; the new session opened busy, so its toy content (three creates) waits for the next
        // frame's batch instead of being lost (WP-F1).
        TestEqual(TEXT("only the new session's toy content is kept"), S->PendingFrameCommands(), 3);
        TestEqual(TEXT("a new generation"), S->Generation(), St->Generation + 1);
        Of(S)->InjectBusySubmits(0);
        S->ResetMetrics();
        // A replacement starts without the driver (WP-F9 review r3 #12): it is started again on the new toy session.
        TestFalse(TEXT("the replacement starts without the driver"), S->IsDriving());
        TestTrue(TEXT("the driver started on the new toy session"), S->SetDriver(true));
        AddInfo(FString::Printf(TEXT("UCSIM_RESTART kept=%d generation %llu -> %llu"), Kept, (unsigned long long)St->Generation,
                                (unsigned long long)S->Generation()));
    });
    Step(this, TEXT("thirty new driver samples resolved"), 30, [St] {
        const UUCSimSubsystem* S = SimOf(St->World.Get());
        // Request 1 of lane 1 is the toy content's create (WP-F1); the driver's samples follow it.
        const FUCSimRequest* Q = S ? S->FindRequest(1, 31) : nullptr;
        return Q && Q->Terminals > 0;
    });
    Do([this, St] {
        UUCSimSubsystem* S = SimOf(St->World.Get());
        if (!S) return;
        S->SetDriver(false);
        const FUCSimRequest* Toy = S->FindRequest(1, 1);
        if (TestNotNull(TEXT("the toy create, kept through the busy open"), Toy)) TestEqual(TEXT("the toy create applied"), Toy->Terminal, uint32(UC_APPLIED));
        TestEqual(TEXT("no toy-content failure"), S->ToyContentFailures(), 0);
        const FUCSimRequest* First = S->FindRequest(1, 2); // the driver's first, after the toy content's create
        if (TestNotNull(TEXT("the new session's first request"), First))
        {
            TestEqual(TEXT("admitted"), First->Admission, uint32(UC_ACCEPTED));
            TestEqual(TEXT("applied"), First->Terminal, uint32(UC_APPLIED));
        }
        const TSharedRef<FJsonObject> M = S->MetricsJson();
        const TSharedPtr<FJsonObject> D = M->GetObjectField(TEXT("dispositions"));
        TestFalse(TEXT("no duplicate admission"), D->HasField(TEXT("duplicate")));
        TestEqual(TEXT("no receipt for an unknown request"), int32(M->GetObjectField(TEXT("counts"))->GetNumberField(TEXT("unknown_receipts"))), 0);
        TestEqual(TEXT("no torn view"), S->TornViews(), 0);
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("restart after busy"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIEToyContentPartialTest, "UnrealCitizen.Sim.PIE.ToyContentPartial", Flags)
bool FUCSimPIEToyContentPartialTest::RunTest(const FString&)
{
    // WP-F1: the toy content of a session opened busy. A batch that submits partway and is then busy keeps the rest, and
    // all three creates apply; one that submits partway and then fails discards the rest and counts each discarded create.
    struct FState
    {
        TWeakObjectPtr<UWorld> World;
    };
    const TSharedRef<FState> St = MakeShared<FState>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(this, TEXT("session ticking"), 120, [St] {
        const TArray<UWorld*> W = PieWorlds();
        const UUCSimSubsystem* S = W.Num() == 1 ? SimOf(W[0]) : nullptr;
        if (!S || S->View().Tick < 30) return false;
        St->World = W[0];
        return true;
    });
    Do([this, St] {
        UUCSimSubsystem* S = SimOf(St->World.Get());
        if (!S) return;
        Of(S)->InjectBusySubmits(1);         // the open keeps all three creates
        Of(S)->InjectPartialSubmit(UC_BUSY); // the next batch submits the first, then is busy
        TestTrue(TEXT("restart"), EntryRestart(S));
        TestEqual(TEXT("three creates kept"), S->PendingFrameCommands(), 3);
    });
    Step(this, TEXT("all three toy creates resolved"), 30, [St] {
        const UUCSimSubsystem* S = SimOf(St->World.Get());
        if (!S || S->RecoveringCreates() > 0) return false;
        for (uint64 Lane = 1; Lane <= 3; ++Lane)
        {
            const FUCSimRequest* Q = S->FindRequest(Lane, 1);
            if (!Q || Q->Terminals == 0) return false;
        }
        return true;
    });
    Do([this, St] {
        UUCSimSubsystem* S = SimOf(St->World.Get());
        if (!S) return;
        TestEqual(TEXT("the busy partial submit fired after one command"), S->PartialSubmitsFired(), 1);
        for (uint64 Lane = 1; Lane <= 3; ++Lane)
        {
            const FUCSimRequest* Q = S->FindRequest(Lane, 1);
            if (TestNotNull(FString::Printf(TEXT("create %llu tracked"), (unsigned long long)Lane), Q))
                TestEqual(FString::Printf(TEXT("create %llu applied"), (unsigned long long)Lane), Q->Terminal, uint32(UC_APPLIED));
        }
        TestEqual(TEXT("no failure after a busy partial batch"), S->ToyContentFailures(), 0);
        Of(S)->InjectBusySubmits(1);
        Of(S)->InjectPartialSubmit(UC_STOPPED); // the next batch submits the first, then fails
        TestTrue(TEXT("restart"), EntryRestart(S));
    });
    Step(this, TEXT("the rest discarded and counted"), 30, [St] {
        const UUCSimSubsystem* S = SimOf(St->World.Get());
        return S && S->PendingFrameCommands() == 0 && S->ToyContentFailures() >= 2;
    });
    Do([this, St] {
        UUCSimSubsystem* S = SimOf(St->World.Get());
        if (!S) return;
        TestEqual(TEXT("the failing partial submit fired after one command"), S->PartialSubmitsFired(), 2);
        TestEqual(TEXT("each discarded create counted"), S->ToyContentFailures(), 2);
        TestNotNull(TEXT("the first create was submitted"), S->FindRequest(1, 1));
        TestNull(TEXT("the discarded creates never became requests"), S->FindRequest(3, 1));
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("toy content partial"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIEConsoleRoutingTest, "UnrealCitizen.Sim.PIE.ConsoleRouting", Flags)
bool FUCSimPIEConsoleRoutingTest::RunTest(const FString&)
{
    // The shared plugin's sc.* commands act on the viewer of the world the console runs them in (SCViewerAutomation).
    struct FState
    {
        TWeakObjectPtr<UWorld> A, B;
    };
    const TSharedRef<FState> St = MakeShared<FState>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    auto Viewer = [](UWorld* W) { return W && W->GetGameInstance() ? W->GetGameInstance()->GetSubsystem<USCViewerSubsystem>() : nullptr; };
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(2); });
    Step(this, TEXT("two clients"), 180, [St, Viewer] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2 || !Viewer(W[0]) || !Viewer(W[1])) return false;
        St->A = W[0];
        St->B = W[1];
        return true;
    });
    Do([this, St, Viewer] {
        USCViewerSubsystem* A = Viewer(St->A.Get());
        USCViewerSubsystem* B = Viewer(St->B.Get());
        if (!A || !B) return;
        TestNotNull(TEXT("sc.Camera registered"), IConsoleManager::Get().FindConsoleObject(TEXT("sc.Camera"), false));
        const ESCCameraMode A0 = A->GetCameraMode();
        GEngine->Exec(St->B.Get(), TEXT("sc.Camera fly"));
        TestEqual(TEXT("client B's viewer took the command"), B->GetCameraMode(), ESCCameraMode::Fly);
        TestEqual(TEXT("client A's viewer did not"), A->GetCameraMode(), A0);
        GEngine->Exec(St->A.Get(), TEXT("sc.Camera fly"));
        GEngine->Exec(St->B.Get(), TEXT("sc.Camera orbit"));
        TestEqual(TEXT("client A's viewer took its command"), A->GetCameraMode(), ESCCameraMode::Fly);
        TestEqual(TEXT("client B's viewer took its own"), B->GetCameraMode(), ESCCameraMode::Orbit);
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("console routing end"));
    Do([this] { TestNull(TEXT("unregistered with the last viewer"), IConsoleManager::Get().FindConsoleObject(TEXT("sc.Camera"), false)); });
    return true;
}

namespace
{
/** PIE with one client whose session has ticked a little; World set once it does. */
void StartTicking(FAutomationTestBase* Test, const TSharedRef<TWeakObjectPtr<UWorld>>& World)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(1); });
    Step(Test, TEXT("session ticking"), 120, [World] {
        const TArray<UWorld*> W = PieWorlds();
        const UUCSimSubsystem* S = W.Num() == 1 ? SimOf(W[0]) : nullptr;
        if (!S || S->View().Tick < 30) return false;
        *World = W[0];
        return true;
    });
}
int32 Count(UUCSimSubsystem* S, const TCHAR* Key) { return int32(S->MetricsJson()->GetObjectField(TEXT("counts"))->GetNumberField(Key)); }
FString PrintJson(const TSharedPtr<FJsonObject>& O)
{
    FString Out;
    const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> W = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    FJsonSerializer::Serialize(O.ToSharedRef(), W);
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIEBusyNearCapacityTest, "UnrealCitizen.Sim.PIE.BusyNearCapacity", Flags)
bool FUCSimPIEBusyNearCapacityTest::RunTest(const FString&)
{
    // A busy run accumulates driver samples. Each queued one holds a reserved history slot, so a history near capacity
    // stops the batch instead of admitting commands it cannot record. The batch never grows past the ABI's limit
    // (UC_QUEUE_CAPACITY). Every receipt after the release belongs to a recorded request.
    const TSharedRef<TWeakObjectPtr<UWorld>> World = MakeShared<TWeakObjectPtr<UWorld>>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    StartTicking(this, World);
    Do([World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        Of(S)->SetRequestCapacity(6);
        S->ResetMetrics();
        Of(S)->InjectBusySubmits(1000000);
        S->SetDriver(true);
    });
    Step(this, TEXT("a second of busy submits"), 10, [World, Start = MakeShared<double>(0)] {
        if (*Start == 0) *Start = FPlatformTime::Seconds();
        return FPlatformTime::Seconds() - *Start > 1.0;
    });
    Do([this, World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        TestTrue(FString::Printf(TEXT("the batch stops at the history's room (%d)"), S->PendingFrameCommands()), S->PendingFrameCommands() <= 6);
        TestTrue(TEXT("refused samples counted as history_full"), Count(S, TEXT("history_full")) > 0);
        Of(S)->InjectBusySubmits(0);
    });
    Step(this, TEXT("the kept batch admitted and resolved"), 10, [World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        return S && S->PendingFrameCommands() == 0 && S->FindRequest(1, 6) && S->FindRequest(1, 6)->IsResolved();
    });
    Do([this, World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        TestEqual(TEXT("no receipt without a record"), Count(S, TEXT("unknown_receipts")), 0);
        TestTrue(TEXT("the history stays within capacity"), S->RequestCount() <= 6);
        // Now a long busy run with room to spare: the batch stops at the admission limit.
        Of(S)->SetRequestCapacity(8192);
        S->ResetMetrics();
        Of(S)->InjectBusySubmits(1000000);
    });
    Step(this, TEXT("the batch reaches the admission limit"), 10, [World] {
        const UUCSimSubsystem* S = SimOf(World->Get());
        return S && S->PendingFrameCommands() >= int32(UC_QUEUE_CAPACITY);
    });
    Step(this, TEXT("and stays there"), 10, [World, Start = MakeShared<double>(0)] {
        if (*Start == 0) *Start = FPlatformTime::Seconds();
        return FPlatformTime::Seconds() - *Start > 0.5;
    });
    Do([this, World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        TestEqual(TEXT("never past UC_QUEUE_CAPACITY"), S->PendingFrameCommands(), int32(UC_QUEUE_CAPACITY));
        TestTrue(TEXT("further samples counted as batch_full"), Count(S, TEXT("batch_full")) > 0);
        Of(S)->InjectBusySubmits(0);
    });
    Step(this, TEXT("the long batch drained"), 10, [World] {
        const UUCSimSubsystem* S = SimOf(World->Get());
        return S && S->PendingFrameCommands() == 0;
    });
    Step(this, TEXT("its receipts read"), 10, [World, Start = MakeShared<double>(0)] {
        if (*Start == 0) *Start = FPlatformTime::Seconds();
        return FPlatformTime::Seconds() - *Start > 0.5;
    });
    Do([this, World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        S->SetDriver(false);
        TestEqual(TEXT("no receipt without a record after the long batch"), Count(S, TEXT("unknown_receipts")), 0);
        TestEqual(TEXT("no torn view"), S->TornViews(), 0);
        AddInfo(FString::Printf(TEXT("UCSIM_BUSY retargeted=%d dispositions=%s"), Count(S, TEXT("retargeted")),
                                *PrintJson(S->MetricsJson()->GetObjectField(TEXT("dispositions")))));
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("busy near capacity"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIEResyncLostReceiptTest, "UnrealCitizen.Sim.PIE.ResyncLostReceipt", Flags)
bool FUCSimPIEResyncLostReceiptTest::RunTest(const FString&)
{
    // A request's terminal receipt published while the reader is away longer than the publication history (a 700 ms
    // game-thread stall: about 42 ticks against 32 retained) cannot arrive. The resync resolves it as outcome unknown, so
    // it can be evicted and its waiter is told.
    const TSharedRef<TWeakObjectPtr<UWorld>> World = MakeShared<TWeakObjectPtr<UWorld>>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    const TSharedRef<uint64> Request = MakeShared<uint64>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    StartTicking(this, World);
    Do([this, World, Request] {
        UUCSimSubsystem* S = SimOf(World->Get());
        S->ResetMetrics();
        UcAdmission A = UCSim::Record<UcAdmission>();
        TestEqual(TEXT("submit"), S->Submit(UC_THRUST, 2, 7, 0, A, *Request), uint32(UC_OK));
        TestEqual(TEXT("admitted"), A.code, uint32(UC_ACCEPTED));
        FPlatformProcess::SleepNoStats(0.7f); // the game thread stalls; the scheduler applies the thrust and moves on
    });
    Step(this, TEXT("the request resolved"), 10, [World, Request] {
        const UUCSimSubsystem* S = SimOf(World->Get());
        const FUCSimRequest* Q = S ? S->FindRequest(2, *Request) : nullptr;
        return Q && Q->Terminals > 0;
    });
    Do([this, World, Request] {
        UUCSimSubsystem* S = SimOf(World->Get());
        const FUCSimRequest* Q = S->FindRequest(2, *Request);
        TestTrue(TEXT("the reader resynchronised"), S->Resyncs() >= 1);
        TestEqual(TEXT("its outcome is unknown"), Q->Terminal, UCSim::OutcomeUnknown);
        TestTrue(TEXT("and resolved (evictable)"), Q->IsResolved());
        TestEqual(TEXT("counted"), Count(S, TEXT("outcome_unknown")), 1);
        TestEqual(TEXT("no torn view"), S->TornViews(), 0);
        // The thrust itself was applied: the baseline carries it.
        TestEqual(TEXT("body 2 took the thrust"), S->View().Bodies[1].VxMmS, int64(-60 + 7));
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("resync lost receipt"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIERpcBehindRetainedTest, "UnrealCitizen.Sim.PIE.RpcBehindRetainedSample", Flags)
bool FUCSimPIERpcBehindRetainedTest::RunTest(const FString&)
{
    // An RPC submission for an actor whose older driver sample is kept from a busy frame would be admitted first and turn
    // the kept one into a duplicate. It answers UC_BUSY without taking an id; another actor is not held back.
    const TSharedRef<TWeakObjectPtr<UWorld>> World = MakeShared<TWeakObjectPtr<UWorld>>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    StartTicking(this, World);
    Do([World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        S->ResetMetrics();
        Of(S)->InjectBusySubmits(1000000);
        S->SetDriver(true);
    });
    Step(this, TEXT("a driver sample kept"), 10, [World] {
        const UUCSimSubsystem* S = SimOf(World->Get());
        return S && S->PendingFrameCommands() >= 1;
    });
    Do([this, World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        S->SetDriver(false);
        UcAdmission A = UCSim::Record<UcAdmission>();
        uint64 Id = 0;
        TestEqual(TEXT("same actor behind a kept sample: busy"), S->Submit(UC_THRUST, 1, 3, 0, A, Id), uint32(UC_BUSY));
        TestEqual(TEXT("no id taken"), Id, uint64(0));
        TestEqual(TEXT("another actor goes ahead"), S->Submit(UC_THRUST, 2, 3, 0, A, Id), uint32(UC_OK));
        TestEqual(TEXT("admitted"), A.code, uint32(UC_ACCEPTED));
        Of(S)->InjectBusySubmits(0);
    });
    Step(this, TEXT("the kept samples admitted"), 10, [World] {
        const UUCSimSubsystem* S = SimOf(World->Get());
        return S && S->PendingFrameCommands() == 0;
    });
    Do([this, World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        UcAdmission A = UCSim::Record<UcAdmission>();
        uint64 Id = 0;
        TestEqual(TEXT("then the actor's RPC goes"), S->Submit(UC_THRUST, 1, 3, 0, A, Id), uint32(UC_OK));
        TestEqual(TEXT("admitted after the kept ones"), A.code, uint32(UC_ACCEPTED));
        const TSharedPtr<FJsonObject> D = S->MetricsJson()->GetObjectField(TEXT("dispositions"));
        TestFalse(TEXT("no duplicate admission"), D->HasField(TEXT("duplicate")));
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("rpc behind retained sample"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIEBusyDroppedBaselineTest, "UnrealCitizen.Sim.PIE.BusyDroppedBaseline", Flags)
bool FUCSimPIEBusyDroppedBaselineTest::RunTest(const FString&)
{
    // The Scheduling check's window reads the session's dropped-send total at its start (the baseline) and again at its
    // end. A status answering busy at an edge used to leave the baseline at zero, so the window reported every drop
    // since the session began. Both reads now retry for a few milliseconds; still busy at either edge, the window
    // reports no count (the field is absent, the script prints "not measured"), never a number.
    const TSharedRef<TWeakObjectPtr<UWorld>> World = MakeShared<TWeakObjectPtr<UWorld>>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    const TSharedRef<uint64> Before = MakeShared<uint64>(0), Baseline = MakeShared<uint64>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    StartTicking(this, World);
    // Drops before the window: the game thread sleeps, the latch cannot drain the loopback channel (capacity 32) and
    // the 20 Hz sender drops everything the channel cannot take.
    Do([] { FPlatformProcess::SleepNoStats(2.5f); });
    Step(this, TEXT("the channel drained"), 10, [World, Frames = MakeShared<int32>(0)] {
        if (!SimOf(World->Get())) return false;
        return ++*Frames >= 5; // five latches read the whole backlog; the drops have stopped
    });
    Do([this, World, Before] {
        UUCSimSubsystem* S = SimOf(World->Get());
        UcStatus St = UCSim::Record<UcStatus>();
        // The reference totals use the retrying read too: under load the short read can answer busy.
        TestEqual(TEXT("the session's total reads"), SessionOf(S)->StatusFor(St, 0.005), uint32(UC_OK));
        *Before = St.dropped_sends;
        TestTrue(TEXT("drops before the window"), *Before > 0);
        Of(S)->InjectBusyStatusReads(1); // the scheduler holds the session through the retries
        S->ResetMetrics();
        TestFalse(TEXT("a busy baseline: the window's count is not measured"),
                  S->MetricsJson()->GetObjectField(TEXT("counts"))->HasField(TEXT("dropped_sends")));
    });
    Do([this, World, Baseline] {
        UUCSimSubsystem* S = SimOf(World->Get());
        S->ResetMetrics(); // a measured baseline this time
        UcStatus St = UCSim::Record<UcStatus>();
        TestEqual(TEXT("the baseline reads"), SessionOf(S)->StatusFor(St, 0.005), uint32(UC_OK));
        *Baseline = St.dropped_sends;
        Of(S)->InjectBusyStatusReads(1);
        TestFalse(TEXT("a busy end read: the window's count is not measured"),
                  S->MetricsJson()->GetObjectField(TEXT("counts"))->HasField(TEXT("dropped_sends")));
    });
    Do([] { FPlatformProcess::SleepNoStats(2.5f); }); // the window itself: the same stall, drops inside it
    Step(this, TEXT("the channel drained again"), 10, [World, Frames = MakeShared<int32>(0)] {
        if (!SimOf(World->Get())) return false;
        return ++*Frames >= 5;
    });
    Do([this, World, Before, Baseline] {
        UUCSimSubsystem* S = SimOf(World->Get());
        const TSharedPtr<FJsonObject> C = S->MetricsJson()->GetObjectField(TEXT("counts"));
        TestTrue(TEXT("a measured window reports its count"), C->HasField(TEXT("dropped_sends")));
        const uint64 Window = uint64(C->GetNumberField(TEXT("dropped_sends")));
        UcStatus St = UCSim::Record<UcStatus>();
        TestEqual(TEXT("the end read"), SessionOf(S)->StatusFor(St, 0.005), uint32(UC_OK));
        TestTrue(TEXT("the window saw its own drops"), Window > 0);
        TestEqual(TEXT("the window's count, not the session's"), Window, St.dropped_sends - *Baseline);
        TestTrue(TEXT("never the session's whole total"), Window < St.dropped_sends);
        AddInfo(FString::Printf(TEXT("UCSIM_DROPPED before=%llu baseline=%llu window=%llu total=%llu"),
                                (unsigned long long)*Before, (unsigned long long)*Baseline, (unsigned long long)Window,
                                (unsigned long long)St.dropped_sends));
    });
    Do([this, World] {
        UUCSimSubsystem* S = SimOf(World->Get());
        // A window whose session changes inside it: its baseline belongs to the session that ended, and the new one
        // counts from zero (before: 0 - the old baseline wrapped in uint64 and the window wrote 1.8e19). That window
        // reports no count; a reset in the new session measures again.
        S->ResetMetrics();
        TestTrue(TEXT("restart"), EntryRestart(S));
        TestFalse(TEXT("a window whose session changed: the count is not measured"),
                  S->MetricsJson()->GetObjectField(TEXT("counts"))->HasField(TEXT("dropped_sends")));
        S->ResetMetrics();
        UcStatus St = UCSim::Record<UcStatus>();
        TestEqual(TEXT("the new session's baseline reads"), SessionOf(S)->StatusFor(St, 0.005), uint32(UC_OK));
        const TSharedPtr<FJsonObject> C = S->MetricsJson()->GetObjectField(TEXT("counts"));
        TestTrue(TEXT("a reset in the new session measures again"), C->HasField(TEXT("dropped_sends")));
        TestEqual(TEXT("the new window counts only the new session"), uint64(C->GetNumberField(TEXT("dropped_sends"))), uint64(0));
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("busy dropped baseline"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIESubmitBeforeFirstLatchTest, "UnrealCitizen.Sim.PIE.SubmitBeforeFirstLatch", Flags)
bool FUCSimPIESubmitBeforeFirstLatchTest::RunTest(const FString&)
{
    // A command submitted right after the session opens applies before the first latch, whose fresh cursor reads the
    // latest baseline (UC_OK) without the receipt. The first read reconciles it like a resync: outcome unknown, not
    // pending forever.
    const TSharedRef<TWeakObjectPtr<UWorld>> World = MakeShared<TWeakObjectPtr<UWorld>>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    const TSharedRef<uint64> Request = MakeShared<uint64>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    StartTicking(this, World);
    Do([this, World, Request] {
        UUCSimSubsystem* S = SimOf(World->Get());
        TestTrue(TEXT("restart"), EntryRestart(S)); // a fresh session, not yet latched
        UcAdmission A = UCSim::Record<UcAdmission>();
        TestEqual(TEXT("submit before the first latch"), S->Submit(UC_THRUST, 2, 9, 0, A, *Request), uint32(UC_OK));
        TestEqual(TEXT("admitted"), A.code, uint32(UC_ACCEPTED));
        FPlatformProcess::SleepNoStats(0.1f); // the target tick and a few more pass before the first latch
    });
    Step(this, TEXT("the request resolved"), 10, [World, Request] {
        const UUCSimSubsystem* S = SimOf(World->Get());
        const FUCSimRequest* Q = S ? S->FindRequest(2, *Request) : nullptr;
        return Q && Q->Terminals > 0;
    });
    Do([this, World, Request] {
        UUCSimSubsystem* S = SimOf(World->Get());
        TestEqual(TEXT("its receipt predates the first baseline: outcome unknown"), S->FindRequest(2, *Request)->Terminal, UCSim::OutcomeUnknown);
        TestEqual(TEXT("the baseline shows the thrust"), S->View().Bodies[1].VxMmS, int64(-60 + 9));
        TestEqual(TEXT("no resync involved"), S->Resyncs(), 0);
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("submit before first latch"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPIEPinnedWaitTest, "UnrealCitizen.Sim.PIE.PinnedWaitSurvivesEviction", Flags)
bool FUCSimPIEPinnedWaitTest::RunTest(const FString&)
{
    // A request with a registered waiter (as /sim/wait pins it) keeps its record after it resolves, while later
    // submissions at a full history evict around it.
    const TSharedRef<TWeakObjectPtr<UWorld>> World = MakeShared<TWeakObjectPtr<UWorld>>();
    const TSharedRef<int32> BaseSim = MakeShared<int32>(0);
    const TSharedRef<uint64> Request = MakeShared<uint64>(0);
    const TSharedRef<uint64> Last = MakeShared<uint64>(0);
    Do([BaseSim] {
        int32 P = 0;
        Threads(P, *BaseSim);
    });
    StartTicking(this, World);
    Do([this, World, Request] {
        UUCSimSubsystem* S = SimOf(World->Get());
        Of(S)->SetRequestCapacity(3);
        UcAdmission A = UCSim::Record<UcAdmission>();
        TestEqual(TEXT("submit"), S->Submit(UC_THRUST, 2, 1, 0, A, *Request), uint32(UC_OK));
        TestTrue(TEXT("a waiter holds it"), Of(S)->PinRequest(2, *Request));
    });
    Step(this, TEXT("it resolved"), 10, [World, Request] {
        const UUCSimSubsystem* S = SimOf(World->Get());
        const FUCSimRequest* Q = S ? S->FindRequest(2, *Request) : nullptr;
        return Q && Q->Terminals > 0;
    });
    // Fill the history past capacity with resolved requests, one at a time.
    for (int32 I = 0; I < 6; ++I)
    {
        Do([this, World, Last] {
            UcAdmission A = UCSim::Record<UcAdmission>();
            TestEqual(TEXT("submit"), SimOf(World->Get())->Submit(UC_THRUST, 2, 1, 0, A, *Last), uint32(UC_OK));
        });
        Step(this, TEXT("that one resolved"), 10, [World, Last] {
            const UUCSimSubsystem* S = SimOf(World->Get());
            const FUCSimRequest* Q = S ? S->FindRequest(2, *Last) : nullptr;
            return Q && Q->IsResolved();
        });
    }
    Do([this, World, Request] {
        UUCSimSubsystem* S = SimOf(World->Get());
        TestTrue(TEXT("the history stayed within capacity"), S->RequestCount() <= 3);
        const FUCSimRequest* Q = S->FindRequest(2, *Request);
        if (TestNotNull(TEXT("the waited request is still there"), Q)) TestEqual(TEXT("with its outcome"), Q->Terminal, uint32(UC_APPLIED));
        TestNull(TEXT("an unpinned older one was evicted"), S->FindRequest(2, *Request + 1));
        Of(S)->UnpinRequest(2, *Request);
    });
    Do([] { GEditor->RequestEndPlayMap(); });
    ExpectClean(this, BaseSim, TEXT("pinned wait"));
    return true;
}
#endif
