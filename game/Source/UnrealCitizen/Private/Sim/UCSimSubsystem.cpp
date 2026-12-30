// WP-N1b: the game instance's ucsim session (UCSimSubsystem.h).
#include "Sim/UCSimSubsystem.h"
#include "Sim/UCSimDebugActor.h"
#include "SCFirstPersonCharacter.h"
#include "SCVehicle.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "Misc/Parse.h"
#include "Async/Async.h"
#include "Misc/FileHelper.h"
#include "Sim/UCGrantSubsystem.h"
#include "SCViewerSubsystem.h"
#include "SCVehicleInstances.h"
#include "UCScenarioSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCSimSession, Log, All);

namespace
{
constexpr int32 SampleHistory = 16;
/** The actors the process's game instances hold (one each, for the instance's lifetime). */
TSet<uint64> GActors;
bool GToyForTests = false;
const FName ProducerToy(TEXT("toy_content")), ProducerDriver(TEXT("driver")), ProducerRpc(TEXT("rpc"));
/** §3.1: 64 bits from the platform's cryptographic generator (UuidCreate's random version-4 UUID on Windows), never zero. */
TArray<uint64> GForcedShipIds;
uint64 FreshShipId()
{
    if (!GForcedShipIds.IsEmpty())
    {
        const uint64 Forced = GForcedShipIds[0];
        GForcedShipIds.RemoveAt(0);
        if (Forced) return Forced;
    }
    for (;;)
    {
        const FGuid G = FGuid::NewGuid();
        const uint64 Id = (uint64(G.A) << 32 | uint64(G.B)) ^ (uint64(G.C) << 32 | uint64(G.D));
        if (Id) return Id;
    }
}
constexpr int32 AdHocDraws = 4;
const FName ProducerShips(TEXT("sim_ship"));
bool ParseDigest(const FString& Hex, uint8 (&Out)[32])
{
    if (Hex.Len() != 64) return false;
    for (int32 I = 0; I < 32; ++I)
    {
        const FString Byte = Hex.Mid(2 * I, 2);
        if (!FChar::IsHexDigit(Byte[0]) || !FChar::IsHexDigit(Byte[1])) return false;
        Out[I] = uint8(FParse::HexNumber(*Byte));
    }
    return true;
}
using FReqKey = TPair<uint64, uint64>;

double Percentile(const TArray<double>& Sorted, double P)
{
    if (Sorted.IsEmpty()) return 0;
    // Nearest rank.
    const int32 Rank = FMath::Clamp(int32(FMath::CeilToDouble(P / 100.0 * Sorted.Num())) - 1, 0, Sorted.Num() - 1);
    return Sorted[Rank];
}

TSharedRef<FJsonObject> StatusJson(FUCSimSession* Session)
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    if (!Session) return O;
    UcStatus S;
    const uint32 Rc = Session->Status(S);
    O->SetStringField(TEXT("code"), UCSim::CodeName(Rc));
    if (Rc != UC_OK) return O;
    O->SetNumberField(TEXT("mode"), S.mode);
    O->SetBoolField(TEXT("stopped"), S.stopped != 0);
    O->SetStringField(TEXT("terminal_error"), UCSim::CodeName(S.terminal_error));
    O->SetNumberField(TEXT("pending"), S.pending);
    O->SetNumberField(TEXT("connection"), S.connection);
    O->SetNumberField(TEXT("lease"), S.lease);
    O->SetNumberField(TEXT("tick"), double(S.tick));
    O->SetNumberField(TEXT("now_ns"), double(S.now_ns));
    O->SetNumberField(TEXT("publication_age_ms"), double(S.publication_age_ns) / 1e6);
    O->SetNumberField(TEXT("dropped_sends"), double(S.dropped_sends));
    O->SetNumberField(TEXT("last_tick_lateness_ms"), double(S.last_tick_lateness_ns) / 1e6);
    return O;
}
} // namespace

TSharedRef<FJsonObject> FUCSimSeries::Summary() const
{
    TArray<double> Sorted = Values;
    Sorted.Sort();
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("count"), Sorted.Num());
    double Sum = 0;
    for (const double V : Sorted) Sum += V;
    O->SetNumberField(TEXT("mean"), Sorted.IsEmpty() ? 0 : Sum / Sorted.Num());
    O->SetNumberField(TEXT("p50"), Percentile(Sorted, 50));
    O->SetNumberField(TEXT("p95"), Percentile(Sorted, 95));
    O->SetNumberField(TEXT("p99"), Percentile(Sorted, 99));
    O->SetNumberField(TEXT("max"), Sorted.IsEmpty() ? 0 : Sorted.Last());
    O->SetNumberField(TEXT("min"), Sorted.IsEmpty() ? 0 : Sorted[0]);
    return O;
}

UUCSimSubsystem* UUCSimSubsystem::Get(const UObject* WorldContext)
{
    const UWorld* W = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
    const UGameInstance* GI = W ? W->GetGameInstance() : nullptr;
    return GI ? GI->GetSubsystem<UUCSimSubsystem>() : nullptr;
}

bool UUCSimSubsystem::GrantsEnabled()
{
    return !IsRunningCommandlet() && !IsRunningDedicatedServer() && !FParse::Param(FCommandLine::Get(), TEXT("UCNoSim")) &&
           !FParse::Param(FCommandLine::Get(), TEXT("UCNoGrants"));
}
bool UUCSimSubsystem::ToyContentEnabled() { return GToyForTests || FParse::Param(FCommandLine::Get(), TEXT("UCSimToy")); }
void UUCSimSubsystem::SetToyForTests(bool bOn) { GToyForTests = bOn; }
void UUCSimSubsystem::ForceShipIdsForTests(TArray<uint64> Ids) { GForcedShipIds = MoveTemp(Ids); }
namespace
{
uint32 GRefuseOpenCode = 0;
bool bGRefuseOpenSync = false;
} // namespace
bool bGPoisonCancelledClose = false;
void UUCSimSubsystem::PoisonNextCancelledCloseForTests(bool bOn) { bGPoisonCancelledClose = bOn; }
uint32 GFailLegacyOpenCode = 0;
void UUCSimSubsystem::FailNextLegacyOpenForTests(uint32 Code) { GFailLegacyOpenCode = Code; }
uint64 UUCSimSubsystem::NextDeliveryOrder()
{
    static uint64 Order = 0; // the game thread's: every instance's deliveries in one order (each instance drains its own)
    return ++Order;
}
void UUCSimSubsystem::RefuseNextOpenForTests(uint32 Code, bool bSync)
{
    GRefuseOpenCode = Code;
    bGRefuseOpenSync = bSync;
}
uint64 UUCSimSubsystem::ReplacementOf(uint64 Token) const
{
    // Followed to the latest draw: each redraw replaces the one before it.
    uint64 Latest = 0;
    for (const uint64* Next = Replacements.Find(Token); Next; Next = Replacements.Find(*Next)) Latest = *Next;
    return Latest;
}
bool UUCSimSubsystem::LegacyFixture()
{
    FString Mode;
    return FParse::Value(FCommandLine::Get(), TEXT("UCSessionMode="), Mode) && Mode.Equals(TEXT("Legacy"), ESearchCase::IgnoreCase);
}

bool UUCSimSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    // A game instance of a game, standalone or PIE client; not commandlets (prep) or -UCNoSim.
    return !IsRunningCommandlet() && !IsRunningDedicatedServer() && !FParse::Param(FCommandLine::Get(), TEXT("UCNoSim")) && Super::ShouldCreateSubsystem(Outer);
}

void UUCSimSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // The persistent actor (WP-F9 §2.2: 1 + PIE instance, the first free one), stable across this instance's sessions.
    if (GrantsEnabled())
    {
        const FWorldContext* Context = GetGameInstance()->GetWorldContext();
        const uint64 Base = 1 + uint64(FMath::Max(0, Context ? Context->PIEInstance : 0));
        for (uint64 Candidate = Base; Candidate < Base + 16 && !ActorId; ++Candidate)
            if (!GActors.Contains(Candidate)) ActorId = Candidate;
        if (ActorId) GActors.Add(ActorId);
    }
    Open();
    EndFrameHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &UUCSimSubsystem::EndFrame);
    StallTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UUCSimSubsystem::TickStalls), 0.f);
    ResetMetrics();
}

void UUCSimSubsystem::Deinitialize()
{
    FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
    FTSTicker::GetCoreTicker().RemoveTicker(StallTicker);
    if (AUCSimDebugActor* D = Debug.Get()) D->Destroy();
    // Review r7 #1, #2: the coordinated shutdown (started by the arbiter's deinitialize when it runs first), then whatever
    // that queued last; the actor id is released only after both.
    {
        FLifecycleEntry Entry(*this, FLifecycleKey(), TEXT("deinitialize")); // review r9 (S1): an allowed caller
        Shutdown();
        ShutdownDrain();
    }
    GActors.Remove(ActorId);
    Super::Deinitialize();
}

UcConfig UUCSimSubsystem::SessionConfig(uint32& OutCode)
{
    OutCode = UC_OK;
    if (!UCSim::Api())
    {
        OutCode = UCSim::ApiCode();
        return UCSim::Record<UcConfig>();
    }
    if (!GrantsEnabled()) return UCSim::ToyConfig(UC_LIVE); // -UCNoGrants: unbound
    if (!ActorId) OutCode = UC_FULL;                        // no free actor (16 game instances)
    const uint64 Token = OutCode == UC_OK ? UCSim::ProcessRegistrar(OutCode) : 0;
    return UCSim::ToyConfig(UC_LIVE, Token, ActorId);
}

bool UUCSimSubsystem::Open()
{
    if (bShuttingDown) return false; // review r7 #1: nothing opens during the shutdown
    // A legacy session on the built-in content (WP-F9 §2.2): bound for this instance's actor unless -UCNoGrants.
    SimEpoch = UCSim::NextSessionEpoch();
    bBundle = false;
    uint32 Code = 0;
    const UcConfig Config = SessionConfig(Code);
    if (GFailLegacyOpenCode && Code == UC_OK) // tests: a refused replacement
    {
        Code = GFailLegacyOpenCode;
        GFailLegacyOpenCode = 0;
    }
    if (Code == UC_OK && !bFailed) Session = FUCSimSession::Create(Config, Code, UCSim::StartLabel());
    LegacyOpenCode = Code;
    return Adopted(Code, TEXT("legacy"));
}

