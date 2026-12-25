// waitpt's probe reads the path tracer of one viewport's first view: another path-traced view in the same process does not count.
#if WITH_DEV_AUTOMATION_TESTS
#include "CanvasTypes.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineModule.h"
#include "LegacyScreenPercentageDriver.h"
#include "Misc/AutomationTest.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "SCPathTracerProbe.h"
#include "SceneInterface.h"
#include "SceneViewStateReference.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
constexpr int32 Side = 64;
constexpr int32 MaxFrames = 600;

/** One path-traced view of the world with its own view state, drawn to a texture; Beside: a second player's in the same frame, to its right. */
struct FTracedView
{
    TStrongObjectPtr<UTextureRenderTarget2D> Texture;
    FSceneViewStateReference State;

    FTracedView() : Texture(NewObject<UTextureRenderTarget2D>())
    {
        Texture->InitCustomFormat(Side, Side, PF_FloatRGBA, true);
        Texture->UpdateResourceImmediate();
    }
    FRenderTarget* Output() const { return Texture->GameThread_GetRenderTargetResource(); }
    void Draw(UWorld* World, const TSharedRef<FSCPathTracerProbe, ESPMode::ThreadSafe>& Probe, FSceneViewStateReference* Beside = nullptr)
    {
        FEngineShowFlags Flags(ESFIM_Game);
        Flags.AsMutable<FLightingShowFlags>().SetPathTracing(true);
        Flags.AsMutable<FPostProcessShowFlags>().SetScreenPercentage(false);
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Output(), World->Scene, Flags).SetTime(FGameTime::CreateUndilated(0, 1.f / 30.f)));
        Family.ViewExtensions.Add(Probe);
        Family.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(Family, 1.f));
        const int32 Players = Beside ? 2 : 1;
        for (int32 I = 0; I < Players; ++I)
        {
            FSceneViewInitOptions Init;
            Init.ViewFamily = &Family;
            Init.SetViewRectangle(FIntRect(I * Side / Players, 0, (I + 1) * Side / Players, Side));
            Init.ViewOrigin = FVector::ZeroVector;
            Init.ViewRotationMatrix = FMatrix::Identity;
            Init.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_HALF_PI / 2, 1.f, 1.f, 10.f);
            Init.SceneViewStateInterface = (I == 0 ? State : *Beside).GetForWorld(World);
            FSceneView* View = new FSceneView(Init);
            Family.Views.Add(View);
            View->StartFinalPostprocessSettings(Init.ViewOrigin);
            View->EndFinalPostprocessSettings(Init);
        }
        FCanvas Canvas(Output(), nullptr, World, World->GetShaderPlatform());
        GetRendererModule().BeginRenderingViewFamily(&Canvas, &Family);
        FlushRenderingCommands();
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPathTracerProbeTest, "SCBridge.RenderGpu.PathTracerProbe",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FSCPathTracerProbeTest::RunTest(const FString&)
{
    UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    if (!World || !World->Scene) { AddError(TEXT("Run in a rendered game world")); return false; }
    TSharedRef<FSCPathTracerProbe, ESPMode::ThreadSafe> Probe = FSceneViewExtensions::NewExtension<FSCPathTracerProbe>();
    FTracedView Ours, Other;

    // The other view's image goes on accumulating while ours has not been drawn yet: nothing of it is taken for ours.
    TestTrue(TEXT("another viewport than none"), Probe->Watch(Ours.Output()));
    for (int32 I = 0; I < 8; ++I) Other.Draw(World, Probe);
    TestEqual(TEXT("frames counted for another viewport"), int32(Probe->Frames.load()), 0);
    TestEqual(TEXT("samples of another viewport"), int32(Probe->Samples.load()), -1);

    // (A frame has no sample while the ray tracing pipeline is still being compiled.)
    int32 Drawn = 0;
    for (; Drawn < 3 || (Probe->Samples < 1 && Drawn < MaxFrames); ++Drawn) Ours.Draw(World, Probe);
    const int32 Mine = int32(Probe->Samples.load());
    TestEqual(TEXT("frames counted for the watched viewport"), int32(Probe->Frames.load()), Drawn);
    TestTrue(*FString::Printf(TEXT("its samples (%d)"), Mine), Mine >= 1 && Mine <= Drawn);
    Other.Draw(World, Probe);
    TestEqual(TEXT("samples after the other viewport's next frame"), int32(Probe->Samples.load()), Mine);

    TestFalse(TEXT("the same viewport again"), Probe->Watch(Ours.Output()));
    TestTrue(TEXT("the viewport changes"), Probe->Watch(Other.Output()));
    TestEqual(TEXT("its samples are unknown until it is drawn"), int32(Probe->Samples.load()), -1);
    // Its own count is ahead of ours, unless both views have all the samples they are drawn with (one, at the least).
    Other.Draw(World, Probe);
    const int32 Goal = FMath::Min(Mine + 1, int32(Probe->Target.load()));
    for (int32 I = 0; I < MaxFrames && Probe->Samples < Goal; ++I) Other.Draw(World, Probe);
    TestTrue(*FString::Printf(TEXT("the other viewport's own count (%d of at least %d)"), int32(Probe->Samples.load()), Goal), Probe->Samples >= Goal);

    // Two players in one viewport: the second one's image has several samples when the first one's starts anew.
    FTracedView Earlier, Shared;
    FSceneViewStateReference Second;
    for (int32 I = 0; I < 4; ++I) Earlier.Draw(World, Probe, &Second);
    Probe->Watch(Shared.Output());
    const int64 Before = Probe->Frames;
    Shared.Draw(World, Probe, &Second);
    TestEqual(TEXT("a frame with two players' views counts once"), int32(Probe->Frames - Before), 1);
    TestTrue(*FString::Printf(TEXT("the first player's count (%d of a first frame)"), int32(Probe->Samples.load())), Probe->Samples >= 0 && Probe->Samples <= 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPipelinesFirstTest, "SCBridge.Render.PipelinesFirst", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPipelinesFirstTest::RunTest(const FString&)
{
    IConsoleVariable* Beside = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.NonBlockingPipelineCreation"));
    if (!TestNotNull(TEXT("the engine's setting"), Beside)) return false;
    const int32 Before = Beside->GetInt();
    TSharedPtr<FSCPipelinesFirst> One = FSCPipelinesFirst::Hold(), Two = FSCPipelinesFirst::Hold();
    TestEqual(TEXT("while two routes hold it"), Beside->GetInt(), 0);
    TestTrue(TEXT("and it is in force"), FSCPipelinesFirst::IsInForce());
    One.Reset();
    TestEqual(TEXT("while one holds it"), Beside->GetInt(), 0);
    Two.Reset();
    TestEqual(TEXT("after the last one"), Beside->GetInt(), Before);
    One = FSCPipelinesFirst::Hold();
    TestEqual(TEXT("held again"), Beside->GetInt(), 0);
    One.Reset();
    TestEqual(TEXT("and let go again"), Beside->GetInt(), Before);
    // Somebody else's code has set it, before or meanwhile: that is what is back.
    Beside->Set(2, ECVF_SetByCode, TEXT("SomebodyElse"));
    One = FSCPipelinesFirst::Hold();
    TestEqual(TEXT("held over a value set by code"), Beside->GetInt(), 0);
    One.Reset();
    TestEqual(TEXT("the value set by code is back"), Beside->GetInt(), 2);
    One = FSCPipelinesFirst::Hold();
    Beside->Set(3, ECVF_SetByCode, TEXT("SomebodyElse"));
    TestEqual(TEXT("held against a value set meanwhile"), Beside->GetInt(), 0);
    One.Reset();
    TestEqual(TEXT("the value set meanwhile is in force"), Beside->GetInt(), 3);
    Beside->Unset(ECVF_SetByCode, TEXT("SomebodyElse"));
    TestEqual(TEXT("and nothing of it is left"), Beside->GetInt(), Before);
    // A value typed at the console is above it: the route is told.
    One = FSCPipelinesFirst::Hold();
    Beside->Set(1, ECVF_SetByConsole);
    TestFalse(TEXT("not in force against the console"), FSCPipelinesFirst::IsInForce());
    Beside->Unset(ECVF_SetByConsole);
    TestTrue(TEXT("in force again"), FSCPipelinesFirst::IsInForce());
    One.Reset();
    TestEqual(TEXT("as it was before the test"), Beside->GetInt(), Before);
    return true;
}
#endif
