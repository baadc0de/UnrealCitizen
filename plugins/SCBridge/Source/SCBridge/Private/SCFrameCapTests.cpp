// The player's frame cap: who wins, the spacing of the frames, the steps of its button, the viewer's default.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "SCFrameCap.h"
#include "SCViewerSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCFrameCapTest, "SCBridge.Viewer.FrameCap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCFrameCapTest::RunTest(const FString&)
{
    using namespace SCFrameCap;
    auto With = [](TFunctionRef<void(FState&)> Change) { FState S; S.Setting = 60; Change(S); return Effective(S); };
    TestEqual(TEXT("the player's cap"), With([](FState&) {}), 60);
    TestEqual(TEXT("none"), With([](FState& S) { S.Setting = 0; }), 0);
    TestEqual(TEXT("a sequence's lock or the engine's own limit holds instead"), With([](FState& S) { S.EngineLimit = 24; }), 0);
    TestEqual(TEXT("`t.MaxFPS 0` at the console: no cap"), With([](FState& S) { S.bEngineExplicit = true; }), 0);
    TestEqual(TEXT("the editor, tests, captures"), With([](FState& S) { S.bUnattended = true; }), 0);
    TestEqual(TEXT("not while loading"), With([](FState& S) { S.bLoading = true; }), 0);

    // Frames of 5 ms work under a cap of 60: 60 a second, evenly; a frame of 100 ms is not made up for by a rush.
    constexpr double Period = 1. / 60;
    double Now = 10, Due = 0, Last = 0;
    for (int32 Frame = 0; Frame < 120; ++Frame)
    {
        const double Start = FMath::Max(Now, Due);
        if (Frame > 0 && !TestTrue(TEXT("one period apart"), FMath::IsNearlyEqual(Start - Last, Period, 1e-9))) break;
        Due = NextDue(Due, Start, Period);
        Last = Start;
        Now = Start + 0.005;
    }
    Now = Last + 0.1;
    Due = NextDue(Due, Now, Period);
    TestTrue(TEXT("after a long frame the spacing starts again"), FMath::IsNearlyEqual(Due, Now + Period, 1e-9));

    TestEqual(TEXT("button: none, 30"), Following(0), 30);
    TestEqual(TEXT("button: 30, 60"), Following(30), 60);
    TestEqual(TEXT("button: a value of the console's"), Following(90), 120);
    TestEqual(TEXT("button: 120, none"), Following(120), 0);

    // A loader outside of the viewer's own (cargo boxes) lifts the cap for the frame after the one it worked in.
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (TestNotNull(TEXT("viewer"), Viewer))
    {
        Viewer->SetEnvironment(TEXT("none")); // a new viewer has its hangar still to load
        TestFalse(TEXT("nothing loads"), Viewer->IsLoadingByFrames());
        Viewer->NoteLoading();
        const uint64 Frame = GFrameCounter;
        GFrameCounter = Frame + 1;
        TestTrue(TEXT("reported in the last frame"), Viewer->IsLoadingByFrames());
        GFrameCounter = Frame + 2;
        TestFalse(TEXT("over two frames later"), Viewer->IsLoadingByFrames());
        GFrameCounter = Frame;
        USCViewerSubsystem::DestroyHeadless(Viewer);
    }

    FConfigFile File;
    File.Read(FPaths::ProjectConfigDir() / TEXT("DefaultGameUserSettings.ini"));
    int32 Default = 0;
    File.GetInt(TEXT("/Script/SCBridge.SCViewerSettings"), TEXT("FrameCap"), Default);
    TestEqual(TEXT("the viewer starts with 60, the game with none"), Default, FString(FApp::GetProjectName()) == TEXT("SCViewer") ? 60 : 0);
    return true;
}
#endif
