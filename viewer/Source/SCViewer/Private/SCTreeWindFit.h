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
    TArray<FTransform> Tracks[4]; // frame-major skin transforms in tree space, with and without branch sway
    int32 PeakFrame = 0;
};

bool Measure(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
             FVector Direction, FFit& Fit);
UAnimSequence* Sequence(USkeletalMesh& Mesh, UObject& Outer, const FFit& Fit, int32 WindIndex);
}
