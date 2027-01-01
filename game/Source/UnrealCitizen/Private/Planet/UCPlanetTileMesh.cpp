// WP-W9 §5.1, §5.3, §5.8 (J2): uc-planet tile -> FSCTerrainTile -> FSCDerivedMesh + binary64 root-relative placement.
#include "Planet/UCPlanetTileMesh.h"
#include "Planet/UCPlanetSea.h"
#include "SCSeaShore.h"
#include "Planet/SCPlanetLattice.h"
#include "SCTerrainLayerAtlas.h"
#include "SCTerrainTile.h"

namespace
{
// Exact snow share from uc-planet's surface colour rule (crates/uc-planet/src/paint.rs & NEAR_COLOUR).
uint8 ComputePostSnow(const UcPlanetPost& P)
{
    const float Warmth = float(P.record[7]) / 255.0f;
    const float T = FMath::Clamp((Warmth - 75.0f / 255.0f) / ((120.0f - 75.0f) / 255.0f), 0.0f, 1.0f);
    const float Frost = 1.0f - T * T * (3.0f - 2.0f * T);
    const float Wet = float(P.record[6]) / 255.0f;
    const float Snow = Frost * (1.0f - float(P.record[2]) / 320.0f) * (0.65f + 0.35f * Wet);
    return uint8(FMath::Clamp(FMath::RoundToInt(Snow * 255.0f), 0, 255));
}
} // namespace

