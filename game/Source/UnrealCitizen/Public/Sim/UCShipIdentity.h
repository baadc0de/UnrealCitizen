// WP-F9 §3: the identity ledger of one session (game thread). Each placement attempt gets a token from a per-session
// counter (never reused in the session) when its requested id is reserved, before its create is queued; the reservation
// holds that id for exactly one placement across every producer until the placement is Gone.
//   Requested -> Live -> Leaving -> Destroying -> Retiring -> Gone, or Requested -> Failed -> Gone.
//   Destroyed while Requested: a create not admitted yet is not sent any more (Gone); an admitted one waits as Leaving for
//   its receipt, then the ship is torn down unpresented and unregistered (nothing created: Gone).
// Ownership is proven only by a terminal receipt matched by (lane, request id) — from the publication, or after a resync
// from uc_lane_receipt — and a baseline that agrees; then the incarnation is stamped and registered (a handle with its
// rows, §4.1). Recovery per kind follows §3.4's tables; any other combination is a broken invariant: nothing is destroyed
// on the strength of a baseline, UCSIM_IDENTITY_INVARIANT is logged and the owner closes the session (fail closed).
// Every step goes through the lane queue with the placement's (session epoch, token), so a step of a closed session or of
// a placement that no longer holds its reservation is dropped before submission.
#pragma once
#include "CoreMinimal.h"
#include "Sim/UCLaneQueue.h"

struct FUCSimPublication;

enum class EUCPlacementState : uint8
{
    Requested,
    Live,
    Leaving,
    Destroying,
    Retiring,
    Failed,
    Gone,
};

/** One placement attempt. */
struct FUCPlacement
{
    uint64 Token = 0, Id = 0;
    EUCPlacementState State = EUCPlacementState::Requested;
    /** The incarnation once proven (stamped), and its registrar handle (0: unbound session, or not registered). */
    uint64 Generation = 0, Handle = 0;
    TArray<UcShipResource> Rows;
    /** The exclusive request in progress (create or destroy) and whether the library admitted it. */
    UcCommand Pending{};
    bool bHasPending = false, bAdmitted = false;
    uint64 FirstSubmitTick = 0, LastReportTick = 0;
    /** The first submission attempt (admitted or not): the pending report and the create's admission bound count from it. */
    uint64 FirstAttemptTick = 0;
    uint32 PendingCause = 0;
    /** A destroy DENIED for members aboard: resubmitted when a publication shows the ship's frame without members. */
    bool bWaitMembers = false;
    /** Proven (matched APPLIED and baseline) and being presented by the owner (an Unreal actor loading): registration
     *  waits for Complete with the production rows, or FailProven tears it down (§3.5). */
    bool bAwaitingRows = false;
    /** Its registration returned UC_BUSY (a step held the session): retried on each latch, up to the admission bound. */
    bool bAwaitingRegister = false;
    /** The teardown's leaving steps are still in progress (the owner's grants not yet let go, a member still aboard, the
     *  session's current view unavailable): reconciled again at each latch, the destroy submitted once none is left. */
    bool bLeavingPending = false;
    /** The members step's reframes the library admitted (each member's evacuation, retries included), and each member's
     *  last admitted reframe by its target tick: a member still aboard in a view at or past that tick (the reframe was
     *  stale, denied or moved it elsewhere) or one whose reframe was not admitted is reframed again (review r2 finding 1). */
    int32 LeaveCommands = 0, LeaveRefusals = 0;
    TMap<uint64, uint64> LeaveTargets;
    uint64 LeaveWaitReported = 0;
    uint64 RegisterBusySince = 0;
    /** The owner's presentation (the Unreal vehicle instance), 0: none. */
    int32 Presentation = 0;
    int32 RetireBusy = 0, DestroyAttempts = 0, Recoveries = 0;
    /** Review r4 #14: its create was DENIED while an entity was live at its id in the matching publication (§3.1's
     *  collision, the only denial an ad hoc placement draws again for); false for any other denial (an invalid vehicle or
     *  frame, the reserves). */
    bool bIdLive = false;
    FString Failure;
    FName Producer;
};

