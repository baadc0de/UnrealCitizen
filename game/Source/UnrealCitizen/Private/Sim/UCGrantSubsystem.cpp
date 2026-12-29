// WP-N5b: the ucsim arbiter of a game instance (UCGrantSubsystem.h).
#include "Sim/UCGrantSubsystem.h"
#include "SCFirstPersonCharacter.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Sim/UCSimSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCGrant, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarRenewMargin(TEXT("uc.Grants.RenewMarginTicks"), 300,
                                            TEXT("WP-N5b: a held lease is renewed when this many ticks of it are left (provisional: half the 600-tick TTL)"));
TAutoConsoleVariable<int32> CVarPoseTicks(TEXT("uc.Grants.PoseEveryTicks"), 3,
                                          TEXT("WP-N5b: walking samples every N registrar ticks (3: 20 Hz at 60 Hz ticks); 0 off"));
constexpr int32 RecordHistory = 1024;
constexpr int32 DoorWatchFrames = 6;
constexpr int32 HeldCheckFrames = 30;
constexpr double HeldCheckSeconds = 0.25;
int32 GFailOpens = 0; // tests (FailNextOpens)

/** The arbiters of this process attached through their instance's session to the process registrar (WP-F9 §2.1: created
 *  once by UCSim::ProcessRegistrar, destroyed only at module shutdown). */
struct FProcessRegistrar
{
    int32 Users = 0;
    /** Request ids per actor for the registrar's lifetime (the process's): it keeps every admission, so an id is never
     *  reused while the process lives. */
    TMap<uint64, uint64> NextRequest;
};
FProcessRegistrar& Registrar()
{
    static FProcessRegistrar R;
    return R;
}

bool GrantsEnabled() { return UUCSimSubsystem::GrantsEnabled(); }

/** Session errors no retry recovers from (ucsim.h: UC_PANIC/UC_POISONED are terminal; a stopped, incompatible or unsupported
 *  session answers nothing more). UC_BUSY, UC_NO_DATA and UC_RESYNC are retried. */
bool IsTerminalCode(uint32 Rc)
{
    return Rc == UC_PANIC || Rc == UC_POISONED || Rc == UC_STOPPED || Rc == UC_INCOMPATIBLE || Rc == UC_UNSUPPORTED;
}

const TCHAR* OpName(uint32 Op)
{
    switch (Op)
    {
    case UC_CLAIM: return TEXT("claim");
    case UC_RELEASE: return TEXT("release");
    case UC_USE: return TEXT("use");
    case UC_RENEW: return TEXT("renew");
    case UC_SET: return TEXT("set");
    default: return TEXT("unknown");
    }
}
const TCHAR* KindName(uint32 Kind)
{
    switch (Kind)
    {
    case UC_SEAT: return TEXT("seat");
    case UC_DOOR: return TEXT("door");
    case UC_PAD: return TEXT("pad");
    case UC_GARAGE: return TEXT("garage");
    case UC_FLIGHT_CONTROL: return TEXT("flight_control");
    case UC_POSE: return TEXT("pose");
    case UC_LIFT: return TEXT("lift");
    // Review r5 #17: a registered ship's resources, named as the shared formatter names them.
    case UC_SHIP_SEAT: return SCGrants::KindName(ESCGrantKind::ShipSeat);
    case UC_SHIP_DOOR: return SCGrants::KindName(ESCGrantKind::ShipDoor);
    case UC_SHIP_LIFT: return SCGrants::KindName(ESCGrantKind::ShipLift);
    default: return TEXT("unknown");
    }
}
FString Hex(uint64 V) { return FString::Printf(TEXT("%016llx"), (unsigned long long)V); }
TSharedRef<FJsonObject> ViewObject(const UcGrantView& V)
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("tick"), double(V.tick));
    O->SetNumberField(TEXT("holder"), double(V.holder));
    O->SetNumberField(TEXT("epoch"), double(V.epoch));
    O->SetNumberField(TEXT("expires"), double(V.expires));
    O->SetNumberField(TEXT("value"), double(V.value));
    O->SetNumberField(TEXT("seat"), double(V.seat));
    O->SetStringField(TEXT("seat_hex"), Hex(V.seat));
    O->SetNumberField(TEXT("pose_epoch"), double(V.pose_epoch));
    O->SetStringField(TEXT("movement"), V.movement == UC_SEATED ? TEXT("seated") : TEXT("walking"));
    O->SetNumberField(TEXT("x_mm"), double(V.x_mm));
    return O;
}
} // namespace

UUCGrantSubsystem* UUCGrantSubsystem::Get(const UObject* WorldContext)
{
    const UWorld* W = GEngine && WorldContext ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
    const UGameInstance* GI = W ? W->GetGameInstance() : nullptr;
    return GI ? GI->GetSubsystem<UUCGrantSubsystem>() : nullptr;
}

bool UUCGrantSubsystem::ShouldCreateSubsystem(UObject* Outer) const { return GrantsEnabled() && Super::ShouldCreateSubsystem(Outer); }

uint64 UUCGrantSubsystem::RegistrarToken() { return UCSim::ProcessRegistrarToken(); }
int32 UUCGrantSubsystem::RegistrarUsers() { return Registrar().Users; }
int32 UUCGrantSubsystem::SessionsPerGameInstance() { return 0; } // WP-F9 §2.2: grants go through the instance's one session

void UUCGrantSubsystem::FailNextOpens(int32 N) { GFailOpens = FMath::Max(0, N); }

void UUCGrantSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // WP-F9 §2.2: the arbiter submits and reads grants through the instance's one session, which the sim subsystem owns.
    UUCSimSubsystem* Sim = Collection.InitializeDependency<UUCSimSubsystem>();
    if (Sim)
    {
        Sim->OnSessionOpened.AddUObject(this, &UUCGrantSubsystem::Bind);
        Sim->OnSessionClosing.AddUObject(this, &UUCGrantSubsystem::Unbind);
    }
    if (GFailOpens > 0)
    {
        --GFailOpens; // test: as if the library or the registrar refused the session
        UE_LOG(LogUCGrant, Error, TEXT("UCGRANT_SESSION open failed (injected)"));
    }
    else if (Sim && Sim->HasSession() && Sim->IsBound())
    {
        Bind(*Sim);
        return;
    }
    // Shared grants are configured (this subsystem exists) but its session is not open: fail closed. Every exclusive action
    // of this game instance is refused (SCGrants::Denying) rather than granted locally; -UCNoGrants opts out explicitly.
    bOpenFailed = true;
    ++Count.OpenFailures;
    UE_LOG(LogUCGrant, Error, TEXT("UCGRANT_FAIL_CLOSED game_instance=%s: the grant session did not open; seats, doors, lifts, pads and Garage retrievals are refused"),
           *GetGameInstance()->GetName());
}

void UUCGrantSubsystem::Deinitialize()
{
    // Review r7 #1, #2: the instance's coordinated shutdown: marked shutting down before any teardown callback, the session
    // closed (this arbiter unbinds and queues its answers), both queues settled in one order, to empty, before this owner
    // goes. Without the sim subsystem, this arbiter's own answers are settled here.
    UUCSimSubsystem* Owner = GetGameInstance()->GetSubsystem<UUCSimSubsystem>();
    TOptional<UUCSimSubsystem::FLifecycleEntry> Entry; // review r9 (S1): the shutdown's coordinating owner, an allowed caller
    if (Owner) Entry.Emplace(*Owner, UUCSimSubsystem::FLifecycleKey(), TEXT("arbiter deinitialize"));
    if (Owner) Owner->Shutdown();
    Close();
    if (Owner) Owner->ShutdownDrain();
    else
        for (int32 N = 0; DeliverOne(); ++N)
            if (!ensureMsgf(N < 1000000, TEXT("UCGRANT_SHUTDOWN the drain did not empty"))) break;
    Entry.Reset();
    if (UUCSimSubsystem* Sim = Owner)
    {
        Sim->OnSessionOpened.RemoveAll(this);
        Sim->OnSessionClosing.RemoveAll(this);
    }
    Super::Deinitialize();
}

void UUCGrantSubsystem::Bind(UUCSimSubsystem& Sim)
{
    const UcApi* A = UCSim::Api();
    if (!A || !(A->capabilities & UC_CAP_RENEW) || !(A->capabilities & UC_CAP_SEAT_CATALOG) || !(A->capabilities & UC_CAP_SET) || !(A->capabilities & UC_CAP_LIFT))
    {
        UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_SESSION unavailable: the library lacks the N5b capabilities (code=%s)"), UCSim::CodeName(UCSim::ApiCode()));
        return;
    }
    if (!Sim.HasSession() || !Sim.IsBound()) return;
    Close();
    Session = Sim.MutableSession();
    ActorId = Sim.Actor();
    bStrict = Sim.IsStrict();
    SessionEpoch = Sim.SessionEpoch();
    // Review r4 #7: the failure state is the session's: a new session binds unfailed (a failure of the previous one was
    // applied, or discarded with it at its close).
    if (bOpenFailed)
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_SESSION rebound game_instance=%s session_epoch=%llu: the previous session's failure cleared"), *GetGameInstance()->GetName(),
               (unsigned long long)SessionEpoch);
    bOpenFailed = false;
    AuditAccepted = 0; // the library counts this attachment's first admissions from its attach
    FProcessRegistrar& R = Registrar();
    ++R.Users;
    MyPoseEpoch = 1;
    UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_SESSION open game_instance=%s actor=%llu token=%llu users=%d attachment=%s session_epoch=%llu"),
           *GetGameInstance()->GetName(), (unsigned long long)ActorId, (unsigned long long)RegistrarToken(), R.Users, bStrict ? TEXT("strict") : TEXT("legacy"),
           (unsigned long long)SessionEpoch);
}

void UUCGrantSubsystem::Unbind(UUCSimSubsystem&) { Close(); }

bool UUCGrantSubsystem::FailurePending() const
{
    // Review r6 #5: the arbiter's own terminal (seen by any read, or a test's injected one) as well as the instance's.
    const UUCSimSubsystem* Sim = GetGameInstance() ? GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr;
    return DeferredFailCode || PendingFailure || (Sim && Sim->IsFailPending());
}

