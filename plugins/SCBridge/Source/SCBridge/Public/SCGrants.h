// WP-N5b: exclusive actions go through an arbiter (docs/work-packages/WP-N5-fenced-grants.md, docs/04-persistent-universe.md
// section 2.3). A seat, a door order, a lift input, a pad and a Garage retrieval are requested here and acted on when the
// outcome arrives. The shared plugin knows no registrar. Without a provider (the viewer) the immediate arbiter grants every
// request inside the call, so the viewer behaves exactly as before. UnrealCitizen provides a ucsim arbiter per game
// instance (its shared test registrar), whose outcomes arrive one round trip later at the world's latch; a game whose grant
// session failed to open gets the denying arbiter (fail closed), never the immediate one.
//
// Keys are persistent resource ids, never actor pointers or array indices: a ship's id is assigned once, at placement, and
// kept for the actor's lifetime (ASCVehicle::GrantShipId); seats, doors and lifts derive theirs from it and from authored
// data (port path, fragment, joint, entity id), so every game instance maps a resource to the same id. A ship without a
// persistent identity (spawned ad hoc) is local: its resources never go to a shared arbiter (SCGrants::For(Ship)).
#pragma once
#include "CoreMinimal.h"

class ASCVehicle;
class UObject;

/** The resource kinds of the grant model (numbered as ucsim's UC_SEAT .. UC_LIFT, and WP-F9's UC_SHIP_SEAT .. UC_SHIP_LIFT:
 *  a registered ship incarnation's seat, door and lift, id (handle << 24) | index, strict sessions only). */
enum class ESCGrantKind : uint8
{
    Seat = 1,
    Door = 2,
    Pad = 3,
    Garage = 4,
    Lift = 8,
    ShipSeat = 9,
    ShipDoor = 10,
    ShipLift = 11,
};

struct FSCGrantKey
{
    ESCGrantKind Kind = ESCGrantKind::Door;
    /** Persistent resource id, never zero (SCGrants::Id). */
    uint64 Id = 0;
    bool operator==(const FSCGrantKey& O) const { return Kind == O.Kind && Id == O.Id; }
    friend uint32 GetTypeHash(const FSCGrantKey& K) { return HashCombine(uint32(K.Kind), GetTypeHash(K.Id)); }
};

/** The terminal outcome of one request, as the arbiter decided it. */
struct FSCGrantOutcome
{
    /** Granted and still current when it was read: a claim the requester holds under its terminal fence, a write no later
     *  write has superseded. Act on it only when this is true. */
    bool bGranted = false;
    /** Decided inside the call (the immediate or the denying arbiter). */
    bool bImmediate = false;
    /** The registrar granted it, but by the time the outcome was read the resource had moved on (a claim expired and
     *  another actor holds it, a later write won): bGranted is false, and the current state is in Holder / Value. */
    bool bSuperseded = false;
    /** No decision will come (the session closed, or grants are unavailable: the denying arbiter). */
    bool bUnknown = false;
    /** Review r9 #18: refused by this instance before it reached the registrar (the admission gate): no registrar terminal. */
    bool bRefusedLocally = false;
    /** Review r9 #12: the decision's immutable receipt, taken when it was decided (never read back from bounded history):
     *  admitted, its admission and due ticks, and the registrar's own terminal (0: none, a local answer). */
    bool bAdmitted = false;
    uint64 AdmissionTick = 0, DueTick = 0;
    uint32 RegistrarTerminal = 0;
    /** Review r10 #7: the submission was rejected before admission (the code the registrar's submit returned, or its
     *  admission's): nothing was decided, there is no registrar terminal. */
    uint32 AdmissionCode = 0;
    /** The decision stands, but its session is failing: nothing new starts on it (no motion, no follow-up, no seat). */
    bool bSessionFailing = false;
    /** The registrar decided this request. Otherwise (none will come, rejected before admission, refused here) nothing in the
     *  outcome is its word: no holder, no pose, no denial. */
    bool IsDecided() const { return !bUnknown && !AdmissionCode && !bRefusedLocally; }
    /** What the one who asked is told when nothing was decided. */
    const TCHAR* UndecidedReason() const { return bRefusedLocally ? TEXT("Ship not accepting orders") : TEXT("Grant service unavailable"); }
    /** The requesting actor's pose after the decision (seat requests): seated or walking, and its epoch. */
    bool bSeated = false;
    /** The request (0 inside the call), the resource epoch it was decided at and the effective tick. */
    uint64 Request = 0, Epoch = 0, Tick = 0;
    /** The resource's current holder, epoch and value when the outcome was read. */
    uint64 Holder = 0, CurrentEpoch = 0;
    int64 Value = 0;
    /** Seat requests: the requesting actor's pose epoch. A pilot claim: the ship and its flight-control fence. */
    uint64 PoseEpoch = 0, FlightShip = 0, FlightEpoch = 0;
};

