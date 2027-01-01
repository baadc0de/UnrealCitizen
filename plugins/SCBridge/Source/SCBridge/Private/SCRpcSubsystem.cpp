// USCRpcSubsystem (WP-H1): the HTTP/JSON routes, deferred answers (waits, package loads, screenshots), activity and
// settling, and the records of the state log (its file: SCRpcStateLog.h). Everything runs on the game thread (the HTTP server ticks on
// the core ticker); only the log capture device is called from any thread.
#include "SCRpcSubsystem.h"
#include "SCOutdoors.h"

#if SC_WITH_RPC
#include "SCRpcJson.h"
#include "SCRpcPolicy.h"
#include "SCRpcStateLog.h"
#include "SCRpcVideo.h"
#include "SCRpcExtension.h"
#include "SCViewerShell.h"
#include "SCRpcRender.h"
#include "SCRpcPose.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "SCViewerSettings.h"
#include "SCViewerSubsystem.h"
#include "SCViewerPawn.h"
#include "SCVehicle.h"
#include "SCVehicleInstances.h"
#include "SCFirstPersonCharacter.h"
#include "SCEnvironment.h"
#include "SCLook.h"
#include "RenderUtils.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/WorldSettings.h"
#include "AssetCompilingManager.h"
#include "ContentStreaming.h"
#include "ShaderCompiler.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "DynamicResolutionState.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "HttpPath.h"
#include "HttpServerModule.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "IHttpRouter.h"
#include "IPAddress.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UObjectArray.h"
#include "UnrealClient.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
#include <atomic>

namespace
{
void AddPlayerKitActivity(USCViewerSubsystem::EPlayerKitState State, TArray<FString>& Reasons)
{
    using E = USCViewerSubsystem::EPlayerKitState;
    if (State > E::None && State < E::Ready) Reasons.Add(TEXT("player_kit"));
}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRpcPlayerKitIdleTest, "SCBridge.Rpc.PlayerKitIdle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRpcPlayerKitIdleTest::RunTest(const FString&)
{
    using E = USCViewerSubsystem::EPlayerKitState;
    for (const E State : {E::Exporting, E::Parsing, E::Importing, E::Clips, E::Streaming})
    {
        TArray<FString> Reasons;
        AddPlayerKitActivity(State, Reasons);
        TestTrue(TEXT("an in-flight body keeps idle waiting"), Reasons.Contains(TEXT("player_kit")));
    }
    for (const E State : {E::None, E::Ready, E::Failed})
    {
        TArray<FString> Reasons;
        AddPlayerKitActivity(State, Reasons);
        TestTrue(TEXT("a terminal or unrequested body leaves idle available"), Reasons.IsEmpty());
    }
    return !HasAnyErrors();
}
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCRpc, Log, All);

using namespace SCRpcJson;
using namespace SCRpcArgs;

namespace
{
/** Log lines worth a state-log record (warnings, errors, job and scene changes), and every line while a console command
 *  of an RPC runs (its answer). */
class FSCRpcLogCapture final : public FOutputDevice
{
public:
    struct FLine { ELogVerbosity::Type Verbosity; FName Category; FString Text; };
    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
    {
        const ELogVerbosity::Type Level = ELogVerbosity::Type(Verbosity & ELogVerbosity::VerbosityMask);
        FScopeLock Lock(&Mutex);
        if (bCapturing && Captured.Num() < 2000) Captured.Add(V);
        static const TCHAR* Keys[] = {TEXT("CARGO_JOB "), TEXT("CARGO_DRONE_OVERLAP"), TEXT("CARGO_GRIDS_LOST"), TEXT("CARGO_BOX_REMOVED"), TEXT("CARGO_SCENARIO"),
                                      TEXT("CARGO_TRANSFER"), TEXT("VEHICLE_"), TEXT("LOAD_")};
        bool bKeep = Level <= ELogVerbosity::Warning && Level != ELogVerbosity::NoLogging;
        for (const TCHAR* K : Keys) bKeep |= FCString::Strstr(V, K) != nullptr;
        if (bKeep && Pending.Num() < 1000) Pending.Add({Level, Category, V});
    }
    virtual bool CanBeUsedOnAnyThread() const override { return true; }
    virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
    TArray<FLine> Take()
    {
        FScopeLock Lock(&Mutex);
        return MoveTemp(Pending);
    }
    void BeginCapture() { FScopeLock Lock(&Mutex); bCapturing = true; Captured.Reset(); }
    TArray<FString> EndCapture() { FScopeLock Lock(&Mutex); bCapturing = false; return MoveTemp(Captured); }

private:
    FCriticalSection Mutex;
    TArray<FLine> Pending;
    bool bCapturing = false;
    TArray<FString> Captured;
};

const TCHAR* InstanceState(ESCVehicleInstanceState S)
{
    switch (S)
    {
    case ESCVehicleInstanceState::Queued: return TEXT("queued");
    case ESCVehicleInstanceState::Exporting: return TEXT("exporting");
    case ESCVehicleInstanceState::Importing: return TEXT("importing");
    case ESCVehicleInstanceState::Ready: return TEXT("ready");
    default: return TEXT("failed");
    }
}

} // namespace

class FSCRpcServer : public TSharedFromThis<FSCRpcServer>, public ISCRpcHost
{
public:
    explicit FSCRpcServer(UGameInstance* InGame) : Game(InGame) {}

