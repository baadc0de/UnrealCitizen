// Pack ground layers into the three texture arrays read by M_SC_Ground.
#pragma once
#include "CoreMinimal.h"
#include "SCMaterialBuilder.h"

class FSCPackageSource;
class UMaterialInstanceDynamic;
class UTexture2DArray;
struct FMaterialInstanceConstantBuildData;

struct SCBRIDGEIMPORT_API FSCBuiltGroundArrays
{
    UTexture2DArray* Color = nullptr;
    UTexture2DArray* Normal = nullptr;
    UTexture2DArray* SmoothHeight = nullptr;
    int32 Edge = 0;
    FString SourceKeyPrefix;

    void ApplyToDynamic(UMaterialInstanceDynamic& MID) const;
#if WITH_EDITOR
    void ApplyToConstant(FMaterialInstanceConstantBuildData& Edit) const;
#endif
};

namespace SCGroundArrays
{
struct FRuntimeData
{
    TArray<TArray64<uint8>> Mips[3];
    int32 Edge = 0;
    int32 Slices = 0;
};

bool PrepareRuntime(const FSCPackageSource& Package, TConstArrayView<FSCGroundLayerDesc> Layers, FRuntimeData& Out, FString& Error);
FSCBuiltGroundArrays InstallRuntime(const FRuntimeData& Data, UObject& Outer);

#if WITH_EDITOR
/** Decode and pack Layers from Package into three UTexture2DArrays owned by Outer (or created as named packages
 *  when PackageRoot is non-empty, e.g. /Game/SC/Planet). */
SCBRIDGEIMPORT_API bool Build(const FSCPackageSource& Package, TConstArrayView<FSCGroundLayerDesc> Layers, UObject* Outer,
           const FString& PackageRoot, FSCBuiltGroundArrays& Out, FString& Error);
#endif
} // namespace SCGroundArrays
