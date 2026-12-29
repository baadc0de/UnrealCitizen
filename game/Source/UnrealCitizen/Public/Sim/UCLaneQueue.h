// WP-F9 §3.2, §5: the game's only submission path into its session. A request's lane is the entity of the command header
// it submits (WP-F1 §2), never the producer's ship. Four classes, chosen from the header's kind (and, for UC_WALK, its
// action):
//   exclusive  UC_CREATE, UC_DESTROY (UC_PAD_SPAWN in Part B): closes its lane to every producer, targeted after the
//              latest admitted target of the lane, alone on it until its terminal is matched (ReleaseLane);
//   reconciled UC_QUANTUM, UC_REFRAME, UC_DOOR_ORDER, UC_LIFT_CALL, UC_WALK with an action: outcomes reconciled from state;
//   latched    UC_DEMAND, UC_WALK without an action: input samples, each superseding the previous;
//   ordered    UC_THRUST, UC_CLAIM, UC_RELEASE (toy and test): in order, never coalesced.
// A kind the queue does not know is refused before submission. Every request carries the session epoch it was made under
// (and a placement token for the identity ledger's steps): one of another epoch, or whose token no longer holds its
// placement, is dropped before any ABI call and counted. Every first UC_ACCEPTED is added to the audit set (keyed by lane
// and request id), which the subsystem compares with the library's own first-admission count (uc_admitted_counts).
#pragma once
#include "CoreMinimal.h"
#include "Sim/UCSimSession.h"

enum class EUCLaneClass : uint8
{
    Exclusive,
    Reconciled,
    Latched,
    Ordered,
    Unknown,
};

namespace UCSim
{
/** The class of a command by its header's kind (and UC_WALK's action). */
UNREALCITIZEN_API EUCLaneClass LaneClassOf(const UcCommand& Command);
UNREALCITIZEN_API const TCHAR* LaneClassName(EUCLaneClass Class);
/** Game-side dispositions beside the ABI's (UCSim::HistoryFull and OutcomeUnknown are 0x100 and 0x101). */
constexpr uint32 StaleSession = 0x102;
constexpr uint32 StalePlacement = 0x103;
constexpr uint32 LaneClosed = 0x104;
constexpr uint32 UnknownKind = 0x105;
constexpr uint32 NoSession = 0x106;
} // namespace UCSim

/** One submitted request as the queue records it (WP-F9 §5): lane, request, kind, producer, session epoch. */
struct FUCQueueRecord
{
    uint64 Lane = 0, Request = 0, Epoch = 0, Placement = 0, TargetTick = 0;
    uint32 Kind = 0, Disposition = 0;
    FName Producer;
};

class UNREALCITIZEN_API FUCLaneQueue
{
public:
    uint64 SessionEpoch() const { return Epoch; }
    bool IsClosed(uint64 Lane) const;
    /** The latest admitted target tick on Lane (0: none). */
    uint64 LatestTarget(uint64 Lane) const;
    /** The audit (WP-F9 §5): first UC_ACCEPTED admissions since Bind, one per (lane, request). */
    int64 AcceptedCount() const { return AcceptedFirst; }
    int32 StaleSessionDrops() const { return StaleSessionDropCount; }
    int32 StalePlacementDrops() const { return StalePlacementDropCount; }
    int32 FailPendingDrops() const { return FailPendingDropCount; }
    int32 UnknownKinds() const { return UnknownKindCount; }
    TConstArrayView<FUCQueueRecord> Records() const { return Log; }

private:
    // The queue's owner (the sim subsystem) binds it and submits, the identity ledger submits its placements' steps, the
    // tests reach the rest through UCSimTestAccess.h. Everybody else reads it.
    friend class UUCSimSubsystem;
    friend class FUCShipIdentity;
    friend struct FUCSimTestAccess;
    /** The session submissions go to and the epoch it was opened under (null: none open; every submit is dropped). */
    void Bind(FUCSimSession* InSession, uint64 InEpoch);
    void Unbind() { Bind(nullptr, Epoch); }
    /** The next admissible target tick (the subsystem's NextTargetTick). */
    TFunction<uint64()> NextTarget;
    /** Resolves a placement token for its lane (the identity ledger): false drops the request (UCSIM_STALE_PLACEMENT). */
    TFunction<bool(uint64 Token, uint64 Lane)> ResolvePlacement;
    /** Review r5 #1, #6: the owner's failure is pending (applied once the stack unwinds): nothing more is submitted. */
    TFunction<bool()> FailurePending;

