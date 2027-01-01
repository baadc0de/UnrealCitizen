#include "SCSeaSpectrum.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "GlobalShader.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIStaticStates.h"
#include "SCSeaGpu.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif

namespace
{
constexpr int32 StormProbeSide = 3000;
constexpr int32 CoverageProbeSide = 1024;
constexpr double StormPixelM = 0.1;

class FSCSeaFoamProbeCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaFoamProbeCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaFoamProbeCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_ARRAY(FVector4f, Offset, [SCSeaSpectrum::CascadeCount])
        SHADER_PARAMETER(float, Wind)
        SHADER_PARAMETER(float, Clock)
        SHADER_PARAMETER(float, PixelM)
        SHADER_PARAMETER(int32, Slot)
        SHADER_PARAMETER_SAMPLER(SamplerState, FieldSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, Breaking)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, Displacement)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Film)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Result)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

IMPLEMENT_GLOBAL_SHADER(FSCSeaFoamProbeCS, "/Plugin/SCBridge/Private/SCSeaFoamProbe.usf", "FoamProbeCS", SF_Compute);

TArray<FFloat16Color> ReadFoam(const FSCSeaFrame& Frame, const UTexture2D& Film, uint64 Seed, float Wind)
{
    using namespace SCSeaSpectrum;
    TArray<FFloat16Color> Pixels;
    const int32 ProbeSide = Wind >= 18.f ? StormProbeSide : CoverageProbeSide;
    const FTextureRenderTargetResource* Breaking = Frame.Breaking->GameThread_GetRenderTargetResource();
    const FTextureRenderTargetResource* Displacement = Frame.Displacement->GameThread_GetRenderTargetResource();
    const FTextureResource* FilmResource = Film.GetResource();
    ENQUEUE_RENDER_COMMAND(SCSeaReadFoam)([=, &Pixels](FRHICommandListImmediate& RHICmdList)
    {
        FRDGBuilder Graph(RHICmdList);
        const FRDGTextureRef Output = Graph.CreateTexture(FRDGTextureDesc::Create2D(
            FIntPoint(ProbeSide, ProbeSide), PF_FloatRGBA, FClearValueBinding::None,
            TexCreate_ShaderResource | TexCreate_UAV), TEXT("SCSea.FoamProbe"));
        auto* Pass = Graph.AllocParameters<FSCSeaFoamProbeCS::FParameters>();
        for (int32 Cascade = 0; Cascade < CascadeCount; ++Cascade)
        {
            const FVector2d UV = PatchOffset(FIntVector(3003, -1200, 2400), Seed, Cascade);
            Pass->Offset[Cascade] = FVector4f(float(UV.X), float(UV.Y), 0.f, 0.f);
        }
        Pass->Wind = Wind;
        Pass->Clock = Frame.FoamTime;
        Pass->PixelM = float(Wind >= 18.f ? StormPixelM : 1000.0 / ProbeSide);
        Pass->Slot = Frame.FoamSlot;
        Pass->FieldSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap>::GetRHI();
        Pass->Breaking = RegisterExternalTexture(Graph, Breaking->GetRenderTargetTexture(), TEXT("SCSea.BreakingProbe"));
        Pass->Displacement = RegisterExternalTexture(Graph, Displacement->GetRenderTargetTexture(), TEXT("SCSea.DisplacementProbe"));
        Pass->Film = RegisterExternalTexture(Graph, FilmResource->TextureRHI, TEXT("SCSea.FilmProbe"));
        Pass->Result = Graph.CreateUAV(Output);
        TShaderMapRef<FSCSeaFoamProbeCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
        FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("SCSea Foam Probe"), Shader, Pass,
            FIntVector(ProbeSide / 8, ProbeSide / 8, 1));
        TRefCountPtr<IPooledRenderTarget> Readback;
        Graph.QueueTextureExtraction(Output, &Readback);
        Graph.Execute();
        RHICmdList.ReadSurfaceFloatData(Readback->GetRHI(), FIntRect(0, 0, ProbeSide, ProbeSide), Pixels, CubeFace_PosX, 0, 0);
    });
    FlushRenderingCommands();
    return Pixels;
}

