// WP-N1b: the /sim routes of the RPC harness (WP-H1 extension, docs/work-packages/WP-H1-rpc-harness.md): submit a toy
// command, wait for its terminal receipt or a tick, read the session's state and hashes, the Scheduling gate's input
// driver, stalls and metrics, the debug view, a session restart, and the replay corpus through the DLL.
#include "Sim/UCSimGame.h"
#include "Sim/UCCanon.h"
#include "Sim/UCSimSubsystem.h"

/** Review r10 #1: the RPC routes' entry owner, defined only here: the three lifecycle routes make their entry with its key. */
struct FUCSimRouteEntry
{
    static UUCSimSubsystem::FLifecycleKey Key() { return UUCSimSubsystem::FLifecycleKey(); }
    static bool Pin(UUCSimSubsystem& S, uint64 Entity, uint64 Request) { return S.PinRequest(Entity, Request); }
    static void Unpin(UUCSimSubsystem& S, uint64 Entity, uint64 Request) { S.UnpinRequest(Entity, Request); }
};
#include "SCRpcExtension.h"
#include "Dom/JsonObject.h"
#include "Sim/UCSimSession.h"

bool UCSimGame::IntegerField(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, int64 Min, int64 Max, int64 Default, int64& Out, FString& Error)
{
    const TSharedPtr<FJsonValue> V = Body ? Body->TryGetField(Key) : nullptr;
    if (!V)
    {
        Out = Default;
        return true;
    }
    FString Why;
    if (UCCanon::FRpcPoseParser::Integer(V, Min, Max, Out, Why)) return true;
    Error = FString::Printf(TEXT("%s: %s"), Key, *Why);
    return false;
}

bool UCSimGame::UnsignedField(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, uint64 Max, uint64 Default, uint64& Out, FString& Error)
{
    const TSharedPtr<FJsonValue> V = Body ? Body->TryGetField(Key) : nullptr;
    if (!V)
    {
        Out = Default;
        return true;
    }
    FString Why;
    if (UCCanon::FRpcPoseParser::Unsigned(V, Max, Out, Why)) return true;
    Error = FString::Printf(TEXT("%s: %s"), Key, *Why);
    return false;
}

bool UCSimGame::EntityId(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, uint64 Default, uint64& Out, FString& Error)
{
    // An id is a decimal string (a JSON number is not taken as one), read by the one reader.
    const TSharedPtr<FJsonValue> V = Body ? Body->TryGetField(Key) : nullptr;
    if (V && V->Type == EJson::Number)
    {
        Error = FString::Printf(TEXT("%s: an id is a decimal string (\"2\"), not a number"), Key);
        return false;
    }
    return UnsignedField(Body, Key, MAX_uint64, Default, Out, Error);
}

#if SC_WITH_RPC
#include "SCRpcJson.h"
#include "Sim/UCSimCorpus.h"
#include "Sim/UCSimSubsystem.h"
#include "SCViewerSubsystem.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

using namespace SCRpcJson;

