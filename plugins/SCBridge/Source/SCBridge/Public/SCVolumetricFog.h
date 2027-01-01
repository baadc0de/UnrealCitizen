#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Subsystems/WorldSubsystem.h"
#include "SCVolumetricFog.generated.h"

class AExponentialHeightFog;
class IConsoleVariable;
class UExponentialHeightFogComponent;

USTRUCT()
struct SCBRIDGE_API FSCFogVolumeAuthored
{
    GENERATED_BODY()

    UPROPERTY() FVector SizeM = FVector::ZeroVector;
    UPROPERTY() float GlobalDensity = 0.f;
    UPROPERTY() float DensityOffset = 1.f;
    UPROPERTY() float HdrDynamic = 0.f;
    UPROPERTY() FLinearColor Color = FLinearColor::White;
    UPROPERTY() bool bEllipsoid = false;
    UPROPERTY() float SoftEdges = 0.f;
    UPROPERTY() FVector FalloffDirection = FVector::UpVector;
    UPROPERTY() float FalloffScale = 0.f;
    UPROPERTY() float FalloffShift = 0.f;
    UPROPERTY() FVector DepthRamp = FVector::ZeroVector; // Start and end in metres, then influence.

    float ExtinctionPerM() const;
    FVector3f RampCoefficients() const;
};

/** A saved volume primitive that requests the host when registered in a game world. */
UCLASS()
class SCBRIDGE_API USCFogVolumeComponent : public UStaticMeshComponent
{
    GENERATED_BODY()

public:
    UPROPERTY() FSCFogVolumeAuthored Authored;

    // Keep in step with M_SC_FogVolume's custom primitive data layout.
    static constexpr int32 ExtinctionDataIndex = 8;

protected:
    void OnRegister() override;
    void OnUnregister() override;
};

struct FSCVolumetricFogSky
{
    FVector Origin;
    float Density;
    float HeightFalloff;
    float Phase;
    float DistanceCm;
};

/** Owns the world's transient volumetric fog actor and holds renderer settings while it is active. */
UCLASS()
class SCBRIDGE_API USCVolumetricFog : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    void Initialize(FSubsystemCollectionBase& Collection) override;
    void SetSky(TOptional<FSCVolumetricFogSky> Settings);
    UExponentialHeightFogComponent* GetSkyFog() const;
    void RegisterVolume(USCFogVolumeComponent& Volume);
    void UnregisterVolume(USCFogVolumeComponent& Volume);
    bool IsHazeEnabled() const;
    void SetLowQuality(bool bLow);
    void Deinitialize() override;

private:
    void Refresh(bool bSkyChanged = false);
    void RestoreMapFog();
    void Release();
    void RefreshHaze(IConsoleVariable*);
    void RefreshStrength(IConsoleVariable*);

    TOptional<FSCVolumetricFogSky> Sky;
    TSet<TWeakObjectPtr<USCFogVolumeComponent>> Volumes;
    TWeakObjectPtr<AExponentialHeightFog> Actor;
    TSet<TWeakObjectPtr<UExponentialHeightFogComponent>> HiddenMapFog;
    TSharedPtr<class FSCVolumetricFogCVars> CVars;
    FDelegateHandle HazeToggle;
    FDelegateHandle StrengthChanged;
    bool bLowQuality = false;
};
