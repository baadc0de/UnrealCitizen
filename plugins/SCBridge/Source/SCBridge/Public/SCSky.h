// The sun, the sky light and the air of a world (docs/07-sky-and-weather.md section 9). Knows neither the archive nor the rules:
// who installs it says where the sun stands.
#pragma once
#include "CoreMinimal.h"
#include "SCSkyPrecip.h"
#include "SCSkyShelter.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class ADirectionalLight;
class ASkyAtmosphere;
class ASkyLight;
class UExponentialHeightFogComponent;
class UMaterialInstanceDynamic;
class UPostProcessComponent;
class USCCloudCoverageData;
class UVolumetricCloudComponent;
class UWorld;

enum class ESCSkyWeather : uint8 { Clear, Broken, Deck, Storm, Snow, Blizzard };

struct FSCSkyCloudState
{
    ESCSkyWeather Weather = ESCSkyWeather::Clear;
    FVector2D WindKm = FVector2D::ZeroVector;
    int32 Seed = 0;
    bool bDrift = false;
    bool bLow = false;
};

struct SCBRIDGE_API FSCSkyState
{
    /** Sun, sky light and air; off: none of the three is there. */
    bool bOn = true;
    /** From the world's origin to the sun. */
    FVector ToSun = FVector::UpVector;
    /** Away from the centre of the body, at the world's origin. */
    FVector Up = FVector::UpVector;
    /** The world's origin above the ground of the body, metres. */
    double AltitudeM = 0;
    /** The ground at the camera above the air's bottom sphere, metres (docs/07-sky-and-weather.md section 8). */
    double GroundAboveBottomM = 0;
    FSCSkyCloudState Clouds;
    /** Weather parameters requested from the sky (shelter capture, wetness, rain, snow); dry weathers leave defaults zeroed. */
    FSCSkyWeatherState Weather;
};

struct FSCSkyBody
{
    FVector CentreCm = FVector::ZeroVector;
    float BottomRadiusKm = 0.f;
    /** The sea, or the lowest ground, above the bottom sphere: the horizon that hides the sun. */
    float GroundAboveBottomKm = 0.f;
    float HeightKm = 0.f;
    FColor GroundAlbedo = FColor::Black;
    FLinearColor Rayleigh = FLinearColor::White;
    FLinearColor Mie = FLinearColor::White;
    float RayleighScale = 0.f;
    float MieScale = 0.f;
    float MieAbsorption = 0.f;
    float OtherAbsorption = 0.f;
    float RayleighHeightKm = 0.f;
    float MieHeightKm = 0.f;
    bool bAirless = false;
};

/** One sun, one sky light and one air: those that the world has (a prepared level's), or new ones. */
class SCBRIDGE_API FSCSky
{
public:
    /** The sun turns in steps, so that the shadow maps keep what they have drawn between two of them (measured, docs/07 section 10). */
    static constexpr double StepDegrees = 0.1;
    /** The sun of the prepared levels: lux above the air on a clear day. */
    static constexpr float SunLux = 100000.f;

    FSCSky() = default;
    ~FSCSky() { Remove(); }
    FSCSky(const FSCSky&) = delete;
    FSCSky& operator=(const FSCSky&) = delete;

    /** Takes over what the world has and makes what it lacks; again for the same world: nothing. */
    void Install(UWorld& World);
    void Apply(const FSCSkyState& State);
    /** Updates live weather amounts (wetness, rain, snow, clock) without rebuilding clouds/rays. */
    void UpdateWeather(const FSCSkyWeatherState& Weather);
    /** A body gets its own sky, with the capture positioned before it starts. */
    void InstallBody(UWorld& World, const FSCSkyBody& Body, const FVector& CameraCm);
    void SetBody(const FSCSkyBody& Body);
    void ApplyBody(const FVector& CameraCm, const FVector& WantedSun, float Lux);
    /** Drives FSCSkyShelter and MPC_SCWeather on a round body when weather needs sky openness (e.g. rain ripples). */
    void ApplyBodyWeather(const FVector& CameraCm, const FVector& Up, const FSCSkyWeatherState& Weather);
    /** Updates view-centred sky state (shelter height capture around the camera). */
    void UpdateView(const FVector& Position, bool bImmediateShelter = false);
    /** Destroys what Install made and puts back what it changed. */
    void Remove();

