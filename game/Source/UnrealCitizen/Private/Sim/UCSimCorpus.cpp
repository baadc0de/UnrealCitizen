// WP-N1b: the DLL corpus runner (UCSimCorpus.h). The arbitration half follows crates/uc-conformance/src/arbitration.rs
// step for step (its submit, terminal, baseline and witness words), so both produce the same digests from the same ABI.
#include "Sim/UCSimCorpus.h"
#include "Sim/UCSimSession.h"
#include "Algo/AnyOf.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Hash/Blake3.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
using FObj = TSharedPtr<FJsonObject>;
using FArr = TArray<TSharedPtr<FJsonValue>>;

uint64 U64(const FObj& O, const TCHAR* Key, uint64 Default = 0)
{
    double V = 0;
    return O && O->TryGetNumberField(Key, V) ? uint64(V) : Default;
}
int64 I64(const FObj& O, const TCHAR* Key, int64 Default = 0)
{
    double V = 0;
    return O && O->TryGetNumberField(Key, V) ? int64(V) : Default;
}
FString S(const FObj& O, const TCHAR* Key)
{
    FString V;
    if (O) O->TryGetStringField(Key, V);
    return V;
}
bool Load(const FString& Path, TSharedPtr<FJsonValue>& Out, FString& Error)
{
    FString Text;
    if (!FFileHelper::LoadFileToString(Text, *Path))
    {
        Error = FString::Printf(TEXT("cannot read %s"), *Path);
        return false;
    }
    const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
    if (!FJsonSerializer::Deserialize(R, Out) || !Out)
    {
        Error = FString::Printf(TEXT("%s is not JSON"), *Path);
        return false;
    }
    return true;
}

FString Words(TConstArrayView<uint64> W)
{
    FBlake3 H;
    for (const uint64 V : W) H.Update(&V, sizeof(V)); // little-endian on both approved targets
    const FBlake3Hash D = H.Finalize();
    return UCSim::Hex(D.GetBytes());
}

// ------------------------------------------------------------------------------------------------ corpus logs (WP-F1)
/** An id or other u64 written as a decimal string (crates/uc-conformance writes them so; JSON numbers lose them). */
uint64 IdOf(const FObj& O, const TCHAR* Key)
{
    FString Text;
    uint64 V = 0;
    if (O && O->TryGetStringField(Key, Text) && UCSim::ParseId(Text, V)) return V;
    return U64(O, Key);
}
struct FToyCase
{
    FString Name;
    uint32 Ticks = 0;
    int32 RestoreAfter = 0; // 0: none
    TArray<UcCorpusCommand> Commands;
    /** The built-in content the case runs on, by pack digest (WP-F5: the world toy); absent: the toy. */
    bool bPack = false;
    uint8 Pack[32] = {};
};

/** A 64-digit lowercase hex digest. */
bool ParseDigest(const FString& Text, uint8 (&Out)[32])
{
    if (Text.Len() != 64) return false;
    // Either case, as the Rust reader (blake3's from_hex) accepts it (code review r7).
    auto Nibble = [](TCHAR C) -> int32 {
        return C >= TEXT('0') && C <= TEXT('9')   ? C - TEXT('0')
               : C >= TEXT('a') && C <= TEXT('f') ? C - TEXT('a') + 10
               : C >= TEXT('A') && C <= TEXT('F') ? C - TEXT('A') + 10
                                                  : -1;
    };
    for (int32 I = 0; I < 32; ++I)
    {
        const int32 Hi = Nibble(Text[2 * I]), Lo = Nibble(Text[2 * I + 1]);
        if (Hi < 0 || Lo < 0) return false;
        Out[I] = uint8(Hi << 4 | Lo);
    }
    return true;
}

/** The case's session config: the offline toy config, with the case's pack digest when it names one. */
UcConfig CaseConfig(const FToyCase& Case)
{
    UcConfig Config = UCSim::ToyConfig(UC_OFFLINE);
    if (Case.bPack) FMemory::Memcpy(Config.pack_digest, Case.Pack, sizeof(Case.Pack));
    return Config;
}
struct FToyEntity
{
    uint64 Entity = 0, Membership = 0, SeatHolder = 0;
    uint32 Generation = 0, Kind = 0, Frame = 0, SeatHolderGeneration = 0;
    int64 Pos[3] = {}, Sub[3] = {}, Vel[3] = {};
};
struct FToyTick
{
    uint64 Tick = 0;
    TArray<FToyEntity> Entities;
    FString State, Receipt, Admission;
};

