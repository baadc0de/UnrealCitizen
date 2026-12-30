// Static mesh partitioning, worker-thread Chaos derivation, and game-thread UObject construction.
#include "SCMeshes.h"
#include "Engine/StaticMesh.h"
#include "Engine/MeshNaniteSettings.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "Util/ColorConstants.h"
#include "StaticMeshResources.h"
#include "StaticMeshEngineData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "RenderUtils.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/NaniteResources.h"
#include "UObject/StrongObjectPtrTemplates.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Chaos/ChaosArchive.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#if SC_WITH_MESH_BUILDER
#include "SCRuntimeMesh.h"
#endif
#if WITH_EDITOR
#include "StaticMeshEditorData.h"
#include "StaticMeshCompiler.h"
#include "DistanceFieldAtlas.h"
#include "MeshCardBuild.h"
#endif

FSCDerivedMesh FSCMeshes::Select(const FSCDerivedMesh& Data, const TArray<FTriangleID>& Triangles)
{
    FSCDerivedMesh Result;
    Result.MaterialNames = Data.MaterialNames;
    Result.MaterialSourceNames = Data.MaterialSourceNames;
    Result.MaterialFamilies = Data.MaterialFamilies;
    Result.ContentHash = Data.ContentHash;
    Result.bHasTangents = Data.bHasTangents;
    Result.bEnableNanite = Data.bEnableNanite;
    Result.bPlant = Data.bPlant;
    Result.bVoxelizePlant = Data.bVoxelizePlant;
    Result.CutLeafSlots = Data.CutLeafSlots;
    Result.SocketNode = Data.SocketNode;
    FMeshDescription& Selected = Result.Description;
    FStaticMeshAttributes Dst(Selected);
    Dst.Register();
    FStaticMeshConstAttributes Src(Data.Description);
    const int32 Channels = Src.GetVertexInstanceUVs().GetNumChannels();
    Dst.GetVertexInstanceUVs().SetNumChannels(Channels);
    TArray<FPolygonGroupID> Groups;
    for (int32 Slot = 0; Slot < Data.MaterialNames.Num(); ++Slot)
    {
        const auto Group = Selected.CreatePolygonGroup();
        Groups.Add(Group);
        Dst.GetPolygonGroupMaterialSlotNames()[Group] = FName(*FString::Printf(TEXT("Slot_%d"), Slot));
    }
    TMap<FVertexID, FVertexID> Vertices;
    for (auto Triangle : Triangles)
    {
        TArray<FVertexInstanceID, TInlineAllocator<3>> Corners;
        for (auto Original : Data.Description.GetTriangleVertexInstances(Triangle))
        {
            const auto Vertex = Data.Description.GetVertexInstanceVertex(Original);
            auto* Existing = Vertices.Find(Vertex);
            FVertexID NewVertex;
            if (Existing)
                NewVertex = *Existing;
            else
            {
                NewVertex = Selected.CreateVertex();
                Vertices.Add(Vertex, NewVertex);
                Dst.GetVertexPositions()[NewVertex] = Src.GetVertexPositions()[Vertex];
                if (const auto* W = Data.SkinWeights.Find(Vertex)) Result.SkinWeights.Add(NewVertex, *W);
            }
            const auto Corner = Selected.CreateVertexInstance(NewVertex);
            Corners.Add(Corner);
            Dst.GetVertexInstanceNormals()[Corner] = Src.GetVertexInstanceNormals()[Original];
            Dst.GetVertexInstanceTangents()[Corner] = Src.GetVertexInstanceTangents()[Original];
            Dst.GetVertexInstanceBinormalSigns()[Corner] = Src.GetVertexInstanceBinormalSigns()[Original];
            Dst.GetVertexInstanceColors()[Corner] = Src.GetVertexInstanceColors()[Original];
            for (int32 Channel = 0; Channel < Channels; ++Channel)
                Dst.GetVertexInstanceUVs().Set(Corner, Channel, Src.GetVertexInstanceUVs().Get(Original, Channel));
        }
        const auto NewTriangle = Selected.CreateTriangle(Groups[Data.Description.GetTrianglePolygonGroup(Triangle).GetValue()], Corners);
        Result.TriangleNodes.Add(NewTriangle, Data.TriangleNodes.FindRef(Triangle));
    }
    Result.bHasGeometry = !Triangles.IsEmpty();
    return Result;
}
void FSCMeshes::SplitTranslucent(FSCDerivedMesh& Data, const TSet<int32>& Slots, FSCDerivedMesh& Translucent)
{
    TArray<FTriangleID> Opaque, Blend;
    for (auto T : Data.Description.Triangles().GetElementIDs())
        (Slots.Contains(Data.Description.GetTrianglePolygonGroup(T).GetValue()) ? Blend : Opaque).Add(T);
    if (Blend.IsEmpty()) return;
    if (Opaque.IsEmpty())
    {
        Data.bEnableNanite = false;
        return;
    }
    Translucent.MaterialNames = Data.MaterialNames;
    Translucent.ContentHash = Data.ContentHash;
    Translucent.bHasTangents = Data.bHasTangents;
    Translucent.bEnableNanite = false;
    Translucent.bHasGeometry = true;
    Translucent = Select(Data, Blend);
    Translucent.bEnableNanite = false;
    auto OpaqueData = Select(Data, Opaque);
    Data.Description = MoveTemp(OpaqueData.Description);
    Data.TriangleNodes = MoveTemp(OpaqueData.TriangleNodes);
    Data.SkinWeights = MoveTemp(OpaqueData.SkinWeights);
    // CollisionBytes retain the independently derived full-source triangle BVH.
}
bool FSCMeshes::DeriveCollision(FSCDerivedMesh& Data, FString& Error, bool bVertexIndexMap)
{
    const double Start = FPlatformTime::Seconds();
    Data.CollisionBytes.Reset();
    if (Data.Description.Triangles().Num() == 0) return true;
    FStaticMeshConstAttributes Attributes(Data.Description);
    Chaos::FTriangleMeshImplicitObject::ParticlesType Particles;
    Particles.AddParticles(Data.Description.Vertices().Num());
    TMap<FVertexID, int32> VertexMap;
    for (auto V : Data.Description.Vertices().GetElementIDs())
    {
        const int32 Index = VertexMap.Num();
        VertexMap.Add(V, Index);
        Particles.SetX(Index, Attributes.GetVertexPositions()[V]);
    }
    TArray<Chaos::TVec3<int32>> Triangles;
    TArray<uint16> Materials;
    auto FaceMap = MakeUnique<TArray<int32>>();
    for (auto Triangle : Data.Description.Triangles().GetElementIDs())
    {
        const auto V = Data.Description.GetTriangleVertices(Triangle);
        // UStaticMesh::GetPhysicsTriMeshData sets bFlipNormals: Chaos uses the opposite winding.
        Triangles.Emplace(VertexMap[V[0]], VertexMap[V[2]], VertexMap[V[1]]);
        Materials.Add(uint16(Data.Description.GetTrianglePolygonGroup(Triangle).GetValue()));
        FaceMap->Add(Triangle.GetValue());
    }
    // Particles are created in vertex-element order, so external vertex i is particle i. Chaos
    // serializes a missing map as an empty array and loads it as a non-null empty map, which
    // UpdateVertices then indexes: a refittable mesh must carry the explicit identity map.
    TUniquePtr<TArray<int32>> VertexIndexMap;
    if (bVertexIndexMap)
    {
        VertexIndexMap = MakeUnique<TArray<int32>>();
        VertexIndexMap->Init(INDEX_NONE, VertexMap.Num());
        for (const auto& Pair : VertexMap)
        {
            if (!VertexIndexMap->IsValidIndex(Pair.Key.GetValue()))
            {
                Error = TEXT("Refittable collision needs compact vertex IDs");
                return false;
            }
            (*VertexIndexMap)[Pair.Key.GetValue()] = Pair.Value;
        }
    }
    Chaos::FTriangleMeshImplicitObjectPtr Geometry = new Chaos::FTriangleMeshImplicitObject(
        MoveTemp(Particles), MoveTemp(Triangles), MoveTemp(Materials), MoveTemp(FaceMap), MoveTemp(VertexIndexMap));
    FMemoryWriter Writer(Data.CollisionBytes);
    Chaos::FChaosArchive Archive(Writer);
    Archive << Geometry;
    Data.CollisionVersions = Writer.GetCustomVersions();
    Data.CollisionDeriveSeconds = FPlatformTime::Seconds() - Start;
    if (Writer.IsError())
    {
        Error = TEXT("Cannot serialize derived Chaos BVH");
        return false;
    }
    return true;
}
FMeshNaniteSettings FSCMeshes::NaniteSettings(const FSCDerivedMesh& Data)
{
    FMeshNaniteSettings Settings;
    Settings.bEnabled = Data.bEnableNanite;
    Settings.bExplicitTangents = true;
    Settings.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
    Settings.FallbackPercentTriangles = 1.0f;
    Settings.FallbackRelativeError = 0.0f;
    if (Data.bPlant && Data.bEnableNanite)
    {
        Settings.ShapePreservation = Data.bVoxelizePlant && NaniteVoxelsSupported()
            ? ENaniteShapePreservation::Voxelize : ENaniteShapePreservation::PreserveArea;
        Settings.NumRays = 64;
        Settings.bVoxelNDF = true;
        Settings.bVoxelOpacity = false;
        Settings.FallbackTarget = ENaniteFallbackTarget::RelativeError;
        Settings.FallbackRelativeError = 1.0f;
    }
    return Settings;
}

