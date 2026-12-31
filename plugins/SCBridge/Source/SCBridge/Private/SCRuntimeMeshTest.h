// sc.RuntimeMesh.Test without a world (WP-W9 pull request B): the command's options, its planet tile and its rings,
// parsed and built with no Nanite and no renderer, so tests check them where no game runs (SCRuntimeMeshTestTests.cpp).
// The command itself is the guarded half of SCRuntimeMeshTest.cpp, in a Development game only.
#pragma once
#include "CoreMinimal.h"
#include "SCMeshes.h"
#include "SCTerrainTile.h"

namespace SCRuntimeMeshTest
{
/** The kinds the command knows; WP-W9 B adds `rings`. Anything else, and any option the command does not know, refuses in one line. */
enum class EKind { Tile, Tiles, Ring, Rings, Sun, Clear };

/** The command's options. The defaults keep what the command did before WP-W9 (WP-U7). */
struct FOptions
{
    EKind Kind = EKind::Tile;
    int32 Count = 1;               ///< `count=`: tiles on the ground (tile, tiles) or meshes in a row (ring); rings has none
    int32 Sections = 6;            ///< `sections=`: a ring's sections; a planet tile's second, sea section above 1
    int32 Workers = 1000;          ///< `workers=`: parallel builds
    int32 FramesBefore = 120;      ///< `before=`: frames sampled before the work
    float BudgetMs = 2.0f;         ///< `budget_ms=`: game-thread ms a frame may spend placing meshes
    float Lux = 2500.0f;           ///< `lux=`: the sun of `sun`
    float FallbackPercent = 1.0f;  ///< `fallback=`
    int32 DistanceFieldVoxels = 0; ///< `field=`
    bool bCards = false;           ///< `cards=`
    bool bCollision = true;        ///< `collision=`
    bool bPlanet = false;          ///< `tile=planet`
    double CameraMps = 0.0;        ///< `camera=`: metres a second; 0 stands still, and the run measures alone
    FString MaterialPath;          ///< `material=`

    /** The kind as it was given, for the log's title. */
    const TCHAR* KindWord() const
    {
        switch (Kind)
        {
        case EKind::Tile: return TEXT("tile");
        case EKind::Tiles: return TEXT("tiles");
        case EKind::Ring: return TEXT("ring");
        case EKind::Rings: return TEXT("rings");
        case EKind::Sun: return TEXT("sun");
        case EKind::Clear: return TEXT("clear");
        }
        return TEXT("?");
    }
};

/** The one line the command says when it refuses (an unknown kind, an unknown option, a value it cannot read). */
FString Usage();

/** Parses the command's arguments into `Out`. False, with the one-line reason in `Refusal`, when it refuses. */
bool Parse(const TArray<FString>& Args, FOptions& Out, FString& Refusal);

/** The big body's radius (WP-W9 section 5.1): 500 km, in mm. The planet tile's stand-in body. */
constexpr int64 PlanetRadiusMm = 500000000;
/** A leaf's width (WP-W9 section 5.1): 48 m, the planet tile's. */
constexpr int32 PlanetTileMm = 48000;
constexpr int32 PlanetQuads = 64; ///< the tile's quads, as the bare tile's
constexpr int32 PlanetStepMm = PlanetTileMm / PlanetQuads;
/** Clear of whatever the level has at its origin, where the command's tiles stand. */
constexpr double AboveTheLevel = 100000.0;
/** The ground master, an asset the build may or may not contain (WP-W9 section 3); the planet tile's material when it does. */
const TCHAR* const GroundMaster = TEXT("/SCBridge/Materials/M_SC_Ground.M_SC_Ground");

/** The smooth stand-in for the planet's heights (WP-W9 section 4: any smooth function; uc-planet is not linked): mm
 *  over the body's reference sphere at a lattice place. */
int32 PlanetHeightMm(int64 Xmm, int64 Ymm);

/** One planet tile for the command: its lattice cell, and whether the sea section is wanted. */
struct FPlanetTile
{
    int32 TileX = 0, TileY = 0;
    bool bSea = false;
};

/** The tile of `tile=planet` (WP-W9 section 4): 8,704 triangles with a skirt, three UV pairs and vertex colours, UV0
 *  in metres from the tile's centre and a skirt that drops toward the body's centre (SCTerrainTile). `bSea` adds the
 *  tile's grid at its sea level as a second section, its depth in the vertex colour (section 5.6's stand-in). False,
 *  with `Error`, when SCTerrainTile::Describe refuses. */
bool DescribePlanetTile(const FPlanetTile& Tile, FSCDerivedMesh& Out, FString& Error);

/** `rings` (WP-W9 section 4): 45 tiles on each of eleven levels, each level twice as wide as the one before, by the
 *  component's scale, in rings around the origin. */
constexpr int32 RingLevels = 11;
constexpr int32 RingTilesPerLevel = 45;

/** One tile of `rings`: its level (the scale is 2^Level), its lattice cell for the heights, and where it stands. */
struct FPlacedTile
{
    int32 Level = 0, TileX = 0, TileY = 0;
    FTransform Place;
};

void RingsTiles(TArray<FPlacedTile>& Out);

/** `r.Shadow.Virtual.Clipmap.LastLevel`, set to 25 for the rings run and put back when it ends (WP-W9 section 5.4). */
class FScopedClipmapLastLevel
{
public:
    static constexpr int32 RingsLevel = 25;
    ~FScopedClipmapLastLevel() { Release(); }
    /** Sets the variable to `Level`, remembering what it was. False, with one line in `Error`, when the build has no such variable. */
    bool Hold(int32 Level, FString& Error);
    /** Puts the variable back; nothing when it was never held. */
    void Release();

private:
    int32 Old = 0;
    bool bHeld = false;
};
} // namespace SCRuntimeMeshTest
