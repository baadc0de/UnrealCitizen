// WP-O1-4c-3a: meshes at run time — the derived mesh data (FSCDerivedMesh, rig nodes, skin weights), building static
// meshes and their collision from it (the import's), the game colliders'
// selection, and the glTF / CryEngine -> UE space conversions. Split from FSCMeshImporter, which keeps reading a package's
// meshes (Derive), so the importer can leave the runtime module (SCBridgeImport, O1-4c-3).
#pragma once
#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "MeshDescription.h"
#include "MeshUVChannelInfo.h"
#include "Serialization/CustomVersion.h"

class AActor;
class FStaticMeshRenderData;
class USceneComponent;
class UStaticMesh;
class UMaterialInterface;
class UBodySetup;
struct FMeshNaniteSettings;
#if SC_WITH_MESH_BUILDER
struct FSCRuntimeMeshData;
class FSCRuntimeMeshCancel;
#endif
struct SCBRIDGE_API FSCRigNode
{
    FString SourceName;
    int32 Parent = INDEX_NONE;
    int32 GltfIndex = INDEX_NONE;
    FTransform Local = FTransform::Identity;
    FMatrix World = FMatrix::Identity;
    bool bAnimate = true;
};
struct SCBRIDGE_API FSCVertexWeights
{
    int32 Joints[4] = {0,0,0,0}; // GLB node indices until skeleton remap
    float Weights[4] = {1,0,0,0};
};
struct FSCPhysicsMaterialSlot
{
    int32 SourceSlot = INDEX_NONE;
    FName AttachmentSurface;
    bool operator==(const FSCPhysicsMaterialSlot&) const = default;
};
/** Pure CPU data: safe to derive on a worker, cache without retaining UObjects. */
struct SCBRIDGE_API FSCDerivedMesh
{
    FMeshDescription Description;
    TArray<FSCRigNode> RigNodes; // parent-first, includes the coordinate wrapper
    TMap<int32, int32> GltfToRig;
    TMap<FTriangleID, int32> TriangleNodes;
    TMap<FVertexID, FSCVertexWeights> SkinWeights;
    int32 SocketNode = INDEX_NONE; // split meshes retain world-baked vertices, inverse bind on component

    TArray<FString> MaterialNames;
    TArray<FString> MaterialSourceNames, MaterialFamilies, Warnings;
    TSet<int32> BlendedSlots;
    /** Material slots whose sections stay out of shadow maps (plain and Nanite; e.g. planet sea skirts). */
    TSet<int32> NoShadowSlots;
    TSet<int32> NoRayTracingSlots;
    bool bEnableNanite = true;
    bool bPlant = false;
    bool bVoxelizePlant = false;
    TSet<int32> CutLeafSlots; // Slots whose alpha test is already represented by the geometry.
    TSet<int32> RigidLeafSlots;
    int32 RigidLeafCount = 0;
    bool bUnsafeLeafTurn = false;
    bool bHasGeometry = false;
    TMap<FString, FMatrix> Nodes; // glTF world matrices, before host conversion
    FMatrix RootMatrix = FMatrix::Identity;
    FMatrix AttachmentRootMatrix = FMatrix::Identity;
    FString ContentHash;
    TArray<uint8> CollisionBytes; // Serialized Chaos BVH, no UObject references.
    FCustomVersionContainer CollisionVersions;
    double CollisionDeriveSeconds = 0;
    int32 DegenerateTriangles = 0;
    bool bHasTangents = true;
    bool bHasSkins = false;
    /** The game's own collision (WP-P3): the GLB carries the source's CryPhysics geometry (glTF node
     *  `extras.sc_physics`). Then first-person movement collides with those colliders, except the classes
     *  that are no obstacle for an actor (`class` interaction / tires_only / grid_volume / no_surface), never with render triangles. Triangles in UE space like Description's; one rig node per triangle. */
    bool bHasGamePhysics = false;
    TArray<FVector3f> PhysicsPositions;
    TArray<FIntVector> PhysicsTriangles;
    TArray<int32> PhysicsTriangleNodes;
    TArray<int32> PhysicsTriangleMaterials; // Temporary slot indices parallel to PhysicsTriangles.
    TArray<FSCPhysicsMaterialSlot> PhysicsMaterialSlots; // Authored source slot, or a CDF attachment's own surface.
    int32 PhysicsShapes = 0, PhysicsFilteredShapes = 0; // colliders used / non-obstacle classes left out
    int32 PhysicsFailedShapes = 0; // blocking colliders that could not be built (malformed record, degenerate node)
    /** The colliders of class `grid_volume`: each extends the vehicle's physics grid (ASCVehicle::GridVolumes) and moves
     *  with its rig node. A closed triangle soup in UE space like PhysicsPositions. */
    struct FGridVolume { int32 Node = INDEX_NONE; TArray<FVector> Triangles; };
    TArray<FGridVolume> GridVolumes;
};
struct SCBRIDGE_API FSCMeshBuildStats
{
    bool bNaniteEnabled = false;
    FString NaniteReason;
    int32 Triangles = 0, FallbackTriangles = 0, CollisionTriangles = 0, Clusters = 0, Cards = 0;
    bool bMeshCards = false, bDistanceField = false, bRayTracingGeometry = false, bCollision = false;
    double BuildSeconds = 0, RepresentationSeconds = 0, CollisionSeconds = 0;
};
/** Timings and size of FSCMeshes::BuildPlain and FSCMeshes::InstallPlain. */
struct SCBRIDGE_API FSCPlainMeshStats
{
    int32 Triangles = 0;
    int64 Bytes = 0;
    double BuildMs = 0;      ///< worker LOD 0 buffers, sections, bounds and UV densities
    double RayTracingMs = 0; ///< worker ray tracing representation setup (BLAS is built by the renderer)
    double InstallMs = 0;    ///< game-thread UStaticMesh setup and InitResources
    uint32 BuildThread = 0;
    bool bBuiltOnGameThread = false;