void UUCGrantSubsystem::Close()
{
    UUCSimSubsystem* Sim = GetGameInstance() ? GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr;
    TOptional<UUCSimSubsystem::FLifecycleScope> Scope;
    if (Sim) Scope.Emplace(*Sim);
    // Review r5 #1: also when already unbound (Bind's own call): whatever a late delivery left behind is drained here.
    if (!Session)
    {
        Drain(false);
        return;
    }
    // The sim subsystem closes the session after this. Its stop seals this actor's queued requests as denied, and its detach
    // retires a strict attachment's handles only; every other lease stays fenced until its release or expiry (N5a). So what
    // this actor holds is released first, while the session can still carry it, and only then is the arbiter unbound: the
    // holders are told of a loss that the registrar knows of too, whatever closes the session.
    ReleaseBeforeClose();
    Session = nullptr;
    Drain(true);
    // Review r10 #3 (I2, I4): what every vehicle of the world holds for the session that ended is settled here, at the
    // arbiter's own unbind (a terminal close with no replacement included): its door orders' waiters answered once, at the
    // owner's delivery point.
    if (Sim) Sim->SettleSurvivingVehicles();
}

void UUCGrantSubsystem::ReleaseBeforeClose()
{
    // Nothing is sent on a session that is failing or has failed: its leases run out.
    const UUCSimSubsystem* Sim = GetGameInstance() ? GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr;
    if (!Session || bOpenFailed || FailurePending() || (Sim && Sim->HasFailed())) return;
    // What this actor holds, or can hold by the time the session stops: its grants, the claims the registrar has and has not
    // answered here yet, and the releases it has not decided (the stop would cancel them). Per resource: those claims, and
    // the epoch a release was sent under.
    struct FHold
    {
        TArray<uint64> Claims;
        uint64 Sent = 0;
    };
    TMap<FSCGrantKey, FHold> Holds;
    auto Hold = [&Holds](const FSCGrantKey& Key) -> FHold* {
        // A registered ship's resources go with their handle, at the detach.
        const bool bShip = Key.Kind == ESCGrantKind::ShipSeat || Key.Kind == ESCGrantKind::ShipDoor || Key.Kind == ESCGrantKind::ShipLift;
        return bShip ? nullptr : &Holds.FindOrAdd(Key);
    };
    for (const auto& [Key, H] : Held) Hold(Key);
    for (const FDeferredRelease& D : DeferredReleases) Hold(D.Key);
    for (const TArray<FUCGrantRecord>* List : {&Queue, &InFlight})
        for (const FUCGrantRecord& R : *List)
        {
            if (R.Operation != UC_RELEASE && (R.Operation != UC_CLAIM || !R.Submits)) continue;
            FHold* H = Hold(R.Key);
            if (H && R.Operation == UC_CLAIM) H->Claims.Add(R.Id);
            else if (H && R.Submits) H->Sent = R.Epoch;
        }
    if (Holds.IsEmpty()) return;
    // The registrar decides a release one delivery (a tick or two) after it was sent, on the session's own threads: waited
    // for here, within a bound.
    const int32 Asked = Holds.Num();
    const double Start = FPlatformTime::Seconds();
    uint32 Rc = UC_OK;
    while (!Holds.IsEmpty() && !IsTerminalCode(Rc) && FPlatformTime::Seconds() - Start < CloseReleaseSeconds)
    {
        for (auto It = Holds.CreateIterator(); It && !IsTerminalCode(Rc); ++It)
        {
            const FSCGrantKey Key = It.Key();
            FHold& H = It.Value();
            UcGrantView V = UCSim::Record<UcGrantView>();
            while (!H.Claims.IsEmpty() && (Rc = Session->GrantRead(uint32(Key.Kind), Key.Id, ActorId, H.Claims.Last(), V)) == UC_OK && V.terminal) H.Claims.Pop();
            if (!H.Claims.IsEmpty() || (Rc = Session->GrantRead(uint32(Key.Kind), Key.Id, ActorId, 0, V)) != UC_OK) continue;
            if (V.holder != ActorId)
            {
                It.RemoveCurrent();
                continue;
            }
            if (H.Sent == V.epoch) continue;
            UcGrantCommand C = UCSim::Record<UcGrantCommand>();
            C.operation = UC_RELEASE;
            C.kind = uint32(Key.Kind);
            C.resource = Key.Id;
            C.request_id = ++Registrar().NextRequest.FindOrAdd(ActorId);
            C.epoch = V.epoch;
            UcGrantAdmission A{};
            Rc = Session->GrantSubmit(C, A);
            if (Rc != UC_OK || A.code != UC_ACCEPTED) continue; // busy or full: again on the next pass
            H.Sent = V.epoch;
            ++Count.Submitted;
            ++Count.Admitted;
            ++AuditAccepted;
        }
        if (!Holds.IsEmpty()) FPlatformProcess::Sleep(0.001f);
    }
    UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_RELEASE_AT_CLOSE actor=%llu resources=%d left=%d ms=%.1f%s"), (unsigned long long)ActorId, Asked, Holds.Num(),
           (FPlatformTime::Seconds() - Start) * 1000.0, Holds.IsEmpty() ? TEXT("") : TEXT(" (what is left runs out with its lease)"));
}

void UUCGrantSubsystem::Drain(bool bWasBound)
{
    FProcessRegistrar& R = Registrar();
    if (bWasBound)
    {
        // The process's sessions and ucsim workers after this one is gone (its workers joined): the Lifetime gate's
        // at-exit check reads them when this is the last session to close.
        int32 Threads = 0, SimThreads = 0;
        UCSim::CountThreads(Threads, SimThreads);
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_SESSION closed actor=%llu submitted=%d granted=%d denied=%d in_flight=%d queued=%d live_sessions=%d threads=%d ucsim_threads=%d"),
               (unsigned long long)ActorId, Count.Submitted, Count.Granted, Count.Denied, InFlight.Num(), Queue.Num(), UCSim::LiveSessions(), Threads,
               SimThreads);
    }
    // No decision will be read for what is still queued or in flight: its callers learn that (bUnknown) instead of waiting.
    // Queued, in flight and deferred releases alike, each exactly once (taken out first: a callback may ask again, and
    // is then answered at once by Enqueue).
    TArray<FUCGrantRecord> Undecided = MoveTemp(Queue);
    Undecided.Append(MoveTemp(InFlight));
    TArray<FDeferredRelease> Deferred = MoveTemp(DeferredReleases);
    // Review r7 #9: a deferred release already submitted is answered under the handle its caller holds.
    Queue.Reset();
    InFlight.Reset();
    DeferredReleases.Reset();
    Releasing.Reset(); // review r8 #10: every release of the closed session settled with it
    // Review r4 #8: every grant still held is lost with the session, whatever closes it (a restart, a sim-originated
    // failure, the arbiter's own): each holder is told once, after the undecided callers are answered, with this arbiter
    // already unbound (a callback that asks again is answered at once).
    TArray<TPair<FSCGrantKey, FSCGrantLost>> Losses;
    for (auto& [Key, H] : Held)
        if (H.OnLost) Losses.Emplace(Key, MoveTemp(H.OnLost));
    Count.Lost += Held.Num();
    if (Held.Num())
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_LOST actor=%llu held=%d: lost with the session closing"), (unsigned long long)ActorId, Held.Num());
    Held.Reset();
    // Review r4 #7: a failure seen on this session and not applied yet is this session's: discarded with it.
    if (PendingFailure || DeferredFailCode)
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_FAIL_DISCARDED actor=%llu pending=%s deferred=%s: its session closes"), (unsigned long long)ActorId,
               UCSim::CodeName(PendingFailure), UCSim::CodeName(DeferredFailCode));
    PendingFailure = 0;
    DeferredFailCode = 0;
    // Review r6: every answer queued for the delivery point, none run here (a callback that asks again is answered there).
    for (FUCGrantRecord& U : Undecided)
        if (U.Done && !U.bAbandoned)
        {
            FSCGrantOutcome O;
            O.bUnknown = true;
            O.Request = U.Id;
            ++Count.Unknown;
            PostDone(MoveTemp(U.Done), O, U.AnswerId()); // review r8 #2: under the handle its caller holds
        }
    for (FDeferredRelease& D : Deferred)
        if (D.Done)
        {
            FSCGrantOutcome O;
            O.bUnknown = true;
            ++Count.Unknown;
            PostDone(MoveTemp(D.Done), O, D.Handle);
        }
    // WP-F9 §2.1: the registrar lives for the process (destroyed at module shutdown): request ids are never reissued.
    if (bWasBound) --R.Users;
    for (TPair<FSCGrantKey, FSCGrantLost>& Lost : Losses) PostLost(Lost.Key, MoveTemp(Lost.Value));
}

void UUCGrantSubsystem::Post(FDelivery&& D)
{
    D.Seq = UUCSimSubsystem::NextDeliveryOrder();
    D.Epoch = SessionEpoch; // the session it is owed by (the last bound one when unbound: never current again)
    Deliveries.Add(MoveTemp(D));
}

void UUCGrantSubsystem::PostDone(FSCGrantDone&& InDone, const FSCGrantOutcome& O, uint64 Request)
{
    if (!InDone) return;
    FDelivery D;
    D.Request = Request;
    D.Outcome = O;
    D.Done = MoveTemp(InDone);
    Post(MoveTemp(D));
}

void UUCGrantSubsystem::PostLost(const FSCGrantKey& Key, FSCGrantLost&& InLost)
{
    if (!InLost) return;
    FDelivery D;
    D.bLoss = true;
    D.Key = Key;
    D.Lost = MoveTemp(InLost);
    Post(MoveTemp(D));
}

uint64 UUCGrantSubsystem::Answer(FUCGrantRecord& R, const FSCGrantOutcome& O)
{
    // Review r8 #2: a request answered at once keeps the handle its caller holds (a deferred release's), else gets one.
    if (!R.Handle) return PostAnswer(MoveTemp(R.Done), O);
    PostDone(MoveTemp(R.Done), O, R.Handle);
    return R.Handle;
}

uint64 UUCGrantSubsystem::PostAnswer(FSCGrantDone&& InDone, const FSCGrantOutcome& O)
{
    const uint64 Handle = AnswerHandleBit | ++NextAnswerHandle;
    PostDone(MoveTemp(InDone), O, Handle);
    return Handle;
}

