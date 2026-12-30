// WP-F9 §3: the identity ledger (UCShipIdentity.h).
#include "Sim/UCShipIdentity.h"
#include "Dom/JsonObject.h"
#include "Sim/UCSimSession.h"
#include "Sim/UCCanon.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCShipIdentity, Log, All);

namespace
{
const TCHAR* StateName(EUCPlacementState S)
{
    switch (S)
    {
    case EUCPlacementState::Requested: return TEXT("requested");
    case EUCPlacementState::Live: return TEXT("live");
    case EUCPlacementState::Leaving: return TEXT("leaving");
    case EUCPlacementState::Destroying: return TEXT("destroying");
    case EUCPlacementState::Retiring: return TEXT("retiring");
    case EUCPlacementState::Failed: return TEXT("failed");
    default: return TEXT("gone");
    }
}
bool Active(EUCPlacementState S) { return S != EUCPlacementState::Failed && S != EUCPlacementState::Gone; }
} // namespace

FUCShipIdentity::FUCShipIdentity(FUCLaneQueue& InQueue) : Queue(InQueue) {}

void FUCShipIdentity::Bind(FUCSimSession* InSession, uint64 InEpoch)
{
    // Review r6 #2: never inside one of this ledger's operations (the owner defers a close until the stack unwinds).
    ensureMsgf(Depth == 0, TEXT("UCSIM_IDENTITY bound again inside one of its operations (depth %d)"), Depth);
    // The previous session's placements end with it: its registry ended, and its detach retired its handles (§4.5).
    Placements.Reset();
    Reserved.Reset();
    NeedRecovery.Reset();
    Entities.Reset();
    Frames.Reset();
    NextToken = 0;
    LastSealed = BaselineTick = 0;
    bHalted = false;
    Session = InSession;
    Epoch = InEpoch;
}

void FUCShipIdentity::Halt(uint64 Lane, uint64 Request, const FString& Why)
{
    const bool bFirst = !bHalted;
    bHalted = true; // from here nothing of this ledger runs: the owner closes the session once the stack unwinds
    if (bFirst && OnFailClosed) OnFailClosed(Lane, Request, Why);
}

TArray<const FUCPlacement*> FUCShipIdentity::All() const
{
    TArray<const FUCPlacement*> Out;
    for (const TPair<uint64, FUCPlacement>& P : Placements) Out.Add(&P.Value);
    return Out;
}

bool FUCShipIdentity::Resolve(uint64 Token, uint64 Lane) const
{
    const FUCPlacement* P = Placements.Find(Token);
    return P && P->Id == Lane && Active(P->State) && Reserved.FindRef(P->Id) == Token;
}

uint64 FUCShipIdentity::Place(uint64 RequestedId, const UcCreate& Create, TArray<UcShipResource> Rows, FName Producer, FString& OutError)
{
    FDepth Busy(Depth); // review r3 #1: owners defer a close until the outermost operation returns
    if (!Session || Session->IsClosed() || Stopped())
    {
        OutError = Stopped() ? TEXT("the ledger is stopped (its session fails closed)") : TEXT("no session");
        return 0;
    }
    if (bInDestroyObserver)
    {
        OutError = TEXT("inside the destroy observer"); // review r7 #5: an insertion would move the placement being destroyed
        return 0;
    }
    if (RequestedId == 0)
    {
        OutError = TEXT("a requested id is never zero");
        return 0;
    }
    if (const uint64 Holding = Reserved.FindRef(RequestedId))
    {
        OutError = FString::Printf(TEXT("id %s is reserved by placement %llu"), *UCSim::IdString(RequestedId), (unsigned long long)Holding);
        return 0;
    }
    // A token per attempt, from 1, never reused in the session (§3.5).
    FUCPlacement P;
    P.Token = ++NextToken;
    P.Id = RequestedId;
    P.Rows = MoveTemp(Rows);
    P.Producer = Producer;
    const int64 Zero[3] = {0, 0, 0};
    P.Pending = UCSim::Create(RequestedId, Create.kind, Create.frame, Create.content, Zero, Zero, 0, 0, 0);
    P.Pending.payload.create = Create;
    P.Pending.payload.create.reserved = 0;
    P.bHasPending = true;
    Reserved.Add(RequestedId, P.Token);
    FUCPlacement& Stored = Placements.Add(P.Token, MoveTemp(P));
    UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT reserve token=%llu id=%s epoch=%llu producer=%s"), (unsigned long long)Stored.Token,
           *UCSim::IdString(RequestedId), (unsigned long long)Epoch, *Producer.ToString());
    SubmitPending(Stored, LastSealed);
    return Stored.Token;
}

