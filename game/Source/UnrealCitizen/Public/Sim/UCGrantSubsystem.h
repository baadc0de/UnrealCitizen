// WP-N5b: the game instance's arbiter for exclusive actions (SCGrants.h), served by ucsim's shared test registrar
// (docs/work-packages/WP-N5-fenced-grants.md, "N5a registrar contract"). One process registrar is shared by every game
// instance of the process (each PIE client is one), created on the first need and kept until the module shuts down. Each
// game instance has one live session, the sim subsystem's, attached to it as its persistent actor (1 + its PIE instance);
// this arbiter submits and reads through it, and releases what the actor holds before it closes. Requests are submitted
// in order (a busy or full registrar keeps the rest for the next frame); outcomes are read at the world's latch
// (TG_PrePhysics, ahead of the seats, doors and lifts that act on them) and handed to their callbacks.
//   Held leases are renewed when half their TTL is left (UC_RENEW; provisional, docs/04 section 4); a denied renewal or a
//   lease seen held by someone else is lost (the holder's OnLost).
//   Walking samples: the local first person's frame-local X (mm) at 20 Hz while walking, fenced on its pose epoch; a
//   sample queued under an older epoch is dropped before submission, one in flight is denied by the registrar.
//   Doors: every door of the world's vehicles is read at 10 Hz; an epoch another actor produced is presented
//   (ASCVehicle::ApplyGrantedDoorState; a loading platform as one door).
//   Review r6: no callback of outside code (a completion, a loss notice) runs inside this arbiter's operations (its latch,
//   pump, close, a release, the teardown's releases) or the instance's: each is queued with the session it is owed by and
//   delivered at the instance's one delivery point (UUCSimSubsystem::DeliverPending), where an answer owed by a session
//   that has closed or is failing since is delivered as unknown (bUnknown, with the receipt of a decision that was made),
//   never as a success, exactly once.
// RPC: /grants/* (UCGrantRpc.cpp, WP-H1). Tests: the drop-acknowledgement and old-epoch injections below.
#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Dom/JsonObject.h"
#include "SCGrants.h"
#include "Sim/UCSimSession.h"
#include "UCGrantSubsystem.generated.h"

class ASCVehicle;

/** One request as this game instance submitted it, with its admission and its terminal outcome. */
struct FUCGrantRecord
{
    enum class EPurpose : uint8 { Request, Write, Renew, Pose, Probe };
    uint64 Id = 0;
    FSCGrantKey Key;
    uint32 Kind = 0;      // UC_SEAT .. UC_POSE
    uint64 Resource = 0;  // the resource id (the actor for UC_POSE)
    uint32 Operation = 0; // UC_CLAIM, UC_RELEASE, UC_USE, UC_RENEW
    uint64 Epoch = 0;
    int64 Value = 0;
    EPurpose Purpose = EPurpose::Request;
    /** A write's three requests share a group; its Done waits for the last. */
    int32 Group = 0;
    UcGrantAdmission Admission{};
    bool bAdmitted = false;
    /** Counted in the audit (its first UC_ACCEPTED return). */
    bool bAudited = false;
    uint32 Terminal = 0; // UC_GRANTED / UC_DENIED once read
    int32 Terminals = 0; // times a terminal was handed out (exactly one)
    UcGrantView View{};
    uint64 SubmitCycles = 0;
    double LatencyMs = 0; // first submit to the terminal read
    int32 Submits = 0;
    bool bDropAck = false;
    /** Nobody waits for it any more (ISCArbiter::Abandon): no callback; a claim it grants is released at once. */
    bool bAbandoned = false;
    /** WP-F9 §5: the strict write path's producer, and whether its value was derived from presentation (tests only). */
    FName Producer;
    bool bPresentedValue = false;
    int32 Retries = 0;
    FSCGrantDone Done;
    FSCGrantLost OnLost;
    /** Review r8 #2: a deferred release's cancellation handle (0: none): its answer is delivered, and abandoned, under it. */
    uint64 Handle = 0;
    uint64 AnswerId() const { return Handle ? Handle : Id; }
};

