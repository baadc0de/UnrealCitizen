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
    TArray<FVector2f> Cover;  // optional, living cover and litter in UV1
    TArray<FVector2f> Climate; // optional, moisture and warmth in UV2; without Cover, UV1 is left zero (WP-W9 §5.3)
    TArray<FVector2f> Shore; // optional, signed water depth in metres and the ground slope in UV3
    TArray<FVector2f> Geology; // optional, limestone share and rock tint in UV4
    int32 SkirtMm = 0;        // optional, the skirt's depth in mm; 0 keeps a quarter of a step
    /** The body's centre from this tile's centre, in cm. With it set, every skirt vertex drops the full depth toward
     *  it — on a round body down is radial, and a coarse tile's edges bend by tens of degrees — while the skirt's
     *  normals stay those of its edge; zero keeps the drop along the surface normal, as today. */
    FVector BodyCentreCm = FVector::ZeroVector;
    bool bUV0FromCentre = false; // optional, UV0 in metres from the tile's centre along the lattice, not from the whole ground's origin
    int32 Stride() const { return Quads + 3; }
};

namespace SCTerrainTile
{
/** One period of the ground master's wrap (WP-W9 §5.3): 9,984 m, a whole multiple of its 13 m cells and of its spans
 *  of 16, 96 and 384 m. The material wraps its pattern over this, so a tile's place in the whole ground reaches it as
 *  an offset modulo the period. */
constexpr int64 PeriodMm = 9984000;

/** The tile's offset in the whole ground, along the lattice, reduced to one period: metres, each value in [0, P),
 *  right for places on either side of zero. What a component hands to the material as custom primitive data, so
 *  that (offset + UV0) mod P is one material coordinate on both sides of a period. */
SCBRIDGE_API FVector2f OffsetM(int64 Xmm, int64 Ymm);

/** The tile's triangles, on any thread: vertices from the tile's centre, UV0 the grid's X and Y in metres from the origin
 *  of the whole ground (or from the tile's centre, FSCTerrainTile::bUV0FromCentre), vertex colour the layer weights, and
 *  a skirt around the edge that covers the cracks between neighbours drawn with different detail: it drops toward the
 *  body's centre when the tile names one (FSCTerrainTile::BodyCentreCm), and along the surface normal otherwise. */
SCBRIDGE_API bool Describe(const FSCTerrainTile& Tile, FSCDerivedMesh& Out, FString& Error);
/** Describe, then the static mesh (game thread, without collision). Null, with the reason in the log, for a tile whose
 *  arrays do not fit its size. */
SCBRIDGE_API UStaticMesh* Build(const FSCTerrainTile& Tile, UObject* Outer, FName Name);
/** How a component shows a tile: a height field for Lumen, seen by ray tracing, no collision. */
SCBRIDGE_API void SetUp(UStaticMeshComponent& Component, UMaterialInterface* Material);
/** How a component shows a planet tile (WP-W9 §5.3): static mobility, a shadow cache never invalidated, no collision,
 *  no height field for Lumen, seen by ray tracing, and the tile's offset — along the lattice and its radial height,
 *  each modulo one period — as custom primitive data (indices 0 to 2) for the material to wrap its pattern with.
 *  Called before the component is registered, with the mesh already set on it, so a static component registers once,
 *  mesh and all. */
SCBRIDGE_API void SetUpPlanet(UStaticMeshComponent& Component, UMaterialInterface* Material, int64 CentreXmm, int64 CentreYmm, int64 RadialMm);
}