/** A case of the corpus log, or why it is unreadable (Error names the case). `pack` absent (or null) is the toy; a present
 *  `pack` must be a 64-hex-digit digest: an empty one is an error, as in the Rust reader (code review r6). */
bool ParseCase(const FObj& O, FToyCase& Out, FString& Error)
{
    if (!O) return (Error = TEXT("unreadable case: not an object")), false;
    Out.Name = S(O, TEXT("name"));
    // The Rust reader's Case (deny_unknown_fields): exactly these keys, spelled exactly. FJsonObject's lookups ignore
    // case, so a key is compared here as written (code review r10: "Pack" is not "pack").
    for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : O->Values)
    {
        static const TCHAR* Known[] = {TEXT("name"), TEXT("ticks"), TEXT("restore_after"), TEXT("pack"), TEXT("commands")};
        if (!Algo::AnyOf(Known, [&](const TCHAR* K) { return Field.Key.Equals(K, ESearchCase::CaseSensitive); }))
            return (Error = FString::Printf(TEXT("case=%s unknown field '%s'"), *Out.Name, *Field.Key)), false;
    }
    Out.Ticks = uint32(U64(O, TEXT("ticks")));
    Out.RestoreAfter = int32(U64(O, TEXT("restore_after")));
    if (O->HasField(TEXT("pack")) && !O->HasTypedField<EJson::Null>(TEXT("pack")))
    {
        // A JSON string only: TryGetStringField would turn a number into its decimal text.
        FString Pack;
        if (!O->HasTypedField<EJson::String>(TEXT("pack")))
            return (Error = FString::Printf(TEXT("case=%s pack is not a JSON string"), *Out.Name)), false;
        if (!O->TryGetStringField(TEXT("pack"), Pack) || !ParseDigest(Pack, Out.Pack))
            return (Error = FString::Printf(TEXT("case=%s pack '%s' is not a 64-hex-digit digest"), *Out.Name, *Pack)), false;
        Out.bPack = true;
    }
    const FArr* Commands = nullptr;
    if (!O->TryGetArrayField(TEXT("commands"), Commands)) return (Error = FString::Printf(TEXT("case=%s has no commands"), *Out.Name)), false;
    for (const TSharedPtr<FJsonValue>& V : *Commands)
    {
        const FObj C = V->AsObject();
        const FArr* Payload = nullptr;
        if (!C || !C->TryGetArrayField(TEXT("payload"), Payload) || Payload->Num() != 12) return (Error = FString::Printf(TEXT("case=%s unreadable command"), *Out.Name)), false;
        UcCorpusCommand& K = Out.Commands.AddZeroed_GetRef();
        K.admit_after = U64(C, TEXT("admit_after"));
        UcCommandHeader& H = K.command.header;
        H.size = sizeof(UcCommand);
        H.version = uint32(U64(C, TEXT("version"), UC_ABI_VERSION));
        H.kind = uint32(U64(C, TEXT("kind")));
        H.frame = uint32(U64(C, TEXT("frame")));
        H.entity = IdOf(C, TEXT("lane"));
        H.generation = IdOf(C, TEXT("generation"));
        H.frame_epoch = IdOf(C, TEXT("frame_epoch"));
        H.authority_epoch = 1;
        H.source_seq = IdOf(C, TEXT("seq"));
        H.request_id = IdOf(C, TEXT("request"));
        H.target_tick = U64(C, TEXT("target_tick"));
        for (int32 I = 0; I < 12; ++I)
        {
            uint64 W = 0;
            if (!UCSim::ParseId((*Payload)[I]->AsString(), W)) return (Error = FString::Printf(TEXT("case=%s unreadable payload word"), *Out.Name)), false;
            K.command.payload.raw[I] = W;
        }
    }
    return true;
}

