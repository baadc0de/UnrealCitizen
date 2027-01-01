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
SCBRIDGESHADERS_API float Elevation(const FVector& BodyPositionM, float DepthM, float Slope, float WindMps,
                                    float HeightM, float Seconds);
}
