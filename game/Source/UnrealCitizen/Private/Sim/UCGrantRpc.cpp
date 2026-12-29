// WP-N5b: the /grants routes of the RPC harness (WP-H1 extension, docs/work-packages/WP-H1-rpc-harness.md): the game
// instance's arbiter state and counts, a resource's view, the persistent keys of the scene, a raw request (tests: an
// old-epoch command after a handoff), and the dropped-acknowledgement injection.
#include "Sim/UCSimGame.h"
#include "SCRpcExtension.h"

#if SC_WITH_RPC
#include "SCFirstPersonCharacter.h"
#include "SCGarageSubsystem.h"
#include "SCGrants.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Sim/UCGrantSubsystem.h"
#include "Engine/World.h"

namespace
{
using FObj = TSharedRef<FJsonObject>;
FObj Fail(const FString& Why)
{
    FObj O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("ok"), false);
    O->SetStringField(TEXT("error"), Why);
    return O;
}
FObj Okay(FObj O)
{
    O->SetBoolField(TEXT("ok"), true);
    return O;
}
FString Str(const TSharedPtr<FJsonObject>& B, const TCHAR* Key)
{
    FString S;
    return B && B->TryGetStringField(Key, S) ? S : FString();
}
FString Hex(uint64 V) { return FString::Printf(TEXT("%016llx"), (unsigned long long)V); }
bool Kind(const FString& Name, ESCGrantKind& Out)
{
    // Every kind the interactions use (review r4 #15: a registered ship's seats, doors and lifts are ship_seat, ship_door,
    // ship_lift under its handle).
    for (ESCGrantKind K : {ESCGrantKind::Seat, ESCGrantKind::Door, ESCGrantKind::Pad, ESCGrantKind::Garage, ESCGrantKind::Lift, ESCGrantKind::ShipSeat,
                           ESCGrantKind::ShipDoor, ESCGrantKind::ShipLift})
        if (Name.Equals(SCGrants::KindName(K), ESearchCase::IgnoreCase)) return (Out = K), true;
    return false;
}
bool Id(const TSharedPtr<FJsonObject>& B, uint64& Out) { return UCSimGame::ResourceId(B, Out); }
} // namespace

/** What /grants/drop_ack reaches of the arbiter's private calls. */
struct FUCGrantRouteEntry
{
    static void DropNextAcks(UUCGrantSubsystem& G, int32 N) { G.DropNextAcks(N); }
};

/** Ids are 64-bit: sent as 16 hex digits (JSON numbers lose them). */
bool UCSimGame::ResourceId(const TSharedPtr<FJsonObject>& B, uint64& Out)
{
    // Review r9 #20: the whole string is hexadecimal digits, at most 16 (a valid prefix never addresses another resource).
    Out = 0;
    const FString S = Str(B, TEXT("id"));
    if (S.IsEmpty() || S.Len() > 16) return false;
    for (const TCHAR C : S)
        if (!FChar::IsHexDigit(C)) return false;
    Out = FCString::Strtoui64(*S, nullptr, 16);
    return Out != 0;
}

