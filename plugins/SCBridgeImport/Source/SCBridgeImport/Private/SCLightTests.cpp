// Regression fixtures for instance-local shadow budgets, authored default light states, the game's light model and the
// player's torch (the game's personal light).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCLightImporter.h"
#include "SCVolumetricFog.h"
#include "SCViewerSettings.h"
#include "SCVehicle.h"
#include "Engine/World.h"
#include "Components/LightComponent.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "SCLightAreas.h"
#include "SCStarEngine.h"
#include "Algo/AllOf.h"
#include "LightDefinitions.h"
#include "LightSceneProxy.h"
#include "Lights/SpotLightSceneProxy.h"
#include "Misc/ScopeExit.h"
#include "SceneManagement.h"
#include "SpotLightSceneProxyDesc.h"
#include "SCViewerEngineObjectVersion.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Misc/Parse.h"
#include "SCPlayerKit.h"
#include "SCFirstPersonCharacter.h"
#include "Engine/Texture2D.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// The tests check the game's authored rules (shadows, WP-L1 room confinement); the look settings (D15) are pinned meanwhile.
struct FAuthoredShadowRule
{
    bool bSaved = USCViewerSettings::Get()->bShadowAllLights, bSavedConfine = USCViewerSettings::Get()->bConfineLightsToRooms;
    FAuthoredShadowRule() { USCViewerSettings::Get()->bShadowAllLights = false; USCViewerSettings::Get()->bConfineLightsToRooms = true; }
    ~FAuthoredShadowRule() { USCViewerSettings::Get()->bShadowAllLights = bSaved; USCViewerSettings::Get()->bConfineLightsToRooms = bSavedConfine; }
};
// A proxy starts without a transform; the scene that takes it in sets one through a protected function. A proxy no scene
// has taken in gets it here (its shader parameters read the light's rotation). Never instantiated: it names the function.
struct FProxyTransform : FLightSceneProxy
{
    static void Set(FLightSceneProxy& Proxy, const FMatrix& LightToWorld, const FVector& Position)
    {
        (Proxy.*(&FProxyTransform::SetTransform))(LightToWorld, FVector4(Position, 1.0));
    }
    using FLightSceneProxy::SetTransform;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightDefaults, "SCBridge.Lights.DefaultsAndShadowBudget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightDefaults::RunTest(const FString&)
{
    const FAuthoredShadowRule AuthoredShadows;
    auto* MegaLights = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.EnableForProject"));
    const int32 Previous = MegaLights->GetInt();
    MegaLights->Set(0, ECVF_SetByCode);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    const auto Helper = [](const FString&) -> USceneComponent* { return nullptr; };
    FSCSceneInstance Instance;
    for (int32 Radius = 1; Radius <= 4; ++Radius)
        Instance.LightJson.Add(FString::Printf(
            TEXT(
                R"({"name":"Radius%d","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":%d,"intensity_candela_proxy":25})"),
            Radius, Radius));
    Instance.LightJson.Add(TEXT(R"({"name":"Ambient","semantic_light_kind":"ambient_proxy","radius_m":100})"));
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    TestEqual(TEXT("four local components"), Vehicle->Lights.Num(), 4);
    for (int32 I = 0; I < 4; ++I)
        TestEqual(TEXT("upper quartile selects only radius four"), bool(Vehicle->Lights[I]->CastShadows), I == 3);
    FSCSceneInstance Other;
    Other.LightJson.Add(TEXT(
        R"({"name":"OtherInstance","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":0.5,"intensity_candela_proxy":25})"));
    FSCLightImporter::Build(Source, Other, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    TestTrue(TEXT("threshold is per instance, not per ship"), Vehicle->Lights.Last()->CastShadows);
    FSCSceneInstance States;
    for (
        const TCHAR* State :
        {TEXT(R"("active_state":"offState","states":{"offState":{"intensity_candela_proxy":99}})"),
         TEXT(
             R"("active_state":"auxiliaryState","states":{"defaultState":{"intensity_candela_proxy":0},"auxiliaryState":{"intensity_candela_proxy":25}})"),
         TEXT(R"("states":{"defaultState":{"intensity_candela_proxy":0}})"),
         TEXT(R"("active_state":"defaultState","states":{"defaultState":{"intensity_candela_proxy":25}})")})
    {
        States.LightJson.Add(FString::Printf(
            TEXT(
                R"({"name":"StateFixture","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":2,"intensity_candela_proxy":25,%s})"),
            State));
    }
    const int32 Begin = Vehicle->Lights.Num();
    FSCLightImporter::Build(Source, States, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    for (int32 I = 0; I < 4; ++I)
        TestEqual(TEXT("off and zero-default states import disabled"), Vehicle->Lights[Begin + I]->IsVisible(), I == 3);
    TestEqual(TEXT("one state property per component"), Vehicle->LightStates.Num(), Vehicle->Lights.Num());
    TestEqual(TEXT("export fallback preserved for UI"), Vehicle->LightStates[Begin + 1].ExportActiveState, FName(TEXT("auxiliaryState")));
    TestEqual(TEXT("viewer uses authored default"), Vehicle->LightStates[Begin + 1].ActiveState, FName(TEXT("defaultState")));
    TestTrue(TEXT("full state map preserved for UI"), Vehicle->LightStates[Begin + 1].StatesJson.Contains(TEXT("auxiliaryState")));
    // Null-RHI cannot provide MegaLights even when the project preference is on.
    MegaLights->Set(1, ECVF_SetByCode);
    Vehicle->RefreshLightShadowPolicy();
    if (FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))
    {
        TestFalse(TEXT("null-RHI does not masquerade as active MegaLights"), Vehicle->bMegaLightsActive);
        TestFalse(TEXT("runtime refresh retains fallback on null-RHI"), Vehicle->Lights[0]->CastShadows);
    }
    TestEqual(TEXT("valid fixtures have no warnings"), Warnings.Num(), 0);
    Vehicle->Destroy();
    World->DestroyWorld(false);
    MegaLights->Set(Previous, ECVF_SetByCode);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightStylePlayback, "SCBridge.Lights.StylePlayback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightStylePlayback::RunTest(const FString&)
{
    const FSCLightStyleWaveform Pulse{2, {FVector3f(0), FVector3f(1)}};
    TestEqual(TEXT("speed scales time before interpolation"), Pulse.Sample(0.25, 2, 0).X, 1.f);
    TestEqual(TEXT("wrap interpolates into the first key"), Pulse.Sample(0.75, 1, 0).X, 0.5f);
    TestEqual(TEXT("phase advances the waveform"), Pulse.Sample(0, 1, 64).X, 254.f / 255.f, 0.0001f);
    const FSCLightStyleWaveform SlowPulse{1, Pulse.Samples};
    TestEqual(TEXT("full phase byte offsets time by the sample rate"), SlowPulse.Sample(0, 1, 255).X, 1.f);

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    Vehicle->Manifest.Interiors.AddDefaulted(2);
    Vehicle->Manifest.Interiors[0].Container.EntityName = TEXT("lighting");
    Vehicle->Manifest.Interiors[0].SourceIndex = 0;
    Vehicle->Manifest.Interiors[1].SourceIndex = 2; // source slot 1 was skipped by the reader
    Vehicle->Manifest.Interiors[1].Container.EntityName = TEXT("lighting");
    for (FSCInterior& Interior : Vehicle->Manifest.Interiors)
    {
        FSCInteriorEntity& Group = Interior.Entities.AddDefaulted_GetRef();
        Group.EntityId = TEXT("shared-id");
        Group.Kind = TEXT("light_group");
    }
    Vehicle->Manifest.LightStyles.Add(10, Pulse);
    Vehicle->Manifest.LightStyles.Add(20, FSCLightStyleWaveform{0, {FVector3f(0, 0.5f, 1)}});
    FSCFolderPackageSource Source(TEXT("/tmp"));
    FSCSceneInstance Instance;
    Instance.LightJson.Add(TEXT(R"({"name":"Pulse","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":3,)"
                                R"("source_container":"lighting","source_container_index":2,"attachment":{"group_entity_id":"shared-id"},)"
                                R"("animation_speed":0.5,"animation_phase":0,"states":{)"
                                R"("defaultState":{"intensity_candela_proxy":30,"light_style":10},)"
                                R"("emergencyState":{"intensity_candela_proxy":80,"light_style":20},)"
                                R"("offState":{"intensity_candela_proxy":0,"light_style":10}}})"));
    TArray<FString> Warnings;
    const auto Helper = [](const FString&) -> USceneComponent* { return nullptr; };
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    TestEqual(TEXT("no import warnings"), Warnings.Num(), 0);
    if (TestEqual(TEXT("one imported light"), Vehicle->Lights.Num(), 1))
    {
        ULightComponent* Light = Vehicle->Lights[0];
        TestEqual(TEXT("hull-attached light uses its authored group container"), Vehicle->LightStates[0].Interior, 1);
        TestTrue(TEXT("default pulse registered for ticking"), Vehicle->LoopingLights.Contains(0));
        TestEqual(TEXT("speed survives import"), Vehicle->LightStates[0].AnimationSpeed, 0.5);
        TestTrue(TEXT("dark sample has black render color"), Light->GetLightColor().Equals(FLinearColor::Black));
        TestTrue(TEXT("dark sample preserves component visibility"), Light->IsVisible());
        TestTrue(TEXT("emergency selects its own style"), FSCLights::ApplyState(Vehicle, 0, TEXT("emergencyState")));
        TestTrue(TEXT("constant emergency style uses no loop tick"), Vehicle->LoopingLights.IsEmpty());
        TestEqual(TEXT("emergency intensity"), Light->Intensity, 80.f);
        TestTrue(TEXT("emergency style multiplies the light color"), Light->GetLightColor().Equals(FLinearColor(0, 0.5f, 1), 0.005f));
        TestTrue(TEXT("wall and floor tuning reach the waveform"),
                 FSCLights::SetIntensityScale(Vehicle, Light, ESCLightIntensityScale::Wall, 0.5f) &&
                 FSCLights::SetIntensityScale(Vehicle, Light, ESCLightIntensityScale::FloorWash, 0.5f));
        TestEqual(TEXT("look scales compose with the authored style"), Light->Intensity, 20.f);
        FSCLights::SetIntensityScale(Vehicle, Light, ESCLightIntensityScale::FloorWash, 1.f);
        TestEqual(TEXT("restoring floor wash preserves the wall adjustment"), Light->Intensity, 40.f);
        FSCLights::SetIntensityScale(Vehicle, Light, ESCLightIntensityScale::Wall, 1.f);
        TestTrue(TEXT("off stops the light"), FSCLights::ApplyState(Vehicle, 0, TEXT("offState")));
        TestFalse(TEXT("off hides the component"), Light->IsVisible());
        TestEqual(TEXT("off zeroes the intensity"), Light->Intensity, 0.f);
        TestTrue(TEXT("reselecting default restores the loop"), FSCLights::ApplyState(Vehicle, 0, TEXT("defaultState")) &&
                 Vehicle->LoopingLights.Contains(0));

        // The saved component is still on the dark key. Serialize through the
        // actor's reflected properties as cooked levels and PIE do, then resume.
        Vehicle->LightStates[0].AnimationPhase = 64;
        TArray<uint8> Bytes;
        FObjectWriter Writer(Vehicle, Bytes);
        Vehicle->Manifest.LightStyles.Reset();
        Vehicle->LightStates.Reset();
        Vehicle->LoopingLights.Reset();
        FObjectReader Reader(Vehicle, Bytes);
        if (TestEqual(TEXT("the reflected light record survives a round trip"), Vehicle->LightStates.Num(), 1))
        {
            TestEqual(TEXT("phase survives serialization"), Vehicle->LightStates[0].AnimationPhase, 64.0);
            TestEqual(TEXT("speed survives serialization"), Vehicle->LightStates[0].AnimationSpeed, 0.5);
            TestEqual(TEXT("the waveform table survives serialization"), Vehicle->Manifest.LightStyles.Num(), 2);
            FSCLights::ResumeStyles(Vehicle);
            TestTrue(TEXT("the reloaded light registers its loop"), Vehicle->LoopingLights.Contains(0));
            TestTrue(TEXT("the reloaded light updates its previously black color"), Light->GetLightColor().Equals(FLinearColor::White));
            TestEqual(TEXT("the reloaded light samples its authored phase and candela"), Light->Intensity, 30.f * 254.f / 255.f, 0.0001f);
        }
    }
    Vehicle->Destroy();
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightAuthoredModel, "SCBridge.Lights.AuthoredCryEngineModel",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightAuthoredModel::RunTest(const FString&)
{
    const FAuthoredShadowRule AuthoredShadows;
    // Synthetic lights (not game data). Point / spot: pi * unit * I * ((1 + bulb) / tweak)^2; planar: pi * unit * I * (1 + 1 / s)^2
    // * w * h with s = (w + h) / 4, unit = the scene unit in cd/m2 from the extracted fixture.
    const double Unit = UE_DOUBLE_PI * FSCStarEngine::Get().SceneUnitNits;
    auto* MegaLights = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.EnableForProject"));
    const int32 Previous = MegaLights->GetInt();
    MegaLights->Set(0, ECVF_SetByCode);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    const auto Helper = [](const FString&) -> USceneComponent* { return nullptr; };
    FSCSceneInstance Instance;
    const TCHAR* Common = TEXT(R"("transform_basis":"cryengine_z_up","radius_m":3,"intensity_candela_proxy":1500,"plane_width_m":0.5,"plane_height_m":0.2)");
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"Bulb","semantic_light_kind":"point",%s,"intensity_raw":2,"bulb_radius_m":0.1,"shadow_casting":true,)"
                                                R"("active_state":"defaultState","states":{"defaultState":{"intensity_raw":2,"intensity_candela_proxy":3000}}})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"Tiny","semantic_light_kind":"spot",%s,"intensity_raw":2,"bulb_radius_m":0.01,"shadow_casting":false,"outer_angle":40,"inner_angle":30})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"Panel","semantic_light_kind":"area",%s,"intensity_raw":2,"bulb_radius_m":0,"shadow_casting":false})"), Common));
    Instance.LightJson.Add(TEXT(R"({"name":"Legacy","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":3,"intensity_candela_proxy":25})"));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"Tweaked","semantic_light_kind":"spot",%s,"intensity_raw":2,"bulb_radius_m":0.1,"attenuation_tweak":0.25,"shadow_casting":false,"outer_angle":40,"inner_angle":30})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"NoBulb","semantic_light_kind":"point",%s,"intensity_raw":2,"bulb_radius_m":0,"shadow_casting":false})"), Common));
    Instance.LightJson.Add(TEXT(R"({"name":"Thin","semantic_light_kind":"area","transform_basis":"cryengine_z_up","radius_m":3,"plane_width_m":0.5,"plane_height_m":0.001,"intensity_raw":2,"bulb_radius_m":0,"shadow_casting":false})"));
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    if (!TestEqual(TEXT("seven components"), Vehicle->Lights.Num(), 7)) return false;
    const auto Candela = [&](int32 Index) { return double(Vehicle->Lights[Index]->Intensity); };
    TestEqual(TEXT("point: reached 1 m from the bulb surface"), Candela(0), Unit * 2.0 * FMath::Square(1.1), Unit * 1e-5);
    TestEqual(TEXT("point: small bulb"), Candela(1), Unit * 2.0 * FMath::Square(1.01), Unit * 1e-5);
    TestEqual(TEXT("planar: luminance pi * I * (1 + 1 / 0.175)^2 over the plane"), Candela(2), Unit * 2.0 * FMath::Square(1 + 1 / 0.175) * 0.5 * 0.2, Unit * 1e-5);
    TestEqual(TEXT("legacy packages keep the proxy"), Candela(3), 25.0, 0.001);
    TestEqual(TEXT("the attenuation tweak divides 1 + bulb"), Candela(4), Unit * 2.0 * FMath::Square(1.1 / 0.25), Unit * 1e-4);
    TestEqual(TEXT("no bulb: the client's smallest"), Candela(5), Unit * 2.0 * FMath::Square(1.002), Unit * 1e-5);
    TestEqual(TEXT("bulb is the source radius (cm)"), double(Cast<UPointLightComponent>(Vehicle->Lights[0])->SourceRadius), 10.0, 0.001);
    TestEqual(TEXT("plane is the rect source (cm)"), double(Cast<URectLightComponent>(Vehicle->Lights[2])->SourceWidth), 50.0, 0.001);
    TestEqual(TEXT("a thin panel: the client's smallest side (cm)"), double(Cast<URectLightComponent>(Vehicle->Lights[6])->SourceHeight), 0.4, 1e-6);
    // GetPhysicalLightAttenuation is the engine fork's bulb offset law (WP-E1 E1-2): candela / (max(d, b) + c)^2 with the
    // bulb b and the tweak's distance offset c = b (1 - tweak) / tweak, both in cm, on authored point and spot lights.
    const auto* Bulb = Cast<ULocalLightComponent>(Vehicle->Lights[0]);
    const auto* Tweaked = Cast<ULocalLightComponent>(Vehicle->Lights[4]);
    TestEqual(TEXT("authored point: bulb offset law"), Bulb->DistanceAttenuation, ELightDistanceAttenuation::BulbOffset);
    TestEqual(TEXT("authored point: the bulb (cm)"), double(Bulb->AttenuationBulbRadius), 10.0, 0.001);
    TestEqual(TEXT("tweak 1: no offset"), double(Bulb->AttenuationDistanceOffset), 0.0, 1e-9);
    TestEqual(TEXT("authored spot: bulb offset law"), Cast<ULocalLightComponent>(Vehicle->Lights[1])->DistanceAttenuation, ELightDistanceAttenuation::BulbOffset);
    TestEqual(TEXT("tweaked spot: bulb offset law"), Tweaked->DistanceAttenuation, ELightDistanceAttenuation::BulbOffset);
    TestEqual(TEXT("tweak offset is carried (cm)"), double(Tweaked->AttenuationDistanceOffset), 30.0, 0.001);
    TestEqual(TEXT("planar: UE's area law"), Cast<ULocalLightComponent>(Vehicle->Lights[2])->DistanceAttenuation, ELightDistanceAttenuation::Default);
    TestEqual(TEXT("legacy packages: UE's law"), Cast<ULocalLightComponent>(Vehicle->Lights[3])->DistanceAttenuation, ELightDistanceAttenuation::Default);
    TestEqual(TEXT("no bulb: the smallest bulb (cm)"), double(Cast<ULocalLightComponent>(Vehicle->Lights[5])->AttenuationBulbRadius), 0.2, 1e-6);
    TestEqual(TEXT("only a SoftOmni has a soft source"), double(Cast<UPointLightComponent>(Vehicle->Lights[4])->SoftSourceRadius), 0.0, 1e-9);
    // GetLightForcedDistanceFade is every local light's range fade: the squared linear tail over the fixture's fraction.
    for (int32 I = 0; I < 6; ++I)
    {
        const auto* Local = Cast<ULocalLightComponent>(Vehicle->Lights[I]);
        TestEqual(TEXT("forced fade: squared linear tail"), Local->RangeFade, ELightRangeFade::SquaredLinearTail);
        TestEqual(TEXT("forced fade: the fixture's fraction"), double(Local->RangeFadeFraction), FSCStarEngine::Get().ForcedFadeFraction, 1e-6);
    }
    TestTrue(TEXT("fallback shadows follow shadow_casting (on)"), bool(Vehicle->Lights[0]->CastShadows));
    TestFalse(TEXT("fallback shadows follow shadow_casting (off)"), bool(Vehicle->Lights[1]->CastShadows));
    TestEqual(TEXT("no warnings"), Warnings.Num(), 0);
    Vehicle->Destroy();
    World->DestroyWorld(false);
    MegaLights->Set(Previous, ECVF_SetByCode);
    return true;
}

