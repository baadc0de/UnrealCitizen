#include "SCSeaSpectrum.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/TextureRenderTarget2DArray.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "SCSeaGpu.h"
#include "TextureResource.h"

namespace
{
void ReadFields(const FSCSeaFrame& Frame, TArray<FFloat16Color> (&Displacement)[SCSeaSpectrum::CascadeCount],
                TArray<FFloat16Color> (&Surface)[SCSeaSpectrum::CascadeCount])
{
    const FTextureRenderTargetResource* D = Frame.Displacement->GameThread_GetRenderTargetResource();
    const FTextureRenderTargetResource* S = Frame.Surface->GameThread_GetRenderTargetResource();
    ENQUEUE_RENDER_COMMAND(SCSeaReadFields)([D, S, &Displacement, &Surface](FRHICommandListImmediate& RHICmdList)
    {
        using namespace SCSeaSpectrum;
        const FIntRect Rect(0, 0, Side, Side);
        for (int32 Cascade = 0; Cascade < CascadeCount; ++Cascade)
        {
            RHICmdList.ReadSurfaceFloatData(D->GetRenderTargetTexture(), Rect, Displacement[Cascade], CubeFace_PosX, Cascade, 0);
            RHICmdList.ReadSurfaceFloatData(S->GetRenderTargetTexture(), Rect, Surface[Cascade], CubeFace_PosX, Cascade, 0);
        }
    });
    FlushRenderingCommands();
}

FVector2d CellUV(const SCSeaSpectrum::FCell& Cell, uint64 Seed, int32 Cascade)
{
    using namespace SCSeaSpectrum;
    const FVector3d Up = FVector3d(Cell.Index.X, Cell.Index.Y, Cell.Index.Z).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector3d::UpVector);
    const FVector3d Wind = PatchWind(Up, FVector3d(0.39, 0.71, -0.5));
    const FVector3d Across = FVector3d::CrossProduct(Up, Wind);
    return FVector2d(FVector3d::DotProduct(Cell.RelativeM, Wind), FVector3d::DotProduct(Cell.RelativeM, Across))
        / LengthM[Cascade] + PatchOffset(Cell.Index, Seed, Cascade);
}