namespace UCPlanetTileMesh
{
bool Describe(const UcPlanetTile& UcTile, TConstArrayView<UcPlanetPost> Posts, double BodyRadiusM,
              FSCDerivedMesh& OutMesh, FUCPlanetTilePlacement& OutPlacement, FString& OutError,
              TOptional<int32> SeaMm, bool bEnableNanite, TArray<uint16>* OutPackedLayers)
{
    if (OutPackedLayers) OutPackedLayers->Reset();
    constexpr int32 Quads = int32(UC_PLANET_TILE_SIDE) - 3; // 64
    if (Posts.Num() != int32(UC_PLANET_TILE_POSTS) || BodyRadiusM <= 0.0 || UcTile.face >= 6 || UcTile.level > SCPlanetLattice::MaxLevel)
    {
        OutError = FString::Printf(TEXT("invalid planet tile input (posts=%d radius=%.1f face=%u level=%u)"),
                                   Posts.Num(), BodyRadiusM, UcTile.face, UcTile.level);
        return false;
    }

    // Tile origin and orthonormal radial axes in binary64, directly relative to the body-fixed root (no cm world coords before this).
    const FVector CenterCm = FVector(UcTile.center_mm[0], UcTile.center_mm[1], UcTile.center_mm[2]) * 0.1;
    const FVector AxisX(UcTile.axes[0][0], UcTile.axes[0][1], UcTile.axes[0][2]);
    const FVector AxisY(UcTile.axes[1][0], UcTile.axes[1][1], UcTile.axes[1][2]);
    const FVector AxisZ(UcTile.axes[2][0], UcTile.axes[2][1], UcTile.axes[2][2]);
    const FQuat Rotation = FMatrix(AxisX, AxisY, AxisZ, FVector::ZeroVector).ToQuat().GetNormalized();
    OutPlacement.RelativeTransform = FTransform(Rotation, CenterCm, FVector::OneVector);

    // Compute the finest leaf post step once from BodyRadiusM and double it per coarser level so parent/child and
    // cross-level neighbour edges meet on the exact same millimetre lattice coordinate across all levels.
    uint8 LatticeK = 6;
    while (LatticeK < SCPlanetLattice::MaxLevel && SCPlanetLattice::NominalEdgeM(BodyRadiusM, LatticeK) > 1.0) ++LatticeK;
    const uint8 LeafLevel = uint8(LatticeK - 6);
    const int32 LeafStepMm = FMath::Max(1, FMath::RoundToInt32(SCPlanetLattice::NominalEdgeM(BodyRadiusM, LatticeK) * 1000.0));
    const int32 StepMm = (UcTile.level <= LeafLevel)
        ? int32(FMath::Min<int64>(int64(MAX_int32), int64(LeafStepMm) << (LeafLevel - uint8(UcTile.level))))
        : FMath::Max(1, FMath::RoundToInt32((SCPlanetLattice::NominalEdgeM(BodyRadiusM, uint8(UcTile.level)) / double(Quads)) * 1000.0));
    const int64 TileSpanMm = int64(StepMm) * int64(Quads);
    OutPlacement.CentreXmm = int64(UcTile.i) * TileSpanMm + TileSpanMm / 2;
    OutPlacement.CentreYmm = int64(UcTile.j) * TileSpanMm + TileSpanMm / 2;
    OutPlacement.RadialMm = FMath::RoundToInt64(FVector(UcTile.center_mm[0], UcTile.center_mm[1], UcTile.center_mm[2]).Size());
    OutPlacement.MinHeightM = double(UcTile.height_range_mm[0]) * 0.001;
    OutPlacement.MaxHeightM = double(UcTile.height_range_mm[1]) * 0.001;
    OutPlacement.StepM = float(double(StepMm) * 0.001);
    OutPlacement.Quads = Quads;
    OutPlacement.bGroundHasShore = false;

    const auto CoversSea = [&] {
        for (int32 Y = 1; Y <= Quads + 1; ++Y)
            for (int32 X = 1; X <= Quads + 1; ++X)
                if (!UCPlanetSea::IsIce(Posts[Y * UC_PLANET_TILE_SIDE + X])) return false;
        return true;
    };
    const auto IceBlocksBeach = [&] {
        bool bIce = false;
        bool bLand = false;
        // Include the halo so a lead just outside the tile can feed the beach.
        for (const UcPlanetPost& Post : Posts)
        {
            if (UCPlanetSea::IsIce(Post)) bIce = true;
            else if (Post.height_mm < *SeaMm) return false;
            else bLand = true;
        }
        return bIce && bLand;
    };
    const bool bNearShore = SeaMm.IsSet() && int64(UcTile.height_range_mm[0]) < int64(*SeaMm) + 1450 &&
        int64(UcTile.height_range_mm[1]) > int64(*SeaMm) - 16000;
    const bool bIceBlockedBeach = bNearShore && UcTile.height_range_mm[0] >= *SeaMm && IceBlocksBeach();
    const bool bSea = SeaMm.IsSet() && int64(UcTile.height_range_mm[0]) < int64(*SeaMm) + SCSeaShore::RunupLimitM * 1000.0 &&
        BodyRadiusM + *SeaMm * 0.001 > 1.0 && !bIceBlockedBeach && !CoversSea();
    TArray<FVector2f> Shore;
    if (bNearShore && !bIceBlockedBeach)
        UCPlanetSea::DescribeShore(Posts, *SeaMm, Shore);
    if (bSea && int64(UcTile.height_range_mm[1]) < int64(*SeaMm) - 1000)
    {
        OutPlacement.MinHeightM = OutPlacement.MaxHeightM = double(*SeaMm) * 0.001;
        OutMesh = FSCDerivedMesh();
        UCPlanetSea::Append(UcTile, Posts, BodyRadiusM, *SeaMm, OutPlacement.RelativeTransform, OutMesh, Shore);
        OutMesh.bEnableNanite = bEnableNanite;
        return true;
    }

    FSCTerrainTile Tile;
    Tile.Quads = Quads;
    Tile.StepMm = StepMm;
    Tile.SkirtMm = FMath::Max(1, int32(UcTile.skirt_mm));
    Tile.bUV0FromCentre = true;
    // Body centre expressed in the tile's local radial frame (cm), so skirt vertices drop radially toward the body centre.
    Tile.BodyCentreCm = FVector(-(CenterCm | AxisX), -(CenterCm | AxisY), -(CenterCm | AxisZ));

    const int32 Count = Posts.Num();
    Tile.Positions.SetNumUninitialized(Count);
    Tile.Weights.SetNumUninitialized(Count);
    Tile.Cover.SetNumUninitialized(Count);
    Tile.Climate.SetNumUninitialized(Count);

    TArray<FSCTerrainPostLayers> LayerPosts;
    if (OutPackedLayers) LayerPosts.SetNumUninitialized(Count);

    for (int32 K = 0; K < Count; ++K)
    {
        const UcPlanetPost& P = Posts[K];
        const int32 X = K % UC_PLANET_TILE_SIDE;
        const int32 Y = K / UC_PLANET_TILE_SIDE;
        if (UCPlanetSea::IsIce(P) && X > 0 && X <= Quads + 1 && Y > 0 && Y <= Quads + 1 &&
            (!UCPlanetSea::IsIce(Posts[K - 1]) || !UCPlanetSea::IsIce(Posts[K + 1]) ||
             !UCPlanetSea::IsIce(Posts[K - UC_PLANET_TILE_SIDE]) || !UCPlanetSea::IsIce(Posts[K + UC_PLANET_TILE_SIDE])))
        {
            if (Tile.RadialNormals.Num() == 0) Tile.RadialNormals.Init(false, Count);
            Tile.RadialNormals[K] = true;
        }
        Tile.Positions[K] = FVector3f(P.position_mm[0] * 0.1f, P.position_mm[1] * 0.1f, P.position_mm[2] * 0.1f);
        // Layer weights: R=soil, G=scree, B=rock, A=sand; UV1: living cover, litter; UV2: moisture, warmth.
        Tile.Weights[K] = FColor(P.record[0], P.record[1], P.record[2], P.record[3]);
        Tile.Cover[K] = FVector2f(float(P.record[4]) / 255.f, float(P.record[5]) / 255.f);
        Tile.Climate[K] = FVector2f(float(P.record[6]) / 255.f, float(P.record[7]) / 255.f);
        if (OutPackedLayers)
        {
            LayerPosts[K] = FSCTerrainPostLayers::FromLayerWeights(MakeArrayView(P.record, 4), ComputePostSnow(P));
        }
    }

    Tile.Shore = MoveTemp(Shore);
    if (!SCTerrainTile::Describe(Tile, OutMesh, OutError)) return false;
    OutPlacement.bGroundHasShore = !Tile.Shore.IsEmpty();
    if (OutPackedLayers)
    {
        FSCTerrainLayerAtlas::PackTileWeights(Quads, LayerPosts, *OutPackedLayers);
    }
    if (bSea)
    {
        OutPlacement.MaxHeightM = FMath::Max(OutPlacement.MaxHeightM, double(*SeaMm) * 0.001);
        UCPlanetSea::Append(UcTile, Posts, BodyRadiusM, *SeaMm, OutPlacement.RelativeTransform, OutMesh, Tile.Shore);
    }
    OutMesh.bEnableNanite = bEnableNanite;
    return true;
}
} // namespace UCPlanetTileMesh
