#pragma once

#include "CoreMinimal.h"

struct FSCDerivedMesh;
namespace SCTreeSkeleton { struct FTree; }

namespace SCTreeBoneGeometry
{
bool Prepare(FSCDerivedMesh& Mesh, const TSet<int32>& CardSlots, SCTreeSkeleton::FTree& Tree, int32 Budget, int32 SprayBudget, FString& Error);
void ReadWeights(FSCDerivedMesh& Mesh, SCTreeSkeleton::FTree& Tree, bool bSeparateSprays);
}
