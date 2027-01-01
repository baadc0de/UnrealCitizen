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
#include "Rendering/NaniteStreamingManager.h"
#include "SCEngineMeshRepresentation.h"
#include "SCRuntimeStaticMesh.h"
#include "StaticMeshEngineData.h"
#include "StaticMeshNaniteData.h"
#include "NaniteDefinitions.h"
#include "StaticMeshResources.h"
#include "Tasks/Task.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCMeshBuilder, Log, All);

FSCRuntimeMeshData::FSCRuntimeMeshData() = default;
FSCRuntimeMeshData::~FSCRuntimeMeshData() = default;

namespace
{
// Set by Prepare, before the first worker starts: no worker asks the module manager, which the exit takes apart.
Nanite::IBuilderModule* GBuilder = nullptr;

// The builds that the exit waits for. A build adds itself and then looks at GExiting; the exit sets GExiting and then
// looks at the count: whichever comes second sees the other.
std::atomic<int32> GRunning = 0;
std::atomic<bool> GExiting = false;

struct FRunning
{
    FRunning() { ++GRunning; }
    ~FRunning() { --GRunning; }
};

// The page budget. Game thread.
uint32 GUsedPages = 0;
bool GRefusing = false; // said in the log already

// How many root pages the engine's streaming manager takes before it ends the game. 0 where there is no Nanite: a mesh
// takes none then.
uint32 PagePool() { return Nanite::GStreamingManager.GetMaxRootPages(); }

// The engine's default. Switched off, the game ends at r.Nanite.Streaming.NumInitialRootPages (2,048), which the cooked
// meshes alone can fill: nobody can say then how many are left for ours.
bool PoolGrows()
{
    static const auto* Grow = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.Streaming.DynamicallyGrowAllocations"));
    return !Grow || Grow->GetInt() != 0;
}

// One step of Launch, and then the next, each in a task of its own. Nanite's builder leaves helper tasks behind that hold
// one of the process's 1,088 thread-local slots each until they have run. They come before ours, but only when a worker is
// done with its task: workers that build one mesh after the other in one task use the slots up after about 900 meshes, and
// the engine ends the game when it finds none left.
void RunStep(TSharedRef<TUniqueFunction<bool()>> Step)
{
    UE::Tasks::Launch(UE_SOURCE_LOCATION, [Step] {
        if (!GExiting && (*Step)()) return RunStep(Step);
        Step->Reset(); // what it holds goes before the exit goes on
        --GRunning;
    }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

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

// By material, over all of its sections: cm per UV unit, the root of the area in the world over the area in the channel.
TMap<int32, FMeshUVChannelInfo> UVDensities(const FSCRuntimeMeshSource& Source)
{
    struct FAreas
    {
        double World = 0, Flat[MAX_TEXCOORDS] = {};
    };
    TMap<int32, FAreas> Areas;
    const auto& Position = Source.Vertices.Position;
    const int32 Channels = FMath::Min(Source.Vertices.UVs.Num(), int32(MAX_TEXCOORDS));
    for (const auto& Section : Source.Sections)
    {
        auto& Sum = Areas.FindOrAdd(Section.Material);
        for (uint32 I = Section.FirstIndex; I < Section.FirstIndex + Section.Triangles * 3; I += 3)
        {
            const uint32 A = Source.Indices[I], B = Source.Indices[I + 1], C = Source.Indices[I + 2];
            Sum.World += ((Position[B] - Position[A]) ^ (Position[C] - Position[A])).Size();
            for (int32 Channel = 0; Channel < Channels; ++Channel)
            {
                const auto& UV = Source.Vertices.UVs[Channel];
                Sum.Flat[Channel] += FMath::Abs((UV[B] - UV[A]) ^ (UV[C] - UV[A]));
            }
        }
    }
    TMap<int32, FMeshUVChannelInfo> Out;
    for (const auto& [Material, Sum] : Areas)
    {
        auto& Density = Out.Add(Material, FMeshUVChannelInfo(0.0f));
        for (int32 Channel = 0; Channel < Channels; ++Channel)
            if (Sum.Flat[Channel] > 0) Density.LocalUVDensities[Channel] = float(FMath::Sqrt(Sum.World / Sum.Flat[Channel]));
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
    LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseHighPrecisionTangentBasis(true);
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
        To.bCastShadow = EnumHasAnyFlags(From.Flags, Nanite::EMeshDataSectionFlags::CastShadow);
        To.bVisibleInRayTracing = EnumHasAnyFlags(From.Flags, Nanite::EMeshDataSectionFlags::VisibleInRayTracing);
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
    if (!GBuilder) GBuilder = &Nanite::IBuilderModule::Get();
}

FString SCRuntimeMesh::CacheVersion()
{
    Prepare();
    return TEXT("runtime-nanite:1|") + GBuilder->GetVersionString();
}

bool SCRuntimeMesh::SerializeRenderData(FArchive& Ar, FSCRuntimeMeshData& Data)
{
    // Runtime bulk data can only be loaded. A resident mesh has no bulk payload to serialize.
    check(!Ar.IsPersistent());
    if (Ar.IsLoading())
    {
        Data.Render = MakeUnique<FStaticMeshRenderData>();
        Data.Render->AllocateLODResources(1);
    }
    auto& Render = *Data.Render;
    auto& Resources = Render.NaniteData->Resources;
    auto& LOD = Render.LODResources[0];
    Resources.Serialize(Ar, nullptr, false, false);
    Ar << Render.Bounds << Data.UVDensities << Data.Stats.Triangles << Data.Stats.FallbackBytes;
    Ar << LOD.Sections << LOD.BuffersSize;
    LOD.VertexBuffers.PositionVertexBuffer.Serialize(Ar, false);
    LOD.VertexBuffers.StaticMeshVertexBuffer.Serialize(Ar, false);
    LOD.VertexBuffers.ColorVertexBuffer.Serialize(Ar, false);
    LOD.IndexBuffer.Serialize(Ar, false);
    if (Ar.IsError() || !Render.HasValidNaniteData() || Resources.HasStreamingData() ||
        Resources.NumRootPages == 0 || LOD.GetNumVertices() == 0 || LOD.GetNumTriangles() == 0 || LOD.BuffersSize == 0)
        return false;
    if (Ar.IsLoading())
    {
        LOD.bBuffersInlined = true;
        LOD.bHasColorVertexData = true;
        LOD.SourceMeshBounds = Render.Bounds;
        Render.NaniteData->bHasNaniteFallbackMesh = true;
        Render.ScreenSize[0].Default = 1.0f;
        Render.NumInlinedLODs = 1;
#if RHI_RAYTRACING
        if (IsRayTracingAllowed()) Render.InitializeRayTracingRepresentationFromRenderingLODs();
#endif
        Data.Stats.FallbackTriangles = LOD.GetNumTriangles();
        Data.Stats.Pages = Resources.NumRootPages;
        Data.Stats.Clusters = Resources.NumClusters;
        Data.Stats.NaniteBytes = Resources.RootData.Num() + Resources.HierarchyNodes.Num() * int64(sizeof(Resources.HierarchyNodes[0]));
    }
    return true;
}

bool FSCRuntimeMeshCancel::IsCancelled() const { return bCancelled || GExiting; }

bool SCRuntimeMesh::Launch(TUniqueFunction<bool()>&& Step)
{
    if (GExiting) return false;
    Prepare();
    ++GRunning; // from now on, not from when a worker is free
    RunStep(MakeShared<TUniqueFunction<bool()>>(MoveTemp(Step)));
    return true;
}

namespace SCRuntimeMesh
{
// Game thread, once the exit has begun (SCMeshBuilderModule.cpp): no build starts any more, and none runs when this returns.
void EndBuilds()
{
    GExiting = true;
    if (GRunning == 0) return;
    const double Start = FPlatformTime::Seconds();
    while (GRunning > 0) FPlatformProcess::Sleep(0.001f);
    UE_LOGF(LogSCMeshBuilder, Display, "RUNTIME_MESH_EXIT waited %.0f ms for the running builds", (FPlatformTime::Seconds() - Start) * 1000.0);
}
}

bool SCRuntimeMesh::FitsPageBudget(uint32 Used, uint32 Wanted, uint32 Pool)
{
    return uint64(Used) + Wanted <= Pool / 2;
}

uint32 SCRuntimeMesh::UsedPages() { return GUsedPages; }

void SCRuntimeMesh::Release(UStaticMesh* Mesh)
{
    check(IsInGameThread());
    auto* Runtime = Cast<USCRuntimeStaticMesh>(Mesh);
    if (!Runtime) return;
    // Enqueued on the render thread after any frame already being drawn and after the retired component's proxy
    // removal. RenderData stays alive until GC's IsReadyForFinishDestroy sees ReleaseResourcesFence complete.
    if (Runtime->AreRenderingResourcesInitialized()) Runtime->ReleaseResources();
    if (Runtime->RootPages > 0)
    {
        GUsedPages -= Runtime->RootPages;
        GRefusing = false;
        Runtime->RootPages = 0;
    }
}

void USCRuntimeStaticMesh::FinishDestroy()
{
    GUsedPages -= RootPages;
    if (RootPages > 0) GRefusing = false;
    RootPages = 0;
    Super::FinishDestroy();
}

TUniquePtr<FSCRuntimeMeshData> SCRuntimeMesh::Build(FSCRuntimeMeshSource&& Source, const FSCRuntimeMeshOptions& Options, FString& Error,
    const FSCRuntimeMeshCancel* Cancel, const FMeshNaniteSettings* SettingsOverride)
{
    const FRunning Running;
    const auto Ended = [Cancel, &Error] {
        if (!(Cancel ? Cancel->IsCancelled() : GExiting.load())) return false;
        Error = TEXT("cancelled");
        return true;
    };
    if (Ended()) return nullptr;
    checkf(GBuilder, TEXT("SCRuntimeMesh::Prepare comes before the first Build"));
    if (Source.Vertices.UVs.Num() > NANITE_MAX_UVS)
    {
        Error = FString::Printf(TEXT("Nanite refused %ls with %d UV sets (limit %d)"),
            *Source.Name, Source.Vertices.UVs.Num(), NANITE_MAX_UVS);
        UE_LOGF(LogSCMeshBuilder, Warning, "%ls", *Error);
        return nullptr;
    }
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
    TArray<FSignedDistanceFieldBuildSectionData> SectionKinds;
    const FBox3f Box(Source.Vertices.Position);
    Render.Bounds = FBoxSphereBounds(FBoxSphereBounds3f(Source.Vertices.Position.GetData(), Source.Vertices.Position.Num()));
    const bool bNeedsSource = Options.bCollision || Options.bCards || Options.DistanceFieldVoxels > 0;
    if (bNeedsSource)
    {
        Plain.VertexPositions = Source.Vertices.Position;
        Plain.TriangleIndices = Source.Indices;
    }

    Nanite::IBuilderModule::FInputMeshData Input;
    Input.DebugName = Source.Name;
    for (const auto& From : Source.Sections)
    {
        auto& To = Input.Sections.AddDefaulted_GetRef();
        To.MaterialIndex = From.Material;
        To.FirstIndex = From.FirstIndex;
        To.NumTriangles = From.Triangles;
        VertexRange(Source.Indices, From.FirstIndex, From.Triangles, To.MinVertexIndex, To.MaxVertexIndex);
        To.Flags = Nanite::EMeshDataSectionFlags::EnableCollision | Nanite::EMeshDataSectionFlags::AffectDistanceFieldLighting;
        if (From.bCastShadow) To.Flags |= Nanite::EMeshDataSectionFlags::CastShadow;
        if (From.bVisibleInRayTracing) To.Flags |= Nanite::EMeshDataSectionFlags::VisibleInRayTracing;

        auto& Section = Plain.Sections.AddDefaulted_GetRef();
        Section.MaterialIndex = From.Material;
        Section.FirstIndex = From.FirstIndex;
        Section.NumTriangles = From.Triangles;
        Section.MinVertexIndex = To.MinVertexIndex;
        Section.MaxVertexIndex = To.MaxVertexIndex;
        SectionKinds.AddDefaulted_GetRef().bTwoSided = From.bTwoSided;
    }

    Result->UVDensities = UVDensities(Source);

    double Clock = FPlatformTime::Seconds();
    if (!GBuilder->BuildMaterialIndices(Input.Sections, Stats.Triangles, Input.MaterialIndices, Source.Name))
    {
        Error = TEXT("the sections do not fit Nanite");
        return nullptr;
    }
    Input.NumTexCoords = uint8(Source.Vertices.UVs.Num());
    Input.Vertices = MoveTemp(Source.Vertices);
    Input.TriangleIndices = MoveTemp(Source.Indices);
    Input.TriangleCounts.Add(Stats.Triangles);
    Input.VertexBounds += Box.Min;
    Input.VertexBounds += Box.Max;

    FMeshNaniteSettings Settings = SettingsOverride ? *SettingsOverride : FMeshNaniteSettings();
    if (!SettingsOverride)
    {
        Settings.bEnabled = true;
        Settings.bExplicitTangents = true;
        Settings.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
        Settings.FallbackPercentTriangles = Options.FallbackPercent;
        Settings.FallbackRelativeError = 0.0f;
    }
    // The streamed pages of a cooked mesh are read from its files. This mesh has none: every page is a root page.
    Settings.TargetMinimumResidencyInKB = MAX_uint32;
    Nanite::IBuilderModule::FOutputMeshData Fallback;
    auto& Resources = Render.NaniteData->Resources;
    if (Ended()) return nullptr;
    if (!GBuilder->Build(Resources, Input, &Fallback, nullptr, nullptr, Settings) || Resources.NumClusters == 0)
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
    if (Ended()) return nullptr;

    FillFallback(LOD, Fallback, Stats);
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
        if (Ended()) return nullptr;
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
        if (Ended()) return nullptr;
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
    if (Ended()) return nullptr;
    return Result;
}

UStaticMesh* SCRuntimeMesh::Install(FSCRuntimeMeshData& Data, UObject* Outer, TConstArrayView<UMaterialInterface*> Materials, FString& Error)
{
    check(IsInGameThread() && Data.Render);
    double Clock = FPlatformTime::Seconds();
    const uint32 Pages = Data.Render->NaniteData->Resources.NumRootPages, Pool = PagePool();
    if (!PoolGrows())
    {
        Error = TEXT("run-time meshes need r.Nanite.Streaming.DynamicallyGrowAllocations 1");
        return nullptr;
    }
    if (Pool > 0 && !FitsPageBudget(GUsedPages, Pages, Pool))
    {
        Error = FString::Printf(TEXT("no room for its %u Nanite pages: the living run-time meshes hold %u of the %u that they may have, half of the engine's %u root pages"),
            Pages, GUsedPages, Pool / 2, Pool);
        // Once until a mesh goes: the next ones will not fit either, and a caller may try every frame.
        if (!GRefusing) UE_LOGF(LogSCMeshBuilder, Warning, "RUNTIME_MESH_REFUSED %ls", *Error);
        GRefusing = true;
        return nullptr;
    }
    auto* Mesh = NewObject<USCRuntimeStaticMesh>(Outer ? Outer : GetTransientPackage(), NAME_None, RF_Transient);
    Mesh->RootPages = Pages;
    GUsedPages += Pages;
    Mesh->NeverStream = true;
    Mesh->bSupportRayTracing = true;
    for (int32 I = 0; I < Materials.Num(); ++I)
    {
        auto& Slot = Mesh->GetStaticMaterials().Add_GetRef(FStaticMaterial(Materials[I] ? Materials[I] : UMaterial::GetDefaultMaterial(MD_Surface)));
        // The editor writes this into an asset; without it the texture streamer complains.
        const FMeshUVChannelInfo* Density = Data.UVDensities.Find(I);
        Slot.UVChannelData = Density ? *Density : FMeshUVChannelInfo(0.0f);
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
