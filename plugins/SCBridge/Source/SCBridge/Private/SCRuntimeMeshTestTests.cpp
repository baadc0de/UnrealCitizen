// SCBridge.RuntimeMesh.* (WP-W9 pull request B): the command's options, its planet tile and its rings without a world
// or a GPU, in the editor and in the staged Development game both. The Nanite build itself is SCRuntimeMeshTests.cpp
// of module SCMeshBuilder, which only a game loads; the nightly gate `runtime-mesh` runs the two files' tests together.
#include "CoreMinimal.h"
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
    TestTrue(TEXT("the camera's speed"), FMath::IsNearlyEqual(Options.CameraMps, 300.0));

    // Without the new options the command does what it did before (WP-U7).
    FOptions Bare;
    TestTrue(TEXT("a bare tiles run parses"), Parse({TEXT("tiles")}, Bare, Refusal));
    TestEqual(TEXT("500 tiles by default"), Bare.Count, 500);
    TestFalse(TEXT("no planet tile"), Bare.bPlanet);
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
    TestFalse(TEXT("a bare word refuses"), Parse({TEXT("tiles"), TEXT("planet")}, Refused, Refusal));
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

// `rings` (WP-W9 section 4): 45 tiles on each of eleven levels, each level twice as wide as the one before.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRuntimeMeshRingsTest, "SCBridge.RuntimeMesh.Rings", TestFlags)
bool FSCRuntimeMeshRingsTest::RunTest(const FString&)
{
    using namespace SCRuntimeMeshTest;
    TArray<FPlacedTile> Tiles;
    RingsTiles(Tiles);
    TestEqual(TEXT("495 tiles"), Tiles.Num(), RingLevels * RingTilesPerLevel);
    for (int32 Level = 0; Level < RingLevels; ++Level)
    {
        int32 Count = 0;
        double Width = 0;
        for (const FPlacedTile& Tile : Tiles)
            if (Tile.Level == Level)
            {
                ++Count;
                Width = Tile.Place.GetScale3D().X;
            }
        TestEqual(FString::Printf(TEXT("level %d has 45 tiles"), Level), Count, RingTilesPerLevel);
        TestNearlyEqual(FString::Printf(TEXT("level %d is twice level %d"), Level, Level - 1), float(Width), float(uint64(1) << Level), 0.01f);
    }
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
#endif
