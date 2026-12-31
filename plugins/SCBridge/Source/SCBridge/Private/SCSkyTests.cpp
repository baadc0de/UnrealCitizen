// SCBridge.Sky: FSCSky takes over the sun, the sky light and the air of a world or makes them; FSCOutdoors leaves nothing behind.
#include "SCSky.h"
#include "SCLightAreas.h"
#include "SCOutdoors.h"
#include "SCVehicle.h"
#include "SCViewerSettings.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Materials/MaterialInstanceDynamic.h"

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
        TestFalse(TEXT("it turns"), Sun->GetActorRotation().Equals(Before, 1));
        Sky.Remove();
        TestEqual(TEXT("a level keeps its own"), Level.Skies(), One);
        TestTrue(TEXT("as they were"), Sun->GetActorRotation().Equals(Before, 1e-3) && !SkyLight->GetLightComponent()->bRealTimeCapture);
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
    auto Count = [&] { return Level.Clouds(); };
    TestEqual(TEXT("clear installs no renderable cloud"), Count(), 0);
    State.Clouds.Weather = ESCSkyWeather::Broken;
    State.Clouds.WindKm = FVector2D(1, 2);
    Sky.Apply(State);
    TestEqual(TEXT("cloudy weather installs one layer"), Count(), 1);
    TestTrue(TEXT("clouds shadow the sun"), Light->bCastCloudShadows);
    auto* Cloud = Sky.GetCloud();
    if (!TestTrue(TEXT("the configured layer is registered"), Cloud && Cloud->IsRegistered())) return false;
    auto* Material = Cloud ? Cast<UMaterialInstanceDynamic>(Cloud->GetMaterial()) : nullptr;
    if (!TestNotNull(TEXT("layer has a weather material"), Material)) return false;
    UTexture* Coverage = Material->K2_GetTextureParameterValue(TEXT("Coverage"));
    TestNotNull(TEXT("the material gets coverage"), Coverage);
    TestEqual(TEXT("the material gets wind"), Material->K2_GetVectorParameterValue(TEXT("WindKm")), FLinearColor(1, 2, 0, 0));
    State.Clouds.Seed = 7;
    Sky.Apply(State);
    TestTrue(TEXT("the seed changes the coverage input"), Coverage != Material->K2_GetTextureParameterValue(TEXT("Coverage")));
    Coverage = Material->K2_GetTextureParameterValue(TEXT("Coverage"));
    const float BrokenSkyBounce = Material->K2_GetScalarParameterValue(TEXT("SkyBounce"));
    State.Clouds.Weather = ESCSkyWeather::Storm;
    Sky.Apply(State);
    TestTrue(TEXT("weather replaces coverage on the same layer"), Count() == 1 &&
        Coverage != Material->K2_GetTextureParameterValue(TEXT("Coverage")));
    TestTrue(TEXT("storm admits less sky light than broken cloud"), Material->K2_GetScalarParameterValue(TEXT("SkyBounce")) < BrokenSkyBounce);
    State.Clouds.Weather = ESCSkyWeather::Clear;
    Sky.Apply(State);
    TestEqual(TEXT("clear tears the renderable layer down"), Count(), 0);
    TestEqual(TEXT("clear restores the sun's cloud shadow setting"), bool(Light->bCastCloudShadows), bOldCloudShadows);
    TestEqual(TEXT("clear restores the sun's cloud scattering scale"), Light->CloudScatteredLuminanceScale, OldScatteredScale);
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
    const FVector From = FSCOutdoors::ToSun(30, 0);
    TestTrue(TEXT("less than a step: the sun stays"), FSCSky::Step(From, FSCOutdoors::ToSun(30.09f, 0)) == From);
    TestTrue(TEXT("a step: it goes there"), FSCSky::Step(From, FSCOutdoors::ToSun(30.11f, 0)) == FSCOutdoors::ToSun(30.11f, 0));
    // Drawn a hundred times over one degree: ten places, not a hundred.
    FVector Shown = From;
    int32 Moves = 0;
    for (int32 I = 1; I <= 100; ++I)
    {
        const FVector Next = FSCSky::Step(Shown, FSCOutdoors::ToSun(30 + I * 0.01f, 0));
        Moves += Next != Shown;
        Shown = Next;
    }
    TestTrue(TEXT("one degree is ten steps"), Moves >= 9 && Moves <= 10);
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
        auto* Exposure = Ground->FindComponentByClass<UPostProcessComponent>();
        if (!TestNotNull(TEXT("Outdoors owns the weather exposure"), Exposure)) return false;
        Place.SetWeather(ESCSkyWeather::Storm, false);
        Place.UpdateView(FVector::ZeroVector);
        TestTrue(TEXT("storm preserves darker tones"), Exposure->bEnabled && Exposure->Settings.AutoExposureBias < USCViewerSettings::Get()->ExposureBias);
        const float GroundWeight = Exposure->BlendWeight;
        Place.UpdateView(FVector(0, 0, 320000));
        TestTrue(TEXT("the bias fades through the cover"), Exposure->BlendWeight > 0 && Exposure->BlendWeight < GroundWeight);
        Place.UpdateView(FVector(0, 0, 700000));
        TestEqual(TEXT("above the layer the bias is gone"), Exposure->BlendWeight, 0.f);
        Place.SetWeather(ESCSkyWeather::Clear, false);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyRaysTest, "SCBridge.Sky.Rays", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSkyRaysTest::RunTest(const FString&)
{
    const TCHAR* CVarNames[] = {
        TEXT("r.SkyAtmosphere.FastSkyLUT"),
        TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.FastApplyOnOpaque"),
        TEXT("r.SkyAtmosphere.SampleCountMin"),
        TEXT("r.SkyAtmosphere.SampleCountMax"),
        TEXT("r.SkyAtmosphere.DistanceToSampleCountMax"),
        TEXT("r.VolumetricCloud.HighQualityAerialPerspective"),
        TEXT("r.VolumetricFog.GridPixelSize"),
        TEXT("r.VolumetricFog.GridSizeZ"),
        TEXT("r.VolumetricFog.HistoryWeight"),
        TEXT("r.VolumetricFog.DepthDistributionScale"),
    };
    TArray<IConsoleVariable*> CVars;
    TArray<float> SavedValues;
    TArray<uint32> SavedSetBy;
    auto Priority = [](const IConsoleVariable* C) { return uint32(C->GetFlags()) & uint32(ECVF_SetByMask); };
    for (const TCHAR* Name : CVarNames)
    {
        IConsoleVariable* C = IConsoleManager::Get().FindConsoleVariable(Name);
        if (!TestNotNull(*FString::Printf(TEXT("cvar %s exists"), Name), C)) return false;
        CVars.Add(C);
        SavedValues.Add(C->GetFloat());
        SavedSetBy.Add(Priority(C));
    }
    auto CheckCVarsRestored = [&](const TCHAR* Context) {
        for (int32 I = 0; I < CVars.Num(); ++I)
        {
            TestNearlyEqual(*FString::Printf(TEXT("%s restores %s"), Context, CVarNames[I]), CVars[I]->GetFloat(), SavedValues[I], 1e-4f);
            TestEqual(*FString::Printf(TEXT("%s restores priority of %s"), Context, CVarNames[I]), Priority(CVars[I]), SavedSetBy[I]);
        }
    };

    // Use a level's own sun and air so we verify every property is restored on Clear noon and on leaving.
    FTestWorld Level;
    ADirectionalLight* SunActor = Level.World->SpawnActor<ADirectionalLight>();
    Level.World->SpawnActor<ASkyLight>();
    ASkyAtmosphere* AirActor = Level.World->SpawnActor<ASkyAtmosphere>();
    auto* Light = CastChecked<UDirectionalLightComponent>(SunActor->GetLightComponent());
    USkyAtmosphereComponent* Air = AirActor->GetComponent();
    Light->SetMobility(EComponentMobility::Movable);
    Light->SetVolumetricScatteringIntensity(1.5f);
    Air->SetMieScatteringScale(0.005f);
    Air->SetMieAnisotropy(0.78f);
    const float OldCloudAtm = Light->CloudShadowOnAtmosphereStrength;
    const float OldVSI = Light->VolumetricScatteringIntensity;
    const bool bOldBloom = bool(Light->bEnableLightShaftBloom);
    const float OldBloomScale = Light->BloomScale;
    const float OldBloomThreshold = Light->BloomThreshold;
    const float OldBloomMax = Light->BloomMaxBrightness;
    const FColor OldBloomTint = Light->BloomTint;
    const float OldMie = Air->MieScatteringScale;
    const float OldAniso = Air->MieAnisotropy;

    FSCSky Sky;
    Sky.Install(*Level.World);
    FSCSkyState State;

    // 1. Clear noon: nothing active.
    State.ToSun = FSCOutdoors::ToSun(FSCOutdoors::NoonHeight, 0);
    State.Clouds.Weather = ESCSkyWeather::Clear;
    Sky.Apply(State);
    TestNull(TEXT("clear noon spawns no fog"), Sky.GetFog());
    TestEqual(TEXT("clear noon spawns no fog actor"), Level.Count<AExponentialHeightFog>(), 0);
    TestNearlyEqual(TEXT("clear noon keeps Mie"), Air->MieScatteringScale, OldMie, 1e-6f);
    TestNearlyEqual(TEXT("clear noon keeps anisotropy"), Air->MieAnisotropy, OldAniso, 1e-6f);
    TestFalse(TEXT("clear noon enables no light shaft bloom"), bool(Light->bEnableLightShaftBloom));
    TestNearlyEqual(TEXT("clear noon keeps volumetric scattering"), Light->VolumetricScatteringIntensity, OldVSI, 1e-6f);
    CheckCVarsRestored(TEXT("clear noon"));

    // 2. Broken cloud at 12 deg sun: per-pixel air + volumetric ground mist + subtle bloom.
    State.ToSun = FSCOutdoors::ToSun(12.f, 0);
    State.Clouds.Weather = ESCSkyWeather::Broken;
    State.Clouds.bLow = false;
    Sky.Apply(State);
    TestEqual(TEXT("broken default disables FastSkyLUT"), CVars[0]->GetInt(), 0);
    TestEqual(TEXT("broken default disables FastApplyOnOpaque"), CVars[1]->GetInt(), 0);
    TestEqual(TEXT("broken default enables HighQualityAerialPerspective"), CVars[5]->GetInt(), 1);
    TestEqual(TEXT("broken default sets volumetric fog grid"), CVars[6]->GetInt(), 8);
    TestEqual(TEXT("broken default sets volumetric fog slices"), CVars[7]->GetInt(), 64);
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
    TestNearlyEqual(TEXT("storm keeps FastSkyLUT"), CVars[0]->GetFloat(), SavedValues[0], 1e-4f);
    TestNearlyEqual(TEXT("storm keeps cloud shadow on atmosphere"), Light->CloudShadowOnAtmosphereStrength, 1.f, 1e-4f);
    TestTrue(TEXT("storm uses less Mie haze than broken"), Air->MieScatteringScale < BrokenMie);
    TestFalse(TEXT("storm disables light shaft bloom"), bool(Light->bEnableLightShaftBloom));
    if (TestNotNull(TEXT("storm keeps damp ground mist"), Sky.GetFog()))
        TestTrue(TEXT("storm mist is thinner than broken"), Sky.GetFog()->FogDensity < BrokenFogDensity && Light->VolumetricScatteringIntensity < BrokenVSI);

    // 6. Clear at low sun (10 deg): near-ship rays without per-pixel sky tracing.
    State.ToSun = FSCOutdoors::ToSun(10.f, 0);
    State.Clouds.Weather = ESCSkyWeather::Clear;
    Sky.Apply(State);
    TestNearlyEqual(TEXT("clear low sun keeps FastSkyLUT"), CVars[0]->GetFloat(), SavedValues[0], 1e-4f);
    TestNotNull(TEXT("clear low sun enables near-ship volumetric fog"), Sky.GetFog());
    TestTrue(TEXT("clear low sun enables subtle bloom"), bool(Light->bEnableLightShaftBloom));

    // 7. Low quality on broken cloud: no per-pixel sky tracing, no Mie boost over coarse LUT, no volumetric fog, subtle bloom only.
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

    // 8. Sunset (0 deg): gone when the sun goes.
    State.Clouds.bLow = false;
    Sky.Apply(State);
    State.ToSun = FSCOutdoors::ToSun(0.f, 0);
    Sky.Apply(State);
    TestNull(TEXT("sunset removes fog"), Sky.GetFog());
    TestFalse(TEXT("sunset disables bloom"), bool(Light->bEnableLightShaftBloom));
    TestNearlyEqual(TEXT("sunset restores Mie"), Air->MieScatteringScale, OldMie, 1e-6f);
    CheckCVarsRestored(TEXT("sunset"));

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
    TestNearlyEqual(TEXT("leaving restores CloudShadowOnAtmosphereStrength"), Light->CloudShadowOnAtmosphereStrength, OldCloudAtm, 1e-6f);
    TestNearlyEqual(TEXT("leaving restores VolumetricScatteringIntensity"), Light->VolumetricScatteringIntensity, OldVSI, 1e-6f);
    TestEqual(TEXT("leaving restores bEnableLightShaftBloom"), bool(Light->bEnableLightShaftBloom), bOldBloom);
    TestNearlyEqual(TEXT("leaving restores BloomScale"), Light->BloomScale, OldBloomScale, 1e-6f);
    TestNearlyEqual(TEXT("leaving restores BloomThreshold"), Light->BloomThreshold, OldBloomThreshold, 1e-6f);
    TestNearlyEqual(TEXT("leaving restores BloomMaxBrightness"), Light->BloomMaxBrightness, OldBloomMax, 1e-6f);
    TestEqual(TEXT("leaving restores BloomTint"), Light->BloomTint, OldBloomTint);
    TestNearlyEqual(TEXT("leaving restores MieScatteringScale"), Air->MieScatteringScale, OldMie, 1e-6f);
    TestNearlyEqual(TEXT("leaving restores MieAnisotropy"), Air->MieAnisotropy, OldAniso, 1e-6f);

    return true;
}

#endif