namespace
{
void CommitSource(UStaticMesh& Mesh)
{
#if WITH_EDITOR
    UStaticMesh::FCommitMeshDescriptionParams Commit;
    Commit.bMarkPackageDirty = false;
    Commit.bUseHashAsGuid = true;
    Mesh.GetPartial<FStaticMeshEditorData>().CommitMeshDescription(0, Commit);
#endif
}

// Instantiate in three steps, which the coarse and the fine build share: configure (game thread), build,
// then collision and stats once the render data exists.
UStaticMesh* ConfigureMesh(const FSCDerivedMesh& Data, UObject* Outer, FName Name, bool bBuildCollision, UMaterialInterface* Material,
                           FSCMeshBuildStats& Stats, bool bCoarseProxy = false, FMeshDescription* DeferredSource = nullptr)
{
    check(IsInGameThread());
    UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, Name, RF_Transient);
    Stats.NaniteReason = TEXT("disabled:empty_geometry");
    Stats.Triangles = Data.Description.Triangles().Num();
    if (Stats.Triangles == 0) return Mesh;
    Mesh->bSupportRayTracing = true;
    for (int32 I = 0; I < Data.MaterialNames.Num(); ++I)
    {
        [[maybe_unused]] auto& Slot = Mesh->GetStaticMaterials().Add_GetRef(
            FStaticMaterial(Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface), FName(*FString::Printf(TEXT("Slot_%d"), I))));
#if SC_WITH_MESH_BUILDER
        Slot.UVChannelData = FMeshUVChannelInfo(0.0f);
#endif
    }
    Mesh->GetPartial<FStaticMeshEngineData>().CreateBodySetup();
    auto* Body = Mesh->GetPartial<FStaticMeshEngineData>().GetBodySetup();
    Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
    Body->bDoubleSidedGeometry = true;
    Body->bNeverNeedsCookedCollisionData = true; // Avoid the synchronous implicit cook in Build().
    if (bCoarseProxy)
    {
        Stats.NaniteReason = TEXT("proxy:deferred_detail");
        return Mesh;
    }