void FUCShipIdentity::SubmitPending(FUCPlacement& P, uint64 SealedTick)
{
    if (Stopped() || !P.bHasPending || P.bAdmitted || !Active(P.State)) return;
    const bool bKeepIds = P.FirstSubmitTick != 0;
    UcAdmission A;
    const uint32 Rc = Queue.Submit(P.Pending, Epoch, P.Producer, A, P.Token, bKeepIds);
    if (!P.FirstAttemptTick) P.FirstAttemptTick = FMath::Max<uint64>(1, SealedTick);
    if (Rc != UC_OK)
    {
        // Busy, no session, a closed lane or dropped as stale: nothing was submitted. Reported when the cause changes.
        if (Rc != P.PendingCause)
            UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT not submitted token=%llu id=%s kind=%u: %s (0x%x)"), (unsigned long long)P.Token,
                   *UCSim::IdString(P.Id), P.Pending.header.kind, UCSim::CodeName(Rc), Rc);
        P.PendingCause = Rc;
        return;
    }
    if (!P.FirstSubmitTick) P.FirstSubmitTick = FMath::Max<uint64>(1, SealedTick);
    switch (A.code)
    {
    case UC_ACCEPTED:
        P.bAdmitted = true;
        P.PendingCause = 0;
        break;
    case UC_LATE:
    case UC_FULL:
        // Still Pending with the lane closed: the same ids again on a later frame; nothing awaited (§3.2).
        P.PendingCause = A.code;
        break;
    default:
        // UC_DUPLICATE, UC_BAD_COMMAND: the queue's own ids or bytes are wrong.
        Invariant(P, FString::Printf(TEXT("admission %s"), UCSim::DispositionName(A.code)));
        break;
    }
}

bool FUCShipIdentity::Teardown(uint64 Token, FString& OutError)
{
    FDepth Busy(Depth); // review r3 #1: owners defer a close until the outermost operation returns
    if (Stopped())
    {
        OutError = TEXT("the ledger is halted (a broken invariant: its session fails closed)");
        return false;
    }
    FUCPlacement* P = Placements.Find(Token);
    if (!P || !Resolve(Token, P->Id))
    {
        OutError = FString::Printf(TEXT("placement %llu resolves to nothing in session epoch %llu"), (unsigned long long)Token, (unsigned long long)Epoch);
        return false;
    }
    if (P->State == EUCPlacementState::Requested && !P->Generation)
    {
        // Its create is not proven yet: the destroy is carried out all the same.
        if (P->bAdmitted)
        {
            P->State = EUCPlacementState::Leaving; // remembered: the create's receipt goes on from here (Matched)
            UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT leaving token=%llu id=%s before its create's receipt: destroyed once that is in"),
                   (unsigned long long)P->Token, *UCSim::IdString(P->Id));
            return true;
        }
        Cancelled(*P, TEXT("destroyed before its create was admitted")); // nothing awaited: the create is not sent any more
        return true;
    }
    if (P->State == EUCPlacementState::Requested)
    {
        P->bAwaitingRows = P->bAwaitingRegister = false;
        P->State = EUCPlacementState::Live;
    }
    if (P->State != EUCPlacementState::Live)
    {
        OutError = FString::Printf(TEXT("placement %llu is %s"), (unsigned long long)Token, StateName(P->State));
        return false;
    }
    P->State = EUCPlacementState::Leaving;
    const uint64 Bound = Epoch;
    if (OnLeaving) OnLeaving(*P); // flight input and orders stop, held grants are released (the owner's steps 1 and 3)
    // Review r6 #2: the owner's call runs other code: the placement is found again by its token, in the same session.
    P = Reacquire(Token, Bound);
    if (!P || Stopped()) return true;
    const UcEntityView* E = Entities.FindByPredicate([P](const UcEntityView& V) { return V.entity == P->Id; });
    if (!E || E->generation != P->Generation)
    {
        Invariant(*P, TEXT("teardown: the stamped incarnation is not in the baseline"));
        return true;
    }
    P->State = EUCPlacementState::Destroying;
    // The owner's steps, then step 2 (members leave), reconciled at every latch; the destroy goes once the current view
    // shows the ship's frame without members, never on a timer.
    LeaveOrDestroy(*P);
    return true;
}