UCLASS()
class UNREALCITIZEN_API UUCGrantSubsystem : public UGameInstanceSubsystem, public ISCArbiter
{
    GENERATED_BODY()
public:
    static UUCGrantSubsystem* Get(const UObject* WorldContext);
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;

    // ISCArbiter
    bool IsShared() const override { return true; }
    uint64 Actor() const override { return ActorId; }
    uint64 Claim(const FSCGrantKey& Key, FSCGrantDone Done, FSCGrantLost OnLost = {}) override;
    uint64 Release(const FSCGrantKey& Key, FSCGrantDone Done = {}) override;
    uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) override;
    uint64 WriteAt(const FSCGrantKey& Key, int64 Value, uint64 ExpectedEpoch, FSCGrantDone Done) override;
    uint64 WriteValueAt(const FSCGrantKey& Key, const FSCGrantValue& Value, uint64 ExpectedEpoch, FSCGrantDone Done) override;
    uint64 UseValue(const FSCGrantKey& Key, const FSCGrantValue& Value, FSCGrantDone Done = {}) override;
    uint64 RenewNow(const FSCGrantKey& Key) override;
    uint64 Use(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done = {}) override;
    bool Verify(const FSCGrantKey& Key) const override;
    void Abandon(uint64 Request) override;
    FSCGrantReleaser Releaser() override;
    bool Holds(const FSCGrantKey& Key) const override { return Held.Contains(Key); }
    /** Review r2 finding 2: a ship seat, lift or door under Handle is held, or a request for one (a claim, a release, a
     *  write, a deferred release) is still undecided. The ship's teardown waits until none is. */
    bool HasShipGrants(uint64 Handle, TConstArrayView<UcShipResource> Rows = {}) const;
    /** Review r5 #3: a new claim, write or use of a ship resource is taken only while the handle's placement is live (not
     *  leaving, destroying or retiring); without a placement of this session under it, the registrar decides. */
    bool ShipHandleOpen(uint64 Handle) const;
    bool IsPending(const FSCGrantKey& Key) const override;
    bool Read(const FSCGrantKey& Key, FSCGrantView& Out) const override;
    void RegisterSeats(TConstArrayView<FSCGrantSeat> Seats) override;
    /** Review r6 #12: the bound session's epoch (0: unbound). */
    uint64 SessionGeneration() const override { return Session ? SessionEpoch : 0; }

    bool IsOpen() const { return Session != nullptr; }
    /** Review r6 #10: a failure is pending (no decision will come for this session's requests). */
    bool IsFailing() const { return FailurePending(); }
    /** A terminal this arbiter met itself, not applied yet. */
    bool HasDeferredFail() const { return DeferredFailCode != 0; }
    const FUCSimSession* GetSession() const { return Session; } // review r10 #1: a read-only view
    /** WP-F9 §4.3: the session is strict (a bundle's): ship kinds, no UC_SEAT/UC_LIFT/UC_POSE, no presentation write-back. */
    bool IsStrict() const { return Session && bStrict; }
    /** WP-F9 §5: first UC_ACCEPTED returns of this attachment, one per request (a counter: holistic review F9-3). */
    int64 AuditCount() const { return AuditAccepted; }
    /** The process registrar's token (0: none) and the number of game instances attached to it. */
    static uint64 RegistrarToken();
    static int32 RegistrarUsers();
    /** Sessions this subsystem opens per game instance (1 when grants run, else 0): the N1b tests count them. */
    static int32 SessionsPerGameInstance();
    uint64 PoseEpoch() const { return MyPoseEpoch; }
    uint64 RegistrarTick() const { return LastTick; }

    /** A request by kind and resource with explicit operation and epoch (tests, RPC). Returns its id (0: not queued). */
    uint64 Submit(ESCGrantKind Kind, uint64 Resource, uint32 Operation, uint64 Epoch, int64 Value, FSCGrantDone Done = {});
    /** The last request id this actor submitted, and its value writes (set, use) with a later id (not pose samples). */
    uint64 LastRequestId() const;
    int32 CountWritesAfter(uint64 Id, bool bGrantedOnly = false) const;
    /** Requests queued or in flight (tests wait for none before asserting totals). */
    int32 Outstanding() const { return Queue.Num() + InFlight.Num(); }
    /** Terminals handed out for request Id (exactly one once decided), while its record is kept (RecordHistory). */
    int32 TerminalsOf(uint64 Id) const
    {
        const FUCGrantRecord* R = FindRecord(Id);
        return R ? R->Terminals : 0;
    }
    /** The session failed to open while grants are configured: every exclusive action is refused (fail closed). */
    bool HasFailed() const { return bOpenFailed; }
    /** Tests (review r6 #15): loss callbacks run for Key (each holder's OnLost call, counted where it is called). */
    int32 LossesDelivered(const FSCGrantKey& Key) const { return LossCalls.FindRef(Key); }
    /** Releases deferred (the registrar was busy), waiting for a later latch. */
    int32 DeferredReleaseCount() const { return DeferredReleases.Num(); }
    const FUCGrantRecord* FindRecord(uint64 Id) const;
    TSharedRef<FJsonObject> StateJson() const;
    /** Review r5 #13: the registrar's view of a resource, read as every grant read is (busy retried; a terminal code fails the
     *  session at the next latch); OutCode is the read's: anything but UC_OK is no view. */
    TSharedRef<FJsonObject> ViewJson(ESCGrantKind Kind, uint64 Resource, uint32& OutCode) const;

    struct FCounts
    {
        int32 Submitted = 0, Admitted = 0, Granted = 0, Denied = 0, DuplicateTerminals = 0, Busy = 0, Full = 0, Invalid = 0;
        int32 DroppedAcks = 0, RetriedSame = 0, RetriedDiffer = 0, Renewals = 0, RenewDenied = 0, Lost = 0;
        /** Review r9 #18: refused by the admission gate (no registrar terminal; not counted as denied). */
        int32 RefusedLocally = 0;
        int32 PoseSamples = 0, PoseGranted = 0, StaleSamplesDropped = 0, StaleSamplesDenied = 0, RemoteDoors = 0, SeatsRegistered = 0;
        int32 Superseded = 0, Abandoned = 0, Unknown = 0, ReleaseRetries = 0, RemoteLifts = 0, OpenFailures = 0;
        int32 RegistrarReleases = 0, ReleasesNotHeld = 0, SessionFailures = 0, DeferredReleases = 0, DeferredAbandoned = 0;
    };
    const FCounts& Counts() const { return Count; }

    int32 PendingDeliveries() const { return Deliveries.Num(); }

