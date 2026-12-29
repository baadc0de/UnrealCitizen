#pragma once

#include "CoreMinimal.h"

class UStaticMesh;

namespace SCFoliageWind
{
// First distance in the centre of a perspective view where an edge fits the Nanite pixel budget.
SCBRIDGE_API int32 ProjectedDistanceCm(double VoxelSizeCm, int32 Height, double VerticalFov, double PixelsPerEdge);
SCBRIDGE_API bool HasVoxels(const UStaticMesh& Mesh);

#if WITH_EDITOR
struct FCutoff
{
    double FinestVoxelCm = 0;
    int32 DistanceCm = 0; // Zero asks the caller to disable WPO, including when voxel data is missing.
};

// Unset means the mesh has no voxels. ScaleRange holds the smallest and largest axes of its instances.
SCBRIDGE_API TOptional<FCutoff> ForMesh(const UStaticMesh& Mesh, FVector2d ScaleRange);
#endif
}
