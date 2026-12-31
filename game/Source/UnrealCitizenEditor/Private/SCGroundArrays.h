// WP-W10 PR 1: pack 1..32 ground layers into 3 UTexture2DArrays (GroundColorArray BC1 sRGB,
// GroundNormalArray BC5, GroundSmoothHeightArray BC5 R=smoothness G=height) for M_SC_Ground.
#pragma once
#include "CoreMinimal.h"
#include "SCMaterialBuilder.h"

class FSCPackageSource;
class UMaterialInstanceDynamic;
class UTexture2DArray;
struct FMaterialInstanceConstantBuildData;

struct FSCBuiltGroundArrays
{
    UTexture2DArray* Color = nullptr;
    UTexture2DArray* Normal = nullptr;
    UTexture2DArray* SmoothHeight = nullptr;
    int32 Edge = 0;
    FString SourceKeyPrefix;

    void ApplyToDynamic(UMaterialInstanceDynamic& MID) const;
    void ApplyToConstant(FMaterialInstanceConstantBuildData& Edit) const;
};

namespace SCGroundArrays
{
/** Decode and pack Layers from Package into three UTexture2DArrays owned by Outer (or created as named packages
 *  when PackageRoot is non-empty, e.g. /Game/SC/Planet). */
bool Build(const FSCPackageSource& Package, TConstArrayView<FSCGroundLayerDesc> Layers, UObject* Outer,
           const FString& PackageRoot, FSCBuiltGroundArrays& Out, FString& Error);
} // namespace SCGroundArrays
