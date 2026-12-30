// WP-N1b: one ucsim session per game instance (each PIE client owns its own; docs/04-persistent-universe.md section 3,
// "Lifetime"). The session's Rust scheduler owns the ticks; this subsystem only makes bounded calls on the game thread:
//   Latch   (SCSimTickHooks, TG_PrePhysics, ahead of vehicles, seats, lifts and characters): copy every publication since
//           the cursor into reusable buffers, check each for a torn view, resolve the receipts of this game's requests,
//           refresh the view model once per publication, drain the loopback sender's samples.
//   Sample  (TG_PostPhysics): sample the local pawn's frame-relative pose, submit the frame's commands (the test input
//           driver's thrust).
// Every game-thread cost of the bridge is timed (the Scheduling gate's bridge time). The debug actor shows the toy bodies
// from the latched publications, interpolated at display time. RPC: /sim/* (UCSimRpc.cpp, WP-H1).
// WP-F9 PR 1 (§2): the game instance's one live session, bound to the process registrar for its actor (1 + PIE instance)
// unless -UCNoGrants (then unbound). At game-instance start it is a legacy session on the built-in content; a scenario
// whose record has a bundle replaces it, off the game thread, by a strict session on the bundle (-UCSessionMode=Legacy, a
// test fixture, keeps the legacy one). Every open gets a process-wide session epoch; every command goes in through the
// lane queue (FUCLaneQueue) under that epoch; placed ships get their identity from the ledger (FUCShipIdentity). N1's
// toy content and Scheduling driver run only under -UCSimToy and in their tests.
// Review r6: callbacks to outside code and lifecycle broadcasts (OnSessionFailed, OnOpenRefused, OnPublication; the
// arbiter's completions and loss notices) never run inside a lifecycle operation of this instance (its latch or close, the
// arbiter's latch or close, the ledger's operations): each is queued with the session it belongs to and delivered at one
// point, DeliverPending (the tick, after both latches, with nothing on the stack). A failure raised inside an operation is
// applied there, before the next answer; any other lifecycle request inside one is refused.
#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Sim/UCCanon.h"
#include "Sim/UCLaneQueue.h"
#include "Sim/UCShipRows.h"
#include "Sim/UCShipIdentity.h"
#include "Sim/UCSimInterp.h"
#include "Sim/UCSimRequests.h"
#include "Sim/UCSimSession.h"
#include "UCSimSubsystem.generated.h"

class AUCSimDebugActor;

USTRUCT(BlueprintType)
struct FUCSimBodyView
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") int64 Entity = 0;
    /** Frame-local position along X (mm) and velocity (mm/s) on the root frame. */
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") int64 XMm = 0;
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") int64 VxMmS = 0;
    /** The seat body's occupant (0: vacant). */
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") int64 SeatOwner = 0;
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") int64 SampleTick = 0;
};

/** The latest latched publication as UI reads it (refreshed once per publication). */
USTRUCT(BlueprintType)
struct FUCSimView
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") int64 Tick = 0;
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") int64 Serial = 0;
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") FString StateHash;
    UPROPERTY(BlueprintReadOnly, Category = "UCSim") TArray<FUCSimBodyView> Bodies;
    /** Review r7 #6: the session epoch the publication belongs to. */
    uint64 SessionEpoch = 0;
    /** WP-F5 §2.6: every published frame (a spinning body's orientation at the publication's tick among them). */
    TArray<UcFrame> Frames;
    /** WP-F6 §8.1: every ship's quantum drive. */
    TArray<UcQuantum> Quantums;
};

/** Review r7 #6: the publication's subscribers, delivered one by one with their session checked before each (a subscriber
 *  that restarts the session stops the rest of that publication's delivery). */
class FUCPublicationSubscribers
{
public:
    FUCPublicationSubscribers() = default;
    UE_NONCOPYABLE(FUCPublicationSubscribers);
    using FCallable = TFunction<void(const FUCSimView&)>;
    FDelegateHandle AddLambda(FCallable F)
    {
        const FDelegateHandle H(FDelegateHandle::GenerateNewHandle);
        Subscribers.Emplace(H, MakeShared<FCallable>(MoveTemp(F)));
        return H;
    }
    void Remove(FDelegateHandle H) { Subscribers.RemoveAll([H](const TPair<FDelegateHandle, TSharedRef<FCallable>>& S) { return S.Key == H; }); }
    bool IsBound() const { return !Subscribers.IsEmpty(); }

private:
    friend class UUCSimSubsystem; // the one that delivers to them
    /** Review r8 #12 (I3): each registered callable held by a shared reference: the delivery invokes it (its mutable state
     *  kept between calls) through a reference that outlives its own removal from the list. */
    TArray<TPair<FDelegateHandle, TSharedRef<FCallable>>> Subscribers;
};

