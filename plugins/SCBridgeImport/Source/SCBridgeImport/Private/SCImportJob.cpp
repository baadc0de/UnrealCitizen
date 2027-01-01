// Incremental package import. Same mapping as the former monolithic FSCImporter::Import, split into steps:
// Reading (worker: manifest + clip sidecars) -> Meshes (per asset: worker derive with look-ahead, worker
// prepare incl. collision BVH, game-thread UObject build) -> Materials (worker decode overlapped with meshes,
// game-thread textures/MIDs) -> Assembling (components, lights, publish).
#include "SCImportJob.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Algo/AnyOf.h"
#include "SCProjectorCollisionSlots.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "StaticMeshAttributes.h"
#include "SCSlicedStep.h"
#include "SCMeshImporter.h"
#include "SCLeafOutline.h"
#include "SCMeshes.h"
#include "SCInstancing.h"
#include "SCVehicleLifts.h"
#include "SCVehicle.h"
#include "SCPackageReader.h"
#include "SCImportMaterials.h"
#include "SCProcessedCache.h"
#include "SCGeometryStreaming.h"
#include "SCProcessedMeshCache.h"
#if SC_WITH_MESH_BUILDER
#include "SCRuntimeMesh.h"
#endif
#include "SCProcessedTextureCache.h"
#include "SCSkeletonBuilder.h"
#include "SCAnimImporter.h"
#include "SCLightImporter.h"
#include "SCFogVolumeImporter.h"
#include "SCLightAreas.h"
#include "SCAudioSystem.h"
#include "SCDirt.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "SCRigComponent.h"
#include "SCPlayerBody.h"
#include "Cargo/SCCargoRecords.h"
#include "Cargo/SCCargoPlanner.h"
#include "SCHangarWaypoints.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/NaniteResources.h"
#include "StaticMeshResources.h"
#include "StaticMeshEngineData.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#if SC_WITH_MESH_BUILDER
#include "Engine/MeshNaniteSettings.h"
#endif
#include "Components/StaticMeshComponent.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/Paths.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#endif
#include "UObject/Package.h"
#include "PhysicsEngine/BodySetup.h"
#include "Misc/ScopeExit.h"
#include "Engine/Texture2D.h"
#include "Components/DecalComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Animation/AnimSequence.h"
#include <atomic>

UMaterialInterface* FSCProjectorCollisionSlots::FindMaterial(const FHitResult& Hit)
{
    const UPrimitiveComponent* Surface = Hit.GetComponent();
    if (!Surface) return nullptr;
    if (Hit.FaceIndex >= 0)
    {
        // Static, instanced and per-poly rig receivers share one source trimesh per body.
        const UBodySetup* Body = Surface->GetPhysicsBodySetup();
        if (Body && Body->TriMeshGeometries.Num() == 1 && Body->TriMeshGeometries[0])
        {
            const auto* Mesh = Body->TriMeshGeometries[0].GetReference();
            const auto* Slots = SlotsByMesh.Find(Mesh);
            if (!Slots)
            {
                auto& NewSlots = SlotsByMesh.Add(Mesh);
                const int32 Count = Mesh->Elements().GetNumTriangles();
                NewSlots.Reserve(Count);
                for (int32 Face = 0; Face < Count; ++Face)
                {
                    // A trace reports the external face ID. Chaos keeps slots in internal BVH order.
                    const int32 External = Mesh->GetExternalFaceIndexFromInternal(Face);
                    if (External != INDEX_NONE) NewSlots.Add(External, Mesh->GetMaterialIndex(Face));
                }
                Slots = &NewSlots;
            }
            // Splits preserve source slots and instancing copies the shared mesh's overrides.
            if (const uint16* Slot = Slots->Find(Hit.FaceIndex); Slot && *Slot < Surface->GetNumMaterials())
                if (auto* Material = Surface->GetMaterial(*Slot)) return Material;
        }
    }
    return Surface->GetNumMaterials() == 1 ? Surface->GetMaterial(0) : nullptr;
}

ISCImporting& SCImportingInstance();
namespace
{
/** The cache and streaming an import was given, as this importer's own classes; one another importer made is not
 *  used (FSCImportOptions: the same-importer rule). */
TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> ProcessedCacheOf(const FSCImportOptions& O)
{
    if (!O.ProcessedCache) return nullptr;
    if (!ensureMsgf(O.ProcessedCache->GetImporter() == &SCImportingInstance(), TEXT("an import was given another importer's processed cache")))
        return nullptr;
    return StaticCastSharedPtr<FSCProcessedCache>(O.ProcessedCache);
}
TSharedPtr<FSCGeometryStreaming> GeometryStreamingOf(const FSCImportOptions& O)
{
    if (!O.GeometryStreaming) return nullptr;
    if (!ensureMsgf(O.GeometryStreaming->GetImporter() == &SCImportingInstance(), TEXT("an import was given another importer's geometry streaming")))
        return nullptr;
    return StaticCastSharedPtr<FSCGeometryStreaming>(O.GeometryStreaming);
}
} // namespace
namespace
{
// Unique assets whose derivation may run ahead of the game-thread build: one per worker thread, at most MaxDeriveLookAhead
// (bounds peak CPU mesh memory; a resource budget, not game data). A large ship has ~500 assets.
constexpr int32 MaxDeriveLookAhead = 12;
constexpr int32 PerVehicleTriangleBudget = 500000;
int32 DeriveLookAhead() { return FMath::Clamp(FTaskGraphInterface::Get().GetNumWorkerThreads(), 3, MaxDeriveLookAhead); }
// Fractions of the whole import assigned to each stage, for the progress bar only.
constexpr float ReadShare = 0.05f, MeshShare = 0.80f, MaterialShare = 0.05f;

// DBuffer C shares coverage across metallic, roughness and specular. Resolve a uniform receiver at the box centre.
struct FProjectorReceiver
{
    float Metallic = -1.f;
    FLinearColor F0 = FLinearColor::Black;

    bool operator==(const FProjectorReceiver&) const = default;
    friend uint32 GetTypeHash(const FProjectorReceiver& Receiver)
    {
        return HashCombine(GetTypeHash(Receiver.Metallic), GetTypeHash(FVector3f(Receiver.F0.R, Receiver.F0.G, Receiver.F0.B)));
    }
};

FProjectorReceiver ProjectorReceiver(const UDecalComponent& Decal, const FCollisionQueryParams& Query, FSCProjectorCollisionSlots& Slots)
{
    FProjectorReceiver Receiver;
    const FTransform& World = Decal.GetComponentTransform();
    const FVector Axis(Decal.DecalSize.X, 0, 0);
    FHitResult Hit;
    if (!Decal.GetWorld()->LineTraceSingleByChannel(Hit, World.TransformPosition(-Axis), World.TransformPosition(Axis), ECC_Visibility, Query))
        return Receiver;
    const UPrimitiveComponent* Surface = Hit.GetComponent();
    if (!Surface || Surface->GetOwner() != Decal.GetOwner() || !Surface->bReceivesDecals ||
        FVector::DotProduct(Hit.ImpactNormal, Decal.GetForwardVector()) >= 0)
        return Receiver;
    const UMaterialInterface* Material = Slots.FindMaterial(Hit);
    if (!Material) return Receiver;
    float Metallic;
    if (Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Metallic")), Metallic))
    {
        Receiver.Metallic = FMath::Clamp(Metallic, 0.f, 1.f);
        return Receiver;
    }
    UTexture* SpecularMap = nullptr;
    // The Illum and Fallback graphs multiply the record tint by a white default map.
    if (!Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("SpecularMap")), SpecularMap, true))
        Material->GetVectorParameterValue(FMaterialParameterInfo(TEXT("SpecularColor")), Receiver.F0);
    return Receiver;
}

FString SafeName(FString Name)
{
    for (TCHAR& C : Name)
        if (!FChar::IsAlnum(C) && C != TEXT('_')) C = TEXT('_');
    return Name.IsEmpty() ? TEXT("Object") : Name;
}
FString AssetPackage(const FString& Session, const FString& Path)
{
    TArray<FString> Parts;
    FPaths::ChangeExtension(Path, TEXT("")).ParseIntoArray(Parts, TEXT("/"), true);
    for (FString& Part : Parts)
        Part = SafeName(Part);
    return Session / FString::Join(Parts, TEXT("/"));
}
// A cross-section through the centre of the climb leaves each horizontal bar as a short
// band. Repeated bands distinguish the rungs from the rail, plate and end geometry.
FSCLadderRungs LadderRungs(const FMeshDescription& Mesh, double HalfDepth)
{
    constexpr double WeldCm = .25;
    const auto Positions = FStaticMeshConstAttributes(Mesh).GetVertexPositions();
    TArray<FBox2D> Cuts;
    for (const FTriangleID Triangle : Mesh.Triangles().GetElementIDs())
    {
        const auto Vertices = Mesh.GetTriangleVertices(Triangle);
        FBox2D Cut(ForceInit);
        int32 Crossings = 0;
        for (int32 Edge = 0; Edge < 3; ++Edge)
        {
            const FVector A(Positions[Vertices[Edge]]), B(Positions[Vertices[(Edge + 1) % 3]]);
            if (A.Y * B.Y > 0 || A.Y == B.Y) continue;
            const FVector At = FMath::Lerp(A, B, A.Y / (A.Y - B.Y));
            Cut += FVector2D(At.X, At.Z);
            ++Crossings;
        }
        if (Crossings >= 2 && Cut.Min.X >= -HalfDepth && Cut.Max.X <= HalfDepth) Cuts.Add(Cut);
    }
    Cuts.Sort([](const FBox2D& A, const FBox2D& B) { return A.Min.Y < B.Min.Y; });
    TArray<FBox2D> Bands;
    for (const FBox2D& Cut : Cuts)
    {
        if (Bands.IsEmpty() || Cut.Min.Y > Bands.Last().Max.Y + WeldCm) Bands.Add(Cut);
        else Bands.Last() += Cut;
    }
    struct FInterval { double Pitch, Top; };
    TArray<FInterval> Intervals;
    for (int32 I = 0; I + 1 < Bands.Num(); ++I)
    {
        const FBox2D& A = Bands[I];
        for (int32 J = I + 1; J < Bands.Num(); ++J)
        {
            const FBox2D& B = Bands[J];
            if (FMath::Abs(A.Min.X - B.Min.X) > WeldCm || FMath::Abs(A.Max.X - B.Max.X) > WeldCm ||
                FMath::Abs(A.GetSize().Y - B.GetSize().Y) > WeldCm) continue;
            Intervals.Add({B.Max.Y - A.Max.Y, A.Max.Y});
            break;
        }
    }
    FSCLadderRungs Result;
    int32 BestCount = 2;
    for (const auto& Ref : Intervals)
    {
        int32 Count = 0;
        double Pitch = 0;
        for (const auto& Candidate : Intervals)
        {
            const double Gap = Candidate.Top - Ref.Top;
            if (FMath::Abs(Candidate.Pitch - Ref.Pitch) > WeldCm ||
                FMath::Abs(Gap - FMath::GridSnap(Gap, Ref.Pitch)) > WeldCm) continue;
            ++Count;
            Pitch += Candidate.Pitch;
        }
        if (Count <= BestCount) continue;
        BestCount = Count;
        Result.Pitch = float(Pitch / Count);
        Result.TopOffset = float(Ref.Top);
    }
    return Result;
}

struct FEntity
{
    USceneComponent* Anchor = nullptr;
    const FSCDerivedMesh* Mesh = nullptr;
    TMap<FString, USceneComponent*> Helpers;
    USCRigComponent* Rig = nullptr;
};
struct FPart
{
#if SC_WITH_MESH_BUILDER
    struct FBiomeBuild
    {
        TUniquePtr<FSCRuntimeMeshData> Data;
        FString Error;
    };
#endif
    struct FCacheVariant
    {
        FString Key;
        TUniquePtr<FSCProcessedCache::FReadPin> Pin;
        // A full processed hit can keep just the source selection and the light-channel samples.
        TArray<FTriangleID> SplitTriangles;
        TArray<FVector3f> LightSamples;
        bool bDisableNanite = false;
        bool bIndexReference = false;
        TUniquePtr<FSCDerivedMesh> Coarse;
        double Deviation = 0;
#if SC_WITH_MESH_BUILDER
        TUniquePtr<FBiomeBuild> BiomeBuild;
#endif
    };
    int32 Owner = INDEX_NONE;
    FSCDerivedMesh Mesh, Translucent;
    FCacheVariant OpaqueCache, TranslucentCache;
    TArray<FTriangleID> CollisionTriangles; // unsplit source for collision and for a deferred unsplit description
    bool bDeferredGeometry = false;
    bool bGamePhysics = false; // WP-P3: the game's colliders of Owner; hidden, blocks the pawn only
};
struct FPreparedMesh
{
    TUniquePtr<FSCDerivedMesh> Data = MakeUnique<FSCDerivedMesh>();
    TArray<TPair<FString, FString>> PrepareWarnings; // (path, message), logged on the game thread
    TSet<int32> TranslucentSlots;
    TArray<int32> SlotTriangles;
    TMap<int32, TArray<int32>> ScreenOwners, SoftScreenOwners; // WP-I1: screen slot -> rig nodes owning its rigid / skinned triangles
    TMap<int32, FSCScreenFaceGeometry> ScreenGeometry; // WP-P5 floor panel: screen slot -> its triangles (the build drops the description)
    TMap<int32, FSCClipBinding> Bindings;
    TArray<int32> NonBoomerangClips;
    bool bAnimated = false;
    FSCDerivedMesh Soft;
    int32 SoftTriangles = 0, RigidGroups = 0;
    TArray<FPart> Parts;
    bool bGamePhysicsFailed = false; // a game collider part failed to derive or build: render collision stays
    int32 GamePhysicsTriangles = 0;
    TOptional<FSCLadderRungs> Rungs;
};

/** One unique mesh asset moving through derive -> prepare -> build. */
struct FMeshSlot : FPreparedMesh
{
    FString Path;
    TFuture<bool> Derive;
    FString DeriveError;
    double DeriveSeconds = 0, DeriveWaitStart = 0, DeriveWaitSeconds = 0;
    double IndexSeconds = 0, GlbReadSeconds = 0;
    double PrepareSeconds = 0, PrepareWaitStart = 0;
    int32 DeferredRigidParts = 0;
    bool bDeriveLaunched = false;
    TFuture<void> Prepare;
    bool bPrepareLaunched = false;
    bool bFragmentEmitter = false;
    bool bFromIndex = false;
    TUniquePtr<FSCDerivedMesh> IndexFallback;
    double CollisionSeconds = 0;
    // Game-thread build cursor: one static-mesh variant (part or its translucent split) per job step.
    bool bBuildBegun = false, bBuildFailed = false;
    UPackage* Package = nullptr; // also held by FState::KeepAlive between steps (it may be empty)
    int32 NextPart = 0;
    bool bTranslucentNext = false;
    FString PartSuffix;
    TArray<UStaticMesh*> Variants;
    TSet<int32> GamePhysicsVariants; // indices into Variants
};

// Each mesh record can be fetched and evicted independently. Bump when its data or preparation changes; that includes
// how RequiresNonNanite splits a mesh, because the key cannot see a change of code.
constexpr int32 EntityIndexFormat = 1;

#if SC_WITH_MESH_BUILDER
FString PlantMeshKey(const FSCDerivedMesh& Data)
{
    const FMeshNaniteSettings Settings = FSCMeshes::NaniteSettings(Data);
    return FString::Printf(TEXT("|plant=%d,%d,%d,%d,%d,%.9g,%.9g"), int32(Settings.ShapePreservation),
        Settings.NumRays, Settings.bVoxelNDF, Settings.bVoxelOpacity, int32(Settings.FallbackTarget),
        Settings.FallbackPercentTriangles, Settings.FallbackRelativeError);
}
#endif

template <typename Element, typename Serialize>
void SerializeIndexArray(FArchive& Ar, TArray<Element>& Values, Serialize&& Item)
{
    int32 Count = Values.Num();
    Ar << Count;
    if (Ar.IsLoading())
    {
        if (Ar.IsError() || Count < 0 || Count > Ar.TotalSize() - Ar.Tell())
        {
            Ar.SetError();
            return;
        }
        Values.SetNum(Count);
    }
    for (Element& Value : Values)
    {
        if (Ar.IsError()) break;
        Item(Ar, Value);
    }
}

void SerializePhysicsSlots(FArchive& Ar, TArray<FSCPhysicsMaterialSlot>& Slots)
{
    SerializeIndexArray(Ar, Slots, [](FArchive& A, FSCPhysicsMaterialSlot& S) { A << S.SourceSlot << S.AttachmentSurface; });
}

void SerializeIndexGeometry(FArchive& Ar, FSCDerivedMesh& Mesh)
{
    Ar << Mesh.Description << Mesh.MaterialNames << Mesh.MaterialSourceNames << Mesh.MaterialFamilies;
    Ar << Mesh.ContentHash << Mesh.bHasTangents << Mesh.bEnableNanite << Mesh.bPlant << Mesh.bVoxelizePlant << Mesh.CutLeafSlots;
    Mesh.CollisionVersions.Serialize(Ar);
    Ar << Mesh.CollisionBytes;
}

bool SerializeEntityRecord(FArchive& Ar, FPreparedMesh& Slot, const FString& Key, bool bBiomeKit)
{
    Ar.SetCustomVersions(FCurrentCustomVersions::GetAll());
    int32 Version = EntityIndexFormat;
    FString StoredKey = Key;
    Ar << Version << StoredKey;
    if (Ar.IsError() || Version != EntityIndexFormat || StoredKey != Key) return false;
    FSCDerivedMesh& Data = *Slot.Data;
    Ar << Data.ContentHash << Data.bHasGeometry << Data.RootMatrix << Data.AttachmentRootMatrix << Data.Nodes;
    Ar << Data.MaterialNames << Data.MaterialSourceNames << Data.CutLeafSlots << Data.Warnings;
    if (bBiomeKit) Ar << Data.RigidLeafSlots;
    Ar << Data.bHasGamePhysics << Data.PhysicsShapes << Data.PhysicsFilteredShapes << Data.PhysicsFailedShapes << Slot.GamePhysicsTriangles;
    SerializeIndexArray(Ar, Data.GridVolumes, [](FArchive& A, FSCDerivedMesh::FGridVolume& V) { A << V.Node << V.Triangles; });
    SerializeIndexArray(Ar, Data.RigNodes, [](FArchive& A, FSCRigNode& N) { A << N.SourceName << N.Parent << N.GltfIndex << N.Local << N.World << N.bAnimate; });
    Ar << Data.GltfToRig;
    Ar << Slot.PrepareWarnings << Slot.TranslucentSlots << Slot.SlotTriangles << Slot.ScreenOwners << Slot.SoftScreenOwners;
    int32 Screens = Slot.ScreenGeometry.Num();
    Ar << Screens;
    if (Screens < 0 || Screens > Data.MaterialNames.Num()) return false;
    auto SerializeScreen = [&Ar](FSCScreenFaceGeometry& G) { Ar << G.Positions << G.UVs << G.Fronts << G.Nodes << G.Soft; };
    if (Ar.IsLoading())
        for (int32 I = 0; I < Screens && !Ar.IsError(); ++I)
        {
            int32 Screen = INDEX_NONE;
            Ar << Screen;
            if (!Data.MaterialNames.IsValidIndex(Screen) || Slot.ScreenGeometry.Contains(Screen)) return false;
            SerializeScreen(Slot.ScreenGeometry.Add(Screen));
        }
    else for (auto& [Screen, Geometry] : Slot.ScreenGeometry)
    {
        int32 Index = Screen;
        Ar << Index;
        SerializeScreen(Geometry);
    }

    Ar << Slot.bAnimated << Slot.SoftTriangles << Slot.RigidGroups << Slot.NonBoomerangClips << Slot.bGamePhysicsFailed;
    bool bRungs = Slot.Rungs.IsSet();
    Ar << bRungs;
    if (bRungs)
    {
        if (Ar.IsLoading()) Slot.Rungs.Emplace();
        Ar << Slot.Rungs->Pitch << Slot.Rungs->TopOffset;
    }
    if (Slot.bAnimated)
    {
        Ar << Slot.Soft.bHasGeometry;
        SerializeIndexGeometry(Ar, Slot.Soft);
        Slot.Soft.GltfToRig = Data.GltfToRig;
        int32 Weights = Slot.Soft.SkinWeights.Num();
        Ar << Weights;
        if (Weights < 0 || Weights > Slot.Soft.Description.Vertices().Num()) return false;
        auto SerializeWeights = [&Ar](FSCVertexWeights& W) {
            for (int32& Joint : W.Joints) Ar << Joint;
            for (float& Weight : W.Weights) Ar << Weight;
        };
        if (Ar.IsLoading())
            for (int32 I = 0; I < Weights && !Ar.IsError(); ++I)
            {
                int32 Vertex = INDEX_NONE;
                Ar << Vertex;
                if (!Slot.Soft.Description.Vertices().IsValid(FVertexID(Vertex))) return false;
                SerializeWeights(Slot.Soft.SkinWeights.Add(FVertexID(Vertex)));
            }
        else for (auto& [Vertex, Weight] : Slot.Soft.SkinWeights)
        {
            int32 Index = Vertex.GetValue();
            Ar << Index;
            SerializeWeights(Weight);
        }
    }
    int32 Bindings = Slot.Bindings.Num();
    Ar << Bindings;
    auto SerializeBinding = [&Ar](FSCClipBinding& B) {
        SerializeIndexArray(Ar, B.Tracks, [](FArchive& A, FSCBoneTrack& T) { A << T.Bone << T.bRotation << T.bPosition << T.Keys << T.Fps; });
        SerializeIndexArray(Ar, B.AudioEvents, [](FArchive& A, FSCClipAudioEvent& E) { A << E.Frame << E.FrameReverse << E.Direction << E.Trigger << E.Bone << E.Offset; });
    };
    if (Ar.IsLoading())
        for (int32 I = 0; I < Bindings && !Ar.IsError(); ++I)
        {
            int32 Clip = INDEX_NONE;
            Ar << Clip;
            SerializeBinding(Slot.Bindings.Add(Clip));
        }
    else for (auto& [Clip, Binding] : Slot.Bindings)
    {
        int32 Index = Clip;
        Ar << Index;
        SerializeBinding(Binding);
    }
    SerializeIndexArray(Ar, Slot.Parts, [](FArchive& A, FPart& Part) {
        A << Part.Owner << Part.bGamePhysics;
        SerializePhysicsSlots(A, Part.Mesh.PhysicsMaterialSlots);
        auto SerializeVariant = [&](FPart::FCacheVariant& Cache, FSCDerivedMesh& Mesh) {
            A << Mesh.bHasGeometry;
            if (!Mesh.bHasGeometry) return;
            A << Cache.Key << Cache.bIndexReference;
            if (Cache.bIndexReference)
            {
                if (A.IsSaving() && !Part.bDeferredGeometry && !Part.bGamePhysics)
                    Cache.LightSamples = FSCLightAreas::Sample(Mesh.Description);
                A << Cache.LightSamples;
            }
            else SerializeIndexGeometry(A, Mesh);
            if (A.IsLoading()) Mesh.SocketNode = Part.Owner;
        };
        SerializeVariant(Part.OpaqueCache, Part.Mesh);
        SerializeVariant(Part.TranslucentCache, Part.Translucent);
    });
    return !Ar.IsError();
}
} // namespace

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMeshRungsTest, "SCBridge.Ladder.Import.MeshRungs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLadderMeshRungsTest::RunTest(const FString&)
{
    FMeshDescription Mesh;
    FStaticMeshAttributes Attributes(Mesh);
    Attributes.Register();
    auto Positions = Attributes.GetVertexPositions();
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    auto Quad = [&](float X, float Bottom, float Top)
    {
        TArray<FVertexInstanceID> Corners;
        for (const FVector3f Position : {FVector3f(X, -20, Bottom), FVector3f(X, 20, Bottom),
            FVector3f(X, 20, Top), FVector3f(X, -20, Top)})
        {
            const FVertexID Vertex = Mesh.CreateVertex();
            Positions[Vertex] = Position;
            Corners.Add(Mesh.CreateVertexInstance(Vertex));
        }
        Mesh.CreateTriangle(Group, {Corners[0], Corners[1], Corners[2]});
        Mesh.CreateTriangle(Group, {Corners[0], Corners[2], Corners[3]});
    };
    Quad(32.f, 0.f, 140.f); // a plate outside the centre section
    for (const float Top : {19.f, 46.f, 73.f, 100.f, 127.f})
    {
        Quad(-2.f, Top - 3.f, Top);
        Quad(2.f, Top - 3.f, Top);
    }
    Quad(6.f, 132.f, 140.f);
    const FSCLadderRungs Found = LadderRungs(Mesh, 18.);
    TestEqual(TEXT("the repeating bar pitch"), Found.Pitch, 27.f);
    TestEqual(TEXT("the phase is measured at the top of a bar"), Found.TopOffset, 19.f);
    TestEqual(TEXT("the outlying plate alone has no rung spacing"), LadderRungs(Mesh, 1.).Pitch, 0.f);
    return !HasAnyErrors();
}
#endif

