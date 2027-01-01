#include "Planet/UCPlanetTileMesh.h"
#include "Planet/UCPlanetSea.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/SCPlanetSelection.h"
#include "Planet/UCSky.h"
#include "SCSeaGpu.h"
#include "SCSeaShore.h"
#include "Materials/Material.h"
#if WITH_EDITOR
#include "Materials/MaterialEditorOnlyData.h"
#endif
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "RHIResources.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaShoreTest, "UnrealCitizen.Planet.SeaShore",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaShoreTest::RunTest(const FString&)
{
    using namespace SCSeaShore;
    TestEqual(TEXT("deep swell amplitude is unchanged"), WaveAmplitude(20.f, 16.f), 1.f);
    TestTrue(TEXT("waves are lower in a metre of water"), WaveAmplitude(1.f, 16.f) < 0.4f);
    TestEqual(TEXT("the swell vanishes at the waterline"), WaveAmplitude(0.f, 16.f), 0.f);
    TestTrue(TEXT("waves accumulate phase as depth falls"), PhaseShift(0.6f, 0.04f) > PhaseShift(5.f, 0.04f));
    const FLimits Calm = Limits(0.f, 0.f, 0.03f, 0.4f, 0.9f, 12.f);
    const FLimits Breeze = Limits(10.f, 1.8f, 0.03f, 0.4f, 0.9f, 12.f);
    TestTrue(TEXT("calm run-up is centimetres high"), Calm.RunupM >= 0.02f && Calm.RunupM <= 0.08f);
    TestTrue(TEXT("breeze surf covers 30 to 60 m on a gentle slope"), Breeze.SurfM >= 30.f && Breeze.SurfM <= 60.f);
    TestTrue(TEXT("wet sand extends past the current sheet"), Breeze.WetM > Breeze.RunupM);
    TestTrue(TEXT("wet sand dries below the highest previous run-up"),
        Breeze.WetM < Limits(10.f, 1.8f, 0.03f, 0.9f, 0.9f, 0.f).RunupM);
    const FLimits Rock = Limits(10.f, 1.8f, 0.35f, 0.4f, 0.9f, 12.f);
    TestEqual(TEXT("rocks have no run-up"), Rock.RunupM, 0.f);
    TestEqual(TEXT("rocks have no wet beach"), Rock.WetM, 0.f);

    const FVector PositionM(1000000.0, 0.0, 0.0);
    float HighestSwash = 0.f;
    float HighestBreaker = 0.f;
    for (int32 I = 0; I < 128; ++I)
    {
        const float Time = I * 0.05f;
        const float Swash = Elevation(PositionM, -0.07f, 0.03f, 10.f, 1.8f, Time);
        HighestSwash = FMath::Max(HighestSwash, Swash);
        HighestBreaker = FMath::Max(HighestBreaker, Elevation(PositionM, 0.9f, 0.03f, 10.f, 1.8f, Time));
        TestNearlyEqual(TEXT("moving surface is continuous at the still-water line"),
            Elevation(PositionM, -0.0001f, 0.03f, 10.f, 1.8f, Time),
            Elevation(PositionM, 0.0001f, 0.03f, 10.f, 1.8f, Time), 0.001f);
    }
    TestTrue(TEXT("the film covers dry sand during run-up"), HighestSwash > 0.07f);
    TestTrue(TEXT("a breaking crest stands above the former depth cap"), HighestBreaker > 0.55f * 0.9f);
    TestEqual(TEXT("no sea lift on dry rock"), Elevation(PositionM, -0.07f, 0.35f, 10.f, 1.8f, 2.f), 0.f);

    constexpr float SampleM = 0.5f;
    constexpr float BeachSlope = 0.03f;
    for (float WindMps : {5.f, 10.f, 15.f})
        for (float DepthM : {0.35f, 1.2f, 3.5f})
        {
            const auto Surface = [&](float X, float Y)
            {
                const FVector Point = PositionM + FVector(0, X, Y);
                return Point + UCPlanetSea::EvaluateWave(Point, DepthM + X * BeachSlope, 25.f, 2, 4139, 731,
                    FVector::YAxisVector, WindMps, UCPlanetSea::DefaultFadeStartM, UCPlanetSea::DefaultFadeEndM,
                    FVector::YAxisVector * BeachSlope);
            };
            const FVector Reference = Surface(0, 0);
            const FVector DX = (Surface(SampleM, 0) - Reference) / SampleM;
            const FVector DY = (Surface(0, SampleM) - Reference) / SampleM;
            const double Determinant = DX.Y * DY.Z - DX.Z * DY.Y;
            TestNearlyEqual(TEXT("the breaking surface keeps its horizontal chart"), Determinant, 1.0, 0.0001);
        }

    FSCSeaShorePatch Chart;
    constexpr int32 Half = FSCSeaShorePatch::Side / 2;
    const auto BuildChart = [&](bool bChannel)
    {
        Chart.DepthExposure.Reset();
        for (int32 Y = -Half; Y <= Half; ++Y)
            for (int32 X = -Half; X <= Half; ++X)
            {
                const float Distance = X * FSCSeaShorePatch::StepM;
                const float Depth = 0.03f * (bChannel ? FMath::Min(Distance, 24.f - Distance) : Distance);
                Chart.DepthExposure.Emplace(Depth, 1.f);
            }
        Chart.BuildExposure();
    };
    BuildChart(false);
    TestTrue(TEXT("an open beach admits incoming waves"), Chart.ExposureAt(FVector::ZeroVector) > 0.9f);
    BuildChart(true);
    TestTrue(TEXT("an opposing bank shelters the channel"), Chart.ExposureAt(FVector::ZeroVector) < 0.1f);
    for (int32 Y = -Half; Y <= Half; ++Y)
        for (int32 X = -Half; X <= Half; ++X)
            Chart.DepthExposure[(Y + Half) * FSCSeaShorePatch::Side + X + Half] =
                FVector2f(2.f - 0.06f * FMath::Abs(X * FSCSeaShorePatch::StepM), 1.f);
    Chart.BuildExposure();
    TestTrue(TEXT("submerged shoulders also shelter the channel"), Chart.ExposureAt(FVector::ZeroVector) < 0.2f);
    return true;
}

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
            Post.record[X % 2 ? 3 : 2] = 255;
            const FVector Dir = SCPlanetLattice::PostDirection(Tile.face, Tile.level + 6, Tile.i * Quads + X - 1, Tile.j * Quads + Y - 1);
            const FVector Local = PostFrame.InverseTransformPositionNoScale(Dir * (RadiusM * 1000.0 + Post.height_mm));
            for (int32 I = 0; I < 3; ++I) Post.position_mm[I] = float(Local[I]);
        }

    FSCDerivedMesh Mesh;
    FUCPlanetTilePlacement Placement;
    FString Error;
    if (!TestTrue(TEXT("build a tile crossing a sea at 1 m"), UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, Mesh, Placement, Error, 1000)))
        return false;
    if (!TestEqual(TEXT("ground, sea surface and sea skirt slots"), Mesh.MaterialNames.Num(), 3)) return false;

    const FStaticMeshConstAttributes Attributes(Mesh.Description);
    const auto UVs = Attributes.GetVertexInstanceUVs();
    const auto Positions = Attributes.GetVertexPositions();
    const auto Triangle = Mesh.Description.GetPolygonGroupTriangles(FPolygonGroupID(1))[0];
    const auto Corners = Mesh.Description.GetTriangleVertexInstances(Triangle);
    auto DepthM = [&](FVertexInstanceID Corner) {
        return double(UVs.Get(Corner, 3).X);
    };
    TestEqual(TEXT("depth at the wet post"), DepthM(Corners[0]), 0.25);
    TestEqual(TEXT("the dry post keeps its signed depth"), DepthM(Corners[2]), -0.25);
    TestEqual(TEXT("depth interpolates to zero at the shore"), (DepthM(Corners[0]) + DepthM(Corners[2])) * 0.5, 0.0);
    const FVector Position = Placement.RelativeTransform.TransformPosition(FVector(Positions[Mesh.Description.GetVertexInstanceVertex(Corners[0])]));
    TestNearlyEqual(TEXT("sea lies on its body sphere within shoreline bias"), Position.Size(), 100000100.0, 3.0);
    const TUniquePtr<FSCPlainMeshData> Plain = FSCMeshes::BuildPlain(Mesh, Error);
    if (!TestNotNull(TEXT("build a plain shore mesh"), Plain.Get())) return false;
    const auto& Sections = Plain->Render->LODResources[0].Sections;
    if (!TestEqual(TEXT("plain shore renders all three sections"), Sections.Num(), 3)) return false;
    TestTrue(TEXT("land casts shadows onto water"), Sections[0].bCastShadow);
    TestFalse(TEXT("sea surface stays out of shadow maps"), Sections[1].bCastShadow);
    TestEqual(TEXT("the sea surface has only grid triangles"), Sections[1].NumTriangles, uint32(2 * Quads * Quads));
    TestFalse(TEXT("sea skirts cast no shadows onto water"), Sections[2].bCastShadow);
