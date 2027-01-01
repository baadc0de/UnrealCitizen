// FSCSkyShelter: top-down orthographic sky-openness height capture driven by FSCSky on behalf of active weather
// (WP-Y6 PR 1, docs/work-packages/WP-Y6-rain-and-snow.md sections 1 and 7).
// Works along an arbitrary unit Up vector so flat Outdoors (+Z) and round planets share one contract.
#pragma once
#include "CoreMinimal.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class ASCVehicle;
class UMaterialInterface;
class UMaterialParameterCollection;
class UPostProcessComponent;
class USceneCaptureComponent;
class USceneCaptureComponent2D;
class UStaticMeshComponent;
class UTextureRenderTarget2D;
class UWorld;
struct FSCSkyState;

/** Orthonormal tangent frame around an arbitrary Up vector and its snapped orthographic capture window. */
struct SCBRIDGE_API FSCSkyShelterBasis
{
    static constexpr double OriginGridCm = 65536.0; // exact 2^16 cm float32 grid step for far-origin LWC split

    FVector Up = FVector::UpVector;
    FVector Right = FVector::XAxisVector;
    FVector Forward = FVector::YAxisVector;
    FVector Origin = FVector::ZeroVector;
    float WidthCm = 8000.f;
    float TopOffsetCm = 50000.f;
    float SpanCm = 100000.f;
    float BiasCm = 8.f;

    /** Builds a deterministic right-handed orthonormal frame from Up; (0,0,1) yields Right=+X, Forward=+Y. */
    static FSCSkyShelterBasis Make(const FVector& InUp, const FVector& SnappedOrigin, float InWidthCm, float InTopOffsetCm,
                                   float InSpanCm, float InBiasCm);
    /** Snaps Position to LateralStepCm along Right/Forward and VerticalStepCm along Up. */
    static FVector Snap(const FVector& Position, const FVector& Right, const FVector& Forward, const FVector& Up,
                        double LateralStepCm, double VerticalStepCm);
    /** Splits Origin into an exact float32 coarse grid multiple (OriginGridCm) and remainder for precision at 10,000 km. */
    static void SplitOrigin(const FVector& InOrigin, FVector3f& OutHi, FVector3f& OutLo);
    /** Capture camera world location (Origin + Up * TopOffsetCm) and orientation (looking along -Up, +U=+Right, +V=+Forward). */
    FVector CameraLocation() const { return Origin + Up * double(TopOffsetCm); }
    FRotator CameraRotation() const;
    /** Projects WorldPoint into capture UV [0,1]^2 and height along Up relative to Origin. Returns false outside [0,1]^2. */
    bool Project(const FVector& WorldPoint, FVector2D& OutUV, double& OutHeightCm) const;
};

/** Weather inputs owned by FSCSkyState so Outdoors and planet weather nodes ask FSCSky for shelter in one way. */
struct SCBRIDGE_API FSCSkyWeatherState
{
    /** True while active weather needs sky-openness shelter (rain, wetness, snow); false in dry weathers and hangars. */
    bool bNeedsShelter = false;
    /** Low quality disables the depth capture (only ground gets wet; ships stay dry). */
    bool bLow = false;
    float Wetness = 0.f;
    /** Continuous 0..1 drying-curve mix (0 = wetting/rain regime, 1 = dry-weather drying regime; avoids curve pops). */
    float Drying = 0.f;
    float RainIntensity = 0.f;
    float SnowAmount = 0.f;
    float SnowIntensity = 0.f;
    float WeatherTime = 0.f;
    FVector WindCmS = FVector::ZeroVector;
    /** Scene-linear sky ambient radiance (cd/m2) driven by FSCSky so falling drops match sky light (0 at night). */
    FLinearColor SkyAmbient = FLinearColor(0.f, 0.f, 0.f, 0.f);
};

/**
 * Owns the snapped top-down shelter capture, exterior/canopy M_SC_Glass capture-only depth proxies, MPC_SCWeather
 * push and debug view. Intentional limit: one local view owns the single RT_SC_SkyShelter / MPC_SCWeather window.
 */