    void Start(int32 InPort, bool bLog)
    {
        // The port first: a server that does not get it leaves the state log alone too, which a start moves along.
        if (InPort > 0)
        {
            // One server for the process: two play sessions of one editor have one command line, so one port and one state log, and the
            // second one gets neither. (On another port it would have to share the pin, which is the whole process's, with the first.)
            if (ListeningPort > 0)
            {
                UE_LOGF(LogSCRpc, Error, "RPC_SERVER not started: another session of this process has its server, on port %d", ListeningPort);
                return;
            }
            SectionsHandle = FCoreDelegates::TSOnConfigSectionsChanged().AddSP(this, &FSCRpcServer::OnSectionsChanged);
            StartHttp(InPort);
            if (!bListening) return;
        }
        const TCHAR* Cmd = FCommandLine::Get();
        if (bLog)
        {
            Log.Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir() / TEXT("SCState.ndjson"));
            FParse::Value(Cmd, TEXT("SCStateLog="), Log.Path);
            int32 MaxMB = 64;
            FParse::Value(Cmd, TEXT("SCStateLogMaxMB="), MaxMB);
            Log.MaxBytes = int64(FMath::Max(1, MaxMB)) << 20;
            FParse::Value(Cmd, TEXT("SCStateLogFiles="), Log.Files);
            Log.Files = FMath::Clamp(Log.Files, 1, 32);
            FParse::Value(Cmd, TEXT("SCStateLogHz="), StateHz);
            StateHz = FMath::Clamp(StateHz, 0.1, 30.0);
            bLogOpen = Log.Open();
            UE_LOGF(LogSCRpc, Display, "RPC_STATE_LOG path=%ls ok=%d max_mb=%d files=%d hz=%.1f", *Log.Path, bLogOpen, MaxMB, Log.Files, StateHz);
        }
        Capture = MakeUnique<FSCRpcLogCapture>();
        GLog->AddOutputDevice(Capture.Get());
        FObj Hello = Event(TEXT("start"));
        Hello->SetStringField(TEXT("cmd"), Cmd);
        Hello->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
        Hello->SetNumberField(TEXT("port"), InPort);
        Write(Hello);
        TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FSCRpcServer::Tick), 0.f);
    }

    bool IsListening() const { return bListening; }

    void Stop()
    {
        // A recording still running when the app closes is finished here, not lost (encoding a long one takes minutes).
        Renderer.Stop(TEXT("shutdown"));
        Video.Finish(30 * 60);
        if (TickHandle.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
        TickHandle.Reset();
        for (FPending& P : Pending) P.Done(Reply(EHttpServerResponseCodes::ServerError, Error(TEXT("shutting down"))));
        Pending.Reset();
        if (bTakingPicture) EndPicture(); // what a picture or a recording holds is the process's, not this session's
        if (bRecordingHold) EndRecordingHold();
        FCoreDelegates::TSOnConfigSectionsChanged().Remove(SectionsHandle);
        SectionsHandle.Reset();
        StopHttp();
        if (Capture)
        {
            GLog->RemoveOutputDevice(Capture.Get());
            Capture.Reset();
        }
        Write(Event(TEXT("stop")));
        Log.Close();
    }

private:
    using FHandler = TFunction<void(const TSharedPtr<FJsonObject>& Body, const FHttpResultCallback& Done)>;
    struct FPending
    {
        int32 Id = 0;
        FString Path;
        double Started = 0, Timeout = 60;
        uint64 Frame = 0;
        bool bWait = false; // a wait does not keep the scene busy
        TFunction<TSharedPtr<FJsonObject>(bool bTimedOut)> Poll; // null while not done
        FHttpResultCallback Done;
    };

    TWeakObjectPtr<UGameInstance> Game;
    int32 Port = 0;
    TSharedPtr<IHttpRouter> Router;
    TArray<FHttpRouteHandle> Routes;
    FTSTicker::FDelegateHandle TickHandle;
    FSCStateLog Log;
    bool bLogOpen = false;
    double StateHz = 2;
    TUniquePtr<FSCRpcLogCapture> Capture;
    TArray<FPending> Pending;
    int32 NextRequest = 1;
    // Activity
    bool bIdle = false, bSettled = false;
    TArray<FString> Reasons, Unsettled;
    double IdleSince = -1, QuietSince = -1, NextState = 0, NextScan = 0;
    TSet<FString> Anomalies;
    int32 AnomalyCount = 0;
    TMap<FString, int32> LogKinds, LogTotals; // warnings / errors seen per kind, and in all
    FSCVideoRecorder Video;
    FSCRpcRender Renderer;
    FTransform LastCamera = FTransform::Identity;

    // ------------------------------------------------------------------------------------------------ world access
    UWorld* World() const override { return Game.IsValid() ? Game->GetWorld() : nullptr; }
    USCViewerSubsystem* Viewer() const { return Game.IsValid() ? Game->GetSubsystem<USCViewerSubsystem>() : nullptr; }
    double Now() const { return FPlatformTime::Seconds(); }

    // ------------------------------------------------------------------------------------------------ log records
    FObj Event(const TCHAR* Kind) const
    {
        FObj O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("ev"), Kind);
        O->SetField(TEXT("t"), Number(World() ? World()->GetTimeSeconds() : 0.0));
        O->SetStringField(TEXT("wall"), FDateTime::UtcNow().ToIso8601());
        O->SetNumberField(TEXT("frame"), double(GFrameCounter));
        return O;
    }
    void Write(const FObj& O)
    {
        if (bLogOpen) Log.Write(Print(O));
    }
    static FObj Error(const FString& Message)
    {
        FObj O = MakeShared<FJsonObject>();
        O->SetBoolField(TEXT("ok"), false);
        O->SetStringField(TEXT("error"), Message);
        return O;
    }
    static FObj Ok()
    {
        FObj O = MakeShared<FJsonObject>();
        O->SetBoolField(TEXT("ok"), true);
        return O;
    }
    static TUniquePtr<FHttpServerResponse> Reply(EHttpServerResponseCodes Code, const FObj& Body)
    {
        TUniquePtr<FHttpServerResponse> R = FHttpServerResponse::Create(Print(Body), TEXT("application/json"));
        R->Code = Code;
        return R;
    }
    static TUniquePtr<FHttpServerResponse> Reply(const FObj& Body)
    {
        bool bOK = true;
        Body->TryGetBoolField(TEXT("ok"), bOK);
        // WP-F9 review r5 #14: an application's error may name its HTTP status (a stale reference is 409 Conflict); any other
        // error is 400.
        double Status = 0;
        if (!bOK && Body->TryGetNumberField(TEXT("status"), Status) && Status >= 400 && Status < 600)
            return Reply(EHttpServerResponseCodes(int32(Status)), Body);
        return Reply(bOK ? EHttpServerResponseCodes::Ok : EHttpServerResponseCodes::BadRequest, Body);
    }

    // ------------------------------------------------------------------------------------------------ state
    TArray<FString> ActivityReasons() const
    {
        TArray<FString> Out;
        if (const USCViewerSubsystem* V = Viewer())
        {
            if (V->IsBusy()) Out.Add(TEXT("loading"));
            if (V->IsSpawningVehicles()) Out.Add(TEXT("vehicle_spawning"));
            if (V->IsEnvironmentLoading()) Out.Add(TEXT("environment"));
            if (V->GetArchiveState() == ESCArchiveState::Opening) Out.Add(TEXT("archive"));
            AddPlayerKitActivity(V->GetPlayerKitState(), Out);
        }
        if (Renderer.IsBusy()) Out.Add(TEXT("rendering"));
        double Speed = 0;
        for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All()) X->Activity(World(), Out, Speed);
        for (const FPending& P : Pending)
            if (!P.bWait) Out.AddUnique(TEXT("rpc:") + P.Path);
        return Out;
    }
    /** Movement and rendering that keep a settled scene from being settled (empty: settled once idle). */
    TArray<FString> UnsettledReasons(double& OutSpeed) const
    {
        TArray<FString> Out;
        OutSpeed = 0;
        TArray<FString> Busy;
        for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All()) X->Activity(World(), Busy, OutSpeed);
        if (const USCViewerSubsystem* V = Viewer())
        {
            for (const ASCVehicle* Vehicle : V->GetVehicles())
                if (Vehicle) OutSpeed = FMath::Max(OutSpeed, Vehicle->GetVelocity().Size());
            if (V->IsAppearing()) Out.Add(TEXT("appearing"));
            if (const ASCFirstPersonCharacter* FP = V->GetFirstPerson()) OutSpeed = FMath::Max(OutSpeed, FP->GetVelocity().Size());
        }
        if (OutSpeed > 1.0) Out.Add(TEXT("moving"));
        if (IStreamingManager::Get().GetNumWantingResources() > 0) Out.Add(TEXT("streaming"));
        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) Out.Add(TEXT("shaders"));
        if (FAssetCompilingManager::Get().GetNumRemainingAssets() > 0) Out.Add(TEXT("assets"));
        return Out;
    }

    FObj Snapshot() const
    {
        FObj O = Event(TEXT("state"));
        O->SetBoolField(TEXT("idle"), bIdle);
        O->SetBoolField(TEXT("settled"), bSettled);
        O->SetField(TEXT("reasons"), Strings(Reasons));
        if (!Unsettled.IsEmpty()) O->SetField(TEXT("unsettled"), Strings(Unsettled));
        O->SetField(TEXT("frame_ms"), Number(FApp::GetDeltaTime() * 1000, 0.01));
        if (const UWorld* W = World())
        {
            // Which world this is: its map, and an id that changes with every world (a travel to the same map included).
            // The object index alone is reused once the old world is collected; its serial number is not.
            FObj WorldInfo = MakeShared<FJsonObject>();
            WorldInfo->SetStringField(TEXT("map"), W->GetOutermost()->GetName());
            const int32 Index = GUObjectArray.ObjectToIndex(W);
            WorldInfo->SetStringField(TEXT("id"), FString::Printf(TEXT("%s#%d.%d"), *W->GetName(), Index, GUObjectArray.AllocateSerialNumber(Index)));
            O->SetObjectField(TEXT("world"), WorldInfo);
        }
        O->SetField(TEXT("anomalies"), Strings(Anomalies.Array()));
        O->SetNumberField(TEXT("warnings"), LogTotals.FindRef(TEXT("warnings")));
        O->SetNumberField(TEXT("errors"), LogTotals.FindRef(TEXT("errors")));
        if (Video.IsBusy()) O->SetStringField(TEXT("recording"), Video.Describe()->GetStringField(TEXT("phase")));
        if (const USCViewerSubsystem* V = Viewer())
        {
            FObj Load = MakeShared<FJsonObject>();
            Load->SetStringField(TEXT("entity"), V->GetLoadedEntity());
            Load->SetStringField(TEXT("pending"), V->GetPendingEntity());
            Load->SetStringField(TEXT("phase"), StaticEnum<ESCLoadPhase>()->GetNameStringByValue(int64(V->GetLoadPhase())));
            Load->SetStringField(TEXT("archive"), StaticEnum<ESCArchiveState>()->GetNameStringByValue(int64(V->GetArchiveState())));
            Load->SetStringField(TEXT("environment"), V->GetEnvironmentRequest());
            // The request above is set before the hangar loads; the actor only once it has (a request resets it, a failure
            // leaves it empty).
            Load->SetBoolField(TEXT("environment_ready"), (V->GetEnvironment() != nullptr || V->IsOutdoors()) && !V->IsEnvironmentLoading());
            Load->SetBoolField(TEXT("space"), V->IsSpace()); // WP-K3: no environment, no gravity
            O->SetObjectField(TEXT("load"), Load);
            TArray<TSharedPtr<FJsonValue>> Vehicles;
            for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
            {
                FObj VO = MakeShared<FJsonObject>();
                VO->SetNumberField(TEXT("id"), I.Id);
                VO->SetStringField(TEXT("entity"), I.Entity);
                VO->SetStringField(TEXT("state"), InstanceState(I.State));
                if (!I.Error.IsEmpty()) VO->SetStringField(TEXT("error"), I.Error);
                if (const ASCVehicle* A = I.Actor.Get())
                {
                    VO->SetField(TEXT("pos"), Metres(A->GetActorLocation()));
                    VO->SetField(TEXT("rot"), Rotation(A->GetActorRotation()));
                }
                Vehicles.Add(MakeShared<FJsonValueObject>(VO));
            }
            O->SetArrayField(TEXT("vehicles"), Vehicles);
            FObj CameraObj = MakeShared<FJsonObject>();
            CameraObj->SetStringField(TEXT("mode"), StaticEnum<ESCCameraMode>()->GetNameStringByValue(int64(V->GetCameraMode())));
            if (const ASCFirstPersonCharacter* FP = V->GetFirstPerson())
            {
                CameraObj->SetField(TEXT("pos"), Metres(FP->Camera->GetComponentLocation()));
                CameraObj->SetField(TEXT("rot"), Rotation(FP->GetViewRotation()));
            }
            else if (const ASCViewerPawn* Pawn = V->GetViewerPawn())
            {
                CameraObj->SetField(TEXT("pos"), Metres(Pawn->Camera->GetComponentLocation()));
                CameraObj->SetField(TEXT("rot"), Rotation(Pawn->Camera->GetComponentRotation()));
            }
            O->SetObjectField(TEXT("camera"), CameraObj);
        }
        for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All()) X->Snapshot(World(), *O);
        if (const TSharedPtr<FJsonValue> Lifts = LiftsJson(); Lifts->AsArray().Num() > 0) O->SetField(TEXT("lifts"), Lifts);
        return O;
    }
    /** WP-P5: one record per lift of the loaded vehicle: state, path position, speed, queue and door state at its stop. */
    TSharedPtr<FJsonValue> LiftsJson() const
    {
        TArray<TSharedPtr<FJsonValue>> Out;
        const USCViewerSubsystem* V = Viewer();
        if (const ASCVehicle* Vehicle = V ? V->GetVehicle() : nullptr)
            for (const TSharedPtr<FSCLift>& L : Vehicle->Lifts)
            {
                FObj LO = MakeShared<FJsonObject>();
                LO->SetNumberField(TEXT("id"), L->Id);
                LO->SetStringField(TEXT("entity"), L->EntityId);
                LO->SetStringField(TEXT("state"), LexToString(L->State));
                LO->SetStringField(TEXT("phase"), LexToString(L->SpeedPhase));
                LO->SetNumberField(TEXT("at"), L->CurrentStop);
                LO->SetNumberField(TEXT("target"), L->TargetStop);
                LO->SetField(TEXT("s_m"), Number(L->S, 0.001));
                LO->SetField(TEXT("v"), Number(L->V, 0.001));
                LO->SetBoolField(TEXT("idle"), L->IsIdle());
                LO->SetStringField(TEXT("doors"), LexToString(L->DoorState(L->CurrentStop)));
                TArray<TSharedPtr<FJsonValue>> Queue;
                for (const FSCLiftRequest& R : L->Queue) Queue.Add(MakeShared<FJsonValueNumber>(R.Stop));
                LO->SetArrayField(TEXT("queue"), Queue);
                Out.Add(MakeShared<FJsonValueObject>(LO));
            }
        return MakeShared<FJsonValueArray>(Out);
    }

    /** Anomalies in a snapshot: positions that are not finite, anything far below the world, and what the application's
     *  extensions find (UnrealCitizen: boxes off their slots, orphaned drones). New ones are logged as they appear,
     *  cleared ones too. */
    void Scan(const FObj& S)
    {
        TSet<FString> Found;
        auto PosBad = [](const TSharedPtr<FJsonObject>& O, double& Z) {
            const TArray<TSharedPtr<FJsonValue>>* P;
            if (!O->TryGetArrayField(TEXT("pos"), P) || P->Num() < 3) return false;
            for (const TSharedPtr<FJsonValue>& V : *P)
                if (V->Type != EJson::Number) return true;
            Z = (*P)[2]->AsNumber();
            return false;
        };
        auto Check = [&](const TCHAR* Kind, const TSharedPtr<FJsonObject>& O) {
            double Z = 0;
            const FString Id = Str(O, TEXT("id"));
            if (PosBad(O, Z)) Found.Add(FString::Printf(TEXT("nan:%s:%s"), Kind, *Id));
            else if (Z < -1000) Found.Add(FString::Printf(TEXT("fell:%s:%s"), Kind, *Id));
        };
        const TArray<TSharedPtr<FJsonValue>>* Arr;
        if (S->TryGetArrayField(TEXT("vehicles"), Arr))
            for (const TSharedPtr<FJsonValue>& V : *Arr) Check(TEXT("vehicle"), V->AsObject());
        for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All()) X->Scan(World(), *S, Found);
        for (const FString& K : Found)
            if (!Anomalies.Contains(K))
            {
                ++AnomalyCount;
                FObj E = Event(TEXT("anomaly"));
                E->SetStringField(TEXT("key"), K);
                Write(E);
                UE_LOGF(LogSCRpc, Warning, "RPC_ANOMALY %ls", *K);
            }
        for (const FString& K : Anomalies)
            if (!Found.Contains(K))
            {
                FObj E = Event(TEXT("anomaly_cleared"));
                E->SetStringField(TEXT("key"), K);
                Write(E);
            }
        Anomalies = MoveTemp(Found);
    }

    // ------------------------------------------------------------------------------------------------ tick
    bool Tick(float)
    {
        // (A port that could not be opened is not tried again.)
        if (bPinLost.exchange(false) && bListening)
        {
            const int32 Again = Port;
            StopHttp();
            StartHttp(Again);
        }
        const double T = Now();
        if (Capture)
            for (FSCRpcLogCapture::FLine& L : Capture->Take())
            {
                // Warnings repeat by the thousand on a load (one per mesh): the first three of a kind (category and
                // the message's start, digits aside), then at 10, 100, 1000 … with their count.
                int32 Count = 1;
                if (L.Verbosity <= ELogVerbosity::Warning)
                {
                    FString Kind = L.Category.ToString() + TEXT(":");
                    for (const TCHAR C : L.Text.Left(48)) Kind.AppendChar(FChar::IsDigit(C) ? TEXT('#') : C);
                    Count = ++LogKinds.FindOrAdd(Kind);
                    ++LogTotals.FindOrAdd(L.Verbosity == ELogVerbosity::Warning ? TEXT("warnings") : TEXT("errors"));
                    const bool bDecade = Count >= 10 && FString::FromInt(Count).StartsWith(TEXT("1")) &&
                                         FString::FromInt(Count).RightChop(1).Replace(TEXT("0"), TEXT("")).IsEmpty();
                    if (Count > 3 && !bDecade) continue;
                }
                FObj E = Event(TEXT("log"));
                E->SetStringField(TEXT("level"), ToString(L.Verbosity));
                E->SetStringField(TEXT("cat"), L.Category.ToString());
                E->SetStringField(TEXT("msg"), L.Text.Left(2000));
                if (Count > 1) E->SetNumberField(TEXT("count"), Count);
                Write(E);
            }
        // Idle: nothing loading, spawning, moving cargo or answering; settled: idle, nothing moving and nothing left to
        // stream or compile for SettleSeconds.
        TArray<FString> NowReasons = ActivityReasons();
        if (NowReasons != Reasons || (NowReasons.IsEmpty() != bIdle))
        {
            const bool bWasIdle = bIdle;
            Reasons = NowReasons;
            bIdle = Reasons.IsEmpty();
            if (bIdle) IdleSince = T;
            FObj E = Event(bIdle ? TEXT("idle") : bWasIdle ? TEXT("busy") : TEXT("activity"));
            E->SetField(TEXT("reasons"), Strings(Reasons));
            Write(E);
        }
        double Speed = 0;
        TArray<FString> NowUnsettled = UnsettledReasons(Speed);
        // The camera too (a focus glides there; a frame taken meanwhile is blurred): still to within 0.5 cm / 0.05°.
        if (const USCViewerSubsystem* V = Viewer())
        {
            FTransform Cam = FTransform::Identity;
            if (const ASCFirstPersonCharacter* FP = V->GetFirstPerson()) Cam = FTransform(FP->GetViewRotation(), FP->Camera->GetComponentLocation());
            else if (const ASCViewerPawn* Pawn = V->GetViewerPawn()) Cam = Pawn->Camera->GetComponentTransform();
            if (!Cam.GetLocation().Equals(LastCamera.GetLocation(), 0.5) || !Cam.GetRotation().Equals(LastCamera.GetRotation(), FMath::DegreesToRadians(0.05)))
                NowUnsettled.Add(TEXT("camera"));
            LastCamera = Cam;
        }
        const bool bQuiet = bIdle && NowUnsettled.IsEmpty();
        if (!bQuiet) QuietSince = -1;
        else if (QuietSince < 0) QuietSince = T;
        constexpr double SettleSeconds = 0.5;
        const bool bNowSettled = bQuiet && T - QuietSince >= SettleSeconds;
        if (bNowSettled != bSettled)
        {
            bSettled = bNowSettled;
            FObj E = Event(bSettled ? TEXT("settled") : TEXT("unsettled"));
            if (bSettled) E->SetField(TEXT("idle_for_s"), Number(T - IdleSince, 0.01));
            else E->SetField(TEXT("why"), Strings(bIdle ? NowUnsettled : Reasons));
            Write(E);
        }
        Unsettled = NowUnsettled;
        // State: at StateHz while anything happens, every 10 s once settled; anomalies looked for at StateHz.
        if (T >= NextScan)
        {
            NextScan = T + 1.0 / StateHz;
            const FObj S = Snapshot();
            Scan(S);
            if (T >= NextState)
            {
                S->SetField(TEXT("speed_ms"), Number(Speed / 100, 0.001));
                Write(S);
                NextState = T + (bSettled ? 10.0 : 1.0 / StateHz);
            }
        }
        if (Renderer.IsBusy())
        {
            const bool bOtherwiseIdle = Reasons.Num() == 1 && Reasons.Contains(TEXT("rendering"));
            Renderer.Tick(bOtherwiseIdle && Unsettled.IsEmpty(), Unsettled.Contains(TEXT("streaming")) || Unsettled.Contains(TEXT("assets")) || Unsettled.Contains(TEXT("shaders")));
        }
        Video.Tick();
        // Deferred answers.
        for (int32 I = 0; I < Pending.Num();)
        {
            FPending& P = Pending[I];
            const bool bTimedOut = T - P.Started > P.Timeout;
            TSharedPtr<FJsonObject> Body = P.Poll(bTimedOut);
            if (!Body && bTimedOut) Body = Error(FString::Printf(TEXT("timed out after %.0f s"), P.Timeout));
            if (!Body) { ++I; continue; }
            Finish(P.Id, P.Path, P.Started, P.Done, Body.ToSharedRef());
            Pending.RemoveAt(I);
        }
        return true;
    }

    void Finish(int32 Id, const FString& Path, double Started, const FHttpResultCallback& Done, const FObj& Body)
    {
        bool bOK = true;
        Body->TryGetBoolField(TEXT("ok"), bOK);
        FObj E = Event(TEXT("rpc_done"));
        E->SetNumberField(TEXT("id"), Id);
        E->SetStringField(TEXT("path"), Path);
        E->SetBoolField(TEXT("ok"), bOK);
        E->SetField(TEXT("ms"), Number((Now() - Started) * 1000, 0.1));
        FString Err;
        if (Body->TryGetStringField(TEXT("error"), Err)) E->SetStringField(TEXT("error"), Err);
        Write(E);
        Done(Reply(Body));
    }

    /** Answer later: Poll returns the body once done (or when timed out, else an error is made). */
    void Defer(const FString& Path, double Timeout, bool bWait, const FHttpResultCallback& Done, TFunction<TSharedPtr<FJsonObject>(bool)> Poll)
    {
        FPending& P = Pending.AddDefaulted_GetRef();
        P.Id = CurrentId;
        P.Path = Path;
        P.Started = CurrentStart;
        P.Timeout = Timeout;
        P.Frame = GFrameCounter;
        P.bWait = bWait;
        P.Poll = MoveTemp(Poll);
        P.Done = Done;
    }
    void Defer(const FString& Path, double TimeoutS, FPoll Poll) override { Defer(Path, TimeoutS, false, CurrentDone, MoveTemp(Poll)); }
    int32 CurrentId = 0;
    double CurrentStart = 0;
    FHttpResultCallback CurrentDone; // the request an application route is handling (ISCRpcHost::Defer)

    // ------------------------------------------------------------------------------------------------ http
    /** Starts Port's listener on BindAddress: its router, or none when it cannot open there or the pin cannot be had. (A listener that runs
     *  already is left as it is, wherever that is, and its router returned.)
     *  A listener takes its address from [HTTPServer.Listeners] of the engine ini each time it starts: the section's
     *  defaults, then the first ListenerOverrides entry that names its port (FHttpListener::StartListening). The pin is such
     *  an entry, and it is in this process's configuration only during the call: a changed value that stayed there
     *  would be written to the user's ini by the next save of the file, whatever made it, and bind that port on the
     *  next run without the harness too. The HTTP server reads the section once, for all ports, when the first listener starts after the
     *  section was announced as changed, and keeps that: so a pinned listener also comes back on BindAddress when something stops and
     *  starts it, until somebody else announces a change (OnSectionsChanged). */
    static TSharedPtr<IHttpRouter> StartPinned(int32 Port)
    {
        const TCHAR* Section = ListenersSection;
        const TCHAR* Key = TEXT("ListenerOverrides");
        FConfigBranch* Branch = GConfig ? GConfig->FindBranch(TEXT("Engine"), GEngineIni) : nullptr;
        if (!Branch)
        {
            UE_LOGF(LogSCRpc, Error, "RPC_SERVER no engine configuration to pin a listener in");
            return nullptr;
        }
        FConfigFile& File = Branch->InMemoryFile;
        TArray<FString> Before;
        GConfig->GetArray(Section, Key, Before, GEngineIni);
        // As written in the ini (Before has its %GAMEDIR% and the like filled in): what is put back.
        TArray<FString> Written;
        if (const FConfigSection* Found = File.FindSection(Section))
        {
            TArray<const FConfigValue*> Values;
            Found->MultiFindPointer(Key, Values, true);
            for (const FConfigValue* Value : Values) Written.Add(Value->GetSavedValue());
        }
        const TArray<FString> Pins = SCRpcPolicy::Pin(Before, Port, BindAddress);
        const bool bPin = Pins != Before;
        // Every change of the configuration is also recorded, for saving it and for applying it again to a layer that comes later (a hotfix).
        // Putting the value back would be such a change too, so the record is put back as well.
        const bool bWasDirty = File.Dirty;
        const FConfigCommandStream Recorded = Branch->SavedLayer;
        if (bPin) GConfig->SetArray(Section, Key, Pins, GEngineIni);
        ON_SCOPE_EXIT
        {
            if (!bPin) return;
            if (Written.IsEmpty()) GConfig->RemoveKey(Section, Key, GEngineIni);
            else GConfig->SetArray(Section, Key, Written, GEngineIni);
            Branch->SavedLayer = Recorded;
            File.Dirty = bWasDirty;
        };
        Announce(); // from here on the next listener that starts makes the HTTP server read the section
        TArray<FString> Applied;
        GConfig->GetArray(Section, Key, Applied, GEngineIni);
        if (!SCRpcPolicy::IsPinned(Applied, Port, BindAddress))
        {
            UE_LOGF(LogSCRpc, Error, "RPC_SERVER the listener of port %d could not be pinned to %ls", Port, BindAddress);
            return nullptr;
        }
        return FHttpServerModule::Get().StartListener(Port);
    }
    static void Announce()
    {
        AnnouncingThread = FPlatformTLS::GetCurrentThreadId();
        FCoreDelegates::TSOnConfigSectionsChanged().Broadcast(GEngineIni, {FString(ListenersSection)});
        AnnouncingThread = 0;
    }

    /** Somebody else announced a change of the listeners' section (on whatever thread): the HTTP server will read the ini again,
     *  without the pin, when the next listener starts. The next tick pins this server's port anew. Until then a listener that is
     *  stopped and started can be on the ini's address; Dispatch refuses every caller but this machine there too. */
    void OnSectionsChanged(const FString& IniFilename, const TSet<FString>& SectionNames)
    {
        if (IniFilename == GEngineIni && SectionNames.Contains(ListenersSection) && AnnouncingThread != FPlatformTLS::GetCurrentThreadId()) bPinLost = true;
    }

    /** Whether nobody has Port on BindAddress, in this process or another. (Another address on the same port, "any" included, does not
     *  count on Windows: a listener there and one here can be open at once.) */
    static bool IsPortFree(int32 Port)
    {
        ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
        const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
        bool bValid = false;
        Address->SetIp(BindAddress, bValid);
        Address->SetPort(Port);
        const FUniqueSocket Socket = Sockets->CreateUniqueSocket(NAME_Stream, TEXT("SCRpc port"), Address->GetProtocolType());
        return bValid && Socket && Socket->Bind(*Address);
    }

    void StopHttp()
    {
        if (Router)
            for (const FHttpRouteHandle& H : Routes) Router->UnbindRoute(H);
        // The port goes with the session, from callers that still wait for an answer too: one that is open at the next start is somebody else's.
        // So is the listener from then on, and the pin is withdrawn. (When the engine exits, the HTTP server closes all of them.)
        if (bListening && !IsEngineExitRequested())
        {
            if (FHttpServerModule::Get().IsListening(Port, Router)) FHttpServerModule::Get().StopListener(Port);
            Announce();
        }
        Routes.Reset();
        ReadOnly.Reset();
        Router.Reset();
        if (bListening) ListeningPort = 0;
        bListening = false;
    }

    void StartHttp(int32 InPort)
    {
        Port = InPort;
        // Loopback whatever [HTTPServer.Listeners] says (VIEW-1): a machine whose ini opens its HTTP servers to the
        // network (Remote Control, a web UI) must not open /console, /quit and file writes with them. Without the pin
        // there is no server. Dispatch refuses a caller that is not this machine as well.
        // And a port of its own: one that a listener of another module of this process has open, or another program on this address (IsPortFree),
        // stays with it, with its callers. The harness has none open here: it closes its own when a session ends.
        FHttpServerModule& Http = FHttpServerModule::Get();
        auto NotStarted = [this](const FString& Why) {
            StopHttp();
            UE_LOGF(LogSCRpc, Error, "RPC_SERVER not started: %ls", *Why);
        };
        if (!IsPortFree(Port)) return NotStarted(FString::Printf(TEXT("%s:%d is in use"), BindAddress, Port));
        Router = StartPinned(Port);
        if (!Router)
        {
            // The pin withdrawn, which the HTTP server has read by the time a listener fails: the next one that starts reads the ini. (This one
            // stays registered, closed and without a route: the engine has no call that removes it, and its StartAllListeners opens it.)
            Announce();
            return NotStarted(FString::Printf(TEXT("no listener on %s:%d"), BindAddress, Port));
        }
        // Still free: the router is that of a listener which was running, on another address.
        if (IsPortFree(Port)) return NotStarted(FString::Printf(TEXT("something else in this process has port %d open on another address"), Port));
        // bReadOnly: the route only reads and also answers GET; every other route answers POST only (SCRpcPolicy.h).
        // Both verbs are bound so that a refused GET gets a 405 that says why, not the router's 404.
        // Paths something else in this process answers on this port: the router keeps the first binding and gives no handle. (Whether somebody has
        // registered a preprocessor with it, the router tells nobody; the engine leaves it to its HTTP server's callers to agree about ports.)
        TArray<FString> Taken;
        auto Bind = [this, &Taken](const TCHAR* Path, FHandler Handler, bool bReadOnly = false) {
            TWeakPtr<FSCRpcServer> Weak = AsShared();
            const FString P = Path;
            if (bReadOnly) ReadOnly.Add(P);
            const FHttpRouteHandle Bound = Router->BindRoute(FHttpPath(Path), EHttpServerRequestVerbs::VERB_GET | EHttpServerRequestVerbs::VERB_POST,
                FHttpRequestHandler::CreateLambda([Weak, P, Handler](const FHttpServerRequest& Request, const FHttpResultCallback& Done) {
                    const TSharedPtr<FSCRpcServer> Self = Weak.Pin();
                    if (!Self) return false;
                    Self->Dispatch(P, Request, Handler, Done);
                    return true;
                }));
            if (Bound) Routes.Add(Bound);
            else Taken.Add(P);
        };
        Bind(TEXT("/health"), [this](auto&, auto& Done) { Respond(Done, Health()); }, true);
        Bind(TEXT("/state"), [this](auto&, auto& Done) { FObj S = Snapshot(); S->SetBoolField(TEXT("ok"), true); Respond(Done, S); }, true);
        Bind(TEXT("/catalog"), [this](auto&, auto& Done) { Respond(Done, CatalogBody()); }, true);
        Bind(TEXT("/mark"), [this](auto& B, auto& Done) {
            FObj E = Event(TEXT("mark"));
            E->SetStringField(TEXT("note"), Str(B, TEXT("note")));
            Write(E);
            UE_LOGF(LogSCRpc, Display, "RPC_MARK %ls", *Str(B, TEXT("note")));
            Respond(Done, Ok());
        });
        Bind(TEXT("/wait"), [this](auto& B, auto& Done) { Wait(B, Done); });
        Bind(TEXT("/console"), [this](auto& B, auto& Done) { Console(B, Done); });
        Bind(TEXT("/load"), [this](auto& B, auto& Done) { LoadShip(B, Done); });
        Bind(TEXT("/unload"), [this](auto&, auto& Done) {
            if (USCViewerSubsystem* V = Viewer()) V->Unload();
            Respond(Done, Ok());
        });
        Bind(TEXT("/environment"), [this](auto& B, auto& Done) {
            USCViewerSubsystem* V = Viewer();
            if (!V) return Respond(Done, Error(TEXT("no viewer")));
            V->SetEnvironment(Str(B, TEXT("folder")));
            Respond(Done, Ok());
        });
        Bind(TEXT("/outdoors"), [this](auto& B, auto& Done) {
            USCViewerSubsystem* V = Viewer();
            if (!V) return Respond(Done, Error(TEXT("no viewer")));
            if (!FSCOutdoors::IsOpen()) return Respond(Done, Error(TEXT("Outdoors is not released")));
            const FString Action = Str(B, TEXT("action"));
            TOptional<FString> Biome;
            if (B->HasField(TEXT("biome")))
            {
                Biome = FSCOutdoors::ParseBiome(Str(B, TEXT("biome")));
                if (!Biome) return Respond(Done, Error(TEXT("Unknown Outdoors biome")));
            }
            TOptional<ESCSkyWeather> Weather;
            if (B->HasField(TEXT("weather")))
            {
                Weather = FSCOutdoors::ParseWeather(Str(B, TEXT("weather")));
                if (!Weather) return Respond(Done, Error(TEXT("Choose clear, broken, deck or storm")));
            }
            double Hour = 0;
            const bool bHour = B->HasField(TEXT("hour"));
            if (bHour && (!B->TryGetNumberField(TEXT("hour"), Hour) || !FMath::IsFinite(Hour) || Hour < 0 || Hour >= 24))
                return Respond(Done, Error(TEXT("Hour must be in [0, 24)")));
            if (Action == TEXT("choose") && Biome) V->ChooseOutdoorsBiome(*Biome);
            else if (Action == TEXT("build")) V->AnswerOutdoorsBiomeNotice(true);
            else if (Action == TEXT("defer")) V->AnswerOutdoorsBiomeNotice(false);
            else if (Action == TEXT("cancel")) V->CancelOutdoorsBiome();
            else if (!Action.IsEmpty()) return Respond(Done, Error(TEXT("Choose requires a biome. Other actions are build, defer and cancel.")));
            else if (Biome) V->SetOutdoorsBiome(*Biome);
            if (Weather) V->SetWeather(Weather, {}, false);
            if (bHour)
            {
                const FRotator Rotation = FSCOutdoors::SunAtHour(Hour);
                V->SetSun(float(Rotation.Pitch), float(Rotation.Yaw), false);
            }
            FObj O = Ok();
            O->SetStringField(TEXT("biome"), V->GetOutdoorsBiome());
            O->SetStringField(TEXT("active_biome"), V->GetActiveOutdoorsBiome());
            O->SetBoolField(TEXT("loading"), V->IsEnvironmentLoading());
            O->SetNumberField(TEXT("progress"), V->GetEnvironmentProgress());
            O->SetStringField(TEXT("phase"), V->GetEnvironmentPhaseText());
            O->SetStringField(TEXT("notice"), V->GetOutdoorsBiomeNotice());
            O->SetStringField(TEXT("failure"), V->GetOutdoorsBiomeFailure());
            O->SetBoolField(TEXT("archive_ready"), V->CanBuildOutdoorsBiome());
            Respond(Done, O);
        });
        // Outdoors sun and weather. cloud_time holds the wind at an authored time for captures.
        Bind(TEXT("/sky"), [this](auto& B, auto& Done) {
            USCViewerSubsystem* V = Viewer();
            if (!V) return Respond(Done, Error(TEXT("no viewer")));
            TOptional<ESCSkyWeather> Weather;
            TOptional<bool> Low;
            TOptional<double> CloudTime;
            const bool bSave = Flag(B, TEXT("save"), true);
            bool bInstant = false;
            if (B->HasField(TEXT("instant")) && !B->TryGetBoolField(TEXT("instant"), bInstant))
                return Respond(Done, Error(TEXT("instant requires a boolean")));
            if (B->HasField(TEXT("weather")))
            {
                const auto Choice = FSCOutdoors::ParseWeather(Str(B, TEXT("weather")));
                if (!Choice) return Respond(Done, Error(TEXT("weather: clear, broken, deck, storm, snow or blizzard")));
                Weather = Choice;
            }
            if (B->HasField(TEXT("low_cloud_quality")))
            {
                bool bLow;
                if (!B->TryGetBoolField(TEXT("low_cloud_quality"), bLow))
                    return Respond(Done, Error(TEXT("low_cloud_quality requires a boolean")));
                Low = bLow;
            }
            if (B->HasField(TEXT("cloud_time")))
            {
                double Seconds;
                if (!B->TryGetNumberField(TEXT("cloud_time"), Seconds) || !FMath::IsFinite(Seconds) || Seconds < 0)
                    return Respond(Done, Error(TEXT("cloud_time requires nonnegative seconds")));
                CloudTime = Seconds;
            }
            TOptional<float> Height, Heading;
            const struct { const TCHAR* Key; TOptional<float>& Field; } Angles[] = {
                {TEXT("sun_height"), Height}, {TEXT("sun_heading"), Heading}};
            for (const auto& [Key, Field] : Angles)
            {
                if (!B->HasField(Key)) continue;
                double Value;
                if (!B->TryGetNumberField(Key, Value) || !FMath::IsFinite(float(Value)))
                    return Respond(Done, Error(FString(Key) + TEXT(" requires finite degrees")));
                Field = float(Value);
            }
            if (Height || Heading) V->SetSun(Height, Heading, bSave);
            if (Weather || Low || CloudTime || bInstant) V->SetWeather(Weather, Low, bSave, CloudTime, bInstant);
            FObj O = Ok();
            O->SetBoolField(TEXT("outdoors"), V->IsOutdoors());
            O->SetNumberField(TEXT("sun_height"), V->GetSunHeight());
            O->SetNumberField(TEXT("sun_heading"), V->GetSunHeading());
            O->SetStringField(TEXT("weather"), FSCOutdoors::WeatherId(V->GetWeather()));
            O->SetBoolField(TEXT("low_cloud_quality"), V->IsLowCloudQuality());
            Respond(Done, O);
        });
        // The application's routes (SCRpcExtension.h; UnrealCitizen: /cargo, /ship, /garage).
        for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All())
        {
            TMap<FString, ISCRpcExtension::FRoute> Extra;
            X->Routes(Extra);
            for (auto& [Path, Route] : Extra)
                Bind(*Path, [this, Route](auto& B, auto& Done) {
                    CurrentDone = Done;
                    Route(B, *this, [this, Done](const TSharedPtr<FJsonObject>& Body) { Respond(Done, Body.ToSharedRef()); });
                });
        }
        Bind(TEXT("/ship/spawn"), [this](auto& B, auto& Done) { SpawnShip(B, Done); });
        Bind(TEXT("/ship/despawn"), [this](auto& B, auto& Done) {
            USCViewerSubsystem* V = Viewer();
            const int32 Id = int32(Num(B, TEXT("id"), -1));
            if (!V || !V->DestroyVehicleInstance(Id)) return Respond(Done, Error(FString::Printf(TEXT("no extra vehicle instance %d (0 is the loaded vehicle: unload)"), Id)));
            Respond(Done, Ok());
        });
        Bind(TEXT("/camera"), [this](auto& B, auto& Done) { Camera(B, Done); });
        Bind(TEXT("/pose"), [this](auto& B, auto& Done) { Respond(Done, ApplyPose(B)); });
        const bool bAnchorMeasure = FParse::Param(FCommandLine::Get(), TEXT("SCAnchorMeasure"));
        if (bAnchorMeasure)
            Bind(TEXT("/measure/card"), [this](auto& B, auto& Done) { Respond(Done, MeasureCard(B)); });
        Bind(TEXT("/screenshot"), [this](auto& B, auto& Done) { Screenshot(B, Done); });
        Bind(TEXT("/render"), [this, bAnchorMeasure](auto& B, auto& Done) {
            if (Str(B, TEXT("action")) == TEXT("status")) return Respond(Done, Renderer.Describe());
            FString Why;
            if (!Renderer.Start(World(), B, [this, bAnchorMeasure](const auto& Body) {
                    return Body->HasField(TEXT("ship")) ? ApplyPose(Body) : ApplyCamera(Body, bAnchorMeasure);
                }, Why))
                return Respond(Done, Error(Why));
            Defer(TEXT("/render"), Num(B, TEXT("timeout_s"), 3600), true, Done, [this](bool bTimeout) -> TSharedPtr<FJsonObject> {
                if (bTimeout) Renderer.Stop(TEXT("render timed out"));
                return Renderer.IsBusy() ? nullptr : TSharedPtr<FJsonObject>(Renderer.Describe());
            });
        });
        Bind(TEXT("/record"), [this](auto& B, auto& Done) { Record(B, Done); });
        Bind(TEXT("/ui"), [this](auto& B, auto& Done) {
            USCViewerSubsystem* V = Viewer();
            if (!V) return Respond(Done, Error(TEXT("no viewer")));
            // The application's menu (SCViewerShell): {menu: true|false} opens or closes it.
            if (B->HasField(TEXT("menu"))) SCViewerShell::SetMenuOpen(V, Flag(B, TEXT("menu"), false));
            FObj O = Ok();
            O->SetBoolField(TEXT("menu"), SCViewerShell::IsMenuOpen(V));
            Respond(Done, O);
        });
        Bind(TEXT("/quit"), [this](auto& B, auto& Done) {
            Respond(Done, Ok());
            Renderer.Stop(TEXT("quit"));
            FPlatformMisc::RequestExitWithStatus(false, uint8(Num(B, TEXT("code"), 0)));
        });
        // A listener that somebody had registered and closed can have routes. A client would talk to somebody else there, so it is closed
        // again, and the pin withdrawn here too.
        if (!Taken.IsEmpty())
        {
            Http.StopListener(Port);
            Announce();
            return NotStarted(FString::Printf(TEXT("port %d is shared with something else in this process, which answers %s"), Port, *FString::Join(Taken, TEXT(", "))));
        }
        bListening = true;
        ListeningPort = Port;
        UE_LOGF(LogSCRpc, Display, "RPC_SERVER listening http://%ls:%d routes=%d bind=pinned get=%ls", BindAddress, Port, Routes.Num(),
               *FString::Join(ReadOnly, TEXT(",")));
    }
    static constexpr const TCHAR* BindAddress = TEXT("127.0.0.1");
    static constexpr const TCHAR* ListenersSection = TEXT("HTTPServer.Listeners");
    inline static int32 ListeningPort = 0; // of this process's server, 0 without one (game thread)
    inline static std::atomic<uint32> AnnouncingThread{0}; // the thread on which Announce speaks
    std::atomic<bool> bPinLost{false};
    FDelegateHandle SectionsHandle;
    TSet<FString> ReadOnly; // routes that also answer GET
    bool bListening = false;

    void Dispatch(const FString& Path, const FHttpServerRequest& Request, const FHandler& Handler, const FHttpResultCallback& Done)
    {
        if (const SCRpcPolicy::FRefusal No = SCRpcPolicy::Check(ReadOnly.Contains(Path), Request.Verb, Request.Headers,
                                                               Request.PeerAddress ? Request.PeerAddress->ToString(false) : FString());
            No.IsRefused())
        {
            FObj E = Event(TEXT("rpc_refused"));
            E->SetStringField(TEXT("path"), Path);
            E->SetNumberField(TEXT("code"), int32(No.Code));
            E->SetStringField(TEXT("error"), No.Error);
            Write(E);
            UE_LOGF(LogSCRpc, Display, "RPC_REFUSED path=%ls code=%d %ls", *Path, int32(No.Code), *No.Error);
            Done(Reply(No.Code, Error(No.Error)));
            return;
        }
        TSharedPtr<FJsonObject> Body;
        FString Text;
        if (!Request.Body.IsEmpty())
        {
            const FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Request.Body.GetData()), Request.Body.Num());
            Text = FString::ConstructFromPtrSize(Conv.Get(), Conv.Length());
            Body = Parse(Text);
            if (!Body)
            {
                Done(Reply(EHttpServerResponseCodes::BadRequest, Error(TEXT("body is not a JSON object"))));
                return;
            }
        }
        if (!Body) Body = MakeShared<FJsonObject>();
        // GET ?key=value, for the routes that read. A POST's arguments are its JSON body alone.
        if (Request.Verb == EHttpServerRequestVerbs::VERB_GET)
            for (const auto& [Key, Value] : Request.QueryParams) Body->SetStringField(Key, Value);
        CurrentId = NextRequest++;
        CurrentStart = Now();
        FObj E = Event(TEXT("rpc"));
        E->SetNumberField(TEXT("id"), CurrentId);
        E->SetStringField(TEXT("path"), Path);
        if (Body->Values.Num()) E->SetObjectField(TEXT("body"), Body);
        Write(E);
        CurrentPath = Path;
        Handler(Body, Done);
    }
    FString CurrentPath;
    void Respond(const FHttpResultCallback& Done, const FObj& Body) { Finish(CurrentId, CurrentPath, CurrentStart, Done, Body); }

    // ------------------------------------------------------------------------------------------------ handlers
    FObj Health() const
    {
        FObj O = Ok();
        O->SetNumberField(TEXT("port"), Port);
        O->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
        O->SetStringField(TEXT("log"), bLogOpen ? Log.Path : FString());
        O->SetBoolField(TEXT("idle"), bIdle);
        O->SetBoolField(TEXT("settled"), bSettled);
        O->SetField(TEXT("reasons"), Strings(Reasons));
        O->SetNumberField(TEXT("anomalies_total"), AnomalyCount);
        O->SetNumberField(TEXT("warnings"), LogTotals.FindRef(TEXT("warnings")));
        O->SetNumberField(TEXT("errors"), LogTotals.FindRef(TEXT("errors")));
        O->SetNumberField(TEXT("frame"), double(GFrameCounter));
        return O;
    }

    FObj CatalogBody() const
    {
        FObj O = MakeShared<FJsonObject>();
        for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All()) X->Catalog(World(), *O);
        O->SetBoolField(TEXT("ok"), true);
        if (const USCViewerSubsystem* V = Viewer())
        {
            // Listed on demand: environments_ready false and no environments_error means "in progress, poll again";
            // environments_error is final for this archive session (the listing or the archive open failed, the session was
            // lost, or no archive is open).
            V->RequestCatalog();
            O->SetField(TEXT("environments"), Strings(V->GetEnvironmentChoices()));
            O->SetBoolField(TEXT("environments_ready"), V->GetCatalog().bReady);
            if (const FString Error = V->GetCatalogError(); !Error.IsEmpty()) O->SetStringField(TEXT("environments_error"), Error);
        }
        return O;
    }

    void Wait(const TSharedPtr<FJsonObject>& B, const FHttpResultCallback& Done)
    {
        // until: idle | settled | lift_idle (lift: <id>, default every lift; WP-P5: no request queued, not moving, no door in
        // motion) | a condition of the application's (UnrealCitizen: job, with job: <id>, finished). The condition must hold on a frame after the request (what the previous
        // request started has been seen); min_s: and not before this many seconds.
        const FString Until = Str(B, TEXT("until"), TEXT("settled"));
        const int32 LiftId = int32(Num(B, TEXT("lift"), -1));
        const double MinS = Num(B, TEXT("min_s"), 0);
        const uint64 Frame = GFrameCounter;
        const double Started = Now();
        const bool bOwn = Until == TEXT("idle") || Until == TEXT("settled") || Until == TEXT("lift_idle");
        if (!bOwn)
        {
            bool bKnown = false, bReached = false;
            FJsonObject Probe;
            FString Err;
            for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All()) bKnown = bKnown || X->Wait(World(), Until, B, bReached, Probe, Err);
            if (!bKnown) return Respond(Done, Error(FString::Printf(TEXT("until: idle, settled, lift_idle or an application's condition ('%s' is none)"), *Until)));
        }
        Defer(TEXT("/wait"), Num(B, TEXT("timeout_s"), 120), true, Done, [this, B, Until, LiftId, MinS, Frame, Started](bool bTimedOut) -> TSharedPtr<FJsonObject> {
            if (GFrameCounter < Frame + 2 || (Now() - Started < MinS && !bTimedOut)) return nullptr;
            bool bReached = false;
            FObj O = MakeShared<FJsonObject>();
            if (Until == TEXT("lift_idle"))
            {
                const USCViewerSubsystem* V = Viewer();
                const ASCVehicle* Vehicle = V ? V->GetVehicle() : nullptr;
                if (!Vehicle || Vehicle->Lifts.IsEmpty() || (LiftId >= 0 && !Vehicle->Lifts.IsValidIndex(LiftId)))
                    return Error(FString::Printf(TEXT("no lift %d"), LiftId));
                bReached = true;
                for (int32 I = 0; I < Vehicle->Lifts.Num(); ++I)
                    // WP-N5b: an input waiting for the lift's grant (one round trip) or a grant still held is not idle yet.
                    if (LiftId < 0 || I == LiftId) bReached &= Vehicle->IsLiftSettled(I);
                O->SetField(TEXT("lifts"), LiftsJson());
            }
            else if (Until == TEXT("idle") || Until == TEXT("settled")) bReached = Until == TEXT("idle") ? bIdle : bSettled;
            else
            {
                FString Err;
                for (const TSharedRef<ISCRpcExtension>& X : SCRpcExtensions::All())
                    if (X->Wait(World(), Until, B, bReached, *O, Err)) break;
                if (!Err.IsEmpty()) return Error(Err);
            }
            if (!bReached && !bTimedOut) return nullptr;
            O->SetBoolField(TEXT("ok"), bReached);
            O->SetStringField(TEXT("until"), Until);
            O->SetField(TEXT("waited_s"), Number(Now() - Started, 0.01));
            O->SetBoolField(TEXT("idle"), bIdle);
            O->SetBoolField(TEXT("settled"), bSettled);
            O->SetField(TEXT("reasons"), Strings(Reasons));
            O->SetField(TEXT("unsettled"), Strings(Unsettled));
            O->SetField(TEXT("anomalies"), Strings(Anomalies.Array()));
            if (!bReached) O->SetStringField(TEXT("error"), TEXT("timed out"));
            return O;
        });
    }

    void Console(const TSharedPtr<FJsonObject>& B, const FHttpResultCallback& Done)
    {
        const FString Cmd = Str(B, TEXT("cmd"));
        UWorld* W = World();
        if (Cmd.IsEmpty() || !W) return Respond(Done, Error(TEXT("cmd is needed (and a world)")));
        Capture->BeginCapture();
        bool bHandled;
        if (APlayerController* PC = W->GetFirstPlayerController())
        {
            PC->ConsoleCommand(Cmd);
            bHandled = true;
        }
        else bHandled = GEngine->Exec(W, *Cmd);
        GLog->Flush();
        FObj O = Ok();
        O->SetBoolField(TEXT("handled"), bHandled);
        O->SetField(TEXT("lines"), Strings(Capture->EndCapture()));
        Respond(Done, O);
    }

    void LoadShip(const TSharedPtr<FJsonObject>& B, const FHttpResultCallback& Done)
    {
        USCViewerSubsystem* V = Viewer();
        const FString Entity = Str(B, TEXT("entity"));
        if (!V || Entity.IsEmpty()) return Respond(Done, Error(TEXT("entity is needed")));
        if (!V->CanLoad(Entity))
            return Respond(Done, Error(V->CanReadArchive() || !USCViewerSubsystem::CookedShipLevel(Entity).IsEmpty()
                                           ? TEXT("cannot load now (archive not ready, or a load is running)")
                                           : TEXT("the ship is not prepared and this build reads no archive")));
        if (!V->LoadEntity(Entity, nullptr)) return Respond(Done, Error(TEXT("load refused (one is running?)")));
        Respond(Done, Ok());
    }

    void SpawnShip(const TSharedPtr<FJsonObject>& B, const FHttpResultCallback& Done)
    {
        USCViewerSubsystem* V = Viewer();
        if (!V || !V->GetVehicle()) return Respond(Done, Error(TEXT("no loaded vehicle (instances spawn beside it)")));
        const FString Entity = Str(B, TEXT("entity"), TEXT("loaded"));
        int32 Id;
        if (B->HasField(TEXT("x_m")) && B->HasField(TEXT("y_m")))
        {
            const double Z = B->HasField(TEXT("z_m")) ? Num(B, TEXT("z_m"), 0) * 100 : V->GetVehicle()->LowestVisibleZ();
            Id = V->SpawnVehicleInstance(Entity, FTransform(FRotator(0, Num(B, TEXT("yaw"), 0), 0), FVector(Num(B, TEXT("x_m"), 0) * 100, Num(B, TEXT("y_m"), 0) * 100, Z)), /*bRest=*/!V->IsSpace());
        }
        else Id = V->SpawnVehicleInstance(Entity);
        if (Id == INDEX_NONE) return Respond(Done, Error(TEXT("spawn refused")));
        FObj O = Ok();
        O->SetNumberField(TEXT("id"), Id);
        if (!Flag(B, TEXT("wait"), false)) return Respond(Done, O);
        // wait: answer when the instance is ready (or failed).
        Defer(TEXT("/ship/spawn"), Num(B, TEXT("timeout_s"), 600), false, Done, [this, Id, O](bool) -> TSharedPtr<FJsonObject> {
            const USCViewerSubsystem* Vw = Viewer();
            for (const FSCVehicleInstanceInfo& I : Vw ? Vw->GetVehicleInstances() : TArray<FSCVehicleInstanceInfo>())
                if (I.Id == Id)
                {
                    if (I.State == ESCVehicleInstanceState::Ready) return O;
                    if (I.State == ESCVehicleInstanceState::Failed) return Error(I.Error);
                    return nullptr;
                }
            return Error(TEXT("the instance is gone"));
        });
    }

    FObj ApplyCamera(const TSharedPtr<FJsonObject>& B, bool bFullRotation = false)
    {
        USCViewerSubsystem* V = Viewer();
        if (!V) return Error(TEXT("no viewer"));
        const FString Mode = Str(B, TEXT("mode"));
        if (!Mode.IsEmpty())
        {
            const ESCCameraMode M = Mode == TEXT("first") ? ESCCameraMode::FirstPerson : Mode == TEXT("orbit") ? ESCCameraMode::Orbit : ESCCameraMode::Fly;
            if (!V->SetCameraMode(M)) return Error(TEXT("camera mode refused"));
        }
        FVector At, LookAt;
        const bool bAt = Vec(B, TEXT("at"), At), bLook = Vec(B, TEXT("look_at"), LookAt);
        const FString Focus = Str(B, TEXT("focus"));
        if (bAt || !Focus.IsEmpty())
        {
            if (V->GetCameraMode() == ESCCameraMode::FirstPerson && !V->SetCameraMode(ESCCameraMode::Fly))
                return Error(TEXT("cannot leave first person"));
            // A pose (at) is the fly camera's: the orbit camera keeps its own pivot and distance, and puts a view set on it
            // elsewhere (below the floor in the C2 hangar).
            if (bAt && Mode.IsEmpty() && V->GetCameraMode() == ESCCameraMode::Orbit && !V->SetCameraMode(ESCCameraMode::Fly))
                return Error(TEXT("cannot switch to the fly camera"));
            ASCViewerPawn* Pawn = V->GetViewerPawn();
            if (!Pawn) return Error(TEXT("no viewer pawn"));
            if (!Focus.IsEmpty())
            {
                FBox Box(ForceInit);
                for (const FSCVehicleInstanceInfo& I : V->GetVehicleInstances())
                    if (I.Actor.IsValid() && (Focus == TEXT("all") || FString::FromInt(I.Id) == Focus)) Box += FSCEnvironment::SolidBounds(I.Actor.Get());
                if (!Box.IsValid) return Error(TEXT("focus: a vehicle id or all"));
                Pawn->FocusBounds(Box);
            }
            else
            {
                FVector Rot(0, 0, 0);
                const FRotator R = bLook ? (LookAt - At).Rotation() : Vec(B, TEXT("rot"), Rot, 1) ? FRotator(Rot.X, Rot.Y, Rot.Z) : Pawn->Camera->GetComponentRotation();
                Pawn->SetView(At, R);
                if (bFullRotation && V->GetCameraMode() == ESCCameraMode::Fly) Pawn->SetActorRotation(R);
            }
        }
        FObj O = Ok();
        O->SetStringField(TEXT("mode"), StaticEnum<ESCCameraMode>()->GetNameStringByValue(int64(V->GetCameraMode())));
        return O;
    }

    void Camera(const TSharedPtr<FJsonObject>& B, const FHttpResultCallback& Done)
    {
        Respond(Done, ApplyCamera(B));
    }

    bool PrepareAnchorScene(USCViewerSubsystem& V)
    {
        UWorld* W = V.GetWorld();
        if (!W || W->OriginLocation != FIntVector::ZeroValue) return false;
        auto* Settings = W->GetWorldSettings();
        Settings->bEnableWorldBoundsChecks = false;
        Settings->bEnableWorldOriginRebasing = false;
        if (!V.IsSpace())
        {
            V.SetSpaceSunLux(0);
            V.SetSpace(true);
        }
        return true;
    }

    FObj ApplyPose(const TSharedPtr<FJsonObject>& B)
    {
        auto* V = Viewer();
        if (!V) return Error(TEXT("no viewer"));
        if (FParse::Param(FCommandLine::Get(), TEXT("SCAnchorMeasure")) && !PrepareAnchorScene(*V))
            return Error(TEXT("anchor test needs world origin zero"));
        if (!B->HasField(TEXT("ship")) && !B->HasField(TEXT("camera"))) return Error(TEXT("supply ship or camera"));
        const TSharedPtr<FJsonObject>* Object;
        FTransform ShipPose, CameraPose;
        auto* Ship = B->HasField(TEXT("ship")) ? V->GetVehicle() : nullptr;
        if (B->HasField(TEXT("ship")) && (!Ship || !B->TryGetObjectField(TEXT("ship"), Object) || !SCRpcPose::Read(*Object, ShipPose)))
            return Error(TEXT("ship needs the primary vehicle and a pose with at and rot"));
        const bool bCamera = B->HasField(TEXT("camera"));
        double Fov = 0;
        if (bCamera)
        {
            if (!B->TryGetObjectField(TEXT("camera"), Object) || !SCRpcPose::Read(*Object, CameraPose))
                return Error(TEXT("camera needs a pose with at and rot"));
            if (Flag(*Object, TEXT("relative_to_ship"), false))
            {
                if (!Ship) return Error(TEXT("relative camera needs a ship pose in the same request"));
                CameraPose = CameraPose * ShipPose;
                if (CameraPose.ContainsNaN()) return Error(TEXT("relative camera pose is outside the numeric range"));
            }
            if ((*Object)->HasField(TEXT("fov")) && (!(*Object)->TryGetNumberField(TEXT("fov"), Fov) || !(Fov > 0 && Fov < 180)))
                return Error(TEXT("camera fov must be between zero and 180 degrees"));
            if (!V->SetCameraMode(ESCCameraMode::Fly) || !V->GetViewerPawn()) return Error(TEXT("fly camera unavailable"));
        }
        FObj Out = Ok();
        if (Ship)
        {
            Ship->SetActorLocationAndRotation(ShipPose.GetLocation(), ShipPose.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
            Out->SetObjectField(TEXT("ship"), SCRpcPose::Write(Ship->GetActorTransform()));
        }
        if (bCamera)
        {
            auto* Pawn = V->GetViewerPawn();
            Pawn->SetView(CameraPose.GetLocation(), CameraPose.Rotator());
            Pawn->SetActorRotation(CameraPose.GetRotation());
            if (Fov > 0) Pawn->Camera->SetFieldOfView(float(Fov));
            Out->SetObjectField(TEXT("camera"), SCRpcPose::Write(Pawn->Camera->GetComponentTransform()));
        }
        return Out;
    }

    TWeakObjectPtr<AActor> AnchorCard;

    FObj MeasureCard(const TSharedPtr<FJsonObject>& B)
    {
        FTransform Pose;
        auto* V = Viewer();
        auto* World = V ? V->GetWorld() : nullptr;
        if (!World || !SCRpcPose::Read(B, Pose)) return Error(TEXT("card needs a world, at and rot"));
        if (!PrepareAnchorScene(*V)) return Error(TEXT("anchor test needs world origin zero"));
        if (!AnchorCard.IsValid())
        {
            auto* Box = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
            auto* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
            auto* Card = Box && Material ? World->SpawnActor<AActor>() : nullptr;
            if (!Card) return Error(TEXT("cannot create the checker card"));
            auto* Root = NewObject<USceneComponent>(Card);
            Card->SetRootComponent(Root);
            Root->RegisterComponent();
            Card->SetActorTransform(Pose);
            auto* Light = NewObject<UDirectionalLightComponent>(Card);
            Light->SetupAttachment(Root);
            Light->SetIntensity(8.f);
            Light->RegisterComponent();
            for (int32 Shade = 0; Shade < 2; ++Shade)
            {
                auto* Squares = NewObject<UInstancedStaticMeshComponent>(Card);
                Squares->SetupAttachment(Root);
                Squares->SetStaticMesh(Box);
                Squares->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                auto* Tint = UMaterialInstanceDynamic::Create(Material, Squares);
                Tint->SetVectorParameterValue(TEXT("Color"), Shade ? FLinearColor::White : FLinearColor(0.015f, 0.015f, 0.015f));
                Squares->SetMaterial(0, Tint);
                Squares->RegisterComponent();
                for (int32 Y = 0; Y < 8; ++Y)
                    for (int32 Z = 0; Z < 8; ++Z)
                        if ((Y + Z) % 2 == Shade)
                            Squares->AddInstance(FTransform(FQuat::Identity, FVector(0, 5 * (Y - 3.5), 5 * (Z - 3.5)), FVector(0.002, 0.05, 0.05)));
            }
            AnchorCard = Card;
        }
        AnchorCard->SetActorTransform(Pose);
        return Ok();
    }

    // Dynamic resolution (Basic lighting, SCLook::ApplyBasicLighting) is held at full resolution while a screenshot or a
    // recording runs: their output must not depend on the GPU load of the moment. Counted: they may overlap.
    int32 DynamicResolutionHolds = 0;
    bool bRecordingHold = false;
    bool HoldDynamicResolution()
    {
        if (!GEngine) return false;
        FDynamicResolutionStateInfos Infos;
        GEngine->GetDynamicResolutionCurrentStateInfos(Infos);
        if (DynamicResolutionHolds++ == 0) GEngine->PauseDynamicResolution();
        return Infos.Status == EDynamicResolutionStatus::Enabled; // it was changing the resolution
    }
    void ReleaseDynamicResolution()
    {
        if (GEngine && DynamicResolutionHolds > 0 && --DynamicResolutionHolds == 0) GEngine->ResumeDynamicResolution();
    }

    void EndRecordingHold()
    {
        bRecordingHold = false;
        ReleaseDynamicResolution();
    }

    // One picture at a time: the engine keeps one request, and a second picture would share the first one's quality.
    bool bTakingPicture = false;
    TOptional<SCLook::FPictureQuality> PictureQuality;
    void EndPicture()
    {
        PictureQuality.Reset();
        ReleaseDynamicResolution();
        bTakingPicture = false;
    }

    void Screenshot(const TSharedPtr<FJsonObject>& B, const FHttpResultCallback& Done)
    {
        if (bTakingPicture) return Respond(Done, Error(TEXT("another picture is being taken")));
        bTakingPicture = true;
        FString Path = Str(B, TEXT("path"));
        if (Path.IsEmpty())
        {
            FString Dir = FPaths::ProjectSavedDir() / TEXT("Screenshots/rpc");
            FParse::Value(FCommandLine::Get(), TEXT("SCShotDir="), Dir);
            Path = FPaths::Combine(Dir, Str(B, TEXT("name"), FString::Printf(TEXT("shot-%d"), CurrentId)) + TEXT(".png"));
        }
        Path = FPaths::ConvertRelativePathToFull(Path);
        IFileManager::Get().Delete(*Path, false, true, true);
        // At full resolution: requested once TSR has had frames to settle there when dynamic resolution was running.
        const bool bUI = Flag(B, TEXT("ui"), false);
        TSharedRef<int32> Settle = MakeShared<int32>(HoldDynamicResolution() ? 8 : 0);
        // At picture quality, unless the picture is to show the session as it runs (a comparison of settings, a moment of a
        // movement, which the wait for the frames to settle would miss).
        const bool bPicture = Str(B, TEXT("quality"), TEXT("picture")) != TEXT("session");
        if (bPicture) PictureQuality.Emplace(IsRayTracingEnabled());
        if (PictureQuality && PictureQuality->IsRaised()) *Settle = FMath::Max(*Settle, int32(Num(B, TEXT("settle_frames"), 64)));
        if (*Settle == 0) FScreenshotRequest::RequestScreenshot(Path, bUI, /*bAddFilenameSuffix=*/false);
        // Done when the file is written and its size holds still for a frame.
        TSharedRef<int64> Last = MakeShared<int64>(-1);
        Defer(TEXT("/screenshot"), Num(B, TEXT("timeout_s"), 30), false, Done, [this, Path, Last, Settle, bUI](bool bTimeout) -> TSharedPtr<FJsonObject> {
            if (*Settle > 0 && --*Settle == 0) FScreenshotRequest::RequestScreenshot(Path, bUI, /*bAddFilenameSuffix=*/false);
            if (bTimeout) EndPicture();
            if (*Settle > 0) return nullptr;
            const int64 Size = IFileManager::Get().FileSize(*Path);
            if (Size <= 0 || Size != *Last) { *Last = Size; return nullptr; }
            if (!bTimeout) EndPicture();
            FObj O = Ok();
            O->SetStringField(TEXT("path"), Path);
            O->SetNumberField(TEXT("bytes"), double(Size));
            return O;
        });
    }

    void Record(const TSharedPtr<FJsonObject>& B, const FHttpResultCallback& Done)
    {
        // action: start (name or path, fps, max_s, width, keep_frames) | stop (answers when the MP4 is written) | status.
        const FString Action = Str(B, TEXT("action"), TEXT("status"));
        if (Action == TEXT("start"))
        {
            FString Path = Str(B, TEXT("path"));
            if (Path.IsEmpty())
            {
                FString Dir = FPaths::ProjectSavedDir() / TEXT("Videos/rpc");
                FParse::Value(FCommandLine::Get(), TEXT("SCShotDir="), Dir);
                Path = FPaths::Combine(Dir, Str(B, TEXT("name"), FString::Printf(TEXT("video-%d"), CurrentId)) + TEXT(".mp4"));
            }
            FString Err;
            if (!Video.Start(Path, Num(B, TEXT("fps"), 30), Num(B, TEXT("max_s"), 300), int32(Num(B, TEXT("width"), 0)), Flag(B, TEXT("keep_frames"), false), Err))
                return Respond(Done, Error(Err));
            if (!bRecordingHold) // held until stop (a recording that ends at max_s keeps it until then)
            {
                bRecordingHold = true;
                HoldDynamicResolution();
            }
            return Respond(Done, Video.Describe());
        }
        if (Action == TEXT("stop"))
        {
            if (!Video.IsBusy() && !Video.IsFinished()) return Respond(Done, Error(TEXT("not recording")));
            Video.Stop();
            Defer(TEXT("/record"), Num(B, TEXT("timeout_s"), 600), false, Done, [this](bool bTimeout) -> TSharedPtr<FJsonObject> {
                if ((Video.IsFinished() || bTimeout) && bRecordingHold) EndRecordingHold();
                return Video.IsFinished() ? TSharedPtr<FJsonObject>(Video.Describe()) : nullptr;
            });
            return;
        }
        Respond(Done, Video.Describe());
    }
};
#endif // SC_WITH_RPC

void USCRpcSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
#if SC_WITH_RPC
    if (IsRunningCommandlet()) return;
    const TCHAR* Cmd = FCommandLine::Get();
    int32 Port = 0;
    if (FParse::Value(Cmd, TEXT("SCRpc="), Port)) {}
    else if (FParse::Param(Cmd, TEXT("SCRpc"))) Port = 8770;
    FString Ignored;
    const bool bLog = Port > 0 || FParse::Param(Cmd, TEXT("SCStateLog")) || FParse::Value(Cmd, TEXT("SCStateLog="), Ignored);
    if (Port <= 0 && !bLog) return;
    StartServer(Port, bLog);
#endif
}

bool USCRpcSubsystem::StartServer(int32 Port, bool bStateLog)
{
#if SC_WITH_RPC
    StopServer();
    Server = MakeShared<FSCRpcServer>(GetGameInstance());
    Server->Start(Port, bStateLog);
    return Port <= 0 || Server->IsListening();
#else
    return false;
#endif
}

void USCRpcSubsystem::StopServer()
{
#if SC_WITH_RPC
    if (Server) Server->Stop();
#endif
    Server.Reset();
}

void USCRpcSubsystem::Deinitialize()
{
    StopServer();
    Super::Deinitialize();
}