// The illuminance real lights give a facing surface, in the game, at 1, 5 and 20 m: worked out from the client's and the shaders'
// formulas apart from this code (WP-R5 light audit, 2026-12-26). Records reduced to what the light model reads.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightGameNumbers, "SCBridge.Lights.GameNumbers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightGameNumbers::RunTest(const FString&)
{
    struct FCase
    {
        const TCHAR* Name;
        const TCHAR* Record;
        double Lux[3];
    };
    const FCase Cases[] = {
        {TEXT("C2 headlight"),
         TEXT(R"("light_type":"Projector","semantic_light_kind":"spot","projector_texture":"gobo.png","focused_beam":true,"outer_angle":30,"intensity_raw":0.5,"bulb_radius_m":0.05,"attenuation_tweak":0.004,"radius_m":2500)"),
         {225900, 163200, 66800}},
        {TEXT("Cutlass Black headlight"),
         TEXT(R"("light_type":"Projector","semantic_light_kind":"spot","projector_texture":"gobo.png","focused_beam":true,"outer_angle":30,"intensity_raw":0.5,"bulb_radius_m":0.05,"attenuation_tweak":0.006,"radius_m":1500)"),
         {216300, 136400, 43450}},
        {TEXT("hangar wall fill, not focused"),
         TEXT(R"("light_type":"Projector","semantic_light_kind":"spot","projector_texture":"gobo.png","focused_beam":false,"outer_angle":45,"intensity_raw":0.3,"bulb_radius_m":0.1,"attenuation_tweak":0.05,"radius_m":110)"),
         {54240, 9581, 951}},
        {TEXT("hangar SoftOmni fill"),
         TEXT(R"("light_type":"SoftOmni","semantic_light_kind":"point","intensity_raw":0.18,"bulb_radius_m":8,"attenuation_tweak":0.3,"radius_m":50)"),
         {716, 716, 340}},
    };
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    ON_SCOPE_EXIT { Vehicle->Destroy(); World->DestroyWorld(false); };
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings; // the gobos are not in this package
    FSCSceneInstance Instance;
    for (const FCase& C : Cases)
        Instance.LightJson.Add(FString::Printf(TEXT("{\"name\":\"%s\",\"transform_basis\":\"cryengine_z_up\",\"affects_objects\":true,%s}"), C.Name, C.Record));
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), [](const FString&) -> USceneComponent* { return nullptr; }, Warnings);
    if (!TestEqual(TEXT("one component per light"), Vehicle->Lights.Num(), int32(UE_ARRAY_COUNT(Cases)))) return false;
    for (int32 I = 0; I < Vehicle->Lights.Num(); ++I)
    {
        const auto* Light = Cast<UPointLightComponent>(Vehicle->Lights[I]);
        if (!TestTrue(TEXT("a point or spot light with the bulb offset law"), Light && Light->DistanceAttenuation == ELightDistanceAttenuation::BulbOffset)) return false;
        const double Metres[] = {1, 5, 20};
        for (int32 D = 0; D < 3; ++D)
        {
            const double Range = Light->AttenuationRadius / 100.0;
            const double Fade = FMath::Square(FMath::Clamp((1 - Metres[D] / Range) / double(Light->RangeFadeFraction), 0.0, 1.0));
            const double Distance = FMath::Max(Metres[D], Light->AttenuationBulbRadius / 100.0) + Light->AttenuationDistanceOffset / 100.0;
            TestEqual(FString::Printf(TEXT("%s: lux at %g m"), Cases[I].Name, Metres[D]), Light->Intensity / FMath::Square(Distance) * Fade, Cases[I].Lux[D], Cases[I].Lux[D] * 0.004);
        }
    }
    const auto* Soft = Cast<UPointLightComponent>(Vehicle->Lights[3]);
    TestEqual(TEXT("SoftOmni: no visible disc"), double(Soft->SourceRadius), 0.0, 1e-9);
    TestEqual(TEXT("SoftOmni: the bulb widens the highlight (cm)"), double(Soft->SoftSourceRadius), 800.0, 1e-3);
    // The wall strip's panel, 5 x 0.1 m with intensity 6: luminance pi * 1000 * 6 * 3.184 cd/m2.
    TestEqual(TEXT("planar: far-field candela"), FSCStarEngine::Get().PlanarCandela(6, 5, 0.1), 30010.0, 30.0);
    return true;
}