namespace
{

class FGrantRpc final : public ISCRpcExtension
{
public:
    void Routes(TMap<FString, FRoute>& Out) override
    {
        Out.Add(TEXT("/grants/state"), [](const TSharedPtr<FJsonObject>&, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCGrantSubsystem* G = UUCGrantSubsystem::Get(Host.World());
            if (!G) return Reply(Fail(TEXT("no grant subsystem (-UCNoGrants, or the immediate arbiter)")));
            FObj O = G->StateJson();
            const USCViewerSubsystem* V = USCViewerSubsystem::Get(Host.World());
            if (const ASCFirstPersonCharacter* P = V ? V->GetFirstPerson() : nullptr)
            {
                const FSCSeatGrantState S = P->GetSeatGrant();
                FObj Seat = MakeShared<FJsonObject>();
                Seat->SetBoolField(TEXT("held"), S.bHeld);
                Seat->SetStringField(TEXT("seat"), Hex(S.Seat));
                Seat->SetStringField(TEXT("seat_kind"), SCGrants::KindName(S.SeatKind));
                Seat->SetBoolField(TEXT("pilot"), S.bPilot);
                Seat->SetNumberField(TEXT("pose_epoch"), double(S.PoseEpoch));
                Seat->SetStringField(TEXT("flight_ship"), Hex(S.FlightShip));
                Seat->SetNumberField(TEXT("flight_epoch"), double(S.FlightEpoch));
                Seat->SetNumberField(TEXT("tick"), double(S.Tick));
                Seat->SetNumberField(TEXT("claims"), S.Claims);
                Seat->SetNumberField(TEXT("denials"), S.Denials);
                Seat->SetNumberField(TEXT("losses"), S.Losses);
                Seat->SetStringField(TEXT("focused"), Hex(P->GetFocusedSeatId())); // the key a claim of it uses (review r4 #15)
                O->SetObjectField(TEXT("seat"), Seat);
            }
            Reply(Okay(O));
        });
        Out.Add(TEXT("/grants/view"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCGrantSubsystem* G = UUCGrantSubsystem::Get(Host.World());
            ESCGrantKind K;
            uint64 Resource = 0;
            if (!G) return Reply(Fail(TEXT("no grant subsystem")));
            if (!Kind(Str(B, TEXT("kind")), K) || !Id(B, Resource)) return Reply(Fail(TEXT("kind (seat|door|pad|garage|lift|ship_seat|ship_door|ship_lift) and id (hex) are required")));
            // Review r5 #13: a read that did not happen (busy, closed, a terminal code) is an error, never a zero view.
            uint32 Code = UC_OK;
            FObj View = G->ViewJson(K, Resource, Code);
            if (Code != UC_OK)
            {
                FObj E = Fail(FString::Printf(TEXT("the registrar read returned %s"), UCSim::CodeName(Code)));
                E->SetStringField(TEXT("code"), UCSim::CodeName(Code));
                return Reply(E);
            }
            Reply(Okay(View));
        });
        Out.Add(TEXT("/grants/keys"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            // The persistent ids of this scene, as each game instance maps them: fleet (entity), the bay, ships and doors.
            UWorld* World = Host.World();
            FObj O = MakeShared<FJsonObject>();
            if (const USCGarageSubsystem* Garage = USCGarageSubsystem::Get(World))
            {
                if (const FString Entity = Str(B, TEXT("entity")); !Entity.IsEmpty()) O->SetStringField(TEXT("fleet"), Hex(Garage->FleetKey(Entity).Id));
                if (FSCGrantKey Pad; Garage->BayKey(Pad)) O->SetStringField(TEXT("bay"), Hex(Pad.Id));
            }
            TArray<TSharedPtr<FJsonValue>> Ships;
            if (const USCViewerSubsystem* V = USCViewerSubsystem::Get(World))
                for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
                    if (const ASCVehicle* Ship = I.Actor.Get())
                    {
                        FObj S = MakeShared<FJsonObject>();
                        S->SetNumberField(TEXT("instance"), I.Id);
                        S->SetStringField(TEXT("entity"), I.Entity);
                        const uint64 ShipId = SCGrants::ShipId(*Ship);
                        S->SetStringField(TEXT("ship"), Hex(ShipId));
                        // The keys the interactions use (review r4 #15): a registered ship's under its handle (ship_door,
                        // ship_lift), else the request-path ids (door, lift).
                        TArray<TSharedPtr<FJsonValue>> Doors, Lifts;
                        for (int32 D = 0; D < Ship->Doors.Num(); ++D) Doors.Add(MakeShared<FJsonValueString>(Hex(SCGrants::DoorKey(*Ship, D).Id)));
                        for (int32 L = 0; L < Ship->Lifts.Num(); ++L) Lifts.Add(MakeShared<FJsonValueString>(Hex(SCGrants::LiftKey(*Ship, L).Id)));
                        S->SetArrayField(TEXT("doors"), Doors);
                        S->SetStringField(TEXT("door_kind"), SCGrants::KindName(Ship->Doors.Num() ? SCGrants::DoorKey(*Ship, 0).Kind : ESCGrantKind::Door));
                        S->SetArrayField(TEXT("lifts"), Lifts);
                        S->SetStringField(TEXT("lift_kind"), SCGrants::KindName(Ship->Lifts.Num() ? SCGrants::LiftKey(*Ship, 0).Kind : ESCGrantKind::Lift));
                        S->SetNumberField(TEXT("handle"), double(Ship->RegisteredHandle())); // review r10 #5
                        Ships.Add(MakeShared<FJsonValueObject>(S));
                    }
            O->SetArrayField(TEXT("ships"), Ships);
            Reply(Okay(O));
        });
        Out.Add(TEXT("/grants/submit"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            // A raw request (tests): kind, id, op (claim|release|use|renew), epoch (default: the observed one), value. With
            // wait the answer comes with its terminal outcome.
            UUCGrantSubsystem* G = UUCGrantSubsystem::Get(Host.World());
            ESCGrantKind K;
            uint64 Resource = 0;
            if (!G || !G->IsOpen()) return Reply(Fail(TEXT("no grant session")));
            if (!Kind(Str(B, TEXT("kind")), K) || !Id(B, Resource)) return Reply(Fail(TEXT("kind (seat|door|pad|garage|lift|ship_seat|ship_door|ship_lift) and id (hex) are required")));
            const FString Op = Str(B, TEXT("op")).ToLower();
            const uint32 Operation = Op == TEXT("claim") ? UC_CLAIM : Op == TEXT("release") ? UC_RELEASE : Op == TEXT("use") ? UC_USE : Op == TEXT("renew") ? UC_RENEW : Op == TEXT("set") ? UC_SET : 0;
            if (!Operation) return Reply(Fail(TEXT("op: claim, release, use, renew or set")));
            // Review r8: the integers through the one reader (UCSimGame::UnsignedField / IntegerField).
            uint64 Epoch = 0;
            int64 Value = 0;
            FString Error;
            FSCGrantView V;
            if (!B || !B->HasField(TEXT("epoch")))
            {
                // Review r10 #9 (I4): the fence from a read that succeeded, never a zero standing in for a failed one.
                if (!G->Read({K, Resource}, V)) return Reply(Fail(TEXT("the resource's state did not read: no observed epoch to submit at")));
                Epoch = V.Epoch;
            }
            else if (!UCSimGame::UnsignedField(B, TEXT("epoch"), MAX_uint64, 0, Epoch, Error)) return Reply(Fail(Error));
            if (!UCSimGame::IntegerField(B, TEXT("value"), MIN_int64, MAX_int64, 0, Value, Error)) return Reply(Fail(Error));
            // Review r6 #10: the reply is bound to the request's own answer, which the arbiter delivers exactly once: its
            // decision, or "session closed" (unknown) when its session closes or fails first.
            struct FSettle
            {
                bool bDone = false;
                FSCGrantOutcome O;
            };
            const TSharedRef<FSettle> Settle = MakeShared<FSettle>();
            // Review r8 #9, r9 #12: what the reply reports is the decision's immutable receipt, carried in the queued completion
            // (admitted, both admission ticks, the registrar's own terminal): history eviction, before or after delivery,
            // changes nothing.
            const uint64 Request = G->Submit(K, Resource, Operation, Epoch, Value, [Settle](const FSCGrantOutcome& O) {
                Settle->bDone = true;
                Settle->O = O;
            });
            if (!Request) return Reply(Fail(TEXT("not queued")));
            bool bWait = false;
            if (B) B->TryGetBoolField(TEXT("wait"), bWait);
            // No record of it after the submit: it was answered already (no session, the admission gate, rejected at its
            // admission), and that answer comes at the next delivery point: the reply waits for it and tells it as it is.
            if (!G->FindRecord(Request)) bWait = true;
            const TWeakObjectPtr<UUCGrantSubsystem> WeakG = G;
            auto Answer = [WeakG, Request, Settle]() -> TSharedPtr<FJsonObject> {
                const UUCGrantSubsystem* G = WeakG.Get();
                if (Settle->bDone && Settle->O.bUnknown)
                {
                    FObj E = Fail(TEXT("its session closed or failed before the answer"));
                    E->SetNumberField(TEXT("status"), 409);
                    E->SetNumberField(TEXT("request_id"), double(Request));
                    // The registrar may have decided it all the same, too late to act on.
                    E->SetStringField(TEXT("terminal"), Settle->O.RegistrarTerminal ? FString(UCSim::DispositionName(Settle->O.RegistrarTerminal)) : FString(TEXT("none")));
                    return E;
                }
                const FUCGrantRecord* R = G ? G->FindRecord(Request) : nullptr;
                FObj O = MakeShared<FJsonObject>();
                O->SetNumberField(TEXT("request_id"), double(Request));
                if (Settle->bDone && (Settle->O.bRefusedLocally || Settle->O.AdmissionCode))
                {
                    // Review r10 #7, #8 (I4): nothing was decided: a local refusal (the admission gate), or a submission
                    // rejected before admission. No registrar terminal, never "denied".
                    FObj E = Fail(Settle->O.bRefusedLocally ? TEXT("refused locally: the ship's placement takes no new work")
                                                            : *FString::Printf(TEXT("rejected before admission: %s"), UCSim::CodeName(Settle->O.AdmissionCode)));
                    E->SetNumberField(TEXT("request_id"), double(Request));
                    E->SetBoolField(TEXT("refused_locally"), Settle->O.bRefusedLocally);
                    E->SetStringField(TEXT("terminal"), TEXT("none"));
                    if (Settle->O.AdmissionCode) E->SetStringField(TEXT("admission_error"), UCSim::CodeName(Settle->O.AdmissionCode));
                    return E;
                }
                if (Settle->bDone)
                {
                    // Review r7 #15: decided: the reply comes from the settled answer itself (its record may have left the
                    // bounded history), the admission ticks added while the record is still there.
                    // Review r8 #9: every field from the settlement (captured at delivery), never the history read now.
                    const FSCGrantOutcome& D = Settle->O;
                    O->SetBoolField(TEXT("admitted"), D.bAdmitted);
                    O->SetNumberField(TEXT("admission_tick"), double(D.AdmissionTick));
                    O->SetNumberField(TEXT("due_tick"), double(D.DueTick));
                    // A local refusal (the admission gate, review r9 #18) has no registrar terminal and says so.
                    O->SetStringField(TEXT("terminal"), D.RegistrarTerminal ? FString(UCSim::DispositionName(D.RegistrarTerminal)) : FString(TEXT("none")));
                    O->SetBoolField(TEXT("refused_locally"), D.bRefusedLocally);
                    O->SetBoolField(TEXT("superseded"), D.bSuperseded);
                    O->SetNumberField(TEXT("terminal_epoch"), double(D.Epoch));
                    O->SetNumberField(TEXT("effective_tick"), double(D.Tick));
                    O->SetNumberField(TEXT("holder"), double(D.Holder));
                    return Okay(O);
                }
                if (!R) return Fail(TEXT("the request has no record (its session closed)"));
                O->SetBoolField(TEXT("admitted"), R->bAdmitted);
                O->SetNumberField(TEXT("admission_tick"), double(R->Admission.tick));
                O->SetNumberField(TEXT("due_tick"), double(R->Admission.due_tick));
                O->SetStringField(TEXT("terminal"), UCSim::DispositionName(R->Terminal));
                O->SetNumberField(TEXT("terminal_epoch"), double(R->View.terminal_epoch));
                O->SetNumberField(TEXT("effective_tick"), double(R->View.effective_tick));
                O->SetNumberField(TEXT("holder"), double(R->View.holder));
                return Okay(O);
            };
            if (!bWait)
            {
                // A submit that met a terminal code (its session failing) gets no decision: not ok, not a record's state.
                if (G->IsFailing()) return Reply(Fail(TEXT("its session is failing: no decision will come")));
                return Reply(Answer());
            }
            Host.Defer(TEXT("/grants/submit"), 10.0, [WeakG, Settle, Answer](bool bTimedOut) -> TSharedPtr<FJsonObject> {
                if (!WeakG.IsValid()) return Fail(TEXT("the grant subsystem went away"));
                if (Settle->bDone) return Answer(); // settled once: decided, or its session closed
                return bTimedOut ? TSharedPtr<FJsonObject>(Fail(TEXT("no terminal outcome in time"))) : nullptr;
            });
        });
        Out.Add(TEXT("/grants/drop_ack"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCGrantSubsystem* G = UUCGrantSubsystem::Get(Host.World());
            if (!G) return Reply(Fail(TEXT("no grant subsystem")));
            int64 N = 1;
            FString Error;
            if (!UCSimGame::IntegerField(B, TEXT("count"), 0, MAX_int32, 1, N, Error)) return Reply(Fail(Error));
            FUCGrantRouteEntry::DropNextAcks(*G, int32(N));
            Reply(Okay(MakeShared<FJsonObject>()));
        });
    }
    void Snapshot(UWorld* World, FJsonObject& State) const override
    {
        const UUCGrantSubsystem* G = UUCGrantSubsystem::Get(World);
        if (!G || !G->IsOpen()) return;
        FObj O = MakeShared<FJsonObject>();
        O->SetNumberField(TEXT("actor"), double(G->Actor()));
        O->SetNumberField(TEXT("tick"), double(G->RegistrarTick()));
        O->SetNumberField(TEXT("granted"), G->Counts().Granted);
        O->SetNumberField(TEXT("denied"), G->Counts().Denied);
        O->SetNumberField(TEXT("duplicate_terminals"), G->Counts().DuplicateTerminals);
        State.SetObjectField(TEXT("grants"), O);
    }
    void Scan(UWorld* World, const FJsonObject&, TSet<FString>& Found) const override
    {
        if (const UUCGrantSubsystem* G = UUCGrantSubsystem::Get(World))
        {
            if (G->Counts().DuplicateTerminals > 0) Found.Add(TEXT("grant_duplicate_terminal"));
            if (G->HasFailed()) Found.Add(TEXT("grant_session_failed")); // fail closed: exclusive actions are refused
        }
    }
};
} // namespace
#endif // SC_WITH_RPC

namespace UCSimGame
{
void RegisterGrantRpc()
{
#if SC_WITH_RPC
    SCRpcExtensions::Add(TEXT("Grants"), MakeShared<FGrantRpc>());
#endif
}
void UnregisterGrantRpc()
{
#if SC_WITH_RPC
    SCRpcExtensions::Remove(TEXT("Grants"));
#endif
}
} // namespace UCSimGame