#if WITH_EDITOR
    Mesh->bGenerateMeshDistanceField = Data.bEnableNanite;
    Mesh->GetNaniteSettings() = FSCMeshes::NaniteSettings(Data);
    Stats.bNaniteEnabled = Data.bEnableNanite;
    Stats.NaniteReason = Data.bEnableNanite ? TEXT("accepted") : TEXT("skipped:translucent");
    auto& Source = Mesh->GetPartial<FStaticMeshEditorData>();
    auto& Model = Source.AddSourceModel();
    Model.BuildSettings.bRecomputeNormals = false;
    Model.BuildSettings.bRecomputeTangents = !Data.bHasTangents;
    Model.BuildSettings.bUseMikkTSpace = true;
    Model.BuildSettings.bGenerateLightmapUVs = false;
    Model.BuildSettings.bUseFullPrecisionUVs = true;
    Model.BuildSettings.bUseHighPrecisionTangentBasis = true;
    Model.BuildSettings.bRemoveDegenerates = false;
    Model.BuildSettings.MaxLumenMeshCards = Data.bEnableNanite ? 12 : 0;
    if (DeferredSource)
        Source.CreateMeshDescription(0, MoveTemp(*DeferredSource));
    else
    {
        Source.CreateMeshDescription(0, Data.Description);
        CommitSource(*Mesh);
    }
    for (int32 I = 0; I < Data.MaterialNames.Num(); ++I)
    {
        FMeshSectionInfo Info(I);
        Info.bEnableCollision = bBuildCollision;
        Mesh->GetSectionInfoMap().Set(0, I, Info);
    }
