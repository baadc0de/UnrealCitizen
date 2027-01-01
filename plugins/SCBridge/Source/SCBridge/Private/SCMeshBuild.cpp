// Static mesh partitioning, worker-thread Chaos derivation, and game-thread UObject construction.
#include "SCMeshes.h"
#include "Components.h"
#include "Engine/StaticMesh.h"
#include "Engine/MeshNaniteSettings.h"
#include "HAL/PlatformTLS.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "Util/ColorConstants.h"
#include "StaticMeshResources.h"
#include "StaticMeshEngineData.h"
#include "StaticMeshNaniteData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "RenderUtils.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/NaniteResources.h"
#include "NaniteDefinitions.h"
#include "UObject/StrongObjectPtrTemplates.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Chaos/ChaosArchive.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#if SC_WITH_MESH_BUILDER
#include "SCRuntimeMesh.h"
#endif
#if WITH_EDITOR
#include "NaniteBuilder.h"
#include "StaticMeshEditorData.h"
#include "StaticMeshCompiler.h"
#include "DistanceFieldAtlas.h"
#include "MeshCardBuild.h"
#endif

FSCPlainMeshData::FSCPlainMeshData() = default;
FSCPlainMeshData::~FSCPlainMeshData() = default;

DEFINE_LOG_CATEGORY_STATIC(LogSCMeshBuild, Log, All);

namespace
{
bool CheckNaniteUvSets(const FSCDerivedMesh& Data, const FString& Label, FString& Error)
{
    const int32 Count = FStaticMeshConstAttributes(Data.Description).GetVertexInstanceUVs().GetNumChannels();
    if (Count <= NANITE_MAX_UVS) return true;
    Error = FString::Printf(TEXT("Nanite refused %ls with %d UV sets (limit %d)"), *Label, Count, NANITE_MAX_UVS);
    UE_LOGF(LogSCMeshBuild, Warning, "%ls", *Error);
    return false;
}
}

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
struct FExtractedSection
{
    int32 MaterialIndex = 0;
    uint32 FirstIndex = 0;
    uint32 NumTriangles = 0;
    uint32 MinVertexIndex = 0;
    uint32 MaxVertexIndex = 0;
};

double MillisecondsSince(double& Clock)
{
    const double Now = FPlatformTime::Seconds();
    const double Elapsed = (Now - Clock) * 1000.0;
    Clock = Now;
    return Elapsed;
}