bool UUCSimSubsystem::Adopted(uint32 Code, const TCHAR* What)
{
    bHaveCursor = false;
    LastCursor = UCSim::FreshCursor();
    LastTick = 0;
    Samples.Reset();
    LatestView = FUCSimView();
    Terminal = 0;
    NextId[0] = NextId[1] = 0;
    DriverLastTarget = 0;
    bDriver = false; // a replacement session starts without the driver (review r3 #12)
    // A new epoch: nothing of the previous session (its requests, a batch kept after a busy submit, its timeline, its
    // lanes and placements) can reach this one, whose ids start again at one.
    LaneQueue.Bind(Session.Get(), SimEpoch);
    LaneQueue.NextTarget = [this] { return NextTargetTick(); };
    LaneQueue.ResolvePlacement = [this](uint64 Token, uint64 Lane) { return Ledger.Resolve(Token, Lane); };
    LaneQueue.FailurePending = [this] { return bFailPending; };
    Ledger.FailurePending = [this] { return bFailPending; }; // review r7 #11
    Ledger.Bind(Session.Get(), SimEpoch);
    AdHoc.Reset();
    Replacements.Reset();
    ActorJobs.Reset();
    PresentedProducerNames.Reset();
    Ledger.OnProven = [this](FUCPlacement& P) {
        FActorJob* J = ActorJobs.Find(P.Token);
        if (!J) return false;
        J->bSpawnDue = true;
        return true; // TickActors spawns the actor and builds the rows from it, or the failure tears the placement down
    };
    Ledger.OnStamped = [this](const FUCPlacement& P) {
        if (ASCVehicle* A = PlacementActor(P.Token))
        {
            const FActorJob& J = ActorJobs[P.Token];
            A->GrantShipId = P.Id;
            A->bGrantLocal = false;
            A->StampGrantRegistration(P.Handle, P.Generation, J.SeatLocal); // review r10 #5: stamped with this arbiter session
            A->GrantGate = ESCGrantGate::Open; // registered: its resources take claims under the handle (review r4 #4)
            UE_LOGF(LogUCSimSession, Log, "UCSIM_PLACEMENT actor stamped token=%llu id=%ls generation=%llu handle=%llu actor=%ls %ls", (unsigned long long)P.Token,
                   *UCSim::IdString(P.Id), (unsigned long long)P.Generation, (unsigned long long)P.Handle, *A->GetName(), *J.Report.Summary());
        }
        else if (ActorJobs.Contains(P.Token))
            UE_LOGF(LogUCSimSession, Warning, "UCSIM_PLACEMENT token=%llu id=%ls stamped without its actor (OnBeforeRegister should have refused it)",
                   (unsigned long long)P.Token, *UCSim::IdString(P.Id));
    };
    Ledger.OnGone = [this](const FUCPlacement& P) {
        FActorJob Job;
        const bool bJob = ActorJobs.RemoveAndCopyValue(P.Token, Job);
        if (bJob && Job.Instance > 0)
            PostRemoveInstance(Job.Instance); // review r7 #4: removed (and the viewer notified) at the delivery point
        // §3.1: an ad hoc create DENIED because the id is live draws again (a new id, a new attempt), at most 4 draws.
        FAdHoc A;
        if (!AdHoc.RemoveAndCopyValue(P.Token, A) || P.State != EUCPlacementState::Failed || !P.bIdLive) return;
        if (A.Draws >= AdHocDraws)
        {
            UE_LOGF(LogUCSimSession, Warning, "UCSIM_PLACEMENT ad hoc ship failed after %d draws: %ls", A.Draws, *P.Failure);
            return;
        }
        FString Error;
        const uint64 Next = Ledger.Place(FreshShipId(), A.Create, A.Rows, ProducerShips, Error);
        if (Next)
        {
            AdHoc.Add(Next, {A.Create, A.Rows, A.Draws + 1});
            Replacements.Add(P.Token, Next);
            // Review r2 finding 6: the replacement is presented as the first draw was asked to be (its actor, its production
            // rows): the actor job goes with it, from the start (the denied draw never spawned one).
            if (bJob)
            {
                FActorJob Again;
                Again.Entity = Job.Entity;
                Again.At = Job.At;
                Again.Ordinal = Job.Ordinal;
                Again.bFail = Job.bFail;
                ActorJobs.Add(Next, MoveTemp(Again));
            }
        }
        UE_LOGF(LogUCSimSession, Log, "UCSIM_PLACEMENT ad hoc redraw %d: placement %llu replaces %llu %ls", A.Draws + 1, (unsigned long long)Next,
               (unsigned long long)P.Token, *Error);
    };
    Ledger.OnFailClosed = [this](uint64 Lane, uint64 Request, const FString& Why) {
        // Deferred: the ledger is still running (review r1 finding 1); the latch applies it when the ledger returns.
        RequestFailSession(UC_POISONED, FString::Printf(TEXT("identity invariant on lane %s request %llu: %s"), *UCSim::IdString(Lane), (unsigned long long)Request, *Why));
    };
    LaneQueue.OnTerminal = [this](uint32 Code) { RequestFailSession(Code, TEXT("a submit returned a terminal code")); };
    Ledger.OnTerminal = [this](uint32 Code, const FString& Why) { RequestFailSession(Code, Why); }; // review r9 #14
    // Teardown steps 1 and 3 (§3.5): nothing drives flight input in PR 1; the ship's held grants (its seats, lifts) go,
    // each through the runtime that holds it (review r2 finding 2): the first person's seat runtime releases its seat and
    // stands the character up once the release is decided (a claim in flight is abandoned), the vehicle releases its lifts.
    Ledger.OnLeaving = [this](const FUCPlacement& P) {
        ASCVehicle* A = PlacementActor(P.Token);
        if (!A) return;
        A->GrantGate = ESCGrantGate::Leaving; // no new claim, write or use from here (review r4 #5)
        const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(GetGameInstance()->GetWorld());
        if (ASCFirstPersonCharacter* Me = Viewer ? Viewer->GetFirstPerson() : nullptr) Me->LeaveSeatOn(A);
        A->ReleaseLiftsOnTeardown();
    };
    // The members step and the destroy wait until those releases are decided. A grant under the handle no runtime holds
    // any more (a claim made directly) is released through the arbiter, its holder told.
    Ledger.OnLeavingWait = [this](const FUCPlacement& P, FString& OutWhat) {
        const ASCVehicle* A = PlacementActor(P.Token);
        const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(GetGameInstance()->GetWorld());
        ASCFirstPersonCharacter* Me = Viewer ? Viewer->GetFirstPerson() : nullptr;
        if (A && Me && Me->IsSeatOn(A))
        {
            // Asked again at every latch (review r4 #5): a seat taken after OnLeaving (a claim already decided) leaves too;
            // one already leaving goes on waiting for its release (FSCSeatRuntime::Stop).
            Me->LeaveSeatOn(A);
            OutWhat = TEXT("the first person's seat release");
            return true;
        }
        UUCGrantSubsystem* G = GetGameInstance()->GetSubsystem<UUCGrantSubsystem>();
        if (!G || !P.Handle || !G->HasShipGrants(P.Handle, P.Rows)) return false;
        G->ReleaseShipHandle(P.Handle, P.Rows);
        OutWhat = TEXT("the grants under the ship's handle");
        return true;
    };
    // Before each registration attempt: the placement's actor still stands (an instance the viewer removed or reset
    // since its rows were built tears the incarnation down instead; review r1 finding 3).
    Ledger.OnBeforeRegister = [this](const FUCPlacement& P, FString& OutWhy) {
        const FActorJob* J = ActorJobs.Find(P.Token);
        if (!J) return true; // a placement without an actor (rows given, or no prepared level)
        if (PlacementActor(P.Token)) return true;
        OutWhy = FString::Printf(TEXT("the actor of %s is gone"), *J->Entity);
        return false;
    };
    Requests.Reset();
    ResolvedThisFrame.Reset();
    FrameCommands.Reset();
    Admissions.Reset();
    Timelines.Reset();
    LastSchedule = UCSim::Record<UcSchedule>();
    Scratch = FUCSimPublication();
    Scratch.Frames.Reserve(4);
    Scratch.Entities.Reserve(8);
    Scratch.Receipts.Reserve(64);
    Scratch.Events.Reserve(64);
    // The toy debug content (WP-F1): the session starts with an empty registry; its bodies and seat ship are created under
    // requested ids 1, 2 and 3 at the first admissible tick. Each lane's first request is the create. Whatever a busy
    // session leaves unsubmitted goes with the next frame's batch, in order (Sample); every create is a tracked request,
    // and one not admitted or not applied counts as a toy-content failure.
    ToyFailures = 0;
    Recovering.Reset();
    int32 ToySubmitted = 0, ToyKept = 0;
    if (Session && !bBundle && ToyContentEnabled())
    {
        TArray<UcCommand> Toy = UCSim::ToyContent(NextTargetTick());
        NextId[0] = NextId[1] = 1;
        uint32 Rc = UC_BUSY;
        if (InjectedBusy > 0) --InjectedBusy; // tests: as if the scheduler held the session through the retries
        else ToySubmitted = SubmitOrdered(Toy, Admissions, Rc);
        for (int32 I = 0; I < ToySubmitted; ++I) Record(Toy[I], Admissions[I]);
        if (Rc == UC_OK || Rc == UC_BUSY)
            for (int32 I = ToySubmitted; I < Toy.Num(); ++I) FrameCommands.Add(Toy[I]);
        else ToyFailures += Toy.Num() - ToySubmitted;
        ToyKept = FrameCommands.Num();
    }
    int32 Threads = 0, SimThreads = 0;
    UCSim::CountThreads(Threads, SimThreads);
    const FString OpenLine = FString::Printf(
           TEXT("UCSIM_SESSION open game_instance=%s kind=%s session_epoch=%llu actor=%llu attachment=%s bundle=%s digest=%s seed=%s code=%s toy_content submitted=%d kept=%d failures=%d live_sessions=%d threads=%d ucsim_threads=%d"),
           *GetGameInstance()->GetName(), What, (unsigned long long)SimEpoch, (unsigned long long)ActorId,
           !Session ? TEXT("none") : Session->IsStrict() ? TEXT("strict") : Session->IsBound() ? TEXT("legacy") : TEXT("unbound"), bBundle ? *BundleFile : TEXT("built-in"),
           bBundle ? *BundleDigest : TEXT("built-in"), UCSim::Api() ? *UCSim::Hex(UCSim::Api()->toy_config.seed) : TEXT("none"), UCSim::CodeName(Code), ToySubmitted,
           ToyKept, ToyFailures, UCSim::LiveSessions(), Threads, SimThreads);
    // A failed open is an error (holistic review F9-6), as a refused bundle open is.
    if (Code != UC_OK)
    {
        UE_LOGF(LogUCSimSession, Error, "%ls", *OpenLine);
    }
    // (The arbiter binds here: an internal partner, which queues its answers; no outside code runs in the open.)
    else
    {
        UE_LOGF(LogUCSimSession, Log, "%ls", *OpenLine);
    }
    {
        // Review r9 #3 (I1): the adoption is an operation (whatever path adopts): the arbiter's binding and the surviving
        // vehicles' settlement enter no lifecycle.
        FLifecycleScope Scope(*this);
        if (Session) OnSessionOpened.Broadcast(*this);
        // Review r8 (I2): the epoch changed here: what surviving vehicles carry for the ended session is settled (the request
        // map, and with it every /sim/wait pin, was reset above).
        SettleSurvivingVehicles();
    }
    return Session.IsValid();
}

FUCSimClose UUCSimSubsystem::Close()
{
    FLifecycleScope Scope(*this);
    // A background open in flight: its handle is closed on arrival, never adopted (WP-F9 §2.3), before anything else, so
    // that a replacement never attaches the actor beside it. The game thread waits for the rest of that open (the pack
    // read, its decode and Content::new: bounded by one bundle open, ~4.5 s for phase1_route's 220 MB under load);
    // this happens only when a scenario ends or restarts while its bundle loads (holistic review F9-5, recorded bound).
    if (Opening.IsValid())
    {
        const double WaitStart = FPlatformTime::Seconds();
        Opening.Wait();
        UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION close waited for the open in flight ms=%.0f", (FPlatformTime::Seconds() - WaitStart) * 1000.0);
        FOpenResult R = Opening.Consume();
        Opening = {};
        bLegacyAfterOpen = false; // the caller decides what opens next
        if (R.Session)
        {
            FUCSimClose C = R.Session->Close();
            if (bGPoisonCancelledClose) C.Stop = UC_POISONED, bGPoisonCancelledClose = false; // tests
            UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION cancelled open closed on arrival session_epoch=%llu stop=%ls destroy=%ls", (unsigned long long)R.Epoch,
                   UCSim::CodeName(C.Stop), UCSim::CodeName(C.Destroy));
            NoteClose(C);
        }
    }
    // Review r4 #7: a failure still pending belongs to the session closing here: discarded with it (its cause is that
    // session's, and its fail-closed path would otherwise close the next one).
    if (bFailPending)
    {
        UE_LOGF(LogUCSimSession, Log, "UCSIM_FAIL_DISCARDED session_epoch=%llu pending_epoch=%llu %ls (%ls): its session closes", (unsigned long long)SimEpoch,
               (unsigned long long)PendingFailEpoch, *PendingFailWhy, UCSim::CodeName(PendingFailCode));
        bFailPending = false;
    }
    if (!Session) return CloseStatus;
    // Review r6 #1: the exact handle being closed is taken first: from here this instance has no session, nothing below can
    // close another one, and a lifecycle request made meanwhile waits for the delivery point.
    TUniquePtr<FUCSimSession> Closing = MoveTemp(Session);
    OnSessionClosing.Broadcast(*this); // the arbiter unbinds (an internal partner: its answers are queued)
    RemovePlacementActors();
    // Stop cancels pending requests in a final publication; destroy joins the scheduler and the loopback sender and
    // detaches the actor (a strict attachment's handles retired). This thread is the session's only caller.
    CloseStatus = Closing->Close();
    const uint64 PubEpoch = LastCursor.epoch;
    Closing.Reset();
    LaneQueue.Unbind();
    Ledger.Bind(nullptr, SimEpoch);
    FrameCommands.Reset(); // never submitted to a later session
    ResolvedThisFrame.Reset();
    int32 Threads = 0, SimThreads = 0;
    UCSim::CountThreads(Threads, SimThreads);
    UE_LOGF(LogUCSimSession, Log,
           "UCSIM_SESSION closed game_instance=%ls session_epoch=%llu epoch=%llu stop=%ls destroy=%ls publications=%lld torn=%d resyncs=%d live_sessions=%d threads=%d ucsim_threads=%d",
           *GetGameInstance()->GetName(), (unsigned long long)SimEpoch, (unsigned long long)PubEpoch, UCSim::CodeName(CloseStatus.Stop), UCSim::CodeName(CloseStatus.Destroy),
           (long long)PublicationCount, Torn, ResyncCount, UCSim::LiveSessions(), Threads, SimThreads);
    NoteClose(CloseStatus);
    return CloseStatus;
}

void UUCSimSubsystem::NoteClose(const FUCSimClose& C)
{
    // Every created session's close, adopted or not (review r5 #4: a cancelled or stale open's too): its status is the last
    // close's, and a poisoned one (its stop, or its destroy's detach: review r5 #5) fails the instance closed until the
    // process restarts (WP-F9 §4.5): the detach cleanup could not run.
    CloseStatus = C;
    if (C.Stop != UC_POISONED && C.Destroy != UC_POISONED) return;
    bRegistrarPoisoned = true;
    bFailed = true;
    FailWhy = TEXT("the registrar is poisoned: its cleanup cannot be trusted");
    UE_LOGF(LogUCSimSession, Error, "UCSIM_FAIL_CLOSED game_instance=%ls %ls", *GetGameInstance()->GetName(), *FailWhy);
}

void UUCSimSubsystem::RequestFailSession(uint32 Code, const FString& Why)
{
    if (bFailPending) return; // the first cause is the one reported
    bFailPending = true;
    PendingFailCode = Code;
    PendingFailWhy = Why;
    PendingFailEpoch = SimEpoch;
    UE_LOGF(LogUCSimSession, Log, "UCSIM_FAIL_PENDING session_epoch=%llu %ls (%ls): applied when the current processing returns", (unsigned long long)SimEpoch,
           *Why, UCSim::CodeName(Code));
}