bool UUCGrantSubsystem::DeliverOne()
{
    if (Deliveries.IsEmpty()) return false;
    // Review r10 #2 (I1): a delivered callback runs with no allowed caller's permission, whoever drains.
    UUCSimSubsystem* Sim = GetGameInstance() ? GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr;
    TOptional<TGuardValue<int32>> NoEntry;
    if (Sim) NoEntry.Emplace(Sim->EntryDepth, 0);
    FDelivery D = MoveTemp(Deliveries[0]);
    Deliveries.RemoveAt(0, EAllowShrinking::No);
    // The one test of authority for every kind of delivery: the session that owes it is still open and not failing.
    const bool bCurrent = Current(D.Epoch) && !FailurePending();
    if (D.bPresentation)
    {
        // Review r7 #3: the door's and lift's delegates (door motion, lift requests) run here, never inside the latch; a
        // closed session's state is not presented.
        if (bCurrent) D.Apply();
        return true;
    }
    if (D.bLoss)
    {
        // A loss is reported whatever session owed it, once (counted at its call, review r6 #15).
        ++LossCalls.FindOrAdd(D.Key);
        D.Lost();
        return true;
    }
    if (D.bAbandoned)
    {
        // Abandoned after its decision was read (review r6 #9): its callback never runs, and a hold it installed goes back.
        if (D.bClaimGrant && bCurrent)
            if (const FHeld* H = Held.Find(D.Key); H && H->Epoch == D.HoldEpoch) Release(D.Key);
        return true;
    }
    FSCGrantOutcome O = D.Outcome;
    if (!bCurrent)
    {
        // Owed by a session that has closed or is failing since: never a success. Its caller learns that (unknown), once,
        // with the receipt of what the registrar decided and nothing to act on (no motion, no follow-up order); a hold the
        // decision installed goes with that close and was never this caller's (no loss notice follows).
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_DECISION_DISCARDED actor=%llu request=%llx owed_by=%llu session_epoch=%llu bound=%d: answered unknown"),
               (unsigned long long)ActorId, (unsigned long long)D.Request, (unsigned long long)D.Epoch, (unsigned long long)SessionEpoch, Session ? 1 : 0);
        if (!D.Outcome.bUnknown) ++Count.Unknown; // review r7 #16: an answer queued as unknown was counted when it was queued
        O = FSCGrantOutcome();
        O.bUnknown = true;
        O.Request = D.Request;
        O.bAdmitted = D.Outcome.bAdmitted;
        O.AdmissionTick = D.Outcome.AdmissionTick;
        O.DueTick = D.Outcome.DueTick;
        O.RegistrarTerminal = D.Outcome.RegistrarTerminal;
    }
    else if (D.bClaimGrant)
    {
        // The holder hears of a later loss from here on; a hold that went between the decision and this delivery (lost,
        // released) is no grant to act on.
        if (FHeld* H = Held.Find(D.Key); H && H->Epoch == D.HoldEpoch) H->OnLost = MoveTemp(D.Lost);
        else
        {
            O.bGranted = false;
            O.bSuperseded = true;
            ++Count.Superseded;
        }
    }
    if (D.Done) D.Done(O); // a claim with no completion still installs its loss callback above
    return true;
}

FSCGrantOutcome UUCGrantSubsystem::LocalRefusal()
{
    FSCGrantOutcome O;
    O.bRefusedLocally = true;
    return O;
}

uint64 UUCGrantSubsystem::ObservedEpoch(const FSCGrantKey& Key) const
{
    FSCGrantView V;
    return Read(Key, V) ? V.Epoch : 0;
}

bool UUCGrantSubsystem::ObserveEpoch(const FSCGrantKey& Key, uint64& Out) const
{
    // Review r10 #9 (I4): an epoch only from a read that succeeded (zero included, a resource never written); a busy or
    // failed read gives none.
    FSCGrantView V;
    if (!Read(Key, V)) return false;
    Out = V.Epoch;
    return true;
}

uint32 UUCGrantSubsystem::ReadView(uint32 Kind, uint64 Resource, uint64 Request, UcGrantView& V) const
{
    V = UCSim::Record<UcGrantView>();
    // Review r9 #16 (I4): the combined failure predicate (the arbiter's own, and a failure the sim raised).
    if (!Session || FailurePending()) return UC_STOPPED;
    uint32 Rc = UC_BUSY;
    if (InjectedReadViews > 0) // tests
    {
        --InjectedReadViews;
        Rc = InjectedReadViewCode;
    }
    else
        for (int32 I = 0; I < 64 && Rc == UC_BUSY; ++I) Rc = Session->GrantRead(Kind, Resource, ActorId, Request, V);
    // Review r6 #5: a terminal error stops this session's work at once, from wherever it was first seen; it is applied at
    // the delivery point.
    if (IsTerminalCode(Rc)) NoteTerminal(Rc, TEXT("read"));
    return Rc;
}

bool UUCGrantSubsystem::Read(const FSCGrantKey& Key, FSCGrantView& Out) const
{
    UcGrantView V;
    if (ReadView(uint32(Key.Kind), Key.Id, 0, V) != UC_OK) return false;
    // One view: the resource's holder, epoch and value and the reading actor's pose, read together.
    Out.Holder = V.holder;
    Out.Epoch = V.epoch;
    Out.Expires = V.expires;
    Out.Tick = V.tick;
    Out.Value = V.value;
    Out.bMine = V.holder == ActorId;
    Out.bPoseKnown = true;
    Out.bSeated = V.movement == UC_SEATED;
    Out.PoseEpoch = V.pose_epoch;
    return true;
}

void UUCGrantSubsystem::FailSession(uint32 Rc, const TCHAR* Where) { NoteTerminal(Rc, Where); }

void UUCGrantSubsystem::NoteTerminal(uint32 Rc, const TCHAR* Where) const
{
    if (!Session || DeferredFailCode) return;
    // Review r3 #1, r6: a terminal code closes nothing where it is met (inside a ledger operation, a scan, a pump, a read):
    // the arbiter stops using the session now, the instance's lane queue and actor work stop with it (review r6 #5), and
    // the failure is applied at the delivery point (ApplyDeferredFail), before the answers already queued.
    DeferredFailCode = Rc;
    DeferredFailWhere = Where;
    UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_FAIL_PENDING actor=%llu code=%s at=%s: applied at the delivery point"), (unsigned long long)ActorId, UCSim::CodeName(Rc), Where);
    if (UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>()) Sim->RequestFailSession(Rc, FString(TEXT("grant ")) + Where);
}

void UUCGrantSubsystem::FailSessionNow(uint32 Rc, const TCHAR* Where)
{
    if (!Session) return;
    UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>();
    DeferredFailCode = 0;
    UE_LOG(LogUCGrant, Error, TEXT("UCGRANT_SESSION_FAILED actor=%llu code=%s at=%s: failing closed, %d undecided request(s) answered unknown"),
           (unsigned long long)ActorId, UCSim::CodeName(Rc), Where, Queue.Num() + InFlight.Num() + DeferredReleases.Num());
    ++Count.SessionFailures;
    bOpenFailed = true; // the provider gives this instance's worlds the denying arbiter from now on
    PendingFailure = 0;
    // Every held grant is lost with the session (a seated pilot stands up): Close tells each holder once, after it has
    // answered every undecided caller (bUnknown, once), with the denying arbiter in place (review r4 #8: the same close
    // path for every cause).
    Close();
    // N5b's FailSession path closes the instance's one session (WP-F9 §2.2): the sim subsystem fails closed too. Review r9
    // (S1): the arbiter delivering its own terminal is an allowed caller (inside an operation the failure is still pending).
    if (Sim)
    {
        UUCSimSubsystem::FLifecycleEntry Entry(*Sim, UUCSimSubsystem::FLifecycleKey(), TEXT("arbiter terminal"));
        Sim->FailSession(Rc, FString(TEXT("grant ")) + Where);
    }
}

void UUCGrantSubsystem::ApplyDeferredFail()
{
    if (!DeferredFailCode) return;
    const uint32 Rc = DeferredFailCode;
    const FString Where = DeferredFailWhere;
    DeferredFailCode = 0;
    FailSessionNow(Rc, *Where);
}

bool UUCGrantSubsystem::IsPending(const FSCGrantKey& Key) const
{
    auto Is = [&](const FUCGrantRecord& R) { return R.Key == Key && R.Purpose != FUCGrantRecord::EPurpose::Pose; };
    return Queue.ContainsByPredicate(Is) || InFlight.ContainsByPredicate(Is);
}

void UUCGrantSubsystem::RegisterSeats(TConstArrayView<FSCGrantSeat> Seats)
{
    if (!Session || FailurePending() || Seats.IsEmpty()) return; // review r9 #16: nothing reaches the registrar while failing
    TArray<UcSeatSpec> Specs;
    for (const FSCGrantSeat& S : Seats)
    {
        UcSeatSpec& Spec = Specs.Add_GetRef(UCSim::Record<UcSeatSpec>());
        Spec.seat = S.Seat;
        Spec.ship = S.Ship;
        Spec.pilot = S.bPilot ? 1 : 0;
    }
    const uint32 Rc = UCSim::Call(UCSim::Api()->registrar_seats, RegistrarToken(), Specs.GetData(), uint32(Specs.Num()));
    Count.SeatsRegistered += Rc == UC_OK ? Specs.Num() : 0;
    if (IsTerminalCode(Rc)) NoteTerminal(Rc, TEXT("seats")); // review r9 #16: a terminal result stops the session's work
    UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_SEATS actor=%llu seats=%d ship=%s code=%s"), (unsigned long long)ActorId, Specs.Num(), *Hex(Seats[0].Ship),
           UCSim::CodeName(Rc));
}

bool UUCGrantSubsystem::RefusesShipWork(const FUCGrantRecord& R) const
{
    const bool bShipKind = R.Key.Kind == ESCGrantKind::ShipSeat || R.Key.Kind == ESCGrantKind::ShipDoor || R.Key.Kind == ESCGrantKind::ShipLift;
    return Session && bShipKind && (R.Operation == UC_CLAIM || R.Operation == UC_USE || R.Operation == UC_SET) && !ShipHandleOpen(R.Key.Id >> 24);
}

uint64 UUCGrantSubsystem::Enqueue(FUCGrantRecord&& R)
{
    if (R.Operation == UC_RELEASE && (!Session || FailurePending())) Releasing.Remove(R.Key); // review r8 #10: answered at once
    if (RefusesShipWork(R))
    {
        // Review r5 #3: the handle's placement is not live (its teardown has started): every path (the runtimes, the raw
        // route) is refused here; releases and renewals go on.
        UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_REFUSED actor=%llu %s %s %s: the ship's placement is being torn down"), (unsigned long long)ActorId,
               OpName(R.Operation), SCGrants::KindName(R.Key.Kind), *Hex(R.Key.Id));
        // Review r9 #18: a local refusal (the admission gate), told as one: no registrar terminal, no registrar denial counted.
        ++Count.RefusedLocally;
        FSCGrantOutcome O;
        O.bImmediate = true;
        O.bRefusedLocally = true;
        return Answer(R, O);
    }
    if (!Session || FailurePending())
    {
        // The session is gone (closed or failed, or failing: review r5 #6): no decision will come, and the caller is told
        // at the delivery point, never left waiting.
        FSCGrantOutcome O;
        O.bUnknown = true;
        ++Count.Unknown;
        return Answer(R, O);
    }
    R.Id = ++Registrar().NextRequest.FindOrAdd(ActorId);
    const uint64 Id = R.Id;
    ++Count.Submitted;
    Queue.Add(MoveTemp(R));
    Pump();
    return Id;
}

