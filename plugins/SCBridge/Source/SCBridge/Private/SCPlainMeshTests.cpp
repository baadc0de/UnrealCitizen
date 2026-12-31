// SCBridge.RuntimeMesh.Plain (WP-W9 pull request C): worker-thread plain mesh build and game-thread install in every target.
#include "CoreMinimal.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "HAL/PlatformTime.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshBatch.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveSceneProxy.h"
#include "RHI.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SCMeshes.h"
#include "SCRuntimeMeshTest.h"
#include "SCTerrainTile.h"
#include "SceneManagement.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#if SC_WITH_MESH_BUILDER
#include "SCRuntimeMesh.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
const EAutomationTestFlags PlainTestFlags =
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

struct FPlainTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("SCPlainMeshTest"));
    FPlainTestWorld()
    {
        if (GEngine) GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    }
    ~FPlainTestWorld()
    {
        if (GEngine) GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};

struct FCountingStaticPDI final : FStaticPrimitiveDrawInterface
{
    int32 Batches = 0;
    uint32 Triangles = 0;
    virtual void SetHitProxy(FHitProxyId) override {}
    virtual void ReserveMemoryForMeshes(int32) override {}
    virtual void DrawMesh(const FMeshBatch& Mesh, float) override
    {
        ++Batches;
        for (const FMeshBatchElement& Element : Mesh.Elements) Triangles += Element.NumPrimitives;
    }
};

