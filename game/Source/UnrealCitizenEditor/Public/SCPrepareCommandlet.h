// WP-O1-4: UnrealCitizen's prep step (it replaces game/scripts/cook_ships.py, cook_hangars.py and cook_audio.py).
//
//   UnrealEditor-Cmd game/UnrealCitizen.uproject -run=SCPrepare -Scenario=<name> -AllowCommandletRendering -unattended
//       [-Force] [-SimPackCli=<scviewer.exe>] [-Check]
//
// WP-F10 (docs/work-packages/WP-F10-scenario.md §3, §6): every environment of the definition (list order) and every
// vehicle class (the scenario's, then the placements'), each reused only when its stamp names the resolved archive's
// build (FUCPrepared::IsLevelBuiltFrom). The archive is resolved once (the path the Rust session opened, the viewer's
// GetArchivePath, and its build); the pack writer is the repository's scviewer built once (or -SimPackCli), run with
// --p4k <that archive> for every pack, its BLAKE3 recorded as provenance.writer. Packs (always regenerated) go to
// Content/SCPacks/<name>/ (env-<i>, vehicle-<i>, with "world" also world and the merged bundle); the record is written
// as <name>.json.candidate, checked deeply (SCPrepareDeep::Problem, `scviewer scenario-verify` included), then moved over
// <name>.json. -Check runs that deep check on the published record (it opens the archive and resolves the writer).
//
// Reads Config/Scenarios/<name>.json (UCScenario.h), exports its environment and vehicle from the archive (Data.p4k,
// auto-discovered, through the bridge), imports each into a new level, presents it as the game shows it (the hangar's
// mechanisms open and the ship elevator under the origin; the ship on its landing gear on the floor, the scenario's paint
// on), stages its audio beside the level (SCPrepareAudio.h) and makes the level persistent with pooled meshes and textures
// and constant materials (USCCookLibrary::CookEnvironment). Each level is stamped with FUCPrepared::StampFormat
// (<level>.cookformat); a level already prepared in this format is kept, -Force prepares it again (an older level is
// deleted with its materials first; the shared pools stay). Last it writes the
// scenario's record, Content/SCPrepared/<name>.json, which the game runs from (UUCScenarioSubsystem).
//
// Levels: environments /Game/SC/Hangars/Maps/<style>_<name>_<path hash> (materials /Game/SC/Hangars/<level name>, meshes and
// textures /Game/SC/Hangars/Shared, the ship capacity in the hangar index); vehicles /Game/SC/Ships/Maps/<entity>[__<paint>]
// (<paint>: the paint's palette id, else its subgeometry tag, else its name, and a hash of all three)
// (materials /Game/SC/Ships/<level name>, meshes and textures /Game/SC/Ships/Shared). All game-derived (gitignored).
// Textures are prepared at full resolution (the shared pools key a texture by its source, so one resolution per pool).
// Needs a renderer (-AllowCommandletRendering: runtime textures and Nanite builds). Exit code 0 when the record is written.
#pragma once
#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "SCPrepareCommandlet.generated.h"

UCLASS()
class USCPrepareCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    USCPrepareCommandlet();
    virtual int32 Main(const FString& Params) override;
};