uint64 UUCGrantSubsystem::Submit(ESCGrantKind Kind, uint64 Resource, uint32 Operation, uint64 Epoch, int64 Value, FSCGrantDone InDone)
{
    FUCGrantRecord R;
    R.Key = {Kind, Resource};
    R.Kind = uint32(Kind);
    R.Resource = Resource;
    R.Operation = Operation;
    R.Epoch = Epoch;
    R.Value = Value;
    R.Purpose = FUCGrantRecord::EPurpose::Probe;
    R.Done = MoveTemp(InDone);
    return Enqueue(MoveTemp(R));
}

uint64 UUCGrantSubsystem::Claim(const FSCGrantKey& Key, FSCGrantDone InDone, FSCGrantLost OnLost)
{
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_CLAIM;
    R.Done = MoveTemp(InDone);
    R.OnLost = MoveTemp(OnLost);
    // Review r10 #9: claimed at an observed epoch only; a read that did not succeed answers unknown (no guessed fence).
    if (Session && !FailurePending() && !RefusesShipWork(R) && !ObserveEpoch(Key, R.Epoch))
    {
        FSCGrantOutcome O;
        O.bUnknown = true;
        ++Count.Unknown;
        return Answer(R, O);
    }
    return Enqueue(MoveTemp(R));
}

uint64 UUCGrantSubsystem::Release(const FSCGrantKey& Key, FSCGrantDone InDone) { return ReleaseBound(Key, 0, 0, MoveTemp(InDone)); }

uint64 UUCGrantSubsystem::ReleaseBound(const FSCGrantKey& Key, uint64 Bound, uint64 Handle, FSCGrantDone InDone)
{
    uint64 Fence = 0;
    const FHeld* Cached = Held.Find(Key);
    if (Cached && (!Bound || Cached->Epoch == Bound))
    {
        Fence = Cached->Epoch;
        Held.Remove(Key);
    }
    else
    {
        // No cached grant of that occupancy (a release retried after a denial, a handle releasing after the cache dropped
        // the entry, a deferred release serviced after a later claim of the same key): the registrar decides, bound to
        // the occupancy the release was asked for (the last claim this actor was granted, when it was asked). Held by this
        // actor there under that fence: released under it. Anything else (not held, or held under a later claim's fence) is
        // answered not granted with the authoritative pose, never a success for "nothing held".
        const uint64 Want = Bound ? Bound : LastGranted.FindRef(Key);
        UcGrantView V{};
        uint32 Rc = UC_BUSY;
        if (BusyReleaseReads > 0) --BusyReleaseReads; // test: the registrar busy for this read
        else Rc = ReadView(uint32(Key.Kind), Key.Id, 0, V);
        if (Rc != UC_OK)
        {
            if (Session && !IsTerminalCode(Rc))
            {
                // Busy (or not yet readable): nothing is decided; the release goes again at the next latch, still bound to
                // its occupancy (MAX_uint64: none known, so it can release no later one), and keeps its cancellation handle.
                if (!Handle) Handle = DeferredHandleBit | ++NextDeferredHandle;
                DeferredReleases.Add(FDeferredRelease{Key, Want ? Want : MAX_uint64, Handle, MoveTemp(InDone)});
                ++Count.DeferredReleases;
                UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_RELEASE_DEFERRED actor=%llu %s %s fence=%llu handle=%llx (%s)"), (unsigned long long)ActorId,
                       SCGrants::KindName(Key.Kind), *Hex(Key.Id), (unsigned long long)Want, (unsigned long long)Handle, UCSim::CodeName(Rc));
                return Handle;
            }
            FSCGrantOutcome O; // the session cannot answer: no decision will come
            O.bUnknown = true;
            ++Count.Unknown;
            // Review r7 #9: a deferred release's retry answers under the handle its caller holds.
            if (Handle)
            {
                PostDone(MoveTemp(InDone), O, Handle);
                return Handle;
            }
            return PostAnswer(MoveTemp(InDone), O);
        }
        if (V.holder == ActorId && (!Want || V.epoch == Want))
        {
            Fence = V.epoch;
            ++Count.RegistrarReleases;
            UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_RELEASE_REGISTRAR actor=%llu %s %s epoch=%llu"), (unsigned long long)ActorId,
                   SCGrants::KindName(Key.Kind), *Hex(Key.Id), (unsigned long long)Fence);
        }
        else
        {
            ++Count.ReleasesNotHeld;
            // Holder, fence and pose all from that one successful view.
            FSCGrantOutcome O;
            O.Holder = V.holder;
            O.CurrentEpoch = V.epoch;
            O.Value = V.value;
            O.bSeated = V.movement == UC_SEATED;
            O.PoseEpoch = V.pose_epoch ? V.pose_epoch : MyPoseEpoch;
            if (V.pose_epoch) MyPoseEpoch = V.pose_epoch;
            UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_RELEASE_NOT_HELD actor=%llu %s %s holder=%llu epoch=%llu fence=%llu seated=%d"), (unsigned long long)ActorId,
                   SCGrants::KindName(Key.Kind), *Hex(Key.Id), (unsigned long long)V.holder, (unsigned long long)V.epoch, (unsigned long long)Want, O.bSeated);
            // Review r7 #9: a deferred release's retry answers under the handle its caller holds.
            if (Handle)
            {
                PostDone(MoveTemp(InDone), O, Handle);
                return Handle;
            }
            return PostAnswer(MoveTemp(InDone), O);
        }
    }
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_RELEASE;
    R.Epoch = Fence;
    R.Done = MoveTemp(InDone);
    R.Handle = Handle; // review r8 #2: the caller's handle travels with the request, through its settlement
    Releasing.Add(Key);
    const uint64 Id = Enqueue(MoveTemp(R));
    return Handle ? Handle : Id;
}

uint64 UUCGrantSubsystem::Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone InDone)
{
    // Review r10 #9: written at an observed epoch only; a read that did not succeed answers unknown (no guessed fence).
    uint64 Observed = 0;
    if (Session && !FailurePending() && !ObserveEpoch(Key, Observed))
    {
        FUCGrantRecord R;
        R.Key = Key;
        R.Kind = uint32(Key.Kind);
        R.Resource = Key.Id;
        R.Operation = UC_SET;
        R.Done = MoveTemp(InDone);
        FSCGrantOutcome O;
        O.bUnknown = true;
        ++Count.Unknown;
        return Answer(R, O);
    }
    return WriteAt(Key, Value, Observed, MoveTemp(InDone));
}

uint64 UUCGrantSubsystem::WriteAt(const FSCGrantKey& Key, int64 Value, uint64 ExpectedEpoch, FSCGrantDone InDone)
{
    // One atomic fenced write (UC_SET), conditional on the resource still being at ExpectedEpoch: it cannot be split across
    // ticks, and any write that came after that epoch leaves this one stale (denied).
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_SET;
    R.Epoch = ExpectedEpoch;
    R.Value = Value;
    R.Purpose = FUCGrantRecord::EPurpose::Write;
    R.Done = MoveTemp(InDone);
    return Enqueue(MoveTemp(R));
}

uint64 UUCGrantSubsystem::WriteValueAt(const FSCGrantKey& Key, const FSCGrantValue& Value, uint64 ExpectedEpoch, FSCGrantDone InDone)
{
    // WriteAt with the value's provenance: the producer recorded, a presented value named by the audit (WP-F9 §5).
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_SET;
    R.Epoch = ExpectedEpoch;
    R.Value = Value.Value;
    R.Purpose = FUCGrantRecord::EPurpose::Write;
    R.Producer = Value.Producer;
    R.bPresentedValue = Value.bPresented;
    R.Done = MoveTemp(InDone);
    return Enqueue(MoveTemp(R));
}

uint64 UUCGrantSubsystem::UseValue(const FSCGrantKey& Key, const FSCGrantValue& Value, FSCGrantDone InDone)
{
    const FHeld* H = Held.Find(Key);
    if (!H) return PostAnswer(MoveTemp(InDone), LocalRefusal()); // not held: nothing to set under its fence (review r10: a local refusal)
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_USE;
    R.Epoch = H->Epoch;
    R.Value = Value.Value;
    R.Producer = Value.Producer;
    R.bPresentedValue = Value.bPresented;
    R.Done = MoveTemp(InDone);
    return Enqueue(MoveTemp(R));
}

uint64 UUCGrantSubsystem::RenewNow(const FSCGrantKey& Key)
{
    FHeld* H = Held.Find(Key);
    if (!Session || DeferredFailCode || !H || H->bRenewing) return 0;
    H->bRenewing = true;
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_RENEW;
    R.Epoch = H->Epoch;
    R.Purpose = FUCGrantRecord::EPurpose::Renew;
    R.Id = ++Registrar().NextRequest.FindOrAdd(ActorId);
    ++Count.Submitted;
    const uint64 Id = R.Id;
    Queue.Add(MoveTemp(R));
    Pump();
    return Id;
}

uint64 UUCGrantSubsystem::Use(const FSCGrantKey& Key, int64 Value, FSCGrantDone InDone)
{
    const FHeld* H = Held.Find(Key);
    if (!H) return PostAnswer(MoveTemp(InDone), LocalRefusal()); // not held: nothing to set under its fence (review r10: a local refusal)
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_USE;
    R.Epoch = H->Epoch;
    R.Value = Value;
    R.Done = MoveTemp(InDone);
    return Enqueue(MoveTemp(R));
}

bool UUCGrantSubsystem::Verify(const FSCGrantKey& Key) const
{
    const FHeld* H = Held.Find(Key);
    FSCGrantView V;
    // Read now from the registrar: held by this actor under the fence it was granted, and not past its expiry.
    return H && Read(Key, V) && V.Holder == ActorId && V.Epoch == H->Epoch && (!V.Expires || V.Expires > V.Tick);
}

