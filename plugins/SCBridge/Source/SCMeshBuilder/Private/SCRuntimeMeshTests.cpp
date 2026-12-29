// SCBridge.RuntimeMesh.*: run in a Development game (-ExecCmds="Automation RunTests SCBridge.RuntimeMesh"); the editor has no such module.
#include "SCRuntimeMesh.h"
#include "Misc/AutomationTest.h"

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
    const auto Built = SCRuntimeMesh::Build(Bump(32), {}, Error);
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
#endif