    double WorkerMs() const { return BuildMs + RayTracingMs; }
};
/** Pure CPU LOD 0 render data built off the game thread by FSCMeshes::BuildPlain and consumed by InstallPlain. */
struct SCBRIDGE_API FSCPlainMeshData
{
    FSCPlainMeshData();
    ~FSCPlainMeshData();
    FSCPlainMeshData(const FSCPlainMeshData&) = delete;
    FSCPlainMeshData& operator=(const FSCPlainMeshData&) = delete;

    TUniquePtr<FStaticMeshRenderData> Render;
    TMap<int32, FMeshUVChannelInfo> UVDensities;
    int32 MaterialSlots = 0;
    FSCPlainMeshStats Stats;
};
/** Input mesh handed to Nanite's builder together with the built Nanite::FResources's own counts and position
 *  precision. The engine exposes no public reader for encoded Nanite cluster triangles, so the Nanite 1 cm gate
 *  proves (a) the input triangles stay within the limit and nothing was trimmed (NumKeptTriangles == NumSourceTriangles)
 *  and (b) adding the 3D position-quantization bound from PositionPrecision stays within 1 cm. */
struct SCBRIDGE_API FSCNaniteBuildCheck
{
    TArray<FVector3f> InputPositions;
    TArray<uint32> InputIndices;
    TArray<FColor> InputColors;
    TArray<bool> SectionCastShadows;
    TArray<int32> RayTracingMaterialSlots;
    int32 PositionPrecision = 0;
    uint32 NumClusters = 0;
    uint32 NumRootPages = 0;
    uint32 NumSourceTriangles = 0;
    uint32 NumKeptTriangles = 0;
    int32 SourceUvSets = 0;
    int32 BuiltUvSets = 0;