bool UUCSimSubsystem::ApplyPendingFail()
{
    // The delivery point only (no operation on the stack), before anything queued.
    if (!bFailPending || InLifecycleOperation()) return false;
    bFailPending = false;
    if (PendingFailEpoch != SimEpoch || !Session)
    {
        // Review r4 #7: requested for a session that is no longer this one (a restart in between): never applied to another.
        UE_LOGF(LogUCSimSession, Log, "UCSIM_FAIL_DISCARDED session_epoch=%llu pending_epoch=%llu %ls: not this session's", (unsigned long long)SimEpoch,
               (unsigned long long)PendingFailEpoch, *PendingFailWhy);
        return true;
    }
    // The arbiter's own failure first (its held grants lost, its callers answered), which fails this instance closed.
    if (UUCGrantSubsystem* G = GetGameInstance()->GetSubsystem<UUCGrantSubsystem>(); G && G->HasDeferredFail()) G->ApplyDeferredFail();
    if (Session) FailNow(PendingFailCode, PendingFailWhy);
    return true;
}

bool UUCSimSubsystem::ShipAdmits(uint64 Handle) const
{
    if (!Handle) return true;
    for (const FUCPlacement* P : Ledger.All())
        if (P->Handle == Handle) return P->State == EUCPlacementState::Live;
    return true;
}

void UUCSimSubsystem::PostLatch()
{
    // Review r7 #4: no operation on the stack here (the tick hook, after both latches): the viewer's notifications of a spawn
    // run outside the latch; nothing of a failing or closed session.
    if (bShuttingDown) return;
    FLifecycleScope Scope(*this); // review r8 (I1): every tick phase is a lifecycle operation
    if (Session && !bFailPending) TickActors();
    // Review r8 #14: the debug actor recreated here (its spawn notifies the world's subscribers inside this operation, which
    // enter no lifecycle), not inside the latch.
    // Review r9 #16 (I4): not once a failure is pending (TickActors may just have raised one).
    if (Session && !bFailPending && !Ledger.Stopped() && bDebugWanted && !Debug.IsValid()) SetDebug(true, DebugAt, DebugScale);
}

void UUCSimSubsystem::SettleSurvivingVehicles()
{
    UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
    if (!World) return;
    // Review r10 #3: every vehicle of the world (a fleet ship or another instance the viewer does not list included).
    TArray<TFunction<void()>> Answers;
    int32 Settled = 0;
    for (TActorIterator<ASCVehicle> It(World); It; ++It) Settled += It->SettleArbiterSession(Answers);
    for (TFunction<void()>& A : Answers)
    {
        FSimDelivery D;
        D.Seq = NextDeliveryOrder();
        D.Epoch = SimEpoch;
        D.Kind = FSimDelivery::EKind::Call;
        D.Call = MoveTemp(A);
        Deliveries.Add(MoveTemp(D));
    }
    if (Settled)
        UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION epoch reset session_epoch=%llu: %d item(s) of surviving vehicles settled, %d answer(s) queued",
               (unsigned long long)SimEpoch, Settled, Answers.Num());
}

void UUCSimSubsystem::PostAnswer(TFunction<void()> Answer)
{
    if (!Answer) return;
    if (bShutdownDone)
    {
        Answer(); // nothing drains this instance's queue any more: answered now
        return;
    }
    FSimDelivery D;
    D.Seq = NextDeliveryOrder();
    D.Epoch = SimEpoch;
    D.Kind = FSimDelivery::EKind::Call;
    D.Call = MoveTemp(Answer);
    Deliveries.Add(MoveTemp(D));
}

void UUCSimSubsystem::PostRemoveInstance(int32 Instance)
{
    FSimDelivery D;
    D.Seq = NextDeliveryOrder();
    D.Epoch = SimEpoch;
    D.Kind = FSimDelivery::EKind::RemoveInstance;
    D.Instance = Instance;
    Deliveries.Add(MoveTemp(D));
}

void UUCSimSubsystem::Post(FSimDelivery::EKind Kind)
{
    FSimDelivery D;
    D.Seq = NextDeliveryOrder();
    D.Epoch = SimEpoch;
    D.Kind = Kind;
    if (Kind == FSimDelivery::EKind::Publication) D.View = MakeShared<FUCSimView>(LatestView);
    Deliveries.Add(MoveTemp(D));
}

bool UUCSimSubsystem::DeliverOne()
{
    if (Deliveries.IsEmpty()) return false;
    // Review r10 #2 (I1): a delivered callback is outside code: it runs with no allowed caller's permission, whoever drains
    // (the shutdown's coordinator holds an entry while it drains).
    TGuardValue<int32> NoEntry(EntryDepth, 0);
    FSimDelivery D = MoveTemp(Deliveries[0]);
    Deliveries.RemoveAt(0, EAllowShrinking::No);
    switch (D.Kind)
    {
    // Lifecycle notices: delivered once, whatever opened since (the run that depended on that session fails).
    case FSimDelivery::EKind::Failed: SessionFailed.Broadcast(*this); break;
    case FSimDelivery::EKind::Refused: OpenRefused.Broadcast(*this); break;
    case FSimDelivery::EKind::Call: D.Call(); break; // an answer owed to outside code, whatever opened since
    case FSimDelivery::EKind::RemoveInstance:
        // Whatever session opened since: the placement's ownership ended with its own.
        if (USCViewerSubsystem* Viewer = GetGameInstance() ? USCViewerSubsystem::Get(GetGameInstance()->GetWorld()) : nullptr)
            Viewer->DestroyOwnedVehicleInstance(D.Instance);
        break;
    case FSimDelivery::EKind::Publication:
    {
        // A publication of a session that has closed or is failing since is not delivered: its state is that session's.
        // Review r7 #6: checked before each subscriber (one may restart the session), each still subscribed when called.
        TArray<FDelegateHandle> Handles;
        for (const auto& S : OnPublication.Subscribers) Handles.Add(S.Key);
        for (const FDelegateHandle H : Handles)
        {
            if (D.Epoch != SimEpoch || !Session || bFailPending)
            {
                ++PublicationsDropped;
                break;
            }
            const auto* S = OnPublication.Subscribers.FindByPredicate([H](const auto& X) { return X.Key == H; });
            if (!S) continue;
            const TSharedRef<FUCPublicationSubscribers::FCallable> Call = S->Value; // review r8 #12: the callable itself, kept alive
            (*Call)(*D.View);
        }
        break;
    }
    }
    return true;
}

void UUCSimSubsystem::DeliverPending()
{
    if (bDelivering || bHoldDeliveries || bShuttingDown) return;
    // The one delivery point: never inside a lifecycle operation (the depth counter's assertion).
    if (!ensureMsgf(!InLifecycleOperation(), TEXT("UCSIM_DELIVERY inside a lifecycle operation (depth %d, ledger busy %d)"), LifecycleDepth, Ledger.IsBusy() ? 1 : 0))
        return;
    TGuardValue<bool> Guard(bDelivering, true);
    constexpr int32 Cap = 4096; // a holder that asks again on every answer cannot spin a frame: the rest next frame
    for (int32 N = 0; N < Cap; ++N)
    {
        // The pending failure before the next answer, whenever it was raised: its session closes first, so an answer decided
        // under it is told as that session's (unknown, with its receipt) and nobody acts on it.
        if (ApplyPendingFail()) continue;
        UUCGrantSubsystem* G = GetGameInstance() ? GetGameInstance()->GetSubsystem<UUCGrantSubsystem>() : nullptr;
        const uint64 Mine = Deliveries.IsEmpty() ? MAX_uint64 : Deliveries[0].Seq;
        const uint64 Theirs = G ? G->NextDeliveryOrder() : MAX_uint64;
        if (Mine == MAX_uint64 && Theirs == MAX_uint64) return;
        if (Theirs < Mine) G->DeliverOne();
        else DeliverOne();
    }
    UE_LOGF(LogUCSimSession, Warning, "UCSIM_DELIVERY capped at %d this frame: the rest next frame", Cap);
}

void UUCSimSubsystem::Shutdown()
{
    if (bShutdownDone || bShuttingDown) return;
    // Review r9 #3 (S1): only its coordinating owners (the two subsystems' Deinitialize), never inside an operation.
    if (!EntryAllowed(TEXT("shutdown"))) return;
    bShuttingDown = true; // before any teardown callback: nothing opens again from here
    UE_LOGF(LogUCSimSession, Log, "UCSIM_SHUTDOWN game_instance=%ls session_epoch=%llu: closing, then settling what is queued", *GetGameInstance()->GetName(),
           (unsigned long long)SimEpoch);
    Close();
    ShutdownDrain();
    bShutdownDone = true;
}

void UUCSimSubsystem::ShutdownDrain()
{
    // Review r9 #3 (S1): its coordinating owners only, never inside an operation, never inside a delivery (a nested drain).
    if (bDelivering)
    {
        ++LifecycleRefusalCount;
        UE_LOGF(LogUCSimSession, Warning, "UCSIM_LIFECYCLE shutdown drain refused session_epoch=%llu: a delivery is running", (unsigned long long)SimEpoch);
        return;
    }
    if (!EntryAllowed(TEXT("shutdown drain"))) return;
    TGuardValue<bool> Guard(bDelivering, true);
    UUCGrantSubsystem* G = GetGameInstance() ? GetGameInstance()->GetSubsystem<UUCGrantSubsystem>() : nullptr;
    for (int32 N = 0;; ++N)
    {
        const uint64 Mine = Deliveries.IsEmpty() ? MAX_uint64 : Deliveries[0].Seq;
        const uint64 Theirs = G ? G->NextDeliveryOrder() : MAX_uint64;
        if (Mine == MAX_uint64 && Theirs == MAX_uint64) break; // review r8 #15: done only when both are observed empty
        // A holder that asks again on every answer is reported once; finite work goes on being drained (no tail is dropped).
        if (N == 1000000) ensureMsgf(false, TEXT("UCSIM_SHUTDOWN the drain has not emptied after %d deliveries"), N);
        if (Theirs < Mine) G->DeliverOne();
        else DeliverOne();
    }
}

void UUCSimSubsystem::RemovePlacementActors()
{
    // Review r7 #4: the ownership ends here; each actor is removed (and the viewer notified) at the delivery point, outside
    // the close.
    int32 Removed = 0;
    for (const TPair<uint64, FActorJob>& J : ActorJobs)
        if (J.Value.Instance > 0)
        {
            // Review r10 #5 (I2, I5): the registration goes with the session now, and the actor takes no new work, before its
            // removal is deferred (no key, no /grants/keys entry and no admission under the retired handle meanwhile).
            if (ASCVehicle* A = PlacementActor(J.Key))
            {
                A->ClearGrantRegistration();
                A->GrantGate = ESCGrantGate::Leaving;
            }
            PostRemoveInstance(J.Value.Instance);
            ++Removed;
        }
    if (!ActorJobs.IsEmpty())
        UE_LOGF(LogUCSimSession, Log, "UCSIM_PLACEMENT session_epoch=%llu closing: %d placement actor(s) to remove of %d", (unsigned long long)SimEpoch, Removed,
               ActorJobs.Num());
    ActorJobs.Reset();
    AdHoc.Reset();
}

void UUCSimSubsystem::FailSession(uint32 Code, const FString& Why)
{
    // Review r6, r9 (S1): from an allowed caller with no operation on the stack it is applied now; from anywhere else it is
    // recorded as the pending failure and applied at the delivery point (a failure is never refused or dropped, I4).
    if (EntryDepth == 0 || InLifecycleOperation())
    {
        RequestFailSession(Code, Why);
        return;
    }
    FailNow(Code, Why);
}

void UUCSimSubsystem::FailNow(uint32 Code, const FString& Why)
{
    if (bFailed && !Session) return;
    bFailed = true;
    FailWhy = FString::Printf(TEXT("%s (%s)"), *Why, UCSim::CodeName(Code));
    UE_LOGF(LogUCSimSession, Error, "UCSIM_FAIL_CLOSED game_instance=%ls session_epoch=%llu %ls: the session closes, grants fail closed",
           *GetGameInstance()->GetName(), (unsigned long long)SimEpoch, *FailWhy);
    Close();
    Post(FSimDelivery::EKind::Failed); // the scenario running on it fails too (at the delivery point)
}

bool UUCSimSubsystem::SetDriver(bool bOn)
{
    bDriver = bOn && DriverAllowed();
    if (bOn && !bDriver)
        UE_LOGF(LogUCSimSession, Warning, "UCSIM_DRIVER refused session_epoch=%llu: the scheduling driver runs on the toy session only (-UCSimToy, no bundle)",
               (unsigned long long)SimEpoch);
    return bDriver;
}

void UUCSimSubsystem::CancelOpen()
{
    if (!Opening.IsValid()) return;
    OpeningEpoch = 0; // the arrival no longer matches: closed on arrival, never adopted (PollOpen)
    UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION open cancelled session_epoch=%llu: closed on arrival", (unsigned long long)SimEpoch);
}

void UUCSimSubsystem::EndBundle(const FString& Why)
{
    if (bShuttingDown)
    {
        // Review r7 #1: during the shutdown, whose close ends the bundle anyway.
        UE_LOGF(LogUCSimSession, Warning, "UCSIM_LIFECYCLE bundle end refused session_epoch=%llu: the instance is shutting down (%ls)",
               (unsigned long long)SimEpoch, *Why);
        return;
    }
    // Review r8, r9 (I1, S1): an allowed caller's entry, no operation on the stack; refused, nothing changes.
    if (!EntryAllowed(TEXT("bundle end"))) return;
    if (!bBundle) return;
    FLifecycleScope Scope(*this);
    EndBundleNow(Why);
}

void UUCSimSubsystem::EndBundleNow(const FString& Why)
{
    if (!bBundle) return;
    bBundle = false;
    UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION bundle ends session_epoch=%llu opening=%d: %ls", (unsigned long long)SimEpoch, Opening.IsValid() ? 1 : 0, *Why);
    if (Opening.IsValid())
    {
        // Not waited for in the scenario's tick: closed on arrival, and the legacy session opens then (PollOpen).
        CancelOpen();
        bLegacyAfterOpen = true;
        return;
    }
    Close(); // the bundle session's placements and handles go with its detach
    if (!bFailed) Open();
}

