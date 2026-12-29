// Runtime Nanite meshes: the worker's build and the game thread's install (WP-U7).
#include "SCRuntimeMesh.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "DistanceFieldVolumeData.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTLS.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshCardRepresentation.h"
#include "NaniteBuilder.h"
#include "PhysicsEngine/BodySetup.h"
#include "RenderUtils.h"
#include "SCEngineMeshRepresentation.h"
#include "StaticMeshEngineData.h"
#include "StaticMeshNaniteData.h"
#include "StaticMeshResources.h"

FSCRuntimeMeshData::FSCRuntimeMeshData() = default;
FSCRuntimeMeshData::~FSCRuntimeMeshData() = default;

namespace
{
double MillisecondsSince(double& Start)
{
    const double Now = FPlatformTime::Seconds();
    const double Elapsed = (Now - Start) * 1000.0;
    Start = Now;
    return Elapsed;
}

FString Validate(const FSCRuntimeMeshSource& Source)
{
    const int32 Vertices = Source.Vertices.Position.Num();
    if (Vertices == 0 || Source.Indices.IsEmpty() || Source.Indices.Num() % 3 != 0) return TEXT("no triangles");
    if (Source.Vertices.TangentX.Num() != Vertices || Source.Vertices.TangentY.Num() != Vertices || Source.Vertices.TangentZ.Num() != Vertices)
        return TEXT("every vertex needs its tangents and normal");
    if (Source.Vertices.UVs.IsEmpty() || Source.Vertices.UVs.Num() > MAX_STATIC_TEXCOORDS) return TEXT("1 to 8 UV channels are needed");
    for (const auto& Channel : Source.Vertices.UVs)
        if (Channel.Num() != Vertices) return TEXT("a UV channel does not match the vertices");
    if (!Source.Vertices.Color.IsEmpty() && Source.Vertices.Color.Num() != Vertices) return TEXT("the colours do not match the vertices");
    if (Source.Sections.IsEmpty() || Source.Sections.Num() > Nanite::MaxSectionArraySize) return TEXT("1 to 64 sections are needed");
    uint32 Next = 0;
    for (const auto& Section : Source.Sections)
    {
        if (Section.FirstIndex != Next || Section.Triangles == 0 || Section.Material < 0) return TEXT("the sections leave gaps or are empty");
        Next += Section.Triangles * 3;
    }
    if (Next != uint32(Source.Indices.Num())) return TEXT("the sections do not cover the indices");
    for (const uint32 Index : Source.Indices)
        if (Index >= uint32(Vertices)) return TEXT("an index is out of range");
    return {};
}

void VertexRange(const TArray<uint32>& Indices, uint32 First, uint32 Triangles, uint32& OutMin, uint32& OutMax)
{
    OutMin = MAX_uint32;
    OutMax = 0;
    for (uint32 I = First; I < First + Triangles * 3; ++I)
    {
        OutMin = FMath::Min(OutMin, Indices[I]);
        OutMax = FMath::Max(OutMax, Indices[I]);
    }
}

// cm per UV unit over the whole mesh: the root of its area in the world over its area in the channel.
TArray<float> UVDensities(const FMeshBuildVertexData& Vertices, const TArray<uint32>& Indices)
{
    TArray<float> Out;
    for (const auto& Channel : Vertices.UVs)
    {
        double World = 0, Flat = 0;
        for (int32 I = 0; I < Indices.Num(); I += 3)
        {
            const uint32 A = Indices[I], B = Indices[I + 1], C = Indices[I + 2];
            World += ((Vertices.Position[B] - Vertices.Position[A]) ^ (Vertices.Position[C] - Vertices.Position[A])).Size();
            Flat += FMath::Abs((Channel[B] - Channel[A]) ^ (Channel[C] - Channel[A]));
        }
        Out.Add(Flat > 0 ? float(FMath::Sqrt(World / Flat)) : 0.0f);
    }
    return Out;
}

// The fallback mesh as the level of detail 0: what ray tracing, the cards' capture and a machine without Nanite draw.
void FillFallback(FStaticMeshLODResources& LOD, const Nanite::IBuilderModule::FOutputMeshData& Mesh, FSCRuntimeMeshStats& Stats)
{
    const FConstMeshBuildVertexView View = MakeConstMeshBuildVertexView(Mesh.Vertices);
    LOD.VertexBuffers.PositionVertexBuffer.Init(View, false);
    FStaticMeshVertexBufferFlags Flags;
    Flags.bNeedsCPUAccess = false;
    LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
    LOD.VertexBuffers.StaticMeshVertexBuffer.Init(View, Flags);
    LOD.bHasColorVertexData = true; // the material may read it: white where the source has none
    if (Mesh.Vertices.Color.IsEmpty())
        LOD.VertexBuffers.ColorVertexBuffer.InitFromSingleColor(FColor::White, Mesh.Vertices.Position.Num());
    else
        LOD.VertexBuffers.ColorVertexBuffer.Init(View, false);

    for (const auto& From : Mesh.Sections)
    {
        auto& To = LOD.Sections.AddDefaulted_GetRef();
        To.MaterialIndex = From.MaterialIndex;
        To.FirstIndex = From.FirstIndex;
        To.NumTriangles = From.NumTriangles;
        To.MinVertexIndex = From.MinVertexIndex;
        To.MaxVertexIndex = From.MaxVertexIndex;
        To.bEnableCollision = true;
    }
    LOD.IndexBuffer.SetIndices(Mesh.TriangleIndices,
        Mesh.Vertices.Position.Num() > MAX_uint16 ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit);
    LOD.bBuffersInlined = true;

    const int64 Vertices = Mesh.Vertices.Position.Num();
    const int64 Bytes = Vertices * LOD.VertexBuffers.PositionVertexBuffer.GetStride() +
                        int64(LOD.VertexBuffers.StaticMeshVertexBuffer.GetResourceSize()) + Vertices * sizeof(FColor) +
                        LOD.IndexBuffer.GetIndexDataSize();
    LOD.BuffersSize = uint32(FMath::Min<int64>(Bytes, MAX_uint32)); // zero would mark the level as not loaded
    Stats.FallbackTriangles = Mesh.TriangleIndices.Num() / 3;
    Stats.FallbackBytes = Bytes;
}

// The engine's density scale that gives the finest level about this many voxels along the longest side.
float DistanceFieldScale(const FVector3f& Size, int32 Voxels)
{
    static const auto* Density = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.DistanceFields.DefaultVoxelDensity"));
    return FMath::Min(1.0f, float(Voxels) / FMath::Max(1.0f, Size.GetMax() * Density->GetValueOnAnyThread()));
}

// Moves the finest level of the distance field into the slot that is always loaded, and marks the streamed slots as absent.
bool KeepFinestLevel(FDistanceFieldVolumeData& Field)
{
    constexpr int32 Resident = DistanceField::NumMips - 1;
    FSparseDistanceFieldMip Kept = Field.Mips[0];
    const uint8* Bytes = static_cast<const uint8*>(Field.StreamableMips.LockReadOnly());
    const bool bValid = Bytes && Kept.BulkSize > 0 && int64(Kept.BulkOffset) + Kept.BulkSize <= Field.StreamableMips.GetBulkDataSize();
    if (bValid)
    {
        Field.AlwaysLoadedMip = TArray<uint8>(Bytes + Kept.BulkOffset, int32(Kept.BulkSize));
        Kept.BulkOffset = Kept.BulkSize = 0;
        Field.Mips[Resident] = Kept;
    }
    Field.StreamableMips.Unlock();
    if (!bValid) return false;
    for (int32 I = 0; I < Resident; ++I) Field.Mips[I].BulkOffset = Field.Mips[I].BulkSize = 0;
    Field.StreamableMips.RemoveBulkData();
    return true;
}
} // namespace

