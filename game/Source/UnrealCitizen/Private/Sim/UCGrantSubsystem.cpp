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

DEFINE_LOG_CATEGORY_STATIC(LogUCGrant, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarDelay(TEXT("uc.Grants.DelayTicks"), 1,
                                      TEXT("WP-N5b: the shared test registrar's delivery delay in ticks (read when the registrar is created; minimum one seal)"));
TAutoConsoleVariable<int32> CVarRenewMargin(TEXT("uc.Grants.RenewMarginTicks"), 300,
                                            TEXT("WP-N5b: a held lease is renewed when this many ticks of it are left (provisional: half the 600-tick TTL)"));
TAutoConsoleVariable<int32> CVarPoseTicks(TEXT("uc.Grants.PoseEveryTicks"), 3,
                                          TEXT("WP-N5b: walking samples every N registrar ticks (3: 20 Hz at 60 Hz ticks); 0 off"));
constexpr int32 RecordHistory = 1024;
constexpr int32 DoorWatchFrames = 6;
constexpr int32 HeldCheckFrames = 30;

/** The process registrar every game instance of this process shares (each PIE client is one). */
struct FProcessRegistrar
{
    uint64 Token = 0;
    int32 Users = 0;
    TSet<uint64> Actors;
    /** Request ids per actor for the registrar's lifetime: it keeps every admission, so an id is never reused. */
    TMap<uint64, uint64> NextRequest;
};
FProcessRegistrar& Registrar()
{
    static FProcessRegistrar R;
    return R;
}

bool GrantsEnabled()
{
    return !IsRunningCommandlet() && !IsRunningDedicatedServer() && !FParse::Param(FCommandLine::Get(), TEXT("UCNoSim")) &&
           !FParse::Param(FCommandLine::Get(), TEXT("UCNoGrants"));
}

const TCHAR* OpName(uint32 Op)
{
    switch (Op)
    {
    case UC_CLAIM: return TEXT("claim");
    case UC_RELEASE: return TEXT("release");
    case UC_USE: return TEXT("use");
    case UC_RENEW: return TEXT("renew");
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

uint64 UUCGrantSubsystem::RegistrarToken() { return Registrar().Token; }
int32 UUCGrantSubsystem::RegistrarUsers() { return Registrar().Users; }
int32 UUCGrantSubsystem::SessionsPerGameInstance() { return GrantsEnabled() ? 1 : 0; }

void UUCGrantSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Open();
}

void UUCGrantSubsystem::Deinitialize()
{
    Close();
    Super::Deinitialize();
}

bool UUCGrantSubsystem::Open()
{
    const UcApi* A = UCSim::Api();
    if (!A || !(A->capabilities & UC_CAP_RENEW) || !(A->capabilities & UC_CAP_SEAT_CATALOG))
    {
        UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_SESSION unavailable: the library lacks the N5b capabilities (code=%s)"), UCSim::CodeName(UCSim::ApiCode()));
        return false;
    }
    FProcessRegistrar& R = Registrar();
    if (!R.Token)
    {
        const uint32 Delay = uint32(FMath::Max(1, CVarDelay.GetValueOnGameThread()));
        const uint32 Rc = A->registrar_create(Delay, nullptr, 0, &R.Token);
        if (Rc != UC_OK)
        {
            R.Token = 0;
            UE_LOG(LogUCGrant, Error, TEXT("UCGRANT_REGISTRAR create failed: %s"), UCSim::CodeName(Rc));
            return false;
        }
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_REGISTRAR created token=%llu delay_ticks=%u"), (unsigned long long)R.Token, Delay);
    }
    // The persistent actor: one per game instance of the process (PIE clients by instance), stable across its sessions.
    const FWorldContext* Context = GetGameInstance()->GetWorldContext();
    const uint64 Base = 1 + uint64(FMath::Max(0, Context ? Context->PIEInstance : 0));
    uint32 Code = UC_INVALID;
    for (uint64 Candidate = Base; Candidate < Base + 16 && !Session; ++Candidate)
    {
        if (R.Actors.Contains(Candidate)) continue;
        Session = FUCSimSession::Create(UCSim::ToyConfig(UC_LIVE, R.Token, Candidate), Code);
        if (Session) ActorId = Candidate;
    }
    if (!Session)
    {
        UE_LOG(LogUCGrant, Error, TEXT("UCGRANT_SESSION attach failed: %s"), UCSim::CodeName(Code));
        if (R.Users == 0)
        {
            A->registrar_destroy(R.Token);
            R.Token = 0;
        }
        return false;
    }
    ++R.Users;
    R.Actors.Add(ActorId);
    MyPoseEpoch = 1;
    UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_SESSION open game_instance=%s actor=%llu token=%llu users=%d"), *GetGameInstance()->GetName(),
           (unsigned long long)ActorId, (unsigned long long)R.Token, R.Users);
    return true;
}

void UUCGrantSubsystem::Close()
{
    if (!Session) return;
    FProcessRegistrar& R = Registrar();
    // Stop seals this actor's queued requests as denied; held leases stay fenced until release or expiry (N5a contract).
    Session.Reset();
    R.Actors.Remove(ActorId);
    UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_SESSION closed actor=%llu submitted=%d granted=%d denied=%d in_flight=%d queued=%d"), (unsigned long long)ActorId,
           Count.Submitted, Count.Granted, Count.Denied, InFlight.Num(), Queue.Num());
    Queue.Reset();
    InFlight.Reset();
    Held.Reset();
    if (--R.Users == 0 && R.Token)
    {
        const uint32 Rc = UCSim::Api()->registrar_destroy(R.Token);
        UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_REGISTRAR destroyed token=%llu code=%s"), (unsigned long long)R.Token, UCSim::CodeName(Rc));
        R.Token = 0;
        R.NextRequest.Reset();
    }
}

