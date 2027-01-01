#include "SCSky.h"
#include "SCCloudCoverageData.h"
#include "Async/ParallelFor.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Texture2D.h"
#include "Engine/VolumeTexture.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "RenderCooker/TextureBuildData.h"
#include "UObject/SavePackage.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCClouds, Log, All);

namespace
{
constexpr float LayerBaseKm = 1.5f;
constexpr float LayerHeightKm = 5.f;
constexpr float WeatherTileKm = 96.f;
TAutoConsoleVariable<int32> CVarRainShafts(
    TEXT("sc.Weather.RainShafts"), 1, TEXT("Draw distant rain under the storm clouds."), ECVF_Default);
constexpr int32 WeatherSide = 256;
constexpr int32 NoiseSide = 128;
constexpr TCHAR NoiseAsset[] = TEXT("T_SC_CloudNoise");
constexpr const TCHAR* CoverageAssets[] = {nullptr, TEXT("T_SC_CloudBroken"), TEXT("T_SC_CloudDeck"), TEXT("T_SC_CloudStorm")};
ESCSkyWeather CoverageWeather(ESCSkyWeather Weather)
{
    if (Weather == ESCSkyWeather::Snow) return ESCSkyWeather::Deck;
    if (Weather == ESCSkyWeather::Blizzard) return ESCSkyWeather::Storm;
    return Weather;
}
FString CloudAssetPath(const TCHAR* Name) { return FString(TEXT("/SCBridge/Materials/")) + Name; }

template <typename T> T* LoadCloudTexture(const TCHAR* Name, uint32 Flags = LOAD_None)
{
    const FString Path = CloudAssetPath(Name) + TEXT(".") + Name;
    return LoadObject<T>(nullptr, *Path, nullptr, Flags);
}

FVector2D CloudOffset(const FSCSkyCloudState& State)
{
    if (State.Seed == 0) return State.WindKm;
    FRandomStream Random(State.Seed);
    const double X = Random.GetFraction(), Y = Random.GetFraction();
    return State.WindKm + FVector2D(X, Y) * WeatherTileKm;
}
constexpr float ShadowExtentKm = 12.f;
constexpr float ShadowSnapKm = 3.f;
constexpr TCHAR ShadowSnapSetting[] = TEXT("r.VolumetricCloud.ShadowMap.SnapLength");
constexpr TCHAR ShadowDistanceSetting[] = TEXT("r.VolumetricCloud.ShadowMap.LightDistanceOverride");
constexpr struct { float Sun, Sky, Bounce; } CloudLighting[] = {
    {}, {1.12f, 0.9f, 590.f}, {1.48f, 0.62f, 210.f}, {0.26f, 0.16f, 45.f}};

float ShadowRayStartKm(double RadiusKm, float SunUp, float SnapKm)
{
    const double Up = FMath::Clamp(double(SunUp), 0.0, 1.0);
    const double MapHalfDiagonalKm = 2.0 * ShadowExtentKm * UE_SQRT_2;
    const double RiseKm = LayerBaseKm + LayerHeightKm + SnapKm + MapHalfDiagonalKm * FMath::Sqrt(1.0 - Up * Up);
    // Keep the entire near plane above the shell, including its sunward edge at low elevation.
    const double AlongSun = RadiusKm * Up;
    const double RadiusDifference = RiseKm * (2.0 * RadiusKm + RiseKm);
    return FMath::Max(2.f * ShadowExtentKm, float(RadiusDifference / (FMath::Sqrt(AlongSun * AlongSun + RadiusDifference) + AlongSun)));
}

#if WITH_EDITOR
uint8 Pack(float Value)
{
    return uint8(FMath::RoundToInt(255 * FMath::Clamp(Value, 0.f, 1.f)));
}

// The fixed weathers have the same coverage, base and top channels as the material's weather input.
void FillCoverage(ESCSkyWeather Weather, TArray<FColor>& Cells)
{
    constexpr int32 Side = WeatherSide;
    struct FProfile { float Cover, Contrast, Base, Top, Relief; };
    const FProfile Profiles[] = {{}, {0.49f, 1.45f, 0.06f, 0.62f, 0.46f},
        {0.89f, 0.39f, 0.03f, 0.54f, 0.18f}, {0.95f, 0.24f, 0.02f, 0.88f, 0.23f}};
    const FProfile& Profile = Profiles[uint8(Weather)];
    Cells.SetNumUninitialized(Side * Side);
    FRandomStream Random(0);
    const FVector2D Phase(Random.FRandRange(-256, 256), Random.FRandRange(-256, 256));
    const auto Periodic = [&](FVector2D UV, double Scale) {
        const FVector2D P = UV * Scale + Phase;
        const FVector2D W = UV * UV * (FVector2D(3, 3) - 2 * UV);
        const auto Noise = [&](double X, double Y) { return FMath::PerlinNoise2D(P - FVector2D(X, Y)); };
        return FMath::Lerp(FMath::Lerp(Noise(0, 0), Noise(Scale, 0), W.X),
            FMath::Lerp(Noise(0, Scale), Noise(Scale, Scale), W.X), W.Y);
    };
    for (int32 Y = 0; Y < Side; ++Y)
        for (int32 X = 0; X < Side; ++X)
        {
            const FVector2D UV((X + 0.5) / Side, (Y + 0.5) / Side);
            const float Front = Periodic(UV, 7) + 0.42f * Periodic(UV, 17);
            float Top = Profile.Top + Profile.Relief * Front;
            float Cover = Profile.Cover + Profile.Contrast * Front;
            if (Weather == ESCSkyWeather::Deck)
            {
                const float Banks = 0.55f * Front + 0.65f * Periodic(UV, 21) + 0.27f * Periodic(UV, 37);
                Top += 0.30f * FMath::SmoothStep(-0.02f, 0.34f, Banks) + 0.23f * FMath::SmoothStep(0.16f, 0.42f, Banks);
                Cover -= 0.68f * FMath::SmoothStep(0.30f, 0.62f, -Front);
            }
            Cells[Y * Side + X] = FColor(Pack(Cover),
                Pack(Profile.Base + 0.05f * Periodic(UV, 9)), Pack(Top), 255);
        }
}

class FCellNoise
{
public:
    FCellNoise(int32 InSide, FRandomStream& Random) : Side(InSide)
    {
        for (int32 I = 0; I < Side * Side * Side; ++I)
        {
            const float X = Random.GetFraction(), Y = Random.GetFraction(), Z = Random.GetFraction();
            Points.Emplace(X, Y, Z);
            Gradients.Add(FVector3f(Random.VRand()));
        }
    }