#else
    Stats.NaniteReason = TEXT("disabled:non_editor_host");
#endif
    return Mesh;
}
void BuildRuntime(UStaticMesh* Mesh, const FSCDerivedMesh& Data, bool bCoarseProxy = false)
{
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bFastBuild = true;
    Params.bAllowCpuAccess = false;
    Params.bBuildSimpleCollision = false;
    if (bCoarseProxy)
    {
        Params.bCommitMeshDescription = false;
        auto& LOD = Params.PerLODOverrides.AddDefaulted_GetRef();
        LOD.bUseFullPrecisionUVs = true;
        LOD.bUseHighPrecisionTangentBasis = true;
    }
    Mesh->BuildFromMeshDescriptions({&Data.Description}, Params);
}
void AwaitRepresentations(UStaticMesh* Mesh, FSCMeshBuildStats& Stats)
{
    const double RepresentationStart = FPlatformTime::Seconds();
#if WITH_EDITOR
    if (GDistanceFieldAsyncQueue) GDistanceFieldAsyncQueue->BlockUntilBuildComplete(Mesh, false);
    if (GCardRepresentationAsyncQueue) GCardRepresentationAsyncQueue->BlockUntilBuildComplete(Mesh, false);
#endif
    Stats.RepresentationSeconds = FPlatformTime::Seconds() - RepresentationStart;
}
void SetCollisionReady(UBodySetup& Body)
{
    Body.bCreatedPhysicsMeshes = true;
    Body.bFailedToCreatePhysicsMeshes = false;
    Body.bHasCookedCollisionData = true;
    Body.bNeverNeedsCookedCollisionData = false;
}