uint64 UUCGrantSubsystem::ObservedEpoch(const FSCGrantKey& Key) const
{
    FSCGrantView V;
    return Read(Key, V) ? V.Epoch : 0;
}

bool UUCGrantSubsystem::Read(const FSCGrantKey& Key, FSCGrantView& Out) const
{
    if (!Session) return false;
    UcGrantView V = UCSim::Record<UcGrantView>();
    uint32 Rc = UC_BUSY;
    for (int32 I = 0; I < 64 && Rc == UC_BUSY; ++I) Rc = Session->GrantRead(uint32(Key.Kind), Key.Id, ActorId, 0, V);
    if (Rc != UC_OK) return false;
    Out.Holder = V.holder;
    Out.Epoch = V.epoch;
    Out.Expires = V.expires;
    Out.Tick = V.tick;
    Out.Value = V.value;
    Out.bMine = V.holder == ActorId;
    return true;
}

bool UUCGrantSubsystem::IsPending(const FSCGrantKey& Key) const
{
    auto Is = [&](const FUCGrantRecord& R) { return R.Key == Key && R.Purpose != FUCGrantRecord::EPurpose::Pose; };
    return Queue.ContainsByPredicate(Is) || InFlight.ContainsByPredicate(Is);
}

void UUCGrantSubsystem::RegisterSeats(TConstArrayView<FSCGrantSeat> Seats)
{
    if (!Session || Seats.IsEmpty()) return;
    TArray<UcSeatSpec> Specs;
    for (const FSCGrantSeat& S : Seats)
    {
        UcSeatSpec& Spec = Specs.Add_GetRef(UCSim::Record<UcSeatSpec>());
        Spec.seat = S.Seat;
        Spec.ship = S.Ship;
        Spec.pilot = S.bPilot ? 1 : 0;
    }
    const uint32 Rc = UCSim::Api()->registrar_seats(Registrar().Token, Specs.GetData(), uint32(Specs.Num()));
    Count.SeatsRegistered += Rc == UC_OK ? Specs.Num() : 0;
    UE_LOG(LogUCGrant, Log, TEXT("UCGRANT_SEATS actor=%llu seats=%d ship=%s code=%s"), (unsigned long long)ActorId, Specs.Num(), *Hex(Seats[0].Ship),
           UCSim::CodeName(Rc));
}

