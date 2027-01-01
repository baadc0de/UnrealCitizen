#include "SCVolumetricFog.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "SCLights.h"
#include "SCVehicle.h"
#include "SCViewerSettings.h"

namespace
{
// Small positive density keeps the voxelization pass active for the authored primitives.
const FSCVolumetricFogSky IndoorFog{FVector::ZeroVector, 1e-6f, 0.f, 0.65f, 18000.f};
TAutoConsoleVariable<int32> CVarHaze(TEXT("sc.Look.Haze"), 1,
    TEXT("Enable authored local haze and light scattering (0 = off)."));
TAutoConsoleVariable<float> CVarHazeStrength(TEXT("sc.Look.HazeStrength"), 1.f,
    TEXT("Scale authored haze extinction (1 = normal)."));

// Match the existing bay haze and cap the optical depth across larger volumes.
constexpr float FogExtinctionScale = 0.25f;
constexpr float FogMaxOpticalDepth = 2.f;

float HazeStrength()
{
    const float Scale = CVarHazeStrength.GetValueOnGameThread();
    return FMath::IsFinite(Scale) ? FMath::Max(0.f, Scale) : 1.f;
}
}

float FSCFogVolumeAuthored::ExtinctionPerM() const
{
    const double LengthM = FMath::Max(SizeM.GetMax(), UE_DOUBLE_SMALL_NUMBER);
    return float(FMath::Min(double(FMath::Max(0.f, GlobalDensity) * FogExtinctionScale), FogMaxOpticalDepth / LengthM));
}

FVector3f FSCFogVolumeAuthored::RampCoefficients() const
{
    const double InverseSpan = 1. / FMath::Max(DepthRamp.Y - DepthRamp.X, UE_KINDA_SMALL_NUMBER);
    return FVector3f(InverseSpan, -DepthRamp.X * InverseSpan, FMath::Clamp(DepthRamp.Z, 0., 1.));
}

// Shared froxel grid and history while any world uses volumetric fog.
class FSCVolumetricFogCVars
{
public:
    static TSharedRef<FSCVolumetricFogCVars> Hold()
    {
        static TWeakPtr<FSCVolumetricFogCVars> Held;
        auto Instance = Held.Pin();
        if (!Instance) Held = Instance = MakeShared<FSCVolumetricFogCVars>();
        return Instance.ToSharedRef();
    }

    FSCVolumetricFogCVars()
    {
        Visit([](IConsoleVariable& C, float Value, bool bInt) {
            if (bInt) C.Set(int32(Value), ECVF_SetByTemp, Tag());
            else C.Set(Value, ECVF_SetByTemp, Tag());
        });
    }
    ~FSCVolumetricFogCVars()
    {
        if (auto* C = FindGridPixelSize()) C->Unset(ECVF_SetByTemp, Tag());
        Visit([](IConsoleVariable& C, float, bool) { C.Unset(ECVF_SetByTemp, Tag()); });
    }
    UE_NONCOPYABLE(FSCVolumetricFogCVars)

    void SetCoarseGrid(const USCVolumetricFog* Host, bool bCoarse)
    {
        if (bCoarse) CoarseGridHosts.Add(Host);
        else CoarseGridHosts.Remove(Host);

        // The grid is process-wide. Any active low-quality haze takes precedence.
        const int32 Size = CoarseGridHosts.IsEmpty() ? 8 : 16;
        if (GridPixelSize == Size) return;
        GridPixelSize = Size;
        if (auto* C = FindGridPixelSize())
            C->Set(Size, EConsoleVariableFlags(ECVF_SetByTemp | ECVF_Set_ReplaceExistingTag), Tag());
    }

private:
    TSet<const USCVolumetricFog*> CoarseGridHosts;
    int32 GridPixelSize = 0;

    static FName Tag() { return TEXT("SCVolumetricFog"); }
    static IConsoleVariable* FindGridPixelSize()
    {
        return IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricFog.GridPixelSize"));
    }
    template <typename F> static void Visit(F Apply)
    {
        const struct { const TCHAR* Name; float Value; bool bInt; } Settings[] = {
            {TEXT("r.VolumetricFog.GridSizeZ"), 64.f, true},
            {TEXT("r.VolumetricFog.HistoryWeight"), 0.9f, false},
            {TEXT("r.VolumetricFog.DepthDistributionScale"), 32.f, false},
        };
        for (const auto& S : Settings)
            if (auto* C = IConsoleManager::Get().FindConsoleVariable(S.Name)) Apply(*C, S.Value, S.bInt);
    }
};

