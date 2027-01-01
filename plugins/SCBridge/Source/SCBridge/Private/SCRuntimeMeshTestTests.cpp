// SCBridge.RuntimeMesh.* (WP-W9 pull request B): the command's options, its planet tile and its rings without a world
// or a GPU, in the editor and in the staged Development game both. The Nanite build itself is SCRuntimeMeshTests.cpp
// of module SCMeshBuilder, which only a game loads; the nightly gate `runtime-mesh` runs the two files' tests together.
#include "CoreMinimal.h"
#include "Algo/Count.h"
#include "Components/DirectionalLightComponent.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "SCRuntimeMeshTest.h"
#include "StaticMeshAttributes.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
// No renderer's, and no game's either: the same test runs in the editor (-nullrhi) and in the game (the gate).
const EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshSunTest, "SCBridge.RuntimeMesh.Sun", TestFlags)
bool FSCRuntimeMeshSunTest::RunTest(const FString&)
{
    auto* Light = NewObject<UDirectionalLightComponent>();
    const FRotator Original(-32.0, 20.0, 0.0);
    Light->SetWorldRotation(Original);
    SCRuntimeMeshTest::FSunTurn Sun;
    Sun.Take(*Light);
    Light->SetWorldRotation(FRotator(-45.0, 70.0, 0.0));
    Sun.Restore();
    TestTrue(TEXT("ending the rings returns the level sun to its original rotation"), Light->GetComponentRotation().Equals(Original));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshOptionsTest, "SCBridge.RuntimeMesh.Options", TestFlags)
