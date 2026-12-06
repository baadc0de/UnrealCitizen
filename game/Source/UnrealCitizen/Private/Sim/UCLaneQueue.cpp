// WP-F9 §3.2, §5: the lane queue (UCLaneQueue.h).
#include "Sim/UCLaneQueue.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCLaneQueue, Log, All);

namespace
{
constexpr int32 RecordCapacity = 4096;
}

namespace UCSim
{
EUCLaneClass LaneClassOf(const UcCommand& Command)
{
    switch (Command.header.kind)
    {
    case UC_CREATE:
    case UC_DESTROY: return EUCLaneClass::Exclusive;
    case UC_QUANTUM:
    case UC_REFRAME:
    case UC_DOOR_ORDER:
    case UC_LIFT_CALL: return EUCLaneClass::Reconciled;
    case UC_DEMAND: return EUCLaneClass::Latched;
    // WP-F8 §7.2: an action (Place, MountLadder) is a one-shot order a later sample must not supersede.
    case UC_WALK: return Command.payload.walk.action != UC_WALK_NONE ? EUCLaneClass::Reconciled : EUCLaneClass::Latched;
    case UC_THRUST:
    case UC_CLAIM:
    case UC_RELEASE: return EUCLaneClass::Ordered;
    default: return EUCLaneClass::Unknown;
    }
}

const TCHAR* LaneClassName(EUCLaneClass Class)
{
    switch (Class)
    {
    case EUCLaneClass::Exclusive: return TEXT("exclusive");
    case EUCLaneClass::Reconciled: return TEXT("reconciled");
    case EUCLaneClass::Latched: return TEXT("latched");
    case EUCLaneClass::Ordered: return TEXT("ordered");
    default: return TEXT("unknown");
    }
}
} // namespace UCSim

void FUCLaneQueue::Bind(FUCSimSession* InSession, uint64 InEpoch)
{
    // A new session: its lanes, ids and audit start empty; nothing of the previous one carries over.
    if (InSession != Bound || InEpoch != Epoch)
    {
        Lanes.Reset();
        AcceptedFirst = 0;
        Injected.Reset();
        bSealNext = false;
    }
    Bound = InSession;
    Epoch = InEpoch;
}

bool FUCLaneQueue::IsClosed(uint64 Lane) const
{
    const FLane* L = Lanes.Find(Lane);
    return L && L->bClosed;
}

uint64 FUCLaneQueue::LatestTarget(uint64 Lane) const
{
    const FLane* L = Lanes.Find(Lane);
    return L ? L->LatestTarget : 0;
}

void FUCLaneQueue::ReleaseLane(uint64 Lane)
{
    if (FLane* L = Lanes.Find(Lane))
    {
        L->bClosed = false;
        L->ClosedBy = 0;
    }
}

void FUCLaneQueue::OnReceipt(uint64 Lane, uint64 Request)
{
    if (FLane* L = Lanes.Find(Lane); L && L->bClosed && L->ClosedBy == Request) ReleaseLane(Lane);
}

void FUCLaneQueue::InjectDisposition(uint64 Lane, uint32 Code, int32 N) { Injected.Add(Lane, {Code, FMath::Max(0, N)}); }

bool FUCLaneQueue::Admit(UcCommand& Command, uint64 InEpoch, uint64 Placement, FName Producer, uint32& OutCode)
{
    const uint64 Lane = Command.header.entity;
    if (!Bound || Bound->IsClosed())
    {
        OutCode = UCSim::NoSession;
        return false;
    }
    if (FailurePending && FailurePending())
    {
        ++FailPendingDropCount;
        UE_LOG(LogUCLaneQueue, Log, TEXT("UCSIM_FAIL_PENDING_DROP lane=%llu kind=%u producer=%s epoch=%llu: the session is failing closed; not submitted"),
               (unsigned long long)Lane, Command.header.kind, *Producer.ToString(), (unsigned long long)Epoch);
        OutCode = UCSim::NoSession;
        return false;
    }
    if (InEpoch != Epoch)
    {
        ++StaleSessionDropCount;
        UE_LOG(LogUCLaneQueue, Log, TEXT("UCSIM_STALE_SESSION lane=%llu kind=%u producer=%s request_epoch=%llu session_epoch=%llu: dropped before submission"),
               (unsigned long long)Lane, Command.header.kind, *Producer.ToString(), (unsigned long long)InEpoch, (unsigned long long)Epoch);
        OutCode = UCSim::StaleSession;
        return false;
    }
    if (Placement && (!ResolvePlacement || !ResolvePlacement(Placement, Lane)))
    {
        ++StalePlacementDropCount;
        UE_LOG(LogUCLaneQueue, Log, TEXT("UCSIM_STALE_PLACEMENT lane=%llu kind=%u producer=%s placement=%llu epoch=%llu: dropped before submission"),
               (unsigned long long)Lane, Command.header.kind, *Producer.ToString(), (unsigned long long)Placement, (unsigned long long)Epoch);
        OutCode = UCSim::StalePlacement;
        return false;
    }
    if (UCSim::LaneClassOf(Command) == EUCLaneClass::Unknown)
    {
        ++UnknownKindCount;
        UE_LOG(LogUCLaneQueue, Warning, TEXT("UCSIM_UNKNOWN_KIND lane=%llu kind=%u producer=%s: refused before submission"), (unsigned long long)Lane,
               Command.header.kind, *Producer.ToString());
        OutCode = UCSim::UnknownKind;
        return false;
    }
    OutCode = UC_OK;
    return true;
}

