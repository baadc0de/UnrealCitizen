#include "SCProcessedMeshCache.h"

#if SC_WITH_MESH_BUILDER && WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "HAL/Event.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SCMeshes.h"
#include "SCRuntimeMesh.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshEngineData.h"
#include "StaticMeshResources.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCImportedNaniteCacheTest, "SCBridge.RuntimeMesh.ImportCache",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FSCImportedNaniteCacheTest::RunTest(const FString&)
{
    FSCDerivedMesh Data;
    Data.MaterialNames = {TEXT("OpaqueA"), TEXT("Unused"), TEXT("OpaqueB")};
    Data.bHasGeometry = true;
    FStaticMeshAttributes Attributes(Data.Description);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(1);
    TArray<FPolygonGroupID> Groups;
    for (int32 Slot = 0; Slot < Data.MaterialNames.Num(); ++Slot)
    {
        const auto Group = Data.Description.CreatePolygonGroup();
        Groups.Add(Group);
        Attributes.GetPolygonGroupMaterialSlotNames()[Group] = FName(*FString::Printf(TEXT("Slot_%d"), Slot));
    }
    for (const int32 Slot : {0, 2})
    {
        TArray<FVertexInstanceID> Corners;
        for (const FVector3f Position : {FVector3f(0, -100, -100), FVector3f(0, 100, -100), FVector3f(0, 0, 100)})
        {
            const auto Vertex = Data.Description.CreateVertex();
            Attributes.GetVertexPositions()[Vertex] = Position + FVector3f(Slot * 100.f, 0, 0);
            const auto Corner = Data.Description.CreateVertexInstance(Vertex);
            Attributes.GetVertexInstanceNormals()[Corner] = FVector3f(1, 0, 0);
            Attributes.GetVertexInstanceTangents()[Corner] = FVector3f(0, 1, 0);
            Attributes.GetVertexInstanceBinormalSigns()[Corner] = 1;
            Corners.Add(Corner);
        }
        Data.Description.CreateTriangle(Groups[Slot], Corners);
    }
    FString Error;
    if (!TestTrue(TEXT("derive exact collision"), FSCMeshes::DeriveCollision(Data, Error))) return false;
    FSCMeshBuildStats ProxyStats, FineStats;
    UStaticMesh* Proxy = FSCMeshes::Instantiate(Data, GetTransientPackage(), NAME_None, true, nullptr, ProxyStats, Error);
    if (!TestNotNull(TEXT("triangle stand-in"), Proxy)) return false;
    TestFalse(TEXT("triangle stand-in is ready before the Nanite build"), Proxy->HasValidNaniteData());

    FEventRef Ready;
    TUniquePtr<FSCRuntimeMeshData> Built;
    if (!TestTrue(TEXT("launch the worker"), SCRuntimeMesh::Launch([&] {
        Built = FSCMeshes::BuildRuntimeNanite(Data, TEXT("ImportCache"), Error);
        Ready->Trigger();
        return false;
    }))) return false;
    Ready->Wait();
    if (!TestNotNull(*Error, Built.Get())) return false;
    TestFalse(TEXT("Nanite built off the game thread"), Built->Stats.bBuiltOnGameThread);
    TestFalse(TEXT("render build skipped collision cooking"), !!Built->Collision);
    TArray<uint8> Blob;
    if (!TestTrue(TEXT("encode the processed mesh"), SCProcessedMeshCache::EncodeRuntime(*Built, Data, Blob))) return false;
    UStaticMesh* Fine = FSCMeshes::InstallRuntimeNanite(*Built, GetTransientPackage(), Data.MaterialNames.Num(), Data,
        Proxy, FineStats, Error);
    if (!TestNotNull(*Error, Fine)) return false;

    const FString Root = FPaths::AutomationTransientDir() / FGuid::NewGuid().ToString();
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    const FString Key = FSCProcessedCache::Key(SCProcessedMeshCache::RenderFormat(), TEXT("ImportCache"));
    {
        FSCProcessedCache Cache(Root, 8 << 20);
        if (!TestTrue(TEXT("write the processed mesh"), Cache.WriteBlob(Key, Blob))) return false;
        TestTrue(TEXT("publish the cache index"), Cache.Flush());
    }
    {
        FSCProcessedCache Cache(Root, 8 << 20);
        auto Pin = Cache.PinEntry(Key);
        if (!TestNotNull(TEXT("find the mesh after reopening the cache"), Pin.Get())) return false;
        FSCMeshBuildStats CachedStats;
        UStaticMesh* Cached = SCProcessedMeshCache::Load(Cache, *Pin, CachedStats);
        if (!TestNotNull(TEXT("restore Nanite without a source mesh"), Cached)) return false;
        for (auto* Mesh : {Fine, Cached})
        {
            TestTrue(TEXT("Nanite resources"), Mesh->HasValidNaniteData());
            TestTrue(TEXT("full fallback bounds"), Mesh->GetBounds().BoxExtent.Equals(Proxy->GetBounds().BoxExtent));
            if (!TestEqual(TEXT("all material slots kept"), Mesh->GetStaticMaterials().Num(), 3)) return false;
            TestEqual(TEXT("original slot name"), Mesh->GetStaticMaterials()[2].MaterialSlotName, FName(TEXT("Slot_2")));
            const auto& LOD = Mesh->GetRenderData()->LODResources[0];
            TestEqual(TEXT("full fallback triangles"), LOD.GetNumTriangles(), 2u);
            TestTrue(TEXT("section kept its material index"),
                LOD.Sections.ContainsByPredicate([](const auto& Section) { return Section.MaterialIndex == 2; }));
            auto* Body = Mesh->GetPartial<FStaticMeshEngineData>().GetBodySetup();
            if (!TestNotNull(TEXT("exact collision body"), Body)) return false;
            TestEqual(TEXT("collision shape count"), Body->TriMeshGeometries.Num(), 1);
        }
        TestTrue(TEXT("cold swap shares the stand-in's exact collision"),
            Fine->GetPartial<FStaticMeshEngineData>().GetBodySetup()->TriMeshGeometries ==
            Proxy->GetPartial<FStaticMeshEngineData>().GetBodySetup()->TriMeshGeometries);
        TestEqual(TEXT("warm collision triangles"), CachedStats.CollisionTriangles, 2);
    }
    return !HasAnyErrors();
}
#endif