void SCRuntimeMesh::Prepare()
{
    check(IsInGameThread());
    Nanite::IBuilderModule::Get();
}

TUniquePtr<FSCRuntimeMeshData> SCRuntimeMesh::Build(FSCRuntimeMeshSource&& Source, const FSCRuntimeMeshOptions& Options, FString& Error)
{
    Error = Validate(Source);
    if (!Error.IsEmpty()) return nullptr;

    auto Result = MakeUnique<FSCRuntimeMeshData>();
    auto& Stats = Result->Stats;
    Stats.Triangles = Source.Indices.Num() / 3;
    Stats.BuildThread = FPlatformTLS::GetCurrentThreadId();
    Stats.bBuiltOnGameThread = IsInGameThread();
    Result->Render = MakeUnique<FStaticMeshRenderData>();
    auto& Render = *Result->Render;
    Render.AllocateLODResources(1);
    auto& LOD = Render.LODResources[0];

    // The builder consumes its input; the distance field, the cards and the collision need the positions after it.
    FSourceMeshDataForDerivedDataTask Plain;
    Plain.VertexPositions = Source.Vertices.Position;
    Plain.TriangleIndices = Source.Indices;
    TArray<FSignedDistanceFieldBuildSectionData> SectionKinds;
    const FBox3f Box(Source.Vertices.Position);

    Nanite::IBuilderModule::FInputMeshData Input;
    Input.DebugName = Source.Name;
    for (const auto& From : Source.Sections)
    {
        auto& To = Input.Sections.AddDefaulted_GetRef();
        To.MaterialIndex = From.Material;
        To.FirstIndex = From.FirstIndex;
        To.NumTriangles = From.Triangles;
        VertexRange(Source.Indices, From.FirstIndex, From.Triangles, To.MinVertexIndex, To.MaxVertexIndex);
        To.Flags = Nanite::EMeshDataSectionFlags::EnableCollision | Nanite::EMeshDataSectionFlags::CastShadow |
                   Nanite::EMeshDataSectionFlags::VisibleInRayTracing | Nanite::EMeshDataSectionFlags::AffectDistanceFieldLighting;

        auto& Section = Plain.Sections.AddDefaulted_GetRef();
        Section.MaterialIndex = From.Material;
        Section.FirstIndex = From.FirstIndex;
        Section.NumTriangles = From.Triangles;
        Section.MinVertexIndex = To.MinVertexIndex;
        Section.MaxVertexIndex = To.MaxVertexIndex;
        SectionKinds.AddDefaulted_GetRef().bTwoSided = From.bTwoSided;
    }

    Result->UVDensities = UVDensities(Source.Vertices, Source.Indices);

    double Clock = FPlatformTime::Seconds();
    auto& Builder = FModuleManager::GetModuleChecked<Nanite::IBuilderModule>("NaniteBuilder");
    if (!Builder.BuildMaterialIndices(Input.Sections, Stats.Triangles, Input.MaterialIndices, Source.Name))
    {
        Error = TEXT("the sections do not fit Nanite");
        return nullptr;
    }
    Input.NumTexCoords = uint8(Source.Vertices.UVs.Num());
    Input.Vertices = MoveTemp(Source.Vertices);
    Input.TriangleIndices = MoveTemp(Source.Indices);
    Input.TriangleCounts.Add(Stats.Triangles);
    for (const FVector3f& Position : Plain.VertexPositions) Input.VertexBounds += Position;

    FMeshNaniteSettings Settings;
    Settings.bEnabled = true;
    Settings.bExplicitTangents = true;
    // The streamed pages of a cooked mesh are read from its files. This mesh has none: every page is a root page.
    Settings.TargetMinimumResidencyInKB = MAX_uint32;
    Settings.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
    Settings.FallbackPercentTriangles = Options.FallbackPercent;
    Settings.FallbackRelativeError = 0.0f;
    Nanite::IBuilderModule::FOutputMeshData Fallback;
    auto& Resources = Render.NaniteData->Resources;
    if (!Builder.Build(Resources, Input, &Fallback, nullptr, nullptr, Settings) || Resources.NumClusters == 0)
    {
        Error = TEXT("the Nanite builder refused the mesh");
        return nullptr;
    }
    if (Resources.HasStreamingData())
    {
        Error = TEXT("Nanite left pages to stream, and there is no file to stream them from");
        return nullptr;
    }
    Render.NaniteData->bHasNaniteFallbackMesh = true;
    Stats.Clusters = Resources.NumClusters;
    Stats.Pages = Resources.NumRootPages;
    Stats.NaniteBytes = Resources.RootData.Num() + Resources.HierarchyNodes.Num() * int64(sizeof(Resources.HierarchyNodes[0]));
    Stats.NaniteMs = MillisecondsSince(Clock);

    FillFallback(LOD, Fallback, Stats);
    Render.Bounds = FBoxSphereBounds(FBox(Box));
    LOD.SourceMeshBounds = Render.Bounds;
    Render.ScreenSize[0].Default = 1.0f;
    Render.NumInlinedLODs = 1;
#if RHI_RAYTRACING
    if (IsRayTracingAllowed()) Render.InitializeRayTracingRepresentationFromRenderingLODs();
#endif
    Stats.FallbackMs = MillisecondsSince(Clock);

    FMeshDataForDerivedDataTask Mesh{};
    Mesh.SourceMeshData = &Plain;
    Mesh.LODModel = nullptr;
    Mesh.SectionData = SectionKinds;
    Mesh.Bounds = FBoxSphereBounds3f(Box);
    if (Options.DistanceFieldVoxels > 0)
    {
        auto Field = MakeUnique<FDistanceFieldVolumeData>();
        FSCEngineDistanceField::GenerateSignedDistanceFieldVolumeData(Source.Name, Mesh, DistanceFieldScale(Box.GetSize(), Options.DistanceFieldVoxels), false, *Field);
        if (!KeepFinestLevel(*Field))
        {
            Error = TEXT("no distance field came out");
            return nullptr;
        }
        Field->AssetName = FName(*Source.Name);
        Stats.DistanceFieldBytes = Field->AlwaysLoadedMip.Num();
        LOD.DistanceFieldData = Field.Release();
        Stats.DistanceFieldMs = MillisecondsSince(Clock);
    }
    if (Options.bCards)
    {
        auto Cards = MakeUnique<FCardRepresentationData>();
        auto& To = Cards->MeshCardsBuildData;
        if (!SCMeshBuilder::GenerateCards(Source.Name, Mesh, LOD.DistanceFieldData, Options.MaxCards, To.Bounds, To.bMostlyTwoSided, To.CardBuildData))
        {
            Error = TEXT("no cards came out");
            return nullptr;
        }
        Stats.Cards = To.CardBuildData.Num();
        LOD.CardRepresentationData = Cards.Release();
        Stats.CardsMs = MillisecondsSince(Clock);
    }
    if (Options.bCollision)
    {
        Chaos::FTriangleMeshImplicitObject::ParticlesType Particles;
        Particles.AddParticles(Plain.VertexPositions.Num());
        for (int32 I = 0; I < Plain.VertexPositions.Num(); ++I) Particles.SetX(I, Plain.VertexPositions[I]);
        TArray<Chaos::TVec3<int32>> Triangles;
        Triangles.Reserve(Stats.Triangles);
        TArray<uint16> FaceMaterials;
        FaceMaterials.Reserve(Stats.Triangles);
        for (const auto& Section : Plain.Sections)
            for (uint32 I = Section.FirstIndex; I < Section.FirstIndex + Section.NumTriangles * 3; I += 3)
            {
                // Chaos winds the other way round.
                Triangles.Emplace(Plain.TriangleIndices[I], Plain.TriangleIndices[I + 2], Plain.TriangleIndices[I + 1]);
                FaceMaterials.Add(uint16(Section.MaterialIndex));
            }
        Result->Collision = new Chaos::FTriangleMeshImplicitObject(MoveTemp(Particles), MoveTemp(Triangles), MoveTemp(FaceMaterials), nullptr, nullptr);
        Stats.CollisionTriangles = Result->Collision->Elements().GetNumTriangles();
        Stats.CollisionMs = MillisecondsSince(Clock);
    }
    return Result;
}