// The lights the game lights no surface with are left out: `affectsObjects` off, and a projector without a texture.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightNoSurface, "SCBridge.Lights.NoSurface",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightNoSurface::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    ON_SCOPE_EXIT { Vehicle->Destroy(); World->DestroyWorld(false); };
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    FSCSceneInstance Instance;
    const TCHAR* Common = TEXT(R"("transform_basis":"cryengine_z_up","radius_m":3,"intensity_raw":2,"bulb_radius_m":0.1,"shadow_casting":true)");
    for (const TCHAR* Light : {TEXT(R"("name":"Glow","semantic_light_kind":"point","light_type":"Omni","affects_objects":false)"),
                               TEXT(R"("name":"NoTexture","semantic_light_kind":"spot","light_type":"Projector","outer_angle":40,"projector_texture":null)"),
                               TEXT(R"("name":"Lit","semantic_light_kind":"point","light_type":"Omni","affects_objects":true)"),
                               TEXT(R"("name":"Unknown","semantic_light_kind":"point","light_type":"Omni","affects_objects":null)")})
        Instance.LightJson.Add(FString::Printf(TEXT("{%s,%s}"), Light, Common));
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), [](const FString&) -> USceneComponent* { return nullptr; }, Warnings);
    if (!TestEqual(TEXT("two of the four light surfaces"), Vehicle->LightStates.Num(), 2)) return false;
    TestEqual(TEXT("the one that says so"), Vehicle->LightStates[0].Name, FString(TEXT("Lit")));
    TestEqual(TEXT("and the one that does not say"), Vehicle->LightStates[1].Name, FString(TEXT("Unknown")));
    TestEqual(TEXT("no warnings"), Warnings.Num(), 0);
    Vehicle->Manifest.Root = Instance;
    TestTrue(TEXT("the verification expects the same lights"), FSCLights::Verify(Vehicle));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightFogTest, "SCBridge.Lights.Fog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightFogTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    ON_SCOPE_EXIT { Vehicle->Destroy(); World->DestroyWorld(false); };
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    FSCSceneInstance Instance;
    const TCHAR* Common = TEXT(R"("transform_basis":"cryengine_z_up","radius_m":3,"intensity_raw":2,"bulb_radius_m":0.1)");
    auto* Host = World->GetSubsystem<USCVolumetricFog>();
    Host->SetLowQuality(false);
    for (const TCHAR* Record : {
        TEXT(R"("name":"FogOnly","semantic_light_kind":"point","light_type":"Omni","affects_objects":false,"affects_fog":true,"fog_multiplier":2.5,"shadow_casting":false)"),
        TEXT(R"("name":"FogAndSurface","semantic_light_kind":"point","light_type":"Omni","affects_fog":true,"shadow_casting":true)"),
        TEXT(R"("name":"SurfaceOnly","semantic_light_kind":"point","light_type":"Omni","affects_fog":false,"fog_multiplier":8)"),
        TEXT(R"("name":"FogPanel","semantic_light_kind":"area","light_type":"Planar","affects_objects":false,"affects_fog":true,"plane_width_m":0.2,"plane_height_m":0.2)"),
        TEXT(R"("name":"NoGobo","semantic_light_kind":"spot","light_type":"Projector","affects_objects":false,"affects_fog":true)")})
        Instance.LightJson.Add(FString::Printf(TEXT("{%s,%s}"), Record, Common));
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), [](const FString&) -> USceneComponent* { return nullptr; }, Warnings);
    if (!TestEqual(TEXT("four supported lights"), Vehicle->Lights.Num(), 4)) return false;
    const auto* Fog = CastChecked<UPointLightComponent>(Vehicle->Lights[0]);
    const auto* Surface = Vehicle->Lights[1].Get();
    TestEqual(TEXT("authored fog multiplier"), Fog->VolumetricScatteringIntensity, 2.5f);
    TestEqual(TEXT("DataCore unit fallback"), Surface->VolumetricScatteringIntensity, 1.f);
    TestEqual(TEXT("affects_fog false"), Vehicle->Lights[2]->VolumetricScatteringIntensity, 0.f);
    TestEqual(TEXT("fog bulb floor in cm"), Fog->SourceRadius, 40.f);
    const auto* Panel = CastChecked<URectLightComponent>(Vehicle->Lights[3]);
    TestEqual(TEXT("fog panel distance bulb in cm"), Panel->AttenuationBulbRadius, 40.f);
    TestEqual(TEXT("fog panel keeps its authored width in cm"), Panel->SourceWidth, 20.f);
    TestTrue(TEXT("fog-only surface and indirect scales are zero"),
        Fog->DiffuseScale == 0.f && Fog->SpecularScale == 0.f && Fog->IndirectLightingIntensity == 0.f);
    TestFalse(TEXT("fog-only light has no translucent, reflection or GI contribution"),
        Fog->bAffectTranslucentLighting || Fog->bAffectReflection || Fog->bAffectGlobalIllumination);
    FSCLights::RefreshShadows(Vehicle, false);
    TestFalse(TEXT("Basic skips unauthored fog shadow"), bool(Fog->bCastVolumetricShadow));
    TestTrue(TEXT("Basic keeps authored fog shadow"), bool(Surface->bCastVolumetricShadow));
    FSCLights::RefreshShadows(Vehicle, true);
    TestTrue(TEXT("MegaLights enables volume shadow"), bool(Fog->bCastVolumetricShadow));
    Host->SetLowQuality(true);
    TestEqual(TEXT("low quality removes the contribution"), Fog->VolumetricScatteringIntensity, 0.f);
    Host->SetLowQuality(false);
    TestEqual(TEXT("quality restores the authored contribution"), Fog->VolumetricScatteringIntensity, 2.5f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCFogBulbTest, "SCBridge.Lights.FogBulb",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCFogBulbTest::RunTest(const FString&)
{
    const FSCStarEngine& Game = FSCStarEngine::Get();
    constexpr double Tweak = 0.1;
    for (const TCHAR* Kind : {
        TEXT(R"("light_type":"Omni","semantic_light_kind":"point")"),
        TEXT(R"("light_type":"SoftOmni","semantic_light_kind":"point")"),
        TEXT(R"("light_type":"Projector","semantic_light_kind":"spot","projector_texture":"gobo.dds")")})
    {
        TSharedPtr<FJsonObject> Light;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
            TEXT(R"({%s,"affects_objects":false,"affects_fog":true,"bulb_radius_m":0.05,"intensity_raw":1,"attenuation_tweak":0.1,"outer_angle":45})"),
            Kind)), Light);
        const auto Law = FSCLights::DistanceLaw(Light);
        TestEqual(Kind, Law.BulbM, 0.4);
        TestEqual(Kind, Law.OffsetM, Game.AttenuationOffset(0.4, Tweak));
        TestEqual(Kind, FSCLights::StateCandela(Light, Light), Game.PointCandela(1, Law.BulbM, Tweak));
        if (Light->GetStringField(TEXT("light_type")) == TEXT("Projector"))
        {
            Light->SetBoolField(TEXT("focused_beam"), true);
            Light->SetNumberField(TEXT("bulb_radius_m"), 0.8);
            const auto Focused = FSCLights::DistanceLaw(Light);
            TestEqual(TEXT("focused clamp keeps the authored radius above the floor"), Focused.BulbM, 0.8);
            const double Beam = FSCStarEngine::BeamLength(Focused.BulbM, 45);
            TestEqual(TEXT("focused offset uses the same bulb as the clamp"), Focused.OffsetM, Beam / Tweak);
            TestEqual(TEXT("focused intensity uses that beam length"), FSCLights::StateCandela(Light, Light), Game.PointCandela(1, Beam, Tweak));
        }
    }
    TSharedPtr<FJsonObject> Panel;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT(R"({"light_type":"Planar","semantic_light_kind":"area",
        "affects_objects":false,"affects_fog":true,"bulb_radius_m":0.05,"plane_width_m":0.2,"plane_height_m":0.2,"intensity_raw":1})")), Panel);
    const auto PanelLaw = FSCLights::DistanceLaw(Panel);
    TestEqual(TEXT("Planar carries the fog bulb floor"), PanelLaw.BulbM, 0.4);
    const double PanelCandela = UE_DOUBLE_PI * Game.SceneUnitNits * (0.2 * 0.2) * FMath::Square(1 + 1 / PanelLaw.BulbM);
    TestEqual(TEXT("Planar keeps its area and uses the same bulb in its strength"), FSCLights::StateCandela(Panel, Panel), PanelCandela, 1e-6);
    return true;
}