void UUCGrantSubsystem::Abandon(uint64 Request)
{
    if (!Request) return;
    if (Request & DeferredHandleBit)
    {
        // A deferred release: retired while it waits (never serviced, its callback never run), or, once submitted, as its
        // request.
        const int32 Removed = DeferredReleases.RemoveAll([Request](const FDeferredRelease& D) { return D.Handle == Request; });
        Count.Abandoned += Removed;
        Count.DeferredAbandoned += Removed;
        // Review r8 #2: submitted: the record carrying the handle, queued or in flight.
        for (TArray<FUCGrantRecord>* List : {&Queue, &InFlight})
            for (FUCGrantRecord& R : *List)
                if (R.Handle == Request && !R.bAbandoned)
                {
                    R.bAbandoned = true;
                    R.Done = nullptr;
                    ++Count.Abandoned;
                }
        // Review r7 #9: an answer queued under the handle (a retry's at-once answer, a close's unknown) never runs either.
        for (FDelivery& D : Deliveries)
            if (!D.bLoss && !D.bAbandoned && D.Request == Request)
            {
                D.bAbandoned = true;
                D.Done = nullptr;
                ++Count.Abandoned;
            }
        return;
    }
    auto Mark = [&](TArray<FUCGrantRecord>& List) {
        for (FUCGrantRecord& R : List)
            if (R.Id == Request)
            {
                R.bAbandoned = true;
                R.Done = nullptr;
                R.OnLost = nullptr;
                ++Count.Abandoned;
            }
    };
    Mark(Queue);
    Mark(InFlight);
    // Review r6 #9: decided (or answered at once) and not delivered yet: its callback never runs; a claim it granted goes
    // back when it would have been delivered.
    for (FDelivery& D : Deliveries)
        if (!D.bLoss && !D.bAbandoned && D.Request == Request)
        {
            D.bAbandoned = true;
            D.Done = nullptr;
            D.Lost = nullptr;
            ++Count.Abandoned;
        }
}

FSCGrantReleaser UUCGrantSubsystem::Releaser()
{
    // Bound to the session it was issued in (review r3 #3): after a restart the same subsystem is open again, and an old
    // handle must not abandon or release the replacement's claim or occupancy of a reused shared key.
    return [Weak = TWeakObjectPtr<UUCGrantSubsystem>(this), Epoch = SessionEpoch](const FSCGrantKey& Key, FSCGrantDone InDone) {
        UUCGrantSubsystem* Self = Weak.Get();
        FSCGrantOutcome Gone;
        Gone.bUnknown = true;
        if (!Self)
        {
            // The arbiter itself is gone (its game instance ended): there is no delivery point to queue for, so the one
            // answer given in the call (review r6: the only one).
            if (InDone) InDone(Gone);
            return uint64(0);
        }
        // The session it belonged to is gone: no decision will come (the registrar expires or detach released the lease).
        if (!Self->IsOpen() || Self->SessionEpoch != Epoch)
        {
            ++Self->Count.Unknown; // review r8 #13: counted where it is queued, as every unknown answer
            return Self->PostAnswer(MoveTemp(InDone), Gone);
        }
        // A claim still in flight (or decided and not delivered yet): abandoned, released at once if it turns out granted.
        bool bInFlight = false;
        TArray<uint64> Claims;
        for (TArray<FUCGrantRecord>* List : {&Self->Queue, &Self->InFlight})
            for (const FUCGrantRecord& R : *List)
                if (R.Key == Key && R.Operation == UC_CLAIM && !R.bAbandoned) Claims.Add(R.Id);
        for (const FDelivery& D : Self->Deliveries)
            if (D.bClaimGrant && D.Key == Key && !D.bAbandoned && D.Epoch == Epoch) Claims.Add(D.Request); // review r7 #10: its own session's
        for (const uint64 Id : Claims)
        {
            Self->Abandon(Id);
            bInFlight = true;
        }
        if (bInFlight && !Self->Held.Contains(Key))
        {
            FSCGrantOutcome O; // not granted, not seated: the claim never took effect for its caller
            O.PoseEpoch = Self->MyPoseEpoch;
            return Self->PostAnswer(MoveTemp(InDone), O);
        }
        // Released with its fence (the cached grant, else the registrar's when it shows this actor holding it).
        return Self->Release(Key, MoveTemp(InDone));
    };
}

void UUCGrantSubsystem::Pump()
{
    if (!Session || bHoldQueue || FailurePending()) return;
    const uint64 PumpEpoch = SessionEpoch;
    while (!Queue.IsEmpty())
    {
        if (!Current(PumpEpoch) || FailurePending()) return; // review r5 #1, #6: a callback of this pump closed or is failing it
        FUCGrantRecord& R = Queue[0];
        if (R.bAbandoned && R.Submits == 0)
        {
            // Abandoned before it was ever sent (its requester gone or its cause ended): never sent. One already sent whose
            // acknowledgement is pending (a dropped ack) goes on to its admission and terminal; an abandoned claim it grants
            // is then released (Resolve).
            if (R.Operation == UC_RELEASE) Releasing.Remove(R.Key); // review r8 #10: the release settles with its request
            Queue.RemoveAt(0);
            continue;
        }
        if (R.Submits == 0 && RefusesShipWork(R))
        {
            // Review r6 #8: the gate again before a request's first admission (one queued while the ship was live, kept by a
            // busy or full registrar until its teardown started): refused, never sent. One already sent whose acknowledgement
            // was lost goes on as the same request (an exact retry).
            UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_REFUSED actor=%llu id=%llu %s %s %s: the ship's placement is being torn down (at its first admission)"),
                   (unsigned long long)ActorId, (unsigned long long)R.Id, OpName(R.Operation), SCGrants::KindName(R.Key.Kind), *Hex(R.Key.Id));
            // Review r9 #18: refused locally, never told as a registrar terminal (none was made).
            FUCGrantRecord Refused = MoveTemp(R);
            Queue.RemoveAt(0);
            ++Count.RefusedLocally;
            if (!Refused.bAbandoned)
            {
                FSCGrantOutcome O;
                O.bRefusedLocally = true;
                O.Request = Refused.Id;
                PostDone(MoveTemp(Refused.Done), O, Refused.AnswerId());
            }
            continue;
        }
        if (R.Purpose == FUCGrantRecord::EPurpose::Pose && R.Epoch != MyPoseEpoch)
        {
            // A walking sample of an older pose epoch (the seat changed the frame): discarded before submission.
            ++Count.StaleSamplesDropped;
            Queue.RemoveAt(0);
            continue;
        }
        UcGrantCommand C = UCSim::Record<UcGrantCommand>();
        C.operation = R.Operation;
        C.kind = R.Kind;
        C.resource = R.Resource;
        C.request_id = R.Id;
        C.epoch = R.Epoch;
        C.value = R.Value;
        UcGrantAdmission A{};
        uint32 Rc = UC_OK;
        if (SubmitCodeCount > 0)
        {
            --SubmitCodeCount; // tests: the library answers this code
            Rc = SubmitCodeInjected;
        }
        else Rc = Session->GrantSubmit(C, A);
        if (IsTerminalCode(Rc))
        {
            FailSession(Rc, TEXT("submit"));
            return;
        }
        if (Rc == UC_BUSY || Rc == UC_FULL)
        {
            // Nothing admitted: the rest waits (in order) for the next frame.
            ++(Rc == UC_BUSY ? Count.Busy : Count.Full);
            break;
        }
        ++R.Submits;
        if (!R.SubmitCycles) R.SubmitCycles = FPlatformTime::Cycles64();
        // WP-F9 §5: the audit set, on the first UC_ACCEPTED return and before any acknowledgement handling (a dropped one
        // included); a retry of an id already in it adds nothing.
        if (Rc == UC_OK && A.code == UC_ACCEPTED && !R.bAudited)
        {
            R.bAudited = true; // the record carries it: a retry of the same request adds nothing
            ++AuditAccepted;
            if (R.bPresentedValue) PresentedProducers.Add(R.Producer.IsNone() ? FName(TEXT("unnamed")) : R.Producer);
        }
        if (Rc != UC_OK || A.code != UC_ACCEPTED)
        {
            ++Count.Invalid;
            UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_INVALID actor=%llu id=%llu %s %s %s code=%s"), (unsigned long long)ActorId, (unsigned long long)R.Id,
                   OpName(R.Operation), KindName(R.Kind), *Hex(R.Resource), UCSim::CodeName(Rc));
            FUCGrantRecord Failed = MoveTemp(R);
            Queue.RemoveAt(0);
            if (Failed.Purpose == FUCGrantRecord::EPurpose::Request || Failed.Purpose == FUCGrantRecord::EPurpose::Write ||
                Failed.Purpose == FUCGrantRecord::EPurpose::Probe)
            {
                // Review r10 #7 (I4): rejected before admission: nothing was decided (a caller's request, write or raw route
                // submission). The caller is told the admission's code,
                // with no registrar terminal and no registrar denial counted (only the invalid submission).
                if (Failed.Operation == UC_RELEASE) Releasing.Remove(Failed.Key);
                if (!Failed.bAbandoned)
                {
                    FSCGrantOutcome O;
                    O.Request = Failed.Id;
                    O.AdmissionCode = Rc != UC_OK ? Rc : A.code;
                    PostDone(MoveTemp(Failed.Done), O, Failed.AnswerId());
                }
                continue;
            }
            // The arbiter's own requests (renewals, deferred releases) keep their consequences (a renewal not admitted loses
            // its hold).
            UcGrantView None = UCSim::Record<UcGrantView>();
            None.terminal = UC_DENIED;
            Resolve(Failed, None, PumpEpoch);
            continue;
        }
        if (DropAcks > 0 && !R.bDropAck)
        {
            // Test: the acknowledgement is lost. The first admission is kept only to compare the retry with it; the request
            // goes again next frame with the same id and payload.
            --DropAcks;
            R.bDropAck = true;
            R.Admission = A;
            ++Count.DroppedAcks;
            UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_DROP_ACK actor=%llu id=%llu due=%llu"), (unsigned long long)ActorId, (unsigned long long)R.Id,
                   (unsigned long long)A.due_tick);
            break;
        }
        if (R.bDropAck)
        {
            const bool bSame = FMemory::Memcmp(&A, &R.Admission, sizeof(A)) == 0;
            ++(bSame ? Count.RetriedSame : Count.RetriedDiffer);
            UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_RETRY actor=%llu id=%llu same_admission=%d tick=%llu due=%llu"), (unsigned long long)ActorId,
                   (unsigned long long)R.Id, bSame, (unsigned long long)A.tick, (unsigned long long)A.due_tick);
        }
        R.Admission = A;
        R.bAdmitted = true;
        ++Count.Admitted;
        InFlight.Add(MoveTemp(R));
        Queue.RemoveAt(0);
    }
}