// Two quads in two sections whose polygon groups are created in non-trivial slot order (group 0 empty, group 1 -> slot 1,
// group 2 -> slot 2, plus slot 0 unused) with three UV channels, exact sRGB vertex colours and known UV densities.
FSCDerivedMesh SwappedSectionsFixture(TArray<FVector3f>& OutPositions, TArray<FColor>& OutColors)
{
    FSCDerivedMesh Data;
    Data.MaterialNames = {TEXT("Unused"), TEXT("First"), TEXT("Second")};
    Data.bHasGeometry = true;
    Data.bEnableNanite = false;
    FMeshDescription& Mesh = Data.Description;
    FStaticMeshAttributes Attributes(Mesh);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(3);

    const FPolygonGroupID Group0 = Mesh.CreatePolygonGroup();
    const FPolygonGroupID Group1 = Mesh.CreatePolygonGroup();
    const FPolygonGroupID Group2 = Mesh.CreatePolygonGroup();
    Attributes.GetPolygonGroupMaterialSlotNames()[Group0] = TEXT("Slot_0");
    Attributes.GetPolygonGroupMaterialSlotNames()[Group1] = TEXT("Slot_1");
    Attributes.GetPolygonGroupMaterialSlotNames()[Group2] = TEXT("Slot_2");

    auto Positions = Attributes.GetVertexPositions();
    auto Normals = Attributes.GetVertexInstanceNormals();
    auto Tangents = Attributes.GetVertexInstanceTangents();
    auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    auto Colors = Attributes.GetVertexInstanceColors();
    auto UVs = Attributes.GetVertexInstanceUVs();

    auto AddQuad = [&](FPolygonGroupID Group, FVector3f Origin, float SizeCm, float UVScale0, FVector2f UV1Base, FVector2f UV2Base,
                       const FColor (&QuadColors)[4]) {
        const FVector3f Offsets[4] = {{0, 0, 0}, {SizeCm, 0, 0}, {SizeCm, SizeCm, 0}, {0, SizeCm, 0}};
        const FVector2f Unit[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        FVertexInstanceID Corners[4];
        for (int32 I = 0; I < 4; ++I)
        {
            const FVertexID V = Mesh.CreateVertex();
            Positions[V] = Origin + Offsets[I];
            OutPositions.Add(Positions[V]);
            const FVertexInstanceID C = Mesh.CreateVertexInstance(V);
            Normals[C] = FVector3f(0, 0, 1);
            Tangents[C] = FVector3f(1, 0, 0);
            Signs[C] = 1.f;
            Colors[C] = FVector4f(FLinearColor(QuadColors[I]));
            OutColors.Add(QuadColors[I]);
            UVs.Set(C, 0, Unit[I] * UVScale0);
            UVs.Set(C, 1, UV1Base + Unit[I] * 2.f);
            UVs.Set(C, 2, UV2Base + Unit[I] * 0.5f);
            Corners[I] = C;
        }
        Mesh.CreateTriangle(Group, {Corners[0], Corners[2], Corners[1]});
        Mesh.CreateTriangle(Group, {Corners[0], Corners[3], Corners[2]});
    };

    // Slot 1: 100 cm square, UV0 in [0, 1] -> 100 cm/UV, UV1 in [0, 2] -> 50 cm/UV, UV2 in [0, 0.5] -> 200 cm/UV.
    const FColor Colors1[4] = {FColor(12, 34, 56, 255), FColor(78, 90, 123, 200), FColor(210, 45, 67, 128), FColor(1, 254, 127, 64)};
    AddQuad(Group1, FVector3f(0, 0, 10), 100.f, 1.f, FVector2f(0.1f, 0.2f), FVector2f(0.3f, 0.4f), Colors1);

    // Slot 2: 200 cm square, UV0 in [0, 10] -> 20 cm/UV.
    const FColor Colors2[4] = {FColor(255, 0, 0, 255), FColor(0, 255, 0, 255), FColor(0, 0, 255, 255), FColor(17, 88, 199, 240)};
    AddQuad(Group2, FVector3f(300, -50, -25), 200.f, 10.f, FVector2f(0.5f, 0.6f), FVector2f(0.7f, 0.8f), Colors2);
    return Data;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlainMeshWorkerAndDrawTest, "SCBridge.RuntimeMesh.Plain", PlainTestFlags)
bool FSCPlainMeshWorkerAndDrawTest::RunTest(const FString&)
{
    const uint32 GameThreadId = FPlatformTLS::GetCurrentThreadId();

    // 1. Multi-section fixture with non-zero first MaterialIndex (catches editor ResolveSectionInfo clobbering),
    //    3 UV channels, exact sRGB vertex colours, known bounds and UV densities, built on a worker thread.
    TArray<FVector3f> WantPositions;
    TArray<FColor> WantColors;
    const FSCDerivedMesh Fixture = SwappedSectionsFixture(WantPositions, WantColors);
    FString Error;
    // Wait on an FEvent rather than FTask::Wait so the game thread cannot retract and inline the task onto itself.
    TUniquePtr<FSCPlainMeshData> Built;
    {
        FEventRef Done;
        UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Fixture, &Built, &Error, &Done] {
            Built = FSCMeshes::BuildPlain(Fixture, Error);
            Done->Trigger();
        });
        Done->Wait();
    }
    if (!TestNotNull(*Error, Built.Get()) || !TestNotNull(TEXT("render data built"), Built->Render.Get())) return false;
    TestFalse(TEXT("built off the game thread"), Built->Stats.bBuiltOnGameThread);
    TestNotEqual(TEXT("worker thread id differs from game thread"), Built->Stats.BuildThread, GameThreadId);
    TestEqual(TEXT("triangle count"), Built->Stats.Triangles, 4);
    TestTrue(TEXT("buffer bytes counted"), Built->Stats.Bytes > 0);
    TestFalse(TEXT("no Nanite data"), Built->Render->HasValidNaniteData());

    const FStaticMeshLODResources& PreLOD = Built->Render->LODResources[0];
    TestEqual(TEXT("LOD0 triangles"), PreLOD.GetNumTriangles(), 4);
    TestEqual(TEXT("LOD0 vertices"), PreLOD.GetNumVertices(), 8);
    TestEqual(TEXT("3 UV channels"), int32(PreLOD.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords()), 3);
    TestNull(TEXT("no distance field"), PreLOD.DistanceFieldData);
    TestNull(TEXT("no Lumen cards"), PreLOD.CardRepresentationData);

    const FStaticMeshConstAttributes SrcAttr(Fixture.Description);
    const auto SrcUVs = SrcAttr.GetVertexInstanceUVs();
    for (int32 V = 0; V < 8; ++V)
    {
        TestTrue(TEXT("vertex position matches"), PreLOD.VertexBuffers.PositionVertexBuffer.VertexPosition(V).Equals(WantPositions[V], 1e-4f));
        TestEqual(TEXT("vertex colour matches byte for byte"), PreLOD.VertexBuffers.ColorVertexBuffer.VertexColor(V), WantColors[V]);
        for (int32 Channel = 0; Channel < 3; ++Channel)
            TestTrue(TEXT("UV channel matches"),
                PreLOD.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(V, Channel).Equals(SrcUVs.Get(FVertexInstanceID(V), Channel), 1e-5f));
    }

    const FBoxSphereBounds WantBounds(FBoxSphereBounds3f(WantPositions.GetData(), WantPositions.Num()));
    TestTrue(TEXT("bounds origin matches"), Built->Render->Bounds.Origin.Equals(WantBounds.Origin, 1e-3));
    TestTrue(TEXT("bounds extent matches"), Built->Render->Bounds.BoxExtent.Equals(WantBounds.BoxExtent, 1e-3));
    if (TestEqual(TEXT("two non-empty sections"), PreLOD.Sections.Num(), 2))
    {
        TestEqual(TEXT("section 0 keeps MaterialIndex 1"), PreLOD.Sections[0].MaterialIndex, 1);
        TestEqual(TEXT("section 0 triangles"), int32(PreLOD.Sections[0].NumTriangles), 2);
        TestEqual(TEXT("section 1 keeps MaterialIndex 2"), PreLOD.Sections[1].MaterialIndex, 2);
        TestEqual(TEXT("section 1 triangles"), int32(PreLOD.Sections[1].NumTriangles), 2);
    }
    if (const FMeshUVChannelInfo* Density1 = Built->UVDensities.Find(1); TestNotNull(TEXT("slot 1 UV density"), Density1))
    {
        TestNearlyEqual(TEXT("slot 1 UV0 density"), Density1->LocalUVDensities[0], 100.f, 0.01f);
        TestNearlyEqual(TEXT("slot 1 UV1 density"), Density1->LocalUVDensities[1], 50.f, 0.01f);
        TestNearlyEqual(TEXT("slot 1 UV2 density"), Density1->LocalUVDensities[2], 200.f, 0.01f);
    }
    if (const FMeshUVChannelInfo* Density2 = Built->UVDensities.Find(2); TestNotNull(TEXT("slot 2 UV density"), Density2))
        TestNearlyEqual(TEXT("slot 2 UV0 density"), Density2->LocalUVDensities[0], 20.f, 0.01f);