// Worker-safe extraction shared by plain and runtime-Nanite builds: positions, tangents, all UV channels, sRGB
// vertex colours, indices and sections in polygon-group order. Touches no UObjects.
bool ExtractMeshData(const FSCDerivedMesh& Data, FMeshBuildVertexData& OutVertices, TArray<uint32>& OutIndices,
                     TArray<FExtractedSection>& OutSections, FString& Error)
{
    const FMeshDescription& Description = Data.Description;
    if (Description.Triangles().Num() == 0)
    {
        Error = TEXT("no triangles");
        return false;
    }
    const FStaticMeshConstAttributes Attributes(Description);
    const auto Positions = Attributes.GetVertexPositions();
    if (!Positions.IsValid())
    {
        Error = TEXT("missing vertex positions");
        return false;
    }
    const auto Normals = Attributes.GetVertexInstanceNormals();
    const auto Tangents = Attributes.GetVertexInstanceTangents();
    const auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    const auto Colors = Attributes.GetVertexInstanceColors();
    const auto UVs = Attributes.GetVertexInstanceUVs();
    const int32 SourceUVs = UVs.IsValid() ? UVs.GetNumChannels() : 0;
    if (SourceUVs > MAX_STATIC_TEXCOORDS)
    {
        Error = TEXT("too many UV channels");
        return false;
    }
    const int32 NumUVs = FMath::Max(1, SourceUVs);
    const int32 NumCorners = Description.VertexInstances().Num();
    OutVertices.Empty(NumCorners, NumUVs);
    OutVertices.Color.Reserve(NumCorners);

    TArray<uint32> IndexByCorner;
    IndexByCorner.SetNumUninitialized(Description.VertexInstances().GetArraySize());
    for (const FVertexInstanceID Corner : Description.VertexInstances().GetElementIDs())
    {
        const FVector3f Normal = Normals.IsValid() ? Normals[Corner] : FVector3f::ZAxisVector;
        const FVector3f Tangent = Tangents.IsValid() ? Tangents[Corner] : FVector3f::XAxisVector;
        const float Sign = Signs.IsValid() ? Signs[Corner] : 1.0f;
        IndexByCorner[Corner.GetValue()] = OutVertices.Position.Add(Positions[Description.GetVertexInstanceVertex(Corner)]);
        OutVertices.TangentX.Add(Tangent);
        OutVertices.TangentY.Add((Normal ^ Tangent).GetSafeNormal() * Sign);
        OutVertices.TangentZ.Add(Normal);
        OutVertices.Color.Add(Colors.IsValid() ? FLinearColor(Colors[Corner]).ToFColorSRGB() : FColor::White);
        for (int32 Channel = 0; Channel < NumUVs; ++Channel)
            OutVertices.UVs[Channel].Add(Channel < SourceUVs ? UVs.Get(Corner, Channel) : FVector2f::ZeroVector);
    }

    OutIndices.Reserve(Description.Triangles().Num() * 3);
    for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
    {
        const auto Triangles = Description.GetPolygonGroupTriangles(Group);
        if (Triangles.IsEmpty()) continue;
        if (!Data.MaterialNames.IsValidIndex(Group.GetValue()))
        {
            Error = TEXT("render section has no matching import slot");
            return false;
        }
        FExtractedSection Section;
        Section.MaterialIndex = Group.GetValue();
        Section.FirstIndex = uint32(OutIndices.Num());
        Section.NumTriangles = uint32(Triangles.Num());
        Section.MinVertexIndex = MAX_uint32;
        Section.MaxVertexIndex = 0;
        for (const FTriangleID Triangle : Triangles)
            for (const FVertexInstanceID Corner : Description.GetTriangleVertexInstances(Triangle))
            {
                const uint32 Index = IndexByCorner[Corner.GetValue()];
                Section.MinVertexIndex = FMath::Min(Section.MinVertexIndex, Index);
                Section.MaxVertexIndex = FMath::Max(Section.MaxVertexIndex, Index);
                OutIndices.Add(Index);
            }
        OutSections.Add(Section);
    }
    if (OutSections.IsEmpty() || OutIndices.IsEmpty())
    {
        Error = TEXT("no triangles");
        return false;
    }
    return true;
}