bool UUCSimSubsystem::RefuseOpen(uint32 Code, const FString& Why, FString& OutError)
{
    OpenCode = Code;
    OpenError = Why;
    OutError = Why;
    UE_LOGF(LogUCSimSession, Error, "UCSIM_SESSION bundle refused session_epoch=%llu code=%ls %ls (the session it replaced is closed)", (unsigned long long)SimEpoch,
           UCSim::CodeName(Code), *Why);
    Post(FSimDelivery::EKind::Refused);
    return false;
}

bool UUCSimSubsystem::OpenBundle(const FString& PackFile, const FString& DigestHex, FString& OutError)
{
    if (bShuttingDown)
    {
        OutError = TEXT("the instance is shutting down"); // review r7 #1
        return false;
    }
    if (!UCSim::HasIncarnations())
    {
        OutError = TEXT("library too old: a bundle session needs UC_CAP_INCARNATION and UC_CAP_CONTENT and their slots");
        return false;
    }
    uint8 Digest[32];
    if (!ParseDigest(DigestHex, Digest))
    {
        OutError = FString::Printf(TEXT("the bundle digest %s is not 64 hex digits"), *DigestHex);
        return false;
    }
    // Review r8, r9 (I1, S1): an allowed caller's entry, no operation on the stack; the caller is told otherwise.
    if (!EntryAllowed(TEXT("bundle open")))
    {
        OutError = EntryDepth == 0 ? TEXT("refused: not an allowed caller of a lifecycle entry") : TEXT("refused: a lifecycle operation is on the stack");
        return false;
    }
    FLifecycleScope Scope(*this);
    return OpenBundleNow(PackFile, DigestHex, OutError);
}

bool UUCSimSubsystem::OpenBundleNow(const FString& PackFile, const FString& DigestHex, FString& OutError)
{
    if (bShuttingDown)
    {
        OutError = TEXT("the instance is shutting down");
        return false;
    }
    uint8 Digest[32];
    if (!ParseDigest(DigestHex, Digest))
    {
        OutError = FString::Printf(TEXT("the bundle digest %s is not 64 hex digits"), *DigestHex);
        return false;
    }
    // The current session closes first: the registrar attaches an actor once, so no open starts beside another.
    Close();
    bLegacyAfterOpen = false;
    // Review r4 #2: from here a refusal leaves the instance without a session: it is reported to the scenario that owns it.
    if (bFailed) return RefuseOpen(UC_STOPPED, FailWhy, OutError);
    uint32 Code = UC_OK;
    UcConfig Config = SessionConfig(Code);
    if (GRefuseOpenCode && bGRefuseOpenSync) // tests: a configuration failure
    {
        Code = GRefuseOpenCode;
        GRefuseOpenCode = 0;
    }
    if (Code != UC_OK) return RefuseOpen(Code, FString::Printf(TEXT("no session configuration: %s"), UCSim::CodeName(Code)), OutError);
    FMemory::Memcpy(Config.pack_digest, Digest, 32);
    const bool bStrict = Config.registrar != 0; // -UCNoGrants: the bundle opened unbound (uc_create_with_pack)
    SimEpoch = UCSim::NextSessionEpoch();
    OpeningEpoch = SimEpoch;
    bBundle = true;
    BundleFile = PackFile;
    BundleDigest = DigestHex.ToLower();
    OpenCode = UC_OK;
    OpenError.Reset();
    const uint64 OpenEpoch = SimEpoch;
    const uint32 Refuse = GRefuseOpenCode; // tests: refused on arrival
    GRefuseOpenCode = 0;
    UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION opening bundle=%ls digest=%ls session_epoch=%llu attachment=%ls", *PackFile, *BundleDigest,
           (unsigned long long)SimEpoch, bStrict ? TEXT("strict") : TEXT("unbound"));
    // The read and the open off the game thread (WP-F9 §2.3); the handle is used only here once adopted.
    Opening = Async(EAsyncExecution::ThreadPool, [PackFile, Config, bStrict, OpenEpoch, Refuse, Start = UCSim::StartLabel()]() {
        FOpenResult R;
        R.Epoch = OpenEpoch;
        if (Refuse)
        {
            R.Code = Refuse;
            R.Error = TEXT("the bundle session did not open (injected)");
            return R;
        }
        TArray<uint8> Bytes;
        if (!FFileHelper::LoadFileToArray(Bytes, *PackFile))
        {
            R.Code = UC_INVALID;
            R.Error = FString::Printf(TEXT("the bundle %s does not read"), *PackFile);
            return R;
        }
        R.Session = FUCSimSession::CreateWithPack(Config, Bytes, bStrict, R.Code, Start);
        if (!R.Session) R.Error = FString::Printf(TEXT("the bundle session did not open: %s"), UCSim::CodeName(R.Code));
        return R;
    });
    return true;
}

void UUCSimSubsystem::PollOpen()
{
    if (!Opening.IsValid() || !Opening.IsReady()) return;
    FOpenResult R = Opening.Consume();
    Opening = {};
    if (R.Epoch != OpeningEpoch || R.Epoch != SimEpoch || bShuttingDown)
    {
        // Not this instance's pending open any more: closed at once, never used.
        if (R.Session)
        {
            FUCSimClose C = R.Session->Close();
            if (bGPoisonCancelledClose) C.Stop = UC_POISONED, bGPoisonCancelledClose = false; // tests
            NoteClose(C); // review r5 #4: a poisoned close here fails the instance closed: no legacy session opens below
        }
        UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION stale open closed on arrival session_epoch=%llu now=%llu", (unsigned long long)R.Epoch,
               (unsigned long long)SimEpoch);
        // Review r4 #1: the bundle's scenario ended while this open was in flight: the legacy session opens now.
        if (bLegacyAfterOpen)
        {
            bLegacyAfterOpen = false;
            if (!Session && !bFailed) Open();
        }
        return;
    }
    OpenCode = R.Code;
    OpenError = R.Error;
    if (!R.Session)
    {
        // Refused (a digest mismatch, a missing section: UC_INCOMPATIBLE; a missing file): the scenario is refused with the
        // code, and nothing falls back to the toy content.
        UE_LOGF(LogUCSimSession, Error, "UCSIM_SESSION bundle refused session_epoch=%llu code=%ls %ls", (unsigned long long)R.Epoch, UCSim::CodeName(R.Code),
               *R.Error);
        Post(FSimDelivery::EKind::Refused); // review r4 #2: the scenario that owns the session fails (a restart's replacement too)
        return;
    }
    Session = MoveTemp(R.Session);
    Adopted(UC_OK, Session->IsStrict() ? TEXT("bundle-strict") : TEXT("bundle-unbound"));
}


uint64 UUCSimSubsystem::PlaceShipTyped(const UCCanon::FCanonContent& Vehicle, const UCCanon::FCanonContent& Frame, const UCCanon::FCallerPose& CallerPose,
                                       const TArray<UcShipResource>* Rows, uint64 RequestedId, TOptional<FTransform> Actor, bool bFailActorForTests,
                                       FString& OutError, uint64& OutId)
{
    OutId = 0;
    // Review r9 (S1): a placement is a lifecycle entry: an allowed caller's, no operation on the stack; its body is one.
    if (!EntryAllowed(TEXT("placement")))
    {
        OutError = TEXT("refused: a placement is not allowed from here");
        return 0;
    }
    FLifecycleScope Scope(*this);
    if (!Session)
    {
        OutError = TEXT("no simulation session");
        return 0;
    }
    const uint32 Content = Vehicle.Ordinal();
    const UcCreate C = UCCommandBuilder::ShipCreate(Vehicle, Frame, CallerPose);
    TArray<UcShipResource> R;
    if (Rows) R = *Rows;
    else
    {
        // The default rows: every Seat pose of the vehicle (its local pose index), pilot unknown (0) without a prepared
        // actor. A content read that fails refuses the placement: no ship is registered with seats missing (F9-2).
        TArray<TPair<uint32, FString>> Seats;
        if (!UCShipRows::ContentSeats(*Session, Content, Seats))
        {
            OutError = TEXT("the content's seats did not read");
            return 0;
        }
        for (const TPair<uint32, FString>& Seat : Seats)
        {
            UcShipResource Row = UCSim::Record<UcShipResource>();
            Row.kind = UC_SHIP_SEAT;
            Row.index = Seat.Key;
            R.Add(Row);
        }
    }
    const uint64 Id = RequestedId ? RequestedId : FreshShipId();
    uint64 Token = Ledger.Place(Id, C, R, ProducerShips, OutError);
    // Review r9 #15 (I4): a terminal first submit (the failure now pending) or a halt fails the placement: no token, no
    // actor job, the error told. A retryable admission keeps its pending token.
    if (Token && (bFailPending || Ledger.Stopped()))
    {
        OutError = FString::Printf(TEXT("the placement's first submit stopped the session: %s"), bFailPending ? *PendingFailWhy : TEXT("the ledger halted"));
        UE_LOGF(LogUCSimSession, Warning, "UCSIM_PLACEMENT token=%llu refused: %ls", (unsigned long long)Token, *OutError);
        Token = 0;
    }
    if (Token && !RequestedId) AdHoc.Add(Token, {C, R, 1});
    if (Token && Actor.IsSet())
    {
        FActorJob J;
        J.Entity = Vehicle.Id();
        J.At = *Actor;
        J.Ordinal = Content;
        J.bFail = bFailActorForTests;
        ActorJobs.Add(Token, MoveTemp(J));
    }
    OutId = Token ? Id : 0;
    return Token;
}

ASCVehicle* UUCSimSubsystem::PlacementActor(uint64 Token) const
{
    const FActorJob* J = ActorJobs.Find(Token);
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(GetGameInstance()->GetWorld());
    if (!J || !J->Instance || !Viewer) return nullptr;
    for (const FSCVehicleInstanceInfo& I : Viewer->GetVehicleInstances())
        if (I.Id == J->Instance) return I.Actor.Get();
    return nullptr;
}

const FUCShipRowsReport* UUCSimSubsystem::PlacementRows(uint64 Token) const
{
    const FActorJob* J = ActorJobs.Find(Token);
    return J && J->bBuilt ? &J->Report : nullptr;
}