void FUCLaneQueue::Note(const UcCommand& Command, const UcAdmission& A, FName Producer, uint64 Placement)
{
    const UcCommandHeader& H = Command.header;
    if (A.code == UC_ACCEPTED)
    {
        FLane& L = Lanes.FindOrAdd(H.entity);
        if (H.request_id > L.HighestAccepted)
        {
            L.HighestAccepted = H.request_id;
            ++AcceptedFirst;
        }
        L.LatestTarget = FMath::Max(L.LatestTarget, H.target_tick);
    }
    if (Log.Num() >= RecordCapacity) Log.RemoveAt(0, RecordCapacity / 4, EAllowShrinking::No);
    Log.Add({H.entity, H.request_id, Epoch, Placement, H.target_tick, H.kind, A.code, Producer});
}

uint32 FUCLaneQueue::Submit(UcCommand& Command, uint64 InEpoch, FName Producer, UcAdmission& Out, uint64 Placement, bool bKeepIds, bool bToyOrdered)
{
    FMemory::Memzero(Out);
    uint32 Code = UC_OK;
    if (!Admit(Command, InEpoch, Placement, Producer, Code)) return Code;
    const uint64 LaneId = Command.header.entity;
    const bool bExclusive = UCSim::LaneClassOf(Command) == EUCLaneClass::Exclusive && !bToyOrdered;
    FLane& L = Lanes.FindOrAdd(LaneId);
    // A closed lane takes nothing but its exclusive request's own resubmissions.
    if (L.bClosed && !(bExclusive && bKeepIds && L.ClosedBy == Command.header.request_id)) return UCSim::LaneClosed;
    if (!bKeepIds)
    {
        ++L.Seq;
        Command.header.source_seq = L.Seq;
        Command.header.request_id = L.Seq;
    }
    if (bExclusive)
    {
        // Closed to every producer from the admission attempt; after every command already admitted on the lane.
        L.bClosed = true;
        L.ClosedBy = Command.header.request_id;
        const uint64 Next = NextTarget ? NextTarget() : Command.header.target_tick;
        Command.header.target_tick = FMath::Max3(Command.header.target_tick, Next, L.LatestTarget + 1);
    }
    for (int32 Attempt = 0;; ++Attempt)
    {
        if (FInjected* I = Injected.Find(LaneId); I && I->N > 0)
        {
            --I->N;
            Out.entity = LaneId;
            Out.request_id = Command.header.request_id;
            Out.code = I->Code;
            Note(Command, Out, Producer, Placement);
            return UC_OK;
        }
        if (bExclusive && bSealNext)
        {
            // Tests: the target is sealed between the choice and the submit.
            bSealNext = false;
            UcSchedule S;
            if (Bound->Schedule(S) == UC_OK) Command.header.target_tick = S.sealed_tick;
        }
        TArray<UcAdmission> One;
        Code = Call(Command, One);
        if (Code != UC_OK)
        {
            // The call admitted nothing (UC_BUSY: a step held the session): an exclusive request's first submission
            // leaves its lane open again, so the owner's next attempt (new ids) is not refused by its own closure. A
            // resubmission keeps the lane closed for itself, as after UC_LATE or UC_FULL.
            if (bExclusive && !bKeepIds)
            {
                L.bClosed = false;
                L.ClosedBy = 0;
            }
            return Code;
        }
        Out = One[0];
        // UC_LATE: the target sealed between the choice and the submit; a refused command raised no watermark, so the same
        // ids go again for a later tick, still after every earlier command of the lane.
        if (Out.code == UC_LATE && Attempt < 2)
        {
            const uint64 Next = NextTarget ? NextTarget() : 0;
            Command.header.target_tick = FMath::Max3(Next, Out.tick + 1, L.LatestTarget + 1);
            continue;
        }
        break;
    }
    Note(Command, Out, Producer, Placement);
    // A refused non-exclusive command leaves its lane as it was; a refused exclusive one stays Pending with the lane closed
    // (UC_LATE beyond the retries, UC_FULL), and the owner resubmits it with the same ids.
    return UC_OK;
}

int32 FUCLaneQueue::SubmitOrdered(TArray<UcCommand>& Commands, uint64 InEpoch, FName Producer, TArray<UcAdmission>& Out, uint32& OutCode, int32& OutRetargeted)
{
    Out.Reset();
    OutCode = UC_OK;
    for (int32 I = 0; I < Commands.Num(); ++I)
    {
        UcAdmission A;
        const uint64 Before = Commands[I].header.target_tick;
        OutCode = Submit(Commands[I], InEpoch, Producer, A, 0, false, true);
        if (OutCode != UC_OK) return I;
        if (Commands[I].header.target_tick != Before) ++OutRetargeted;
        Out.Add(A);
    }
    return Commands.Num();
}

uint32 FUCLaneQueue::Call(const UcCommand& Command, TArray<UcAdmission>& Out)
{
    uint32 Code = UC_OK;
    if (BusyInjected > 0)
    {
        --BusyInjected;
        Code = CallInjected;
    }
    else Code = Bound->Submit(TConstArrayView<UcCommand>(&Command, 1), Out);
    // Review r1 finding 5: a terminal host (stopped, poisoned, a panic, an incompatible call) fails the session closed.
    if (Code != UC_OK && Code != UC_BUSY && OnTerminal) OnTerminal(Code);
    return Code;
}

uint32 FUCLaneQueue::SubmitRaw(UcCommand& Command, UcAdmission& Out)
{
    FMemory::Memzero(Out);
    if (!Bound) return UCSim::NoSession;
    FLane& L = Lanes.FindOrAdd(Command.header.entity);
    ++L.Seq;
    Command.header.source_seq = L.Seq;
    Command.header.request_id = L.Seq;
    TArray<UcAdmission> One;
    const uint32 Code = Call(Command, One);
    if (Code != UC_OK) return Code;
    Out = One[0];
    Note(Command, Out, TEXT("test_transport"), 0);
    return UC_OK;
}