    /** Submit one command made under session epoch InEpoch. Sequence and request ids are the queue's own per lane (an
     *  exclusive request resubmitted after UC_LATE or UC_FULL keeps its ids: pass bKeepIds). Returns the call's code
     *  (UC_OK with Out the admission; a game-side drop code otherwise, Out zeroed). */
    uint32 Submit(UcCommand& Command, uint64 InEpoch, FName Producer, UcAdmission& Out, uint64 Placement = 0, bool bKeepIds = false,
                  bool bToyOrdered = false);
    /** Submit in array order (the frame batch): stops at the first call that is not UC_OK (UC_BUSY keeps the rest for the
     *  caller), retargeting a late command at most twice. Returns how many have their admission in Out. The batch is N1's
     *  toy content and driver (tests and -UCSimToy only): its creates are ordered test commands, not identity requests
     *  (they close no lane; N1's tests command their bodies right after creating them). */
    int32 SubmitOrdered(TArray<UcCommand>& Commands, uint64 InEpoch, FName Producer, TArray<UcAdmission>& Out, uint32& OutCode, int32& OutRetargeted);
    /** An exclusive request's terminal was matched: its lane opens again. */
    void ReleaseLane(uint64 Lane);
    /** A terminal receipt seen in a publication (or recovered): the lane it closed opens again when it is the closing
     *  request's. */
    void OnReceipt(uint64 Lane, uint64 Request);
    /** Tests: the next N submissions on Lane are answered Code without calling the library (a full host queue or lane
     *  table, a sealed target). */
    void InjectDisposition(uint64 Lane, uint32 Code, int32 N);
    /** Tests: the next exclusive submission's target is set to the sealed tick just before the call (UC_LATE). */
    void InjectSealedTarget() { bSealNext = true; }
    /** Tests: the next N submit calls return UC_BUSY (a step holds the session), admitting nothing. */
    void InjectBusy(int32 N) { InjectCall(UC_BUSY, N); }
    /** Tests: the next N submit calls return Code without calling the library (UC_POISONED: a terminal host). */
    void InjectCall(uint32 Code, int32 N)
    {
        CallInjected = Code;
        BusyInjected = FMath::Max(0, N);
    }
    /** A submit call returned a terminal code (anything but UC_OK and UC_BUSY): the owner fails the session closed. */
    TFunction<void(uint32 Code)> OnTerminal;
    /** Tests: a command of the test transport admitted outside the lane rules (an older demand for a later tick). */
    uint32 SubmitRaw(UcCommand& Command, UcAdmission& Out);

    struct FLane
    {
        uint64 Seq = 0, LatestTarget = 0;
        /** The lane's highest request id the library accepted (the queue numbers each lane's requests increasingly):
         *  an acceptance at or below it is a retry's (an exact retry after a dropped acknowledgement), not counted. */
        uint64 HighestAccepted = 0;
        bool bClosed = false;
        uint64 ClosedBy = 0;
    };
    bool Admit(UcCommand& Command, uint64 InEpoch, uint64 Placement, FName Producer, uint32& OutCode);
    void Note(const UcCommand& Command, const UcAdmission& A, FName Producer, uint64 Placement);
    FUCSimSession* Bound = nullptr;
    uint64 Epoch = 0;
    TMap<uint64, FLane> Lanes;
    /** First acceptances since Bind (a counter: holistic review F9-3; a per-request set grew for the session's life). */
    int64 AcceptedFirst = 0;
    TArray<FUCQueueRecord> Log;
    int32 StaleSessionDropCount = 0, StalePlacementDropCount = 0, UnknownKindCount = 0;
    struct FInjected
    {
        uint32 Code = 0;
        int32 N = 0;
    };
    TMap<uint64, FInjected> Injected;
    bool bSealNext = false;
    int32 BusyInjected = 0;
    int32 FailPendingDropCount = 0;
    uint32 CallInjected = UC_BUSY;
    /** One submit call to the library (tests' injected codes first); a terminal code is reported to OnTerminal. */
    uint32 Call(const UcCommand& Command, TArray<UcAdmission>& Out);
};