bool FinishMesh(UStaticMesh* Mesh, const FSCDerivedMesh& Data, bool bBuildCollision, FSCMeshBuildStats& Stats,
                FString& Error, const UBodySetup* ProxyBody = nullptr)
{
    if (bBuildCollision)
    {
        auto* Body = Mesh->GetPartial<FStaticMeshEngineData>().GetBodySetup();
        // The coarse mesh already owns the exact, immutable collision geometry.
        if (ProxyBody && ProxyBody->TriMeshGeometries.Num() == 1)
        {
            Body->TriMeshGeometries = ProxyBody->TriMeshGeometries;
            SetCollisionReady(*Body);
            Stats.CollisionTriangles = Body->TriMeshGeometries[0]->Elements().GetNumTriangles();
        }
        else if (!FSCMeshes::InstallCollision(Body, Data.CollisionBytes, Data.CollisionVersions, Stats.CollisionTriangles, Error))
            return false;
        Stats.CollisionSeconds = Data.CollisionDeriveSeconds;
        Stats.bCollision = true;
    }
    const auto* Render = Mesh->GetRenderData();
    if (!Render || Render->LODResources.IsEmpty())
    {
        Error = TEXT("Static mesh build produced no render data");
        return false;
    }
    const auto& LOD = Render->LODResources[0];
    Stats.FallbackTriangles = LOD.GetNumTriangles();
    Stats.Clusters = Render->HasValidNaniteData() ? Render->GetNaniteResources()->NumClusters : 0;
    Stats.bDistanceField = LOD.DistanceFieldData != nullptr;
    Stats.bRayTracingGeometry = LOD.RayTracingGeometry != nullptr || (Render->RayTracingProxy && !Render->RayTracingProxy->LODs.IsEmpty() &&
                                                                      Render->RayTracingProxy->LODs[0].RayTracingGeometry);
#if WITH_EDITOR
    if (Stats.bNaniteEnabled && !Stats.Clusters) Stats.NaniteReason = TEXT("disabled:no_clusters");
    Stats.bMeshCards = LOD.CardRepresentationData != nullptr;
    Stats.Cards = LOD.CardRepresentationData ? LOD.CardRepresentationData->MeshCardsBuildData.CardBuildData.Num() : 0;
#endif
    return true;
}
} // namespace

namespace
{
Chaos::FTriangleMeshImplicitObjectPtr ReadCollision(const TArray<uint8>& Bytes, const FCustomVersionContainer& Versions)
{
    FMemoryReader Reader(Bytes);
    Reader.SetCustomVersions(Versions);
    Chaos::FChaosArchive Archive(Reader);
    Chaos::FTriangleMeshImplicitObjectPtr Geometry;
    Archive << Geometry;
    return Reader.IsError() ? nullptr : Geometry;
}
}

bool FSCMeshes::InstallCollision(UBodySetup* Body, const TArray<uint8>& Bytes, const FCustomVersionContainer& Versions,
                                      int32& TriangleCount, FString& Error)
{
    if (!Body || Bytes.IsEmpty())
    {
        Error = TEXT("Collision requested without a body or DeriveCollision data");
        return false;
    }
    const auto Geometry = ReadCollision(Bytes, Versions);
    if (!Geometry)
    {
        Error = TEXT("Cannot instantiate derived Chaos BVH");
        return false;
    }
    Body->TriMeshGeometries.Reset();
    Body->TriMeshGeometries.Add(Geometry);
    SetCollisionReady(*Body);
    TriangleCount = Geometry->Elements().GetNumTriangles();
    return true;
}

UStaticMesh* FSCMeshes::Instantiate(const FSCDerivedMesh& Data, UObject* Outer, FName Name, bool bBuildCollision,
                                          UMaterialInterface* Material, FSCMeshBuildStats& Stats, FString& Error, bool bCoarseProxy)
{
    UStaticMesh* Mesh = ConfigureMesh(Data, Outer, Name, bBuildCollision, Material, Stats, bCoarseProxy);
    if (Data.Description.Triangles().Num() == 0) return Mesh;
    const double Start = FPlatformTime::Seconds();
#if WITH_EDITOR
    if (bCoarseProxy) BuildRuntime(Mesh, Data, true);
    else
    {
        Mesh->Build(true);
        FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
    }
#else
    BuildRuntime(Mesh, Data);
#endif
    Stats.BuildSeconds = FPlatformTime::Seconds() - Start;
    if (!bCoarseProxy) AwaitRepresentations(Mesh, Stats);
    return FinishMesh(Mesh, Data, bBuildCollision, Stats, Error) ? Mesh : nullptr;
}