FLinearColor Bilinear(const TArray<FFloat16Color>& Field, const FVector2d& UV)
{
    constexpr int32 Side = SCSeaSpectrum::Side;
    const FIntPoint Grid(FMath::FloorToInt(UV.X * Side), FMath::FloorToInt(UV.Y * Side));
    const float X = float(UV.X * Side - Grid.X);
    const float Y = float(UV.Y * Side - Grid.Y);
    const auto At = [&Field](int32 U, int32 V) {
        const FFloat16Color& H = Field[(V & (Side - 1)) * Side + (U & (Side - 1))];
        return FLinearColor(H.R.GetFloat(), H.G.GetFloat(), H.B.GetFloat(), H.A.GetFloat());
    };
    return FMath::Lerp(FMath::Lerp(At(Grid.X, Grid.Y), At(Grid.X + 1, Grid.Y), X),
        FMath::Lerp(At(Grid.X, Grid.Y + 1), At(Grid.X + 1, Grid.Y + 1), X), Y);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeaSpectrumTest, "SCBridge.Planet.SeaSpectrum",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCSeaSpectrumTest::RunTest(const FString& Parameters)
{
    using namespace SCSeaSpectrum;
    constexpr uint64 Seed = 0xcdf58e07b2a34af1ull;
    constexpr uint64 Tick = 731;
    constexpr float Winds[] = {3.f, 8.f, 12.f, 18.f};
    constexpr float Heights[] = {0.193f, 1.37f, 3.08f, 5.04f};
    const bool bGpu = FSCSeaGpu::IsSupported();
    for (int32 Wind = 0; Wind < UE_ARRAY_COUNT(Winds); ++Wind)
    {
        const FSeaState Sea(Winds[Wind]);
        double HeightVariance = 0.0;
        double SlopeVariance = Sea.UnresolvedSlopeVariance;
        for (int32 Cascade = 0; Cascade < CascadeCount; ++Cascade)
        {
            double BandSlope = 0.0;
            for (int32 Y = -Side / 2 + 1; Y < Side / 2; ++Y)
            {
                for (int32 X = -Side / 2 + 1; X < Side / 2; ++X)
                {
                    const double Variance = ModeVariance(Sea, Cascade, X, Y);
                    HeightVariance += Variance;
                    const double KStep = TwoPi / LengthM[Cascade];
                    BandSlope += Variance * KStep * KStep * (X * X + Y * Y);
                }
            }
            SlopeVariance += BandSlope;
        }
        TestTrue(FString::Printf(TEXT("significant height at %g m/s"), Winds[Wind]),
            FMath::IsNearlyEqual(4.0 * FMath::Sqrt(HeightVariance), double(Heights[Wind]), 0.1 * Heights[Wind]));
        TestTrue(FString::Printf(TEXT("Cox–Munk slope variance at %g m/s"), Winds[Wind]),
            FMath::IsNearlyEqual(SlopeVariance, double(Sea.TotalSlopeVariance), 0.15 * Sea.TotalSlopeVariance));

        if (!bGpu) continue;
        FSCSeaGpu Gpu;
        const FSCSeaFrame Frame = Gpu.Update(*GetTransientPackage(), Seed, Tick, Sea);
        if (!TestNotNull(TEXT("allocate a displacement target"), Frame.Displacement)) return false;
        TArray<FFloat16Color> Displacement[CascadeCount], Surface[CascadeCount];
        ReadFields(Frame, Displacement, Surface);
        double FieldVariance = 0.0;
        double FieldSlope = Sea.UnresolvedSlopeVariance;
        double FoamSurvival = 1.0;
        for (int32 Cascade = 0; Cascade < CascadeCount; ++Cascade)
        {
            if (!TestEqual(TEXT("read the displacement field"), Displacement[Cascade].Num(), Side * Side)
                || !TestEqual(TEXT("read the slopes and foam"), Surface[Cascade].Num(), Side * Side)) return false;
            double Sum = 0.0, SumSquares = 0.0, SlopeSquares = 0.0;
            int32 FoamCount = 0;
            for (int32 Index = 0; Index < Side * Side; ++Index)
            {
                const double Height = Displacement[Cascade][Index].B.GetFloat();
                Sum += Height;
                SumSquares += Height * Height;
                const FFloat16Color& V = Surface[Cascade][Index];
                SlopeSquares += FMath::Square(double(V.R.GetFloat())) + FMath::Square(double(V.G.GetFloat()));
                FoamCount += V.B.GetFloat() > 0.40f;
            }
            constexpr double InvPixels = 1.0 / (Side * Side);
            FieldVariance += SumSquares * InvPixels - FMath::Square(Sum * InvPixels);
            FieldSlope += SlopeSquares * InvPixels;
            FoamSurvival *= 1.0 - FoamCount * InvPixels;
        }
        TestTrue(FString::Printf(TEXT("transformed significant height at %g m/s"), Winds[Wind]),
            FMath::IsNearlyEqual(4.0 * FMath::Sqrt(FieldVariance), double(Heights[Wind]), 0.1 * Heights[Wind]));
        TestTrue(FString::Printf(TEXT("transformed slope energy at %g m/s"), Winds[Wind]),
            FMath::IsNearlyEqual(FieldSlope, double(Sea.TotalSlopeVariance), 0.15 * Sea.TotalSlopeVariance));
        const double Foam = 1.0 - FoamSurvival;
        const double Coverage = Sea.FoamCoverage;
        AddInfo(FString::Printf(TEXT("Wind %g m/s: Hs %.3f m, mean square slope %.4f, dense and net foam %.2f%%"),
            Winds[Wind], 4.0 * FMath::Sqrt(FieldVariance), FieldSlope, Foam * 100.0));
        TestTrue(FString::Printf(TEXT("warm dense and net foam at %g m/s is %.3f%%, expected %.3f%%"),
            Winds[Wind], Foam * 100.0, Coverage * 100.0), Foam <= Coverage * 1.5 && (Wind == 0 || Foam >= Coverage / 1.5));
        if (Wind == 3)
        {
            const FCellBlend Blend = CellBlend(FIntVector(3001, -232, 2476), FVector3f(0.3f, 0.4f, 0.6f));
            double Expected = 0.0, Actual = 0.0;
            for (int32 Cascade = 0; Cascade < CascadeCount; ++Cascade)
            {
                for (const FCell& Cell : Blend.Cells)
                {
                    if (Cell.Weight <= 0.0) continue;
                    const FVector2d UV = CellUV(Cell, Seed, Cascade);
                    Actual += Cell.Weight * Bilinear(Displacement[Cascade], UV).B;
                    Expected += Cell.Weight * SampleDisplacement(Sea, Seed, Cascade, UV, Tick).Z;
                }
            }
            TestTrue(TEXT("CPU height matches the bilinear transform within 5 cm"), FMath::IsNearlyEqual(Actual, Expected, 0.05));

            const FCellBlend Boundary = CellBlend(FIntVector(3003, -1200, 2400), FVector3f::ZeroVector);
            double InsideVariance = 0.0, BlendVariance = 0.0;
            for (int32 Cascade = 0; Cascade < CascadeCount; ++Cascade)
            {
                const FVector2d UvA = CellUV(Boundary.Cells[0], Seed, Cascade);
                const FVector2d UvB = CellUV(Boundary.Cells[1], Seed, Cascade);
                for (int32 Y = 0; Y < Side; Y += 2)
                {
                    for (int32 X = 0; X < Side; X += 2)
                    {
                        const FVector2d Offset(double(X) / Side, double(Y) / Side);
                        const double A = Bilinear(Displacement[Cascade], UvA + Offset).B;
                        const double B = Bilinear(Displacement[Cascade], UvB + Offset).B;
                        InsideVariance += 0.5 * (A * A + B * B);
                        BlendVariance += FMath::Square(Boundary.Cells[0].Weight * A + Boundary.Cells[1].Weight * B);
                    }
                }
            }
            TestTrue(FString::Printf(TEXT("mid-cell variance relative to interior is %.3f"), BlendVariance / InsideVariance),
                FMath::IsNearlyEqual(BlendVariance, InsideVariance, 0.1 * InsideVariance));
        }
    }

    const FSeaState Sea(18.f);
    const FVector2d UV(0.371, 0.782);
    const FVector3d First = SampleDisplacement(Sea, Seed, 0, UV, Tick);
    TestTrue(TEXT("wind sea has displacement"), First.SizeSquared() > 0.001);
    TestEqual(TEXT("same seed and tick reproduce the displacement"), SampleDisplacement(Sea, Seed, 0, UV, Tick), First);
    TestEqual(TEXT("the loop stays exact after days"), SampleDisplacement(Sea, Seed, 0, UV, Tick + PeriodTicks * 4200), First);
    TestTrue(TEXT("different body seeds have different phases"),
        !SampleDisplacement(Sea, Seed + 1, 0, UV, Tick).Equals(First, 0.01));

    const FCellBlend Blend = CellBlend(FIntVector(5, 1, 2), FVector3f(0.4f, 0.3f, 0.1f));
    double WeightSquared = 0.0;
    for (const FCell& Cell : Blend.Cells)
        WeightSquared += FMath::Square(Cell.Weight);
    TestTrue(TEXT("the blend preserves independent wave variance"), FMath::IsNearlyEqual(WeightSquared, 1.0, 1e-6));
    return true;
}
#endif