void InstallPlainOnMesh(UStaticMesh& Mesh, FSCPlainMeshData& Built, bool bEnableCollision)
{
    check(IsInGameThread() && Built.Render);
    if (Mesh.AreRenderingResourcesInitialized())
    {
        Mesh.ReleaseResources();
        Mesh.ReleaseResourcesFence.Wait();
    }
    Mesh.NeverStream = true;
    Mesh.bSupportRayTracing = true;
    for (int32 SlotIndex = 0; SlotIndex < Mesh.GetStaticMaterials().Num(); ++SlotIndex)
    {
        if (const FMeshUVChannelInfo* Density = Built.UVDensities.Find(SlotIndex))
            Mesh.GetStaticMaterials()[SlotIndex].UVChannelData = *Density;
        else if (!Mesh.GetStaticMaterials()[SlotIndex].UVChannelData.bInitialized)
            Mesh.GetStaticMaterials()[SlotIndex].UVChannelData = FMeshUVChannelInfo(0.0f);
    }
    FStaticMeshLODResources& LOD = Built.Render->LODResources[0];
    for (FStaticMeshSection& Section : LOD.Sections) Section.bEnableCollision = bEnableCollision;
#if WITH_EDITOR
    // In uncooked editor targets FStaticMeshRenderData::InitResources runs ResolveSectionInfo, which overwrites each
    // LOD section's MaterialIndex and flags from SectionInfoMap; populate it first so sections survive intact.
    for (int32 SectionIndex = 0; SectionIndex < LOD.Sections.Num(); ++SectionIndex)
    {
        const FStaticMeshSection& Section = LOD.Sections[SectionIndex];
        FMeshSectionInfo Info(Section.MaterialIndex);
        Info.bEnableCollision = Section.bEnableCollision;
        Info.bCastShadow = Section.bCastShadow;
        Info.bVisibleInRayTracing = Section.bVisibleInRayTracing;
        Info.bAffectDistanceFieldLighting = Section.bAffectDistanceFieldLighting;
        Info.bForceOpaque = Section.bForceOpaque;
        Mesh.GetSectionInfoMap().Set(0, SectionIndex, Info);
    }
#endif
    Mesh.SetRenderData(MoveTemp(Built.Render));
    Mesh.InitResources();
    Mesh.CalculateExtendedBounds();
}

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
bool BuildRuntime(UStaticMesh* Mesh, const FSCDerivedMesh& Data, bool bEnableCollision, FString& Error)
{
    auto Built = FSCMeshes::BuildPlain(Data, Error);
    if (!Built) return false;
    InstallPlainOnMesh(*Mesh, *Built, bEnableCollision);
    return true;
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
    if (!bCoarseProxy && Data.bEnableNanite && !CheckNaniteUvSets(Data, Name.ToString(), Error)) return nullptr;
    UStaticMesh* Mesh = ConfigureMesh(Data, Outer, Name, bBuildCollision, Material, Stats, bCoarseProxy);
    if (Data.Description.Triangles().Num() == 0) return Mesh;
    const double Start = FPlatformTime::Seconds();
#if WITH_EDITOR
    if (bCoarseProxy)
    {
        if (!BuildRuntime(Mesh, Data, bBuildCollision, Error)) return nullptr;
    }
    else
    {
        Mesh->Build(true);
        FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
    }
#else
    if (!BuildRuntime(Mesh, Data, bBuildCollision, Error)) return nullptr;
#endif
    Stats.BuildSeconds = FPlatformTime::Seconds() - Start;
    if (!bCoarseProxy) AwaitRepresentations(Mesh, Stats);
    return FinishMesh(Mesh, Data, bBuildCollision, Stats, Error) ? Mesh : nullptr;
}

