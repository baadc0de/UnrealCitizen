#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Subsystems/WorldSubsystem.h"
#include "SCVolumetricFog.generated.h"

class AExponentialHeightFog;
class UExponentialHeightFogComponent;

/** A saved volume primitive that requests the host when registered in a game world. */
UCLASS()
class SCBRIDGE_API USCFogVolumeComponent : public UStaticMeshComponent
{
    GENERATED_BODY()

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
    void SetSky(TOptional<FSCVolumetricFogSky> Settings);
    UExponentialHeightFogComponent* GetSkyFog() const;
    void RegisterVolume(USCFogVolumeComponent& Volume);
    void UnregisterVolume(USCFogVolumeComponent& Volume);
    void Deinitialize() override;

private:
    void Refresh();
    void Release();

    TOptional<FSCVolumetricFogSky> Sky;
    TSet<TWeakObjectPtr<USCFogVolumeComponent>> Volumes;
    TWeakObjectPtr<AExponentialHeightFog> Actor;
    TSharedPtr<class FSCVolumetricFogCVars> CVars;
};
