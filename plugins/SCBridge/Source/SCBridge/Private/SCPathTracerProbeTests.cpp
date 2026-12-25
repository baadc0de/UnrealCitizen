// waitpt's probe reads the path tracer of one viewport: another path-traced view in the same process does not count.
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

/** One path-traced view of the world with its own view state, drawn to a texture. */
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
    void Draw(UWorld* World, const TSharedRef<FSCPathTracerProbe, ESPMode::ThreadSafe>& Probe)
    {
        FEngineShowFlags Flags(ESFIM_Game);
        Flags.AsMutable<FLightingShowFlags>().SetPathTracing(true);
        Flags.AsMutable<FPostProcessShowFlags>().SetScreenPercentage(false);
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Output(), World->Scene, Flags).SetTime(FGameTime::CreateUndilated(0, 1.f / 30.f)));
        Family.ViewExtensions.Add(Probe);
        Family.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(Family, 1.f));
        FSceneViewInitOptions Init;
        Init.ViewFamily = &Family;
        Init.SetViewRectangle(FIntRect(0, 0, Side, Side));
        Init.ViewOrigin = FVector::ZeroVector;
        Init.ViewRotationMatrix = FMatrix::Identity;
        Init.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_HALF_PI / 2, 1.f, 1.f, 10.f);
        Init.SceneViewStateInterface = State.GetForWorld(World);
        FSceneView* View = new FSceneView(Init);
        Family.Views.Add(View);
        View->StartFinalPostprocessSettings(Init.ViewOrigin);
        View->EndFinalPostprocessSettings(Init);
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
    return true;
}
#endif