/** A resource's current state as the arbiter last saw it. */
struct FSCGrantView
{
    uint64 Holder = 0, Epoch = 0, Expires = 0, Tick = 0;
    int64 Value = 0;
    bool bMine = false;
    /** The reading actor's authoritative pose, from the same read (bPoseKnown: the arbiter reported it). */
    bool bPoseKnown = false, bSeated = false;
    uint64 PoseEpoch = 0;
};

/** A seat of the catalog: its persistent id, its ship's, and whether it is the pilot's (it carries flight control). */
struct FSCGrantSeat
{
    uint64 Seat = 0, Ship = 0;
    bool bPilot = false;
};

using FSCGrantDone = TFunction<void(const FSCGrantOutcome&)>;
using FSCGrantLost = TFunction<void()>;
/** Releases a key through the arbiter that granted it, whatever object asked for it is gone by then, and reports the
 *  release's outcome to Done (may be empty) as Release does: the arbiter keeps the fence through the terminal. A claim
 *  still in flight is abandoned instead (Done: not granted, not seated). With the session gone, Done gets bUnknown.
 *  Returns the release's request (0: decided inside the call), which the caller can abandon (Abandon) when it no longer
 *  wants it: a release that was never sent is then never sent. */
using FSCGrantReleaser = TFunction<uint64(const FSCGrantKey&, FSCGrantDone)>;

/** WP-F9 §5: a strict write's value with its provenance, carried through the production write path (WriteValueAt,
 *  UseValue): decided from an input, an accepted order or the registrar's own state, and named by its producer. A value
 *  derived from presentation has a constructor only in automation builds (the negative control); the application's
 *  arbiter records the producer and its audit names the producer of any such value it sees admitted. */
struct FSCGrantValue
{
    int64 Value = 0;
    FName Producer;
    bool bPresented = false;
    static FSCGrantValue Decided(int64 InValue, FName InProducer) { return {InValue, InProducer, false}; }
#if WITH_DEV_AUTOMATION_TESTS
    static FSCGrantValue PresentedForTests(int64 InValue, FName InProducer) { return {InValue, InProducer, true}; }
#endif
};

class ISCArbiter
{
public:
    virtual ~ISCArbiter() = default;
    /** Outcomes arrive later (a shared registrar) or are refused (the denying arbiter); false: granted inside the call. */
    virtual bool IsShared() const = 0;
    /** This game instance's persistent actor (0 for the immediate arbiter). */
    virtual uint64 Actor() const = 0;
    /** Claim Key. While it is held the arbiter renews it before it expires; OnLost runs once if it is lost anyway
     *  (expiry, a denied renewal, another holder seen). A claim granted but superseded before it was read is delivered as
     *  not granted (bSuperseded) and is never held. */
    virtual uint64 Claim(const FSCGrantKey& Key, FSCGrantDone Done, FSCGrantLost OnLost = {}) = 0;
    /** Release Key with its fence. Without a cached grant the registrar decides: a key it shows this actor holding is
     *  released under the registrar's current fence; one this actor does not hold is answered not granted (never a success
     *  for "nothing held"). Done's bSeated / PoseEpoch give the authoritative pose after a seat release (also when it was
     *  denied because the lease had already gone). */
    virtual uint64 Release(const FSCGrantKey& Key, FSCGrantDone Done = {}) = 0;
    /** Set the value of a held Key (a lift's target stop) under its fence. */
    virtual uint64 Use(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done = {}) = 0;
    /** One atomic fenced write of Value to an unheld resource (a door's target) at the epoch observed now: denied when
     *  another write came first; granted but bSuperseded when a later write had already won when it was read. */
    virtual uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) = 0;
    /** The same write, conditional on the resource still being at ExpectedEpoch (an epoch read with Read, or a granted
     *  write's terminal epoch): denied when any write came after it. */
    virtual uint64 WriteAt(const FSCGrantKey& Key, int64 Value, uint64 ExpectedEpoch, FSCGrantDone Done) = 0;
    /** WriteAt and Use with the value's provenance (the strict write path, WP-F9 §5). */
    virtual uint64 WriteValueAt(const FSCGrantKey& Key, const FSCGrantValue& Value, uint64 ExpectedEpoch, FSCGrantDone Done)
    {
        return WriteAt(Key, Value.Value, ExpectedEpoch, MoveTemp(Done));
    }
    virtual uint64 UseValue(const FSCGrantKey& Key, const FSCGrantValue& Value, FSCGrantDone Done = {}) { return Use(Key, Value.Value, MoveTemp(Done)); }
    /** Renew a held Key now (a strict lift's call renews its lease; nothing renews it otherwise, review r3 #5). */
    virtual uint64 RenewNow(const FSCGrantKey& Key) { return 0; }
    /** Held as this arbiter last saw it (a cache between checks). */
    virtual bool Holds(const FSCGrantKey& Key) const = 0;
    /** Held now, read from the registrar: this actor is the holder under the fence it was granted (commit points). */
    virtual bool Verify(const FSCGrantKey& Key) const = 0;
    /** A request on Key not yet decided. */
    virtual bool IsPending(const FSCGrantKey& Key) const = 0;
    /** Forget a request still in flight: its Done never runs, and a claim it turns out to grant is released at once. */
    virtual void Abandon(uint64 Request) = 0;
    /** A handle that releases (or, for a claim in flight, abandons) a key through this arbiter while it lives. */
    virtual FSCGrantReleaser Releaser() = 0;
    /** The resource's state (false: unknown; the immediate arbiter knows none). */
    virtual bool Read(const FSCGrantKey& Key, FSCGrantView& Out) const = 0;
    /** Seats as a ship is placed (the same mapping again is harmless). */
    virtual void RegisterSeats(TConstArrayView<FSCGrantSeat> Seats) = 0;
    /** The session this arbiter answers for now (0: none, or an arbiter without sessions: the immediate and denying ones).
     *  State kept across frames on a decision (a relock armed by an accepted write) belongs to the session that made it. */
    virtual uint64 SessionGeneration() const { return 0; }
};

