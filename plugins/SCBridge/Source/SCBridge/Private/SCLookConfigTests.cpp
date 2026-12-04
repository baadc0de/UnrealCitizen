// SCBridge.Look.ShortRangeAO: main's selection of traced short-range AO by segment budget, kept without a saved setting.
// SCBridge.Look.ConfigParity: the viewer and the game render with the same configuration. The look lives in two
// projects' Config directories (viewer/Config, game/Config); nothing else fails when one is edited without the other
// (holistic review REND-14).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SCLook.h"
#include "SCViewerSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLookShortRangeAO, "SCBridge.Look.ShortRangeAO", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLookShortRangeAO::RunTest(const FString&)
{
    // Main's selection (LOOK-7), which the ray-traced look was adjudicated with: traced within the budget.
    TestEqual(TEXT("the budget"), SCLook::TracedShortRangeAOMaxSegments, 20000);
    TestTrue(TEXT("a Gladius alone (9270 segments): traced"), SCLook::TracesShortRangeAO(9270, -1));
    TestTrue(TEXT("at the budget: traced"), SCLook::TracesShortRangeAO(20000, -1));
    TestFalse(TEXT("a Cutlass alone (29814): screen space"), SCLook::TracesShortRangeAO(29814, -1));
    TestFalse(TEXT("console 0: screen space"), SCLook::TracesShortRangeAO(9270, 0));
    TestTrue(TEXT("console 1: traced"), SCLook::TracesShortRangeAO(62594, 1));
    // The budget is a constant, not a saved setting: a line saved under the old property (20000 on every machine that
    // ran the viewer) is ignored, and none can change the selection.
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
