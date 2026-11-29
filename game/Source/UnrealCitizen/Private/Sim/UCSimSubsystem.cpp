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
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCSimSession, Log, All);

namespace
{
constexpr int32 SampleHistory = 16;
constexpr int32 MaxRequests = 8192;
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
    Requests.Reset();
    RequestOrder.Reset();
    ResolvedThisFrame.Reset();
    Scratch = FUCSimPublication();
    Scratch.Frames.Reserve(4);
    Scratch.Entities.Reserve(8);
    Scratch.Receipts.Reserve(64);
    Scratch.Events.Reserve(64);
    int32 Threads = 0, SimThreads = 0;
    UCSim::CountThreads(Threads, SimThreads);
    UE_LOG(LogUCSimSession, Log, TEXT("UCSIM_SESSION open game_instance=%s code=%s live_sessions=%d threads=%d ucsim_threads=%d"), *GetGameInstance()->GetName(),
           UCSim::CodeName(Code), UCSim::LiveSessions(), Threads, SimThreads);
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
    int32 Threads = 0, SimThreads = 0;
    UCSim::CountThreads(Threads, SimThreads);
    UE_LOG(LogUCSimSession, Log, TEXT("UCSIM_SESSION closed game_instance=%s epoch=%llu publications=%lld torn=%d resyncs=%d live_sessions=%d threads=%d ucsim_threads=%d"),
           *GetGameInstance()->GetName(), (unsigned long long)Epoch, (long long)PublicationCount, Torn, ResyncCount, UCSim::LiveSessions(), Threads, SimThreads);
}

bool UUCSimSubsystem::Restart()
{
    if (AUCSimDebugActor* D = Debug.Get()) D->Destroy();
    Close();
    return Open();
}

double UUCSimSubsystem::Ms(uint64 Cycles) const { return FPlatformTime::ToMilliseconds64(Cycles); }

uint64 UUCSimSubsystem::NextTargetTick() const
{
    if (!Session) return 0;
    // Tick T runs at T intervals after the session started, never early: the tick after the one whose deadline passed
    // (with a millisecond of guard for the two clocks' reading) cannot have been sealed yet.
    const uint64 Estimate = (Session->NowNs() + 1000000) / UCSim::TickNanos + 1;
    return FMath::Max(Estimate, LastTick + 1);
}

void UUCSimSubsystem::Latch(UWorld& World, float)
{
    if (!Session) return;
    const uint64 C0 = FPlatformTime::Cycles64();
    FrameSampleNs = Session->NowNs(); // the frame's input sample time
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
    FrameLatchCycles += FPlatformTime::Cycles64() - C0;
    bFrameTouched = true;
    if (bDebugWanted && !Debug.IsValid()) SetDebug(true, DebugAt, DebugScale);
}

