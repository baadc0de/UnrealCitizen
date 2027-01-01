// WP-W9 J2 (rounds 1 & 2): planet host lifecycle, ground material & orbit-map identity guard, pose-wait identity,
// failed-tile back-off & give-up, and obsolete completed tile discard before InstallPlain.
#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/UCPlanetGround.h"
#include "Planet/UCPlanetHost.h"
#include "Planet/UCPlanetSea.h"
#include "Planet/UCPlanetOrbitKey.h"
#include "Planet/UCPlanetRpc.h"
#include "Planet/UCPlanetTileBuilder.h"
#include "Planet/UCPlanetTileMesh.h"
#include "Planet/UCSky.h"
#include "SCTerrainLayerAtlas.h"
#include "SCTerrainTile.h"
#include "SCViewerSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCPlanetHostTest, Log, All);

namespace
{
constexpr EAutomationTestFlags HostTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

struct FPlanetTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("UCPlanetHostTest"));
    FPlanetTestWorld()
    {
        if (GEngine) GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    }
    ~FPlanetTestWorld()
    {
        if (GEngine) GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};

struct FEnablePlanetGuard
{
    IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("uc.Planet.Enable"));
    int32 Saved = 0;
    explicit FEnablePlanetGuard(int32 NewVal = 1)
    {
        if (Var)
        {
            Saved = Var->GetInt();
            Var->Set(NewVal);
        }
    }
    ~FEnablePlanetGuard()
    {
        if (Var) Var->Set(Saved);
    }
};

TSharedRef<FJsonObject> MakeCorpusLoadJson(bool bAirless = false)
{
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetBoolField(TEXT("corpus"), true);
    Body->SetNumberField(TEXT("radius_m"), 10000);
    Body->SetStringField(TEXT("seed"), TEXT("0x7C3A91E500000001"));
    Body->SetNumberField(TEXT("relief"), 1.0);
    Body->SetNumberField(TEXT("threads"), 4);
    Body->SetStringField(TEXT("cache"), TEXT("none"));
    Body->SetBoolField(TEXT("airless"), bAirless);
    return Body;
}

TSharedRef<FJsonObject> MakePoseJson(double Lat, double Lon, double HeightM, double Heading = 0.0, double Pitch = -45.0)
{
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetNumberField(TEXT("latitude"), Lat);
    Body->SetNumberField(TEXT("longitude"), Lon);
    Body->SetNumberField(TEXT("height"), HeightM);
    Body->SetNumberField(TEXT("heading"), Heading);
    Body->SetNumberField(TEXT("pitch"), Pitch);
    Body->SetNumberField(TEXT("roll"), 0.0);
    return Body;
}

bool PumpUntil(AUCPlanetHost* Host, TFunctionRef<bool()> Cond, double TimeoutS = 60.0)
{
    const double Deadline = FPlatformTime::Seconds() + TimeoutS;
    while (!Cond() && !Host->HasBakeFailed() && FPlatformTime::Seconds() < Deadline)
    {
        Host->StepHost(0.016f);
        FPlatformProcess::Sleep(0.002f);
    }
    return Cond();
}

FString QueryCorpusOrbitKeyHex(uint64 Seed, uint32 RadiusM, double SunLatRad)
{
    UcPlanetConfig Cfg = UCSim::Record<UcPlanetConfig>();
    UcPlanetBody Spec{};
    Spec.id = 0; Spec.radius_m = RadiusM; Spec.sea_mm = 0; Spec.relief_q16 = 65536;
    Cfg.seed = Seed;
    Cfg.bodies = &Spec; Cfg.body_count = 1; Cfg.threads = 4; Cfg.corpus = 1;
    Cfg.sun_lat_q22 = FMath::RoundToInt32(SunLatRad * double(1u << 22));
    uint32 Code = 0;
    TUniquePtr<FUCPlanet> Planet = FUCPlanet::Open(Cfg, Code);
    if (!Planet) return FString();
    UcPlanetStatus St = UCSim::Record<UcPlanetStatus>();
    const double Deadline = FPlatformTime::Seconds() + 60.0;
    while (Planet->Status(St) == UC_OK && St.phase != UC_PLANET_PHASE_READY && FPlatformTime::Seconds() < Deadline)
        FPlatformProcess::Sleep(0.002f);
    UcPlanetBodyInfo Info = UCSim::Record<UcPlanetBodyInfo>();
    if (Planet->Body(0, Info) != UC_OK || Info.size < UC_PLANET_BODY_INFO_SIZE_V3_1) return FString();
    FString Hex;
    Hex.Reserve(64);
    for (int32 I = 0; I < 32; ++I) Hex.Appendf(TEXT("%02x"), Info.orbit_key[I]);
    Planet->Close();
    return Hex;
}

void AttachOrbitKey(UTexture* Texture, const FString& Hex)
{
    Texture->RemoveUserDataOfClass(UUCPlanetOrbitKey::StaticClass());
    auto* Key = NewObject<UUCPlanetOrbitKey>(Texture);
    Key->DigestHex = Hex;
    Texture->AddAssetUserData(Key);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetHostLifecycleTest, "UnrealCitizen.Planet.HostLifecycle", HostTestFlags)
bool FUCPlanetHostLifecycleTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    AWorldSettings* Settings = World->GetWorldSettings();
    const bool bOrigBounds = Settings ? Settings->bEnableWorldBoundsChecks : true;
    const bool bOrigRebase = Settings ? Settings->bEnableWorldOriginRebasing : true;

    // 1. Nothing runs when no planet is loaded, and routes refuse when uc.Planet.Enable is 0.
    FEnablePlanetGuard Guard(0);
    if (!TestNotNull(TEXT("uc.Planet.Enable exists"), Guard.Var)) return false;

    {
        const TSharedRef<FJsonObject> Refused = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestFalse(TEXT("disabled route refuses"), Refused->GetBoolField(TEXT("ok")));
        TestTrue(TEXT("refusal carries one-line error"), !Refused->GetStringField(TEXT("error")).IsEmpty());
    }
    TestNull(TEXT("no planet host spawned while disabled"), AUCPlanetHost::Find(World));
    TestEqual(TEXT("0 open handles initially"), AUCPlanetHost::OpenHandleCount(), 0);

    Guard.Var->Set(1);

    // 2. Unloaded status and error refusals.
    {
        const TSharedRef<FJsonObject> Empty = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestTrue(TEXT("unloaded status ok"), Empty->GetBoolField(TEXT("ok")));
        TestFalse(TEXT("not loaded"), Empty->GetBoolField(TEXT("loaded")));
        TestEqual(TEXT("0 tiles drawn"), int32(Empty->GetNumberField(TEXT("tiles_drawn"))), 0);
        TestEqual(TEXT("0 tiles failed"), int32(Empty->GetNumberField(TEXT("tiles_failed"))), 0);
        TestEqual(TEXT("0 handles"), int32(Empty->GetNumberField(TEXT("handles"))), 0);
        TestEqual(TEXT("unloaded ground_material is none"), Empty->GetStringField(TEXT("ground_material")), FString(TEXT("none")));

        const TSharedRef<FJsonObject> PoseUnloaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakeShared<FJsonObject>());
        TestFalse(TEXT("pose refuses when unloaded"), PoseUnloaded->GetBoolField(TEXT("ok")));

        TSharedRef<FJsonObject> BadLoad = MakeShared<FJsonObject>();
        BadLoad->SetStringField(TEXT("pieces"), TEXT("out/planet/does-not-exist-j2"));
        const TSharedRef<FJsonObject> BadRes = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), BadLoad);
        TestFalse(TEXT("missing pieces folder refused"), BadRes->GetBoolField(TEXT("ok")));
        TestEqual(TEXT("refused load leaks 0 handles"), AUCPlanetHost::OpenHandleCount(), 0);
    }

    // 3. Load and unload TWICE with the corpus body: settle tiles on pass 1, exercise pose + sun + airless,
    //    unload and assert zero tiles and zero handles left after each cycle.
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        const TSharedRef<FJsonObject> LoadBody = MakeCorpusLoadJson(Pass == 1);
        const TSharedRef<FJsonObject> Loaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), LoadBody);
        if (!TestTrue(FString::Printf(TEXT("pass %d: /planet/load ok"), Pass), Loaded->GetBoolField(TEXT("ok"))))
            return false;
        TestEqual(FString::Printf(TEXT("pass %d: 1 open handle"), Pass), AUCPlanetHost::OpenHandleCount(), 1);

        const TSharedRef<FJsonObject> DoubleLoad = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), LoadBody);
        TestFalse(FString::Printf(TEXT("pass %d: double load refused"), Pass), DoubleLoad->GetBoolField(TEXT("ok")));

        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        if (!TestNotNull(TEXT("host actor exists"), Host)) return false;
        if (Settings) TestFalse(TEXT("world bounds check off while loaded"), Settings->bEnableWorldBoundsChecks);

        if (!TestTrue(FString::Printf(TEXT("pass %d: settled in orbit"), Pass), PumpUntil(Host, [Host] { return Host->IsSettled(); })))
            return false;

        const TSharedRef<FJsonObject> Posed = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(10.0, 20.0, 15000.0, 45.0, -60.0));
        TestTrue(FString::Printf(TEXT("pass %d: /planet/pose ok"), Pass), Posed->GetBoolField(TEXT("ok")));
        TestFalse(FString::Printf(TEXT("pass %d: not settled until selection runs for new pose"), Pass), Host->IsSettled());
        TestTrue(FString::Printf(TEXT("pass %d: busy right after /planet/pose"), Pass), Host->IsBusy());

        TSharedRef<FJsonObject> SunBody = MakeShared<FJsonObject>();
        SunBody->SetNumberField(TEXT("elevation_deg"), 12.0);
        SunBody->SetNumberField(TEXT("azimuth_deg"), 110.0);
        const TSharedRef<FJsonObject> SunRes = UCPlanetRpc::Dispatch(World, TEXT("/planet/sun"), SunBody);
        TestTrue(FString::Printf(TEXT("pass %d: /planet/sun ok"), Pass), SunRes->GetBoolField(TEXT("ok")));

        PumpUntil(Host, [Host] { return Host->IsSettled(); });
        const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestTrue(FString::Printf(TEXT("pass %d: settled after pose"), Pass), Status->GetBoolField(TEXT("settled")));
        TestTrue(FString::Printf(TEXT("pass %d: tiles drawn > 0"), Pass), Status->GetNumberField(TEXT("tiles_drawn")) > 0);
        TestEqual(FString::Printf(TEXT("pass %d: drawn == wanted"), Pass),
                  int32(Status->GetNumberField(TEXT("tiles_drawn"))), int32(Status->GetNumberField(TEXT("tiles_wanted"))));
        TestEqual(FString::Printf(TEXT("pass %d: waiting == 0"), Pass), int32(Status->GetNumberField(TEXT("tiles_waiting"))), 0);
        TestEqual(FString::Printf(TEXT("pass %d: failed == 0"), Pass), int32(Status->GetNumberField(TEXT("tiles_failed"))), 0);

        const TSharedRef<FJsonObject> Unloaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
        TestTrue(FString::Printf(TEXT("pass %d: /planet/unload ok"), Pass), Unloaded->GetBoolField(TEXT("ok")));
        TestFalse(FString::Printf(TEXT("pass %d: unloaded status loaded=false"), Pass), Unloaded->GetBoolField(TEXT("loaded")));

        const TSharedRef<FJsonObject> After = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestFalse(FString::Printf(TEXT("pass %d: after unload loaded=false"), Pass), After->GetBoolField(TEXT("loaded")));
        TestEqual(FString::Printf(TEXT("pass %d: 0 tiles drawn after unload"), Pass), int32(After->GetNumberField(TEXT("tiles_drawn"))), 0);
        TestEqual(FString::Printf(TEXT("pass %d: 0 open handles after unload"), Pass), int32(After->GetNumberField(TEXT("handles"))), 0);
        TestNull(FString::Printf(TEXT("pass %d: host actor destroyed"), Pass), AUCPlanetHost::Find(World));
        if (Settings)
        {
            TestEqual(TEXT("world bounds check restored"), Settings->bEnableWorldBoundsChecks, bOrigBounds);
            TestEqual(TEXT("world origin rebasing restored"), Settings->bEnableWorldOriginRebasing, bOrigRebase);
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSunStatusTest, "UnrealCitizen.Planet.SunStatus", HostTestFlags)
bool FUCPlanetSunStatusTest::RunTest(const FString&)
{
    FEnablePlanetGuard Enable;
    FPlanetTestWorld Level;
    auto* Host = Level.World->SpawnActor<AUCPlanetHost>();
    FUCPlanetLoadParams Load;
    Load.bCorpus = true;
    Load.bDrawSea = false;
    Load.RadiusM = 10000;
    Load.Threads = 4;
    Load.CacheDir = TEXT("none");
    FString Error;
    if (!TestTrue(TEXT("load first body"), Host->Load(Load, Error))) return false;
    ON_SCOPE_EXIT { Host->Unload(); };
    const auto CheckClock = [&] {
        const auto Status = Host->StatusJson();
        const auto Sun = Status->GetObjectField(TEXT("sun"));
        const auto Camera = Status->GetObjectField(TEXT("camera"));
        auto Vector = [](const TArray<TSharedPtr<FJsonValue>>& Array) {
            return FVector(Array[0]->AsNumber(), Array[1]->AsNumber(), Array[2]->AsNumber());
        };
        const FVector Up = Vector(Camera->GetArrayField(TEXT("pos_m"))).GetSafeNormal();
        const FVector Direction = Vector(Sun->GetArrayField(TEXT("direction")));
        const double Elevation = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Up | Direction, -1.0, 1.0)));
        TestNearlyEqual(TEXT("status reports the clock sun's elevation at the camera"), Sun->GetNumberField(TEXT("elevation_deg")), Elevation, 1e-6);
        return Elevation;
    };
    const double AtStart = CheckClock();
    Host->StepHost(3600.f);
    TestTrue(TEXT("the clock moves the sun"), FMath::Abs(CheckClock() - AtStart) > 1.0);

    auto Pose = MakePoseJson(0, 0, 15000);
    Pose->SetNumberField(TEXT("fov"), 95.0);
    TestTrue(TEXT("set first body's FOV"), UCPlanetRpc::Dispatch(Level.World, TEXT("/planet/pose"), Pose)->GetBoolField(TEXT("ok")));
    FUCPlanetSunParams Sun;
    Sun.bHasElevation = Sun.bHasAzimuth = Sun.bHasLux = true;
    Sun.ElevationDeg = -7;
    Sun.AzimuthDeg = 215;
    Sun.Lux = 3200;
    TestTrue(TEXT("set first body's sun"), Host->SetSun(Sun, Error));
    Host->Unload();
    Load.SunLatRad = 0.5;
    if (!TestTrue(TEXT("load second body on the same host"), Host->Load(Load, Error))) return false;
    const auto Status = Host->StatusJson();
    TestEqual(TEXT("new body uses the standard FOV"), Status->GetObjectField(TEXT("camera"))->GetNumberField(TEXT("fov")), 60.0);
    TestEqual(TEXT("new body uses the standard sun illuminance"), Status->GetObjectField(TEXT("sun"))->GetNumberField(TEXT("lux")), double(FSCSky::SunLux));
    CheckClock();
    FUCPlanetSunParams Partial;
    Partial.bHasElevation = true;
    Partial.ElevationDeg = 20;
    TestTrue(TEXT("set only the new body's sun height"), Host->SetSun(Partial, Error));
    TestEqual(TEXT("new body uses the default override heading"), Host->StatusJson()->GetObjectField(TEXT("sun"))->GetNumberField(TEXT("azimuth_deg")), 100.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetDryBodyTest, "UnrealCitizen.Planet.DryBody", HostTestFlags)
