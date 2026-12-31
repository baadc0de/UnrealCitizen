// "Outdoors": a place beside the hangars and the empty studio, made here and not read from the archive: a large plain ground
// under the sky (FSCSky). A viewer choice, not game data.
#pragma once
#include "CoreMinimal.h"
#include "SCSky.h"

class SCBRIDGE_API FSCOutdoors
{
public:
    /** Its name where a hangar has its archive path (settings, -SCEnvironment, sc.Environment, /environment). */
    static constexpr const TCHAR* Id = TEXT("outdoors");
    /** The menu lists Outdoors with -SCOutdoors while the films await acceptance. */
    static constexpr bool bReleased = false;
    static bool IsListed();
    /** Whether the command line, the console and RPC may go there: in a Shipping build only while the menu lists it. */
    static bool IsOpen(bool bShipping = UE_BUILD_SHIPPING, bool bListed = IsListed()) { return !bShipping || bListed; }
    static bool Is(const FString& Environment);
    /** The place to start in for a saved one: a saved Outdoors that the menu does not list is the default hangar. */
    static FString Restorable(const FString& Saved, bool bListed);

    /** The sun's height at noon, degrees above the horizon (the middle of the year at 35 degrees of latitude); it sets at 0. */
    static constexpr float NoonHeight = 55.f;
    /** The direction to the sun. Heading: degrees clockwise from the ship's nose. */
    static FVector ToSun(float Height, float Heading);
    static const TCHAR* WeatherId(ESCSkyWeather Weather);
    static TOptional<ESCSkyWeather> ParseWeather(const FString& Name);

    ~FSCOutdoors() { Leave(); }
    void Enter(UWorld& World, double FloorZ);
    void SetSun(float Height, float Heading);
    void SetWeather(ESCSkyWeather Weather, bool bLow, TOptional<double> CloudTime = {});
    void UpdateView(const FVector& Position);
    void Leave();
    AActor* GetGround() const { return Ground.Get(); }
    const FSCSky& GetSky() const { return Sky; }

private:
    FSCSky Sky;
    FSCSkyState SkyState;
    TWeakObjectPtr<AActor> Ground;
};
