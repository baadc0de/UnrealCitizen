#include "SCVolumetricFog.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace
{
// Small positive density keeps the voxelization pass active for the authored primitives.
const FSCVolumetricFogSky IndoorFog{FVector::ZeroVector, 1e-6f, 0.f, 0.65f, 18000.f};
}

// Froxel grid and history for crisp near-ship volumetric shafts while a world uses volumetric fog.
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
        Visit([](IConsoleVariable& C, float, bool) { C.Unset(ECVF_SetByTemp, Tag()); });
    }
    UE_NONCOPYABLE(FSCVolumetricFogCVars)

private:
    static FName Tag() { return TEXT("SCVolumetricFog"); }
    template <typename F> static void Visit(F Apply)
    {
        const struct { const TCHAR* Name; float Value; bool bInt; } Settings[] = {
            {TEXT("r.VolumetricFog.GridPixelSize"), 8.f, true},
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
    Sky = Settings;
    Refresh();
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
    Refresh();
}

void USCVolumetricFog::UnregisterVolume(USCFogVolumeComponent& Volume)
{
    Volumes.Remove(&Volume);
    Refresh();
}

void USCVolumetricFog::Refresh()
{
    UWorld* World = GetWorld();
    if ((!Sky && Volumes.IsEmpty()) || !World || World->bIsTearingDown)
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

    const FSCVolumetricFogSky& Fog = Sky ? *Sky : IndoorFog;
    if (!Actor->GetActorLocation().Equals(Fog.Origin, 1.0)) Actor->SetActorLocation(Fog.Origin);
    UExponentialHeightFogComponent* C = Actor->GetComponent();
    if (Sky ? !FMath::IsNearlyEqual(C->FogDensity, Fog.Density, 1e-5f) : C->FogDensity != Fog.Density)
        C->SetFogDensity(Fog.Density);
    if (!FMath::IsNearlyEqual(C->FogHeightFalloff, Fog.HeightFalloff, 1e-4f)) C->SetFogHeightFalloff(Fog.HeightFalloff);
    if (!FMath::IsNearlyEqual(C->VolumetricFogScatteringDistribution, Fog.Phase, 1e-4f))
        C->SetVolumetricFogScatteringDistribution(Fog.Phase);
    if (!FMath::IsNearlyEqual(C->VolumetricFogDistance, Fog.DistanceCm, 1.f)) C->SetVolumetricFogDistance(Fog.DistanceCm);
}

void USCVolumetricFog::Release()
{
    if (UWorld* World = GetWorld(); World && !World->bIsTearingDown && Actor.IsValid()) Actor->Destroy();
    Actor.Reset();
    CVars.Reset();
}

void USCVolumetricFog::Deinitialize()
{
    Release();
    Super::Deinitialize();
}

