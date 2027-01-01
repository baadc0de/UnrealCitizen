// "Outdoors": a place beside the hangars and the empty studio, made here and not read from the archive: a large plain ground
// under the sky (FSCSky). A viewer choice, not game data.
#pragma once
#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "SCSky.h"
class ISCArchive;
class ISCBiomePatch;
class ISCProcessedCache;

struct FSCOutdoorsBiome
{
    const TCHAR* Id;
    FText Name;
    int32 BuildSeconds;
    int32 CacheMiB;
    bool NeedsArchive() const { return BuildSeconds > 0; }
};

class SCBRIDGE_API FSCOutdoors
{
public:
    /** Its name where a hangar has its archive path (settings, -SCEnvironment, sc.Environment, /environment). */
    static constexpr const TCHAR* Id = TEXT("outdoors");
    /** The menu lists Outdoors. Off, only -SCOutdoors lists it, and a Shipping build refuses it: the way back for a fault in a release. */
    static constexpr bool bReleased = true;
    static bool IsListed();
    static constexpr bool bBiomesReleased = false;
    static bool AreBiomesEnabled() { return !UE_BUILD_SHIPPING || bBiomesReleased; }
    /** Whether the command line, the console and RPC may go there: in a Shipping build only while the menu lists it. */
    static bool IsOpen(bool bShipping = UE_BUILD_SHIPPING, bool bListed = IsListed()) { return !bShipping || bListed; }
    static bool Is(const FString& Environment);
    /** The place to start in for a saved one: a saved Outdoors that the menu does not list is the default hangar. */
    static FString Restorable(const FString& Saved, bool bListed);

    /** The sun's height at noon, degrees above the horizon (the middle of the year at 35 degrees of latitude); it sets at 0, night down to -18. */
    static constexpr float NoonHeight = 55.f;
    static constexpr float NightHeight = -18.f;
    /** World-clock seconds for surfaces to wet from 0 to 1 in rain, and to dry from 1 to 0 in dry weather. */
    static constexpr float WetDurationSec = 45.f;
    static constexpr float DryDurationSec = 120.f;
    /** World-clock seconds for RainIntensity (puddle ripples) to ramp smoothly on weather change. */
    static constexpr float RainFadeDurationSec = 2.f;
    /** Near-ground storm wind (cm/s) aligned with the clouds' (0.014, 0.005) km/s drift direction. */
    inline static const FVector StormWindCmS = FVector(396.0, 141.0, 0.0);
    /** Advances wetness over DeltaSec (scaled by world time dilation / slomo). */
    static float AdvanceWetness(float Current, bool bRaining, double DeltaSec);
    /** Advances continuous drying-curve mix (0 = wetting, 1 = drying) over WetDurationSec so weather switches never pop. */
    static float AdvanceDrying(float Current, bool bRaining, double DeltaSec);
    /** Advances RainIntensity smoothly over RainFadeDurationSec. */
    static float AdvanceRainIntensity(float Current, bool bRaining, double DeltaSec);
    /** The direction to the sun. Heading: degrees clockwise from the ship's nose. */
    static FVector ToSun(float Height, float Heading);
    static const TCHAR* WeatherId(ESCSkyWeather Weather);
    static TOptional<ESCSkyWeather> ParseWeather(const FString& Name);
    static TConstArrayView<FSCOutdoorsBiome> Biomes();
    static const FSCOutdoorsBiome* FindBiome(const FString& Name);
    static TOptional<FString> ParseBiome(const FString& Name);
    static FRotator SunAtHour(double Hour);

    ~FSCOutdoors() { Leave(); }
    void Enter(UWorld& World, double FloorZ);
    void SetSun(float Height, float Heading);
    void SetWeather(ESCSkyWeather Weather, bool bLow, TOptional<double> CloudTime = {}, bool bInstant = false);
    void SetCaptureDriven(bool bDriven);
    void UpdateView(const FVector& Position, bool bImmediateShelter = false, TOptional<double> CaptureElapsedS = {});
    void StartBiome(const FString& Biome, const FString& ArchiveBuild, TSharedRef<ISCArchive, ESPMode::ThreadSafe> Archive,
        TSharedPtr<ISCProcessedCache, ESPMode::ThreadSafe> Cache);
    void TickBiome();
    void CancelBiome();
    void ClearBiome();
    bool IsBiomeLoading() const { return BiomePatch.IsValid() && !bBiomeFinished; }
    bool IsBiomeReady() const;
    bool IsBiomeFailed() const { return bBiomeFinished && !IsBiomeReady(); }
    float GetBiomeProgress() const;
    FString GetBiomePhase() const;
    void Leave();
    AActor* GetGround() const;
    const FSCSky& GetSky() const { return Sky; }
    float GetWetness() const { return SkyState.Weather.Wetness; }
    float GetDrying() const { return SkyState.Weather.Drying; }

private:
    friend class FSCBiomePatchTeardownTest;
    friend class FSCOutdoorsBiomeChoiceTest;
    friend class FSCOutdoorsBiomeBusyTest;
    friend class FSCOutdoorsBiomeLeavingTest;
    void AdvanceWeather(double DeltaSec, bool bInstant = false);
    void ApplyExposure(const FVector& Eye);
    FSCSky Sky;
    FSCSkyState SkyState;
    TWeakObjectPtr<AActor> Ground;
    TSharedPtr<ISCBiomePatch> BiomePatch;
    bool bBiomeFinished = false;
    double FloorHeight = 0;
    double LastWeatherTimeSec = -1.0;
    // Stops: the clouds' share holds where clouds are above the eye, the snow's share as long as snow falls or lies.
    float CloudBias = 0.f, SnowBias = 0.f;
    bool bSnowExposureTransition = false;
};