#if RHI_RAYTRACING
#if WITH_EDITOR
    const bool bExpectRT = true;
#else
    const bool bExpectRT = IsRayTracingAllowed();
#endif
    if (bExpectRT && TestNotNull(TEXT("ray tracing proxy built on worker"), Built->Render->RayTracingProxy))
    {
        TestEqual(TEXT("ray tracing proxy has LOD0"), Built->Render->RayTracingProxy->LODs.Num(), 1);
        TestNotNull(TEXT("ray tracing geometry exists"), Built->Render->RayTracingProxy->LODs[0].RayTracingGeometry);
    }
#endif

    // Install on the game thread and verify editor InitResources / ResolveSectionInfo / UpdateUVChannelData keep it intact.
#if SC_WITH_MESH_BUILDER
    const uint32 PagesBefore = SCRuntimeMesh::UsedPages();
#endif
    UMaterialInterface* DefaultMat = UMaterial::GetDefaultMaterial(MD_Surface);
    FSCMeshBuildStats InstallStats;
    UStaticMesh* Mesh = FSCMeshes::InstallPlain(*Built, GetTransientPackage(), NAME_None, {DefaultMat, DefaultMat, DefaultMat}, InstallStats, Error);
    if (!TestNotNull(*Error, Mesh)) return false;
    TestTrue(TEXT("installed mesh has valid render data"), Mesh->HasValidRenderData());
    TestTrue(TEXT("render resources initialized"), Mesh->AreRenderingResourcesInitialized());
    TestFalse(TEXT("installed plain mesh has no Nanite data"), Mesh->HasValidNaniteData());
    TestEqual(TEXT("zero Nanite clusters"), InstallStats.Clusters, 0);
    TestFalse(TEXT("no collision"), InstallStats.bCollision);
    TestFalse(TEXT("no distance field"), InstallStats.bDistanceField);
    TestFalse(TEXT("no mesh cards"), InstallStats.bMeshCards);