    float Billow(FVector3f P) const
    {
        P *= Side;
        const FIntVector Cell = Floor(P);
        const FVector3f F = P - FVector3f(Cell);
        float Nearest = 3.f;
        for (int32 Z = -1; Z <= 1; ++Z)
            for (int32 Y = -1; Y <= 1; ++Y)
                for (int32 X = -1; X <= 1; ++X)
                {
                    const FIntVector Step(X, Y, Z);
                    Nearest = FMath::Min(Nearest, (FVector3f(Step) + Points[Index(Cell + Step)] - F).SizeSquared());
                }
        return FMath::Max(0.f, 1.f - FMath::Sqrt(Nearest));
    }

    float Gradient(FVector3f P) const
    {
        P *= Side;
        const FIntVector Cell = Floor(P);
        const FVector3f F = P - FVector3f(Cell);
        const FVector3f W = F * F * (FVector3f(3) - F * 2);
        const auto Corner = [&](FIntVector Step) { return Gradients[Index(Cell + Step)] | (F - FVector3f(Step)); };
        const auto Row = [&](int32 Y, int32 Z) { return FMath::Lerp(Corner({0, Y, Z}), Corner({1, Y, Z}), W.X); };
        return FMath::Clamp(0.5f + FMath::Lerp(FMath::Lerp(Row(0, 0), Row(1, 0), W.Y),
            FMath::Lerp(Row(0, 1), Row(1, 1), W.Y), W.Z), 0.f, 1.f);
    }

private:
    static FIntVector Floor(FVector3f P) { return {FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z)}; }
    int32 Index(FIntVector Cell) const
    {
        const int32 Mask = Side - 1;
        return ((Cell.Z & Mask) * Side + (Cell.Y & Mask)) * Side + (Cell.X & Mask);
    }
    int32 Side;
    TArray<FVector3f> Points, Gradients;
};