uint64 UUCGrantSubsystem::Enqueue(FUCGrantRecord&& R)
{
    if (!Session) return 0;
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
    R.Epoch = ObservedEpoch(Key);
    R.Done = MoveTemp(InDone);
    R.OnLost = MoveTemp(OnLost);
    return Enqueue(MoveTemp(R));
}

uint64 UUCGrantSubsystem::Release(const FSCGrantKey& Key, FSCGrantDone InDone)
{
    FHeld H;
    if (!Held.RemoveAndCopyValue(Key, H))
    {
        // Nothing held: nothing to fence (a claim still in flight is the caller's to release when it is granted).
        FSCGrantOutcome O;
        O.bGranted = true;
        O.PoseEpoch = MyPoseEpoch;
        if (InDone) InDone(O);
        return 0;
    }
    FUCGrantRecord R;
    R.Key = Key;
    R.Kind = uint32(Key.Kind);
    R.Resource = Key.Id;
    R.Operation = UC_RELEASE;
    R.Epoch = H.Epoch;
    R.Done = MoveTemp(InDone);
    Releasing.Add(Key);
    return Enqueue(MoveTemp(R));
}

uint64 UUCGrantSubsystem::Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone InDone)
{
    // Claim at the observed epoch, set, release: the three resolve together at one sealed tick, in channel order. If
    // another actor's request for the resource came first the claim is denied and so are the other two.
    const uint64 Epoch = ObservedEpoch(Key);
    const int32 Group = ++NextGroup;
    auto Make = [&](uint32 Op, uint64 E, int64 V) {
        FUCGrantRecord R;
        R.Key = Key;
        R.Kind = uint32(Key.Kind);
        R.Resource = Key.Id;
        R.Operation = Op;
        R.Epoch = E;
        R.Value = V;
        R.Purpose = FUCGrantRecord::EPurpose::Write;
        R.Group = Group;
        return R;
    };
    Enqueue(Make(UC_CLAIM, Epoch, 0));
    Enqueue(Make(UC_USE, Epoch + 1, Value));
    FUCGrantRecord Last = Make(UC_RELEASE, Epoch + 1, 0);
    Last.Done = MoveTemp(InDone);
    return Enqueue(MoveTemp(Last));
}

