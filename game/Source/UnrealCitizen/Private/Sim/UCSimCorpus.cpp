// WP-N1b: the DLL corpus runner (UCSimCorpus.h). The arbitration half follows crates/uc-conformance/src/arbitration.rs
// step for step (its submit, terminal, baseline and witness words), so both produce the same digests from the same ABI.
#include "Sim/UCSimCorpus.h"
#include "Sim/UCSimSession.h"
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

// ------------------------------------------------------------------------------------------------ toy input logs
struct FToyCase
{
    FString Name;
    uint32 Ticks = 0;
    int32 RestoreAfter = 0; // 0: none
    TArray<UcCommand> Commands;
};
struct FToyBody
{
    uint64 Entity = 0;
    int64 X = 0, Vx = 0;
    uint64 Seat = 0;
};
struct FToyReceipt
{
    uint64 Entity = 0, Request = 0, Tick = 0;
    uint32 Code = 0;
};
struct FToyTick
{
    uint64 Tick = 0;
    TArray<FToyBody> Bodies;
    TArray<FToyReceipt> Receipts;
    FString State, Receipt;
};

bool ParseCase(const FObj& O, FToyCase& Out)
{
    if (!O) return false;
    Out.Name = S(O, TEXT("name"));
    Out.Ticks = uint32(U64(O, TEXT("ticks")));
    Out.RestoreAfter = int32(U64(O, TEXT("restore_after")));
    const FArr* Commands = nullptr;
    if (!O->TryGetArrayField(TEXT("commands"), Commands)) return false;
    for (const TSharedPtr<FJsonValue>& V : *Commands)
    {
        const FObj C = V->AsObject();
        const uint64 Request = U64(C, TEXT("request"));
        uint32 Kind = 0;
        int64 Delta = 0;
        const TSharedPtr<FJsonValue> Action = C->TryGetField(TEXT("action"));
        if (!Action) return false;
        if (Action->Type == EJson::String) Kind = Action->AsString() == TEXT("claim") ? UC_CLAIM : Action->AsString() == TEXT("release") ? UC_RELEASE : 0;
        else if (const FObj A = Action->AsObject(); A && A->HasField(TEXT("thrust")))
        {
            Kind = UC_THRUST;
            Delta = I64(A, TEXT("thrust"));
        }
        if (!Kind) return false;
        // Each request is also its actor's source sequence (WP-N2 "Running the replay gate").
        Out.Commands.Add(UCSim::Command(Kind, U64(C, TEXT("entity")), Request, Request, U64(C, TEXT("tick")), Delta));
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
        const FArr* Bodies = nullptr;
        if (R->TryGetArrayField(TEXT("bodies"), Bodies))
            for (const TSharedPtr<FJsonValue>& B : *Bodies)
                T.Bodies.Add({U64(B->AsObject(), TEXT("entity")), I64(B->AsObject(), TEXT("x_mm")), I64(B->AsObject(), TEXT("vx_mm_s")),
                              U64(B->AsObject(), TEXT("seat_owner"))});
        const FArr* Receipts = nullptr;
        if (R->TryGetArrayField(TEXT("receipts"), Receipts))
            for (const TSharedPtr<FJsonValue>& X : *Receipts)
                T.Receipts.Add({U64(X->AsObject(), TEXT("entity")), U64(X->AsObject(), TEXT("request_id")), U64(X->AsObject(), TEXT("tick")),
                                uint32(U64(X->AsObject(), TEXT("code")))});
    }
    return Out;
}

/** One segment through uc_run_corpus; false with the code on failure. */
bool RunSegment(FUCSimSession& Session, TConstArrayView<UcCommand> Commands, uint32 Ticks, TArray<UcCorpusTick>& Rows, FString& Error)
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
    TUniquePtr<FUCSimSession> First = FUCSimSession::Create(UC_OFFLINE, Code);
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
    int32 At = 0;
    while (At < Case.Commands.Num() && Case.Commands[At].header.target_tick <= Split) ++At;
    if (!RunSegment(*First, TConstArrayView<UcCommand>(Case.Commands.GetData(), At), Split, Rows, Error)) return false;
    // The restore boundary: after the named tick, before the next admission, in a fresh offline session.
    TArray<uint8> Bytes;
    if (const uint32 Rc = First->Checkpoint(Bytes); Rc != UC_OK)
    {
        Error = FString::Printf(TEXT("uc_checkpoint returned %s"), UCSim::CodeName(Rc));
        return false;
    }
    First.Reset();
    TUniquePtr<FUCSimSession> Second = FUCSimSession::Create(UC_OFFLINE, Code);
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
    return RunSegment(*Second, TConstArrayView<UcCommand>(Case.Commands.GetData() + At, Case.Commands.Num() - At), Case.Ticks - Split, Rows, Error);
}

