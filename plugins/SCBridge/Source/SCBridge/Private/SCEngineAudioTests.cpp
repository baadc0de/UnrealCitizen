#include "SCAudioSystem.h"
#include "SCVehicle.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
const TCHAR* EngineManifest = TEXT(R"json({
  "version": 1,
  "engine_audio": {"emitters": [{
    "group": "Main", "port_path": ["engine"], "bone": "MissingHelper",
    "events": {"start":"Start", "play":"Loop", "shutdown":"Shutdown"},
    "switches": {"TestSize":"Large"},
    "parameters": [{"name":"TestThrust", "source":"FireStrength"}, {"name":"TestShipBoost", "source":"Ship_AfterburnerEnabled"}]
  }]},
  "triggers": {
    "Start":{"status":"playable","play":[{"root":0}]},
    "Loop":{"status":"playable","play":[{"root":1}]},
    "Shutdown":{"status":"playable","play":[{"root":2}],
      "other":[{"action_type":259,"target":12,"delay_s":1,"fade_s":0.2}]}
  },
  "nodes": [
    {"id":10,"kind":"sound","media":1},
    {"id":11,"kind":"sound","media":1,"loop_count":0,
      "rtpc":[{"rtpc":"TestThrust","param":"volume","points":[[0,-200,4],[1,0,4]]}]},
    {"id":12,"kind":"sound","media":1,"loop_count":0}
  ],
  "media":{"1":{"seconds":1}},
  "rtpcs":{"TestThrust":{"default":0}, "TestShipBoost":{"default":0}}
})json");

class FConstantDecoder final : public ISCAudioDecoder
{
public:
    explicit FConstantDecoder(float InSample) : Sample(InSample) {}
    virtual bool Seek(uint64) override { return true; }
    virtual int32 Read(float* Out, int32 Frames) override
    {
        for (int32 Frame = 0; Frame < Frames; ++Frame) Out[Frame] = Sample;
        return Frames;
    }

private:
    float Sample;
};

class FConstantSource final : public FSCAudioSource
{
public:
    explicit FConstantSource(float InSample = 0.f) : Sample(InSample)
    {
        Rate = 48000; Channels = 1; Frames = DecodedEnd = LoopEnd = 48000;
    }
    virtual TUniquePtr<ISCAudioDecoder> NewDecoder() const override { return MakeUnique<FConstantDecoder>(Sample); }
    virtual const TCHAR* Kind() const override { return TEXT("synthetic"); }

private:
    float Sample;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEngineResumeFadeTest, "SCBridge.Audio.EngineResumeFade",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCEngineResumeFadeTest::RunTest(const FString&)
{
    USCAudioWave* Wave = NewObject<USCAudioWave>();
    if (!TestTrue(TEXT("opens a looping nonzero signal"), Wave->Init(MakeShared<FConstantSource>(1.f), 0))) return false;
    Wave->FadeInOnStart();
    TArray<uint8> Pcm;
    Wave->OnGeneratePCMAudio(Pcm, 120);
    const float* Samples = reinterpret_cast<const float*>(Pcm.GetData());
    TestEqual(TEXT("first sample is zero"), Samples[0], 0.f);
    const float Last = Samples[119];
    TestTrue(TEXT("first buffer ramps up"), Last > 0.f && Last < 1.f);
    Wave->OnGeneratePCMAudio(Pcm, 256);
    Samples = reinterpret_cast<const float*>(Pcm.GetData());
    TestTrue(TEXT("the ramp continues across pulls"), Samples[0] > Last && Samples[0] < 1.f);
    TestEqual(TEXT("the ramp reaches full gain"), Samples[255], 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEngineAudioRuntimeTest, "SCBridge.Audio.EnginePreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCEngineAudioRuntimeTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("create test world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    USCAudioSubsystem* Audio = USCAudioSubsystem::Get(World);
    if (!TestNotNull(TEXT("world audio"), Audio)) return false;

    auto MakeShip = [&](FSCAudioScene& Scene) -> ASCVehicle* {
        ASCVehicle* Vehicle = World->SpawnActor<ASCVehicle>();
        if (!Vehicle->HasActorBegunPlay()) Vehicle->DispatchBeginPlay();
        Vehicle->PortAnchors.Add(TEXT("engine"), Vehicle->GetRootComponent());
        Scene.Vehicle = Vehicle;
        FString Error;
        TestTrue(TEXT("read the authored bindings"), FSCAudioManifest::Parse(EngineManifest, Scene.Manifest, Error));
        Scene.Sources.Add(1, MakeShared<FConstantSource>());
        return Vehicle;
    };
    const TSharedRef<FSCAudioScene> A = MakeShared<FSCAudioScene>(), B = MakeShared<FSCAudioScene>();
    ASCVehicle* Ship = MakeShip(*A);
    ASCVehicle* Other = MakeShip(*B);
    Audio->AddScene(A);
    Audio->AddScene(B);
    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Off);
    TestTrue(TEXT("off posts nothing"), Audio->Instances.IsEmpty());
    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Minimum);
    Other->SetThrusterPreview(ESCThrusterPreviewMode::Minimum);
    if (!TestEqual(TEXT("one emitter starts per ship"), A->Engines.Num(), 1) || B->Engines.Num() != 1) return false;