void FUCShipIdentity::Destroy(FUCPlacement& P, const UcEntityView& E)
{
    // Typed provenance (§5): the fence is the publication's, through the command builder.
    P.Pending = UCCommandBuilder::Destroy(UCCanon::FPublicationReader::Fence(E));
    P.bHasPending = true;
    P.bAdmitted = false;
    P.bWaitMembers = false;
    P.bLeavingPending = false;
    P.FirstSubmitTick = P.FirstAttemptTick = 0;
    P.LastReportTick = 0;
    ++P.DestroyAttempts;
    if (BeforeDestroyForTests)
    {
        const FUCPlacement Snapshot = P; // review r7 #5: the observer reads a copy, and cannot place (Place refuses)
        TGuardValue<bool> Guard(bInDestroyObserver, true);
        BeforeDestroyForTests(Snapshot);
    }
    SubmitPending(P, LastSealed);
}

void FUCShipIdentity::OnPublication(const FUCSimPublication& Pub, bool bBaseline)
{
    FDepth Busy(Depth); // review r3 #1: owners defer a close until the outermost operation returns
    if (Stopped()) return;
    Entities = Pub.Entities;
    Frames = Pub.Frames;
    BaselineTick = Pub.Header.tick;
    if (bInvariantOnPublication)
    {
        // Tests: a broken invariant raised from inside the publication's processing, as a mismatched receipt would.
        bInvariantOnPublication = false;
        ++InvariantCount;
        UE_LOG(LogUCShipIdentity, Error, TEXT("UCSIM_IDENTITY_INVARIANT (injected) epoch=%llu: raised inside OnPublication; the session closes"),
               (unsigned long long)Epoch);
        Halt(0, 0, TEXT("injected inside OnPublication"));
    }
    for (const UcReceipt& R : Pub.Receipts)
    {
        if (Stopped()) return; // review r5 #6, r7 #11: no later receipt after a broken invariant or a failure pending
        const uint64 Token = Reserved.FindRef(R.lane);
        FUCPlacement* P = Token ? Placements.Find(Token) : nullptr;
        if (P && P->bHasPending && P->bAdmitted && P->Pending.header.request_id == R.request_id) Matched(*P, R, Pub.Find(R.lane));
    }
    // Admitted requests whose target the baseline has passed without their receipt: recovered from the lane (§3.4).
    if (Stopped()) return;
    if (bBaseline)
        for (TPair<uint64, FUCPlacement>& P : Placements)
            if (P.Value.bHasPending && P.Value.bAdmitted && P.Value.Pending.header.target_tick <= Pub.Header.tick) NeedRecovery.AddUnique(P.Key);
    // A destroy denied for members aboard is resubmitted when the ship's frame has none (never on a timer).
    for (TPair<uint64, FUCPlacement>& Pair : Placements)
    {
        if (Stopped()) return;
        FUCPlacement& P = Pair.Value;
        if (!P.bWaitMembers || !Active(P.State)) continue;
        const UcEntityView* E = Pub.Find(P.Id);
        if (!E) continue;
        const UcFrame* Own = Pub.Frames.FindByPredicate([&P](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == P.Id; });
        const bool bMembers = Own && Pub.Entities.ContainsByPredicate([Own](const UcEntityView& V) { return V.frame == Own->frame; });
        if (!bMembers) Destroy(P, *E);
    }
}

void FUCShipIdentity::Matched(FUCPlacement& P, const UcReceipt& R, const UcEntityView* E)
{
    const uint32 Kind = P.Pending.header.kind;
    P.bHasPending = false;
    P.bAdmitted = false;
    NeedRecovery.Remove(P.Token);
    Queue.ReleaseLane(P.Id);
    if (Kind == UC_CREATE)
    {
        if (R.code == UC_DENIED)
        {
            if (P.State == EUCPlacementState::Leaving)
            {
                Cancelled(P, TEXT("destroyed before its create was denied")); // nor is another id drawn for it
                return;
            }
            // The cause is typed from the view the receipt came with (review r4 #14): the id live there is §3.1's collision.
            P.bIdLive = E != nullptr;
            Fail(P, FString::Printf(TEXT("create denied (result %llu, id %s)"), (unsigned long long)R.result, P.bIdLive ? TEXT("live") : TEXT("not live")));
            return;
        }
        if (R.code != UC_APPLIED || !E || E->generation != R.generation)
        {
            Invariant(P, FString::Printf(TEXT("create %s with the baseline %s"), UCSim::DispositionName(R.code),
                                         E ? *FString::Printf(TEXT("at generation %llu"), (unsigned long long)E->generation) : TEXT("without the id")));
            return;
        }
        P.Generation = R.generation;
        if (P.State == EUCPlacementState::Leaving)
        {
            // Destroyed while its create was on the way: torn down now, neither presented nor registered.
            P.State = EUCPlacementState::Live;
            FString Ignored;
            Teardown(P.Token, Ignored);
            return;
        }
        // The owner may present the ship first (an Unreal actor) and register with its production rows.
        const uint64 Token = P.Token, Bound = Epoch;
        const bool bPresenting = OnProven && OnProven(P);
        FUCPlacement* Found = Reacquire(Token, Bound); // review r8 (I3): after the owner's call
        if (!Found) return;
        if (bPresenting)
        {
            Found->bAwaitingRows = true;
            UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT proven token=%llu id=%s generation=%llu: presenting"), (unsigned long long)Found->Token,
                   *UCSim::IdString(Found->Id), (unsigned long long)Found->Generation);
            return;
        }
        Register(*Found);
        return;
    }
    DestroyMatched(P, R, E);
}