TArray<FToyTick> ParseExpected(const FArr& Rows)
{
    TArray<FToyTick> Out;
    for (const TSharedPtr<FJsonValue>& V : Rows)
    {
        const FObj R = V->AsObject();
        FToyTick& T = Out.AddDefaulted_GetRef();
        T.Tick = U64(R, TEXT("tick"));
        T.State = S(R, TEXT("state_hash"));
        T.Receipt = S(R, TEXT("receipt_hash"));
        T.Admission = S(R, TEXT("admission_hash"));
        const FArr* Entities = nullptr;
        if (R->TryGetArrayField(TEXT("entities"), Entities))
            for (const TSharedPtr<FJsonValue>& X : *Entities)
            {
                const FObj E = X->AsObject();
                FToyEntity& G = T.Entities.AddDefaulted_GetRef();
                G.Entity = IdOf(E, TEXT("entity"));
                G.Generation = uint32(U64(E, TEXT("generation")));
                G.Kind = uint32(U64(E, TEXT("kind")));
                G.Frame = uint32(U64(E, TEXT("frame")));
                G.Membership = IdOf(E, TEXT("membership"));
                G.SeatHolder = IdOf(E, TEXT("seat_holder"));
                G.SeatHolderGeneration = uint32(U64(E, TEXT("seat_holder_generation")));
                auto Triple = [&](const TCHAR* Key, int64 (&Into)[3]) {
                    const FArr* A = nullptr;
                    if (E->TryGetArrayField(Key, A) && A->Num() == 3)
                        for (int32 I = 0; I < 3; ++I) Into[I] = int64((*A)[I]->AsNumber());
                };
                // Positions near the i64 range are beyond a double's precision: the hashes are the exact check, these
                // fields only name a difference.
                Triple(TEXT("pos_mm"), G.Pos);
                Triple(TEXT("sub_mm"), G.Sub);
                Triple(TEXT("vel_mm_s"), G.Vel);
            }
    }
    return Out;
}

bool RunSegment(FUCSimSession& Session, TConstArrayView<UcCorpusCommand> Commands, uint32 Ticks, TArray<UcCorpusTick>& Rows, FString& Error)
{
    TArray<UcCorpusTick> Part;
    const uint32 Rc = Session.RunCorpus(Commands, Ticks, Part);
    if (Rc != UC_OK)
    {
        Error = FString::Printf(TEXT("uc_run_corpus returned %s"), UCSim::CodeName(Rc));
        return false;
    }
    Rows.Append(Part);
    return true;
}

bool ReplayToy(const FToyCase& Case, TArray<UcCorpusTick>& Rows, FString& Error)
{
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> First = FUCSimSession::Create(CaseConfig(Case), Code);
    if (!First)
    {
        Error = FString::Printf(TEXT("uc_create returned %s"), UCSim::CodeName(Code));
        return false;
    }
    if (Case.RestoreAfter <= 0) return RunSegment(*First, Case.Commands, Case.Ticks, Rows, Error);
    const uint32 Split = uint32(Case.RestoreAfter);
    if (Split >= Case.Ticks)
    {
        Error = TEXT("restore boundary outside the log");
        return false;
    }
    // Commands submitted before the boundary run in the first session; those still pending travel in the checkpoint.
    int32 At = 0;
    while (At < Case.Commands.Num() && Case.Commands[At].admit_after < Split) ++At;
    if (!RunSegment(*First, TConstArrayView<UcCorpusCommand>(Case.Commands.GetData(), At), Split, Rows, Error)) return false;
    TArray<uint8> Bytes;
    if (const uint32 Rc = First->Checkpoint(Bytes); Rc != UC_OK)
    {
        Error = FString::Printf(TEXT("uc_checkpoint returned %s"), UCSim::CodeName(Rc));
        return false;
    }
    First.Reset();
    TUniquePtr<FUCSimSession> Second = FUCSimSession::Create(CaseConfig(Case), Code);
    if (!Second)
    {
        Error = FString::Printf(TEXT("uc_create returned %s"), UCSim::CodeName(Code));
        return false;
    }
    if (const uint32 Rc = Second->Restore(Bytes); Rc != UC_OK)
    {
        Error = FString::Printf(TEXT("uc_restore returned %s"), UCSim::CodeName(Rc));
        return false;
    }
    return RunSegment(*Second, TConstArrayView<UcCorpusCommand>(Case.Commands.GetData() + At, Case.Commands.Num() - At), Case.Ticks - Split, Rows, Error);
}

/** After a digest mismatch: the same log one tick per call, reading each tick's publication, to name the first divergent
 *  entity and field the ABI view carries. */
