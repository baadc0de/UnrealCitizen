#pragma once

#include "CoreMinimal.h"

struct FSCDerivedMesh;
namespace SCTreeSkeleton { struct FTree; struct FWeights; }

namespace SCTreeBoneGeometry
{
SCTreeSkeleton::FWeights RootWeights(const SCTreeSkeleton::FTree& Tree, double HeightCm);
bool Prepare(FSCDerivedMesh& Mesh, const TSet<int32>& CardSlots, SCTreeSkeleton::FTree& Tree, int32 Budget, int32 SprayBudget, FString& Error);
void ReadWeights(FSCDerivedMesh& Mesh, SCTreeSkeleton::FTree& Tree, bool bSeparateSprays);
}
