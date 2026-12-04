// SCBridge.Look.FrameCap: the player's frame cap rule (SCLook::FrameCap) and its default.
// SCBridge.Look.ConfigParity: the viewer and the game render with the same configuration. The look lives in two
// projects' Config directories (viewer/Config, game/Config); nothing else fails when one is edited without the other
// (holistic review REND-14).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SCLook.h"
#include "SCViewerSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLookFrameCap, "SCBridge.Look.FrameCap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLookFrameCap::RunTest(const FString&)
{
    TestEqual(TEXT("nothing set: the viewer's limit"), SCLook::FrameCap(-1, 0.f, 60), 60.f);
    TestEqual(TEXT("the user's engine limit replaces it"), SCLook::FrameCap(-1, 120.f, 60), 120.f);
    TestEqual(TEXT("the console outranks both"), SCLook::FrameCap(30, 120.f, 60), 30.f);
    TestEqual(TEXT("console 0: uncapped"), SCLook::FrameCap(0, 120.f, 60), 0.f);
    TestEqual(TEXT("viewer limit 0: uncapped"), SCLook::FrameCap(-1, 0.f, 0), 0.f);
    TestEqual(TEXT("a negative viewer limit is none"), SCLook::FrameCap(-1, 0.f, -5), 0.f);
    // A saved setting (the running value may be a user's); a machine without a saved value runs at 60, the stream's rate.
    TestNotNull(TEXT("a saved setting"), USCViewerSettings::StaticClass()->FindPropertyByName(TEXT("FrameRateLimit")));
    TestEqual(TEXT("60 fps by default"), USCViewerSettings::DefaultFrameRateLimit, 60);
    // REND-1: the traced short-range AO budget is gone, so a line saved under it (20000 on every machine that ran the
    // viewer) cannot bring a second owner of contact occlusion back.
    TestNull(TEXT("no saved traced-AO budget"), USCViewerSettings::StaticClass()->FindPropertyByName(TEXT("TracedShortRangeAOMaxSegments")));
    return true;
}

namespace
{
// The settings of an ini file by section, in file order, comments and blank lines dropped.
TMap<FString, TArray<FString>> IniSections(const FString& Path, bool& bRead)
{
    TMap<FString, TArray<FString>> Out;
    TArray<FString> Lines;
    bRead = FFileHelper::LoadFileToStringArray(Lines, *Path);
    FString Section;
    for (FString Line : Lines)
    {
        Line.TrimStartAndEndInline();
        if (Line.IsEmpty() || Line.StartsWith(TEXT(";"))) continue;
        if (Line.StartsWith(TEXT("[")) && Line.EndsWith(TEXT("]"))) Section = Line.Mid(1, Line.Len() - 2);
        else Out.FindOrAdd(Section).Add(Line);
    }
    return Out;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLookConfigParity, "SCBridge.Look.ConfigParity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLookConfigParity::RunTest(const FString&)
{
    // Both projects sit side by side in the repository (viewer/, game/), whichever of them runs the test.
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".."));
    struct FFile { const TCHAR* Name; TArray<FString> Sections; }; // no sections named: every section
    const FFile Files[] = {
        {TEXT("DefaultEngine.ini"), {TEXT("/Script/Engine.RendererSettings"), TEXT("SystemSettings"), TEXT("/Script/Engine.Engine")}},
        {TEXT("DefaultScalability.ini"), {}},
        {TEXT("DefaultGameUserSettings.ini"), {TEXT("/Script/Engine.GameUserSettings")}},
        {TEXT("Windows/WindowsEngine.ini"), {}},
    };
    for (const FFile& File : Files)
    {
        bool bViewer = false, bGame = false;
        const TMap<FString, TArray<FString>> Viewer = IniSections(Root / TEXT("viewer/Config") / File.Name, bViewer);
        const TMap<FString, TArray<FString>> Game = IniSections(Root / TEXT("game/Config") / File.Name, bGame);
        if (!TestTrue(*FString::Printf(TEXT("%s is read from both projects under %s"), File.Name, *Root), bViewer && bGame)) continue;
        TArray<FString> Names = File.Sections;
        if (Names.IsEmpty())
        {
            Viewer.GetKeys(Names);
            for (const auto& [Name, Lines] : Game) Names.AddUnique(Name);
        }
        for (const FString& Name : Names)
        {
            const TArray<FString>* A = Viewer.Find(Name);
            const TArray<FString>* B = Game.Find(Name);
            if (!TestTrue(*FString::Printf(TEXT("%s [%s] is in both projects"), File.Name, *Name), A && B)) continue;
            TestEqual(*FString::Printf(TEXT("%s [%s]: the same number of settings"), File.Name, *Name), A->Num(), B->Num());
            for (int32 I = 0; I < FMath::Min(A->Num(), B->Num()); ++I)
                TestEqual(*FString::Printf(TEXT("%s [%s] setting %d"), File.Name, *Name, I), (*A)[I], (*B)[I]);
        }
    }
    return true;
}
#endif