void UUCSimSubsystem::TickActors()
{
    if (ActorJobs.IsEmpty() || !Session || bFailPending || Ledger.IsHalted()) return;
    USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(GetGameInstance()->GetWorld());
    // The instances whose actor still stands (review r5 #7: a Ready entry whose actor was destroyed is an actor lost).
    TSet<int32> Listed;
    if (Viewer)
        for (const FSCVehicleInstanceInfo& I : Viewer->GetVehicleInstances())
            if (I.State != ESCVehicleInstanceState::Ready || I.Actor.IsValid()) Listed.Add(I.Id);
    TArray<uint64> Tokens;
    ActorJobs.GetKeys(Tokens);
    for (const uint64 Token : Tokens)
    {
        if (bFailPending || Ledger.IsHalted()) return; // review r5 #6: a failure raised by an earlier job stops the rest
        FActorJob* J = ActorJobs.Find(Token);
        const FUCPlacement* P = Ledger.Find(Token);
        if (!J || !P) continue;
        if (!P->bAwaitingRows)
        {
            // Review r4 #3: a live placement whose actor the viewer no longer lists (a reset: an unload, the next load, a
            // world change), or lists with its actor destroyed (review r5 #7), is torn down (a removal the viewer was asked
            // for comes through its owner: TeardownForViewer).
            if (P->State == EUCPlacementState::Live && J->Instance > 0 && J->bSeen && Viewer && !Listed.Contains(J->Instance))
            {
                UE_LOGF(LogUCSimSession, Log, "UCSIM_PLACEMENT token=%llu id=%ls: its actor (instance %d) went with the viewer; torn down",
                       (unsigned long long)Token, *UCSim::IdString(P->Id), J->Instance);
                FString Error;
                Ledger.Teardown(Token, Error);
            }
            continue;
        }
        if (!J->Since) J->Since = FPlatformTime::Seconds();
        const bool bLate = FPlatformTime::Seconds() - J->Since > 900.0;
        if (J->bSpawnDue && !J->bFail && Viewer)
        {
            // A ship or environment the viewer is loading (a scenario's own included) resets its instances: the actor is
            // spawned once the viewer is idle and no scenario is loading, so the reset cannot take it.
            const UUCScenarioSubsystem* Scenario = UUCScenarioSubsystem::Get(GetGameInstance()->GetWorld());
            const bool bScenarioLoading = Scenario && (Scenario->GetState() == UUCScenarioSubsystem::EState::Loading ||
                                                       Scenario->GetState() == UUCScenarioSubsystem::EState::Starting);
            if ((Viewer->IsBusy() || bScenarioLoading) && !bLate) continue;
            J->bSpawnDue = false;
            // Presentation only: where the actor stands is the caller's choice, never read back (§5). Review r8 #1 (I3): the
            // spawn's arguments are copied first; the viewer may notify its subscribers inside the call, so the job and the
            // placement are found again by token and epoch after it, and an instance whose placement ended is removed.
            const FString Entity = J->Entity;
            const FTransform At = J->At;
            const uint64 PlacedId = P->Id, Bound = SimEpoch;
            const int32 Spawned = Viewer->SpawnVehicleInstance(Entity, At, true, USCViewerSubsystem::CookedShipLevel(Entity));
            if (DuringSpawnForTests) DuringSpawnForTests(); // tests: a synchronous notification inside the spawn
            J = JobOf(Token, Bound);
            if (!J || !Ledger.Find(Token))
            {
                if (Spawned > 0) PostRemoveInstance(Spawned);
                continue;
            }
            J->Instance = Spawned;
            if (Spawned > 0)
            {
                Viewer->SetPlacementShipId(Spawned, PlacedId);
                // Review r4 #4: no claim on the actor until its incarnation is registered (OnStamped opens it).
                Viewer->SetPlacementRegistering(Spawned);
                // Review r4 #3: a removal of the instance (/ship/despawn, sc.Vehicle.Destroy) is this placement's teardown.
                Viewer->SetVehicleInstanceOwner(Spawned, [Weak = TWeakObjectPtr<UUCSimSubsystem>(this), Epoch = SimEpoch, Token] {
                    if (UUCSimSubsystem* Self = Weak.Get()) Self->TeardownForViewer(Epoch, Token);
                });
            }
            if (FUCPlacement* M = Ledger.FindMutable(Token)) M->Presentation = Spawned;
            if (FActorJob* Again = JobOf(Token, Bound)) Again->Since = FPlatformTime::Seconds(); // (the viewer calls above, I3)
            continue;
        }
        if (J->bFail || !Viewer || J->Instance <= 0)
        {
            Ledger.FailProven(Token, J->bFail ? TEXT("the actor's load failed (forced)") : TEXT("the actor could not be spawned"));
            continue;
        }
        const FSCVehicleInstanceInfo* Info = nullptr;
        const TArray<FSCVehicleInstanceInfo> Instances = Viewer->GetVehicleInstances();
        for (const FSCVehicleInstanceInfo& I : Instances)
            if (I.Id == J->Instance) Info = &I;
        // A queued instance is listed once the viewer starts it; one that was listed and is gone went with a reset.
        if ((Info && Info->State == ESCVehicleInstanceState::Failed) || (!Info && (bLate || J->bSeen)))
        {
            Ledger.FailProven(Token, FString::Printf(TEXT("the actor of %s %s"), *J->Entity, Info ? TEXT("failed to load") : TEXT("went before it loaded")));
            continue;
        }
        if (!Info) continue;
        J->bSeen = true;
        if (Info->State == ESCVehicleInstanceState::Ready && !Info->Actor.IsValid())
        {
            // Review r5 #7: listed and Ready, its actor destroyed: never waited for (the rows can never be built).
            Ledger.FailProven(Token, FString::Printf(TEXT("the actor of %s was destroyed"), *J->Entity));
            continue;
        }
        if (Info->State != ESCVehicleInstanceState::Ready) continue;
        // The production row builder (§4.1): the prepared actor and its vehicle's content.
        TArray<TPair<uint32, FString>> Seats;
        TArray<UcShipResource> Rows;
        const bool bSeats = UCShipRows::ContentSeats(*Session, J->Ordinal, Seats);
        // Review r8 (I3): the row builder reads the actor (code the sim does not own): its outputs are local, then stored in
        // the job found again by token.
        TMap<FString, uint32> SeatLocal;
        FUCShipRowsReport Report;
        const uint64 Bound = SimEpoch;
        const bool bBuilt = bSeats && UCShipRows::Build(*Info->Actor, Seats, Rows, SeatLocal, Report);
        J = JobOf(Token, Bound);
        if (!J) continue;
        J->SeatLocal = MoveTemp(SeatLocal);
        J->Report = MoveTemp(Report);
        J->bBuilt = true;
        if (!bBuilt)
        {
            Ledger.FailProven(Token, FString::Printf(TEXT("the rows of %s: %s"), *J->Entity,
                                                     bSeats ? *FString::Join(J->Report.Errors, TEXT("; ")) : TEXT("the content's seats did not read")));
            continue;
        }
        FString Error;
        Ledger.Complete(Token, MoveTemp(Rows), Error);
    }
}

void UUCSimSubsystem::TeardownForViewer(uint64 InEpoch, uint64 Token)
{
    // Review r9 (S1): the viewer's owner hook (its instance removed: /ship/despawn, sc.Vehicle.Destroy, an unload) is the
    // plugin's, which holds no entry. Its teardown is never refused (the placement would stay live without its actor):
    // inside an operation it is queued to the delivery point, applied there; outside one it is applied now, as one.
    if (InLifecycleOperation())
    {
        FSimDelivery D;
        D.Seq = NextDeliveryOrder();
        D.Epoch = SimEpoch;
        D.Kind = FSimDelivery::EKind::Call;
        D.Call = [Weak = TWeakObjectPtr<UUCSimSubsystem>(this), InEpoch, Token] {
            if (UUCSimSubsystem* Self = Weak.Get()) Self->TeardownForViewer(InEpoch, Token);
        };
        Deliveries.Add(MoveTemp(D));
        return;
    }
    FLifecycleScope Scope(*this);
    FString Error;
    const bool bStarted = InEpoch == SimEpoch && Ledger.Teardown(Token, Error);
    UE_LOGF(LogUCSimSession, Log, "UCSIM_PLACEMENT token=%llu: the viewer was asked to remove its actor: %ls", (unsigned long long)Token,
           bStarted ? TEXT("torn down") : InEpoch != SimEpoch ? TEXT("another session's (ignored)") : *Error);
}

bool UUCSimSubsystem::DestroyShip(uint64 InEpoch, uint64 Token, FString& OutError, bool* bOutHalted)
{
    if (bOutHalted) *bOutHalted = false;
    // Review r9 (S1): a teardown is a lifecycle entry: an allowed caller's, no operation on the stack; its body is one.
    if (!EntryAllowed(TEXT("teardown")))
    {
        OutError = TEXT("refused: a teardown is not allowed from here");
        return false;
    }
    FLifecycleScope Scope(*this);
    if (InEpoch != SimEpoch)
    {
        OutError = FString::Printf(TEXT("the placement reference is session epoch %llu's; the session is %llu"), (unsigned long long)InEpoch,
                                   (unsigned long long)SimEpoch);
        return false;
    }
    if (!Ledger.Teardown(Token, OutError)) return false;
    // Review r10 #6 (I4): a teardown that observed a terminal error inside its first step (a membership read, a registrar
    // call) has not started anything that can progress: the halt and its cause are the answer.
    if (bFailPending || Ledger.Stopped())
    {
        OutError = FString::Printf(TEXT("halted: the teardown observed a terminal error: %s"), bFailPending ? *PendingFailWhy : TEXT("the ledger halted"));
        if (bOutHalted) *bOutHalted = true;
        return false;
    }
    return true;
}

bool UUCSimSubsystem::ReadAudit(uint64& OutCommands, uint64& OutGrants)
{
    if (!Session) return false;
    const uint32 Injected = InjectedAuditCode; // tests
    InjectedAuditCode = 0;
    const uint32 Rc = Injected ? Injected : Session->AdmittedCounts(OutCommands, OutGrants);
    // UC_UNSUPPORTED is a library without these counts, which a legacy session may run on. Any other terminal code is the
    // session's stop, whoever reads (a diagnostic route included).
    if (Rc != UC_UNSUPPORTED && FUCShipIdentity::IsTerminalTransport(Rc)) RequestFailSession(Rc, TEXT("an audit read returned a terminal code"));
    return Rc == UC_OK;
}

bool UUCSimSubsystem::CheckAudit(FString& OutWhy)
{
    if (!Session) return true;
    // A write whose value was derived from presentation (only the test-only constructor makes one): the audit names its
    // producer; a difference in the counts below is a bypass.
    if (UUCGrantSubsystem* G = GetGameInstance()->GetSubsystem<UUCGrantSubsystem>())
        for (const FName Producer : G->TakePresentedProducers())
        {
            PresentedProducerNames.AddUnique(Producer);
            ++AuditFailureCount;
            UE_LOGF(LogUCSimSession, Error, "UCSIM_AUDIT_PRESENTED_VALUE session_epoch=%llu actor=%llu producer=%ls: a grant write's value came from presentation",
                   (unsigned long long)SimEpoch, (unsigned long long)ActorId, *Producer.ToString());
        }
    uint64 Commands = 0, Grants = 0;
    if (!ReadAudit(Commands, Grants)) return true; // no counts to compare with: never a passed audit, never a bypass
    const int64 Queued = LaneQueue.AcceptedCount();
    int64 Arbiter = 0;
    if (const UUCGrantSubsystem* G = GetGameInstance()->GetSubsystem<UUCGrantSubsystem>()) Arbiter = G->AuditCount();
    if (int64(Commands) == Queued && int64(Grants) == Arbiter) return true;
    OutWhy = FString::Printf(TEXT("session_epoch=%llu actor=%llu commands: library %llu, queue %lld; grants: library %llu, arbiter %lld"), (unsigned long long)SimEpoch,
                             (unsigned long long)ActorId, (unsigned long long)Commands, (long long)Queued, (unsigned long long)Grants, (long long)Arbiter);
    return false;
}

TSharedRef<FJsonObject> UUCSimSubsystem::AuditJson()
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    uint64 Commands = 0, Grants = 0;
    const bool bAvailable = ReadAudit(Commands, Grants);
    O->SetBoolField(TEXT("available"), bAvailable);
    if (bAvailable)
    {
        O->SetNumberField(TEXT("library_commands"), double(Commands));
        O->SetNumberField(TEXT("library_grants"), double(Grants));
    }
    O->SetNumberField(TEXT("queue_accepted"), double(LaneQueue.AcceptedCount()));
    const UUCGrantSubsystem* G = GetGameInstance()->GetSubsystem<UUCGrantSubsystem>();
    O->SetNumberField(TEXT("arbiter_accepted"), G ? double(G->AuditCount()) : 0.0);
    O->SetNumberField(TEXT("failures"), AuditFailureCount);
    TArray<TSharedPtr<FJsonValue>> Presented;
    for (const FName P : PresentedProducerNames) Presented.Add(MakeShared<FJsonValueString>(P.ToString()));
    O->SetArrayField(TEXT("presented_producers"), Presented);
    return O;
}

FUCSimRequest* UUCSimSubsystem::Record(const UcCommand& Command, const UcAdmission& Admission)
{
    const UcCommandHeader& C = Command.header;
    FUCSimRequest* Q = Requests.Add(FReqKey(C.entity, C.request_id));
    if (!Q)
    {
        ++HistoryFullCount; // not reached: a slot is reserved before a command is queued or submitted
        return nullptr;
    }
    Q->Kind = C.kind;
    Q->TargetTick = C.target_tick;
    Q->SampleNs = C.sample_ns;
    Q->bDriver = C.kind == UC_THRUST;
    Q->Admission = Admission.code;
    Q->AdmittedNs = Admission.admitted_ns;
    ++Dispositions.FindOrAdd(Admission.code);
    if (Q->SampleNs) ToAdmission.Add((double(Q->AdmittedNs) - double(Q->SampleNs)) / 1e6);
    if (C.kind == UC_CREATE && Admission.code != UC_ACCEPTED)
    {
        LaneQueue.ReleaseLane(C.entity); // a toy create not admitted awaits nothing: its lane opens again
        ToyFailure(C.entity, FString(TEXT("not admitted: ")) + UCSim::DispositionName(Admission.code));
    }
    return Q;
}

void UUCSimSubsystem::ToyFailure(uint64 Lane, const FString& Why)
{
    ++ToyFailures;
    UE_LOGF(LogUCSimSession, Warning, "UCSIM_TOY_CONTENT create lane=%llu %ls", (unsigned long long)Lane, *Why);
}

void UUCSimSubsystem::Recover(double LatchNs)
{
    for (int32 I = Recovering.Num() - 1; I >= 0; --I)
    {
        const TPair<uint64, uint64> Key = Recovering[I];
        FUCSimRequest* Q = Requests.Find(Key);
        if (!Q || Q->Terminals > 0)
        {
            Recovering.RemoveAt(I);
            continue;
        }
        UcReceipt Lane = UCSim::Record<UcReceipt>();
        uint32 Rc = UC_BUSY;
        if (InjectedBusyLanes > 0) --InjectedBusyLanes; // tests: the scheduler holds the session
        else Rc = Session->LaneReceipt(Key.Key, Lane);
        uint32 Decided = 0;
        uint64 DecidedTick = 0;
        if (!UCSim::RecoverCreate(Rc, Lane, Key.Value, Q->TargetTick, Scratch.Find(Key.Key), Decided, DecidedTick)) continue; // busy: next frame
        Q->Terminal = Decided;
        Q->Terminals = 1;
        LaneQueue.ReleaseLane(Key.Key); // the toy create's outcome is decided: its lane opens again
        Q->TerminalTick = DecidedTick;
        Q->PublishedNs = Scratch.Header.published_ns;
        Q->LatchNs = uint64(LatchNs);
        if (Decided == UCSim::OutcomeUnknown) ++OutcomeUnknownCount;
        if (Decided != UC_APPLIED) ToyFailure(Key.Key, FString(TEXT("recovered outcome: ")) + UCSim::DispositionName(Decided));
        Recovering.RemoveAt(I);
    }
}

bool UUCSimSubsystem::EntryAllowed(const TCHAR* What)
{
    const TCHAR* Why = EntryDepth == 0 ? TEXT("its caller is not one of the allowed callers (FLifecycleEntry)")
                       : InLifecycleOperation() ? TEXT("a lifecycle operation is on the stack")
                                                : nullptr;
    if (!Why) return true;
    ++LifecycleRefusalCount;
    UE_LOGF(LogUCSimSession, Warning, "UCSIM_LIFECYCLE %ls refused session_epoch=%llu: %ls", What, (unsigned long long)SimEpoch, Why);
    if (!GIsAutomationTesting) ensureMsgf(false, TEXT("UCSIM_LIFECYCLE %s refused: %s"), What, Why);
    return false;
}