struct FSCImportJob::FState
{
    const FSCPackageSource* Source = nullptr;
    TSharedPtr<const FSCPackageSource> SourceOwner;
    FSCImportOptions Options;
    FSCProcessedWriteBatch* CacheBatch = nullptr;
    FSCImportResult Result;
    FSCImportTimings Timings;
    int32 CachedNaniteStreamable = 0, CachedNaniteDemandPaged = 0;
    int32 FineTrianglesDeferred = 0;
    TSet<UStaticMesh*> OpaqueProxies;
    ESCImportStage Stage = ESCImportStage::Reading;
    std::atomic<bool> bCancel{false};
    double Start = 0;
    // The job running this state: the import that built it, then (once its assets are retained and it is gone) one
    // assembly from those assets at a time. Only the running job references the actor and tears a partial one down.
    const FSCImportJob* RunOwner = nullptr;
    bool bAssetsSynced = false; // this run's actor's objects are in the asset set (retained or adopted)
    bool bLastSlice = false;    // only the assembly's last slice is left: the asset set is made first, in a frame of its own

    // Reading (worker output)
    TFuture<bool> ReadTask;
    bool bReadLaunched = false;
    FString ReadError;
    FSCSceneManifest Manifest;
    TArray<FString> ReadWarnings;
    TArray<TPair<FString, FString>> ClipWarnings;
    TArray<FSCImportedClip> ReadClips;
    TArray<TSharedPtr<FJsonObject>> ClipJson;

    // Game-thread objects (also owned by Vehicle UPROPERTYs; Vehicle is referenced via AddReferencedObjects)
    TObjectPtr<ASCVehicle> Vehicle;
    TWeakObjectPtr<ASCVehicle> Spawned; // never cleared: lets hosts account for a destroyed partial actor
    TArray<TObjectPtr<UObject>> KeepAlive; // session packages between build steps
    FString Session;
    FString MeshCacheNamespace;
    FString PackageContent, EntityIndexNamespace;
    bool bDeferCachedRigidGeometry = true;
    FSCImportMaterials Materials;
    TFuture<void> MaterialPrep;
    double MaterialStart = 0, MaterialWaitStart = 0;
    TFuture<bool> CacheFlush; // the processed cache's index, written while the actor is assembled

    TArray<FMeshSlot> Slots;
    SCLeafOutline::FCache LeafCache;
    int32 Current = 0;
    TMap<FString, double> LadderMeshDepths;
    TMap<FString, FSCLadderRungs> MeshRungs;
    TMultiMap<FString, FString> Sidecars, PaintSidecars; // by mesh: its parts' own material files, those that paints put on them
    TMultiMap<FString, TPair<FString, FString>> MeshParts; // by mesh: the owner entity and the loadout port of its parts
    TMap<FString, TArray<bool>> PaintSplit; // by such a paint's file: the submaterials that Nanite cannot draw
    TMap<FString, TUniquePtr<FSCDerivedMesh>> Derived;
    TMap<FString, TArray<UStaticMesh*>> Meshes;
    TMap<FString, TArray<int32>> SocketNodes;
    TMap<FString, USkeletalMesh*> RigMeshes;
    TMap<FString, TSet<FName>> SeatControlJoints;
    TMap<FString, TSet<int32>> MeshTranslucentSlots;
    TMap<FString, TSet<int32>> GamePhysicsVariants; // per mesh asset: variants holding the game's colliders (WP-P3)
    TMap<const UStaticMesh*, TArray<FSCPhysicsMaterialSlot>> GamePhysicsMaterialSlots;
    TSet<FString> GamePhysicsReplacesRender; // mesh assets whose every blocking collider was built: render ignores the pawn
    TMap<FString, TArray<int32>> MeshSlotTriangles; // host-paint weighting for POM decal tint
    TMap<FString, TMap<int32, FSCScreenFaceGeometry>> MeshScreenGeometry; // WP-P5 floor panel: per mesh asset, screen slot -> triangles
    TMap<FString, TMap<int32, TArray<int32>>> MeshScreenOwners, MeshSoftScreenOwners; // WP-I1: per mesh asset, screen slot -> owning rig nodes (rigid / skinned)

#if SC_WITH_MESH_BUILDER
    // At most this many prepared slots hold Nanite build inputs or completed render data.
    static constexpr int32 BiomeLookAhead = 4;
    FSCRuntimeMeshCancel BiomeCancel;
    UE::Tasks::FTask BiomeRetry;
    std::atomic<int32> BiomeBuilders{0}, PeakBiomeBuilders{0};
    void BuildBiomeMesh(FPart::FCacheVariant& Cached, FSCDerivedMesh& Variant, const FString& Label);
#endif

    void Warn(const FString& Path, const FString& Message)
    {
        Result.Warnings.Add(Path + TEXT(": ") + Message);
        UE_LOGF(LogSCImport, Warning, "ASSET_WARNING %ls: %ls", *Path, *Message);
    }
    void Fail(const FString& Error)
    {
        Result.Error = Error;
        Stage = ESCImportStage::Failed;
        UE_LOGF(LogSCImport, Error, "IMPORT_FAILED %ls", *Error);
    }
    void Drain()
    {
#if SC_WITH_MESH_BUILDER
        BiomeCancel.Cancel();
        if (BiomeRetry.IsValid()) BiomeRetry.Wait();
#endif
        if (ReadTask.IsValid()) ReadTask.Wait();
        if (MaterialPrep.IsValid()) MaterialPrep.Wait();
        if (CacheFlush.IsValid()) CacheFlush.Wait(); // it writes with the cache that Options keep
        for (FMeshSlot& Slot : Slots)
        {
            if (Slot.Derive.IsValid()) Slot.Derive.Wait();
            if (Slot.Prepare.IsValid()) Slot.Prepare.Wait();
        }
    }
    void DestroyPartial()
    {
        Assembly.Reset();
        if (GeometryStreamingOf(Options)) GeometryStreamingOf(Options)->Forget(Vehicle);
        if (Vehicle && IsValid(Vehicle) && Vehicle->GetWorld() && !Vehicle->IsActorBeingDestroyed()) Vehicle->Destroy();
        Vehicle = nullptr;
    }

    bool StepRead(bool bBlocking);
    void Begin();
    void LaunchDerives();
    bool DeriveMesh(const FString& Path, FSCDerivedMesh& Data, FString& Error, double& ReadSeconds);
    bool ReadEntityRecord(FMeshSlot& Slot);
    void WriteEntityRecord(FMeshSlot& Slot);
    bool RebuildIndexedVariant(FMeshSlot& Slot, FPart& Part, bool bTranslucent, FString& Error);
    bool StepMesh(bool bBlocking);
    bool PrepareMeshSlot(FMeshSlot& Slot, bool bBlocking);
    void LaunchPrepare(FMeshSlot& Slot);
    bool DeferCachedRigidPart(FPart& Part, const FSCDerivedMesh& Data, TArray<FTriangleID>& Triangles,
        const TSet<int32>& TranslucentSlots, const FString& BaseKey);
    void ProbeMeshCache(FPart::FCacheVariant& Variant, const FString& Key);
    void BeginBuild(FMeshSlot& Slot);
    bool BuildNextVariant(FMeshSlot& Slot, bool bBlocking);
    void FinishBuild(FMeshSlot& Slot);
    bool HasPendingWorkers() const;
    bool StepMaterials(double Deadline);
    FSCSlicedStep Assemble();

    FSCSlicedStep Assembly; // running while Stage is Assembling; last: its locals go before what they point at
    double AssemblySliceStart = 0;
};

/** A finished import's state plus the first actor's asset references, copied onto every actor assembled from it. The
 *  arrays hold every shared object (the state's own maps point at them without holding them). */
class FSCImportedAssets : public FGCObject
{
public:
    /** Answers nothing: the package bytes are released on retention; gobo textures come with the shared objects. */
    class FReleasedSource final : public FSCPackageSource
    {
    public:
        bool Exists(const FString&) const override { return false; }
        bool ReadBytes(const FString& Path, TArray<uint8>&, FString& Error) const override
        {
            Error = TEXT("package bytes released when the import's assets were retained: ") + Path;
            return false;
        }
        TArray<FString> ListFiles(const FString&) const override { return {}; }
    };
    TSharedPtr<FSCImportJob::FState> State;
    FReleasedSource Released;
    TArray<TObjectPtr<UStaticMesh>> Meshes;
    TArray<TObjectPtr<USkeletalMesh>> SkeletalMeshes;
    TArray<TObjectPtr<UTexture2D>> Textures;
    TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;
    TMap<TObjectPtr<UObject>, FString> SourcePaths;           // keys are in the arrays above
    TMap<TObjectKey<UObject>, TArray<FVector3f>> MeshSamples;
    TMap<const USkeletalMesh*, TSharedPtr<const FSCDerivedMesh>> RigSources; // editor hosts (bRetainRigSources)
    TMap<FString, TObjectPtr<UTexture2D>> GoboTextures;       // values are in Textures
    TObjectPtr<USCClipCatalog> Catalog;                       // the clips with their bindings and sequences

    void Snapshot(const ASCVehicle* V)
    {
        Meshes = V->Meshes;
        SkeletalMeshes = V->SkeletalMeshes;
        Textures = V->Textures;
        Materials = V->Materials;
        SourcePaths = V->SourcePaths;
        MeshSamples = V->MeshSamples;
        RigSources = V->RigSources;
        GoboTextures = V->GoboTextures;
        Catalog = NewObject<USCClipCatalog>(GetTransientPackage(), NAME_None, RF_Transient);
        if (V->ClipCatalog)
        {
            Catalog->Clips = V->ClipCatalog->Clips;
            Catalog->SoundOnlyFragments = V->ClipCatalog->SoundOnlyFragments;
            Catalog->RootMesh = V->ClipCatalog->RootMesh;
        }
    }
    void CopyTo(ASCVehicle* V) const
    {
        V->Meshes = Meshes;
        V->SkeletalMeshes = SkeletalMeshes;
        V->Textures = Textures;
        V->Materials = Materials;
        V->SourcePaths = SourcePaths;
        V->MeshSamples = MeshSamples;
        V->RigSources = RigSources;
        V->GoboTextures = GoboTextures;
        V->ClipCatalog = NewObject<USCClipCatalog>(V);
        if (Catalog)
        {
            V->ClipCatalog->Clips = Catalog->Clips;
            V->ClipCatalog->SoundOnlyFragments = Catalog->SoundOnlyFragments;
            V->ClipCatalog->RootMesh = Catalog->RootMesh;
        }
    }
    /** Objects an assembly created on demand into the shared caches (a host-tinted variant first asked for by this
     *  actor) stay valid for the next one; returns how many were added. */
    int32 Adopt(const ASCVehicle* V)
    {
        const int32 Before = Materials.Num() + Textures.Num();
        TSet<const UObject*> Known;
        for (const UMaterialInstanceDynamic* M : Materials) Known.Add(M);
        for (const UTexture2D* T : Textures) Known.Add(T);
        for (UMaterialInstanceDynamic* M : V->Materials)
            if (M && !Known.Contains(M)) Materials.Add(M);
        for (UTexture2D* T : V->Textures)
            if (T && !Known.Contains(T)) Textures.Add(T);
        return Materials.Num() + Textures.Num() - Before;
    }
    int32 Count() const { return Meshes.Num() + SkeletalMeshes.Num() + Textures.Num() + Materials.Num(); }

    virtual void AddReferencedObjects(FReferenceCollector& Collector) override
    {
        Collector.AddReferencedObjects(Meshes);
        Collector.AddReferencedObjects(SkeletalMeshes);
        Collector.AddReferencedObjects(Textures);
        Collector.AddReferencedObjects(Materials);
        Collector.AddReferencedObject(Catalog);
    }
    virtual FString GetReferencerName() const override { return TEXT("FSCImportedAssets"); }
};

FSCImportJob::FSCImportJob(const FSCPackageSource& Source, FSCImportOptions Options, TSharedPtr<const FSCPackageSource> SourceOwner,
    FSCProcessedWriteBatch* CacheBatch)
    : S(MakeShared<FState>())
{
    check(IsInGameThread());
    S->RunOwner = this;
    S->Source = &Source;
    S->SourceOwner = MoveTemp(SourceOwner);
    S->Options = MoveTemp(Options);
    S->CacheBatch = CacheBatch;
    S->Start = FPlatformTime::Seconds();
    if (!S->Options.World) S->Fail(TEXT("Import requires a world"));
}
FSCImportJob::FSCImportJob(TSharedRef<FSCImportedAssets> InAssets, FSCImportOptions InOptions)
{
    check(IsInGameThread());
    if (!InAssets->State || InAssets->State->RunOwner || !InOptions.World)
    {
        // Nothing of the asset set is touched: this job fails on a state of its own.
        S = MakeShared<FState>();
        S->RunOwner = this;
        S->Start = FPlatformTime::Seconds();
        S->Fail(!InOptions.World ? TEXT("Import requires a world") : TEXT("The asset set is in use by another assembly"));
        return;
    }
    Assets = InAssets;
    S = InAssets->State;
    S->RunOwner = this;
    // Per-run state; what the import built (meshes, derived data, materials, the manifest) stays as it is.
    FSCImportOptions Merged = S->Options;
    Merged.World = InOptions.World;
    Merged.ActorTransform = InOptions.ActorTransform;
    Merged.bPublish = InOptions.bPublish;
    Merged.bReplacePrevious = InOptions.bReplacePrevious;
    Merged.bRetainAssets = false;
    S->Options = Merged;
    S->Result = FSCImportResult();
    S->Timings = FSCImportTimings();
    S->bCancel = false;
    S->bAssetsSynced = false;
    S->bLastSlice = false;
    S->Start = FPlatformTime::Seconds();
    S->Vehicle = nullptr;
    S->Spawned = nullptr;
    S->Stage = ESCImportStage::Assembling;
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    ASCVehicle* V = S->Options.World->SpawnActor<ASCVehicle>(ASCVehicle::StaticClass(), S->Options.ActorTransform, Spawn);
    if (!V)
    {
        S->Fail(TEXT("Cannot spawn vehicle"));
        return;
    }
    S->Vehicle = V;
    S->Spawned = V;
    V->Manifest = S->Manifest;
    V->SessionPath = S->Session; // the shared objects live in the original import's packages
    Assets->CopyTo(V);
    S->Materials.Rebind(V);
}
FSCImportJob::~FSCImportJob()
{
    if (S->RunOwner != this) return; // an asset set's state run by a later assembly, or by nobody
    S->Drain();
    if (S->Stage != ESCImportStage::Succeeded) DropPartial();
    S->RunOwner = nullptr;
    S->Vehicle = nullptr; // the actor lives on in its world; a retained state references no actor
}
void FSCImportJob::DropPartial()
{
    // What a cancelled assembly from retained assets added to their caches has to stay valid for the next one.
    const bool bOwn = S->Options.bRetainAssets; // an import's own set, made before its last slice: goes with the actor
    if (Assets && !bOwn && S->Vehicle) Assets->Adopt(S->Vehicle);
    S->DestroyPartial();
    if (bOwn) Assets.Reset();
}
void FSCImportJob::AddReferencedObjects(FReferenceCollector& Collector)
{
    if (S->RunOwner != this) return;
    Collector.AddReferencedObject(S->Vehicle);
    Collector.AddReferencedObjects(S->KeepAlive);
}
int32 FSCImportJob::CountRetainedObjects(const FSCImportedAssets& Retained) { return Retained.Count(); }
void FSCImportJob::RetainAssets()
{
    ASCVehicle* V = S->Vehicle;
    if (!V) return;
    TSharedRef<FSCImportedAssets> Retained = MakeShared<FSCImportedAssets>();
    Retained->State = S;
    Retained->Snapshot(V);
    // Assembly needs helper frames, rig nodes, material names and the rigs' collision source; per-triangle and
    // per-vertex maps and the clip JSON only served derivation and binding.
    S->ClipJson.Empty();
    for (auto& Pair : S->Derived)
        if (Pair.Value)
        {
            Pair.Value->TriangleNodes.Empty();
            Pair.Value->SkinWeights.Empty();
        }
    S->Source = &Retained->Released;
    S->SourceOwner.Reset();
    // Shared objects the first actor owns (textures, material instances, clip sequences) move to the import's session
    // package: the asset set and every actor assembled from it outlive any one actor, the first included.
    UPackage* SharedPackage = CreatePackage(*(S->Session / TEXT("Shared")));
    SharedPackage->SetFlags(RF_Transient);
    int32 Moved = 0;
    auto Detach = [&](UObject* Object) {
        if (!Object || Object->GetOuter() != V) return;
        Object->Rename(*MakeUniqueObjectName(SharedPackage, Object->GetClass(), Object->GetFName()).ToString(), SharedPackage,
                       REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
        ++Moved;
    };
    for (UTexture2D* T : Retained->Textures) Detach(T);
    for (UMaterialInstanceDynamic* M : Retained->Materials) Detach(M);
    for (FSCImportedClip& Clip : Retained->Catalog->Clips)
    {
        Detach(Clip.Sequence);
        for (FSCClipBinding& Binding : Clip.Bindings)
            for (UAnimSequence* Sequence : Binding.Sequences) Detach(Sequence);
    }
    Assets = Retained;
#if SC_WITH_MESH_BUILDER
    if (auto Streaming = GeometryStreamingOf(S->Options))
        Streaming->TrackRetained(V, [Weak = TWeakPtr<FSCImportedAssets>(Retained)](UStaticMesh* Proxy, UStaticMesh* Fine) {
            if (const auto Set = Weak.Pin())
            {
                for (auto& Mesh : Set->Meshes)
                    if (Mesh == Proxy) Mesh = Fine;
                for (auto& Pair : Set->State->Meshes)
                    for (auto*& Mesh : Pair.Value)
                        if (Mesh == Proxy) Mesh = Fine;
                Set->State->OpaqueProxies.Remove(Proxy);
                FString Path;
                if (Set->SourcePaths.RemoveAndCopyValue(Proxy, Path)) Set->SourcePaths.Add(Fine, MoveTemp(Path));
                TArray<FVector3f> Samples;
                if (Set->MeshSamples.RemoveAndCopyValue(Proxy, Samples)) Set->MeshSamples.Add(Fine, MoveTemp(Samples));
            }
        });
#endif
    UE_LOGF(LogSCImport, Display, "IMPORT_ASSETS_RETAINED session=%ls objects=%d meshes=%d rigs=%d textures=%d materials=%d detached=%d",
           *S->Session, Retained->Count(), Retained->Meshes.Num(), Retained->SkeletalMeshes.Num(), Retained->Textures.Num(),
           Retained->Materials.Num(), Moved);
}
FString FSCImportJob::GetSessionPath() const { return S->Session; }
ASCVehicle* FSCImportJob::GetSpawnedVehicle() const { return S->Spawned.Get(/*bEvenIfGarbage*/ true); }
bool FSCImportJob::HasPendingWorkers() const { return S->HasPendingWorkers(); }
bool FSCImportJob::FState::HasPendingWorkers() const
{
#if SC_WITH_MESH_BUILDER
    if (BiomeRetry.IsValid() && !BiomeRetry.IsCompleted()) return true;
#endif
    auto Pending = [](const auto& Future) { return Future.IsValid() && !Future.IsReady(); };
    if (Pending(ReadTask) || Pending(MaterialPrep) || Pending(CacheFlush)) return true;
    for (const FMeshSlot& Slot : Slots)
        if (Pending(Slot.Derive) || Pending(Slot.Prepare)) return true;
    return false;
}
void FSCImportJob::Cancel()
{
    S->bCancel = true;
#if SC_WITH_MESH_BUILDER
    S->BiomeCancel.Cancel();
#endif
}
ESCImportStage FSCImportJob::GetStage() const { return S->Stage; }
bool FSCImportJob::IsFinished() const { return S->Stage >= ESCImportStage::Succeeded; }
const FSCImportTimings& FSCImportJob::GetTimings() const { return S->Timings; }
const FSCImportResult& FSCImportJob::GetResult() const { return S->Result; }
FSCImportResult& FSCImportJob::GetResult() { return S->Result; }

FString FSCImportJob::GetPhase() const
{
    const int32 N = S->Slots.Num();
    switch (S->Stage)
    {
    case ESCImportStage::Reading: return TEXT("Reading package");
    case ESCImportStage::Meshes:
    {
        if (!S->Slots.IsValidIndex(S->Current)) return TEXT("Building meshes");
        const FMeshSlot& Slot = S->Slots[S->Current];
        if (Slot.bBuildBegun)
        {
            const FPart* Part = Slot.Parts.IsValidIndex(Slot.NextPart) ? &Slot.Parts[Slot.NextPart] : nullptr;
            const bool bCached = Part && (Slot.bTranslucentNext ? Part->TranslucentCache : Part->OpaqueCache).Pin;
            return FString::Printf(TEXT("%s mesh %d/%d (part %d/%d)"), bCached ? TEXT("Loading cached") : TEXT("Building"),
                S->Current + 1, N, FMath::Min(Slot.NextPart + 1, Slot.Parts.Num()), Slot.Parts.Num());
        }
        const TCHAR* Step = !Slot.bPrepareLaunched ? TEXT("Deriving mesh")
                            : S->Options.bBiomeKit ? TEXT("Preparing Nanite mesh")
                            : S->Options.bBuildCollision ? TEXT("Deriving collision") : TEXT("Preparing mesh");
        return FString::Printf(TEXT("%s %d/%d"), Step, S->Current + 1, N);
    }
    case ESCImportStage::Materials: return TEXT("Creating textures and materials");
    case ESCImportStage::Assembling: return TEXT("Assembling actor");
    case ESCImportStage::Succeeded: return TEXT("Imported");
    case ESCImportStage::Failed: return TEXT("Import failed");
    case ESCImportStage::Cancelled: return TEXT("Import cancelled");
    }
    return FString();
}
float FSCImportJob::GetFraction() const
{
    switch (S->Stage)
    {
    case ESCImportStage::Reading: return 0;
    case ESCImportStage::Meshes:
        return ReadShare + MeshShare * (S->Slots.IsEmpty() ? 1.f : float(S->Current) / float(S->Slots.Num()));
    case ESCImportStage::Materials: return ReadShare + MeshShare;
    case ESCImportStage::Assembling: return ReadShare + MeshShare + MaterialShare;
    default: return 1;
    }
}

bool FSCImportJob::Tick(bool bBlocking, double BudgetSeconds)
{
    check(IsInGameThread());
    const double TickStart = FPlatformTime::Seconds();
    ON_SCOPE_EXIT { S->Timings.GameThread += FPlatformTime::Seconds() - TickStart; };
    while (!IsFinished())
    {
        if (S->bCancel)
        {
            S->Drain();
            DropPartial();
            S->Result.Error = TEXT("Import cancelled");
            S->Stage = ESCImportStage::Cancelled;
            UE_LOGF(LogSCImport, Display, "IMPORT_CANCELLED after %.3f s", FPlatformTime::Seconds() - S->Start);
            break;
        }
        // Null as well once it had been spawned: the collector clears the reference to a destroyed actor.
        if (!S->Spawned.IsExplicitlyNull() && !IsValid(S->Vehicle))
        {
            S->Drain();
            S->Assembly.Reset();
            S->Fail(TEXT("Vehicle destroyed during import (world teardown)"));
            break;
        }
        bool bProgressed = false;
        switch (S->Stage)
        {
        case ESCImportStage::Reading: bProgressed = S->StepRead(bBlocking); break;
        case ESCImportStage::Meshes: bProgressed = S->StepMesh(bBlocking); break;
        case ESCImportStage::Materials: bProgressed = S->StepMaterials(bBlocking ? 0 : TickStart + BudgetSeconds); break;
        case ESCImportStage::Assembling:
            if (!S->Assembly)
            {
                S->Assembly = S->Assemble();
                if (!bBlocking && !S->Options.bBiomeKit) S->Vehicle->BeginAssembly();
            }
            S->AssemblySliceStart = FPlatformTime::Seconds();
            if (S->bLastSlice && !S->bAssetsSynced && !Assets && S->Options.bRetainAssets)
            {
                S->bAssetsSynced = true;
                RetainAssets();
                S->Timings.Assemble += FPlatformTime::Seconds() - S->AssemblySliceStart;
                bProgressed = bBlocking;
                break;
            }
            if (S->Assembly.Resume(bBlocking ? 0 : TickStart + BudgetSeconds))
            {
                S->Assembly.Reset();
                S->Vehicle->EndAssembly(bBlocking);
            }
            else S->Timings.Assemble += FPlatformTime::Seconds() - S->AssemblySliceStart;
            bProgressed = !S->Assembly; // paused: the frame's time is used up
            break;
        default: break;
        }
        if (!bProgressed) break; // waiting on a worker
        if (!bBlocking && FPlatformTime::Seconds() - TickStart >= BudgetSeconds) break;
    }
    if (IsFinished()) S->Result.TotalSeconds = FPlatformTime::Seconds() - S->Start;
    if (IsFinished() && S->Stage == ESCImportStage::Succeeded && S->RunOwner == this && !S->bAssetsSynced)
    {
        S->bAssetsSynced = true;
        if (!Assets && S->Options.bRetainAssets) RetainAssets();
        else if (Assets && S->Vehicle)
            if (const int32 Added = Assets->Adopt(S->Vehicle))
                UE_LOGF(LogSCImport, Display, "IMPORT_ASSETS_ADOPTED session=%ls objects=%d", *S->Session, Added);
    }
    return IsFinished();
}

bool FSCImportJob::FState::StepRead(bool bBlocking)
{
    if (!bReadLaunched)
    {
        bReadLaunched = true;
        ReadTask = Async(EAsyncExecution::ThreadPool, [this] {
            const double ReadStart = FPlatformTime::Seconds();
            if (!FSCPackageReader::Read(*Source, Manifest, ReadError, Options.ScenePath, &ReadWarnings)) return false;
            UE::Tasks::TTask<FString> ContentTask;
            if ((Options.bPublish || Options.bBiomeKit) && !Options.bEnvironment &&
                !FParse::Param(FCommandLine::Get(), TEXT("SCDisableEntityIndex")) &&
                !Options.CacheArchiveBuild.IsEmpty() && ProcessedCacheOf(Options) &&
                ProcessedCacheOf(Options)->IsEnabled())
                ContentTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Package = Source] { return Package->ContentId(); });
            for (const auto& Record : Options.bImportClips ? Manifest.Clips : TArray<FSCClipRecord>())
            {
                FSCImportedClip Clip;
                TSharedPtr<FJsonObject> Json;
                FString Error;
                if (!FSCAnimImporter::Read(*Source, Record, Manifest.Root.EntityName, Clip, Json, Error))
                {
                    ClipWarnings.Emplace(Record.Sidecar, Error);
                    continue;
                }
                ReadClips.Add(MoveTemp(Clip));
                ClipJson.Add(MoveTemp(Json));
            }
            if (ContentTask.IsValid()) PackageContent = MoveTemp(ContentTask.GetResult());
            Timings.Read = FPlatformTime::Seconds() - ReadStart;
            return true;
        });
        return true;
    }
    if (!bBlocking && !ReadTask.IsReady()) return false;
    const bool bOK = ReadTask.Get();
    ReadTask = TFuture<bool>();
    if (!bOK)
    {
        Fail(ReadError);
        return true;
    }
    Begin();
    return true;
}

