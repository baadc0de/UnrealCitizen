// WP-N4 (spike): how a run of the walking spike is started and watched: the console commands uc.WalkSpike.Start / Stop /
// Status and the RPC routes /walkspike/start, /walkspike/stop, /walkspike/status with the "walk_spike" state section and
// /wait until=walk_spike_done (SCRpcExtension.h). All of them refuse unless uc.WalkSpike.Enable is 1 (-UCWalkSpike).
#include "UCWalkSpike.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SCRpcExtension.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCWalkSpikeCmd, Log, All);

static TAutoConsoleVariable<int32> CVarUCWalkSpikeEnable(TEXT("uc.WalkSpike.Enable"), 0,
    TEXT("WP-N4 spike: 1 allows uc.WalkSpike.Start and the /walkspike routes (a TEST FIXTURE replaces the scenario's surroundings while a run lasts); "
         "-UCWalkSpike on the command line sets it"));

namespace
{
/** A run from key=value fields (console arguments or the RPC body as strings). */
bool ParseRun(const TMap<FString, FString>& F, FUCWalkSpikeRun& Run, FString& Error)
{
    auto Get = [&](const TCHAR* Key, const TCHAR* Default) { const FString* V = F.Find(Key); return V ? *V : FString(Default); };
    if (!FUCWalkSpikeRun::ParseMode(Get(TEXT("mode"), TEXT("control")), Run.Mode))
    {
        Error = TEXT("mode: control, control_terrain, space or terrain");
        return false;
    }
    if (const FString W = Get(TEXT("waypoints"), TEXT("")); !W.IsEmpty() && !FUCWalkSpikeRun::ParseWaypoints(W, Run.Waypoints, Error)) return false;
    Run.StartFloorZ = FCString::Atod(*Get(TEXT("floor"), TEXT("0")));
    Run.Seconds = FMath::Max(1.0, FCString::Atod(*Get(TEXT("seconds"), TEXT("600"))));
    Run.ShotEveryS = FCString::Atod(*Get(TEXT("shots"), TEXT("0")));
    Run.ShotBurst = FMath::Clamp(FCString::Atoi(*Get(TEXT("burst"), TEXT("4"))), 1, 32);
    Run.ShotBurstTicks = FMath::Clamp(FCString::Atoi(*Get(TEXT("burst_ticks"), TEXT("10"))), 1, 600);
    Run.FixedFps = FCString::Atod(*Get(TEXT("fps"), TEXT("60")));
    Run.Label = Get(TEXT("label"), TEXT("run"));
    Run.OutDir = Get(TEXT("out"), TEXT(""));
    Run.Seed = FCString::Atoi(*Get(TEXT("seed"), TEXT("1")));
    // A flag: 1/0, true/false (the RPC body's JSON booleans arrive as "1"/"0", JSON strings as written).
    const FString Collision = Get(TEXT("terrain_collision"), TEXT("0")).TrimStartAndEnd().ToLower();
    if (Collision == TEXT("1") || Collision == TEXT("true")) Run.bTerrainCollision = true;
    else if (Collision == TEXT("0") || Collision == TEXT("false")) Run.bTerrainCollision = false;
    else
    {
        Error = FString::Printf(TEXT("terrain_collision: 1, 0, true or false, not %s"), *Collision);
        return false;
    }
    Run.TerrainN = FCString::Atoi(*Get(TEXT("terrain_n"), TEXT("48")));
    Run.T0 = FCString::Atod(*Get(TEXT("t0"), TEXT("0")));
    Run.FreezeStepS = FCString::Atod(*Get(TEXT("freeze_step"), TEXT("0")));
    if (const FString Ticks = Get(TEXT("shot_ticks"), TEXT("")); !Ticks.IsEmpty())
    {
        FString From, To;
        if (!Ticks.Split(TEXT("-"), &From, &To) || !From.IsNumeric() || !To.IsNumeric())
        {
            Error = TEXT("shot_ticks: <first>-<last>");
            return false;
        }
        Run.ShotFrom = FCString::Atoi64(*From);
        Run.ShotTo = FCString::Atoi64(*To);
    }
    if (const FString Inject = Get(TEXT("inject"), TEXT("")); !Inject.IsEmpty())
    {
        FString Kind, At;
        if (!Inject.Split(TEXT("@"), &Kind, &At) || !At.IsNumeric())
        {
            Error = TEXT("inject: transform@<tick> or order@<tick>");
            return false;
        }
        Run.Inject = Kind;
        Run.InjectTick = FCString::Atoi64(*At);
    }
    return true;
}

UWorld* GameWorld()
{
    if (!GEngine) return nullptr;
    for (const FWorldContext& C : GEngine->GetWorldContexts())
        if (C.World() && (C.WorldType == EWorldType::Game || C.WorldType == EWorldType::PIE)) return C.World();
    return nullptr;
}

TSharedRef<FJsonObject> StatusOf(UWorld* World)
{
    if (const AUCWalkSpikeFixture* F = AUCWalkSpikeFixture::Find(World)) return F->Status();
    const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("running"), false);
    O->SetBoolField(TEXT("enabled"), UCWalkSpike::IsEnabled());
    if (const TSharedPtr<FJsonObject> Last = UCWalkSpike::LastResult()) O->SetObjectField(TEXT("last"), Last);
    return O;
}