#if RHI_RAYTRACING && WITH_EDITOR
    if (!TestNotNull(TEXT("plain shore has a ray-tracing proxy"), Plain->Render->RayTracingProxy)) return false;
    FRayTracingGeometryInitializer PlainRayTracing;
    Plain->Render->RayTracingProxy->LODs[0].SetupRayTracingGeometryInitializer(PlainRayTracing, {}, NAME_None);
    uint32 PlainRayTracingTriangles = 0;
    for (const auto& Segment : PlainRayTracing.Segments)
        if (Segment.bEnabled) PlainRayTracingTriangles += Segment.NumPrimitives;
    TestEqual(TEXT("plain shore includes only land in the ray-tracing proxy"), PlainRayTracingTriangles, Sections[0].NumTriangles);
#endif

#if WITH_EDITOR || SC_WITH_MESH_BUILDER
    // Verify the Nanite build path keeps the same 3 slots, sea shadow exclusion,
    // and the tile's bottom colours.
    FSCMeshes::PrepareNaniteBuilder();
    FSCDerivedMesh NaniteShore;
    FUCPlanetTilePlacement NanitePlacement;
    if (!TestTrue(TEXT("describe a Nanite shore tile"),
                  UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, NaniteShore, NanitePlacement, Error, 1000, true)))
        return false;
    TestTrue(TEXT("Nanite shore tile enables Nanite"), NaniteShore.bEnableNanite);
    TestTrue(TEXT("Nanite shore marks both sea slots non-shadow-casting"),
        NaniteShore.NoShadowSlots.Contains(1) && NaniteShore.NoShadowSlots.Contains(2));
    FSCNaniteBuildCheck NaniteCheck;
    if (!TestTrue(TEXT("build Nanite shore tile: ") + Error,
                  FSCMeshes::BuildNaniteForGate(NaniteShore, TEXT("SeaDepthNaniteShore"), NaniteCheck, Error)))
        return false;
    if (TestEqual(TEXT("Nanite shore keeps all 3 sections"), NaniteCheck.SectionCastShadows.Num(), 3))
    {
        TestTrue(TEXT("Nanite land section casts shadows"), NaniteCheck.SectionCastShadows[0]);
        TestFalse(TEXT("Nanite sea surface stays out of shadow maps"), NaniteCheck.SectionCastShadows[1]);
        TestFalse(TEXT("Nanite sea skirt stays out of shadow maps"), NaniteCheck.SectionCastShadows[2]);
    }
    TestEqual(TEXT("Nanite shore kept all triangles including sea skirts"),
              NaniteCheck.NumKeptTriangles, NaniteCheck.NumSourceTriangles);