void FillNoise(FColor* Voxels)
{
    constexpr int32 Side = NoiseSide;
    FRandomStream Random(39517);
    const FCellNoise Broad(4, Random), Middle(8, Random), Fine(16, Random);
    ParallelFor(Side, [&](int32 Z) {
        for (int32 Y = 0; Y < Side; ++Y)
            for (int32 X = 0; X < Side; ++X)
            {
                const FVector3f P = (FVector3f(X, Y, Z) + FVector3f(0.5f)) / Side;
                const float G = Broad.Billow(P), B = Middle.Billow(P);
                const float Billows = 0.57f * G + 0.28f * B + 0.15f * Fine.Billow(P);
                Voxels[(Z * Side + Y) * Side + X] = FColor(
                    Pack(FMath::Lerp(Billows, 1.f, 0.65f * Broad.Gradient(P))), Pack(G), Pack(B), 255);
            }
    });
}

FLinearColor SampleNoise(TConstArrayView<FColor> Voxels, FVector3f UV)
{
    const FVector3f P = UV * NoiseSide - FVector3f(0.5f);
    const FIntVector Cell(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z));
    const FVector3f F = P - FVector3f(Cell);
    const auto Sample = [&](int32 X, int32 Y, int32 Z) {
        constexpr int32 Mask = NoiseSide - 1;
        const int32 I = (((Cell.Z + Z) & Mask) * NoiseSide + ((Cell.Y + Y) & Mask)) * NoiseSide + ((Cell.X + X) & Mask);
        return Voxels[I].ReinterpretAsLinear();
    };
    const auto Row = [&](int32 Y, int32 Z) { return FMath::Lerp(Sample(0, Y, Z), Sample(1, Y, Z), F.X); };
    return FMath::Lerp(FMath::Lerp(Row(0, 0), Row(1, 0), F.Y), FMath::Lerp(Row(0, 1), Row(1, 1), F.Y), F.Z);
}

void BakeShadowMean(USCCloudCoverageData& Data, TConstArrayView<FColor> Voxels)
{
    constexpr int32 Grid = 48, Steps = 24, Angles = USCCloudCoverageData::ShadowAngleCount;
    const FVector2f Directions[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    Data.ShadowTransmittance.SetNumUninitialized(Angles);
    ParallelFor(Angles, [&](int32 Angle) {
        const float SunUp = float(Angle + 1) / Angles;
        const float Slope = FMath::Sqrt(1.f - SunUp * SunUp) / SunUp;
        const float StepDepth = 0.022f * LayerHeightKm * 1000.f / (Steps * SunUp);
        FLinearColor Sum(0, 0, 0, 0);
        // March a tile of slanted rays through the quantized cover, base and top. Use the shadow pass's coarse erosion.
        for (const FVector2f Direction : Directions)
            for (int32 Y = 0; Y < Grid; ++Y)
                for (int32 X = 0; X < Grid; ++X)
                {
                    float Depth = 0.f;
                    const FVector2f Ground = (FVector2f(X + 0.5f, Y + 0.5f) / Grid - FVector2f(0.5f)) * WeatherTileKm;
                    for (int32 I = 0; I < Steps; ++I)
                    {
                        const float Height = (I + 0.5f) / Steps;
                        const float Altitude = LayerBaseKm + Height * LayerHeightKm;
                        const FVector2f XY = Ground + Direction * (Altitude * Slope);
                        const FVector2f Pixel = (XY / WeatherTileKm + FVector2f(0.5f)) * WeatherSide;
                        const FLinearColor Weather = Data.Cells[(FMath::FloorToInt(Pixel.Y) & (WeatherSide - 1)) * WeatherSide +
                            (FMath::FloorToInt(Pixel.X) & (WeatherSide - 1))].ReinterpretAsLinear();
                        const float AboveBase = Height - Weather.G;
                        const float H = FMath::Clamp(AboveBase / FMath::Max(0.04f, Weather.B - Weather.G), 0.f, 1.f);
                        const float Cover = Weather.R * FMath::SmoothStep(0.08f, 0.22f, Weather.R) * FMath::SmoothStep(0.f, 0.04f, AboveBase) *
                            FMath::Lerp(0.64f, 1.f, FMath::SmoothStep(0.f, 0.32f, H)) * (1.f - FMath::SmoothStep(0.34f, 1.f, H));
                        if (Cover <= 0.f) continue;
                        const FVector3f P(XY.X, XY.Y, Altitude);
                        const float Broad = SampleNoise(Voxels, P / 18.8f).R;
                        const float Body = FMath::Clamp((Broad + Cover - 1.f) / FMath::Max(Cover, 0.01f), 0.f, 1.f);
                        if (Body <= 0.1f) continue;
                        const float Medium = SampleNoise(Voxels, P / 5.2f + FVector3f(0.39f, 0.13f, 0.53f)).G;
                        const float Fine = SampleNoise(Voxels, FVector3f(P.Z, P.X, P.Y) / 1.32f + FVector3f(0.23f, 0.71f, 0.39f)).G;
                        const float Erosion = 0.28f * (1.f - Medium) + FMath::Lerp(0.16f, 0.43f, FMath::SmoothStep(0.06f, 0.72f, H)) * (1.f - Fine);
                        Depth += StepDepth * FMath::Clamp((Body - Erosion) / (1.f - Erosion), 0.f, 1.f) * FMath::SmoothStep(0.10f, 0.32f, Body);
                    }
                    Sum += FLinearColor(FMath::Exp(-Depth), FMath::Exp(-Depth * 0.5625f), FMath::Exp(-Depth * 0.25f), FMath::Exp(-Depth * 0.0625f));
                }
        // Keep completely opaque grazing rays in the domain of the logarithm.
        Data.ShadowTransmittance[Angle] = (Sum / float(Grid * Grid * UE_ARRAY_COUNT(Directions))).GetClamped(UE_SMALL_NUMBER, 1.f);
    });
}

template <typename T> T* CloudTextureForBake(const TCHAR* Name)
{
    const FString Path = CloudAssetPath(Name);
    if (auto* Existing = LoadCloudTexture<T>(Name, LOAD_NoWarn | LOAD_Quiet)) return Existing;
    auto* Texture = NewObject<T>(CreatePackage(*Path), Name, RF_Public | RF_Standalone);
    FAssetRegistryModule::AssetCreated(Texture);
    return Texture;
}

bool SaveCloudTexture(UTexture& Texture, int32 Side, int32 Slices, const FColor* Pixels)
{
    Texture.PreEditChange(nullptr);
    Texture.SRGB = false;
    Texture.Filter = TF_Bilinear;
    Texture.CompressionSettings = TC_VectorDisplacementmap;
    Texture.NeverStream = true;
    FTextureBuildData& Build = Texture.GetPartial<FTextureBuildData>();
    Build.MipGenSettings = TMGS_NoMipmaps;
    Build.Source.Init(Side, Side, Slices, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels));
    Texture.PostEditChange();
    UPackage* Package = Texture.GetOutermost();
    const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (UPackage::SavePackage(Package, &Texture, *File, Args)) return true;
    UE_LOGF(LogSCClouds, Error, "Could not save cloud texture %ls", *Texture.GetName());
    return false;
}