void UUCGrantSubsystem::Resolve(FUCGrantRecord& R, const UcGrantView& View, uint64 ReadEpoch)
{
    if (!Current(ReadEpoch))
    {
        // Review r5 #1: read under a session that has closed since (a callback before it failed the session): nothing of it
        // is installed; its caller is answered once, unknown, as the close answered every other undecided one.
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_DECISION_DISCARDED actor=%llu id=%llu read_epoch=%llu session_epoch=%llu bound=%d: answered unknown"),
               (unsigned long long)ActorId, (unsigned long long)R.Id, (unsigned long long)ReadEpoch, (unsigned long long)SessionEpoch, Session ? 1 : 0);
        if (!R.bAbandoned)
        {
            FSCGrantOutcome O;
            O.bUnknown = true;
            O.Request = R.Id;
            ++Count.Unknown;
            PostDone(MoveTemp(R.Done), O, R.AnswerId());
        }
        R.Done = nullptr;
        R.OnLost = nullptr;
        return;
    }
    R.View = View;
    R.Terminal = View.terminal;
    ++R.Terminals;
    // Every terminal handed out for this request: one record per request id carries its count across the lists.
    if (R.Terminals > 1) ++Count.DuplicateTerminals;
    if (R.SubmitCycles) R.LatencyMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - R.SubmitCycles);
    const bool bRegistrarGranted = View.terminal == UC_GRANTED;
    ++(bRegistrarGranted ? Count.Granted : Count.Denied);
    FSCGrantOutcome O;
    O.bGranted = bRegistrarGranted;
    O.Request = R.Id;
    O.Epoch = View.terminal_epoch;
    O.CurrentEpoch = View.epoch;
    O.Tick = View.effective_tick;
    O.Holder = View.holder;
    O.Value = View.value;
    O.PoseEpoch = View.pose_epoch;
    O.bSeated = View.movement == UC_SEATED;
    O.FlightShip = View.flight_ship;
    O.FlightEpoch = View.flight_epoch;
    // Review r9 #12 (I4): the receipt, taken here at the decision and carried with the queued completion.
    O.bAdmitted = R.bAdmitted;
    O.AdmissionTick = R.Admission.tick;
    O.DueTick = R.Admission.due_tick;
    O.RegistrarTerminal = View.terminal;
    // The view is the registrar's state now, the terminal the state at the decision. A success the resource has moved on
    // from (an expired claim another actor took, a write a later one superseded) is no authority to act on.
    const bool bClaimLike = R.Operation == UC_CLAIM && R.Purpose == FUCGrantRecord::EPurpose::Request;
    if (bRegistrarGranted && bClaimLike && (View.holder != ActorId || View.epoch != View.terminal_epoch || (View.expires && View.expires <= View.tick)))
        O.bSuperseded = true;
    if (bRegistrarGranted && R.Operation == UC_SET && View.epoch != View.terminal_epoch) O.bSuperseded = true;
    if (O.bSuperseded)
    {
        O.bGranted = false;
        ++Count.Superseded;
    }
    if (R.Purpose != FUCGrantRecord::EPurpose::Pose)
        UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_OUTCOME actor=%llu id=%llu %s %s %s epoch=%llu granted=%d superseded=%d terminal_epoch=%llu current_epoch=%llu tick=%llu admitted=%llu due=%llu holder=%llu ms=%.2f%s"),
               (unsigned long long)ActorId, (unsigned long long)R.Id, OpName(R.Operation), KindName(R.Kind), *Hex(R.Resource), (unsigned long long)R.Epoch,
               bRegistrarGranted, O.bSuperseded, (unsigned long long)View.terminal_epoch, (unsigned long long)View.epoch, (unsigned long long)View.effective_tick,
               (unsigned long long)R.Admission.tick, (unsigned long long)R.Admission.due_tick, (unsigned long long)View.holder, R.LatencyMs,
               R.bAbandoned ? TEXT(" abandoned") : TEXT(""));
    switch (R.Purpose)
    {
    case FUCGrantRecord::EPurpose::Request:
        if (R.Operation == UC_CLAIM && O.bGranted)
        {
            // Review r6: held from the decision; its loss callback is installed when the grant is delivered.
            Held.Add(R.Key, FHeld{View.terminal_epoch, View.expires, false, nullptr});
            LastGranted.Add(R.Key, View.terminal_epoch);
        }
        if (R.Operation == UC_RELEASE)
        {
            Releasing.Remove(R.Key);
            // A refused release is never retried here under the registrar's current fence: that fence can belong to a later
            // claim of this same actor (a seat entered again). The caller decides from the authoritative pose it gets.
        }
        if (R.bAbandoned)
        {
            // Nobody wants it any more: a claim it turned out to grant goes back at once.
            if (R.Operation == UC_CLAIM && O.bGranted) Release(R.Key);
            break;
        }
        if (R.Operation == UC_CLAIM && O.bGranted)
        {
            FDelivery D;
            D.Request = R.Id;
            D.Key = R.Key;
            D.bClaimGrant = true;
            D.HoldEpoch = View.terminal_epoch;
            D.Outcome = O;
            D.Done = MoveTemp(R.Done);
            D.Lost = MoveTemp(R.OnLost);
            Post(MoveTemp(D));
            break;
        }
        PostDone(MoveTemp(R.Done), O, R.AnswerId());
        break;
    case FUCGrantRecord::EPurpose::Write:
        if (!R.bAbandoned) PostDone(MoveTemp(R.Done), O, R.AnswerId());
        break;
    case FUCGrantRecord::EPurpose::Renew:
        // Only a renewal of the lease held now speaks for it: one under an older fence (a renewal of an earlier occupancy of
        // the same seat, sent late) is ignored.
        if (FHeld* H = Held.Find(R.Key); H && R.Epoch == H->Epoch)
        {
            H->bRenewing = false;
            if (bRegistrarGranted && View.holder == ActorId && View.epoch == H->Epoch)
            {
                H->Expires = View.expires;
                ++Count.Renewals;
            }
            else
            {
                ++Count.RenewDenied;
                ++Count.Lost;
                FSCGrantLost Lost = MoveTemp(H->OnLost);
                Held.Remove(R.Key);
                const int32 Dropped = DropQueuedUses(R.Key);
                UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_LOST actor=%llu %s %s (renewal denied) dropped_uses=%d"), (unsigned long long)ActorId, KindName(R.Kind),
                       *Hex(R.Resource), Dropped);
                PostLost(R.Key, MoveTemp(Lost));
            }
        }
        break;
    case FUCGrantRecord::EPurpose::Pose:
        ++(bRegistrarGranted ? Count.PoseGranted : Count.StaleSamplesDenied);
        break;
    case FUCGrantRecord::EPurpose::Probe:
        PostDone(MoveTemp(R.Done), O, R.AnswerId());
        break;
    }
    R.Done = nullptr;
    R.OnLost = nullptr;
    if (R.Purpose != FUCGrantRecord::EPurpose::Pose)
    {
        Done.Add(MoveTemp(R));
        if (Done.Num() > RecordHistory) Done.RemoveAt(0, Done.Num() - RecordHistory);
    }
}

void UUCGrantSubsystem::Latch(UWorld& World)
{
    // Review r6: a failure pending (the arbiter's or the instance's) is applied at the delivery point: nothing of this
    // session is read or sent meanwhile.
    if (!Session) return;
    if (PendingFailure) FailSession(PendingFailure, TEXT("read")); // tests (InjectReadFailure): as a terminal read
    if (FailurePending()) return;
    UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>();
    TOptional<UUCSimSubsystem::FLifecycleScope> Scope;
    if (Sim) Scope.Emplace(*Sim);
    const uint64 Epoch = SessionEpoch; // review r5 #1: every decision of this scan is delivered against this session
    ++FrameCount;
    if (bLatchPaused) return; // test: a stalled latch (outcomes, renewals and watches wait)
    // Outcomes: read every admitted request; those decided are queued for the delivery point, in the scan's order.
    TArray<TPair<FUCGrantRecord, UcGrantView>> Decided;
    uint32 Terminal = 0;
    for (int32 I = 0; I < InFlight.Num();)
    {
        FUCGrantRecord& R = InFlight[I];
        UcGrantView V{};
        uint32 Rc = Session->GrantRead(R.Kind, R.Resource, ActorId, R.Id, V);
        if (FailReadsAfter >= 0 && FailReadsAfter-- == 0) Rc = UC_POISONED; // test: a later read of this scan fails
        if (IsTerminalCode(Rc))
        {
            Terminal = Rc; // never retried forever
            break;
        }
        if (Rc != UC_OK)
        {
            ++I;
            continue;
        }
        LastTick = FMath::Max(LastTick, V.tick);
        if (V.pose_epoch) MyPoseEpoch = V.pose_epoch;
        if (!V.terminal)
        {
            ++I;
            continue;
        }
        Decided.Emplace(MoveTemp(R), V);
        InFlight.RemoveAt(I);
    }
    // Review r8 #3: the stop is published before the decisions are resolved (an abandoned grant's release, or anything a
    // resolution pumps, submits nothing more). A decision read before the terminal is recorded and answered once, as every
    // answer of a failing session: with its receipt, without authority.
    if (Terminal) NoteTerminal(Terminal, TEXT("outcome"));
    for (auto& [R, V] : Decided) Resolve(R, V, Epoch);
    if (Terminal) return;
    // Releases that found the registrar busy go again, each bound to its occupancy and keeping its handle: one serviced
    // after a later claim of the same key (installed above) can never release that later hold.
    if (!bHoldDeferred)
    {
        TArray<FDeferredRelease> Deferred = MoveTemp(DeferredReleases);
        DeferredReleases.Reset();
        for (FDeferredRelease& D : Deferred)
        {
            if (!Current(Epoch) || FailurePending())
            {
                // Review r5 #1: the session closed or is failing meanwhile: the rest are answered unknown, never sent to another.
                FSCGrantOutcome O;
                O.bUnknown = true;
                ++Count.Unknown;
                PostDone(MoveTemp(D.Done), O, D.Handle);
                continue;
            }
            ReleaseBound(D.Key, D.Fence, D.Handle, MoveTemp(D.Done));
        }
        if (!Current(Epoch)) return;
    }
    Renew();
    if (!Current(Epoch) || FailurePending()) return;
    if (PendingFailure)
    {
        FailSession(PendingFailure, TEXT("renewal"));
        return;
    }
    if (FrameCount % DoorWatchFrames == 0) WatchDoors(World);
    Pump();
}

void UUCGrantSubsystem::Sample(UWorld& World)
{
    if (!Session || FailurePending()) return;
    UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>();
    TOptional<UUCSimSubsystem::FLifecycleScope> Scope;
    if (Sim) Scope.Emplace(*Sim);
    SamplePose(World);
    Pump();
}

