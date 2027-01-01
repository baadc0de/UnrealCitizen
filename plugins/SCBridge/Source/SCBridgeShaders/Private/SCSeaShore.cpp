#include "SCSeaShore.h"
#include "Math/UnrealMathUtility.h"

namespace
{
float smoothstep(float Min, float Max, float Value) { return FMath::SmoothStep(Min, Max, Value); }
float min(float A, float B) { return FMath::Min(A, B); }
float max(float A, float B) { return FMath::Max(A, B); }
float clamp(float Value, float Min, float Max) { return FMath::Clamp(Value, Min, Max); }
float sqrt(float Value) { return FMath::Sqrt(Value); }
float floor(float Value) { return FMath::FloorToFloat(Value); }
float sin(float Value) { return FMath::Sin(Value); }
using float3 = FVector3f;
float dot(const float3& A, const float3& B) { return FVector3f::DotProduct(A, B); }

#include "../../../Shaders/Private/SCSeaShoreScalar.ush"
}

SCSeaShore::FLimits SCSeaShore::Limits(float WindMps, float HeightM, float Slope, float SetStrength,
                                      float PastStrength, float PastAgeS)
{
    return {SCShoreSurfWidth(HeightM, Slope), SCShoreRunup(WindMps, HeightM, Slope, SetStrength),
            SCShoreWetLine(SCShoreRunup(WindMps, HeightM, Slope, PastStrength), PastAgeS)};
}

float SCSeaShore::PhaseShift(float DepthM, float Slope)
{
    return SCShorePhaseShift(DepthM, Slope);
}

float SCSeaShore::BreakerHeight(const FVector& BodyPositionM, float DepthM, float Slope, float WindMps,
                                float HeightM, float Seconds)
{
    const FVector Wrapped(FMath::Fmod(BodyPositionM.X, 8192.0), FMath::Fmod(BodyPositionM.Y, 8192.0),
                          FMath::Fmod(BodyPositionM.Z, 8192.0));
    const FVector3f P(Wrapped);
    const float Set = SCShoreSet(P, Seconds);
    return SCShoreBreakerHeight(DepthM, Slope, WindMps, HeightM, Set, SCShoreWave(P, Seconds, Set));
}

float SCSeaShore::WaveAmplitude(float DepthM, float DeepM)
{
    return SCShoreWaveAmplitude(DepthM, DeepM);
}