bool FSCRuntimeMeshOptionsTest::RunTest(const FString&)
{
    using namespace SCRuntimeMeshTest;
    // The line that M3's table runs (WP-W9 section 4): every option this pull request adds, on one line.
    FOptions Options;
    FString Refusal;
    TestTrue(TEXT("the M3 run line parses"),
        Parse({TEXT("tiles"), TEXT("count=500"), TEXT("workers=16"), TEXT("tile=planet"), TEXT("sections=2"), TEXT("collision=0"),
            TEXT("camera=300")}, Options, Refusal));
    TestEqual(TEXT("count"), Options.Count, 500);
    TestEqual(TEXT("workers"), Options.Workers, 16);
    TestTrue(TEXT("a planet tile"), Options.bPlanet);
    TestEqual(TEXT("the sea section"), Options.Sections, 2);
    TestFalse(TEXT("no collision"), Options.bCollision);
    TestEqual(TEXT("planet log names the unused mesh options"), FString(Options.IgnoredMeshOptions()),
        FString(TEXT("collision,cards,fallback,field")));
    TestTrue(TEXT("the camera's speed"), FMath::IsNearlyEqual(Options.CameraMps, 300.0));

    // Without the new options the command does what it did before (WP-U7).
    FOptions Bare;
    TestTrue(TEXT("a bare tiles run parses"), Parse({TEXT("tiles")}, Bare, Refusal));
    TestEqual(TEXT("500 tiles by default"), Bare.Count, 500);
    TestFalse(TEXT("no planet tile"), Bare.bPlanet);
    TestEqual(TEXT("bare mesh log lists no ignored options"), FString(Bare.IgnoredMeshOptions()), FString());
    TestTrue(TEXT("collision on by default"), Bare.bCollision);
    TestTrue(TEXT("no camera"), Bare.CameraMps == 0.0);
    TestTrue(TEXT("a bare tile parses"), Parse({TEXT("tile")}, Bare, Refusal));
    TestEqual(TEXT("a bare tile stays one section"), Bare.Sections, 1);

    // An unknown option refuses in one line, and a value the command cannot read does too.
    FOptions Refused;
    TestFalse(TEXT("an unknown option refuses"), Parse({TEXT("tiles"), TEXT("foo=1")}, Refused, Refusal));
    TestTrue(TEXT("with a reason"), !Refusal.IsEmpty());
    TestFalse(TEXT("in one line"), Refusal.Contains(TEXT("\n")));
    TestFalse(TEXT("a bad speed refuses"), Parse({TEXT("tiles"), TEXT("camera=still")}, Refused, Refusal));
    TestFalse(TEXT("a bad tile refuses"), Parse({TEXT("tiles"), TEXT("tile=moon")}, Refused, Refusal));
    TestTrue(TEXT("rings takes a folder"), Parse({TEXT("rings"), TEXT("out=C:/x")}, Options, Refusal));
    TestEqual(TEXT("the folder"), Options.OutPath, FString(TEXT("C:/x")));
    TestFalse(TEXT("only rings writes"), Parse({TEXT("tiles"), TEXT("out=C:/x")}, Refused, Refusal));
    TestFalse(TEXT("a bare word refuses"), Parse({TEXT("tiles"), TEXT("planet")}, Refused, Refusal));

    // Plain mode (WP-W9 pull request C): accepted on tiles, rings and tile=planet; nonsense refuses in one line.
    const auto ExpectRefusal = [&](const TCHAR* What, const TArray<FString>& Args) {
        FOptions Bad;
        FString Why;
        TestFalse(What, Parse(Args, Bad, Why));
        TestTrue(FString::Printf(TEXT("%s: has a reason"), What), !Why.IsEmpty());
        TestFalse(FString::Printf(TEXT("%s: in one line"), What), Why.Contains(TEXT("\n")));
    };
    FOptions Plain;
    TestTrue(TEXT("tiles planet plain=1 parses"),
        Parse({TEXT("tiles"), TEXT("count=500"), TEXT("workers=16"), TEXT("tile=planet"), TEXT("sections=2"), TEXT("plain=1"), TEXT("camera=300")},
            Plain, Refusal));
    TestTrue(TEXT("plain mode on"), Plain.bPlain);
    TestTrue(TEXT("planet tile on"), Plain.bPlanet);
    TestFalse(TEXT("plain mode clears default collision"), Plain.bCollision);
    TestEqual(TEXT("sea section kept"), Plain.Sections, 2);
    TestTrue(TEXT("tiles planet collision=0 plain=1 parses"),
        Parse({TEXT("tiles"), TEXT("tile=planet"), TEXT("collision=0"), TEXT("plain=1")}, Plain, Refusal));
    TestTrue(TEXT("plain mode on with collision=0"), Plain.bPlain);
    TestTrue(TEXT("tiles bare plain=1 parses"), Parse({TEXT("tiles"), TEXT("plain=1")}, Plain, Refusal));
    TestTrue(TEXT("bare plain"), Plain.bPlain && !Plain.bPlanet);
    TestTrue(TEXT("tile planet plain=1 parses"), Parse({TEXT("tile"), TEXT("tile=planet"), TEXT("plain=1")}, Plain, Refusal));
    TestTrue(TEXT("single planet plain"), Plain.bPlain && Plain.bPlanet);
    TestTrue(TEXT("rings plain=1 parses"), Parse({TEXT("rings"), TEXT("plain=1"), TEXT("out=C:/x")}, Plain, Refusal));
    TestTrue(TEXT("rings plain"), Plain.bPlain && Plain.Kind == EKind::Rings);
    TestTrue(TEXT("plain=0 keeps Nanite mode"), Parse({TEXT("tiles"), TEXT("tile=planet"), TEXT("plain=0")}, Plain, Refusal));
    TestFalse(TEXT("plain=0 off"), Plain.bPlain);

    TArray<FJob> PlainJobs;
    Parse({TEXT("tiles"), TEXT("count=4"), TEXT("tile=planet"), TEXT("plain=1")}, Plain, Refusal);
    MakeJobs(Plain, PlainJobs);
    TestEqual(TEXT("plain planet MakeJobs builds four planet jobs"), PlainJobs.Num(), 4);
    TestTrue(TEXT("plain planet job is planet"), PlainJobs.Num() == 4 && PlainJobs[0].IsPlanet());

    ExpectRefusal(TEXT("plain=2 refuses"), {TEXT("tiles"), TEXT("plain=2")});
    ExpectRefusal(TEXT("plain=yes refuses"), {TEXT("tiles"), TEXT("plain=yes")});
    ExpectRefusal(TEXT("ring plain=1 refuses"), {TEXT("ring"), TEXT("plain=1")});
    ExpectRefusal(TEXT("sun plain=1 refuses"), {TEXT("sun"), TEXT("plain=1")});
    ExpectRefusal(TEXT("clear plain=1 refuses"), {TEXT("clear"), TEXT("plain=1")});
    ExpectRefusal(TEXT("plain=1 cards=1 refuses"), {TEXT("tiles"), TEXT("plain=1"), TEXT("cards=1")});
    ExpectRefusal(TEXT("cards=1 plain=1 refuses"), {TEXT("tiles"), TEXT("cards=1"), TEXT("plain=1")});
    ExpectRefusal(TEXT("plain=1 field=63 refuses"), {TEXT("tiles"), TEXT("plain=1"), TEXT("field=63")});
    ExpectRefusal(TEXT("plain=1 fallback=0.5 refuses"), {TEXT("tiles"), TEXT("plain=1"), TEXT("fallback=0.5")});
    ExpectRefusal(TEXT("plain=1 collision=1 refuses"), {TEXT("tiles"), TEXT("plain=1"), TEXT("collision=1")});
    ExpectRefusal(TEXT("collision=1 plain=1 refuses"), {TEXT("tiles"), TEXT("collision=1"), TEXT("plain=1")});
    return !HasAnyErrors();
}