void FSCImportJob::FState::Begin()
{
    Session = TEXT("/Temp/SC/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    if (ProcessedCacheOf(Options) && ProcessedCacheOf(Options)->IsEnabled() && !Options.CacheArchiveBuild.IsEmpty()
#if SC_WITH_MESH_BUILDER
        && (GeometryStreamingOf(Options) || Options.bBiomeKit)
#endif
    )
    {
        MeshCacheNamespace = FSCProcessedCache::Key(Options.CacheArchiveBuild, SCProcessedMeshCache::RenderFormat());
        if (Options.bBiomeKit) MeshCacheNamespace += TEXT("|biome-3");
    }
#if WITH_DEV_AUTOMATION_TESTS
    // Compare the same valid warm packages with and without rebuilding CPU descriptions.
    bDeferCachedRigidGeometry = !FParse::Param(FCommandLine::Get(), TEXT("SCDisableDeferredRigidGeometry"));
#endif
    if (bDeferCachedRigidGeometry && !MeshCacheNamespace.IsEmpty() && !PackageContent.IsEmpty())
    {
        const IConsoleVariable* LeafError = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Import.LeafErrorTexels"));
        FString PlantSettings;
#if SC_WITH_MESH_BUILDER
        FSCDerivedMesh Plant;
        Plant.bPlant = true;
        PlantSettings = PlantMeshKey(Plant);
        Plant.bVoxelizePlant = true;
        PlantSettings += PlantMeshKey(Plant);
#endif
        EntityIndexNamespace = FSCProcessedCache::Key(MeshCacheNamespace,
            FString::Printf(TEXT("entity-index:%d|%s|%s|%s|collision=%d|clips=%d|skin=%d|leaf=%d:%s%s"),
                EntityIndexFormat, *PackageContent, *Manifest.ScenePath, *Manifest.Root.EntityName,
                Options.bBuildCollision, Options.bImportClips, Options.bRigSkinnedMeshes, FSCMeshImporter::LeafOutlineVersion(),
                LeafError ? *LeafError->GetString() : TEXT(""), *PlantSettings));
    }
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    Vehicle = Options.World->SpawnActor<ASCVehicle>(ASCVehicle::StaticClass(), Options.ActorTransform, Spawn);
    if (!Vehicle)
    {
        Fail(TEXT("Cannot spawn vehicle"));
        return;
    }
    Spawned = Vehicle;
    Vehicle->SessionPath = Session;
    Vehicle->ClipCatalog = NewObject<USCClipCatalog>(Vehicle);
    for (const FString& Warning : ReadWarnings)
    {
        Result.Warnings.Add(Warning);
        UE_LOGF(LogSCImport, Warning, "ASSET_WARNING %ls", *Warning);
    }
    for (const auto& W : ClipWarnings)
        Warn(W.Key, W.Value);
    Vehicle->ClipCatalog->Clips = MoveTemp(ReadClips);
    if (Options.bImportClips) Vehicle->ClipCatalog->SoundOnlyFragments = MoveTemp(Manifest.SoundOnlyFragments);
    Vehicle->Manifest = Manifest;
    // Material preparation (describe + texture decode) runs on a worker while meshes are derived and built;
    // textures and MIDs are created on the game thread once it is done, before components are placed.
    MaterialStart = FPlatformTime::Seconds();
    FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper")); // Leaf coverage can also be a PNG.
    if (Options.bImportMaterials)
    {
        MaterialPrep = Async(EAsyncExecution::ThreadPool, [this] {
            Materials.Describe(Manifest);
            const FSCTextureCacheRequest Cache{ProcessedCacheOf(Options).Get(), Options.CacheArchiveBuild, Options.bRebuildProcessed, CacheBatch};
            Materials.Decode(*Source, &Cache);
        });
    }
    auto CollectSidecar = [&](const FSCSceneInstance& I)
    {
        Sidecars.AddUnique(I.MeshAsset, I.MaterialSidecar);
        MeshParts.AddUnique(I.MeshAsset, TPair<FString, FString>(I.EntityName, SCCargoRecords::PortKey(I.PortPath)));
        FString Sidecar, Palette;
        for (int32 Paint = 0; Paint < Manifest.Paints.Num(); ++Paint)
            if (Manifest.PaintTarget(I, Paint, Sidecar, Palette) && Sidecar != I.MaterialSidecar) PaintSidecars.AddUnique(I.MeshAsset, Sidecar);
    };
    CollectSidecar(Manifest.Root);
    for (const auto& I : Manifest.Children)
    {
        CollectSidecar(I);
        for (const FSCSeatJointControl& Curve : I.SeatJointControls)
            SeatControlJoints.FindOrAdd(I.MeshAsset).Add(Curve.Joint);
    }
    for (const auto& Interior : Manifest.Interiors)
        for (const auto& I : Interior.Placements)
        {
            CollectSidecar(I);
            if (I.Ladder.IsSet())
            {
                const FString& Mesh = Manifest.Children.IsValidIndex(I.PromotedChild) ? Manifest.Children[I.PromotedChild].MeshAsset : I.MeshAsset;
                double& Depth = LadderMeshDepths.FindOrAdd(Mesh);
                Depth = FMath::Max(Depth, I.Ladder->HorizontalOffset * 50.);
            }
        }
    for (const auto& [Path, Sidecar] : PaintSidecars) PaintSplit.FindOrAdd(Sidecar);
    for (auto& [Sidecar, Split] : PaintSplit)
        if (const auto* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Sidecar; }))
        {
            Split.SetNumZeroed(Set->Submaterials.Num());
            ParallelFor(Split.Num(), [&](int32 S) {
                const FSCSubmaterial& Sub = Set->Submaterials[S];
                Split[S] = FSCMaterialBuilder::RequiresNonNanite(Sub, Manifest.EngineGlow.Targets.ContainsByPredicate([&](const FSCEngineGlowTarget& T) {
                    return T.MaterialSidecar == Set->Path && T.SourceMaterialIndex == Sub.SourceIndex;
                }));
            });
        }
    TSet<FString> FragmentEmitterMeshes;
    for (const FSCClipFragment& F : Vehicle->ClipCatalog->SoundOnlyFragments)
    {
        if (F.Sounds.IsEmpty() || F.OptionWeight <= 0) continue;
        if (F.Owner.IsEmpty()) FragmentEmitterMeshes.Add(Manifest.Root.MeshAsset);
        for (const FSCSceneInstance& Item : Manifest.Children)
            if (F.Owner.IsEmpty() ? !Item.ScopeContext.IsEmpty() && F.Contexts.Contains(FName(*Item.ScopeContext))
                                  : FSCImportedClip::SameOwner(F.Owner, Item.EntityName))
                FragmentEmitterMeshes.Add(Item.MeshAsset);
    }
    for (const FString& Path : Manifest.MeshAssets())
    {
        FMeshSlot& Slot = Slots.AddDefaulted_GetRef();
        Slot.Path = Path;
        Slot.bFragmentEmitter = FragmentEmitterMeshes.Contains(Path);
    }
    Stage = ESCImportStage::Meshes;
#if SC_WITH_MESH_BUILDER
    if (Options.bBiomeKit) SCRuntimeMesh::Prepare();
#endif
    LaunchDerives();
}

void FSCImportJob::FState::LaunchDerives()
{
    // Derivation is pure (reads the const source, writes its own slot); several assets run ahead of the build.
    for (int32 I = Current; I < FMath::Min(Slots.Num(), Current + DeriveLookAhead()); ++I)
    {
        FMeshSlot& Slot = Slots[I];
        if (Slot.bDeriveLaunched) continue;
        Slot.bDeriveLaunched = true;
        Slot.Derive = Async(EAsyncExecution::ThreadPool, [this, &Slot] {
            const double DeriveStart = FPlatformTime::Seconds();
            Slot.bFromIndex = ReadEntityRecord(Slot);
            const double AfterIndex = FPlatformTime::Seconds();
            Slot.IndexSeconds = EntityIndexNamespace.IsEmpty() ? 0. : AfterIndex - DeriveStart;
            const bool bOK = Slot.bFromIndex || DeriveMesh(Slot.Path, *Slot.Data, Slot.DeriveError, Slot.GlbReadSeconds);
            Slot.DeriveSeconds = Slot.bFromIndex ? 0. : FPlatformTime::Seconds() - AfterIndex;
            return bOK;
        });
    }
}

bool FSCImportJob::FState::DeriveMesh(const FString& Path, FSCDerivedMesh& Data, FString& Error, double& ReadSeconds)
{
    TArray<FString> Paths;
    Sidecars.MultiFind(Path, Paths);
    PaintSidecars.MultiFind(Path, Paths);
    TArray<const FSCMaterialSet*, TInlineAllocator<2>> Sets;
    for (const FString& Material : Paths)
        Sets.AddUnique(Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Material; }));
    return FSCMeshImporter::Derive(*Source, Path, Data, Error, Sets, &LeafCache, &ReadSeconds, nullptr, 32, 0,
        Options.bBiomeKit ? FSCMeshImporter::ELeafTurn::Patch : FSCMeshImporter::ELeafTurn::None);
}

bool FSCImportJob::FState::ReadEntityRecord(FMeshSlot& Slot)
{
    if (EntityIndexNamespace.IsEmpty() || Options.bRebuildProcessed) return false;
    const FString Key = FSCProcessedCache::Key(EntityIndexNamespace, Slot.Path);
    auto Cache = ProcessedCacheOf(Options);
    TArray<uint8> Bytes;
    if (!Cache->ReadBlob(Key, Bytes)) return false;
    FMemoryReader Ar(Bytes, true);
    FPreparedMesh Record;
    if (!SerializeEntityRecord(Ar, Record, Key, Options.bBiomeKit) || !Ar.AtEnd()) return false;
    for (const auto& Pair : Record.Bindings)
        if (!ClipJson.IsValidIndex(Pair.Key)) return false;
    for (int32 Clip : Record.NonBoomerangClips)
        if (!ClipJson.IsValidIndex(Clip)) return false;
    for (FPart& Part : Record.Parts)
        for (auto* Variant : {&Part.OpaqueCache, &Part.TranslucentCache})
        {
            if (!Variant->Key.IsEmpty()) Variant->Pin = Cache->PinEntry(Variant->Key);
            if (Variant->bIndexReference && !Variant->Pin) return false;
        }
    static_cast<FPreparedMesh&>(Slot) = MoveTemp(Record);
    return true;
}

void FSCImportJob::FState::WriteEntityRecord(FMeshSlot& Slot)
{
    if (EntityIndexNamespace.IsEmpty()) return;
    auto MarkReference = [](const FPart& Part, const FSCDerivedMesh& Mesh, FPart::FCacheVariant& Cache) {
        Cache.bIndexReference = Mesh.bHasGeometry && !Cache.Key.IsEmpty() &&
#if SC_WITH_MESH_BUILDER
            (Cache.Pin.IsValid() || (Mesh.bEnableNanite && !Part.bGamePhysics));
#else
            true;
#endif
    };
    for (FPart& Part : Slot.Parts)
    {
        MarkReference(Part, Part.Mesh, Part.OpaqueCache);
        MarkReference(Part, Part.Translucent, Part.TranslucentCache);
    }
    const FString Key = FSCProcessedCache::Key(EntityIndexNamespace, Slot.Path);
    TArray64<uint8> Bytes;
    FMemoryWriter64 Ar(Bytes, true);
    if (SerializeEntityRecord(Ar, Slot, Key, Options.bBiomeKit) && Bytes.Num() < MAX_int32)
        ProcessedCacheOf(Options)->WriteBlob(Key, TConstArrayView<uint8>(Bytes.GetData(), int32(Bytes.Num())), CacheBatch);
}

void FSCImportJob::FState::ProbeMeshCache(FPart::FCacheVariant& Variant, const FString& Key)
{
    Variant.Key = FSCProcessedCache::Key(MeshCacheNamespace, Key);
    if (!Options.bRebuildProcessed) Variant.Pin = ProcessedCacheOf(Options)->PinEntry(Variant.Key);
}

bool FSCImportJob::FState::DeferCachedRigidPart(FPart& Part, const FSCDerivedMesh& Data, TArray<FTriangleID>& Triangles,
    const TSet<int32>& TranslucentSlots, const FString& BaseKey)
{
    if (!bDeferCachedRigidGeometry || !Part.OpaqueCache.Pin) return false;
    TArray<FTriangleID> Opaque, Blend;
    if (!TranslucentSlots.IsEmpty())
        for (FTriangleID Triangle : Triangles)
            (TranslucentSlots.Contains(Data.Description.GetTrianglePolygonGroup(Triangle).GetValue()) ? Blend : Opaque).Add(Triangle);

    const bool bSplit = !Opaque.IsEmpty() && !Blend.IsEmpty();
    if (bSplit)
    {
        ProbeMeshCache(Part.TranslucentCache, BaseKey + TEXT("|translucent"));
        if (!Part.TranslucentCache.Pin) return false;
        Part.TranslucentCache.SplitTriangles = MoveTemp(Blend);
        Part.OpaqueCache.SplitTriangles = MoveTemp(Opaque);
        Part.TranslucentCache.LightSamples = FSCLightAreas::Sample(Data.Description, Part.TranslucentCache.SplitTriangles);
        Part.TranslucentCache.bDisableNanite = true;
        Part.Translucent.SocketNode = Part.Owner;
        Part.Translucent.bHasGeometry = true;
    }

    Part.OpaqueCache.bDisableNanite = !bSplit && !Blend.IsEmpty();
    Part.OpaqueCache.LightSamples = FSCLightAreas::Sample(Data.Description, bSplit ? Part.OpaqueCache.SplitTriangles : Triangles);
    Part.Mesh.SocketNode = Part.Owner;
    Part.Mesh.bHasGeometry = true;
    Part.CollisionTriangles = MoveTemp(Triangles);
    Part.bDeferredGeometry = true;
    return true;
}