UStaticMesh* FSCMeshes::PrepareFineBuild(FSCDerivedMesh& Data, const UStaticMesh& Proxy, FName Name,
    bool bBuildCollision, FSCMeshBuildStats& Stats, UE::Tasks::FTask& SourceCommit)
{
    UStaticMesh* Mesh = ConfigureMesh(Data, Proxy.GetOuter(), Name, bBuildCollision, nullptr, Stats, false, &Data.Description);
#if WITH_EDITOR
    // The source model and its bulk-data UObject already exist. Commit only on this worker
    // until it returns, leaving package dirtying disabled as required by the engine API.
    SourceCommit = UE::Tasks::Launch(UE_SOURCE_LOCATION, [OwnedMesh = TStrongObjectPtr<UStaticMesh>(Mesh)] {
        CommitSource(*OwnedMesh);
    });
#endif
    return Mesh;
}

void FSCMeshes::SubmitFineBuild(UStaticMesh* Mesh, const FSCDerivedMesh& Data)
{
    check(IsInGameThread());
#if WITH_EDITOR
    Mesh->Build(true);
#else
    BuildRuntime(Mesh, Data);
#endif
}

bool FSCMeshes::IsFineBuildReady(const UStaticMesh* Mesh)
{
#if WITH_EDITOR
    // Keep the mesh unbound until all three engine compilers have applied their results. The
    // game-mode compiler would finish any unfinished static mesh attached to a live component.
    return !Mesh->IsCompiling() &&
        (!GDistanceFieldAsyncQueue || GDistanceFieldAsyncQueue->GetNumOutstandingTasks(Mesh) == 0) &&
        (!GCardRepresentationAsyncQueue || GCardRepresentationAsyncQueue->GetNumOutstandingTasks(Mesh) == 0);
#else
    return true;
#endif
}

bool FSCMeshes::FinishFineBuild(UStaticMesh* Mesh, const FSCDerivedMesh& Data, UStaticMesh* Proxy,
    bool bBuildCollision, bool bWait, FSCMeshBuildStats& Stats, FString& Error)
{
#if WITH_EDITOR
    if (bWait)
    {
        const double Start = FPlatformTime::Seconds();
        FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
        Stats.BuildSeconds += FPlatformTime::Seconds() - Start;
        AwaitRepresentations(Mesh, Stats);
    }
#endif
    check(IsFineBuildReady(Mesh));
    return FinishMesh(Mesh, Data, bBuildCollision, Stats, Error,
        bBuildCollision ? Proxy->GetPartial<FStaticMeshEngineData>().GetBodySetup() : nullptr);
}

