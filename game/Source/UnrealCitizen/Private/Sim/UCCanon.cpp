// WP-F9 §5: typed provenance and the command builder (UCCanon.h).
#include "Sim/UCCanon.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace UCCanon
{
FCanonFence FPublicationReader::Fence(const UcEntityView& E)
{
    return FCanonFence(FCanonIncarnation(E.entity, E.generation), E.frame, E.membership_epoch);
}
FCanonIncarnation FPublicationReader::Incarnation(const UcReceipt& R) { return FCanonIncarnation(R.lane, R.generation); }
FCanonEpoch FPublicationReader::PilotEpoch(const UcActuation& A) { return FCanonEpoch(A.pilot); }

FCanonGrantValue FRegistrarOutcomeReader::Value(const UcGrantView& V) { return FCanonGrantValue(V.value); }

TOptional<FCanonEpoch> FRegistrarOutcomeReader::FlightEpoch(const UcGrantView& V)
{
    if (V.terminal != UC_GRANTED || !V.flight_ship) return {};
    return FCanonEpoch(V.flight_epoch);
}

TOptional<FCanonContent> FContentReader::Vehicle(FUCSimSession& Session, const FString& Class)
{
    uint32 N = 0;
    if (Session.ContentCount(UC_CONTENT_VEHICLE, N) != UC_OK) return {};
    for (uint32 I = 0; I < N; ++I)
    {
        FString Id;
        if (Session.ContentId(UC_CONTENT_VEHICLE, I, Id) == UC_OK && Id.Equals(Class, ESearchCase::IgnoreCase)) return FCanonContent(UC_CONTENT_VEHICLE, I, Id);
    }
    // A decimal ordinal is taken as given (one beyond the content is refused by the rules: a denied create).
    if (!Class.IsEmpty() && Class.IsNumeric() && FCString::Atoi64(*Class) >= 0)
    {
        const uint32 Ordinal = uint32(FCString::Atoi64(*Class));
        FString Id;
        if (Ordinal < N) Session.ContentId(UC_CONTENT_VEHICLE, Ordinal, Id);
        return FCanonContent(UC_CONTENT_VEHICLE, Ordinal, Id);
    }
    return {};
}

TOptional<FCanonContent> FContentReader::Frame(FUCSimSession& Session, uint32 FrameId)
{
    if (FrameId == 0) return FCanonContent(UC_CONTENT_FRAME, 0, FString()); // the root
    uint32 N = 0;
    if (Session.ContentCount(UC_CONTENT_FRAME, N) != UC_OK) return {};
    for (uint32 I = 0; I < N; ++I)
    {
        UcContentItem It;
        if (Session.ContentItem(UC_CONTENT_FRAME, I, It) == UC_OK && It.frame == FrameId)
        {
            FString Id;
            Session.ContentId(UC_CONTENT_FRAME, I, Id);
            return FCanonContent(UC_CONTENT_FRAME, FrameId, Id);
        }
    }
    return {};
}

FCanonContent FRecordReader::Vehicle(uint32 Ordinal, const FString& Class) { return FCanonContent(UC_CONTENT_VEHICLE, Ordinal, Class); }

TOptional<FCallerPose> FRpcPoseParser::Parse(const TSharedPtr<FJsonObject>& Body, FString& OutError)
{
    FCallerPose P;
    const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
    if (Body && Body->TryGetArrayField(TEXT("pos_mm"), A))
    {
        if (A->Num() != 3)
        {
            OutError = TEXT("pos_mm: three integers");
            return {};
        }
        for (int32 I = 0; I < 3; ++I) P.Pos[I] = int64((*A)[I]->AsNumber());
    }
    if (Body && Body->TryGetArrayField(TEXT("orientation"), A))
    {
        if (A->Num() != 4)
        {
            OutError = TEXT("orientation: four integers");
            return {};
        }
        for (int32 I = 0; I < 4; ++I) P.Quat[I] = int32((*A)[I]->AsNumber());
    }
    return P;
}
} // namespace UCCanon

namespace UCCommandBuilder
{
UcCreate ShipCreate(const UCCanon::FCanonContent& Vehicle, const UCCanon::FCanonContent& Frame, const UCCanon::FCallerPose& Pose)
{
    UcCreate C;
    FMemory::Memzero(C);
    C.kind = UC_KIND_SHIP;
    C.frame = Frame.Ordinal();
    C.content = Vehicle.Ordinal();
    for (int32 I = 0; I < 3; ++I) C.pos_mm[I] = Pose.PosMm()[I];
    for (int32 I = 0; I < 4; ++I) C.orientation[I] = Pose.Orientation()[I];
    return C;
}

UcCommand Destroy(const UCCanon::FCanonFence& Fence)
{
    UcCommand C;
    FMemory::Memzero(C);
    C.header.size = sizeof(UcCommand);
    C.header.version = UC_ABI_VERSION;
    C.header.kind = UC_DESTROY;
    C.header.entity = Fence.Incarnation().Id();
    C.header.generation = Fence.Incarnation().Generation();
    C.header.frame = Fence.Frame();
    C.header.frame_epoch = Fence.Membership();
    C.header.authority_epoch = 1;
    return C;
}
} // namespace UCCommandBuilder
