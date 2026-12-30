#pragma once

#include "CoreMinimal.h"

struct FSCDerivedMesh;
namespace SCTreeSkeleton { struct FTree; }

namespace SCTreeBoneGeometry
{
bool Prepare(FSCDerivedMesh& Mesh, const TSet<int32>& CardSlots, SCTreeSkeleton::FTree& Tree, FString& Error);
void ReadWeights(FSCDerivedMesh& Mesh);
}