FAutoConsoleCommandWithWorldAndArgs GUCWalkSpikeStart(TEXT("uc.WalkSpike.Start"),
    TEXT("uc.WalkSpike.Start mode=control|control_terrain|space|terrain seconds=600 label=<name> [out=<dir>] [waypoints=x,y[,r][,j];...] "
         "[floor=<ship-relative z cm>] [shots=<every s>] [burst=4] [burst_ticks=10] [fps=60] [seed=1] [terrain_collision=0|1|true|false] [terrain_n=48] "
         "[t0=<s>] [freeze_step=<s>] [shot_ticks=<first>-<last>] [inject=transform|order@<tick>] (WP-N4 spike)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        TMap<FString, FString> Fields;
        for (const FString& A : Args)
        {
            FString K, V;
            if (A.Split(TEXT("="), &K, &V)) Fields.Add(K, V);
        }
        FUCWalkSpikeRun Run;
        FString Error;
        const bool bOk = ParseRun(Fields, Run, Error) && UCWalkSpike::Start(World, Run, Error);
        UE_LOG(LogUCWalkSpikeCmd, Display, TEXT("WALK_SPIKE_START ok=%d label=%s %s"), bOk, *Run.Label, *Error);
    }));
FAutoConsoleCommandWithWorldAndArgs GUCWalkSpikeStop(TEXT("uc.WalkSpike.Stop"), TEXT("uc.WalkSpike.Stop: end the running spike run (its results are written)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
        if (AUCWalkSpikeFixture* F = AUCWalkSpikeFixture::Find(World)) F->Finish(TEXT("stopped"));
    }));
FAutoConsoleCommandWithWorldAndArgs GUCWalkSpikeStatus(TEXT("uc.WalkSpike.Status"), TEXT("uc.WalkSpike.Status: log the spike run's state"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
        const TSharedRef<FJsonObject> O = StatusOf(World);
        FString Out;
        const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Out);
        FJsonSerializer::Serialize(O, W);
        UE_LOG(LogUCWalkSpikeCmd, Display, TEXT("WALK_SPIKE_STATUS %s"), *Out.Replace(TEXT("\n"), TEXT("")).Replace(TEXT("\t"), TEXT("")));
    }));

