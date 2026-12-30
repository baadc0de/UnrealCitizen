#pragma once

#include "CoreMinimal.h"

class FSCPackageSource;
class UAnimSequenceTransformProviderDataInstance;
class UBlendSpace;
class UAnimSequence;
class UInstancedSkinnedMeshComponent;
class UMaterialInterface;
class USkeletalMesh;
class UStaticMeshComponent;
struct FSCMaterialSet;

namespace SCPreparePlantWind
{
struct FAsset
{
    USkeletalMesh* Mesh = nullptr;
    TSet<int32> RigidLeafSlots;
    TArray<UMaterialInterface*> MaterialOverrides;
    UAnimSequenceTransformProviderDataInstance* Provider = nullptr;
    TArray<UAnimSequence*> Sequences;
    TArray<UBlendSpace*> Directions;

    bool Build(const FSCPackageSource& Source, const FString& Glb, TConstArrayView<const FSCMaterialSet*> Sidecars,
        const UStaticMeshComponent& Static, const FString& PackagePath, double ReferenceHeight, bool bCover, FString& Error);
    bool Bind(UInstancedSkinnedMeshComponent& Component, const UStaticMeshComponent& Static, FString& Error);
};
}