bool FUCPlanetDryBodyTest::RunTest(const FString&)
{
    FEnablePlanetGuard Enable;
    for (bool bAirless : {false, true})
    {
        FPlanetTestWorld TestWorld;
        ON_SCOPE_EXIT { UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/unload"), MakeShared<FJsonObject>()); };
        const auto Load = MakeCorpusLoadJson(bAirless);
        if (!bAirless) Load->SetBoolField(TEXT("draw_sea"), false);
        const auto Loaded = UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/load"), Load);
        if (!TestTrue(TEXT("load a dry body"), Loaded->GetBoolField(TEXT("ok")))) return false;
        TestFalse(TEXT("dry and airless loads leave out the sea"), Loaded->GetObjectField(TEXT("body"))->GetBoolField(TEXT("draw_sea")));
        AUCPlanetHost* Host = AUCPlanetHost::Find(TestWorld.World);
        if (!Host || !TestTrue(TEXT("bake the dry body"), PumpUntil(Host, [Host] { return Host->IsBakeReady(); }))) return false;
        TActorIterator<ASkyAtmosphere> Air(TestWorld.World);
        if (!TestTrue(TEXT("dry body has a sky atmosphere"), bool(Air))) return false;
        constexpr uint8 SearchLevel = 5;
        const double SearchStart = FPlatformTime::Seconds();
        int32 BasinMm = MAX_int32;
        for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
        {
            for (uint32 J = 0; J <= (1u << SearchLevel); ++J)
            {
                for (uint32 I = 0; I <= (1u << SearchLevel); ++I)
                {
                    int32 HeightMm = 0;
                    if (!Host->QueryHeightMm(SCPlanetLattice::PostDirection(Face, SearchLevel, I, J), HeightMm))
                    {
                        AddError(TEXT("could not query the dry body's search grid"));
                        return false;
                    }
                    BasinMm = FMath::Min(BasinMm, HeightMm);
                }
            }
        }
        const double SearchSeconds = FPlatformTime::Seconds() - SearchStart;
        UE_LOGF(LogUCPlanetHostTest, Display, "PLANET_DRY_BASIN airless=%d height_mm=%d search_ms=%.2f",
                int32(bAirless), BasinMm, SearchSeconds * 1000.0);
        TestTrue(TEXT("the basin search takes less than one second"), SearchSeconds < 1.0);
        TestTrue(TEXT("the corpus has ground deeper than the wet atmosphere floor"), BasinMm < -200000);
        TestTrue(TEXT("the dry atmosphere bottom lies below the basin"),
                 Air->GetComponent()->BottomRadius < 10.0 + BasinMm * 1e-6);
        int32 LowestMm = MAX_int32;
        for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
        {
            int32 RootMm[2];
            if (!TestEqual(TEXT("query the baked face bound"), Host->PlanetHandle->Bound(0, Face, 0, 0, 0, RootMm), uint32(UC_OK))) return false;
            LowestMm = FMath::Min(LowestMm, RootMm[0]);
        }
        TestNearlyEqual(TEXT("the dry sun sets behind the lowest ground"),
            Air->GetComponent()->BottomRadius + Air->GetComponent()->GroundHorizonHeight, 10.0f + LowestMm * 1e-6f, 1e-5f);
        if (bAirless)
        {
            const auto Toggle = MakeShared<FJsonObject>();
            Toggle->SetBoolField(TEXT("airless"), false);
            const auto Wet = UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/sun"), Toggle);
            if (!TestTrue(TEXT("restore the atmosphere"), Wet->GetBoolField(TEXT("ok")))) return false;
            TestTrue(TEXT("an allowed sea comes back with the air"), Wet->GetObjectField(TEXT("body"))->GetBoolField(TEXT("draw_sea")));
            TestNearlyEqual(TEXT("the wet atmosphere bottom follows sea level"), Air->GetComponent()->BottomRadius, 9.8f, 1e-4f);
            TestNearlyEqual(TEXT("the sun sets behind the sea, not behind the bottom sphere"), Air->GetComponent()->GroundHorizonHeight, 0.2f, 1e-5f);
        }
    }
    TestEqual(TEXT("the dry body fixtures released their handles"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaWindTest, "UnrealCitizen.Planet.SeaWind", HostTestFlags)
bool FUCPlanetSeaWindTest::RunTest(const FString&)
{
    FEnablePlanetGuard Enable;
    FPlanetTestWorld TestWorld;
    ON_SCOPE_EXIT { UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/unload"), MakeShared<FJsonObject>()); };

    const TSharedRef<FJsonObject> Loaded = UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/load"), MakeCorpusLoadJson(false));
    if (!TestTrue(TEXT("/planet/load ok"), Loaded->GetBoolField(TEXT("ok")))) return false;
    const FUCSkyWind DefaultWind = UCSky::DefaultWind();
    const TSharedPtr<FJsonObject> InitWind = Loaded->GetObjectField(TEXT("wind"));
    TestNearlyEqual(TEXT("default wind speed comes from UCSky"), float(InitWind->GetNumberField(TEXT("speed_mps"))), DefaultWind.SpeedMps, 1e-4f);
    AUCPlanetHost* Host = AUCPlanetHost::Find(TestWorld.World);
    if (!Host || !TestNotNull(TEXT("the wet planet has a sea material"), Host->SeaMaterial.Get())) return false;
    TestTrue(TEXT("loading in orbit supplies unresolved variance before any view"),
             Host->SeaMaterial->K2_GetScalarParameterValue(TEXT("WaveUnresolvedSlope")) > 0.f);

    TSharedRef<FJsonObject> WindReq = MakeShared<FJsonObject>();
    WindReq->SetNumberField(TEXT("speed"), 18.0);
    WindReq->SetNumberField(TEXT("azimuth_deg"), 90.0);
    WindReq->SetNumberField(TEXT("rain"), 0.5);
    const TSharedRef<FJsonObject> Updated = UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/wind"), WindReq);
    if (!TestTrue(TEXT("/planet/wind ok"), Updated->GetBoolField(TEXT("ok")))) return false;
    const TSharedPtr<FJsonObject> NextWind = Updated->GetObjectField(TEXT("wind"));
    TestNearlyEqual(TEXT("wind speed updated"), float(NextWind->GetNumberField(TEXT("speed_mps"))), 18.f, 1e-4f);
    TestNearlyEqual(TEXT("rain updated"), float(NextWind->GetNumberField(TEXT("rain"))), 0.5f, 1e-4f);
    TestNearlyEqual(TEXT("storm variance reaches the material without a near sea view"),
                    Host->SeaMaterial->K2_GetScalarParameterValue(TEXT("WaveUnresolvedSlope")), 0.003f + 0.00512f * 18.f);

    TSharedRef<FJsonObject> BadWind = MakeShared<FJsonObject>();
    BadWind->SetNumberField(TEXT("speed"), -5.0);
    TestFalse(TEXT("negative wind speed refused"), UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/wind"), BadWind)->GetBoolField(TEXT("ok")));

    if (!TestTrue(TEXT("settle planet tiles in orbit"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
    TArray<AUCPlanetHost::FDrawnTileInfo> Drawn;
    Host->GetDrawnTiles(Drawn);
    TestTrue(TEXT("orbit draws coarse tiles with WPO disabled"), Drawn.Num() > 0);
    for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
    {
        const int32 ExpectTier = UCPlanetSea::WaveTierForLevel(Info.Node.Level, uint8(Host->GetLeafLevel()));
        TestEqual(TEXT("orbit WPO enabled iff WPO tier > 0"), bool(Info.Component->bEvaluateWorldPositionOffset), ExpectTier > 0);
    }
    TSharedRef<FJsonObject> LowReq = MakePoseJson(0.0, 0.0, 5.0, 0.0, -30.0);
    LowReq->SetBoolField(TEXT("ride_sea"), true);
    const TSharedRef<FJsonObject> LowPose = UCPlanetRpc::Dispatch(TestWorld.World, TEXT("/planet/pose"), LowReq);
    if (!TestTrue(TEXT("low pose ok"), LowPose->GetBoolField(TEXT("ok")))) return false;
    if (!TestTrue(TEXT("settle leaf tiles"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
    Host->GetDrawnTiles(Drawn);
    int32 LeafCount = 0;
    for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
    {
        const int32 ExpectTier = UCPlanetSea::WaveTierForLevel(Info.Node.Level, uint8(Host->GetLeafLevel()));
        LeafCount += (ExpectTier == 3) ? 1 : 0;
        TestEqual(TEXT("low pose WPO enabled iff WPO tier > 0"), bool(Info.Component->bEvaluateWorldPositionOffset), ExpectTier > 0);
    }
    TestTrue(TEXT("low pose draws leaf tiles with WPO tier 3"), LeafCount > 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetEnvironmentTest, "UnrealCitizen.Planet.Environment", HostTestFlags)
bool FUCPlanetEnvironmentTest::RunTest(const FString&)
{
    FEnablePlanetGuard Enable;
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("headless viewer"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    UWorld* World = Viewer->GetGameInstance()->GetWorld();
    ON_SCOPE_EXIT { UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>()); };
    for (const TCHAR* Request : { TEXT("missing_planet_test_hangar.socpak"), TEXT("outdoors") })
    {
        Viewer->SetEnvironment(Request);
        if (!TestTrue(TEXT("environment request is still pending"), Viewer->IsEnvironmentLoading())) return false;
        if (!TestTrue(FString::Printf(TEXT("planet loads over pending %ls"), Request),
                      UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
            return false;
        if (!TestFalse(TEXT("planet load clears the pending environment"), Viewer->IsEnvironmentLoading())) return false;
        TestEqual(TEXT("viewer switched to none"), Viewer->GetEnvironmentRequest(), FString(TEXT("none")));
        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        if (!TestNotNull(TEXT("planet survives its own environment request"), Host)) return false;

        ADirectionalLight* Sun = nullptr;
        for (TActorIterator<ADirectionalLight> It(World); It; ++It)
        {
            if (CastChecked<UDirectionalLightComponent>(It->GetLightComponent())->bPerPixelAtmosphereTransmittance)
            {
                Sun = *It;
                break;
            }
        }
        if (!TestNotNull(TEXT("planet sun exists"), Sun)) return false;
        TestTrue(TEXT("planet sun is visible on load"), !Sun->IsHidden() && Sun->GetLightComponent()->IsVisible());

        // Waiting with a zero timeout pumps the viewer without waiting for the archive.
        for (int32 Step = 0; Step < 3; ++Step) Viewer->WaitForArchive(0.f);
        TestFalse(TEXT("environment stays settled"), Viewer->IsEnvironmentLoading());
        TestNull(TEXT("no hangar was installed"), Viewer->GetEnvironment());
        TestFalse(TEXT("Outdoors did not enter"), Viewer->IsOutdoors());
        TestTrue(TEXT("planet stays loaded"), AUCPlanetHost::Find(World) == Host);
        TestTrue(TEXT("planet sun stays visible"), IsValid(Sun) && !Sun->IsHidden() && Sun->GetLightComponent()->IsVisible());

        Viewer->SetEnvironment(TEXT("none"));
        TestNull(TEXT("the environment request ends the planet immediately"), AUCPlanetHost::Find(World));
        TestEqual(TEXT("neither request leaves a planet handle"), AUCPlanetHost::OpenHandleCount(), 0);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetGroundMaterialTest, "UnrealCitizen.Planet.GroundMaterial", HostTestFlags)
bool FUCPlanetGroundMaterialTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    // 1. Verify ucsim orbit_key identity matching: same body matches; different seed, radius, or sun latitude does not;
    //    untagged textures or mismatched BodyNormal/BodyAlbedo keys are refused.
    {
        const uint64 BaseSeed = uint64(0x7C3A91E500000001ULL);
        const FString BaseKey = QueryCorpusOrbitKeyHex(BaseSeed, 10000, 0.18);
        const FString SameKey = QueryCorpusOrbitKeyHex(BaseSeed, 10000, 0.18);
        const FString OtherSeedKey = QueryCorpusOrbitKeyHex(BaseSeed ^ 1ULL, 10000, 0.18);
        const FString OtherRadiusKey = QueryCorpusOrbitKeyHex(BaseSeed, 11000, 0.18);
        const FString OtherSunKey = QueryCorpusOrbitKeyHex(BaseSeed, 10000, 0.0);

        FString Parsed;
        TestTrue(TEXT("ucsim returns valid 64-hex orbit_key"), UUCPlanetOrbitKey::ParseHex(BaseKey, Parsed));
        TestEqual(TEXT("same body produces identical orbit_key"), SameKey, BaseKey);
        TestNotEqual(TEXT("different seed changes orbit_key"), OtherSeedKey, BaseKey);
        TestNotEqual(TEXT("different radius changes orbit_key"), OtherRadiusKey, BaseKey);
        TestNotEqual(TEXT("different sun latitude changes orbit_key"), OtherSunKey, BaseKey);

        UMaterialInterface* GroundBase = LoadObject<UMaterialInterface>(
            nullptr, TEXT("/SCBridge/Materials/MI_SC_Ground_TwoSided.MI_SC_Ground_TwoSided"));
        if (!TestNotNull(TEXT("MI_SC_Ground_TwoSided loaded"), GroundBase)) return false;

        UMaterialInstanceDynamic* SynthBody = UMaterialInstanceDynamic::Create(GroundBase, GetTransientPackage());
        UTexture2D* TexAlbedo = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
        UTexture2D* TexNormal = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
        SynthBody->SetTextureParameterValue(TEXT("BodyAlbedo"), TexAlbedo);
        SynthBody->SetTextureParameterValue(TEXT("BodyNormal"), TexNormal);

        FString Detail;
        TestFalse(TEXT("untagged orbit textures rejected"), UCPlanetGround::OrbitMapsMatchKey(SynthBody, BaseKey, Detail));

        AttachOrbitKey(TexAlbedo, BaseKey);
        AttachOrbitKey(TexNormal, BaseKey);
        TestTrue(TEXT("matching orbit key accepted: ") + Detail,
                 UCPlanetGround::OrbitMapsMatchKey(SynthBody, BaseKey, Detail));
        TestFalse(TEXT("different seed rejected"), UCPlanetGround::OrbitMapsMatchKey(SynthBody, OtherSeedKey, Detail));
        TestFalse(TEXT("different radius rejected"), UCPlanetGround::OrbitMapsMatchKey(SynthBody, OtherRadiusKey, Detail));
        TestFalse(TEXT("different sun latitude rejected"), UCPlanetGround::OrbitMapsMatchKey(SynthBody, OtherSunKey, Detail));

        AttachOrbitKey(TexNormal, OtherSeedKey);
        TestFalse(TEXT("disagreeing BodyAlbedo and BodyNormal keys rejected"),
                  UCPlanetGround::OrbitMapsMatchKey(SynthBody, BaseKey, Detail));

        // 1b. Preparation format version check: unversioned and older versions are refused in one line naming
        //     SCPreparePlanetGround; CurrentVersion loads cleanly.
        UMaterialInstanceDynamic* SynthNear = UMaterialInstanceDynamic::Create(GroundBase, GetTransientPackage());
        AttachOrbitKey(TexNormal, BaseKey);
        FString Kind;
        bool bOrbitMatched = false;

        TestFalse(TEXT("unversioned near material rejected"), UCPlanetGround::HasCurrentPrepVersion(SynthNear, Detail));
        TestTrue(TEXT("unversioned refusal names SCPreparePlanetGround on one line"),
                 Detail.Contains(TEXT("-run=SCPreparePlanetGround")) && !Detail.Contains(TEXT("\n")));

        UMaterialInterface* Resolved = UCPlanetGround::ResolveLoadedMaterials(
            GetTransientPackage(), SynthNear, SynthBody, TEXT("/Game/SC/Planet"), BaseKey, Kind, bOrbitMatched, Detail);
        TestNotNull(TEXT("unversioned ResolveLoadedMaterials falls back"), Resolved);
        TestEqual(TEXT("unversioned materials fall back instead of showing defaults"), Kind, FString(TEXT("fallback")));
        TestFalse(TEXT("unversioned materials do not claim orbit match"), bOrbitMatched);
        TestTrue(TEXT("unversioned ResolveLoadedMaterials detail names command"),
                 Detail.Contains(TEXT("-run=SCPreparePlanetGround")) && !Detail.Contains(TEXT("\n")));

        auto StampVersion = [](UMaterialInterface* Mat, int32 VerNum)
        {
            Mat->RemoveUserDataOfClass(UUCPlanetGroundVersion::StaticClass());
            auto* Ver = NewObject<UUCPlanetGroundVersion>(Mat);
            Ver->Version = VerNum;
            Mat->AddAssetUserData(Ver);
        };
        StampVersion(SynthNear, UCPlanetGroundFormat::CurrentVersion - 1);
        StampVersion(SynthBody, UCPlanetGroundFormat::CurrentVersion - 1);
        TestFalse(TEXT("old format version rejected"), UCPlanetGround::HasCurrentPrepVersion(SynthNear, Detail));
        UCPlanetGround::ResolveLoadedMaterials(
            GetTransientPackage(), SynthNear, SynthBody, TEXT("/Game/SC/Planet"), BaseKey, Kind, bOrbitMatched, Detail);
        TestEqual(TEXT("old format version falls back"), Kind, FString(TEXT("fallback")));
        TestTrue(TEXT("old format refusal names command on one line"),
                 Detail.Contains(TEXT("-run=SCPreparePlanetGround")) && !Detail.Contains(TEXT("\n")));

        StampVersion(SynthNear, UCPlanetGroundFormat::CurrentVersion);
        StampVersion(SynthBody, UCPlanetGroundFormat::CurrentVersion);
        TestTrue(TEXT("current format version accepted"), UCPlanetGround::HasCurrentPrepVersion(SynthNear, Detail));
        Resolved = UCPlanetGround::ResolveLoadedMaterials(
            GetTransientPackage(), SynthNear, SynthBody, TEXT("/Game/SC/Planet"), BaseKey, Kind, bOrbitMatched, Detail);
        TestEqual(TEXT("current format version with matching orbit loads body"), Resolved, static_cast<UMaterialInterface*>(SynthBody));
        TestEqual(TEXT("current format version reports planet_ground_body"), Kind, FString(TEXT("planet_ground_body")));
        TestTrue(TEXT("current format version reports orbit match"), bOrbitMatched);
        Resolved = UCPlanetGround::ResolveLoadedMaterials(
            GetTransientPackage(), SynthNear, SynthBody, TEXT("/Game/SC/Planet"), OtherSeedKey, Kind, bOrbitMatched, Detail);
        TestEqual(TEXT("current format version without orbit match loads near"), Resolved, static_cast<UMaterialInterface*>(SynthNear));
        TestEqual(TEXT("current format version reports planet_ground"), Kind, FString(TEXT("planet_ground")));
        TestFalse(TEXT("mismatched orbit reports no orbit match"), bOrbitMatched);
    }

    // 2. Host material selection: corpus body refuses foreign orbit maps and selects MI_SC_PlanetGround when
    //    /Game/SC/Planet is prepared, and falls back to plain rock when the prepared folder is missing.
    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    const bool bHasPreparedPlanet = FPackageName::DoesPackageExist(TEXT("/Game/SC/Planet/MI_SC_PlanetGround"));
    {
        const TSharedRef<FJsonObject> Res = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
        if (!TestTrue(TEXT("load corpus for prepared ground check"), Res->GetBoolField(TEXT("ok")))) return false;
        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        if (!TestTrue(TEXT("corpus settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;

        const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        const FString Kind = Status->GetStringField(TEXT("ground_material"));
        const bool bOrbitMatched = Status->GetBoolField(TEXT("orbit_maps_matched"));
        if (bHasPreparedPlanet)
        {
            TestEqual(TEXT("corpus body uses prepared MI_SC_PlanetGround without foreign orbit maps"), Kind, FString(TEXT("planet_ground")));
            TestFalse(TEXT("corpus body rejects foreign prepared orbit maps"), bOrbitMatched);
        }
        else
        {
            TestEqual(TEXT("without prepared folder, fallback material is reported"), Kind, FString(TEXT("fallback")));
            TestFalse(TEXT("no orbit maps matched without prepared folder"), bOrbitMatched);
        }

        // Verify every drawn host component carries valid CustomPrimitiveData:
        //   0..2: GroundOffsetX/Y/Z in [0, P)
        //   3..5: GroundAtlasSlot (1-based > 0 when prepared), GroundTileStepM (> 0), GroundTileQuads (64)
        TArray<AUCPlanetHost::FDrawnTileInfo> Drawn;
        Host->GetDrawnTiles(Drawn);
        TestTrue(TEXT("tiles drawn for ground material check"), !Drawn.IsEmpty());
        const float PeriodM = float(SCTerrainTile::PeriodMm) / 1000.f;
        TSet<int32> SeenAtlasSlots;
        int32 NonZeroOffsetTiles = 0;
        for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
        {
            const TArray<float>& Cpd = Info.Component->GetCustomPrimitiveData().Data;
            if (!TestTrue(TEXT("tile carries ground and sea CPD"), Cpd.IsValidIndex(UCPlanetSea::WaveTierCpd))) break;
            for (int32 Slot = 0; Slot < 3; ++Slot)
            {
                TestTrue(TEXT("GroundOffset in [0, P)"), Cpd[Slot] >= 0.f && Cpd[Slot] < PeriodM);
            }
            TestEqual(TEXT("SeaWaveEnable slot matches WPO tier"), Cpd[UCPlanetSea::WaveTierCpd],
                      float(UCPlanetSea::WaveTierForLevel(Info.Node.Level, uint8(Host->GetLeafLevel()))));
            if (Cpd[0] > 0.f || Cpd[1] > 0.f || Cpd[2] > 0.f) ++NonZeroOffsetTiles;
            if (bHasPreparedPlanet)
            {
                const int32 EncSlot = FMath::RoundToInt(Cpd[FSCTerrainLayerAtlas::CpdSlotIndex]);
                TestTrue(TEXT("prepared planet tile has 1-based layer atlas slot"), EncSlot >= 1);
                TestFalse(TEXT("no two drawn planet tiles share an atlas slot"), SeenAtlasSlots.Contains(EncSlot));
                SeenAtlasSlots.Add(EncSlot);
                TestTrue(TEXT("GroundTileStepM > 0"), Cpd[FSCTerrainLayerAtlas::CpdStepIndex] > 0.f);
                TestEqual(TEXT("GroundTileQuads == 64"), FMath::RoundToInt(Cpd[FSCTerrainLayerAtlas::CpdQuadsIndex]), 64);
            }
            else
            {
                TestEqual(TEXT("fallback planet tile has GroundAtlasSlot == 0"),
                          Cpd[FSCTerrainLayerAtlas::CpdSlotIndex], 0.f);
            }
        }
        TestTrue(TEXT("GroundOffsetX/Y/Z preserved (not wiped to 0 by BindComponent)"), NonZeroOffsetTiles == Drawn.Num());
        if (bHasPreparedPlanet)
        {
            const TSharedPtr<FJsonObject>* AtlasObj = nullptr;
            if (TestTrue(TEXT("status includes layer_atlas object"), Status->TryGetObjectField(TEXT("layer_atlas"), AtlasObj) && AtlasObj && AtlasObj->IsValid()))
            {
                TestTrue(TEXT("layer_atlas capacity > 0"), int32((*AtlasObj)->GetNumberField(TEXT("capacity"))) > 0);
                TestTrue(TEXT("layer_atlas allocated >= drawn"), int32((*AtlasObj)->GetNumberField(TEXT("allocated"))) >= Drawn.Num());
                TestTrue(TEXT("layer_atlas uploads >= drawn"), int32((*AtlasObj)->GetNumberField(TEXT("uploads"))) >= Drawn.Num());
                TestEqual(TEXT("layer_atlas fallbacks == 0"), int32((*AtlasObj)->GetNumberField(TEXT("fallbacks"))), 0);
            }
        }
        UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    }

    // 3. Missing prepared folder falls back cleanly to plain rock ("fallback").
    {
        const TSharedRef<FJsonObject> Res = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
        if (!TestTrue(TEXT("load corpus for fallback check"), Res->GetBoolField(TEXT("ok")))) return false;
        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        Host->SetGroundContentRootForTest(TEXT("/Game/SC/PlanetMissingForTest"));
        if (!TestTrue(TEXT("fallback corpus settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
        const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestEqual(TEXT("missing prepared folder reports fallback"), Status->GetStringField(TEXT("ground_material")), FString(TEXT("fallback")));
        TestFalse(TEXT("missing prepared folder orbit_maps_matched=false"), Status->GetBoolField(TEXT("orbit_maps_matched")));
        UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    }

    TestEqual(TEXT("zero open handles after ground material test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetPoseWaitIdentityTest, "UnrealCitizen.Planet.PoseWaitIdentity", HostTestFlags)
bool FUCPlanetPoseWaitIdentityTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    const TSharedRef<FJsonObject> Loaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
    if (!TestTrue(TEXT("loaded corpus for pose wait test"), Loaded->GetBoolField(TEXT("ok")))) return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // 1. Own pose wait stays pending until settled, then succeeds with ok:true.
    const TSharedRef<FJsonObject> P1 = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 15000.0));
    if (!TestTrue(TEXT("pose 1 accepted"), P1->GetBoolField(TEXT("ok")))) return false;
    const uint64 LoadId1 = Host->GetLoadId();
    const uint64 PoseId1 = Host->GetPoseId();
    const double Start1 = FPlatformTime::Seconds();

    TestFalse(TEXT("pose 1 wait stays pending while unsettled"),
              UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId1, Start1, false).IsValid());

    if (!TestTrue(TEXT("pose 1 settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
    const TSharedPtr<FJsonObject> Done1 = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId1, Start1, false);
    if (TestTrue(TEXT("pose 1 wait replies when settled"), Done1.IsValid()))
    {
        TestTrue(TEXT("pose 1 reply ok"), Done1->GetBoolField(TEXT("ok")));
        TestTrue(TEXT("pose 1 reply carries waited_s"), Done1->HasField(TEXT("waited_s")));
    }

    // 2. A newer /planet/pose supersedes the older waiting request with a one-line refusal.
    TestTrue(TEXT("pose 2 accepted"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(10.0, 20.0, 15000.0))->GetBoolField(TEXT("ok")));
    const uint64 PoseId2 = Host->GetPoseId();
    TestTrue(TEXT("pose 3 accepted"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(-15.0, 60.0, 15000.0))->GetBoolField(TEXT("ok")));
    const uint64 PoseId3 = Host->GetPoseId();
    TestTrue(TEXT("pose id incremented"), PoseId3 > PoseId2);

    const TSharedPtr<FJsonObject> Superseded = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId2, Start1, false);
    if (TestTrue(TEXT("superseded wait replies immediately"), Superseded.IsValid()))
    {
        TestFalse(TEXT("superseded wait returns ok=false"), Superseded->GetBoolField(TEXT("ok")));
        const FString Err = Superseded->GetStringField(TEXT("error"));
        TestTrue(TEXT("superseded error is non-empty single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    }
    if (!TestTrue(TEXT("pose 3 settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
    const TSharedPtr<FJsonObject> Done3 = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId3, Start1, false);
    TestTrue(TEXT("newer pose 3 still succeeds"), Done3.IsValid() && Done3->GetBoolField(TEXT("ok")));

    // 3. Unloading fails an outstanding wait with a one-line refusal.
    TestTrue(TEXT("pose 4 accepted"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(5.0, 5.0, 15000.0))->GetBoolField(TEXT("ok")));
    const uint64 PoseId4 = Host->GetPoseId();
    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    const TSharedPtr<FJsonObject> UnloadedReply = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId4, Start1, false);
    if (TestTrue(TEXT("unloaded wait replies immediately"), UnloadedReply.IsValid()))
    {
        TestFalse(TEXT("unloaded wait returns ok=false"), UnloadedReply->GetBoolField(TEXT("ok")));
        const FString Err = UnloadedReply->GetStringField(TEXT("error"));
        TestTrue(TEXT("unloaded error is non-empty single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    }

    // 4. Unload + reload + new pose (same numeric PoseId == 1!) must STILL fail the old wait from LoadId1.
    if (!TestTrue(TEXT("reloaded corpus"), UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
        return false;
    AUCPlanetHost* Host2 = AUCPlanetHost::Find(World);
    TestTrue(TEXT("new load has new LoadId"), Host2 && Host2->GetLoadId() != LoadId1);
    TestTrue(TEXT("new pose on host 2"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 15000.0))->GetBoolField(TEXT("ok")));
    TestEqual(TEXT("host 2 PoseId matches LoadId1's first PoseId numerically"), Host2->GetPoseId(), PoseId1);
    PumpUntil(Host2, [Host2] { return Host2->IsSettled(); });

    const TSharedPtr<FJsonObject> ReplacedReply = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId1, Start1, false);
    if (TestTrue(TEXT("replaced-planet wait replies immediately"), ReplacedReply.IsValid()))
    {
        TestFalse(TEXT("old load's wait must NOT succeed on a new planet"), ReplacedReply->GetBoolField(TEXT("ok")));
        const FString Err = ReplacedReply->GetStringField(TEXT("error"));
        TestTrue(TEXT("replaced error is non-empty single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    }

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after pose wait test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetFailedTileBackoffTest, "UnrealCitizen.Planet.FailedTileBackoff", HostTestFlags)
bool FUCPlanetFailedTileBackoffTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    if (!TestTrue(TEXT("loaded corpus"), UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
        return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // At 30 km altitude on the 10 km body (> 1.5 * 15.7 km root edge), root {0,0,0,0} does not split and stays a wanted leaf.
    if (!TestTrue(TEXT("high orbit pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 30000.0))->GetBoolField(TEXT("ok"))))
        return false;
    const FSCPlanetNode FailingRoot{0, 0, 0, 0};
    Host->SetTileFailFilterForTest([FailingRoot](const FSCPlanetNode& N) { return N == FailingRoot; });

    // Wait for bake ready and first attempt to run and fail.
    if (!TestTrue(TEXT("first failure recorded"), PumpUntil(Host, [Host, FailingRoot] {
            return Host->IsBakeReady() && Host->GetWorkerLaunchCountForTest(FailingRoot) >= 1;
        })))
        return false;
    Host->WaitForInFlightTasksForTest();
    Host->StepHost(0.016f); // harvests the 1st failure and records back-off (0.5 s)

    // Next frame immediately: must NOT request the failed tile again.
    Host->StepHost(0.016f);
    TestEqual(TEXT("failed tile not retried on next frame"), Host->GetWorkerLaunchCountForTest(FailingRoot), 1);
    TestEqual(TEXT("not given up after 1 failure"), Host->GetFailedTileCount(), 0);

    // Advance past 0.5 s back-off -> 2nd attempt runs and fails, then stays backed off immediately.
    Host->AdvanceClockForTest(0.6);
    Host->StepHost(0.016f);
    TestEqual(TEXT("retried once after 0.5 s back-off"), Host->GetWorkerLaunchCountForTest(FailingRoot), 2);
    Host->WaitForInFlightTasksForTest();
    Host->StepHost(0.016f); // harvests 2nd failure (1.0 s back-off)
    Host->StepHost(0.016f); // immediate next frame must not retry
    TestEqual(TEXT("not retried immediately after 2nd failure"), Host->GetWorkerLaunchCountForTest(FailingRoot), 2);
    TestEqual(TEXT("not given up after 2 failures"), Host->GetFailedTileCount(), 0);

    // Advance past 1.0 s back-off -> 3rd attempt runs, fails, and is permanently given up.
    Host->AdvanceClockForTest(1.1);
    Host->StepHost(0.016f);
    TestEqual(TEXT("3rd attempt launched after 1.0 s back-off"), Host->GetWorkerLaunchCountForTest(FailingRoot), 3);
    Host->WaitForInFlightTasksForTest();
    Host->StepHost(0.016f);

    // Advance clock far ahead and drain the rest of the healthy tiles: FailingRoot must never be retried again,
    // the host must settle cleanly (not wedge /planet/pose wait=true), and /planet/status must report tiles_failed=1.
    Host->AdvanceClockForTest(10.0);
    if (!TestTrue(TEXT("host settles despite a permanently failing tile"), PumpUntil(Host, [Host] { return Host->IsSettled(); })))
        return false;

    TestEqual(TEXT("given-up tile never retried past 3 attempts"), Host->GetWorkerLaunchCountForTest(FailingRoot), 3);
    TestFalse(TEXT("host not busy once settled with given-up tile"), Host->IsBusy());
    const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
    TestEqual(TEXT("/planet/status counts 1 failed tile"), int32(Status->GetNumberField(TEXT("tiles_failed"))), 1);
    TestEqual(TEXT("/planet/status waiting == 0 after give-up"), int32(Status->GetNumberField(TEXT("tiles_waiting"))), 0);

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after backoff test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetObsoleteTileDiscardTest, "UnrealCitizen.Planet.ObsoleteTileDiscard", HostTestFlags)
bool FUCPlanetObsoleteTileDiscardTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    if (!TestTrue(TEXT("loaded corpus"), UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
        return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // Set pose low over Face 0 (+X) at 500 m so selection only wants +X and adjacent faces, never the antipode.
    if (!TestTrue(TEXT("initial pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 500.0))->GetBoolField(TEXT("ok"))))
        return false;
    if (!TestTrue(TEXT("bake ready"), PumpUntil(Host, [Host] { return Host->IsBakeReady(); }))) return false;

    const FSCPlanetNode ObsoleteRoot{0, 0, 0, 0};
    // Step until workers are launched for +X (Face 0), then let them complete on background threads WITHOUT stepping.
    if (!TestTrue(TEXT("workers launched for +X pose"), PumpUntil(Host, [Host, ObsoleteRoot] {
            return Host->GetWorkerLaunchCountForTest(ObsoleteRoot) > 0;
        })))
        return false;
    Host->WaitForInFlightTasksForTest();

    // Jump camera to the antipode (0, 180, 2 m) on Face 1 (-X): Face 0 (+X) is completely behind the horizon.
    if (!TestTrue(TEXT("antipode pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 180.0, 2.0))->GetBoolField(TEXT("ok"))))
        return false;

    // Single host step harvests the completed +X tiles, refreshes selection for -X, and discards obsolete tiles BEFORE InstallPlain.
    Host->StepHost(0.016f);
    TestTrue(TEXT("completed obsolete tiles were discarded before install"), Host->GetDiscardedObsoleteCountForTest() >= 1);
    TestFalse(TEXT("obsolete +X tile was never passed to InstallPlain"), Host->WasNodeInstalledForTest(ObsoleteRoot));

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after obsolete discard test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetLaunchSettingsRefusalTest, "UnrealCitizen.Planet.LaunchSettings", HostTestFlags)
bool FUCPlanetLaunchSettingsRefusalTest::RunTest(const FString&)
{
    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    // Under default headless launch (without -ini overrides), check_launch_settings=true must refuse in one line
    // and leak zero handles and zero host actors.
    const TSharedRef<FJsonObject> LoadBody = MakeCorpusLoadJson();
    LoadBody->SetBoolField(TEXT("check_launch_settings"), true);
    const TSharedRef<FJsonObject> Res = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), LoadBody);
    TestFalse(TEXT("missing launch settings refused by /planet/load"), Res->GetBoolField(TEXT("ok")));
    const FString Err = Res->GetStringField(TEXT("error"));
    TestTrue(TEXT("refusal is a single non-empty line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    TestTrue(TEXT("refusal names r.Nanite.Streaming.NumInitialRootPages"), Err.Contains(TEXT("r.Nanite.Streaming.NumInitialRootPages")));
    TestNull(TEXT("refused load leaves no host actor"), AUCPlanetHost::Find(World));
    TestEqual(TEXT("refused load leaks 0 handles"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetPipelineWarmupTest, "UnrealCitizen.Planet.PipelineWarmup", HostTestFlags)
bool FUCPlanetPipelineWarmupTest::RunTest(const FString&)
{
    FUCPlanetPipelineWarmup Warmup;
    // Before Start, warmup must NOT claim pipelines are already ready.
    TestFalse(TEXT("default warmup starts not ready"), Warmup.IsReady());

    // Submit an incomplete graph event (simulating async PSO compilation): IsReady() must wait for it.
    FGraphEventRef PendingPso = FGraphEvent::CreateGraphEvent();
    Warmup.StartWithEventsForTest({PendingPso});
    TestFalse(TEXT("IsReady() returns false while submitted PSO event is incomplete"), Warmup.IsReady());
    TestFalse(TEXT("IsReady() stays false on repeated polls while event is incomplete"), Warmup.IsReady());

    // Completing the event must immediately flip IsReady() to true.
    PendingPso->DispatchSubsequents();
    TestTrue(TEXT("IsReady() becomes true once all submitted PSO events complete"), Warmup.IsReady());

    // Submitting a new incomplete event after a previous warmup must reset readiness and wait again.
    FGraphEventRef SecondPso = FGraphEvent::CreateGraphEvent();
    Warmup.StartWithEventsForTest({SecondPso});
    TestFalse(TEXT("new Start waits for newly submitted incomplete PSO event"), Warmup.IsReady());
    SecondPso->DispatchSubsequents();
    TestTrue(TEXT("IsReady() becomes true once second PSO event completes"), Warmup.IsReady());

    // Empty event list (all PSOs already cached) is ready immediately.
    Warmup.StartWithEventsForTest({});
    TestTrue(TEXT("empty PSO event list is immediately ready"), Warmup.IsReady());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetHiddenHostTest, "UnrealCitizen.Planet.HiddenHost", HostTestFlags)
bool FUCPlanetHiddenHostTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    const TSharedRef<FJsonObject> Loaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
    if (!TestTrue(TEXT("loaded corpus for hidden host test"), Loaded->GetBoolField(TEXT("ok")))) return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // Hide the planet host before tiles register: Unreal creates no scene proxy for hidden actors,
    // so the factory must treat hidden components as standing, enter roots, and settle cleanly.
    Host->SetActorHiddenInGame(true);
    if (!TestTrue(TEXT("high orbit pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 30000.0))->GetBoolField(TEXT("ok"))))
        return false;
    if (!TestTrue(TEXT("hidden host settles without stalling on missing proxies"),
                  PumpUntil(Host, [Host] { return Host->IsSettled(); })))
        return false;

    TArray<AUCPlanetHost::FDrawnTileInfo> Drawn;
    Host->GetDrawnTiles(Drawn);
    TestTrue(TEXT("roots entered Drawn while host is hidden"), Drawn.Num() > 0);
    for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
    {
        TestFalse(TEXT("hidden host component ShouldRender is false"), Info.Component->ShouldRender());
        TestFalse(TEXT("hidden host component ShouldComponentAddToScene is false"), Info.Component->ShouldComponentAddToScene());
        // With bNoRendering=false (real GPU path), hidden component with null proxy must count as standing.
        TestTrue(TEXT("hidden component counts as proxy-ready even with rendering enabled"),
                 FUCPlanetTileBuilder::IsComponentProxyReady(Info.Component, /*bNoRendering*/ false));
    }

    // Show the host again: every drawn tile component becomes renderable and expects a real scene proxy.
    Host->SetActorHiddenInGame(false);
    Host->StepHost(0.016f);
    for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
    {
        TestTrue(TEXT("shown component is registered"), Info.Component->IsRegistered());
        TestNotNull(TEXT("shown component holds its static mesh"), Info.Component->GetStaticMesh().Get());
        TestTrue(TEXT("shown component ShouldRender is true"), Info.Component->ShouldRender());
        TestTrue(TEXT("shown component ShouldComponentAddToScene is true"), Info.Component->ShouldComponentAddToScene());
        // Under -nullrhi GetSceneProxy() is null, so bNoRendering=false now properly requires a real proxy.
        TestFalse(TEXT("visible component with null proxy waits for a real proxy when rendering is enabled"),
                  FUCPlanetTileBuilder::IsComponentProxyReady(Info.Component, /*bNoRendering*/ false));
    }

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after hidden host test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetLegPlaybackStatusTest, "UnrealCitizen.Planet.LegPlayback", HostTestFlags)
bool FUCPlanetLegPlaybackStatusTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    if (!TestTrue(TEXT("loaded corpus"), UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
        return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // Settle at starting pose (lat=0, lon=0, 200 m).
    if (!TestTrue(TEXT("start pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 200.0, 90.0, -10.0))->GetBoolField(TEXT("ok"))))
        return false;
    if (!TestTrue(TEXT("start pose settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;

    // Play a short 1 s linear flight leg eastward (~300 m/s on the 10 km corpus body -> ~1.72 deg lon in 1 s).
    TSharedRef<FJsonObject> LegReq = MakeShared<FJsonObject>();
    LegReq->SetBoolField(TEXT("play"), true);
    LegReq->SetBoolField(TEXT("linear"), true);
    auto MakeLegKey = [](double Lon, double T) {
        TSharedRef<FJsonObject> K = MakeShared<FJsonObject>();
        K->SetNumberField(TEXT("lat"), 0.0);
        K->SetNumberField(TEXT("lon"), Lon);
        K->SetNumberField(TEXT("height"), 200.0);
        K->SetNumberField(TEXT("heading"), 90.0);
        K->SetNumberField(TEXT("pitch"), -10.0);
        K->SetNumberField(TEXT("t"), T);
        return MakeShared<FJsonValueObject>(K);
    };
    LegReq->SetArrayField(TEXT("leg"), {MakeLegKey(0.0, 0.0), MakeLegKey(1.72, 1.0)});

    const TSharedRef<FJsonObject> PlayRes = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), LegReq);
    TestTrue(TEXT("leg playback accepted"), PlayRes->GetBoolField(TEXT("ok")));
    TestTrue(TEXT("leg is playing"), Host->IsPlayingLeg());

    const uint64 LoadId = Host->GetLoadId();
    const uint64 PoseId = Host->GetPoseId();
    const double StartS = FPlatformTime::Seconds();
    TestFalse(TEXT("leg wait stays pending while playing"),
              UCPlanetRpc::PollPoseWait(World, LoadId, PoseId, StartS, false, true).IsValid());

    for (int32 K = 0; K < 70 && Host->IsPlayingLeg(); ++K)
    {
        Host->StepHost(0.016f);
        FPlatformProcess::Sleep(0.001f);
    }
    TestFalse(TEXT("leg finished playback"), Host->IsPlayingLeg());

    const TSharedPtr<FJsonObject> Done = UCPlanetRpc::PollPoseWait(World, LoadId, PoseId, StartS, false, true);
    if (TestTrue(TEXT("leg wait replies when playback finishes"), Done.IsValid()))
    {
        TestTrue(TEXT("leg reply ok"), Done->GetBoolField(TEXT("ok")));
        TestTrue(TEXT("status reports plain_rate_tiles_s > 0"), Done->GetNumberField(TEXT("plain_rate_tiles_s")) > 0.0);
        TestTrue(TEXT("status reports camera_speed_mps > 100"), Done->GetNumberField(TEXT("camera_speed_mps")) > 100.0);
        TestTrue(TEXT("status reports queues object"), Done->HasTypedField<EJson::Object>(TEXT("queues")));
        TestTrue(TEXT("status reports launch_settings object"), Done->HasTypedField<EJson::Object>(TEXT("launch_settings")));
        TestTrue(TEXT("status reports double_draw_frames"), Done->HasField(TEXT("double_draw_frames")));
        TestEqual(TEXT("status reports 0 holes during leg"), int32(Done->GetNumberField(TEXT("holes_seen"))), 0);
        TestTrue(TEXT("status reports gt_ms_per_tile"), Done->HasField(TEXT("gt_ms_per_tile")));
    }

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after leg playback test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetLayerAtlasEdgesTest, "UnrealCitizen.Planet.LayerAtlasEdges", HostTestFlags)
bool FUCPlanetLayerAtlasEdgesTest::RunTest(const FString&)
{
    // Real ucsim corpus planet tiles: verify packed layer posts match across same-level, 2:1 different-level,
    // and cross-face edges with no step in any layer weight or snow.
    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    const TSharedRef<FJsonObject> Res = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
    if (!TestTrue(TEXT("load corpus planet"), Res->GetBoolField(TEXT("ok")))) return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestTrue(TEXT("corpus baked"), PumpUntil(Host, [Host] { return Host->IsBakeReady(); }))) return false;

    constexpr int32 Quads = int32(UC_PLANET_TILE_SIDE) - 3; // 64
    constexpr int32 PostSide = Quads + 1;                   // 65
    FSCTerrainLayerAtlas Atlas;
    if (!TestTrue(TEXT("init CPU-mirror atlas"), Atlas.Init(PostSide, 6, 0, nullptr, /*bKeepCpuMirror*/ true)))
        return false;

    struct FUploadedTile
    {
        int32 Slot = INDEX_NONE;
        float StepM = 0.f;
        int32 Quads = 0;
    };
    auto DescribeAndUpload = [&](const FSCPlanetNode& Node, FUploadedTile& Out) -> bool {
        UcPlanetTile UcTile = UCSim::Record<UcPlanetTile>();
        TArray<UcPlanetPost> Posts;
        if (!TestTrue(TEXT("QueryTile succeeded"), Host->QueryTile(Node, UcTile, Posts))) return false;
        FSCDerivedMesh Mesh;
        FUCPlanetTilePlacement Placement;
        TArray<uint16> Packed;
        FString Err;
        if (!TestTrue(TEXT("UCPlanetTileMesh::Describe packed layers: ") + Err,
                      UCPlanetTileMesh::Describe(UcTile, Posts, 10000.0, Mesh, Placement, Err, {}, false, &Packed)))
            return false;
        if (!TestEqual(TEXT("packed layer count is 65*65*4"), Packed.Num(), PostSide * PostSide * 4)) return false;
        const int32 Slot = Atlas.Acquire();
        if (!TestTrue(TEXT("acquired slot"), Slot != INDEX_NONE && Atlas.Upload(Slot, Packed))) return false;
        Out = {Slot, Placement.StepM, Placement.Quads};
        return true;
    };

    // 1. Same-level neighbours on Face 0: A=(0,2,1,1) east edge meets B=(0,2,2,1) west edge.
    FUploadedTile TileA, TileB;
    if (!DescribeAndUpload({0, 2, 1, 1}, TileA) || !DescribeAndUpload({0, 2, 2, 1}, TileB)) return false;
    const float HalfA = 0.5f * TileA.Quads * TileA.StepM;
    const float HalfB = 0.5f * TileB.Quads * TileB.StepM;
    for (int32 S = 0; S <= 64; ++S)
    {
        const float LocalY = (float(S) - 0.5f * TileA.Quads) * TileA.StepM;
        float WA[FSCTerrainLayerAtlas::MaxLayers], WB[FSCTerrainLayerAtlas::MaxLayers];
        float SnowA = 0.f, SnowB = 0.f;
        TestTrue(TEXT("sample A"), Atlas.SampleCell(TileA.Slot, +HalfA, LocalY, TileA.StepM, TileA.Quads, WA, SnowA));
        TestTrue(TEXT("sample B"), Atlas.SampleCell(TileB.Slot, -HalfB, LocalY, TileB.StepM, TileB.Quads, WB, SnowB));
        for (int32 L = 0; L < FSCTerrainLayerAtlas::MaxLayers; ++L)
            if (FMath::Abs(WA[L] - WB[L]) > 1e-5f)
                AddError(FString::Printf(TEXT("same-level edge mismatch post %d layer %d: %.5f vs %.5f"), S, L, WA[L], WB[L]));
        if (FMath::Abs(SnowA - SnowB) > 1e-5f)
            AddError(FString::Printf(TEXT("same-level snow mismatch post %d: %.5f vs %.5f"), S, SnowA, SnowB));
    }

    // 2. 2:1 different-level neighbours on Face 0: Coarse C=(0,1,0,0) east edge (Y=0..32) meets Fine F=(0,2,2,0) west edge (Y=0..64).
    //    With CoarseEdgeMask bit 0 (-X) set on F, both sides must agree within 2/255 at even posts, odd posts, and between posts!
    FUploadedTile CoarseC, FineF;
    if (!DescribeAndUpload({0, 1, 0, 0}, CoarseC) || !DescribeAndUpload({0, 2, 2, 0}, FineF)) return false;
    const float HalfC = 0.5f * CoarseC.Quads * CoarseC.StepM;
    const float HalfF = 0.5f * FineF.Quads * FineF.StepM;
    for (int32 Step = 0; Step <= 256; ++Step)
    {
        const float FinePostY = Step * 0.25f; // covers even posts, odd posts, and quarter-cell points between posts!
        const float LocalYC = (FinePostY * 0.5f - 0.5f * CoarseC.Quads) * CoarseC.StepM;
        const float LocalYF = (FinePostY - 0.5f * FineF.Quads) * FineF.StepM;
        float WC[FSCTerrainLayerAtlas::MaxLayers], WF[FSCTerrainLayerAtlas::MaxLayers];
        float SnowC = 0.f, SnowF = 0.f;
        TestTrue(TEXT("sample coarse"), Atlas.SampleCell(CoarseC.Slot, +HalfC, LocalYC, CoarseC.StepM, CoarseC.Quads, WC, SnowC, 0));
        TestTrue(TEXT("sample fine"), Atlas.SampleCell(FineF.Slot, -HalfF, LocalYF, FineF.StepM, FineF.Quads, WF, SnowF, /*CoarseEdgeMask*/ 1));
        for (int32 L = 0; L < FSCTerrainLayerAtlas::MaxLayers; ++L)
            if (FMath::Abs(WC[L] - WF[L]) > 2.0f / 255.0f)
                AddError(FString::Printf(TEXT("2:1 LOD edge mismatch fine y=%.2f layer %d: %.5f vs %.5f"), FinePostY, L, WC[L], WF[L]));
        if (FMath::Abs(SnowC - SnowF) > 2.0f / 255.0f)
            AddError(FString::Printf(TEXT("2:1 LOD snow mismatch fine y=%.2f: %.5f vs %.5f"), FinePostY, SnowC, SnowF));
    }

    // 3. Cross-face neighbours: Face 0 east edge FA=(0,2,3,1) meets FB on adjacent cube face.
    const FSCPlanetNode FaceA{0, 2, 3, 1};
    const FSCPlanetNode FaceB = SCPlanetLattice::StepNode(FaceA, 1, 0);
    TestTrue(TEXT("crossed cube face"), FaceB.Face != FaceA.Face);
    FUploadedTile UpA, UpB;
    if (!DescribeAndUpload(FaceA, UpA) || !DescribeAndUpload(FaceB, UpB)) return false;

    double AU0, AU1, AV0, AV1, BU0, BU1, BV0, BV1;
    SCPlanetLattice::NodeUVBounds(FaceA, AU0, AU1, AV0, AV1);
    SCPlanetLattice::NodeUVBounds(FaceB, BU0, BU1, BV0, BV1);
    const FVector AStart = SCPlanetLattice::DirectionUV(FaceA.Face, AU1, AV0);
    const FVector AEnd = SCPlanetLattice::DirectionUV(FaceA.Face, AU1, AV1);
    const float HalfFA = 0.5f * UpA.Quads * UpA.StepM;
    const float HalfFB = 0.5f * UpB.Quads * UpB.StepM;
    auto FindBLocal = [&](const FVector& Target, float& OutU, float& OutV) -> bool {
        const double Corners[4][2] = {{BU0, BV0}, {BU1, BV0}, {BU1, BV1}, {BU0, BV1}};
        const float Locals[4][2] = {{-HalfFB, -HalfFB}, {+HalfFB, -HalfFB}, {+HalfFB, +HalfFB}, {-HalfFB, +HalfFB}};
        for (int32 C = 0; C < 4; ++C)
            if (SCPlanetLattice::DirectionUV(FaceB.Face, Corners[C][0], Corners[C][1]).Equals(Target, 1e-6))
            {
                OutU = Locals[C][0]; OutV = Locals[C][1];
                return true;
            }
        return false;
    };
    float BStartU = 0.f, BStartV = 0.f, BEndU = 0.f, BEndV = 0.f;
    TestTrue(TEXT("cube edge start matched"), FindBLocal(AStart, BStartU, BStartV));
    TestTrue(TEXT("cube edge end matched"), FindBLocal(AEnd, BEndU, BEndV));
    for (int32 S = 0; S <= 64; ++S)
    {
        const float T = float(S) / 64.0f;
        const float LocalVA = FMath::Lerp(-HalfFA, +HalfFA, T);
        const float LocalUB = FMath::Lerp(BStartU, BEndU, T);
        const float LocalVB = FMath::Lerp(BStartV, BEndV, T);
        float W0[FSCTerrainLayerAtlas::MaxLayers], W1[FSCTerrainLayerAtlas::MaxLayers];
        float Snow0 = 0.f, Snow1 = 0.f;
        TestTrue(TEXT("sample face A"), Atlas.SampleCell(UpA.Slot, +HalfFA, LocalVA, UpA.StepM, UpA.Quads, W0, Snow0));
        TestTrue(TEXT("sample face B"), Atlas.SampleCell(UpB.Slot, LocalUB, LocalVB, UpB.StepM, UpB.Quads, W1, Snow1));
        for (int32 L = 0; L < FSCTerrainLayerAtlas::MaxLayers; ++L)
            if (FMath::Abs(W0[L] - W1[L]) > 1e-5f)
                AddError(FString::Printf(TEXT("cube-face edge mismatch post %d layer %d: %.5f vs %.5f"), S, L, W0[L], W1[L]));
        if (FMath::Abs(Snow0 - Snow1) > 1e-5f)
            AddError(FString::Printf(TEXT("cube-face snow mismatch post %d: %.5f vs %.5f"), S, Snow0, Snow1));
    }

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after layer atlas edge test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}
#endif
