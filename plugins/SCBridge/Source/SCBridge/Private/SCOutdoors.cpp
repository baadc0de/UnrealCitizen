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
constexpr const TCHAR* Weathers[] = {TEXT("clear"), TEXT("broken"), TEXT("deck"), TEXT("storm"), TEXT("snow"), TEXT("blizzard")};
constexpr float WeatherExposureBias[] = {0, 0, -0.65f, -1.65f, 0.90f, 1.85f};
constexpr float SnowCover[] = {0, 0, 0, 0, 0.32f, 1.f};
constexpr float SnowFall[] = {0, 0, 0, 0, 0.77f, 1.f};
constexpr float SnowBuildSec = 40.f;
constexpr float SnowMeltSec = 120.f;

float SnowExposure(float Value, float Thin)
{
    constexpr float ThinBias = WeatherExposureBias[uint8(ESCSkyWeather::Snow)];
    constexpr float FullBias = WeatherExposureBias[uint8(ESCSkyWeather::Blizzard)];
    return Value <= Thin ? ThinBias * Value / Thin : FMath::Lerp(ThinBias, FullBias, (Value - Thin) / (1.f - Thin));
}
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
    LastWeatherTimeSec = World.GetTimeSeconds();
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
    Exposure->Settings.bOverride_LocalExposureShadowContrastScale = true;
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

void FSCOutdoors::SetWeather(ESCSkyWeather Weather, bool bLow, TOptional<double> CloudTime, bool bInstant)
{
    SkyState.Clouds.Weather = Weather;
    SkyState.Clouds.bLow = bLow;
    SkyState.Clouds.bDrift = !CloudTime.IsSet();
    SkyState.Clouds.WindKm = CloudTime.Get(0) * FVector2D(0.014, 0.005);
    SkyState.Weather.bLow = bLow;
    if (SkyState.Weather.Wetness <= 0.001f)
    {
        const bool bStorm = Weather == ESCSkyWeather::Storm;
        SkyState.Weather.Drying = bStorm ? 0.f : 1.f;
        SkyState.Weather.RainIntensity = bStorm ? 1.f : 0.f;
    }
    AdvanceWeather(0.0, bInstant);
    Sky.Apply(SkyState); // the next view takes the exposure along
}

void FSCOutdoors::AdvanceWeather(double DeltaSec, bool bInstant)
{
    FSCSkyWeatherState& Surface = SkyState.Weather;
    const ESCSkyWeather Weather = SkyState.Clouds.Weather;
    const bool bRaining = Weather == ESCSkyWeather::Storm;
    const bool bSnow = SnowFall[uint8(Weather)] > 0.f;
    const float Target = SnowCover[uint8(Weather)];
    Surface.SnowIntensity = Surface.bLow ? 0.f : SnowFall[uint8(Weather)];
    Surface.WindCmS = StormWindCmS * (Weather == ESCSkyWeather::Blizzard ? 2.4 : (bSnow ? 0.15 : 1.0));
    Surface.Wetness = bInstant ? float(bRaining) : AdvanceWetness(Surface.Wetness, bRaining, DeltaSec);
    Surface.Drying = bInstant ? float(!bRaining) : AdvanceDrying(Surface.Drying, bRaining, DeltaSec);
    Surface.RainIntensity = bSnow ? 0.f :
        bInstant ? float(bRaining) : AdvanceRainIntensity(Surface.RainIntensity, bRaining, DeltaSec);
    const float SnowSeconds = Surface.SnowAmount < Target ? SnowBuildSec : SnowMeltSec;
    Surface.SnowAmount = Surface.bLow ? 0.f : bInstant ? Target :
        FMath::FInterpConstantTo(Surface.SnowAmount, Target, float(DeltaSec), 1.f / SnowSeconds);

    const float CoverEV = SnowExposure(Surface.SnowAmount, SnowCover[uint8(ESCSkyWeather::Snow)]);
    const float FallEV = SnowExposure(Surface.SnowIntensity, SnowFall[uint8(ESCSkyWeather::Snow)]);
    const float SnowEV = FMath::Lerp(CoverEV, FallEV, 0.30f);
    const float Day = FMath::SmoothStep(-0.09f, 0.26f, float(SkyState.ToSun.Z));
    const float DesiredCloud = bSnow ? 0.f : WeatherExposureBias[uint8(Weather)];
    const float DesiredSnow = FMath::Lerp(FMath::Min(0.05f, SnowEV), SnowEV, Day);
    const bool bHasSnow = bSnow || Surface.SnowAmount > 0.f;
    // Low has no snow, and so none of its bias; the clouds keep theirs.
    const bool bEase = !bInstant && !Surface.bLow && (bHasSnow || bSnowExposureTransition);
    const auto Ease = [&](float Bias, float Desired) {
        return bEase ? FMath::FInterpConstantTo(Bias, Desired, float(DeltaSec), 2.f) : Desired;
    };
    CloudBias = Ease(CloudBias, DesiredCloud);
    SnowBias = Ease(SnowBias, DesiredSnow);
    bSnowExposureTransition = !Surface.bLow &&
        (bHasSnow || !FMath::IsNearlyEqual(CloudBias, DesiredCloud) || !FMath::IsNearlyEqual(SnowBias, DesiredSnow));
    Surface.bNeedsShelter = bRaining || Surface.Wetness > 0.001f || Surface.RainIntensity > 0.001f ||
                            Surface.SnowIntensity > 0.001f || Surface.SnowAmount > 0.001f;
    if (Surface.bNeedsShelter || FSCSkyShelter::GetWetnessOverride().Get(0.f) > 0.001f ||
        FSCSkyPrecip::GetRainOverride().Get(0.f) > 0.001f)
        Surface.WeatherTime += float(DeltaSec);
}