void FUCShipIdentity::Register(FUCPlacement& InP)
{
    if (Stopped()) return;
    InP.bAwaitingRows = false;
    {
        // Registration (§4.1): strict sessions only; a refusal fails the placement, which is torn down (§3.5).
        FString Vanished;
        const uint64 Token = InP.Token, Bound = Epoch;
        const EUCPlacementState Expected = InP.State;
        const bool bStands = !OnBeforeRegister || OnBeforeRegister(InP, Vanished);
        // Review r8 (I3): the owner's call may run other code: the placement is found again before it is written. Review r9
        // #11: and only in the state it was in (a teardown started from the hook moved it on: it is not registered).
        FUCPlacement* Found = Reacquire(Token, Bound);
        if (!Found || Stopped() || Found->State != Expected) return;
        FUCPlacement& P = *Found;
        if (!bStands)
        {
            // The presentation went before registration (a viewer reset, a removed instance): the proven incarnation
            // is torn down unregistered, never stamped without its actor (review r1 finding 3).
            P.bAwaitingRegister = false;
            P.State = EUCPlacementState::Live;
            P.Failure = Vanished;
            UE_LOG(LogUCShipIdentity, Warning, TEXT("UCSIM_PLACEMENT failed token=%llu id=%s before registration: %s; torn down"), (unsigned long long)P.Token,
                   *UCSim::IdString(P.Id), *Vanished);
            FString Ignored;
            Teardown(P.Token, Ignored);
            return;
        }
        if (Stopped()) return; // review r7 #11: no registrar call on a failing session (retried if it recovers)
        if (Session && Session->IsStrict())
        {
            uint64 H = 0;
            uint32 Rc = UC_BUSY;
            if (RegisterBusyInjected > 0) --RegisterBusyInjected;
            else
            {
                ++RegistrationCount; // tests: a call reached the registrar
                Rc = Session->Register(P.Id, P.Generation, P.Rows, H);
            }
            // Review r9 #14 (I4): a terminal code is no placement refusal: the stop is published and the operation leaves (no
            // teardown hooks run on a session that is failing).
            if (IsTerminalTransport(Rc))
            {
                UE_LOG(LogUCShipIdentity, Warning, TEXT("UCSIM_PLACEMENT registration token=%llu id=%s returned %s; stopped"), (unsigned long long)P.Token,
                       *UCSim::IdString(P.Id), UCSim::CodeName(Rc));
                if (OnTerminal) OnTerminal(Rc, TEXT("a registration returned a terminal code"));
                return;
            }
            // UC_BUSY changes nothing (a step held the session): the registration is retried on the next latches, up to
            // the admission bound; any other refusal fails the placement.
            const uint64 Waited = P.RegisterBusySince ? LastSealed - FMath::Min(LastSealed, P.RegisterBusySince) : 0;
            if (Rc == UC_BUSY && Waited < CreateAdmissionTicks)
            {
                if (!P.bAwaitingRegister)
                    UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT registration busy token=%llu id=%s: retried on the next latch"), (unsigned long long)P.Token,
                           *UCSim::IdString(P.Id));
                P.bAwaitingRegister = true;
                if (!P.RegisterBusySince) P.RegisterBusySince = FMath::Max<uint64>(LastSealed, 1);
                return;
            }
            P.bAwaitingRegister = false;
            if (Rc != UC_OK)
            {
                P.State = EUCPlacementState::Live;
                P.Failure = FString::Printf(TEXT("registration refused: %s (%d rows)"), UCSim::CodeName(Rc), P.Rows.Num());
                UE_LOG(LogUCShipIdentity, Warning, TEXT("UCSIM_PLACEMENT failed token=%llu id=%s: %s; torn down"), (unsigned long long)P.Token,
                       *UCSim::IdString(P.Id), *P.Failure);
                FString Ignored;
                Teardown(P.Token, Ignored);
                return;
            }
            P.Handle = H;
        }
        P.State = EUCPlacementState::Live;
        UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT stamped token=%llu id=%s generation=%llu handle=%llu rows=%d"), (unsigned long long)P.Token,
               *UCSim::IdString(P.Id), (unsigned long long)P.Generation, (unsigned long long)P.Handle, P.Rows.Num());
        if (OnStamped) OnStamped(P);
    }
}

