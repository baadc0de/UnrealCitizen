// SCBridge.Look.FrameCap: the player's frame cap: its value (SCLook::FrameCap) and default, which runs are exempt and
// that this is read live (FFrameCapRun, FFrameCapHold), the cap's steps (taken, kept over the engine's apply, released
// while a route, capture or automation runs, taken again), and an explicit t.MaxFPS surviving the engine's write of its
// settings limit (USCGameEngine) at startup and in the frame it was set.
// SCBridge.Look.ShortRangeAO: main's selection of traced short-range AO by segment budget, kept without a saved setting.
// SCBridge.Look.ConfigParity: the viewer and the game render with the same configuration. The look lives in two
// projects' Config directories (viewer/Config, game/Config); nothing else fails when one is edited without the other
// (holistic review REND-14).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SCLook.h"
#include "SCGameEngine.h"
#include "Misc/ConfigCacheIni.h"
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
    {
        // A capture's hold (RPC /record): taken when it starts, released when it stops, and when its owner is destroyed.
        SCLook::FFrameCapHold Capture;
        Capture.Set(true);
        TestTrue(TEXT("live: a capture holds the cap off"), FFrameCapRun::Live().bHeld);
        Capture.Set(false);
        TestEqual(TEXT("live: released when it stops"), FFrameCapRun::Live().bHeld, bHeldBefore);
        Capture.Set(true);
    }
    TestEqual(TEXT("live: released when its owner is destroyed"), FFrameCapRun::Live().bHeld, bHeldBefore);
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
        // An explicit value (console, command line) is theirs: never written over, even in an exempt run.
        SCLook::FFrameCapState S;
        SCLook::StepFrameCap(S, false, 0.f, false, 60.f, 0.f);
        TestFalse(TEXT("explicit 30: not written over"), SCLook::StepFrameCap(S, false, 30.f, true, 60.f, 0.f).IsSet());
        TestFalse(TEXT("explicit 30: the cap is no longer ours"), S.bOwned);
        TestFalse(TEXT("explicit and exempt: not released either"), SCLook::StepFrameCap(S, true, 30.f, true, 60.f, 0.f).IsSet());
        TestFalse(TEXT("explicit 0 (a route's t.MaxFPS 0): stays 0"), SCLook::StepFrameCap(S, false, 0.f, true, 60.f, 0.f).IsSet());
    }
    // The engine's write of its settings limit (pure): refused over an explicit value, any other engine write passes.
    TestTrue(TEXT("console 30, the settings' 0: kept"), SCLook::KeepsExplicitFrameRate(ECVF_SetByConsole, 0.f, 0.f));
    TestTrue(TEXT("command line 30, the settings' 0: kept"), SCLook::KeepsExplicitFrameRate(ECVF_SetByCommandline, 0.f, 0.f));
    TestTrue(TEXT("device profile (-ForceDPCVars), the settings' 120: kept"), SCLook::KeepsExplicitFrameRate(ECVF_SetByDeviceProfile, 120.f, 120.f));
    TestTrue(TEXT("a negative settings limit is written as 0: kept"), SCLook::KeepsExplicitFrameRate(ECVF_SetByConsole, 0.f, -1.f));
    TestFalse(TEXT("the viewer's own cap (game setting): the engine writes"), SCLook::KeepsExplicitFrameRate(ECVF_SetByGameSetting, 0.f, 0.f));
    TestFalse(TEXT("scalability: the engine writes"), SCLook::KeepsExplicitFrameRate(ECVF_SetByScalability, 0.f, 0.f));
    TestFalse(TEXT("another engine write (a sequence locking 24 fps): passes"), SCLook::KeepsExplicitFrameRate(ECVF_SetByConsole, 24.f, 0.f));

    // Both projects start the game with USCGameEngine (ConfigParity keeps the two DefaultEngine.ini equal).
    FString GameEngine;
    GConfig->GetString(TEXT("/Script/Engine.Engine"), TEXT("GameEngine"), GameEngine, GEngineIni);
    TestEqual(TEXT("the game engine class"), GameEngine, FString(TEXT("/Script/SCBridge.SCGameEngine")));

    // The real variable and the engine's real writes. UGameUserSettings::SetFrameRateLimitCVar is
    // GEngine->SetMaxFPS(max(GetEffectiveFrameRateLimit(), 0)), at UGameEngine::Init (before any tick: the saved settings
    // over a command-line value) and at every apply; here it is called on USCGameEngine's default object as GEngine would
    // be (SetMaxFPS keeps no state; a new engine object would null GEngine when collected, UEngine::FinishDestroy).
    IConsoleVariable* MaxFPS = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
    UGameUserSettings* User = GEngine ? GEngine->GetGameUserSettings() : nullptr;
    USCGameEngine* Engine = GetMutableDefault<USCGameEngine>();
    if (TestTrue(TEXT("t.MaxFPS, the engine's user settings, a USCGameEngine"), MaxFPS && User && Engine))
    {
        const FString Before = MaxFPS->GetString();
        const EConsoleVariableFlags BeforeBy = EConsoleVariableFlags(MaxFPS->GetFlags() & ECVF_SetByMask);
        const SCLook::FFrameCapState StateBefore = SCLook::FrameCapState();
        const float Limit = FMath::Max(USCGameEngine::SettingsFrameRateLimit(User), 0.f);
        const float Explicit = Limit == 30.f ? 45.f : 30.f; // not what the engine writes
        auto By = [MaxFPS] { return EConsoleVariableFlags(MaxFPS->GetFlags() & ECVF_SetByMask); };
        // Startup: -ForceDPCVars / -dpcvars (device profile) or an ini on the command line set it, then Init applies the
        // saved settings; no tick in between.
        for (const EConsoleVariableFlags StartBy : {ECVF_SetByDeviceProfile, ECVF_SetByCommandline})
        {
            MaxFPS->Set(Explicit, StartBy);
            Engine->SetMaxFPS(Limit);
            TestEqual(TEXT("startup: the explicit value survives the engine's first apply"), MaxFPS->GetFloat(), Explicit);
            TestTrue(TEXT("startup: at its priority"), By() == StartBy);
            SCLook::FrameCapState() = SCLook::FFrameCapState();
            SCLook::FollowFrameCap(FFrameCapRun()); // the first player's tick after it
            TestEqual(TEXT("startup: the first tick leaves it"), MaxFPS->GetFloat(), Explicit);
        }
        // `t.MaxFPS <n>` and an apply in one console batch (sc.Look.ApplyGameSettings maxfps <n>): set, then the engine's
        // write, no tick in between; twice, over an earlier explicit value.
        for (const float Set : {Explicit + 5.f, Explicit + 10.f})
        {
            MaxFPS->Set(Set, ECVF_SetByConsole);
            Engine->SetMaxFPS(Limit);
            TestEqual(TEXT("set and apply in one frame: the set value stays"), MaxFPS->GetFloat(), Set);
            TestTrue(TEXT("set and apply in one frame: at console priority"), By() == ECVF_SetByConsole);
        }
        // Without an explicit value the engine's write is the engine's to make (the viewer's cap takes it back next tick).
        MaxFPS->Unset(ECVF_SetByConsole);
        MaxFPS->Unset(ECVF_SetByCommandline);
        MaxFPS->Unset(ECVF_SetByDeviceProfile);
        MaxFPS->Set(60.f, ECVF_SetByGameSetting);
        Engine->SetMaxFPS(Limit);
        TestEqual(TEXT("no explicit value: the engine writes its limit"), MaxFPS->GetFloat(), Limit);
        // Another engine write (a sequence locking its frame rate) passes over an explicit value.
        MaxFPS->Set(Explicit, ECVF_SetByConsole);
        Engine->SetMaxFPS(Limit + 24.f);
        TestEqual(TEXT("a sequence's lock passes"), MaxFPS->GetFloat(), Limit + 24.f);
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