#if RHI_RAYTRACING
    if (TestEqual(TEXT("Nanite shore has one enabled ray-tracing segment"), NaniteCheck.RayTracingMaterialSlots.Num(), 1))
        TestEqual(TEXT("Nanite shore keeps the land segment"), NaniteCheck.RayTracingMaterialSlots[0], 0);
#endif
    TestEqual(TEXT("Nanite shore preserves vertex colours for every corner"),
              NaniteCheck.InputColors.Num(), NaniteCheck.InputPositions.Num());
    TestTrue(TEXT("Nanite shore carries both sand and rock weights"),
        NaniteCheck.InputColors.Contains(FColor(0, 0, 0, 255)) &&
        NaniteCheck.InputColors.Contains(FColor(0, 0, 255, 0)));
#endif

    FSCDerivedMesh Apron;
    TestTrue(TEXT("build the dry tile next to the still-water line"),
        UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, Apron, Placement, Error, 0));
    TestEqual(TEXT("the run-up has a sea surface on the dry tile"), Apron.MaterialNames.Num(), 3);

    Tile.height_range_mm[0] = Tile.height_range_mm[1] = -1000;
    for (UcPlanetPost& Post : Posts) Post.height_mm = -1000;
    if (!TestTrue(TEXT("build a submerged tile"), UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, Mesh, Placement, Error, 1000)))
        return false;
    TestEqual(TEXT("submerged tile's draw bound reaches the sea surface"), Placement.MaxHeightM, 1.0);
    for (FTriangleID Id : Mesh.Description.Triangles().GetElementIDs())
        if (!TestTrue(TEXT("a submerged tile has no ground triangles"), Mesh.Description.GetTrianglePolygonGroup(Id).GetValue() != 0))
            return false;
    const TUniquePtr<FSCPlainMeshData> Ocean = FSCMeshes::BuildPlain(Mesh, Error);
    if (!TestNotNull(TEXT("build a plain open ocean tile"), Ocean.Get())) return false;
    const auto& OceanSections = Ocean->Render->LODResources[0].Sections;
    TestEqual(TEXT("ocean draws surface and skirt only"), OceanSections.Num(), 2);
    if (OceanSections.Num() == 2)
    {
        TestFalse(TEXT("open water stays out of shadow maps"), OceanSections[0].bCastShadow);
        TestFalse(TEXT("its skirts remain out of shadow maps"), OceanSections[1].bCastShadow);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaPhaseTest, "UnrealCitizen.Planet.SeaPhase",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaPhaseTest::RunTest(const FString&)
{
    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    constexpr double RadiusM = 1000000.0;
    constexpr double CellCm = 25600.0;
    TArray<UcPlanetPost> Posts;
    Posts.SetNumZeroed(UC_PLANET_TILE_POSTS);

    for (const FSCPlanetNode Node : {FSCPlanetNode{0, 10, 527, 643}, FSCPlanetNode{0, 10, 1023, 643}})
    {
        const FSCPlanetNode Neighbour = SCPlanetLattice::StepNode(Node, 1, 0);
        const FVector Up = SCPlanetLattice::PostDirection(Node.Face, Node.Level + 6, (Node.I + 1) * Quads, Node.J * Quads + Quads / 2);
        const FVector SharedPoint = Up * (RadiusM * 100.0 - UCPlanetSea::SurfaceBiasCm);
        for (const FSCPlanetNode TileNode : {Node, Neighbour, Neighbour.Parent()})
        {
            UcPlanetTile Tile = UCSim::Record<UcPlanetTile>();
            Tile.face = TileNode.Face;
            Tile.level = TileNode.Level;
            Tile.i = TileNode.I;
            Tile.j = TileNode.J;
            const FVector Radial = SCPlanetLattice::NodeCenterDirection(TileNode);
            const FTransform Placement(FRotationMatrix::MakeFromZ(Radial).ToQuat(), Radial * RadiusM * 100.0);
            FSCDerivedMesh Mesh;
            UCPlanetSea::Append(Tile, Posts, RadiusM, 0, Placement, Mesh);
            const FStaticMeshConstAttributes Attributes(Mesh.Description);
            const auto Positions = Attributes.GetVertexPositions();
            const auto UVs = Attributes.GetVertexInstanceUVs();

            bool bFound = false;
            bool bSkirtOverlaps = false;
            for (const FVertexInstanceID Corner : Mesh.Description.VertexInstances().GetElementIDs())
            {
                const FVector Position = Placement.TransformPosition(FVector(Positions[Mesh.Description.GetVertexInstanceVertex(Corner)]));
                const FVector2f LocalXY = UVs.Get(Corner, 0);
                const FVector2f LocalZCellZ = UVs.Get(Corner, 1);
                const FVector2f CellXY = UVs.Get(Corner, 2);
                const FVector Local(LocalXY.X, LocalXY.Y, LocalZCellZ.X);
                const FVector Cell(CellXY.X, CellXY.Y, LocalZCellZ.Y);
                const FVector WavePoint = (Cell + Local) * CellCm;
                if (Position.Equals(SharedPoint, 0.1))
                {
                    TestTrue(TEXT("split wave coordinates reconstruct the same point across tiles, levels and faces"),
                             WavePoint.Equals(SharedPoint, 0.1));
                    bFound = true;
                }
                else if (WavePoint.Equals(SharedPoint, 0.1))
                {
                    const FVector Outward = FVector::VectorPlaneProject(SharedPoint - Placement.GetLocation(), Up).GetSafeNormal();
                    bSkirtOverlaps = FVector::DotProduct(Position - SharedPoint, Outward) > 1.0;
                }
            }
            TestTrue(TEXT("the neighbour has the shared sea post"), bFound);
            TestTrue(TEXT("the skirt overlaps the neighbour and keeps the surface wave phase"), bSkirtOverlaps);
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaWavesTest, "UnrealCitizen.Planet.SeaWaves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaWavesTest::RunTest(const FString&)
{
    UMaterialInstanceDynamic* Sea = UCPlanetSea::CreateMaterial(*GetTransientPackage());
    if (!TestNotNull(TEXT("load the sea master"), Sea)) return false;
    TestTrue(TEXT("sea master supports Nanite"), Sea->GetMaterial()->GetUsageByFlag(MATUSAGE_Nanite));
    TestTrue(TEXT("sea master expands WPO bounds"),
        Sea->GetMaterial()->MaxWorldPositionOffsetDisplacement >= UCPlanetSea::MaxWpoDisplacementCm - 1.f);
#if WITH_EDITOR
    TestTrue(TEXT("sea master connects WPO"), Sea->GetMaterial()->GetEditorOnlyData()->WorldPositionOffset.IsConnected());
#endif
    for (const TCHAR* Name : {TEXT("WaveDisplacement"), TEXT("PrevWaveDisplacement"), TEXT("WaveSurface"),
        TEXT("WaveBreaking"), TEXT("WaveFoamMap"), TEXT("WaveBubbles")})
    {
        UTexture* Texture = nullptr;
        TestTrue(FString::Printf(TEXT("sea master has texture %ls"), Name),
            Sea->GetTextureParameterValue(FHashedMaterialParameterInfo(Name), Texture));
    }

    constexpr uint64 Seed = 4139;
    constexpr uint64 Tick = 731;
    const FVector Position = FVector(0.73, 0.21, 0.42).GetSafeNormal() * 1000000.0;
    const FVector Wind = UCSky::DefaultWind().Direction;
    float Start[UCPlanetSea::WpoBandCount], End[UCPlanetSea::WpoBandCount];
    UCPlanetSea::WpoFadeRanges(1000000.0, 15, Start, End);
    for (int32 Band = 0; Band < UCPlanetSea::WpoBandCount; ++Band)
    {
        TestEqual(TEXT("large body preserves the fade limit"), End[Band], UCPlanetSea::DefaultFadeEndM[Band]);
        const FVector Inner = UCPlanetSea::EvaluateWave(Position, 50.f, End[Band], Band + 1, Seed, Tick, Wind, 18.f, Start, End);
        const FVector Outer = UCPlanetSea::EvaluateWave(Position, 50.f, End[Band], Band, Seed, Tick, Wind, 18.f, Start, End);
        TestTrue(TEXT("displacement agrees across the tier boundary"), Inner.Equals(Outer, 1e-5));
    }
    const FVector Wpo = UCPlanetSea::EvaluateWave(Position, 50.f, 10.f, 3, Seed, Tick, Wind, 18.f, Start, End);
    TestTrue(TEXT("near waves displace the surface"), Wpo.Size() > 0.01);
    TestTrue(TEXT("displacement stays inside the material bound"), Wpo.Size() <= UCPlanetSea::MaxWpoDisplacementCm * 0.01);
    const FVector Shallow = UCPlanetSea::EvaluateWave(Position, 0.12f, 10.f, 3, Seed, Tick, Wind, 18.f, Start, End);
    TestTrue(TEXT("vertical displacement respects the shoreline depth"), FMath::Abs(FVector::DotProduct(Shallow, Position.GetSafeNormal())) <= 0.55 * 0.12);
    UCPlanetSea::WpoFadeRanges(100000.0, 12, Start, End);
    TestTrue(TEXT("small bodies shrink the finest fade"), End[2] < UCPlanetSea::DefaultFadeEndM[2]);
    return !HasAnyErrors();
}
#endif
