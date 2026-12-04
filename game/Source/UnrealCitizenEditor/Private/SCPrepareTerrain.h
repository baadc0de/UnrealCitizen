// WP-F10 PR 2 (docs/work-packages/WP-F10-scenario.md §4, §6 step 5, §7): the terrain level. The prep step runs
// `scviewer terrain-mesh` on the scenario's bundle, imports the glb as one static mesh through the environments' importer
// (FSCMeshImporter::Derive, FSCMeshes::Instantiate) into its own level, and stamps the level with what it was made from;
// Problem(Deep) compares those stamp values with the record and regenerates the glb.
#pragma once
#include "CoreMinimal.h"
#include "UCScenario.h"

class UStaticMesh;
class UWorld;

namespace SCPrepareTerrain
{
/** What a terrain level's stamp records at save time, after the format, build and save id (one `key=value` line each):
 *  the BLAKE3 of the glb actually imported (mesh), the bundle digest it was made from (bundle), the frame as the CLI takes
 *  it (frame, FUCScenario::FrameJson), the window (texels) and the BLAKE3 of the writer that made it (writer). */
struct FStamp
{
    FString Mesh, Bundle, Frame, Writer;
    int32 Texels = 0;
    bool operator==(const FStamp& O) const
    {
        return Mesh == O.Mesh && Bundle == O.Bundle && Frame.Equals(O.Frame, ESearchCase::CaseSensitive) && Writer == O.Writer && Texels == O.Texels;
    }
};
/** The stamp's extra lines (FPrepare::WriteStamp's Sources). */
FString StampLines(const FStamp& Stamp);
/** The stamp a terrain level carries; false when it has none (or not every value). */
bool ReadStamp(const FString& Level, FStamp& Out);

/** One command-line argument quoted as the MSVC runtime (and Rust's std) splits a command line. */
FString QuoteArg(const FString& Arg);
/** `terrain-mesh --pack <BundleFile> --frame <frame JSON> --texels <n> <OutGlb>` by Writer: the glb's BLAKE3 (the
 *  writer's printed digest, checked against the file) and the digest of the pack it read. */
bool WriteMesh(const FString& Writer, const FString& BundleFile, const TArray<FUCScenario::FFrameSegment>& Frame, int32 Texels, const FString& OutGlb,
               FString& OutDigest, FString& OutBundle, FString& OutLast, FString& Error);

/** A glb imported as one static mesh asset at PackagePath (saved), through the environments' importer path: the glTF scene
 *  to UE by FSCMeshes::Position (pack metres become the level's centimetres on the same axes), no collision. */
UStaticMesh* ImportMesh(const FString& GlbFile, const FString& PackagePath, FString& Error);
/** The terrain level's content in World: one static mesh actor at the identity holding Mesh, without collision. */
bool PlaceMesh(UWorld* World, UStaticMesh* Mesh, const FString& Label, FString& Error);

/** Problem(Deep)'s first terrain check, before any child runs (empty: none): the writer prep's resolution names now must be
 *  the record's provenance.writer, otherwise the record is refused without regenerating anything. */
FString WriterProblem(const FUCPrepared& Record, const FString& Writer);
/** The terrain level's stamp must record the record's mesh digest, bundle digest and frame, the definition's texels and
 *  provenance.writer (empty: it does). */
FString StampProblem(const FUCPrepared& Record, const FUCScenario& Source);
/** Problem(Deep)'s regeneration: terrain-mesh run again by Writer on the recorded bundle must hash to mesh_digest. */
FString RegenerationProblem(const FUCPrepared& Record, const FUCScenario& Source, const FString& Writer);
} // namespace SCPrepareTerrain
