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

TOptional<FCanonContent> FContentReader::Vehicle(FUCSimSession& Session, const FString& Class)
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

bool FRpcPoseParser::Integer(const TSharedPtr<FJsonValue>& Value, int64 Min, int64 Max, int64& Out, FString& OutWhy)
{
    if (!Value.IsValid() || Value->Type == EJson::Null || Value->Type == EJson::None)
    {
        OutWhy = TEXT("null: an integer is required");
        return false;
    }
    if (Value->Type == EJson::String)
    {
        // A decimal string: exact over the whole int64 range (a JSON number is a double).
        const FString S = Value->AsString();
        const bool bNeg = S.StartsWith(TEXT("-"));
        const int32 First = bNeg || S.StartsWith(TEXT("+")) ? 1 : 0;
        if (S.Len() <= First || S.Len() - First > 19 + 1)
        {
            OutWhy = FString::Printf(TEXT("\"%s\" is not a decimal integer"), *S);
            return false;
        }
        uint64 M = 0;
        for (int32 I = First; I < S.Len(); ++I)
        {
            if (!FChar::IsDigit(S[I]) || M > (MAX_uint64 - uint64(S[I] - TEXT('0'))) / 10)
            {
                OutWhy = FString::Printf(TEXT("\"%s\" is not a decimal integer in range"), *S);
                return false;
            }
            M = M * 10 + uint64(S[I] - TEXT('0'));
        }
        const uint64 Limit = bNeg ? uint64(MAX_int64) + 1 : uint64(MAX_int64);
        if (M > Limit)
        {
            OutWhy = FString::Printf(TEXT("\"%s\" is out of the int64 range"), *S);
            return false;
        }
        Out = bNeg ? (M == uint64(MAX_int64) + 1 ? MIN_int64 : -int64(M)) : int64(M);
    }
    else if (Value->Type == EJson::Number)
    {
        // Review r5 #9: the number's token as the request sent it (the RPC reader keeps it, SCRpcJson::Parse; a value built
        // in code renders its double exactly), never a double it may have been rounded to: an integer literal only — a
        // fraction or an exponent is refused even when its value would be integral.
        FString Token;
        Value->TryGetString(Token);
        const bool bNeg = Token.StartsWith(TEXT("-"));
        const FString Digits = Token.Mid(bNeg ? 1 : 0);
        bool bLiteral = !Digits.IsEmpty() && Digits.Len() <= 20 && (Digits.Len() == 1 || Digits[0] != TEXT('0'));
        for (int32 I = 0; bLiteral && I < Digits.Len(); ++I) bLiteral = FChar::IsDigit(Digits[I]);
        if (!bLiteral)
        {
            OutWhy = FString::Printf(TEXT("%s is not an integer literal"), *Token);
            return false;
        }
        uint64 M = 0;
        for (int32 I = 0; I < Digits.Len(); ++I)
        {
            if (M > (MAX_uint64 - uint64(Digits[I] - TEXT('0'))) / 10)
            {
                OutWhy = FString::Printf(TEXT("%s is out of the int64 range"), *Token);
                return false;
            }
            M = M * 10 + uint64(Digits[I] - TEXT('0'));
        }
        if (M > (bNeg ? uint64(MAX_int64) + 1 : uint64(MAX_int64)))
        {
            OutWhy = FString::Printf(TEXT("%s is out of the int64 range"), *Token);
            return false;
        }
        Out = bNeg ? (M == uint64(MAX_int64) + 1 ? MIN_int64 : -int64(M)) : int64(M);
    }
    else
    {
        OutWhy = TEXT("not an integer (a number or a decimal string)");
        return false;
    }
    if (Out < Min || Out > Max)
    {
        OutWhy = FString::Printf(TEXT("%lld is out of range [%lld, %lld]"), (long long)Out, (long long)Min, (long long)Max);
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
