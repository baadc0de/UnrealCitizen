#pragma once

#include "SCLeafOutline.h"

namespace SCTreeSkeleton { struct FTree; }

namespace SCLeafWind
{
struct FIsland
{
    FVector2d Centre = FVector2d::ZeroVector;
    FVector2d Foot = FVector2d::ZeroVector;
    FVector2d Extent = FVector2d::ZeroVector;
    bool bAttached = false;
};

struct FAtlas
{
    FSCCoverage Separated;
    TArray<int32> Labels;
    TArray<FIsland> Islands;
};

FAtlas Split(const FSCCoverage& Coverage, uint8 Limit);
int32 Apply(FMeshDescription& Mesh, FPolygonGroupID Group, const FAtlas& Atlas,
    const TMap<FTriangleID, int32>& Faces, const TMap<FTriangleID, int32>& Owners,
    TConstArrayView<FIntPoint> Tags, const SCTreeSkeleton::FTree& Tree, bool bStalkOnly, bool bLegacy, bool& bUnsafe);
}