void BakeCloudTextures()
{
    TArray<FColor> Voxels;
    Voxels.SetNumUninitialized(NoiseSide * NoiseSide * NoiseSide);
    FillNoise(Voxels.GetData());
    auto* Noise = CloudTextureForBake<UVolumeTexture>(NoiseAsset);
    Noise->AddressMode = TA_Wrap;
    if (!SaveCloudTexture(*Noise, NoiseSide, NoiseSide, Voxels.GetData())) return;
    for (int32 Index = 1; Index < UE_ARRAY_COUNT(CoverageAssets); ++Index)
    {
        auto* Map = CloudTextureForBake<UTexture2D>(CoverageAssets[Index]);
        Map->AddressX = Map->AddressY = TA_Wrap;
        Map->RemoveUserDataOfClass(USCCloudCoverageData::StaticClass());
        auto* Data = NewObject<USCCloudCoverageData>(Map);
        FillCoverage(ESCSkyWeather(Index), Data->Cells);
        BakeShadowMean(*Data, Voxels);
        UE_LOGF(LogSCClouds, Display, "Baked %ls mean shadow transmittance at zenith: %.4f",
            CoverageAssets[Index], Data->ShadowTransmittance.Last().R);
        Map->AddAssetUserData(Data);
        if (!SaveCloudTexture(*Map, WeatherSide, 1, Data->Cells.GetData())) return;
    }
    UE_LOGF(LogSCClouds, Display, "SC_CLOUD_TEXTURES_OK");
}

FAutoConsoleCommand BakeCloudTexturesCommand(TEXT("sc.Cloud.BakeTextures"), TEXT("Bake the fixed cloud textures for cooking."),
    FConsoleCommandDelegate::CreateStatic(&BakeCloudTextures));
#endif
}