class UNREALCITIZEN_API FUCShipIdentity
{
public:
    explicit FUCShipIdentity(FUCLaneQueue& InQueue);
    uint64 SessionEpoch() const { return Epoch; }
    const FUCPlacement* Find(uint64 Token) const { return Placements.Find(Token); }
    /** The token holding RequestedId's reservation (0: none). */
    uint64 Holder(uint64 RequestedId) const { return Reserved.FindRef(RequestedId); }
    /** The queue's check (§3.5): Token is a live attempt and holds its id's reservation. */
    bool Resolve(uint64 Token, uint64 Lane) const;
    int32 Num() const { return Placements.Num(); }
    TArray<const FUCPlacement*> All() const;
    TSharedRef<class FJsonObject> Json(const FUCPlacement& P) const;
    /** A transport code no retry recovers from (review r9 #14; the audit's too, r10 #11). */
    static bool IsTerminalTransport(uint32 Rc);
    /** Inside one of the ledger's operations (a callback of it running): an owner that must close the session defers that
     *  until the operation has returned (review r3 #1), since closing drops the placements the operation still holds. */
    bool IsBusy() const { return Depth > 0; }
    /** Review r5 #6: a broken invariant halts the ledger at once — no further receipt, submission, teardown step, placement
     *  or callback of it — until the owner closes the session (the halt lasts until the next Bind). */
    bool IsHalted() const { return bHalted; }
    bool Stopped() const { return bHalted || (FailurePending && FailurePending()); }
    /** Producer name of the members-leave reframes. */
    static const FName ProducerLeaving;
    int32 Invariants() const { return InvariantCount; }
    /** Tests (review r7 #11): registrar registration calls made (busy ones included), over every session of this ledger. */
    int32 RegisterCalls() const { return RegistrationCount; }
    /** WP-F9 §11: a create still Pending this many ticks after its first submission fails its placement. */
    static constexpr uint64 CreateAdmissionTicks = 600;

private:
    // The ledger's owner (the sim subsystem) binds it, places and tears down, and installs the callbacks; the tests reach the
    // rest through UCSimTestAccess.h. Everybody else reads it.
    friend class UUCSimSubsystem;
    friend struct FUCSimTestAccess;
    /** A new session: every placement of the previous one is dropped (its handles were retired by its detach). */
    void Bind(FUCSimSession* InSession, uint64 InEpoch);

    /** Reserve RequestedId for a new placement and queue its UC_CREATE (Create's payload: kind, frame, content, pose).
     *  Returns the token, or 0 with OutError (the id reserved by another placement, no session). */
    uint64 Place(uint64 RequestedId, const UcCreate& Create, TArray<UcShipResource> Rows, FName Producer, FString& OutError);
    /** Tear a placement down (§3.5): Live -> Leaving -> Destroying; false with OutError when the token resolves to
     *  nothing (Gone, Failed, unknown) or the placement is leaving already. One still Requested is carried out too. */
    bool Teardown(uint64 Token, FString& OutError);

    /** Each latched publication, in order (bBaseline: a resync or the first read: receipts before it are lost). */
    void OnPublication(const FUCSimPublication& P, bool bBaseline);
    /** Once per frame after the latch: pending submissions, lost-receipt recovery, retirement retries. */
    void Tick(uint64 SealedTick);

    /** A broken invariant (§3.4): (lane, request, why). The owner closes the session through its fail-closed path. */
    TFunction<void(uint64, uint64, const FString&)> OnFailClosed;
    /** Review r9 #14 (I4): a terminal transport code at one of the ledger's own registrar or session calls (a teardown's
     *  membership read, a registration): (code, why). The owner publishes the stop; the operation leaves at once. */
    TFunction<void(uint32, const FString&)> OnTerminal;
    /** Stamped and registered (Live), and Gone. */
    TFunction<void(const FUCPlacement&)> OnStamped, OnGone;
    /** Teardown steps 1 and 3 (§3.5): flight input and orders stop, held grants are released (the owner's). Step 2, the
     *  members leaving, is the ledger's: each entity in the ship's own frame is reframed into the frame the ship is in, and
     *  the destroy waits until a publication shows the frame empty (never on a timer). */
    TFunction<void(const FUCPlacement&)> OnLeaving;
    /** Asked at each latch of a leaving placement before its members step: true (with what) while the owner's steps 1 and 3
     *  are still in progress (a seat runtime releasing its seat, a release or claim undecided under the handle); the
     *  members step and the destroy wait for it (review r2 finding 2). */
    TFunction<bool(const FUCPlacement&, FString& OutWhat)> OnLeavingWait;
    /** Before each registration attempt (Complete, a busy retry): the owner's presentation still stands. False, with
     *  the reason: the proven incarnation is torn down instead of registered (review r1 finding 3). */
    TFunction<bool(const FUCPlacement&, FString& OutWhy)> OnBeforeRegister;
    /** After a proven APPLIED, before registration: the owner starts presenting the ship and returns true to finish it
     *  later (Complete with the production rows, or FailProven); false registers at once with the placement's rows. */
    TFunction<bool(FUCPlacement&)> OnProven;
    /** The proven placement's rows (the production row builder's): register and stamp, or fail and tear down. */
    bool Complete(uint64 Token, TArray<UcShipResource> Rows, FString& OutError);
    /** The presentation failed after a proven APPLIED (an Unreal level or actor): torn down, tombstoned, retired (§3.5). */
    void FailProven(uint64 Token, const FString& Why);
    FUCPlacement* FindMutable(uint64 Token) { return Placements.Find(Token); }
    /** Review r7 #11: the owner's session has a failure pending (a terminal read anywhere): nothing more of this ledger runs
     *  (no placement processed, no registrar call) until the owner applies it. */
    TFunction<bool()> FailurePending;
    /** Review r8 (I3): a placement found again by its token, in the session it was found in (nullptr: no entry, or the ledger
     *  rebound). An entry is kept after Gone (a tombstone), so a caller checks the state it expects as well (review r9 #11);
     *  every write to a placement after a call into its owner goes through it. */
    FUCPlacement* Reacquire(uint64 Token, uint64 BoundEpoch) { return BoundEpoch == Epoch ? Placements.Find(Token) : nullptr; }

