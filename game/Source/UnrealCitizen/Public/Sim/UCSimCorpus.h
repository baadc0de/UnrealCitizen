// WP-N1b: the replay corpus of WP-N2 / WP-N5 (crates/uc-conformance/corpus, staged beside the binaries as ucsim-corpus/)
// run through ucsim.dll in offline sessions: the toy input logs through uc_run_corpus (the restore boundary through
// uc_checkpoint into a fresh session and uc_restore), and the shared-registrar arbitration traces through the grant
// entry points (two clients and an observer, as uc-conformance's harness does). Every tick is compared with the checked
// in witnesses, and the report lines have uc-bot's format ("<case> <tick> <state hash> <receipt hash>"), so a driver can
// compare them with uc-bot's stdout line for line.
#pragma once
#include "CoreMinimal.h"
#include "Sim/UCSimSession.h"

struct FUCSimCorpusResult
{
    bool bPass = false;
    /** The identities line, then one line per tick in uc-bot's order (toy cases, then arbitration traces). */
    TArray<FString> Lines;
    /** The first divergence of each failing case: case, tick, entity, field, expected and actual. */
    TArray<FString> Errors;
    /** The negative control (perturbed.json): the divergence it must produce, empty when it went undetected. */
    FString Perturbed;
    int32 Cases = 0, Ticks = 0;
    double Seconds = 0;
    FString Build, Dir;
};

namespace UCSimCorpus
{
/** Beside the binaries (UBT stages the corpus there with ucsim.dll). */
UNREALCITIZEN_API FString DefaultDir();
UNREALCITIZEN_API FUCSimCorpusResult Run(const FString& Dir);
/** WP-F5: the offline config naming the world toy (a built-in content: a spinning body, its city and hangar), by the
 *  pack digest the corpus log's environment cases carry. */
UNREALCITIZEN_API bool WorldToyConfig(const FString& Dir, UcConfig& Out, FString& Error);
/** WP-F6: the offline config naming the quantum route bundle (a built-in content), by the pack digest its corpus case
 *  `quantum-leg` carries. */
UNREALCITIZEN_API bool RouteConfig(const FString& Dir, UcConfig& Out, FString& Error);
/** WP-F8: the offline config naming the walk bundle (a built-in content: a hangar, a ship with doors and a lift, the
 *  Player), by the pack digest its corpus case `walk-flat` carries. */
UNREALCITIZEN_API bool WalkConfig(const FString& Dir, UcConfig& Out, FString& Error);
/** One corpus case (a JSON object of the log) read as the corpus run reads it: its session config, or the case's parse
 *  error. `pack` absent or null is the toy; any other `pack` must be a 64-hex-digit digest (code review r6). */
UNREALCITIZEN_API bool ConfigOfCase(const FString& CaseJson, UcConfig& Out, FString& Error);
/** One corpus case read and replayed as the corpus run does (code review r11): false with the reason when the reader,
 *  the log's checks or the replay refuse it. `case-parsing.json` lists inputs with the Rust runner's verdicts. */
UNREALCITIZEN_API bool ReplayCaseJson(const FString& CaseJson, FString& Error);
} // namespace UCSimCorpus