bool UUCSimSubsystem::Restart()
{
    // Only a poisoned registrar waits for the process to restart (its detach could not run, WP-F9 §4.5); an instance failed
    // closed otherwise (a broken invariant, a terminal session code) detached cleanly and opens a replacement (review r3 #8).
    if (bRegistrarPoisoned) return false;
    if (bShuttingDown)
    {
        // Review r7 #1: a callback settled by the shutdown asks for a restart: refused (the final close has run).
        UE_LOGF(LogUCSimSession, Log, "UCSIM_LIFECYCLE restart refused session_epoch=%llu: the instance is shutting down", (unsigned long long)SimEpoch);
        return false;
    }
    // Review r8, r9 (I1, S1): an allowed caller's entry, no operation on the stack; the body is one operation.
    if (!EntryAllowed(TEXT("restart"))) return false;
    FLifecycleScope Scope(*this);
    return RestartNow();
}

bool UUCSimSubsystem::RestartNow()
{
    if (AUCSimDebugActor* D = Debug.Get()) D->Destroy();
    if (bRegistrarPoisoned) return false;
    bFailed = false;
    FailWhy.Reset();
    // A replacement on the current content: a running scenario's bundle (off the game thread), else the built-in content (a
    // failed run ended its bundle session, review r4 #1: EndBundle).
    if (bBundle)
    {
        FString Error;
        return OpenBundleNow(FString(BundleFile), FString(BundleDigest), Error);
    }
    Close();
    if (Open()) return true;
    // Review r6 #11: the replacement did not open (refused, or the close found the registrar poisoned, which failed the
    // instance closed already): the instance fails closed, and a run that depended on its session is told as for any
    // failure (SessionFailed, at the delivery point).
    if (!bFailed)
    {
        bFailed = true;
        FailWhy = FString::Printf(TEXT("the legacy replacement did not open (%s)"), UCSim::CodeName(LegacyOpenCode));
        UE_LOGF(LogUCSimSession, Error, "UCSIM_FAIL_CLOSED game_instance=%ls session_epoch=%llu %ls", *GetGameInstance()->GetName(), (unsigned long long)SimEpoch, *FailWhy);
    }
    Post(FSimDelivery::EKind::Failed);
    return false;
}

double UUCSimSubsystem::Ms(uint64 Cycles) const { return FPlatformTime::ToMilliseconds64(Cycles); }

bool UUCSimSubsystem::RefreshSchedule()
{
    if (!Session) return false;
    UcSchedule S;
    if (Session->Schedule(S, 8) != UC_OK) return false;
    LastSchedule = S;
    // A live session's timeline changes only at a debt reset; keep the recent ones for ticks read late.
    if (S.interval_ns && (Timelines.IsEmpty() || Timelines.Last().Key != S.origin_tick || Timelines.Last().Value != S.origin_ns))
    {
        Timelines.Add({S.origin_tick, S.origin_ns});
        if (Timelines.Num() > 8) Timelines.RemoveAt(0);
    }
    return true;
}

uint64 UUCSimSubsystem::DeadlineOf(uint64 Tick) const
{
    for (int32 I = Timelines.Num() - 1; I >= 0; --I)
        if (Timelines[I].Key <= Tick) return Timelines[I].Value + (Tick - Timelines[I].Key) * UCSim::TickNanos;
    return 0;
}

uint64 UUCSimSubsystem::NextTargetTick()
{
    if (!Session) return 0;
    RefreshSchedule();
    // The scheduler's next tick, unless its deadline is within the guard (it may be sealed before the submit lands):
    // then the one after. A late admission still comes back as UC_LATE with the sealed tick (SubmitOrdered).
    constexpr uint64 GuardNs = 1500000;
    const UcSchedule& S = LastSchedule;
    const uint64 Now = Session->NowNs();
    const uint64 Next = S.next_deadline_ns > Now + GuardNs ? S.next_tick : S.next_tick + 1;
    return FMath::Max(Next, LastTick + 1);
}

int32 UUCSimSubsystem::SubmitOrdered(TArray<UcCommand>& Commands, TArray<UcAdmission>& Out, uint32& OutCode)
{
    // In array order, one command per call, through the lane queue (WP-F9 §5): a late command (the scheduler sealed its
    // target between the target choice and the submit) is retargeted and admitted before any later command of its lane
    // can raise the watermark past it.
    return LaneQueue.SubmitOrdered(Commands, SimEpoch, ProducerDriver, Out, OutCode, Retargeted);
}

void UUCSimSubsystem::TickLatch(UWorld& World, float DeltaSeconds)
{
    UUCGrantSubsystem* G = GetGameInstance()->GetSubsystem<UUCGrantSubsystem>();
    Latch(World, DeltaSeconds);
    if (G) G->Latch(World); // WP-N5b: outcomes before the seats, doors and lifts move
    PostLatch();
    DeliverPending();
}

void UUCSimSubsystem::TickSample(UWorld& World, float DeltaSeconds)
{
    Sample(World, DeltaSeconds);
    if (UUCGrantSubsystem* G = GetGameInstance()->GetSubsystem<UUCGrantSubsystem>()) G->Sample(World);
}

void UUCSimSubsystem::Latch(UWorld& World, float)
{
    FLifecycleScope Scope(*this);
    PollOpen();
    // Review r6: a pending failure is applied at the delivery point; nothing of the failing session runs here meanwhile.
    if (bFailPending || !Session) return;
    const uint64 LatchEpoch = SimEpoch; // review r5 #1: the session this latch's work belongs to
    if (SkipReadsUntil > FPlatformTime::Seconds()) return; // tests: a forced resync
    const uint64 C0 = FPlatformTime::Cycles64();
    FrameSampleNs = Session->NowNs(); // the frame's input sample time
    RefreshSchedule(); // the timeline this frame's publications and targets use
    for (int32 I = 0; I < int32(UC_HISTORY_CAPACITY) + 2; ++I)
    {
        uint32 Rc = InjectedReadCode; // tests: a terminal host
        InjectedReadCode = 0;
        if (!Rc) Rc = Session->Read(bHaveCursor ? LastCursor : UCSim::FreshCursor(), Scratch);
        if (Rc == UC_NO_DATA) break;
        if (Rc == UC_BUSY)
        {
            ++BusyFrames; // the scheduler holds the session: the rest is read next frame
            break;
        }
        if (Rc == UC_OK || Rc == UC_RESYNC)
        {
            Consume(Rc, double(Session->NowNs()));
            if (bFailPending || !Session || SimEpoch != LatchEpoch) break; // review r6 #3: the ledger raised a failure
            continue;
        }
        if (Terminal == 0)
        {
            Terminal = Rc;
            UE_LOGF(LogUCSimSession, Error, "UCSIM_TERMINAL read returned %ls: no further publications", UCSim::CodeName(Rc));
        }
        // A terminal host (stopped, poisoned, a panic): the session fails closed (review r1 finding 5).
        RequestFailSession(Rc, TEXT("a read returned a terminal code"));
        break;
    }
    if (bFailPending || !Session) return;
    for (int32 I = 0; I < 64; ++I)
    {
        UcSendSample S;
        if (Session->Diagnostics(S) != UC_OK) break;
        ++Sends;
        if (LastSendNs && S.sent_ns > LastSendNs) {
            const double Interval = double(S.sent_ns - LastSendNs) / 1e6;
            SendInterval.Add(Interval);
            if ((Interval < 45 || Interval > 55) && LateSends.Num() < 4096) LateSends.Add(FVector2d(double(S.sent_ns) / 1e6, Interval));
        }
        LastSendNs = S.sent_ns;
    }
    if (!Recovering.IsEmpty()) Recover(double(Session->NowNs()));
    // The identity ledger after every publication of this latch: pending submissions, lost receipts, retirements; then
    // the actors presenting proven placements (their rows and registration) — never after a failure the ledger raised
    // (review r5 #6: applied first, so no actor work follows it), nor on a session other than the one this latch began on.
    Ledger.Tick(LastTick);
    if (bFailPending || !Session || SimEpoch != LatchEpoch) return; // the ledger raised a failure: applied at the delivery point
    // (The actors presenting proven placements: PostLatch, outside the latch, review r7 #4.)
    // WP-F9 §5: the audit at every frame of an automation run (and on request): the counts decide.
    if (GIsAutomationTesting || bAuditEveryFrame)
    {
        FString Why;
        if (!CheckAudit(Why))
        {
            ++AuditFailureCount;
            UE_LOGF(LogUCSimSession, Error, "UCSIM_AUDIT_BYPASS %ls", *Why);
        }
    }
    FrameLatchCycles += FPlatformTime::Cycles64() - C0;
    bFrameTouched = true;
}

void UUCSimSubsystem::Consume(uint32 Code, double LatchNs)
{
    const UcPublication& H = Scratch.Header;
    FString Why;
    // A coherent publication: the root frame first, frames and entities in id order, every entity sampled at the tick.
    if (H.frame_count < 1 || uint32(Scratch.Frames.Num()) != H.frame_count || uint32(Scratch.Entities.Num()) != H.entity_count ||
        Scratch.Frames[0].frame != 0)
        Why = TEXT("rows");
    else
    {
        for (int32 I = 0; I < Scratch.Entities.Num(); ++I)
        {
            if (Scratch.Entities[I].sample_tick != H.tick) Why = TEXT("sample_tick");
            if (I > 0 && Scratch.Entities[I].entity <= Scratch.Entities[I - 1].entity) Why = TEXT("entity_order");
        }
        for (int32 I = 1; I < Scratch.Frames.Num(); ++I)
            if (Scratch.Frames[I].frame <= Scratch.Frames[I - 1].frame) Why = TEXT("frame_order");
    }
    const bool bFirst = !bHaveCursor;
    if (!bFirst)
    {
        if (H.cursor.epoch != LastCursor.epoch) Why = TEXT("epoch"); // another session's publication
        else if (Code == UC_OK && (H.cursor.revision != LastCursor.revision || H.cursor.serial != LastCursor.serial + 1))
        {
            ++SerialGaps;
            Why = TEXT("serial");
        }
        if (H.tick < LastTick) Why = TEXT("tick_back");
    }
    if (Code == UC_RESYNC)
    {
        ++ResyncCount;
        Samples.Reset(); // a new baseline: interpolate from it, not across the gap
    }
    if (!Why.IsEmpty())
    {
        ++Torn;
        if (TornWhy.Num() < 16) TornWhy.Add(FString::Printf(TEXT("%s at serial %llu tick %llu"), *Why, (unsigned long long)H.cursor.serial, (unsigned long long)H.tick));
    }
    // WP-F9 §3: the ledger matches its requests' receipts (and, on a baseline, starts recovering the lost ones).
    Ledger.OnPublication(Scratch, Code == UC_RESYNC || bFirst);
    // Review r6 #3: a failure the ledger raised stops this publication here (no receipt, lane or subscriber after it).
    if (bFailPending || Ledger.IsHalted()) return;
    const bool bNewTick = bFirst || H.tick > LastTick;
    if (!bFirst && bNewTick && Code == UC_OK)
    {
        // Against the scheduler's own deadline for the tick (the timeline that covered it, uc_schedule): after a debt
        // reset the timeline restarts, which elapsed time alone would count as lateness.
        if (const uint64 Deadline = DeadlineOf(H.tick))
        {
            const double Late = (double(H.published_ns) - double(Deadline)) / 1e6;
            TickLateness.Add(Late);
            if (Late > 3 && LateTicks.Num() < 4096) LateTicks.Add(FVector3d(double(H.tick), double(H.published_ns) / 1e6, Late));
        }
        ++NewTicks;
    }
    for (const UcReceipt& R : Scratch.Receipts)
    {
        LaneQueue.OnReceipt(R.lane, R.request_id); // an exclusive request's terminal opens its lane (WP-F9 §3.2)
        ++Dispositions.FindOrAdd(R.code);
        FUCSimRequest* Q = Requests.Find(FReqKey(R.lane, R.request_id));
        if (!Q)
        {
            ++UnknownReceipts;
            continue;
        }
        if (Q->Terminals++ > 0)
        {
            ++Duplicates;
            continue;
        }
        Q->Terminal = R.code;
        Q->TerminalTick = R.tick;
        if (Q->Kind == UC_CREATE && R.code != UC_APPLIED) ToyFailure(R.lane, FString(TEXT("outcome: ")) + UCSim::DispositionName(R.code));
        Q->PublishedNs = H.published_ns;
        Q->LatchNs = uint64(LatchNs);
        ResolvedThisFrame.Add(FReqKey(R.lane, R.request_id));
        if (Q->bDriver && Q->SampleNs)
        {
            ToPublication.Add((double(H.published_ns) - double(Q->SampleNs)) / 1e6);
            ToLatch.Add((LatchNs - double(Q->SampleNs)) / 1e6);
            if (const uint64 Deadline = DeadlineOf(R.tick)) ApplyLead.Add((double(Deadline) - double(Q->SampleNs)) / 1e6);
        }
    }
    if (Code == UC_RESYNC || bFirst)
    {
        // The publications between the cursor and this baseline are gone, with their receipts; for the first read (a fresh
        // cursor: the latest baseline) so are those before it, of commands submitted right after the session opened. An
        // admitted request whose
        // target tick the baseline has passed got its terminal in one of them (or in this baseline, handled above): it
        // cannot arrive any more. It is resolved as outcome unknown, reported to its waiter, and may be evicted.
        for (auto& [Key, Q] : Requests)
            if (Q.Admission == UC_ACCEPTED && Q.Terminals == 0 && Q.TargetTick <= H.tick)
            {
                // A create's outcome is recovered (Recover, at the end of this latch and of later ones while undecided).
                if (Q.Kind == UC_CREATE)
                {
                    Recovering.AddUnique(Key);
                    continue;
                }
                Q.Terminal = UCSim::OutcomeUnknown;
                Q.Terminals = 1;
                Q.PublishedNs = H.published_ns;
                Q.LatchNs = uint64(LatchNs);
                ++OutcomeUnknownCount;
            }
    }
    if (bNewTick || Code == UC_RESYNC)
    {
        FUCSimSample S;
        S.Tick = H.tick;
        S.PublishedNs = H.published_ns;
        // The two toy bodies along X; the toy seat ship's holder.
        const UcEntityView* Ship = Scratch.Find(UCSim::ToySeatShip);
        for (int32 I = 0; I < 2; ++I)
            if (const UcEntityView* E = Scratch.Find(uint64(I + 1)))
            {
                S.XMm[I] = E->pos_mm[0];
                S.VxMmS[I] = E->vel_mm_s[0];
                S.SeatOwner[I] = Ship ? Ship->seat_holder : 0;
            }
        if (Samples.Num() >= SampleHistory) Samples.RemoveAt(0, 1, EAllowShrinking::No);
        Samples.Add(S);
    }
    LatestView.Tick = int64(H.tick);
    LatestView.Serial = int64(H.cursor.serial);
    LatestView.StateHash = UCSim::Hex(H.state_hash);
    LatestView.SessionEpoch = SimEpoch;
    LatestView.Frames = Scratch.Frames;
    LatestView.Quantums = Scratch.Quantums;
    LatestView.Bodies.SetNum(Scratch.Entities.Num());
    for (int32 I = 0; I < Scratch.Entities.Num(); ++I)
    {
        const UcEntityView& E = Scratch.Entities[I];
        LatestView.Bodies[I] = {int64(E.entity), E.pos_mm[0], E.vel_mm_s[0], int64(E.seat_holder), int64(E.sample_tick)};
    }
    LastCursor = H.cursor;
    bHaveCursor = true;
    LastTick = H.tick;
    ++PublicationCount;
    if (bFirst)
        UE_LOGF(LogUCSimSession, Log, "UCSIM_SESSION first publication game_instance=%ls epoch=%llu revision=%llu tick=%llu", *GetGameInstance()->GetName(),
               (unsigned long long)H.cursor.epoch, (unsigned long long)H.cursor.revision, (unsigned long long)H.tick);
    if (OnPublication.IsBound()) Post(FSimDelivery::EKind::Publication); // review r6 #3: at the delivery point
}

