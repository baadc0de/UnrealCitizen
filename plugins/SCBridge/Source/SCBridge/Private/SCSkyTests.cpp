// SCBridge.Sky: FSCSky takes over the sun, the sky light and the air of a world or makes them; FSCOutdoors leaves nothing behind.
#include "SCSky.h"
#include "SCCloudCoverageData.h"
#include "SCLightAreas.h"
#include "SCOutdoors.h"
#include "SCVehicle.h"
#include "SCViewerSettings.h"
#include "SCViewerSubsystem.h"
#include "SCVolumetricFog.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameInstance.h"
#include "Engine/SkyLight.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
struct FTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("SCSkyTest"));
    FTestWorld() { GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World); }
    ~FTestWorld()
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
    template <typename T> int32 Count() const
    {
        int32 N = 0;
        for (TActorIterator<T> It(World); It; ++It) N += IsValid(*It);
        return N;
    }
    /** Suns, sky lights, airs. */
    FIntVector Skies() const { return {Count<ADirectionalLight>(), Count<ASkyLight>(), Count<ASkyAtmosphere>()}; }
    int32 Clouds() const
    {
        int32 N = 0;
        for (TActorIterator<AActor> It(World); It; ++It)
            if (IsValid(*It)) N += It->K2_GetComponentsByClass(UVolumetricCloudComponent::StaticClass()).Num();
        return N;
    }
};
bool ReachesRooms(const ADirectionalLight& Sun)
{
    const FLightingChannels& C = Sun.GetLightComponent()->LightingChannels;
    return C.bChannel0 && C.bChannel1 && C.bChannel2;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyInstallTest, "SCBridge.Sky.Install", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyInstallTest::RunTest(const FString&)
{
    const FIntVector One(1, 1, 1), None(0, 0, 0);
    {
        FTestWorld Empty;
        FSCSky Sky;
        Sky.Install(*Empty.World);
        TestEqual(TEXT("an empty world gets one of each"), Empty.Skies(), One);
        const ADirectionalLight* Sun = Sky.GetSun();
        Sky.Install(*Empty.World);
        TestTrue(TEXT("again changes nothing"), Empty.Skies() == One && Sky.GetSun() == Sun);
        if (!Sky.GetSun() || !Sky.GetSkyLight() || !Sky.GetAir()) return false;

        TestTrue(TEXT("its sun shines into the rooms of a ship that was there before"), ReachesRooms(*Sky.GetSun()));

        FSCSkyState State;
        State.ToSun = FVector(1, 0, 1);
        Sky.Apply(State);
        TestTrue(TEXT("the light comes from the sun"), Sky.GetSun()->GetActorForwardVector().Equals(-State.ToSun.GetSafeNormal(), 1e-6));
        State.AltitudeM = 100;
        State.Up = FVector::XAxisVector;
        Sky.Apply(State);
        const double RadiusCm = double(Sky.GetAir()->GetComponent()->BottomRadius) * 1e5;
        TestTrue(TEXT("the body's centre is below, by its radius and the altitude"), Sky.GetAir()->GetActorLocation().Equals(FVector(-RadiusCm - 10000, 0, 0), 1));
        TestEqual(TEXT("ground horizon height defaults to the bottom sphere"), Sky.GetAir()->GetComponent()->GroundHorizonHeight, 0.f, 1e-6f);
        State.GroundAboveBottomM = 200;
        Sky.Apply(State);
        TestTrue(TEXT("the body's centre accounts for ground above bottom sphere and altitude"), Sky.GetAir()->GetActorLocation().Equals(FVector(-RadiusCm - 30000, 0, 0), 1));
        TestEqual(TEXT("ground horizon height follows ground above bottom sphere"), Sky.GetAir()->GetComponent()->GroundHorizonHeight, 0.2f, 1e-5f);
        State.GroundAboveBottomM = -50;
        Sky.Apply(State);
        TestEqual(TEXT("negative ground height clamps to zero"), Sky.GetAir()->GetComponent()->GroundHorizonHeight, 0.f, 1e-6f);
        TestTrue(TEXT("negative ground height does not pull the bottom sphere up"), Sky.GetAir()->GetActorLocation().Equals(FVector(-RadiusCm - 10000, 0, 0), 1));
        State.bOn = false;
        Sky.Apply(State);
        TestFalse(TEXT("off: no sun"), Sky.GetSun()->GetLightComponent()->IsVisible());
        Sky.Remove();
        TestEqual(TEXT("what was made is gone"), Empty.Skies(), None);
    }
    {
        FTestWorld Level;
        ADirectionalLight* Sun = Level.World->SpawnActor<ADirectionalLight>();
        ASkyLight* SkyLight = Level.World->SpawnActor<ASkyLight>();
        ASkyAtmosphere* Air = Level.World->SpawnActor<ASkyAtmosphere>();
        Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        Sun->GetLightComponent()->SetIntensity(5000);
        Sun->SetActorRotation(FRotator(-30, 10, 0));
        Air->GetComponent()->SetGroundHorizonHeight(0.25f);
        const FRotator Before = Sun->GetActorRotation();
        TestFalse(TEXT("this sun is kept out of rooms"), ReachesRooms(*Sun));
        FSCSky Sky;
        Sky.Install(*Level.World);
        TestTrue(TEXT("a level's own are taken"), Sky.GetSun() == Sun && Sky.GetSkyLight() == SkyLight && Sky.GetAir() == Air);
        TestEqual(TEXT("and none is added"), Level.Skies(), One);
        TestEqual(TEXT("the level's sun keeps its strength"), Sun->GetLightComponent()->Intensity, 5000.f);
        TestTrue(TEXT("and shines into rooms"), ReachesRooms(*Sun));
        Sky.Apply(FSCSkyState());
        TestEqual(TEXT("a prepared sky gains no cloud layer"), Level.Clouds(), 0);
        TestEqual(TEXT("the ground's height over the bottom sphere is the state's"), Air->GetComponent()->GroundHorizonHeight, 0.f, 1e-6f);
        TestFalse(TEXT("it turns"), Sun->GetActorRotation().Equals(Before, 1));
        Sky.Remove();
        TestEqual(TEXT("a level keeps its own"), Level.Skies(), One);
        TestTrue(TEXT("as they were"), Sun->GetActorRotation().Equals(Before, 1e-3) && !SkyLight->GetLightComponent()->bRealTimeCapture);
        TestEqual(TEXT("the ground's height over the bottom sphere too"), Air->GetComponent()->GroundHorizonHeight, 0.25f, 1e-5f);
        const FLightingChannels& C = Sun->GetLightComponent()->LightingChannels;
        TestTrue(TEXT("the sun's channels too"), C.bChannel0 && !C.bChannel1 && !C.bChannel2);

        // A ship with a room comes while the sky is there.
        Sky.Install(*Level.World);
        ASCVehicle* Ship = Level.World->SpawnActor<ASCVehicle>();
        TArray<FString> Warnings;
        FSCLightAreas::Register(Ship, Ship->GetRootComponent(), {TEXT(R"({"room":"a","source":"s","kind":"box","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],)"
                                                                      R"("box_min":[-1,2,-1],"box_max":[1,4,1]})")}, false, Warnings);
        FSCLightAreas::Apply(Ship);
        TestEqual(TEXT("the ship's room has a channel of its own"), Ship->LightRoomChannels.FindRef(TEXT("a")), 1);
        Sky.Remove();
        TestTrue(TEXT("without the sky the level's sun still shines into that room"), ReachesRooms(*Sun));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyBodyTest, "SCBridge.Sky.Body", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyBodyTest::RunTest(const FString&)
{
    FTestWorld Level;
    FSCSky Sky;
    FSCSkyBody Body;
    Body.CentreCm = FVector(100, 200, 300);
    Body.BottomRadiusKm = 999.8f;
    Body.GroundAboveBottomKm = 0.2f;
    Body.HeightKm = 60;
    Body.bAirless = true;
    const FVector Camera = Body.CentreCm + FVector(100010000, 0, 0);
    Sky.InstallBody(*Level.World, Body, Camera);
    if (!Sky.GetSun() || !Sky.GetSkyLight() || !Sky.GetAir()) return false;
    TestEqual(TEXT("sky capture starts at the camera"), Sky.GetSkyLight()->GetActorLocation(), Camera);
    TestEqual(TEXT("air is centred on the body"), Sky.GetAir()->GetActorLocation(), Body.CentreCm);
    TestEqual(TEXT("air has the body's bottom radius"), Sky.GetAir()->GetComponent()->BottomRadius, Body.BottomRadiusKm);
    TestEqual(TEXT("the sun sets behind the body's ground, not behind the bottom sphere"), Sky.GetAir()->GetComponent()->GroundHorizonHeight, Body.GroundAboveBottomKm);
    TestFalse(TEXT("sky capture includes the lower hemisphere"), bool(Sky.GetSkyLight()->GetLightComponent()->bLowerHemisphereIsBlack));

    const FVector ToSun = FVector(1, 0, 1).GetSafeNormal();
    const FVector NextCamera = Camera + FVector(0, 100, 50);
    Sky.ApplyBody(NextCamera, ToSun, FSCSky::SunLux);
    const auto* Light = CastChecked<UDirectionalLightComponent>(Sky.GetSun()->GetLightComponent());
    TestTrue(TEXT("an airless body still has sunlight and shadows"), Light->IsVisible() && Light->CastShadows && Light->Intensity == FSCSky::SunLux);
    TestTrue(TEXT("sun transmittance is per pixel"), bool(Light->bPerPixelAtmosphereTransmittance));
    TestEqual(TEXT("airless body has no Rayleigh scattering"), Sky.GetAir()->GetComponent()->RayleighScatteringScale, 0.f);
    TestEqual(TEXT("sky capture follows the camera"), Sky.GetSkyLight()->GetActorLocation(), NextCamera);
    TestEqual(TEXT("body sky gains no clouds"), Level.Clouds(), 0);
    Sky.ApplyBody(NextCamera, ToSun.RotateAngleAxis(0.04, FVector::YAxisVector), FSCSky::SunLux);
    TestTrue(TEXT("sun keeps its direction within a grid cell"), Sky.GetSun()->GetActorForwardVector().Equals(-ToSun, 1e-6));
    FSCSkyWeatherState Rain;
    Rain.bNeedsShelter = true;
    Rain.RainIntensity = 0.7f;
    Sky.ApplyBodyWeather(NextCamera, (NextCamera - Body.CentreCm).GetSafeNormal(), Rain);
    TestTrue(TEXT("body weather activates shelter when raining"), Sky.GetShelter().IsActive());
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    if (!TestNotNull(TEXT("weather collection"), Mpc)) return false;
    FLinearColor PlanetAmbient = FLinearColor::Black;
    Level.World->GetParameterCollectionInstance(Mpc)->GetVectorParameterValue(TEXT("WeatherSkyAmbient"), PlanetAmbient);
    TestTrue(TEXT("planet weather lights canopy water without spawning precipitation"),
        PlanetAmbient.R > 0 && !Sky.GetPrecip().IsActive());
    Sky.ApplyBodyWeather(NextCamera, (NextCamera - Body.CentreCm).GetSafeNormal(), FSCSkyWeatherState());
    TestFalse(TEXT("body weather turns shelter off when dry"), Sky.GetShelter().IsActive());
    if (IConsoleVariable* Depth = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.Depth")))
    {
        const float GroundDepth = Depth->GetFloat();
        const FVector Orbit = Body.CentreCm + FVector((Body.BottomRadiusKm + GroundDepth) * 200000.0, 0, 0);
        Sky.ApplyBody(Orbit, ToSun, FSCSky::SunLux);
        TestTrue(TEXT("the aerial perspective lookup reaches farther in orbit"), Depth->GetFloat() > GroundDepth);
        Sky.Remove();
        TestEqual(TEXT("leaving the planet restores the flat world's lookup depth"), Depth->GetFloat(), GroundDepth);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkySharedAerialTest, "SCBridge.Sky.SharedAerialDepth", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkySharedAerialTest::RunTest(const FString&)
{
    IConsoleVariable* Depth = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.Depth"));
    if (!TestNotNull(TEXT("the renderer exposes aerial depth"), Depth)) return false;
    const float Baseline = Depth->GetFloat();
    FTestWorld First, Second;
    FSCSky Far, Near;
    FSCSkyBody Body;
    Body.BottomRadiusKm = 1000.f;
    Body.HeightKm = 60.f;
    const FVector Ground(100000000, 0, 0), LowOrbit((Body.BottomRadiusKm + Baseline) * 150000., 0, 0);
    const FVector HighOrbit((Body.BottomRadiusKm + Baseline) * 200000., 0, 0);
    Far.InstallBody(*First.World, Body, HighOrbit);
    Far.ApplyBody(HighOrbit, FVector::UpVector, FSCSky::SunLux);
    const float HighDepth = Depth->GetFloat();
    Near.InstallBody(*Second.World, Body, LowOrbit);
    Near.ApplyBody(LowOrbit, FVector::UpVector, FSCSky::SunLux);
    TestEqual(TEXT("the highest active view keeps its depth"), Depth->GetFloat(), HighDepth);
    Far.ApplyBody(Ground, FVector::UpVector, FSCSky::SunLux);
    TestTrue(TEXT("the second view's depth survives the first view descending"), Depth->GetFloat() > Baseline && Depth->GetFloat() < HighDepth);
    Far.Remove();
    TestTrue(TEXT("removing the first sky preserves the second request"), Depth->GetFloat() > Baseline);
    Near.Remove();
    TestEqual(TEXT("the last body restores the original depth"), Depth->GetFloat(), Baseline);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyCloudTest, "SCBridge.Sky.Clouds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyCloudTest::RunTest(const FString&)
{
    FTestWorld Level;
    FSCSky Sky;
    FSCSkyState State;
    Sky.Install(*Level.World);
    if (!Sky.GetSun()) return false;
    auto* Light = CastChecked<UDirectionalLightComponent>(Sky.GetSun()->GetLightComponent());
    const bool bOldCloudShadows = Light->bCastCloudShadows;
    const FLinearColor OldScatteredScale = Light->CloudScatteredLuminanceScale;
    const auto* ShadowDistance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.ShadowMap.LightDistanceOverride"));
    if (!TestNotNull(TEXT("the renderer's shadow ray origin setting"), ShadowDistance)) return false;
    auto* HorizonSamples = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.ShadowMap.RaySampleHorizonMultiplier"));
    if (!TestNotNull(TEXT("the renderer's shadow sample multiplier"), HorizonSamples)) return false;
    const float PreviousMultiplier = HorizonSamples->GetFloat();
    const float OriginalDistance = ShadowDistance->GetFloat();
    auto Count = [&] { return Level.Clouds(); };
    TestEqual(TEXT("clear installs no renderable cloud"), Count(), 0);
    State.Clouds.Weather = ESCSkyWeather::Broken;
    State.Clouds.WindKm = FVector2D(1, 2);
    Sky.Apply(State);
    TestEqual(TEXT("cloudy weather installs one layer"), Count(), 1);
    TestTrue(TEXT("clouds shadow the sun"), Light->bCastCloudShadows);
    TestEqual(TEXT("cloud shadows use the same sample count at every elevation"), HorizonSamples->GetFloat(), 1.f);
    auto* Cloud = Sky.GetCloud();
    if (!TestTrue(TEXT("the configured layer is registered"), Cloud && Cloud->IsRegistered())) return false;
    auto* Material = Cloud ? Cast<UMaterialInstanceDynamic>(Cloud->GetMaterial()) : nullptr;
    if (!TestNotNull(TEXT("layer has a weather material"), Material)) return false;
    UTexture* Coverage = Material->K2_GetTextureParameterValue(TEXT("Coverage"));
    TestNotNull(TEXT("the material gets coverage"), Coverage);
    TestEqual(TEXT("the material gets wind"), Material->K2_GetVectorParameterValue(TEXT("WindKm")), FLinearColor(1, 2, 0, 0));
    State.Clouds.Seed = 7;
    Sky.Apply(State);
    TestTrue(TEXT("the seed shifts the baked weather"),
        Material->K2_GetVectorParameterValue(TEXT("WindKm")) != FLinearColor(1, 2, 0, 0));
    TestTrue(TEXT("the seed reuses the baked map"), Coverage == Material->K2_GetTextureParameterValue(TEXT("Coverage")));
    const float BrokenSkyBounce = Material->K2_GetScalarParameterValue(TEXT("SkyBounce"));
    State.Clouds.Weather = ESCSkyWeather::Storm;
    Sky.Apply(State);
    TestTrue(TEXT("weather replaces coverage on the same layer"), Count() == 1 &&
        Coverage != Material->K2_GetTextureParameterValue(TEXT("Coverage")));
    TestTrue(TEXT("storm admits less sky light than broken cloud"), Material->K2_GetScalarParameterValue(TEXT("SkyBounce")) < BrokenSkyBounce);
    const auto* Snap = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.ShadowMap.SnapLength"));
    if (!TestNotNull(TEXT("the renderer's shadow snap setting"), Snap)) return false;
    const FMaterialParameterInfo ReachParameter(TEXT("ShadowReachKm"));
    float DefaultReach;
    TestTrue(TEXT("the cloud material exposes its shadow reach"), Material->GetMaterial()->GetScalarParameterValue(ReachParameter, DefaultReach));
    float FillFraction = 1.f;
    TestTrue(TEXT("the cloud material exposes the far shadow thickness"),
        Material->GetMaterial()->GetScalarParameterValue(FMaterialParameterInfo(TEXT("FarShadowTopFraction")), FillFraction));
    const FVector Noon = FSCOutdoors::ToSun(FSCOutdoors::NoonHeight, 0.f);
    const double SunAlongGround = Noon.X;
    const double Radius = Sky.GetAir()->GetComponent()->BottomRadius;
    const double FillBaseRadius = Radius + Cloud->LayerBottomAltitude + Cloud->LayerHeight * (1.f - FillFraction);
    // At the clamped border, full optical depth lasts up to the bottom of the fill.
    const double BorderOffset = 2.0 * Light->CloudShadowExtent - Radius * SunAlongGround;
    const double FullyShadedReach = (FMath::Sqrt(FMath::Square(FillBaseRadius) - FMath::Square(BorderOffset)) - Radius * Noon.Z) / SunAlongGround;
    TestTrue(TEXT("the centered noon shadow gives full cover to 40 km toward the sun"), FullyShadedReach >= 40.0);
    const float SafeReach = Light->CloudShadowExtent - Snap->GetFloat();
    TArray<float> Previous;
    Previous.Init(1.f, USCCloudCoverageData::ShadowAngleCount);
    for (const ESCSkyWeather Weather : {ESCSkyWeather::Broken, ESCSkyWeather::Deck, ESCSkyWeather::Storm})
    {
        State.Clouds.Weather = Weather;
        Sky.Apply(State);
        const float Reach = Material->K2_GetScalarParameterValue(TEXT("ShadowReachKm"));
        TestTrue(TEXT("cloud shadows still reach the ground near the camera"), Reach > 0);
        TestTrue(TEXT("the shadow blend completes inside the smallest reach"), Reach <= SafeReach);
        UTexture2D* Map = Cast<UTexture2D>(Material->K2_GetTextureParameterValue(TEXT("Coverage")));
        const auto* Data = Map ? Cast<USCCloudCoverageData>(Map->GetAssetUserDataOfClass(USCCloudCoverageData::StaticClass())) : nullptr;
        if (!TestTrue(TEXT("each weather stores its angular shadow mean"), Data && Data->ShadowTransmittance.Num() == Previous.Num())) return false;
        for (int32 I = 0; I < Previous.Num(); ++I)
        {
            const FLinearColor T = Data->ShadowTransmittance[I];
            TestTrue(TEXT("mean direct sun falls from clear through storm"), T.R > 0.f && T.R < Previous[I]);
            TestTrue(TEXT("lighter shadow profiles transmit more sun"), T.R <= T.G && T.G <= T.B && T.B <= T.A && T.A <= 1.f);
            Previous[I] = T.R;
        }
        const float OpticalDepth = Material->K2_GetVectorParameterValue(TEXT("ShadowFillOpticalDepth")).R;
        TestEqual(TEXT("the vertical mean reaches the shadow material"), OpticalDepth, -FMath::Loge(Data->ShadowTransmittance.Last().R));
    }
    const float NoonDistance = ShadowDistance->GetFloat();
    const double Elevation = FMath::DegreesToRadians(12.0);
    State.ToSun = FVector(FMath::Cos(Elevation), 0, FMath::Sin(Elevation));
    Sky.Apply(State);
    TestTrue(TEXT("the shadow rays start higher at low sun"), ShadowDistance->GetFloat() > NoonDistance);
    State.Clouds.Weather = ESCSkyWeather::Clear;
    Sky.Apply(State);
    TestEqual(TEXT("clear tears the renderable layer down"), Count(), 0);
    TestEqual(TEXT("clear restores the sun's cloud shadow setting"), bool(Light->bCastCloudShadows), bOldCloudShadows);
    TestEqual(TEXT("clear restores the sun's cloud scattering scale"), Light->CloudScatteredLuminanceScale, OldScatteredScale);
    TestEqual(TEXT("clear restores the renderer's shadow ray origin setting"), ShadowDistance->GetFloat(), OriginalDistance);
    TestEqual(TEXT("clear restores the renderer's shadow sample multiplier"), HorizonSamples->GetFloat(), PreviousMultiplier);
    State.Clouds.Weather = ESCSkyWeather::Deck;
    Sky.Apply(State);
    Sky.Remove();
    TestEqual(TEXT("remove takes the cloud layer along"), Count(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyStoredLightTest, "SCBridge.Sky.StoredLight", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyStoredLightTest::RunTest(const FString&)
{
    const IConsoleVariable* Range = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.CachedLightingPreExposure"));
    if (!TestNotNull(TEXT("the engine has the setting"), Range)) return false;
    auto Priority = [Range] { return uint32(Range->GetFlags()) & uint32(ECVF_SetByMask); };
    const float Value = Range->GetFloat();
    const uint32 SetBy = Priority();
    // Two worlds in one process, the first one leaves first.
    FTestWorld One, Two;
    FSCSky First, Second;
    First.Install(*One.World);
    TestEqual(TEXT("a sky: ground in the sun is held"), Range->GetFloat(), 8.f);
    Second.Install(*Two.World);
    First.Remove();
    TestEqual(TEXT("the other world still has its sky"), Range->GetFloat(), 8.f);
    Second.Remove();
    TestEqual(TEXT("no sky left: the value is back"), Range->GetFloat(), Value);
    TestEqual(TEXT("and who had set it"), Priority(), SetBy);
    TestTrue(TEXT("which is no code: a project setting still counts"), Priority() < uint32(ECVF_SetByCode));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyStepTest, "SCBridge.Sky.Step", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyStepTest::RunTest(const FString&)
{
    auto CheckPath = [&](int32 Fps, bool bPlanet, double Start, double Sweep, double Rate, bool bPole, double PoleHeight) {
        FSCSunMotion Motion;
        auto Direction = [&](double Angle) {
            return (bPole ? FRotator(PoleHeight, Angle, 0.0) : FRotator(Angle, 0.0, 0.0)).Vector();
        };
        auto Angle = [&](const FVector& V) { return bPole ? V.Rotation().Yaw : V.Rotation().Pitch; };
        FVector Want = Direction(Start), Shown = Motion.Update(Want, FVector::UpVector, 0.0);
        bool bExact = Shown == Want, bForward = true, bBounded = true, bFinite = true, bShadowBounded = true;
        int32 Moves = 0;
        const int32 Count = FMath::CeilToInt(FMath::Abs(Sweep) / Rate * Fps);
        for (int32 Frame = 1; Frame <= Count; ++Frame)
        {
            const double T = double(Frame) / Fps;
            const double Sample = bPlanet ? double((Frame * 60) / Fps) / 60.0 : T;
            Want = Direction(Start + FMath::Min(FMath::Abs(Sweep), Sample * Rate) * FMath::Sign(Sweep));
            const FVector Next = Motion.Update(Want, FVector::UpVector, T);
            bForward &= FRotator::NormalizeAxis(Angle(Next) - Angle(Shown)) * FMath::Sign(Sweep) >= -1e-8;
            bBounded &= FVector::Dist(Next, Want) <= 2.0 * FMath::Sin(FMath::DegreesToRadians(0.1) / 2.0) + 1e-9;
            if (Rate > 0.2 && Want.Z > 0.0 && Next.Z > 0.0)
                bShadowBounded &= FVector::Dist(Want / Want.Z, Next / Next.Z) * 10.0 <= 0.1 + 1e-8;
            bFinite &= !Next.ContainsNaN();
            Moves += Next != Shown;
            Shown = Next;
        }
        for (int32 Hold = 1; Hold <= 5; ++Hold)
        {
            const FVector Next = Motion.Update(Want, FVector::UpVector, double(Count + Hold) / Fps);
            Moves += Next != Shown;
            Shown = Next;
        }
        const FString Case = FString::Printf(TEXT("%s %s %.2f/s at %d fps%s"), bPole ? TEXT("pole") : TEXT("horizon"),
            Sweep > 0 ? TEXT("rising") : TEXT("setting"), Rate, Fps, bPlanet ? TEXT(" / 60 Hz") : TEXT(""));
        TestTrue(Case + TEXT(" starts and stops exactly"), bExact && Shown == Want);
        TestTrue(Case + TEXT(" stays finite, in order and within 0.1 degrees"), bForward && bBounded && bFinite);
        if (Rate == 0.06) TestTrue(Case + TEXT(" keeps the slow cache cadence"), Moves <= FMath::CeilToInt(FMath::Abs(Sweep) / 0.1));
        if (Rate > 0.2) TestTrue(Case + TEXT(" holds less than 10 cm of a ten-metre shadow"), bShadowBounded);
    };
    for (const int32 Fps : {15, 60, 120, 240})
    for (const bool bPlanet : {false, true})
    {
        CheckPath(Fps, bPlanet, -18.0, 73.0, 1.2, false, 0.0);
        CheckPath(Fps, bPlanet, 55.0, -73.0, 0.3, false, 0.0);
        CheckPath(Fps, bPlanet, 0.065, -1.0, 0.3, false, 0.0);
        CheckPath(Fps, bPlanet, 0.031, 1.0, 1.2, false, 0.0);
        CheckPath(Fps, bPlanet, 3.018, 2.0, 0.06, false, 0.0);
        CheckPath(Fps, bPlanet, 0.0, 360.0, 5.4, true, 1.0);
        CheckPath(Fps, bPlanet, 0.0, -360.0, 1.2, true, 2.0);
    }

    for (const int32 Fps : {15, 60, 120, 240})
    for (const bool bPlanet : {false, true})
    for (const double Sign : {-1.0, 1.0})
    {
        FSCSunMotion Motion;
        const double Start = Sign > 0 ? 3.0 : 3.10;
        int32 Frame = 0;
        const int32 Stride = bPlanet ? FMath::Max(1, Fps / 60) : 1;
        auto Drive = [&](double Degrees, int32 Frames = 1) {
            const FVector Direction = FRotator(Degrees, 0, 0).Vector();
            const FVector Shown = Motion.Update(Direction, FVector::UpVector, double(Frame) / Fps);
            for (int32 I = 1; I < Frames; ++I)
                Motion.Update(Direction, FVector::UpVector, double(Frame + I) / Fps);
            Frame += Frames;
            return Shown;
        };
        Drive(Start, Stride);
        Drive(Start + Sign * 0.02, Stride);
        const FVector Fast = Drive(Start + Sign * 0.04, Stride);
        const double Stop = Start + Sign * 0.041;
        const FVector Slow = Drive(Stop);
        TestTrue(TEXT("slowing down cannot reverse the light"), (Slow.Rotation().Pitch - Fast.Rotation().Pitch) * Sign >= -1e-8);
        FVector Parked;
        for (int32 Hold = 0; Hold < 5; ++Hold) Parked = Drive(Stop);
        TestTrue(TEXT("a stopped clock shows its exact request"), Parked == FRotator(Stop, 0, 0).Vector());
        const double End = Stop + Sign * 0.02;
        TestTrue(TEXT("a resumed fast clock still refines"), Drive(End) == FRotator(End, 0, 0).Vector());
        for (int32 Hold = 0; Hold < 5; ++Hold) Drive(End);
        const double Resumed = End + Sign * 0.02;
        TestTrue(TEXT("pausing on an exact sample also preserves refinement"),
            Drive(Resumed) == FRotator(Resumed, 0, 0).Vector());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkySessionSettingsTest, "SCBridge.Sky.SessionSettings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkySessionSettingsTest::RunTest(const FString&)
{
    auto* Viewer = NewObject<USCViewerSubsystem>(NewObject<UGameInstance>());
    auto* Settings = USCViewerSettings::Get();
    const float Height = Settings->SunHeight;
    const float Heading = Settings->SunHeading;
    const FString Weather = Settings->OutdoorsWeather;
    const bool bLow = Settings->bLowCloudQuality;
    ON_SCOPE_EXIT {
        Settings->SunHeight = Height;
        Settings->SunHeading = Heading;
        Settings->OutdoorsWeather = Weather;
        Settings->bLowCloudQuality = bLow;
    };
    FConfigCacheIni Config(EConfigCacheType::Temporary);
    TGuardValue<FConfigCacheIni*> UseTestConfig(GConfig, &Config);
    const FString Filename = Settings->GetClass()->GetConfigName();
    Config.AddNewBranch(Filename);
    Config.DisableFileOperations();
    const FString Section = Settings->GetClass()->GetPathName();
    const float TemporaryHeight = Height < 0 ? 25.f : FSCOutdoors::NightHeight;
    const float TemporaryHeading = FRotator::ClampAxis(Heading + 90.f);
    const float SavedHeading = FRotator::ClampAxis(Heading + 180.f);
    const auto TemporaryWeather = Weather == TEXT("storm") ? ESCSkyWeather::Clear : ESCSkyWeather::Storm;
    Viewer->SetSun(TemporaryHeight, TemporaryHeading, false);
    Viewer->SetWeather(TemporaryWeather, !bLow, false);
    TestEqual(TEXT("the temporary heading is active"), Viewer->GetSunHeading(), TemporaryHeading);
    TestEqual(TEXT("the temporary quality is active"), Viewer->IsLowCloudQuality(), !bLow);
    Viewer->SetSun({}, SavedHeading, true);
    FString IniWeather;
    TestTrue(TEXT("saving the heading leaves temporary weather out of config"),
        Config.GetString(*Section, TEXT("OutdoorsWeather"), IniWeather, Filename) && IniWeather == Weather);
    Viewer->SetWeather(TemporaryWeather, {}, true);
    TestEqual(TEXT("a later save still sees the saved height"), Settings->SunHeight, Height);
    TestEqual(TEXT("the new heading is saved"), Settings->SunHeading, SavedHeading);
    TestEqual(TEXT("the new weather is saved"), Settings->OutdoorsWeather, FString(FSCOutdoors::WeatherId(TemporaryWeather)));
    TestEqual(TEXT("a later save still sees the saved quality"), Settings->bLowCloudQuality, bLow);
    float IniHeight = 0.f, IniHeading = 0.f;
    bool bIniLow = false;
    TestTrue(TEXT("saved height excludes the temporary sun"), Config.GetFloat(*Section, TEXT("SunHeight"), IniHeight, Filename) && IniHeight == Height);
    TestTrue(TEXT("the new heading reaches config"), Config.GetFloat(*Section, TEXT("SunHeading"), IniHeading, Filename) && IniHeading == SavedHeading);
    TestTrue(TEXT("saved quality excludes the temporary setting"), Config.GetBool(*Section, TEXT("bLowCloudQuality"), bIniLow, Filename) && bIniLow == bLow);
    TestEqual(TEXT("the temporary height is active"), Viewer->GetSunHeight(), TemporaryHeight);
    TestEqual(TEXT("the temporary quality survives the save"), Viewer->IsLowCloudQuality(), !bLow);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCOutdoorsTest, "SCBridge.Sky.Outdoors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCOutdoorsTest::RunTest(const FString&)
{
    FTestWorld Test;
    const int32 Before = Test.Count<AActor>();
    {
        FSCOutdoors Place;
        Place.Enter(*Test.World, -5);
        TestEqual(TEXT("one of each"), Test.Skies(), FIntVector(1, 1, 1));
        AActor* Ground = Place.GetGround();
        if (!TestNotNull(TEXT("ground"), Ground)) return false;
        FHitResult Hit;
        TestTrue(TEXT("the ground carries"), Test.World->LineTraceSingleByChannel(Hit, FVector(5000, 700, 300), FVector(5000, 700, -300), ECC_Pawn));
        TestEqual(TEXT("at the floor's height"), Hit.ImpactPoint.Z, -5.0, 0.01);
        Place.SetSun(30, 0);
        if (const ASkyAtmosphere* Air = Place.GetSky().GetAir(); TestNotNull(TEXT("air"), Air))
        {
            const double RadiusCm = double(Air->GetComponent()->BottomRadius) * 1e5;
            TestEqual(TEXT("the horizon is the ground's, 1.8 m above the bottom sphere"), Air->GetComponent()->GroundHorizonHeight, 0.0018f, 1e-6f);
            TestEqual(TEXT("the lowest square lies 1 m above the bottom sphere"), Air->GetActorLocation().Z, -RadiusCm - 185.0, 0.1);
        }
        auto* Exposure = Ground->FindComponentByClass<UPostProcessComponent>();
        if (!TestNotNull(TEXT("Outdoors owns the weather exposure"), Exposure)) return false;
        Place.SetWeather(ESCSkyWeather::Storm, false);
        Place.UpdateView(FVector::ZeroVector);
        TestTrue(TEXT("storm preserves darker tones"), Exposure->bEnabled && Exposure->Settings.AutoExposureBias < USCViewerSettings::Get()->ExposureBias);
        const auto Darker = [&] { return Exposure->bEnabled ? USCViewerSettings::Get()->ExposureBias - Exposure->Settings.AutoExposureBias : 0.f; };
        const float OnTheGround = Darker();
        Place.UpdateView(FVector(0, 0, 320000));
        TestTrue(TEXT("the bias fades through the cover"), Darker() > 0 && Darker() < OnTheGround);
        Place.UpdateView(FVector(0, 0, 700000));
        TestEqual(TEXT("above the layer the bias is gone"), Darker(), 0.f);
        Place.SetWeather(ESCSkyWeather::Clear, false);
        Place.UpdateView(FVector::ZeroVector);
        TestFalse(TEXT("clear uses the viewer's exposure"), Exposure->bEnabled);
    }
    TestEqual(TEXT("leaving takes all of it along"), Test.Count<AActor>(), Before);

    TestTrue(TEXT("our own builds go there"), FSCOutdoors::IsOpen(false, false));
    TestFalse(TEXT("a Shipping build does not"), FSCOutdoors::IsOpen(true, false));
    TestTrue(TEXT("unless the menu lists it"), FSCOutdoors::IsOpen(true, true));

    const FString Saved = FSCOutdoors::Id;
    TestEqual(TEXT("saved and not listed: the default place"), FSCOutdoors::Restorable(Saved, false), FString(USCViewerSettings::DefaultEnvironment));
    TestEqual(TEXT("saved and listed: itself"), FSCOutdoors::Restorable(Saved, true), Saved);
    TestEqual(TEXT("another place is not touched"), FSCOutdoors::Restorable(TEXT("none"), false), FString(TEXT("none")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkySunsetExposureTest, "SCBridge.Sky.SunsetExposure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkySunsetExposureTest::RunTest(const FString&)
{
    FTestWorld Level;
    FSCOutdoors Outdoors;
    Outdoors.Enter(*Level.World, 0.0);
    const auto* Volume = Outdoors.GetGround()->FindComponentByClass<UPostProcessComponent>();
    if (!TestNotNull(TEXT("Outdoors has an exposure volume"), Volume)) return false;
    float PreviousBias = USCViewerSettings::Get()->ExposureBias;
    for (const float Height : {8.f, 5.f, 2.f, -2.f})
    {
        Outdoors.SetSun(Height, 0.f);
        Outdoors.UpdateView(FVector::ZeroVector);
        TestTrue(TEXT("Outdoors reduces exposure as the sun drops"), Volume->bEnabled && Volume->Settings.AutoExposureBias < PreviousBias);
        PreviousBias = Volume->Settings.AutoExposureBias;
        if (Height > 0.f)
            TestTrue(TEXT("local exposure lifts the shaded side"), Volume->Settings.LocalExposureShadowContrastScale < 1.f);
    }
    Outdoors.SetSun(50, 0.f);
    Outdoors.UpdateView(FVector::ZeroVector);
    TestFalse(TEXT("clear noon uses the ordinary exposure"), Volume->bEnabled);
    Outdoors.Leave();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyFogSwitchTest, "SCBridge.Sky.FogSwitch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyFogSwitchTest::RunTest(const FString&)
{
    FTestWorld Level;
    auto* Host = Level.World->GetSubsystem<USCVolumetricFog>();
    auto* MapFog = Level.World->SpawnActor<AExponentialHeightFog>();
    auto* HiddenFog = Level.World->SpawnActor<AExponentialHeightFog>();
    HiddenFog->GetComponent()->SetVisibility(false);
    auto* Haze = NewObject<USCFogVolumeComponent>(MapFog);
    Host->RegisterVolume(*Haze);
    constexpr float DawnDensity = 1.05e-5f;
    Host->SetSky(FSCVolumetricFogSky{FVector::ZeroVector, DawnDensity, 0.38f, 0.72f, 10000.f});
    if (const auto* Fog = Host->GetSkyFog())
        TestEqual(TEXT("the first Outdoors frame uses the dawn density"), Fog->FogDensity, DawnDensity);
    else AddError(TEXT("the sky fog was not installed"));
    TestFalse(TEXT("authored map fog cannot take precedence over sky fog"), MapFog->GetComponent()->GetVisibleFlag());
    Host->SetSky({});
    TestTrue(TEXT("returning indoors restores visible map fog"), MapFog->GetComponent()->GetVisibleFlag());
    TestFalse(TEXT("map fog that started hidden stays hidden"), HiddenFog->GetComponent()->GetVisibleFlag());
    Host->UnregisterVolume(*Haze);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyRaysTest, "SCBridge.Sky.Rays", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyRaysTest::RunTest(const FString&)
{
    struct FTestCVar { const TCHAR* Name; float Baseline; float RayValue; };
    // Every baseline differs from the rays' value so a missing restore is caught.
    const FTestCVar Spec[] = {
        {TEXT("r.SkyAtmosphere.FastSkyLUT"), 1.f, 0.f},
        {TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.FastApplyOnOpaque"), 1.f, 0.f},
        {TEXT("r.SkyAtmosphere.SampleCountMin"), 4.f, 6.f},
        {TEXT("r.SkyAtmosphere.SampleCountMax"), 32.f, 20.f},
        {TEXT("r.SkyAtmosphere.DistanceToSampleCountMax"), 150.f, 20.f},
        {TEXT("r.VolumetricCloud.HighQualityAerialPerspective"), 0.f, 1.f},
        {TEXT("r.VolumetricFog.GridPixelSize"), 16.f, 8.f},
        {TEXT("r.VolumetricFog.GridSizeZ"), 128.f, 64.f},
        {TEXT("r.VolumetricFog.HistoryWeight"), 0.75f, 0.9f},
        {TEXT("r.VolumetricFog.DepthDistributionScale"), 16.f, 32.f},
    };
    IConsoleVariable* RaysCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Sky.Rays"));
    if (!TestNotNull(TEXT("cvar sc.Sky.Rays exists"), RaysCVar)) return false;

    TArray<IConsoleVariable*> CVars;
    TArray<float> OrigValues;
    TArray<uint32> OrigSetBy;
    auto Priority = [](const IConsoleVariable* C) { return uint32(C->GetFlags()) & uint32(ECVF_SetByMask); };
    for (const FTestCVar& S : Spec)
    {
        IConsoleVariable* C = IConsoleManager::Get().FindConsoleVariable(S.Name);
        if (!TestNotNull(*FString::Printf(TEXT("cvar %s exists"), S.Name), C)) return false;
        CVars.Add(C);
        OrigValues.Add(C->GetFloat());
        OrigSetBy.Add(Priority(C));
    }
    const int32 OrigRays = RaysCVar->GetInt();
    const uint32 OrigRaysSetBy = Priority(RaysCVar);

    // Put back every cvar changed by the test even on early return.
    struct FCVarGuard
    {
        TArray<IConsoleVariable*>& Vars;
        TArray<float>& Values;
        TArray<uint32>& SetBy;
        IConsoleVariable* Rays;
        int32 RaysVal;
        uint32 RaysSetBy;
        ~FCVarGuard()
        {
            if (RaysSetBy == uint32(ECVF_SetByConsole)) Rays->Set(RaysVal, ECVF_SetByConsole);
            else Rays->Unset(ECVF_SetByConsole);
            for (int32 I = 0; I < Vars.Num(); ++I)
            {
                if (SetBy[I] == uint32(ECVF_SetByCode)) Vars[I]->Set(Values[I], ECVF_SetByCode);
                else Vars[I]->Unset(ECVF_SetByCode);
            }
        }
    } Guard{CVars, OrigValues, OrigSetBy, RaysCVar, OrigRays, OrigRaysSetBy};
    RaysCVar->Set(1, ECVF_SetByConsole);

    for (int32 I = 0; I < CVars.Num(); ++I)
    {
        CVars[I]->Set(Spec[I].Baseline, ECVF_SetByCode);
        if (!TestNearlyEqual(*FString::Printf(TEXT("baseline applies to %s"), Spec[I].Name), CVars[I]->GetFloat(), Spec[I].Baseline, 1e-4f))
            return false;
    }

    auto CheckCVarsRestored = [&](const TCHAR* Context) {
        for (int32 I = 0; I < CVars.Num(); ++I)
        {
            TestNearlyEqual(*FString::Printf(TEXT("%s restores %s"), Context, Spec[I].Name), CVars[I]->GetFloat(), Spec[I].Baseline, 1e-4f);
            TestEqual(*FString::Printf(TEXT("%s restores priority of %s"), Context, Spec[I].Name), Priority(CVars[I]), uint32(ECVF_SetByCode));
        }
    };
    auto CheckAllRayCVarsActive = [&](const TCHAR* Context) {
        for (int32 I = 0; I < CVars.Num(); ++I)
            TestNearlyEqual(*FString::Printf(TEXT("%s sets %s"), Context, Spec[I].Name), CVars[I]->GetFloat(), Spec[I].RayValue, 1e-4f);
    };

    // Use a level's own sun and air with non-ray starting values so every missing restore is seen.
    FTestWorld Level;
    ADirectionalLight* SunActor = Level.World->SpawnActor<ADirectionalLight>();
    Level.World->SpawnActor<ASkyLight>();
    ASkyAtmosphere* AirActor = Level.World->SpawnActor<ASkyAtmosphere>();
    auto* Light = CastChecked<UDirectionalLightComponent>(SunActor->GetLightComponent());
    USkyAtmosphereComponent* Air = AirActor->GetComponent();
    Light->SetMobility(EComponentMobility::Movable);
    Light->CloudShadowOnAtmosphereStrength = 0.85f;
    Light->SetVolumetricScatteringIntensity(1.5f);
    Light->SetEnableLightShaftBloom(false);
    Light->SetBloomScale(0.2f);
    Light->SetBloomThreshold(0.f);
    Light->SetBloomMaxBrightness(100.f);
    Light->SetBloomTint(FColor::White);
    Air->SetMieScatteringScale(0.003f);
    Air->SetMieAnisotropy(0.75f);
    const float OldCloudAtm = Light->CloudShadowOnAtmosphereStrength;
    const float OldVSI = Light->VolumetricScatteringIntensity;
    const bool bOldBloom = bool(Light->bEnableLightShaftBloom);
    const float OldBloomScale = Light->BloomScale;
    const float OldBloomThreshold = Light->BloomThreshold;
    const float OldBloomMax = Light->BloomMaxBrightness;
    const FColor OldBloomTint = Light->BloomTint;
    const float OldMie = Air->MieScatteringScale;
    const float OldAniso = Air->MieAnisotropy;

    auto CheckLightAndAirRestored = [&](const TCHAR* Context) {
        TestNearlyEqual(*FString::Printf(TEXT("%s restores CloudShadowOnAtmosphereStrength"), Context), Light->CloudShadowOnAtmosphereStrength, OldCloudAtm, 1e-6f);
        TestNearlyEqual(*FString::Printf(TEXT("%s restores VolumetricScatteringIntensity"), Context), Light->VolumetricScatteringIntensity, OldVSI, 1e-6f);
        TestEqual(*FString::Printf(TEXT("%s restores bEnableLightShaftBloom"), Context), bool(Light->bEnableLightShaftBloom), bOldBloom);
        TestNearlyEqual(*FString::Printf(TEXT("%s restores BloomScale"), Context), Light->BloomScale, OldBloomScale, 1e-6f);
        TestNearlyEqual(*FString::Printf(TEXT("%s restores BloomThreshold"), Context), Light->BloomThreshold, OldBloomThreshold, 1e-6f);
        TestNearlyEqual(*FString::Printf(TEXT("%s restores BloomMaxBrightness"), Context), Light->BloomMaxBrightness, OldBloomMax, 1e-6f);
        TestEqual(*FString::Printf(TEXT("%s restores BloomTint"), Context), Light->BloomTint, OldBloomTint);
        TestNearlyEqual(*FString::Printf(TEXT("%s restores MieScatteringScale"), Context), Air->MieScatteringScale, OldMie, 1e-6f);
        TestNearlyEqual(*FString::Printf(TEXT("%s restores MieAnisotropy"), Context), Air->MieAnisotropy, OldAniso, 1e-6f);
    };

    FSCSky Sky;
    Sky.Install(*Level.World);
    FSCSkyState State;

    // 1. Clear noon: nothing active.
    State.ToSun = FSCOutdoors::ToSun(FSCOutdoors::NoonHeight, 0);
    State.Clouds.Weather = ESCSkyWeather::Clear;
    Sky.Apply(State);
    TestNull(TEXT("clear noon spawns no fog"), Sky.GetFog());
    TestEqual(TEXT("clear noon spawns no fog actor"), Level.Count<AExponentialHeightFog>(), 0);
    CheckLightAndAirRestored(TEXT("clear noon"));
    CheckCVarsRestored(TEXT("clear noon"));

    // 2. Broken cloud at 12 deg sun: per-pixel air + volumetric ground mist + subtle bloom.
    State.ToSun = FSCOutdoors::ToSun(12.f, 0);
    State.Clouds.Weather = ESCSkyWeather::Broken;
    State.Clouds.bLow = false;
    Sky.Apply(State);
    CheckAllRayCVarsActive(TEXT("broken default"));
    TestNearlyEqual(TEXT("broken enables cloud shadow on atmosphere"), Light->CloudShadowOnAtmosphereStrength, 1.f, 1e-4f);
    TestFalse(TEXT("broken avoids expensive opaque shadow on atmosphere"), bool(Light->bCastShadowsOnAtmosphere));
    const float BrokenMie = Air->MieScatteringScale;
    TestTrue(TEXT("broken boosts Mie haze"), BrokenMie > OldMie * 4.f);
    TestTrue(TEXT("broken raises Mie anisotropy"), Air->MieAnisotropy > OldAniso);
    UExponentialHeightFogComponent* Fog = Sky.GetFog();
    if (!TestNotNull(TEXT("broken low sun installs ground fog"), Fog)) return false;
    TestTrue(TEXT("ground fog enables volumetric fog"), Fog->bEnableVolumetricFog);
    TestTrue(TEXT("ground fog suppresses analytical veil"), Fog->FogMaxOpacity <= 0.001f && Fog->FogCutoffDistance <= 10.f);
    TestFalse(TEXT("ground fog stays out of real-time sky capture"), bool(Fog->bVisibleInRealTimeSkyCaptures));
    const float BrokenFogDensity = Fog->FogDensity;
    const float BrokenVSI = Light->VolumetricScatteringIntensity;
    TestTrue(TEXT("broken boosts sun volumetric scattering"), BrokenVSI > OldVSI);
    TestTrue(TEXT("broken enables subtle bloom"), bool(Light->bEnableLightShaftBloom) && Light->BloomScale > 0.f && Light->BloomScale < 0.1f);

    // 2b. Toggling sc.Sky.Rays takes effect at once in both directions without another Apply call, across multiple skies.
    {
        FTestWorld Other;
        FSCSky Second;
        Second.Install(*Other.World);
        Second.Apply(State);
        {
            FTestWorld Transient;
            FSCSky Gone;
            Gone.Install(*Transient.World);
            Gone.Apply(State);
        }
        RaysCVar->Set(0, ECVF_SetByConsole);
        TestNull(TEXT("sc.Sky.Rays 0 removes fog at once"), Sky.GetFog());
        TestEqual(TEXT("sc.Sky.Rays 0 removes fog actor at once"), Level.Count<AExponentialHeightFog>(), 0);
        TestNull(TEXT("sc.Sky.Rays 0 removes second world's fog at once"), Second.GetFog());
        CheckLightAndAirRestored(TEXT("sc.Sky.Rays 0"));
        CheckCVarsRestored(TEXT("sc.Sky.Rays 0"));

        RaysCVar->Set(1, ECVF_SetByConsole);
        TestNotNull(TEXT("sc.Sky.Rays 1 restores fog at once"), Sky.GetFog());
        TestNotNull(TEXT("sc.Sky.Rays 1 restores second world's fog at once"), Second.GetFog());
        CheckAllRayCVarsActive(TEXT("sc.Sky.Rays 1"));
        TestNearlyEqual(TEXT("sc.Sky.Rays 1 restores Mie"), Air->MieScatteringScale, BrokenMie, 1e-5f);
        TestTrue(TEXT("sc.Sky.Rays 1 restores bloom"), bool(Light->bEnableLightShaftBloom));
        TestNearlyEqual(TEXT("sc.Sky.Rays 1 restores cloud shadow on air"), Light->CloudShadowOnAtmosphereStrength, 1.f, 1e-4f);

        // Also check 0 -> 1 starting from a state applied while sc.Sky.Rays was 0.
        RaysCVar->Set(0, ECVF_SetByConsole);
        Sky.Apply(State);
        Second.Apply(State);
        RaysCVar->Set(1, ECVF_SetByConsole);
        TestNotNull(TEXT("sc.Sky.Rays 0-applied to 1 restores fog at once"), Sky.GetFog());
        CheckAllRayCVarsActive(TEXT("sc.Sky.Rays 0-applied to 1"));
    }

    // 3. High sun under broken cloud: air haze weakens and near-ship ground fog / bloom fade off.
    State.ToSun = FSCOutdoors::ToSun(50.f, 0);
    Sky.Apply(State);
    TestTrue(TEXT("high sun reduces Mie haze"), Air->MieScatteringScale < BrokenMie && Air->MieScatteringScale > OldMie);
    TestNull(TEXT("high sun drops ground fog"), Sky.GetFog());
    TestFalse(TEXT("high sun drops light shaft bloom"), bool(Light->bEnableLightShaftBloom));

    // 4. Closed deck at 14 deg sun: strong air haze for holes in the deck.
    State.ToSun = FSCOutdoors::ToSun(14.f, 90.f);
    State.Clouds.Weather = ESCSkyWeather::Deck;
    Sky.Apply(State);
    TestEqual(TEXT("deck default uses per-pixel sky"), CVars[0]->GetInt(), 0);
    TestTrue(TEXT("deck haze is at least broken's"), Air->MieScatteringScale >= BrokenMie);
    TestNotNull(TEXT("deck low sun keeps ground fog"), Sky.GetFog());

    // 5. Storm at 12 deg sun: keeps LUT sky and cloud shadow on air (no unshadowed orb), gentler mist, no bloom.
    State.ToSun = FSCOutdoors::ToSun(12.f, 0);
    State.Clouds.Weather = ESCSkyWeather::Storm;
    Sky.Apply(State);
    TestNearlyEqual(TEXT("storm keeps FastSkyLUT"), CVars[0]->GetFloat(), Spec[0].Baseline, 1e-4f);
    TestNearlyEqual(TEXT("storm keeps cloud shadow on atmosphere"), Light->CloudShadowOnAtmosphereStrength, 1.f, 1e-4f);
    TestTrue(TEXT("storm uses less Mie haze than broken"), Air->MieScatteringScale < BrokenMie);
    TestFalse(TEXT("storm disables light shaft bloom"), bool(Light->bEnableLightShaftBloom));
    if (TestNotNull(TEXT("storm keeps damp ground mist"), Sky.GetFog()))
        TestTrue(TEXT("storm mist is thinner than broken"), Sky.GetFog()->FogDensity < BrokenFogDensity && Light->VolumetricScatteringIntensity < BrokenVSI);

    // 6. Clear at low sun (10 deg), then clear noon: near-ship rays active and then fully restored.
    State.ToSun = FSCOutdoors::ToSun(10.f, 0);
    State.Clouds.Weather = ESCSkyWeather::Clear;
    Sky.Apply(State);
    TestNearlyEqual(TEXT("clear low sun keeps FastSkyLUT"), CVars[0]->GetFloat(), Spec[0].Baseline, 1e-4f);
    TestNotNull(TEXT("clear low sun enables near-ship volumetric fog"), Sky.GetFog());
    TestTrue(TEXT("clear low sun enables subtle bloom"), bool(Light->bEnableLightShaftBloom));
    State.ToSun = FSCOutdoors::ToSun(FSCOutdoors::NoonHeight, 0);
    Sky.Apply(State);
    TestNull(TEXT("active to clear noon removes fog"), Sky.GetFog());
    CheckLightAndAirRestored(TEXT("active to clear noon"));
    CheckCVarsRestored(TEXT("active to clear noon"));

    // 6b. Ray transitions follow the requested elevation.
    State.ToSun = FSCOutdoors::ToSun(41.95f, 0);
    Sky.Apply(State);
    TestNearlyEqual(TEXT("clear 41.95 deg keeps ray settings active"), Light->CloudShadowOnAtmosphereStrength, 0.f, 1e-4f);
    State.ToSun = FSCOutdoors::ToSun(42.f, 0);
    Sky.Apply(State);
    TestNull(TEXT("clear 42 deg removes fog"), Sky.GetFog());
    CheckLightAndAirRestored(TEXT("clear 41.95 to 42 deg"));
    CheckCVarsRestored(TEXT("clear 41.95 to 42 deg"));

    // 7. Low quality on broken cloud: no per-pixel sky tracing, no Mie boost over coarse LUT, no volumetric fog; keeps bloom and cloud shadow on air.
    State.ToSun = FSCOutdoors::ToSun(12.f, 0);
    State.Clouds.Weather = ESCSkyWeather::Broken;
    State.Clouds.bLow = true;
    Sky.Apply(State);
    TestNull(TEXT("low quality spawns no fog"), Sky.GetFog());
    TestEqual(TEXT("low quality leaves no fog actor"), Level.Count<AExponentialHeightFog>(), 0);
    CheckCVarsRestored(TEXT("low quality"));
    TestNearlyEqual(TEXT("low quality keeps base Mie haze"), Air->MieScatteringScale, OldMie, 1e-6f);
    TestNearlyEqual(TEXT("low quality keeps cloud shadow on air"), Light->CloudShadowOnAtmosphereStrength, 1.f, 1e-4f);
    TestTrue(TEXT("low quality keeps subtle bloom"), bool(Light->bEnableLightShaftBloom));

    // 8. Rays are on just above the horizon and gone at sunset.
    State.Clouds.bLow = false;
    State.ToSun = FSCOutdoors::ToSun(0.09f, 0);
    Sky.Apply(State);
    CheckAllRayCVarsActive(TEXT("broken 0.09 deg"));
    TestNotNull(TEXT("broken 0.09 deg keeps ground fog"), Sky.GetFog());
    TestTrue(TEXT("broken 0.09 deg keeps bloom"), bool(Light->bEnableLightShaftBloom));
    State.ToSun = FSCOutdoors::ToSun(0.f, 0);
    Sky.Apply(State);
    TestNull(TEXT("sunset 0.09 to 0 deg removes fog"), Sky.GetFog());
    TestEqual(TEXT("sunset 0.09 to 0 deg removes fog actor"), Level.Count<AExponentialHeightFog>(), 0);
    CheckLightAndAirRestored(TEXT("sunset 0.09 to 0 deg"));
    CheckCVarsRestored(TEXT("sunset 0.09 to 0 deg"));

    // 9. Two worlds holding rays; leaving puts back every cvar and every actor property.
    State.ToSun = FSCOutdoors::ToSun(12.f, 0);
    State.Clouds.Weather = ESCSkyWeather::Broken;
    State.Clouds.bLow = false;
    Sky.Apply(State);
    {
        FTestWorld Other;
        FSCSky Second;
        Second.Install(*Other.World);
        Second.Apply(State);
        Sky.Remove();
        TestEqual(TEXT("other world keeps per-pixel sky active"), CVars[0]->GetInt(), 0);
        TestEqual(TEXT("other world keeps fog grid active"), CVars[6]->GetInt(), 8);
        Second.Remove();
    }
    CheckCVarsRestored(TEXT("leaving"));
    TestEqual(TEXT("leaving removes fog actors"), Level.Count<AExponentialHeightFog>(), 0);
    CheckLightAndAirRestored(TEXT("leaving"));

    Sky.Install(*Level.World);
    Sky.Apply(State);
    Air->SetMieScatteringScale(0.006f);
    Light->SetBloomScale(0.3f);
    Sky.Apply(State);
    Light->SetVolumetricScatteringIntensity(1.75f);
    Sky.Remove();
    TestEqual(TEXT("a new Mie baseline survives another ray update"), Air->MieScatteringScale, 0.006f);
    TestEqual(TEXT("a new bloom baseline survives another ray update"), Light->BloomScale, 0.3f);
    TestEqual(TEXT("removing rays preserves new light scattering"), Light->VolumetricScatteringIntensity, 1.75f);

    return true;
}

#endif