#if SC_WITH_MESH_BUILDER
    TestEqual(TEXT("plain mesh holds 0 Nanite pages"), SCRuntimeMesh::UsedPages(), PagesBefore);
#endif
    if (TestEqual(TEXT("sections survive InitResources"), Mesh->GetRenderData()->LODResources[0].Sections.Num(), 2))
    {
        TestEqual(TEXT("section 0 MaterialIndex survives ResolveSectionInfo"), Mesh->GetRenderData()->LODResources[0].Sections[0].MaterialIndex, 1);
        TestEqual(TEXT("section 1 MaterialIndex survives ResolveSectionInfo"), Mesh->GetRenderData()->LODResources[0].Sections[1].MaterialIndex, 2);
        TestFalse(TEXT("section 0 has no collision"), Mesh->GetRenderData()->LODResources[0].Sections[0].bEnableCollision);
    }
    TestNearlyEqual(TEXT("slot 1 UV0 density survives UpdateUVChannelData"),
        Mesh->GetStaticMaterials()[1].UVChannelData.LocalUVDensities[0], 100.f, 0.01f);
    TestNearlyEqual(TEXT("slot 2 UV0 density survives UpdateUVChannelData"),
        Mesh->GetStaticMaterials()[2].UVChannelData.LocalUVDensities[0], 20.f, 0.01f);
    TestTrue(TEXT("mesh bounds match source"), Mesh->GetBounds().Origin.Equals(WantBounds.Origin, 1e-3) &&
        Mesh->GetBounds().BoxExtent.Equals(WantBounds.BoxExtent, 1e-3));

    // 2. Planet tile with sea (2 sections, 16,896 triangles, 3 UV pairs, vertex colours) built on a worker and drawn by a component.
    SCRuntimeMeshTest::FPlanetTile PlanetTile;
    PlanetTile.TileX = 2;
    PlanetTile.TileY = -3;
    PlanetTile.bSea = true;
    double DescribeMs = 0.0;
    TUniquePtr<FSCPlainMeshData> PlanetBuilt;
    {
        FEventRef Done;
        UE::Tasks::Launch(UE_SOURCE_LOCATION, [&PlanetTile, &PlanetBuilt, &DescribeMs, &Error, &Done] {
            PlanetBuilt = SCRuntimeMeshTest::BuildPlainTile(PlanetTile, /*bPlanet*/ true, DescribeMs, Error);
            Done->Trigger();
        });
        Done->Wait();
    }
    if (!TestNotNull(*Error, PlanetBuilt.Get())) return false;
    TestFalse(TEXT("planet plain tile built off game thread"), PlanetBuilt->Stats.bBuiltOnGameThread);
    TestEqual(TEXT("planet + sea triangles"), PlanetBuilt->Stats.Triangles, 8704 + 8192);
    FSCMeshBuildStats PlanetStats;
    UStaticMesh* PlanetMesh = FSCMeshes::InstallPlain(*PlanetBuilt, GetTransientPackage(), NAME_None, {DefaultMat, DefaultMat}, PlanetStats, Error);
    if (!TestNotNull(*Error, PlanetMesh)) return false;

    {
        FPlainTestWorld TestWorld;
        AActor* Actor = TestWorld.World->SpawnActor<AActor>();
        auto* Component = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Component);
        Component->SetStaticMesh(PlanetMesh);
        SCTerrainTile::SetUpPlanet(*Component, DefaultMat, 2LL * SCRuntimeMeshTest::PlanetTileMm, -3LL * SCRuntimeMeshTest::PlanetTileMm,
            SCRuntimeMeshTest::PlanetRadiusMm);
        Component->RegisterComponent();
        TestTrue(TEXT("component is registered"), Component->IsRegistered());
        if (FApp::CanEverRender()) TestTrue(TEXT("component render state created"), Component->IsRenderStateCreated());

        // In a staged game (!GIsEditor), r.PSOPrecache.ProxyCreationStrategy=1 withholds the scene proxy while the
        // material's pipelines still compile. Wait up to 60 s for precaching to finish, pumping end-of-frame updates
        // and game-thread completion tasks, before asking for the proxy.
        bool bPipelinesTimedOut = false;
        if (FApp::CanEverRender() && !GUsingNullRHI)
        {
            constexpr double WaitLimitS = 60.0;
            const double Deadline = FPlatformTime::Seconds() + WaitLimitS;
            TestWorld.World->SendAllEndOfFrameUpdates();
            while (Component->IsPSOPrecaching())
            {
                FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
                if (!Component->IsPSOPrecaching()) break;
                Component->CheckPSOPrecachingAndBoostPriority();
                if (FPlatformTime::Seconds() >= Deadline) break;
                FPlatformProcess::Sleep(0.01f);
            }
            FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
            TestWorld.World->SendAllEndOfFrameUpdates();
            bPipelinesTimedOut = Component->IsPSOPrecaching();
            if (bPipelinesTimedOut)
                AddError(FString::Printf(TEXT("plain mesh material pipelines did not finish compiling within %.0f s"), WaitLimitS));
        }

        // Verify a scene proxy is constructed for the plain mesh (under -nullrhi, FNullScene skips RegisterComponent
        // proxy creation and material shader maps are absent, so construct the proxy directly and run DrawStaticElements
        // only when a real RHI is active).
        if (!bPipelinesTimedOut)
        {
            FPrimitiveSceneProxy* ExistingProxy = Component->GetSceneProxy();
            FPrimitiveSceneProxy* Proxy = ExistingProxy ? ExistingProxy : Component->CreateSceneProxy();
            if (TestNotNull(TEXT("component creates a scene proxy for the plain mesh"), Proxy))
            {
                TestFalse(TEXT("scene proxy is plain, not Nanite"), Proxy->IsNaniteMesh());
                TestTrue(TEXT("scene proxy is ray tracing relevant"), Proxy->IsRayTracingRelevant());
                TestTrue(TEXT("component bounds match mesh bounds"),
                    Component->Bounds.BoxExtent.Equals(PlanetMesh->GetBounds().BoxExtent, 1.0));
                const bool bCanDraw = FApp::CanEverRender() && !GUsingNullRHI;
                FCountingStaticPDI PDI;
                const bool bOwnsProxy = ExistingProxy == nullptr;
                ENQUEUE_RENDER_COMMAND(SCPlainMeshDrawCheck)([Proxy, bOwnsProxy, bCanDraw, &PDI](FRHICommandListImmediate& RHICmdList) {
                    if (bOwnsProxy) Proxy->CreateRenderThreadResources(RHICmdList);
                    if (bCanDraw) Proxy->DrawStaticElements(&PDI);
                    if (bOwnsProxy)
                    {
                        Proxy->DestroyRenderThreadResources();
                        delete Proxy;
                    }
                });
                FlushRenderingCommands();
                if (bCanDraw)
                {
                    TestEqual(TEXT("proxy draws both sections"), PDI.Batches, 2);
                    TestEqual(TEXT("proxy draws all planet + sea triangles"), PDI.Triangles, uint32(8704 + 8192));
                }
            }
        }
    }
    FlushRenderingCommands();

    // 3. Invalid inputs are refused cleanly.
    FSCDerivedMesh Empty;
    TestNull(TEXT("empty mesh refused"), FSCMeshes::BuildPlain(Empty, Error).Get());
    TestTrue(TEXT("empty mesh gives reason"), !Error.IsEmpty());
    FSCDerivedMesh MissingSlot = SwappedSectionsFixture(WantPositions, WantColors);
    MissingSlot.MaterialNames.SetNum(1);
    TestNull(TEXT("missing material slot refused"), FSCMeshes::BuildPlain(MissingSlot, Error).Get());
    TestTrue(TEXT("missing slot gives reason"), !Error.IsEmpty());
    return !HasAnyErrors();
}
#endif
