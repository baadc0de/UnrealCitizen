// WP-N5b: exclusive actions go through an arbiter (docs/work-packages/WP-N5-fenced-grants.md, docs/04-persistent-universe.md
// section 2.3). A seat, a door order, a pad and a Garage retrieval are requested here and acted on when the outcome
// arrives. The shared plugin knows no registrar: without a provider (the viewer) the immediate arbiter grants every
// request inside the call, so single player behaves exactly as before. UnrealCitizen provides a ucsim arbiter per game
// instance (its shared test registrar), whose outcomes arrive one round trip later at the world's latch.
//
// Keys are persistent resource ids, never actor pointers or array indices: the helpers below derive them from authored
// data (entity, port path, fragment, environment and bay names) so every game instance maps a resource to the same id.
#pragma once
#include "CoreMinimal.h"

class ASCVehicle;
class UObject;

/** The resource kinds of the grant model (numbered as ucsim's UC_SEAT .. UC_GARAGE). */
enum class ESCGrantKind : uint8
{
    Seat = 1,
    Door = 2,
    Pad = 3,
    Garage = 4,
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
    bool bGranted = false;
    /** Decided inside the call (the immediate arbiter). */
    bool bImmediate = false;
    /** The request (0 for the immediate arbiter), its resource epoch after the decision and the effective tick. */
    uint64 Request = 0, Epoch = 0, Tick = 0;
    /** The resource's holder and value after the decision. */
    uint64 Holder = 0;
    int64 Value = 0;
    /** Seat requests: the requesting actor's pose epoch after the decision. A pilot claim: the ship and the epoch of its
     *  flight-control lease (the secondary fence). */
    uint64 PoseEpoch = 0, FlightShip = 0, FlightEpoch = 0;
};

/** A resource's current state as the arbiter last saw it. */
struct FSCGrantView
{
    uint64 Holder = 0, Epoch = 0, Expires = 0, Tick = 0;
    int64 Value = 0;
    bool bMine = false;
};

/** A seat of the catalog: its persistent id, its ship's, and whether it is the pilot's (it carries flight control). */
struct FSCGrantSeat
{
    uint64 Seat = 0, Ship = 0;
    bool bPilot = false;
};

using FSCGrantDone = TFunction<void(const FSCGrantOutcome&)>;
using FSCGrantLost = TFunction<void()>;

class ISCArbiter
{
public:
    virtual ~ISCArbiter() = default;
    /** Outcomes arrive later (a shared registrar); false: inside the call. */
    virtual bool IsShared() const = 0;
    /** This game instance's persistent actor (0 for the immediate arbiter). */
    virtual uint64 Actor() const = 0;
    /** Claim Key. While it is held the arbiter renews it before it expires; OnLost runs once if it is lost anyway
     *  (expiry, a denied renewal). */
    virtual uint64 Claim(const FSCGrantKey& Key, FSCGrantDone Done, FSCGrantLost OnLost = {}) = 0;
    /** Release a held Key with its fence (a release of a key not held is granted at once). */
    virtual uint64 Release(const FSCGrantKey& Key, FSCGrantDone Done = {}) = 0;
    /** A fenced write of Value to an unheld resource (a door's target): claim at the observed epoch, set, release, in one
     *  round trip. Done gets the write's outcome: denied when another actor held or changed the resource first. */
    virtual uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) = 0;
    virtual bool Holds(const FSCGrantKey& Key) const = 0;
    /** A request on Key not yet decided. */
    virtual bool IsPending(const FSCGrantKey& Key) const = 0;
    /** The resource's state (false: unknown; the immediate arbiter knows none). */
    virtual bool Read(const FSCGrantKey& Key, FSCGrantView& Out) const = 0;
    /** Seats as a ship is placed (the same mapping again is harmless). */
    virtual void RegisterSeats(TConstArrayView<FSCGrantSeat> Seats) = 0;
};

namespace SCGrants
{
/** The arbiter of the world WorldContext is in: the application's (SetProvider), else the immediate one. */
SCBRIDGE_API ISCArbiter& For(const UObject* WorldContext);
/** The application's arbiter per world (null: the immediate one for that world). Set at module startup. */
SCBRIDGE_API void SetProvider(TFunction<ISCArbiter*(const UObject* WorldContext)> Provider);
SCBRIDGE_API void ClearProvider();
SCBRIDGE_API ISCArbiter& Immediate();

/** A persistent id: 64-bit FNV-1a of "Kind:Key" (lower case, UTF-8), never zero. */
SCBRIDGE_API uint64 Id(const TCHAR* Kind, const FString& Key);
/** A ship's persistent id: its explicit one (ASCVehicle::GrantShipId, set by whoever placed it from the fleet), else its
 *  owner, entity and ordinal among the instances of that entity (an environment: its request). */
SCBRIDGE_API uint64 ShipId(const ASCVehicle& Ship);
SCBRIDGE_API uint64 SeatId(uint64 Ship, const FString& SeatPortKey);
/** A door by its rig's port path (else its owner entity), fragment and joint on its ship. */
/** ShipIdHint: the ship's id when the caller has it (0: SCGrants::ShipId). */
SCBRIDGE_API uint64 DoorId(const ASCVehicle& Ship, int32 Door, uint64 ShipIdHint = 0);
SCBRIDGE_API uint64 PadId(const FString& Environment, const FString& Bay);
/** A fleet ship (the Garage's retrieval grant): its owner and entity. */
SCBRIDGE_API uint64 FleetId(FName Owner, const FString& Entity);
/** A door's granted state as a lease value (never zero once written) and back. */
inline int64 DoorValue(bool bOpen, bool bLocked) { return 1 + (bOpen ? 1 : 0) + (bLocked ? 2 : 0); }
inline bool DecodeDoor(int64 Value, bool& bOpen, bool& bLocked)
{
    if (Value < 1 || Value > 4) return false;
    bOpen = ((Value - 1) & 1) != 0;
    bLocked = ((Value - 1) & 2) != 0;
    return true;
}
SCBRIDGE_API const TCHAR* KindName(ESCGrantKind Kind);
} // namespace SCGrants

/** A character's seat grant (ASCFirstPersonCharacter::GetSeatGrant): the seat held (0: none), the pose epoch and the
 *  flight-control fence its grant carried, its effective tick, and counts of claims, denials and lost leases. */
struct FSCSeatGrantState
{
    uint64 Seat = 0, Ship = 0, PoseEpoch = 0, FlightShip = 0, FlightEpoch = 0, Tick = 0;
    bool bHeld = false, bPilot = false;
    FString Denied;
    int32 Claims = 0, Denials = 0, Losses = 0;
};
