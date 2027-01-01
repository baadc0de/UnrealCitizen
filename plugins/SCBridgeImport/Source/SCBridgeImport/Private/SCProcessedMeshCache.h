// Persist the engine's cooked static mesh plus the importer-owned Chaos geometry.
#pragma once

#include "CoreMinimal.h"
#include "SCProcessedCache.h"

class UStaticMesh;
struct FSCDerivedMesh;
struct FSCMeshBuildStats;
#if SC_WITH_MESH_BUILDER
struct FSCRuntimeMeshData;
#endif

namespace SCProcessedMeshCache
{
FString RenderFormat();
UStaticMesh* Load(FSCProcessedCache& Cache, const FSCProcessedCache::FReadPin& Pin, FSCMeshBuildStats& Stats,
    FString* RuntimeInstallError = nullptr);
bool Store(FSCProcessedCache& Cache, const FString& Key, UStaticMesh& Mesh, const FSCDerivedMesh& Data,
    const FSCMeshBuildStats& Stats, FSCProcessedWriteBatch* Batch = nullptr);
#if SC_WITH_MESH_BUILDER
bool EncodeRuntime(FSCRuntimeMeshData& Render, FSCDerivedMesh& Data, TArray<uint8>& Bytes);
#endif
}
