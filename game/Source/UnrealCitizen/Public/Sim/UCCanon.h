// WP-F9 §5 (typed provenance): the values a command may carry, each constructible only by its allowed source, and the
// command builder that takes nothing else. Presented values (FVector, FTransform, the anchor, interpolation results,
// traces) have no conversion into any of them.
//   FCanonIncarnation, FCanonFence, FCanonEpoch  the publication reader and the registrar outcome reader
//   FCanonContent                                 the content queries (§7.2) and the record reader
//   FInputFraction, FInputMode                    the device input sampler and the scripted transport (Part B)
//   FCallerPose                                   the RPC parser of /sim/ship/create (an external input, logged as such)
// The grant path's strict values carry their provenance as FSCGrantValue (SCGrants.h, the plugin's write path).
#pragma once
#include "CoreMinimal.h"
#include "Sim/UCSimSession.h"

class FJsonObject;

namespace UCCanon
{
struct FPublicationReader;
struct FRegistrarOutcomeReader;
struct FContentReader;
struct FRecordReader;
struct FRpcPoseParser;
class FDeviceInputSampler; // F9 Part B
class FScriptedTransport;  // F9 Part B

class FCanonIncarnation
{
public:
    uint64 Id() const { return EntityId; }
    uint64 Generation() const { return Gen; }

private:
    FCanonIncarnation(uint64 InId, uint64 InGen) : EntityId(InId), Gen(InGen) {}
    uint64 EntityId = 0, Gen = 0;
    friend struct FPublicationReader;
    friend struct FRegistrarOutcomeReader;
};

class FCanonFence
{
public:
    const FCanonIncarnation& Incarnation() const { return Of; }
    uint32 Frame() const { return FrameId; }
    uint64 Membership() const { return MembershipEpoch; }

private:
    FCanonFence(FCanonIncarnation InOf, uint32 InFrame, uint64 InMembership) : Of(InOf), FrameId(InFrame), MembershipEpoch(InMembership) {}
    FCanonIncarnation Of;
    uint32 FrameId = 0;
    uint64 MembershipEpoch = 0;
    friend struct FPublicationReader;
};

class FCanonEpoch
{
public:
    uint64 Value() const { return Epoch; }

private:
    explicit FCanonEpoch(uint64 In) : Epoch(In) {}
    uint64 Epoch = 0;
    friend struct FPublicationReader;
    friend struct FRegistrarOutcomeReader;
};

/** A content item by kind and ordinal (a vehicle, a content frame, a destination), with its id. */
class FCanonContent
{
public:
    uint32 Kind() const { return ContentKind; }
    uint32 Ordinal() const { return Index; }
    const FString& Id() const { return ItemId; }

private:
    FCanonContent(uint32 InKind, uint32 InIndex, FString InId) : ContentKind(InKind), Index(InIndex), ItemId(MoveTemp(InId)) {}
    uint32 ContentKind = 0, Index = 0;
    FString ItemId;
    friend struct FContentReader;
    friend struct FRecordReader;
};

/** Part B's input values: no PR 1 source constructs them. */
class FInputFraction
{
public:
    int32 Ppm() const { return Value; }

private:
    explicit FInputFraction(int32 In) : Value(In) {}
    int32 Value = 0;
    friend class FDeviceInputSampler;
    friend class FScriptedTransport;
};
class FInputMode
{
public:
    uint32 Code() const { return Value; }

private:
    explicit FInputMode(uint32 In) : Value(In) {}
    uint32 Value = 0;
    friend class FDeviceInputSampler;
    friend class FScriptedTransport;
};

/** A canonical pose an external caller gave (millimetres in a content frame, orientation at 2^30). */
class FCallerPose
{
public:
    const int64 (&PosMm() const)[3] { return Pos; }
    const int32 (&Orientation() const)[4] { return Quat; }

private:
    FCallerPose() = default;
    int64 Pos[3] = {0, 0, 0};
    int32 Quat[4] = {0, 0, 0, 0};
    friend struct FRpcPoseParser;
};

struct UNREALCITIZEN_API FPublicationReader
{
    /** The fence of a published entity (its incarnation, frame and membership epoch). */
    static FCanonFence Fence(const UcEntityView& E);
    /** The incarnation a terminal receipt names (a create's: its lane and generation). */
    static FCanonIncarnation Incarnation(const UcReceipt& R);
};
struct UNREALCITIZEN_API FRegistrarOutcomeReader
{
    /** A granted pilot claim's flight fence (ship and epoch), from the registrar's view. */
    /** A pilot's flight fence: the registrar's flight_epoch (never UcActuation.pilot, an actor id that stays the same
     *  across a release and a new claim; review r3 #16). */
    static TOptional<FCanonEpoch> FlightEpoch(const UcGrantView& V);
};
struct UNREALCITIZEN_API FContentReader
{
    /** A vehicle by its section id (case-insensitive, as WP-F10 compares classes) or decimal ordinal. */
    static TOptional<FCanonContent> Vehicle(const FUCSimSession& Session, const FString& Class);
    /** A content frame by id (0, the root, included). */
    static TOptional<FCanonContent> Frame(const FUCSimSession& Session, uint32 FrameId);
};
struct UNREALCITIZEN_API FRecordReader
{
    /** A vehicle ordinal the prepared record states (its `vehicles` index), with the class it names. */
    static FCanonContent Vehicle(uint32 Ordinal, const FString& Class);
};
struct UNREALCITIZEN_API FRpcPoseParser
{
    /** pos_mm: [x, y, z] integers (int64), orientation: [x, y, z, w] integers at 2^30 (int32); absent: zeros, the identity.
     *  Review r4 #12: a present field must be an array of that length, and each element an integer in its range — an integer
     *  literal as the request sent it (review r5 #9: the RPC reader keeps the token; exact over the whole int64 range), or a
     *  decimal string; anything else (a fraction, a value out of range, another type, null) is refused with the field named,
     *  never truncated, wrapped or taken as omitted. */
    static TOptional<FCallerPose> Parse(const TSharedPtr<FJsonObject>& Body, FString& OutError);
    /** One integer of an RPC body under the same rule, within [Min, Max]; false with the reason. */
    static bool Integer(const TSharedPtr<class FJsonValue>& Value, int64 Min, int64 Max, int64& Out, FString& OutWhy);
    /** Review r8: the same reader for an unsigned field (ids, epochs, requests, ticks): digits only, within [0, Max]. */
    static bool Unsigned(const TSharedPtr<class FJsonValue>& Value, uint64 Max, uint64& Out, FString& OutWhy);
};
} // namespace UCCanon

/** The command builder (WP-F9 §5): commands from canonical values only. */
namespace UCCommandBuilder
{
/** A ship's UC_CREATE payload: the vehicle, the content frame and the caller's pose. */
UNREALCITIZEN_API UcCreate ShipCreate(const UCCanon::FCanonContent& Vehicle, const UCCanon::FCanonContent& Frame, const UCCanon::FCallerPose& Pose);
/** A UC_DESTROY of a published incarnation under its fence (the queue sets the ids and the target). */
UNREALCITIZEN_API UcCommand Destroy(const UCCanon::FCanonFence& Fence);
} // namespace UCCommandBuilder