#if SC_WITH_MESH_BUILDER
TUniquePtr<FSCRuntimeMeshData> FSCMeshes::BuildRuntimeNanite(const FSCDerivedMesh& Data, const FString& Label,
    FString& Error, const FSCRuntimeMeshCancel* Cancel)
{
    if ((Cancel && Cancel->IsCancelled()) || !Data.bEnableNanite || !Data.bHasGeometry)
    {
        Error = TEXT("no eligible geometry or build cancelled");
        return nullptr;
    }
    const FMeshDescription& Description = Data.Description;
    const FStaticMeshConstAttributes Attributes(Description);
    const auto Positions = Attributes.GetVertexPositions();
    const auto Normals = Attributes.GetVertexInstanceNormals();
    const auto Tangents = Attributes.GetVertexInstanceTangents();
    const auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    const auto Colors = Attributes.GetVertexInstanceColors();
    const auto UVs = Attributes.GetVertexInstanceUVs();
    FSCRuntimeMeshSource Source;
    Source.Name = Label;
    auto& Vertices = Source.Vertices;
    Vertices.UVs.SetNum(FMath::Max(1, UVs.GetNumChannels()));
    TArray<uint32> IndexByCorner;
    IndexByCorner.SetNumUninitialized(Description.VertexInstances().GetArraySize());
    for (const FVertexInstanceID Corner : Description.VertexInstances().GetElementIDs())
    {
        IndexByCorner[Corner.GetValue()] = Vertices.Position.Add(Positions[Description.GetVertexInstanceVertex(Corner)]);
        Vertices.TangentX.Add(Tangents[Corner]);
        Vertices.TangentY.Add((Normals[Corner] ^ Tangents[Corner]).GetSafeNormal() * Signs[Corner]);
        Vertices.TangentZ.Add(Normals[Corner]);
        Vertices.Color.Add(FLinearColor(Colors[Corner]).ToFColorSRGB());
        for (int32 Channel = 0; Channel < Vertices.UVs.Num(); ++Channel)
            Vertices.UVs[Channel].Add(Channel < UVs.GetNumChannels() ? UVs.Get(Corner, Channel) : FVector2f::ZeroVector);
    }
    Source.Indices.Reserve(Description.Triangles().Num() * 3);
    for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
    {
        const auto Triangles = Description.GetPolygonGroupTriangles(Group);
        if (Triangles.IsEmpty()) continue;
        if (!Data.MaterialNames.IsValidIndex(Group.GetValue()))
        {
            Error = TEXT("render section has no matching import slot");
            return nullptr;
        }
        Source.Sections.Add({Group.GetValue(), uint32(Source.Indices.Num()), uint32(Triangles.Num())});
        for (const FTriangleID Triangle : Triangles)
            for (const FVertexInstanceID Corner : Description.GetTriangleVertexInstances(Triangle))
                Source.Indices.Add(IndexByCorner[Corner.GetValue()]);
    }
    FSCRuntimeMeshOptions Options;
    Options.bCollision = false; // The importer has the exact, unsplit Chaos geometry.
    const FMeshNaniteSettings Settings = NaniteSettings(Data);
    auto Built = SCRuntimeMesh::Build(MoveTemp(Source), Options, Error, Cancel, &Settings);
    if (Built)
        for (auto& Section : Built->Render->LODResources[0].Sections)
            Section.bEnableCollision = !Data.CollisionBytes.IsEmpty();
    return Built;
}

