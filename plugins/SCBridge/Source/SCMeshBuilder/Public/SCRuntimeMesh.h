#pragma once

#include "Chaos/ImplicitFwd.h"
#include "Components.h"
#include "CoreMinimal.h"
#include "MeshUVChannelInfo.h"
#include <atomic>

class FStaticMeshRenderData;
class UMaterialInterface;
class UStaticMesh;
struct FMeshNaniteSettings;

/// Triangles in, a mesh that renders as Nanite with ray tracing geometry and exact collision out, in a running game
/// (WP-U7); a distance field and Lumen cards on request. Build is for a worker thread; Install is for the game thread.
///
/// The limit: every page of such a mesh is a root page, which the engine keeps in its pool as long as the mesh lives, and
/// the engine ends the game when that pool is full. With this project's settings the pool has 49,152 root pages of 32 KB
/// (1.5 GB: the 2 GB of a buffer less the 512 MB of r.Nanite.Streaming.StreamingPoolSize; more on AMD). Install lets the
/// living run-time meshes have half of them, 24,576 pages or 768 MB, and refuses a mesh that would pass that; the other
/// half is for the cooked meshes. That is 33 million triangles in tiles of 8,192 (6 pages each) and 37 million in meshes of
/// 102,400 (67 pages); the smallest mesh takes a page.
struct FSCRuntimeMeshSource
{
    struct FSection
    {
        int32 Material = 0; ///< index into the materials given to Install
        uint32 FirstIndex = 0;
        uint32 Triangles = 0;
        bool bTwoSided = false;
        bool bCastShadow = true;
        bool bVisibleInRayTracing = true;
    };

    FString Name;                 ///< for logs only
    FMeshBuildVertexData Vertices; ///< Position, TangentX/Y/Z and at least one UV channel; Color may be empty
    TArray<uint32> Indices;
    TArray<FSection> Sections; ///< at most 64, in the order of the indices, without gaps
};

struct FSCRuntimeMeshOptions
{
    bool bCards = false; ///< Lumen's surface cache reads them; with hardware ray tracing and the World Cache nothing does
    bool bCollision = true;
    float FallbackPercent = 1.0f; ///< share of the triangles in the fallback mesh, which ray tracing uses
    int32 MaxCards = 12;          ///< the engine's default for a mesh
    /// Voxels along the mesh's longest side in the distance field, 0 for none: only software tracing reads it, and it can
    /// take as long as the Nanite data. 63 is a good value; the engine's own density is the upper limit, and so are 126. A
    /// cooked mesh streams its finer levels from files; this one has a single level, always loaded. The cost of the build
    /// grows with the third power.
    int32 DistanceFieldVoxels = 0;
};

/// Ends builds early. Whoever starts builds shares one with them and cancels it when nobody wants their results any more
/// (the world has gone, the test is cleared). The game's exit cancels every build, with or without one of these.
class SCMESHBUILDER_API FSCRuntimeMeshCancel
{
public:
    void Cancel() { bCancelled = true; }
    bool IsCancelled() const;

private:
    std::atomic<bool> bCancelled = false;
};

struct FSCRuntimeMeshStats
{
    int32 Triangles = 0, FallbackTriangles = 0, Clusters = 0, Pages = 0, Cards = 0, CollisionTriangles = 0;
    /// FallbackMs: the fallback mesh and its description for ray tracing. The acceleration structure is the renderer's work.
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
    TMap<int32, FMeshUVChannelInfo> UVDensities; ///< by material, cm per UV unit: which mip of a texture the streamer loads
    FSCRuntimeMeshStats Stats;
};

namespace SCRuntimeMesh
{
/// Loads what Build needs. Game thread, once, before the first Build; Launch does it itself.
SCMESHBUILDER_API void Prepare();

/// Cache key for the runtime builder and its resident render-data layout. Game thread.
SCMESHBUILDER_API FString CacheVersion();
/// Serializes a single resident Nanite LOD and its raster fallback before Install takes ownership.
SCMESHBUILDER_API bool SerializeRenderData(FArchive& Ar, FSCRuntimeMeshData& Data);

/// Runs `Step` on worker threads again and again until it returns false, with one Build in each call: a loop over many
/// builds within one task starves the tasks that Nanite's builder leaves behind (SCRuntimeMesh.cpp). The game's exit waits
/// until the last call has returned and what `Step` holds is gone. False when the exit has begun. Game thread.
SCMESHBUILDER_API bool Launch(TUniqueFunction<bool()>&& Step);

/// Any thread; several meshes at once are fine. Null, with the reason in `Error`, when the input is not valid, and when
/// `Cancel` or the game's exit ended it: Build looks between its steps, of which Nanite's is the longest. The exit waits
/// for a build that runs and refuses new ones.
SCMESHBUILDER_API TUniquePtr<FSCRuntimeMeshData> Build(FSCRuntimeMeshSource&& Source, const FSCRuntimeMeshOptions& Options, FString& Error,
    const FSCRuntimeMeshCancel* Cancel = nullptr, const FMeshNaniteSettings* SettingsOverride = nullptr);

/// Game thread. `Data.Stats` stays valid and receives the time that this call took. Null, with the reason in `Error`,
/// when the page budget (above) has no room; `Data` is as before then, for another try.
SCMESHBUILDER_API UStaticMesh* Install(FSCRuntimeMeshData& Data, UObject* Outer, TConstArrayView<UMaterialInterface*> Materials, FString& Error);

/// Game thread. Gives back the root pages and render resources of a retired run-time mesh at once, without waiting for
/// garbage collection. Any frame the render thread is already drawing finishes before the resources are released; every
/// component that used the mesh must have destroyed its render state first (unregistered or destroyed). Safe to call
/// twice, or on null or a mesh not made by Install.
SCMESHBUILDER_API void Release(UStaticMesh* Mesh);

/// The page budget: whether `Wanted` pages fit beside the `Used` ones of the living run-time meshes in a pool of `Pool`.
SCMESHBUILDER_API bool FitsPageBudget(uint32 Used, uint32 Wanted, uint32 Pool);
/// Root pages of the living run-time meshes. A mesh gives its pages back on Release or when the garbage collector destroys it. Game thread.
SCMESHBUILDER_API uint32 UsedPages();
}
