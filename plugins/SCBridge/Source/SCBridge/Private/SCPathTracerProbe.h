// Behind the route command `waitpt` (SCViewerAutomation.cpp): the probe reads the path tracer's accumulated sample count from the
// view state of one viewport's first view, and the count it stops at (rendering thread, once the frame is drawn).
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
    /** From now on only frames drawn to Viewport count: an editor viewport or a second play session can be path traced beside it.
     *  True when that is another one than before; its count is then unknown until its next view. */
    bool Watch(const FRenderTarget* Viewport)
    {
        if (Watched.exchange(Viewport) == Viewport) return false;
        Samples = -1;
        return true;
    }
    virtual void SetupViewFamily(FSceneViewFamily&) override {}
    virtual void SetupView(FSceneViewFamily&, FSceneView&) override {}
    virtual void PostRenderViewFamily_RenderThread(FRDGBuilder&, FSceneViewFamily& Family) override
    {
#if RHI_RAYTRACING // the path tracer and its sample count exist only with ray tracing
        if (!Family.RenderTarget || Family.RenderTarget != Watched || Family.Views.IsEmpty()) return;
        // The first view is the first local player's, whom a route drives. Another player's in the same viewport is no frame of its own
        // and its count says nothing of this one's.
        const FSceneView& View = *Family.Views[0];
        if (!Family.EngineShowFlags.As<FLightingShowFlags>().PathTracing || !View.State) return;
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
    std::atomic<int64> Frames{0};   // path-traced frames read so far (written last)

private:
    std::atomic<const FRenderTarget*> Watched{nullptr}; // compared, never read through
};

/** Ray tracing pipelines are created before the frame that needs them, as long as somebody holds this. The engine creates them beside
 *  the frames by default (no stall) and draws the materials it lacks meanwhile black, and the path tracer counts those samples like others.
 *  Except when somebody has set the variable at the console (by -ExecCmds, a route's step or an RPC too): the engine puts that value
 *  above every program's (IsInForce). */
class FSCPipelinesFirst
{
public:
    static TSharedRef<FSCPipelinesFirst> Hold()
    {
        static TWeakPtr<FSCPipelinesFirst> Held; // one for all: the setting is the process's
        TSharedPtr<FSCPipelinesFirst> Now = Held.Pin();
        if (!Now) Held = Now = MakeShared<FSCPipelinesFirst>();
        return Now.ToSharedRef();
    }
    static constexpr const TCHAR* Setting = TEXT("r.RayTracing.NonBlockingPipelineCreation");
    explicit FSCPipelinesFirst(const TCHAR* InName = Setting) : Name(InName) // (another name: its test's own variable)
    {
        // The priority that keeps one value for each tag: SetByCode has a single slot, where this value would replace somebody else's.
        if (IConsoleVariable* Beside = Find(Name)) Beside->Set(0, ECVF_SetByTemp, Tag());
    }
    ~FSCPipelinesFirst()
    {
        if (IConsoleVariable* Beside = Find(Name)) Beside->Unset(ECVF_SetByTemp, Tag()); // what the ini, the command line or other code says is back
    }
    UE_NONCOPYABLE(FSCPipelinesFirst)
    static bool IsInForce(const TCHAR* Name = Setting)
    {
        const IConsoleVariable* Beside = Find(Name);
        return !Beside || Beside->GetInt() == 0;
    }

private:
    static IConsoleVariable* Find(const TCHAR* Name) { return IConsoleManager::Get().FindConsoleVariable(Name); }
    static FName Tag() { return TEXT("SCPipelinesFirst"); }
    const TCHAR* Name;
};
