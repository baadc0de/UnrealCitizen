// SCBridge.Look.FrameCap: the player's frame cap: its value (SCLook::FrameCap) and default, which runs are exempt and
// that this is read live (FFrameCapRun), the cap's steps (taken, kept over the engine's apply, released while a route,
// capture or automation runs, taken again), and an explicit t.MaxFPS surviving the engine applying its settings, on the
// real variable with a real apply after a VSync change.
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
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "CoreGlobals.h"
#include "Misc/App.h"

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

    // Exemptions: each of these alone, and none for a player's run.
    using SCLook::FFrameCapRun;
    TestFalse(TEXT("a player's run is not exempt"), FFrameCapRun().Exempt());
    bool FFrameCapRun::* const Flags[] = {&FFrameCapRun::bEditor,     &FFrameCapRun::bCommandlet,   &FFrameCapRun::bNullRHI,
                                          &FFrameCapRun::bUnattended, &FFrameCapRun::bBenchmark,    &FFrameCapRun::bAgentMode,
                                          &FFrameCapRun::bDumpingMovie, &FFrameCapRun::bFixedTimeStep, &FFrameCapRun::bHeld};
    for (int32 I = 0; I < UE_ARRAY_COUNT(Flags); ++I)
    {
        FFrameCapRun Run;
        Run.*Flags[I] = true;
        TestTrue(*FString::Printf(TEXT("exempt by flag %d"), I), Run.Exempt());
    }
    // Read live, not once: this test is automation that started long after the first tick, and a route's hold shows at once.
    TestTrue(TEXT("live: automation running now"), FFrameCapRun::Live().bUnattended && FFrameCapRun::Live().Exempt());
    const bool bHeldBefore = FFrameCapRun::Live().bHeld;
    int32 Route = 0;
    SCLook::HoldFrameCap(&Route, true);
    SCLook::HoldFrameCap(&Route, true);
    TestTrue(TEXT("live: a route holds the cap off"), FFrameCapRun::Live().bHeld);
    SCLook::HoldFrameCap(&Route, false);
    TestEqual(TEXT("live: the hold ends with the route"), FFrameCapRun::Live().bHeld, bHeldBefore);
    const bool bFixedBefore = FApp::UseFixedTimeStep();
    FApp::SetUseFixedTimeStep(true);
    TestTrue(TEXT("live: an offline render's fixed time step"), FFrameCapRun::Live().bFixedTimeStep);
    FApp::SetUseFixedTimeStep(bFixedBefore);
    const int32 DumpBefore = GIsDumpingMovie;
    GIsDumpingMovie = 1;
    TestTrue(TEXT("live: -DumpMovie"), FFrameCapRun::Live().bDumpingMovie);
    GIsDumpingMovie = DumpBefore;

    // The steps (pure). A player's run: the cap is taken, and taken again after the engine's apply wrote its unset limit.
    {
        SCLook::FFrameCapState S;
        TestTrue(TEXT("taken"), SCLook::StepFrameCap(S, false, 0.f, false, 60.f, 0.f) == TOptional<float>(60.f));
        TestFalse(TEXT("kept: nothing to write"), SCLook::StepFrameCap(S, false, 60.f, false, 60.f, 0.f).IsSet());
        TestTrue(TEXT("the engine's apply wrote 0: taken again"), SCLook::StepFrameCap(S, false, 0.f, false, 60.f, 0.f) == TOptional<float>(60.f));
        // A route, a capture or automation starts later in the process: released while it runs, taken again after.
        TestTrue(TEXT("exempt: released to the engine's limit"), SCLook::StepFrameCap(S, true, 60.f, false, 60.f, 0.f) == TOptional<float>(0.f));
        TestFalse(TEXT("exempt: nothing more"), SCLook::StepFrameCap(S, true, 0.f, false, 60.f, 0.f).IsSet());
        TestTrue(TEXT("it ended: taken again"), SCLook::StepFrameCap(S, false, 0.f, false, 60.f, 0.f) == TOptional<float>(60.f));
        TestTrue(TEXT("exempt, the user's engine limit 120: released to it"), SCLook::StepFrameCap(S, true, 60.f, false, 60.f, 120.f) == TOptional<float>(120.f));
    }
    {
        // Exempt from the start: a value that is not the viewer's is left alone.
        SCLook::FFrameCapState S;
        TestFalse(TEXT("exempt, not ours"), SCLook::StepFrameCap(S, true, 30.f, false, 60.f, 0.f).IsSet());
    }
    {
        // An explicit value (console, command line) is theirs: never written over, remembered, and put back after an apply.
        SCLook::FFrameCapState S;
        SCLook::StepFrameCap(S, false, 0.f, false, 60.f, 0.f);
        TestFalse(TEXT("explicit 30: not written over"), SCLook::StepFrameCap(S, false, 30.f, true, 60.f, 0.f).IsSet());
        TestTrue(TEXT("explicit 30: remembered, the cap no longer ours"), S.Explicit == TOptional<float>(30.f) && !S.bOwned);
        TestFalse(TEXT("explicit and exempt: not released either"), SCLook::StepFrameCap(S, true, 30.f, true, 60.f, 0.f).IsSet());
        TestTrue(TEXT("the apply wrote 0 at the same priority: 30 is put back"), SCLook::ExplicitFrameRateToRestore(S, 0.f, true) == TOptional<float>(30.f));
        TestFalse(TEXT("the apply left it: nothing to put back"), SCLook::ExplicitFrameRateToRestore(S, 30.f, true).IsSet());
        TestFalse(TEXT("no explicit priority: nothing to put back"), SCLook::ExplicitFrameRateToRestore(S, 0.f, false).IsSet());
        TestFalse(TEXT("explicit 0 (a route's t.MaxFPS 0): stays 0"), SCLook::StepFrameCap(S, false, 0.f, true, 60.f, 0.f).IsSet());
        TestTrue(TEXT("explicit 0: remembered"), S.Explicit == TOptional<float>(0.f));
    }

    // The real variable and a real apply: `t.MaxFPS 30` at the console, then the engine applies its settings after a
    // VSync change. UEngine::SetMaxFPS writes the engine's limit at the priority the variable has; the explicit 30 stays.
    IConsoleVariable* MaxFPS = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
    UGameUserSettings* User = GEngine ? GEngine->GetGameUserSettings() : nullptr;
    if (TestTrue(TEXT("t.MaxFPS and the engine's user settings"), MaxFPS && User))
    {
        const FString Before = MaxFPS->GetString();
        const EConsoleVariableFlags BeforeBy = EConsoleVariableFlags(MaxFPS->GetFlags() & ECVF_SetByMask);
        const SCLook::FFrameCapState StateBefore = SCLook::FrameCapState();
        const bool bVSync = User->IsVSyncEnabled();
        const float Explicit = User->GetFrameRateLimit() == 30.f ? 45.f : 30.f; // not what the apply writes (the user's limit, or none)
        SCLook::FrameCapState() = SCLook::FFrameCapState();
        MaxFPS->Set(Explicit, ECVF_SetByConsole);
        SCLook::FollowFrameCap(FFrameCapRun()); // a player's tick: sees the explicit value (and binds the engine's delegate)
        TestEqual(TEXT("a player's tick leaves the explicit value"), MaxFPS->GetFloat(), Explicit);
        TestTrue(TEXT("and remembers it"), SCLook::FrameCapState().Explicit == TOptional<float>(Explicit));
        for (const bool bChangeVSync : {false, true})
        {
            if (bChangeVSync) User->SetVSyncEnabled(!bVSync);
            User->ApplyNonResolutionSettings(); // what ApplySettings does besides the resolution
            TestNotEqual(TEXT("the engine's apply wrote its own limit over the explicit value"), MaxFPS->GetFloat(), Explicit);
            User->RequestUIUpdate(); // ApplySettings' next step: the engine's delegate
            TestEqual(*FString::Printf(TEXT("the explicit value is back (VSync changed: %d)"), bChangeVSync), MaxFPS->GetFloat(), Explicit);
            TestTrue(TEXT("at the priority it had"), EConsoleVariableFlags(MaxFPS->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole);
            SCLook::FollowFrameCap(FFrameCapRun());
            TestEqual(TEXT("and the next tick leaves it"), MaxFPS->GetFloat(), Explicit);
        }
        // Without an explicit value the apply's write is the engine's to make: nothing is put back.
        User->SetVSyncEnabled(bVSync);
        SCLook::FrameCapState() = SCLook::FFrameCapState();
        User->ApplyNonResolutionSettings();
        const float Engine = MaxFPS->GetFloat();
        User->RequestUIUpdate();
        TestTrue(TEXT("no explicit value remembered: the engine's limit stays"), MaxFPS->GetFloat() == Engine && Engine != Explicit);
        MaxFPS->Unset(ECVF_SetByConsole);
        if (MaxFPS->GetString() != Before) MaxFPS->Set(*Before, BeforeBy);
        SCLook::FrameCapState() = StateBefore;
    }
    return true;
}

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
