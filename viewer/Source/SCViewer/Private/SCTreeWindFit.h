#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
class USkeletalMesh;
class UStaticMeshComponent;
struct FSCDerivedMesh;
namespace SCTreeSkeleton { struct FTree; }

namespace SCTreeWindFit
{
constexpr int32 FrameRate = 60;
struct FFit
{
    // Skin transforms in tree space and frame order: 6 m/s, 10 m/s, 10 m/s sliding.
    TArray<FTransform> Tracks[3];
    int32 PeakFrame = 0;
};

bool Measure(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
             FVector Direction, FFit& Fit);
UAnimSequence* Sequence(USkeletalMesh& Mesh, UObject& Outer, const FFit& Fit, int32 WindIndex);
}