FString Diagnose(const FToyCase& Case, const TArray<FToyTick>& Golden)
{
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> Session = FUCSimSession::Create(CaseConfig(Case), Code);
    if (!Session) return TEXT("field=create");
    FUCSimPublication P;
    int32 Next = 0;
    for (uint32 Tick = 1; Tick <= Case.Ticks && int32(Tick) <= Golden.Num(); ++Tick)
    {
        TArray<UcCorpusCommand> Due;
        while (Next < Case.Commands.Num() && Case.Commands[Next].admit_after == Tick - 1) Due.Add(Case.Commands[Next++]);
        TArray<UcCorpusTick> Row;
        if (Session->RunCorpus(Due, 1, Row) != UC_OK || Session->Read(UCSim::FreshCursor(), P) != UC_OK) return FString::Printf(TEXT("tick=%u field=abi"), Tick);
        const FToyTick& G = Golden[Tick - 1];
        for (int32 I = 0; I < G.Entities.Num() && I < P.Entities.Num(); ++I)
        {
            const FToyEntity& W = G.Entities[I];
            const UcEntityView& E = P.Entities[I];
            auto Field = [&](const TCHAR* Name, int64 Want, int64 Got) {
                return FString::Printf(TEXT("tick=%u entity=%llu field=%s expected=%lld actual=%lld"), Tick, (unsigned long long)W.Entity, Name, (long long)Want,
                                       (long long)Got);
            };
            if (W.Entity != E.entity) return Field(TEXT("entity"), int64(W.Entity), int64(E.entity));
            if (W.Generation != E.generation) return Field(TEXT("generation"), W.Generation, int64(E.generation));
            if (W.Frame != E.frame) return Field(TEXT("frame"), W.Frame, E.frame);
            if (W.Membership != E.membership_epoch) return Field(TEXT("membership"), int64(W.Membership), int64(E.membership_epoch));
            for (int32 A = 0; A < 3; ++A)
                if (W.Vel[A] != E.vel_mm_s[A]) return Field(TEXT("vel_mm_s"), W.Vel[A], E.vel_mm_s[A]);
            for (int32 A = 0; A < 3; ++A)
                if (W.Sub[A] != E.sub_mm[A]) return Field(TEXT("sub_mm"), W.Sub[A], E.sub_mm[A]);
            if (W.SeatHolder != E.seat_holder) return Field(TEXT("seat_holder"), int64(W.SeatHolder), int64(E.seat_holder));
        }
        if (G.Entities.Num() != P.Entities.Num())
            return FString::Printf(TEXT("tick=%u entity=all field=entities expected=%d actual=%d"), Tick, G.Entities.Num(), P.Entities.Num());
        const FString State = UCSim::Hex(P.Header.state_hash);
        if (State != G.State) return FString::Printf(TEXT("tick=%u entity=all field=state_hash"), Tick);
    }
    return TEXT("field=receipts_or_admissions (digest only)");
}

/** The first divergence of a case from its witnesses, or empty. */
FString CompareToy(const FToyCase& Case, const TArray<UcCorpusTick>& Rows, const TArray<FToyTick>& Golden)
{
    for (int32 I = 0; I < FMath::Max(Rows.Num(), Golden.Num()); ++I)
    {
        if (!Rows.IsValidIndex(I) || !Golden.IsValidIndex(I))
            return FString::Printf(TEXT("tick=%d entity=all field=tick expected_ticks=%d actual_ticks=%d"), I + 1, Golden.Num(), Rows.Num());
        const UcCorpusTick& R = Rows[I];
        const FToyTick& G = Golden[I];
        if (R.tick != G.Tick) return FString::Printf(TEXT("tick=%llu entity=all field=tick expected=%llu"), (unsigned long long)R.tick, (unsigned long long)G.Tick);
        const FString State = UCSim::Hex(R.state_hash), Receipt = UCSim::Hex(R.receipt_hash), Admission = UCSim::Hex(R.admission_hash);
        if (State != G.State || Receipt != G.Receipt || Admission != G.Admission)
            return FString::Printf(TEXT("%s (state expected=%s actual=%s receipt expected=%s actual=%s admission expected=%s actual=%s)"), *Diagnose(Case, Golden),
                                   *G.State, *State, *G.Receipt, *Receipt, *G.Admission, *Admission);
    }
    return FString();
}

// ------------------------------------------------------------------------------------------------ arbitration traces
using FResKey = TPair<uint32, uint64>;
bool KeyLess(const FResKey& A, const FResKey& B) { return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value; }

bool KindKey(const FString& Kind, uint64 Actor, FResKey& Out)
{
    if (Kind == TEXT("seat")) Out = {UC_SEAT, 17};
    else if (Kind == TEXT("pad")) Out = {UC_PAD, 17};
    else if (Kind == TEXT("garage")) Out = {UC_GARAGE, 17};
    else if (Kind == TEXT("door")) Out = {UC_DOOR, 17};
    else if (Kind == TEXT("flight")) Out = {UC_FLIGHT_CONTROL, 4};
    else if (Kind == TEXT("pose")) Out = {UC_POSE, Actor};
    else return false;
    return true;
}

