// WP-F10 (docs/work-packages/WP-F10-scenario.md §3, §4, §6): what the prep step and -run=SCPrepare -Check need beyond
// the record's shallow check: level digests over the level's canonical listing, the environment presentation read from a
// saved level, the scviewer writer (built once, hashed, run as a child) and Problem(Deep).
#pragma once
#include "CoreMinimal.h"

struct FUCPrepared;
struct FUCScenario;

namespace SCPrepareDeep
{
/** The repository root (the CLI children run there: their ./out and ./cache rules). */
FString RepositoryRoot();
/** BLAKE3 of a file's bytes, lowercase hex; false with Error when it does not read. */
bool FileDigest(const FString& File, FString& OutDigest, FString& Error);
/** BLAKE3 of a text's UTF-8 bytes, lowercase hex. */
FString TextDigest(const FString& Text);

/** A level's canonical listing (§3 "Level digest"): one line `<package> <BLAKE3 of its file>` for the level package and
 *  every package it depends on under /Game/SC/ (the asset registry's hard and soft package dependencies, recursively),
 *  sorted by package name; then one line `<path relative to Content/> <BLAKE3>` for every loose file under the level's
 *  SCAudio directory, sorted by path. Ordinal order, forward slashes, lowercase hex, one space, each line ended by LF. */
bool LevelManifest(const FString& Level, FString& OutManifest, FString& Error);
/** BLAKE3 of LevelManifest's UTF-8 bytes. */
bool LevelDigest(const FString& Level, FString& OutDigest, FString& Error);

/** An environment level's presentation as saved: its one root environment actor's transform (identity rotation and unit
 *  scale asserted; the translation returned) and the ship bay part FindShipBay returns on that loaded actor (empty: none).
 *  Loads the level as the editor world. */
bool ReadPresentation(const FString& Level, FVector& OutTranslationCm, FString& OutShipBay, FString& Error);

/** The pack writer: -SimPackCli=<exe> when given, else the repository's scviewer built once (`cargo build -p
 *  scviewer-cli`, CARGO_TARGET_DIR=<root>/target) and that executable. */
bool ResolveWriter(const FString& Params, FString& OutExe, FString& Error);
/** Run the writer with Args from the repository root (stdin from NUL); Out is its standard output. Logs the child's wall time
 *  and its own peak working set (SC_PREPARE_CHILD; OutPeakMb). False with Error on a non-zero exit. */
bool RunWriter(const FString& Exe, const FString& Args, FString& Out, double& OutSeconds, FString& Error, double* OutPeakMb = nullptr);
/** The value of `<Key>=` among a line's space-separated tokens (empty: none). */
FString Token(const FString& Line, const FString& Key);
/** The last non-empty line of a child's output. */
FString LastLine(const FString& Out);

/** Resolves a vehicle class's "skin" selector (an index or a name substring, USCViewerSubsystem::ResolvePaint) to its paint
 *  key (FUCPrepared::PaintKey; empty: the default paint) against the paints the class's package lists, as prep does. */
using FPaintResolver = TFunctionRef<bool(const FString& Class, const FString& Skin, FString& OutKey, FString& Error)>;
/** The deep paint check (§3 "vehicles"): the scenario vehicle's entry (vehicles[0]) carries the key its skin resolves to
 *  now (Resolve is asked only for a non-default skin; the other entries' default paint is the shallow check's). A coordinated
 *  substitution of another valid paint (key, level, alias, digest and traversal path changed together) passes the shallow
 *  check and is refused here. Empty: none. */
FString PaintProblem(const FUCPrepared& Record, const FUCScenario& Source, FPaintResolver Resolve);

/** Problem(Deep) (§4): the shallow check against the source definition, then the resolved archive build equal to
 *  provenance.archive and to every stamped package's build (levels, traversal clips, music waves), the paint key
 *  (PaintProblem), every level digest recomputed, each environment's recorded presentation equal to its saved level's,
 *  with "world" the route file's BLAKE3 and CheckWorld, and last `scviewer scenario-verify --scenario <id> --record
 *  <RecordFile> [--route-name <the route file's name>]` with Writer (its FAIL lines in the answer). Empty: none. */
FString Problem(const FUCPrepared& Record, const FUCScenario& Source, const FString& RecordFile, const FString& ArchiveBuild,
                const FString& Writer, FPaintResolver ResolvePaint);
} // namespace SCPrepareDeep