// The renderer's ray-length ramp and history apply to the process while a shared sky draws clouds.
class FSCCloudSampling
{
public:
    static TSharedRef<FSCCloudSampling> Hold()
    {
        static TWeakPtr<FSCCloudSampling> Held;
        auto Instance = Held.Pin();
        if (!Instance) Held = Instance = MakeShared<FSCCloudSampling>();
        return Instance.ToSharedRef();
    }

    FSCCloudSampling()
    {
        Visit([](IConsoleVariable& C, float Value) { C.Set(Value, ECVF_SetByTemp, TEXT("SCClouds")); });
    }
    ~FSCCloudSampling()
    {
        Visit([](IConsoleVariable& C, float) { C.Unset(ECVF_SetByTemp, TEXT("SCClouds")); });
    }

    void SetShadowDistance(const FSCSky* Sky, float Distance)
    {
        float& Previous = ShadowDistances.FindOrAdd(Sky);
        if (Previous == Distance) return;
        Previous = Distance;
        UpdateShadowDistance();
    }

    void RemoveShadowDistance(const FSCSky* Sky)
    {
        if (ShadowDistances.Remove(Sky)) UpdateShadowDistance();
    }

private:
    void UpdateShadowDistance()
    {
        float Required = 0.f;
        for (const auto& Entry : ShadowDistances) Required = FMath::Max(Required, Entry.Value);
        if (Required == ShadowDistance) return;
        ShadowDistance = Required;
        if (auto* C = IConsoleManager::Get().FindConsoleVariable(ShadowDistanceSetting))
        {
            if (Required > 0) C->Set(Required, ECVF_SetByTemp, TEXT("SCClouds"));
            else C->Unset(ECVF_SetByTemp, TEXT("SCClouds"));
        }
    }

    template <typename F> static void Visit(F Apply)
    {
        const struct { const TCHAR* Name; float Value; } Settings[] = {
            {TEXT("r.VolumetricCloud.DistanceToSampleMaxCount"), 5.f},
            {TEXT("r.VolumetricCloud.SampleMinCount"), 12.f},
            {ShadowSnapSetting, ShadowSnapKm},
            // A fractional horizon boost makes the ray marcher change its integer sample count as the sun turns.
            {TEXT("r.VolumetricCloud.ShadowMap.RaySampleHorizonMultiplier"), 1.f},
            {TEXT("r.VolumetricRenderTarget.MinimumDistanceKmToEnableReprojection"), 4.f}};
        for (const auto& Setting : Settings)
            if (auto* C = IConsoleManager::Get().FindConsoleVariable(Setting.Name)) Apply(*C, Setting.Value);
    }

    TMap<const FSCSky*, float> ShadowDistances;
    float ShadowDistance = 0.f;
};

