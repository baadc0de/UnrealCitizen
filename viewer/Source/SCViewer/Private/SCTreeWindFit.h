#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
class USkeletalMesh;
class UStaticMeshComponent;
struct FSCDerivedMesh;
namespace SCTreeSkeleton { struct FTree; }

namespace SCTreeWindFit
{
struct FFit
{
    TArray<FVector2d> BoneBasis;
    TArray<FVector> First[2];
    TArray<FVector> Second[2];
};

bool Measure(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
             FVector Direction, FFit& Fit);
UAnimSequence* Sequence(USkeletalMesh& Mesh, UObject& Outer, const FFit& Fit, int32 WindIndex);
}