/** A bounded series and its percentiles. */
struct FUCSimSeries
{
    TArray<double> Values;
    void Add(double V) { if (Values.Num() < 2000000) Values.Add(V); }
    TSharedRef<FJsonObject> Summary() const;
};

UCLASS()
class UNREALCITIZEN_API UUCSimSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    static UUCSimSubsystem* Get(const UObject* WorldContext);
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;

    bool HasSession() const { return Session.IsValid(); }
    /** Review r10 #1: a read-only view of the session (its content, clock and mode); only the lifecycle mutates it. */
    const FUCSimSession* GetSession() const { return Session.Get(); }
    /** The session's publication epoch (unique in the process), from its first publication. */
    uint64 Epoch() const { return LastCursor.epoch; }
    const UcCursor& Cursor() const { return LastCursor; }
    const FUCSimView& View() const { return LatestView; }
    TConstArrayView<FUCSimSample> History() const { return Samples; }
    uint32 TerminalError() const { return Terminal; }
    int32 TornViews() const { return Torn; }
    int32 Resyncs() const { return ResyncCount; }
    int64 PublicationsRead() const { return PublicationCount; }

    /** Admit one toy command now (sequence and request from this game's per-actor counters). TargetTick 0: the next
     *  tick that cannot have been sealed. Returns the call's code; OutAdmission holds the immediate receipt. */
    uint32 Submit(uint32 Kind, uint64 Entity, int64 DeltaVxMmS, uint64 TargetTick, UcAdmission& OutAdmission, uint64& OutRequest);
    const FUCSimRequest* FindRequest(uint64 Entity, uint64 Request) const { return Requests.Find(FUCSimRequests::FKey(Entity, Request)); }
    int32 RequestCount() const { return Requests.Num(); }
    /** The scheduler's deadline of Tick on the session clock (the timeline that covered it), 0 when unknown. */
    uint64 DeadlineOf(uint64 Tick) const;
    /** The session epoch (WP-F9 §2.2: process-wide, one per open, never reused): requests, waits and frame batches
     *  belong to one epoch. */
    uint64 Generation() const { return SimEpoch; }
    uint64 SessionEpoch() const { return SimEpoch; }
    /** This game instance's persistent actor (0: unbound, -UCNoGrants), stable across its sessions. */
    uint64 Actor() const { return ActorId; }
    bool IsBound() const { return Session && Session->IsBound(); }
    bool IsStrict() const { return Session && Session->IsStrict(); }
    /** The open session runs a scenario's bundle (strict when bound; unbound under -UCNoGrants). */
    bool IsBundle() const { return bBundle; }
    /** Review r10 #1: read-only views; the queue and the ledger change only through the lifecycle's guarded entries. */
    const FUCLaneQueue& Queue() const { return LaneQueue; }
    const FUCShipIdentity& Identity() const { return Ledger; }
    /** WP-F9 §2.2: the last close's status ({stop, destroy}); a poisoned registrar fails the instance closed. */
    const FUCSimClose& LastClose() const { return CloseStatus; }
    bool HasFailed() const { return bFailed; }
    const FString& FailureReason() const { return FailWhy; }
    /** Grants run (not -UCNoGrants, -UCNoSim, commandlets): sessions are bound to the process registrar. */
    static bool GrantsEnabled();
    /** WP-F9 §2.2: N1's toy content and driver (-UCSimToy, or a test). */
    static bool ToyContentEnabled();
    /** -UCSessionMode=Legacy (test fixture): scenario bundles keep the legacy session. */
    static bool LegacyFixture();
    /** WP-F9 §2.3: replace the session by one on the bundle PackFile (its digest as hex), off the game thread; false with
     *  OutError when refused at once (library too old, a digest that does not parse). */
    bool OpenBundle(const FString& PackFile, const FString& DigestHex, FString& OutError);
    bool IsOpening() const { return Opening.IsValid(); }
    /** The last bundle open's code and message (UC_OK when it was adopted). */
    uint32 LastOpenCode() const { return OpenCode; }
    const FString& LastOpenError() const { return OpenError; }
    int32 AuditFailures() const { return AuditFailureCount; }
    /** The producers the audit named for admitted writes whose value was derived from presentation (this session). */
    const TArray<FName>& AuditPresentedProducers() const { return PresentedProducerNames; }
    /** Review r5 #1, #6: a failure is pending (requested inside processing, applied when it has returned): nothing more is
     *  submitted (the lane queue, the arbiter) and no actor work runs meanwhile. */
    bool IsFailPending() const { return bFailPending; }
    /** Review r6: a lifecycle operation of this instance is on the stack (its latch or close, the arbiter's latch, sample or
     *  close, one of the ledger's operations): callbacks wait for the delivery point, nested lifecycle requests too. */
    bool InLifecycleOperation() const { return LifecycleDepth > 0 || Ledger.IsBusy(); }
    /** Review r8 (I5): the one admission predicate: the placement under Handle takes new work (claims, writes, uses) only
     *  while it is Live; a handle of no placement of this session is the registrar's to decide. Asked by the arbiter (its
     *  enqueue and a request's first admission) and, through SCGrants::RefusesNew, by every actor entry. */
    bool ShipAdmits(uint64 Handle) const;
    /** Review r9 (I1, S1): a lifecycle entry's permission. The entries (Restart, OpenBundle, EndBundle, FailSession,
     *  PlaceShipTyped, DestroyShip, Shutdown, ShutdownDrain) run only while one of their allowed callers holds this around the
     *  call itself, and only with no lifecycle operation on the stack; each then holds an operation for its whole body, so
     *  nothing it calls can enter another. The allowed callers: the RPC routes (/sim/restart, /sim/ship/create,
     *  /sim/ship/destroy), the scenario (its bundle open and its run's end: its tick, its two session handlers, world
     *  cleanup through its next tick), both subsystems' Deinitialize, the arbiter delivering its own terminal at the
     *  delivery point, and the tests at their own top level. Anything else is refused (logged, counted, an ensure outside
     *  automation), and its caller answered; FailSession is recorded as the pending failure instead (never dropped). */
    /** Review r10 #1: the key an entry is made with. Only its named owners can make one (its constructor is private): this
     *  subsystem (its Deinitialize), the scenario, the arbiter (its Deinitialize, its delivered terminal), the RPC routes
     *  (FUCSimRouteEntry, defined only in UCSimRpc.cpp) and the tests (FUCSimTestAccess). */
    class FLifecycleKey
    {
        FLifecycleKey() = default;
        friend class UUCSimSubsystem;
        friend class UUCScenarioSubsystem;
        friend class UUCGrantSubsystem;
        friend struct FUCSimRouteEntry;
        friend struct FUCSimTestAccess;
    };
    struct FLifecycleEntry
    {
        FLifecycleEntry(UUCSimSubsystem& In, FLifecycleKey, const TCHAR* InWho) : S(In), Saved(In.EntryWho)
        {
            ++S.EntryDepth;
            S.EntryWho = InWho;
        }
        ~FLifecycleEntry()
        {
            --S.EntryDepth;
            S.EntryWho = Saved;
        }
        // Review r10 #1: an entry is the call's own, neither copied nor moved (nor kept beyond the scope that made it).
        FLifecycleEntry(const FLifecycleEntry&) = delete;
        FLifecycleEntry(FLifecycleEntry&&) = delete;
        FLifecycleEntry& operator=(const FLifecycleEntry&) = delete;
        FLifecycleEntry& operator=(FLifecycleEntry&&) = delete;
        UUCSimSubsystem& S;
        const TCHAR* Saved;
    };
    /** Review r9 (S2): an answer owed to outside code (a vehicle's settled waiter), delivered at the delivery point. */
    void PostAnswer(TFunction<void()> Answer);
    /** Review r9 (S1): lifecycle entries refused since the instance started (no allowed caller, or an operation on the stack). */
    int32 LifecycleRefusals() const { return LifecycleRefusalCount; }
    bool IsShuttingDown() const { return bShuttingDown; }
    /** Tests (review r7 #8): the bundle the session runs (its pack file and digest). */
    const FString& BundlePackForTests() const { return BundleFile; }
    const FString& BundleDigestForTests() const { return BundleDigest; }

    /** WP-F9 §3.6: an ad hoc ship at a canonical pose (the RPC caller is an input source; the pose only from its parser,
     *  review r4 #12): UC_CREATE under a fresh id (64 random bits, never zero; a create DENIED because the id is live draws
     *  again, at most 4 draws) or RequestedId, on the identity path. Rows: the registration's (default: one seat row per
     *  Seat pose of the vehicle, pilot 0). Returns the placement token (0 with OutError). When Actor is set, an Unreal actor
     *  presents it: after the create's matched APPLIED the prepared vehicle is spawned at Actor's transform (presentation
     *  only), its rows come from the production row builder, and the incarnation is registered and stamped on the actor; an
     *  actor that fails to load tears the placement down (§3.5). bFailActorForTests forces that failure. */
    uint64 PlaceShipTyped(const UCCanon::FCanonContent& Vehicle, const UCCanon::FCanonContent& Frame, const UCCanon::FCallerPose& Pose,
                          const TArray<UcShipResource>* Rows, uint64 RequestedId, TOptional<FTransform> Actor, bool bFailActorForTests, FString& OutError,
                          uint64& OutId);
    /** §3.1: the placement that replaced an ad hoc one whose create was DENIED for a live id (the latest redraw; 0: none).
     *  The caller tracks and destroys a ship by this token once it is set. */
    uint64 ReplacementOf(uint64 Token) const;
    /** The actor presenting a placement (null: none, or not loaded yet). */
    class ASCVehicle* PlacementActor(uint64 Token) const;
    /** The rows report of a placement's production build (empty before it ran). */
    const struct FUCShipRowsReport* PlacementRows(uint64 Token) const;
    /** WP-F9 §3.6: teardown of the placement (InEpoch, Token); false with OutError when the reference is another session
     *  epoch's or its token resolves to nothing (the route's 409), or (review r10 #6) when the teardown's first step observed a
     *  terminal error: then bOutHalted is set (the route's 503, "halted"). */
    bool DestroyShip(uint64 InEpoch, uint64 Token, FString& OutError, bool* bOutHalted = nullptr);
    DECLARE_MULTICAST_DELEGATE_OneParam(FOnSession, UUCSimSubsystem&);
    /** To listen, never to broadcast: this subsystem alone does, at its delivery point. */
    using FSessionListeners = TMulticastDelegateRegistration<void(UUCSimSubsystem&)>;
    /** After the instance failed closed (a broken invariant, a terminal code): the scenario fails with it (review r3 #8). */
    FSessionListeners& OnSessionFailed() { return SessionFailed; }
    /** Review r4 #2: a bundle open was refused — on its arrival (a missing or incompatible pack), or at once after the session
     *  it replaced had closed (a configuration failure): the instance has no session; the scenario that owns it fails. */
    FSessionListeners& OnOpenRefused() { return OpenRefused; }
    /** Review r4 #1: the scenario that owns the bundle session has ended (failed): that session closes (its placements'
     *  actors removed, their handles retired by the detach), an open in flight is closed on arrival, and the instance
     *  returns to the legacy session on the built-in content unless it failed closed. A later restart opens the legacy
     *  session, never the ended run's bundle. Nothing without a bundle session. */
    void EndBundle(const FString& Why);
    /** Commands kept for the next frame after a busy submit. */
    int32 PendingFrameCommands() const { return FrameCommands.Num(); }
    /** Toy content creates (WP-F1) that were not admitted or did not apply; zero in a healthy session. */
    int32 ToyContentFailures() const { return ToyFailures; }
    /** How many partial submits fired (each after exactly one command). */
    int32 PartialSubmitsFired() const { return PartialFired; }
    /** Creates whose lost receipt is still being recovered (a busy lookup is asked again next frame). */
    int32 RecoveringCreates() const { return Recovering.Num(); }

    /** The Scheduling gate's input driver: one thrust sample per new target tick for body 1, submitted at the sample hook. */
    /** N1b's scheduling driver (UC_THRUST to the toy's entity each tick): only on the toy session (-UCSimToy, no bundle);
     *  cleared with every session replacement (review r3 #12). Returns whether it is on. */
    bool SetDriver(bool bOn);
    bool DriverAllowed() const { return Session && !bBundle && ToyContentEnabled(); }
    bool IsDriving() const { return bDriver; }
    /** Game-thread-only stalls (a sleep on the core ticker), Count of them, one every EverySeconds. */
    void ScheduleStalls(double Ms, int32 Count, double EverySeconds);
    void ResetMetrics();
    TSharedRef<FJsonObject> MetricsJson();
    TSharedRef<FJsonObject> StateJson();
    /** The debug actor in the current world (AtCm: its frame origin in that world; else 3 m ahead of the view). */
    void SetDebug(bool bOn, TOptional<FVector> AtCm = {}, double Scale = 1.0);
    AUCSimDebugActor* DebugActor() const { return Debug.Get(); }
    /** Destroy and recreate the session (lifetime checks in -game). */
    bool Restart();

    FUCPublicationSubscribers OnPublication;

