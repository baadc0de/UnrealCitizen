// The authored surface on a triangle, reported by Chaos through its material slot.
#pragma once

#include "PhysicalMaterials/PhysicalMaterial.h"
#include "SCFootSurface.generated.h"

class UMaterialInstance;
struct FHitResult;

UCLASS()
class SCBRIDGE_API USCFootSurface : public UPhysicalMaterial
{
    GENERATED_BODY()

public:
    UPROPERTY() FName Surface;

    static void Bind(UMaterialInstance& Material, USCFootSurface* Surface);
    static FName FromHit(const FHitResult& Hit, FName Default);
};