// A planet tile of the command (WP-W9 section 4): 8,704 triangles — the 8,192 of the 64-quad grid and 512 of the skirt
// around it — three UV pairs and vertex colours, its heights any smooth function, uc-planet not linked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshPlanetTileTest, "SCBridge.RuntimeMesh.PlanetTile", TestFlags)
bool FSCRuntimeMeshPlanetTileTest::RunTest(const FString&)
{
    using namespace SCRuntimeMeshTest;
    FPlanetTile Tile;
    Tile.TileX = 3;
    Tile.TileY = -7;
    FSCDerivedMesh Mesh;
    FString Error;
    if (!TestTrue(*Error, DescribePlanetTile(Tile, Mesh, Error))) return false;
    TestEqual(TEXT("triangles with the skirt"), Mesh.Description.Triangles().Num(), 8704);
    const FStaticMeshConstAttributes Attributes(Mesh.Description);
    TestEqual(TEXT("three UV pairs"), Attributes.GetVertexInstanceUVs().GetNumChannels(), 3);

    const auto Colors = Attributes.GetVertexInstanceColors();
    const auto UVs = Attributes.GetVertexInstanceUVs();
    FVertexInstanceID First, Last;
    bool bFirst = true;
    for (const FVertexInstanceID Corner : Mesh.Description.VertexInstances().GetElementIDs())
    {
        if (bFirst)
        {
            First = Corner;
            bFirst = false;
        }
        Last = Corner;
    }
    // The vertex colour: the four layers' shares, smooth, different from place to place, each a share.
    const FVector4f FirstColour = Colors[First], LastColour = Colors[Last];
    const auto InUnit = [](const FVector4f& V) {
        return V.X >= 0.f && V.X <= 1.f && V.Y >= 0.f && V.Y <= 1.f && V.Z >= 0.f && V.Z <= 1.f && V.W >= 0.f && V.W <= 1.f;
    };
    TestTrue(TEXT("the shares vary over the tile"), !FirstColour.Equals(LastColour, 0.01f));
    TestTrue(TEXT("each is a share"), InUnit(FirstColour));
    // UV0 in metres from the tile's centre (SCTerrainTile.bUV0FromCentre, WP-W9 section 5.3): the same on every lattice
    // cell, the first post a whole half tile from the centre.
    TestNearlyEqual(TEXT("UV0 from the centre, X"), UVs.Get(First, 0).X, -24.f, 0.01f);
    TestNearlyEqual(TEXT("UV0 from the centre, Y"), UVs.Get(First, 0).Y, -24.f, 0.01f);

    // The optional second section (section 5.6's stand-in): the tile's grid again, at its sea level.
    Tile.bSea = true;
    FSCDerivedMesh Sea;
    if (!TestTrue(*Error, DescribePlanetTile(Tile, Sea, Error))) return false;
    TestEqual(TEXT("the sea adds a section"), Sea.Description.PolygonGroups().Num(), 2);
    TestEqual(TEXT("the sea is the tile's grid"), Sea.Description.Triangles().Num(), 8704 + 8192);
    TestEqual(TEXT("a material for each section"), Sea.MaterialNames.Num(), 2);
    return !HasAnyErrors();
}

