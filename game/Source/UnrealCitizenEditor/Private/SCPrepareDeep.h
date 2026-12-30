// WP-F10 (docs/work-packages/WP-F10-scenario.md §3, §4, §6): what the prep step and -run=SCPrepare -Check need beyond
// the record's shallow check: level digests over the level's canonical listing, the environment presentation read from a
// saved level, the scviewer writer (built once, hashed, run as a child) and Problem(Deep).
#pragma once
#include "CoreMinimal.h"
#include "SCArchive.h"

struct FUCPrepared;
struct FUCScenario;
struct FSCSceneInstance;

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
/** The surface group a prepared cargo box's level has saved (FSCItemOccupancy::SurfaceGroup). Loads the level. */
bool ReadBoxSurface(const FString& Level, FString& OutGroup, FString& Error);

/** The pack writer: -SimPackCli=<exe> when given, else the repository's scviewer built once (`cargo build -p
 *  scviewer-cli`, CARGO_TARGET_DIR=<root>/target) and that executable. */
bool ResolveWriter(const FString& Params, FString& OutExe, FString& Error);
/** Run the writer with Args from the repository root (stdin from NUL); Out is its standard output. Logs the child's wall time
 *  and its own peak working set (SC_PREPARE_CHILD; OutPeakMb), with its cache outcome (ChildCacheOutcome) and, when it
 *  evicted or its pinned entries exceed the cap, an SC_PREPARE_WARN line. The child gets WriterCacheArgs() before Args.
 *  False with Error on a non-zero exit. */
bool RunWriter(const FString& Exe, const FString& Args, FString& Out, double& OutSeconds, FString& Error, double* OutPeakMb = nullptr);

/** The options of the prep package: what the prep commandlet's export asks the archive for, named so that its cache key
 *  is pinned (`DecomposedOptions::prep` in scviewer-core; scbridge-ffi's test
 *  `ffi_defaults_match_core_contract_and_options_validate` holds the two equal). The export defaults at LOD 0 and mip 0
 *  (full resolution: the shared texture pool keys a texture by its source, not by a resolution). The pack writer still
 *  exports a package of its own (no materials, no lights): PIPE-1, one package per source, is held back
 *  (`sim_pack::export_model`). */
FSCExportOptions PackageOptions();

/** PIPE-2 / PIPE-10: a prep run's archive cache. */
struct FCacheRun
{
    /** The editor session's cache directory (empty: no cache); every writer child gets it as `--cache`. */
    FString Dir;
    /** The cap prep states it needs, GiB: [UnrealCitizen.Prepare] CacheCapGb (0: none stated). */
    int32 NeedGb = 0;
    /** The user's SCVIEWER_CACHE_CAP_GB as set (empty: not set); it overrides the need. */
    FString OverrideGb;
    /** The run's start, unix seconds: no entry used since is evicted by this run's writes. */
    int64 PinSinceUnix = 0;
};
/** Starts a run's cache policy, once per process (later calls return the first run): sets SCVIEWER_CACHE_NEED_GB and
 *  SCVIEWER_CACHE_PIN_SINCE in this process's environment, which the archive session in this process reads at each
 *  write and every writer child inherits, and remembers CacheDir for WriterCacheArgs. */
FCacheRun BeginCacheRun(const FString& CacheDir);
/** `--cache "<the run's cache directory>" `, or empty before BeginCacheRun or without a cache: the children then use the
 *  CLI's default, ./cache/ of the repository root. */
FString WriterCacheArgs();
/** WriterCacheArgs for a directory: `--cache "<Dir>" ` (trailing separators dropped: a backslash would escape the
 *  quote), or `--no-cache ` for no directory (-SCCacheDir=none) or one holding a quote: the children then use no cache,
 *  not the CLI's default one, which the run would neither read nor pin. */
FString CacheArgsFor(const FString& Dir);
/** A writer child's cache outcome, from its stderr line `cache: hit|miss (<ms> ms) hits=<h> misses=<m> evicted_mb=<e>
 *  cap_gb=<c> cap_source=<s> over_cap_mb=<o> why="<reasons>"`: `hit(hits=<h>,misses=0,evicted_mb=<e>)` or
 *  `miss(hits=<h>,misses=<m>,evicted_mb=<e>) why="<one reason per miss>"`; any miss during the command is a miss, even
 *  when its last operation hit; `none` when the child printed no such line. OutWarning: what to warn about (evictions,
 *  pinned entries over the cap), empty when nothing. */
FString ChildCacheOutcome(const FString& Stderr, FString& OutWarning);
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

/** WP-F8 §8 (implementation note i29): the start seat is a pilot seat of the primary vehicle — its full pose id
 *  `child/<i>:<entity>/<bone>` names, in vehicles[0]'s saved level, seat records (an instance of that entity name whose seat
 *  attachment bone is that bone), every one of them a driver seat (the record the importer reads from `seat.can_drive`).
 *  The packs carry no role, so this is the level's half of prep's seat check (the pose resolution and the exit route are
 *  `scviewer scenario-start`'s). Run by prep against the level it saved; the deep check does not reload the vehicle level
 *  (DeepRefusals edits its files unloaded): the level digest it recomputes binds the records prep checked. Empty: none, or
 *  no start seat. */
FString StartSeatProblem(const FUCPrepared& Record, const FUCScenario& Source);

/** StartSeatProblem's check of one vehicle's manifest children (Astra r3 of PR #107, finding 18): the indexed child `Index`
 *  (the pose id's `child/<i>`) is a seat of entity `Entity` attached at `Bone`, and a driver seat. Empty when it is; else why
 *  (`bNoSeat` set when the index names no such seat at all, so another vehicle actor may still hold it). */
FString IndexedSeatProblem(const TArray<FSCSceneInstance>& Children, int32 Index, const FString& Entity, const FString& Bone, bool& bNoSeat);

/** Problem(Deep) (§4): the shallow check against the source definition, then the resolved archive build equal to
 *  provenance.archive and to every stamped package's build (levels, traversal clips, music waves), the paint key
 *  (PaintProblem), every level digest recomputed, each environment's recorded presentation equal to its saved level's,
 *  with "world" the route file's BLAKE3 and CheckWorld, and last `scviewer scenario-verify --scenario <id> --record
 *  <RecordFile> [--route-name <the route file's name> --route <the route file>] --actor-class <[UnrealCitizen.Prepare] ActorClass>`
 *  with Writer (its FAIL lines in the answer; a missing ActorClass is a problem, WP-F8 §3.5). With
 *  terrain_mesh (PR 2): before any child runs, Writer's BLAKE3 equal to provenance.writer (else refused without regenerating);
 *  after the packs, the terrain level's stamp equal to the record (SCPrepareTerrain::StampProblem) and the glb regenerated by Writer
 *  hashing to mesh_digest (RegenerationProblem). With a valley: its level's stamp (SCPrepareValley::Problem). Empty: none. */
FString Problem(const FUCPrepared& Record, const FUCScenario& Source, const FString& RecordFile, const FString& ArchiveBuild,
                const FString& Writer, FPaintResolver ResolvePaint);
} // namespace SCPrepareDeep
