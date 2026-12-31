// WP-W6 (docs/work-packages/WP-W6-generated-valley.md, S3 to S5): the level of a scenario's "valley". The prep step has the
// kit (`scviewer kit`: the plants, rocks and grounds) and the valley (`scviewer valley`: heights, contact, where each plant
// stands) written, builds the level from their files and stamps it with what it was made from. The files stay under
// out/valley/<scenario id>; the game runs from the level and the pack alone.
#pragma once
#include "CoreMinimal.h"
#include "SCMaterialBuilder.h"
#include "SCTerrainTile.h"
#include "UCScenario.h"

class ASCVehicle;
class UWorld;

namespace SCPrepareValley
{
/** What a valley's level records in its stamp after the format, build and save id, one `key=value` line each: the BLAKE3 of
 *  key.json, of kit.json and of the writer, and the digest of the pack. */
struct FStamp
{
    FString Key, Kit, Pack, Writer, Leaves;
    bool operator==(const FStamp&) const = default;
};
FString StampLines(const FStamp& Stamp);
FString LeafSettings(TOptional<int32> OutlineVersion = {});
/** The stamp a valley's level carries; false when it has none (or not every value). */
bool ReadStamp(const FString& Level, FStamp& Out);

/** The files the two commands wrote. */
struct FFiles
{
    FString KitFolder; // a package's root, with kit.json
    FString Folder;    // valley.json, the grids, contact.bin, instances.bin, env.ucpack
    FStamp Stamp;
    FString Pack() const { return Folder / TEXT("env.ucpack"); }
};
/** Runs one command that writes a pack and answers the pack's digest (the prep step's WritePack). */
using FPackWriter = TFunctionRef<bool(const FString& Args, const FString& File, FString& OutDigest, FString& Error)>;
/** key.json, then `kit` and `valley` by Writer into out/valley/<Id>. Refused: a kit whose digest or archive build is not the
 *  printed one or the session's. */
bool Write(const FString& Id, const FUCScenario::FValley& Key, const FString& Writer, const FString& ArchivePath, const FString& ArchiveBuild,
           FPackWriter WritePack, FFiles& Out, FString& Error);

/** The files as read: millimetres in the pack's axes, which are the level's. */
struct FKitMesh
{
    FString Glb, Surface;
    bool bPlant = false;
    bool bLiving = false;
    bool bWindCover = false;
};
struct FGrid
{
    int32 Posts = 0, StepMm = 0, TileQuads = 0;
    TArray<int32> Heights;
    TArray<FColor> Weights; // the shares of the ground's layers 1 to 4
    TArray<uint8> Cover;    // living cover and litter, two bytes per post
};
struct FTile
{
    bool bRing = false;
    int32 X = 0, Y = 0, First = 0, Count = 0; // its instances
    FString Name() const { return FString::Printf(TEXT("%s_%d_%d"), bRing ? TEXT("ring") : TEXT("core"), X, Y); }
};
struct FTriangle
{
    FIntVector Corners[3];
    uint32 Mesh = 0; // 0: ground, else 1 + its index in Meshes
};
struct FInstance
{
    int32 Mesh = 0;
    bool bCover = false;
    FTransform Transform; // cm, from the middle of the valley
    float Custom[4] = {}; // health, season, wind phase X and Y, each 0 to 1
};
struct FValley
{
    TArray<FKitMesh> Meshes;
    TArray<FString> Surfaces; // of the ground's layers in use, one to four
    FSCMaterialDesc Ground;   // what draws them
    FGrid Core, Ring, Far;
    TArray<FTile> Tiles;
    TArray<TArray<FTriangle>> Contact; // per tile
    TArray<FInstance> Instances;
};
/** Reads the kit and the valley. Refused: a file whose digest is not the one valley.json names, or one that does not fit it. */
bool Read(const FFiles& Files, FValley& Out, FString& Error);
/** A tile's posts, with those of its neighbours beyond its edge. */
FSCTerrainTile GroundTile(const FValley& Valley, const FTile& Tile);

/** The level's content in World: one actor that holds the ground's tiles, what stands on them as instanced components, and
 *  one hidden collider per tile. Its assets are in ASCVehicle::SourcePaths for the cook, named after Source. */
ASCVehicle* Place(UWorld& World, const FValley& Valley, const FString& KitFolder, const FString& Source, double FloorZ, FString& Error,
    const FString& WindRoot = FString());
/** The sun and the sky of the Viewer_Daylight map. */
void AddSky(UWorld& World);
/** Read, Place and AddSky in the editor's new, empty level, its assets cooked (materials under Root, the rest in Shared) and
 *  the level saved. Build: the archive's, for the assets' keys. */
bool Fill(UWorld& World, const FFiles& Files, const FString& Source, const FString& Root, const FString& Shared, const FString& Build, double FloorZ,
          FString& Error);

/** The deep check: the level was made for the definition's key, from the record's pack, by the writer that the prep step
 *  would use now (empty: it was, or the definition has no valley). */
FString Problem(const FUCPrepared& Record, const FUCScenario& Source, const FString& Writer);
} // namespace SCPrepareValley