/** The registrar and its three clients (actors 1 and 2 submit; 3 observes), torn down in that order. */
struct FFixture
{
    uint64 Token = 0;
    TArray<TUniquePtr<FUCSimSession>> Clients;
    bool Open(FString& Error)
    {
        UcSeatSpec Seat = UCSim::Record<UcSeatSpec>();
        Seat.seat = 17;
        Seat.ship = 4;
        Seat.pilot = 1;
        if (const uint32 Rc = UCSim::Api()->registrar_create(1, &Seat, 1, &Token); Rc != UC_OK)
        {
            Error = FString::Printf(TEXT("uc_registrar_create returned %s"), UCSim::CodeName(Rc));
            return false;
        }
        for (uint64 Actor = 1; Actor <= 3; ++Actor)
        {
            uint32 Code = 0;
            TUniquePtr<FUCSimSession> C = FUCSimSession::Create(UCSim::ToyConfig(UC_OFFLINE, Token, Actor), Code);
            if (!C)
            {
                Error = FString::Printf(TEXT("uc_create(actor %llu) returned %s"), (unsigned long long)Actor, UCSim::CodeName(Code));
                return false;
            }
            Clients.Add(MoveTemp(C));
        }
        return true;
    }
    ~FFixture()
    {
        Clients.Reset();
        if (Token) UCSim::Api()->registrar_destroy(Token);
    }
    bool Read(int32 Client, const FResKey& Key, uint64 Actor, uint64 Request, UcGrantView& Out, FString& Error) const
    {
        if (const uint32 Rc = Clients[Client]->GrantRead(Key.Key, Key.Value, Actor, Request, Out); Rc != UC_OK)
        {
            Error = FString::Printf(TEXT("uc_grant_read returned %s"), UCSim::CodeName(Rc));
            return false;
        }
        return true;
    }
};

bool SameView(const UcGrantView& A, const UcGrantView& B) { return FMemory::Memcmp(&A, &B, sizeof(UcGrantView)) == 0; }
bool SameAdmission(const UcGrantAdmission& A, const UcGrantAdmission& B) { return FMemory::Memcmp(&A, &B, sizeof(UcGrantAdmission)) == 0; }

#define UC_FIELD(TickV, Entity, Name, Expected, Actual)                                                                                      \
    if ((Expected) != (Actual))                                                                                                              \
    {                                                                                                                                        \
        Error = FString::Printf(TEXT("tick=%llu entity=%s field=%s expected=%lld actual=%lld"), (unsigned long long)(TickV), *FString(Entity), \
                                TEXT(Name), (long long)(Expected), (long long)(Actual));                                                     \
        return false;                                                                                                                        \
    }

