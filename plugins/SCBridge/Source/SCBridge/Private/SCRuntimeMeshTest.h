// sc.RuntimeMesh.Test without a world (WP-W9 pull request B): the command's options, its planet tile and its rings,
// parsed and built with no Nanite and no renderer, so tests check them where no game runs (SCRuntimeMeshTestTests.cpp).
// The command itself is the guarded half of SCRuntimeMeshTest.cpp, in a Development game only.
#pragma once
#include "Components.h"
#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "SCMeshes.h"
#include "SCTerrainTile.h"

class UDirectionalLightComponent;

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
    bool bPlain = false;           ///< `plain=1`: plain LOD 0 mesh (no Nanite, cards, distance field or collision)
    double CameraMps = 0.0;        ///< `camera=`: metres a second; 0 stands still, and the run measures alone
    FString OutPath;               ///< `out=`: where `rings` writes its pictures and the frames of its views (rings.csv)
    FString MaterialPath;          ///< `material=`

    bool UsesPlanetTiles() const { return bPlanet || Kind == EKind::Rings; }
    const TCHAR* IgnoredMeshOptions() const { return UsesPlanetTiles() ? TEXT("collision,cards,fallback,field") : TEXT(""); }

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

struct FSunTurn
{
    void Take(UDirectionalLightComponent& Light);
    void Restore();
private:
    TWeakObjectPtr<UDirectionalLightComponent> Sun;
    FQuat Original = FQuat::Identity;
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
constexpr int32 BareTileQuads = 64;
constexpr float BareQuadCm = 100.0f;
constexpr float BareTileCm = BareTileQuads * BareQuadCm;
/** Clear of whatever the level has at its origin, where the command's tiles stand. */
constexpr double AboveTheLevel = 100000.0;
/** The ground master, an asset the build may or may not contain (WP-W9 section 3); the planet tile's material when it does. */
const TCHAR* const GroundMaster = TEXT("/SCBridge/Materials/M_SC_Ground.M_SC_Ground");

/** The smooth stand-in for the planet's heights (WP-W9 section 4: any smooth function; uc-planet is not linked): mm
 *  over the body's reference sphere at a lattice place. */
int32 PlanetHeightMm(int64 Xmm, int64 Ymm);

/** One planet tile for the command: its lattice cell, and whether the sea section is wanted. With a `Level` it is a tile
 *  of `rings`: 48 m x 2^Level wide, its cell counted in tiles of that level, its heights RingHeightM; the description is
 *  the tile's own at 48 m, and the component's scale makes the rest. */
struct FPlanetTile
{
    int32 TileX = 0, TileY = 0;
    int32 Level = INDEX_NONE;
    bool bSea = false;
};

/** The tile of `tile=planet` (WP-W9 section 4): 8,704 triangles with a skirt, three UV pairs and vertex colours, UV0
 *  in metres from the tile's centre and a skirt that drops toward the body's centre (SCTerrainTile). `bSea` adds the
 *  tile's grid at its sea level as a second section, its depth in the vertex colour (section 5.6's stand-in). False,
 *  with `Error`, when SCTerrainTile::Describe refuses. */
bool DescribePlanetTile(const FPlanetTile& Tile, FSCDerivedMesh& Out, FString& Error);

/** The bare 64 x 64 relief tile as an FSCDerivedMesh, for `plain=1` without `tile=planet`. */
void DescribeBareTile(int32 TileX, int32 TileY, FSCDerivedMesh& Out);

/** Worker-thread plain build of a bare or planet tile, reporting the description ms separately from plain build ms. */
TUniquePtr<FSCPlainMeshData> BuildPlainTile(const FPlanetTile& Tile, bool bPlanet, double& OutDescribeMs, FString& Error);

/** `rings` (WP-W9 section 4): eleven levels of tiles, each twice as wide as the one before by the component's scale,
 *  laid as the planet's selection lays them round a camera at the origin: whole parents split into four, no hole, no two
 *  tiles over the same ground, neighbours at most one level apart. A level is a block of 10 x 6 tiles whose middle 5 x 3
 *  belong to the finer ones: 60 tiles in the middle, 45 on a ring. The widest ring leaves out the 15 furthest behind the
 *  camera, so that there are 495. It reaches 197 km forward. */
constexpr int32 RingLevels = 11;
constexpr int32 RingTiles = 495;

/** One tile of `rings`: its level (the scale is 2^Level), its cell in tiles of that level, and where it stands. */
struct FPlacedTile
{
    int32 Level = 0, TileX = 0, TileY = 0;
    FTransform Place;
};

/** The ground of `rings`: metres over the ground at the origin, X and Y in metres. Hills on hills with wavelengths from
 *  3 m to 98 km, those that a level's posts cannot carry left out, so neighbours agree along their edge and levels meet
 *  within the skirt. The origin is a crest, and the ground rises by 6 km towards the last ring (a round body's would
 *  fall): from 2 m and from 200 m the view along +X holds all rings that begin beyond the camera's height. */
double RingHeightM(double Xm, double Ym, int32 Level);

void RingsTiles(TArray<FPlacedTile>& Out);

/** One mesh that a run will build and place. */
struct FJob
{
    enum class ESource { BareTile, Ring, PlanetTile };
    ESource Source = ESource::BareTile;
    FString Name;
    FTransform Place;
    int32 Materials = 1;
    int32 TileX = 0, TileY = 0, Level = INDEX_NONE;
    bool bSea = false;
    int64 CentreXmm = 0, CentreYmm = 0, RadialMm = 0; ///< lattice place in mm, for the ground master's offsets

