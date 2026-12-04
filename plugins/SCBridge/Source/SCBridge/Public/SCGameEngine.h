// USCGameEngine: the game engine of both projects' standalone runs (-game, packaged; [/Script/Engine.Engine] GameEngine).
#pragma once
#include "CoreMinimal.h"
#include "Engine/GameEngine.h"
class UGameUserSettings;
#include "SCGameEngine.generated.h"

/** UGameEngine with one change: an explicit `t.MaxFPS` (console, command line, device profile) is not replaced by the
 *  engine's user-settings frame rate limit. UGameUserSettings::ApplyNonResolutionSettings writes that limit through
 *  SetMaxFPS at the priority the variable already has, at the engine's start (UGameEngine::Init, before the first tick)
 *  and at every settings apply; the rule is SCLook::KeepsExplicitFrameRate (PR #117 round 2). The editor's engine is
 *  UE's: there the frame cap does not apply (SCLook::FFrameCapRun). */
UCLASS()
class SCBRIDGE_API USCGameEngine : public UGameEngine
{
    GENERATED_BODY()
public:
    virtual void SetMaxFPS(const float MaxFPS) override;
    /** The limit the engine's settings write (UGameUserSettings::GetEffectiveFrameRateLimit, protected there). */
    static float SettingsFrameRateLimit(UGameUserSettings* User);
};