void FSCSky::ApplyClouds(const FSCSkyState& State)
{
    const FSCSkyCloudState& Next = State.Clouds;
    UWorld* World = Installed.Get();
    if (!World || !State.bOn || Next.Weather == ESCSkyWeather::Clear)
    {
        RemoveClouds();
        return;
    }

    UVolumetricCloudComponent* Layer = nullptr;
    UMaterialInstanceDynamic* Material = nullptr;
    const bool bNew = !Cloud.IsValid();
    if (bNew)
    {
        RemoveClouds();
        auto* Master = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_Cloud.M_SC_Cloud"));
        UVolumeTexture* Noise = Master ? LoadCloudTexture<UVolumeTexture>(NoiseAsset) : nullptr;
        if (!Noise) return;
        FActorSpawnParameters Params;
        Params.ObjectFlags |= RF_Transient;
        Params.OverrideLevel = World->PersistentLevel;
        Cloud = World->SpawnActor<AActor>(Params);
        if (!Cloud.IsValid()) return;
        Layer = NewObject<UVolumetricCloudComponent>(Cloud.Get(), TEXT("CloudLayer"), RF_Transient);
        Cloud->SetRootComponent(Layer);
        Cloud->AddInstanceComponent(Layer);
        Layer->SetMobility(EComponentMobility::Movable);
        Material = UMaterialInstanceDynamic::Create(Master, Layer);
        Material->SetTextureParameterValue(TEXT("DetailNoise"), Noise);
        Material->SetScalarParameterValue(TEXT("TileKm"), WeatherTileKm);
        Layer->SetLayerBottomAltitude(LayerBaseKm);
        Layer->SetLayerHeight(LayerHeightKm);
        Layer->SetbUsePerSampleAtmosphericLightTransmittance(true);
        Layer->SetGroundAlbedo(FColor(125, 125, 125));
        Layer->TracingMaxDistanceMode = EVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
        CloudSampling = FSCCloudSampling::Hold();
        if (ADirectionalLight* Light = Sun.Get())
        {
            auto* C = CastChecked<UDirectionalLightComponent>(Light->GetLightComponent());
            RestoreCloudSun = [Weak = MakeWeakObjectPtr(C), bCast = bool(C->bCastCloudShadows),
                               Extent = C->CloudShadowExtent, Scale = C->CloudShadowMapResolutionScale,
                               Scattered = C->CloudScatteredLuminanceScale] {
                if (auto* Saved = Weak.Get())
                {
                    Saved->bCastCloudShadows = bCast;
                    Saved->CloudShadowExtent = Extent;
                    Saved->CloudShadowMapResolutionScale = Scale;
                    Saved->CloudScatteredLuminanceScale = Scattered;
                    Saved->MarkRenderStateDirty();
                }
            };
            C->bCastCloudShadows = true;
            C->CloudShadowExtent = ShadowExtentKm;
        }
    }
    else
    {
        Layer = GetCloud();
        Material = CastChecked<UMaterialInstanceDynamic>(Layer->GetMaterial());
    }

    const ESCSkyWeather Coverage = CoverageWeather(Next.Weather);
    const auto& Lighting = CloudLighting[uint8(Coverage)];
    if (bNew || Next.Weather != ShownClouds.Weather)
    {
        Material->SetScalarParameterValue(TEXT("SkyBounce"), Lighting.Sky);
        if (ADirectionalLight* Light = Sun.Get())
        {
            auto* C = CastChecked<UDirectionalLightComponent>(Light->GetLightComponent());
            C->CloudScatteredLuminanceScale = FLinearColor(Lighting.Sun, Lighting.Sun, Lighting.Sun);
            C->MarkRenderStateDirty();
        }
    }
    if (Next.Weather != ShownClouds.Weather)
    {
        auto* Map = LoadCloudTexture<UTexture2D>(CoverageAssets[uint8(Coverage)]);
        auto* Data = Map ? Cast<USCCloudCoverageData>(Map->GetAssetUserDataOfClass(USCCloudCoverageData::StaticClass())) : nullptr;
        if (!Data || Data->Cells.Num() != WeatherSide * WeatherSide) { RemoveClouds(); return; }
        WeatherCoverage = Data;
        Material->SetTextureParameterValue(TEXT("Coverage"), Map);
    }
    if (ShownClouds.Weather == ESCSkyWeather::Clear || Next.bLow != ShownClouds.bLow)
    {
        Layer->SetViewSampleCountScale(Next.bLow ? 0.65f : 2.f);
        Layer->SetTracingMaxDistance(26.f);
        if (ADirectionalLight* Light = Sun.Get())
        {
            auto* C = CastChecked<UDirectionalLightComponent>(Light->GetLightComponent());
            C->CloudShadowMapResolutionScale = Next.bLow ? 0.5f : 1.f;
            C->MarkRenderStateDirty();
        }
    }
    const FMatrix Basis = FRotationMatrix::MakeFromZ(State.Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector));
    const FVector X = Basis.GetUnitAxis(EAxis::X), Y = Basis.GetUnitAxis(EAxis::Y);
    CloudUp = Basis.GetUnitAxis(EAxis::Z);
    Material->SetVectorParameterValue(TEXT("East"), FLinearColor(X.X, X.Y, X.Z, 0));
    Material->SetVectorParameterValue(TEXT("North"), FLinearColor(Y.X, Y.Y, Y.Z, 0));
    const FVector2D Offset = CloudOffset(Next);
    Material->SetVectorParameterValue(TEXT("WindKm"), FLinearColor(Offset.X, Offset.Y, Next.bDrift ? 1 : 0, 0));
    static const auto* Snap = IConsoleManager::Get().FindConsoleVariable(ShadowSnapSetting);
    const float SnapKm = Snap ? FMath::Max(ShadowSnapKm, Snap->GetFloat()) : ShadowSnapKm;
    // Reserve a full snap for the projected shift and texel alignment.
    Material->SetScalarParameterValue(TEXT("ShadowReachKm"), FMath::Max(0.f, ShadowExtentKm - SnapKm));
    const float ShadowSunUp = SunMotion.GetShown().Get(State.ToSun.GetSafeNormal()) | CloudUp;
    const ASkyAtmosphere* Atmosphere = Air.Get();
    const float RadiusKm = Atmosphere ? Atmosphere->GetComponent()->BottomRadius : Layer->PlanetRadius;
    CloudSampling->SetShadowDistance(this, ShadowRayStartKm(RadiusKm, ShadowSunUp, SnapKm));
    Material->SetVectorParameterValue(TEXT("ShadowFillOpticalDepth"), WeatherCoverage->ShadowFill(ShadowSunUp));
    const float SunUp = State.ToSun.GetSafeNormal() | Basis.GetUnitAxis(EAxis::Z);
    const float Daylight = FMath::GetMappedRangeValueClamped(FVector2f(0, 0.55f), FVector2f(0, 1), SunUp);
    Material->SetScalarParameterValue(TEXT("DiffuseBounce"), Daylight * Lighting.Bounce);
    if (bNew)
    {
        Layer->SetMaterial(Material);
        Layer->RegisterComponent();
        UE_LOGF(LogSCClouds, Display, "SKY_CLOUDS installed weather=%d", int32(Next.Weather)); // the nightly viewer check's witness
    }
    ShownClouds = Next;
}