void FSCImportJob::FState::LaunchPrepare(FMeshSlot& Slot)
{
    Slot.bPrepareLaunched = true;
    Slot.PrepareWaitStart = FPlatformTime::Seconds();
    // Ship preparations update the clip catalogue in order. Biome kits have no clips.
    Slot.Prepare = Async(EAsyncExecution::ThreadPool, [this, &Slot] {
        const double PrepareStart = FPlatformTime::Seconds();
        ON_SCOPE_EXIT { Slot.PrepareSeconds = FPlatformTime::Seconds() - PrepareStart; };
        FSCDerivedMesh& Data = *Slot.Data;
        if (Options.bBiomeKit) Data.bVoxelizePlant = false;
        const FString& Path = Slot.Path;
        TSet<int32> TranslucentSlots = Data.BlendedSlots;
        auto IsTranslucent = [](const FString& Family) {
            return Family.StartsWith(TEXT("Glass"), ESearchCase::IgnoreCase) || Family.Equals(TEXT("MeshDecal"), ESearchCase::IgnoreCase);
        };
        for (int32 Slot2 = 0; Slot2 < Data.MaterialFamilies.Num(); ++Slot2)
            if (IsTranslucent(Data.MaterialFamilies[Slot2])) TranslucentSlots.Add(Slot2);
        TArray<FString> Paths;
        Sidecars.MultiFind(Path, Paths);
        TSet<int32> ScreenSlots; // DisplayScreen submaterials in any sidecar of this mesh: the faces ui_bindings may light
        TSet<int32> DescribedSplit; // slots the material descriptions send to the non-Nanite split
        for (const auto& Sidecar : Paths)
        {
            const auto* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Sidecar; });
            if (!Set) continue;
            for (int32 MaterialSlot = 0; MaterialSlot < Data.MaterialNames.Num(); ++MaterialSlot)
                if (const FSCSubmaterial* Sub = FSCImportMaterials::Resolve(Set, Data.MaterialSourceNames, MaterialSlot))
                {
                    if (Sub->ShaderFamily == TEXT("DisplayScreen")) ScreenSlots.Add(MaterialSlot);
                    const bool bGlowTarget = Manifest.EngineGlow.Targets.ContainsByPredicate([&](const FSCEngineGlowTarget& T) {
                        return T.MaterialSidecar == Sidecar && T.SourceMaterialIndex == Sub->SourceIndex;
                    });
                    if (FSCMaterialBuilder::RequiresNonNanite(*Sub, bGlowTarget)) { TranslucentSlots.Add(MaterialSlot); DescribedSplit.Add(MaterialSlot); } // D6
                }
        }
        // A paint only swaps the materials: a slot that one of them draws translucent is split as well.
        Paths.Reset();
        PaintSidecars.MultiFind(Path, Paths);
        for (const auto& Sidecar : Paths)
            if (const auto* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Sidecar; }))
                for (int32 MaterialSlot = 0; MaterialSlot < Data.MaterialNames.Num(); ++MaterialSlot)
                    if (const FSCSubmaterial* Sub = FSCImportMaterials::Resolve(Set, Data.MaterialSourceNames, MaterialSlot);
                        Sub && PaintSplit[Sidecar][Sub - Set->Submaterials.GetData()])
                    {
                        TranslucentSlots.Add(MaterialSlot);
                        DescribedSplit.Add(MaterialSlot);
                    }
        // A screen's coverage is its description's (M_SC_Screen opaque, or _Translucent for authored partial opacity): a
        // GLB-only BLEND on a screen slot whose sidecar describes it opaque must not put an opaque screen in the split.
        for (int32 Screen : ScreenSlots)
            if (Data.BlendedSlots.Contains(Screen) && !DescribedSplit.Contains(Screen)) TranslucentSlots.Remove(Screen);
        Slot.TranslucentSlots = TranslucentSlots;
        Slot.SlotTriangles.SetNumZeroed(Data.MaterialNames.Num());
        for (auto T : Data.Description.Triangles().GetElementIDs())
        {
            const int32 Group = Data.Description.GetTrianglePolygonGroup(T).GetValue();
            if (Slot.SlotTriangles.IsValidIndex(Group)) ++Slot.SlotTriangles[Group];
        }
        // Binding is CPU-only. Static assets with no receiving channels, or only those of clips for other parts, retain the
        // U1/U2 path.
        TArray<TPair<FString, FString>> Parts;
        MeshParts.MultiFind(Path, Parts);
        for (int32 Index = 0; Index < ClipJson.Num(); ++Index)
        {
            auto& Clip = Vehicle->ClipCatalog->Clips[Index];
            if (!Parts.ContainsByPredicate([&](const auto& Part) { return Clip.IsFor(Part.Key, Part.Value); })) continue;
            FSCClipBinding Binding;
            FString Error;
            const bool bWasBoomerang = Clip.bBoomerang;
            const bool bBound = FSCAnimImporter::DeriveBinding(ClipJson[Index], Data, Path, Clip, Binding, Error);
            if (bWasBoomerang && !Clip.bBoomerang) Slot.NonBoomerangClips.Add(Index);
            if (!bBound)
            {
                Slot.PrepareWarnings.Emplace(Path, Error);
                continue;
            }
            if (!Binding.Tracks.IsEmpty()) Slot.Bindings.Add(Index, MoveTemp(Binding));
        }
        // A pedal can have a procedural input curve and no animation clip.
        const TSet<FName>* Controls = SeatControlJoints.Find(Path);
        const bool bSeatControls = Controls && Data.RigNodes.ContainsByPredicate([&](const FSCRigNode& Node) {
            return Controls->Contains(FName(*Node.SourceName));
        });
        // A procedural can attach to this rig's bones even when no animation drives them.
        Slot.bAnimated = bSeatControls || Slot.bFragmentEmitter || !Slot.Bindings.IsEmpty() || (Options.bRigSkinnedMeshes && !Data.SkinWeights.IsEmpty());
        TArray<FTriangleID> Soft;
        TMap<int32, TArray<FTriangleID>> Rigid;
        for (auto T : Data.Description.Triangles().GetElementIDs())
        {
            const auto V = Data.Description.GetTriangleVertices(T);
            const bool bSoft = Slot.bAnimated && Data.SkinWeights.Contains(V[0]);
            if (bSoft)
                Soft.Add(T);
            else
                Rigid.FindOrAdd(Slot.bAnimated ? Data.TriangleNodes.FindRef(T) : INDEX_NONE).Add(T);
            // WP-I1: which nodes draw each screen slot, per drawn mesh (the skeletal soft part, or the rigid parts), so a
            // binding's helper can claim its own face.
            const int32 Group = Data.Description.GetTrianglePolygonGroup(T).GetValue();
            if (ScreenSlots.Contains(Group))
                (bSoft ? Slot.SoftScreenOwners : Slot.ScreenOwners).FindOrAdd(Group).AddUnique(Data.TriangleNodes.FindRef(T, INDEX_NONE));
        }
        for (int32 Screen : ScreenSlots)
            if (FSCScreenFaceGeometry G; FSCScreenFaceGeometry::FromDescription(Data.Description, Screen,
                    [&](FTriangleID T) { return Data.TriangleNodes.FindRef(T, INDEX_NONE); },
                    [&](FTriangleID T) { return Slot.bAnimated && Data.SkinWeights.Contains(Data.Description.GetTriangleVertices(T)[0]); }, G))
                Slot.ScreenGeometry.Add(Screen, MoveTemp(G));
        Slot.SoftTriangles = Soft.Num();
        Slot.RigidGroups = Rigid.Num();
        if (Slot.bAnimated)
        {
            Slot.Soft = FSCMeshes::Select(Data, Soft);
            Slot.Soft.GltfToRig = Data.GltfToRig;
        }
        if (Options.bBuildCollision && Slot.Soft.bHasGeometry)
        {
            FString Error;
            if (!FSCSkeletalMeshImporter::DeriveCollision(Slot.Soft, Error)) Slot.PrepareWarnings.Emplace(Path, Error);
            Slot.CollisionSeconds += Slot.Soft.CollisionDeriveSeconds;
        }
        TArray<int32> Owners;
        Rigid.GetKeys(Owners);
        Owners.Sort();
        FString SplitKey, PlantKey;
        if (!MeshCacheNamespace.IsEmpty())
        {
            TArray<int32> SortedSlots = TranslucentSlots.Array();
            SortedSlots.Sort();
            for (int32 MaterialSlot : SortedSlots) SplitKey += FString::Printf(TEXT(",%d"), MaterialSlot);
#if SC_WITH_MESH_BUILDER
            if (Data.bPlant && Data.bEnableNanite) PlantKey = PlantMeshKey(Data);
#endif
        }
        for (int32 Owner : Owners)
        {
            FPart Part;
            Part.Owner = Owner;
            FString BaseKey;
            if (!MeshCacheNamespace.IsEmpty() && !Data.ContentHash.IsEmpty())
            {
                BaseKey = FSCProcessedCache::Key(Path,
                    FString::Printf(TEXT("%s|owner=%d|animated=%d|split=%s%s"), *Data.ContentHash, Owner, Slot.bAnimated, *SplitKey, *PlantKey));
                ProbeMeshCache(Part.OpaqueCache, BaseKey + (Options.bBuildCollision ? TEXT("|visual+collision") : TEXT("|visual")));
            }
            if (DeferCachedRigidPart(Part, Data, Rigid[Owner], TranslucentSlots, BaseKey))
            {
                ++Slot.DeferredRigidParts;
                Slot.Parts.Add(MoveTemp(Part));
                continue;
            }
            Part.Mesh = FSCMeshes::Select(Data, Rigid[Owner]);
            Part.Mesh.SocketNode = Owner;
            // Collision includes all triangles of this owner, including glass/decal split, as in U1.
            FString Error;
            if (Options.bBuildCollision && !Part.OpaqueCache.Pin && !FSCMeshes::DeriveCollision(Part.Mesh, Error))
            {
                Slot.PrepareWarnings.Emplace(Path, Error);
                continue;
            }
            if (Options.bBuildCollision && Part.OpaqueCache.Pin)
                Part.CollisionTriangles = MoveTemp(Rigid[Owner]);
            Slot.CollisionSeconds += Part.Mesh.CollisionDeriveSeconds;
            FSCMeshes::SplitTranslucent(Part.Mesh, TranslucentSlots, Part.Translucent);
            if (Part.Translucent.bHasGeometry && !BaseKey.IsEmpty() && Part.TranslucentCache.Key.IsEmpty())
                ProbeMeshCache(Part.TranslucentCache, BaseKey + TEXT("|translucent"));
#if WITH_EDITOR
            if (GeometryStreamingOf(Options) && !Options.bRebuildProcessed && ScreenSlots.IsEmpty())
            {
                auto PrepareCoarse = [&](FPart::FCacheVariant& Cache, const FSCDerivedMesh& Variant) {
                    if (Cache.Pin || !Variant.bHasGeometry ||
                        Variant.Description.Triangles().Num() > PerVehicleTriangleBudget - FineTrianglesDeferred) return;
                    auto Coarse = MakeUnique<FSCDerivedMesh>();
                    if (GeometryStreamingOf(Options)->Reduce(Variant, *Coarse, Cache.Deviation))
                        Cache.Coarse = MoveTemp(Coarse);
                };
                PrepareCoarse(Part.OpaqueCache, Part.Mesh);
                PrepareCoarse(Part.TranslucentCache, Part.Translucent);
            }
#endif
            Slot.Parts.Add(MoveTemp(Part));
        }
        // WP-P3: the game's colliders, one collision-only part per owner (the rig node they move with).
        if (Options.bBuildCollision && Data.bHasGamePhysics)
        {
            TArray<int32> PhysicsOwners;
            if (!Slot.bAnimated) PhysicsOwners.Add(INDEX_NONE);
            else
            {
                for (int32 Node : Data.PhysicsTriangleNodes) PhysicsOwners.AddUnique(Node);
                PhysicsOwners.Sort();
            }
            for (int32 Owner : PhysicsOwners)
            {
                FPart Part;
                Part.Owner = Owner;
                Part.bGamePhysics = true;
                Part.Mesh = FSCMeshes::SelectPhysics(Data, Owner);
                if (!Part.Mesh.bHasGeometry) continue;
                if (!MeshCacheNamespace.IsEmpty() && !Data.ContentHash.IsEmpty())
                    ProbeMeshCache(Part.OpaqueCache, FSCProcessedCache::Key(Path,
                        FString::Printf(TEXT("%s|physics=%d|animated=%d"), *Data.ContentHash, Owner, Slot.bAnimated)));
                FString Error;
                if (!Part.OpaqueCache.Pin && !FSCMeshes::DeriveCollision(Part.Mesh, Error))
                {
                    Slot.PrepareWarnings.Emplace(Path, Error);
                    Slot.bGamePhysicsFailed = true;
                    continue;
                }
                Slot.CollisionSeconds += Part.Mesh.CollisionDeriveSeconds;
                Slot.Parts.Add(MoveTemp(Part));
            }
        }
        Slot.GamePhysicsTriangles = Data.PhysicsTriangles.Num();
        if (const double* Depth = LadderMeshDepths.Find(Path))
            Slot.Rungs = LadderRungs(Data.Description, *Depth);
        WriteEntityRecord(Slot);
#if SC_WITH_MESH_BUILDER
        if (Options.bBiomeKit)
            for (FPart& Part : Slot.Parts)
                if (!Part.OpaqueCache.Pin && !Part.bGamePhysics && Part.Mesh.bHasGeometry && Part.Mesh.bEnableNanite)
                    BuildBiomeMesh(Part.OpaqueCache, Part.Mesh, Slot.Path);
#endif
    });
}

bool FSCImportJob::FState::PrepareMeshSlot(FMeshSlot& Slot, bool bBlocking)
{
    if (!Slot.bPrepareLaunched)
    {
        if (Slot.DeriveWaitStart <= 0.) Slot.DeriveWaitStart = FPlatformTime::Seconds();
        if (!bBlocking && !Slot.Derive.IsReady()) return false;
        const bool bOK = Slot.Derive.Get();
        Slot.Derive = TFuture<bool>();
        Slot.DeriveWaitSeconds = FPlatformTime::Seconds() - Slot.DeriveWaitStart;
        Timings.Derive += Slot.DeriveSeconds;
        Timings.DeriveWait += Slot.DeriveWaitSeconds;
        Timings.GlbReads += !Slot.bFromIndex;
        Timings.GlbRead += Slot.GlbReadSeconds;
        Timings.IndexedMeshes += Slot.bFromIndex;
        Timings.IndexRead += Slot.IndexSeconds;
        if (!bOK)
        {
            Warn(Slot.Path, Slot.DeriveError);
            Slot.Data.Reset();
            Slot.bBuildFailed = Slot.bPrepareLaunched = true;
            return true;
        }
        for (const auto& Warning : Slot.Data->Warnings)
            Warn(Slot.Path, Warning);
        if (!Slot.bFromIndex)
        {
            LaunchPrepare(Slot);
            return true;
        }
        Slot.bPrepareLaunched = true;
        for (int32 Clip : Slot.NonBoomerangClips) Vehicle->ClipCatalog->Clips[Clip].bBoomerang = false;
        for (const auto& W : Slot.PrepareWarnings) Warn(W.Key, W.Value);
    }
    return true;
}

bool FSCImportJob::FState::StepMesh(bool bBlocking)
{
    if (!Slots.IsValidIndex(Current))
    {
#if SC_WITH_MESH_BUILDER
        if (Options.bBiomeKit)
            UE_LOGF(LogSCImport, Display, "BIOME_NANITE_WORKERS peak=%d", PeakBiomeBuilders.load());
#endif
        Stage = ESCImportStage::Materials;
        return true;
    }
    LaunchDerives();
#if SC_WITH_MESH_BUILDER
    if (Options.bBiomeKit && !Options.bImportClips)
        for (int32 I = Current + 1; I < FMath::Min(Slots.Num(), Current + BiomeLookAhead); ++I)
            if (Slots[I].bDeriveLaunched) PrepareMeshSlot(Slots[I], false);
#endif
    FMeshSlot& Slot = Slots[Current];
    if (!PrepareMeshSlot(Slot, bBlocking)) return false;
    if (Slot.bBuildFailed && !Slot.bBuildBegun)
    {
        ++Current;
        return true;
    }
    if (!Slot.bBuildBegun && Slot.Prepare.IsValid())
    {
        if (!bBlocking && !Slot.Prepare.IsReady()) return false;
        Slot.Prepare.Wait();
        Slot.Prepare = TFuture<void>();
        const double PrepareWait = FPlatformTime::Seconds() - Slot.PrepareWaitStart;
        Timings.Prepare += Slot.PrepareSeconds;
        Timings.PrepareWait += PrepareWait;
        Timings.DeferredRigidParts += Slot.DeferredRigidParts;
        for (const auto& W : Slot.PrepareWarnings)
            Warn(W.Key, W.Value);
        Timings.Collision += Slot.CollisionSeconds;
        if (Options.bBuildCollision)
            UE_LOGF(LogSCImport, Display, "COLLISION_DERIVE mesh=%ls exact_s=%.6f derive_worker_s=%.4f derive_wait_s=%.4f prepare_worker_s=%.4f prepare_wait_s=%.4f deferred_rigid_parts=%d",
                *Slot.Path, Slot.CollisionSeconds, Slot.DeriveSeconds, Slot.DeriveWaitSeconds, Slot.PrepareSeconds, PrepareWait, Slot.DeferredRigidParts);
    }
    const double BuildStart = FPlatformTime::Seconds(); // game-thread build time only, not the wait for workers
    ON_SCOPE_EXIT { Timings.Build += FPlatformTime::Seconds() - BuildStart; };
    if (!Slot.bBuildBegun)
        BeginBuild(Slot); // package + rig: one step
    else if (!Slot.bBuildFailed && Slot.NextPart < Slot.Parts.Num() && !BuildNextVariant(Slot, bBlocking))
        return false;
    if (Slot.bBuildFailed || Slot.NextPart >= Slot.Parts.Num())
    {
        FinishBuild(Slot);
        ++Current;
    }
    return true;
}

#if SC_WITH_MESH_BUILDER
void FSCImportJob::FState::BuildBiomeMesh(FPart::FCacheVariant& Cached, FSCDerivedMesh& Variant, const FString& Label)
{
    const int32 Count = ++BiomeBuilders;
    ON_SCOPE_EXIT { --BiomeBuilders; };
    int32 Peak = PeakBiomeBuilders.load();
    while (Peak < Count && !PeakBiomeBuilders.compare_exchange_weak(Peak, Count)) {}
    auto Build = MakeUnique<FPart::FBiomeBuild>();
    Build->Data = FSCMeshes::BuildRuntimeNanite(Variant, Label, Build->Error, &BiomeCancel);
    if (Build->Data && !Cached.Key.IsEmpty() && !BiomeCancel.IsCancelled())
    {
        TArray<uint8> Blob;
        if (SCProcessedMeshCache::EncodeRuntime(*Build->Data, Variant, Blob) && !BiomeCancel.IsCancelled())
            ProcessedCacheOf(Options)->WriteBlob(Cached.Key, Blob, CacheBatch);
    }
    Cached.BiomeBuild = MoveTemp(Build);
}
#endif

void FSCImportJob::FState::BeginBuild(FMeshSlot& Slot)
{
    Slot.bBuildBegun = true;
    const FString& Path = Slot.Path;
    MeshSlotTriangles.Add(Path, MoveTemp(Slot.SlotTriangles));
    MeshScreenOwners.Add(Path, MoveTemp(Slot.ScreenOwners));
    MeshScreenGeometry.Add(Path, MoveTemp(Slot.ScreenGeometry));
    MeshSoftScreenOwners.Add(Path, MoveTemp(Slot.SoftScreenOwners));
    Slot.Package = CreatePackage(*AssetPackage(Session, Path));
    Slot.Package->SetFlags(RF_Transient);
    KeepAlive.Add(Slot.Package);
    if (!Slot.bAnimated) return;
    const double RigStart = FPlatformTime::Seconds();
    ON_SCOPE_EXIT { Timings.RigBuild += FPlatformTime::Seconds() - RigStart; };
    FString AssetError;
    USkeleton* Skeleton = nullptr;
    USkeletalMesh* RigMesh = FSCSkeletonBuilder::Build(*Slot.Data, Slot.Package, Skeleton);
    if (!FSCSkeletalMeshImporter::Build(Slot.Soft, RigMesh, AssetError))
    {
        Warn(Path, AssetError);
        Slot.bBuildFailed = true; // the asset is skipped, as before the split
        return;
    }
    Vehicle->SkeletalMeshes.Add(RigMesh);
    if (Options.bRetainRigSources) Vehicle->RigSources.Add(RigMesh, MakeShared<FSCDerivedMesh>(Slot.Soft));
    Vehicle->MeshSamples.Add(RigMesh, FSCLightAreas::Sample(Slot.Soft.Description));
    RigMeshes.Add(Path, RigMesh);
    for (auto& Pair : Slot.Bindings)
        FSCAnimImporter::AttachBinding(RigMesh, Vehicle, Vehicle->ClipCatalog->Clips[Pair.Key], MoveTemp(Pair.Value));
    UE_LOGF(LogSCImport, Display, "RIG path=%ls bones=%d soft_triangles=%d rigid_groups=%d", *Path,
           RigMesh->GetRefSkeleton().GetNum(), Slot.SoftTriangles, Slot.RigidGroups);
}

bool FSCImportJob::FState::RebuildIndexedVariant(FMeshSlot& Slot, FPart& Part, bool bTranslucent, FString& Error)
{
    if (!Slot.IndexFallback)
    {
        auto Data = MakeUnique<FSCDerivedMesh>();
        double ReadSeconds = 0;
        const bool bOK = DeriveMesh(Slot.Path, *Data, Error, ReadSeconds);
        ++Timings.GlbReads;
        Timings.GlbRead += ReadSeconds;
        if (!bOK) return false;
        Slot.IndexFallback = MoveTemp(Data);
    }
    const FSCDerivedMesh& Data = *Slot.IndexFallback;
    FSCDerivedMesh Solid, Blend;
    if (Part.bGamePhysics)
        Solid = FSCMeshes::SelectPhysics(Data, Part.Owner);
    else
    {
        TArray<FTriangleID> Triangles;
        for (FTriangleID Triangle : Data.Description.Triangles().GetElementIDs())
        {
            const FVertexID Vertex = Data.Description.GetTriangleVertices(Triangle)[0];
            if (!Slot.bAnimated || (!Data.SkinWeights.Contains(Vertex) && Data.TriangleNodes.FindRef(Triangle) == Part.Owner))
                Triangles.Add(Triangle);
        }
        Solid = FSCMeshes::Select(Data, Triangles);
        Solid.SocketNode = Part.Owner;
    }
    if (!bTranslucent && Options.bBuildCollision && !FSCMeshes::DeriveCollision(Solid, Error)) return false;
    if (!Part.bGamePhysics) FSCMeshes::SplitTranslucent(Solid, Slot.TranslucentSlots, Blend);
    FSCDerivedMesh& Target = bTranslucent ? Part.Translucent : Part.Mesh;
    Target = bTranslucent ? MoveTemp(Blend) : MoveTemp(Solid);
    return true;
}

bool FSCImportJob::FState::BuildNextVariant(FMeshSlot& Slot, bool bBlocking)
{
    const FString& Path = Slot.Path;
    FPart& Part = Slot.Parts[Slot.NextPart];
    const bool bTranslucent = Slot.bTranslucentNext;
    if (!bTranslucent) Slot.PartSuffix = Part.bGamePhysics ? FString::Printf(TEXT("_GameCollision%d"), Part.Owner)
                                         : Slot.Variants.IsEmpty() ? TEXT("") : FString::Printf(TEXT("_Node%d"), Part.Owner);
    const FString Suffix = Slot.PartSuffix + (bTranslucent ? TEXT("_Translucent") : TEXT(""));
    FSCDerivedMesh& Variant = bTranslucent ? Part.Translucent : Part.Mesh;
    auto& Cached = bTranslucent ? Part.TranslucentCache : Part.OpaqueCache;
    const bool bNeedsCollision = !bTranslucent && Options.bBuildCollision;
    FSCMeshBuildStats Stats;
    FString AssetError;
    bool bUsesCoarse = false;
    FString RuntimeInstallError;
    const double RestoreStart = Cached.Pin ? FPlatformTime::Seconds() : 0.;
    UStaticMesh* Mesh = Cached.Pin ? SCProcessedMeshCache::Load(*ProcessedCacheOf(Options), *Cached.Pin, Stats, &RuntimeInstallError) : nullptr;
    if (Cached.Pin) Timings.MeshRestore += FPlatformTime::Seconds() - RestoreStart;
    Cached.Pin.Reset();
    const bool bIndexReference = Slot.bFromIndex && Cached.bIndexReference;
#if SC_WITH_MESH_BUILDER
    if (BiomeRetry.IsValid())
    {
        if (!bBlocking && !BiomeRetry.IsCompleted()) return false;
        BiomeRetry.Wait();
        BiomeRetry = {};
    }
    if (const auto& BiomeBuild = Cached.BiomeBuild)
    {
        if (BiomeBuild->Data)
            Mesh = FSCMeshes::InstallRuntimeNanite(*BiomeBuild->Data, Slot.Package, Variant.MaterialNames.Num(),
                Variant, nullptr, Stats, BiomeBuild->Error);
        if (!Mesh)
        {
            Fail(Path + Suffix + TEXT(": ") + BiomeBuild->Error);
            return false;
        }
        ++Result.MeshBuilds;
        Cached.BiomeBuild.Reset();
    }
    else
#endif
    if (Mesh)
    {
        ++Result.CachedMeshes;
        const FStaticMeshRenderData* Render = Mesh->GetRenderData();
#if SC_WITH_MESH_BUILDER
        UE_LOGF(LogSCImport, Display, "RUNTIME_NANITE_CACHE entity=%ls path=%ls%ls triangles=%d pages=%u used_pages=%u",
            *Vehicle->Manifest.Root.EntityName, *Path, *Suffix, Stats.Triangles, Render->GetNaniteResources()->NumRootPages,
            SCRuntimeMesh::UsedPages());
#endif
        if (Render->HasValidNaniteData() && Render->GetNaniteResources()->HasStreamingData())
        {
            ++CachedNaniteStreamable;
            CachedNaniteDemandPaged += !Render->GetNaniteResources()->StreamablePages.IsBulkDataLoaded();
        }
    }
    else if (!bIndexReference || RebuildIndexedVariant(Slot, Part, bTranslucent, AssetError))
    {
        if (Part.bDeferredGeometry)
        {
            const auto& Triangles = Cached.SplitTriangles.IsEmpty() ? Part.CollisionTriangles : Cached.SplitTriangles;
            Variant = FSCMeshes::Select(*Slot.Data, Triangles);
            Variant.SocketNode = Part.Owner;
            Variant.bEnableNanite &= !Cached.bDisableNanite;
        }
        if (bNeedsCollision && Variant.CollisionBytes.IsEmpty())
        {
            // The package failed to load despite valid disk checksums. Re-create
            // collision from the same unsplit triangles used on a regular miss.
            if (Part.bGamePhysics || (Part.bDeferredGeometry && Cached.SplitTriangles.IsEmpty()))
                FSCMeshes::DeriveCollision(Variant, AssetError);
            else
            {
                FSCDerivedMesh Unsplit = FSCMeshes::Select(*Slot.Data, Part.CollisionTriangles);
                if (FSCMeshes::DeriveCollision(Unsplit, AssetError))
                {
                    Variant.CollisionBytes = MoveTemp(Unsplit.CollisionBytes);
                    Variant.CollisionVersions = MoveTemp(Unsplit.CollisionVersions);
                    Variant.CollisionDeriveSeconds = Unsplit.CollisionDeriveSeconds;
                }
            }
            Timings.Collision += Variant.CollisionDeriveSeconds;
        }
#if SC_WITH_MESH_BUILDER
        // The forest stays hidden until its exact render meshes are installed.
        if (Options.bBiomeKit && Variant.bHasGeometry && Variant.bEnableNanite && !Part.bGamePhysics)
        {
            BiomeRetry = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, &Cached, &Variant, Label = Path + Suffix] {
                BuildBiomeMesh(Cached, Variant, Label);
            }, UE::Tasks::ETaskPriority::BackgroundNormal);
            return bBlocking && BuildNextVariant(Slot, true);
        }