namespace
{
TSharedRef<FJsonObject> Fail(const FString& Why)
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("ok"), false);
    O->SetStringField(TEXT("error"), Why);
    return O;
}
TSharedRef<FJsonObject> Okay(TSharedRef<FJsonObject> O)
{
    O->SetBoolField(TEXT("ok"), true);
    return O;
}
double Num(const TSharedPtr<FJsonObject>& B, const TCHAR* Key, double Default)
{
    double V = Default;
    FString S;
    if (B && B->TryGetNumberField(Key, V)) return V;
    if (B && B->TryGetStringField(Key, S) && !S.IsEmpty()) return FCString::Atod(*S); // GET ?key=value
    return Default;
}
FString Str(const TSharedPtr<FJsonObject>& B, const TCHAR* Key, const FString& Default = FString())
{
    FString S;
    return B && B->TryGetStringField(Key, S) ? S : Default;
}
bool Flag(const TSharedPtr<FJsonObject>& B, const TCHAR* Key, bool Default)
{
    bool V = Default;
    FString S;
    if (B && B->TryGetBoolField(Key, V)) return V;
    if (B && B->TryGetStringField(Key, S)) return S == TEXT("1") || S.Equals(TEXT("true"), ESearchCase::IgnoreCase);
    return Default;
}
class FSimRpc final : public ISCRpcExtension
{
public:
    void Routes(TMap<FString, FRoute>& Out) override
    {
        Out.Add(TEXT("/sim/state"), [](const TSharedPtr<FJsonObject>&, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S) return Reply(Fail(TEXT("no simulation subsystem")));
            Reply(Okay(S->StateJson()));
        });
        Out.Add(TEXT("/sim/submit"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S || !S->HasSession()) return Reply(Fail(TEXT("no simulation session")));
            const FString Kind = Str(B, TEXT("kind"), TEXT("thrust"));
            const uint32 K = Kind == TEXT("thrust") ? UC_THRUST : Kind == TEXT("claim") ? UC_CLAIM : Kind == TEXT("release") ? UC_RELEASE : 0;
            if (!K) return Reply(Fail(TEXT("kind: thrust, claim or release")));
            UcAdmission A = UCSim::Record<UcAdmission>();
            uint64 Request = 0;
            uint64 Entity = 0;
            FString IdError;
            if (!UCSimGame::EntityId(B, TEXT("entity"), 1, Entity, IdError)) return Reply(Fail(IdError));
            uint64 Target = 0;
            int64 Delta = 0;
            if (!UCSimGame::UnsignedField(B, TEXT("target_tick"), MAX_uint64, 0, Target, IdError) || !UCSimGame::IntegerField(B, TEXT("delta"), MIN_int64, MAX_int64, 0, Delta, IdError))
                return Reply(Fail(IdError));
            const uint32 Rc = S->Submit(K, Entity, Delta, Target, A, Request);
            if (Rc != UC_OK) return Reply(Fail(FString::Printf(TEXT("uc_submit returned %s"), UCSim::CodeName(Rc))));
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetBoolField(TEXT("ok"), A.code == UC_ACCEPTED);
            if (A.code != UC_ACCEPTED) O->SetStringField(TEXT("error"), FString::Printf(TEXT("not admitted: %s"), UCSim::DispositionName(A.code)));
            O->SetStringField(TEXT("entity"), UCSim::IdString(Entity));
            O->SetNumberField(TEXT("request_id"), double(Request));
            O->SetNumberField(TEXT("generation"), double(S->Generation()));
            O->SetStringField(TEXT("admission"), UCSim::DispositionName(A.code));
            O->SetNumberField(TEXT("admission_tick"), double(A.tick));
            O->SetNumberField(TEXT("admitted_ns"), double(A.admitted_ns));
            if (const FUCSimRequest* Q = S->FindRequest(Entity, Request)) O->SetNumberField(TEXT("target_tick"), double(Q->TargetTick));
            Reply(O);
        });
        // WP-F9 §3.6: ad hoc ships at canonical poses (the caller is an input source, logged as such; never an Unreal
        // transform). {vehicle, frame, pos_mm: [x, y, z], orientation: [x, y, z, w] at 2^30 (all zeros: identity), id?
        // (decimal string), rows?: [{kind: seat|door|lift, index, pilot}]} -> {session_epoch, placement, id}.
        Out.Add(TEXT("/sim/ship/create"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S || !S->HasSession()) return Reply(Fail(TEXT("no simulation session")));
            // Review r4 #12: every integer of the body through the one parser (type, integrality and range checked); the pose
            // is parsed once, and logged from what was parsed.
            FString Error;
            const TOptional<UCCanon::FCallerPose> Pose = UCCanon::FRpcPoseParser::Parse(B, Error);
            if (!Pose) return Reply(Fail(Error));
            int64 Frame = 0;
            if (const TSharedPtr<FJsonValue> F = B ? B->TryGetField(TEXT("frame")) : nullptr)
                if (FString Why; !UCCanon::FRpcPoseParser::Integer(F, 0, MAX_uint32, Frame, Why)) return Reply(Fail(TEXT("frame: ") + Why));
            const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
            TArray<UcShipResource> Rows;
            const bool bRows = B && B->TryGetArrayField(TEXT("rows"), A);
            if (bRows)
                for (const TSharedPtr<FJsonValue>& V : *A)
                {
                    const TSharedPtr<FJsonObject> R = V->AsObject();
                    if (!R) return Reply(Fail(TEXT("rows: objects")));
                    UcShipResource Row = UCSim::Record<UcShipResource>();
                    const FString Kind = Str(R, TEXT("kind"), TEXT("seat"));
                    Row.kind = Kind == TEXT("seat") ? UC_SHIP_SEAT : Kind == TEXT("door") ? UC_SHIP_DOOR : Kind == TEXT("lift") ? UC_SHIP_LIFT : 0;
                    int64 Index = 0;
                    if (const TSharedPtr<FJsonValue> I = R->TryGetField(TEXT("index")))
                        if (FString Why; !UCCanon::FRpcPoseParser::Integer(I, 0, MAX_uint32, Index, Why)) return Reply(Fail(TEXT("rows: index: ") + Why));
                    Row.index = uint32(Index);
                    Row.pilot = Flag(R, TEXT("pilot"), false) ? 1 : 0;
                    Rows.Add(Row);
                }
            uint64 Requested = 0;
            if (!UCSimGame::EntityId(B, TEXT("id"), 0, Requested, Error)) return Reply(Fail(Error));
            uint64 Id = 0;
            const FString Vehicle = Str(B, TEXT("vehicle"));
            UE_LOG(LogTemp, Log, TEXT("UCSIM_SHIP_CREATE input=rpc vehicle=%s frame=%lld pos_mm=(%lld,%lld,%lld)"), *Vehicle, (long long)Frame,
                   (long long)Pose->PosMm()[0], (long long)Pose->PosMm()[1], (long long)Pose->PosMm()[2]);
            // Typed provenance (§5): the vehicle and frame from the content queries, the pose from the parser only.
            const TOptional<UCCanon::FCanonContent> V = UCCanon::FContentReader::Vehicle(*S->GetSession(), Vehicle);
            const TOptional<UCCanon::FCanonContent> F = UCCanon::FContentReader::Frame(*S->GetSession(), uint32(Frame));
            if (!V || !F) return Reply(Fail(!V ? TEXT("no such vehicle") : TEXT("no such content frame")));
            // An Unreal actor presents it when the vehicle has a prepared level (actor: false opts out; ue_cm places it).
            TOptional<FTransform> At;
            if (Flag(B, TEXT("actor"), !USCViewerSubsystem::CookedShipLevel(V->Id()).IsEmpty()))
            {
                FVector Where = FVector::ZeroVector;
                if (B && B->TryGetArrayField(TEXT("ue_cm"), A) && A->Num() == 3) Where = FVector((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber());
                At = FTransform(Where);
            }
            uint64 Token = 0;
            {
                UUCSimSubsystem::FLifecycleEntry Entry(*S, FUCSimRouteEntry::Key(), TEXT("/sim/ship/create")); // review r9 (S1): an allowed caller
                Token = S->PlaceShipTyped(*V, *F, *Pose, bRows ? &Rows : nullptr, Requested, At, Flag(B, TEXT("fail_actor"), false), Error, Id);
            }
            if (!Token) return Reply(Fail(Error));
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetStringField(TEXT("session_epoch"), UCSim::IdString(S->SessionEpoch()));
            O->SetStringField(TEXT("placement"), UCSim::IdString(Token));
            O->SetStringField(TEXT("id"), UCSim::IdString(Id));
            Reply(Okay(O));
        });
        // {session_epoch, placement} (decimal strings): teardown; another epoch's reference, or a token that resolves to
        // nothing (Gone, Failed), is refused with status 409 and submits nothing. A placement whose create is still on its way
        // is accepted: it is destroyed as soon as that is decided.
        Out.Add(TEXT("/sim/ship/destroy"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S) return Reply(Fail(TEXT("no simulation subsystem")));
            uint64 Epoch = 0, Token = 0;
            FString Error;
            if (!UCSimGame::EntityId(B, TEXT("session_epoch"), 0, Epoch, Error) || !UCSimGame::EntityId(B, TEXT("placement"), 0, Token, Error))
                return Reply(Fail(Error));
            bool bStarted = false, bHalted = false;
            {
                UUCSimSubsystem::FLifecycleEntry Entry(*S, FUCSimRouteEntry::Key(), TEXT("/sim/ship/destroy")); // review r9 (S1): an allowed caller
                bStarted = S->DestroyShip(Epoch, Token, Error, &bHalted);
            }
            if (!bStarted)
            {
                // Review r10 #6 (I4): a halt (the teardown observed a terminal error) is the session's, not a stale reference.
                TSharedRef<FJsonObject> O = Fail(Error);
                O->SetNumberField(TEXT("status"), bHalted ? 503 : 409);
                O->SetBoolField(TEXT("halted"), bHalted);
                return Reply(O);
            }
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetStringField(TEXT("placement"), UCSim::IdString(Token));
            Reply(Okay(O));
        });
        Out.Add(TEXT("/sim/wait"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S || !S->HasSession()) return Reply(Fail(TEXT("no simulation session")));
            uint64 Entity = 0;
            FString IdError;
            if (!UCSimGame::EntityId(B, TEXT("entity"), 1, Entity, IdError)) return Reply(Fail(IdError));
            uint64 Request = 0, Tick = 0;
            if (!UCSimGame::UnsignedField(B, TEXT("request"), MAX_uint64, 0, Request, IdError) || !UCSimGame::UnsignedField(B, TEXT("tick"), MAX_uint64, 0, Tick, IdError))
                return Reply(Fail(IdError));
            if (!Request && !Tick) return Reply(Fail(TEXT("request (+ entity) or tick is needed")));
            if (Request && !S->FindRequest(Entity, Request)) return Reply(Fail(TEXT("not a request of this game instance")));
            const double Start = FPlatformTime::Seconds();
            // Tied to this session generation: after a restart the same ids name another session's requests.
            const uint64 Generation = S->Generation();
            TWeakObjectPtr<UUCSimSubsystem> Weak = S;
            // Review r9 #17 (I4): the request stays pinned (not evicted at capacity) for exactly the deferred wait's life: the pin
            // is released when the wait's closure goes, answered or dropped unanswered by the server's stop, and only in the
            // session generation it pinned in (r7 #14: a replacement's map is never touched).
            struct FWaitPin
            {
                TWeakObjectPtr<UUCSimSubsystem> Sim;
                uint64 Entity = 0, Request = 0, Generation = 0;
                ~FWaitPin()
                {
                    if (UUCSimSubsystem* S = Sim.Get(); S && Request && S->Generation() == Generation) FUCSimRouteEntry::Unpin(*S, Entity, Request);
                }
            };
            const TSharedRef<FWaitPin> Pin = MakeShared<FWaitPin>();
            if (Request && FUCSimRouteEntry::Pin(*S, Entity, Request))
            {
                Pin->Sim = S;
                Pin->Entity = Entity;
                Pin->Request = Request;
                Pin->Generation = Generation;
            }
            // A receipt or tick is seen at the latch of a later frame (the request was made at this one).
            Host.Defer(TEXT("/sim/wait"), Num(B, TEXT("timeout_s"), 10), [Weak, Entity, Request, Tick, Start, Generation, Pin](bool bTimedOut) -> TSharedPtr<FJsonObject> {
                UUCSimSubsystem* Sim = Weak.Get();
                if (!Sim) return Fail(TEXT("the session went away"));
                if (Sim->Generation() != Generation)
                {
                    // Review r7 #14: the request map is the replacement's now (reset at its adoption, its ids from one again):
                    // this wait's pin went with the old map, and the replacement's records are not touched.
                    return Fail(FString::Printf(TEXT("the session was restarted (generation %llu, now %llu)"), (unsigned long long)Generation,
                                                (unsigned long long)Sim->Generation()));
                }
                // Review r6 #10: settled once when its session closed (a fatal close keeps the generation) or is failing.
                if (!Sim->HasSession() || Sim->IsFailPending())
                {
                    return Fail(FString::Printf(TEXT("its session closed (generation %llu%s)"), (unsigned long long)Generation,
                                                Sim->IsFailPending() ? TEXT(", failing") : TEXT("")));
                }
                const FUCSimRequest* Q = Request ? Sim->FindRequest(Entity, Request) : nullptr;
                const bool bReached = Request ? (Q && Q->Terminals > 0) : uint64(Sim->View().Tick) >= Tick;
                if (!bReached && !bTimedOut) return nullptr;
                // A receipt lost across a publication-history gap is reported as such, not as a result.
                const bool bUnknown = Q && Q->Terminal == UCSim::OutcomeUnknown;
                TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
                O->SetBoolField(TEXT("ok"), bReached && !bUnknown);
                if (!bReached) O->SetStringField(TEXT("error"), TEXT("timed out"));
                else if (bUnknown) O->SetStringField(TEXT("error"), TEXT("outcome unknown: its receipt fell out of the publication history (resync)"));
                O->SetNumberField(TEXT("waited_ms"), (FPlatformTime::Seconds() - Start) * 1000.0);
                O->SetNumberField(TEXT("tick"), double(Sim->View().Tick));
                O->SetStringField(TEXT("state_hash"), Sim->View().StateHash);
                if (Q)
                {
                    O->SetNumberField(TEXT("request_id"), double(Q->Request));
                    O->SetStringField(TEXT("terminal"), UCSim::DispositionName(Q->Terminal));
                    O->SetNumberField(TEXT("terminal_tick"), double(Q->TerminalTick));
                    O->SetNumberField(TEXT("target_tick"), double(Q->TargetTick));
                }
                return O;
            });
        });
        Out.Add(TEXT("/sim/driver"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S) return Reply(Fail(TEXT("no simulation subsystem")));
            const bool bOn = Flag(B, TEXT("on"), true);
            if (S->SetDriver(bOn) != bOn) return Reply(Fail(TEXT("the scheduling driver runs on the toy session only (-UCSimToy, no bundle)")));
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetBoolField(TEXT("driver"), S->IsDriving());
            Reply(Okay(O));
        });
        Out.Add(TEXT("/sim/metrics"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S) return Reply(Fail(TEXT("no simulation subsystem")));
            if (Str(B, TEXT("action")) == TEXT("reset"))
            {
                S->ResetMetrics();
                return Reply(Okay(MakeShared<FJsonObject>()));
            }
            Reply(Okay(S->MetricsJson()));
        });
        Out.Add(TEXT("/sim/stall"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S) return Reply(Fail(TEXT("no simulation subsystem")));
            int64 Count = 1;
            FString Error;
            if (!UCSimGame::IntegerField(B, TEXT("count"), 0, MAX_int32, 1, Count, Error)) return Reply(Fail(Error));
            S->ScheduleStalls(Num(B, TEXT("ms"), 100), int32(Count), Num(B, TEXT("every_s"), 1));
            Reply(Okay(MakeShared<FJsonObject>()));
        });
        Out.Add(TEXT("/sim/debug"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S) return Reply(Fail(TEXT("no simulation subsystem")));
            TOptional<FVector> At;
            const TArray<TSharedPtr<FJsonValue>>* P = nullptr;
            if (B && B->TryGetArrayField(TEXT("at"), P) && P->Num() == 3) At = FVector((*P)[0]->AsNumber(), (*P)[1]->AsNumber(), (*P)[2]->AsNumber()) * 100.0;
            S->SetDebug(Flag(B, TEXT("on"), true), At, Num(B, TEXT("scale"), 1));
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetBoolField(TEXT("debug"), S->DebugActor() != nullptr);
            Reply(Okay(O));
        });
        Out.Add(TEXT("/sim/restart"), [](const TSharedPtr<FJsonObject>&, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S) return Reply(Fail(TEXT("no simulation subsystem")));
            bool bOpened = false;
            {
                UUCSimSubsystem::FLifecycleEntry Entry(*S, FUCSimRouteEntry::Key(), TEXT("/sim/restart")); // review r9 (S1): an allowed caller
                bOpened = S->Restart();
            }
            if (!bOpened) return Reply(Fail(TEXT("the session did not open")));
            Reply(Okay(S->StateJson()));
        });
        Out.Add(TEXT("/sim/corpus"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost&, const ISCRpcHost::FReply& Reply) {
            const FUCSimCorpusResult R = UCSimCorpus::Run(Str(B, TEXT("dir"), UCSimCorpus::DefaultDir()));
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetBoolField(TEXT("ok"), R.bPass);
            O->SetBoolField(TEXT("pass"), R.bPass);
            if (!R.bPass) O->SetStringField(TEXT("error"), R.Errors.IsEmpty() ? FString(TEXT("failed")) : R.Errors[0]);
            O->SetField(TEXT("lines"), Strings(R.Lines));
            O->SetField(TEXT("errors"), Strings(R.Errors));
            O->SetStringField(TEXT("perturbed"), R.Perturbed);
            O->SetNumberField(TEXT("cases"), R.Cases);
            O->SetNumberField(TEXT("ticks"), R.Ticks);
            O->SetNumberField(TEXT("seconds"), R.Seconds);
            O->SetStringField(TEXT("build"), R.Build);
            O->SetStringField(TEXT("dir"), R.Dir);
            Reply(O);
        });
    }
    void Snapshot(UWorld* World, FJsonObject& State) const override
    {
        const UUCSimSubsystem* S = UUCSimSubsystem::Get(World);
        if (!S || !S->HasSession()) return;
        TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetNumberField(TEXT("epoch"), double(S->Epoch()));
        O->SetNumberField(TEXT("tick"), double(S->View().Tick));
        O->SetNumberField(TEXT("serial"), double(S->View().Serial));
        O->SetStringField(TEXT("state_hash"), S->View().StateHash);
        O->SetNumberField(TEXT("torn"), S->TornViews());
        O->SetNumberField(TEXT("resyncs"), S->Resyncs());
        O->SetStringField(TEXT("terminal_error"), UCSim::CodeName(S->TerminalError()));
        // WP-F5 §2.6: frame ids and the published quaternion words (a spinning body turns between publications).
        O->SetArrayField(TEXT("frames"), UCSim::FramesJson(S->View().Frames));
        // WP-F6 §8.1: every ship's quantum drive, a function of its stored state.
        O->SetArrayField(TEXT("quantum"), UCSim::QuantumJson(S->View().Quantums));
        State.SetObjectField(TEXT("sim"), O);
    }
    void Scan(UWorld* World, const FJsonObject&, TSet<FString>& Found) const override
    {
        if (const UUCSimSubsystem* S = UUCSimSubsystem::Get(World))
        {
            if (S->TornViews() > 0) Found.Add(TEXT("sim_torn_view"));
            if (S->TerminalError() != 0) Found.Add(TEXT("sim_terminal_error"));
        }
    }
};
} // namespace
#endif // SC_WITH_RPC

namespace UCSimGame
{
void RegisterRpc()
{
#if SC_WITH_RPC
    SCRpcExtensions::Add(TEXT("Sim"), MakeShared<FSimRpc>());
#endif
}
void UnregisterRpc()
{
#if SC_WITH_RPC
    SCRpcExtensions::Remove(TEXT("Sim"));
#endif
}
} // namespace UCSimGame