bool FUCShipIdentity::Complete(uint64 Token, TArray<UcShipResource> Rows, FString& OutError)
{
    FDepth Busy(Depth); // review r3 #1: owners defer a close until the outermost operation returns
    FUCPlacement* P = Placements.Find(Token);
    if (Stopped() || !P || !P->bAwaitingRows || !Resolve(Token, P->Id))
    {
        OutError = Stopped() ? FString(TEXT("the ledger is halted")) : FString::Printf(TEXT("placement %llu is not awaiting its rows"), (unsigned long long)Token);
        return false;
    }
    P->Rows = MoveTemp(Rows);
    Register(*P);
    return true;
}

void FUCShipIdentity::FailProven(uint64 Token, const FString& Why)
{
    FDepth Busy(Depth); // review r3 #1: owners defer a close until the outermost operation returns
    FUCPlacement* P = Placements.Find(Token);
    if (Stopped() || !P || !P->bAwaitingRows) return;
    P->bAwaitingRows = false;
    P->State = EUCPlacementState::Live; // proven: the incarnation exists and is this placement's to destroy
    P->Failure = Why;
    UE_LOG(LogUCShipIdentity, Warning, TEXT("UCSIM_PLACEMENT failed token=%llu id=%s after APPLIED: %s; torn down"), (unsigned long long)P->Token,
           *UCSim::IdString(P->Id), *Why);
    FString Ignored;
    Teardown(Token, Ignored);
}

void FUCShipIdentity::DestroyMatched(FUCPlacement& P, const UcReceipt& R, const UcEntityView* E)
{
    // UC_DESTROY of (id, g) (§3.4's second table).
    const bool bSame = E && E->generation == P.Generation;
    if (R.code == UC_APPLIED && !E)
    {
        P.State = EUCPlacementState::Retiring;
        Retire(P);
    }
    else if (R.code == UC_STALE && bSame) Destroy(P, *E); // the frame or membership epoch moved: the new fence
    else if (R.code == UC_DENIED && bSame)
    {
        // A member boarded after the members step saw the frame empty (review r3 #6): the teardown evacuates it again and
        // destroys once the current view shows the frame empty (LeaveOrDestroy at each latch).
        P.bWaitMembers = true;
        P.bLeavingPending = true;
    }
    else Invariant(P, FString::Printf(TEXT("destroy %s with the id %s"), UCSim::DispositionName(R.code), E ? TEXT("live") : TEXT("absent")));
}

void FUCShipIdentity::Retire(FUCPlacement& P)
{
    if (Stopped()) return;
    uint32 Rc = UC_OK;
    if (RetireBusyInjected > 0)
    {
        --RetireBusyInjected;
        Rc = UC_BUSY;
    }
    else if (Stopped()) return; // review r7 #11: no registrar call on a failing session
    else if (Session && Session->IsStrict()) Rc = Session->Retire(P.Id, P.Generation);
    if (Rc == UC_BUSY)
    {
        ++P.RetireBusy; // retried next frame, the reservation and cleanup kept; UC_DESTROY is never resubmitted
        return;
    }
    if (Rc != UC_OK)
    {
        Invariant(P, FString::Printf(TEXT("retire %s"), UCSim::CodeName(Rc)));
        return;
    }
    P.Handle = 0;
    Gone(P);
}

void FUCShipIdentity::Fail(FUCPlacement& P, const FString& Why)
{
    P.Failure = Why;
    P.State = EUCPlacementState::Failed;
    P.bHasPending = false;
    if (Reserved.FindRef(P.Id) == P.Token) Reserved.Remove(P.Id);
    Queue.ReleaseLane(P.Id);
    UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT failed token=%llu id=%s: %s; nothing was created, the reservation released"),
           (unsigned long long)P.Token, *UCSim::IdString(P.Id), *Why);
    if (OnGone)
    {
        // A snapshot: the owner may place again from inside (§3.1's redraw), which inserts into Placements and can move
        // the storage P lives in (review r3 #2).
        const FUCPlacement Snapshot = P;
        OnGone(Snapshot);
    }
}