    /** Worst-case 3D Euclidean vertex shift (mm) from rounding each axis onto 2^(-PositionPrecision) cm. */
    double MaxQuantizationShiftMm() const
    {
        return 0.5 * FMath::Sqrt(3.0) * 10.0 * FMath::Exp2(-double(PositionPrecision));
    }
};
class SCBRIDGE_API FSCMeshes
{
public:
    /** Fog primitives affect rendering without representing parts of the inspected model. */
    static bool IsInspectionComponent(const USceneComponent* Component);
    static FBox InspectionBounds(const AActor& Actor);
    static FSCDerivedMesh Select(const FSCDerivedMesh& Data, const TArray<FTriangleID>& Triangles);
    /** Collision-only mesh of the game colliders owned by Owner (INDEX_NONE: all), non-Nanite. */
    static FSCDerivedMesh SelectPhysics(const FSCDerivedMesh& Data, int32 Owner);
    /** Triangles of one `extras.sc_physics` record in its node frame (glTF units), outward-wound for the convex
     *  primitives; false with Error for a malformed record. Trimeshes resolve their glTF mesh through MeshTriangles. */
    static bool PhysicsShapeTriangles(const TSharedPtr<class FJsonObject>& Shape, TArray<FVector>& Out,
        TFunctionRef<bool(int32 Mesh, TArray<FVector>& Out)> MeshTriangles, FString& Error);
    /** Whether an `extras.sc_physics` record blocks an actor: every part does, except the classes that are no
     *  physical obstacle (`class` interaction, tires_only, grid_volume; see the StarBreaker `physics_class` table) and a collider's caps
     *  over its openings (`no_surface`, WP-P4: what fills the opening blocks with its own colliders, in its pose). */
    static bool PhysicsBlocksActor(const TSharedPtr<class FJsonObject>& Shape);
    /** Whether an `extras.sc_physics` record is a volume of the vehicle's physics grid (`class` grid_volume). */
    static bool PhysicsExtendsGrid(const TSharedPtr<class FJsonObject>& Shape);
    /** The game's colliders stand in for the render mesh's movement collision only when every blocking collider was
     *  built; otherwise the render mesh keeps blocking the pawn (a failed collider must not open a hole). */
    static bool GamePhysicsReplacesRender(const FSCDerivedMesh& Data) { return Data.bHasGamePhysics && Data.PhysicsFailedShapes == 0; }
    static void SplitTranslucent(FSCDerivedMesh& Data, const TSet<int32>& Slots, FSCDerivedMesh& Translucent);
    /** Worker-thread Chaos BVH. bVertexIndexMap stores the identity external->particle map that
     *  FTriangleMeshImplicitObject::UpdateVertices requires (refittable skinned collision only). */
    static bool DeriveCollision(FSCDerivedMesh& Data, FString& Error, bool bVertexIndexMap = false);
    /** Restore the exact collision derived for this variant, including translucent sections deliberately omitted from its render mesh. */
    static bool InstallCollision(UBodySetup* Body, const TArray<uint8>& Bytes, const FCustomVersionContainer& Versions,
        int32& TriangleCount, FString& Error);
    static FMeshNaniteSettings NaniteSettings(const FSCDerivedMesh& Data);
    static UStaticMesh* Instantiate(const FSCDerivedMesh& Data, UObject* Outer, FName Name,
        bool bBuildCollision, UMaterialInterface* Material, FSCMeshBuildStats& Stats, FString& Error, bool bCoarseProxy = false);
    static UStaticMesh* PrepareFineBuild(FSCDerivedMesh& Data, const UStaticMesh& Proxy, FName Name,
        bool bBuildCollision, FSCMeshBuildStats& Stats, UE::Tasks::FTask& SourceCommit);
    static void SubmitFineBuild(UStaticMesh* Mesh, const FSCDerivedMesh& Data);
    static bool IsFineBuildReady(const UStaticMesh* Mesh);
    static bool FinishFineBuild(UStaticMesh* Mesh, const FSCDerivedMesh& Data, UStaticMesh* Proxy,
        bool bBuildCollision, bool bWait, FSCMeshBuildStats& Stats, FString& Error);
    /** Any thread; touches no UObjects. Turns Data into plain LOD 0 render data with full-precision tangents and
     *  all UV channels, sRGB vertex colours, sections, bounds, UV densities and the ray tracing representation from
     *  the same triangles; no Nanite, distance field, cards or collision.
     *  One build per Data at a time: FMeshDescription::GetPolygonGroupTriangles may populate an internal index. */
    static TUniquePtr<FSCPlainMeshData> BuildPlain(const FSCDerivedMesh& Data, FString& Error);
    /** Game thread. Installs worker-built plain render data into a new transient static mesh and fills Stats.
     *  Built.Stats stays valid and receives InstallMs. */
    static UStaticMesh* InstallPlain(FSCPlainMeshData& Built, UObject* Outer, FName Name,
        TConstArrayView<UMaterialInterface*> Materials, FSCMeshBuildStats& Stats, FString& Error);
#if SC_WITH_MESH_BUILDER
    static TUniquePtr<FSCRuntimeMeshData> BuildRuntimeNanite(const FSCDerivedMesh& Data, const FString& Label,
        FString& Error, const FSCRuntimeMeshCancel* Cancel = nullptr);
    static UStaticMesh* InstallRuntimeNanite(FSCRuntimeMeshData& Render, UObject* Outer, int32 MaterialSlots,
        const FSCDerivedMesh& Collision, const UStaticMesh* Proxy, FSCMeshBuildStats& Stats, FString& Error,
        bool* bInstallRefused = nullptr);
#endif
#if WITH_EDITOR || SC_WITH_MESH_BUILDER
    /** Game thread, once before calling BuildNaniteForGate from worker threads. */
    static void PrepareNaniteBuilder();
    /** Any thread (after PrepareNaniteBuilder). Runs Nanite's builder on Data with NaniteSettings(Data) (or
     *  SettingsOverride) and returns the exact input mesh passed to Nanite plus the built Nanite::FResources's
     *  own cluster/page/kept-triangle counts and PositionPrecision (does not read fallback triangles). */
    static bool BuildNaniteForGate(const FSCDerivedMesh& Data, const FString& Label, FSCNaniteBuildCheck& Out,
        FString& Error, const FMeshNaniteSettings* SettingsOverride = nullptr);
#endif
    // glTF (right, up, backward), metres -> UE (forward, right, up), centimetres.
    static FVector Position(const FVector& V) { return FVector(-V.Z, V.X, V.Y) * 100.0; }
    static FMatrix Transform(const FMatrix& Gltf);
    static FMatrix CryToGltf();
    static FMatrix InstanceTransform(const FMatrix& Local, const FMatrix& AssetRoot, bool bSourceFrame, bool bCryBasis);
    /** `port.offset` as a native-SC-axes row-vector matrix (metres). */
    static FMatrix PortOffset(const TSharedPtr<class FJsonObject>& Port);
    // The exporter builds every child node inside the CryEngine_Z_up root, so a child placed on its parent entity itself
    // (no helper, e.g. an object container's root-level entities) carries a matrix in that entity's CryEngine frame.
    static bool InCryFrame(const FString& Basis, bool bAtHelper)
    {
        return Basis == TEXT("cryengine_z_up") || (!bAtHelper && Basis == TEXT("gltf_y_up"));
    }
};