private:
    // This subsystem owns the order of everything that changes its session, queue, ledger and arbiter. Other classes have the
    // queries above and the few entries that keep that order themselves; these are the ones that reach further.
    friend class UUCGrantSubsystem;  // the internal partner: binds to the session, unbinds at its close
    friend class FUCSimTickHook;     // the tick (UCSimGame.cpp)
    friend struct FUCSimRouteEntry;  // /sim/wait's pins (UCSimRpc.cpp)
    friend struct FUCSimTestAccess;  // the tests (UCSimTestAccess.h, not a public header)
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    /** A waiter holds the record until it has read the outcome (/sim/wait): it is not evicted meanwhile. */
    bool PinRequest(uint64 Entity, uint64 Request)
    {
        FUCSimRequest* Q = Requests.Find(FUCSimRequests::FKey(Entity, Request));
        return Q ? (++Q->Waiters, true) : false;
    }
    void UnpinRequest(uint64 Entity, uint64 Request)
    {
        if (FUCSimRequest* Q = Requests.Find(FUCSimRequests::FKey(Entity, Request))) Q->Waiters = FMath::Max(0, Q->Waiters - 1);
    }
    /** The tick a command submitted now should target, from the scheduler's own timeline (uc_schedule): its next tick, or
     *  the one after when that tick's deadline is within the guard. Never from elapsed time: a suspension discards debt. */
    uint64 NextTargetTick();
    /** A terminal error (a broken identity invariant, a terminal session code): close, open nothing (grants fail closed). */
    void FailSession(uint32 Code, const FString& Why);
    /** WP-F9 §5: the audit — the queue's and the arbiter's first-admission sets against the library's counts. */
    bool CheckAudit(FString& OutWhy);
    TSharedRef<FJsonObject> AuditJson();
    /** The library's count of this attachment's first admissions, which both compare with: false when it gives none (a legacy
     *  session on a library without the incarnation calls, a busy session). A terminal code fails the session. */
    bool ReadAudit(uint64& OutCommands, uint64& OutGrants);
    /** The fail-closed path from inside processing (the ledger, a terminal read or submit): recorded now and applied when
     *  that processing has returned (review r1 findings 1 and 5); the latch stops at once. */
    void RequestFailSession(uint32 Code, const FString& Why);
    /** One lifecycle operation on the stack while it lives (the arbiter's operations hold one; tests hold one to make a
     *  nested request). */
    struct FLifecycleScope
    {
        explicit FLifecycleScope(UUCSimSubsystem& In) : S(In) { ++S.LifecycleDepth; }
        ~FLifecycleScope() { --S.LifecycleDepth; }
        UUCSimSubsystem& S;
    };
    /** Review r6: the one delivery point (after both latches, with no operation on the stack): a pending failure first, so
     *  that no answer of a failing session is delivered as authority, then the queued answers and broadcasts of this instance
     *  and its arbiter in the order they were queued. Capped per frame. */
    void DeliverPending();
    /** The instance's one order of queued deliveries (this subsystem's and its arbiter's). */
    static uint64 NextDeliveryOrder();
    /** Review r7 #1, #2: the instance's one coordinated shutdown (the first of the two subsystems to deinitialize starts it):
     *  marked shutting down first (no open, restart or bundle open from here to the end), the session closed, then one
     *  drain of both queues in the order they were filled, to empty (what a callback queues meanwhile included). */
    void Shutdown();
    /** Deliver both queues to empty in their one order, nothing reopened (shutdown only); asserts it empties. */
    void ShutdownDrain();
    /** The two tick hooks (SCSimTickHooks), for this game instance's world: this subsystem's step and its arbiter's in their
     *  one order, then the delivery point. */
    void TickLatch(UWorld& World, float DeltaSeconds);
    void TickSample(UWorld& World, float DeltaSeconds);
    void Latch(UWorld& World, float DeltaSeconds);
    /** Review r7 #4: after both latches, outside every operation: the actors presenting proven placements (their spawn, rows
     *  and registration), so the viewer's notifications never run inside the latch. */
    void PostLatch();
    void Sample(UWorld& World, float DeltaSeconds);
    /** Tests: N1's toy content and driver on or off. */
    static void SetToyForTests(bool bOn);
    /** Tests: the next fresh ship ids drawn (§3.1) are these, in order (an id made to collide with a live one). */
    static void ForceShipIdsForTests(TArray<uint64> Ids);
    /** Tests (review r4 #2): the next bundle open is refused with Code: at once once the current session has closed (bSync,
     *  as a configuration failure would be), or on its arrival from the background. */
    static void RefuseNextOpenForTests(uint32 Code, bool bSync);
    /** Tests (review r5 #4): the next close of a background-opened session that is never adopted (cancelled, or closed on
     *  arrival) reports UC_POISONED, as when the registrar panicked while it was attached. */
    static void PoisonNextCancelledCloseForTests(bool bOn);
    /** Tests: skip the latch's reads for Seconds (a forced publication resync). */
    void SkipReadsFor(double Seconds) { SkipReadsUntil = FPlatformTime::Seconds() + Seconds; }
    /** Tests: the latch's next read returns Code instead of reading (a terminal host: UC_POISONED, UC_STOPPED). */
    void InjectReadCode(uint32 Code) { InjectedReadCode = Code; }
    /** Tests (review r10 #11): the next audit read returns Code instead of reading. */
    void InjectAuditCodeForTests(uint32 Code) { InjectedAuditCode = Code; }
    /** Tests (review r6 #11): the next legacy open fails with Code (no session created), as a refused replacement would. */
    static void FailNextLegacyOpenForTests(uint32 Code);
    /** Tests (review r7): the delivery point delivers nothing while held (what is queued waits; shutdown still settles it). */
    void HoldDeliveriesForTests(bool bHold) { bHoldDeliveries = bHold; }
    /** Tests (review r8 #1): called right after a placement's actor spawn returns, before the spawn is recorded (as a viewer
     *  that fails the spawn synchronously notifies its subscribers there). */
    TFunction<void()> DuringSpawnForTests;
    /** WP-F9 §5: compare the audit at every latch even outside automation (tests). */
    void SetAuditEveryFrame(bool bOn) { bAuditEveryFrame = bOn; }
    /** Tests: the next N frame-batch submissions behave as UC_BUSY; the request history's capacity. */
    void InjectBusySubmits(int32 N) { InjectedBusy = FMath::Max(0, N); }
    /** Tests: the next N dropped-send reads of a metrics window answer busy throughout, as if the scheduler held the
     *  session through the retries. */
    void InjectBusyStatusReads(int32 N) { InjectedStatusBusy = FMath::Max(0, N); }
    /** Tests: the next frame batch submits only its first command, then returns Code (UC_BUSY keeps the rest; another code
     *  discards it); the next N lane-receipt lookups of create recovery return UC_BUSY. */
    void InjectPartialSubmit(uint32 Code) { InjectedPartial = Code; }
    void InjectBusyLaneReceipts(int32 N) { InjectedBusyLanes = FMath::Max(0, N); }
    void SetRequestCapacity(int32 N) { Requests.SetCapacity(N); }
    FOnSession SessionFailed, OpenRefused;
    /** After a session is adopted, and before one is closed: the arbiter binds and answers its requests (review r10 #1: private,
     *  nobody else broadcasts or binds them). */
    FOnSession OnSessionOpened, OnSessionClosing;
    /** The session itself, for the internal partner. */
    FUCSimSession* MutableSession() const { return Session.Get(); }
    /** Review r4 #3, r10 #1: the viewer was asked to remove a placement's actor (its owner's hook, installed by this subsystem):
     *  the placement's teardown, which removes the actor once the ship is Gone. A placement already leaving goes on as it is. */
    void TeardownForViewer(uint64 InEpoch, uint64 Token);
    bool Open();
    /** A bundle open in flight is cancelled: closed on arrival, never adopted (its scenario failed meanwhile, review r3 #8). */
    void CancelOpen();
    /** Review r9 (S1): an entry's permission (an allowed caller's entry held, no operation on the stack); refused: logged,
     *  counted and, outside automation, an ensure. What names the entry in the log line. */
    bool EntryAllowed(const TCHAR* What);
    /** OpenBundle's body, from an entry already allowed (Restart's, OpenBundle's own). */
    bool OpenBundleNow(const FString& PackFile, const FString& DigestHex, FString& OutError);
    /** Adopt Session (opened under SimEpoch): reset what belongs to a session, bind the queue and the ledger, the toy content. */
    bool Adopted(uint32 Code, const TCHAR* What);
    void PollOpen();
    FUCSimClose Close();
    UcConfig SessionConfig(uint32& OutCode);
    void Consume(uint32 Code, double LatchNs);
    /** Track a submitted command and its admission as a request (driver samples, toy creates). */
    struct FUCSimRequest* Record(const UcCommand& Command, const UcAdmission& Admission);
    /** Resolve the creates whose receipts a baseline skipped (RecoverCreate), each frame until decided. */
    void Recover(double LatchNs);
    /** A toy create that will not apply: counted and logged. */
    void ToyFailure(uint64 Lane, const FString& Why);
    TArray<TPair<uint64, uint64>> Recovering;
    uint32 InjectedPartial = 0;
    int32 InjectedBusyLanes = 0, PartialFired = 0;
    void EndFrame();
    bool TickStalls(float);
    double Ms(uint64 Cycles) const;
    /** The session's dropped-send total (uc_status) for a metrics window's two reads, retried for a few milliseconds
     *  (the scheduler holds the session for one tick's step or the sender's copy). False when it stays busy or there is
     *  no session: the window's count is then not measured, never reported from one edge alone. */
    bool ReadDroppedTotal(uint64& Out);

    TUniquePtr<FUCSimSession> Session;
    int32 LifecycleDepth = 0;
    /** Review r9 (S1): allowed callers holding an entry (FLifecycleEntry), the innermost's name, and the refusals counted. */
    int32 EntryDepth = 0;
    const TCHAR* EntryWho = nullptr;
    int32 LifecycleRefusalCount = 0;
    uint32 InjectedAuditCode = 0;
    /** Review r6: queued lifecycle broadcasts and publications (Epoch: the session they belong to). */
    struct FSimDelivery
    {
        enum class EKind : uint8 { Failed, Refused, Publication, RemoveInstance, Call };
        uint64 Seq = 0, Epoch = 0;
        EKind Kind = EKind::Failed;
        TSharedPtr<FUCSimView> View;
        /** RemoveInstance: the viewer instance of a placement that ended (its actor removed, the viewer notified). */
        int32 Instance = 0;
        /** Call: an answer owed to outside code (a surviving vehicle's settled door order). */
        TFunction<void()> Call;
    };
    TArray<FSimDelivery> Deliveries;
    bool bDelivering = false, bHoldDeliveries = false, bShuttingDown = false, bShutdownDone = false;
    int32 PublicationsDropped = 0;
    void Post(FSimDelivery::EKind Kind);
    /** Review r7 #4: a placement's viewer instance removed at the delivery point (the viewer notifies its subscribers there). */
    void PostRemoveInstance(int32 Instance);
    /** Review r8 (I2): the one epoch-change reset, where a replacement session is adopted: every surviving vehicle settles
     *  what it carries for the session that ended; their answers are queued. */
    void SettleSurvivingVehicles();
    bool DeliverOne();
    /** The last legacy open's code (review r6 #11: a refused replacement is reported with it). */
    uint32 LegacyOpenCode = UC_OK;

    void FailNow(uint32 Code, const FString& Why);
    bool RestartNow();
    void EndBundleNow(const FString& Why);
    FUCSimPublication Scratch;
    UcCursor LastCursor{};
    bool bHaveCursor = false;
    uint64 LastTick = 0;
    FUCSimView LatestView;
    TArray<FUCSimSample> Samples; // the last publications, oldest first (display interpolation)
    uint32 Terminal = 0;
    int32 Torn = 0, ResyncCount = 0, SerialGaps = 0, BusyFrames = 0, BusySubmits = 0, UnknownReceipts = 0, Duplicates = 0;
    int64 PublicationCount = 0, NewTicks = 0, Sends = 0;
    uint64 LastSendNs = 0, DroppedAtReset = 0;
    /** ResetMetrics' baseline read succeeded: without it a window reports no dropped-send count (never the session's
     *  whole total, which a busy read used to leave subtracting zero). */
    bool bDroppedBaseline = false;
    /** The session epoch the baseline was read in: a window whose session changed (a restart, a bundle, a close)
     *  reports no count either, the new session counting from zero. */
    uint64 DroppedBaselineEpoch = 0;
    TArray<FString> TornWhy;

    // Requests and their receipts (one bounded retention policy, UCSimRequests.h)
    FUCSimRequests Requests;
    // WP-F9: the session epoch, the actor, the bundle, the queue, the ledger, the close and the background open
    uint64 SimEpoch = 0, ActorId = 0;
    bool bBundle = false, bFailed = false, bActorTaken = false;
    FString BundleFile, BundleDigest, FailWhy, OpenError;
    FUCSimClose CloseStatus;
    uint32 OpenCode = UC_OK;
    FUCLaneQueue LaneQueue;
    FUCShipIdentity Ledger{LaneQueue};
    struct FOpenResult
    {
        TUniquePtr<FUCSimSession> Session;
        uint32 Code = UC_OK;
        FString Error;
        uint64 Epoch = 0;
    };
    TFuture<FOpenResult> Opening;
    uint64 OpeningEpoch = 0;
    /** The registrar's detach could not run (a poisoned close): only a process restart recovers (WP-F9 §4.5). */
    bool bRegistrarPoisoned = false;
    double SkipReadsUntil = 0;
    uint32 InjectedReadCode = 0;
    /** A fail-closed request recorded during processing (RequestFailSession), applied by ApplyPendingFail. */
    bool bFailPending = false;
    uint32 PendingFailCode = 0;
    FString PendingFailWhy;
    /** The session a pending failure belongs to (review r4 #7): one requested for another epoch is discarded. */
    uint64 PendingFailEpoch = 0;
    /** EndBundle cancelled an open in flight: the legacy session opens once that open has arrived and closed (PollOpen). */
    bool bLegacyAfterOpen = false;
    /** A bundle open refused after the session it replaced closed: recorded, logged and broadcast (OpenRefused). */
    bool RefuseOpen(uint32 Code, const FString& Why, FString& OutError);
    /** The status of any created session's close, and the poisoned registrar's fail-closed state (review r5 #4). */
    void NoteClose(const FUCSimClose& C);
    /** Applies a recorded fail-closed request: true when the session was closed (the caller stops). */
    bool ApplyPendingFail();
    /** The viewer instances of this session's placements are removed and their jobs dropped (a close or replacement:
     *  their incarnations end with the session; review r1 finding 4). */
    void RemovePlacementActors();
    int32 AuditFailureCount = 0;
    TArray<FName> PresentedProducerNames;
    bool bAuditEveryFrame = false;
    /** Ad hoc placements and their draws (§3.1: at most 4). */
    struct FAdHoc
    {
        UcCreate Create{};
        TArray<UcShipResource> Rows;
        int32 Draws = 1;
    };
    TMap<uint64, FAdHoc> AdHoc;
    /** An ad hoc placement replaced by a redraw (§3.1): the replaced token -> its replacement. */
    TMap<uint64, uint64> Replacements;
    /** Placements presented by an Unreal actor (§3.6, §3.5). */
    struct FActorJob
    {
        FString Entity;
        FTransform At;
        uint32 Ordinal = 0;
        int32 Instance = 0;
        bool bFail = false, bBuilt = false, bSpawnDue = false, bSeen = false;
        double Since = 0;
        TMap<FString, uint32> SeatLocal;
        FUCShipRowsReport Report;
    };
    TMap<uint64, FActorJob> ActorJobs;
    void TickActors();
    /** Review r8 (I3): a placement's actor job found again by its token, only in the session it belongs to (nullptr: gone or
     *  another session's); every access after a call into code the sim does not own goes through it. */
    FActorJob* JobOf(uint64 Token, uint64 Epoch) { return Epoch == SimEpoch ? ActorJobs.Find(Token) : nullptr; }

    int32 InjectedBusy = 0, InjectedStatusBusy = 0, Retargeted = 0, HistoryFullCount = 0, BatchFull = 0, OutcomeUnknownCount = 0, ToyFailures = 0;
    // The scheduler's timelines seen (origin tick, origin ns), oldest first, and its last schedule
    TArray<TPair<uint64, uint64>> Timelines;
    UcSchedule LastSchedule{};
    bool RefreshSchedule();
    /** Submit in order (FUCSimSession::SubmitInOrder) with targets from NextTargetTick; returns how many were submitted. */
    int32 SubmitOrdered(TArray<UcCommand>& Commands, TArray<UcAdmission>& Out, uint32& OutCode);
    TArray<TPair<uint64, uint64>> ResolvedThisFrame;
    uint64 NextId[2] = {0, 0};
    TArray<UcCommand> FrameCommands;
    TArray<UcAdmission> Admissions;

    // Driver, stalls, pose sample
    bool bDriver = false;
    uint64 DriverLastTarget = 0;
    int64 DriverSign = 1;
    uint64 FrameSampleNs = 0;
    double StallMs = 0, StallEvery = 0, NextStall = 0;
    int32 StallsLeft = 0;
    FTSTicker::FDelegateHandle StallTicker;
    FDelegateHandle EndFrameHandle;
    struct FPose
    {
        FString Frame;
        int64 Mm[3] = {0, 0, 0};
        uint64 SampleNs = 0;
        bool bValid = false;
    } Pose;

    // Metrics (since the last reset)
    uint64 FrameBridgeCycles = 0, FrameLatchCycles = 0, FrameSampleCycles = 0;
    bool bFrameTouched = false;
    double LastFrameEnd = 0;
    double MetricsSince = 0;
    int32 StallsDone = 0;
    TMap<uint32, int32> Dispositions;
    // Outliers with their session times (ms), for the record: ticks more than 3 ms late, sends outside 45-55 ms, stalls.
    TArray<FVector3d> LateTicks; // tick, published, lateness
    TArray<FVector2d> LateSends, StallWindows; // sent, interval / start, end
    FUCSimSeries TickLateness, SendInterval, Bridge, LatchCost, SampleCost, FrameTime, ToAdmission, ToPublication, ToLatch, ToFrameEnd, ApplyLead, StallActual;

    // Debug display
    TWeakObjectPtr<AUCSimDebugActor> Debug;
    bool bDebugWanted = false;
    TOptional<FVector> DebugAt;
    double DebugScale = 1.0;
};