private:
    // The one owner of this arbiter's order (its latch, sample, delivery and close) is the sim subsystem. Everybody else has the
    // ISCArbiter calls, a raw request (Submit) and the queries above; the tests reach the hooks through UCSimTestAccess.h.
    friend class UUCSimSubsystem;
    friend struct FUCGrantRouteEntry; // /grants/drop_ack, defined only in UCGrantRpc.cpp
    friend struct FUCSimTestAccess;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    /** The producers of admitted writes whose value was derived from presentation, since the last call (the audit's). */
    TArray<FName> TakePresentedProducers() { return MoveTemp(PresentedProducers); }
    /** WP-F9 §3.5 teardown step 3, for grants no runtime of the ship lets go itself (the seat runtime and the vehicle's
     *  lifts release theirs through their own paths first): every ship seat, lift and door still held under incarnation
     *  handle Handle is released, and its holder told (its loss callback, as for a lease lost). Review r5 #3: also what the
     *  registrar shows this actor holding under the ship's Rows without the cache knowing (a raw claim, /grants/submit), released
     *  under the registrar's fence. Returns how many went. */
    int32 ReleaseShipHandle(uint64 Handle, TConstArrayView<UcShipResource> Rows = {});
    /** A terminal failure met inside a ledger operation, applied by the sim subsystem once it has returned (review r3 #1). */
    void ApplyDeferredFail();
    /** The two tick hooks (via UCSimGame): resolve outcomes, renew, watch doors / submit pose samples, pump the queue. */
    void Latch(UWorld& World);
    void Sample(UWorld& World);
    /** Review r6: the queued answers, delivered at the instance's delivery point: the next one's place in the instance's one
     *  order (MAX_uint64: none), and delivering it (false: none). */
    uint64 NextDeliveryOrder() const { return Deliveries.IsEmpty() ? MAX_uint64 : Deliveries[0].Seq; }
    bool DeliverOne();
    uint64 QueuePoseSample(uint64 Epoch, int64 XMm);
    /** Tests (a negative control): the legacy pose producer forced on in a strict session. */
    void ForcePoseInStrict(bool bOn) { bForcePoseInStrict = bOn; }
    /** Tests: the next N admissions are treated as lost (the acknowledgement is dropped) and the same command is retried. */
    void DropNextAcks(int32 N) { DropAcks = FMath::Max(0, N); }
    /** Tests: pose samples off / on (default on). */
    void SetPoseSamples(bool bOn) { bPoseSamples = bOn; }
    /** Tests: the latch reads no outcome while paused (a stalled game thread: decisions wait in the registrar). */
    void PauseLatch(bool bPause) { bLatchPaused = bPause; }
    /** Tests: the 10 Hz watch of doors and lifts paused (this client's presentation goes stale). */
    void PauseWatch(bool bPause) { bWatchPaused = bPause; }
    /** Tests: the next grant reads report Rc (a terminal session error: the session fails closed at the next latch). */
    void InjectReadFailure(uint32 Rc) { PendingFailure = Rc; }
    /** Tests (review r5 #13): the next diagnostic view (/grants/view) reads Rc instead of the registrar. */
    void InjectViewCode(uint32 Rc) { InjectedViewCode = Rc; }
    /** Tests (review r10 #9): the next Count registrar reads (every ReadView) return Rc instead of reading. */
    void InjectReadViewCodeForTests(uint32 Rc, int32 N = 1) { InjectedReadViewCode = Rc; InjectedReadViews = N; }
    /** Tests: the outcome read after the next N successful ones in a latch's scan fails with UC_POISONED (-1: none). */
    void FailReadAfter(int32 N) { FailReadsAfter = N; }
    /** Tests: the next grant sessions fail to open (the fail-closed path: SCGrants::Denying). */
    static void FailNextOpens(int32 N);
    /** Tests: hold the queue (nothing is submitted while held), and queue one walking sample at an explicit pose epoch. */
    void HoldQueue(bool bHold) { bHoldQueue = bHold; if (!bHold) Pump(); }
    /** Tests: the next N registrar reads of uncached releases report UC_BUSY (the release is deferred). */
    void BusyNextReleaseReads(int32 N) { BusyReleaseReads = FMath::Max(0, N); }
    /** Tests (review r6 #6): the next N registrar reads of a ship's rows in the teardown's wait report UC_BUSY. */
    void BusyNextShipReads(int32 N) { BusyShipReads = FMath::Max(0, N); }
    /** Tests (review r7 #11): the next registrar read of a ship's rows in the teardown's wait is terminal (UC_POISONED). */
    void TerminalNextShipRead() { bTerminalShipRead = true; }
    /** Tests (review r7 #15): a completed record drops out of the history (as one evicted past its bound). */
    void ForgetRecordForTests(uint64 Id) { Done.RemoveAll([Id](const FUCGrantRecord& R) { return R.Id == Id; }); }
    /** Tests (review r9 #13): this actor's hold of Key is lost now, as when its lease expired or another actor took it. */
    void LoseHoldForTests(const FSCGrantKey& Key);
    /** Tests: the next N grant submissions return Code without calling the library (UC_POISONED: a terminal registrar). */
    void InjectSubmitCode(uint32 Code, int32 N)
    {
        SubmitCodeInjected = Code;
        SubmitCodeCount = FMath::Max(0, N);
    }
    /** Tests: deferred releases are not serviced while held (they wait past a later claim of the same key). */
    void HoldDeferredReleases(bool bHold) { bHoldDeferred = bHold; }
    /** Tests: forget the cached hold of Key, as when the cache dropped the entry (its release then reads the registrar). */
    void ForgetHeld(const FSCGrantKey& Key) { Held.Remove(Key); }
    /** The sim subsystem's session events: bind to the one session, and answer what is undecided before it closes. */
    void Bind(class UUCSimSubsystem& Sim);
    void Unbind(class UUCSimSubsystem& Sim);
    void Close();
    uint64 Enqueue(FUCGrantRecord&& R);
    /** Review r5 #3, r6 #8: a new claim, use or set of a ship resource whose placement is not live (checked at the enqueue and
     *  again before the request's first admission). */
    bool RefusesShipWork(const FUCGrantRecord& R) const;
    void Pump();
    /** Every decision's delivery (review r5 #1): ReadEpoch is the session it was read under; a decision of a session that is
     *  no longer the bound one is answered unknown, once, and never installs a hold. */
    void Resolve(FUCGrantRecord& R, const UcGrantView& View, uint64 ReadEpoch);
    /** The bound session is still the one of epoch Epoch. */
    bool Current(uint64 Epoch) const { return Session && SessionEpoch == Epoch; }
    /** Nothing more is submitted: the arbiter's own deferred failure, or the instance's (review r5 #1, #6). */
    bool FailurePending() const;
    /** Close's first half, with the session still bound: every lease this actor holds, or a claim in flight still gives it, is
     *  released and the registrar's decision waited for (at most CloseReleaseSeconds). */
    void ReleaseBeforeClose();
    static constexpr double CloseReleaseSeconds = 0.5;
    /** Answer what is left of a session's work (undecided callers unknown, holders told), once; Close's second half. */
    void Drain(bool bWasBound);
    void Renew();
    void WatchDoors(UWorld& World);
    void SamplePose(UWorld& World);
    uint64 ObservedEpoch(const FSCGrantKey& Key) const;
    /** Review r10 #9: the resource's epoch from a read that succeeded; false when the read did not (no fence is guessed). */
    bool ObserveEpoch(const FSCGrantKey& Key, uint64& Out) const;
    /** Review r10: an answer of this instance that the registrar never saw (not held, dropped unsent). */
    static FSCGrantOutcome LocalRefusal();
    /** One grant read (UC_BUSY retried); a terminal code is kept to fail the session at the next latch. */
    uint32 ReadView(uint32 Kind, uint64 Resource, uint64 Request, UcGrantView& V) const;
    /** A terminal session error, met inside any operation: recorded (NoteTerminal: nothing more is submitted) and applied
     *  at the delivery point (FailSessionNow), never here (review r6). */
    void FailSession(uint32 Rc, const TCHAR* Where);
    /** Review r6 #5: a terminal code observed by any read (a scan, a view, a release's read): the stop is published to the
     *  instance at once (its lane queue and actor work see it; nothing more is submitted), applied at the delivery point. */
    void NoteTerminal(uint32 Rc, const TCHAR* Where) const;
    /** The terminal failure applied (the delivery point only): the session closes (every undecided caller answered unknown
     *  once, every holder told) and the instance fails closed (the denying arbiter). */
    void FailSessionNow(uint32 Rc, const TCHAR* Where);
    /** One queued answer (review r6): a completion (Done, with its outcome and the request it answers: a request id, a
     *  deferred release's handle, or an answer handle) or a loss notice (Lost, for Key). A granted claim's hold is installed
     *  at the decision without its loss callback; the callback is installed when the grant is delivered (bClaimGrant). */
    struct FDelivery
    {
        uint64 Seq = 0, Epoch = 0, Request = 0, HoldEpoch = 0;
        FSCGrantKey Key;
        bool bLoss = false, bClaimGrant = false, bAbandoned = false;
        /** Review r7 #3: presentation of another actor's door or lift state (Apply), only while its session is current. */
        bool bPresentation = false;
        TFunction<void()> Apply;
        FSCGrantOutcome Outcome;
        FSCGrantDone Done;
        FSCGrantLost Lost;
    };
    void Post(FDelivery&& D);
    void PostDone(FSCGrantDone&& InDone, const FSCGrantOutcome& O, uint64 Request);
    void PostLost(const FSCGrantKey& Key, FSCGrantLost&& InLost);
    /** An answer given at once (Done may be empty): queued; returns its handle. */
    uint64 PostAnswer(FSCGrantDone&& InDone, const FSCGrantOutcome& O);
    /** A request answered at once, under its caller's handle when it has one (review r8 #2). */
    uint64 Answer(FUCGrantRecord& R, const FSCGrantOutcome& O);
    TArray<FDelivery> Deliveries;
    static constexpr uint64 AnswerHandleBit = 1ull << 62;
    uint64 NextAnswerHandle = 0;
    /** Queued, not yet submitted uses of Key (after its lease was lost): dropped, their callers answered not granted. */
    int32 DropQueuedUses(const FSCGrantKey& Key);
    /** Release Key, bound to one occupancy: Fence, the epoch it was granted at (0: the one held now, else the last this
     *  actor was granted; MAX_uint64: none). A hold under any other epoch (a later claim of the same key) is never released.
     *  Handle: the cancellation handle a deferred release keeps through its retries (0: none yet). */
    uint64 ReleaseBound(const FSCGrantKey& Key, uint64 Fence, uint64 Handle, FSCGrantDone InDone);

    /** The instance's one session (owned by UUCSimSubsystem), while it is open and bound. */
    FUCSimSession* Session = nullptr;
    bool bStrict = false, bForcePoseInStrict = false;
    uint64 SessionEpoch = 0;
    int64 AuditAccepted = 0;
    TArray<FName> PresentedProducers;
    mutable uint32 DeferredFailCode = 0;
    mutable FString DeferredFailWhere;
    uint64 ActorId = 0;

    uint64 MyPoseEpoch = 1;
    uint64 LastTick = 0;
    int32 NextGroup = 0;
    TArray<FUCGrantRecord> Queue;    // not admitted yet, in submission order
    TArray<FUCGrantRecord> InFlight; // admitted, no terminal read yet
    TArray<FUCGrantRecord> Done;     // the last resolved ones (bounded), for tests and RPC
    struct FHeld
    {
        uint64 Epoch = 0, Expires = 0;
        bool bRenewing = false;
        FSCGrantLost OnLost;
    };
    TMap<FSCGrantKey, FHeld> Held;
    TSet<FSCGrantKey> Releasing;
    uint64 FrameCount = 0;
    uint64 LastPoseTick = 0;
    double LastHeldCheck = 0;
    int32 DropAcks = 0;
    bool bPoseSamples = true;
    bool bHoldQueue = false;
    bool bLatchPaused = false;
    bool bWatchPaused = false;
    mutable uint32 PendingFailure = 0;
    mutable uint32 InjectedViewCode = 0;
    mutable uint32 InjectedReadViewCode = 0;
    mutable int32 InjectedReadViews = 0;
    int32 FailReadsAfter = -1;
    // Uncached releases that found the registrar busy: each bound to the occupancy it was asked for (its fence) and
    // carrying a handle (DeferredHandleBit set) that Abandon accepts through its retries and once it is submitted.
    struct FDeferredRelease
    {
        FSCGrantKey Key;
        uint64 Fence = 0, Handle = 0;
        FSCGrantDone Done;
    };
    static constexpr uint64 DeferredHandleBit = 1ull << 63;
    TArray<FDeferredRelease> DeferredReleases;
    TMap<FSCGrantKey, uint64> LastGranted;  // the epoch of the last claim granted to this actor, per key
    uint64 NextDeferredHandle = 0;
    int32 BusyReleaseReads = 0;
    mutable int32 BusyShipReads = 0;
    mutable bool bTerminalShipRead = false;
    TMap<FSCGrantKey, int32> LossCalls;
    uint32 SubmitCodeInjected = 0;
    int32 SubmitCodeCount = 0;
    bool bHoldDeferred = false;
    bool bOpenFailed = false;
    FCounts Count;
};
