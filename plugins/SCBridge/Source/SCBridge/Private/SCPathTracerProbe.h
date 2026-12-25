// Reads the path tracer's accumulated sample count from the view state of one viewport's path-traced views, and the count it
// stops at (rendering thread, once the view is drawn). Behind the route command `waitpt` (SCViewerAutomation.cpp).
#pragma once
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "PathTracingSampleAccess.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ShowFlags/LightingShowFlags.h"
#include <atomic>

class FSCPathTracerProbe final : public FSceneViewExtensionBase
{
public:
    explicit FSCPathTracerProbe(const FAutoRegister& AutoRegister) : FSceneViewExtensionBase(AutoRegister) {}
    /** From now on only views drawn to Viewport count: an editor viewport or a second play session can be path traced beside it.
     *  True when that is another one than before; its count is then unknown until its next view. */
    bool Watch(const FRenderTarget* Viewport)
    {
        if (Watched.exchange(Viewport) == Viewport) return false;
        Samples = -1;
        return true;
    }
    virtual void SetupViewFamily(FSceneViewFamily&) override {}
    virtual void SetupView(FSceneViewFamily&, FSceneView&) override {}
    virtual void PostRenderView_RenderThread(FRDGBuilder&, FSceneView& View) override
    {
#if RHI_RAYTRACING // the path tracer and its sample count exist only with ray tracing
        if (!View.Family->RenderTarget || View.Family->RenderTarget != Watched) return;
        if (!View.Family->EngineShowFlags.As<FLightingShowFlags>().PathTracing || !View.State) return;
        // The console variable when it is set (not in an offline render), else the view's post-process setting; at least 1.
        static const IConsoleVariable* PerPixel = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PathTracing.SamplesPerPixel"));
        const int32 Set = PerPixel && !View.bIsOfflineRender ? PerPixel->GetInt() : -1;
        Target = FMath::Max(Set > -1 ? Set : int32(View.FinalPostProcessSettings.PathTracingSamplesPerPixel), 1);
        Samples = UE::PathTracingSamples::GetAccumulated(View);
        ++Frames;
#endif
    }
    virtual void BeginRenderViewFamily(FSceneViewFamily&) override {}
    std::atomic<int64> Target{1};
    std::atomic<int64> Samples{-1}; // written after Target
    std::atomic<int64> Frames{0};   // path-traced views read so far (written last)

private:
    std::atomic<const FRenderTarget*> Watched{nullptr}; // compared, never read through
};