void USCVolumetricFog::SetSky(TOptional<FSCVolumetricFogSky> Settings)
{
    const bool bSkyChanged = Sky.IsSet() != Settings.IsSet();
    Sky = Settings;
    Refresh(bSkyChanged);
}

UExponentialHeightFogComponent* USCVolumetricFog::GetSkyFog() const
{
    return Sky && Actor.IsValid() ? Actor->GetComponent() : nullptr;
}

void USCFogVolumeComponent::OnRegister()
{
    Super::OnRegister();
    if (UWorld* World = GetWorld(); World && World->IsGameWorld())
        if (USCVolumetricFog* Host = World->GetSubsystem<USCVolumetricFog>()) Host->RegisterVolume(*this);
}

void USCFogVolumeComponent::OnUnregister()
{
    if (UWorld* World = GetWorld(); World && World->IsGameWorld() && !World->bIsTearingDown)
        if (USCVolumetricFog* Host = World->GetSubsystem<USCVolumetricFog>()) Host->UnregisterVolume(*this);
    Super::OnUnregister();
}

void USCVolumetricFog::RegisterVolume(USCFogVolumeComponent& Volume)
{
    Volumes.Add(&Volume);
    const auto& Data = Volume.Authored;
    const UStaticMesh* Mesh = Volume.GetStaticMesh();
    const FVector HalfExtent = Mesh ? Mesh->GetBounds().BoxExtent : FVector::OneVector;
    const FLinearColor Color = (Data.Color * FMath::Exp2(Data.HdrDynamic)).GetClamped();
    const FVector3f Ramp = Data.RampCoefficients();
    const float MaterialData[] = {
        Data.ExtinctionPerM() * HazeStrength(), Data.bEllipsoid ? 1.f : 0.f, Data.SoftEdges, Data.FalloffScale,
        Color.R, Color.G, Color.B, 1.f,
        float(HalfExtent.X), float(HalfExtent.Y), float(HalfExtent.Z), 0.f,
        float(Data.FalloffDirection.X), float(Data.FalloffDirection.Y), float(Data.FalloffDirection.Z), 0.f,
        Ramp.X, Ramp.Y, Ramp.Z, Data.DensityOffset, Data.FalloffShift,
    };
    Volume.SetCustomPrimitiveDataFloatArray(USCFogVolumeComponent::ExtinctionDataIndex, MakeArrayView(MaterialData));
    Volume.SetVisibility(IsHazeEnabled());
    Refresh();
}

void USCVolumetricFog::UnregisterVolume(USCFogVolumeComponent& Volume)
{
    Volumes.Remove(&Volume);
    Refresh();
}

void USCVolumetricFog::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    bLowQuality = USCViewerSettings::Get()->bLowCloudQuality;
    HazeToggle = CVarHaze.AsVariable()->OnChangedDelegate().AddUObject(this, &USCVolumetricFog::RefreshHaze);
    StrengthChanged = CVarHazeStrength.AsVariable()->OnChangedDelegate().AddUObject(this, &USCVolumetricFog::RefreshStrength);
}

void USCVolumetricFog::RefreshStrength(IConsoleVariable*)
{
    const float Scale = HazeStrength();
    for (const auto& Entry : Volumes)
        if (auto* Volume = Entry.Get())
            Volume->SetCustomPrimitiveDataFloat(USCFogVolumeComponent::ExtinctionDataIndex, Volume->Authored.ExtinctionPerM() * Scale);
}

bool USCVolumetricFog::IsHazeEnabled() const
{
    return CVarHaze.GetValueOnGameThread() != 0;
}

void USCVolumetricFog::SetLowQuality(bool bLow)
{
    if (bLowQuality == bLow) return;
    bLowQuality = bLow;
    Refresh();
}

void USCVolumetricFog::RefreshHaze(IConsoleVariable*)
{
    UWorld* World = GetWorld();
    if (!World || !World->IsGameWorld() || World->bIsTearingDown) return;
    const bool bEnabled = IsHazeEnabled();
    for (const auto& Entry : Volumes)
        if (auto* Volume = Entry.Get()) Volume->SetVisibility(bEnabled);
    for (TActorIterator<ASCVehicle> Vehicle(World); Vehicle; ++Vehicle)
        for (const auto& State : Vehicle->LightStates)
            if (ULightComponent* Light = State.Component) FSCLights::ApplyFog(*Light, State, Vehicle->bMegaLightsActive);
    Refresh();
}

