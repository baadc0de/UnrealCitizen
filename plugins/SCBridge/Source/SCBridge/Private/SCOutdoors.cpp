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
    FString Biome;
    return bReleased || FParse::Param(FCommandLine::Get(), TEXT("SCOutdoors")) ||
        (FParse::Value(FCommandLine::Get(), TEXT("SCOutdoors="), Biome) && ParseBiome(Biome).IsSet());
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

float FSCOutdoors::AdvanceWetness(float Current, bool bRaining, double DeltaSec)
{
    const float Dt = float(FMath::Max(0.0, DeltaSec));
    const float Step = bRaining ? (Dt / WetDurationSec) : -(Dt / DryDurationSec);
    return FMath::Clamp(Current + Step, 0.f, 1.f);
}

float FSCOutdoors::AdvanceDrying(float Current, bool bRaining, double DeltaSec)
{
    const float Dt = float(FMath::Max(0.0, DeltaSec));
    const float Step = (bRaining ? -Dt : Dt) / WetDurationSec;
    return FMath::Clamp(Current + Step, 0.f, 1.f);
}

float FSCOutdoors::AdvanceRainIntensity(float Current, bool bRaining, double DeltaSec)
{
    const float Dt = float(FMath::Max(0.0, DeltaSec));
    const float Step = (bRaining ? Dt : -Dt) / RainFadeDurationSec;
    return FMath::Clamp(Current + Step, 0.f, 1.f);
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
    FloorHeight = FloorZ;
    // The air's bottom sphere lies 1 m under the lowest drawn square (docs/07-sky-and-weather.md section 8).
    double MaxBelowCm = 0;
    for (const FSquare& S : Squares) MaxBelowCm = FMath::Max(MaxBelowCm, S.BelowCm);
    SkyState.GroundAboveBottomM = (MaxBelowCm + 100.0) * 0.01;
    SkyState.AltitudeM = -FloorZ * 0.01;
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
    // Preserve wetness and continuous drying/rain blends across weather changes so switching mid-wetness never pops.
    const bool bRaining = (Weather == ESCSkyWeather::Storm);
    const float KeptWetness = SkyState.Weather.Wetness;
    const float KeptDrying = SkyState.Weather.Drying;
    const float KeptRain = SkyState.Weather.RainIntensity;
    const float KeptTime = SkyState.Weather.WeatherTime;
    const bool bAlreadyWet = KeptWetness > 0.001f;
    SkyState.Weather = {};
    SkyState.Weather.bLow = bLow;
    SkyState.Weather.Wetness = KeptWetness;
    SkyState.Weather.Drying = bAlreadyWet ? KeptDrying : (bRaining ? 0.f : 1.f);
    SkyState.Weather.RainIntensity = bAlreadyWet ? KeptRain : (bRaining ? 1.f : 0.f);
    SkyState.Weather.WeatherTime = KeptTime;
    SkyState.Weather.WindCmS = StormWindCmS;
    SkyState.Weather.bNeedsShelter = bRaining || bAlreadyWet || SkyState.Weather.RainIntensity > 0.001f;
    if (AActor* Actor = Ground.Get(); Actor && Actor->GetWorld() && LastWeatherTimeSec < 0.0)
        LastWeatherTimeSec = Actor->GetWorld()->GetTimeSeconds();
    Sky.Apply(SkyState);
    if (AActor* Actor = Ground.Get())
        if (auto* Exposure = Actor->FindComponentByClass<UPostProcessComponent>())
            Exposure->bEnabled = WeatherExposureBias[uint8(Weather)] != 0;
}

void FSCOutdoors::UpdateView(const FVector& Position, bool bImmediateShelter)
{
    if (AActor* Actor = Ground.Get(); Actor && Actor->GetWorld())
    {
        // Use World->GetTimeSeconds() so world time dilation (slomo) scales wetting, drying and ripple/runoff speed.
        const double Now = Actor->GetWorld()->GetTimeSeconds();
        const double Dt = LastWeatherTimeSec >= 0.0 ? FMath::Max(0.0, Now - LastWeatherTimeSec) : 0.0;
        LastWeatherTimeSec = Now;
        const bool bRaining = (SkyState.Clouds.Weather == ESCSkyWeather::Storm);
        SkyState.Weather.Wetness = AdvanceWetness(SkyState.Weather.Wetness, bRaining, Dt);
        SkyState.Weather.Drying = AdvanceDrying(SkyState.Weather.Drying, bRaining, Dt);
        SkyState.Weather.RainIntensity = AdvanceRainIntensity(SkyState.Weather.RainIntensity, bRaining, Dt);
        SkyState.Weather.WindCmS = StormWindCmS;
        if (SkyState.Weather.Wetness > 0.001f || bRaining || FSCSkyShelter::GetWetnessOverride().Get(0.f) > 0.001f ||
            FSCSkyPrecip::GetRainOverride().Get(0.f) > 0.001f)
            SkyState.Weather.WeatherTime += float(Dt);
        SkyState.Weather.bNeedsShelter = bRaining || SkyState.Weather.Wetness > 0.001f || SkyState.Weather.RainIntensity > 0.001f;
        Sky.UpdateWeather(SkyState.Weather);
    }
    Sky.UpdateView(Position, bImmediateShelter);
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
    ClearBiome();
    if (AActor* Actor = Ground.Get(); Actor && Actor->GetWorld() && !Actor->GetWorld()->bIsTearingDown) Actor->Destroy();
    Ground.Reset();
    Sky.Remove();
    SkyState = {};
    LastWeatherTimeSec = -1.0;
}
