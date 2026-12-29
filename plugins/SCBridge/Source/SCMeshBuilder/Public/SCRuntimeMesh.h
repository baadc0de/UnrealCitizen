#pragma once

#include "Chaos/ImplicitFwd.h"
#include "Components.h"
#include "CoreMinimal.h"

class FStaticMeshRenderData;
class UMaterialInterface;
class UStaticMesh;

/// Triangles in, a mesh that renders as Nanite with Lumen cards, a distance field, ray tracing geometry and exact
/// collision out, in a running game (WP-U7). Build is for a worker thread; Install is for the game thread.
struct FSCRuntimeMeshSource
{
    struct FSection
    {
        int32 Material = 0; ///< index into the materials given to Install
        uint32 FirstIndex = 0;
        uint32 Triangles = 0;
        bool bTwoSided = false;
    };

    FString Name;                 ///< for logs only
    FMeshBuildVertexData Vertices; ///< Position, TangentX/Y/Z and at least one UV channel; Color may be empty
    TArray<uint32> Indices;
    TArray<FSection> Sections; ///< at most 64, in the order of the indices, without gaps
};

struct FSCRuntimeMeshOptions
{
    bool bCards = true;
    bool bCollision = true;
    float FallbackPercent = 1.0f; ///< share of the triangles in the fallback mesh, which ray tracing uses
    int32 MaxCards = 12;          ///< the engine's default for a mesh
    /// Voxels along the mesh's longest side in the distance field, 0 for none. The engine's own density is the upper
    /// limit, and so are 126. A cooked mesh streams its finer levels from files; this one has a single level, always
    /// loaded. The cost of the build grows with the third power.
    int32 DistanceFieldVoxels = 63;
};

struct FSCRuntimeMeshStats
{
    int32 Triangles = 0, FallbackTriangles = 0, Clusters = 0, Pages = 0, Cards = 0, CollisionTriangles = 0;
    double NaniteMs = 0, DistanceFieldMs = 0, CardsMs = 0, FallbackMs = 0, CollisionMs = 0, InstallMs = 0;
    int64 NaniteBytes = 0, DistanceFieldBytes = 0, FallbackBytes = 0;
    uint32 BuildThread = 0;
    bool bBuiltOnGameThread = false;

    double WorkerMs() const { return NaniteMs + DistanceFieldMs + CardsMs + FallbackMs + CollisionMs; }
};

/// What Build hands to Install.
struct SCMESHBUILDER_API FSCRuntimeMeshData
{
    FSCRuntimeMeshData();
    ~FSCRuntimeMeshData();
    FSCRuntimeMeshData(const FSCRuntimeMeshData&) = delete;
    FSCRuntimeMeshData& operator=(const FSCRuntimeMeshData&) = delete;

    TUniquePtr<FStaticMeshRenderData> Render;
    Chaos::FTriangleMeshImplicitObjectPtr Collision;
    TArray<float> UVDensities; ///< per UV channel, cm per UV unit: which mip of a texture the streamer loads
    FSCRuntimeMeshStats Stats;
};

namespace SCRuntimeMesh
{
/// Loads what Build needs. Game thread, once, before the first Build.
SCMESHBUILDER_API void Prepare();

/// Any thread; several meshes at once are fine. Null, with the reason in `Error`, when the input is not valid.
SCMESHBUILDER_API TUniquePtr<FSCRuntimeMeshData> Build(FSCRuntimeMeshSource&& Source, const FSCRuntimeMeshOptions& Options, FString& Error);

/// Game thread. `Data.Stats` stays valid and receives the time that this call took.
SCMESHBUILDER_API UStaticMesh* Install(FSCRuntimeMeshData& Data, UObject* Outer, TConstArrayView<UMaterialInterface*> Materials);
}