void UUCSimSubsystem::Sample(UWorld& World, float)
{
    if (!Session) return;
    FLifecycleScope Scope(*this); // review r8 (I1)
    const uint64 C0 = FPlatformTime::Cycles64();
    // The local pawn's final pose of this frame, relative to its frame (the vehicle it explores, else the level), in
    // integer millimetres. N1's toy session has no pose command: kept for /sim/state until the walking pose (N5b) is sent.
    Pose.bValid = false;
    if (const APlayerController* PC = GetGameInstance()->GetFirstLocalPlayerController(&World))
        if (const APawn* P = PC->GetPawn())
        {
            const ASCFirstPersonCharacter* C = Cast<ASCFirstPersonCharacter>(P);
            const FVector L = C ? C->GetVehicleRelativeLocation() : P->GetActorLocation();
            Pose.Frame = C && C->Vehicle ? C->Vehicle->GetName() : FString(TEXT("level"));
            for (int32 I = 0; I < 3; ++I) Pose.Mm[I] = FMath::RoundToInt64(L[I] * 10.0);
            Pose.SampleNs = Session->NowNs();
            Pose.bValid = true;
        }
    if (bDriver && DriverAllowed())
    {
        const uint64 Target = NextTargetTick();
        if (Target > DriverLastTarget)
        {
            // Every queued command keeps a reserved history slot until it is admitted (a busy run accumulates a batch),
            // and a batch never grows past the ABI's admission limit.
            if (FrameCommands.Num() >= int32(UC_QUEUE_CAPACITY)) ++BatchFull;
            else if (!Requests.MakeRoom(FrameCommands.Num() + 1)) ++HistoryFullCount; // unresolved requests fill it
            else
            {
                DriverLastTarget = Target;
                const uint64 Id = ++NextId[0];
                FrameCommands.Add(UCSim::Command(UC_THRUST, 1, Id, Id, Target, DriverSign, FrameSampleNs));
                DriverSign = -DriverSign;
            }
        }
    }
    if (!FrameCommands.IsEmpty())
    {
        uint32 Rc = UC_BUSY;
        int32 Done = 0;
        if (InjectedBusy > 0) --InjectedBusy; // tests: as if the scheduler held the session through the retries
        else if (InjectedPartial)
        {
            // Tests: the batch's first command goes, then the call returns the injected code. A real busy call that
            // submitted nothing leaves the injection armed for the next frame.
            TArray<UcCommand> First{FrameCommands[0]};
            Done = SubmitOrdered(First, Admissions, Rc);
            FrameCommands[0] = First[0]; // as retargeted
            if (Done == 1 && Rc == UC_OK)
            {
                Rc = InjectedPartial;
                InjectedPartial = 0;
                ++PartialFired;
            }
        }
        else Done = SubmitOrdered(FrameCommands, Admissions, Rc);
        // A busy call leaves the rest for the next frame (in this session only: Close and Open discard it), where its
        // admission says whether it is still in time.
        if (Rc == UC_BUSY) ++BusySubmits;
        for (int32 I = 0; I < Done; ++I) Record(FrameCommands[I], Admissions[I]);
        FrameCommands.RemoveAt(0, Done);
        // Any other failure (stopped, poisoned) admits nothing now or later; a toy create among the rest will not apply.
        if (Rc != UC_OK && Rc != UC_BUSY)
        {
            for (const UcCommand& K : FrameCommands)
                if (K.header.kind == UC_CREATE) ToyFailure(K.header.entity, FString(TEXT("discarded: the batch's submit returned ")) + UCSim::CodeName(Rc));
            FrameCommands.Reset();
        }
    }
    FrameSampleCycles += FPlatformTime::Cycles64() - C0;
    bFrameTouched = true;
}

uint32 UUCSimSubsystem::Submit(uint32 Kind, uint64 Entity, int64 DeltaVxMmS, uint64 TargetTick, UcAdmission& OutAdmission, uint64& OutRequest)
{
    OutRequest = 0;
    if (!Session) return UC_INVALID;
    if (Entity < 1 || Entity > 2) return UC_INVALID;
    const uint64 C0 = FPlatformTime::Cycles64(); // the whole call is bridge time, early returns included
    ON_SCOPE_EXIT { FrameBridgeCycles += FPlatformTime::Cycles64() - C0; };
    // Per-actor admission order across both paths: while this actor has an older command kept from a busy frame, a newer
    // one admitted now would raise its watermark and turn the kept one into a duplicate. No id is taken.
    if (FrameCommands.ContainsByPredicate([Entity](const UcCommand& K) { return K.header.entity == Entity; })) return UC_BUSY;
    // The same retention as the driver's batches: refuse rather than drop an unresolved request.
    if (!Requests.MakeRoom(FrameCommands.Num() + 1)) // the queued batch keeps its reserved slots
    {
        ++HistoryFullCount;
        return UCSim::HistoryFull;
    }
    TArray<UcCommand> C{UCSim::Command(Kind, Entity, 0, 0, TargetTick ? TargetTick : NextTargetTick(), DeltaVxMmS, Kind == UC_THRUST ? Session->NowNs() : 0)};
    TArray<UcAdmission> Out;
    // Through the lane queue (WP-F9 §5), which takes the lane's ids; the RPC's commands are ordered (thrust, the test
    // seat's claim and release): the library's dispositions, a bound session's UC_BAD_COMMAND among them, as before.
    uint32 Rc = UC_OK;
    Out.SetNumZeroed(1);
    Rc = LaneQueue.Submit(C[0], SimEpoch, ProducerRpc, Out[0]);
    const uint64 Id = C[0].header.request_id;
    OutRequest = Id;
    if (Rc == UC_OK)
    {

        OutAdmission = Out[0];
        if (FUCSimRequest* Q = Requests.Add(FReqKey(Entity, Id)))
        {
            Q->Kind = Kind;
            Q->TargetTick = C[0].header.target_tick;
            Q->SampleNs = C[0].header.sample_ns;
            Q->Admission = Out[0].code;
            Q->AdmittedNs = Out[0].admitted_ns;
        }
    }
    return Rc;
}

void UUCSimSubsystem::EndFrame()
{
    const double Now = FPlatformTime::Seconds();
    if (LastFrameEnd > 0) FrameTime.Add((Now - LastFrameEnd) * 1000.0);
    LastFrameEnd = Now;
    if (bFrameTouched)
    {
        Bridge.Add(Ms(FrameLatchCycles + FrameSampleCycles + FrameBridgeCycles));
        LatchCost.Add(Ms(FrameLatchCycles));
        SampleCost.Add(Ms(FrameSampleCycles));
    }
    FrameLatchCycles = FrameSampleCycles = FrameBridgeCycles = 0;
    bFrameTouched = false;
    if (Session && !ResolvedThisFrame.IsEmpty())
    {
        // The frame that latched these receipts' publication is handed to rendering now (display).
        const uint64 EndNs = Session->NowNs();
        for (const FReqKey& K : ResolvedThisFrame)
            if (FUCSimRequest* Q = Requests.Find(K))
            {
                Q->FrameEndNs = EndNs;
                if (Q->bDriver && Q->SampleNs) ToFrameEnd.Add((double(EndNs) - double(Q->SampleNs)) / 1e6);
            }
    }
    ResolvedThisFrame.Reset();
}

void UUCSimSubsystem::ScheduleStalls(double InMs, int32 Count, double EverySeconds)
{
    StallMs = FMath::Clamp(InMs, 0.0, 5000.0);
    StallsLeft = FMath::Max(0, Count);
    StallEvery = FMath::Max(0.0, EverySeconds);
    NextStall = FPlatformTime::Seconds();
}

bool UUCSimSubsystem::TickStalls(float)
{
    PollOpen(); // a background bundle open completes even before a world ticks the latch
    if (StallsLeft > 0 && FPlatformTime::Seconds() >= NextStall)
    {
        // A game-thread-only stall: the render thread and the session's workers keep running.
        const double S0 = Session ? double(Session->NowNs()) / 1e6 : 0;
        const double T0 = FPlatformTime::Seconds();
        FPlatformProcess::SleepNoStats(float(StallMs / 1000.0));
        const double T1 = FPlatformTime::Seconds();
        StallActual.Add((T1 - T0) * 1000.0);
        if (StallWindows.Num() < 4096) StallWindows.Add(FVector2d(S0, S0 + (T1 - T0) * 1000.0));
        --StallsLeft;
        ++StallsDone;
        NextStall = T1 + StallEvery;
    }
    return true;
}

bool UUCSimSubsystem::ReadDroppedTotal(uint64& Out)
{
    // A few milliseconds: the scheduler holds the session for one tick's step or the sender's copy, and a window's
    // edge that stays busy past this leaves its dropped-send count unreported (never one edge alone).
    constexpr double BusySeconds = 0.005;
    Out = 0;
    if (!Session) return false;
    if (InjectedStatusBusy > 0)
    {
        --InjectedStatusBusy; // tests: as if the scheduler held the session through the retries
        return false;
    }
    UcStatus S;
    if (Session->StatusFor(S, BusySeconds) != UC_OK) return false;
    Out = S.dropped_sends;
    return true;
}

void UUCSimSubsystem::ResetMetrics()
{
    for (FUCSimSeries* S : {&TickLateness, &SendInterval, &Bridge, &LatchCost, &SampleCost, &FrameTime, &ToAdmission, &ToPublication, &ToLatch, &ToFrameEnd, &ApplyLead,
                            &StallActual})
        S->Values.Reset();
    LateTicks.Reset();
    LateSends.Reset();
    StallWindows.Reset();
    Dispositions.Reset();
    NewTicks = Sends = 0;
    PublicationCount = 0;
    Torn = ResyncCount = SerialGaps = BusyFrames = BusySubmits = Retargeted = HistoryFullCount = BatchFull = OutcomeUnknownCount = UnknownReceipts = Duplicates = StallsDone = 0;
    TornWhy.Reset();
    LastSendNs = 0;
    LastFrameEnd = 0;
    MetricsSince = FPlatformTime::Seconds();
    // The window's baseline. Still busy after the retries the window has none and reports no dropped-send count (before:
    // the baseline stayed zero and the window reported every drop since the session began).
    DroppedAtReset = 0;
    bDroppedBaseline = ReadDroppedTotal(DroppedAtReset);
    DroppedBaselineEpoch = SimEpoch;
    // Requests before the reset no longer count as lost or resolved in this window.
    for (auto& [Key, Q] : Requests) Q.bDriver = false;
}

