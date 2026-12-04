// WP-F9 §5 (typed provenance): the values a command may carry, each constructible only by its allowed source, and the
// command builder that takes nothing else. Presented values (FVector, FTransform, the anchor, interpolation results,
// traces) have no conversion into any of them.
//   FCanonIncarnation, FCanonFence, FCanonEpoch  the publication reader and the registrar outcome reader
//   FCanonContent                                 the content queries (§7.2) and the record reader
//   FInputFraction, FInputMode                    the device input sampler and the scripted transport (Part B)
//   FCallerPose                                   the RPC parser of /sim/ship/create (an external input, logged as such)
//   FCanonGrantValue                              the registrar outcome reader (a grant value read back); a value derived
//                                                 from presentation only through a test-only constructor (the negative
//                                                 control), which marks it so that the audit names its producer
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

/** A grant write's value on the typed write path (UUCGrantSubsystem::WriteTyped): the registrar's own value, read back.
 *  Presented state has no conversion into it; the test-only constructor builds one from a presented value and marks it,
 *  and the audit names the producer of any such write it sees admitted (WP-F9 §5's presentation-derived value control). */
class FCanonGrantValue
{
public:
    int64 Value() const { return V; }
    bool IsPresented() const { return bPresented; }
#if WITH_DEV_AUTOMATION_TESTS
    /** Tests only: a grant value derived from presentation (a door's rendered state, a presented transform). */
    static FCanonGrantValue FromPresentedForTests(int64 PresentedValue)
    {
        FCanonGrantValue Out(PresentedValue);
        Out.bPresented = true;
        return Out;
    }
#endif

private:
    explicit FCanonGrantValue(int64 In) : V(In) {}
    int64 V = 0;
    bool bPresented = false;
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
    static FCanonEpoch PilotEpoch(const UcActuation& A);
};
struct UNREALCITIZEN_API FRegistrarOutcomeReader
{
    /** A granted pilot claim's flight fence (ship and epoch), from the registrar's view. */
    static TOptional<FCanonEpoch> FlightEpoch(const UcGrantView& V);
    /** The resource's value as the registrar holds it. */
    static FCanonGrantValue Value(const UcGrantView& V);
};
struct UNREALCITIZEN_API FContentReader
{
    /** A vehicle by its section id (case-insensitive, as WP-F10 compares classes) or decimal ordinal. */
    static TOptional<FCanonContent> Vehicle(FUCSimSession& Session, const FString& Class);
    /** A content frame by id (0, the root, included). */
    static TOptional<FCanonContent> Frame(FUCSimSession& Session, uint32 FrameId);
};
struct UNREALCITIZEN_API FRecordReader
{
    /** A vehicle ordinal the prepared record states (its `vehicles` index), with the class it names. */
    static FCanonContent Vehicle(uint32 Ordinal, const FString& Class);
};
struct UNREALCITIZEN_API FRpcPoseParser
{
    /** pos_mm: [x, y, z] integers, orientation: [x, y, z, w] at 2^30 (absent: zeros, the identity). */
    static TOptional<FCallerPose> Parse(const TSharedPtr<FJsonObject>& Body, FString& OutError);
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
