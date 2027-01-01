// WP-W9 §5.1, §5.3, §5.8 (J2): converts one uc-planet tile (UcPlanetTile + posts) into a terrain mesh description
// and a binary64 transform relative to the body-fixed root. Safe on any worker thread (no UObjects).
#pragma once
#include "CoreMinimal.h"
#include "SCMeshes.h"
#include "Sim/UCSimSession.h"

/** Body-relative placement and measured height range of one described planet tile. */
struct UNREALCITIZEN_API FUCPlanetTilePlacement
{
    /** Binary64 transform from tile-local cm to body-fixed root cm (from UcPlanetTile::center_mm and axes). */
    FTransform RelativeTransform = FTransform::Identity;
    /** Lattice offsets in mm for SCTerrainTile::SetUpPlanet custom primitive data. */
    int64 CentreXmm = 0;
    int64 CentreYmm = 0;
    int64 RadialMm = 0;
    /** Rendered surface height range in metres above the reference sphere, before skirts. */
    double MinHeightM = 0.0;
    double MaxHeightM = 0.0;
    /** Surface grid spacing (metres) and quad count along one side (for FSCTerrainLayerAtlas CPD). */
    float StepM = 0.0f;
    int32 Quads = 0;
    bool bGroundHasShore = false;
};

namespace UCPlanetTileMesh
{
/** Convert UcTile and Posts (UC_PLANET_TILE_POSTS entries) into FSCDerivedMesh, Placement, and optionally
 *  worker-packed layer posts (OutPackedLayers, empty for pure-sea tiles). Any thread. */
UNREALCITIZEN_API bool Describe(const UcPlanetTile& UcTile, TConstArrayView<UcPlanetPost> Posts, double BodyRadiusM,
                                FSCDerivedMesh& OutMesh, FUCPlanetTilePlacement& OutPlacement, FString& OutError,
                                TOptional<int32> SeaMm = {}, bool bEnableNanite = false,
                                TArray<uint16>* OutPackedLayers = nullptr);
} // namespace UCPlanetTileMesh
