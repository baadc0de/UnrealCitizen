#include "SCSeaShore.h"
#include "SCSeaGpu.h"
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
static_assert(SC_SHORE_RUNUP_LIMIT == SCSeaShore::RunupLimitM);

FVector2f SamplePatch(const FSCSeaShorePatch& Patch, FVector2f P, FVector2f Outside)
{
    constexpr int32 ChartSide = FSCSeaShorePatch::Side;
    if (P.X < 0.f || P.Y < 0.f || P.X >= ChartSide - 1 || P.Y >= ChartSide - 1) return Outside;
    const int32 X = FMath::FloorToInt(P.X), Y = FMath::FloorToInt(P.Y);
    const int32 I = Y * ChartSide + X;
    const float U = P.X - X, V = P.Y - Y;
    return FMath::Lerp(FMath::Lerp(Patch.DepthExposure[I], Patch.DepthExposure[I + 1], U),
        FMath::Lerp(Patch.DepthExposure[I + ChartSide], Patch.DepthExposure[I + ChartSide + 1], U), V);
}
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

float SCSeaShore::Elevation(const FVector& BodyPositionM, float DepthM, float Slope, float WindMps,
                            float HeightM, float Seconds, float PostM)
{
    const FVector Wrapped(FMath::Fmod(BodyPositionM.X, 8192.0), FMath::Fmod(BodyPositionM.Y, 8192.0),
                          FMath::Fmod(BodyPositionM.Z, 8192.0));
    const FVector3f P(Wrapped);
    const float Set = SCShoreSet(P, Seconds);
    return SCShoreElevation(DepthM, Slope, WindMps, HeightM, Set, SCShoreWave(P, Seconds, Set), PostM);
}

float SCSeaShore::WaveAmplitude(float DepthM, float DeepM)
{
    return SCShoreWaveAmplitude(DepthM, DeepM);
}

float SCSeaShore::Horizontal(float DepthM) { return SCShoreHorizontal(DepthM); }
float SCSeaShore::ExposedSwell(float DepthM, float Exposure) { return SCShoreExposedSwell(DepthM, Exposure); }
float SCSeaShore::Drive(float Exposure) { return SCShoreDrive(Exposure); }
float SCSeaShore::PostSpacing(float LeafM, float FineFade, float MiddleFade) { return SCShorePosts(LeafM, FineFade, MiddleFade); }

float SCSeaShore::ChartInfluence(double DistanceM, float WindMps)
{
    return (1.f - FMath::SmoothStep(210.0, 260.0, DistanceM)) * FMath::SmoothStep(0.f, 0.05f, WindMps);
}

bool FSCSeaShorePatch::SampleDepth(TFunctionRef<bool(float, float, float&)> Depth)
{
    constexpr int32 Half = Side / 2;
    float MinDepth = MAX_flt;
    float MaxDepth = -MAX_flt;
    DepthExposure.Init(FVector2f(0.f, 1.f), Side * Side);
    for (int32 Y = -Half; Y <= Half; ++Y)
        for (int32 X = -Half; X <= Half; ++X)
        {
            float& D = DepthExposure[(Y + Half) * Side + X + Half].X;
            if (!Depth(X * StepM, Y * StepM, D)) return false;
            MinDepth = FMath::Min(MinDepth, D);
            MaxDepth = FMath::Max(MaxDepth, D);
        }
    if (MinDepth > 16.f || MaxDepth < 0.f) DepthExposure.Reset();
    return true;
}

