// WP-W9 §5.4 (L): read-back check of the read-only engine launch settings required for a round planet.
// r.Nanite.Streaming.NumInitialRootPages (8,192), r.Nanite.MaxNodes (4,194,304) and
// r.Shadow.Virtual.MaxPhysicalPages (8,192) must be passed at launch via -ini; only
// r.Shadow.Virtual.Clipmap.LastLevel (25) is changed by the run and restored on unload.
#pragma once
#include "CoreMinimal.h"
#include "Templates/Function.h"

/** Read-back snapshot of the planet's launch and run console variables. */
struct SCBRIDGE_API FSCPlanetLaunchSettingsSnapshot
{
    int32 InitialRootPages = -1;
    int32 MaxNodes = -1;
    int32 MaxShadowPhysicalPages = -1;
    int32 ShadowClipmapLastLevel = -1;
    bool bOk = false;
};

namespace SCPlanetLaunchSettings
{
constexpr int32 RequiredInitialRootPages = 8192;
constexpr int32 RequiredMaxNodes = 4194304;
constexpr int32 RequiredMaxShadowPhysicalPages = 8192;
constexpr int32 PlanetShadowClipmapLastLevel = 25;

/** Exact -ini argument string required at launch for a planet session. */
SCBRIDGE_API FString LaunchIniArgument();

/** Read back the required launch CVars from IConsoleManager and verify all three meet their minimums.
 *  Returns false with a single-line refusal in OutError when any setting is missing or too low. */
SCBRIDGE_API bool Check(FString& OutError, FSCPlanetLaunchSettingsSnapshot* OutSnapshot = nullptr);

/** Pure testable variant taking a custom integer CVar reader (returns false if the CVar is missing). */
SCBRIDGE_API bool CheckWithReader(TFunctionRef<bool(const TCHAR*, int32&)> ReadInt, FString& OutError,
                                  FSCPlanetLaunchSettingsSnapshot* OutSnapshot = nullptr);
} // namespace SCPlanetLaunchSettings