class FWalkSpikeRpc final : public ISCRpcExtension
{
public:
    static TSharedRef<FJsonObject> Fail(const FString& E)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetBoolField(TEXT("ok"), false);
        O->SetStringField(TEXT("error"), E);
        return O;
    }
    void Routes(TMap<FString, FRoute>& Out) override
    {
        Out.Add(TEXT("/walkspike/start"), [](const TSharedPtr<FJsonObject>& B, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            TMap<FString, FString> Fields;
            if (B)
                for (const auto& [K, V] : B->Values)
                {
                    FString S;
                    if (V.IsValid() && V->TryGetString(S)) Fields.Add(FString(K), S);
                    else if (double D; V.IsValid() && V->TryGetNumber(D)) Fields.Add(FString(K), D == FMath::RoundToDouble(D) ? FString::Printf(TEXT("%lld"), int64(D)) : FString::SanitizeFloat(D));
                    else if (bool Bo; V.IsValid() && V->TryGetBool(Bo)) Fields.Add(FString(K), FString(Bo ? TEXT("1") : TEXT("0")));
                }
            FUCWalkSpikeRun Run;
            FString Error;
            if (!ParseRun(Fields, Run, Error) || !UCWalkSpike::Start(Host.World(), Run, Error)) return Reply(Fail(Error));
            const TSharedRef<FJsonObject> O = StatusOf(Host.World());
            O->SetBoolField(TEXT("ok"), true);
            Reply(O);
        });
        Out.Add(TEXT("/walkspike/stop"), [](const TSharedPtr<FJsonObject>&, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            AUCWalkSpikeFixture* F = AUCWalkSpikeFixture::Find(Host.World());
            if (!F) return Reply(Fail(TEXT("no spike run")));
            F->Finish(TEXT("stopped"));
            const TSharedRef<FJsonObject> O = StatusOf(Host.World());
            O->SetBoolField(TEXT("ok"), true);
            Reply(O);
        });
        Out.Add(TEXT("/walkspike/status"), [](const TSharedPtr<FJsonObject>&, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
            const TSharedRef<FJsonObject> O = StatusOf(Host.World());
            O->SetBoolField(TEXT("ok"), true);
            Reply(O);
        });
    }
    void Snapshot(UWorld* World, FJsonObject& State) const override
    {
        if (const AUCWalkSpikeFixture* F = AUCWalkSpikeFixture::Find(World)) State.SetObjectField(TEXT("walk_spike"), F->Status());
    }
    bool Wait(UWorld* World, const FString& Until, const TSharedPtr<FJsonObject>& Body, bool& bReached, FJsonObject& Out, FString& OutError) const override
    {
        if (Until != TEXT("walk_spike_done")) return false;
        FString Label;
        if (Body) Body->TryGetStringField(TEXT("label"), Label);
        const TSharedPtr<FJsonObject> Last = UCWalkSpike::LastResult();
        bReached = !AUCWalkSpikeFixture::Find(World) && Last && (Label.IsEmpty() || Last->GetStringField(TEXT("label")) == Label);
        if (bReached) Out.SetObjectField(TEXT("result"), Last);
        else if (const AUCWalkSpikeFixture* F = AUCWalkSpikeFixture::Find(World)) Out.SetObjectField(TEXT("walk_spike"), F->Status());
        return true;
    }
};
} // namespace

namespace UCWalkSpike
{
bool IsEnabled()
{
    static const bool bSwitch = FParse::Param(FCommandLine::Get(), TEXT("UCWalkSpike"));
    return bSwitch || CVarUCWalkSpikeEnable.GetValueOnGameThread() == 1;
}

bool Start(UWorld* World, const FUCWalkSpikeRun& Run, FString& Error)
{
    if (!IsEnabled()) { Error = TEXT("the walking spike is off (uc.WalkSpike.Enable 1 or -UCWalkSpike)"); return false; }
    if (!World) World = GameWorld();
    if (!World) { Error = TEXT("no game world"); return false; }
    if (AUCWalkSpikeFixture::Find(World)) { Error = TEXT("a spike run is already going (uc.WalkSpike.Stop)"); return false; }
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.Name = TEXT("UCWalkSpike_TestFixture");
    Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
    AUCWalkSpikeFixture* F = World->SpawnActor<AUCWalkSpikeFixture>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
    if (!F) { Error = TEXT("the fixture did not spawn"); return false; }
    if (!F->Begin(Run, Error))
    {
        F->Destroy();
        return false;
    }
    return true;
}

void RegisterRpc()
{
#if SC_WITH_RPC
    SCRpcExtensions::Add(TEXT("WalkSpike"), MakeShared<FWalkSpikeRpc>());
#endif
}
void UnregisterRpc()
{
#if SC_WITH_RPC
    SCRpcExtensions::Remove(TEXT("WalkSpike"));
#endif
}
} // namespace UCWalkSpike