    ADirectionalLight* GetSun() const { return Sun.Get(); }
    ASkyLight* GetSkyLight() const { return SkyLight.Get(); }
    ASkyAtmosphere* GetAir() const { return Air.Get(); }
    UVolumetricCloudComponent* GetCloud() const;
    UExponentialHeightFogComponent* GetFog() const;
    FSCSkyShelter& GetShelter() { return Shelter; }
    const FSCSkyShelter& GetShelter() const { return Shelter; }
    FSCSkyPrecip& GetPrecip() { return Precip; }
    const FSCSkyPrecip& GetPrecip() const { return Precip; }
    float CoverAbove(const FVector& Position) const;
    /** 1 under the height where clouds can be, whether there are any or not, to 0 above it. */
    float BelowClouds(const FVector& Position) const;
    /** The direction to the sun that is drawn after Shown when Wanted is asked for: Shown until the two are a step apart. */
    static FVector Step(const FVector& Shown, const FVector& Wanted);
    static float RainShaftCloudWeight(float Cover, float Thickness);
    /** Physical scene-linear sky ambient radiance (cd/m2) from sun, sky light and cloud weather; strictly 0 at night. */
    static FLinearColor ComputeSkyAmbient(const FSCSkyState& State, float SunIntensityLux, float SkyLightIntensity,
                                          const FLinearColor& SkyLightColor);

private:
    void Install(UWorld& World, const FVector* BodyCamera);
    void TurnSun(const FVector& WantedSun);
    void ApplyClouds(const FSCSkyState& State);
    void RemoveClouds();
    void ApplyRainShafts(const FSCSkyState& State);
    void UpdateRainShafts(const FSCSkyWeatherState& Weather);
    void ApplyRays(const FSCSkyState& State);
    void RemoveRays(bool bLeaving = false);
    TWeakObjectPtr<AActor> Cloud;
    TWeakObjectPtr<UPostProcessComponent> RainShafts;
    TWeakObjectPtr<UMaterialInstanceDynamic> RainShaftMaterial;
    FSCSkyCloudState ShownClouds;
    TWeakObjectPtr<USCCloudCoverageData> WeatherCoverage;
    FVector CloudUp = FVector::UpVector;
    TFunction<void()> RestoreCloudSun;
    TSharedPtr<class FSCCloudSampling> CloudSampling;
    TOptional<FSCSkyState> RayState;
    FDelegateHandle RayToggleHandle;
    TFunction<void()> RestoreRayLight;
    TFunction<void()> RestoreRayAir;
    float BaseMieScatteringScale = 0.f;
    float BaseMieAnisotropy = 0.f;
    float BaseSunVolumetricScattering = 1.f;
    bool bRayAirSaved = false;
    TSharedPtr<class FSCAirRayCVars> AirRayCVars;
    TWeakObjectPtr<UWorld> Installed;
    bool bBodySky = false;
    TSharedPtr<class FSCBodyAerialDepth> BodyAerialDepth;
    TWeakObjectPtr<ADirectionalLight> Sun;
    TWeakObjectPtr<ASkyLight> SkyLight;
    TWeakObjectPtr<ASkyAtmosphere> Air;
    TArray<TWeakObjectPtr<AActor>> Made;
    TArray<TFunction<void()>> PutBack;
    TOptional<FVector> ToSun;
    FLinearColor CachedSkyAmbient = FLinearColor(0.f, 0.f, 0.f, 0.f);
    TSharedPtr<class FSCStoredLight> StoredLight;
    FSCSkyShelter Shelter;
    FSCSkyPrecip Precip;
};