/** After a digest mismatch: the same log one tick per call, reading each tick's publication, to name the first divergent
 *  entity and field the ABI view carries (the signed travel remainder is only in the digest). */
FString Diagnose(const FToyCase& Case, const TArray<FToyTick>& Golden)
{
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> Session = FUCSimSession::Create(UC_OFFLINE, Code);
    if (!Session) return TEXT("field=create");
    FUCSimPublication P;
    int32 Next = 0;
    for (uint32 Tick = 1; Tick <= Case.Ticks && int32(Tick) <= Golden.Num(); ++Tick)
    {
        TArray<UcCommand> Due;
        while (Next < Case.Commands.Num() && Case.Commands[Next].header.target_tick == Tick) Due.Add(Case.Commands[Next++]);
        TArray<UcCorpusTick> Row;
        if (Session->RunCorpus(Due, 1, Row) != UC_OK || Session->Read(UCSim::FreshCursor(), P) != UC_OK) return FString::Printf(TEXT("tick=%u field=abi"), Tick);
        const FToyTick& G = Golden[Tick - 1];
        for (int32 I = 0; I < G.Bodies.Num() && I < P.Entities.Num(); ++I)
        {
            const FToyBody& B = G.Bodies[I];
            const UcEntityView& E = P.Entities[I];
            auto Field = [&](const TCHAR* Name, int64 Want, int64 Got) {
                return FString::Printf(TEXT("tick=%u entity=%llu field=%s expected=%lld actual=%lld"), Tick, (unsigned long long)B.Entity, Name, (long long)Want,
                                       (long long)Got);
            };
            if (B.Entity != E.entity) return Field(TEXT("entity"), int64(B.Entity), int64(E.entity));
            if (B.X != E.x_mm) return Field(TEXT("x_mm"), B.X, E.x_mm);
            if (B.Vx != E.vx_mm_s) return Field(TEXT("vx_mm_s"), B.Vx, E.vx_mm_s);
            if (B.Seat != E.seat_owner) return Field(TEXT("seat_owner"), int64(B.Seat), int64(E.seat_owner));
        }
        if (G.Receipts.Num() != P.Receipts.Num()) return FString::Printf(TEXT("tick=%u entity=all field=receipts expected=%d actual=%d"), Tick, G.Receipts.Num(), P.Receipts.Num());
        for (int32 I = 0; I < G.Receipts.Num(); ++I)
        {
            const FToyReceipt& R = G.Receipts[I];
            const UcReceipt& X = P.Receipts[I];
            if (R.Entity != X.entity || R.Request != X.request_id || R.Tick != X.tick || R.Code != X.code)
                return FString::Printf(TEXT("tick=%u entity=%llu field=receipt request=%llu expected_code=%u actual_code=%u"), Tick, (unsigned long long)R.Entity,
                                       (unsigned long long)R.Request, R.Code, X.code);
        }
    }
    return TEXT("field=remainder (digest only)");
}

/** The first divergence of a toy case from its witnesses, or empty. */
FString CompareToy(const FToyCase& Case, const TArray<UcCorpusTick>& Rows, const TArray<FToyTick>& Golden)
{
    for (int32 I = 0; I < FMath::Max(Rows.Num(), Golden.Num()); ++I)
    {
        if (!Rows.IsValidIndex(I) || !Golden.IsValidIndex(I))
            return FString::Printf(TEXT("tick=%d entity=all field=tick expected_ticks=%d actual_ticks=%d"), I + 1, Golden.Num(), Rows.Num());
        const UcCorpusTick& R = Rows[I];
        const FToyTick& G = Golden[I];
        if (R.tick != G.Tick) return FString::Printf(TEXT("tick=%llu entity=all field=tick expected=%llu"), (unsigned long long)R.tick, (unsigned long long)G.Tick);
        const FString State = UCSim::Hex(R.state_hash), Receipt = UCSim::Hex(R.receipt_hash);
        if (State != G.State || Receipt != G.Receipt)
            return FString::Printf(TEXT("%s (state expected=%s actual=%s receipt expected=%s actual=%s)"), *Diagnose(Case, Golden), *G.State, *State, *G.Receipt,
                                   *Receipt);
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
    if (!Load(Dir / TEXT("cases.json"), Cases, Error) || !Load(Dir / TEXT("expected.json"), Expected, Error) ||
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
        if (!ParseCase(CaseObj, Case)) return (OutError = TEXT("unreadable case")), false;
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
                Lines->Add(FString::Printf(TEXT("%s %llu %s %s"), *Case.Name, (unsigned long long)R.tick, *UCSim::Hex(R.state_hash), *UCSim::Hex(R.receipt_hash)));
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
