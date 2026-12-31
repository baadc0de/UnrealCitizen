// WP-W9 §5.4 (L): planet launch settings read-back and single-line refusal.
#include "Planet/SCPlanetLaunchSettings.h"
#include "HAL/IConsoleManager.h"

namespace SCPlanetLaunchSettings
{
FString LaunchIniArgument()
{
    return FString::Printf(
        TEXT("-ini:Engine:[SystemSettings]:r.Nanite.Streaming.NumInitialRootPages=%d,"
             "[SystemSettings]:r.Nanite.MaxNodes=%d,"
             "[SystemSettings]:r.Shadow.Virtual.MaxPhysicalPages=%d"),
        RequiredInitialRootPages, RequiredMaxNodes, RequiredMaxShadowPhysicalPages);
}

bool CheckWithReader(TFunctionRef<bool(const TCHAR*, int32&)> ReadInt, FString& OutError,
                     FSCPlanetLaunchSettingsSnapshot* OutSnapshot)
{
    FSCPlanetLaunchSettingsSnapshot Snap;
    const bool bHasRoot = ReadInt(TEXT("r.Nanite.Streaming.NumInitialRootPages"), Snap.InitialRootPages);
    const bool bHasNodes = ReadInt(TEXT("r.Nanite.MaxNodes"), Snap.MaxNodes);
    const bool bHasShadow = ReadInt(TEXT("r.Shadow.Virtual.MaxPhysicalPages"), Snap.MaxShadowPhysicalPages);
    int32 Clipmap = -1;
    if (ReadInt(TEXT("r.Shadow.Virtual.Clipmap.LastLevel"), Clipmap))
    {
        Snap.ShadowClipmapLastLevel = Clipmap;
    }

    TArray<FString> Problems;
    if (!bHasRoot)
    {
        Problems.Add(FString::Printf(TEXT("r.Nanite.Streaming.NumInitialRootPages missing (need >= %d)"), RequiredInitialRootPages));
    }
    else if (Snap.InitialRootPages < RequiredInitialRootPages)
    {
        Problems.Add(FString::Printf(TEXT("r.Nanite.Streaming.NumInitialRootPages=%d (need >= %d)"),
                                     Snap.InitialRootPages, RequiredInitialRootPages));
    }

    if (!bHasNodes)
    {
        Problems.Add(FString::Printf(TEXT("r.Nanite.MaxNodes missing (need >= %d)"), RequiredMaxNodes));
    }
    else if (Snap.MaxNodes < RequiredMaxNodes)
    {
        Problems.Add(FString::Printf(TEXT("r.Nanite.MaxNodes=%d (need >= %d)"), Snap.MaxNodes, RequiredMaxNodes));
    }

    if (!bHasShadow)
    {
        Problems.Add(FString::Printf(TEXT("r.Shadow.Virtual.MaxPhysicalPages missing (need >= %d)"), RequiredMaxShadowPhysicalPages));
    }
    else if (Snap.MaxShadowPhysicalPages < RequiredMaxShadowPhysicalPages)
    {
        Problems.Add(FString::Printf(TEXT("r.Shadow.Virtual.MaxPhysicalPages=%d (need >= %d)"),
                                     Snap.MaxShadowPhysicalPages, RequiredMaxShadowPhysicalPages));
    }

    Snap.bOk = Problems.IsEmpty();
    if (OutSnapshot) *OutSnapshot = Snap;
    if (Snap.bOk)
    {
        OutError.Empty();
        return true;
    }
    OutError = FString::Printf(TEXT("Missing planet launch settings (%s); pass %s"),
                               *FString::Join(Problems, TEXT(", ")), *LaunchIniArgument());
    return false;
}

bool Check(FString& OutError, FSCPlanetLaunchSettingsSnapshot* OutSnapshot)
{
    auto ReadFromConsole = [](const TCHAR* Name, int32& OutValue) -> bool {
        if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
        {
            OutValue = Var->GetInt();
            return true;
        }
        return false;
    };
    return CheckWithReader(ReadFromConsole, OutError, OutSnapshot);
}
} // namespace SCPlanetLaunchSettings
