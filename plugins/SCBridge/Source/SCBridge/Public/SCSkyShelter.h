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
class USceneCaptureComponent2D;
class UStaticMeshComponent;
class UTextureRenderTarget2D;
class UWorld;
struct FSCSkyState;

/** Orthonormal tangent frame around an arbitrary Up vector and its snapped orthographic capture window. */
struct SCBRIDGE_API FSCSkyShelterBasis
{
    FVector Up = FVector::UpVector;
    FVector Right = FVector::XAxisVector;
    FVector Forward = FVector::YAxisVector;
    FVector Origin = FVector::ZeroVector;
    float WidthCm = 8000.f;
    float TopOffsetCm = 6000.f;
    float SpanCm = 12000.f;
    float BiasCm = 28.f;

    /** Builds a deterministic right-handed orthonormal frame from Up; (0,0,1) yields Right=+X, Forward=+Y. */
    static FSCSkyShelterBasis Make(const FVector& InUp, const FVector& SnappedOrigin, float InWidthCm, float InTopOffsetCm,
                                   float InSpanCm, float InBiasCm);
    /** Snaps Position to LateralStepCm along Right/Forward and VerticalStepCm along Up. */
    static FVector Snap(const FVector& Position, const FVector& Right, const FVector& Forward, const FVector& Up,
                        double LateralStepCm, double VerticalStepCm);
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
    /** Low quality disables the depth capture and falls back to room volumes and DirtExterior. */
    bool bLow = false;
    float Wetness = 0.f;
    float RainIntensity = 0.f;
    float SnowAmount = 0.f;
    float SnowIntensity = 0.f;
    float WeatherTime = 0.f;
    FVector WindCmS = FVector::ZeroVector;
};

/** Owns the snapped top-down shelter capture, exterior M_SC_Glass capture-only depth proxies, MPC_SCWeather push and debug view. */
class SCBRIDGE_API FSCSkyShelter
{
public:
    static constexpr const TCHAR* MpcPath = TEXT("/SCBridge/Materials/MPC_SCWeather.MPC_SCWeather");
    static constexpr const TCHAR* RenderTargetPath = TEXT("/SCBridge/Materials/RT_SC_SkyShelter.RT_SC_SkyShelter");
    static constexpr const TCHAR* DebugMaterialPath = TEXT("/SCBridge/Materials/M_SC_ShelterDebug.M_SC_ShelterDebug");

    static constexpr int32 Resolution = 512;
    static constexpr float DefaultWidthCm = 8000.f;        // 80 m window (15.6 cm / texel)
    static constexpr float DefaultTopOffsetCm = 6000.f;    // 60 m above snapped camera along Up
    static constexpr float DefaultSpanCm = 12000.f;        // 120 m total vertical depth span
    static constexpr float DefaultBiasCm = 28.f;           // self-shadow / texel step margin
    static constexpr double SnapStepCm = 200.0;            // 2 m lateral snap step
    static constexpr double VerticalSnapCm = 1000.0;       // 10 m vertical snap step
    static constexpr float MinCanopyRadiusCm = 20.f;       // skip tiny indicator lenses when proxying M_SC_Glass

    ~FSCSkyShelter() { Remove(); }

    /** Called by FSCSky::Apply on behalf of the active weather. Zeroes MPC_SCWeather and removes capture when inactive. */
    void Apply(UWorld& World, const FSCSkyState& State);
    /** Called every view tick while a sky is installed: recaptures only on snap-cell, Up, or vehicle/door/ramp motion. */
    void UpdateView(const FVector& ViewPosition);
    /** Destroys capture actor, exterior glass proxies and debug overlay, and zeroes MPC_SCWeather. */
    void Remove();

    /** Forces the next UpdateView (or immediate recapture if active) to refresh the shelter picture. */
    void MarkDirty() { bForceRecapture = true; }
    /** Toggles the debug overlay (sc.Weather.ShelterView). */
    void RefreshDebugView();

    /** CPU query using the active capture window along Up (or FSCRoomVolume fallback when inactive / outside window). */
    bool IsOpenToSky(const FVector& WorldPoint) const;
    bool IsActive() const { return bCaptureActive; }
    const FSCSkyShelterBasis& GetBasis() const { return Basis; }
    USceneCaptureComponent2D* GetCapture() const { return Capture.Get(); }
    UTextureRenderTarget2D* GetRenderTarget() const { return RenderTarget.Get(); }
    UPostProcessComponent* GetDebugPostProcess() const { return DebugOverlay.Get(); }
    int32 GetCaptureCount() const { return CaptureCount; }
    int32 GetGlassProxyCount() const { return GlassProxies.Num(); }

    /** Resets all MPC_SCWeather scalars and vectors to zero for World. */
    static void ZeroParameters(UWorld* World);

private:
    bool ShouldCapture() const;
    void EnsureCaptureActor(UWorld& World);
    void DestroyCaptureActor();
    void SyncGlassProxies(UWorld& World);
    void DestroyGlassProxies();
    uint64 ComputeVehicleFingerprint(UWorld& World) const;
    void TriggerCapture(UWorld& World, const FVector& SnappedOrigin, const FVector& Up);
    void PushParameters(UWorld& World, bool bActive) const;
    void ApplyDebugOverlay(UWorld& World, bool bShow);

    TWeakObjectPtr<UWorld> Installed;
    TWeakObjectPtr<AActor> CaptureActor;
    TWeakObjectPtr<USceneCaptureComponent2D> Capture;
    TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget;
    TWeakObjectPtr<UPostProcessComponent> DebugOverlay;
    TMap<TWeakObjectPtr<UStaticMeshComponent>, TWeakObjectPtr<UStaticMeshComponent>> GlassProxies;

    FSCSkyWeatherState WeatherState;
    FVector WantedUp = FVector::UpVector;
    FVector LastViewPosition = FVector::ZeroVector;
    FSCSkyShelterBasis Basis;
    uint64 LastVehicleHash = 0;
    int32 CaptureCount = 0;
    bool bSkyOn = false;
    bool bHasView = false;
    bool bCaptureActive = false;
    bool bForceRecapture = false;
    bool bHasCapturedOnce = false;
    FDelegateHandle DebugToggleHandle;
};
