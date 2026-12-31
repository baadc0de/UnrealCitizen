#include "Planet/UCPlanetTileMesh.h"
#include "Planet/UCPlanetSea.h"
#include "Planet/SCPlanetLattice.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaTest, "UnrealCitizen.Planet.SeaDepth",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaTest::RunTest(const FString&)
{
    UcPlanetTile Tile = UCSim::Record<UcPlanetTile>();
    Tile.face = 4;
    Tile.level = 12;
    Tile.i = Tile.j = 2048;
    constexpr double RadiusM = 1000000.0;
    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    const FVector Up = SCPlanetLattice::NodeCenterDirection({uint8(Tile.face), uint8(Tile.level), Tile.i, Tile.j});
    const FVector AxisX = FVector::VectorPlaneProject(FVector::XAxisVector, Up).GetSafeNormal();
    const FVector AxisY = FVector::CrossProduct(Up, AxisX);
    for (int32 I = 0; I < 3; ++I)
    {
        Tile.center_mm[I] = FMath::RoundToInt64(Up[I] * RadiusM * 1000.0);
        Tile.axes[0][I] = AxisX[I];
        Tile.axes[1][I] = AxisY[I];
        Tile.axes[2][I] = Up[I];
    }
    const FVector CentreMm(Tile.center_mm[0], Tile.center_mm[1], Tile.center_mm[2]);
    const FTransform PostFrame(FMatrix(AxisX, AxisY, Up, FVector::ZeroVector).ToQuat(), CentreMm);
    Tile.height_range_mm[0] = 750;
    Tile.height_range_mm[1] = 1250;
    TArray<UcPlanetPost> Posts;
    Posts.SetNumZeroed(UC_PLANET_TILE_POSTS);
    for (int32 Y = 0; Y < UC_PLANET_TILE_SIDE; ++Y)
        for (int32 X = 0; X < UC_PLANET_TILE_SIDE; ++X)
        {
            UcPlanetPost& Post = Posts[Y * UC_PLANET_TILE_SIDE + X];
            Post.height_mm = X % 2 ? 750 : 1250;
            const FVector Dir = SCPlanetLattice::PostDirection(Tile.face, Tile.level + 6, Tile.i * Quads + X - 1, Tile.j * Quads + Y - 1);
            const FVector Local = PostFrame.InverseTransformPositionNoScale(Dir * (RadiusM * 1000.0 + Post.height_mm));
            for (int32 I = 0; I < 3; ++I) Post.position_mm[I] = float(Local[I]);
        }

    FSCDerivedMesh Mesh;
    FUCPlanetTilePlacement Placement;
    FString Error;
    if (!TestTrue(TEXT("build a tile crossing a sea at 1 m"), UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, Mesh, Placement, Error, 1000)))
        return false;
    if (!TestEqual(TEXT("ground and sea sections"), Mesh.MaterialNames.Num(), 2)) return false;

    const FStaticMeshConstAttributes Attributes(Mesh.Description);
    const auto Colours = Attributes.GetVertexInstanceColors();
    const auto Positions = Attributes.GetVertexPositions();
    const auto Triangle = Mesh.Description.GetPolygonGroupTriangles(FPolygonGroupID(1))[0];
    const auto Corners = Mesh.Description.GetTriangleVertexInstances(Triangle);
    auto DepthM = [&](FVertexInstanceID Corner) {
        const FColor Colour = FLinearColor(Colours[Corner]).ToFColorSRGB();
        return (int32(Colour.R) * 256 + int32(Colour.G) - 32768) / 32.0;
    };
    TestEqual(TEXT("depth at the wet post"), DepthM(Corners[0]), 0.25);
    TestEqual(TEXT("the dry post keeps its signed depth"), DepthM(Corners[2]), -0.25);
    TestEqual(TEXT("depth interpolates to zero at the shore"), (DepthM(Corners[0]) + DepthM(Corners[2])) * 0.5, 0.0);
    const FVector Position = Placement.RelativeTransform.TransformPosition(FVector(Positions[Mesh.Description.GetVertexInstanceVertex(Corners[0])]));
    TestNearlyEqual(TEXT("sea lies on its body sphere within shoreline bias"), Position.Size(), 100000100.0, 3.0);
    const TUniquePtr<FSCPlainMeshData> Plain = FSCMeshes::BuildPlain(Mesh, Error);
    if (!TestNotNull(TEXT("build a plain shore mesh"), Plain.Get())) return false;
    UCPlanetSea::SetSectionFlags(*Plain);
    const auto& Sections = Plain->Render->LODResources[0].Sections;
    if (!TestEqual(TEXT("plain shore renders both sections"), Sections.Num(), 2)) return false;
    TestTrue(TEXT("land casts shadows onto water"), Sections[0].bCastShadow);
    TestFalse(TEXT("sea skirts cast no shadows onto water"), Sections[1].bCastShadow);

    Tile.height_range_mm[0] = Tile.height_range_mm[1] = -1000;
    for (UcPlanetPost& Post : Posts) Post.height_mm = -1000;
    if (!TestTrue(TEXT("build a submerged tile"), UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, Mesh, Placement, Error, 1000)))
        return false;
    TestEqual(TEXT("submerged tile's draw bound reaches the sea surface"), Placement.MaxHeightM, 1.0);
    for (FTriangleID Id : Mesh.Description.Triangles().GetElementIDs())
        if (!TestEqual(TEXT("a submerged tile draws only sea"), Mesh.Description.GetTrianglePolygonGroup(Id).GetValue(), 1))
            return false;
    return true;
}
#endif
