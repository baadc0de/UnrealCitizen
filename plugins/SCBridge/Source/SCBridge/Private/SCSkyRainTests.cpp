#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "SCVehicle.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "SCSky.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#if WITH_EDITOR
#include "Materials/MaterialExpressionTextureObject.h" // MaterialBuild, a developer module: not in a game target
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyCanopyRainTest, "SCBridge.Weather.CanopyRain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCSkyCanopyRainTest::RunTest(const FString&)
{
    const UMaterial* Glass = LoadObject<UMaterial>(nullptr, TEXT("/SCBridge/Materials/M_SC_Glass.M_SC_Glass"));
    if (!TestNotNull(TEXT("saved glass master"), Glass)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("CanopyRainTest"));
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    auto* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("test pane mesh"), Plane)) return false;
    const auto Pane = [&](bool bOutside) {
        auto* Mesh = NewObject<UInstancedStaticMeshComponent>(Vehicle);
        Mesh->SetupAttachment(Vehicle->GetRootComponent());
        Mesh->SetStaticMesh(Plane);
        Mesh->SetMaterial(0, const_cast<UMaterial*>(Glass));
        Mesh->SetLightingChannels(bOutside, !bOutside, false);
        Mesh->SetCustomPrimitiveDataFloat(0, bOutside ? 1.f : 0.f);
        Mesh->AddInstance(FTransform(FRotator(0, 0, 40), FVector::ZeroVector));
        Mesh->AddInstance(FTransform(FVector(270, 0, 60)));
        Mesh->RegisterComponent();
        return Mesh;
    };
    const auto* Outer = Pane(true);
    const auto* Inner = Pane(false);
    const auto CPD = [](const UPrimitiveComponent* Mesh, int32 Index) {
        const TArray<float>& Data = Mesh->GetCustomPrimitiveData().Data;
        return Data.IsValidIndex(Index) ? Data[Index] : 0.f;
    };
    FSCSkyShelter Shelter;
    FSCSkyState Storm;
    Storm.Up = FVector(0, 0.6, 0.8);
    Storm.Weather.Wetness = 0.8f;
    Storm.Weather.RainIntensity = 1.f;
    Storm.Weather.SkyAmbient = FLinearColor(12.f, 14.f, 16.f, 0.f);
    Shelter.Apply(*World, Storm);
    Shelter.UpdateView(FVector(0, 0, 200), 1.0, true);
    Shelter.UpdateView(FVector(0, 0, 200), 2.0, true);
    auto* RainDepth = Shelter.GetCapture();
    if (!TestNotNull(TEXT("particle shelter capture"), RainDepth)) return false;
    const auto Captures = TInlineComponentArray<USceneCaptureComponent2D*>(RainDepth->GetOwner());
    const auto* CanopyDepth = Captures.FindByPredicate([RainDepth](const USceneCaptureComponent2D* Capture) {
        return Capture != RainDepth;
    });
    if (!TestNotNull(TEXT("glass has a separate opaque shelter depth"), CanopyDepth)) return false;
    TestEqual(TEXT("wet pane capture excludes glazing proxies"), (*CanopyDepth)->HiddenComponents.Num(), Shelter.GetGlassProxyCount());
    TestEqual(TEXT("wet pane capture writes the bound canopy target"), GetNameSafe((*CanopyDepth)->TextureTarget), FString(TEXT("RT_SC_CanopyShelter")));
    TestTrue(TEXT("the exterior instances receive a pane axis"), CPD(Outer, 32) > 0);
    TestEqual(TEXT("the interior instances receive no pane axis"), CPD(Inner, 32), 0.f);
    TestTrue(TEXT("stationary flow is written in world space for each pane instance to project"),
        FMath::IsNearlyEqual(CPD(Outer, 29), -0.6f) && FMath::IsNearlyEqual(CPD(Outer, 30), -0.8f));
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    if (!TestNotNull(TEXT("weather collection"), Mpc)) return false;
    auto* Inst = World->GetParameterCollectionInstance(Mpc);
    Storm.Weather.RainIntensity = 0.f;
    Shelter.UpdateWeather(*World, Storm.Weather);
    float Wet = 0.f;
    Inst->GetScalarParameterValue(TEXT("CanopyWetness"), Wet);
    TestTrue(TEXT("glass stays wet after airborne rain ends"), Wet > 0);
    FLinearColor Ambient = FLinearColor::Black;
    Inst->GetVectorParameterValue(TEXT("WeatherSkyAmbient"), Ambient);
    TestEqual(TEXT("wet shelter writes sky light with no particle field"), Ambient, Storm.Weather.SkyAmbient);
    Storm.Weather.bLow = true;
    Shelter.UpdateWeather(*World, Storm.Weather);
    Inst->GetScalarParameterValue(TEXT("CanopyWetness"), Wet);
    TestEqual(TEXT("Low removes canopy water"), Wet, 0.f);