class SCBRIDGE_API FSCSkyShelter
{
public:
    static constexpr const TCHAR* MpcPath = TEXT("/SCBridge/Materials/MPC_SCWeather.MPC_SCWeather");
    static constexpr const TCHAR* RenderTargetPath = TEXT("/SCBridge/Materials/RT_SC_SkyShelter.RT_SC_SkyShelter");
    static constexpr const TCHAR* DebugMaterialPath = TEXT("/SCBridge/Materials/M_SC_ShelterDebug.M_SC_ShelterDebug");

    static constexpr int32 Resolution = 512;
    static constexpr float DefaultWidthCm = 8000.f;          // 80 m window (15.625 cm / texel)
    static constexpr double TexelCm = double(DefaultWidthCm) / double(Resolution); // 15.625 cm
    static constexpr int32 SnapTexels = 16;                  // whole texels so edges never shimmer across snaps
    static constexpr double SnapStepCm = TexelCm * double(SnapTexels); // 250 cm = 2.5 m
    static constexpr double VerticalSnapCm = 1000.0;         // 10 m vertical snap step
    static constexpr float DefaultTopOffsetCm = 50000.f;     // 500 m above snapped camera along Up (linear 32-bit depth)
    static constexpr float DefaultSpanCm = 100000.f;         // 1,000 m total depth span ([-500 m, +500 m])
    static constexpr float DefaultBiasCm = 8.f;              // flat-surface base margin (sloped roofs add slope bias in shader)
    static constexpr float MinCanopyRadiusCm = 20.f;         // skip tiny indicator lenses when proxying M_SC_Glass
    /** Rate limit between any two captures (including right after a 2 s periodic refresh) while in-window geometry moves. */
    static constexpr double MinRecaptureIntervalSec = 0.25;
    static constexpr double MaxRefreshIntervalSec = 2.0;     // periodic refresh while wet for non-vehicle movers
    static constexpr float MirrorPuddleRoughness = 0.015f;   // full glossy puddles at Epic/Cinematic reflection quality
    static constexpr float DegradedPuddleRoughness = 0.42f;  // above Lumen's 0.40 reflection trace cutoff below top quality

    ~FSCSkyShelter() { Remove(); }

    /** Kind of scene capture requested by the most recent UpdateView call. */
    enum class ECaptureRequest : uint8 { None, Deferred, Immediate };

    /** Called by FSCSky::Apply on behalf of the active weather. Zeroes MPC_SCWeather and removes capture when inactive. */
    void Apply(UWorld& World, const FSCSkyState& State);
    /** Updates live weather amounts (wetness, rain, time) without re-applying clouds/sun/rays. */
    void UpdateWeather(UWorld& World, const FSCSkyWeatherState& Weather);
    /** Called every view tick while a sky is installed; NowSec < 0 reads World.GetTimeSeconds().
     *  bImmediateCapture is for offline /render frames so RT_SC_SkyShelter matches the new origin before frame captures run. */
    void UpdateView(const FVector& ViewPosition, double NowSec = -1.0, bool bImmediateCapture = false);
    /** Destroys capture actor, exterior glass proxies and debug overlay, and zeroes MPC_SCWeather. */
    void Remove();

    /** Forces the next UpdateView to refresh the shelter picture. */
    void MarkDirty() { bForceRecapture = true; }
    /** Toggles the debug overlay (sc.Weather.ShelterView). */
    void RefreshDebugView();

    bool IsActive() const { return bCaptureActive; }
    float GetEffectiveWetness() const;
    const FSCSkyShelterBasis& GetBasis() const { return Basis; }
    const FTransform* GetCapturedShipPose(const ASCVehicle* Ship) const;
    USceneCaptureComponent2D* GetCapture() const { return Capture.Get(); }
    UTextureRenderTarget2D* GetRenderTarget() const { return RenderTarget.Get(); }
    UPostProcessComponent* GetDebugPostProcess() const { return DebugOverlay.Get(); }
    int32 GetCaptureCount() const { return CaptureCount; }
    ECaptureRequest GetLastCaptureRequest() const { return LastCaptureRequest; }
    int32 GetGlassProxyCount() const { return GlassProxies.Num(); }

