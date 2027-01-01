#pragma once

#include "Math/Vector.h"

namespace SCSeaShore
{
inline constexpr float RunupLimitM = 1.25f;

struct FLimits
{
    float SurfM;
    float RunupM;
    float WetM;
};

SCBRIDGESHADERS_API FLimits Limits(float WindMps, float HeightM, float Slope, float SetStrength,
                                  float PastStrength, float PastAgeS);
SCBRIDGESHADERS_API float WaveAmplitude(float DepthM, float DeepM);
SCBRIDGESHADERS_API float PhaseShift(float DepthM, float Slope);
SCBRIDGESHADERS_API float Horizontal(float DepthM);
SCBRIDGESHADERS_API float ExposedSwell(float DepthM, float Exposure);
SCBRIDGESHADERS_API float Drive(float Exposure);
SCBRIDGESHADERS_API float BreakerPhase(const FVector3f& PeriodicM, float Seconds, float DepthM, float Slope, float HeightM);
SCBRIDGESHADERS_API float ChartInfluence(double DistanceM, float WindMps);
SCBRIDGESHADERS_API float PostSpacing(float LeafM, float FineFade, float MiddleFade);
SCBRIDGESHADERS_API float Elevation(const FVector& BodyPositionM, float DepthM, float Slope, float WindMps,
                                    float HeightM, float Seconds, float PostM = 0.f, float BreakerDetail = 1.f);
}