#if WITH_EDITOR
    const auto& Expressions = Glass->GetPartial<FMaterialBuildData>().GetExpressionCollection().Expressions;
    const auto* Canopy = Expressions.FindByPredicate([](const UMaterialExpression* Expr) {
        const auto* Custom = Cast<UMaterialExpressionCustom>(Expr);
        return Custom && Custom->Code.Contains(TEXT("OutWater = 0"));
    });
    if (!TestNotNull(TEXT("saved glass includes canopy rain"), Canopy)) return false;
    const auto* CanopyExpression = CastChecked<UMaterialExpressionCustom>(*Canopy);
    const FString& Code = CanopyExpression->Code;
    TestTrue(TEXT("dry, inner and Low panes branch before the shelter sample"),
        Code.Find(TEXT("|| Active <= 0.5 || Axis < 0.5")) < Code.Find(TEXT("Shelter.SampleLevel")) &&
        Code.Contains(TEXT("if (depth - roof > Bias) return 0")));
    TestTrue(TEXT("saved shelter uses each pixel height"), Code.Contains(TEXT("float depth = Top - dot(Rel, Up)")));
    const auto* ShelterInput = CanopyExpression->Inputs.FindByPredicate([](const FCustomInput& Input) {
        return Input.InputName == TEXT("Shelter");
    });
    const auto* ShelterTexture = ShelterInput ? Cast<UMaterialExpressionTextureObject>(ShelterInput->Input.Expression) : nullptr;
    TestTrue(TEXT("the saved glass reads the opaque canopy target"),
        ShelterTexture && GetNameSafe(ShelterTexture->Texture) == TEXT("RT_SC_CanopyShelter"));
    const int32 Derivative = Code.Find(TEXT("ddx(Local)"));
    TestTrue(TEXT("instance derivatives precede divergent decisions and are projected afterwards"),
        Derivative != INDEX_NONE && Derivative < Code.Find(TEXT("if (Amount")) &&
        !Code.Contains(TEXT("ddx(p)")) && Code.Contains(TEXT("GetWorldToInstance(Parameters)")));
    const auto* Beads = CanopyExpression->Inputs.FindByPredicate([](const FCustomInput& Input) {
        return Input.InputName == TEXT("Beads");
    });
    const auto* Atlas = Beads ? Cast<UMaterialExpressionTextureObject>(Beads->Input.Expression) : nullptr;
    TestTrue(TEXT("canopy samples the generated lens atlas after the roof check"),
        Atlas && GetNameSafe(Atlas->Texture) == TEXT("T_SC_CanopyBeads") &&
        Code.Find(TEXT("Beads.Sample")) > Code.Find(TEXT("if (depth - roof > Bias) return 0")));
    const int32 TrimGuard = Code.Find(TEXT("if (clearance < 25) return float4(0, 0, 0, paneWet)"));
    TestTrue(TEXT("trim close behind the glass suppresses wet optics"),
        TrimGuard != INDEX_NONE && TrimGuard < Code.Find(TEXT("Beads.Sample")));
#endif
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyRainShaftsTest, "SCBridge.Weather.RainShafts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCSkyRainShaftsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("RainShaftsTest"));
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    FSCSky Sky;
    Sky.Install(*World);
    FSCSkyState Storm;
    Storm.Clouds.Weather = ESCSkyWeather::Storm;
    Storm.AltitudeM = 2400;
    Storm.Weather.RainIntensity = 0.7f;
    Storm.ToSun = FVector(1, 0, 0.02).GetSafeNormal();
    Sky.Apply(Storm);
    auto* Cloud = Sky.GetCloud();
    if (!TestNotNull(TEXT("storm cloud"), Cloud)) return false;
    auto* Entry = Cloud->GetOwner()->FindComponentByClass<UPostProcessComponent>();
    if (!TestNotNull(TEXT("cloud owns the rain post process"), Entry)) return false;
    const auto& Blendables = Entry->Settings.WeightedBlendables.Array;
    if (!TestEqual(TEXT("storm registers a single rain blendable"), Blendables.Num(), 1)) return false;
    auto* Material = Cast<UMaterialInstanceDynamic>(Blendables[0].Object.Get());
    if (!TestNotNull(TEXT("live shaft material"), Material)) return false;
    TestTrue(TEXT("storm enables shaft rendering"), Entry->bEnabled);
#if WITH_EDITOR
    const auto& Expressions = Material->GetMaterial()->GetPartial<FMaterialBuildData>().GetExpressionCollection().Expressions;
    TestTrue(TEXT("the active blendable clips rain to visible air below the deck"),
        Expressions.ContainsByPredicate([](const UMaterialExpression* Expr) {
            const auto* Custom = Cast<UMaterialExpressionCustom>(Expr);
            return Custom && Custom->Code.Contains(TEXT("underDeck")) &&
                Custom->Code.Contains(TEXT("rainEnd - rainStart")) && Custom->Code.Contains(TEXT("farFade"));
        }));
#endif
    TestEqual(TEXT("rain intensity drives the blendable"), Material->K2_GetScalarParameterValue(TEXT("Rain")), 0.7f);
    TestEqual(TEXT("ray heights use the live origin altitude"), Material->K2_GetVectorParameterValue(TEXT("CloudAltitude")).R, 2.4f);
    TestEqual(TEXT("the post process uses the storm coverage map"),
        GetNameSafe(Material->K2_GetTextureParameterValue(TEXT("Coverage"))), FString(TEXT("T_SC_CloudStorm")));
    const FLinearColor Sunset = Material->K2_GetVectorParameterValue(TEXT("ShaftLight"));
    TestTrue(TEXT("low sun transmits warm light"), Sunset.R > Sunset.B);
    Storm.ToSun = -FVector::UpVector;
    Sky.Apply(Storm);
    TestEqual(TEXT("night suppresses daylight scattering"), Material->K2_GetScalarParameterValue(TEXT("RainDaylight")), 0.f);
    TestEqual(TEXT("night extinction is bounded"), Material->K2_GetScalarParameterValue(TEXT("RainNightExtinction")), 0.45f);
    Storm.Weather.RainIntensity = 0;
    Sky.UpdateWeather(Storm.Weather);
    TestFalse(TEXT("dry disables the actual post process"), Entry->bEnabled);
    Storm.Clouds.bLow = true;
    Sky.Apply(Storm);
    if (auto* LowCloud = Sky.GetCloud())
        TestNull(TEXT("Low detaches the rain blendable"), LowCloud->GetOwner()->FindComponentByClass<UPostProcessComponent>());
    return true;
}

#endif