void FSCSky::ApplyRainShafts(const FSCSkyState& State)
{
    if (!Cloud.IsValid() || ShownClouds.Weather != ESCSkyWeather::Storm || ShownClouds.bLow)
    {
        if (UPostProcessComponent* ShaftComponent = RainShafts.Get()) ShaftComponent->DestroyComponent();
        RainShafts.Reset();
        RainShaftMaterial.Reset();
        return;
    }

    if (!RainShafts.IsValid())
    {
        auto* Master = LoadCloudTexture<UMaterialInterface>(TEXT("M_SC_RainShafts"), LOAD_NoWarn | LOAD_Quiet);
        auto* Map = LoadCloudTexture<UTexture2D>(CoverageAssets[uint8(ShownClouds.Weather)]);
        auto* Noise = LoadCloudTexture<UVolumeTexture>(NoiseAsset);
        if (!Master || !Map || !Noise) return;
        auto* ShaftComponent = NewObject<UPostProcessComponent>(Cloud.Get(), NAME_None, RF_Transient);
        auto* Material = UMaterialInstanceDynamic::Create(Master, ShaftComponent);
        Material->SetTextureParameterValue(TEXT("Coverage"), Map);
        Material->SetTextureParameterValue(TEXT("CloudNoise"), Noise);
        ShaftComponent->bUnbound = true;
        ShaftComponent->bEnabled = false;
        ShaftComponent->AddOrUpdateBlendable(Material);
        Cloud->AddInstanceComponent(ShaftComponent);
        ShaftComponent->RegisterComponent();
        RainShafts = ShaftComponent;
        RainShaftMaterial = Material;
    }
    UMaterialInstanceDynamic* Material = RainShaftMaterial.Get();
    if (!Material) return;

    const FMatrix Basis = FRotationMatrix::MakeFromZ(CloudUp);
    const auto SetDir = [Material](FName Name, const FVector& V) {
        Material->SetVectorParameterValue(Name, FLinearColor(V.X, V.Y, V.Z, 0.f));
    };
    const FVector East = Basis.GetUnitAxis(EAxis::X), North = Basis.GetUnitAxis(EAxis::Y);
    SetDir(TEXT("East"), East);
    SetDir(TEXT("North"), North);
    SetDir(TEXT("Up"), CloudUp);
    const FVector2D Offset = CloudOffset(ShownClouds);
    Material->SetVectorParameterValue(TEXT("WindKm"), FLinearColor(Offset.X, Offset.Y, ShownClouds.bDrift ? 1.f : 0.f, 0.f));
    Material->SetScalarParameterValue(TEXT("TileKm"), WeatherTileKm);
    Material->SetScalarParameterValue(TEXT("LayerBaseKm"), LayerBaseKm);
    Material->SetScalarParameterValue(TEXT("LayerHeightKm"), LayerHeightKm);
    const ASkyAtmosphere* Atmosphere = Air.Get();
    const float RadiusKm = Atmosphere ? Atmosphere->GetComponent()->BottomRadius : GetCloud()->PlanetRadius;
    Material->SetVectorParameterValue(TEXT("CloudAltitude"),
        FLinearColor(State.AltitudeM * 0.001, State.GroundAboveBottomM * 0.001, 0.5f / RadiusKm, 0.f));
    Material->SetVectorParameterValue(TEXT("ShaftLight"), CachedSkyAmbient);
    const float SunElevation = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(State.ToSun | CloudUp, -1.0, 1.0)));
    Material->SetScalarParameterValue(TEXT("RainDaylight"), FMath::SmoothStep(-4.f, 2.5f, SunElevation));
    Material->SetScalarParameterValue(TEXT("RainNightExtinction"), 0.45f);
    UpdateRainShafts(State.Weather);
}

