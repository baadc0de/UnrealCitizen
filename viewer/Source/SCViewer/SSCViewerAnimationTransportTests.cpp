// Transport decisions through the same panel entry point as Slate and RPC.
#if WITH_DEV_AUTOMATION_TESTS
#include "SSCViewerAnimation.h"
#include "SCViewerSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCViewerAnimationTransportTest, "SCBridge.Viewer.AnimationTransport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCViewerAnimationTransportTest::RunTest(const FString&)
{
    auto* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("headless viewer"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    auto* Vehicle = Viewer->GetGameInstance()->GetWorld()->SpawnActor<ASCVehicle>();
    Vehicle->ClipCatalog = NewObject<USCClipCatalog>(Vehicle);
    auto& Clip = Vehicle->ClipCatalog->Clips.AddDefaulted_GetRef();
    Clip.Id = TEXT("Transport");
    Clip.Fps = 4;
    Clip.LastFrame = 8;
    Clip.Bindings.AddDefaulted();
    Viewer->AdoptPackageVehicle(Vehicle);

    auto Panel = SNew(SSCViewerAnimation).Subsystem(Viewer);
    using A = SSCViewerAnimation::EAction;
    auto CheckRate = [&](const TCHAR* Label, ESCClipLoop Loop, float Speed, double Frame, bool bPaused) {
        const auto* P = Vehicle->FindClipPlayback(0);
        if (!TestNotNull(Label, P)) return;
        TestTrue(FString(Label) + TEXT(" applies the requested loop mode"), P->Loop == Loop);
        TestEqual(FString(Label) + TEXT(" speed"), P->Speed, Speed);
        TestEqual(FString(Label) + TEXT(" frame"), P->Frame, Frame);
        TestEqual(FString(Label) + TEXT(" paused"), P->bPaused, bPaused);
    };
    for (const A Action : {A::First, A::Last, A::Seek, A::Step})
    {
        Panel->Transport(A::Reset);
        TestTrue(TEXT("select a fresh clip"), Panel->SelectClip(0, false));
        TestTrue(TEXT("choose ping-pong before any layer exists"), Panel->Transport(A::Loop, 2));
        TestTrue(TEXT("choose half speed before any layer exists"), Panel->Transport(A::Speed, .5));
        TestTrue(TEXT("pose without first playing"), Panel->Transport(Action, 1));
        const double Frame = Action == A::First ? 0 : Action == A::Last ? 8 : 1;
        CheckRate(TEXT("first pose"), ESCClipLoop::PingPong, .5, Frame, true);
        TestTrue(TEXT("play the posed layer"), Panel->Transport(A::Play));
        if (Frame < 8)
        {
            Vehicle->Tick(.5f);
            CheckRate(TEXT("resumed first pose"), ESCClipLoop::PingPong, .5, Frame + 1, false);
        }
    }

    Panel->Transport(A::Reset);
    Panel->Transport(A::Loop, 0);
    Panel->Transport(A::Speed, 1);
    Panel->Transport(A::Play);
    Vehicle->Tick(2);
    TestTrue(TEXT("once holds its endpoint"), Vehicle->Playback.IsEmpty());
    Panel->Transport(A::Speed, .25);
    Panel->Transport(A::First);
    CheckRate(TEXT("pose after natural completion"), ESCClipLoop::Once, .25, 0, true);
    Panel->Transport(A::Play);
    Vehicle->Tick(1);
    CheckRate(TEXT("quarter speed after completion"), ESCClipLoop::Once, .25, 1, false);

    Panel->Transport(A::Loop, 1);
    CheckRate(TEXT("change mode while live"), ESCClipLoop::Loop, .25, 1, false);
    Panel->Transport(A::Pause);
    Panel->Transport(A::Loop, 2);
    CheckRate(TEXT("change mode while paused"), ESCClipLoop::PingPong, .25, 1, true);
    Panel->Transport(A::Stop);
    Panel->Transport(A::Loop, 0);
    Panel->Transport(A::Seek, 7);
    CheckRate(TEXT("change mode after stop"), ESCClipLoop::Once, .25, 7, true);
    Panel->Transport(A::Play);
    Vehicle->Tick(2);
    TestTrue(TEXT("resumed layer finishes once instead of looping"), Vehicle->Playback.IsEmpty());
    return !HasAnyErrors();
}
#endif