void UUCGrantSubsystem::Renew()
{
    const uint64 Margin = uint64(FMath::Max(1, CVarRenewMargin.GetValueOnGameThread()));
    TArray<FSCGrantKey> Lost;
    // The held check reads the registrar (its tick, each lease's holder and expiry) every 30 frames, and at least every
    // quarter second: at a low frame rate (a ship being placed) 30 frames can outlast the renewal margin.
    const double Now = FPlatformTime::Seconds();
    const bool bCheck = FrameCount % HeldCheckFrames == 0 || Now - LastHeldCheck >= HeldCheckSeconds;
    if (bCheck) LastHeldCheck = Now;
    for (auto& [Key, H] : Held)
    {
        if (bCheck)
        {
            FSCGrantView V;
            if (Read(Key, V))
            {
                LastTick = FMath::Max(LastTick, V.Tick);
                if (V.Holder != ActorId || V.Epoch != H.Epoch)
                {
                    Lost.Add(Key);
                    continue;
                }
                H.Expires = V.Expires;
            }
        }
        // A strict ship lift is renewed by its holder's calls only (RenewNow): an idle holder's lease runs out TTL_TICKS after
        // its last call (WP-F9 §5, review r3 #5).
        if (Key.Kind == ESCGrantKind::ShipLift) continue;
        if (H.bRenewing || !LastTick || !H.Expires || H.Expires > LastTick + Margin) continue;
        H.bRenewing = true;
        FUCGrantRecord R;
        R.Key = Key;
        R.Kind = uint32(Key.Kind);
        R.Resource = Key.Id;
        R.Operation = UC_RENEW;
        R.Epoch = H.Epoch;
        R.Purpose = FUCGrantRecord::EPurpose::Renew;
        R.Id = ++Registrar().NextRequest.FindOrAdd(ActorId);
        ++Count.Submitted;
        Queue.Add(MoveTemp(R)); // pumped after the loop
    }
    const uint64 Epoch = SessionEpoch;
    for (const FSCGrantKey& Key : Lost)
    {
        FHeld H;
        if (!Current(Epoch) || !Held.RemoveAndCopyValue(Key, H)) continue;
        ++Count.Lost;
        // Values queued under the lost fence would only be denied: they are dropped, never sent after the loss.
        const int32 Dropped = DropQueuedUses(Key);
        UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_LOST actor=%llu %s %s (held by another or expired) dropped_uses=%d"), (unsigned long long)ActorId,
               SCGrants::KindName(Key.Kind), *Hex(Key.Id), Dropped);
        PostLost(Key, MoveTemp(H.OnLost));
    }
}

void UUCGrantSubsystem::LoseHoldForTests(const FSCGrantKey& Key)
{
    FHeld H;
    if (!Held.RemoveAndCopyValue(Key, H)) return;
    ++Count.Lost;
    const int32 Dropped = DropQueuedUses(Key);
    UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_LOST actor=%llu %s %s (test: lost now) dropped_uses=%d"), (unsigned long long)ActorId, SCGrants::KindName(Key.Kind),
           *Hex(Key.Id), Dropped);
    PostLost(Key, MoveTemp(H.OnLost));
}

int32 UUCGrantSubsystem::DropQueuedUses(const FSCGrantKey& Key)
{
    // Review r6 #4: taken out of the live queue as one batch first, then each caller's answer queued (in queue order).
    // Review r9 #13 (I4): only uses never admitted; one the registrar accepted (its acknowledgement lost, bDropAck) may have
    // been applied: it stays queued and is retried exactly (its id and payload), and answered with the registrar's decision.
    TArray<FUCGrantRecord> Batch;
    for (int32 I = 0; I < Queue.Num();)
        if (Queue[I].Key == Key && Queue[I].Operation == UC_USE && !Queue[I].bAdmitted && !Queue[I].bDropAck)
        {
            Batch.Add(MoveTemp(Queue[I]));
            Queue.RemoveAt(I);
        }
        else ++I;
    for (FUCGrantRecord& R : Batch)
        if (!R.bAbandoned) PostDone(MoveTemp(R.Done), LocalRefusal(), R.Id); // not granted, never sent (review r10: a local refusal)
    return Batch.Num();
}

uint64 UUCGrantSubsystem::LastRequestId() const { return Registrar().NextRequest.FindRef(ActorId); }

int32 UUCGrantSubsystem::CountWritesAfter(uint64 Id, bool bGrantedOnly) const
{
    int32 N = 0;
    auto Tally = [&](const TArray<FUCGrantRecord>& List) {
        for (const FUCGrantRecord& R : List)
            N += R.Id > Id && R.Purpose != FUCGrantRecord::EPurpose::Pose && (R.Operation == UC_SET || R.Operation == UC_USE) &&
                 (!bGrantedOnly || R.Terminal == UC_GRANTED);
    };
    Tally(Queue);
    Tally(InFlight);
    Tally(Done);
    return N;
}

void UUCGrantSubsystem::WatchDoors(UWorld& World)
{
    USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&World);
    if (!Viewer || bWatchPaused) return;
    TArray<ASCVehicle*> Vehicles = Viewer->GetVehicles();
    if (ASCVehicle* Env = Viewer->GetEnvironment()) Vehicles.AddUnique(Env);
    for (ASCVehicle* V : Vehicles)
    {
        // A local ship (no persistent identity) has no shared resources to present.
        if (!V || (V->Doors.IsEmpty() && V->Lifts.IsEmpty()) || SCGrants::IsLocal(*V)) continue;
        // State-driven: every written door presents the registrar's latest value whenever the door shows anything else (a
        // pose reset, a refused presentation, a presentation-only event such as a following lift's arrival playing the
        // hatch), not only once per epoch. While this client's own order for the door waits, its outcome does that.
        for (int32 I = 0; I < V->Doors.Num(); ++I)
        {
            // WP-F9 §4.1: a registered incarnation's doors are its handle's (UC_SHIP_DOOR); a local ship's never shared.
            if (!SCGrants::For(*V, ESCGrantKind::Door).IsShared()) break;
            if (V->OrderedDoor(I) != I) continue; // a loading platform's gates are its platform's door
            const FSCGrantKey Key = SCGrants::DoorKey(*V, I);
            const uint64 Id = Key.Id;
            if (!Id || V->IsDoorGrantPending(I)) continue;
            UcGrantView View;
            bool bOpen = false, bLocked = false;
            if (ReadView(uint32(Key.Kind), Id, 0, View) != UC_OK || View.epoch == 0 || View.holder != 0) continue;
            // A loading platform nobody ordered yet (SCGrants::DoorRestValue) carries its lock only.
            const bool bAtRest = View.value == SCGrants::DoorRestValue(false) || View.value == SCGrants::DoorRestValue(true);
            if (bAtRest) bLocked = View.value == SCGrants::DoorRestValue(true);
            else if (!SCGrants::DecodeDoor(View.value, bOpen, bLocked)) continue;
            if (V->IsDoorLocked(I) == bLocked && (bAtRest || V->IsDoorOrderMet(I, bOpen))) continue;
            // Review r7 #3: presented at the delivery point (its delegates outside the latch), the actor held weakly.
            FDelivery D;
            D.bPresentation = true;
            D.Apply = [this, Weak = TWeakObjectPtr<ASCVehicle>(V), I, bOpen, bLocked, bAtRest] {
                if (ASCVehicle* X = Weak.Get(); X && X->ApplyGrantedDoorState(I, bOpen, bLocked, bAtRest)) ++Count.RemoteDoors;
            };
            Post(MoveTemp(D));
        }
        // Lifts: another actor's authoritative lift state (its target, queued stops and stop) is reconciled locally; the
        // vehicle acknowledges a revision only once it applied it, and recovers a follower that diverged (ReconcileLift).
        for (int32 L = 0; L < V->Lifts.Num(); ++L)
        {
            if (!SCGrants::For(*V, ESCGrantKind::Lift).IsShared()) break; // a bundle world's environment lifts are local
            const FSCGrantKey Key = SCGrants::LiftKey(*V, L);
            const uint64 Id = Key.Id;
            UcGrantView View;
            if (!Id || ReadView(uint32(Key.Kind), Id, 0, View) != UC_OK || View.epoch == 0 || View.holder == ActorId) continue;
            FSCGrantView Grant;
            Grant.Holder = View.holder;
            Grant.Epoch = View.epoch;
            Grant.Expires = View.expires;
            Grant.Tick = View.tick;
            Grant.Value = View.value;
            FDelivery D; // review r7 #3: reconciled at the delivery point (its lift's delegates outside the latch)
            D.bPresentation = true;
            D.Apply = [this, Weak = TWeakObjectPtr<ASCVehicle>(V), L, Grant] {
                if (ASCVehicle* X = Weak.Get(); X && X->ReconcileLift(L, Grant)) ++Count.RemoteLifts;
            };
            Post(MoveTemp(D));
        }
    }
}

void UUCGrantSubsystem::SamplePose(UWorld& World)
{
    // WP-F9 §5: the legacy pose producer writes an Unreal-derived value: off for strict attachments (the registrar refuses
    // UC_POSE from them anyway). A test switch forces it on as a negative control.
    if (bStrict && !bForcePoseInStrict) return;
    const int32 Every = CVarPoseTicks.GetValueOnGameThread();
    if (!bPoseSamples || Every <= 0 || !LastTick || LastTick < LastPoseTick + uint64(Every)) return;
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&World);
    const ASCFirstPersonCharacter* Player = Viewer ? Viewer->GetFirstPerson() : nullptr;
    if (!Player || Player->IsSeatActive()) return;
    LastPoseTick = LastTick;
    // Frame-local X in mm: aboard a vehicle its frame, else the root frame (Phase 0 synthetic pose, N5a contract).
    const FVector At = Player->GetActorLocation();
    const double XCm = Player->Vehicle ? Player->Vehicle->GetActorTransform().InverseTransformPosition(At).X : At.X;
    QueuePoseSample(MyPoseEpoch, int64(FMath::RoundToDouble(XCm * 10.0)));
}

uint64 UUCGrantSubsystem::QueuePoseSample(uint64 Epoch, int64 XMm)
{
    if (!Session) return 0;
    FUCGrantRecord R;
    R.Key = {ESCGrantKind::Seat, 0}; // pose samples are no resource of the arbiter's kinds: never "pending"
    R.Kind = UC_POSE;
    R.Resource = ActorId;
    R.Operation = UC_USE;
    R.Epoch = Epoch;
    R.Value = XMm;
    R.Purpose = FUCGrantRecord::EPurpose::Pose;
    ++Count.PoseSamples;
    R.Id = ++Registrar().NextRequest.FindOrAdd(ActorId);
    ++Count.Submitted;
    const uint64 Id = R.Id;
    Queue.Add(MoveTemp(R)); // submitted by the next pump (the frame's sample hook)
    return Id;
}

