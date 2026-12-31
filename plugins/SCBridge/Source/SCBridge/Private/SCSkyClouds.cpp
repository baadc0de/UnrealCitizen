#include "SCSky.h"
#include "Async/ParallelFor.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Texture2D.h"
#include "Engine/VolumeTexture.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"

namespace
{
constexpr float LayerBaseKm = 1.5f;
constexpr float LayerHeightKm = 5.f;
constexpr float WeatherTileKm = 96.f;
constexpr int32 WeatherSide = 256;
constexpr float ShadowExtentKm = 12.f;
constexpr struct { float Sun, Sky, Bounce; } CloudLighting[] = {
    {}, {1.12f, 0.9f, 590.f}, {1.48f, 0.62f, 210.f}, {0.26f, 0.16f, 45.f}};

uint8 Pack(float Value)
{
    return uint8(FMath::RoundToInt(255 * FMath::Clamp(Value, 0.f, 1.f)));
}

// The fixed weathers have the same coverage, base and top channels as the material's weather input.
UTexture2D* MakeCoverage(ESCSkyWeather Weather, int32 Seed, TArray<FColor>& Cells)
{
    constexpr int32 Side = WeatherSide;
    struct FProfile { float Cover, Contrast, Base, Top, Relief; };
    const FProfile Profiles[] = {{}, {0.49f, 1.45f, 0.06f, 0.62f, 0.46f},
        {0.89f, 0.39f, 0.03f, 0.54f, 0.18f}, {0.95f, 0.24f, 0.02f, 0.88f, 0.23f}};
    const FProfile& Profile = Profiles[uint8(Weather)];
    UTexture2D* Map = UTexture2D::CreateTransient(Side, Side, PF_B8G8R8A8);
    if (!Map) return nullptr;
    Map->SRGB = false;
    Map->Filter = TF_Bilinear;
    Map->AddressX = Map->AddressY = TA_Wrap;
    Cells.SetNumUninitialized(Side * Side);
    FRandomStream Random(Seed);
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
    auto& Bulk = Map->GetPlatformData()->Mips[0].BulkData;
    FMemory::Memcpy(Bulk.Lock(LOCK_READ_WRITE), Cells.GetData(), Cells.Num() * sizeof(FColor));
    Bulk.Unlock();
    Map->UpdateResource();
    return Map;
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

UVolumeTexture* DetailNoise()
{
    static TWeakObjectPtr<UVolumeTexture> Cached;
    if (Cached.IsValid()) return Cached.Get();
    constexpr int32 Side = 128;
    UVolumeTexture* Texture = UVolumeTexture::CreateTransient(Side, Side, Side, PF_B8G8R8A8);
    if (!Texture) return nullptr;
    Texture->SRGB = false;
    Texture->Filter = TF_Bilinear;
    Texture->AddressMode = TA_Wrap;
    auto& Bulk = Texture->GetPlatformData()->Mips[0].BulkData;
    auto* Voxels = static_cast<FColor*>(Bulk.Lock(LOCK_READ_WRITE));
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
    Bulk.Unlock();
    Texture->UpdateResource();
    Cached = Texture;
    return Texture;
}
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

private:
    template <typename F> static void Visit(F Apply)
    {
        const struct { const TCHAR* Name; float Value; } Settings[] = {
            {TEXT("r.VolumetricCloud.DistanceToSampleMaxCount"), 5.f},
            {TEXT("r.VolumetricCloud.SampleMinCount"), 12.f},
            {TEXT("r.VolumetricCloud.ShadowMap.SnapLength"), 3.f},
            {TEXT("r.VolumetricRenderTarget.MinimumDistanceKmToEnableReprojection"), 4.f}};
        for (const auto& Setting : Settings)
            if (auto* C = IConsoleManager::Get().FindConsoleVariable(Setting.Name)) Apply(*C, Setting.Value);
    }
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
        UVolumeTexture* Noise = Master ? DetailNoise() : nullptr;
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

    const auto& Lighting = CloudLighting[uint8(Next.Weather)];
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
    if (Next.Weather != ShownClouds.Weather || Next.Seed != ShownClouds.Seed)
    {
        auto* Map = MakeCoverage(Next.Weather, Next.Seed, WeatherCells);
        if (!Map) { RemoveClouds(); return; }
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
    const FVector LightDirection = ToSun.Get(State.ToSun);
    Material->SetVectorParameterValue(TEXT("East"), FLinearColor(X.X, X.Y, X.Z, 0));
    Material->SetVectorParameterValue(TEXT("North"), FLinearColor(Y.X, Y.Y, Y.Z, 0));
    Material->SetVectorParameterValue(TEXT("WindKm"), FLinearColor(Next.WindKm.X, Next.WindKm.Y, Next.bDrift ? 1 : 0, 0));
    Material->SetVectorParameterValue(TEXT("ShadowSun"), FLinearColor(LightDirection.X, LightDirection.Y, LightDirection.Z, 0));
    Material->SetVectorParameterValue(TEXT("ShadowUp"), FLinearColor(CloudUp.X, CloudUp.Y, CloudUp.Z, 0));
    const float SunUp = State.ToSun.GetSafeNormal() | Basis.GetUnitAxis(EAxis::Z);
    const float Daylight = FMath::GetMappedRangeValueClamped(FVector2f(0, 0.55f), FVector2f(0, 1), SunUp);
    Material->SetScalarParameterValue(TEXT("DiffuseBounce"), Daylight * Lighting.Bounce);
    if (bNew)
    {
        Layer->SetMaterial(Material);
        Layer->RegisterComponent();
    }
    ShownClouds = Next;
}

float FSCSky::CoverAbove(const FVector& Position) const
{
    if (WeatherCells.IsEmpty()) return 0;
    const FMatrix Basis = FRotationMatrix::MakeFromZ(CloudUp);
    const FVector Km = Position * 1e-5;
    FVector2D Offset = ShownClouds.WindKm;
    if (ShownClouds.bDrift && Installed.IsValid()) Offset += Installed->GetTimeSeconds() * FVector2D(0.014, 0.005);
    const FVector2D XY(Km | Basis.GetUnitAxis(EAxis::X), Km | Basis.GetUnitAxis(EAxis::Y));
    const FVector2D Pixel = ((XY - Offset) / WeatherTileKm + FVector2D(0.5)) * WeatherSide - FVector2D(0.5);
    const int32 X = FMath::FloorToInt(Pixel.X), Y = FMath::FloorToInt(Pixel.Y);
    const double U = FMath::SmoothStep(0.0, 1.0, Pixel.X - X), V = FMath::SmoothStep(0.0, 1.0, Pixel.Y - Y);
    const double Altitude = Km | CloudUp;
    const auto Weight = [&](int32 I, int32 J) {
        const FColor Cell = WeatherCells[(J & (WeatherSide - 1)) * WeatherSide + (I & (WeatherSide - 1))];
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
    WeatherCells.Reset();
    CloudSampling.Reset();
    ShownClouds = {};
}