    const int32 Idle = A->Engines[0].Loop;
    const int32 OtherIdle = B->Engines[0].Loop;
    const auto* Loop = Audio->Instances.Find(Idle);
    if (!TestNotNull(TEXT("the idle trigger posted"), Loop)) return false;
    TestEqual(TEXT("the normal loop"), Loop->Trigger, FString(TEXT("Loop")));
    TestTrue(TEXT("a missing bone keeps the emitter on its port"), Loop->Place.Attach.Get() == Ship->GetRootComponent());
    TestEqual(TEXT("a silent layer does not request a mixer voice"), Loop->Voices[0].Plays, 0);
    const auto* Start = Audio->Instances.Find(A->Engines[0].Start);
    if (!TestNotNull(TEXT("the startup trigger posted"), Start)) return false;
    TestEqual(TEXT("the startup trigger"), Start->Trigger, FString(TEXT("Start")));
    TestEqual(TEXT("minimum sets the thrust RTPC to idle"), A->Engines[0].Controls->Values.FindRef(TEXT("TestThrust")), 0.f);
    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Full);
    TestEqual(TEXT("full updates the same loop"), A->Engines[0].Loop, Idle);
    TestEqual(TEXT("full sets the thrust RTPC"), A->Engines[0].Controls->Values.FindRef(TEXT("TestThrust")), 1.f);
    auto& Bed = Audio->Instances.FindChecked(Idle);
    Audio->UpdateInstance(Bed, Audio->Clock);
    TestEqual(TEXT("the layer starts when it can be heard"), Bed.Voices[0].Plays, 1);
    auto* FirstWave = Bed.Voices[0].Wave.Get();
    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Minimum);
    Audio->UpdateInstance(Bed, Audio->Clock);
    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Full);
    Audio->UpdateInstance(Bed, Audio->Clock);
    TestTrue(TEXT("a returning layer seeks on the same timeline"), Bed.Voices[0].Wave.Get() != FirstWave && Bed.Voices[0].Wave->bSeek);
    TestEqual(TEXT("the other ship still idles"), B->Engines[0].Controls->Values.FindRef(TEXT("TestThrust")), 0.f);
    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Boosted);
    TestEqual(TEXT("boost keeps the normal loop"), A->Engines[0].Loop, Idle);
    TestEqual(TEXT("the emitter receives ship boost"), A->Engines[0].Controls->Values.FindRef(TEXT("TestShipBoost")), 1.f);
    TestEqual(TEXT("the other ship does not boost"), B->Engines[0].Controls->Values.FindRef(TEXT("TestShipBoost")), 0.f);

    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Off);
    TestTrue(TEXT("a loop without a stop trigger is still released"), Audio->Instances.FindChecked(Idle).bStopping);
    const int32 Shutdown = A->Engines[0].Shutdown;
    if (const auto* Tail = Audio->Instances.Find(Shutdown))
    {
        TestEqual(TEXT("shutdown plays its own trigger"), Tail->Trigger, FString(TEXT("Shutdown")));
        TestTrue(TEXT("the shutdown loop has its authored delayed stop"), Tail->bStopping && Tail->StopAt > Audio->Clock);
    }
    else AddError(TEXT("shutdown did not post"));
    const auto* Neighbor = Audio->Instances.Find(OtherIdle);
    if (!TestNotNull(TEXT("the second ship posted its own loop"), Neighbor)) return false;
    TestFalse(TEXT("stopping one ship does not stop the other"), Neighbor->bStopping);
    Ship->SetThrusterPreview(ESCThrusterPreviewMode::Minimum);
    if (const auto* Tail = Audio->Instances.Find(Shutdown))
        TestTrue(TEXT("restart cancels the cooling tail"), Tail->StopAt <= Audio->Clock);
    const int32 Restarted = A->Engines[0].Loop;
    TestTrue(TEXT("destroy the live ship"), Ship->Destroy());
    TestNull(TEXT("destroying an idling ship removes its scene"), Audio->SceneOf(Ship).Get());
    TestFalse(TEXT("destroying a ship removes its loop"), Audio->IsPlaying(Restarted));
    TestTrue(TEXT("the second ship still plays"), Audio->HasStarted(OtherIdle));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPreparedEngineAudioTest, "SCBridge.Audio.PreparedEngineAudio",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPreparedEngineAudioTest::RunTest(const FString&)
{
    const FString Name = TEXT("EngineAudio_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString LongName = TEXT("/Game/SCTests/") + Name;
    const FString Map = FPackageName::LongPackageNameToFilename(LongName, FPackageName::GetMapPackageExtension());
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / Name);
    const FString Manifest = Dir / TEXT("Packages/Ship/audio.json");
    const FString Interiors = Dir / TEXT("Packages/Ship/audio_interiors.json");
    UPackage* Package = CreatePackage(*LongName);
    UPackage* Loaded = nullptr;
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*Name), Package);
    if (!TestNotNull(TEXT("create test level"), World)) return false;
    World->SetFlags(RF_Public | RF_Standalone);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        ResetLoaders(Package);
        if (Loaded) ResetLoaders(Loaded);
        if (UWorld* Read = Loaded ? UWorld::FindWorldInPackage(Loaded) : nullptr; Read && Read->IsInitialized()) Read->CleanupWorld();
        IFileManager::Get().Delete(*Map, false, true, true);
        IFileManager::Get().Delete(*Manifest, false, true, true);
        IFileManager::Get().Delete(*Interiors, false, true, true);
        IFileManager::Get().DeleteDirectory(*(Dir / TEXT("Packages/Ship")));
        IFileManager::Get().DeleteDirectory(*(Dir / TEXT("Packages")));
        IFileManager::Get().DeleteDirectory(*Dir);
    };

    if (!TestTrue(TEXT("stage the engine manifest and its interior records"),
        FFileHelper::SaveStringToFile(EngineManifest, *Manifest, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
        FFileHelper::SaveStringToFile(TEXT("{\"version\":1,\"interiors\":[]}"), *Interiors, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) return false;
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    Ship->CookedAudio = Dir;
    Ship->CookedAudioScene = TEXT("Packages/Ship/scene.json");
    Ship->PortAnchors.Add(TEXT("engine"), Ship->GetRootComponent());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!TestTrue(TEXT("save a ship with staged engine audio"), UPackage::SavePackage(Package, World, *Map, Args))) return false;
    ResetLoaders(Package);
    Package->Rename(*FString::Printf(TEXT("/Temp/%s_Original"), *Name), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);

    Loaded = LoadPackage(nullptr, *LongName, LOAD_None);
    if (!TestNotNull(TEXT("reload the ship's level"), Loaded)) return false;
    UWorld* ReadWorld = UWorld::FindWorldInPackage(Loaded);
    if (!TestNotNull(TEXT("loaded world"), ReadWorld)) return false;
    for (AActor* Actor : ReadWorld->PersistentLevel->Actors)
        if (ASCVehicle* Read = Cast<ASCVehicle>(Actor))
        {
            TestEqual(TEXT("the engine audio reference survived"), Read->CookedAudio, Dir);
            TestTrue(TEXT("the emitter's item port survived"), Read->PortAnchors.FindRef(TEXT("engine")) == Read->GetRootComponent());
            const auto Records = FSCAudioScene::ReadCooked(FSCAudioScene::CookedDir(Read), Read->CookedAudioScene);
            if (!TestTrue(TEXT("read the prepared engine data"), Records->Scene.IsValid() && Records->Scene->Manifest.EngineEmitters.Num() == 1)) return false;
            const FSCEngineAudioEmitter& E = Records->Scene->Manifest.EngineEmitters[0];
            TestEqual(TEXT("the emitter still binds to that port"), E.Port, FString(TEXT("engine")));
            TestEqual(TEXT("the engine loop is the same"), E.Events.FindRef(TEXT("play")), FString(TEXT("Loop")));
            TestEqual(TEXT("the authored switch survived"), E.Switches.Num(), 1);
            return TestTrue(TEXT("the authored RTPCs survived"), E.Parameters.Num() == 2 && E.Parameters[0].Name == TEXT("TestThrust") &&
                E.Parameters[1].Name == TEXT("TestShipBoost"));
        }
    AddError(TEXT("saved ship not found in the reloaded level"));
    return false;
}
#endif
