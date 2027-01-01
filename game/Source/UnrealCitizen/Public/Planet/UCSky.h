// The sky's clock for a level (docs/07-sky-and-weather.md section 5): where the sun stands over the level's origin at a
// tick, asked of ucsim (UC_CAP_SKY), which needs no session for it. Nothing is drawn here.
#pragma once
#include "CoreMinimal.h"
#include "SCSky.h"
#include "Sim/UCSimSession.h"

/** Where a level lies on a body. */
struct FUCSkyPlace
{
    /** The body's spin, orientation and star, as the rules read them. */
    UcSkyBody Body = UCSim::Record<UcSkyBody>();
    double RadiusM = 0;
    /** The vertical at the level's origin, in the body frame, a unit vector at 2^30. North is the body's +Z. */
    int32 Up[3] = {0, 0, 1 << 30};
    /** The bearing of the level's +X, in degrees clockwise from north. */
    double HeadingDeg = 0;
};

/** Surface wind on a body (body-frame unit direction the wind blows toward, and 10 m speed in m/s). */
struct FUCSkyWind
{
    FVector Direction = FVector(0.453, 0.731, -0.511).GetSafeNormal();
    float SpeedMps = 7.f;
};

namespace UCSky
{
/** The body the valley stands on while it has none of its own: a radius of 1,000 km, a day of 7 h without a tilt, the
 *  origin at 35 degrees north, where tick 0 is noon. Its heading is the one that puts the fixed sun of the prepared level
 *  (150 degrees from +X, 45 degrees high) where this one stands at 09:59. */
UNREALCITIZEN_API const FUCSkyPlace& ValleyStandIn();
/** Default 10 m surface wind for a generated planet (single source used by the host when no override is set). */
UNREALCITIZEN_API FUCSkyWind DefaultWind();
/** Surface wind at BodyPositionM and Tick. Returns DefaultWind() until ucsim exposes uc-planet::sky::v1 wind_low sample. */
UNREALCITIZEN_API FUCSkyWind SampleWind(const FVector& BodyPositionM, uint64 Tick);
/** The air's bottom sphere lies this far under the sea, or under the lowest ground of a dry body. */
constexpr double AirBelowGroundM = 200;
/** Air and spin of the generated body used by the planet host. */
FSCSkyBody GeneratedAir(double RadiusM, int32 SeaMm, bool bAirless);
UcSkyBody GeneratedSpin(double SunLatitudeRad);
/** The unit vector towards the sun in the body's own axes. */
UNREALCITIZEN_API bool BodyToSun(const UcSkyBody& Body, uint64 Tick, FVector& Out);
/** The unit vector towards the sun at Tick in the level's axes (Z up); false when the library cannot say. */
UNREALCITIZEN_API bool ToSun(const FUCSkyPlace& Place, uint64 Tick, FVector& Out);
/** The local hour at the origin and its next sunrise and sunset (UcLocalSun); false when the library cannot say. */
UNREALCITIZEN_API bool Clock(const FUCSkyPlace& Place, uint64 Tick, UcLocalSun& Out);
} // namespace UCSky