namespace
{
bool UnderShipHandle(const FSCGrantKey& K, uint64 Handle)
{
    // Seats, lifts and doors: the registrar lets each be claimed (review r3 #7: a held ship door goes back too).
    return (K.Kind == ESCGrantKind::ShipSeat || K.Kind == ESCGrantKind::ShipLift || K.Kind == ESCGrantKind::ShipDoor) && (K.Id >> 24) == Handle;
}
} // namespace

namespace
{
FSCGrantKey ShipRowKey(uint64 Handle, const UcShipResource& Row)
{
    const ESCGrantKind Kind = Row.kind == UC_SHIP_SEAT ? ESCGrantKind::ShipSeat : Row.kind == UC_SHIP_LIFT ? ESCGrantKind::ShipLift : ESCGrantKind::ShipDoor;
    return {Kind, (Handle << 24) | uint64(Row.index)};
}
} // namespace

bool UUCGrantSubsystem::ShipHandleOpen(uint64 Handle) const
{
    // Review r8 (I5): the one admission predicate, the sim's.
    const UUCSimSubsystem* Sim = GetGameInstance() ? GetGameInstance()->GetSubsystem<UUCSimSubsystem>() : nullptr;
    return !Sim || Sim->ShipAdmits(Handle);
}

bool UUCGrantSubsystem::HasShipGrants(uint64 Handle, TConstArrayView<UcShipResource> Rows) const
{
    if (!Handle) return false;
    // Review r5 #3: what the registrar shows this actor holding under the ship, the cache aside (a raw claim's probe).
    // Review r6 #6: every row must be read successfully and show no hold of this actor before the teardown goes on: a row
    // that does not read (busy, or a terminal read, which also stops the session's work) keeps it waiting.
    for (const UcShipResource& Row : Rows)
    {
        FSCGrantView V;
        bool bRead = false;
        if (bTerminalShipRead)
        {
            bTerminalShipRead = false; // tests: a terminal read of this row
            NoteTerminal(UC_POISONED, TEXT("read"));
            return true;
        }
        if (BusyShipReads > 0) --BusyShipReads; // tests: the registrar busy for this read
        else bRead = Read(ShipRowKey(Handle, Row), V);
        if (!bRead || V.bMine) return true;
    }
    for (const TPair<FSCGrantKey, FHeld>& H : Held)
        if (UnderShipHandle(H.Key, Handle)) return true;
    // A request abandoned before it was ever sent is dropped by the pump unsent: it decides nothing.
    for (const FUCGrantRecord& R : Queue)
        if (UnderShipHandle(R.Key, Handle) && !(R.bAbandoned && R.Submits == 0)) return true;
    for (const FUCGrantRecord& R : InFlight)
        if (UnderShipHandle(R.Key, Handle)) return true;
    for (const FDeferredRelease& D : DeferredReleases)
        if (UnderShipHandle(D.Key, Handle)) return true;
    return false;
}

int32 UUCGrantSubsystem::ReleaseShipHandle(uint64 Handle, TConstArrayView<UcShipResource> Rows)
{
    TArray<FSCGrantKey> Keys;
    for (const TPair<FSCGrantKey, FHeld>& H : Held)
        if (UnderShipHandle(H.Key, Handle)) Keys.Add(H.Key);
    // Review r5 #3: held in the registrar by this actor, unknown to the cache (a raw claim): released under the registrar's
    // fence (an uncached release reads it), once — not again while that release is undecided.
    int32 Registrar = 0;
    for (const UcShipResource& Row : Rows)
    {
        const FSCGrantKey K = ShipRowKey(Handle, Row);
        FSCGrantView V;
        if (Held.Contains(K) || Releasing.Contains(K) || IsPending(K) || !Read(K, V) || !V.bMine) continue;
        ++Registrar;
        // Review r6 #7: bound to the occupancy just read (its fence), never to an earlier one this actor was granted.
        ReleaseBound(K, V.Epoch, 0, {});
    }
    for (const FSCGrantKey& K : Keys)
    {
        // Release drops the cached entry with its loss callback: the holder is told (at the delivery point, review r6 #2), so
        // it never acts as holding.
        FHeld* H = Held.Find(K);
        if (!H) continue;
        FSCGrantLost Lost = MoveTemp(H->OnLost);
        Release(K);
        PostLost(K, MoveTemp(Lost));
    }
    if (Keys.Num() || Registrar)
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_LEAVING actor=%llu handle=%llu: %d held grant(s) released, %d found in the registrar only"),
               (unsigned long long)ActorId, (unsigned long long)Handle, Keys.Num(), Registrar);
    return Keys.Num() + Registrar;
}

const FUCGrantRecord* UUCGrantSubsystem::FindRecord(uint64 Id) const
{
    auto Is = [Id](const FUCGrantRecord& R) { return R.Id == Id; };
    if (const FUCGrantRecord* R = Done.FindByPredicate(Is)) return R;
    if (const FUCGrantRecord* R = InFlight.FindByPredicate(Is)) return R;
    return Queue.FindByPredicate(Is);
}

TSharedRef<FJsonObject> UUCGrantSubsystem::ViewJson(ESCGrantKind Kind, uint64 Resource, uint32& OutCode) const
{
    UcGrantView V = UCSim::Record<UcGrantView>();
    const uint32 Injected = InjectedViewCode; // tests
    InjectedViewCode = 0;
    OutCode = Injected ? Injected : ReadView(uint32(Kind), Resource, 0, V);
    if (Injected && IsTerminalCode(Injected)) NoteTerminal(Injected, TEXT("view")); // review r6 #5: the stop published at once
    TSharedRef<FJsonObject> O = ViewObject(V);
    O->SetStringField(TEXT("code"), UCSim::CodeName(OutCode));
    return O;
}

TSharedRef<FJsonObject> UUCGrantSubsystem::StateJson() const
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("open"), Session != nullptr);
    O->SetBoolField(TEXT("failed"), bOpenFailed);
    O->SetBoolField(TEXT("strict"), bStrict);
    O->SetNumberField(TEXT("audit_accepted"), double(AuditAccepted));
    O->SetNumberField(TEXT("session_epoch"), double(SessionEpoch));
    O->SetNumberField(TEXT("actor"), double(ActorId));
    O->SetNumberField(TEXT("registrar"), double(RegistrarToken()));

    O->SetNumberField(TEXT("registrar_users"), Registrar().Users);
    O->SetNumberField(TEXT("tick"), double(LastTick));
    O->SetNumberField(TEXT("pose_epoch"), double(MyPoseEpoch));
    O->SetNumberField(TEXT("queued"), Queue.Num());
    O->SetNumberField(TEXT("in_flight"), InFlight.Num());
    TSharedRef<FJsonObject> C = MakeShared<FJsonObject>();
    const FCounts& N = Count;
    for (const auto& [Name, Value] : TArray<TPair<const TCHAR*, int32>>{
             {TEXT("submitted"), N.Submitted}, {TEXT("admitted"), N.Admitted}, {TEXT("granted"), N.Granted}, {TEXT("denied"), N.Denied},
             {TEXT("duplicate_terminals"), N.DuplicateTerminals}, {TEXT("busy"), N.Busy}, {TEXT("full"), N.Full}, {TEXT("invalid"), N.Invalid},
             {TEXT("dropped_acks"), N.DroppedAcks}, {TEXT("retried_same"), N.RetriedSame}, {TEXT("retried_differ"), N.RetriedDiffer},
             {TEXT("renewals"), N.Renewals}, {TEXT("renew_denied"), N.RenewDenied}, {TEXT("lost"), N.Lost}, {TEXT("pose_samples"), N.PoseSamples},
             {TEXT("pose_granted"), N.PoseGranted}, {TEXT("stale_samples_dropped"), N.StaleSamplesDropped},
             {TEXT("stale_samples_denied"), N.StaleSamplesDenied}, {TEXT("remote_doors"), N.RemoteDoors}, {TEXT("seats_registered"), N.SeatsRegistered},
             {TEXT("superseded"), N.Superseded}, {TEXT("abandoned"), N.Abandoned}, {TEXT("unknown"), N.Unknown}, {TEXT("release_retries"), N.ReleaseRetries},
             {TEXT("remote_lifts"), N.RemoteLifts}, {TEXT("open_failures"), N.OpenFailures},
             {TEXT("registrar_releases"), N.RegistrarReleases}, {TEXT("releases_not_held"), N.ReleasesNotHeld},
             {TEXT("session_failures"), N.SessionFailures}})
        C->SetNumberField(Name, Value);
    O->SetObjectField(TEXT("counts"), C);
    TArray<TSharedPtr<FJsonValue>> HeldRows;
    for (const auto& [Key, H] : Held)
    {
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), SCGrants::KindName(Key.Kind));
        Row->SetStringField(TEXT("id"), Hex(Key.Id));
        Row->SetNumberField(TEXT("epoch"), double(H.Epoch));
        Row->SetNumberField(TEXT("expires"), double(H.Expires));
        HeldRows.Add(MakeShared<FJsonValueObject>(Row));
    }
    O->SetArrayField(TEXT("held"), HeldRows);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 I = FMath::Max(0, Done.Num() - 64); I < Done.Num(); ++I)
    {
        const FUCGrantRecord& R = Done[I];
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("id"), double(R.Id));
        Row->SetStringField(TEXT("kind"), KindName(R.Kind));
        Row->SetStringField(TEXT("resource"), Hex(R.Resource));
        Row->SetStringField(TEXT("op"), OpName(R.Operation));
        Row->SetNumberField(TEXT("epoch"), double(R.Epoch));
        Row->SetNumberField(TEXT("admission_tick"), double(R.Admission.tick));
        Row->SetNumberField(TEXT("due_tick"), double(R.Admission.due_tick));
        Row->SetStringField(TEXT("terminal"), UCSim::DispositionName(R.Terminal));
        Row->SetNumberField(TEXT("terminal_epoch"), double(R.View.terminal_epoch));
        Row->SetNumberField(TEXT("effective_tick"), double(R.View.effective_tick));
        Row->SetNumberField(TEXT("terminals"), R.Terminals);
        Row->SetNumberField(TEXT("submits"), R.Submits);
        Row->SetBoolField(TEXT("drop_ack"), R.bDropAck);
        Row->SetNumberField(TEXT("latency_ms"), R.LatencyMs);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    O->SetArrayField(TEXT("recent"), Rows);
    return O;
}