void FSCSeaShorePatch::BuildExposure()
{
    check(DepthExposure.Num() == Side * Side);
    for (int32 Y = 1; Y < Side - 1; ++Y)
        for (int32 X = 1; X < Side - 1; ++X)
        {
            const int32 I = Y * Side + X;
            const float Depth = DepthExposure[I].X;
            if (Depth < 0.f || Depth > 16.f) continue;

            const FVector2f P{float(X), float(Y)};
            float OpposedBank = 0.f;
            // A narrow channel can lose its downhill direction entirely at the bottom.
            for (const FVector2f& Offset : {FVector2f(2.5f, 0.f), FVector2f(0.f, 2.5f),
                                            FVector2f(1.77f, 1.77f), FVector2f(1.77f, -1.77f)})
            {
                const FVector2f Outside(Depth + 2.f, 1.f);
                const float Banks = FMath::Max(SamplePatch(*this, P - Offset, Outside).X,
                                               SamplePatch(*this, P + Offset, Outside).X);
                const float DryBanks = 1.f - FMath::SmoothStep(-0.30f, -0.025f, Banks);
                const float SubmergedBanks = FMath::SmoothStep(0.32f, 0.68f, Depth - Banks);
                OpposedBank = FMath::Max(OpposedBank, FMath::Max(DryBanks, SubmergedBanks));
            }
            if (OpposedBank > 0.99f)
            {
                DepthExposure[I].Y = 0.f;
                continue;
            }
            const FVector2f Gradient(DepthExposure[I + 1].X - DepthExposure[I - 1].X,
                                    DepthExposure[I + Side].X - DepthExposure[I - Side].X);
            const FVector2f Down = Gradient.GetSafeNormal();
            if (Down.IsNearlyZero())
            {
                DepthExposure[I].Y = 1.f - OpposedBank;
                continue;
            }
            const FVector2f Across(-Down.Y, Down.X);
            float Exposure = 0.f;
            // A breaker needs a path to deeper water. An opposing bank hides a channel even at the same local slope.
            for (float Splay : {-0.62f, 0.f, 0.62f})
            {
                const FVector2f Ray = (Down + Splay * Across).GetSafeNormal();
                float Clear = 1.f;
                float FarDepth = Depth;
                for (float DistanceM : {12.f, 24.f, 40.f, 64.f})
                {
                    FarDepth = SamplePatch(*this, P + Ray * (DistanceM / StepM), FVector2f(Depth + 2.f, 1.f)).X;
                    Clear = FMath::Min(Clear, FMath::SmoothStep(-0.45f, 0.25f, FarDepth));
                }
                Exposure += Clear * FMath::Lerp(0.45f, 1.f, FMath::SmoothStep(0.10f, 1.10f, FarDepth - Depth));
            }
            DepthExposure[I].Y = (1.f - OpposedBank) * FMath::SmoothStep(0.24f, 0.89f, Exposure / 3.f);
        }

    // Extend the wet chart up the slope. The pad covers the dry posts used to interpolate at the run-up limit.
    constexpr float DryLimit = -SC_SHORE_RUNUP_LIMIT - StepM * 0.34f;
    for (int32 Y = 1; Y < Side - 1; ++Y)
        for (int32 X = 1; X < Side - 1; ++X)
        {
            const int32 I = Y * Side + X;
            const float Depth = DepthExposure[I].X;
            if (Depth >= 0.f || Depth < DryLimit) continue;
            const FVector2f Gradient(DepthExposure[I + 1].X - DepthExposure[I - 1].X,
                                     DepthExposure[I + Side].X - DepthExposure[I - Side].X);
            const FVector2f Down = Gradient.GetSafeNormal();
            if (Down.IsNearlyZero()) continue;

            for (float Step = 0.5f; Step < Side; Step += 0.5f)
            {
                const int32 WetX = FMath::RoundToInt(float(X) + Step * Down.X);
                const int32 WetY = FMath::RoundToInt(float(Y) + Step * Down.Y);
                if (WetX < 0 || WetX >= Side || WetY < 0 || WetY >= Side) break;
                const FVector2f& Wet = DepthExposure[WetY * Side + WetX];
                if (Wet.X < 0.f) continue;
                DepthExposure[I].Y = Wet.Y;
                break;
            }
        }
}

float FSCSeaShorePatch::ExposureAt(const FVector& BodyPositionM) const
{
    const FVector Delta = BodyPositionM - CentreM;
    constexpr float Half = 0.5f * (Side - 1);
    const FVector2f P = FVector2f(Delta | AxisX, Delta | AxisY) / StepM + FVector2f(Half, Half);
    const float Edge = FMath::Min(FMath::Min(P.X, Side - 1 - P.X), FMath::Min(P.Y, Side - 1 - P.Y));
    if (DepthExposure.IsEmpty() || Edge <= 1.f) return 1.f;
    return FMath::Lerp(1.f, SamplePatch(*this, P, FVector2f(0.f, 1.f)).Y, FMath::SmoothStep(1.f, 12.f, Edge));
}