void FUCShipIdentity::Cancelled(FUCPlacement& P, const FString& Why)
{
    P.Failure = Why;
    P.bHasPending = false;
    Queue.ReleaseLane(P.Id);
    Gone(P);
}

void FUCShipIdentity::Gone(FUCPlacement& P)
{
    P.State = EUCPlacementState::Gone;
    if (Reserved.FindRef(P.Id) == P.Token) Reserved.Remove(P.Id);
    UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT gone token=%llu id=%s generation=%llu"), (unsigned long long)P.Token, *UCSim::IdString(P.Id),
           (unsigned long long)P.Generation);
    if (OnGone)
    {
        // A snapshot: the owner may place again from inside (§3.1's redraw), which inserts into Placements and can move
        // the storage P lives in (review r3 #2).
        const FUCPlacement Snapshot = P;
        OnGone(Snapshot);
    }
}

const FName FUCShipIdentity::ProducerLeaving(TEXT("sim_ship_leaving"));

bool FUCShipIdentity::IsTerminalTransport(uint32 Rc)
{
    // As the arbiter classifies them (ucsim.h): no retry recovers from these.
    return Rc == UC_PANIC || Rc == UC_POISONED || Rc == UC_STOPPED || Rc == UC_INCOMPATIBLE || Rc == UC_UNSUPPORTED;
}

FUCShipIdentity::ELeave FUCShipIdentity::MembersLeave(FUCPlacement& P)
{
    if (bSkipMembersLeaving && !P.bWaitMembers) return ELeave::None; // tests: a member that cannot leave (the destroy goes)
    // The whole current view (a publication read since a cursor carries only what changed): read fresh. A step holding
    // the session (UC_BUSY) is waited out by the next latch, never by blocking this one.
    FUCSimPublication Full;
    const uint32 Injected = InjectMembersReadForTests;
    InjectMembersReadForTests = 0;
    const uint32 Rc = Injected ? Injected : Session ? Session->Read(UCSim::FreshCursor(), Full, 8) : UC_STOPPED;
    if (Rc == UC_BUSY) return ELeave::Retry;
    if (Rc != UC_OK && Rc != UC_RESYNC)
    {
        // Review r9 #14 (I4): only a successful read establishes an empty frame. A terminal code stops the session's work now
        // (no destroy goes); anything else is read again at the next latch.
        if (IsTerminalTransport(Rc))
        {
            UE_LOG(LogUCShipIdentity, Warning, TEXT("UCSIM_PLACEMENT leaving token=%llu id=%s: the membership read returned %s; stopped"), (unsigned long long)P.Token,
                   *UCSim::IdString(P.Id), UCSim::CodeName(Rc));
            if (OnTerminal) OnTerminal(Rc, TEXT("a teardown's membership read returned a terminal code"));
            return ELeave::Stop;
        }
        return ELeave::Retry;
    }
    const UcEntityView* Ship = Full.Find(P.Id);
    const UcFrame* Own = Full.Frames.FindByPredicate([&P](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == P.Id; });
    if (!Ship || !Own) return ELeave::None;
    int32 Members = 0, Sent = 0, Refused = 0;
    for (const UcEntityView& M : Full.Entities)
    {
        if (M.frame != Own->frame) continue;
        ++Members;
        // One reframe per member in flight: one admitted for a tick this view has not reached yet is waited for. Not
        // admitted, or still aboard at or past its tick (stale, denied, moved elsewhere): reframed again from this view.
        if (const uint64* Target = P.LeaveTargets.Find(M.entity); Target && Full.Header.tick < *Target) continue;
        if (bSkipMembersLeaving) continue; // tests: it cannot leave; the destroy waits for the frame to empty
        // Into the frame the ship is in, fenced on the member's own frame and membership epoch (a reconciled request).
        UcCommand C;
        FMemory::Memzero(C);
        C.header.size = sizeof(UcCommand);
        C.header.version = UC_ABI_VERSION;
        C.header.kind = UC_REFRAME;
        C.header.entity = M.entity;
        C.header.generation = M.generation;
        C.header.frame = M.frame;
        C.header.frame_epoch = M.membership_epoch;
        C.header.authority_epoch = 1;
        C.header.target_tick = Queue.NextTarget ? Queue.NextTarget() : LastSealed + 2;
        C.payload.reframe.frame = Ship->frame;
        if (StaleLeaveInjected > 0)
        {
            --StaleLeaveInjected; // tests: a fence that is stale when it applies
            C.header.frame_epoch += 1;
        }
        UcAdmission A;
        if (Queue.Submit(C, Epoch, ProducerLeaving, A) != UC_OK || A.code != UC_ACCEPTED)
        {
            ++Refused;
            ++P.LeaveRefusals;
            P.LeaveTargets.Remove(M.entity);
            continue;
        }
        ++Sent;
        ++P.LeaveCommands;
        P.LeaveTargets.Add(M.entity, C.header.target_tick);
    }
    // Logged when reframes went, and for refusals at the first and every 600th (a lane refusing at every latch).
    if (Sent || (Refused && P.LeaveRefusals % 600 == Refused))
        UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT leaving token=%llu id=%s: %d member(s) aboard, %d reframed into frame %u, %d not admitted (retried; the destroy waits)"),
               (unsigned long long)P.Token, *UCSim::IdString(P.Id), Members, Sent, Ship->frame, Refused);
    return Members ? ELeave::Waiting : ELeave::None;
}