    /** Tests: the next N retirements are answered UC_BUSY (registrar contention). */
    void InjectRetireBusy(int32 N) { RetireBusyInjected = FMath::Max(0, N); }
    /** Tests: the next N registrations return UC_BUSY, as when a step holds the session. */
    void InjectRegisterBusy(int32 N) { RegisterBusyInjected = FMath::Max(0, N); }
    /** Tests: a create's lane receipt read during recovery is replaced by another request's (a broken invariant). */
    void InjectForeignLaneReceipt(bool bOn) { bForeignReceipt = bOn; }
    /** Tests: the next publication raises a broken invariant from inside OnPublication (the fail-closed path). */
    void InjectInvariantOnPublication() { bInvariantOnPublication = true; }
    /** Tests: the members-leave step submits no reframe (a member that cannot leave): the destroy goes and is DENIED. */
    void SkipMembersLeaving(bool bSkip) { bSkipMembersLeaving = bSkip; }
    /** Tests (review r9 #14): the next membership read of a teardown returns this code instead of reading. */
    uint32 InjectMembersReadForTests = 0;
    /** Tests: the next N members-leave reframes carry a membership epoch one past the member's (admitted, then STALE). */
    void InjectStaleLeave(int32 N) { StaleLeaveInjected = FMath::Max(0, N); }
    /** Tests (review r6 #6): called with a snapshot of a placement as its destroy is about to be submitted (each attempt);
     *  review r7 #5: no placement can be made from inside it (Place refuses), so the ledger's own storage never moves. */
    TFunction<void(const FUCPlacement&)> BeforeDestroyForTests;

    void SubmitPending(FUCPlacement& P, uint64 SealedTick);
    void Matched(FUCPlacement& P, const UcReceipt& R, const UcEntityView* Baseline);
    void Register(FUCPlacement& P);
    void DestroyMatched(FUCPlacement& P, const UcReceipt& R, const UcEntityView* E);
    void Destroy(FUCPlacement& P, const UcEntityView& E);
    void Retire(FUCPlacement& P);
    void Fail(FUCPlacement& P, const FString& Why);
    void Gone(FUCPlacement& P);
    /** Destroyed before anything was created for it: its request and lane let go, Gone. */
    void Cancelled(FUCPlacement& P, const FString& Why);
    void Invariant(FUCPlacement& P, const FString& Why);
    FUCLaneQueue& Queue;
    FUCSimSession* Session = nullptr;
    uint64 Epoch = 0, NextToken = 0, LastSealed = 0;
    TMap<uint64, FUCPlacement> Placements;
    TMap<uint64, uint64> Reserved; // requested id -> token
    /** The last baseline (for member checks and recovery). */
    TArray<UcEntityView> Entities;
    TArray<UcFrame> Frames;
    uint64 BaselineTick = 0;
    TArray<uint64> NeedRecovery;
    int32 RetireBusyInjected = 0, RegisterBusyInjected = 0, InvariantCount = 0, StaleLeaveInjected = 0, RegistrationCount = 0;
    bool bForeignReceipt = false, bInvariantOnPublication = false, bSkipMembersLeaving = false;
    bool bHalted = false, bInDestroyObserver = false;
    /** The fail-closed path of every broken invariant (review r5 #6): halted, then the owner told once. */
    void Halt(uint64 Lane, uint64 Request, const FString& Why);
    int32 Depth = 0;
    struct FDepth
    {
        explicit FDepth(int32& In) : D(In) { ++D; }
        ~FDepth() { --D; }
        int32& D;
    };
    /** Step 2 of a teardown: reframe the members of P's ship frame into the frame the ship is in, reconciled against the
     *  session's current view (None: no member aboard; Waiting: members aboard, their reframes in flight or retried; Retry:
     *  the view unavailable this latch). */
    /** None: no member aboard, read from a successful membership read only; Stop: the read returned a terminal code. */
    enum class ELeave : uint8 { None, Waiting, Retry, Stop };
    ELeave MembersLeave(FUCPlacement& P);
    /** The owner's steps, then the members step, then the destroy once no member is aboard; anything still in progress is
     *  reconciled again at the next latch. */
    void LeaveOrDestroy(FUCPlacement& P);
};