void CheckFoamCircles(FAutomationTestBase& Test, const TArray<FFloat16Color>& Pixels)
{
    constexpr int32 Side = StormProbeSide;
    constexpr int32 Stride = Side + 1;
    constexpr int32 Radius = 50;
    TArray<float> Rows;
    Rows.SetNumUninitialized(Side * Stride);
    for (int32 Y = 0; Y < Side; ++Y)
    {
        float* Row = Rows.GetData() + Y * Stride;
        Row[0] = 0.f;
        for (int32 X = 0; X < Side; ++X)
            Row[X + 1] = Row[X] + Pixels[Y * Side + X].A.GetFloat();
    }

    int32 DiscPixels = 0;
    int32 HalfChord[2 * Radius + 1];
    for (int32 Y = -Radius; Y <= Radius; ++Y)
    {
        HalfChord[Y + Radius] = FMath::FloorToInt(FMath::Sqrt(float(Radius * Radius - Y * Y)));
        DiscPixels += 2 * HalfChord[Y + Radius] + 1;
    }
    int32 Circles = 0, Plates = 0, Behind = 0;
    double BehindCover = 0.0;
    // Sample one centre per square metre. Each 10 m disc integrates the full 10 cm mask.
    for (int32 Y = Radius; Y < Side - Radius; Y += 10)
    {
        for (int32 X = Radius; X < Side - Radius; X += 10)
        {
            double White = 0.0;
            for (int32 DY = -Radius; DY <= Radius; ++DY)
            {
                const float* Row = Rows.GetData() + (Y + DY) * Stride;
                const int32 Half = HalfChord[DY + Radius];
                White += Row[X + Half + 1] - Row[X - Half];
            }
            const double Cover = White / DiscPixels;
            ++Circles;
            Plates += Cover > 0.60;
            const FFloat16Color& Centre = Pixels[Y * Side + X];
            if (Centre.G.GetFloat() > 0.45f && Centre.R.GetFloat() < 0.15f)
            {
                ++Behind;
                BehindCover += Cover;
            }
        }
    }
    const double PlateShare = double(Plates) / Circles;
    const double RearShare = BehindCover / FMath::Max(1, Behind);
    Test.AddInfo(FString::Printf(TEXT("Foam circles: %.2f%% above 60%% white, %.2f%% white at two-second fronts (%d samples)"),
        PlateShare * 100.0, RearShare * 100.0, Behind));
    Test.TestTrue(TEXT("at most 2 percent of the surface has dense foam over a 10 m disc"), PlateShare <= 0.02);
    Test.TestTrue(TEXT("two seconds behind a front the white coverage is below 35 percent"), Behind > 0 && RearShare < 0.35);
}

