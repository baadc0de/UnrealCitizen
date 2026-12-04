// USCGameEngine: an explicit t.MaxFPS outranks the engine's user-settings limit (SCLook::KeepsExplicitFrameRate).
#include "SCGameEngine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "SCLook.h"

namespace
{
// Reaches the protected virtual through a member pointer taken in a derived scope (never instantiated).
struct FSettingsAccess : UGameUserSettings
{
    static float EffectiveLimit(UGameUserSettings* User) { return (User->*(&FSettingsAccess::GetEffectiveFrameRateLimit))(); }
};
}

float USCGameEngine::SettingsFrameRateLimit(UGameUserSettings* User)
{
    return User ? FSettingsAccess::EffectiveLimit(User) : 0.f;
}

void USCGameEngine::SetMaxFPS(const float MaxFPS)
{
    static IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
    UGameUserSettings* User = UGameUserSettings::GetGameUserSettings();
    if (Var && User && SCLook::KeepsExplicitFrameRate(Var->GetFlags(), MaxFPS, SettingsFrameRateLimit(User)))
    {
        UE_LOG(LogTemp, Display, TEXT("LOOK frame_cap explicit t.MaxFPS %g kept over the engine's settings limit %g"), Var->GetFloat(), MaxFPS);
        return;
    }
    Super::SetMaxFPS(MaxFPS);
}