// What the renderer draws of a planar light: its luminance. The component's intensity (candela: luminance times
// area) cannot show it: UE's 5.x engines divided by half the area and drew twice that, ue6-main divides by the area
// (WP-U6 section 4). It needs a GPU session: a -nullrhi scene makes no proxies, and the engine does not export this one's class.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightPlanarLuminance, "SCBridge.Lights.PlanarLuminance",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FSCLightPlanarLuminance::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    const auto Helper = [](const FString&) -> USceneComponent* { return nullptr; };
    FSCSceneInstance Instance;
    Instance.LightJson.Add(TEXT(R"({"name":"Panel","semantic_light_kind":"area","transform_basis":"cryengine_z_up","radius_m":3,"intensity_candela_proxy":1500,)"
                                R"("plane_width_m":0.5,"plane_height_m":0.2,"intensity_raw":2,"bulb_radius_m":0,"shadow_casting":false})"));
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    const auto* Panel = Vehicle->Lights.Num() == 1 ? Cast<URectLightComponent>(Vehicle->Lights[0]) : nullptr;
    if (!TestNotNull(TEXT("a rect light"), Panel)) return false;
    const TUniquePtr<FLightSceneProxy> Proxy(Panel->CreateSceneProxy());
    if (!TestTrue(TEXT("the component makes a proxy"), Proxy.IsValid())) return false;
    FProxyTransform::Set(*Proxy, Panel->GetComponentTransform().ToMatrixNoScale(), Panel->GetComponentLocation());
    FLightRenderParameters P;
    Proxy->GetLightShaderParameters(P);
    const double Luminance = UE_DOUBLE_PI * FSCStarEngine::Get().SceneUnitNits * 2.0 * FMath::Square(1 + 1 / 0.175);
    TestEqual(TEXT("drawn at luminance pi * unit * I * (1 + 1 / s)^2"), double(P.Color.G), Luminance * Panel->GetLightColor().G, Luminance * 1e-4);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightSpecularMultiplier, "SCBridge.Lights.SpecularMultiplier",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightSpecularMultiplier::RunTest(const FString&)
{
    // miscParams.specularMultiplier (`specular_multiplier`) is the light's specular scale for every kind; packages without the
    // field keep UE's 1. Synthetic values.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    ON_SCOPE_EXIT { Vehicle->Destroy(); World->DestroyWorld(false); };
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    const auto Helper = [](const FString&) -> USceneComponent* { return nullptr; };
    FSCSceneInstance Instance;
    const TCHAR* Common = TEXT(R"("transform_basis":"cryengine_z_up","radius_m":3,"intensity_candela_proxy":25,"outer_angle":40,"inner_angle":30)");
    for (const TCHAR* Light : {TEXT(R"("name":"PointZero","semantic_light_kind":"point","specular_multiplier":0)"),
                               TEXT(R"("name":"SpotQuarter","semantic_light_kind":"spot","specular_multiplier":0.25)"),
                               TEXT(R"("name":"AreaZero","semantic_light_kind":"area","specular_multiplier":0)"),
                               TEXT(R"("name":"Unauthored","semantic_light_kind":"point")")})
        Instance.LightJson.Add(FString::Printf(TEXT("{%s,%s}"), Light, Common));
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    if (!TestEqual(TEXT("four components"), Vehicle->Lights.Num(), 4)) return false;
    TestEqual(TEXT("point: specular off"), double(Vehicle->Lights[0]->SpecularScale), 0.0, 1e-6);
    TestEqual(TEXT("spot: authored scale"), double(Vehicle->Lights[1]->SpecularScale), 0.25, 1e-6);
    TestEqual(TEXT("area: specular off"), double(Vehicle->Lights[2]->SpecularScale), 0.0, 1e-6);
    TestEqual(TEXT("older packages: UE's 1"), double(Vehicle->Lights[3]->SpecularScale), 1.0, 1e-6);
    TestEqual(TEXT("diffuse untouched"), double(Vehicle->Lights[0]->DiffuseScale), 1.0, 1e-6);
    TestEqual(TEXT("no warnings"), Warnings.Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightProjectorShape, "SCBridge.Lights.ProjectorShape",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightProjectorShape::RunTest(const FString&)
{
    // The game's projector is its texture over the square frustum of half-angle FOV / 2 (border sampler, no cone falloff). The
    // engine fork's SquareFrustum spot light (WP-E1 E1-3) is that frustum for OuterConeAngle = FOV / 2: the light function's UVs
    // span the square (0 and 1 at tan(FOV / 2)), culling / bounds / shadows use the cone through its corners, and the shaders get
    // the square through the packed spot angles and the light model word (LightDefinitions.h).
    const double HalfFov = 50.0, Tan = FMath::Tan(FMath::DegreesToRadians(HalfFov));
    const double Corner = FMath::Atan(UE_DOUBLE_SQRT_2 * Tan);
    // The proxies need a scene: a registered component in a test world.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    USpotLightComponent* Spot = NewObject<USpotLightComponent>(World);
    Spot->InnerConeAngle = 20.f;
    Spot->OuterConeAngle = float(HalfFov);
    Spot->RegisterComponentWithWorld(World);
    ON_SCOPE_EXIT { Spot->UnregisterComponent(); World->DestroyWorld(false); };
    TestTrue(TEXT("UE default: cone"), Spot->Shape == ESpotLightShape::Cone);
    TestTrue(TEXT("UE default: wrapping light function"), Spot->LightFunctionAddress == ELightFunctionAddress::Wrap);
    TestEqual(TEXT("UE default: no near clip"), Spot->ProjectorNearClip, 0.f);
    TestEqual(TEXT("UE default: bounding cone is the clamped outer cone"), Spot->GetHalfConeAngle(), Spot->GetClampedConeAngles().Y);
    const auto Packed = [this](const USpotLightComponent* S, FLightRenderParameters& P, float& LightFunctionTan, float& BoundingCone)
    {
        // The component's own factory, as the renderer calls it. It asks the scene, and a -nullrhi scene makes no proxies: there
        // the proxy is built from the same descriptor.
        const TUniquePtr<FLightSceneProxy> Proxy(GUsingNullRHI ? new FSpotLightSceneProxy(USpotLightComponent::BuildSceneProxyDesc(*S)) : S->CreateSceneProxy());
        if (!TestTrue(TEXT("the component makes a proxy"), Proxy.IsValid())) return false;
        FProxyTransform::Set(*Proxy, S->GetComponentTransform().ToMatrixNoScale(), S->GetComponentLocation());
        Proxy->GetLightShaderParameters(P);
        LightFunctionTan = Proxy->GetLightFunctionTanOuterAngle();
        BoundingCone = Proxy->GetOuterConeAngle();
        return true;
    };
    FLightRenderParameters P;
    float LightFunctionTan = 0, BoundingCone = 0;
    if (!Packed(Spot, P, LightFunctionTan, BoundingCone)) return false;
    const FVector2f Clamped = Spot->GetClampedConeAngles();
    TestEqual(TEXT("cone: UE's spot angles"), double(P.SpotAngles.Y), 1.0 / (FMath::Cos(Clamped.X) - FMath::Cos(Clamped.Y)), 1e-3);
    TestEqual(TEXT("cone: the model word is UE's (all zero)"), FMath::AsUInt(P.GetPackedDistanceFalloff().Y) & 0xFFFFFFF0u, 0u);
    TestEqual(TEXT("cone: light function spans the outer cone"), double(LightFunctionTan), FMath::Tan(double(Clamped.Y)), 1e-6);

    Spot->Shape = ESpotLightShape::SquareFrustum;
    Spot->LightFunctionAddress = ELightFunctionAddress::Border;
    Spot->ProjectorNearClip = 25.f;
    TestEqual(TEXT("square: bounding cone through the corners"), double(Spot->GetHalfConeAngle()), Corner, 1e-5);
    if (!Packed(Spot, P, LightFunctionTan, BoundingCone)) return false;
    TestEqual(TEXT("square: proxy culls with the corner cone"), double(BoundingCone), Corner, 1e-5);
    TestEqual(TEXT("square: light function UVs span the square (edge at tan(FOV / 2))"), double(LightFunctionTan), Tan, 1e-5);
    TestEqual(TEXT("square: SpotAngles.x is the corner cone"), double(P.SpotAngles.X), FMath::Cos(Corner), 1e-5);
    TestEqual(TEXT("square: SpotAngles.y is tan(FOV / 2)"), double(P.SpotAngles.Y), Tan, 1e-5);
    const uint32 Word = FMath::AsUInt(P.GetPackedDistanceFalloff().Y);
    TestEqual(TEXT("square: shape in the model word"), (Word >> LIGHT_MODEL_WORD_BIT_OFFSET_SPOT_SHAPE) & LIGHT_MODEL_WORD_MASK_SPOT_SHAPE, uint32(LIGHT_SPOT_SHAPE_SQUARE_FRUSTUM));
    TestEqual(TEXT("square: near clip in the model word (half, cm)"),
              uint32((Word >> LIGHT_MODEL_WORD_BIT_OFFSET_PROJECTOR_NEAR_CLIP) & LIGHT_MODEL_WORD_MASK_PROJECTOR_NEAR_CLIP), uint32(FFloat16(25.f).Encoded));
    // The near clip is packed as a half (E1-3 review): the setter and the proxy descriptor clamp to the half's range (65504 cm) with
    // a warning, so the property never promises a depth the packed light cannot hold.
    AddExpectedMessage(TEXT("above the packed range"), EAutomationExpectedMessageFlags::Contains, 0);
    Spot->SetMobility(EComponentMobility::Movable);
    Spot->SetProjectorNearClip(100000.f);
    TestEqual(TEXT("near clip: the setter clamps to the packed range"), Spot->ProjectorNearClip, 65504.f);
    Spot->ProjectorNearClip = 100000.f; // as a serialized value would arrive
    TestEqual(TEXT("near clip: the proxy descriptor clamps to the packed range"), USpotLightComponent::BuildSceneProxyDesc(*Spot).ProjectorNearClip, 65504.f);
    Spot->ProjectorNearClip = 25.f;
    // The square's corner direction lies on the bounding cone: a probe just inside it is inside the bounds, a probe outside is not.
    Spot->SetWorldLocation(FVector::ZeroVector);
    const FVector CornerDir = FVector(1, Tan, Tan).GetSafeNormal();
    const FVector Lateral = FVector(0, 1, 1).GetSafeNormal();
    const double R = Spot->AttenuationRadius;
    TestTrue(TEXT("square: the corner is inside the bounds"), Spot->AffectsBounds(FBoxSphereBounds(CornerDir * 0.5 * R - Lateral * 2.0, FVector(1), 1)));
    TestFalse(TEXT("square: past the corner is outside the bounds"), Spot->AffectsBounds(FBoxSphereBounds(CornerDir * 0.5 * R + Lateral * 0.05 * R, FVector(1), 1)));
    // The client's limits, for the frustum and the beam length alike: many fills have FOV 180.
    USpotLightComponent* Fill = NewObject<USpotLightComponent>(World);
    FSCLights::MakeProjector(Fill, 90.0);
    TestEqual(TEXT("FOV 180: the client's widest frustum"), double(Fill->OuterConeAngle), 87.5, 1e-6);
    FSCLights::MakeProjector(Fill, 0.0);
    TestEqual(TEXT("FOV 0: the client's narrowest frustum"), double(Fill->OuterConeAngle), 0.25, 1e-6);
    const auto Beam = [](const TCHAR* Angles)
    {
        TSharedPtr<FJsonObject> J;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(TEXT(R"({"semantic_light_kind":"spot","focused_beam":true,"bulb_radius_m":0.05%s})"), Angles)), J);
        return FSCLights::BeamLengthM(J);
    };
    TestEqual(TEXT("FOV 180: beam length"), Beam(TEXT(R"(,"outer_angle":90,"fov_deg":180)")), 0.05 / FMath::Tan(FMath::DegreesToRadians(87.5)), 1e-9);
    TestEqual(TEXT("FOV 0: beam length"), Beam(TEXT(R"(,"outer_angle":null,"fov_deg":0)")), 0.05 / FMath::Tan(FMath::DegreesToRadians(0.25)), 1e-9);
    TestEqual(TEXT("no field of view: no beam length"), Beam(TEXT("")), 0.0);
    // UE's limit stays: a 90-degree half-FOV is an infinite frustum.
    const float Wide = USpotLightComponent::GetClampedSquareFrustumHalfAngle(90.f);
    TestEqual(TEXT("limit: half-FOV clamped like UE's outer cone"), double(Wide), FMath::DegreesToRadians(88.9) + 0.001, 1e-6);
    TestTrue(TEXT("limit: the corner cone stays below 90 degrees"), USpotLightComponent::GetSquareFrustumEnclosingConeAngle(Wide) < UE_HALF_PI);
    TestEqual(TEXT("solid angle of a 90-degree (half 45) square frustum: 4 asin(1/2) = 2 pi / 3"),
              double(USpotLightComponent::GetSquareFrustumSolidAngle(UE_PI / 4)), 2.0 * UE_DOUBLE_PI / 3.0, 1e-5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightProxyDescArchive, "SCBridge.Lights.ProxyDescArchive",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightProxyDescArchive::RunTest(const FString&)
{
    // FastGeo writes light descriptors without property tags. The fork's fields (E1-2 falloff models, E1-3 shape, near clip and
    // light function address) are versioned (FSCViewerEngineObjectVersion): an archive written with UE's layout or E1-2's loads
    // with UE's defaults for what it lacks and still reads every field after them.
    FSpotLightSceneProxyDesc Out;
    Out.LightFunctionAddress = LIGHT_FUNCTION_ADDRESS_BORDER;
    Out.AttenuationRadius = 500.f;
    Out.RangeFadeFraction = 0.2f;
    Out.bBulbOffsetAttenuation = true;
    Out.AttenuationBulbRadius = 3.f;
    Out.AttenuationDistanceOffset = -1.f;
    Out.SourceRadius = 7.f;
    Out.bUseInverseSquaredFalloff = true;
    Out.InnerConeAngle = 12.f;
    Out.OuterConeAngle = 34.f;
    Out.Shape = uint8(ESpotLightShape::SquareFrustum);
    Out.ProjectorNearClip = 25.f;
    const auto RoundTrip = [&Out](int32 WriterVersion, FSpotLightSceneProxyDesc& In, bool& bConsumedAll)
    {
        TArray<uint8> Bytes;
        FObjectWriter Writer(Bytes);
        if (WriterVersion >= 0)
        {
            Writer.SetCustomVersion(FSCViewerEngineObjectVersion::GUID, WriterVersion, TEXT("SCViewerEngineObjectVer"));
            Writer.SetShouldSkipUpdateCustomVersion(true);
        }
        Out.Serialize(Writer);
        FObjectReader Reader(Bytes);
        Reader.SetCustomVersions(Writer.GetCustomVersions());
        In.Serialize(Reader);
        bConsumedAll = Reader.Tell() == Reader.TotalSize() && !Reader.IsError();
    };
    bool bAll = false;
    FSpotLightSceneProxyDesc Latest;
    RoundTrip(-1, Latest, bAll);
    TestTrue(TEXT("latest: every byte read"), bAll);
    TestEqual(TEXT("latest: light function address"), int32(Latest.LightFunctionAddress), int32(LIGHT_FUNCTION_ADDRESS_BORDER));
    TestEqual(TEXT("latest: range fade"), Latest.RangeFadeFraction, 0.2f);
    TestTrue(TEXT("latest: bulb offset"), Latest.bBulbOffsetAttenuation && Latest.AttenuationDistanceOffset == -1.f);
    TestEqual(TEXT("latest: shape"), int32(Latest.Shape), int32(ESpotLightShape::SquareFrustum));
    TestEqual(TEXT("latest: near clip"), Latest.ProjectorNearClip, 25.f);

    FSpotLightSceneProxyDesc UE;
    RoundTrip(FSCViewerEngineObjectVersion::BeforeCustomVersionWasAdded, UE, bAll);
    TestTrue(TEXT("UE layout: every byte read"), bAll);
    TestEqual(TEXT("UE layout: Wrap"), int32(UE.LightFunctionAddress), int32(LIGHT_FUNCTION_ADDRESS_WRAP));
    TestEqual(TEXT("UE layout: UE's range fade"), UE.RangeFadeFraction, 0.f);
    TestFalse(TEXT("UE layout: UE's distance law"), UE.bBulbOffsetAttenuation);
    TestEqual(TEXT("UE layout: cone"), int32(UE.Shape), int32(ESpotLightShape::Cone));
    TestEqual(TEXT("UE layout: no near clip"), UE.ProjectorNearClip, 0.f);
    TestEqual(TEXT("UE layout: fields after the fork's still read (attenuation radius)"), UE.AttenuationRadius, 500.f);
    TestEqual(TEXT("UE layout: fields after the fork's still read (source radius)"), UE.SourceRadius, 7.f);
    TestEqual(TEXT("UE layout: fields after the fork's still read (cone angles)"), UE.OuterConeAngle, 34.f);

    FSpotLightSceneProxyDesc E12;
    RoundTrip(FSCViewerEngineObjectVersion::LocalLightFalloffModels, E12, bAll);
    TestTrue(TEXT("E1-2 layout: every byte read"), bAll);
    TestEqual(TEXT("E1-2 layout: falloff read"), E12.RangeFadeFraction, 0.2f);
    TestEqual(TEXT("E1-2 layout: cone (no shape yet)"), int32(E12.Shape), int32(ESpotLightShape::Cone));
    TestEqual(TEXT("E1-2 layout: Wrap (no address yet)"), int32(E12.LightFunctionAddress), int32(LIGHT_FUNCTION_ADDRESS_WRAP));
    TestEqual(TEXT("E1-2 layout: cone angles"), E12.InnerConeAngle, 12.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightVerifier, "SCBridge.Lights.VerifierFollowsImporter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightVerifier::RunTest(const FString&)
{
    const FAuthoredShadowRule AuthoredShadows;
    auto* MegaLights = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.EnableForProject"));
    const int32 Previous = MegaLights->GetInt();
    MegaLights->Set(0, ECVF_SetByCode);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    const auto Helper = [](const FString&) -> USceneComponent* { return nullptr; };
    // Records the importer builds nothing for sit between the lights and carry the largest radii: they may neither
    // shift the verifier's component index nor move its shadow quartile.
    FSCSceneInstance Instance;
    const auto Record = [&Instance](const TCHAR* Name, const TCHAR* Kind, const TCHAR* Basis, int32 Radius) {
        Instance.LightJson.Add(FString::Printf(
            TEXT(R"({"name":"%s","semantic_light_kind":"%s","transform_basis":"%s","radius_m":%d,"intensity_candela_proxy":25})"), Name, Kind, Basis, Radius));
    };
    Record(TEXT("Radius1"), TEXT("point"), TEXT("cryengine_z_up"), 1);
    Record(TEXT("Ambient"), TEXT("ambient_proxy"), TEXT("cryengine_z_up"), 50);
    Record(TEXT("Radius2"), TEXT("point"), TEXT("cryengine_z_up"), 2);
    Record(TEXT("UnknownKind"), TEXT("synthetic_unknown_kind"), TEXT("cryengine_z_up"), 60);
    Record(TEXT("Radius3"), TEXT("point"), TEXT("cryengine_z_up"), 3);
    Record(TEXT("ForeignBasis"), TEXT("point"), TEXT("synthetic_basis"), 70);
    Record(TEXT("Radius4"), TEXT("point"), TEXT("cryengine_z_up"), 4);
    Vehicle->Manifest.Root = Instance;
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    TestEqual(TEXT("four lights are built"), Vehicle->Lights.Num(), 4);
    TestEqual(TEXT("the unknown kind and the foreign basis warn"), Warnings.Num(), 2);
    TestTrue(TEXT("the verifier accepts what the importer built"), FSCLights::Verify(Vehicle));
    if (Vehicle->Lights.Num() == 4)
    {
        auto* Light = Cast<ULocalLightComponent>(Vehicle->Lights[0]);
        const float Built = Light->Intensity;
        Light->SetIntensity(Built * 2);
        TestFalse(TEXT("a light at twice its rule intensity is refused"), FSCLights::Verify(Vehicle));
        Light->SetIntensity(Built);
        Light->IntensityUnits = ELightUnits::Lumens;
        TestFalse(TEXT("a light in another unit is refused"), FSCLights::Verify(Vehicle));
        Light->IntensityUnits = ELightUnits::Candelas;
        TestTrue(TEXT("restored, it passes again"), FSCLights::Verify(Vehicle));
    }
    Vehicle->Destroy();
    World->DestroyWorld(false);
    MegaLights->Set(Previous, ECVF_SetByCode);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightRoomVolumes, "SCBridge.Lights.RoomVolumes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightRoomVolumes::RunTest(const FString&)
{
    const FAuthoredShadowRule AuthoredShadows;
    // Synthetic shapes (not game data). `transform` is column-major segment -> container, metres, CryEngine axes.
    FString Error;
    FSCRoomVolume Box;
    TestTrue(TEXT("box parses"), FSCRoomVolume::Parse(TEXT(R"({"room":"a","room_name":"Room","source":"Shape","kind":"box",)"
        R"("transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[10,0,0,1]],"box_min":[-1,-2,-3],"box_max":[1,2,3]})"), Box, Error));
    TestEqual(TEXT("labels kept"), Box.RoomName + TEXT("/") + Box.Source + TEXT("/") + Box.Room, FString(TEXT("Room/Shape/a")));
    TestTrue(TEXT("box: translated centre"), Box.Contains(FVector(10, 0, 0)));
    TestTrue(TEXT("box: near a corner"), Box.Contains(FVector(10.9, 1.9, 2.9)));
    TestFalse(TEXT("box: container origin is outside"), Box.Contains(FVector(0, 0, 0)));
    TestFalse(TEXT("box: past +x"), Box.Contains(FVector(11.5, 0, 0)));
    // Quarter turn about z: segment x -> container y, segment y -> container -x.
    FSCRoomVolume Turned;
    TestTrue(TEXT("rotated box parses"), FSCRoomVolume::Parse(TEXT(R"({"room":"a","room_name":null,"source":"s","kind":"box",)"
        R"("transform":[[0,1,0,0],[-1,0,0,0],[0,0,1,0],[0,0,0,1]],"box_min":[0,0,0],"box_max":[4,1,1]})"), Turned, Error));
    TestTrue(TEXT("rotated box: segment (3,.5,.5) is container (-.5,3,.5)"), Turned.Contains(FVector(-0.5, 3, 0.5)));
    TestFalse(TEXT("rotated box: the unrotated point is outside"), Turned.Contains(FVector(3, 0.5, 0.5)));
    // L-shaped polygon extruded from its lowest point (z 1) by 3.
    FSCRoomVolume Prism;
    TestTrue(TEXT("prism parses"), FSCRoomVolume::Parse(TEXT(R"({"room":"a","source":"s","kind":"prism","height":3,)"
        R"("transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],"points":[[0,0,1],[4,0,1],[4,2,1],[2,2,1],[2,4,1],[0,4,1]]})"), Prism, Error));
    TestTrue(TEXT("prism: first arm"), Prism.Contains(FVector(3, 1, 2)));
    TestTrue(TEXT("prism: second arm"), Prism.Contains(FVector(1, 3, 2)));
    TestFalse(TEXT("prism: the notch"), Prism.Contains(FVector(3, 3, 2)));
    TestFalse(TEXT("prism: below the base"), Prism.Contains(FVector(1, 1, 0.5)));
    TestFalse(TEXT("prism: above base + height"), Prism.Contains(FVector(1, 1, 4.5)));
    // Closed tetrahedron, three vertices per face.
    FSCRoomVolume Mesh;
    TestTrue(TEXT("trimesh parses"), FSCRoomVolume::Parse(TEXT(R"({"room":"a","source":"s","kind":"trimesh",)"
        R"("transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],"vertices":[[0,0,0],[4,0,0],[0,4,0],[0,0,0],[0,4,0],[0,0,4],)"
        R"([0,0,0],[0,0,4],[4,0,0],[4,0,0],[0,0,4],[0,4,0]]})"), Mesh, Error));
    TestTrue(TEXT("trimesh: inside"), Mesh.Contains(FVector(0.5, 0.5, 0.5)));
    TestFalse(TEXT("trimesh: beyond the slanted face"), Mesh.Contains(FVector(3, 3, 3)));
    TestFalse(TEXT("trimesh: behind a face"), Mesh.Contains(FVector(-1, 0.5, 0.5)));
    // The +Z ray from here enters and leaves the solid: two crossings are still outside.
    TestFalse(TEXT("trimesh: outside with the solid ahead"), Mesh.Contains(FVector(0.5, 0.5, -0.7)));
    FSCRoomVolume OpenMesh;
    TestTrue(TEXT("one triangle parses"), FSCRoomVolume::Parse(TEXT(R"({"room":"a","kind":"trimesh",)"
        R"("transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],"vertices":[[0,0,0],[4,0,0],[0,4,0]]})"), OpenMesh, Error));
    TestTrue(TEXT("open mesh: a point below the bounds still crosses one face"), OpenMesh.Contains(FVector(0.5, 0.5, -1)));
    TestFalse(TEXT("open mesh: a ray outside the horizontal bounds crosses no face"), OpenMesh.Contains(FVector(4.5, 0.5, -1)));
    FSCRoomVolume Bad;
    const TCHAR* Identity = TEXT(R"("transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]])");
    // Closed unit cube, top split along a diagonal or fanned around its centre (the exporter's room_containment
    // tests): a ray through a shared edge or vertex counts once, a wall seen edge-on never.
    auto Cube = [&](bool bFan)
    {
        FString V;
        auto Tri = [&V](FVector A, FVector B, FVector C)
        { for (const FVector& Q : {A, B, C}) V += FString::Printf(TEXT("%s[%g,%g,%g]"), V.IsEmpty() ? TEXT("") : TEXT(","), Q.X, Q.Y, Q.Z); };
        auto Quad = [&Tri](FVector A, FVector B, FVector C, FVector D) { Tri(A, B, C); Tri(A, C, D); };
        Quad({0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}); Quad({0, 0, 0}, {0, 1, 0}, {0, 1, 1}, {0, 0, 1});
        Quad({1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}); Quad({0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1});
        Quad({0, 1, 0}, {1, 1, 0}, {1, 1, 1}, {0, 1, 1});
        const FVector Rim[] = {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
        if (bFan) for (int32 I = 0; I < 4; ++I) Tri(Rim[I], Rim[(I + 1) % 4], FVector(0.5, 0.5, 1));
        else Quad(Rim[0], Rim[1], Rim[2], Rim[3]);
        FSCRoomVolume Solid;
        TestTrue(TEXT("cube parses"), FSCRoomVolume::Parse(FString::Printf(TEXT(R"({"room":"a","source":"s","kind":"trimesh",%s,"vertices":[%s]})"), Identity, *V), Solid, Error));
        return Solid;
    };
    for (const bool bFan : {false, true})
    {
        const FSCRoomVolume Solid = Cube(bFan);
        int32 Wrong = 0;
        for (int32 X = 1; X < 8; ++X) for (int32 Y = 1; Y < 8; ++Y) for (int32 Z = 1; Z < 8; ++Z) Wrong += !Solid.Contains(FVector(X, Y, Z) / 8.0);
        TestEqual(bFan ? TEXT("trimesh: interior lattice points left out of the fanned cube") : TEXT("trimesh: interior lattice points left out of the split cube"), Wrong, 0);
        Wrong = 0;
        for (const double X : {-0.5, 0.0, 0.25, 0.5, 1.0, 1.5}) for (const double Y : {-0.5, 0.0, 0.25, 0.5, 1.0, 1.5})
            for (const double Z : {-1.0, -0.125, 1.125, 2.0}) Wrong += Solid.Contains(FVector(X, Y, Z));
        TestEqual(bFan ? TEXT("trimesh: exterior points taken into the fanned cube") : TEXT("trimesh: exterior points taken into the split cube"), Wrong, 0);
    }
    TestTrue(TEXT("trimesh: oblique (2,3,4) ray through the top diagonal"), Cube(false).Contains(FVector(0.5, 0.375, 0.5)));
    for (const FString& Text :
         {FString(TEXT("not json")),
          FString::Printf(TEXT(R"({%s,"box_min":[0,0,0],"box_max":[1,1,1]})"), Identity),                   // no kind
          FString::Printf(TEXT(R"({"kind":"sphere",%s})"), Identity),                                          // unknown kind
          FString(TEXT(R"({"kind":"box","transform":[[1,0,0],[0,1,0],[0,0,1]],"box_min":[0,0,0],"box_max":[1,1,1]})")), // not 4x4
          FString(TEXT(R"({"kind":"box","transform":[[0,0,0,0],[0,0,0,0],[0,0,0,0],[0,0,0,1]],"box_min":[0,0,0],"box_max":[1,1,1]})")), // singular
          FString::Printf(TEXT(R"({"kind":"box",%s,"box_min":[0,0],"box_max":[1,1,1]})"), Identity),         // short vector
          FString::Printf(TEXT(R"({"kind":"prism",%s,"height":2,"points":[[0,0,0],[1,0,0]]})"), Identity),    // not a polygon
          FString::Printf(TEXT(R"({"kind":"prism",%s,"points":[[0,0,0],[1,0,0],[0,1,0]]})"), Identity),       // no height
          FString::Printf(TEXT(R"({"kind":"trimesh",%s,"vertices":[[0,0,0],[1,0,0],[0,1,0],[0,0,1]]})"), Identity)}) // not triangles
    {
        Error.Reset();
        TestFalse(TEXT("malformed volume rejected: ") + Text, FSCRoomVolume::Parse(Text, Bad, Error));
        TestFalse(TEXT("rejection carries a reason"), Error.IsEmpty());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightAreaConfinement, "SCBridge.Lights.AreaConfinement",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightAreaConfinement::RunTest(const FString&)
{
    const FAuthoredShadowRule AuthoredShadows;
    // Synthetic scene (not game data). Channel 0 = outside every room volume; rooms a, b, c (container x -1..1, 1..3,
    // 3..5) form a light-reach chain a-b-c, so a and c share channel 1 and b takes channel 2.
    auto Channels = [](const FLightingChannels& C) { return int32(C.bChannel0) | int32(C.bChannel1) << 1 | int32(C.bChannel2) << 2; };
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FSCFolderPackageSource Source(TEXT("/tmp"));
    TArray<FString> Warnings;
    const auto Helper = [](const FString&) -> USceneComponent* { return nullptr; };
    // The environment: a light that belongs to no vehicle.
    AActor* Hangar = World->SpawnActor<AActor>();
    auto* HangarLight = NewObject<UPointLightComponent>(Hangar);
    Hangar->SetRootComponent(HangarLight);
    HangarLight->RegisterComponent();
    // Container point (0,3,0) m is anchor point (300,0,0) cm (CryEngine x/y swap of the light importer).
    FSCSceneInstance Instance;
    const TCHAR* Common = TEXT(R"("semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":2,"intensity_candela_proxy":25)");
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"InsideArea",%s,"position":[0,3,0],"affects_this_area_only":true})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"OutsideArea",%s,"position":[3,0,0],"affects_this_area_only":true})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"Everywhere",%s,"position":[0,3,0],"affects_this_area_only":false})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"Unflagged",%s,"position":[3,0,0]})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"InRoomB",%s,"position":[2,3,0],"affects_this_area_only":true})"), Common));
    Instance.LightJson.Add(FString::Printf(TEXT(R"({"name":"InRoomC",%s,"position":[4,3,0],"affects_this_area_only":true})"), Common));
    const FString Volume = TEXT(R"({"room":"a","source":"s","kind":"box","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],)"
                                R"("box_min":[-1,2,-1],"box_max":[1,4,1]})");
    const FString VolumeB = TEXT(R"({"room":"b","source":"s","kind":"box","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],)"
                                 R"("box_min":[1,2,-1],"box_max":[3,4,1]})");
    const FString VolumeC = TEXT(R"({"room":"c","source":"s","kind":"box","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],)"
                                 R"("box_min":[3,2,-1],"box_max":[5,4,1]})");
    auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    auto* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
    TestTrue(TEXT("engine shapes load"), Cube && Sphere && Cone);
    auto AddMesh = [](ASCVehicle* V, UStaticMesh* Mesh, const FVector& Location) {
        auto* C = NewObject<UStaticMeshComponent>(V);
        C->SetMobility(EComponentMobility::Movable);
        C->SetupAttachment(V->GetRootComponent());
        C->SetStaticMesh(Mesh);
        C->SetRelativeLocation(Location);
        C->RegisterComponent();
        return C;
    };

    // A vehicle without room volumes keeps the engine defaults everywhere.
    auto* Plain = World->SpawnActor<ASCVehicle>();
    FSCLightImporter::Build(Source, Instance, Plain, Plain->GetRootComponent(), Helper, Warnings);
    auto* PlainMesh = AddMesh(Plain, Cube, FVector(300, 0, 0));
    FSCLightAreas::Apply(Plain);
    for (const ULightComponent* Light : Plain->Lights) TestEqual(TEXT("no volumes: light untouched"), Channels(Light->LightingChannels), 1);
    TestEqual(TEXT("no volumes: mesh untouched"), Channels(PlainMesh->LightingChannels), 1);
    TestEqual(TEXT("no volumes: environment untouched"), Channels(HangarLight->LightingChannels), 1);
    TestFalse(TEXT("no volumes: nothing is inside"), Plain->IsInsideLightArea(Plain->GetActorTransform().TransformPosition(FVector(300, 0, 0))));

    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    Vehicle->SetActorLocation(FVector(5000, 0, 0)); // classification is relative to the placed vehicle
    FSCLightImporter::Build(Source, Instance, Vehicle, Vehicle->GetRootComponent(), Helper, Warnings);
    FSCLightAreas::Register(Vehicle, Vehicle->GetRootComponent(), {Volume, VolumeB, VolumeC, TEXT(R"({"kind":"sphere"})")}, false,
                            Warnings);
    TestEqual(TEXT("a malformed volume warns and is dropped"), Warnings.Num(), 1);
    TestEqual(TEXT("one area with three volumes"), Vehicle->LightAreas.Num() == 1 ? Vehicle->LightAreas[0].Volumes.Num() : -1, 3);
    // Samples are mesh-local cm; a component is inside when more than half of them are.
    Vehicle->MeshSamples.Add(Cube, {FVector3f(0, 0, 0), FVector3f(50, 0, 0), FVector3f(-2000, 0, 0)});   // 2 of 3 inside at (300,0,0)
    Vehicle->MeshSamples.Add(Sphere, {FVector3f(0, 0, 0), FVector3f(2000, 0, 0), FVector3f(-2000, 0, 0), FVector3f(0, 2000, 0)}); // 1 of 4
    auto* Mostly = AddMesh(Vehicle, Cube, FVector(300, 0, 0));
    auto* Hull = AddMesh(Vehicle, Sphere, FVector(300, 0, 0));
    auto* Split = AddMesh(Vehicle, Cube, FVector(380, 0, 0));                                           // 1 of 3 inside from here
    auto* UnsampledIn = AddMesh(Vehicle, Cone, FVector(300, 0, 0));                                      // no samples: bounds origin
    auto* UnsampledOut = AddMesh(Vehicle, Cone, FVector(0, 300, 0));
    auto* InB = AddMesh(Vehicle, Cube, FVector(300, 200, 0)); // container (2,3): room b (2 of 3 samples inside)
    auto* InC = AddMesh(Vehicle, Cube, FVector(300, 400, 0)); // container (4,3): room c
    FSCLightAreas::Apply(Vehicle);
    TestEqual(TEXT("six lights"), Vehicle->Lights.Num(), 6);
    TestEqual(TEXT("area-only light in room a: channel 1 only"), Channels(Vehicle->Lights[0]->LightingChannels), 2);
    TestEqual(TEXT("area-only light outside: channel 0 only"), Channels(Vehicle->Lights[1]->LightingChannels), 1);
    TestEqual(TEXT("affects everything: all channels"), Channels(Vehicle->Lights[2]->LightingChannels), 7);
    TestEqual(TEXT("flag absent: all channels"), Channels(Vehicle->Lights[3]->LightingChannels), 7);
    TestEqual(TEXT("area-only light in room b (reached from a and c): channel 2 only"), Channels(Vehicle->Lights[4]->LightingChannels), 4);
    TestEqual(TEXT("area-only light in room c (not reached from a): channel 1, shared with a"),
              Channels(Vehicle->Lights[5]->LightingChannels), 2);
    TestEqual(TEXT("light state records its room"), Vehicle->LightStates[4].AreaRoom, FString(TEXT("b")));
    TestEqual(TEXT("mesh in room b: channel 2"), Channels(InB->LightingChannels), 4);
    TestEqual(TEXT("mesh in room c: channel 1"), Channels(InC->LightingChannels), 2);
    TestEqual(TEXT("world query names the room"), Vehicle->LightRoomAt(FVector(5300, 200, 0)), FString(TEXT("b")));
    TestEqual(TEXT("world query gives the room's channel"), Vehicle->LightChannelAt(FVector(5300, 200, 0)), 2);
    TestEqual(TEXT("world query outside is channel 0"), Vehicle->LightChannelAt(FVector(300, 0, 0)), 0);
    TestTrue(TEXT("state records the flag"), Vehicle->LightStates[0].bAreaOnly && Vehicle->LightStates[1].bAreaOnly &&
                                                  !Vehicle->LightStates[2].bAreaOnly && !Vehicle->LightStates[3].bAreaOnly);
    TestTrue(TEXT("state records the side"), Vehicle->LightStates[0].bInsideArea && !Vehicle->LightStates[1].bInsideArea &&
                                                  Vehicle->LightStates[2].bInsideArea && !Vehicle->LightStates[3].bInsideArea &&
                                                  Vehicle->LightStates[4].bInsideArea && Vehicle->LightStates[5].bInsideArea);
    TestEqual(TEXT("majority of samples inside: channel 1"), Channels(Mostly->LightingChannels), 2);
    TestEqual(TEXT("minority of samples inside: channel 0"), Channels(Hull->LightingChannels), 1);
    TestEqual(TEXT("same mesh, different placement: channel 0"), Channels(Split->LightingChannels), 1);
    TestEqual(TEXT("unsampled mesh inside by its bounds origin"), Channels(UnsampledIn->LightingChannels), 2);
    TestEqual(TEXT("unsampled mesh outside by its bounds origin"), Channels(UnsampledOut->LightingChannels), 1);
    TestEqual(TEXT("environment light reaches every channel"), Channels(HangarLight->LightingChannels), 7);
    TestTrue(TEXT("world query inside"), Vehicle->IsInsideLightArea(FVector(5300, 0, 0)));
    TestFalse(TEXT("world query outside"), Vehicle->IsInsideLightArea(FVector(300, 0, 0)));
    Plain->Destroy();
    Vehicle->Destroy();
    Hangar->Destroy();
    World->DestroyWorld(false);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightRoomChannels, "SCBridge.Lights.RoomChannels",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightRoomChannels::RunTest(const FString&)
{
    const FAuthoredShadowRule AuthoredShadows;
    // Rooms take channel 1 or 2; rooms a light reaches across never share one when the reach graph allows it.
    int32 Conflicts = -1;
    auto Chain = FSCLightAreas::ColorRooms({TEXT("a"), TEXT("b"), TEXT("c")}, {{TEXT("a"), TEXT("b")}, {TEXT("c"), TEXT("b")}}, Conflicts);
    TestEqual(TEXT("chain: a"), Chain.FindRef(TEXT("a")), 1);
    TestEqual(TEXT("chain: b"), Chain.FindRef(TEXT("b")), 2);
    TestEqual(TEXT("chain: c shares a's channel"), Chain.FindRef(TEXT("c")), 1);
    TestEqual(TEXT("chain: no conflicts"), Conflicts, 0);
    auto Cycle = FSCLightAreas::ColorRooms({TEXT("a"), TEXT("b"), TEXT("c")},
                                           {{TEXT("a"), TEXT("b")}, {TEXT("b"), TEXT("c")}, {TEXT("c"), TEXT("a")}}, Conflicts);
    TestEqual(TEXT("odd cycle: one pair must share"), Conflicts, 1);
    TestTrue(TEXT("odd cycle: channels stay 1 or 2"), Cycle.Num() == 3 && Algo::AllOf(Cycle, [](const auto& P) { return P.Value == 1 || P.Value == 2; }));
    auto Apart = FSCLightAreas::ColorRooms({TEXT("a"), TEXT("b")}, {}, Conflicts);
    TestEqual(TEXT("unreached rooms still spread: a"), Apart.FindRef(TEXT("a")), 1);
    TestEqual(TEXT("unreached rooms still spread: b"), Apart.FindRef(TEXT("b")), 2);
    TestEqual(TEXT("unreached rooms: no conflicts"), Conflicts, 0);
    // Weighted odd cycle: the pair with the fewest reaching lights shares a channel (here a-b: 1 + 1 lights).
    TArray<TPair<FString, FString>> Weighted = {{TEXT("a"), TEXT("b")}, {TEXT("b"), TEXT("a")}};
    for (int32 I = 0; I < 5; ++I) Weighted.Add({TEXT("b"), TEXT("c")});
    for (int32 I = 0; I < 9; ++I) Weighted.Add({TEXT("c"), TEXT("a")});
    auto Lightest = FSCLightAreas::ColorRooms({TEXT("a"), TEXT("b"), TEXT("c")}, Weighted, Conflicts);
    TestEqual(TEXT("weighted cycle: the lightest pair shares"), Lightest.FindRef(TEXT("a")), Lightest.FindRef(TEXT("b")));
    TestNotEqual(TEXT("weighted cycle: the heaviest pair is apart"), Lightest.FindRef(TEXT("a")), Lightest.FindRef(TEXT("c")));
    TestEqual(TEXT("weighted cycle: one conflicting pair"), Conflicts, 1);
    auto Self = FSCLightAreas::ColorRooms({TEXT("a")}, {{TEXT("a"), TEXT("a")}}, Conflicts);
    TestEqual(TEXT("a room reaching itself is no conflict"), Conflicts, 0);
    TestEqual(TEXT("single room: channel 1"), Self.FindRef(TEXT("a")), 1);
    return true;
}