namespace SCGrants
{
/** The arbiter of the world WorldContext is in: the application's (SetProvider), else the immediate one. */
SCBRIDGE_API ISCArbiter& For(const UObject* WorldContext);
/** The arbiter of Ship's resources (seats, doors, lifts): its world's, unless the ship has no persistent identity (IsLocal):
 *  then the immediate one, so a local ship never takes part in shared grants. */
SCBRIDGE_API ISCArbiter& For(const ASCVehicle* Ship);
/** WP-F9 §5: the arbiter chosen per resource, by the key's kind. In a bundle world (IsBundleWorld): an environment's lift is
 *  the immediate arbiter's and its door the world's; an Unreal-placed ship is local (§3.7); pads and Garage records the
 *  world's. Elsewhere For(Ship). Use it at every choice that names a key (claims, writes, authority checks, renewals,
 *  releases, cleanup); the per-actor overload remains only where no key is involved. */
SCBRIDGE_API ISCArbiter& For(const ASCVehicle& Ship, ESCGrantKind Kind);
/** Review r4 #4, #5: the arbiter for a NEW claim, write or use of Ship's resources: the denying one while the ship's placement
 *  is not registered yet or is being torn down (ASCVehicle::GrantGate), else For. Releases, reads and cleanup keep For. */
SCBRIDGE_API bool RefusesNew(const ASCVehicle& Ship); // review r8 (I5): the actor half of the one admission gate
SCBRIDGE_API ISCArbiter& ForNew(const ASCVehicle* Ship);
SCBRIDGE_API ISCArbiter& ForNew(const ASCVehicle& Ship, ESCGrantKind Kind);
/** WP-F9 §3.7, §4.3: WorldContext's game instance runs a bundle session (the application's query; false without one). */
SCBRIDGE_API bool IsBundleWorld(const UObject* WorldContext);
SCBRIDGE_API void SetStrictQuery(TFunction<bool(const UObject* WorldContext)> Query);
SCBRIDGE_API void ClearStrictQuery();
/** The query now (tests put one in front of it and restore it). */
SCBRIDGE_API TFunction<bool(const UObject* WorldContext)> GetStrictQuery();
/** Review r8 (I5): the application's one admission predicate for a registered ship's resources (its placement under Handle
 *  takes new work: claims, writes, uses). RefusesNew, and with it ForNew and every actor entry (seats, door and lift
 *  buttons, presses), asks it for a ship with a handle; the arbiter asks the same predicate at its enqueue and before a
 *  request's first admission. */
SCBRIDGE_API void SetAdmissionQuery(TFunction<bool(const UObject* WorldContext, uint64 Handle)> Query);
SCBRIDGE_API void ClearAdmissionQuery();
/** Review r9 (S2, I1): an answer a vehicle owes outside code (a waiter of an order its per-session state settled) goes to the
 *  owner's delivery point of WorldContext's instance; false when the owner has none (it is then answered inline). */
SCBRIDGE_API void SetAnswerSink(TFunction<bool(const UObject* WorldContext, TFunction<void()>& Answer)> Sink);
SCBRIDGE_API void ClearAnswerSink();
SCBRIDGE_API void PostAnswer(const UObject* WorldContext, TFunction<void()> Answer);
/** The ship is its world's environment (its id is its request's). */
SCBRIDGE_API bool IsEnvironment(const ASCVehicle& Ship);
#if WITH_DEV_AUTOMATION_TESTS
/** Tests (WP-F9 §5's per-resource dispatch and lift-consequence controls): true also makes Ship its world's environment
 *  (no prepared environment has a lift; the brief's fallback registers a fixture actor as one). Automation builds only;
 *  the tests name their two exact actors, weakly (review r3 #14). */
SCBRIDGE_API TFunction<bool(const ASCVehicle& Ship)>& EnvironmentForTests();
#endif

/** A ship without a persistent identity: spawned ad hoc (no placer gave it an id), or a local tool's. Its seats, doors
 *  and lifts are this game instance's alone (the immediate arbiter) and never derive shared keys. */
SCBRIDGE_API bool IsLocal(const ASCVehicle& Ship);
/** The application's arbiter per world (null: the immediate one for that world). Set at module startup. */
SCBRIDGE_API void SetProvider(TFunction<ISCArbiter*(const UObject* WorldContext)> Provider);
SCBRIDGE_API void ClearProvider();
/** The provider now (tests put a fake one in front of it and restore it). */
SCBRIDGE_API TFunction<ISCArbiter*(const UObject* WorldContext)> GetProvider();
/** Grants everything inside the call: the viewer, commandlets and explicit opt-outs. */
SCBRIDGE_API ISCArbiter& Immediate();
/** Refuses everything inside the call (bUnknown): a game configured for shared grants whose session is not open. */
SCBRIDGE_API ISCArbiter& Denying();

/** A persistent id: 64-bit FNV-1a of "Kind:Key" (lower case, UTF-8), never zero. */
SCBRIDGE_API uint64 Id(const TCHAR* Kind, const FString& Key);
/** The persistent id of a fleet ship placed in the world (by the Garage or a scenario): its owner and entity, the same in
 *  every game instance whatever else each has placed. */
SCBRIDGE_API uint64 FleetShipId(FName Owner, const FString& Entity);
/** A ship's persistent id, assigned once and kept for the actor's lifetime (ASCVehicle::GrantShipId): the id its placer
 *  gave its instance (USCViewerSubsystem::SetPlacementShipId: the Garage, a scenario); an environment: its request. A ship
 *  spawned ad hoc (no placer, a local tool) has no persistent identity: it is local (IsLocal), and its id (its entity and
 *  actor name) never leaves this game instance. Later spawns, removals and ownership changes do not change an id. */
SCBRIDGE_API uint64 ShipId(const ASCVehicle& Ship);
SCBRIDGE_API uint64 SeatId(uint64 Ship, const FString& SeatPortKey);
/** A door by its rig's port path (else its owner entity), fragment and joint on its ship; where several rigs share those,
 *  also the rig's order among them in the ship's doors. ShipIdHint: the ship's id when the caller has it (0:
 *  SCGrants::ShipId). A loading platform is one door here, its platform's: its gates have that door's id. */
SCBRIDGE_API uint64 DoorId(const ASCVehicle& Ship, int32 Door, uint64 ShipIdHint = 0);
/** A lift carriage by its entity id on its ship. */
SCBRIDGE_API uint64 LiftId(const ASCVehicle& Ship, int32 Lift, uint64 ShipIdHint = 0);
/** WP-F9 §4.1: the key of a ship's door or lift: under its registered incarnation's handle (UC_SHIP_DOOR / UC_SHIP_LIFT,
 *  (handle << 24) | ordinal) when the ship has one, else the legacy request-path key (DoorId, LiftId). */
SCBRIDGE_API FSCGrantKey DoorKey(const ASCVehicle& Ship, int32 Door);
SCBRIDGE_API FSCGrantKey LiftKey(const ASCVehicle& Ship, int32 Lift);
/** WP-F9 §4.1: the full pose id of the seat of Manifest.Children[Child] as the pack writer forms it, `<instance
 *  id>/<attachment bone>` with the instance id `child/<i>:<entity name>` (empty when that child has no seat). */
SCBRIDGE_API FString SeatPoseId(const ASCVehicle& Ship, int32 Child);
/** One seat runtime route's join data (WP-F9 §4.1, the Declared bridge): its seat's full pose id and whether its role is
 *  the driver's (the pilot seat). The routes are the ones FSCSeatRuntime builds (entrances with a seat child). */
struct FSCSeatRouteRole
{
    FString PoseId, Route;
    bool bDriver = false;
};
SCBRIDGE_API TArray<FSCSeatRouteRole> SeatRouteRoles(const ASCVehicle& Ship);
SCBRIDGE_API uint64 PadId(const FString& Environment, const FString& Bay);
/** A fleet ship's Garage retrieval grant: its owner and entity. */
SCBRIDGE_API uint64 FleetId(FName Owner, const FString& Entity);
/** A door's granted state as a lease value (never zero once written) and back. A loading platform that nobody ordered up or
 *  down yet is neither open nor closed (it can load raised with its front gate shut): a lock written then is a DoorRestValue. */
inline int64 DoorValue(bool bOpen, bool bLocked) { return 1 + (bOpen ? 1 : 0) + (bLocked ? 2 : 0); }
inline int64 DoorRestValue(bool bLocked) { return bLocked ? 6 : 5; }
inline bool DecodeDoor(int64 Value, bool& bOpen, bool& bLocked)
{
    if (Value < 1 || Value > 4) return false;
    bOpen = ((Value - 1) & 1) != 0;
    bLocked = ((Value - 1) & 2) != 0;
    return true;
}
} // namespace SCGrants

