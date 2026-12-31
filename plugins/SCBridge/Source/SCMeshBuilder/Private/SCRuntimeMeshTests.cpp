// SCBridge.RuntimeMesh.*: run in a Development game (-ExecCmds="Automation RunTests SCBridge.RuntimeMesh"); the editor has no such module.
#include "SCRuntimeMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
// A flat square of Quads x Quads with a bump in the middle, in two sections.
FSCRuntimeMeshSource Bump(int32 Quads)
{
    FSCRuntimeMeshSource Out;
    Out.Name = TEXT("Bump");
    Out.Vertices.Empty(0, 1);
    for (int32 J = 0; J <= Quads; ++J)
        for (int32 I = 0; I <= Quads; ++I)
        {
            const FVector2f UV(float(I) / Quads, float(J) / Quads);
            Out.Vertices.Position.Add({UV.X * 1000, UV.Y * 1000, 200 * FMath::Exp(-20 * (UV - FVector2f(0.5f, 0.5f)).SizeSquared())});
            Out.Vertices.TangentX.Add(FVector3f::XAxisVector);
            Out.Vertices.TangentY.Add(FVector3f::YAxisVector);
            Out.Vertices.TangentZ.Add(FVector3f::ZAxisVector);
            Out.Vertices.UVs[0].Add(UV);
        }
    const uint32 Row = Quads + 1;
    for (uint32 J = 0; J < uint32(Quads); ++J)
        for (uint32 I = 0; I < uint32(Quads); ++I)
        {
            const uint32 A = J * Row + I, B = A + 1, C = A + Row, D = C + 1;
            Out.Indices.Append({A, C, B, B, C, D});
        }
    const uint32 Half = Quads * (Quads / 2) * 2;
    Out.Sections = {{0, 0, Half, false}, {1, Half * 3, uint32(Out.Indices.Num() / 3) - Half, false}};
    return Out;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshBuildTest, "SCBridge.RuntimeMesh.Build", EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCRuntimeMeshBuildTest::RunTest(const FString&)
{
    SCRuntimeMesh::Prepare();
    FString Error;
    FSCRuntimeMeshOptions Options;
    Options.bCards = true;
    Options.DistanceFieldVoxels = 63;
    const auto Built = SCRuntimeMesh::Build(Bump(32), Options, Error);
    if (!TestNotNull(*Error, Built.Get())) return false;
    const auto& S = Built->Stats;
    TestEqual(TEXT("triangles"), S.Triangles, 2048);
    TestTrue(TEXT("Nanite clusters"), S.Clusters > 2048 / 128);
    TestTrue(TEXT("pages, all of them root pages"), S.Pages > 0);
    TestEqual(TEXT("the whole fallback mesh"), S.FallbackTriangles, 2048);
    TestTrue(TEXT("distance field"), S.DistanceFieldBytes > 0);
    TestTrue(TEXT("cards"), S.Cards > 0);
    TestEqual(TEXT("collision has every triangle"), S.CollisionTriangles, 2048);

    auto Gap = Bump(4);
    Gap.Sections[1].FirstIndex += 3;
    TestNull(TEXT("sections with a gap are refused"), SCRuntimeMesh::Build(MoveTemp(Gap), {}, Error).Get());
    auto Outside = Bump(4);
    Outside.Indices[0] = 1000;
    TestNull(TEXT("an index out of range is refused"), SCRuntimeMesh::Build(MoveTemp(Outside), {}, Error).Get());
    return !HasAnyErrors();
}

// Two bumps side by side, a section each: the first has material 1, and the second, with material 0, repeats its texture 100 times.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshInstallTest, "SCBridge.RuntimeMesh.DensityAndPages", EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCRuntimeMeshInstallTest::RunTest(const FString&)
{
    SCRuntimeMesh::Prepare();
    auto Source = Bump(8);
    const auto Second = Bump(8);
    const uint32 Vertices = Source.Vertices.Position.Num(), Indices = Source.Indices.Num();
    for (uint32 I = 0; I < Vertices; ++I)
    {
        Source.Vertices.Position.Add(Second.Vertices.Position[I] + FVector3f(1000, 0, 0));
        Source.Vertices.UVs[0].Add(Second.Vertices.UVs[0][I] * 100);
    }
    Source.Vertices.TangentX.Append(Second.Vertices.TangentX);
    Source.Vertices.TangentY.Append(Second.Vertices.TangentY);
    Source.Vertices.TangentZ.Append(Second.Vertices.TangentZ);
    for (const uint32 Index : Second.Indices) Source.Indices.Add(Index + Vertices);
    Source.Sections = {{1, 0, Indices / 3, false}, {0, Indices, Indices / 3, false}};
    FString Error;
    const auto Built = SCRuntimeMesh::Build(MoveTemp(Source), {}, Error);
    if (!TestNotNull(*Error, Built.Get())) return false;

    const uint32 Before = SCRuntimeMesh::UsedPages();
    auto* Grow = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.Streaming.DynamicallyGrowAllocations"));
    if (!TestNotNull(TEXT("the engine's setting"), Grow)) return false;
    Grow->SetWithCurrentPriority(0);
    TestNull(TEXT("refused while the pool may not grow"), SCRuntimeMesh::Install(*Built, nullptr, {nullptr, nullptr}, Error));
    Grow->SetWithCurrentPriority(1);
    UStaticMesh* Mesh = SCRuntimeMesh::Install(*Built, nullptr, {nullptr, nullptr}, Error);
    if (!TestNotNull(*Error, Mesh)) return false;
    const auto Density = [Mesh](int32 Slot) { return Mesh->GetStaticMaterials()[Slot].UVChannelData.LocalUVDensities[0]; };
    // 1,000 cm for one repeat, a little more over the bump.
    TestTrue(FString::Printf(TEXT("the slot of the plain section: %.1f cm per UV unit"), Density(1)), Density(1) > 1000 && Density(1) < 1100);
    TestNearlyEqual(TEXT("the slot of the section that repeats its texture"), Density(0), Density(1) / 100, 0.01f);

    TestEqual(TEXT("the mesh counts in the page budget"), SCRuntimeMesh::UsedPages(), Before + Built->Stats.Pages);
    Mesh->MarkAsGarbage();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestEqual(TEXT("and gives its pages back"), SCRuntimeMesh::UsedPages(), Before);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshBudgetTest, "SCBridge.RuntimeMesh.PageBudget", EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCRuntimeMeshBudgetTest::RunTest(const FString&)
{
    constexpr uint32 Pool = 49152;
    TestTrue(TEXT("a tile in an empty pool"), SCRuntimeMesh::FitsPageBudget(0, 7, Pool));
    TestTrue(TEXT("up to half of the pool"), SCRuntimeMesh::FitsPageBudget(24569, 7, Pool));
    TestFalse(TEXT("not a page more"), SCRuntimeMesh::FitsPageBudget(24570, 7, Pool));
    TestFalse(TEXT("nor one mesh that is too large"), SCRuntimeMesh::FitsPageBudget(0, 24577, Pool));
    TestFalse(TEXT("nor a sum that does not fit 32 bits"), SCRuntimeMesh::FitsPageBudget(7, MAX_uint32, Pool));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshCancelTest, "SCBridge.RuntimeMesh.Cancel", EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCRuntimeMeshCancelTest::RunTest(const FString&)
{
    SCRuntimeMesh::Prepare();
    FSCRuntimeMeshCancel Cancel;
    FString Error;
    std::atomic<bool> bStarted = false;
    auto Build = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&, Source = Bump(256)]() mutable {
        bStarted = true;
        return SCRuntimeMesh::Build(MoveTemp(Source), {}, Error, &Cancel).IsValid();
    });
    while (!bStarted) FPlatformProcess::Sleep(0.001f);
    FPlatformProcess::Sleep(0.02f); // into Nanite's step, which takes several times as long
    Cancel.Cancel();
    TestFalse(TEXT("a cancelled build returns data"), Build.GetResult());
    TestEqual(TEXT("reason"), Error, FString(TEXT("cancelled")));
    return !HasAnyErrors();
}

// WP-W9 pull request C: early release gives back root pages and render resources before any garbage collection,
// calling twice is harmless, and GC afterwards does not double-subtract.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshEarlyReleaseTest, "SCBridge.RuntimeMesh.EarlyRelease", EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCRuntimeMeshEarlyReleaseTest::RunTest(const FString&)
{
    SCRuntimeMesh::Prepare();
    FString Error;
    const auto Built = SCRuntimeMesh::Build(Bump(16), {}, Error);
    if (!TestNotNull(*Error, Built.Get())) return false;
    const uint32 Before = SCRuntimeMesh::UsedPages();
    UStaticMesh* Mesh = SCRuntimeMesh::Install(*Built, nullptr, {nullptr, nullptr}, Error);
    if (!TestNotNull(*Error, Mesh)) return false;
    TestEqual(TEXT("installed mesh holds its root pages"), SCRuntimeMesh::UsedPages(), Before + Built->Stats.Pages);
    TestTrue(TEXT("render resources are initialized"), Mesh->AreRenderingResourcesInitialized());

    SCRuntimeMesh::Release(Mesh);
    TestEqual(TEXT("released mesh returns its pages before any collection"), SCRuntimeMesh::UsedPages(), Before);
    TestFalse(TEXT("render resources are released"), Mesh->AreRenderingResourcesInitialized());

    // Twice, null and a non-runtime mesh are harmless.
    SCRuntimeMesh::Release(Mesh);
    SCRuntimeMesh::Release(nullptr);
    UStaticMesh* Other = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    SCRuntimeMesh::Release(Other);
    TestEqual(TEXT("second release does not change UsedPages"), SCRuntimeMesh::UsedPages(), Before);
    FlushRenderingCommands();

    // A later Install sees the freed budget, and GC after early release does not double-subtract.
    const auto Second = SCRuntimeMesh::Build(Bump(8), {}, Error);
    if (!TestNotNull(*Error, Second.Get())) return false;
    UStaticMesh* Mesh2 = SCRuntimeMesh::Install(*Second, nullptr, {nullptr, nullptr}, Error);
    if (!TestNotNull(*Error, Mesh2)) return false;
    TestEqual(TEXT("second install counts only its own pages"), SCRuntimeMesh::UsedPages(), Before + Second->Stats.Pages);
    SCRuntimeMesh::Release(Mesh2);
    TestEqual(TEXT("second mesh returns its pages immediately"), SCRuntimeMesh::UsedPages(), Before);

    Mesh->MarkAsGarbage();
    Mesh2->MarkAsGarbage();
    Other->MarkAsGarbage();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestEqual(TEXT("GC after early release leaves UsedPages exact"), SCRuntimeMesh::UsedPages(), Before);
    return !HasAnyErrors();
}
#endif