UStaticMesh* FSCMeshes::PrepareFineBuild(FSCDerivedMesh& Data, const UStaticMesh& Proxy, FName Name,
    bool bBuildCollision, FSCMeshBuildStats& Stats, UE::Tasks::FTask& SourceCommit)
{
    FString Error;
    if (Data.bEnableNanite && !CheckNaniteUvSets(Data, Name.ToString(), Error)) return nullptr;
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
    FString Ignored;
    BuildRuntime(Mesh, Data, !Data.CollisionBytes.IsEmpty(), Ignored);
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

TUniquePtr<FSCPlainMeshData> FSCMeshes::BuildPlain(const FSCDerivedMesh& Data, FString& Error)
{
    double Clock = FPlatformTime::Seconds();
    FMeshBuildVertexData Vertices;
    TArray<uint32> Indices;
    TArray<FExtractedSection> Sections;
    if (!ExtractMeshData(Data, Vertices, Indices, Sections, Error)) return nullptr;

    auto Result = MakeUnique<FSCPlainMeshData>();
    Result->MaterialSlots = Data.MaterialNames.Num();
    auto& Stats = Result->Stats;
    Stats.Triangles = Indices.Num() / 3;
    Stats.BuildThread = FPlatformTLS::GetCurrentThreadId();
    Stats.bBuiltOnGameThread = IsInGameThread();

    Result->Render = MakeUnique<FStaticMeshRenderData>();
    FStaticMeshRenderData& Render = *Result->Render;
    Render.AllocateLODResources(1);
    FStaticMeshLODResources& LOD = Render.LODResources[0];

    Render.Bounds = FBoxSphereBounds(FBoxSphereBounds3f(Vertices.Position.GetData(), Vertices.Position.Num()));
    LOD.SourceMeshBounds = Render.Bounds;

    const FConstMeshBuildVertexView View = MakeConstMeshBuildVertexView(Vertices);
    LOD.VertexBuffers.PositionVertexBuffer.Init(View, false);
    FStaticMeshVertexBufferFlags Flags;
    Flags.bNeedsCPUAccess = false;
    LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
    LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseHighPrecisionTangentBasis(true);
    LOD.VertexBuffers.StaticMeshVertexBuffer.Init(View, Flags);
    LOD.bHasColorVertexData = true;
    LOD.VertexBuffers.ColorVertexBuffer.Init(View, false);

    // UV densities in cm per UV unit, per section (editor-only fields) and per material slot (texture streaming).
    struct FAreas
    {
        double World = 0;
        double Flat[MAX_STATIC_TEXCOORDS] = {};
    };
    TMap<int32, FAreas> MaterialAreas;
    const int32 NumUVs = Vertices.UVs.Num();
    const int32 StreamUVs = FMath::Min(NumUVs, int32(MAX_TEXCOORDS));

    for (const FExtractedSection& From : Sections)
    {
        FStaticMeshSection& To = LOD.Sections.AddDefaulted_GetRef();
        To.MaterialIndex = From.MaterialIndex;
        To.FirstIndex = From.FirstIndex;
        To.NumTriangles = From.NumTriangles;
        To.MinVertexIndex = From.MinVertexIndex;
        To.MaxVertexIndex = From.MaxVertexIndex;
        To.bEnableCollision = false;
        To.bCastShadow = !Data.NoShadowSlots.Contains(From.MaterialIndex);
        To.bVisibleInRayTracing = !Data.NoRayTracingSlots.Contains(From.MaterialIndex);
        To.bAffectDistanceFieldLighting = false;
        To.bForceOpaque = false;

        FAreas SectionAreas;
        for (uint32 I = From.FirstIndex; I < From.FirstIndex + From.NumTriangles * 3; I += 3)
        {
            const uint32 A = Indices[I], B = Indices[I + 1], C = Indices[I + 2];
            SectionAreas.World += ((Vertices.Position[B] - Vertices.Position[A]) ^ (Vertices.Position[C] - Vertices.Position[A])).Size();
            for (int32 Channel = 0; Channel < NumUVs; ++Channel)
            {
                const auto& UV = Vertices.UVs[Channel];
                SectionAreas.Flat[Channel] += FMath::Abs((UV[B] - UV[A]) ^ (UV[C] - UV[A]));
            }
        }
        FAreas& MaterialSum = MaterialAreas.FindOrAdd(From.MaterialIndex);
        MaterialSum.World += SectionAreas.World;
        for (int32 Channel = 0; Channel < NumUVs; ++Channel)
        {
            MaterialSum.Flat[Channel] += SectionAreas.Flat[Channel];
#if WITH_EDITORONLY_DATA
            if (SectionAreas.Flat[Channel] > 0.0)
            {
                To.UVDensities[Channel] = float(FMath::Sqrt(SectionAreas.World / SectionAreas.Flat[Channel]));
                To.Weights[Channel] = float(SectionAreas.World);
            }
#endif
        }
    }
    for (const auto& [Material, Sum] : MaterialAreas)
    {
        FMeshUVChannelInfo& Density = Result->UVDensities.Add(Material, FMeshUVChannelInfo(0.0f));
        for (int32 Channel = 0; Channel < StreamUVs; ++Channel)
            if (Sum.Flat[Channel] > 0.0) Density.LocalUVDensities[Channel] = float(FMath::Sqrt(Sum.World / Sum.Flat[Channel]));
    }

    LOD.IndexBuffer.SetIndices(Indices,
        Vertices.Position.Num() > MAX_uint16 ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit);
    LOD.bBuffersInlined = true;

    const int64 NumVertices = Vertices.Position.Num();
    const int64 Bytes = NumVertices * LOD.VertexBuffers.PositionVertexBuffer.GetStride() +
                        int64(LOD.VertexBuffers.StaticMeshVertexBuffer.GetResourceSize()) +
                        NumVertices * LOD.VertexBuffers.ColorVertexBuffer.GetStride() +
                        int64(LOD.IndexBuffer.GetIndexDataSize());
    LOD.BuffersSize = uint32(FMath::Min<int64>(Bytes, MAX_uint32));
    Render.ScreenSize[0].Default = 1.0f;
    Render.NumInlinedLODs = 1;
    Render.CurrentFirstLODIdx = 0;
    Stats.Bytes = Bytes;
    Stats.BuildMs = MillisecondsSince(Clock);

#if RHI_RAYTRACING
#if WITH_EDITOR
    Render.InitializeRayTracingRepresentationFromRenderingLODs();
#else
    if (IsRayTracingAllowed()) Render.InitializeRayTracingRepresentationFromRenderingLODs();
#endif
#endif
    Stats.RayTracingMs = MillisecondsSince(Clock);
    return Result;
}

UStaticMesh* FSCMeshes::InstallPlain(FSCPlainMeshData& Built, UObject* Outer, FName Name,
    TConstArrayView<UMaterialInterface*> Materials, FSCMeshBuildStats& Stats, FString& Error)
{
    check(IsInGameThread());
    if (!Built.Render || Built.Render->LODResources.IsEmpty())
    {
        Error = TEXT("plain mesh has no render data");
        return nullptr;
    }
    const double Start = FPlatformTime::Seconds();
    UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer ? Outer : GetTransientPackage(), Name, RF_Transient);
    const int32 SlotCount = FMath::Max(Built.MaterialSlots, Materials.Num());
    for (int32 I = 0; I < SlotCount; ++I)
    {
        UMaterialInterface* Mat = I < Materials.Num() && Materials[I] ? Materials[I] : UMaterial::GetDefaultMaterial(MD_Surface);
        Mesh->GetStaticMaterials().Add(FStaticMaterial(Mat, FName(*FString::Printf(TEXT("Slot_%d"), I))));
    }
    InstallPlainOnMesh(*Mesh, Built, /*bEnableCollision*/ false);
    Built.Stats.InstallMs = (FPlatformTime::Seconds() - Start) * 1000.0;

    Stats = FSCMeshBuildStats();
    Stats.Triangles = Built.Stats.Triangles;
    Stats.BuildSeconds = Built.Stats.WorkerMs() / 1000.0;
    Stats.NaniteReason = TEXT("disabled:plain");
    FSCDerivedMesh Empty;
    return FinishMesh(Mesh, Empty, /*bBuildCollision*/ false, Stats, Error) ? Mesh : nullptr;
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
    FSCRuntimeMeshSource Source;
    Source.Name = Label;
    TArray<FExtractedSection> Sections;
    if (!ExtractMeshData(Data, Source.Vertices, Source.Indices, Sections, Error)) return nullptr;
    Source.Sections.Reserve(Sections.Num());
    for (const FExtractedSection& Section : Sections)
        Source.Sections.Add({Section.MaterialIndex, Section.FirstIndex, Section.NumTriangles, false,
                             !Data.NoShadowSlots.Contains(Section.MaterialIndex),
                             !Data.NoRayTracingSlots.Contains(Section.MaterialIndex)});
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

#if WITH_EDITOR || SC_WITH_MESH_BUILDER
namespace
{
#if WITH_EDITOR && !SC_WITH_MESH_BUILDER
Nanite::IBuilderModule* GNaniteBuilderForGate = nullptr;
#endif

#if RHI_RAYTRACING
void ReadRayTracingSlots(FStaticMeshRenderData& Render, FSCNaniteBuildCheck& Out)
{
    if (!Render.RayTracingProxy) Render.InitializeRayTracingRepresentationFromRenderingLODs();
    const FStaticMeshRayTracingProxyLOD& Proxy = Render.RayTracingProxy->LODs[0];
    FRayTracingGeometryInitializer RayTracing;
    Proxy.SetupRayTracingGeometryInitializer(RayTracing, {}, NAME_None);
    for (int32 Index = 0; Index < RayTracing.Segments.Num(); ++Index)
        if (RayTracing.Segments[Index].bEnabled)
            Out.RayTracingMaterialSlots.Add((*Proxy.Sections)[Index].MaterialIndex);
}
#endif
} // namespace

void FSCMeshes::PrepareNaniteBuilder()
{
    check(IsInGameThread());
#if SC_WITH_MESH_BUILDER
    SCRuntimeMesh::Prepare();
#elif WITH_EDITOR
    if (!GNaniteBuilderForGate) GNaniteBuilderForGate = &Nanite::IBuilderModule::Get();
#endif
}

bool FSCMeshes::BuildNaniteForGate(const FSCDerivedMesh& Data, const FString& Label, FSCNaniteBuildCheck& Out,
    FString& Error, const FMeshNaniteSettings* SettingsOverride)
{
    Out = FSCNaniteBuildCheck();
    if (!Data.bEnableNanite || !Data.bHasGeometry)
    {
        Error = TEXT("no eligible geometry for Nanite build");
        return false;
    }

    if (!CheckNaniteUvSets(Data, Label, Error)) return false;
    FMeshNaniteSettings Settings = SettingsOverride ? *SettingsOverride : NaniteSettings(Data);
    Settings.bEnabled = true;
    Settings.TargetMinimumResidencyInKB = MAX_uint32;

    FMeshBuildVertexData Vertices;
    TArray<uint32> Indices;
    TArray<FExtractedSection> Sections;
    if (!ExtractMeshData(Data, Vertices, Indices, Sections, Error)) return false;

    // Keep the exact input positions, colours, indices and section shadow flags handed to Nanite's builder
    // (never read fallback triangles).
    Out.InputPositions = Vertices.Position;
    Out.InputIndices = Indices;
    Out.InputColors = Vertices.Color;
    Out.SourceUvSets = Vertices.UVs.Num();
    Out.SectionCastShadows.Reserve(Sections.Num());
    for (const FExtractedSection& Section : Sections)
        Out.SectionCastShadows.Add(!Data.NoShadowSlots.Contains(Section.MaterialIndex));
    Out.NumSourceTriangles = uint32(Indices.Num() / 3);

#if SC_WITH_MESH_BUILDER
    FSCRuntimeMeshSource Source;
    Source.Name = Label;
    Source.Vertices = MoveTemp(Vertices);
    Source.Indices = MoveTemp(Indices);
    Source.Sections.Reserve(Sections.Num());
    for (const FExtractedSection& Section : Sections)
        Source.Sections.Add({Section.MaterialIndex, Section.FirstIndex, Section.NumTriangles, false,
                             !Data.NoShadowSlots.Contains(Section.MaterialIndex),
                             !Data.NoRayTracingSlots.Contains(Section.MaterialIndex)});
    FSCRuntimeMeshOptions Options;
    Options.bCollision = false;
    TUniquePtr<FSCRuntimeMeshData> Built = SCRuntimeMesh::Build(MoveTemp(Source), Options, Error, nullptr, &Settings);
    if (!Built || !Built->Render || !Built->Render->HasValidNaniteData())
    {
        if (Error.IsEmpty()) Error = TEXT("runtime Nanite build returned no data");
        return false;
    }
    const Nanite::FResources& Resources = Built->Render->NaniteData->Resources;
    if (Resources.NumClusters == 0 || Resources.HasStreamingData())
    {
        Error = TEXT("runtime Nanite build produced no clusters or left streaming pages outside RootData");
        return false;
    }
    Out.PositionPrecision = Resources.PositionPrecision;
    Out.NumClusters = Resources.NumClusters;
    Out.NumRootPages = Resources.NumRootPages;
    Out.NumKeptTriangles = Resources.NumInputTriangles;
    Out.BuiltUvSets = Built->Render->LODResources[0].VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords();
#if RHI_RAYTRACING
    ReadRayTracingSlots(*Built->Render, Out);
#endif
    return true;
#elif WITH_EDITOR
    Nanite::IBuilderModule* Builder = GNaniteBuilderForGate;
    if (!Builder)
    {
        if (!IsInGameThread())
        {
            Error = TEXT("call FSCMeshes::PrepareNaniteBuilder() on the game thread first");
            return false;
        }
        Builder = &Nanite::IBuilderModule::Get();
        GNaniteBuilderForGate = Builder;
    }

    Nanite::IBuilderModule::FInputMeshData Input;
    Input.DebugName = Label;
    const FBox3f Box(Vertices.Position);
    for (const FExtractedSection& From : Sections)
    {
        auto& To = Input.Sections.AddDefaulted_GetRef();
        To.MaterialIndex = From.MaterialIndex;
        To.FirstIndex = From.FirstIndex;
        To.NumTriangles = From.NumTriangles;
        To.MinVertexIndex = From.MinVertexIndex;
        To.MaxVertexIndex = From.MaxVertexIndex;
        To.Flags = {};
        if (!Data.NoRayTracingSlots.Contains(From.MaterialIndex))
            To.Flags |= Nanite::EMeshDataSectionFlags::VisibleInRayTracing;
        if (!Data.NoShadowSlots.Contains(From.MaterialIndex))
            To.Flags |= Nanite::EMeshDataSectionFlags::CastShadow;
    }
    if (!Builder->BuildMaterialIndices(Input.Sections, Out.NumSourceTriangles, Input.MaterialIndices, Label))
    {
        Error = TEXT("Nanite BuildMaterialIndices refused the sections");
        return false;
    }
    Input.NumTexCoords = uint8(Vertices.UVs.Num());
    Input.Vertices = MoveTemp(Vertices);
    Input.TriangleIndices = MoveTemp(Indices);
    Input.TriangleCounts.Add(Out.NumSourceTriangles);
    Input.VertexBounds += Box.Min;
    Input.VertexBounds += Box.Max;

    Nanite::FResources Resources;
    Nanite::IBuilderModule::FOutputMeshData Fallback;
    if (!Builder->Build(Resources, Input, Data.NoRayTracingSlots.IsEmpty() ? nullptr : &Fallback,
                        nullptr, nullptr, Settings) || Resources.NumClusters == 0)
    {
        Error = TEXT("Nanite builder refused the mesh");
        return false;
    }
    if (Resources.HasStreamingData())
    {
        Error = TEXT("Nanite left streaming pages outside RootData");
        return false;
    }

    Out.PositionPrecision = Resources.PositionPrecision;
    Out.NumClusters = Resources.NumClusters;
    Out.NumRootPages = Resources.NumRootPages;
    Out.NumKeptTriangles = Resources.NumInputTriangles;
    Out.BuiltUvSets = Fallback.Vertices.UVs.Num();
#if RHI_RAYTRACING
    if (!Fallback.TriangleIndices.IsEmpty())
    {
        // The editor builder supplies the fallback used to construct the ray-tracing proxy.
        FStaticMeshRenderData Render;
        Render.AllocateLODResources(1);
        FStaticMeshLODResources& LOD = Render.LODResources[0];
        LOD.VertexBuffers.PositionVertexBuffer.Init(MakeConstMeshBuildVertexView(Fallback.Vertices), false);
        LOD.IndexBuffer.SetIndices(Fallback.TriangleIndices,
            Fallback.Vertices.Position.Num() > MAX_uint16 ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit);
        for (const auto& From : Fallback.Sections)
        {
            auto& Section = LOD.Sections.AddDefaulted_GetRef();
            Section.MaterialIndex = From.MaterialIndex;
            Section.FirstIndex = From.FirstIndex;
            Section.NumTriangles = From.NumTriangles;
            Section.bVisibleInRayTracing = EnumHasAnyFlags(From.Flags, Nanite::EMeshDataSectionFlags::VisibleInRayTracing);
        }
        ReadRayTracingSlots(Render, Out);
    }
#endif
    return true;
#endif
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