// `rings` (WP-W9 section 4): eleven levels of tiles, each twice as wide as the one before, that cover the ground once and
// meet along their edges, so that its views show ground and not gaps, steps or two surfaces in one place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshRingsTest, "SCBridge.RuntimeMesh.Rings", TestFlags)
bool FSCRuntimeMeshRingsTest::RunTest(const FString&)
{
    using namespace SCRuntimeMeshTest;
    TArray<FPlacedTile> Tiles;
    RingsTiles(Tiles);
    TestEqual(TEXT("495 tiles"), Tiles.Num(), RingTiles);
    TArray<int32> Counts;
    Counts.SetNumZeroed(RingLevels);
    for (const FPlacedTile& Tile : Tiles)
    {
        ++Counts[Tile.Level];
        TestTrue(TEXT("as wide as its level, and as tall"), Tile.Place.GetScale3D().Equals(FVector(double(1 << Tile.Level))));
    }
    TestEqual(TEXT("the middle"), Counts[0], 60);
    for (int32 Level = 1; Level < RingLevels - 1; ++Level) TestEqual(FString::Printf(TEXT("level %d"), Level), Counts[Level], 45);
    TestEqual(TEXT("the widest ring, without what lies far behind the camera"), Counts[RingLevels - 1], 30);

    // Every place from the middle to 196 km ahead has one tile, whatever the ring. Places on a spiral, none on an edge.
    int32 Wrong = 0;
    const double EdgeCm = PlanetTileMm / 10.0;
    for (int32 I = 0; I < 4000; ++I)
    {
        const double Reach = 1000.0 * FMath::Exp(I * 0.0025), Angle = UE_DOUBLE_HALF_PI * FMath::Sin(2.4 * I + 1.0);
        const FVector2D At(FMath::Min(Reach * FMath::Cos(Angle), 4095.9 * EdgeCm), FMath::Clamp(Reach * FMath::Sin(Angle), -2047.9 * EdgeCm, 4095.9 * EdgeCm));
        const int32 Over = Algo::CountIf(Tiles, [&](const FPlacedTile& Tile) {
            const FVector Off = Tile.Place.GetTranslation(), Half = Tile.Place.GetScale3D() * EdgeCm / 2.0;
            return FMath::Abs(At.X - Off.X) < Half.X && FMath::Abs(At.Y - Off.Y) < Half.Y;
        });
        Wrong += Over != 1;
    }
    TestEqual(TEXT("places without a tile or with two"), Wrong, 0);

    // Two tiles of one level share the heights of their common edge, and the ground has relief.
    FPlanetTile Left, Right;
    Left.Level = Right.Level = 7;
    Left.TileX = 2;
    Right.TileX = 3;
    FSCDerivedMesh A, B;
    FString Error;
    if (!TestTrue(*Error, DescribePlanetTile(Left, A, Error) && DescribePlanetTile(Right, B, Error))) return false;
    const auto PA = FStaticMeshConstAttributes(A.Description).GetVertexPositions(), PB = FStaticMeshConstAttributes(B.Description).GetVertexPositions();
    float Apart = 0, Low = MAX_flt, High = -MAX_flt;
    for (int32 Row = 0; Row <= PlanetQuads; ++Row) // the first vertices are the posts, X first
    {
        const float Mine = PA[FVertexID(Row * (PlanetQuads + 1) + PlanetQuads)].Z, Theirs = PB[FVertexID(Row * (PlanetQuads + 1))].Z;
        Apart = FMath::Max(Apart, FMath::Abs(Mine - Theirs));
        Low = FMath::Min(Low, Mine);
        High = FMath::Max(High, Mine);
    }
    TestNearlyEqual(TEXT("neighbours meet"), Apart, 0.f, 0.001f);
    TestTrue(TEXT("a hundred metres of relief along one edge of 6 km"), (High - Low) * 128.f > 10000.f);
    TestNearlyEqual(TEXT("the camera stands over height zero"), float(RingHeightM(0, 0, 0)), 0.f, 0.001f);
    return !HasAnyErrors();
}

