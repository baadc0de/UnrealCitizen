// Automation tests of the mobiGlas model's refresh (SCBridge.UI.MobiGlasModel.*): route requests issued with no cargo
// source are dropped (GAME-10), and the per-frame drone and moving-box views are read only while something can move
// (GAME-7). The source here is a counting fake: no cargo, no game data.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Cargo/SCCargoSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "SCViewerSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "SCCargoViewSource.h"
#include "SCMobiGlasModel.h"

namespace
{
constexpr EAutomationTestFlags ModelTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** A source with one docked drone; counts what the model reads and what it submits. */
struct FCountingSource : ISCCargoViewSource
{
    bool bActivity = false;
    int32 Revision = 1;
    mutable int32 DroneReads = 0, MovingReads = 0;
    int32 Submits = 0, Cancels = 0;
    TArray<FSCCargoBoxView> Moving;
    virtual bool IsPreview() const override { return true; }
    virtual int32 GetRevision() const override { return Revision; }
    virtual TArray<FSCCargoGridView> GetGrids(const FVector&, float) const override { return {}; }
    virtual float GetNearbyRadiusM() const override { return 0; }
    virtual TArray<FSCCargoCommodityView> GetCommodities(const TArray<int32>&) const override { return {}; }
    virtual TArray<FSCCargoDroneView> GetDrones() const override
    {
        ++DroneReads;
        FSCCargoDroneView D;
        D.DroneId = 1;
        return {D};
    }
    virtual TArray<FSCCargoJobView> GetJobs() const override { return {}; }
    virtual TArray<FSCCargoBoxView> GetMovingBoxes() const override
    {
        ++MovingReads;
        return Moving;
    }
    virtual bool HasActivity() const override { return bActivity; }
    virtual FSCCargoTransferPreview Preview(const FSCCargoTransferRequest&) const override { return {}; }
    virtual int32 Submit(const FSCCargoTransferRequest&, FText&) override { return ++Submits; }
    virtual bool Cancel(int32) override { return ++Cancels > 0; }
    virtual bool RequestGridAccess(int32, bool, FText&) override { return false; }
};

/** One model refresh on a frame of its own (the model refreshes once per frame). */
void Frame(FSCMobiGlasModel& Model, float Delta)
{
    ++GFrameCounter;
    Model.Refresh(Delta);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMobiGlasStaleRequestsTest, "SCBridge.UI.MobiGlasModel.StaleRequests", ModelTestFlags)
bool FSCMobiGlasStaleRequestsTest::RunTest(const FString&)
{
    // No cargo source: the editor has no game viewport world, and no preview is on.
    TUniquePtr<ISCCargoViewSource> Before = SCCargoUI::SwapSourceForTest(nullptr);
    const FSCMobiGlasRequests Saved = FSCMobiGlasRequests::Get();
    const uint64 FrameBefore = GFrameCounter;
    ON_SCOPE_EXIT
    {
        SCCargoUI::SwapSourceForTest(MoveTemp(Before));
        FSCMobiGlasRequests::Get() = Saved;
        GFrameCounter = FrameBefore;
    };
    FSCMobiGlasRequests& Requests = FSCMobiGlasRequests::Get();
    FSCMobiGlasModel Model(nullptr);
    Requests.bConfirm = true;
    Requests.From = FString(TEXT("ship"));
    Requests.To = FString(TEXT("elevator"));
    Requests.Amount = 8;
    Requests.CancelJob = 3;
    Requests.App = FString(TEXT("garage")); // the app rail's, not the model's: left alone
    Frame(Model, 0.016f);
    TestFalse(TEXT("no source"), Model.HasSource());
    TestFalse(TEXT("a confirm with no source is dropped"), Requests.bConfirm);
    TestFalse(TEXT("... and the endpoints"), Requests.From.IsSet() || Requests.To.IsSet());
    TestFalse(TEXT("... the amount and the cancel"), Requests.Amount.IsSet() || Requests.CancelJob.IsSet());
    TestTrue(TEXT("a request the model does not consume stays"), Requests.App.IsSet());
    // A source appears: nothing latched fires against it.
    FCountingSource* Source = new FCountingSource;
    SCCargoUI::SwapSourceForTest(TUniquePtr<ISCCargoViewSource>(Source));
    Frame(Model, 0.016f);
    TestTrue(TEXT("the source is taken"), Model.HasSource());
    TestEqual(TEXT("nothing submitted"), Source->Submits, 0);
    TestEqual(TEXT("nothing cancelled"), Source->Cancels, 0);
    // A request issued now is applied, once.
    Requests.CancelJob = 3;
    Frame(Model, 0.016f);
    TestEqual(TEXT("a live request is applied"), Source->Cancels, 1);
    Frame(Model, 0.016f);
    TestEqual(TEXT("... once"), Source->Cancels, 1);
    return !HasAnyErrors();
}

// Route commands between sessions (cross-review round 3): a model command issued while there is no cargo source is
// refused at once, so the next session's source never consumes it; one accepted in another world is not applied by a
// refresh in this one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMobiGlasSessionRequestsTest, "SCBridge.UI.MobiGlasModel.SessionRequests", ModelTestFlags)
bool FSCMobiGlasSessionRequestsTest::RunTest(const FString&)
{
    TUniquePtr<ISCCargoViewSource> Before = SCCargoUI::SwapSourceForTest(nullptr);
    const FSCMobiGlasRequests Saved = FSCMobiGlasRequests::Get();
    const uint64 FrameBefore = GFrameCounter;
    UWorld* Other = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT
    {
        SCCargoUI::SwapSourceForTest(MoveTemp(Before));
        FSCMobiGlasRequests::Get() = Saved;
        GFrameCounter = FrameBefore;
        Other->DestroyWorld(false);
    };
    auto Command = [this](const TCHAR* Name, const TCHAR* Arg, UWorld* World) {
        IConsoleObject* Object = IConsoleManager::Get().FindConsoleObject(Name);
        IConsoleCommand* Cmd = Object ? Object->AsCommand() : nullptr;
        if (!TestNotNull(FString(TEXT("the command ")) + Name, Cmd)) return;
        Cmd->Execute(TArray<FString>{FString(Arg)}, World, *GLog);
    };
    FSCMobiGlasRequests& Requests = FSCMobiGlasRequests::Get();
    Requests.ClearModelRequests();
    FSCMobiGlasModel Model(nullptr);
    // Between sessions: no cargo source, no refresh. The command is refused when it is issued.
    Command(TEXT("sc.MobiGlas.CancelJob"), TEXT("3"), nullptr);
    TestFalse(TEXT("a cancel issued with no cargo is not queued"), Requests.CancelJob.IsSet());
    // The next session's source appears before the first refresh: nothing latched fires against it.
    FCountingSource* Source = new FCountingSource;
    SCCargoUI::SwapSourceForTest(TUniquePtr<ISCCargoViewSource>(Source));
    Frame(Model, 0.016f);
    TestEqual(TEXT("the new source's first refresh cancels nothing"), Source->Cancels, 0);
    // With the source there, a command is queued and applied once.
    Command(TEXT("sc.MobiGlas.CancelJob"), TEXT("4"), nullptr);
    TestTrue(TEXT("a cancel issued with cargo is queued"), Requests.CancelJob.IsSet());
    Frame(Model, 0.016f);
    TestEqual(TEXT("... and applied"), Source->Cancels, 1);
    Frame(Model, 0.016f);
    TestEqual(TEXT("... once"), Source->Cancels, 1);
    // A command issued in another world is not applied by a refresh in this one; it stays for that world's model (another
    // live client's, cross-review round 4: ClientWorlds).
    Command(TEXT("sc.MobiGlas.CancelJob"), TEXT("5"), Other);
    Frame(Model, 0.016f);
    TestEqual(TEXT("a cancel issued in another world is not applied here"), Source->Cancels, 1);
    TestTrue(TEXT("... nor consumed"), Requests.CancelJob.IsSet());
    return !HasAnyErrors();
}

// Two clients (cross-review round 4), each model owned by its own viewer in its own game world, with the real cargo
// subsystem adapters (no preview source): each model's source acts on its own world's cargo; client B's route command,
// queued while A's form is open, leaves A's source on A's cargo; A's refresh does not take B's request, B's does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMobiGlasClientWorldsTest, "SCBridge.UI.MobiGlasModel.ClientWorlds", ModelTestFlags)
bool FSCMobiGlasClientWorldsTest::RunTest(const FString&)
{
    TUniquePtr<ISCCargoViewSource> Before = SCCargoUI::SwapSourceForTest(nullptr); // the real adapters only
    const FSCMobiGlasRequests Saved = FSCMobiGlasRequests::Get();
    const uint64 FrameBefore = GFrameCounter;
    // A client: a game world with its cargo subsystem, a game instance whose world it is, and that instance's viewer.
    struct FClient
    {
        UWorld* World = nullptr;
        TStrongObjectPtr<UGameInstance> Instance;
        TStrongObjectPtr<USCViewerSubsystem> Viewer;
    };
    FClient Clients[2];
    for (FClient& C : Clients)
    {
        C.World = UWorld::CreateWorld(EWorldType::Game, false);
        C.Instance.Reset(NewObject<UGameInstance>(GEngine));
        FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
        Context.OwningGameInstance = C.Instance.Get();
        Context.SetCurrentWorld(C.World); // the instance's world (UGameInstance::OnWorldChanged)
        C.Viewer.Reset(NewObject<USCViewerSubsystem>(C.Instance.Get())); // not initialized: its world is the instance's
    }
    ON_SCOPE_EXIT
    {
        SCCargoUI::SwapSourceForTest(MoveTemp(Before));
        FSCMobiGlasRequests::Get() = Saved;
        GFrameCounter = FrameBefore;
        for (FClient& C : Clients)
        {
            C.Viewer.Reset();
            if (FWorldContext* Context = const_cast<FWorldContext*>(GEngine->GetWorldContextFromWorld(C.World))) Context->OwningGameInstance = nullptr;
            C.Instance->OnWorldChanged(C.World, nullptr); // the instance lets go of the context
            GEngine->DestroyWorldContext(C.World);
            C.World->DestroyWorld(false);
        }
    };
    UWorld* const WorldA = Clients[0].World;
    UWorld* const WorldB = Clients[1].World;
    const UObject* CargoA = WorldA->GetSubsystem<USCCargoSubsystem>();
    const UObject* CargoB = WorldB->GetSubsystem<USCCargoSubsystem>();
    if (!TestNotNull(TEXT("client A's cargo"), CargoA) || !TestNotNull(TEXT("client B's cargo"), CargoB)) return false;
    TestTrue(TEXT("each viewer's world is its client's"), Clients[0].Viewer->GetWorld() == WorldA && Clients[1].Viewer->GetWorld() == WorldB);
    FSCMobiGlasRequests& Requests = FSCMobiGlasRequests::Get();
    Requests.ClearModelRequests();
    FSCMobiGlasModel ModelA(Clients[0].Viewer.Get()), ModelB(Clients[1].Viewer.Get());
    Frame(ModelB, 0.016f);
    Frame(ModelA, 0.016f); // A refreshed last
    TestTrue(TEXT("A's model acts on A's cargo"), ModelA.HasSource() && SCCargoUI::SourceTargetForTest(ModelA.GetSource()) == CargoA);
    TestTrue(TEXT("B's model acts on B's cargo"), ModelB.HasSource() && SCCargoUI::SourceTargetForTest(ModelB.GetSource()) == CargoB);
    // B issues a route command while A's form is open: A's buttons still act on A's cargo.
    IConsoleObject* Object = IConsoleManager::Get().FindConsoleObject(TEXT("sc.MobiGlas.From"));
    IConsoleCommand* From = Object ? Object->AsCommand() : nullptr;
    if (!TestNotNull(TEXT("sc.MobiGlas.From"), From)) return false;
    From->Execute(TArray<FString>{FString(TEXT("ship"))}, WorldB, *GLog);
    TestTrue(TEXT("B's command is queued"), Requests.From.IsSet());
    TestTrue(TEXT("queuing B's command leaves A's source on A's cargo"), SCCargoUI::SourceTargetForTest(ModelA.GetSource()) == CargoA);
    // A's refresh (its owning world is A) does not take B's request; B's refresh does.
    Frame(ModelA, 0.016f);
    TestTrue(TEXT("A's refresh leaves B's request queued"), Requests.From.IsSet());
    TestTrue(TEXT("... and A's source still on A's cargo"), SCCargoUI::SourceTargetForTest(ModelA.GetSource()) == CargoA);
    Frame(ModelB, 0.016f);
    TestFalse(TEXT("B's refresh takes it"), Requests.From.IsSet());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMobiGlasIdlePollTest, "SCBridge.UI.MobiGlasModel.IdlePoll", ModelTestFlags)
bool FSCMobiGlasIdlePollTest::RunTest(const FString&)
{
    FCountingSource* Source = new FCountingSource;
    TUniquePtr<ISCCargoViewSource> Before = SCCargoUI::SwapSourceForTest(TUniquePtr<ISCCargoViewSource>(Source));
    const uint64 FrameBefore = GFrameCounter;
    ON_SCOPE_EXIT
    {
        SCCargoUI::SwapSourceForTest(MoveTemp(Before));
        GFrameCounter = FrameBefore;
    };
    FSCMobiGlasModel Model(nullptr); // closed: no viewer, no menu
    TestFalse(TEXT("the mobiGlas is closed"), Model.IsOpen());
    // The first refreshes read everything (a new source), then settle.
    Frame(Model, 0.01f);
    Frame(Model, 0.01f);
    TestTrue(TEXT("the drones are read at the start"), Source->DroneReads >= 1 && Model.GetDrones().Num() == 1);
    // Idle and closed: 50 frames (0.5 s, under the slow timer) read no drone or box view.
    int32 Reads = Source->DroneReads, Polls = Model.GetMovementPolls();
    for (int32 I = 0; I < 50; ++I) Frame(Model, 0.01f);
    TestEqual(TEXT("idle frames build no drone views"), Source->DroneReads, Reads);
    TestEqual(TEXT("... nor moving-box views"), Source->MovingReads, Reads);
    TestEqual(TEXT("... the model polled nothing"), Model.GetMovementPolls(), Polls);
    TestEqual(TEXT("the drones it has stay listed"), Model.GetDrones().Num(), 1);
    // A job starts: its box is in the model on that very frame.
    Source->bActivity = true;
    Source->Moving.AddDefaulted();
    Frame(Model, 0.01f);
    TestEqual(TEXT("read on the frame activity starts"), Source->DroneReads, Reads + 1);
    TestEqual(TEXT("the moving box is there on that frame"), Model.GetMovingBoxes().Num(), 1);
    Frame(Model, 0.01f);
    TestEqual(TEXT("and on every frame while it lasts"), Source->DroneReads, Reads + 2);
    // It ends: one more read (the final state, not a stale box), then idle again.
    Source->bActivity = false;
    Source->Moving.Reset();
    Frame(Model, 0.01f);
    TestEqual(TEXT("one read after activity ends"), Source->DroneReads, Reads + 3);
    TestEqual(TEXT("no stale moving box"), Model.GetMovingBoxes().Num(), 0);
    Reads = Source->DroneReads;
    for (int32 I = 0; I < 20; ++I) Frame(Model, 0.01f);
    TestEqual(TEXT("idle again"), Source->DroneReads, Reads);
    // The slow timer and a revision step still read them (a source whose activity flag missed something recovers).
    for (int32 I = 0; I < 250; ++I) Frame(Model, 0.01f);
    TestTrue(TEXT("the slow timer reads them"), Source->DroneReads > Reads);
    Reads = Source->DroneReads;
    ++Source->Revision;
    Frame(Model, 0.01f);
    TestEqual(TEXT("a revision step reads them"), Source->DroneReads, Reads + 1);
    return !HasAnyErrors();
}
#endif // WITH_DEV_AUTOMATION_TESTS