void FUCShipIdentity::LeaveOrDestroy(FUCPlacement& InP)
{
    if (Stopped()) return;
    // Steps 1 and 3 first: the owner's runtimes let go of the ship's seats and lifts through their own paths.
    FString What;
    const uint64 Token = InP.Token, Bound = Epoch;
    const bool bWaiting = OnLeavingWait && OnLeavingWait(InP, What);
    // Review r6 #2: the owner's call runs other code (its releases, the runtimes): the placement is found again by its token,
    // in the same session, before anything is written to it.
    FUCPlacement* Found = Reacquire(Token, Bound);
    if (!Found || Stopped()) return;
    FUCPlacement& P = *Found;
    if (bWaiting)
    {
        P.bLeavingPending = true;
        if (LastSealed >= P.LeaveWaitReported + CreateAdmissionTicks)
        {
            P.LeaveWaitReported = LastSealed;
            UE_LOG(LogUCShipIdentity, Log, TEXT("UCSIM_PLACEMENT leaving token=%llu id=%s: waiting for %s"), (unsigned long long)P.Token,
                   *UCSim::IdString(P.Id), *What);
        }
        return;
    }
    // Step 2, reconciled at every latch until no member is aboard (never on the strength of one submission). A terminal read
    // (Stop) leaves the operation: the owner applies the failure.
    if (MembersLeave(P) != ELeave::None)
    {
        P.bLeavingPending = true;
        return;
    }
    P.bLeavingPending = false;
    const UcEntityView* E = Entities.FindByPredicate([&P](const UcEntityView& V) { return V.entity == P.Id; });
    if (!E || E->generation != P.Generation)
    {
        Invariant(P, TEXT("teardown: the stamped incarnation is not in the baseline"));
        return;
    }
    Destroy(P, *E);
}

void FUCShipIdentity::Invariant(FUCPlacement& P, const FString& Why)
{
    ++InvariantCount;
    const uint64 Request = P.Pending.header.request_id;
    UE_LOG(LogUCShipIdentity, Error, TEXT("UCSIM_IDENTITY_INVARIANT lane=%s request=%llu token=%llu epoch=%llu: %s; nothing is destroyed, the session closes"),
           *UCSim::IdString(P.Id), (unsigned long long)Request, (unsigned long long)P.Token, (unsigned long long)Epoch, *Why);
    P.Failure = Why;
    Halt(P.Id, Request, Why);
}