void UUCSimSubsystem::Consume(uint32 Code, double LatchNs)
{
    const UcPublication& H = Scratch.Header;
    FString Why;
    if (H.frame_count != 1 || Scratch.Frames.Num() != 1 || H.entity_count != 2 || Scratch.Entities.Num() != 2) Why = TEXT("rows");
    else
        for (int32 I = 0; I < 2; ++I)
        {
            if (Scratch.Entities[I].sample_tick != H.tick) Why = TEXT("sample_tick");
            if (Scratch.Entities[I].entity != uint64(I + 1)) Why = TEXT("entity_order");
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
        // The scheduler's deadline for tick T is T intervals after the session started.
        const double Late = (double(H.published_ns) - double(H.tick) * double(UCSim::TickNanos)) / 1e6;
        TickLateness.Add(Late);
        if (Late > 3 && LateTicks.Num() < 4096) LateTicks.Add(FVector3d(double(H.tick), double(H.published_ns) / 1e6, Late));
        ++NewTicks;
    }
    for (const UcReceipt& R : Scratch.Receipts)
    {
        ++Dispositions.FindOrAdd(R.code);
        FUCSimRequest* Q = Requests.Find(FReqKey(R.entity, R.request_id));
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
        Q->PublishedNs = H.published_ns;
        Q->LatchNs = uint64(LatchNs);
        ResolvedThisFrame.Add(FReqKey(R.entity, R.request_id));
        if (Q->bDriver && Q->SampleNs)
        {
            ToPublication.Add((double(H.published_ns) - double(Q->SampleNs)) / 1e6);
            ToLatch.Add((LatchNs - double(Q->SampleNs)) / 1e6);
            ApplyLead.Add((double(R.tick) * double(UCSim::TickNanos) - double(Q->SampleNs)) / 1e6);
        }
    }
    if (bNewTick || Code == UC_RESYNC)
    {
        FUCSimSample S;
        S.Tick = H.tick;
        S.PublishedNs = H.published_ns;
        for (int32 I = 0; I < FMath::Min(2, Scratch.Entities.Num()); ++I)
        {
            S.XMm[I] = Scratch.Entities[I].x_mm;
            S.VxMmS[I] = Scratch.Entities[I].vx_mm_s;
            S.SeatOwner[I] = Scratch.Entities[I].seat_owner;
        }
        if (Samples.Num() >= SampleHistory) Samples.RemoveAt(0, 1, EAllowShrinking::No);
        Samples.Add(S);
    }
    LatestView.Tick = int64(H.tick);
    LatestView.Serial = int64(H.cursor.serial);
    LatestView.StateHash = UCSim::Hex(H.state_hash);
    LatestView.Bodies.SetNum(Scratch.Entities.Num());
    for (int32 I = 0; I < Scratch.Entities.Num(); ++I)
    {
        const UcEntityView& E = Scratch.Entities[I];
        LatestView.Bodies[I] = {int64(E.entity), E.x_mm, E.vx_mm_s, int64(E.seat_owner), int64(E.sample_tick)};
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
            DriverLastTarget = Target;
            const uint64 Id = ++NextId[0];
            FrameCommands.Add(UCSim::Command(UC_THRUST, 1, Id, Id, Target, DriverSign, FrameSampleNs));
            DriverSign = -DriverSign;
        }
    }
    if (!FrameCommands.IsEmpty())
    {
        const uint32 Rc = Session->Submit(FrameCommands, Admissions);
        // UC_BUSY admitted nothing (the scheduler held the session through the retries): the batch goes again next frame,
        // where its admission says whether it is still in time.
        if (Rc == UC_BUSY) ++BusySubmits;
        for (int32 I = 0; I < FrameCommands.Num() && Rc != UC_BUSY; ++I)
        {
            const UcCommandHeader& C = FrameCommands[I].header;
            const FReqKey Key(C.entity, C.request_id);
            FUCSimRequest& Q = Requests.Add(Key);
            Q.Entity = C.entity;
            Q.Request = C.request_id;
            Q.Kind = C.kind;
            Q.TargetTick = C.target_tick;
            Q.SampleNs = C.sample_ns;
            Q.bDriver = true;
            Q.Admission = Rc == UC_OK ? Admissions[I].code : 0;
            Q.AdmittedNs = Rc == UC_OK ? Admissions[I].admitted_ns : 0;
            ++Dispositions.FindOrAdd(Rc == UC_OK ? Admissions[I].code : 0);
            if (Rc == UC_OK && Q.SampleNs) ToAdmission.Add((double(Q.AdmittedNs) - double(Q.SampleNs)) / 1e6);
            RequestOrder.Add(Key);
        }
        if (Rc != UC_BUSY) FrameCommands.Reset();
        if (RequestOrder.Num() > MaxRequests)
        {
            const int32 Drop = RequestOrder.Num() - MaxRequests + 1024;
            for (int32 I = 0; I < Drop; ++I) Requests.Remove(RequestOrder[I]);
            RequestOrder.RemoveAt(0, Drop);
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
    const uint64 C0 = FPlatformTime::Cycles64();
    const uint64 Id = ++NextId[Entity - 1];
    const uint64 Target = TargetTick ? TargetTick : NextTargetTick();
    const UcCommand C = UCSim::Command(Kind, Entity, Id, Id, Target, DeltaVxMmS, Kind == UC_THRUST ? Session->NowNs() : 0);
    TArray<UcAdmission> Out;
    const uint32 Rc = Session->Submit(TConstArrayView<UcCommand>(&C, 1), Out);
    OutRequest = Id;
    if (Rc == UC_OK)
    {
        OutAdmission = Out[0];
        const FReqKey Key(Entity, Id);
        FUCSimRequest& Q = Requests.Add(Key);
        Q.Entity = Entity;
        Q.Request = Id;
        Q.Kind = Kind;
        Q.TargetTick = Target;
        Q.SampleNs = C.header.sample_ns;
        Q.Admission = Out[0].code;
        Q.AdmittedNs = Out[0].admitted_ns;
        RequestOrder.Add(Key);
    }
    FrameBridgeCycles += FPlatformTime::Cycles64() - C0;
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
    Torn = ResyncCount = SerialGaps = BusyFrames = BusySubmits = UnknownReceipts = Duplicates = StallsDone = 0;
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
        J->SetNumberField(TEXT("entity"), double(B.Entity));
        J->SetNumberField(TEXT("x_mm"), double(B.XMm));
        J->SetNumberField(TEXT("vx_mm_s"), double(B.VxMmS));
        J->SetNumberField(TEXT("seat_owner"), double(B.SeatOwner));
        J->SetNumberField(TEXT("sample_tick"), double(B.SampleTick));
        Bodies.Add(MakeShared<FJsonValueObject>(J));
    }
    O->SetArrayField(TEXT("bodies"), Bodies);
    O->SetObjectField(TEXT("status"), StatusJson(Session.Get()));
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
