#include "SCSeaShore.h"
#include "SCSeaGpu.h"
#include "Math/UnrealMathUtility.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
float smoothstep(float Min, float Max, float Value) { return FMath::SmoothStep(Min, Max, Value); }
float min(float A, float B) { return FMath::Min(A, B); }
float max(float A, float B) { return FMath::Max(A, B); }
float clamp(float Value, float Min, float Max) { return FMath::Clamp(Value, Min, Max); }
float sqrt(float Value) { return FMath::Sqrt(Value); }
float floor(float Value) { return FMath::FloorToFloat(Value); }
float sin(float Value) { return FMath::Sin(Value); }
float cos(float Value) { return FMath::Cos(Value); }
float exp(float Value) { return FMath::Exp(Value); }
using float2 = FVector2f;
using float3 = FVector3f;
float dot(const float2& A, const float2& B) { return FVector2f::DotProduct(A, B); }
float dot(const float3& A, const float3& B) { return FVector3f::DotProduct(A, B); }

#include "../../../Shaders/Private/SCSeaShoreScalar.ush"
#include "../../../Shaders/Private/SCSeaShoreOptics.ush"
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
                            float HeightM, float Seconds, float PostM, float BreakerDetail)
{
    const FVector Wrapped(FMath::Fmod(BodyPositionM.X, 8192.0), FMath::Fmod(BodyPositionM.Y, 8192.0),
                          FMath::Fmod(BodyPositionM.Z, 8192.0));
    const FVector3f P(Wrapped);
    const float Set = SCShoreSet(P, Seconds);
    const float Wave = SCShoreWave(P, Seconds, Set);
    const float Breaker = WindMps > 2.f && BreakerDetail > 0.f
        ? FMath::Lerp(Wave, SCShoreBreakerWave(P, Seconds, Wave), BreakerDetail) : Wave;
    return SCShoreElevation(DepthM, Slope, WindMps, HeightM, Set, Wave, Breaker, PostM);
}

float SCSeaShore::WaveAmplitude(float DepthM, float DeepM)
{
    return SCShoreWaveAmplitude(DepthM, DeepM);
}

float SCSeaShore::Horizontal(float DepthM) { return SCShoreHorizontal(DepthM); }
float SCSeaShore::ExposedSwell(float DepthM, float Exposure) { return SCShoreExposedSwell(DepthM, Exposure); }
float SCSeaShore::Drive(float Exposure) { return SCShoreDrive(Exposure); }
float SCSeaShore::PostSpacing(float LeafM, float FineFade, float MiddleFade) { return SCShorePosts(LeafM, FineFade, MiddleFade); }

float SCSeaShore::BreakerPhase(const FVector3f& PeriodicM, float Seconds, float DepthM, float Slope, float HeightM)
{
    const float Set = SCShoreSet(PeriodicM, Seconds);
    const float Wave = SCShoreBreakerWave(PeriodicM, Seconds, SCShoreWave(PeriodicM, Seconds, Set));
    return SCShoreProfile(DepthM, Slope, HeightM, Wave, 0.f).Age;
}

float SCSeaShore::ChartInfluence(double DistanceM, float WindMps)
{
    return (1.f - FMath::SmoothStep(210.0, 260.0, DistanceM)) * FMath::SmoothStep(0.f, 0.05f, WindMps);
}