    bool IsPlanet() const { return Source == ESource::PlanetTile; }
};

/** Builds the job list for `tile`, `tiles`, `ring` or `rings`; empty for `sun` and `clear`. */
void MakeJobs(const FOptions& Options, TArray<FJob>& Out);

/** One section of a bare mesh (`BareTile` or `Ring`); matches `FSCRuntimeMeshSource::FSection`. */
struct FBareSection
{
    int32 Material = 0;
    uint32 FirstIndex = 0;
    uint32 Triangles = 0;
    bool bTwoSided = false;
};

/** Triangles of a bare job (`BareTile` or `Ring`), built without Nanite or a world. */
struct FBareMesh
{
    FString Name;
    FMeshBuildVertexData Vertices;
    TArray<uint32> Indices;
    TArray<FBareSection> Sections;
};

/** Builds the triangles of a bare job (`BareTile` or `Ring`). */
FBareMesh BuildBareMesh(const FJob& Job);

/** Pure accounting for the scene-wide RayTracingGeometry GPU stat across a run: idle baseline frames before Launch,
 *  install frames during placement, and DrainFrames additional end-of-pipe frames after the last install so late GPU
 *  results from the final tiles arrive before the window closes. The per-tile number is an estimate for a run that
 *  loads nothing else, with the engine's default of no limit on the primitives built per frame. Thread-safe between
 *  game thread and EOP workers. */
class FBlasAccounting
{
public:
    /** EOP frames counted after the last install before closing: covers render-thread queueing, multi-frame GPU
     *  execution lag, and EOP profiler readback (when r.RayTracing.Geometry.MaxBuiltPrimitivesPerFrame > 0, builds
     *  may still wait past this window and per_tile_ms is reported as n/a). */
    static constexpr int32 DrainFrames = 16;

    struct FResult
    {
        int32 BaselineFrames = 0;
        int32 MeasuredFrames = 0;
        double BaselineMsPerFrame = 0.0; ///< mean RayTracingGeometry GPU busy ms per idle frame
        double RawSumMs = 0.0;           ///< total RayTracingGeometry GPU busy ms across MeasuredFrames
        double AboveBaselineMs = 0.0;    ///< max(0, RawSumMs - BaselineMsPerFrame * MeasuredFrames); 0 when !bHasBaseline
        double PerTileMs = 0.0;          ///< AboveBaselineMs / TileCount when bHasPerTile
        bool bHasBaseline = false;       ///< true when BaselineFrames > 0
        bool bBuildLimitSet = false;     ///< true when r.RayTracing.Geometry.MaxBuiltPrimitivesPerFrame > 0
        bool bHasPerTile = false;        ///< true when MeasuredFrames > 0, TileCount > 0, bHasBaseline, and !bBuildLimitSet
    };

    void BeginDuring();
    void MarkLastInstall();
    void Close();
    bool IsClosed() const;
    bool HasSamples() const;
    void RecordFrame(double BusyMs);
    FResult Summarize(int32 TileCount, int32 MaxBuiltPrimitivesPerFrame = -1) const;
    static FString Format(const FResult& Result);

private:
    enum class EPhase : uint8 { Before, During, Draining, Closed };
    mutable FCriticalSection Lock;
    EPhase Phase = EPhase::Before;
    double BeforeSumMs = 0.0;
    double DuringSumMs = 0.0;
    int32 BeforeFrames = 0;
    int32 DuringFrames = 0;
    int32 DrainedFrames = 0;
};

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
