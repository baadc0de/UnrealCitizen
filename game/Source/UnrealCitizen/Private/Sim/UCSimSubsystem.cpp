// WP-N1b: the game instance's ucsim session (UCSimSubsystem.h).
#include "Sim/UCSimSubsystem.h"
#include "Sim/UCSimDebugActor.h"
#include "SCFirstPersonCharacter.h"
#include "SCVehicle.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCSimSession, Log, All);

namespace
{
constexpr int32 SampleHistory = 16;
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

bool UUCSimSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    // A game instance of a game, standalone or PIE client; not commandlets (prep) or -UCNoSim.
    return !IsRunningCommandlet() && !IsRunningDedicatedServer() && !FParse::Param(FCommandLine::Get(), TEXT("UCNoSim")) && Super::ShouldCreateSubsystem(Outer);
}

void UUCSimSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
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
    Close();
    Super::Deinitialize();
}

bool UUCSimSubsystem::Open()
{
    uint32 Code = 0;
    Session = FUCSimSession::Create(UC_LIVE, Code);
    bHaveCursor = false;
    LastCursor = UCSim::FreshCursor();
    LastTick = 0;
    Samples.Reset();
    LatestView = FUCSimView();
    Terminal = 0;
    NextId[0] = NextId[1] = 0;
    DriverLastTarget = 0;
    // A new generation: nothing of the previous session (its requests, a batch kept after a busy submit, its timeline)
    // can reach this one, whose ids start again at one.
    ++SessionGeneration;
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
    if (Session)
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
    UE_LOG(LogUCSimSession, Log,
           TEXT("UCSIM_SESSION open game_instance=%s code=%s toy_content submitted=%d kept=%d failures=%d live_sessions=%d threads=%d ucsim_threads=%d"),
           *GetGameInstance()->GetName(), UCSim::CodeName(Code), ToySubmitted, ToyKept, ToyFailures, UCSim::LiveSessions(), Threads, SimThreads);
    return Session.IsValid();
}

void UUCSimSubsystem::Close()
{
    if (!Session) return;
    // Stop cancels pending requests in a final publication; destroy joins the scheduler and the loopback sender. This
    // thread is the session's only caller.
    Session->Stop();
    const uint64 Epoch = LastCursor.epoch;
    Session.Reset();
    FrameCommands.Reset(); // never submitted to a later session
    ResolvedThisFrame.Reset();
    int32 Threads = 0, SimThreads = 0;
    UCSim::CountThreads(Threads, SimThreads);
    UE_LOG(LogUCSimSession, Log, TEXT("UCSIM_SESSION closed game_instance=%s epoch=%llu publications=%lld torn=%d resyncs=%d live_sessions=%d threads=%d ucsim_threads=%d"),
           *GetGameInstance()->GetName(), (unsigned long long)Epoch, (long long)PublicationCount, Torn, ResyncCount, UCSim::LiveSessions(), Threads, SimThreads);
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
    if (C.kind == UC_CREATE && Admission.code != UC_ACCEPTED) ToyFailure(C.entity, FString(TEXT("not admitted: ")) + UCSim::DispositionName(Admission.code));
    return Q;
}

void UUCSimSubsystem::ToyFailure(uint64 Lane, const FString& Why)
{
    ++ToyFailures;
    UE_LOG(LogUCSimSession, Warning, TEXT("UCSIM_TOY_CONTENT create lane=%llu %s"), (unsigned long long)Lane, *Why);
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
        Q->TerminalTick = DecidedTick;
        Q->PublishedNs = Scratch.Header.published_ns;
        Q->LatchNs = uint64(LatchNs);
        if (Decided == UCSim::OutcomeUnknown) ++OutcomeUnknownCount;
        if (Decided != UC_APPLIED) ToyFailure(Key.Key, FString(TEXT("recovered outcome: ")) + UCSim::DispositionName(Decided));
        Recovering.RemoveAt(I);
    }
}