// `ring` builds its 102,400-triangle ribbed ring in the requested sections, and bare `tiles` builds each cell's own tile
// so neighbours differ in relief and meet along their shared edge (WP-U7).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshBareJobsTest, "SCBridge.RuntimeMesh.BareJobs", TestFlags)
bool FSCRuntimeMeshBareJobsTest::RunTest(const FString&)
{
    using namespace SCRuntimeMeshTest;
    FOptions RingOptions;
    FString Refusal;
    if (!TestTrue(TEXT("ring parses"), Parse({TEXT("ring"), TEXT("sections=6")}, RingOptions, Refusal))) return false;
    TArray<FJob> RingJobs;
    MakeJobs(RingOptions, RingJobs);
    if (!TestEqual(TEXT("one ring job"), RingJobs.Num(), 1)) return false;
    TestFalse(TEXT("ring is not a planet tile"), RingJobs[0].IsPlanet());
    TestEqual(TEXT("six materials for six sections"), RingJobs[0].Materials, 6);
    const FBareMesh RingMesh = BuildBareMesh(RingJobs[0]);
    TestEqual(TEXT("ring name"), RingMesh.Name, FString(TEXT("Ring")));
    TestEqual(TEXT("ring triangles"), RingMesh.Indices.Num() / 3, 102400);
    if (!TestEqual(TEXT("ring sections"), RingMesh.Sections.Num(), 6)) return false;
    uint32 ExpectedFirst = 0;
    for (int32 Section = 0; Section < 6; ++Section)
    {
        TestEqual(FString::Printf(TEXT("section %d material"), Section), RingMesh.Sections[Section].Material, Section);
        TestEqual(FString::Printf(TEXT("section %d first index"), Section), RingMesh.Sections[Section].FirstIndex, ExpectedFirst);
        TestTrue(FString::Printf(TEXT("section %d has triangles"), Section), RingMesh.Sections[Section].Triangles > 0);
        ExpectedFirst += RingMesh.Sections[Section].Triangles * 3;
    }
    TestEqual(TEXT("sections cover every index"), ExpectedFirst, uint32(RingMesh.Indices.Num()));

    FOptions TileOptions;
    if (!TestTrue(TEXT("bare tiles parse"), Parse({TEXT("tiles"), TEXT("count=4")}, TileOptions, Refusal))) return false;
    TArray<FJob> TileJobs;
    MakeJobs(TileOptions, TileJobs);
    if (!TestEqual(TEXT("four bare tile jobs"), TileJobs.Num(), 4)) return false;
    TestEqual(TEXT("left job X"), TileJobs[0].TileX, -1);
    TestEqual(TEXT("right job X"), TileJobs[1].TileX, 0);
    TestEqual(TEXT("top job Y"), TileJobs[2].TileY, 0);
    TestEqual(TEXT("left and right share row"), TileJobs[0].TileY, TileJobs[1].TileY);
    TestEqual(TEXT("left and top share column"), TileJobs[0].TileX, TileJobs[2].TileX);
    const FBareMesh Left = BuildBareMesh(TileJobs[0]), Right = BuildBareMesh(TileJobs[1]), Top = BuildBareMesh(TileJobs[2]);
    TestEqual(TEXT("left tile name"), Left.Name, TileJobs[0].Name);
    TestEqual(TEXT("right tile name"), Right.Name, TileJobs[1].Name);
    TestEqual(TEXT("top tile name"), Top.Name, TileJobs[2].Name);
    TestEqual(TEXT("left tile triangles"), Left.Indices.Num() / 3, 8192);
    TestEqual(TEXT("right tile triangles"), Right.Indices.Num() / 3, 8192);
    TestEqual(TEXT("left tile section"), Left.Sections.Num(), 1);
    TestEqual(TEXT("right tile section"), Right.Sections.Num(), 1);

    float MaxDiffX = 0.f, MaxDiffY = 0.f;
    for (int32 K = 0; K < Left.Vertices.Position.Num(); ++K)
    {
        MaxDiffX = FMath::Max(MaxDiffX, FMath::Abs(Left.Vertices.Position[K].Z - Right.Vertices.Position[K].Z));
        MaxDiffY = FMath::Max(MaxDiffY, FMath::Abs(Left.Vertices.Position[K].Z - Top.Vertices.Position[K].Z));
    }
    TestTrue(TEXT("X neighbours differ"), MaxDiffX > 10.f);
    TestTrue(TEXT("Y neighbours differ"), MaxDiffY > 10.f);

    constexpr int32 Row = BareTileQuads + 1;
    double MaxGapX = 0.0, MaxGapY = 0.0;
    float MaxNormalDiff = 0.f;
    for (int32 K = 0; K <= BareTileQuads; ++K)
    {
        const int32 LeftEdge = K * Row + BareTileQuads, RightEdge = K * Row;
        MaxGapX = FMath::Max(MaxGapX, FVector::Dist(TileJobs[0].Place.TransformPosition(FVector(Left.Vertices.Position[LeftEdge])),
                                          TileJobs[1].Place.TransformPosition(FVector(Right.Vertices.Position[RightEdge]))));
        MaxNormalDiff = FMath::Max(MaxNormalDiff, (Left.Vertices.TangentZ[LeftEdge] - Right.Vertices.TangentZ[RightEdge]).Size());

        const int32 BottomEdge = BareTileQuads * Row + K, TopEdge = K;
        MaxGapY = FMath::Max(MaxGapY, FVector::Dist(TileJobs[0].Place.TransformPosition(FVector(Left.Vertices.Position[BottomEdge])),
                                          TileJobs[2].Place.TransformPosition(FVector(Top.Vertices.Position[TopEdge]))));
    }
    TestNearlyEqual(TEXT("X neighbours meet along their edge"), float(MaxGapX), 0.f, 0.01f);
    TestNearlyEqual(TEXT("X neighbours share edge normals"), MaxNormalDiff, 0.f, 0.001f);
    TestNearlyEqual(TEXT("Y neighbours meet along their edge"), float(MaxGapY), 0.f, 0.01f);
    return !HasAnyErrors();
}

