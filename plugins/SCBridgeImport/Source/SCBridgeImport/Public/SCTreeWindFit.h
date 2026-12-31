#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
class UMaterialInterface;
class UPackage;
class USkeletalMesh;
class UStaticMeshComponent;
struct FSCDerivedMesh;
struct FSCMaterialSet;
namespace SCTreeSkeleton { struct FTree; }

namespace SCTreeWindFit
{
// Our look: make the authored branch and spray movement legible from 50 m.
inline constexpr double CanopyMotionGain = 4.48;
inline constexpr double BranchRollDegreesPerMps = 1.5;
struct FLeafTurn
{
    UMaterialInterface& Master;
    const FSCMaterialSet* Materials;
    FVector WindDirection;
    SCBRIDGEIMPORT_API bool Check(const FSCDerivedMesh& Derived, FString& Error) const;
};

SCBRIDGEIMPORT_API USkeletalMesh* BuildMesh(UPackage& Package, const FString& Name, FSCDerivedMesh&& Derived,
    const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static, FString& Error, const FLeafTurn* LeafTurn = nullptr);

struct FPlantFit
{
    static constexpr int32 Rate = 30;
    static constexpr int32 Seconds = 8;
    static constexpr int32 Frames = Rate * Seconds;
    static constexpr float Speeds[] = {0, 3, 6, 10};
    FVector Origin = FVector::ZeroVector;
    double Height = 0;
    TArray<FVector> Centres;
    TArray<FVector> TipAngles[UE_ARRAY_COUNT(Speeds)];
    TArray<FTransform> Canopy[UE_ARRAY_COUNT(Speeds)];
};

inline int32 BoneBudget(double HeightCm, bool bCover)
{
    return bCover ? 3 : FMath::Clamp(4 + FMath::RoundToInt(HeightCm / 55.), 4, 64);
}

inline int32 SprayBudget(double HeightCm, bool bCover)
{
    return bCover ? 0 : FMath::Clamp(FMath::RoundToInt(HeightCm * .047), 8, 160);
}

SCBRIDGEIMPORT_API bool MeasurePlant(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree,
    const UStaticMeshComponent& Static, double ReferenceHeight, FPlantFit& Fit, bool bBranchRoll = false);
SCBRIDGEIMPORT_API UAnimSequence* PlantSequence(USkeletalMesh& Mesh, UObject& Outer, FName Name,
    const FPlantFit& Fit, int32 Speed, double DirectionRadians);
}