void CheckFoam(FAutomationTestBase& Test, const TArray<FFloat16Color>& Pixels, const SCSeaSpectrum::FSeaState& Sea)
{
    const int32 ProbeSide = Sea.WindMps >= 18.f ? StormProbeSide : CoverageProbeSide;
    if (!Test.TestEqual(TEXT("read the shaded foam mask"), Pixels.Num(), ProbeSide * ProbeSide)) return;
    int32 Fresh = 0, MaxChord = 0;
    double Covered = 0.0, WhiteCore = 0.0, Streaks = 0.0;
    TBitArray<> Patch(false, Pixels.Num());
    for (int32 Y = 0; Y < ProbeSide; ++Y)
    {
        int32 Chord = 0;
        for (int32 X = 0; X < ProbeSide; ++X)
        {
            const int32 Index = Y * ProbeSide + X;
            const FFloat16Color& Pixel = Pixels[Index];
            const float Cover = Pixel.A.GetFloat();
            Covered += Cover;
            if (Cover >= 0.85f) WhiteCore += Cover;
            Streaks += Pixel.B.GetFloat();
            Patch[Index] = Pixel.R.GetFloat() >= 0.60f;
            Fresh += Patch[Index];
            Chord = Patch[Index] ? Chord + 1 : 0;
            MaxChord = FMath::Max(MaxChord, Chord);
        }
    }
    const double Coverage = Covered / Pixels.Num();
    const double StreakCoverage = Streaks / Pixels.Num();
    Test.AddInfo(FString::Printf(TEXT("Wind %g m/s: dense and net foam %.2f%%, fresh %.2f%%, streaks %.2f%%"),
        Sea.WindMps, Coverage * 100.0, 100.0 * Fresh / Pixels.Num(), StreakCoverage * 100.0));
    if (Sea.WindMps >= 18.f)
    {
        Test.AddInfo(FString::Printf(TEXT("Opaque white makes up %.2f%% of the resolved storm cover"),
            100.0 * WhiteCore / FMath::Max(1.0, Covered)));
        Test.TestTrue(TEXT("storm dense and net foam covers 8 to 11 percent"), Coverage >= 0.08 && Coverage <= 0.11);
        Test.TestTrue(TEXT("most of the resolved storm cover is opaque white"), WhiteCore >= 0.55 * Covered);
        Test.TestTrue(TEXT("dissolved streaks have visible white coverage in storms"), StreakCoverage >= 0.01 && StreakCoverage <= 0.08);
    }
    else if (Sea.WindMps >= 12.f)
    {
        Test.TestTrue(TEXT("strong breeze dense and net foam covers 2 to 4 percent"), Coverage >= 0.02 && Coverage <= 0.04);
        Test.TestTrue(TEXT("streaks are scarce outside storms"), StreakCoverage < 0.01);
    }
    else
    {
        Test.TestTrue(TEXT("light wind foam follows Monahan coverage"), Coverage <= 1.5 * Sea.FoamCoverage
            && (Sea.WindMps <= 3.f || Coverage >= Sea.FoamCoverage / 1.5));
    }
    if (Sea.WindMps < 18.f) return;
    CheckFoamCircles(Test, Pixels);

    double RatioSum = 0.0;
    int32 Count = 0;
    TArray<int32> Component;
    for (int32 Start = 0; Start < Pixels.Num(); ++Start)
    {
        if (!Patch[Start]) continue;
        Component.Reset();
        Patch[Start] = false;
        Component.Add(Start);
        FVector2d Sum(0.0), Squares(0.0);
        for (int32 I = 0; I < Component.Num(); ++I)
        {
            const int32 Index = Component[I];
            const int32 X = Index % ProbeSide, Y = Index / ProbeSide;
            Sum += FVector2d(X, Y);
            Squares += FVector2d(X * X, Y * Y);
            const int32 Neighbours[] = {X > 0 ? Index - 1 : -1, X + 1 < ProbeSide ? Index + 1 : -1,
                Y > 0 ? Index - ProbeSide : -1, Y + 1 < ProbeSide ? Index + ProbeSide : -1};
            for (const int32 Neighbour : Neighbours)
            {
                if (Neighbour < 0 || !Patch[Neighbour]) continue;
                Patch[Neighbour] = false;
                Component.Add(Neighbour);
            }
        }
        // A handful of unresolved bubbles does not define a crest segment.
        if (Component.Num() < FMath::RoundToInt(2.0 / FMath::Square(StormPixelM))) continue;
        const FVector2d Mean = Sum / Component.Num();
        const FVector2d Var = Squares / Component.Num() - FVector2d(Mean.X * Mean.X, Mean.Y * Mean.Y);
        RatioSum += FMath::Sqrt((Var.Y + 1.0 / 12.0) / (Var.X + 1.0 / 12.0));
        ++Count;
    }
    const double Aspect = RatioSum / FMath::Max(1, Count);
    const double ChordM = MaxChord * StormPixelM;
    const double QuarterPeakM = 0.25 * SCSeaSpectrum::TwoPi * SCSeaSpectrum::Gravity / FMath::Square(Sea.PeakOmega);
    Test.AddInfo(FString::Printf(TEXT("Fresh storm foam: %d crest segments, mean crosswind aspect %.2f, longest along-wind chord %.1f m"),
        Count, Aspect, ChordM));
    Test.TestTrue(TEXT("fresh storm foam is at least twice as long across the wind as along it"), Aspect >= 2.0);
    Test.TestTrue(TEXT("fresh storm foam chords fit within a quarter peak wavelength"), ChordM <= QuarterPeakM);
}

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
    UTexture2D* Film = nullptr;
    if (bGpu)
    {
        Film = LoadObject<UTexture2D>(nullptr, TEXT("/SCBridge/Materials/Textures/T_SC_SeaFoam.T_SC_SeaFoam"));
        if (!TestNotNull(TEXT("load the ranked bubble film"), Film)) return false;
#if WITH_EDITOR
        FTextureCompilingManager::Get().FinishCompilation({Film});
#endif
    }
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
        for (int32 Cascade = 0; Cascade < CascadeCount; ++Cascade)
        {
            if (!TestEqual(TEXT("read the displacement field"), Displacement[Cascade].Num(), Side * Side)
                || !TestEqual(TEXT("read the slopes"), Surface[Cascade].Num(), Side * Side)) return false;
            double Sum = 0.0, SumSquares = 0.0, SlopeSquares = 0.0;
            for (int32 Index = 0; Index < Side * Side; ++Index)
            {
                const double Height = Displacement[Cascade][Index].B.GetFloat();
                Sum += Height;
                SumSquares += Height * Height;
                const FFloat16Color& V = Surface[Cascade][Index];
                SlopeSquares += FMath::Square(double(V.R.GetFloat())) + FMath::Square(double(V.G.GetFloat()));
            }
            constexpr double InvPixels = 1.0 / (Side * Side);
            FieldVariance += SumSquares * InvPixels - FMath::Square(Sum * InvPixels);
            FieldSlope += SlopeSquares * InvPixels;
        }
        TestTrue(FString::Printf(TEXT("transformed significant height at %g m/s"), Winds[Wind]),
            FMath::IsNearlyEqual(4.0 * FMath::Sqrt(FieldVariance), double(Heights[Wind]), 0.1 * Heights[Wind]));
        TestTrue(FString::Printf(TEXT("transformed slope energy at %g m/s"), Winds[Wind]),
            FMath::IsNearlyEqual(FieldSlope, double(Sea.TotalSlopeVariance), 0.15 * Sea.TotalSlopeVariance));
        AddInfo(FString::Printf(TEXT("Wind %g m/s: Hs %.3f m, mean square slope %.4f"),
            Winds[Wind], 4.0 * FMath::Sqrt(FieldVariance), FieldSlope));
        CheckFoam(*this, ReadFoam(Frame, *Film, Seed, Winds[Wind]), Sea);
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
