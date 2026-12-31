#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SCVolumetricFog.generated.h"

class AExponentialHeightFog;
class UExponentialHeightFogComponent;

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
    void Deinitialize() override;

private:
    void Refresh();
    void Release();

    TOptional<FSCVolumetricFogSky> Sky;
    TWeakObjectPtr<AExponentialHeightFog> Actor;
    TSharedPtr<class FSCVolumetricFogCVars> CVars;
};
