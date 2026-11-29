// WP-N1b: the replay corpus of WP-N2 / WP-N5 (crates/uc-conformance/corpus, staged beside the binaries as ucsim-corpus/)
// run through ucsim.dll in offline sessions: the toy input logs through uc_run_corpus (the restore boundary through
// uc_checkpoint into a fresh session and uc_restore), and the shared-registrar arbitration traces through the grant
// entry points (two clients and an observer, as uc-conformance's harness does). Every tick is compared with the checked
// in witnesses, and the report lines have uc-bot's format ("<case> <tick> <state hash> <receipt hash>"), so a driver can
// compare them with uc-bot's stdout line for line.
#pragma once
#include "CoreMinimal.h"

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
} // namespace UCSimCorpus