namespace
{
double ProbeLux(const UWorld* World, const FVector& Point)
{
    const TArray<FString> Lines = FSCLights::Probe(World, Point, nullptr, 0);
    double Lux = -1;
    if (Lines.Num()) FParse::Value(*Lines[0], TEXT("lux_unshadowed="), Lux);
    return Lux;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightProbeFollowsRenderer, "SCBridge.Lights.ProbeFollowsRenderer",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightProbeFollowsRenderer::RunTest(const FString&)
{
    // The probe's lux is the renderer's law (Astra E1-1..E1-4 review 11): UE's inverse square regularised as 1 / (d^2 + 1 cm^2), the
    // projector near clip in either spot shape, lumens over the square frustum's solid angle. Lights 50 m apart, 10 m radius each.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    const auto Make = [World](UClass* Class, const FVector& At) {
        auto* L = NewObject<ULocalLightComponent>(World, Class);
        L->SetMobility(EComponentMobility::Movable);
        L->IntensityUnits = ELightUnits::Candelas;
        L->Intensity = 100.f;
        L->AttenuationRadius = 1000.f;
        L->SetWorldLocation(At);
        L->RegisterComponentWithWorld(World);
        return L;
    };
    auto* Point = Make(UPointLightComponent::StaticClass(), FVector(0, 0, 0));
    auto* Cone = Cast<USpotLightComponent>(Make(USpotLightComponent::StaticClass(), FVector(5000, 0, 0)));
    Cone->InnerConeAngle = 20.f; Cone->OuterConeAngle = 30.f; Cone->ProjectorNearClip = 50.f;
    auto* Square = Cast<USpotLightComponent>(Make(USpotLightComponent::StaticClass(), FVector(10000, 0, 0)));
    Square->Shape = ESpotLightShape::SquareFrustum; Square->OuterConeAngle = 45.f;
    Square->IntensityUnits = ELightUnits::Lumens; Square->Intensity = 1000.f;
    // Astra fixes-2 review 16: a narrow cone (inner 0, outer 0.5 degrees) in lumens. On its axis the proxy's cone term is 1 (its
    // denominator is the clamped angles' cosine difference, unfloored), and its candela are the component's own conversion
    // (ComputeLightBrightness: lumens over 2 pi (1 - cos), no clamp of the cosine).
    auto* Narrow = Cast<USpotLightComponent>(Make(USpotLightComponent::StaticClass(), FVector(15000, 0, 0)));
    Narrow->InnerConeAngle = 0.f; Narrow->OuterConeAngle = 0.5f;
    Narrow->IntensityUnits = ELightUnits::Lumens; Narrow->Intensity = 1000.f;
    ON_SCOPE_EXIT { Point->UnregisterComponent(); Cone->UnregisterComponent(); Square->UnregisterComponent(); Narrow->UnregisterComponent(); World->DestroyWorld(false); };
    const auto Window = [](double D) { return FMath::Square(1.0 - FMath::Square(FMath::Square(D / 1000.0))); };
    const double NarrowCandela = 1000.0 / (2.0 * UE_DOUBLE_PI * (1.0 - double(Narrow->GetCosHalfConeAngle())));
    TestEqual(TEXT("narrow cone in lumens, on its axis: cone term 1, the component's lumens conversion"), ProbeLux(World, FVector(15100, 0, 0)),
              NarrowCandela * 1e4 / (1e4 + 1) * Window(100), NarrowCandela * 1e-3);
    TestEqual(TEXT("point at 1 cm: 100 cd x 1e4 / (1 + 1)"), ProbeLux(World, FVector(1, 0, 0)), 100.0 * 1e4 / 2.0 * Window(1), 0.1);
    Point->SetDiffuseScale(0.25f);
    TestEqual(TEXT("one quarter diffuse scale gives one quarter of the surface lux"),
        ProbeLux(World, FVector(100, 0, 0)), 25.0 * 1e4 / (1e4 + 1) * Window(100), 0.1);
    Point->SetDiffuseScale(0.f);
    TestEqual(TEXT("zero diffuse scale gives no surface lux"), ProbeLux(World, FVector(100, 0, 0)), 0.0);
    TestEqual(TEXT("cone in front of its near clip: no light"), ProbeLux(World, FVector(5020, 0, 0)), 0.0, 1e-6);
    TestEqual(TEXT("cone behind its near clip: lit"), ProbeLux(World, FVector(5100, 0, 0)), 100.0 * 1e4 / (1e4 + 1) * Window(100), 0.1);
    const double Candela = 1000.0 / USpotLightComponent::GetSquareFrustumSolidAngle(UE_PI / 4);
    TestEqual(TEXT("square in lumens: over the square's solid angle"), ProbeLux(World, FVector(10100, 0, 0)), Candela * 1e4 / (1e4 + 1) * Window(100), 0.1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightComparisonRestorePerWorld, "SCBridge.Lights.ComparisonRestorePerWorld",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightComparisonRestorePerWorld::RunTest(const FString&)
{
    // sc.Lights.ProjectorShape / FalloffModels restore one world without erasing another world's saved lights (Astra E1-1..E1-4
    // review 12): two worlds switched to UE's cone / falloff, the first restored, then the second.
    UWorld* Worlds[2] = {UWorld::CreateWorld(EWorldType::Game, false), UWorld::CreateWorld(EWorldType::Game, false)};
    USpotLightComponent* Spots[2];
    UPointLightComponent* Points[2];
    for (int32 I = 0; I < 2; ++I)
    {
        Spots[I] = NewObject<USpotLightComponent>(Worlds[I]);
        Spots[I]->SetMobility(EComponentMobility::Movable);
        Spots[I]->Shape = ESpotLightShape::SquareFrustum; Spots[I]->LightFunctionAddress = ELightFunctionAddress::Border; Spots[I]->OuterConeAngle = 40.f;
        Spots[I]->RegisterComponentWithWorld(Worlds[I]);
        Points[I] = NewObject<UPointLightComponent>(Worlds[I]);
        Points[I]->SetMobility(EComponentMobility::Movable);
        Points[I]->RangeFade = ELightRangeFade::SquaredLinearTail; Points[I]->RangeFadeFraction = 0.2f;
        Points[I]->RegisterComponentWithWorld(Worlds[I]);
    }
    ON_SCOPE_EXIT { for (int32 I = 0; I < 2; ++I) { Spots[I]->UnregisterComponent(); Points[I]->UnregisterComponent(); Worlds[I]->DestroyWorld(false); } };
    const auto Run = [](const TCHAR* Command, UWorld* World) { IConsoleManager::Get().ProcessUserConsoleInput(Command, *GLog, World); };
    for (UWorld* W : Worlds) { Run(TEXT("sc.Lights.ProjectorShape 0"), W); Run(TEXT("sc.Lights.FalloffModels 0"), W); }
    TestTrue(TEXT("both worlds compare on UE's cone"), Spots[0]->Shape == ESpotLightShape::Cone && Spots[1]->Shape == ESpotLightShape::Cone);
    TestTrue(TEXT("both worlds compare on UE's range window"), Points[0]->RangeFade == ELightRangeFade::Default && Points[1]->RangeFade == ELightRangeFade::Default);
    Run(TEXT("sc.Lights.ProjectorShape 1"), Worlds[0]); Run(TEXT("sc.Lights.FalloffModels 1"), Worlds[0]);
    TestTrue(TEXT("first world restored: square"), Spots[0]->Shape == ESpotLightShape::SquareFrustum && Spots[0]->LightFunctionAddress == ELightFunctionAddress::Border);
    TestTrue(TEXT("second world still compares: cone"), Spots[1]->Shape == ESpotLightShape::Cone);
    Run(TEXT("sc.Lights.ProjectorShape 1"), Worlds[1]); Run(TEXT("sc.Lights.FalloffModels 1"), Worlds[1]);
    TestTrue(TEXT("second world restored: square"), Spots[1]->Shape == ESpotLightShape::SquareFrustum && Spots[1]->LightFunctionAddress == ELightFunctionAddress::Border);
    TestTrue(TEXT("first world restored: tail window"), Points[0]->RangeFade == ELightRangeFade::SquaredLinearTail);
    TestTrue(TEXT("second world restored: tail window"), Points[1]->RangeFade == ELightRangeFade::SquaredLinearTail);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLightFlashlightMapping, "SCBridge.Lights.FlashlightMapping",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLightFlashlightMapping::RunTest(const FString&)
{
    // The player's torch is the game's personal light: a player kit's `flashlights[]` entry (an item's SCItemFlashlightParams,
    // kept verbatim by the exporter) -> FSCFlashlight (the local player's split) -> the spot light every imported light would be
    // (FSCStarEngine light model) shaped as the game's projector with the cookie as its light function. Synthetic values.
    const TCHAR* Entry = TEXT(R"({"entity":"synthetic_item","port":"synthetic_port","params":{"_Type_":"SCItemFlashlightParams",)"
                              R"("localPlayerParams":{"color":{"r":128,"g":64,"b":255},"diffuseMult":3,"attenuationBulbSize":0.02,"distance":12,"fov":70,)"
                              R"("lightCookie":{"path":"textures/synthetic_cookie.tif"}},)"
                              R"("otherParams":{"color":{"r":1,"g":2,"b":3},"diffuseMult":99,"attenuationBulbSize":0.5,"distance":1,"fov":10,)"
                              R"("lightCookie":{"path":"textures/synthetic_other.tif"}}},)"
                              R"("projector_textures":{"textures/synthetic_cookie.tif":"Data/Synthetic/synthetic_cookie.exr"}})");
    const auto Json = [](const FString& Text) { TSharedPtr<FJsonObject> O; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O); return O; };
    FSCFlashlight Light;
    FString Error;
    if (!TestTrue(TEXT("entry parses"), FSCFlashlight::Parse(Json(Entry), Light, Error))) return false;
    TestEqual(TEXT("item"), Light.Entity, FString(TEXT("synthetic_item")));
    TestEqual(TEXT("local player's split, not other viewers'"), double(Light.DiffuseMult), 3.0, 1e-6);
    TestEqual(TEXT("cookie source"), Light.Cookie, FString(TEXT("textures/synthetic_cookie.tif")));
    TestEqual(TEXT("cookie package path from projector_textures"), Light.ProjectorTexture, FString(TEXT("Data/Synthetic/synthetic_cookie.exr")));
    TestTrue(TEXT("SRGB8 colour as authored"), Light.Color == FColor(128, 64, 255));
    FSCFlashlight Bare;
    TestFalse(TEXT("an entry without the local player's split is refused"),
              FSCFlashlight::Parse(Json(TEXT(R"({"entity":"synthetic_bare","params":{"otherParams":{"color":{"r":1,"g":1,"b":1}}}})")), Bare, Error));
    TestTrue(TEXT("the refusal names the item"), Error.Contains(TEXT("synthetic_bare")));

    // The kit keeps flashlights in loadout order and reports the ones it cannot use.
    FSCPlayerKit Kit;
    const FString Scene = FString::Printf(TEXT(R"({"root_entity":{},"player":{"camera_bone":"synthetic_camera","root_motion_bone":"synthetic_root",)"
                                               R"("flashlights":[%s,{"entity":"synthetic_bare","params":{}}]}})"), Entry);
    if (!TestTrue(TEXT("kit parses"), FSCPlayerKit::Parse(Scene, TEXT("Packages/synthetic"), Kit, Error))) return false;
    TestEqual(TEXT("one usable flashlight"), Kit.Flashlights.Num(), 1);
    TestTrue(TEXT("the unusable one is a diagnostic"), Kit.Diagnostics.ContainsByPredicate([](const FString& D) { return D.Contains(TEXT("synthetic_bare")); }));

    // Light model: pi * unit * diffuseMult * (1 + bulb)^2 (no attenuation tweak), radius = distance, half-FOV = fov / 2.
    const double Unit = UE_DOUBLE_PI * FSCStarEngine::Get().SceneUnitNits;
    const FSCLights::FFlashlightSettings S = FSCLights::FlashlightSettings(Light);
    TestEqual(TEXT("candela: the game's point model over the attenuation bulb"), S.Candela, Unit * 3.0 * FMath::Square(1.02), Unit * 1e-6);
    TestEqual(TEXT("radius: distance (cm)"), S.RadiusCm, 1200.0, 1e-3);
    TestEqual(TEXT("bulb (cm)"), S.BulbCm, 2.0, 1e-4);
    TestEqual(TEXT("no tweak: no distance offset"), S.OffsetCm, 0.0, 1e-9);
    TestTrue(TEXT("bulb offset law"), S.bBulbOffset);
    TestEqual(TEXT("projector half-FOV"), S.HalfFovDeg, 35.0, 1e-6);
    TestTrue(TEXT("colour decoded from sRGB"), S.Color.Equals(FLinearColor::FromSRGBColor(FColor(128, 64, 255))));

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    // One light-function material per cookie texture, shared with ship projectors (GoboLightFunction).
    auto* Kitless = World->SpawnActor<ASCVehicle>();
    UTexture2D* Cookie = UTexture2D::CreateTransient(4, 4);
    UMaterialInterface* Function = FSCLights::GoboLightFunction(Kitless, Cookie);
    if (!TestNotNull(TEXT("cookie light function"), Function)) return false;
    TestTrue(TEXT("the cookie's material is shared"), FSCLights::GoboLightFunction(Kitless, Cookie) == Function);
    TestNull(TEXT("no texture: no light function"), FSCLights::GoboLightFunction(Kitless, nullptr));

    // The character's torch takes it, keeps its on / off state, and falls back to the viewer beam without a game light.
    auto* Character = World->SpawnActor<ASCFirstPersonCharacter>();
    if (!TestNotNull(TEXT("character"), Character)) return false;
    USpotLightComponent* Torch = Character->Flashlight;
    TestEqual(TEXT("starts on the fallback"), Character->GetTorchSource(), FString(TEXT("fallback")));
    Character->SetTorch(true);
    Character->SetTorchLight(&Light, Function);
    TestEqual(TEXT("source names the item"), Character->GetTorchSource(), FString(TEXT("game:synthetic_item")));
    TestTrue(TEXT("still on"), Torch->IsVisible());
    TestTrue(TEXT("candela units"), Torch->IntensityUnits == ELightUnits::Candelas);
    TestEqual(TEXT("candela"), double(Torch->Intensity), S.Candela, S.Candela * 1e-5);
    TestEqual(TEXT("attenuation radius"), double(Torch->AttenuationRadius), 1200.0, 1e-3);
    TestEqual(TEXT("source radius is the bulb"), double(Torch->SourceRadius), 2.0, 1e-4);
    TestTrue(TEXT("bulb offset law"), Torch->DistanceAttenuation == ELightDistanceAttenuation::BulbOffset);
    TestTrue(TEXT("forced range fade"), Torch->RangeFade == ELightRangeFade::SquaredLinearTail);
    TestTrue(TEXT("projector: square frustum"), Torch->Shape == ESpotLightShape::SquareFrustum);
    TestEqual(TEXT("projector: half-FOV"), double(Torch->OuterConeAngle), 35.0, 1e-4);
    TestTrue(TEXT("projector: border addressing"), Torch->LightFunctionAddress == ELightFunctionAddress::Border);
    TestTrue(TEXT("projector: the cookie"), Torch->LightFunctionMaterial.Get() == Function);
    TestTrue(TEXT("colour"), Torch->GetLightColor().Equals(S.Color, 0.01f));
    Character->SetTorchLight(nullptr, nullptr);
    TestEqual(TEXT("fallback source"), Character->GetTorchSource(), FString(TEXT("fallback")));
    TestTrue(TEXT("fallback: a cone"), Torch->Shape == ESpotLightShape::Cone);
    TestNull(TEXT("fallback: no light function"), Torch->LightFunctionMaterial.Get());
    TestEqual(TEXT("fallback: viewer candela"), double(Torch->Intensity), double(ASCFirstPersonCharacter::TorchCandelas), 1e-3);
    TestEqual(TEXT("fallback: viewer cone"), double(Torch->OuterConeAngle), double(ASCFirstPersonCharacter::TorchOuterCone), 1e-4);
    TestTrue(TEXT("fallback: UE's distance law"), Torch->DistanceAttenuation == ELightDistanceAttenuation::Default);
    TestTrue(TEXT("still on after the fallback"), Torch->IsVisible());
    Character->Destroy();
    Kitless->Destroy();
    return true;
}
#endif