/** A lift's authoritative state as its holder publishes it: where the carriage is (or last stood), the stop its current
 *  leg goes to (INDEX_NONE: none), the stops queued after it in order, and the holder's revision. */
struct FSCLiftIntent
{
    int32 At = INDEX_NONE, Target = INDEX_NONE;
    TArray<int32, TInlineAllocator<6>> Queue;
    /** The carriage's doors at At are open or opening (a stationary sc.Lift.Doors close is a published transition too). */
    bool bDoorsOpen = false;
    uint32 Revision = 0;
    /** Where the lift ends once it has served everything: the last queued stop, else the target, else where it is. */
    int32 Final() const { return !Queue.IsEmpty() ? Queue.Last() : Target != INDEX_NONE ? Target : At; }
    bool SameState(const FSCLiftIntent& O) const { return At == O.At && Target == O.Target && Queue == O.Queue && bDoorsOpen == O.bDoorsOpen; }
};
namespace SCGrants
{
/** Lift values: 6 bits each for At + 1, Target + 1 and up to LiftQueueMax queued stops + 1 (stops below 63), bit 42 the
 *  doors, then 15 bits of revision from bit 48 (never zero). False: not a lift value (never written). */
constexpr int32 LiftQueueMax = 5;
/** The stops a lift value can carry (a 6-bit field holds stop + 1): review r10 #16's bound on a call. */
constexpr int32 LiftStopsEncodable = 63;
inline bool IsEncodableLiftStop(int32 Stop) { return Stop >= 0 && Stop < LiftStopsEncodable; }
SCBRIDGE_API int64 LiftValue(const FSCLiftIntent& Intent);
SCBRIDGE_API bool DecodeLift(int64 Value, FSCLiftIntent& Out);
SCBRIDGE_API const TCHAR* KindName(ESCGrantKind Kind);
} // namespace SCGrants

/** A character's seat grant (ASCFirstPersonCharacter::GetSeatGrant): the seat held (0: none), the pose epoch and the
 *  flight-control fence its grant carried, its effective tick, and counts of claims, denials and lost leases. */
struct FSCSeatGrantState
{
    uint64 Seat = 0, Ship = 0, PoseEpoch = 0, FlightShip = 0, FlightEpoch = 0, Tick = 0;
    /** The kind the seat is held under: UC_SEAT, or UC_SHIP_SEAT for a registered incarnation's seat (WP-F9). */
    ESCGrantKind SeatKind = ESCGrantKind::Seat;
    bool bHeld = false, bPilot = false;
    FString Denied;
    int32 Claims = 0, Denials = 0, Losses = 0, Abandoned = 0, ReleaseRetries = 0, ReleaseBaselines = 0;
    /** Claims nobody decided (FSCGrantOutcome::IsDecided): no denial, and no holder is known. */
    int32 Refusals = 0;
};