bool ReplayArbitration(const FObj& Case, const FArr& Golden, TArray<FString>& Lines, int32& Ticks, FString& Error)
{
    const FString Name = S(Case, TEXT("name")), Kind = S(Case, TEXT("kind"));
    FFixture F;
    if (!F.Open(Error)) return false;
    TMap<FResKey, UcGrantAdmission> Admissions;
    TArray<FResKey> Watched;
    auto Watch = [&](const FResKey& K) {
        if (!Watched.Contains(K))
        {
            Watched.Add(K);
            Watched.Sort(KeyLess);
        }
    };
    FResKey K;
    if (!KindKey(Kind, 1, K))
    {
        Error = TEXT("unknown kind");
        return false;
    }
    Watch(K);
    if (Kind == TEXT("seat"))
    {
        KindKey(TEXT("flight"), 1, K);
        Watch(K);
    }
    const FArr* Rounds = nullptr;
    if (!Case->TryGetArrayField(TEXT("rounds"), Rounds)) return (Error = TEXT("no rounds")), false;
    UC_FIELD(0, TEXT("all"), "tick_count", int64(Golden.Num()), int64(Rounds->Num()));
    for (int32 Index = 0; Index < Rounds->Num(); ++Index)
    {
        const uint64 Tick = uint64(Index) + 1;
        const FObj G = Golden[Index]->AsObject();
        UC_FIELD(Tick, TEXT("all"), "tick", int64(U64(G, TEXT("tick"))), int64(Tick));
        const FArr& Orders = (*Rounds)[Index]->AsArray();
        TArray<uint64> Receipts;
        auto OrderKey = [&](const FObj& O, FResKey& Out) {
            const FString Target = S(O, TEXT("target"));
            return KindKey(Target.IsEmpty() ? Kind : Target, U64(O, TEXT("actor")), Out);
        };
        for (const TSharedPtr<FJsonValue>& V : Orders)
        {
            const FObj O = V->AsObject();
            const uint64 Actor = U64(O, TEXT("actor")), Id = U64(O, TEXT("id"));
            FResKey Key;
            if (!OrderKey(O, Key)) return (Error = TEXT("unknown target")), false;
            const FString Op = S(O, TEXT("op"));
            UcGrantCommand Cmd = UCSim::Record<UcGrantCommand>();
            Cmd.kind = Key.Key;
            Cmd.resource = Key.Value;
            Cmd.request_id = Id;
            Cmd.epoch = U64(O, TEXT("epoch"));
            Cmd.operation = Op == TEXT("claim") ? UC_CLAIM : Op == TEXT("release") ? UC_RELEASE : UC_USE;
            Cmd.value = I64(O, TEXT("value"));
            if (Actor != 1 && Actor != 2) return (Error = TEXT("unknown corpus actor")), false;
            UcGrantAdmission A;
            if (const uint32 Rc = F.Clients[int32(Actor - 1)]->GrantSubmit(Cmd, A); Rc != UC_OK)
                return (Error = FString::Printf(TEXT("uc_grant_submit returned %s"), UCSim::CodeName(Rc))), false;
            if (A.code != UC_ACCEPTED || A.actor != Actor || A.request_id != Id)
                return (Error = FString::Printf(TEXT("tick=%llu entity=%llu field=admission code=%u"), (unsigned long long)Tick, (unsigned long long)Actor, A.code)), false;
            const FResKey Request(uint32(Actor), Id);
            if (const UcGrantAdmission* Prior = Admissions.Find(Request); Prior && !SameAdmission(*Prior, A))
                return (Error = FString::Printf(TEXT("tick=%llu entity=%llu field=retry"), (unsigned long long)Tick, (unsigned long long)Actor)), false;
            Admissions.Add(Request, A);
            Receipts.Append({uint64(Key.Key), Key.Value, A.actor, A.request_id, A.tick, A.epoch, A.due_tick, uint64(A.code)});
            Watch(Key);
        }
        for (const TUniquePtr<FUCSimSession>& C : F.Clients)
            if (const uint32 Rc = C->Step(1); Rc != UC_OK) return (Error = FString::Printf(TEXT("uc_step returned %s"), UCSim::CodeName(Rc))), false;
        for (const TSharedPtr<FJsonValue>& V : Orders)
        {
            const FObj O = V->AsObject();
            const uint64 Actor = U64(O, TEXT("actor")), Id = U64(O, TEXT("id"));
            FResKey Key;
            OrderKey(O, Key);
            // A dropped acknowledgement: the observer recovers the identical terminal.
            const int32 Client = O->HasTypedField<EJson::Boolean>(TEXT("drop_ack")) && O->GetBoolField(TEXT("drop_ack")) ? 2 : int32(Actor - 1);
            UcGrantView View;
            if (!F.Read(Client, Key, Actor, Id, View, Error)) return false;
            const uint32 Want = S(O, TEXT("outcome")) == TEXT("granted") ? UC_GRANTED : UC_DENIED;
            if (View.actor != Actor || View.request_id != Id || View.terminal != Want || View.terminal_epoch != U64(O, TEXT("terminal_epoch")) ||
                View.effective_tick != U64(O, TEXT("effective_tick")))
                return (Error = FString::Printf(TEXT("tick=%llu entity=%llu field=terminal request=%llu terminal=%u epoch=%llu effective=%llu"), (unsigned long long)Tick,
                                                (unsigned long long)Actor, (unsigned long long)Id, View.terminal, (unsigned long long)View.terminal_epoch,
                                                (unsigned long long)View.effective_tick)),
                       false;
            Receipts.Append({View.actor, View.request_id, uint64(View.terminal), View.terminal_epoch, View.effective_tick});
            if (View.flight_ship != 0) Receipts.Append({View.flight_ship, View.flight_epoch});
        }
        TArray<uint64> State{Tick};
        const FArr& Leases = G->GetArrayField(TEXT("leases"));
        const FArr& Poses = G->GetArrayField(TEXT("poses"));
        UC_FIELD(Tick, TEXT("all"), "lease_count", int64(Leases.Num()), int64(Watched.Num()));
        for (int32 L = 0; L < Watched.Num(); ++L)
        {
            const FResKey& Key = Watched[L];
            const FObj Lease = Leases[L]->AsObject();
            const FString Id = FString::Printf(TEXT("%llu"), (unsigned long long)Key.Value);
            UC_FIELD(Tick, Id, "lease.kind", int64(U64(Lease, TEXT("kind"))), int64(Key.Key));
            UC_FIELD(Tick, Id, "lease.id", int64(U64(Lease, TEXT("id"))), int64(Key.Value));
            for (uint64 Actor = 1; Actor <= 2; ++Actor)
            {
                const FObj Pose = Poses[int32(Actor - 1)]->AsObject();
                UcGrantView V, V0, V1;
                if (!F.Read(2, Key, Actor, 0, V, Error) || !F.Read(0, Key, Actor, 0, V0, Error) || !F.Read(1, Key, Actor, 0, V1, Error)) return false;
                if (V.tick != Tick || !SameView(V0, V) || !SameView(V1, V))
                    return (Error = FString::Printf(TEXT("tick=%llu entity=%llu field=baseline resource=(%u, %llu)"), (unsigned long long)Tick, (unsigned long long)Actor,
                                                    Key.Key, (unsigned long long)Key.Value)),
                           false;
                UC_FIELD(Tick, Id, "lease.holder", int64(U64(Lease, TEXT("holder"))), int64(V.holder));
                UC_FIELD(Tick, Id, "lease.epoch", int64(U64(Lease, TEXT("epoch"))), int64(V.epoch));
                UC_FIELD(Tick, Id, "lease.expires", int64(U64(Lease, TEXT("expires"))), int64(V.expires));
                UC_FIELD(Tick, Id, "lease.value", I64(Lease, TEXT("value")), V.value);
                const FString A = FString::Printf(TEXT("%llu"), (unsigned long long)Actor);
                UC_FIELD(Tick, A, "pose.seat", int64(U64(Pose, TEXT("seat"))), int64(V.seat));
                UC_FIELD(Tick, A, "pose.frame", int64(U64(Pose, TEXT("frame"))), int64(V.frame));
                UC_FIELD(Tick, A, "pose.epoch", int64(U64(Pose, TEXT("epoch"))), int64(V.pose_epoch));
                UC_FIELD(Tick, A, "pose.movement", int64(U64(Pose, TEXT("movement"))), int64(V.movement));
                UC_FIELD(Tick, A, "pose.x_mm", I64(Pose, TEXT("x_mm")), V.x_mm);
                State.Append({uint64(Key.Key), Key.Value, Actor, V.holder, V.epoch, V.expires, uint64(V.value), V.seat, V.frame, V.pose_epoch,
                              uint64(V.movement), uint64(V.x_mm)});
            }
        }
        const FString StateHash = Words(State), ReceiptHash = Words(Receipts);
        if (StateHash != S(G, TEXT("state_hash")) || ReceiptHash != S(G, TEXT("receipt_hash")))
            return (Error = FString::Printf(TEXT("tick=%llu entity=all field=%s expected=%s actual=%s"), (unsigned long long)Tick,
                                            StateHash != S(G, TEXT("state_hash")) ? TEXT("state_hash") : TEXT("receipt_hash"),
                                            StateHash != S(G, TEXT("state_hash")) ? *S(G, TEXT("state_hash")) : *S(G, TEXT("receipt_hash")),
                                            StateHash != S(G, TEXT("state_hash")) ? *StateHash : *ReceiptHash)),
                   false;
        Lines.Add(FString::Printf(TEXT("%s %llu %s %s"), *Name, (unsigned long long)Tick, *StateHash, *ReceiptHash));
        ++Ticks;
    }
    return true;
}
#undef UC_FIELD
} // namespace