TSharedRef<FJsonObject> UUCSimSubsystem::MetricsJson()
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - MetricsSince);
    O->SetObjectField(TEXT("tick_lateness_ms"), TickLateness.Summary());
    O->SetObjectField(TEXT("send_interval_ms"), SendInterval.Summary());
    O->SetObjectField(TEXT("bridge_ms"), Bridge.Summary());
    O->SetObjectField(TEXT("latch_ms"), LatchCost.Summary());
    O->SetObjectField(TEXT("sample_ms"), SampleCost.Summary());
    O->SetObjectField(TEXT("frame_ms"), FrameTime.Summary());
    O->SetObjectField(TEXT("input_to_admission_ms"), ToAdmission.Summary());
    O->SetObjectField(TEXT("input_to_publication_ms"), ToPublication.Summary());
    O->SetObjectField(TEXT("input_to_latch_ms"), ToLatch.Summary());
    O->SetObjectField(TEXT("input_to_frame_end_ms"), ToFrameEnd.Summary());
    O->SetObjectField(TEXT("input_to_apply_deadline_ms"), ApplyLead.Summary());
    O->SetObjectField(TEXT("stall_ms"), StallActual.Summary());
    int32 Driven = 0, Resolved = 0, Applied = 0, Lost = 0, Unadmitted = 0;
    const uint64 Now = Session ? Session->NowNs() : 0;
    for (const auto& [Key, Q] : Requests)
    {
        if (!Q.bDriver) continue;
        ++Driven;
        if (Q.Admission != UC_ACCEPTED) ++Unadmitted;
        else if (Q.Terminal == UCSim::OutcomeUnknown) ++Lost; // its receipt fell out of the history: not seen
        else if (Q.Terminals > 0)
        {
            ++Resolved;
            Applied += Q.Terminal == UC_APPLIED; // the thrust took effect (the Scheduling gate requires it)
        }
        else if (Now > Q.SampleNs + 1000000000ull) ++Lost; // admitted, no terminal receipt a second later
    }
    TSharedRef<FJsonObject> C = MakeShared<FJsonObject>();
    C->SetNumberField(TEXT("publications"), double(PublicationCount));
    C->SetNumberField(TEXT("new_ticks"), double(NewTicks));
    C->SetNumberField(TEXT("resyncs"), ResyncCount);
    C->SetNumberField(TEXT("serial_gaps"), SerialGaps);
    C->SetNumberField(TEXT("torn"), Torn);
    C->SetNumberField(TEXT("busy_frames"), BusyFrames);
    C->SetNumberField(TEXT("busy_submits"), BusySubmits);
    C->SetNumberField(TEXT("retargeted"), Retargeted);
    C->SetNumberField(TEXT("history_full"), HistoryFullCount);
    C->SetNumberField(TEXT("batch_full"), BatchFull);
    C->SetNumberField(TEXT("outcome_unknown"), OutcomeUnknownCount);
    C->SetNumberField(TEXT("toy_content_failures"), ToyFailures);
    C->SetNumberField(TEXT("requests_retained"), Requests.Num());
    C->SetNumberField(TEXT("debt_resets"), double(LastSchedule.debt_resets));
    C->SetNumberField(TEXT("sends"), double(Sends));
    C->SetNumberField(TEXT("driver_requests"), Driven);
    C->SetNumberField(TEXT("driver_resolved"), Resolved);
    C->SetNumberField(TEXT("driver_applied"), Applied);
    C->SetNumberField(TEXT("driver_unadmitted"), Unadmitted);
    C->SetNumberField(TEXT("driver_lost"), Lost);
    C->SetNumberField(TEXT("duplicate_terminals"), Duplicates);
    C->SetNumberField(TEXT("unknown_receipts"), UnknownReceipts);
    C->SetNumberField(TEXT("stalls"), StallsDone);
    if (Session)
    {
        // Both edges of the window must be measured, and in one session: a busy read at either leaves the count out
        // entirely (absent in the JSON, reported as not measured), and so does a session change inside the window, the
        // new session counting from zero (before: 0 - the old baseline wrapped in uint64); never the session's whole
        // total mistaken for the window's.
        uint64 Dropped = 0;
        if (bDroppedBaseline && SimEpoch == DroppedBaselineEpoch && ReadDroppedTotal(Dropped))
            C->SetNumberField(TEXT("dropped_sends"), double(Dropped - DroppedAtReset));
        C->SetNumberField(TEXT("read_grown"), Session->Grown);
        C->SetNumberField(TEXT("busy_returns"), Session->BusyReturns);
    }
    O->SetObjectField(TEXT("counts"), C);
    TSharedRef<FJsonObject> D = MakeShared<FJsonObject>();
    for (const auto& [Code, N] : Dispositions) D->SetNumberField(UCSim::DispositionName(Code), N);
    O->SetObjectField(TEXT("dispositions"), D);
    auto Rows = [](const auto& In, int32 Width) {
        TArray<TSharedPtr<FJsonValue>> Out;
        for (const auto& V : In)
        {
            TArray<TSharedPtr<FJsonValue>> Row;
            for (int32 I = 0; I < Width; ++I) Row.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V[I] * 1000.0) / 1000.0));
            Out.Add(MakeShared<FJsonValueArray>(Row));
        }
        return Out;
    };
    O->SetArrayField(TEXT("late_ticks"), Rows(LateTicks, 3));    // [tick, published ms, lateness ms]
    O->SetArrayField(TEXT("late_sends"), Rows(LateSends, 2));    // [sent ms, interval ms]
    O->SetArrayField(TEXT("stall_windows"), Rows(StallWindows, 2)); // [start ms, end ms], session clock
    TArray<TSharedPtr<FJsonValue>> Why;
    for (const FString& W : TornWhy) Why.Add(MakeShared<FJsonValueString>(W));
    O->SetArrayField(TEXT("torn_why"), Why);
    return O;
}

TSharedRef<FJsonObject> UUCSimSubsystem::StateJson()
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("session"), Session.IsValid());
    O->SetStringField(TEXT("api"), UCSim::CodeName(UCSim::ApiCode()));
    O->SetStringField(TEXT("build"), UCSim::BuildIdentity());
    O->SetStringField(TEXT("game_instance"), GetGameInstance()->GetName());
    O->SetNumberField(TEXT("generation"), double(SimEpoch));
    O->SetNumberField(TEXT("epoch"), double(LastCursor.epoch));
    O->SetNumberField(TEXT("revision"), double(LastCursor.revision));
    O->SetNumberField(TEXT("serial"), double(LastCursor.serial));
    O->SetNumberField(TEXT("tick"), double(LastTick));
    O->SetStringField(TEXT("state_hash"), LatestView.StateHash);
    O->SetNumberField(TEXT("event_watermark"), double(Scratch.Header.event_watermark));
    O->SetNumberField(TEXT("published_ns"), double(Scratch.Header.published_ns));
    O->SetStringField(TEXT("terminal_error"), UCSim::CodeName(Terminal));
    O->SetNumberField(TEXT("torn"), Torn);
    O->SetNumberField(TEXT("resyncs"), ResyncCount);
    O->SetBoolField(TEXT("driver"), bDriver);
    O->SetBoolField(TEXT("debug"), Debug.IsValid());
    TArray<TSharedPtr<FJsonValue>> Bodies;
    for (const FUCSimBodyView& B : LatestView.Bodies)
    {
        TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("entity"), UCSim::IdString(uint64(B.Entity)));
        J->SetNumberField(TEXT("x_mm"), double(B.XMm));
        J->SetNumberField(TEXT("vx_mm_s"), double(B.VxMmS));
        J->SetNumberField(TEXT("seat_owner"), double(B.SeatOwner));
        J->SetNumberField(TEXT("sample_tick"), double(B.SampleTick));
        Bodies.Add(MakeShared<FJsonValueObject>(J));
    }
    O->SetArrayField(TEXT("bodies"), Bodies);
    O->SetArrayField(TEXT("frames"), UCSim::FramesJson(LatestView.Frames));
    O->SetArrayField(TEXT("quantum"), UCSim::QuantumJson(LatestView.Quantums));
    O->SetObjectField(TEXT("status"), StatusJson(Session.Get()));
    if (RefreshSchedule())
    {
        TSharedRef<FJsonObject> Sc = MakeShared<FJsonObject>();
        Sc->SetNumberField(TEXT("sealed_tick"), double(LastSchedule.sealed_tick));
        Sc->SetNumberField(TEXT("next_tick"), double(LastSchedule.next_tick));
        Sc->SetNumberField(TEXT("next_deadline_ms"), double(LastSchedule.next_deadline_ns) / 1e6);
        Sc->SetNumberField(TEXT("origin_tick"), double(LastSchedule.origin_tick));
        Sc->SetNumberField(TEXT("origin_ms"), double(LastSchedule.origin_ns) / 1e6);
        Sc->SetNumberField(TEXT("debt_resets"), double(LastSchedule.debt_resets));
        Sc->SetNumberField(TEXT("now_ms"), double(LastSchedule.now_ns) / 1e6);
        O->SetObjectField(TEXT("schedule"), Sc);
    }
    O->SetNumberField(TEXT("requests_retained"), Requests.Num());
    // WP-F9: the session's kind, epoch, actor, close status, queue drops, the audit and the identity ledger.
    O->SetStringField(TEXT("session_epoch"), UCSim::IdString(SimEpoch));
    O->SetStringField(TEXT("actor"), UCSim::IdString(ActorId));
    O->SetStringField(TEXT("attachment"), !Session ? TEXT("none") : Session->IsStrict() ? TEXT("strict") : Session->IsBound() ? TEXT("legacy") : TEXT("unbound"));
    O->SetBoolField(TEXT("bundle"), bBundle);
    O->SetBoolField(TEXT("opening"), IsOpening());
    O->SetStringField(TEXT("open_code"), UCSim::CodeName(OpenCode));
    O->SetBoolField(TEXT("failed"), bFailed);
    O->SetStringField(TEXT("failure"), FailWhy);
    TSharedRef<FJsonObject> CloseJ = MakeShared<FJsonObject>();
    CloseJ->SetStringField(TEXT("stop"), UCSim::CodeName(CloseStatus.Stop));
    CloseJ->SetStringField(TEXT("destroy"), UCSim::CodeName(CloseStatus.Destroy));
    O->SetObjectField(TEXT("close"), CloseJ);
    O->SetNumberField(TEXT("stale_session_drops"), LaneQueue.StaleSessionDrops());
    O->SetNumberField(TEXT("stale_placement_drops"), LaneQueue.StalePlacementDrops());
    O->SetNumberField(TEXT("unknown_kinds"), LaneQueue.UnknownKinds());
    O->SetObjectField(TEXT("audit"), AuditJson());
    TArray<TSharedPtr<FJsonValue>> Ships;
    for (const FUCPlacement* P : Ledger.All())
    {
        TSharedRef<FJsonObject> J = Ledger.Json(*P);
        if (const uint64 Rep = ReplacementOf(P->Token)) J->SetNumberField(TEXT("replaced_by"), double(Rep)); // §3.1's redraw
        Ships.Add(MakeShared<FJsonValueObject>(J));
    }
    O->SetArrayField(TEXT("ships"), Ships);
    if (Pose.bValid)
    {
        TSharedRef<FJsonObject> P = MakeShared<FJsonObject>();
        P->SetStringField(TEXT("frame"), Pose.Frame);
        P->SetArrayField(TEXT("mm"), {MakeShared<FJsonValueNumber>(double(Pose.Mm[0])), MakeShared<FJsonValueNumber>(double(Pose.Mm[1])),
                                      MakeShared<FJsonValueNumber>(double(Pose.Mm[2]))});
        P->SetNumberField(TEXT("sample_ns"), double(Pose.SampleNs));
        O->SetObjectField(TEXT("pose"), P);
    }
    int32 Threads = 0, SimThreads = 0;
    UCSim::CountThreads(Threads, SimThreads);
    const FPlatformMemoryStats M = FPlatformMemory::GetStats();
    TSharedRef<FJsonObject> L = MakeShared<FJsonObject>();
    L->SetNumberField(TEXT("live_sessions"), UCSim::LiveSessions());
    L->SetNumberField(TEXT("threads"), Threads);
    L->SetNumberField(TEXT("ucsim_threads"), SimThreads);
    L->SetNumberField(TEXT("used_physical_mb"), double(M.UsedPhysical) / (1024.0 * 1024.0));
    L->SetNumberField(TEXT("peak_used_physical_mb"), double(M.PeakUsedPhysical) / (1024.0 * 1024.0));
    O->SetObjectField(TEXT("process"), L);
    return O;
}

void UUCSimSubsystem::SetDebug(bool bOn, TOptional<FVector> AtCm, double Scale)
{
    // Review r10 #10 (I4): no presentation of a failing session (the actor neither spawned nor moved).
    if (bOn && (bFailPending || Ledger.Stopped()))
    {
        UE_LOGF(LogUCSimSession, Warning, "UCSIM_DEBUG refused session_epoch=%llu: a failure is pending", (unsigned long long)SimEpoch);
        return;
    }
    bDebugWanted = bOn;
    DebugAt = AtCm;
    DebugScale = Scale > 0 ? Scale : 1.0;
    if (!bOn)
    {
        if (AUCSimDebugActor* D = Debug.Get()) D->Destroy();
        Debug.Reset();
        return;
    }
    UWorld* W = GetGameInstance()->GetWorld();
    if (!W) return;
    FVector Origin = AtCm.Get(FVector::ZeroVector);
    FRotator Facing = FRotator::ZeroRotator;
    if (!AtCm.IsSet())
        if (APlayerController* PC = GetGameInstance()->GetFirstLocalPlayerController(W))
        {
            FVector Eye;
            FRotator View;
            PC->GetPlayerViewPoint(Eye, View);
            Origin = Eye + View.Vector() * 300.0;
            Facing = FRotator(0, View.Yaw + 90.0, 0); // the toy's X runs across the view
        }
    if (AUCSimDebugActor* D = Debug.Get())
    {
        D->SetActorLocationAndRotation(Origin, Facing);
        D->Scale = DebugScale;
        return;
    }
    FActorSpawnParameters P;
    P.ObjectFlags |= RF_Transient;
    AUCSimDebugActor* D = W->SpawnActor<AUCSimDebugActor>(Origin, Facing, P);
    if (D) D->Scale = DebugScale;
    Debug = D;
}