#endif
        Result.MeshBuilds += Variant.bHasGeometry;
        Result.CollisionBuilds += bNeedsCollision && Variant.bHasGeometry;
        const FName Name(*(SafeName(FPaths::GetBaseFilename(Path)) + Suffix));
        FName ExactName = Name;
        if (Cached.Coarse && Variant.Description.Triangles().Num() <= PerVehicleTriangleBudget - FineTrianglesDeferred &&
            GeometryStreamingOf(Options)->CanDefer(Variant))
        {
            Mesh = FSCMeshes::Instantiate(*Cached.Coarse, Slot.Package, Name,
                bNeedsCollision, UMaterial::GetDefaultMaterial(MD_Surface), Stats, AssetError, true);
            bUsesCoarse = Mesh != nullptr;
            if (bUsesCoarse)
                Mesh->SetExtendedBounds(Variant.Description.GetBounds());
            else
            {
                ExactName = MakeUniqueObjectName(Slot.Package, UStaticMesh::StaticClass(), Name);
                Stats = {};
                AssetError.Reset();
            }
        }
        Cached.Coarse.Reset();
        if (!Mesh)
            Mesh = FSCMeshes::Instantiate(Variant, Slot.Package, ExactName,
                bNeedsCollision, UMaterial::GetDefaultMaterial(MD_Surface), Stats, AssetError);
#if SC_WITH_MESH_BUILDER
        if (!RuntimeInstallError.IsEmpty())
            UE_LOGF(LogSCImport, Warning, "RUNTIME_NANITE_FALLBACK entity=%ls path=%ls%ls error=%ls",
                *Vehicle->Manifest.Root.EntityName, *Path, *Suffix, *RuntimeInstallError);
        bUsesCoarse = Mesh && Variant.bHasGeometry && Variant.bEnableNanite && !Part.bGamePhysics &&
            RuntimeInstallError.IsEmpty() && GeometryStreamingOf(Options);
        if (bUsesCoarse) Stats.NaniteReason = TEXT("proxy:runtime_nanite");
#else
        if (Mesh && !Cached.Key.IsEmpty())
        {
            if (!bUsesCoarse && GeometryStreamingOf(Options))
                GeometryStreamingOf(Options)->QueueWrite(Vehicle, Mesh, Variant, Stats, ProcessedCacheOf(Options), Cached.Key);
            else if (!bUsesCoarse)
                SCProcessedMeshCache::Store(*ProcessedCacheOf(Options), Cached.Key, *Mesh, Variant, Stats, CacheBatch);
        }
#endif
    }
    if (!Mesh)
    {
        Warn(Path + Suffix, AssetError);
        if (Part.bGamePhysics) Slot.bGamePhysicsFailed = true;
    }
    else
    {
        Vehicle->Meshes.Add(Mesh);
        Vehicle->SourcePaths.Add(Mesh, Path + Suffix);
        if (Part.bGamePhysics)
        {
            Slot.GamePhysicsVariants.Add(Slot.Variants.Num());
            GamePhysicsMaterialSlots.Add(Mesh, MoveTemp(Variant.PhysicsMaterialSlots));
        }
        else Vehicle->MeshSamples.Add(Mesh, (Part.bDeferredGeometry || bIndexReference) ?
            MoveTemp(Cached.LightSamples) : FSCLightAreas::Sample(Variant.Description));
        Slot.Variants.Add(Mesh);
        SocketNodes.FindOrAdd(Path).Add(Variant.SocketNode);
        Result.MeshStats.Add(Path + Suffix, Stats);
        if (bUsesCoarse)
        {
            if (Variant.bEnableNanite) OpaqueProxies.Add(Mesh);
            FineTrianglesDeferred += Variant.Description.Triangles().Num();
            GeometryStreamingOf(Options)->Defer(Vehicle, Mesh, MoveTemp(Variant), Path + Suffix, Cached.Deviation,
                bNeedsCollision, ProcessedCacheOf(Options), Cached.Key);
        }
        UE_LOGF(LogSCImport, Display,
               "MESH path=%ls%ls triangles=%d nanite=%ls clusters=%d fallback=%d cards=%d collision=%d build_s=%.4f", *Path, *Suffix,
               Stats.Triangles, *Stats.NaniteReason, Stats.Clusters, Stats.FallbackTriangles, Stats.Cards, Stats.bCollision,
               Stats.BuildSeconds);
    }
    // Advance: a part's translucent split (if any) follows the part itself; release built CPU geometry now.
    if (!bTranslucent && Part.Translucent.bHasGeometry)
    {
        Part.Mesh = FSCDerivedMesh();
        Slot.bTranslucentNext = true;
        return true;
    }
    Part = FPart();
    Slot.bTranslucentNext = false;
    ++Slot.NextPart;
    return true;
}

void FSCImportJob::FState::FinishBuild(FMeshSlot& Slot)
{
    const FString& Path = Slot.Path;
    KeepAlive.Remove(Slot.Package); // owned through its objects (meshes/rig referenced by the vehicle) from now on
    Slot.Parts.Empty();
    Slot.IndexFallback.Reset();
    Slot.Soft.Description = FMeshDescription();
    Slot.Soft.SkinWeights.Empty(); // retain collision bytes until component assembly
    if (Slot.bBuildFailed)
    {
        Slot.Data.Reset();
        return;
    }
    SocketNodes.FindOrAdd(Path);
    Result.ContentHashes.Add(Path, Slot.Data->ContentHash);
    Meshes.Add(Path, MoveTemp(Slot.Variants));
    if (Slot.Data->bHasGamePhysics)
    {
        GamePhysicsVariants.Add(Path, MoveTemp(Slot.GamePhysicsVariants));
        // A collider that could not be built must not open a hole: then the render mesh keeps blocking the pawn too.
        const bool bReplaces = FSCMeshes::GamePhysicsReplacesRender(*Slot.Data) && !Slot.bGamePhysicsFailed;
        if (bReplaces) GamePhysicsReplacesRender.Add(Path);
        else Warn(Path, TEXT("Game collision incomplete: render geometry keeps blocking movement"));
        UE_LOGF(LogSCImport, Display, "GAME_COLLISION path=%ls colliders=%d filtered=%d failed=%d triangles=%d parts=%d replaces_render=%d", *Path,
               Slot.Data->PhysicsShapes, Slot.Data->PhysicsFilteredShapes, Slot.Data->PhysicsFailedShapes + int32(Slot.bGamePhysicsFailed),
               Slot.GamePhysicsTriangles, GamePhysicsVariants[Path].Num(), bReplaces);
    }
    Slot.Data->PhysicsPositions.Empty();
    Slot.Data->PhysicsTriangles.Empty();
    Slot.Data->PhysicsTriangleNodes.Empty();
    Slot.Data->PhysicsTriangleMaterials.Empty();
    Slot.Data->PhysicsMaterialSlots.Empty();
    MeshTranslucentSlots.Add(Path, MoveTemp(Slot.TranslucentSlots));
    // Assembly needs helper matrices only. Release CPU geometry and serialized BVH now.
    if (Slot.Rungs.IsSet()) MeshRungs.Add(Path, *Slot.Rungs);
    Slot.Data->Description = FMeshDescription();
    Slot.Data->CollisionBytes.Empty();
    // TODO(WP-C1): bound source-description lifetime retained internally by UStaticMesh;
    // cache CPU derivations independently of transient render UObjects.
    Derived.Add(Path, MoveTemp(Slot.Data));
}

bool FSCImportJob::FState::StepMaterials(double Deadline) // 0: blocking
{
    if (Options.bImportMaterials)
    {
        if (MaterialPrep.IsValid() && MaterialWaitStart == 0.) MaterialWaitStart = FPlatformTime::Seconds();
        if (Deadline > 0 && MaterialPrep.IsValid() && !MaterialPrep.IsReady()) return false;
        if (MaterialPrep.IsValid())
        {
            MaterialPrep.Wait();
            Timings.MaterialWait = FPlatformTime::Seconds() - MaterialWaitStart;
        }
        MaterialPrep = TFuture<void>();
        const double InstantiateStart = FPlatformTime::Seconds();
        TArray<FString> MaterialWarnings;
        const bool bDone = Materials.Instantiate(Vehicle, MaterialWarnings, Deadline);
        for (const FString& W : MaterialWarnings)
            Warn(TEXT("material"), W);
        Timings.Materials += FPlatformTime::Seconds() - InstantiateStart;
        if (!bDone) return true;
        const auto& T = Materials.TextureStats;
        Timings.TextureDecode = T.DecodeSeconds;
        Timings.TextureCreate = T.CreateSeconds;
        Result.MaterialSeconds = FPlatformTime::Seconds() - MaterialStart;
        Result.TextureCount = T.Created;
        Result.MaterialCount = Materials.MaterialCount;
        UE_LOGF(LogSCImport, Display, "TEXTURES requested=%d created=%d failed=%d reduced=%d bytes=%lld decode_s=%.4f create_s=%.4f png_cache_hits=%d",
               T.Requested, T.Created, T.Failed, T.Reduced, T.Bytes, T.DecodeSeconds, T.CreateSeconds, T.Cached);
        UE_CLOGF(T.Failed > 0, LogSCImport, Warning, "TEXTURES_LEFT_OUT %d of %d; an ASSET_WARNING line above names each and says why",
                T.Failed, T.Requested);
        FString Masters;
        for (const auto& Pair : Materials.MasterCounts)
            Masters += FString::Printf(TEXT(" %s=%d"), FSCMaterialBuilder::MasterName(Pair.Key), Pair.Value);
        UE_LOGF(LogSCImport, Display,
               "MATERIALS sets=%d instances=%d engine_glow=%d describe_s=%.4f mid_s=%.4f overlapped_s=%.4f wait_s=%.4f masters:%ls",
               Materials.SetCount, Materials.MaterialCount, Materials.EngineGlowCount, Materials.DescribeSeconds, Materials.MaterialSeconds,
               Result.MaterialSeconds, Timings.MaterialWait, *Masters);
    }
    Stage = ESCImportStage::Assembling;
    return true;
}

