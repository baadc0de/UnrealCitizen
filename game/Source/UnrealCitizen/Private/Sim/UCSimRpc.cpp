// WP-N1b: the /sim routes of the RPC harness (WP-H1 extension, docs/work-packages/WP-H1-rpc-harness.md): submit a toy
// command, wait for its terminal receipt or a tick, read the session's state and hashes, the Scheduling gate's input
// driver, stalls and metrics, the debug view, a session restart, and the replay corpus through the DLL.
#include "Sim/UCSimGame.h"
#include "SCRpcExtension.h"
#include "Dom/JsonObject.h"
#include "Sim/UCSimSession.h"

bool UCSimGame::EntityId(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, uint64 Default, uint64& Out, FString& Error)
{
    const TSharedPtr<FJsonValue> V = Body ? Body->TryGetField(Key) : nullptr;
    if (!V)
    {
        Out = Default;
        return true;
    }
    if (V->IsNull())
    {
        Error = FString::Printf(TEXT("%s: null is not an id"), Key);
        return false;
    }
    if (V->Type == EJson::String)
    {
        if (UCSim::ParseId(V->AsString(), Out)) return true;
        Error = FString::Printf(TEXT("%s: not a decimal id (%s)"), Key, *V->AsString());
        return false;
    }
    if (V->Type == EJson::Number)
    {
        // A JSON number has already been rounded to a double. Up to 2^32 a double still tells a fraction from a whole
        // number, and no token can round into the range from outside it; larger ids go as decimal strings.
        const double D = V->AsNumber();
        if (D >= 0 && D <= double(MAX_uint32) && D == FMath::FloorToDouble(D))
        {
            Out = uint64(D);
            return true;
        }
        Error = FString::Printf(TEXT("%s: a number id must be a whole number up to 2^32 - 1; send larger ids as decimal strings"), Key);
        return false;
    }
    Error = FString::Printf(TEXT("%s: an id is a decimal string or a whole number"), Key);
    return false;
}

#if SC_WITH_RPC
#include "SCRpcJson.h"
#include "Sim/UCSimCorpus.h"
#include "Sim/UCSimSubsystem.h"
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
            const uint64 Target = uint64(Num(B, TEXT("target_tick"), 0));
            const uint32 Rc = S->Submit(K, Entity, int64(Num(B, TEXT("delta"), 0)), Target, A, Request);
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
        Out.Add(TEXT("/sim/wait"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            UUCSimSubsystem* S = UUCSimSubsystem::Get(Host.World());
            if (!S || !S->HasSession()) return Reply(Fail(TEXT("no simulation session")));
            uint64 Entity = 0;
            FString IdError;
            if (!UCSimGame::EntityId(B, TEXT("entity"), 1, Entity, IdError)) return Reply(Fail(IdError));
            const uint64 Request = uint64(Num(B, TEXT("request"), 0));
            const uint64 Tick = uint64(Num(B, TEXT("tick"), 0));
            if (!Request && !Tick) return Reply(Fail(TEXT("request (+ entity) or tick is needed")));
            if (Request && !S->FindRequest(Entity, Request)) return Reply(Fail(TEXT("not a request of this game instance")));
            if (Request) S->PinRequest(Entity, Request); // kept until this wait answers (not evicted at capacity)
            const double Start = FPlatformTime::Seconds();
            // Tied to this session generation: after a restart the same ids name another session's requests.
            const uint64 Generation = S->Generation();
            TWeakObjectPtr<UUCSimSubsystem> Weak = S;
            // A receipt or tick is seen at the latch of a later frame (the request was made at this one).
            Host.Defer(TEXT("/sim/wait"), Num(B, TEXT("timeout_s"), 10), [Weak, Entity, Request, Tick, Start, Generation](bool bTimedOut) -> TSharedPtr<FJsonObject> {
                UUCSimSubsystem* Sim = Weak.Get();
                if (!Sim) return Fail(TEXT("the session went away"));
                if (Sim->Generation() != Generation)
                    return Fail(FString::Printf(TEXT("the session was restarted (generation %llu, now %llu)"), (unsigned long long)Generation,
                                                (unsigned long long)Sim->Generation()));
                const FUCSimRequest* Q = Request ? Sim->FindRequest(Entity, Request) : nullptr;
                const bool bReached = Request ? (Q && Q->Terminals > 0) : uint64(Sim->View().Tick) >= Tick;
                if (!bReached && !bTimedOut) return nullptr;
                if (Request) Sim->UnpinRequest(Entity, Request);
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
            S->SetDriver(Flag(B, TEXT("on"), true));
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
            S->ScheduleStalls(Num(B, TEXT("ms"), 100), int32(Num(B, TEXT("count"), 1)), Num(B, TEXT("every_s"), 1));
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
            if (!S->Restart()) return Reply(Fail(TEXT("the session did not open")));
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