    /** Puddle roughness floor for the given sg.ReflectionQuality (0..4) and weather low flag; degrades below Epic (@3). */
    static float ComputePuddleRoughnessFloor(int32 ReflectionQuality, bool bLow);
    /** Session wetness override (sc.Weather.Wetness); unset restores normal weather wetting/drying. */
    static void SetWetnessOverride(TOptional<float> Value);
    static TOptional<float> GetWetnessOverride();
    /** Re-evaluates capture activation on all live shelters (e.g. when sc.Weather.Rain overrides rain in dry weather). */
    static void RefreshAll();
    /** Effective wetness reported by sc.Weather.Wetness (0 when no sky is active, e.g. in hangars or empty studio). */
    static float GetReportedWetness();
    /** Evaluates porous-ground wetting/drying curves (matching MF_SC_WeatherSurface) for continuity tests. */
    static void EvaluateGroundCurves(float Wetness, float Drying, float DryRoughness, float& OutGroundBlend,
                                     float& OutPuddleFill, float& OutRoughness);
    /** Evaluates steep-side runoff noise (matching MF_SC_WeatherSurface) for 65,536 cm origin-grid invariance tests. */
    static float EvaluateRunoffNoise(const FVector3f& TilePos, const FVector3f& Right, const FVector3f& Forward,
                                     const FVector3f& Up, float WeatherTime);
    /** Evaluates the surface weather eligibility and shelter-height gate (matching MF_SC_WeatherSurface). */
    static float EvaluateSurfaceOpenness(float Exterior, float Ship, bool bShelterActive, bool bInMap,
                                         float HeightBelowRoofCm, float UpDot, float BiasCm = DefaultBiasCm);
    static FVector CanopyRunDirection(const FVector& Up, const FVector& AirCmS);
    /** Resets all MPC_SCWeather scalars and vectors to zero for World. */
    static void ZeroParameters(UWorld* World);
    /** Hides all live shelter canopy proxies from another scene capture so they never appear outside RT_SC_SkyShelter. */
    static void ExcludeProxies(USceneCaptureComponent* OtherCapture);

private:
    bool ShouldCapture() const;
    void EnsureCaptureActor(UWorld& World);
    void DestroyCaptureActor();
    void SyncGlassProxies(UWorld& World);
    void DestroyGlassProxies();
    void UpdateCanopyAir();
    bool UpdateCanopyCapture(const FSCSkyShelterBasis& Window);
    uint64 ComputeVehicleFingerprint(UWorld& World, const FSCSkyShelterBasis& Window) const;
    void TriggerCapture(UWorld& World, const FVector& SnappedOrigin, const FVector& Up, double NowSec, bool bImmediateCapture);
    void PushParameters(UWorld& World, bool bActive);
    void ClearParameters(UWorld& World);
    void ApplyDebugOverlay(UWorld& World, bool bShow);

    TWeakObjectPtr<UWorld> Installed;
    TWeakObjectPtr<AActor> CaptureActor;
    TWeakObjectPtr<USceneCaptureComponent2D> Capture;
    TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget;
    TWeakObjectPtr<USceneCaptureComponent2D> CanopyCapture;
    TWeakObjectPtr<UPostProcessComponent> DebugOverlay;
    TMap<TWeakObjectPtr<UStaticMeshComponent>, TWeakObjectPtr<UStaticMeshComponent>> GlassProxies;
    struct FShipMotion
    {
        FVector Position = FVector::ZeroVector;
        FVector Air = FVector::ZeroVector;
        float Time = -1.f;
    };
    TMap<TWeakObjectPtr<AActor>, FShipMotion> CanopyMotion;

    FSCSkyWeatherState WeatherState;
    FVector WantedUp = FVector::UpVector;
    FVector LastViewPosition = FVector::ZeroVector;
    FSCSkyShelterBasis Basis;
    TMap<TWeakObjectPtr<const ASCVehicle>, FTransform> CapturedShipPoses;
    uint64 LastVehicleHash = 0;
    double LastCaptureTimeSec = -1e9;
    int32 CaptureCount = 0;
    ECaptureRequest LastCaptureRequest = ECaptureRequest::None;
    bool bSkyOn = false;
    bool bHasView = false;
    bool bCaptureActive = false;
    bool bForceRecapture = false;
    bool bHasCapturedOnce = false;
    bool bDeferredPending = false;
    bool bParametersPushed = false;
    float CanopyRainCover = 0.f;
    bool bCanopyCaptureActive = false;
    FDelegateHandle DebugToggleHandle;
};