void FSCSky::UpdateRainShafts(const FSCSkyWeatherState& Weather)
{
    auto* ShaftComponent = RainShafts.Get();
    auto* Material = RainShaftMaterial.Get();
    if (!ShaftComponent || !Material) return;
    const float Rain = FSCSkyPrecip::GetRainOverride().Get(Weather.RainIntensity);
    ShaftComponent->bEnabled = CVarRainShafts.GetValueOnGameThread() != 0 && !Weather.bLow && Rain > 0.001f;
    if (!ShaftComponent->bEnabled) return;
    Material->SetScalarParameterValue(TEXT("Rain"), Rain);
    const FMatrix Basis = FRotationMatrix::MakeFromZ(CloudUp);
    Material->SetVectorParameterValue(TEXT("RainWind"),
        FLinearColor(Weather.WindCmS | Basis.GetUnitAxis(EAxis::X), Weather.WindCmS | Basis.GetUnitAxis(EAxis::Y), 0.f, 0.f));
}

float FSCSky::BelowClouds(const FVector& Position) const
{
    return 1.0 - FMath::SmoothStep(double(LayerBaseKm), double(LayerBaseKm + LayerHeightKm), Position * 1e-5 | CloudUp);
}

float FSCSky::CoverAbove(const FVector& Position) const
{
    const auto* Data = WeatherCoverage.Get();
    if (!Data) return 0;
    const FMatrix Basis = FRotationMatrix::MakeFromZ(CloudUp);
    const FVector Km = Position * 1e-5;
    FVector2D Offset = CloudOffset(ShownClouds);
    if (ShownClouds.bDrift && Installed.IsValid()) Offset += Installed->GetTimeSeconds() * FVector2D(0.014, 0.005);
    const FVector2D XY(Km | Basis.GetUnitAxis(EAxis::X), Km | Basis.GetUnitAxis(EAxis::Y));
    const FVector2D Pixel = ((XY - Offset) / WeatherTileKm + FVector2D(0.5)) * WeatherSide - FVector2D(0.5);
    const int32 X = FMath::FloorToInt(Pixel.X), Y = FMath::FloorToInt(Pixel.Y);
    const double U = FMath::SmoothStep(0.0, 1.0, Pixel.X - X), V = FMath::SmoothStep(0.0, 1.0, Pixel.Y - Y);
    const double Altitude = Km | CloudUp;
    const auto Weight = [&](int32 I, int32 J) {
        const FColor Cell = Data->Cells[(J & (WeatherSide - 1)) * WeatherSide + (I & (WeatherSide - 1))];
        const double Top = LayerBaseKm + LayerHeightKm * Cell.B / 255.0;
        const double Base = LayerBaseKm + LayerHeightKm * Cell.G / 255.0;
        return FMath::SmoothStep(0.25, 0.7, Cell.R / 255.0) * (1.0 - FMath::SmoothStep(Base, Top, Altitude));
    };
    return FMath::Lerp(FMath::Lerp(Weight(X, Y), Weight(X + 1, Y), U),
        FMath::Lerp(Weight(X, Y + 1), Weight(X + 1, Y + 1), U), V);
}

UVolumetricCloudComponent* FSCSky::GetCloud() const
{
    const AActor* Actor = Cloud.Get();
    return Actor ? Actor->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
}

void FSCSky::RemoveClouds()
{
    if (UWorld* World = Installed.Get(); World && !World->bIsTearingDown)
    {
        if (Cloud.IsValid()) Cloud->Destroy();
        if (RestoreCloudSun) RestoreCloudSun();
    }
    RestoreCloudSun = nullptr;
    Cloud.Reset();
    RainShafts.Reset();
    RainShaftMaterial.Reset();
    WeatherCoverage.Reset();
    if (CloudSampling) CloudSampling->RemoveShadowDistance(this);
    CloudSampling.Reset();
    ShownClouds = {};
}