// `r.Shadow.Virtual.Clipmap.LastLevel` is set for the rings run and put back (WP-W9 section 5.4).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshClipmapTest, "SCBridge.RuntimeMesh.Clipmap", TestFlags)
bool FSCRuntimeMeshClipmapTest::RunTest(const FString&)
{
    const TCHAR* const Name = TEXT("r.Shadow.Virtual.Clipmap.LastLevel");
    IConsoleVariable* const Var = IConsoleManager::Get().FindConsoleVariable(Name);
    if (!TestNotNull(TEXT("the engine's variable"), Var)) return false;
    const int32 Before = Var->GetInt();
    {
        SCRuntimeMeshTest::FScopedClipmapLastLevel Guard;
        FString Error;
        if (!TestTrue(*Error, Guard.Hold(SCRuntimeMeshTest::FScopedClipmapLastLevel::RingsLevel, Error))) return false;
        TestEqual(TEXT("25 for the run"), Var->GetInt(), SCRuntimeMeshTest::FScopedClipmapLastLevel::RingsLevel);
    }
    TestEqual(TEXT("put back"), Var->GetInt(), Before);
    return !HasAnyErrors();
}

// Pure RayTracingGeometry GPU stat accounting (WP-W9 pull request C review): a noisy baseline is subtracted per
// counted frame, late GPU results arriving after the last install are counted during the drain window, and frames
// after the drain window closes are ignored.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshBlasAccountingTest, "SCBridge.RuntimeMesh.BlasAccounting", TestFlags)
bool FSCRuntimeMeshBlasAccountingTest::RunTest(const FString&)
{
    using namespace SCRuntimeMeshTest;
    FBlasAccounting Acc;
    // 12 noisy baseline frames whose exact mean is 0.25 ms/frame.
    const double Noise[12] = {0.18, 0.32, 0.21, 0.29, 0.20, 0.30, 0.23, 0.27, 0.19, 0.31, 0.24, 0.26};
    for (double Sample : Noise) Acc.RecordFrame(Sample);

    Acc.BeginDuring();
    // 10 install frames containing 8 builds of 0.40 ms each on top of noisy baseline (same 0.25 ms mean over the
    // first 10 + DrainFrames = 26 measured frames, using paired symmetric offsets around 0.25).
    const double InstallNoise[10] = {0.20, 0.30, 0.22, 0.28, 0.24, 0.26, 0.19, 0.31, 0.21, 0.29};
    for (int32 I = 0; I < 10; ++I)
    {
        const double BuildsMs = I < 8 ? 0.40 : 0.0;
        Acc.RecordFrame(InstallNoise[I] + BuildsMs);
    }

    // Last tile installed: 2 late builds (0.80 ms total) arrive 3 EOP frames later inside the drain window.
    Acc.MarkLastInstall();
    TestFalse(TEXT("observer stays open while draining late GPU frames"), Acc.IsClosed());
    for (int32 D = 0; D < FBlasAccounting::DrainFrames; ++D)
    {
        const double PairedNoise = 0.25 + ((D % 2 == 0) ? -0.03 : 0.03);
        const double LateBuildsMs = (D == 2) ? 0.80 : 0.0;
        Acc.RecordFrame(PairedNoise + LateBuildsMs);
    }
    TestTrue(TEXT("observer closes once DrainFrames arrive"), Acc.IsClosed());

    // Subsequent scene/view frames after close must not pollute the result.
    Acc.RecordFrame(50.0);
    Acc.RecordFrame(25.0);

    const FBlasAccounting::FResult Result = Acc.Summarize(10);
    TestEqual(TEXT("baseline frames"), Result.BaselineFrames, 12);
    TestEqual(TEXT("measured frames include drain window"), Result.MeasuredFrames, 10 + FBlasAccounting::DrainFrames);
    TestTrue(TEXT("has baseline"), Result.bHasBaseline);
    TestFalse(TEXT("no build limit"), Result.bBuildLimitSet);
    TestTrue(TEXT("has per-tile estimate"), Result.bHasPerTile);
    TestNearlyEqual(TEXT("baseline ms per frame"), float(Result.BaselineMsPerFrame), 0.25f, 1e-4f);
    TestNearlyEqual(TEXT("net ms above baseline includes late builds"), float(Result.AboveBaselineMs), 4.00f, 1e-3f);
    TestNearlyEqual(TEXT("per-tile ms"), float(Result.PerTileMs), 0.40f, 1e-4f);
    TestEqual(TEXT("normal formatted line"), FBlasAccounting::Format(Result),
        FString(TEXT("rt_geometry_gpu: frames=26 baseline_ms_per_frame=0.250(12) raw_sum_ms=10.500 above_baseline_ms=4.000 per_tile_ms=0.400")));

    // Below-baseline jitter clamps cleanly at zero.
    FBlasAccounting Quiet;
    Quiet.RecordFrame(0.50);
    Quiet.BeginDuring();
    Quiet.RecordFrame(0.40);
    Quiet.Close();
    const FBlasAccounting::FResult QuietResult = Quiet.Summarize(4);
    TestNearlyEqual(TEXT("above-baseline clamps at zero"), float(QuietResult.AboveBaselineMs), 0.0f, 1e-6f);
    TestNearlyEqual(TEXT("per-tile clamps at zero"), float(QuietResult.PerTileMs), 0.0f, 1e-6f);

    // No baseline: prints baseline=none and per_tile_ms=n/a instead of subtracting zero.
    FBlasAccounting NoBaseline;
    NoBaseline.BeginDuring();
    NoBaseline.RecordFrame(1.25);
    NoBaseline.RecordFrame(0.75);
    NoBaseline.Close();
    const FBlasAccounting::FResult NoBaselineResult = NoBaseline.Summarize(4);
    TestFalse(TEXT("no baseline flag"), NoBaselineResult.bHasBaseline);
    TestFalse(TEXT("no per-tile without baseline"), NoBaselineResult.bHasPerTile);
    TestNearlyEqual(TEXT("no fake subtraction without baseline"), float(NoBaselineResult.AboveBaselineMs), 0.0f, 1e-6f);
    TestEqual(TEXT("no-baseline formatted line"), FBlasAccounting::Format(NoBaselineResult),
        FString(TEXT("rt_geometry_gpu: frames=2 baseline=none raw_sum_ms=2.000 per_tile_ms=n/a")));

    // Per-frame primitive build limit set (> 0): prints per_tile_ms=n/a (build limit set) without extending the drain.
    const FBlasAccounting::FResult LimitedResult = Acc.Summarize(10, /*MaxBuiltPrimitivesPerFrame*/ 50000);
    TestTrue(TEXT("build limit flag set"), LimitedResult.bBuildLimitSet);
    TestFalse(TEXT("no per-tile when build limit is set"), LimitedResult.bHasPerTile);
    TestNearlyEqual(TEXT("per-tile zero when build limit is set"), float(LimitedResult.PerTileMs), 0.0f, 1e-6f);
    TestEqual(TEXT("build-limit formatted line"), FBlasAccounting::Format(LimitedResult),
        FString(TEXT("rt_geometry_gpu: frames=26 baseline_ms_per_frame=0.250(12) raw_sum_ms=10.500 above_baseline_ms=4.000 per_tile_ms=n/a (build limit set)")));
    TestTrue(TEXT("zero build limit counts as unlimited"), Acc.Summarize(10, 0).bHasPerTile);

    // No measured frames: prints unavailable.
    FBlasAccounting Empty;
    TestEqual(TEXT("empty formatted line"), FBlasAccounting::Format(Empty.Summarize(10)),
        FString(TEXT("rt_geometry_gpu: unavailable")));
    return !HasAnyErrors();
}
#endif