bool UUCSimSubsystem::Restart()
{
    if (AUCSimDebugActor* D = Debug.Get()) D->Destroy();
    Close();
    return Open();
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
    // In array order, one command per call: a late command (the scheduler sealed its target between the target choice and
    // the submit) is retargeted and admitted before any later command of its actor can raise the watermark past it.
    return Session->SubmitInOrder(Commands, Out, [this] { return NextTargetTick(); }, OutCode, Retargeted);
}

void UUCSimSubsystem::Latch(UWorld& World, float)
{
    if (!Session) return;
    const uint64 C0 = FPlatformTime::Cycles64();
    FrameSampleNs = Session->NowNs(); // the frame's input sample time
    RefreshSchedule(); // the timeline this frame's publications and targets use
    for (int32 I = 0; I < int32(UC_HISTORY_CAPACITY) + 2; ++I)
    {
        const uint32 Rc = Session->Read(bHaveCursor ? LastCursor : UCSim::FreshCursor(), Scratch);
        if (Rc == UC_NO_DATA) break;
        if (Rc == UC_BUSY)
        {
            ++BusyFrames; // the scheduler holds the session: the rest is read next frame
            break;
        }
        if (Rc == UC_OK || Rc == UC_RESYNC)
        {
            Consume(Rc, double(Session->NowNs()));
            continue;
        }
        if (Terminal == 0)
        {
            Terminal = Rc;
            UE_LOG(LogUCSimSession, Error, TEXT("UCSIM_TERMINAL read returned %s: no further publications"), UCSim::CodeName(Rc));
        }
        break;
    }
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
    FrameLatchCycles += FPlatformTime::Cycles64() - C0;
    bFrameTouched = true;
    if (bDebugWanted && !Debug.IsValid()) SetDebug(true, DebugAt, DebugScale);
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
        UE_LOG(LogUCSimSession, Log, TEXT("UCSIM_SESSION first publication game_instance=%s epoch=%llu revision=%llu tick=%llu"), *GetGameInstance()->GetName(),
               (unsigned long long)H.cursor.epoch, (unsigned long long)H.cursor.revision, (unsigned long long)H.tick);
    OnPublication.Broadcast(LatestView);
}

void UUCSimSubsystem::Sample(UWorld& World, float)
{
    if (!Session) return;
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
    if (bDriver)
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
    const uint64 Id = ++NextId[Entity - 1];
    TArray<UcCommand> C{UCSim::Command(Kind, Entity, Id, Id, TargetTick ? TargetTick : NextTargetTick(), DeltaVxMmS, Kind == UC_THRUST ? Session->NowNs() : 0)};
    TArray<UcAdmission> Out;
    // An explicit target is the caller's: only a defaulted one is retargeted after a late admission.
    uint32 Rc = UC_OK;
    if (TargetTick) Rc = Session->Submit(C, Out);
    else SubmitOrdered(C, Out, Rc);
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
    DroppedAtReset = 0;
    if (Session)
    {
        UcStatus S;
        if (Session->Status(S) == UC_OK) DroppedAtReset = S.dropped_sends;
    }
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
    int32 Driven = 0, Resolved = 0, Lost = 0, Unadmitted = 0;
    const uint64 Now = Session ? Session->NowNs() : 0;
    for (const auto& [Key, Q] : Requests)
    {
        if (!Q.bDriver) continue;
        ++Driven;
        if (Q.Admission != UC_ACCEPTED) ++Unadmitted;
        else if (Q.Terminal == UCSim::OutcomeUnknown) ++Lost; // its receipt fell out of the history: not seen
        else if (Q.Terminals > 0) ++Resolved;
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
    C->SetNumberField(TEXT("driver_unadmitted"), Unadmitted);
    C->SetNumberField(TEXT("driver_lost"), Lost);
    C->SetNumberField(TEXT("duplicate_terminals"), Duplicates);
    C->SetNumberField(TEXT("unknown_receipts"), UnknownReceipts);
    C->SetNumberField(TEXT("stalls"), StallsDone);
    if (Session)
    {
        UcStatus S;
        if (Session->Status(S) == UC_OK) C->SetNumberField(TEXT("dropped_sends"), double(S.dropped_sends - DroppedAtReset));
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
    O->SetNumberField(TEXT("generation"), double(SessionGeneration));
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