bool FSCSeaShorePatch::SampleDepth(TFunctionRef<bool(float, float, float&)> Depth)
{
    constexpr int32 Half = Side / 2;
    float MinDepth = MAX_flt;
    float MaxDepth = -MAX_flt;
    float NearMin = MAX_flt;
    float NearMax = -MAX_flt;
    bHasNearShallows = false;
    DepthExposure.Init(FVector2f(0.f, 1.f), Side * Side);
    for (int32 Y = -Half; Y <= Half; ++Y)
        for (int32 X = -Half; X <= Half; ++X)
        {
            float& D = DepthExposure[(Y + Half) * Side + X + Half].X;
            if (!Depth(X * StepM, Y * StepM, D)) return false;
            MinDepth = FMath::Min(MinDepth, D);
            MaxDepth = FMath::Max(MaxDepth, D);
            if ((X * X + Y * Y) * StepM * StepM < FMath::Square(128.f))
            {
                NearMin = FMath::Min(NearMin, D);
                NearMax = FMath::Max(NearMax, D);
            }
        }
    bHasNearShallows = NearMin < 2.5f && NearMax > 0.f;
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

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeaShallowsTest, "SCBridge.Planet.SeaShallows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCSeaShallowsTest::RunTest(const FString&)
{
    constexpr float Depth = 0.3f;
    const FVector3f Ray = FVector3f(0.48f, -0.15f, -0.86f).GetSafeNormal();
    for (const FVector2f Slope : {FVector2f::ZeroVector, FVector2f(0.14f, -0.06f)})
    {
        const double Path = Depth / (-double(Ray.Z) - Slope.X * double(Ray.X) - Slope.Y * double(Ray.Y));
        const FVector3f Hit = SCShoreBedTrace(Ray, Slope, Depth);
        TestTrue(TEXT("the bed trace agrees with the closed-form plane intersection"),
            Hit.Equals(FVector3f(float(Path * Ray.X), float(Path * Ray.Y), float(Path)), 1e-5f));
    }
    const FVector3f Grazing = SCShoreBedTrace(FVector3f(1, 0, 0), FVector2f(0.14f, 0), Depth);
    TestTrue(TEXT("a grazing ray stays within the bed footprint"),
        !Grazing.ContainsNaN() && FMath::IsNearlyEqual(Grazing.X, 1.5f * Depth, 1e-5f));
    TestTrue(TEXT("the bed trace vanishes at the waterline"),
        SCShoreBedTrace(Ray, FVector2f(0.14f, 0), 0.f).IsZero());

    TestTrue(TEXT("the bed Fresnel term crosses the old depth boundary smoothly"),
        FMath::Abs(SCShoreFresnelWeight(2.99f) - SCShoreFresnelWeight(3.01f)) < 0.02f);
    TestTrue(TEXT("the bore leaves lace until the backwash has run out"),
        SCShoreLaceAge(0.f) == 0.f && SCShoreLaceAge(6.f) > 0.8f &&
        SCShoreLaceAge(12.f) > 0.25f && SCShoreLaceAge(18.f) == 0.f);
    const auto CheckCrossing = [this](const TCHAR* Name, float Centre, auto Sample)
    {
        float Previous = Sample(Centre - 0.002f);
        for (int32 Step = -19; Step <= 20; ++Step)
        {
            const float Next = Sample(Centre + 0.0001f * Step);
            if (!TestTrue(Name, FMath::Abs(Next - Previous) < 0.01f)) break;
            Previous = Next;
        }
    };
    TestEqual(TEXT("dry sand gets no submerged detail"), SCShoreGroundDetail(-0.4f, 0.03f, 0.f), 0.f);
    CheckCrossing(TEXT("sand detail fades above the beach"), -1.35f,
        [](float D) { return SCShoreGroundDetail(D, 0.03f, 0.1f); });
    CheckCrossing(TEXT("ground foam relief meets its filtered cover"), 0.12f, SCShoreGroundFoamDetail);
    CheckCrossing(TEXT("backwash lace crosses a slope of 0.18 smoothly"), 0.18f, SCShoreLaceSlope);
    CheckCrossing(TEXT("fine slopes continue under swash at the waterline"), 0.f,
        [](float D) { return SCShoreFineFilm(D, 0.07f); });
    TestTrue(TEXT("a swash sheet carries fine slopes on both sides of the waterline"), SCShoreFineFilm(-0.002f, 0.07f) > 0.f);
    TestEqual(TEXT("dry sand carries no fine water slopes"), SCShoreFineFilm(-0.002f, 0.f), 0.f);
    for (float Rank : {0.f, 0.33f, 0.72f, 1.f})
        TestTrue(TEXT("empty water has zero foam height and cover"), SCShoreFoamMass(0.f, Rank, 1.f).IsZero());
    const FVector2f Lace = SCShoreFoamMass(0.36f, 0.85f, 0.f);
    const FVector2f Breaker = SCShoreFoamMass(0.92f, 0.85f, 1.f);
    TestTrue(TEXT("lace has a thin translucent film"), Lace.X >= 0.01f && Lace.X <= 0.04f && Lace.Y < 0.85f);
    TestTrue(TEXT("the breaking lip is thicker and denser than lace"),
        Breaker.X >= 0.10f && Breaker.X <= 0.30f && Breaker.Y > 0.95f);
    const float StandingRim = SCShoreRimWidth(0.13f, 0.f);
    const float SlowRim = SCShoreRimWidth(0.13f, 0.8f);
    const float RunningRim = SCShoreRimWidth(0.13f, 2.f);
    TestTrue(TEXT("the incoming toe thickens from a thread to a 5 to 15 cm roll"),
        StandingRim < 0.05f && SlowRim >= 0.05f && SlowRim < RunningRim && RunningRim <= 0.15f);
    TestTrue(TEXT("a receding toe leaves only a thread"), SCShoreRimWidth(0.44f, -1.f) < 0.05f);
    constexpr float Join = (0.96f * 0.22f - 0.22f * 0.78f) / (0.96f + 0.22f);
    const auto Rise = [](float Age) { return SCShoreSwash(10.f, 1.8f, 0.03f, 0.7f, Age); };
    const float JoinGradeChange = (Rise(Join + 0.001f) - 2.f * Rise(Join) + Rise(Join - 0.001f)) / 0.001f;
    TestTrue(TEXT("overtaking swash tongues have no corner at their join"), FMath::Abs(JoinGradeChange) < 0.6f);
    for (int32 Step = 1; Step <= 18; ++Step)
    {
        const float Age = 0.01f * Step;
        const FSCShoreSwash Swash = SCShoreSwashMotion(10.f, 1.8f, 0.03f, 0.7f, Age);
        const float Before = SCShoreSwash(10.f, 1.8f, 0.03f, 0.7f, Age - 0.0002f);
        const float After = SCShoreSwash(10.f, 1.8f, 0.03f, 0.7f, Age + 0.0002f);
        TestTrue(TEXT("swash speed follows the rounded join between fronts"),
            FMath::IsNearlyEqual(Swash.Speed, (After - Before) / (0.0004f * 6.4f * 0.03f), 0.025f));
    }
    for (float Slope : {0.021f, 0.03f, 0.05f})
    {
        const float Origin = SCShoreSandPhase(0.22f, Slope, 0.f);
        const float Across = SCShoreSandPhase(0.22f + 0.1f * Slope, Slope, 0.f);
        const float Along = SCShoreSandPhase(0.22f, Slope, 0.04f);
        TestTrue(TEXT("bed ripple spacing is 6 to 12 cm across the contour"),
            Across - Origin > 0.1f / 0.12f && Across - Origin < 0.1f / 0.06f);
        TestTrue(TEXT("the phase barely changes along the contour"), FMath::Abs(Along - Origin) < 0.10f);
    }
    return true;
}
#endif
