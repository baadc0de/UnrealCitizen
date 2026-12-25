// Command-line and console automation of the viewer subsystem (verification runs, screenshots, manual testing).
// -SCLoad=A,B,...  load entities in order once the archive is open; -SCHold=<s> waits between loads;
// -SCCamera=orbit|fly|first applies after the first load; -SCFlyView=dx,dy,dz,pitch,yaw then places the camera
// (cm from the loaded bounds centre, degrees); -SCDefaults resets options to the core defaults first;
// -SCLod=<n> / -SCMip=<n> override them; -SCQuitAfterLoad exits (status 0 only if every load succeeded).
// -SCScript=<file> runs "<delay seconds> <console command>" lines once a vehicle is loaded (see viewer/README.md).
// Console: sc.Load <entity>, sc.Unload, sc.Cancel, sc.Camera <orbit|fly|first>, sc.FP.* (first person),
// sc.Player.* (player body, WP-P2), sc.Lift.* (lifts, WP-P5). -SCPlayerWeapon=<n|none> / -SCPlayerView=fp|tp[,yaw[,distance]] apply once the
// body is attached; -SCPlayerDemo[=<entity>] runs viewer/scripts/routes/player-demo.txt (loading <entity> if given).
#pragma once
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "UObject/WeakObjectPtr.h"

class USCViewerSubsystem;
class UWorld;
class FSCPathTracerProbe;

/** Resolves, at each invocation of an sc.* command, the viewer it is for: the game instance of the world the console ran
 *  it in, else the game viewport's world, else the newest live viewer. */
struct FSCAutomationTarget
{
    USCViewerSubsystem* Get() const;
    bool IsValid() const { return Get() != nullptr; }
    USCViewerSubsystem* operator->() const { return Get(); }
};

/** The process-wide sc.* command set and the automation instances using it. */
namespace SCViewerAutomationCommands
{
/** Count a user; true when the commands were already registered by an earlier one. */
SCBRIDGE_API bool Acquire(USCViewerSubsystem& Owner);
/** The last user unregisters them. */
SCBRIDGE_API void Release(USCViewerSubsystem* Owner);
SCBRIDGE_API int32 Users();
/** The viewer a command run in World acts on. */
SCBRIDGE_API USCViewerSubsystem* Resolve(UWorld* World);
} // namespace SCViewerAutomationCommands

class FSCViewerAutomation
{
public:
    explicit FSCViewerAutomation(USCViewerSubsystem& InOwner);
    ~FSCViewerAutomation();
    /** Register a command in the process-wide set; it runs with the invoking world set for FSCAutomationTarget. */
    static void AddCommand(const TCHAR* Name, const TCHAR* Help, TFunction<void(const TArray<FString>&)> Body);
    void Tick();
    /** A -SCScript route that has not started is ended (its ship is not coming: the -SCLoad queue, or the scene's owner,
     *  ended without one). */
    void CancelUnstartedScript();

private:
    struct FStep
    {
        double Delay = 0;
        FString Command;
    };
    void RegisterFirstPersonCommands();
    void RegisterPlayerCommands();
    void RegisterLiftCommands(); // sc.Lift.* (WP-P5), SCLiftCommands.cpp
    void ApplyPlayerOptions(USCViewerSubsystem& S);
    void TickScript(USCViewerSubsystem& S);
    void EndScript();
    void RunStep(USCViewerSubsystem& S, const FStep& Step);
    void LogFrameSamples();
    TWeakObjectPtr<USCViewerSubsystem> Owner;
    TArray<FString> Queue;
    FString Camera, FlyView;
    bool bQuit = false, bQueued = false, bAllSucceeded = true, bCameraApplied = false, bWaiting = false;
    double Hold = 0, NextAt = 0;
    bool bCommandUser = false; // counted in SCViewerAutomationCommands
    // -SCScript runner
    TArray<FStep> Script; // empty: no route, or it has ended
    int32 StepIndex = INDEX_NONE; // the next step (INDEX_NONE: not started; Script.Num(): the last one still waits)
    double StepAt = 0, SampleUntil = 0;
    FString SampleTag;
    double WaitKitUntil = 0; // "waitkit" pseudo-command: hold the route until the player body is attached
    // "waitpt" pseudo-command: hold the route until the path tracer has accumulated r.PathTracing.SamplesPerPixel (unset: the view's setting)
    double WaitPtUntil = 0, WaitPtStart = 0;
    int64 PtFramesBefore = 0; // path-traced frames of the viewport read when waitpt began, or started over
    TSharedPtr<FSCPathTracerProbe, ESPMode::ThreadSafe> PtProbe;
    TSharedPtr<class FSCPipelinesFirst> PipelinesFirst; // held by a route with a waitpt, from its loading to its end
    FString PlayerWeapon, PlayerView; // command-line player options, applied once
    bool bPlayerOptionsApplied = false;
    TArray<float> FrameMs, GameMs, RenderMs, RhiMs, GpuMs;
};