void USCVolumetricFog::Refresh(bool bSkyChanged)
{
    UWorld* World = GetWorld();
    const bool bHasHaze = !Volumes.IsEmpty() && IsHazeEnabled();
    if ((!Sky && !bHasHaze) || !World || World->bIsTearingDown)
    {
        Release();
        return;
    }
    if (!Actor.IsValid())
    {
        FActorSpawnParameters Params;
        Params.ObjectFlags |= RF_Transient;
        Params.OverrideLevel = World->PersistentLevel;
        Actor = World->SpawnActor<AExponentialHeightFog>(Params);
        if (!Actor.IsValid()) return;
        CVars = FSCVolumetricFogCVars::Hold();
        UExponentialHeightFogComponent* C = Actor->GetComponent();
        C->bVisibleInRealTimeSkyCaptures = false;
        C->SetVolumetricFog(true);
        C->SetFogMaxOpacity(0.0001f); // Passes the renderer threshold with negligible analytical opacity.
        C->SetFogCutoffDistance(1.f); // The analytical veil ends here, while volumetric fog ignores the cutoff.
        C->SetFogInscatteringColor(FLinearColor::Black);
        C->SetDirectionalInscatteringColor(FLinearColor::Black);
        C->SetSkyAtmosphereAmbientContributionColorScale(FLinearColor::Black);
        C->SetVolumetricFogAlbedo(FColor::White);
        C->SetVolumetricFogExtinctionScale(1.f);
        C->SetVolumetricFogStartDistance(0.f);
        C->SetVolumetricFogNearFadeInDistance(150.f);
    }
    CVars->SetCoarseGrid(this, bHasHaze && bLowQuality);

    // The renderer uses the first visible height fog for volumetrics.
    if (Sky)
    {
        for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
        {
            if (*It == Actor.Get() || !It->GetComponent()->GetVisibleFlag()) continue;
            HiddenMapFog.Add(It->GetComponent());
            It->GetComponent()->SetVisibility(false);
        }
    }
    else RestoreMapFog();

    const FSCVolumetricFogSky& Fog = Sky ? *Sky : IndoorFog;
    if (!Actor->GetActorLocation().Equals(Fog.Origin, 1.0)) Actor->SetActorLocation(Fog.Origin);
    UExponentialHeightFogComponent* C = Actor->GetComponent();
    if (bSkyChanged || (Sky ? !FMath::IsNearlyEqual(C->FogDensity, Fog.Density, 1e-5f) : C->FogDensity != Fog.Density))
        C->SetFogDensity(Fog.Density);
    if (!FMath::IsNearlyEqual(C->FogHeightFalloff, Fog.HeightFalloff, 1e-4f)) C->SetFogHeightFalloff(Fog.HeightFalloff);
    if (!FMath::IsNearlyEqual(C->VolumetricFogScatteringDistribution, Fog.Phase, 1e-4f))
        C->SetVolumetricFogScatteringDistribution(Fog.Phase);
    if (!FMath::IsNearlyEqual(C->VolumetricFogDistance, Fog.DistanceCm, 1.f)) C->SetVolumetricFogDistance(Fog.DistanceCm);
}

void USCVolumetricFog::RestoreMapFog()
{
    for (const auto& Fog : HiddenMapFog)
        if (Fog.IsValid()) Fog->SetVisibility(true);
    HiddenMapFog.Reset();
}

void USCVolumetricFog::Release()
{
    if (UWorld* World = GetWorld(); World && !World->bIsTearingDown)
    {
        if (Actor.IsValid()) Actor->Destroy();
        RestoreMapFog();
    }
    else HiddenMapFog.Reset();
    Actor.Reset();
    if (CVars && !CVars.IsUnique()) CVars->SetCoarseGrid(this, false);
    CVars.Reset();
}

void USCVolumetricFog::Deinitialize()
{
    CVarHaze.AsVariable()->OnChangedDelegate().Remove(HazeToggle);
    CVarHazeStrength.AsVariable()->OnChangedDelegate().Remove(StrengthChanged);
    Release();
    Super::Deinitialize();
}
