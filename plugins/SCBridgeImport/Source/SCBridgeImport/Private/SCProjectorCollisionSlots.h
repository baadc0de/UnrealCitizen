#pragma once

#include "Containers/Map.h"

struct FHitResult;
class UMaterialInterface;
namespace Chaos { class FTriangleMeshImplicitObject; }

// One import's lookup from reported collision face IDs to the authored component slots.
class FSCProjectorCollisionSlots
{
public:
    UMaterialInterface* FindMaterial(const FHitResult& Hit);

private:
    TMap<const Chaos::FTriangleMeshImplicitObject*, TMap<int32, uint16>> SlotsByMesh;
};
