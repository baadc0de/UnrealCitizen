#pragma once
#include "Planet/UCPlanetTileMesh.h"

namespace UCPlanetSea
{
void Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
            const FTransform& Placement, FSCDerivedMesh& Mesh);
void SetSectionFlags(FSCPlainMeshData& Mesh);
}