UStaticMesh* SCRuntimeMesh::Install(FSCRuntimeMeshData& Data, UObject* Outer, TConstArrayView<UMaterialInterface*> Materials)
{
    check(IsInGameThread() && Data.Render);
    double Clock = FPlatformTime::Seconds();
    auto* Mesh = NewObject<UStaticMesh>(Outer ? Outer : GetTransientPackage(), NAME_None, RF_Transient);
    Mesh->NeverStream = true;
    Mesh->bSupportRayTracing = true;
    FMeshUVChannelInfo Density(0.0f); // the editor writes this into an asset; without it the texture streamer complains
    for (int32 I = 0; I < FMath::Min(Data.UVDensities.Num(), int32(UE_ARRAY_COUNT(Density.LocalUVDensities))); ++I) Density.LocalUVDensities[I] = Data.UVDensities[I];
    for (UMaterialInterface* Material : Materials)
    {
        auto& Slot = Mesh->GetStaticMaterials().Add_GetRef(FStaticMaterial(Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface)));
        Slot.UVChannelData = Density;
    }
    if (Data.Collision)
    {
        auto& Engine = Mesh->GetPartial<FStaticMeshEngineData>();
        Engine.CreateBodySetup();
        auto* Body = Engine.GetBodySetup();
        Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
        Body->bDoubleSidedGeometry = true;
        Body->TriMeshGeometries.Add(Data.Collision);
        Body->bCreatedPhysicsMeshes = true;
        Body->bFailedToCreatePhysicsMeshes = false;
        Body->bHasCookedCollisionData = true;
    }
    Mesh->SetRenderData(MoveTemp(Data.Render));
    Mesh->InitResources();
    Mesh->CalculateExtendedBounds();
    Data.Stats.InstallMs = MillisecondsSince(Clock);
    return Mesh;
}
