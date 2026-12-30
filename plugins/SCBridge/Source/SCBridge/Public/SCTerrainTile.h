// WP-W6: one square of generated ground as a static mesh. In the runtime module because a running game builds tiles too.
#pragma once
#include "CoreMinimal.h"

class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
struct FSCDerivedMesh;

/** One tile's posts: (Quads + 3) x (Quads + 3) of them, from the lowest X and Y, X first. The outermost ones lie one post
 *  beyond the tile's edge and only shape the normals, so that two neighbours are lit alike along their common edge. */
struct SCBRIDGE_API FSCTerrainTile
{
    int32 Quads = 0;  // along each side
    int32 StepMm = 0; // between two posts
    /** The mesh's origin, in the frame of the whole ground: the middle of the tile in X and Y. A Z on a multiple of
     *  1,280 mm keeps the edges of neighbours on the same Nanite grid. */
    FIntVector CentreMm = FIntVector::ZeroValue;
    TArray<int32> Heights;   // per post, mm in the frame of the whole ground (not read with Positions)
    TArray<FColor> Weights;  // per post, the shares of the ground layers 1 to 4 in R, G, B, A
    TArray<FVector3f> Positions; // optional, per post: its place from the centre in cm, for ground that is no flat grid
    TArray<FVector2f> Cover; // optional, living cover and litter in UV1
    int32 Stride() const { return Quads + 3; }
};

namespace SCTerrainTile
{
/** The tile's triangles, on any thread: vertices from the tile's centre, UV0 the grid's X and Y in metres from the origin
 *  of the whole ground, vertex colour the layer weights, and a skirt around the edge that covers the cracks between
 *  neighbours drawn with different detail. */
SCBRIDGE_API bool Describe(const FSCTerrainTile& Tile, FSCDerivedMesh& Out, FString& Error);
/** Describe, then the static mesh (game thread, without collision). Null, with the reason in the log, for a tile whose
 *  arrays do not fit its size. */
SCBRIDGE_API UStaticMesh* Build(const FSCTerrainTile& Tile, UObject* Outer, FName Name);
/** How a component shows a tile: a height field for Lumen, seen by ray tracing, no collision. */
SCBRIDGE_API void SetUp(UStaticMeshComponent& Component, UMaterialInterface* Material);
}
