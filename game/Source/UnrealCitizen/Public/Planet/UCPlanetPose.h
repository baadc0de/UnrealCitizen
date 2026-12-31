// WP-W9 §5.8, §5.9 (J1): UCPlanet::Up and pure camera-leg evaluation PoseAt(leg, t) in binary64.
// Place moves along the great circle between keys with eased time; heading is parallel-transported along the great
// circle so the poles are no special case and the date line needs no wrap logic; altitude is over the ground height
// supplied by the caller.
#pragma once
#include "CoreMinimal.h"
#include "Templates/Function.h"

/** One key on a planet camera leg. Angles in degrees, altitude in metres over ground, time in seconds. */
struct UNREALCITIZEN_API FUCPlanetKey
{
    double LatitudeDeg = 0.0;
    double LongitudeDeg = 0.0;
    double AltitudeM = 0.0;
    /** Degrees clockwise from north (0 = north, 90 = east, 180 = south, 270 = west). */
    double HeadingDeg = 0.0;
    /** Degrees above local level (+ = nose up). */
    double PitchDeg = 0.0;
    /** Degrees clockwise about forward (+ = right wing down). */
    double RollDeg = 0.0;
    double TimeS = 0.0;
};

/** A scripted flight leg over a round body of radius BodyRadiusM (metres). Keys are ordered by non-decreasing TimeS. */
struct UNREALCITIZEN_API FUCPlanetLeg
{
    double BodyRadiusM = 1000000.0;
    /** When true, interpolate linearly between keys (constant speed along the great circle) instead of cubic smoothstep. */
    bool bLinear = false;
    TArray<FUCPlanetKey> Keys;
};

/** One evaluated pose in the body-fixed frame (body centre at the origin, binary64). */
struct UNREALCITIZEN_API FUCPlanetPose
{
    /** Body-frame orientation (+X forward, +Y right, +Z camera up). */
    FQuat Rotation = FQuat::Identity;
    /** Place in metres from the body's centre. */
    FVector PositionM = FVector::ZeroVector;
    /** Local radial up (normalised place). */
    FVector Up = FVector::UpVector;
    /** Unit level forward direction tangent to the sphere (orthogonal to Up). */
    FVector Heading = FVector::ForwardVector;
    /** Ground height in metres above the reference sphere under Up. */
    double GroundHeightM = 0.0;
    /** Altitude in metres above the ground. */
    double AltitudeM = 0.0;

    /** Unreal world transform in centimetres. */
    FTransform WorldTransformCm() const { return FTransform(Rotation, PositionM * 100.0); }
};

namespace UCPlanet
{
/** Local radial up at Position in the body-fixed frame: normalised place, or +Z at the origin (WP-W9 §5.8). */
UNREALCITIZEN_API FVector Up(const FVector& Position);

/** Unit body-frame direction for (LatitudeDeg, LongitudeDeg): +Z is north pole, +X is (0, 0), east is Up x North (-Y
 *  at +X, matching UCSky and uc-planet::climate). */
UNREALCITIZEN_API FVector DirectionFromLatLon(double LatitudeDeg, double LongitudeDeg);

/** Pure evaluation of Leg at TimeS: great-circle interpolation with cubic smoothstep easing, parallel-transported
 *  heading (poles and date line are no special case), and altitude over GroundHeightM(Up) in metres. The same inputs
 *  always yield the exact same pose, bit for bit. */
UNREALCITIZEN_API FUCPlanetPose PoseAt(const FUCPlanetLeg& Leg, double TimeS, TFunctionRef<double(const FVector&)> GroundHeightM);
} // namespace UCPlanet