void UUCGrantSubsystem::Pump()
{
    if (!Session || bHoldQueue) return;
    while (!Queue.IsEmpty())
    {
        FUCGrantRecord& R = Queue[0];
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
        UcGrantAdmission A;
        const uint32 Rc = Session->GrantSubmit(C, A);
        if (Rc == UC_BUSY || Rc == UC_FULL)
        {
            // Nothing admitted: the rest waits (in order) for the next frame.
            ++(Rc == UC_BUSY ? Count.Busy : Count.Full);
            break;
        }
        ++R.Submits;
        if (!R.SubmitCycles) R.SubmitCycles = FPlatformTime::Cycles64();
        if (Rc != UC_OK || A.code != UC_ACCEPTED)
        {
            ++Count.Invalid;
            UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_INVALID actor=%llu id=%llu %s %s %s code=%s"), (unsigned long long)ActorId, (unsigned long long)R.Id,
                   OpName(R.Operation), KindName(R.Kind), *Hex(R.Resource), UCSim::CodeName(Rc));
            FUCGrantRecord Failed = MoveTemp(R);
            Queue.RemoveAt(0);
            UcGrantView None = UCSim::Record<UcGrantView>();
            None.terminal = UC_DENIED;
            Resolve(Failed, None);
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

void UUCGrantSubsystem::Resolve(FUCGrantRecord& R, const UcGrantView& View)
{
    R.View = View;
    R.Terminal = View.terminal;
    if (++R.Terminals > 1) ++Count.DuplicateTerminals;
    if (R.SubmitCycles) R.LatencyMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - R.SubmitCycles);
    const bool bGranted = View.terminal == UC_GRANTED;
    ++(bGranted ? Count.Granted : Count.Denied);
    FSCGrantOutcome O;
    O.bGranted = bGranted;
    O.Request = R.Id;
    O.Epoch = View.terminal_epoch;
    O.Tick = View.effective_tick;
    O.Holder = View.holder;
    O.Value = View.value;
    O.PoseEpoch = View.pose_epoch;
    O.FlightShip = View.flight_ship;
    O.FlightEpoch = View.flight_epoch;
    if (R.Purpose != FUCGrantRecord::EPurpose::Pose)
        UE_LOG(LogUCGrant, Display, TEXT("UCGRANT_OUTCOME actor=%llu id=%llu %s %s %s epoch=%llu granted=%d terminal_epoch=%llu tick=%llu admitted=%llu due=%llu holder=%llu ms=%.2f"),
               (unsigned long long)ActorId, (unsigned long long)R.Id, OpName(R.Operation), KindName(R.Kind), *Hex(R.Resource), (unsigned long long)R.Epoch, bGranted,
               (unsigned long long)View.terminal_epoch, (unsigned long long)View.effective_tick, (unsigned long long)R.Admission.tick,
               (unsigned long long)R.Admission.due_tick, (unsigned long long)View.holder, R.LatencyMs);
    switch (R.Purpose)
    {
    case FUCGrantRecord::EPurpose::Request:
        if (R.Operation == UC_CLAIM && bGranted) Held.Add(R.Key, FHeld{View.terminal_epoch, View.expires, false, MoveTemp(R.OnLost)});
        if (R.Operation == UC_RELEASE) Releasing.Remove(R.Key);
        if (R.Done) R.Done(O);
        break;
    case FUCGrantRecord::EPurpose::Write:
        if (bGranted && R.Kind == UC_DOOR && R.Operation != UC_USE) MyDoorEpochs.FindOrAdd(R.Resource).Add(View.terminal_epoch);
        if (R.Operation == UC_RELEASE)
        {
            // The write's outcome: its claim and its value were granted (they resolved before this, in channel order).
            const int32 SetIndex = Done.FindLastByPredicate([&](const FUCGrantRecord& D) { return D.Group == R.Group && D.Operation == UC_USE; });
            const FUCGrantRecord* Set = SetIndex != INDEX_NONE ? &Done[SetIndex] : nullptr;
            O.bGranted = Set && Set->Terminal == UC_GRANTED;
            O.Value = Set ? Set->View.value : View.value;
            if (R.Done) R.Done(O);
        }
        break;
    case FUCGrantRecord::EPurpose::Renew:
        if (FHeld* H = Held.Find(R.Key))
        {
            H->bRenewing = false;
            if (bGranted)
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
                UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_LOST actor=%llu %s %s (renewal denied)"), (unsigned long long)ActorId, KindName(R.Kind), *Hex(R.Resource));
                if (Lost) Lost();
            }
        }
        break;
    case FUCGrantRecord::EPurpose::Pose:
        ++(bGranted ? Count.PoseGranted : Count.StaleSamplesDenied);
        break;
    case FUCGrantRecord::EPurpose::Probe:
        if (R.Done) R.Done(O);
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
    if (!Session) return;
    ++FrameCount;
    // Outcomes: read every admitted request; those decided are handed out after the scan (a callback may submit more).
    TArray<TPair<FUCGrantRecord, UcGrantView>> Decided;
    for (int32 I = 0; I < InFlight.Num();)
    {
        FUCGrantRecord& R = InFlight[I];
        UcGrantView V;
        const uint32 Rc = Session->GrantRead(R.Kind, R.Resource, ActorId, R.Id, V);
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
    for (auto& [R, V] : Decided) Resolve(R, V);
    Renew();
    if (FrameCount % DoorWatchFrames == 0) WatchDoors(World);
    Pump();
}

void UUCGrantSubsystem::Sample(UWorld& World)
{
    if (!Session) return;
    SamplePose(World);
    Pump();
}

void UUCGrantSubsystem::Renew()
{
    const uint64 Margin = uint64(FMath::Max(1, CVarRenewMargin.GetValueOnGameThread()));
    TArray<FSCGrantKey> Lost;
    const bool bCheck = FrameCount % HeldCheckFrames == 0;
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
    for (const FSCGrantKey& Key : Lost)
    {
        FHeld H;
        Held.RemoveAndCopyValue(Key, H);
        ++Count.Lost;
        UE_LOG(LogUCGrant, Warning, TEXT("UCGRANT_LOST actor=%llu %s %s (held by another or expired)"), (unsigned long long)ActorId,
               SCGrants::KindName(Key.Kind), *Hex(Key.Id));
        if (H.OnLost) H.OnLost();
    }
}

void UUCGrantSubsystem::WatchDoors(UWorld& World)
{
    USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&World);
    if (!Viewer) return;
    TArray<ASCVehicle*> Vehicles = Viewer->GetVehicles();
    if (ASCVehicle* Env = Viewer->GetEnvironment()) Vehicles.AddUnique(Env);
    for (ASCVehicle* V : Vehicles)
    {
        if (!V || V->Doors.IsEmpty()) continue;
        const uint64 Ship = SCGrants::ShipId(*V);
        for (int32 I = 0; I < V->Doors.Num(); ++I)
        {
            const uint64 Id = SCGrants::DoorId(*V, I, Ship);
            if (!Id) continue;
            UcGrantView View;
            if (Session->GrantRead(UC_DOOR, Id, ActorId, 0, View) != UC_OK || View.epoch == 0 || View.holder != 0) continue;
            uint64& Seen = SeenDoorEpoch.FindOrAdd(Id, 0);
            if (Seen == View.epoch) continue;
            const TSet<uint64>* Mine = MyDoorEpochs.Find(Id);
            // While this client's own order for the door waits, the change is looked at again once it is decided.
            if (!(Mine && Mine->Contains(View.epoch)) && V->IsDoorGrantPending(I)) continue;
            Seen = View.epoch;
            if (Mine && Mine->Contains(View.epoch)) continue;
            bool bOpen = false, bLocked = false;
            if (SCGrants::DecodeDoor(View.value, bOpen, bLocked) && V->ApplyGrantedDoorState(I, bOpen, bLocked)) ++Count.RemoteDoors;
        }
    }
}

void UUCGrantSubsystem::SamplePose(UWorld& World)
{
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

const FUCGrantRecord* UUCGrantSubsystem::FindRecord(uint64 Id) const
{
    auto Is = [Id](const FUCGrantRecord& R) { return R.Id == Id; };
    if (const FUCGrantRecord* R = Done.FindByPredicate(Is)) return R;
    if (const FUCGrantRecord* R = InFlight.FindByPredicate(Is)) return R;
    return Queue.FindByPredicate(Is);
}

TSharedRef<FJsonObject> UUCGrantSubsystem::ViewJson(ESCGrantKind Kind, uint64 Resource) const
{
    UcGrantView V = UCSim::Record<UcGrantView>();
    if (Session) Session->GrantRead(uint32(Kind), Resource, ActorId, 0, V);
    return ViewObject(V);
}

TSharedRef<FJsonObject> UUCGrantSubsystem::StateJson() const
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("open"), Session.IsValid());
    O->SetNumberField(TEXT("actor"), double(ActorId));
    O->SetNumberField(TEXT("registrar"), double(Registrar().Token));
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
             {TEXT("stale_samples_denied"), N.StaleSamplesDenied}, {TEXT("remote_doors"), N.RemoteDoors}, {TEXT("seats_registered"), N.SeatsRegistered}})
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