// The actor's components, lights and links from what the stages before have built. In slices: at every pause the frame may
// end, with the actor half assembled in the world (ASCVehicle::BeginAssembly: not drawn and not ticking until the end). What
// a pause leaves in local pointers belongs to the actor.
FSCSlicedStep FSCImportJob::FState::Assemble()
{
    using FPause = FSCSlicedStep::FPause;
    double FinalizeSeconds = 0;
    Vehicle->ClipCatalog->RootMesh = RigMeshes.FindRef(Manifest.Root.MeshAsset);
    for (auto& Clip : Vehicle->ClipCatalog->Clips)
    {
        const double ClipStart = FPlatformTime::Seconds();
        if (Clip.Bindings.IsEmpty()) Warn(Clip.Source, TEXT("No receiver bones in exported geometry"));
        FSCAnimImporter::Finalize(Vehicle->ClipCatalog->RootMesh, Vehicle, Clip);
        FinalizeSeconds += FPlatformTime::Seconds() - ClipStart;
        co_await FPause();
    }
    UE_LOGF(LogSCImport, Display, "ANIMATIONS imported=%d indexed=%d", Vehicle->ClipCatalog->Clips.Num(), Manifest.Clips.Num());
    ASCVehicle* V = Vehicle;
    Materials.Rebind(V);
    TMap<FString, FEntity> Entities, EntitiesById;
    double AnchorSeconds = 0, BindSeconds = 0;
    V->bCollisionReady = Options.bBuildCollision;
    V->bCollisionBuilt = Options.bBuildCollision;
    auto NewAnchor = [&](const FString& Label, USceneComponent* Parent, const FMatrix& Relative) {
        const double AnchorStart = FPlatformTime::Seconds();
        ON_SCOPE_EXIT { AnchorSeconds += FPlatformTime::Seconds() - AnchorStart; };
        auto* C = NewObject<USceneComponent>(V, MakeUniqueObjectName(V, USceneComponent::StaticClass(), FName(*SafeName(Label))), RF_Transient);
        V->AddInstanceComponent(C);
        C->SetMobility(EComponentMobility::Movable);
        C->SetupAttachment(Parent);
        C->SetRelativeTransform(FTransform(Relative));
        C->RegisterComponent();
        return C;
    };
    // The frame an item attaches to on its parent entity: the entity's anchor, or the named helper/bone on it.
    auto ResolveHelper = [&](FEntity* E, const FString& EntityName, const FString& ParentName, const FString& NodeName, bool& bHelper) -> USceneComponent* {
        bHelper = false;
        if (NodeName.IsEmpty()) return E->Anchor;
        if (auto* Existing = E->Helpers.Find(NodeName))
        {
            bHelper = true;
            return *Existing;
        }
        if (E->Rig && E->Rig->DoesSocketExist(FName(*NodeName)))
        {
            auto* H = NewAnchor(NodeName, E->Rig, FMatrix::Identity);
            H->AttachToComponent(E->Rig, FAttachmentTransformRules::KeepRelativeTransform, FName(*NodeName));
            E->Helpers.Add(NodeName, H);
            bHelper = true;
            return H;
        }
        const FMatrix* Node = E->Mesh ? E->Mesh->Nodes.Find(NodeName) : nullptr;
        if (!Node && E->Mesh)
            for (const auto& Pair : E->Mesh->Nodes)
                if (Pair.Key.Equals(NodeName, ESearchCase::IgnoreCase))
                {
                    Node = &Pair.Value;
                    break;
                }
        if (!Node && E->Mesh)
        {
            // The exporter falls back to the entity's source root when a port has no node.
            Node = &E->Mesh->AttachmentRootMatrix;
            UE_LOGF(LogSCImport, Display, "ATTACHMENT_ROOT_FALLBACK entity=%ls helper=%ls (resolved local transform retained)",
                   *ParentName, *NodeName);
        }
        if (!Node)
        {
            Warn(EntityName, TEXT("Unresolved parent helper: ") + ParentName + TEXT("/") + NodeName);
            return nullptr;
        }
        auto* Helper = NewAnchor(NodeName, E->Anchor, FSCMeshes::Transform(*Node));
        E->Helpers.Add(NodeName, Helper);
        bHelper = true;
        return Helper;
    };
    TSet<FString> SeatHosts;
    for (const FSCSceneInstance& Item : Manifest.Children)
        if (Item.Seat.IsSet() && Item.Seat->AttachmentType == TEXT("Host") && !Item.PortPath.IsEmpty())
        {
            TArray<FString> OwnerPort = Item.PortPath;
            OwnerPort.Pop();
            SeatHosts.Add(SCCargoRecords::PortKey(OwnerPort));
        }
    auto FindParent = [&](const FSCSceneInstance& I, bool& bHelper) -> USceneComponent* {
        bHelper = false;
        if (I.ParentEntityName.IsEmpty() && I.ParentId.IsEmpty()) return V->GetRootComponent();
        FEntity* E = I.ParentId.IsEmpty() ? Entities.Find(I.ParentEntityName) : EntitiesById.Find(I.ParentId);
        if (!E || !E->Anchor)
        {
            Warn(I.EntityName, TEXT("Unresolved parent entity: ") + I.ParentEntityName);
            return nullptr;
        }
        return ResolveHelper(E, I.EntityName, I.ParentEntityName, I.ParentNodeName, bHelper);
    };
    int32 RenderInstances = 0;
    // Meshes are registered at the end: nothing stands in the way before, their lighting channels and dirt are set by then
    // (each of them set later makes the scene proxy again), and instancing destroys no body just made. Rooms, dirt and lifts
    // need their places at once, so the actor must not be moved before the job is done.
    TArray<UStaticMeshComponent*> DeferredRegistration;
    auto Defer = [&DeferredRegistration](UStaticMeshComponent* C) {
        C->UpdateComponentToWorld();
        C->UpdateBounds();
        DeferredRegistration.Add(C);
    };
    double RegisterSeconds = 0, LightSeconds = 0, RigSeconds = 0;
    // Host paint channel depends only on (sidecar, mesh asset); HostChannel parses submaterial JSON, so compute once.
    TMap<TPair<FString, FString>, FString> HostChannels;
    auto HostFor = [&](const FString& Sidecar, const FString& Asset, const FSCMaterialSet* Set, const FSCDerivedMesh& Mesh) -> const FString& {
        const TPair<FString, FString> Key(Sidecar, Asset);
        if (const FString* Found = HostChannels.Find(Key)) return *Found;
        return HostChannels.Add(Key, Materials.HostChannel(Set, Mesh.MaterialSourceNames, MeshSlotTriangles.FindRef(Asset)));
    };
    // A split mesh can bind the same slot on many components. Compute its paint material list once for each
    // (mesh, sidecar, palette, slot) and use it for both the soft rig and rigid companions.
    // Each paint's material and its source (sidecar, palette, submaterial, host channel: what a custom colour edit
    // describes again, ASCVehicle::SetPaintColors), and the source of the slot's own material.
    struct FPaintMaterials
    {
        TArray<TWeakObjectPtr<UMaterialInterface>> Materials;
        TArray<FSCPaintSource> Sources;
        FSCPaintSource Default;
    };
    using FPaintsBySlot = TMap<int32, FPaintMaterials>;
    // By mesh, material file, palette and what decides under a paint: whether the part follows the ship, and its own looks.
    TMap<TTuple<FString, FString, FString, FString>, FPaintsBySlot> PaintVariants;
    auto PaintKey = [](const FSCSceneInstance& I) {
        FString Key = I.bFollowsRootLook ? TEXT("ship") : TEXT("own");
        for (const FSCPaintLook& L : I.PaintLooks) Key += FString::Printf(TEXT("|%s>%s>%s"), *L.Tag, *L.MaterialSidecar, *L.PaletteId);
        return Key;
    };
    auto RecordPaint = [&](const FSCSceneInstance& I, UMeshComponent* C, int32 Slot, const FSCDerivedMesh& Mesh, FPaintsBySlot* Slots)
    {
        if (!Slots) return;
        const FPaintMaterials* Variants = Slots->Find(Slot);
        if (!Variants)
        {
            FPaintMaterials& ForSlot = Slots->Add(Slot);
            auto SourceOf = [&](const FString& Sidecar, const FString& Palette) {
                FSCPaintSource Source;
                if (const auto* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Sidecar; }))
                    if (const FSCSubmaterial* Sub = FSCImportMaterials::Resolve(Set, Mesh.MaterialSourceNames, Slot))
                        Source = {Sidecar, Palette, HostFor(Sidecar, I.MeshAsset, Set, Mesh), Sub->Index};
                return Source;
            };
            bool bAny = false;
            ForSlot.Materials.Reserve(Manifest.Paints.Num());
            FString Sidecar, Palette;
            for (int32 Paint = 0; Paint < Manifest.Paints.Num(); ++Paint)
            {
                UMaterialInterface* Material = nullptr;
                FSCPaintSource Source;
                if (Manifest.PaintTarget(I, Paint, Sidecar, Palette))
                {
                    Source = SourceOf(Sidecar, Palette);
                    if (Source.IsValid()) Material = Materials.Find(Sidecar, Palette, Source.Ordinal, I.MeshAsset, Source.HostChannel, Mesh.CutLeafSlots.Contains(Slot));
                }
                ForSlot.Materials.Add(Material);
                ForSlot.Sources.Add(Material ? Source : FSCPaintSource());
                bAny |= Material != nullptr;
            }
            if (!bAny)
            {
                ForSlot.Materials.Reset();
                ForSlot.Sources.Reset();
            }
            // The vehicle's own paint: its palette's colours can be customised even without other paints.
            if (!I.PaletteId.IsEmpty()) ForSlot.Default = SourceOf(I.MaterialSidecar, I.PaletteId);
            Variants = &ForSlot;
        }
        if (Variants->Materials.IsEmpty() && !Variants->Default.IsValid()) return;
        FSCPaintSlot& Entry = V->PaintSlots.AddDefaulted_GetRef();
        Entry.Component = C;
        Entry.Slot = Slot;
        Entry.Default = C->GetMaterial(Slot);
        Entry.Paints = Variants->Materials;
        Entry.Sources = Variants->Sources;
        Entry.DefaultSource = Variants->Default;
    };
    // WP-I1: each screen face (a slot drawn by a screen master with triangles in the drawn variant / LOD) shows the
    // image its own binding resolves to (FSCSceneInstance::ScreenSlotImage); every other screen face stays dark glass.
    int32 ScreenBoundInstances = 0, ScreenBoundSlots = 0, ScreenDarkSlots = 0, ScreenAmbiguousSlots = 0;
    TSet<FString> ScreenImagesBound;
    TSet<FString> ScreenStateImagesBound; // I1-3 state images bound to faces (beside the default images)
    TSet<FString> ScreenHoverImagesBound; // WP-I1-4 hover renders bound to faces
    // WP-P5 floor panel: blank faces of placements that send interaction links (a lift panel may draw its list there).
    TArray<FSCBlankScreenFace> BlankFaces;
    TArray<FSCButtonFace> ButtonFaces; // C2 fixes: faces of the game's panel UIs with clickable nodes (light panels)
    int32 PlacingInterior = INDEX_NONE; // the interior whose placements Place() is placing (INDEX_NONE: children, the root)
    auto StaticSlotTriangles = [](const UStaticMesh* Mesh, int32 Slot) {
        uint32 N = 0;
        if (const FStaticMeshRenderData* R = Mesh ? Mesh->GetRenderData() : nullptr; R && !R->LODResources.IsEmpty())
            for (const FStaticMeshSection& S : R->LODResources[0].Sections) N += S.MaterialIndex == Slot ? S.NumTriangles : 0;
        return N;
    };
    // The slots of a Nanite mesh that have triangles; the others hold no material, in the mesh as in its components. A mesh
    // has a slot for every submaterial of its material file, often far more than it draws, and for each slot with a material
    // the engine looks through all slots again, several times whenever a component is drawn anew (MaterialAudit).
    TMap<UStaticMesh*, TBitArray<>> DrawnSlots;
    auto DrawnBy = [&](UStaticMesh* Mesh) -> const TBitArray<>& {
        if (const TBitArray<>* Known = DrawnSlots.Find(Mesh)) return *Known;
        TArray<FStaticMaterial>& Slots = Mesh->GetStaticMaterials();
        TBitArray<> Drawn(false, Slots.Num());
        for (const FStaticMeshSection& S : Mesh->GetRenderData()->LODResources[0].Sections)
            if (S.NumTriangles && Drawn.IsValidIndex(S.MaterialIndex)) Drawn[S.MaterialIndex] = true;
        for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
            if (!Drawn[Slot]) Slots[Slot].MaterialInterface = nullptr;
        return DrawnSlots.Add(Mesh, MoveTemp(Drawn));
    };
    auto SkeletalSlotTriangles = [](USkeletalMesh* Mesh, int32 Slot) {
        uint32 N = 0;
        if (const FSkeletalMeshRenderData* R = Mesh ? Mesh->GetResourceForRendering() : nullptr; R && !R->LODRenderData.IsEmpty())
            for (const FSkelMeshRenderSection& S : R->LODRenderData[0].RenderSections) N += S.MaterialIndex == Slot ? S.NumTriangles : 0;
        return N;
    };
    auto Place = [&](const FSCSceneInstance& I, USceneComponent* Parent, bool bAtHelper, bool bRoot) -> FEntity {
        FEntity E;
        if (auto* Data = Derived.Find(I.MeshAsset)) E.Mesh = Data->Get();
        FSCThrusterBinding Thruster;
        const int32 GlowBegin = V->EngineGlowSlots.Num();
        FPaintsBySlot* Paints = Options.bEnvironment || (Manifest.Paints.IsEmpty() && I.PaletteId.IsEmpty()) || !E.Mesh ? nullptr
            : &PaintVariants.FindOrAdd(MakeTuple(I.MeshAsset, I.MaterialSidecar, I.PaletteId, PaintKey(I)));
        bool bScreenBound = false;
        ON_SCOPE_EXIT { ScreenBoundInstances += bScreenBound; };
        const TMap<int32, TArray<int32>>* ScreenOwners = MeshScreenOwners.Find(I.MeshAsset);
        const TMap<int32, TArray<int32>>* SoftScreenOwners = MeshSoftScreenOwners.Find(I.MeshAsset);
        TSet<FString> MeshNodes;
        // The screen instance for a slot, or null to keep Find's (a non-screen slot, or a dark face). Owner: the rig node
        // a rigid part variant belongs to (all its triangles do), INDEX_NONE for the whole mesh. Triangles: the slot's
        // triangles in the drawn variant / LOD (an unused slot binds and counts nothing).
        auto ScreenMaterial = [&](const FSCSubmaterial* Sub, int32 Slot, int32 Owner, uint32 Triangles, bool bSoft, UMeshComponent* Target) -> UMaterialInterface* {
            if (!Options.bImportMaterials || !Sub || !E.Mesh || !Triangles || !Materials.IsScreen(I.MaterialSidecar, I.PaletteId, Sub->Index))
                return nullptr;
            TArray<TArray<FString>> Chains; // per owning node: its name, then its ancestors' (lower case)
            const TMap<int32, TArray<int32>>* Map = bSoft ? SoftScreenOwners : ScreenOwners;
            if (const TArray<int32>* Owners = Map ? Map->Find(Slot) : nullptr)
                for (int32 Node : *Owners)
                {
                    if (Owner != INDEX_NONE && Node != Owner) continue;
                    TArray<FString>& Chain = Chains.AddDefaulted_GetRef();
                    for (int32 N = Node; E.Mesh->RigNodes.IsValidIndex(N); N = E.Mesh->RigNodes[N].Parent) Chain.Add(E.Mesh->RigNodes[N].SourceName.ToLower());
                }
            if (MeshNodes.IsEmpty())
                for (const FSCRigNode& Node : E.Mesh->RigNodes) MeshNodes.Add(Node.SourceName.ToLower());
            bool bAmbiguous = false;
            const FString Image = Chains.IsEmpty() ? FString() : I.ScreenSlotImage(MeshNodes, Chains, &bAmbiguous);
            ScreenAmbiguousSlots += bAmbiguous;
            UMaterialInterface* Screen = Image.IsEmpty() ? nullptr : Materials.FindScreen(I.MaterialSidecar, I.PaletteId, Sub->Index, Image);
            if (Screen) { ScreenImagesBound.Add(Image); ++ScreenBoundSlots; bScreenBound = true; }
            else
            {
                ++ScreenDarkSlots;
                FSCBlankScreenFace Blank;
                const TMap<int32, FSCScreenFaceGeometry>* MeshFaces = I.InteractionLinks.IsEmpty() ? nullptr : MeshScreenGeometry.Find(I.MeshAsset);
                const FSCScreenFaceGeometry* Captured = MeshFaces ? MeshFaces->Find(Slot) : nullptr;
                if (Captured && !(Blank.Geometry = Captured->Select(Owner, bSoft)).Positions.IsEmpty())
                {
                    Blank.Component = Target; Blank.Slot = Slot; Blank.Panel = E.Anchor;
                    Blank.MakeMaterial = [Mats = &Materials, Sidecar = I.MaterialSidecar, Palette = I.PaletteId, Ordinal = Sub->Index](UTexture* Image) -> UMaterialInterface* {
                        return Mats->CreateScreen(Sidecar, Palette, Ordinal, Image);
                    };
                    BlankFaces.Add(MoveTemp(Blank));
                }
            }
            // I1-3: the panel owner's other states, one instance each; the face swaps them (ASCVehicle::RefreshPanelScreens).
            // WP-I1-4: and its renders with the cursor on a button, swapped under the crosshair (ASCVehicle::SetPanelHover).
            if (const FSCUiBinding* Binding = Screen ? I.PanelBinding(Image) : nullptr;
                Binding && (!Binding->PanelStateImages().IsEmpty() || !Binding->PanelHoverImages().IsEmpty()))
            {
                FSCScreenFace& Face = V->ScreenFaces.AddDefaulted_GetRef();
                Face.Component = Target; Face.Slot = Slot; Face.Panel = E.Anchor; Face.Default = Screen; Face.Image = Image;
                for (const FSCUiStateImage& State : Binding->PanelStateImages())
                    if (UMaterialInterface* M = Materials.FindScreen(I.MaterialSidecar, I.PaletteId, Sub->Index, State.ImagePath))
                    {
                        Face.States.Add(State.Key(), M);
                        ScreenStateImagesBound.Add(State.ImagePath);
                    }
                for (const FSCUiHoverImage& Hover : Binding->PanelHoverImages())
                    if (UMaterialInterface* M = Materials.FindScreen(I.MaterialSidecar, I.PaletteId, Sub->Index, Hover.ImagePath))
                    {
                        Face.Hovers.Add(FSCUiHoverImage::FaceKey(Hover.Node, Hover.StateKey()), M);
                        ScreenHoverImagesBound.Add(Hover.ImagePath);
                    }
                // Its slot is swapped per component: never consolidated into a shared instance (FSCInstancing).
                Target->ComponentTags.AddUnique(FSCInstancing::KeepTag);
            }
            // C2 fixes: a render with clickable nodes (a light panel) is operated on its face (ASCVehicle::BuildButtonPanels),
            // whether or not the owner has other state renders.
            if (const FSCUiBinding* Binding = Screen ? I.PanelBinding(Image) : nullptr; Binding && !Binding->Buttons.IsEmpty())
            {
                const TMap<int32, FSCScreenFaceGeometry>* MeshFaces = Binding->Buttons.IsEmpty() ? nullptr : MeshScreenGeometry.Find(I.MeshAsset);
                if (const FSCScreenFaceGeometry* Captured = MeshFaces ? MeshFaces->Find(Slot) : nullptr; Captured && (!I.EntityId.IsEmpty() || !I.PortPath.IsEmpty()))
                {
                    FSCButtonFace Operable;
                    Operable.Geometry = Captured->Select(Owner, bSoft);
                    if (!Operable.Geometry.Positions.IsEmpty())
                    {
                        Operable.Component = Target; Operable.Slot = Slot; Operable.Panel = E.Anchor;
                        Operable.Interior = PlacingInterior != INDEX_NONE ? PlacingInterior : I.PromotedInterior; Operable.EntityId = I.EntityId.IsEmpty() ? SCCargoRecords::PortKey(I.PortPath) : I.EntityId; Operable.Links = I.Links; Operable.Sendables = I.SendableInteractions;
                        Operable.Buttons = Binding->Buttons; Operable.ImageSizePx = Binding->ImageSizePx;
                        Operable.bHideDoorLockControl = Binding->bHideDoorLockControl;
                        Operable.StateTypes = Binding->StateTypes; Operable.StateImages = Binding->PanelStateImages(); Operable.DefaultImage = Image;
                        Operable.HoverImages = Binding->PanelHoverImages();
                        Operable.MakeMaterial = [Mats = &Materials, Sidecar = I.MaterialSidecar, Palette = I.PaletteId, Ordinal = Sub->Index](UTexture* Img) -> UMaterialInterface* {
                            return Mats->CreateScreen(Sidecar, Palette, Ordinal, Img);
                        };
                        ButtonFaces.Add(MoveTemp(Operable));
                    }
                }
            }
            return Screen;
        };
        FMatrix Relative = FSCMeshes::InstanceTransform(I.LocalMatrix, E.Mesh ? E.Mesh->RootMatrix : FMatrix::Identity,
                                                              bAtHelper, FSCMeshes::InCryFrame(I.SourceTransformBasis, bAtHelper));
        // Helper frames in anchor space ("" = the item's source frame) for port alignment, now and at run time.
        auto AddHelpers = [&E](FSCInstanceHelpers& Helpers) {
            Helpers.Frames.Add(FString(), FTransform(FSCMeshes::Transform(E.Mesh ? E.Mesh->RootMatrix : FMatrix::Identity)));
            if (E.Mesh)
                for (const auto& Node : E.Mesh->Nodes)
                    if (!Node.Key.IsEmpty() && !Helpers.Frames.Contains(Node.Key)) Helpers.Frames.Add(Node.Key, FTransform(FSCMeshes::Transform(Node.Value)));
        };
        if (!I.Id.IsEmpty()) AddHelpers(V->InstanceHelpers.FindOrAdd(I.Id));
        if (I.bBonePort && bAtHelper && !I.Id.IsEmpty())
        {
            FTransform Port;
            if (V->PortRelative(I.Id, I.PortHelper, I.PortOffset, Port))
                Relative = Port.ToMatrixWithScale();
            else
                Warn(I.EntityName, TEXT("Port item offset helper not in the item: ") + I.PortHelper);
        }
        E.Anchor = NewAnchor(I.EntityName, Parent, bRoot ? FMatrix::Identity : Relative);
        if (!I.Id.IsEmpty()) V->InstanceAnchors.Add(I.Id, E.Anchor);
        else if (E.Mesh && (!I.ParentId.IsEmpty() || I.Seat.IsSet() || !I.SeatEntrances.IsEmpty() || !I.SeatActorIKs.IsEmpty() ||
            ((bRoot || !I.PortPath.IsEmpty()) && SeatHosts.Contains(SCCargoRecords::PortKey(I.PortPath)))))
            AddHelpers(V->AttachmentHelpers.FindOrAdd(E.Anchor));
        V->AddItemSpawn(I, E.Anchor);
        // WP-I1-4: a placed usable offers, at its points, the interactions that start a use (a bed: Sit, LieDown, Sleep).
        // A door's usable is its walk-through (a navigation link: StepThrough): the door's own interaction is what E does
        // there (FindInteraction), so a door is not registered as a usable.
        if (!I.UsableInteractions.IsEmpty() && E.Anchor && !I.Door.bValid)
        {
            FSCUsableTarget Usable;
            Usable.Interior = PlacingInterior != INDEX_NONE ? PlacingInterior : I.PromotedInterior; // a promoted placement: its container's
            Usable.EntityId = I.EntityId;
            Usable.Label = I.SocEntityName.IsEmpty() ? I.EntityName : I.SocEntityName;
            // The helper in the item's frame (as AddHelpers): the mesh keeps the helper nodes, named with or without '$'.
            const auto Helper = [&E](const FString& Name) {
                const FMatrix* Node = E.Mesh ? E.Mesh->Nodes.Find(Name) : nullptr;
                if (!Node && E.Mesh) Node = E.Mesh->Nodes.Find(Name.Replace(TEXT("$"), TEXT("")));
                return Node ? TOptional<FTransform>(FTransform(FSCMeshes::Transform(*Node))) : TOptional<FTransform>();
            };
            // WP-P6-4: its places. A helper's own +Y is where the body looks there (SightAxes).
            Usable.Slots = I.UsableSlots;
            for (FSCUsableSlot& Slot : Usable.Slots)
            {
                if (const TOptional<FTransform> Place = Helper(Slot.Helper))
                {
                    Slot.Anchor = USCPlayerBodyComponent::SightAxes() * *Place;
                    Slot.Anchor.RemoveScaling();
                    Slot.bLocated = true;
                }
                else Warn(I.EntityName, TEXT("Place of a usable not in the item: ") + Slot.Helper);
                for (const FSCInteractionPoint& Point : I.InteractionPoints)
                    for (const FSCPointInteraction& X : Point.Interactions)
                        if (X.Name == Slot.ExitInteraction && Slot.ExitLabel.IsEmpty()) Slot.ExitLabel = X.DisplayName;
            }
            for (const FSCInteractionPoint& Point : I.InteractionPoints)
            {
                // A point that offers the way out is for the one who is in it: a bed offers Sit and Sleep there to who lies.
                if (Point.Interactions.ContainsByPredicate([&](const FSCPointInteraction& X) {
                        return Usable.Slots.ContainsByPredicate([&](const FSCUsableSlot& Slot) { return Slot.ExitInteraction == X.Name; });
                    })) continue;
                FSCUsablePoint P;
                P.Index = Point.Index;
                P.Helper = Point.HelperName;
                P.RadiusCm = Point.Radius * 100.f;
                P.ViewAngleLimit = Point.ViewAngleLimit.Get(0.f);
                for (const FSCPointInteraction& X : Point.Interactions)
                    if (I.UsableInteractions.Contains(X.Name)) P.Options.Add(X);
                if (P.Options.IsEmpty()) continue;
                if (const TOptional<FTransform> Place = Helper(Point.HelperName))
                {
                    P.Local = Place->GetLocation();
                    P.bLocated = true;
                }
                Usable.Points.Add(MoveTemp(P));
            }
            if (!Usable.Points.IsEmpty()) V->UsableTargets.Add(E.Anchor, MoveTemp(Usable));
        }
        if (auto* RigMesh = RigMeshes.Find(I.MeshAsset))
        {
            E.Rig = NewObject<USCRigComponent>(V, NAME_None, RF_Transient);
            V->AddInstanceComponent(E.Rig);
            V->Rigs.Add(E.Rig);
            E.Rig->SetMobility(EComponentMobility::Movable);
            E.Rig->SetupAttachment(E.Anchor);
            E.Rig->SetSkeletalMesh(*RigMesh);
            E.Rig->MeshAsset = I.MeshAsset;
            E.Rig->OwnerEntity = I.EntityName;
            E.Rig->LoadoutPort = SCCargoRecords::PortKey(I.PortPath);
            if (!I.ScopeContext.IsEmpty()) E.Rig->ScopeContext = FName(*I.ScopeContext);
            // C2 fixes: the door data of the instance that carries the rig (its spawn state, fragment tags, port links).
            if (I.Door.bValid || !I.ItemPortLinks.IsEmpty()) V->DoorRecords.Add(E.Rig, {I.Door, I.ItemPortLinks});
            E.Rig->SetCollisionProfileName(TEXT("NoCollision"));
            if (Options.bBuildCollision)
                for (const FMeshSlot& Slot : Slots)
                    if (Slot.Path == I.MeshAsset && Slot.Soft.bHasGeometry && !E.Rig->InitializeCollision(Slot.Soft))
                    {
                        V->bCollisionReady = false;
                        Warn(I.EntityName, TEXT("Skeletal collision unavailable"));
                    }
            // WP-P3: with the game's colliders present, render geometry answers traces but never blocks the pawn.
            if (GamePhysicsReplacesRender.Contains(I.MeshAsset)) E.Rig->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
            E.Rig->SetVisibility(!I.bInvisible);
            E.Rig->SetHiddenInGame(I.bInvisible);
            const auto* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == I.MaterialSidecar; });
            const FString Host = HostFor(I.MaterialSidecar, I.MeshAsset, Set, *E.Mesh); // paint lookup can grow HostChannels
            for (int32 Slot = 0; Set && Slot < E.Mesh->MaterialNames.Num(); ++Slot)
                if (const auto* Sub = FSCImportMaterials::Resolve(Set, E.Mesh->MaterialSourceNames, Slot))
                    if (auto* Mat = Materials.Find(I.MaterialSidecar, I.PaletteId, Sub->Index, I.MeshAsset, Host, E.Mesh->CutLeafSlots.Contains(Slot)))
                    {
                        UMaterialInterface* Screen = ScreenMaterial(Sub, Slot, INDEX_NONE, SkeletalSlotTriangles(*RigMesh, Slot), true, E.Rig);
                        E.Rig->SetMaterial(Slot, Screen ? Screen : Mat);
                        if (!Screen && Materials.IsEngineGlow(Mat)) V->RecordEngineGlowSlot(E.Rig, Slot);
                        if (!Screen) RecordPaint(I, E.Rig, Slot, *E.Mesh, Paints); // a panel's image does not follow the paint
                    }
            const double RigStart = FPlatformTime::Seconds();
            E.Rig->SetSeatControlDefaults(I.SeatActorIKs, I.SeatJointControls);
            E.Rig->RegisterComponent();
            E.Rig->ResetPose();
            RigSeconds += FPlatformTime::Seconds() - RigStart;
        }
        // What the part adds to the vehicle's physics grid moves with it (with its joint, when it is a rig).
        if (E.Mesh && Options.bBuildCollision)
            for (const FSCDerivedMesh::FGridVolume& Volume : E.Mesh->GridVolumes)
            {
                const bool bJoint = E.Rig && E.Mesh->RigNodes.IsValidIndex(Volume.Node);
                const FMatrix ToJoint = bJoint ? FMatrix(FSCMeshes::Transform(E.Mesh->RigNodes[Volume.Node].World).Inverse()) : FMatrix::Identity;
                FSCGridVolume& Added = V->GridVolumes.AddDefaulted_GetRef();
                Added.Part = bJoint ? static_cast<USceneComponent*>(E.Rig) : E.Anchor;
                if (bJoint) Added.Joint = FSCSkeletonBuilder::BoneName(*E.Mesh, Volume.Node);
                for (const FVector& P : Volume.Triangles) Added.Bounds += Added.Triangles.Add_GetRef(FVector(ToJoint.TransformPosition(P)));
            }
        // An asset can carry game colliders without render triangles (collider-only geometry): still assembled.
        if (const auto* Variants = Meshes.Find(I.MeshAsset);
            Variants && E.Mesh && (E.Mesh->bHasGeometry || !GamePhysicsVariants.FindRef(I.MeshAsset).IsEmpty()))
        {
            const FSCMaterialSet* Set =
                Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == I.MaterialSidecar; });
            ++Result.InstanceCount;
            for (int32 Variant = 0; Variant < Variants->Num(); ++Variant)
            {
                auto* C = NewObject<UStaticMeshComponent>(V, MakeUniqueObjectName(V, UStaticMeshComponent::StaticClass(), TEXT("Mesh")), RF_Transient);
                V->AddInstanceComponent(C);
                C->SetMobility(EComponentMobility::Movable);
                C->SetupAttachment(E.Anchor);
                C->SetStaticMesh((*Variants)[Variant]);
                // Plants of an imported place stand still: indoors there is no wind, and what moves draws its shadows anew in
                // every frame. The generated valley makes its own components.
                C->SetEvaluateWorldPositionOffset(false);
                const int32 Node = SocketNodes[I.MeshAsset][Variant];
                if (E.Rig && E.Mesh->RigNodes.IsValidIndex(Node))
                {
                    C->SetupAttachment(E.Rig, FSCSkeletonBuilder::BoneName(*E.Mesh, Node));
                    C->SetRelativeTransform(FTransform(FSCMeshes::Transform(E.Mesh->RigNodes[Node].World).Inverse()));
                }
                C->ComponentTags.Add(FName(*I.MeshAsset));
                if (Options.bBiomeKit) C->ComponentTags.Add(FName(*I.MaterialSidecar));
                const bool bCollides = Options.bBuildCollision && (*Variants)[Variant]->GetPartial<FStaticMeshEngineData>().GetBodySetup() &&
                                       (*Variants)[Variant]->GetPartial<FStaticMeshEngineData>().GetBodySetup()->bCreatedPhysicsMeshes;
                C->SetCollisionProfileName(bCollides ? TEXT("BlockAll") : TEXT("NoCollision"));
                if (const TSet<int32>* GameColliders = GamePhysicsVariants.Find(I.MeshAsset))
                {
                    if (GameColliders->Contains(Variant)) // the game's colliders: invisible, block movement only
                    {
                        C->SetCollisionResponseToAllChannels(ECR_Ignore);
                        C->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
                        C->SetVisibility(false);
                        C->SetHiddenInGame(true);
                        C->CastShadow = false;
                        C->bAffectDistanceFieldLighting = false;
                        C->bAffectDynamicIndirectLighting = false;
                        C->bVisibleInRayTracing = false;
                        C->ComponentTags.Add(TEXT("SCGameCollision"));
                        if (const auto* Slots = GamePhysicsMaterialSlots.Find((*Variants)[Variant]))
                            for (int32 Slot = 0; Slot < Slots->Num(); ++Slot)
                            {
                                const FSCPhysicsMaterialSlot& Source = (*Slots)[Slot];
                                const FName Surface = Set && Source.SourceSlot >= 0 ? Set->CollisionSurface(Source.SourceSlot) : Source.AttachmentSurface;
                                if (auto* Material = Materials.SurfaceOnly(Surface))
                                    C->SetMaterial(Slot, Material);
                            }
                        if (bRoot) // the vehicle's own colliders: not blocking inside its physics grid
                        {
                            C->ComponentTags.Add(TEXT("SCHullCollision"));
                            V->HullColliders.Add(C);
                        }
                        Defer(C);
                        continue;
                    }
                    if (GamePhysicsReplacesRender.Contains(I.MeshAsset))
                        C->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore); // render: traces only
                }
                C->SetVisibility(!I.bInvisible);
                C->SetHiddenInGame(I.bInvisible);
                UStaticMesh* Mesh = (*Variants)[Variant];
                const TSet<int32>& Translucent = MeshTranslucentSlots.FindRef(I.MeshAsset);
                // Cooked cache packages strip the editor settings even when their Nanite resources are valid.
                const bool bNanite = Mesh->HasValidNaniteData() || OpaqueProxies.Contains(Mesh);
                if (!bNanite && Algo::AnyOf(Translucent, [&](int32 Slot) { return StaticSlotTriangles(Mesh, Slot) > 0; }))
                {
                    // Glass/decal/screen split: lit by Lumen but not part of its scene (no cards, no DF).
                    C->bAffectDistanceFieldLighting = false;
                    C->bAffectDynamicIndirectLighting = false;
                    C->CastShadow = false;
                }
                const double BindStart = FPlatformTime::Seconds();
                ON_SCOPE_EXIT { BindSeconds += FPlatformTime::Seconds() - BindStart; };
                const FString Host = HostFor(I.MaterialSidecar, I.MeshAsset, Set, *E.Mesh); // paint lookup can grow HostChannels
                TArray<int32> GlowSlots;
                // Not for a stand-in: its slots are those of the detailed mesh that takes its place.
                const TBitArray<>* Drawn = Mesh->HasValidNaniteData() && !OpaqueProxies.Contains(Mesh) ? &DrawnBy(Mesh) : nullptr;
                for (int32 Slot = 0; Set && Slot < E.Mesh->MaterialNames.Num(); ++Slot)
                {
                    const FSCSubmaterial* Sub = FSCImportMaterials::Resolve(Set, E.Mesh->MaterialSourceNames, Slot);
                    // The exact BVH includes sections removed from this variant's render mesh.
                    if ((Drawn && Drawn->IsValidIndex(Slot) && !(*Drawn)[Slot]) || (bNanite && Translucent.Contains(Slot)))
                    {
                        if (Sub && bCollides)
                            if (auto* Material = Materials.SurfaceOnly(Sub->FootSurface)) C->SetMaterial(Slot, Material);
                        continue;
                    }
                    UMaterialInterface* Material = Sub ? Materials.Find(I.MaterialSidecar, I.PaletteId, Sub->Index, I.MeshAsset, Host, E.Mesh->CutLeafSlots.Contains(Slot)) : nullptr;
                    if (Material && Options.bBiomeKit && E.Mesh->RigidLeafSlots.Contains(Slot))
                        if (auto* Master = FSCMaterialBuilder::LoadMaster(TEXT("/SCBridge/Materials/M_SC_Vegetation_Patch.M_SC_Vegetation_Patch")))
                        {
                            auto* Leaves = UMaterialInstanceDynamic::Create(Master, V);
                            Leaves->CopyMaterialUniformParameters(Material);
                            Material = Leaves;
                        }
                    UMaterialInterface* Screen = Material ? ScreenMaterial(Sub, Slot, Node, StaticSlotTriangles(Mesh, Slot), false, C) : nullptr;
                    if (Screen) Material = Screen;
                    // A split (decal/glass/glow) section without its instance is hidden, never drawn opaque.
                    if (!Material && !bNanite && Translucent.Contains(Slot)) Material = Materials.Invisible();
                    if (!Material && Sub && bCollides) Material = Materials.SurfaceOnly(Sub->FootSurface);
                    if (Material) C->SetMaterial(Slot, Material);
                    // A panel's image does not follow the paint.
                    if (Material && Material != Materials.Invisible() && !Screen) RecordPaint(I, C, Slot, *E.Mesh, Paints);
                    if (Material && !Screen && Materials.IsEngineGlow(Material))
                    {
                        GlowSlots.Add(Slot);
                        V->RecordEngineGlowSlot(C, Slot);
                    }
                }
                const double RegisterStart = FPlatformTime::Seconds();
                Defer(C);
                RegisterSeconds += FPlatformTime::Seconds() - RegisterStart;
                ++RenderInstances;
                for (int32 Slot : GlowSlots) // engine-glow diagnostics: binding, visibility, bounds
                    UE_LOGF(LogSCImport, Display,
                           "ENGINE_GLOW_BOUND entity=%ls component=%ls slot=%d nanite=%d visible=%d bounds_cm=%ls material=%ls",
                           *I.EntityName, *C->GetName(), Slot, bNanite, C->IsVisible(), *C->Bounds.BoxExtent.ToString(),
                           *C->GetMaterial(Slot)->GetName());
            }
        }
        for (const FSCThrusterEffect& Source : I.ThrusterEffects)
        {
            USceneComponent* Anchor = Source.bParent ? Parent : E.Anchor;
            auto BindEmitter = [&](USceneComponent* Mount, FName Socket, const FTransform& Offset) {
                if (!Mount) return;
                FSCThrusterEmitter& Emitter = Thruster.Emitters.AddDefaulted_GetRef();
                Emitter.Source = Source;
                Emitter.Source.Offset = Offset;
                Emitter.Mount = Mount;
                Emitter.Socket = Socket;
            };
            if (Source.Bone.IsEmpty())
            {
                BindEmitter(Anchor, NAME_None, Source.Offset);
                continue;
            }
            const int32 Before = Thruster.Emitters.Num();
            USceneComponent* Rig = Source.bParent ? Parent : E.Rig;
            TSet<FName> Animated;
            const FName Exact(*Source.Bone);
            if (Rig && Rig->DoesSocketExist(Exact))
            {
                BindEmitter(Rig, Exact, Source.Offset);
                Animated.Add(Exact);
            }
            else if (USkinnedMeshComponent* MeshRig = Cast<USkinnedMeshComponent>(Rig))
            {
                TArray<FName> Bones;
                MeshRig->GetBoneNames(Bones);
                for (FName Bone : Bones)
                    if (Bone.ToString().MatchesWildcard(Source.Bone, ESearchCase::IgnoreCase))
                    {
                        BindEmitter(Rig, Bone, Source.Offset);
                        Animated.Add(Bone);
                    }
            }
            if (E.Mesh && !Source.bParent)
                for (const auto& Node : E.Mesh->Nodes)
                    if (Node.Key.MatchesWildcard(Source.Bone, ESearchCase::IgnoreCase) && !Animated.Contains(FName(*Node.Key)))
                        BindEmitter(Anchor, NAME_None, Source.Offset * FTransform(FSCMeshes::Transform(Node.Value)));
            if (Thruster.Emitters.Num() == Before)
                Warn(I.EntityName, TEXT("Thruster attachment not found: ") + Source.Bone);
        }
        if (!Thruster.Emitters.IsEmpty())
        {
            Thruster.Rig = E.Rig;
            Thruster.NozzleAnimation = I.NozzleAnimation;
            Thruster.Glow = I.ThrusterGlow;
            Thruster.bHasGlow = I.bHasThrusterGlow;
            Thruster.bManeuvering = I.ItemType.Equals(TEXT("ManneuverThruster"), ESearchCase::IgnoreCase);
            const int32 ThrusterIndex = V->Thrusters.Add(MoveTemp(Thruster));
            for (int32 Index = GlowBegin; Index < V->EngineGlowSlots.Num(); ++Index)
                V->EngineGlowSlots[Index].Thruster = ThrusterIndex;
        }
        const double LightStart = FPlatformTime::Seconds();
        SCFogVolumeImporter::Build(I.FogVolumeJson, *V, *E.Anchor, false, Result.Warnings);
        FSCLightImporter::Build(
            *Source, I, V, E.Anchor,
            [&](const FString& Name) -> USceneComponent* {
                if (E.Rig && E.Rig->DoesSocketExist(FName(*Name)))
                {
                    auto* H = NewAnchor(Name + TEXT("_LightAnchor"), E.Rig, FMatrix::Identity);
                    H->AttachToComponent(E.Rig, FAttachmentTransformRules::KeepRelativeTransform, FName(*Name));
                    return H;
                }
                // Unanimated assets still expose their static helper frames to attached lights.
                if (E.Mesh)
                    for (const auto& Node : E.Mesh->Nodes)
                        if (Node.Key.Equals(Name, ESearchCase::IgnoreCase))
                            return NewAnchor(Name + TEXT("_LightAnchor"), E.Anchor, FSCMeshes::Transform(Node.Value));
                return nullptr;
            },
            Result.Warnings, false, Options.bEnvironment);
        LightSeconds += FPlatformTime::Seconds() - LightStart;
        return E;
    };
    int32 EffectOnlySkipped = 0;
    TMap<FString, bool> EffectOnlySets; // by sidecar: the answer reads the JSON of all its submaterials
    auto ReadEffectOnly = [&](const FSCSceneInstance& I) {
        const FSCMaterialSet* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == I.MaterialSidecar; });
        if (!Set || Set->Submaterials.IsEmpty()) return false;
        for (const FSCSubmaterial& Sub : Set->Submaterials)
        {
            TSharedPtr<FJsonObject> O;
            FString Shader;
            if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Sub.Json), O) || !O || !O->TryGetStringField(TEXT("shader"), Shader) ||
                !Shader.StartsWith(TEXT("VFX_")))
                return false;
        }
        return true;
    };
    auto EffectOnly = [&](const FSCSceneInstance& I) {
        const bool* Known = EffectOnlySets.Find(I.MaterialSidecar);
        return Known ? *Known : EffectOnlySets.Add(I.MaterialSidecar, ReadEffectOnly(I));
    };
    auto CanPlace = [&](const FSCSceneInstance& I) {
        if (!I.ImportWarning.IsEmpty() || (!I.MeshAsset.IsEmpty() && !Meshes.Contains(I.MeshAsset)))
        {
            Warn(I.EntityName, TEXT("Instance skipped: ") + (I.ImportWarning.IsEmpty() ? I.MeshAsset : I.ImportWarning));
            return false;
        }
        if (Options.bHideEffectOnlyPlacements && !I.MaterialSidecar.IsEmpty() && EffectOnly(I)) { ++EffectOnlySkipped; return false; }
        return true;
    };
    V->PhysicsGridTriangles = Manifest.PhysicsGrid; // the root entity sits at the actor origin
    V->PhysicsGridShapeEnds = Manifest.PhysicsGridShapeEnds;
    V->PhysicsGridBounds.Init();
    for (const FVector& P : Manifest.PhysicsGrid) V->PhysicsGridBounds += P; // FBox(TArray) reads [0]: not for an empty grid
    TMap<FString, FEntity> EntitiesByPort; // WP-K1: loadout items by port path (siblings share entity names)
    int32 PanelsWithoutReachField = 0;     // door panels of an export before cache format 40 (no interaction_distance)
    FEntity RootEntity; // the root entity as placed (WP-A1 door audio: a door imported on its own)
    if (CanPlace(Manifest.Root))
    {
        RootEntity = Place(Manifest.Root, V->GetRootComponent(), false, true);
        V->RootItemAnchor = RootEntity.Anchor;
        Entities.Add(Manifest.Root.EntityName, RootEntity);
    }
    TArray<FEntity> ChildEntities; // by child index: every instance, repeated loadout items included (WP-A1 door audio)
    ChildEntities.SetNum(Manifest.Children.Num());
    for (int32 ChildIndex = 0; ChildIndex < Manifest.Children.Num(); ++ChildIndex)
    {
        co_await FPause();
        const FSCSceneInstance& I = Manifest.Children[ChildIndex];
        bool bHelper;
        auto* Parent = FindParent(I, bHelper);
        if (!Parent || !CanPlace(I))
        {
            Entities.Add(I.EntityName, FEntity());
            if (!I.Id.IsEmpty()) EntitiesById.Add(I.Id, FEntity());
            continue;
        }
        // Export order is depth-first; latest matching entity disambiguates repeated loadout instances.
        FEntity Placed = Place(I, Parent, bHelper, false);
        ChildEntities[ChildIndex] = Placed;
        if (!I.Id.IsEmpty()) EntitiesById.Add(I.Id, Placed);
        Entities.Add(I.EntityName, Placed);
        if (!I.PortPath.IsEmpty())
        {
            EntitiesByPort.Add(SCCargoRecords::PortKey(I.PortPath), Placed);
            V->PortAnchors.Add(SCCargoRecords::PortKey(I.PortPath), Placed.Anchor);
            if (Placed.Rig) V->PortRigs.Add(SCCargoRecords::PortKey(I.PortPath), Placed.Rig); // item_port_links deliver here
        }
        // A panel in a door's loadout operates that door (the rear ramp's pads, the front hatch's): its face follows the door.
        if (Placed.Anchor && I.UiBindings.ContainsByPredicate([](const FSCUiBinding& B) { return B.IsOperatingPanel(); }))
            for (USceneComponent* C = Placed.Anchor->GetAttachParent(); C; C = C->GetAttachParent())
                if (auto* Rig = Cast<USCRigComponent>(C))
                {
                    if (V->DoorRecords.Contains(Rig) && V->DoorRecords[Rig].Door.bValid)
                    {
                        V->DoorControls.Add(Placed.Anchor, Rig);
                        for (const FSCUiBinding& B : I.UiBindings)
                            if (B.IsOperatingPanel() && !B.bPropagated) // the panel's own screen, not one it carries for another entity
                            {
                                V->SetPanelReach(Placed.Anchor, B.InteractionDistance);
                                V->RememberDoorPanelLabel(Rig, B);
                                PanelsWithoutReachField += !B.bInteractionDistanceExported;
                            }
                    }
                    break;
                }
    }
    co_await FPause();
    // WP-K1: one anchor per inventory container in the container entity's frame, axes X = SC y, Y = SC x, Z = SC z
    // (the frame placed items use: SC (x, y, z) m -> (y, x, z) cm). A loadout grid hangs on its parent item's helper
    // (following that item's rig); an interior grid on its container (below).
    V->InventoryAnchors.SetNum(Manifest.InventoryContainers.Num());
    V->InventoryOwnerRigs.SetNum(Manifest.InventoryContainers.Num());
    const FMatrix CryToGltf = FSCMeshes::CryToGltf();
    auto ContainerFrame = [&](const FMatrix& Local, bool bHelper) {
        return bHelper ? FSCMeshes::Transform(CryToGltf.Inverse() * Local) : FSCMeshes::InstanceTransform(Local, FMatrix::Identity, false, true);
    };
    for (int32 C = 0; C < Manifest.InventoryContainers.Num(); ++C)
    {
        const FSCInventoryContainerRecord& R = Manifest.InventoryContainers[C];
        if (R.InteriorIndex != INDEX_NONE) continue;
        FEntity* Owner = R.ParentPortPath.IsEmpty() ? Entities.Find(Manifest.Root.EntityName) : EntitiesByPort.Find(SCCargoRecords::PortKey(R.ParentPortPath));
        bool bHelper = false;
        USceneComponent* Parent = Owner && Owner->Anchor ? ResolveHelper(Owner, R.EntityName, SCCargoRecords::PortKey(R.ParentPortPath), R.ParentNodeName, bHelper) : nullptr;
        if (!Parent)
        {
            Warn(R.EntityName, TEXT("Inventory container without its parent item: ") + SCCargoRecords::PortKey(R.ParentPortPath));
            continue;
        }
        V->InventoryAnchors[C] = NewAnchor(TEXT("Inventory_") + R.EntityName, Parent, ContainerFrame(R.LocalMatrix, bHelper));
        V->InventoryOwnerRigs[C] = Owner->Rig;
    }
    // WP-A1: the package's audio (audio.json, its media and impulse responses), placed per interior below.
    const double AudioLoadStart = FPlatformTime::Seconds();
    FString AudioError;
    TSharedPtr<FSCAudioScene> Audio = FSCAudioScene::Load(*Source, Manifest.ScenePath, AudioError);
    if (Audio) Audio->Vehicle = V;
    else UE_LOGF(LogSCImport, Display, "AUDIO_NONE %ls: %ls", *Manifest.ScenePath, *AudioError);
    Timings.Sound += FPlatformTime::Seconds() - AudioLoadStart;
    // WP-A1 door effects: a door sound's helper that is a mesh node of the entity (bones resolve on its rig at play) becomes
    // a frame of the audio entity, saved with it.
    auto ResolveDoorHelpers = [&](const FEntity& Placed, const FSCAudioClass& Class, FSCAudioEntity& Entity, FSCSavedAudioEntity& Saved) {
        for (const FSCAudioDoorSound& Sound : Class.DoorSounds)
            for (const FString& Name : {Sound.Helper, Sound.Helper.StartsWith(TEXT("$")) ? Sound.Helper.Mid(1) : FString()})
            {
                if (Name.IsEmpty() || Entity.Helpers.Contains(Name) || !Placed.Mesh || !Placed.Anchor ||
                    (Placed.Rig && Placed.Rig->DoesSocketExist(FName(*Name)))) continue;
                const FMatrix* Node = nullptr;
                for (const auto& Pair : Placed.Mesh->Nodes)
                    if (Pair.Key.Equals(Name, ESearchCase::IgnoreCase)) Node = &Pair.Value;
                if (!Node) continue;
                USceneComponent* Frame = NewAnchor(Name, Placed.Anchor, FSCMeshes::Transform(*Node));
                Entity.Helpers.Add(Name, Frame);
                Saved.Helpers.Add(Name, Frame);
            }
    };
    // Loadout doors (a ship's exterior doors: children, not interior placements): their class by entity name, keyed as the
    // audio system finds a door's entity by its rig ("-1/<owner>#<rig>").
    // A promoted interior placement (a hangar door) is its container's entity: its audio identity is its class by GUID
    // under its interior and entity id (below), not a class matched by its child's name.
    TSet<int32> PromotedChildren;
    for (const FSCInterior& Interior : Manifest.Interiors)
        for (const FSCSceneInstance& P : Interior.Placements)
            if (P.PromotedChild != INDEX_NONE) PromotedChildren.Add(P.PromotedChild);
    if (Audio)
    {
        const double AudioStart = FPlatformTime::Seconds();
        for (int32 ChildIndex = -1; ChildIndex < Manifest.Children.Num(); ++ChildIndex) // -1: the root entity
        {
            const FSCSceneInstance& I = ChildIndex < 0 ? Manifest.Root : Manifest.Children[ChildIndex];
            const FEntity* Placed = ChildIndex < 0 ? &RootEntity : &ChildEntities[ChildIndex];
            if (!Placed->Rig || PromotedChildren.Contains(ChildIndex)) continue;
            const FString Qualified = TEXT("EntityClassDefinition.") + I.EntityName;
            for (const auto& [Guid, Class] : Audio->Manifest.Classes)
            {
                if (Class.DoorEvents.IsEmpty() || (Class.Name != I.EntityName && Class.Name != Qualified)) continue;
                const FString Key = FString::Printf(TEXT("%d/%s#%s"), INDEX_NONE, *Placed->Rig->OwnerEntity, *Placed->Rig->GetName()).ToLower();
                if (Audio->Entities.Contains(Key)) break;
                FSCAudioEntity& Entity = Audio->Entities.Add(Key, {Guid, Placed->Anchor, Placed->Rig, INDEX_NONE});
                FSCSavedAudioEntity& Saved = V->AudioEntities.Add_GetRef({Key, Guid, Placed->Anchor, Placed->Rig, INDEX_NONE});
                ResolveDoorHelpers(*Placed, Class, Entity, Saved);
                break;
            }
        }
        Timings.Sound += FPlatformTime::Seconds() - AudioStart;
    }
    // Hangar waypoints (environments): the records the rule chooses, anchored per interior below, in the rule's order.
    const TArray<FSCWaypointCandidate> WaypointCandidates = Options.bEnvironment ? SCHangarWaypoints::Select(Manifest) : TArray<FSCWaypointCandidate>();
    TArray<FSCWaypointSource> WaypointSources;
    WaypointSources.SetNum(WaypointCandidates.Num());
    // UE reads U from decal Z, V from Y and projects along X. Cry uses +X, -Y and -Z respectively.
    // In the converted UE basis (Cry Y, X, Z), this rotation also preserves the texture's handedness.
    const FMatrix ProjectorAxes(FPlane(0, 0, -1, 0), FPlane(-1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
    int32 ProjectorOrder = 0, ProjectorCount = 0, ProjectorPassCount = 0;
    // Rigs by interior (SourceIndex) and entity id, for the loading platforms: their managers name doors of other interiors.
    const bool bLoadingPlatforms = Manifest.Interiors.ContainsByPredicate([](const FSCInterior& I) { return !I.LoadingPlatforms.IsEmpty(); });
    TMap<TPair<int32, FString>, USCRigComponent*> PlacedRigs;
    TArray<UDecalComponent*> GlossProjectors;
    for (int32 InteriorIndex = 0; InteriorIndex < Manifest.Interiors.Num(); ++InteriorIndex)
    {
        co_await FPause();
        const FSCInterior& Interior = Manifest.Interiors[InteriorIndex];
        bool bHelper;
        auto* Parent = FindParent(Interior.Container, bHelper);
        if (!Parent) continue;
        const FMatrix W = FSCMeshes::CryToGltf();
        auto* Container = NewAnchor(
            Interior.Container.EntityName, Parent,
            FSCMeshes::Transform(bHelper ? Interior.Container.LocalMatrix : W.Inverse() * Interior.Container.LocalMatrix * W));
        V->InteriorAnchors.Add(Container);
        V->InteriorHelperFrames.Add(bHelper);
        V->InteriorSceneIndex.Add(InteriorIndex);
        for (const FSCProjectedDecal& Projector : Interior.Projectors)
        {
            const int32 SortOrder = ++ProjectorOrder; // WOR-1078 compatibility rule: source order and instance opacity 1.
            const auto Passes = Materials.Projector(Projector.MaterialSidecar);
            if (Passes.IsEmpty()) continue;
            co_await FPause();
            const FTransform Relative(ProjectorAxes * ContainerFrame(Projector.LocalMatrix, bHelper));
            const double HalfExtentCm = Projector.HalfExtentM * 100.0;
            bool bPlaced = false;
            for (UMaterialInterface* Material : Passes)
            {
                if (!Material) continue;
                auto* Decal = NewObject<UDecalComponent>(V, NAME_None, RF_Transient);
                V->AddInstanceComponent(Decal);
                Decal->SetMobility(EComponentMobility::Movable);
                Decal->SetupAttachment(Container);
                Decal->SetRelativeTransform(Relative);
                Decal->DecalSize = FVector(HalfExtentCm);
                Decal->SortOrder = SortOrder;
                Decal->SetDecalMaterial(Material);
                Decal->RegisterComponent();
                float Unused;
                if (Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("ReceiverMetallic")), Unused))
                    GlossProjectors.Add(Decal);
                ++ProjectorPassCount;
                bPlaced = true;
            }
            ProjectorCount += bPlaced;
        }
        const int32 LightsBefore = V->LightStates.Num();
        SCFogVolumeImporter::Build(Interior.Container.FogVolumeJson, *V, *Container, bHelper, Result.Warnings);
        FSCLightImporter::Build(
            *Source, Interior.Container, V, Container, [](const FString&) -> USceneComponent* { return nullptr; }, Result.Warnings,
            bHelper, Options.bEnvironment);
        for (int32 L = LightsBefore; L < V->LightStates.Num(); ++L) V->LightStates[L].Interior = InteriorIndex; // group ids are per container
        PlacingInterior = InteriorIndex; // the interior Place() runs for (button panels keep it)
        ON_SCOPE_EXIT { PlacingInterior = INDEX_NONE; };
        co_await FPause();
        const int32 AreasBefore = V->LightAreas.Num();
        FSCLightAreas::Register(V, Container, Interior.RoomVolumeJson, bHelper, Result.Warnings);
        TMap<FString, FEntity> ById; // entity ids are unique within one container
        TMap<int32, FEntity> ByPlacement;
        const int32 FirstDeferred = DeferredRegistration.Num();
        for (int32 PlacementIndex = 0; PlacementIndex < Interior.Placements.Num(); ++PlacementIndex)
        {
            co_await FPause();
            auto AddLadder = [&](const FSCSceneInstance& P, USceneComponent* Geometry, const FString& MeshPath)
            {
                if (!P.Ladder.IsSet()) return;
                USceneComponent* Ladder = NewAnchor(TEXT("LadderFrame"), Container, ContainerFrame(P.LocalMatrix, bHelper));
                Ladder->AttachToComponent(Geometry, FAttachmentTransformRules::KeepWorldTransform);
                FSCLadderAnchor& Entry = V->LadderAnchors.Add_GetRef({Ladder, P.EntityId, P.Ladder.GetValue(), Geometry, {}});
                if (const auto* Rungs = MeshRungs.Find(MeshPath); Rungs && Rungs->Pitch > 0.f)
                {
                    const FTransform MeshToLadder = Geometry->GetComponentTransform().GetRelativeTransform(Ladder->GetComponentTransform());
                    const FVector Rise = MeshToLadder.TransformVector(FVector::UpVector * Rungs->Pitch);
                    if (Rise.Z > 0 && FVector2D(Rise.X, Rise.Y).IsNearlyZero())
                    {
                        Entry.Rungs.Pitch = float(Rise.Z);
                        const double Top = MeshToLadder.TransformPosition(FVector::UpVector * Rungs->TopOffset).Z;
                        Entry.Rungs.TopOffset = float(Top - FMath::GridSnap(Top, Rise.Z));
                    }
                }
            };
            if (const auto& P = Interior.Placements[PlacementIndex]; P.PromotedChild != INDEX_NONE)
            {
                // WP-A1: a promoted placement (a hangar door) is its child, placed above: the container's entity by id.
                if (!ChildEntities.IsValidIndex(P.PromotedChild) || !ChildEntities[P.PromotedChild].Anchor) continue;
                if (!P.EntityId.IsEmpty()) ById.Add(P.EntityId, ChildEntities[P.PromotedChild]);
                ByPlacement.Add(PlacementIndex, ChildEntities[P.PromotedChild]);
                AddLadder(P, ChildEntities[P.PromotedChild].Anchor, Manifest.Children[P.PromotedChild].MeshAsset);
            }
            else if (CanPlace(P))
            {
                FEntity Placed = Place(P, Container, bHelper, false);
                if (!P.EntityId.IsEmpty()) ById.Add(P.EntityId, Placed);
                ByPlacement.Add(PlacementIndex, Placed);
                if (Placed.Anchor) AddLadder(P, Placed.Anchor, P.MeshAsset);
            }
        }
        for (const FSCSceneInstance& P : Interior.Placements)
        {
            if (!P.Ladder.IsSet() || P.Parent.ParentEntityId.IsEmpty()) continue;
            FEntity* Rider = ById.Find(P.EntityId);
            FEntity* Carrier = ById.Find(P.Parent.ParentEntityId);
            if (!Rider || !Rider->Anchor || !Carrier || Rider == Carrier) continue;
            bool bAtHelper = false;
            USceneComponent* Frame = ResolveHelper(Carrier, P.EntityId, P.Parent.ParentEntityId, P.Parent.AttachmentTarget, bAtHelper);
            if (Frame && Frame != Rider->Anchor && !Frame->IsAttachedTo(Rider->Anchor))
                Rider->Anchor->AttachToComponent(Frame, FAttachmentTransformRules::KeepWorldTransform);
        }
        co_await FPause();
        // Waypoints of this interior: a transit gateway at its entity frame (an anchor of its own: the entity has no
        // geometry), a panel at its placement's anchor.
        for (int32 WaypointIndex = 0; WaypointIndex < WaypointCandidates.Num(); ++WaypointIndex)
        {
            const FSCWaypointCandidate& Candidate = WaypointCandidates[WaypointIndex];
            if (Candidate.Interior != InteriorIndex) continue;
            WaypointSources[WaypointIndex].Source = Candidate.Source;
            WaypointSources[WaypointIndex].Label = Candidate.Label;
            if (Candidate.Source == ESCWaypointSource::TransitGateway && Interior.Entities.IsValidIndex(Candidate.Index))
                WaypointSources[WaypointIndex].Anchor = NewAnchor(TEXT("Waypoint_") + Interior.Entities[Candidate.Index].EntityName, Container,
                                                      ContainerFrame(Interior.Entities[Candidate.Index].LocalMatrix, bHelper));
            else if (const FEntity* Placed = ByPlacement.Find(Candidate.Index); Placed && Candidate.Source == ESCWaypointSource::Panel)
            {
                WaypointSources[WaypointIndex].Anchor = Placed->Anchor;
                if (Placed->Anchor && Interior.Placements.IsValidIndex(Candidate.Index))
                    for (const FSCUiBinding& Binding : Interior.Placements[Candidate.Index].UiBindings)
                        if (ASCVehicle::IsGarageKiosk(Binding))
                        {
                            V->GarageKiosks.Add(Placed->Anchor, Binding.InteractionDistance * 100.f);
                            break;
                        }
            }
        }
        if (Audio)
        {
            const double AudioStart = FPlatformTime::Seconds();
            ON_SCOPE_EXIT { Timings.Sound += FPlatformTime::Seconds() - AudioStart; };
            Audio->AddInterior(InteriorIndex, Container, bHelper, Interior.AudioSpotJson, Interior.AudioAreaJson, Result.Warnings);
            for (const auto& P : Interior.Placements)
                if (const FEntity* Placed = ById.Find(P.EntityId); Placed && Audio->Manifest.Classes.Contains(P.EntityClassGuid))
                {
                    const FString Key = FString::Printf(TEXT("%d/%s"), InteriorIndex, *P.EntityId.ToLower());
                    FSCAudioEntity& Entity = Audio->Entities.Add(Key, {P.EntityClassGuid, Placed->Anchor, Placed->Rig, InteriorIndex});
                    FSCSavedAudioEntity& Saved = V->AudioEntities.Add_GetRef({Key, P.EntityClassGuid, Placed->Anchor, Placed->Rig, InteriorIndex}); // saved with a prepared level
                    ResolveDoorHelpers(*Placed, Audio->Manifest.Classes[P.EntityClassGuid], Entity, Saved);
                }
        }
        // Door panels (pads): EntityLinks name the door, or the door's own loadout attached the panel. A lift carriage links
        // its gate (a door) but operates it itself: an entity that is a lift is not a pad (WP-P5).
        const TSet<FString> Carriages = SCVehicleLifts::CarriageIds(Interior);
        for (const auto& P : Interior.Placements)
        {
            // (A promoted animated placement, a hangar door or elevator, is not a pad: its links name what it drives.)
            const FEntity* Panel = ById.Find(P.EntityId);
            if (!Panel || !Panel->Anchor || Carriages.Contains(P.EntityId) || P.PromotedChild != INDEX_NONE) continue;
            TArray<FString> Targets = P.Links;
            if (!P.LoadoutOwnerEntityId.IsEmpty()) Targets.Add(P.LoadoutOwnerEntityId);
            auto IsDoor = [&](USCRigComponent* Rig) { const FSCDoorRecord* R = V->DoorRecords.Find(Rig); return R && R->Door.bValid; };
            for (const FString& Target : Targets)
                if (const FEntity* Door = ById.Find(Target); Door && Door->Rig && Door->Anchor != Panel->Anchor && IsDoor(Door->Rig))
                {
                    V->DoorControls.Add(Panel->Anchor, Door->Rig);
                    for (const FSCUiBinding& B : P.UiBindings)
                        if (B.IsOperatingPanel() && !B.bPropagated)
                        {
                            V->SetPanelReach(Panel->Anchor, B.InteractionDistance);
                            V->RememberDoorPanelLabel(Door->Rig, B);
                            PanelsWithoutReachField += !B.bInteractionDistanceExported;
                        }
                    break;
                }
        }
        // WP-P5: the interior's interaction links and lifts (carriage and riders re-parented under a moving anchor).
        {
            TMap<FString, FSCLiftBuildPart> Parts;
            for (const auto& [Id, Placed] : ById) Parts.Add(Id, {Placed.Anchor, Placed.Rig});
            SCVehicleLifts::BuildInteriorLifts(V, InteriorIndex, Interior, Container, bHelper, Parts);
        }
        if (bLoadingPlatforms)
            for (const auto& [Id, Placed] : ById)
                if (Placed.Rig) PlacedRigs.Add({Interior.SourceIndex, Id}, Placed.Rig);
        // C2 fixes: the interior's light groups (what each receives; its lights carry its id).
        for (const FSCInteriorEntity& Entity : Interior.Entities)
            if (Entity.Kind == TEXT("light_group"))
                V->LightGroups.Add({InteriorIndex, Entity.EntityId, Entity.EntityName, Entity.Links, Entity.LightGroupInteractions, FString()});
        // WP-K1: the interior's inventory containers in its placement frame; the owner rig is the first linked entity's.
        for (int32 C = 0; C < Manifest.InventoryContainers.Num(); ++C)
        {
            const FSCInventoryContainerRecord& R = Manifest.InventoryContainers[C];
            if (R.InteriorIndex != InteriorIndex) continue;
            V->InventoryAnchors[C] = NewAnchor(TEXT("Inventory_") + R.EntityClass, Container, ContainerFrame(R.LocalMatrix, bHelper));
            for (const FString& Link : R.Links)
                if (const FEntity* Linked = ById.Find(Link); Linked && Linked->Rig)
                {
                    V->InventoryOwnerRigs[C] = Linked->Rig;
                    break;
                }
        }
        // Proximity sensors: an anchor in the placement frame; the box maps into it like mesh vertices do (CryEngine
        // local -> glTF -> UE: (y, x, z) x 100), half-extents about the offset.
        for (const FSCProximitySensor& Sensor : Interior.ProximitySensors)
        {
            FSCDoorSensor Door;
            for (const FString& Target : Sensor.Links)
                if (const FEntity* Linked = ById.Find(Target); Linked && Linked->Rig) Door.Doors.Add(Linked->Rig);
            if (Door.Doors.IsEmpty()) continue;
            Door.Anchor = NewAnchor(Sensor.EntityClass, Container,
                                    FSCMeshes::InstanceTransform(Sensor.LocalMatrix, FMatrix::Identity, bHelper,
                                                                       FSCMeshes::InCryFrame(TEXT("cryengine_z_up"), bHelper)));
            const FVector Centre = FVector(Sensor.Offset.Y, Sensor.Offset.X, Sensor.Offset.Z) * 100.0;
            const FVector Half = FVector(Sensor.Extent.Y, Sensor.Extent.X, Sensor.Extent.Z).GetAbs() * 100.0;
            Door.Box = FBox(Centre - Half, Centre + Half);
            Door.ExitDelay = Sensor.ExitDelay;
            V->DoorSensors.Add(MoveTemp(Door));
        }
        for (int32 Index = FirstDeferred; Index < DeferredRegistration.Num(); ++Index)
        {
            UStaticMeshComponent* Component = DeferredRegistration[Index];
            Component->UpdateComponentToWorld();
            Component->UpdateBounds();
        }
        // The container's largest room stands on its floor. A container without a room volume is no place to stand (a
        // ship's exterior lighting set: the bounds of what it collides with are a point inside the hull); the vehicle's
        // seats, accesses, doors and hull are its spawns.
        FVector RoomFloor;
        if (V->LightAreas.Num() > AreasBefore && V->LightAreas.Last().LargestRoomFloor(RoomFloor))
            V->AddSpawnPoint(TEXT("Interior"), Interior.Container.EntityName, FTransform(RoomFloor));
    }
    // WP-P5-3: the loading platforms, whose doors and lights are in other interiors than their managers.
    for (const FSCInterior& Interior : Manifest.Interiors)
        for (const FSCLoadingPlatformRecord& R : Interior.LoadingPlatforms)
        {
            auto Rig = [&](const FSCLoadingPlatformRecord::FTarget& T) { return T.IsSet() ? PlacedRigs.FindRef({T.Interior, T.EntityId}) : nullptr; };
            FSCLoadingPlatform P;
            P.EntityId = R.EntityId;
            P.Platform = Rig(R.Platform);
            P.LoadingGate = Rig(R.LoadingGate);
            P.FrontGate = Rig(R.FrontGate);
            P.LightGroup = V->LightGroups.IndexOfByPredicate([&](const FSCLightGroup& G) {
                return R.LightGroup.IsSet() && G.EntityId == R.LightGroup.EntityId && Manifest.Interiors.IsValidIndex(G.Interior) &&
                       Manifest.Interiors[G.Interior].SourceIndex == R.LightGroup.Interior;
            });
            P.IdleClosedLight = R.IdleClosedLight;
            P.InTransitLight = R.InTransitLight;
            P.IdleOpenLight = R.IdleOpenLight;
            // With a door missing the order would run through an open shaft or a closed gate: its doors stay single doors.
            const bool bWhole = P.Platform && !P.LoadingGate == !R.LoadingGate.IsSet() && !P.FrontGate == !R.FrontGate.IsSet() &&
                                !R.Unresolved.ContainsByPredicate([](const FString& U) { return !U.StartsWith(TEXT("light_group")); });
            UE_LOGF(LogSCImport, Display, "LOADING_PLATFORM manager=%ls class=%ls platform=%ls loading_gate=%ls front_gate=%ls light_group=%d in_transit=%ls whole=%d",
                   *R.EntityId, *R.EntityClass, P.Platform ? *P.Platform->OwnerEntity : TEXT("-"), P.LoadingGate ? *P.LoadingGate->OwnerEntity : TEXT("-"),
                   P.FrontGate ? *P.FrontGate->OwnerEntity : TEXT("-"), P.LightGroup, *P.InTransitLight, bWhole);
            if (bWhole) V->LoadingPlatforms.Add(MoveTemp(P));
            else Warn(Manifest.ScenePath, FString::Printf(TEXT("loading platform %s: a door of it is missing; its doors move one by one"), *R.EntityId));
        }
    // Inventory waypoints stand on the container's floor centre: the container entity sits at the centre of its lattice
    // floor, grid_pos_offset adds to it (USCCargoGridComponent::LatticeToWorld).
    for (int32 WaypointIndex = 0; WaypointIndex < WaypointCandidates.Num(); ++WaypointIndex)
        if (const FSCWaypointCandidate& Candidate = WaypointCandidates[WaypointIndex];
            Candidate.Source == ESCWaypointSource::Inventory && V->InventoryAnchors.IsValidIndex(Candidate.Index) && V->InventoryAnchors[Candidate.Index])
        {
            WaypointSources[WaypointIndex].Source = Candidate.Source;
            WaypointSources[WaypointIndex].Label = Candidate.Label;
            WaypointSources[WaypointIndex].Anchor = V->InventoryAnchors[Candidate.Index].Get();
            WaypointSources[WaypointIndex].Local = FSCCargoLattice::FromSC(Manifest.InventoryContainers[Candidate.Index].Container.GridPosOffset) * 100.0;
        }
    for (FSCWaypointSource& WaypointSource : WaypointSources)
        if (WaypointSource.Anchor.IsValid()) V->WaypointSources.Add(MoveTemp(WaypointSource));
    if (Options.bEnvironment)
        UE_LOGF(LogSCImport, Display, "HANGAR_WAYPOINT_SOURCES chosen=%d anchored=%d", WaypointCandidates.Num(), V->WaypointSources.Num());
    UE_LOGF(LogSCImport, Display, "DOOR_LINKS panels=%d sensors=%d panel_reach=%d max_reach_cm=%.0f", V->DoorControls.Num(), V->DoorSensors.Num(),
           V->PanelReach.Num(), V->MaxPanelReach);
    UE_LOGF(LogSCImport, Display,
           "SCREEN_BIND instances=%d images=%d panel_images=%d skipped_mfd=%d slots_bound=%d slots_dark=%d ambiguous=%d unclassified=%d",
           ScreenBoundInstances, ScreenImagesBound.Num(), Materials.PanelImages.Num(), Materials.SkippedVehicleScreens, ScreenBoundSlots,
           ScreenDarkSlots, ScreenAmbiguousSlots, Materials.UnclassifiedBindings);
    // I1-3: faces whose image follows their panel's state, and the state images they hold; then the faces' initial state.
    const int32 InitialSwaps = V->RefreshPanelScreens();
    UE_LOGF(LogSCImport, Display, "SCREEN_STATES faces=%d state_images=%d hover_images=%d initial_swaps=%d usables=%d", V->ScreenFaces.Num(),
           ScreenStateImagesBound.Num(), ScreenHoverImagesBound.Num(), InitialSwaps, V->UsableTargets.Num());
    // WP-P5 floor panel: lift panels draw their stops on a blank face (appended to ScreenFaces after the counts above).
    if (ProjectorOrder > 0)
        UE_LOGF(LogSCImport, Display, "PROJECTED_DECALS records=%d drawn=%d passes=%d", ProjectorOrder, ProjectorCount, ProjectorPassCount);
    V->BuildFloorPanels(BlankFaces, [&](const FString& Path) { return Materials.Texture(Path); });
    V->BuildButtonPanels(ButtonFaces, [&](const FString& Path) { return Materials.Texture(Path); });
    if (PanelsWithoutReachField)
        Warn(Manifest.ScenePath, FString::Printf(TEXT("%d door-panel UI bindings carry no interaction_distance (an export before cache format 40): ")
            TEXT("those panels are operated from 3 m only (the C2's exterior pads are out of reach); re-export with the current exporter"),
            PanelsWithoutReachField));
    if (Materials.UnclassifiedBindings)
        Warn(Manifest.ScenePath, FString::Printf(TEXT("%d UI bindings carry no screen role (an export before source_item_type, or an unresolved ")
            TEXT("owner): their screens stay dark; re-export with the current exporter (cache format 30) to show door and lift panel images"),
            Materials.UnclassifiedBindings));
    Result.ScreenBoundInstances = ScreenBoundInstances; Result.ScreenBoundSlots = ScreenBoundSlots;
    Result.ScreenDarkSlots = ScreenDarkSlots; Result.ScreenAmbiguousSlots = ScreenAmbiguousSlots;
    UE_LOGF(LogSCImport, Display, "PAINTS variants=%d slots=%d", Manifest.Paints.Num(), V->PaintSlots.Num());
    UE_LOGF(LogSCImport, Display, "LIGHTS components=%d", V->Lights.Num());
    UE_LOGF(LogSCImport, Display, "PHYSICS_GRID triangles=%d part_volumes=%d hull_colliders=%d", V->PhysicsGridTriangles.Num() / 3, V->GridVolumes.Num(), V->HullColliders.Num());
    if (FEntity* Ship = Entities.Find(Manifest.Root.EntityName))
        for (const FSCEntrance& Entrance : Manifest.Entrances)
        {
            // Only a joint that the ship's body has: the game marks nothing for another one (a few ships name some), and
            // ResolveHelper would take the ship's origin. Case does not count here; in the game it does (AEGS_Sabre: "nose" for "Nose").
            bool bHelper;
            if ((Ship->Rig && Ship->Rig->DoesSocketExist(FName(*Entrance.Joint))) || (Ship->Mesh && Ship->Mesh->Nodes.Contains(Entrance.Joint)))
                V->AddEntrance(Entrance, ResolveHelper(Ship, Entrance.Name, Manifest.Root.EntityName, Entrance.Joint, bHelper));
            else
                UE_LOGF(LogSCImport, Display, "ENTRANCE_WITHOUT_JOINT name=\"%ls\" joint=%ls", *Entrance.Name, *Entrance.Joint);
        }
    // Everything that is cached has been written by now. A worker writes the index (0.2 s) while the rest is assembled.
    // It gets a plain pointer: its future is ready before the worker lets go of what the task holds. Options keep the cache.
    if (!MeshCacheNamespace.IsEmpty() && !CacheBatch)
        CacheFlush = Async(EAsyncExecution::ThreadPool, [Cache = ProcessedCacheOf(Options).Get()] { return Cache->Flush(); });
    co_await FPause();
    const double RoomStart = FPlatformTime::Seconds();
    FSCLightAreas::Apply(V); // after every light and placement exists, in the rest pose
    const double RoomSeconds = FPlatformTime::Seconds() - RoomStart;
    co_await FPause();
    FSCDirt::MarkExterior(V); // exterior = outside every room, from the channels just set
    FSCDirt::Push(V->GetWorld());
    // After light areas and dirt set channels / custom data.
    co_await FPause();
    const FSCInstancingStats Instancing = Options.bInstanceRepeatedParts ? FSCInstancing::Consolidate(V, DeferredRegistration) : FSCInstancingStats();
    const int32 Placed = DeferredRegistration.Num();
    DeferredRegistration.RemoveAll([](const UStaticMeshComponent* C) { return !IsValid(C) || C->IsBeingDestroyed(); }); // before a pause: nobody holds them
    for (UStaticMeshComponent* Component : DeferredRegistration)
    {
        const double RegisterStart = FPlatformTime::Seconds();
        Component->RegisterComponent();
        RegisterSeconds += FPlatformTime::Seconds() - RegisterStart;
        co_await FPause();
    }
    if (!GlossProjectors.IsEmpty())
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(SCProjectorReceiver), true);
        Query.bReturnFaceIndex = true;
        for (const UActorComponent* Component : V->GetComponents())
            if (const auto* Surface = Cast<UPrimitiveComponent>(Component); Surface &&
                (!Surface->bReceivesDecals || !Surface->GetVisibleFlag() || Surface->bHiddenInGame))
                Query.AddIgnoredComponent(Surface);
        FSCProjectorCollisionSlots CollisionSlots;
        TMap<UMaterialInstanceDynamic*, TMap<FProjectorReceiver, UMaterialInstanceDynamic*>> Variants;
        for (UDecalComponent* Decal : GlossProjectors)
        {
            co_await FPause();
            const FProjectorReceiver Receiver = ProjectorReceiver(*Decal, Query, CollisionSlots);
            if (Receiver.Metallic <= 0.f && Receiver.F0 == FLinearColor::Black) continue;
            auto* Original = CastChecked<UMaterialInstanceDynamic>(Decal->GetDecalMaterial());
            auto*& Variant = Variants.FindOrAdd(Original).FindOrAdd(Receiver);
            if (!Variant)
            {
                Variant = UMaterialInstanceDynamic::Create(Original->GetMaterial(), V);
                Variant->CopyParameterOverrides(Original);
                Variant->SetScalarParameterValue(TEXT("ReceiverMetallic"), Receiver.Metallic);
                Variant->SetVectorParameterValue(TEXT("ReceiverF0"), Receiver.F0);
                V->Materials.Add(Variant);
            }
            Decal->SetDecalMaterial(Variant);
        }
    }
    if (Options.bInstanceRepeatedParts)
        UE_LOGF(LogSCImport, Display, "INSTANCING components=%d consolidated=%d instanced_components=%d before_registration=%d registered_individually=%d",
               Instancing.Components, Instancing.Consolidated, Instancing.Instanced, Placed - DeferredRegistration.Num(), DeferredRegistration.Num());
    co_await FPause();
    if (EffectOnlySkipped) UE_LOGF(LogSCImport, Display, "EFFECT_ONLY_PLACEMENTS skipped=%d", EffectOnlySkipped);
    while (CacheFlush.IsValid() && !CacheFlush.IsReady() && co_await FSCSlicedStep::FDeadline() > 0) co_await FSCSlicedStep::FNextFrame();
    bLastSlice = true;
    co_await FSCSlicedStep::FNextFrame();
    // The last slice: from here on the actor is heard, found by others, and handed over in the same frame.
    if (Audio && Options.World->IsGameWorld())
    {
        const double AudioStart = FPlatformTime::Seconds();
        if (USCAudioSubsystem* AudioSystem = USCAudioSubsystem::Get(V)) AudioSystem->AddScene(Audio.ToSharedRef());
        Timings.Sound += FPlatformTime::Seconds() - AudioStart;
    }
    if (Options.bPublish)
    {
        V->BuildExploration();
        FSCImporter::Publish(Options.World, V, Options.bReplacePrevious);
    }
    else if (Options.bEnvironment)
        V->BuildDoorInteractions(); // a hangar's gates and doors are doors (WP-A1 door effects)
    if (GeometryStreamingOf(Options)) GeometryStreamingOf(Options)->Attach(V);
    Result.Vehicle = V;
    Result.MeshCount = Meshes.Num();
    Result.TotalSeconds = FPlatformTime::Seconds() - Start;
    if (!MeshCacheNamespace.IsEmpty())
    {
        const bool bCommitted = CacheFlush.IsValid() && CacheFlush.Get();
        UE_LOGF(LogSCImport, Display, "PROCESSED_CACHE meshes_hit=%d mesh_builds=%d collision_builds=%d manifest_written=%d nanite_streamable=%d nanite_demand_paged=%d",
            Result.CachedMeshes, Result.MeshBuilds, Result.CollisionBuilds, bCommitted, CachedNaniteStreamable, CachedNaniteDemandPaged);
    }
    Timings.Assemble += FPlatformTime::Seconds() - AssemblySliceStart;
    Timings.Lights = LightSeconds + RoomSeconds;
    Stage = ESCImportStage::Succeeded;
    UE_LOGF(LogSCImport, Display,
           "IMPORT_OK seconds=%.4f assets=%d instances=%d children=%d interiors=%d materials=%d palettes=%d clips=%d game_world=%d "
                "render_meshes=%d render_instances=%d textures=%d material_instances=%d material_s=%.4f warnings=%d",
           Result.TotalSeconds, Result.MeshCount, Result.InstanceCount, Manifest.Children.Num(), Manifest.Interiors.Num(),
           Manifest.Materials.Num(), Manifest.Palettes.Num(), Manifest.Clips.Num(), Options.World->IsGameWorld(), V->Meshes.Num(),
           RenderInstances, Result.TextureCount, Result.MaterialCount, Result.MaterialSeconds, Result.Warnings.Num());
    UE_LOGF(LogSCImport, Display,
           "IMPORT_PHASES read_s=%.4f derive_s=%.4f collision_s=%.4f build_s=%.4f materials_s=%.4f assemble_s=%.4f (clips_s=%.4f rigs_s=%.4f register_s=%.4f lights_s=%.4f anchors_s=%.4f bind_s=%.4f room_s=%.4f)",
           Timings.Read, Timings.Derive, Timings.Collision, Timings.Build, Timings.Materials, Timings.Assemble, FinalizeSeconds, RigSeconds,
           RegisterSeconds, LightSeconds, AnchorSeconds, BindSeconds, RoomSeconds);
    UE_LOGF(LogSCImport, Display, "IMPORT_PREPARE derive_worker_s=%.4f derive_wait_s=%.4f prepare_worker_s=%.4f prepare_wait_s=%.4f deferred_rigid_parts=%d",
           Timings.Derive, Timings.DeriveWait, Timings.Prepare, Timings.PrepareWait, Timings.DeferredRigidParts);
    const FBox Bounds = FSCMeshes::InspectionBounds(*V);
    UE_LOGF(LogSCImport, Display, "BOUNDS_CM min=%ls max=%ls size=%ls", *Bounds.Min.ToString(), *Bounds.Max.ToString(),
           *Bounds.GetSize().ToString());
}
