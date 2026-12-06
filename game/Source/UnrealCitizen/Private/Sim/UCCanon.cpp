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

TOptional<FCanonEpoch> FRegistrarOutcomeReader::FlightEpoch(const UcGrantView& V)
{
    if (V.terminal != UC_GRANTED || !V.flight_ship) return {};
    return FCanonEpoch(V.flight_epoch);
}

TOptional<FCanonContent> FContentReader::Vehicle(const FUCSimSession& Session, const FString& Class)
{
    uint32 N = 0;
    if (Session.ContentCount(UC_CONTENT_VEHICLE, N) != UC_OK) return {};
    for (uint32 I = 0; I < N; ++I)
    {
        FString Id;
        if (Session.ContentId(UC_CONTENT_VEHICLE, I, Id) == UC_OK && Id.Equals(Class, ESearchCase::IgnoreCase)) return FCanonContent(UC_CONTENT_VEHICLE, I, Id);
    }
    // A decimal ordinal is taken as given (one beyond the content is refused by the rules: a denied create). Review r6 #13:
    // decimal digits only, within uint32, checked before any narrowing (a sign, a fraction or an overflow is no ordinal).
    uint64 Digits = 0;
    bool bOrdinal = !Class.IsEmpty() && Class.Len() <= 10;
    for (const TCHAR C : Class)
    {
        if (C < TEXT('0') || C > TEXT('9'))
        {
            bOrdinal = false;
            break;
        }
        Digits = Digits * 10 + uint64(C - TEXT('0'));
    }
    if (bOrdinal && Digits <= MAX_uint32)
    {
        const uint32 Ordinal = uint32(Digits);
        FString Id;
        if (Ordinal < N) Session.ContentId(UC_CONTENT_VEHICLE, Ordinal, Id);
        return FCanonContent(UC_CONTENT_VEHICLE, Ordinal, Id);
    }
    return {};
}

TOptional<FCanonContent> FContentReader::Frame(const FUCSimSession& Session, uint32 FrameId)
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

namespace
{
/** Review r8: the one integer reader of the RPC routes. A decimal string (an optional sign when bSigned) or a number's token as
 *  the request sent it (the RPC reader keeps it, SCRpcJson::Parse; an integer literal only: no fraction, no exponent, no
 *  leading zero), its magnitude exact over 64 bits; never a double it may have been rounded to. */
bool DecimalToken(const TSharedPtr<FJsonValue>& Value, bool bSigned, bool& bNeg, uint64& M, FString& OutWhy)
{
    bNeg = false;
    M = 0;
    if (!Value.IsValid() || Value->Type == EJson::Null || Value->Type == EJson::None)
    {
        OutWhy = TEXT("null: an integer is required");
        return false;
    }
    if (Value->Type != EJson::String && Value->Type != EJson::Number)
    {
        OutWhy = TEXT("not an integer (a number or a decimal string)");
        return false;
    }
    FString Token;
    Value->TryGetString(Token);
    const bool bString = Value->Type == EJson::String;
    bNeg = bSigned && Token.StartsWith(TEXT("-"));
    const int32 First = bNeg || (bSigned && bString && Token.StartsWith(TEXT("+"))) ? 1 : 0;
    const FString Digits = Token.Mid(First);
    bool bOk = !Digits.IsEmpty() && Digits.Len() <= 20 && (bString || Digits.Len() == 1 || Digits[0] != TEXT('0'));
    for (int32 I = 0; bOk && I < Digits.Len(); ++I) bOk = FChar::IsDigit(Digits[I]);
    if (!bOk)
    {
        OutWhy = bString ? FString::Printf(TEXT("\"%s\" is not a decimal integer"), *Token) : FString::Printf(TEXT("%s is not an integer literal"), *Token);
        return false;
    }
    for (int32 I = 0; I < Digits.Len(); ++I)
    {
        if (M > (MAX_uint64 - uint64(Digits[I] - TEXT('0'))) / 10)
        {
            OutWhy = FString::Printf(TEXT("%s is out of the 64-bit range"), *Token);
            return false;
        }
        M = M * 10 + uint64(Digits[I] - TEXT('0'));
    }
    return true;
}
} // namespace

bool FRpcPoseParser::Integer(const TSharedPtr<FJsonValue>& Value, int64 Min, int64 Max, int64& Out, FString& OutWhy)
{
    bool bNeg = false;
    uint64 M = 0;
    if (!DecimalToken(Value, true, bNeg, M, OutWhy)) return false;
    if (M > (bNeg ? uint64(MAX_int64) + 1 : uint64(MAX_int64)))
    {
        OutWhy = TEXT("out of the int64 range");
        return false;
    }
    Out = bNeg ? (M == uint64(MAX_int64) + 1 ? MIN_int64 : -int64(M)) : int64(M);
    if (Out < Min || Out > Max)
    {
        OutWhy = FString::Printf(TEXT("%lld is out of range [%lld, %lld]"), (long long)Out, (long long)Min, (long long)Max);
        return false;
    }
    return true;
}

bool FRpcPoseParser::Unsigned(const TSharedPtr<FJsonValue>& Value, uint64 Max, uint64& Out, FString& OutWhy)
{
    bool bNeg = false;
    if (!DecimalToken(Value, false, bNeg, Out, OutWhy)) return false;
    if (Out > Max)
    {
        OutWhy = FString::Printf(TEXT("%llu is out of range [0, %llu]"), (unsigned long long)Out, (unsigned long long)Max);
        return false;
    }
    return true;
}

TOptional<FCallerPose> FRpcPoseParser::Parse(const TSharedPtr<FJsonObject>& Body, FString& OutError)
{
    FCallerPose P;
    // Each field, when present: an array of exactly N integers in [Min, Max].
    auto Field = [&](const TCHAR* Name, int32 N, int64 Min, int64 Max, TFunctionRef<void(int32, int64)> Set) {
        const TSharedPtr<FJsonValue> F = Body ? Body->TryGetField(Name) : nullptr;
        if (!F.IsValid()) return true; // absent: zeros
        if (F->Type != EJson::Array || F->AsArray().Num() != N)
        {
            OutError = FString::Printf(TEXT("%s: an array of %d integers"), Name, N);
            return false;
        }
        const TArray<TSharedPtr<FJsonValue>>& A = F->AsArray();
        for (int32 I = 0; I < N; ++I)
        {
            int64 V = 0;
            FString Why;
            if (!Integer(A[I], Min, Max, V, Why))
            {
                OutError = FString::Printf(TEXT("%s[%d]: %s"), Name, I, *Why);
                return false;
            }
            Set(I, V);
        }
        return true;
    };
    if (!Field(TEXT("pos_mm"), 3, MIN_int64, MAX_int64, [&P](int32 I, int64 V) { P.Pos[I] = V; })) return {};
    if (!Field(TEXT("orientation"), 4, MIN_int32, MAX_int32, [&P](int32 I, int64 V) { P.Quat[I] = int32(V); })) return {};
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
