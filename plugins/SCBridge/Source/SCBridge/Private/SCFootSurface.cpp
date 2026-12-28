#include "SCFootSurface.h"
#include "Engine/HitResult.h"
#include "Materials/MaterialInstanceEngineData.h"

void USCFootSurface::Bind(UMaterialInstance& Material, USCFootSurface* Surface)
{
    Material.GetPartial<FMaterialInstanceEngineProperties>().PhysMaterial = Surface;
    Material.bOverridePhysMaterial = Surface != nullptr;
}

FName USCFootSurface::FromHit(const FHitResult& Hit, FName Default)
{
    const auto* Material = Cast<USCFootSurface>(Hit.PhysMaterial.Get());
    return Material && !Material->Surface.IsNone() ? Material->Surface : Default;
}
