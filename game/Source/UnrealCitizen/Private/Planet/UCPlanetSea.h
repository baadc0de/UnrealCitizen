#pragma once
#include "Planet/UCPlanetTileMesh.h"

class UMaterialInstanceDynamic;

namespace UCPlanetSea
{
UMaterialInstanceDynamic* CreateMaterial(UObject& Owner);
float PhaseAtTick(uint64 Tick);
void Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
            const FTransform& Placement, FSCDerivedMesh& Mesh);
void SetSectionFlags(FSCPlainMeshData& Mesh);
}