namespace UCSimCorpus
{
FString DefaultDir() { return UCSim::LibraryDir() / TEXT("ucsim-corpus"); }

bool ConfigOfCase(const FString& CaseJson, UcConfig& Out, FString& Error)
{
    TSharedPtr<FJsonObject> O;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(CaseJson), O) || !O) return (Error = TEXT("a case is a JSON object")), false;
    FToyCase Case;
    if (!ParseCase(O, Case, Error)) return false;
    Out = CaseConfig(Case);
    return true;
}

bool WorldToyConfig(const FString& Dir, UcConfig& Out, FString& Error)
{
    TSharedPtr<FJsonValue> Cases;
    if (!Load(Dir / TEXT("log.json"), Cases, Error)) return false;
    for (const TSharedPtr<FJsonValue>& V : Cases->AsArray())
    {
        FToyCase Case;
        if (!ParseCase(V->AsObject(), Case, Error)) return false;
        if (Case.bPack)
        {
            Out = CaseConfig(Case);
            return true;
        }
    }
    Error = TEXT("no corpus case names a built-in pack");
    return false;
}

FUCSimCorpusResult Run(const FString& Dir)
{
    FUCSimCorpusResult Out;
    Out.Dir = Dir;
    Out.Build = UCSim::BuildIdentity();
    const double Start = FPlatformTime::Seconds();
    const UcApi* Api = UCSim::Api();
    if (!Api)
    {
        Out.Errors.Add(FString::Printf(TEXT("ucsim ABI negotiation returned %s"), UCSim::CodeName(UCSim::ApiCode())));
        return Out;
    }
    const UcConfig Toy = Api->toy_config;
    Out.Lines.Add(FString::Printf(TEXT("rules=%u rules_digest=%s pack_digest=%s"), Toy.rules_version, *UCSim::Hex(Toy.rules_digest), *UCSim::Hex(Toy.pack_digest)));
    TSharedPtr<FJsonValue> Cases, Expected, Perturbed, Arbitration, ArbitrationExpected;
    FString Error;
    if (!Load(Dir / TEXT("log.json"), Cases, Error) || !Load(Dir / TEXT("expected.json"), Expected, Error) ||
        !Load(Dir / TEXT("perturbed.json"), Perturbed, Error) || !Load(Dir / TEXT("arbitration.json"), Arbitration, Error) ||
        !Load(Dir / TEXT("arbitration-expected.json"), ArbitrationExpected, Error))
    {
        Out.Errors.Add(Error);
        return Out;
    }
    const FObj Golden = Expected->AsObject();
    TSet<FString> Played;
    auto Toy1 = [&](const FObj& CaseObj, FString& OutError, TArray<FString>* Lines) -> bool {
        FToyCase Case;
        if (!ParseCase(CaseObj, Case, OutError)) return false;
        const FArr* Rows = nullptr;
        if (!Golden->TryGetArrayField(Case.Name, Rows)) return (OutError = FString::Printf(TEXT("case=%s missing witnesses"), *Case.Name)), false;
        const TArray<FToyTick> G = ParseExpected(*Rows);
        TArray<UcCorpusTick> Trace;
        FString E;
        if (!ReplayToy(Case, Trace, E) || !(E = CompareToy(Case, Trace, G)).IsEmpty())
            return (OutError = FString::Printf(TEXT("case=%s %s build=%s"), *Case.Name, *E, *Out.Build)), false;
        if (Lines)
        {
            Played.Add(Case.Name);
            for (const UcCorpusTick& R : Trace)
                Lines->Add(FString::Printf(TEXT("%s %llu %s %s %s"), *Case.Name, (unsigned long long)R.tick, *UCSim::Hex(R.state_hash), *UCSim::Hex(R.receipt_hash),
                                           *UCSim::Hex(R.admission_hash)));
            Out.Ticks += Trace.Num();
            ++Out.Cases;
        }
        return true;
    };
    for (const TSharedPtr<FJsonValue>& V : Cases->AsArray())
        if (FString E; !Toy1(V->AsObject(), E, &Out.Lines)) Out.Errors.Add(E);
    for (const auto& [Name, Value] : Golden->Values)
        if (!Played.Contains(FString(Name))) Out.Errors.Add(FString::Printf(TEXT("unplayed case %s"), *FString(Name)));
    // The negative control must diverge (uc-bot --perturbed exits 1 naming tick 2).
    if (FString E; Toy1(Perturbed->AsObject(), E, nullptr)) Out.Errors.Add(TEXT("perturbed case was not detected"));
    else Out.Perturbed = E;
    const FObj ArbitrationGolden = ArbitrationExpected->AsObject();
    TSet<FString> PlayedTraces;
    for (const TSharedPtr<FJsonValue>& V : Arbitration->AsArray())
    {
        const FObj Case = V->AsObject();
        const FString Name = S(Case, TEXT("name"));
        const FArr* Rows = nullptr;
        if (!ArbitrationGolden->TryGetArrayField(Name, Rows))
        {
            Out.Errors.Add(FString::Printf(TEXT("missing arbitration golden %s"), *Name));
            continue;
        }
        PlayedTraces.Add(Name);
        FString E;
        if (!ReplayArbitration(Case, *Rows, Out.Lines, Out.Ticks, E)) Out.Errors.Add(FString::Printf(TEXT("case=%s %s build=%s"), *Name, *E, *Out.Build));
        else ++Out.Cases;
    }
    if (PlayedTraces.Num() != ArbitrationGolden->Values.Num()) Out.Errors.Add(TEXT("unplayed arbitration goldens"));
    Out.bPass = Out.Errors.IsEmpty() && !Out.Perturbed.IsEmpty() && Out.Perturbed.Contains(TEXT("tick=2"));
    if (!Out.Perturbed.IsEmpty() && !Out.Perturbed.Contains(TEXT("tick=2"))) Out.Errors.Add(TEXT("perturbed case diverged elsewhere than tick 2"));
    Out.Lines.Add(FString::Printf(TEXT("PASS %d cases %d ticks"), Out.Cases, Out.Ticks));
    if (!Out.bPass) Out.Lines.Pop();
    Out.Seconds = FPlatformTime::Seconds() - Start;
    return Out;
}
} // namespace UCSimCorpus