void FSCOutdoors::SetCaptureDriven(bool bDriven)
{
    const AActor* Actor = Ground.Get();
    LastWeatherTimeSec = bDriven ? 0.0 : Actor && Actor->GetWorld() ? Actor->GetWorld()->GetTimeSeconds() : -1.0;
}

void FSCOutdoors::UpdateView(const FVector& Position, bool bImmediateShelter, TOptional<double> CaptureElapsedS)
{
    if (AActor* Actor = Ground.Get(); Actor && Actor->GetWorld())
    {
        // Live weather respects world time dilation. Capture warm-up and streaming holds reuse the same elapsed time.
        const double Now = CaptureElapsedS.Get(Actor->GetWorld()->GetTimeSeconds());
        const double Dt = LastWeatherTimeSec >= 0.0 ? FMath::Max(0.0, Now - LastWeatherTimeSec) : 0.0;
        LastWeatherTimeSec = Now;
        AdvanceWeather(Dt);
        Sky.UpdateWeather(SkyState.Weather);
    }
    Sky.UpdateView(Position, bImmediateShelter);
    ApplyExposure(Position);
}

void FSCOutdoors::ApplyExposure(const FVector& Eye)
{
    if (AActor* Actor = Ground.Get())
        if (auto* Exposure = Actor->FindComponentByClass<UPostProcessComponent>())
        {
            const float Height = FMath::RadiansToDegrees(FMath::Asin(float(SkyState.ToSun.Z)));
            // Metering compensates for the last daylight. Ease that compensation out as the sun sets.
            const float Dusk = 1.f - FMath::SmoothStep(-3.f, 12.f, Height);
            const float ShadowLift = Dusk * FMath::SmoothStep(-4.f, 2.f, Height);
            const float Bias = CloudBias * Sky.CoverAbove(Eye) + SnowBias * Sky.BelowClouds(Eye) - 0.9f * Dusk;
            Exposure->bEnabled = !FMath::IsNearlyZero(Bias) || ShadowLift > 0.f;
            Exposure->Settings.AutoExposureBias = USCViewerSettings::Get()->ExposureBias + Bias;
            Exposure->Settings.LocalExposureShadowContrastScale = 1.f - 0.25f * ShadowLift;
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
    CloudBias = SnowBias = 0.f;
    bSnowExposureTransition = false;
}
