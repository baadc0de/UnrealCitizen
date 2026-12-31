// FSCOutdoors: the ground of the place "Outdoors" and its sky.
#include "SCOutdoors.h"
#include "SCViewerSettings.h"
#include "Components/BoxComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCOutdoors, Log, All);

namespace
{
// Squares around the ship, each under the one before it: one square to the horizon would be two triangles of 300 km, and their
// depth is too coarse at the ship's gear. The last one ends beyond the horizon of the air's round body for a camera up to 7 km high.
struct FSquare { double SizeM, BelowCm; };
constexpr FSquare Squares[] = {{400, 0}, {4000, 3}, {40000, 15}, {300000, 80}};
constexpr const TCHAR* Weathers[] = {TEXT("clear"), TEXT("broken"), TEXT("deck"), TEXT("storm")};
constexpr float WeatherExposureBias[] = {0, 0, -0.65f, -1.65f};
}

bool FSCOutdoors::IsListed()
{
    return bReleased || FParse::Param(FCommandLine::Get(), TEXT("SCOutdoors"));
}
bool FSCOutdoors::Is(const FString& Environment)
{
    return Environment.Equals(Id, ESearchCase::IgnoreCase);
}
FString FSCOutdoors::Restorable(const FString& Saved, bool bListed)
{
    return Is(Saved) && !bListed ? FString(USCViewerSettings::DefaultEnvironment) : Saved;
}
FVector FSCOutdoors::ToSun(float Height, float Heading)
{
    return FRotator(Height, Heading, 0).Vector();
}

const TCHAR* FSCOutdoors::WeatherId(ESCSkyWeather Weather)
{
    return Weathers[uint8(Weather)];
}

TOptional<ESCSkyWeather> FSCOutdoors::ParseWeather(const FString& Name)
{
    for (uint8 I = 0; I < UE_ARRAY_COUNT(Weathers); ++I)
        if (Name.Equals(Weathers[I], ESearchCase::IgnoreCase)) return ESCSkyWeather(I);
    return {};
}

void FSCOutdoors::Enter(UWorld& World, double FloorZ)
{
    Leave();
    const double Start = FPlatformTime::Seconds();
    Sky.Install(World);
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.OverrideLevel = World.PersistentLevel;
    AActor* Actor = World.SpawnActor<AActor>(Params);
    if (!Actor) return;
    Ground = Actor;
    auto Add = [Actor](USceneComponent* C, const FVector& At) {
        if (!Actor->GetRootComponent()) Actor->SetRootComponent(C);
        else C->SetupAttachment(Actor->GetRootComponent());
        C->SetWorldLocation(At);
        C->RegisterComponent();
        Actor->AddInstanceComponent(C);
    };
    // One box carries feet and stops the camera; the squares are only drawn.
    constexpr double Depth = 1000;
    auto* Solid = NewObject<UBoxComponent>(Actor, TEXT("Solid"), RF_Transient);
    const double Half = Squares[UE_ARRAY_COUNT(Squares) - 1].SizeM * 50;
    Solid->InitBoxExtent(FVector(Half, Half, Depth / 2));
    Solid->SetCollisionProfileName(TEXT("BlockAll"));
    Solid->SetCanEverAffectNavigation(false);
    Add(Solid, FVector(0, 0, FloorZ - Depth / 2));
    auto* Exposure = NewObject<UPostProcessComponent>(Actor, TEXT("WeatherExposure"), RF_Transient);
    Exposure->bUnbound = true;
    Exposure->bEnabled = false;
    Exposure->Priority = 100;
    Exposure->Settings.bOverride_AutoExposureBias = true;
    Add(Exposure, FVector(0, 0, FloorZ));
    UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")); // one metre
    UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_Outdoors.M_SC_Outdoors"));
    for (const FSquare& S : Squares)
    {
        auto* C = NewObject<UStaticMeshComponent>(Actor, NAME_None, RF_Transient);
        C->SetStaticMesh(Mesh);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->SetCastShadow(false); // nothing is under it
        C->SetWorldScale3D(FVector(S.SizeM)); // the height too, though the square has none: with 1 there the largest one's normal points down
        if (Material)
        {
            UMaterialInstanceDynamic* Own = UMaterialInstanceDynamic::Create(Material, C);
            Own->SetScalarParameterValue(TEXT("SizeM"), float(S.SizeM));
            C->SetMaterial(0, Own);
        }
        Add(C, FVector(0, 0, FloorZ - S.BelowCm));
    }
    UE_LOGF(LogSCOutdoors, Display, "OUTDOORS entered mesh=%d material=%d ms=%.1f", Mesh != nullptr, Material != nullptr,
           (FPlatformTime::Seconds() - Start) * 1000);
}

void FSCOutdoors::SetSun(float Height, float Heading)
{
    SkyState.ToSun = ToSun(Height, Heading);
    Sky.Apply(SkyState);
}

void FSCOutdoors::SetWeather(ESCSkyWeather Weather, bool bLow, TOptional<double> CloudTime)
{
    SkyState.Clouds.Weather = Weather;
    SkyState.Clouds.bLow = bLow;
    SkyState.Clouds.bDrift = !CloudTime.IsSet();
    SkyState.Clouds.WindKm = CloudTime.Get(0) * FVector2D(0.014, 0.005);
    // Ask the sky for a shelter height picture only in wet/precipitating weathers; dry presets keep capture and MPC_SCWeather off.
    SkyState.Weather = {};
    SkyState.Weather.bNeedsShelter = (Weather == ESCSkyWeather::Storm);
    SkyState.Weather.bLow = bLow;
    Sky.Apply(SkyState);
    if (AActor* Actor = Ground.Get())
        if (auto* Exposure = Actor->FindComponentByClass<UPostProcessComponent>())
            Exposure->bEnabled = WeatherExposureBias[uint8(Weather)] != 0;
}

void FSCOutdoors::UpdateView(const FVector& Position)
{
    Sky.UpdateView(Position);
    const float Bias = WeatherExposureBias[uint8(SkyState.Clouds.Weather)];
    if (Bias == 0) return;
    if (AActor* Actor = Ground.Get())
        if (auto* Exposure = Actor->FindComponentByClass<UPostProcessComponent>())
        {
            Exposure->Settings.AutoExposureBias = USCViewerSettings::Get()->ExposureBias + Bias;
            Exposure->BlendWeight = Sky.CoverAbove(Position);
        }
}

void FSCOutdoors::Leave()
{
    if (AActor* Actor = Ground.Get(); Actor && Actor->GetWorld() && !Actor->GetWorld()->bIsTearingDown) Actor->Destroy();
    Ground.Reset();
    Sky.Remove();
    SkyState = {};
}