void FUCShipIdentity::Tick(uint64 SealedTick)
{
    FDepth Busy(Depth); // review r3 #1: owners defer a close until the outermost operation returns
    if (!LastSealed && SealedTick)
    {
        // The session's first latch. A wait that began before it was stored as tick 1, for want of a tick; the session may
        // have started at any label (docs/07-sky-and-weather.md section 5), so the wait counts from here.
        for (TPair<uint64, FUCPlacement>& P : Placements)
            for (uint64* Since : {&P.Value.FirstSubmitTick, &P.Value.FirstAttemptTick, &P.Value.RegisterBusySince})
                if (*Since) *Since = SealedTick;
    }
    LastSealed = FMath::Max(LastSealed, SealedTick);
    if (!Session || Session->IsClosed() || Stopped()) return;
    TArray<uint64> Tokens;
    Placements.GetKeys(Tokens);
    for (const uint64 Token : Tokens)
    {
        if (Stopped()) return; // review r5 #6, r7 #11: a broken invariant or a failure pending stops the rest of the pass
        FUCPlacement* P = Placements.Find(Token);
        if (!P || !Active(P->State)) continue;
        if (P->State == EUCPlacementState::Retiring)
        {
            Retire(*P);
            continue;
        }
        if (P->bAwaitingRegister)
        {
            Register(*P);
            continue;
        }
        if (P->bLeavingPending)
        {
            LeaveOrDestroy(*P);
            continue;
        }
        if (!P->bHasPending || P->bAdmitted) continue;
        const uint64 Since = P->FirstSubmitTick ? P->FirstSubmitTick : P->FirstAttemptTick;
        const uint64 Waited = Since ? LastSealed - FMath::Min(LastSealed, Since) : 0;
        if (P->Pending.header.kind == UC_CREATE && Waited >= CreateAdmissionTicks)
        {
            Fail(*P, FString::Printf(TEXT("create not admitted after %llu ticks: %s"), (unsigned long long)Waited,
                                     P->PendingCause == UC_FULL ? TEXT("UC_FULL (the host queue or the lane table)") : UCSim::DispositionName(P->PendingCause)));
            continue;
        }
        if (P->Pending.header.kind == UC_DESTROY && Waited >= P->LastReportTick + CreateAdmissionTicks)
        {
            P->LastReportTick = Waited;
            UE_LOG(LogUCShipIdentity, Warning, TEXT("UCSIM_DESTROY_PENDING token=%llu id=%s waited=%llu cause=%s"), (unsigned long long)Token,
                   *UCSim::IdString(P->Id), (unsigned long long)Waited, UCSim::DispositionName(P->PendingCause));
        }
        SubmitPending(*P, LastSealed);
    }
    // Lost receipts (§3.4): the lane's latest terminal is this request's when it was read after the target.
    for (int32 I = NeedRecovery.Num() - 1; I >= 0; --I)
    {
        if (Stopped()) return;
        FUCPlacement* P = Placements.Find(NeedRecovery[I]);
        if (!P || !P->bHasPending || !P->bAdmitted)
        {
            NeedRecovery.RemoveAt(I);
            continue;
        }
        UcReceipt R;
        const uint32 Rc = Session->LaneReceipt(P->Id, R);
        if (Rc == UC_BUSY) continue; // next frame
        NeedRecovery.RemoveAt(I);
        ++P->Recoveries;
        if (bForeignReceipt) R.request_id = P->Pending.header.request_id + 1000;
        if (Rc != UC_OK || R.request_id != P->Pending.header.request_id)
        {
            Invariant(*P, FString::Printf(TEXT("lost receipt: the lane receipt is %s"),
                                          Rc != UC_OK ? UCSim::CodeName(Rc) : *FString::Printf(TEXT("request %llu's"), (unsigned long long)R.request_id)));
            continue;
        }
        const UcEntityView* E = Entities.FindByPredicate([P](const UcEntityView& V) { return V.entity == P->Id; });
        Matched(*P, R, E);
    }
}

TSharedRef<FJsonObject> FUCShipIdentity::Json(const FUCPlacement& P) const
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetStringField(TEXT("placement"), UCSim::IdString(P.Token));
    O->SetStringField(TEXT("session_epoch"), UCSim::IdString(Epoch));
    O->SetStringField(TEXT("id"), UCSim::IdString(P.Id));
    O->SetStringField(TEXT("state"), StateName(P.State));
    O->SetStringField(TEXT("generation"), UCSim::IdString(P.Generation));
    O->SetStringField(TEXT("handle"), UCSim::IdString(P.Handle));
    O->SetNumberField(TEXT("rows"), P.Rows.Num());
    O->SetBoolField(TEXT("pending"), P.bHasPending);
    O->SetBoolField(TEXT("admitted"), P.bAdmitted);
    O->SetStringField(TEXT("pending_cause"), P.PendingCause ? UCSim::DispositionName(P.PendingCause) : TEXT(""));
    O->SetBoolField(TEXT("waiting_for_members"), P.bWaitMembers);
    O->SetBoolField(TEXT("leaving_pending"), P.bLeavingPending);
    O->SetNumberField(TEXT("leave_commands"), P.LeaveCommands);
    O->SetNumberField(TEXT("leave_refusals"), P.LeaveRefusals);
    O->SetNumberField(TEXT("retire_busy"), P.RetireBusy);
    O->SetNumberField(TEXT("destroy_attempts"), P.DestroyAttempts);
    O->SetNumberField(TEXT("recoveries"), P.Recoveries);
    O->SetStringField(TEXT("failure"), P.Failure);
    return O;
}
