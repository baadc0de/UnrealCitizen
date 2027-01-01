// FSCSkyPrecip: camera-wrapped near precipitation field (rain, snow, flight-speed streaks) and
// shelter-snapped surface splashes driven by FSCSky (WP-Y6 PR 3a).
// Pure Runtime: one static procedural quad mesh per layer (no Niagara, no per-drop CPU tick, no WITH_EDITOR).
#pragma once
#include "CoreMinimal.h"
#include "SCSkyShelter.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UStaticMeshComponent;
class UWorld;
struct FSCSkyState;

/** Shared precipitation field parameters for the same mesh, wrapping and shader. */
struct SCBRIDGE_API FSCSkyPrecipStyle
{
    float FallSpeedCmS = 900.f;
    float WindDriftScale = 1.0f;
    float FlutterAmpCm = 0.f;
    float FlutterFreqRadS = 0.f;
    float WidthCm = 0.65f;
    float LengthCm = 24.f;
    /** 0 = tapered rain streak, 1 = soft irregular flake. */
    float SpriteShape = 0.f;
    float Opacity = 0.55f;

    static FSCSkyPrecipStyle Rain() { return FSCSkyPrecipStyle{}; }
    static FSCSkyPrecipStyle Snow()
    {
        FSCSkyPrecipStyle S;
        S.FallSpeedCmS = 200.f;
        S.WindDriftScale = 1.6f;
        S.FlutterAmpCm = 26.f;
        S.FlutterFreqRadS = 2.2f;
        S.WidthCm = 3.2f;
        S.LengthCm = 3.4f;
        S.SpriteShape = 1.f;
        S.Opacity = 0.72f;
        return S;
    }
};

/**
 * Owns the transient camera-centred rain and splash meshes while precipitation is active.
 * Destroyed completely (0 draw calls, 0 memory, 0 ticks) when dry, in hangars, or at Low quality.
 */
class SCBRIDGE_API FSCSkyPrecip
{
public:
    static constexpr const TCHAR* PrecipMaterialPath = TEXT("/SCBridge/Materials/M_SC_WeatherPrecip.M_SC_WeatherPrecip");
    static constexpr const TCHAR* SplashMaterialPath = TEXT("/SCBridge/Materials/M_SC_WeatherSplash.M_SC_WeatherSplash");

    // Three world-locked shell sizes concentrated in the first 30 m; all exact divisors of OriginGridCm (65,536 cm).
    inline static const FVector ShellBoxCm[3] = {
        FVector(819.2, 819.2, 819.2),
        FVector(1638.4, 1638.4, 1638.4),
        FVector(3276.8, 3276.8, 2048.0),
    };
    inline static const FVector SplashBoxCm = FVector(2048.0, 2048.0, 2048.0);
    /** Speed band (m/s) over which falling drops cross-fade into travel-aligned flight streaks. */
    static constexpr float FlightFadeStartMS = 40.f;
    static constexpr float FlightFadeEndMS = 80.f;
    /** Cap the airborne rain streak at roughly a 1/100 s exposure. */
    static constexpr float MaxFlightStreakCm = 145.f;

    ~FSCSkyPrecip() { Remove(); }

    void Apply(UWorld& World, const FSCSkyState& State, const FSCSkyShelter* InShelter = nullptr);
    void UpdateWeather(UWorld& World, const FSCSkyWeatherState& Weather);
    void UpdateView(const FVector& CameraPosition, double NowSec = -1.0);
    void Remove();

    bool IsActive() const { return PrecipActor.IsValid(); }
    float GetEffectiveRainAmount() const;
    AActor* GetActor() const { return PrecipActor.Get(); }
    UStaticMeshComponent* GetRainMeshComponent() const { return RainComp.Get(); }
    UStaticMeshComponent* GetSplashMeshComponent() const { return SplashComp.Get(); }
    int32 GetDropCount() const { return ActiveDropCount; }
    int32 GetSplashCount() const { return ActiveSplashCount; }
    FVector GetCameraVelocityCmS() const { return SmoothedCamVelCmS; }

    /** Session rain override (sc.Weather.Rain [0..1|-1]); unset follows weather. */
    static void SetRainOverride(TOptional<float> Value);
    static TOptional<float> GetRainOverride();
    static float GetReportedRainAmount();

    /** Drop count from USCViewerSettings::WeatherPrecipCounts for sg.EffectsQuality (0..4) and bLow (Low -> 0). */
    static int32 ResolveDropCount(int32 EffectsQuality, bool bLow);
    static int32 ResolveSplashCount(int32 DropCount);
    /** Mesh local half-extent guaranteed to hold every wrapped drop and max flight streak around the camera. */
    static FVector MaxFieldHalfExtentCm();
    /** Exact C++ mirror of the vertex shader's world-space drop wrapping (for unit tests). */
    static FVector WrapDropWorldPosition(const FVector& Seed01, const FVector& BoxSizeCm, const FVector& VelBasisCmS,
                                         double WeatherTime, const FVector& CameraPosCm, const FVector& Right,
                                         const FVector& Forward, const FVector& Up);
    /** Exact C++ mirror of the vertex shader's flight-speed blend and clamped streak length (for unit tests). */
    static void ComputeFlightStreak(float SpeedMS, float BaseLengthCm, float& OutFlightBlend, float& OutStreakLengthCm, bool bSnow = false);

private:
    float GetEffectiveSnowIntensity() const;
    void SyncState(UWorld& World);
    void EnsureActors(UWorld& World, int32 DropCount, int32 SplashCount);
    void DestroyActors();
    void SyncSnowVeil(bool bBlizzard);
    void PlaceField(const FVector& Position);
    void ApplyStyleToMaterials(float Amount);
    void PushCameraVelocity(UWorld& World);

    TWeakObjectPtr<UWorld> Installed;
    TWeakObjectPtr<AActor> PrecipActor;
    TWeakObjectPtr<UStaticMeshComponent> RainComp;
    TWeakObjectPtr<UStaticMeshComponent> SplashComp;
    TWeakObjectPtr<UStaticMeshComponent> SnowVeilComp;
    TWeakObjectPtr<UStaticMesh> RainMesh;
    TWeakObjectPtr<UStaticMesh> SplashMesh;
    TWeakObjectPtr<UMaterialInstanceDynamic> RainMid;
    TWeakObjectPtr<UMaterialInstanceDynamic> SplashMid;
    TWeakObjectPtr<class UTexture2D> CabinTexture;
    TArray<FLinearColor> CachedRoomGeometry;
    const FSCSkyShelter* Shelter = nullptr;
    TWeakObjectPtr<const class ASCVehicle> RoofShip;
    FBox RoofBounds{ForceInit};

    FSCSkyWeatherState WeatherState;
    FSCSkyPrecipStyle Style = FSCSkyPrecipStyle::Rain();
    FVector LastCameraPos = FVector::ZeroVector;
    FVector SmoothedCamVelCmS = FVector::ZeroVector;
    double LastViewTimeSec = -1.0;
    double SnowGroundZ = 0.0;
    int32 ActiveDropCount = 0;
    int32 ActiveSplashCount = 0;
    bool bSkyOn = false;
    bool bHasView = false;
    bool bParametersPushed = false;
};