UStaticMesh* FSCMeshes::InstallRuntimeNanite(FSCRuntimeMeshData& Render, UObject* Outer, int32 MaterialSlots,
    const FSCDerivedMesh& Collision, const UStaticMesh* Proxy, FSCMeshBuildStats& Stats, FString& Error, bool* bInstallRefused)
{
    if (bInstallRefused) *bInstallRefused = false;
    const UBodySetup* Body = Proxy ? Proxy->GetPartial<FStaticMeshEngineData>().GetBodySetup() : nullptr;
    if (Body && Body->TriMeshGeometries.Num() == 1)
        Render.Collision = Body->TriMeshGeometries[0];
    else if (!Collision.CollisionBytes.IsEmpty())
    {
        Render.Collision = ReadCollision(Collision.CollisionBytes, Collision.CollisionVersions);
        if (!Render.Collision)
        {
            Error = TEXT("Cannot instantiate derived Chaos BVH");
            return nullptr;
        }
    }
    TArray<UMaterialInterface*> Materials;
    Materials.SetNumZeroed(MaterialSlots);
    if (Proxy)
        for (int32 Slot = 0; Slot < MaterialSlots; ++Slot) Materials[Slot] = Proxy->GetMaterial(Slot);
    UStaticMesh* Mesh = SCRuntimeMesh::Install(Render, Outer, Materials, Error);
    if (bInstallRefused) *bInstallRefused = !Mesh;
    if (!Mesh) return nullptr;
    for (int32 Slot = 0; Slot < MaterialSlots; ++Slot)
        Mesh->GetStaticMaterials()[Slot].MaterialSlotName = FName(*FString::Printf(TEXT("Slot_%d"), Slot));
    Stats.Triangles = Render.Stats.Triangles;
    Stats.BuildSeconds = Render.Stats.WorkerMs() / 1000.0;
    Stats.bNaniteEnabled = true;
    Stats.NaniteReason = TEXT("accepted");
    if (Render.Collision)
    {
        Stats.bCollision = true;
        Stats.CollisionTriangles = Render.Collision->Elements().GetNumTriangles();
    }
    return FinishMesh(Mesh, Collision, false, Stats, Error) ? Mesh : nullptr;
}
#endif

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCFineBuildTest, "SCBridge.Import.GeometryStreaming.FineBuild",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCFineBuildTest::RunTest(const FString&)
{
    FSCDerivedMesh Data;
    Data.MaterialNames.Add(TEXT("Synthetic"));
    Data.bHasGeometry = true;
    Data.bEnableNanite = false;
    Data.bHasTangents = true;
    FStaticMeshAttributes Attributes(Data.Description);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(1);
    const auto Group = Data.Description.CreatePolygonGroup();
    TArray<FVertexInstanceID> Corners;
    for (const FVector3f Position : {FVector3f(0, -100, -100), FVector3f(0, 100, -100), FVector3f(0, 0, 100)})
    {
        const auto Vertex = Data.Description.CreateVertex();
        Attributes.GetVertexPositions()[Vertex] = Position;
        const auto Corner = Data.Description.CreateVertexInstance(Vertex);
        Attributes.GetVertexInstanceNormals()[Corner] = FVector3f(1, 0, 0);
        Attributes.GetVertexInstanceTangents()[Corner] = FVector3f(0, 1, 0);
        Attributes.GetVertexInstanceBinormalSigns()[Corner] = 1;
        Corners.Add(Corner);
    }
    Data.Description.CreateTriangle(Group, Corners);
    FString Error;
    if (!TestTrue(*Error, FSCMeshes::DeriveCollision(Data, Error))) return false;
    FSCMeshBuildStats ProxyStats, FineStats;
    UStaticMesh* Proxy = FSCMeshes::Instantiate(Data, GetTransientPackage(), NAME_None, true, nullptr, ProxyStats, Error, true);
    if (!TestNotNull(*Error, Proxy)) return false;
    UE::Tasks::FTask SourceCommit;
    UStaticMesh* Fine = FSCMeshes::PrepareFineBuild(Data, *Proxy, NAME_None, true, FineStats, SourceCommit);
    SourceCommit.Wait();
    FSCMeshes::SubmitFineBuild(Fine, Data);
    if (!TestTrue(*Error, FSCMeshes::FinishFineBuild(Fine, Data, Proxy, true, true, FineStats, Error))) return false;
    TestTrue(TEXT("capture waits for all fine work"), FSCMeshes::IsFineBuildReady(Fine));
    TestEqual(TEXT("fine render triangles"), FineStats.Triangles, 1);
    auto* FineBody = Fine->GetPartial<FStaticMeshEngineData>().GetBodySetup();
    auto* ProxyBody = Proxy->GetPartial<FStaticMeshEngineData>().GetBodySetup();
    if (!TestEqual(TEXT("exact fine collision shapes"), FineBody->TriMeshGeometries.Num(), 1)) return false;
    TestTrue(TEXT("fine build reuses the exact proxy collision"), FineBody->TriMeshGeometries[0] == ProxyBody->TriMeshGeometries[0]);
    ProxyBody->ClearPhysicsMeshes();
    TestEqual(TEXT("recycled proxy releases only its own collision reference"), FineBody->TriMeshGeometries[0]->Elements().GetNumTriangles(), 1);
    return !HasAnyErrors();
}
#endif
