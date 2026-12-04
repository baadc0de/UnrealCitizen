// Look switches shared by the console commands (SCLook.cpp) and the viewer's startup defaults.
#pragma once
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

class AActor;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UWorld;

namespace SCLook
{
// FFT (convolution) bloom on every unbound post-process volume with a generated kernel: a sharp peak plus <Points>
// diffraction streaks of <Length> (fraction of the kernel radius); Points 0 restores the standard bloom.
void SetBloomStar(UWorld* World, int32 Points, float Length, float Intensity);
/** Ray-traced geometry segments of the world: one per section of every primitive in the ray-tracing scene (instanced
 *  components count once). On Vulkan the RHI keeps no persistent shader binding table, so any ray-generation pass
 *  rebuilds one record per segment every frame (render and RHI thread time grow with this count). */
int64 RayTracingSegments(UWorld* World, int32* OutPrimitives = nullptr);
/** The ray-tracing segments up to which Lumen's short-range AO is traced (LOOK-7: about 2-3 ms of CPU; a performance
 *  budget, not game data, and not a visual threshold). A constant, not a saved setting: USCViewerSettings once saved it,
 *  and a saved line is ignored (holistic review REND-1). */
inline constexpr int32 TracedShortRangeAOMaxSegments = 20000;
/** Whether Lumen's short-range AO is traced: the console's choice (sc.Look.ShortRangeAO, Override 0 / 1), else (-1) by
 *  the budget above. Pure. */
SCBRIDGE_API bool TracesShortRangeAO(int64 Segments, int32 Override);
/** Lumen short-range AO traced with hardware ray tracing (the LOOK-1 look) while the scene's ray-tracing segments stay
 *  within TracedShortRangeAOMaxSegments, else screen space: the traced pass is a ray-generation pass, so it costs the
 *  per-frame binding table above. In screen space, and without hardware ray tracing, the game SSDO
 *  (USCViewerSettings::bStarEngineSSDO) replaces Lumen's short-range AO term by term and Lumen computes none; where the AO
 *  is traced the engine keeps UE's path and the SSDO applies only its direct term (WP-E1 E1-7). The ray-traced look is
 *  held as adjudicated: making the SSDO the owner at every scene size changed the small-scene look (PR #117 round 1).
 *  Called after every load. */
void UpdateShortRangeAO(UWorld* World);
/** The frame cap of an interactive run in fps, 0 = none (holistic review REND-6): the console's (sc.Look.FrameCap, -1 =
 *  unset), else the engine's own limit when the user set one (UGameUserSettings::FrameRateLimit > 0), else the viewer's
 *  (USCViewerSettings::FrameRateLimit). Pure. */
SCBRIDGE_API float FrameCap(int32 ConsoleCap, float EngineLimit, int32 ViewerLimit);
/** What the run is, read live every tick: any of these exempts it from the cap. A player's run has none. */
struct FFrameCapRun
{
    bool bEditor = false;        // the editor (PIE runs at the editor's rate)
    bool bCommandlet = false;
    bool bNullRHI = false;
    bool bUnattended = false;    // -unattended, or an automation test running now (GIsAutomationTesting)
    bool bBenchmark = false;
    bool bAgentMode = false;     // the RPC harness's off-screen runs
    bool bDumpingMovie = false;  // -DumpMovie
    bool bFixedTimeStep = false; // an offline render (RPC /render), -benchmark, -UseFixedTimeStep
    bool bHeld = false;          // HoldFrameCap: a scripted route (-SCScript, -SCPlayerDemo) loaded and not finished, RPC /record recording
    bool Exempt() const
    {
        return bEditor || bCommandlet || bNullRHI || bUnattended || bBenchmark || bAgentMode || bDumpingMovie || bFixedTimeStep || bHeld;
    }
    SCBRIDGE_API static FFrameCapRun Live();
};
/** A capture or route that counts frames holds the cap off while it runs (by holder; idempotent). */
SCBRIDGE_API void HoldFrameCap(const void* Holder, bool bHold);
/** HoldFrameCap for an object's lifetime: Set(true) while it captures, released by Set(false) or when it is destroyed. */
class FFrameCapHold
{
public:
    FFrameCapHold() = default;
    FFrameCapHold(const FFrameCapHold&) = delete;
    FFrameCapHold& operator=(const FFrameCapHold&) = delete;
    ~FFrameCapHold() { Set(false); }
    void Set(bool bHold) { HoldFrameCap(this, bHold); }
};
/** The cap's memory between ticks: whether `t.MaxFPS` holds a value the viewer wrote. */
struct FFrameCapState
{
    bool bOwned = false;
    float Owned = 0.f;
};
/** One tick of the cap, pure: what to write to `t.MaxFPS` at game-setting priority, if anything.
 *  - An explicit value (any priority above a game setting: console, command line, device profile) is theirs: never
 *    written over.
 *  - An exempt run: the viewer's own cap, if it is still there, is released to the engine's limit.
 *  - Else the cap (Desired) is written when the value differs: the engine writes its own unset limit over it whenever it
 *    applies the user settings. */
SCBRIDGE_API TOptional<float> StepFrameCap(FFrameCapState& State, bool bExempt, float Current, bool bExplicit, float Desired, float EngineLimit);
/** Whether the engine's write of its user-settings limit (UGameUserSettings::ApplyNonResolutionSettings ->
 *  UEngine::SetMaxFPS, which writes at the priority `t.MaxFPS` already has) is refused, pure: when the variable holds an
 *  explicit value (CurrentBy above a game setting) and the write is the settings' limit (SettingsLimit, clamped at 0).
 *  Other engine writes (a sequence locking its frame rate) pass. USCGameEngine::SetMaxFPS applies it, so an explicit
 *  value survives the engine's start (UGameEngine::Init applies the saved settings before the first tick) and an apply
 *  in the same frame as the set (PR #117 round 2). */
SCBRIDGE_API bool KeepsExplicitFrameRate(EConsoleVariableFlags CurrentBy, float Incoming, float SettingsLimit);
/** The live cap: its state, and the step above on the real `t.MaxFPS`. FollowQualityChanges runs FollowFrameCap every tick. */
SCBRIDGE_API FFrameCapState& FrameCapState();
SCBRIDGE_API void FollowFrameCap(const FFrameCapRun& Run);
/** -SCMaxQuality (the standalone Win64 showcase, viewer/scripts/package_showcase.ps1): Lumen global illumination and
 *  reflections at Cinematic (BaseScalability @Cine: 8x screen probes, larger trace budgets, front-layer translucency
 *  reflections) and hardware ray tracing with hit lighting for GI and reflections and area shadows at hits. Applied
 *  once the game's own settings are (the subsystem's first tick with a world); logs the effective values. The levels are
 *  for this run only (not saved to GameUserSettings.ini). Without hardware ray tracing it changes nothing (see below). */
void ApplyMaxQuality();
/** Without hardware ray tracing, global illumination and reflection quality are held at Epic (3) at most for this run:
 *  started at Cinematic (4) without ray tracing, the GPU hangs in DeferredLightPixelMain on the first frame (D3D12 device
 *  hung, 2026-11-26). The levels the game saves stay the user's (temporary scalability levels). Called when the viewer
 *  starts, before the first frame. */
void CapQualityWithoutRayTracing();
/** Keeps the run's levels (the cap above, or -SCMaxQuality) over the user's when those change during the run (console
 *  `scalability`, UGameUserSettings::ApplySettings, the editor's menu), which the engine otherwise saves without applying
 *  while the run's levels are active; and keeps the player's frame cap (FrameCap), which the engine resets with its own
 *  unset limit whenever it applies the user settings. Called every tick. */
void FollowQualityChanges();
/** Back to the user's levels: the viewer's game instance ends (in the editor, PIE). */
void EndRunQuality();
/** Without hardware ray tracing ("Basic lighting": a GPU without DirectX Raytracing, or -noraytracing; MegaLights and
 *  ray-traced Lumen are off by themselves): the most the remaining pipeline gives a mid-range GPU (filtered virtual shadow
 *  maps for up to 32 lights per pixel, dynamic resolution held at 60 fps). Only the authored casters cast shadows there
 *  (FSCLights::EveryLightCasts, applied per vehicle at every load). Applied once at startup, every run. */
void ApplyBasicLighting();
/** Which of the owner's refraction profiles a glass instance takes (viewer/verification/WP-U3b.md §14.10), from data only:
 *  Canopy = glass authored not to reflect (game F0, SpecularColor.r, below 1e-6: the reflectance floor's own test);
 *  Kit = glass on the first-person player kit actor (USCPlayerBodyComponent::GetKit(): weapon optics, visor);
 *  Default = every other glass. */
enum class EGlassProfile : uint8 { Canopy, Kit, Default };
/** The owner's tuned refraction look per profile (in person, C2 demo, 2026-11-19): the values SetGlassRefraction puts on each
 *  glass instance it switches on. IOR and thickness keep the master defaults. The dispersion is the colour fringing, rendered by
 *  the fork's per-channel distortion pass (WP-E1 E1-8, r.Refraction.Dispersion). */
struct FGlassRefractionProfile
{
    float Strength;   // GlassRefractionStrength
    float Dispersion; // GlassDispersion
};
inline constexpr FGlassRefractionProfile GlassProfileCanopy{1.f, 0.25f};
inline constexpr FGlassRefractionProfile GlassProfileKit{0.125f, 0.25f}; // owner, in person (live): 5 / 1 broke the optic; settled 0.125 / 0.25
inline constexpr FGlassRefractionProfile GlassProfileDefault{5.f, 0.5f};
const FGlassRefractionProfile& GlassRefractionProfile(EGlassProfile Profile);
/** The profile of a glass instance: Kit when it is on a player kit, else Canopy when its F0 (SpecularColor.r, through its
 *  parents: a cooked constant's value) is zero, else Default. Pure. */
SCBRIDGE_API EGlassProfile SelectGlassProfile(const UMaterialInterface* Glass, bool bOnPlayerKit);
/** Puts the profile's values on a glass instance. */
void ApplyGlassProfile(UMaterialInstanceDynamic* MID, EGlassProfile Profile);
/** The player kit actors of the world's first-person bodies (USCPlayerBodyComponent::GetKit()). */
SCBRIDGE_API TArray<const AActor*> PlayerKits(UWorld* World);
/** Glass instances SetGlassRefraction gave each profile (only while switching the look on). */
struct FGlassProfileCounts { int32 Canopy = 0, Kit = 0, Default = 0; };
/** The glass refraction look (USCViewerSettings::bGlassRefraction, M_SC_Glass GlassRefractionLook; viewer/verification/WP-U3b.md
 *  §14.10): always on in the viewer's look; off only for a session through sc.Look.GlassRefraction 0 (diagnostics). Sets the
 *  setting and the parameter on every M_SC_Glass instance of the world's vehicles and environments (instances built later take
 *  it from the setting). Switching on also puts each instance's profile on it (SelectGlassProfile, the kits from PlayerKits).
 *  A constant glass instance (a cooked ship or hangar) gets a dynamic instance over it (one per actor and constant, shared by its
 *  slots), on so it takes its profile, off so the diagnostic reaches it too. Logs
 *  `LOOK glass_refraction on=… instances=… converted=… canopy=… kit=… default=…` and one `LOOK glass_refraction_actor` line per
 *  vehicle with glass; returns the instances set. */
SCBRIDGE_API int32 SetGlassRefraction(UWorld* World, bool bOn);
/** SetGlassRefraction with the player kit actors given (tests); OutCounts receives the profile counts. */
SCBRIDGE_API int32 SetGlassRefraction(UWorld* World, bool bOn, TConstArrayView<const AActor*> Kits, FGlassProfileCounts* OutCounts = nullptr);
/** After a load: SetGlassRefraction(World, the setting): the loaded vehicle's glass takes its profile (on, the default) or the
 *  diagnostic off, a cooked ship's or hangar's constant glass a dynamic instance over it either way. */
SCBRIDGE_API void RefreshGlassRefraction(UWorld* World);
}
