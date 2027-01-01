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
#include "SCSeaShore.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif

namespace
{
constexpr int32 ProbeSide = 512;
const FSCSeaFoamView ProbeView{FVector(0, 0, 1000002), FVector::ForwardVector, 1000000.0};

class FSCSeaFoamProbeCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaFoamProbeCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaFoamProbeCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FVector4f, Origins)
        SHADER_PARAMETER(float, DriftM)
        SHADER_PARAMETER(float, MeanCover)
        SHADER_PARAMETER(float, SwellSigma)
        SHADER_PARAMETER(uint32, ShoreProbe)
        SHADER_PARAMETER_SAMPLER(SamplerState, FieldSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, Map)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, Breaking)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Film)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Result)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

IMPLEMENT_GLOBAL_SHADER(FSCSeaFoamProbeCS, "/Plugin/SCBridge/Private/SCSeaFoamProbe.usf", "FoamProbeCS", SF_Compute);

TArray<FFloat16Color> ReadFoam(const FSCSeaFrame& Frame, const UTexture2D& Film, const SCSeaSpectrum::FSeaState& State,
                              bool bShoreProbe = false)
{
    TArray<FFloat16Color> Pixels;
    const FTextureRenderTargetResource* Map = Frame.Foam.Texture->GameThread_GetRenderTargetResource();
    const FTextureRenderTargetResource* Breaking = Frame.Breaking->GameThread_GetRenderTargetResource();
    const FTextureResource* FilmResource = Film.GetResource();
    ENQUEUE_RENDER_COMMAND(SCSeaReadFoam)([=, &Pixels](FRHICommandListImmediate& RHICmdList)
    {
        FRDGBuilder Graph(RHICmdList);
        const FRDGTextureRef Output = Graph.CreateTexture(FRDGTextureDesc::Create2D(
            FIntPoint(ProbeSide, ProbeSide), PF_FloatRGBA, FClearValueBinding::None,
            TexCreate_ShaderResource | TexCreate_UAV), TEXT("SCSea.FoamProbe"));
        auto* Pass = Graph.AllocParameters<FSCSeaFoamProbeCS::FParameters>();
        Pass->Origins = Frame.Foam.Origins;
        Pass->MeanCover = Frame.Foam.MeanCover;
        Pass->DriftM = Frame.Foam.DriftM;
        Pass->SwellSigma = FMath::Max(0.025f, 1.2f * FMath::Sqrt(State.BandSlopeVariance.X));
        Pass->ShoreProbe = bShoreProbe;
        Pass->FieldSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap>::GetRHI();
        Pass->Map = RegisterExternalTexture(Graph, Map->GetRenderTargetTexture(), TEXT("SCSea.FoamProbeMap"));
        Pass->Breaking = RegisterExternalTexture(Graph, Breaking->GetRenderTargetTexture(), TEXT("SCSea.FoamProbeBreaking"));
        Pass->Film = RegisterExternalTexture(Graph, FilmResource->TextureRHI, TEXT("SCSea.FoamFilm"));
        Pass->Result = Graph.CreateUAV(Output);
        FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("SCSea Foam Probe"),
            TShaderMapRef<FSCSeaFoamProbeCS>(GetGlobalShaderMap(GMaxRHIShaderPlatform)), Pass,
            FIntVector(ProbeSide / 8, ProbeSide / 8, 1));
        TRefCountPtr<IPooledRenderTarget> Readback;
        Graph.QueueTextureExtraction(Output, &Readback);
        Graph.Execute();
        RHICmdList.ReadSurfaceFloatData(Readback->GetRHI(), FIntRect(0, 0, ProbeSide, ProbeSide), Pixels, CubeFace_PosX, 0, 0);
    });
    FlushRenderingCommands();
    return Pixels;
}

void CheckShoreFoam(FAutomationTestBase& Test, uint64 Seed, uint64 Tick, const UTexture2D& Film)
{
    FSCSeaFoamView View = ProbeView;
    auto Patch = MakeShared<FSCSeaShorePatch>();
    Patch->CentreM = FVector(0, 0, View.SeaRadiusM);
    Patch->SampleDepth([](float X, float, float& Depth) { Depth = X * 0.03f; return true; });
    View.Shore = Patch;
    View.Sun = FVector(0.54, 0.0, 0.84).GetSafeNormal();
    FSCSeaGpu GPU;
    const SCSeaSpectrum::FSeaState State(10.f);
    const FSCSeaFrame Frame = GPU.Update(*GetTransientPackage(), Seed, Tick, State, View);
    if (!Test.TestNotNull(TEXT("allocate the shoreline foam map"), Frame.Foam.Texture)) return;
    const auto Pixels = ReadFoam(Frame, Film, State, true);
    if (!Test.TestEqual(TEXT("read the coastal history"), Pixels.Num(), ProbeSide * ProbeSide)) return;
    if (Test.TestNotNull(TEXT("sunlit shallows produce a ray density map"), Frame.Caustics.Texture))
    {
        TArray<FFloat16Color> Light;
        const auto* Target = Frame.Caustics.Texture->GameThread_GetRenderTargetResource();
        const int32 Size = Frame.Caustics.Texture->SizeX;
        ENQUEUE_RENDER_COMMAND(SCSeaReadCaustics)([Target, Size, &Light](FRHICommandListImmediate& RHICmdList)
        {
            RHICmdList.ReadSurfaceFloatData(Target->GetRenderTargetTexture(), FIntRect(0, 0, Size, Size),
                Light, CubeFace_PosX, 0, 0);
        });
        FlushRenderingCommands();
        if (Test.TestEqual(TEXT("read every caustic texel"), Light.Num(), Size * Size))
        {
            FVector4d Sum(0.0, 0.0, 0.0, 0.0);
            float Min = 1.f, Max = 1.f;
            for (const FFloat16Color& Texel : Light)
            {
                Sum += FVector4d(Texel.R.GetFloat(), Texel.G.GetFloat(), Texel.B.GetFloat(), Texel.A.GetFloat());
                Min = FMath::Min(Min, Texel.G.GetFloat());
                Max = FMath::Max(Max, Texel.G.GetFloat());
            }
            const FVector4d Mean = Sum / double(Light.Num());
            Test.TestTrue(TEXT("the rays conserve light at every depth"), Mean.Equals(FVector4d(1.0, 1.0, 1.0, 1.0), 0.05));
            Test.TestTrue(TEXT("the rays concentrate light at 30 centimetres"), Min < 0.8f && Max > 2.5f);
        }
        const FVector Bed(258.7, -13.1, View.SeaRadiusM - 0.32);
        const auto PhaseAt = [&Bed](const FSCSeaFrame& Sea)
        {
            const auto& Caustics = Sea.Caustics;
            const FVector Offset = (Bed - 256.0 * (FVector(Caustics.Cell) + FVector(Caustics.Offset))) / 8.0;
            const double U = Offset | FVector(Caustics.AxisX), V = Offset | FVector(Caustics.AxisY);
            return FVector4d(U + Caustics.Phases.X, V + Caustics.Phases.Y,
                0.64 * U - 0.57 * V + Caustics.Phases.Z, 0.57 * U + 0.64 * V + Caustics.Phases.W);
        };
        FSCSeaFoamView Walk = View;
        Walk.CameraM = FVector(255.0, 0.0, View.SeaRadiusM).GetSafeNormal() * View.CameraM.Size();
        const FVector4d Before = PhaseAt(GPU.Update(*GetTransientPackage(), Seed, Tick, State, Walk));
        Walk.CameraM = FVector(257.0, 0.0, View.SeaRadiusM).GetSafeNormal() * View.CameraM.Size();
        const FVector4d After = PhaseAt(GPU.Update(*GetTransientPackage(), Seed, Tick, State, Walk));
        const FVector4d Shift = After - Before;
        for (const double Phase : {Shift.X, Shift.Y, Shift.Z, Shift.W})
            Test.TestTrue(TEXT("both caustic lookups keep their phase across a rebase"),
                FMath::Abs(Phase - FMath::RoundToDouble(Phase)) < 1e-4);
    }
    View.Sun = FVector::ForwardVector;
    Test.TestNull(TEXT("the caustic map is inactive with the sun on the horizon"),
        GPU.Update(*GetTransientPackage(), Seed, Tick, State, View).Caustics.Texture);
    float Breaker = 0.f, Dry = 0.f, GlintError = 0.f, FreshBirth = 0.f, LastBirthPhase = 0.f;
    for (int32 I = 0; I < Pixels.Num(); ++I)
    {
        const int32 X = I % ProbeSide;
        if (X > 280 && X < 460) Breaker = FMath::Max(Breaker, Pixels[I].R.GetFloat());
        if (X < 200) Dry = FMath::Max(Dry, Pixels[I].R.GetFloat());
        GlintError = FMath::Max(GlintError, FMath::Abs(Pixels[I].G.GetFloat() - 1.f));
        if (Pixels[I].A.GetFloat() > 0.001f)
        {
            FreshBirth = FMath::Max(FreshBirth, Pixels[I].A.GetFloat());
            LastBirthPhase = FMath::Max(LastBirthPhase, Pixels[I].B.GetFloat());
        }
    }
    Test.TestTrue(TEXT("breakers leave persistent foam in the shore band"), Breaker > 0.12f);
    Test.TestEqual(TEXT("no foam is born on dry ground in the clipmap"), Dry, 0.f);
    Test.TestEqual(TEXT("glitter gives its mean at a large footprint"), GlintError, 0.f);
    Test.TestTrue(TEXT("BirthAtShore deposits foam on the breaking front"), FreshBirth > 0.12f && LastBirthPhase < 0.28f);
    for (const FIntPoint P : {FIntPoint(17, 127), FIntPoint(312, 212), FIntPoint(497, 425)})
    {
        const FVector3f At((P.X + 0.5f - 256.f) * 0.25f, (P.Y + 0.5f - 256.f) * 0.25f, (3906 & 31) * 256.f);
        if (FVector2f(At.X, At.Y).Size() >= 70.f) continue;
        const float CPU = SCSeaShore::BreakerPhase(At, 87.25f, 0.65f, 0.03f, 1.8f);
        const float GPUPhase = Pixels[P.Y * ProbeSide + P.X].B.GetFloat();
        const float Difference = FMath::Abs(CPU - GPUPhase);
        Test.TestTrue(TEXT("BirthAtShore uses the rendered breaker phase"), FMath::Min(Difference, 1.f - Difference) < 0.001f);
    }
}

void CheckFoam(FAutomationTestBase& Test, const TArray<FFloat16Color>& Pixels, const SCSeaSpectrum::FSeaState& State)
{
    if (!Test.TestEqual(TEXT("read the shaded foam map"), Pixels.Num(), ProbeSide * ProbeSide)) return;
    double Map = 0.0, Far = 0.0, Wide = 0.0, WideSquared = 0.0;
    for (const FFloat16Color& Pixel : Pixels)
    {
        Map += Pixel.R.GetFloat();
        Far += Pixel.G.GetFloat();
        const double WideCover = Pixel.A.GetFloat();
        Wide += WideCover;
        WideSquared += WideCover * WideCover;
    }
    Map /= Pixels.Num();
    Far /= Pixels.Num();
    Test.AddInfo(FString::Printf(TEXT("Wind %g m/s: map foam %.2f%%, beyond the map %.2f%%"), State.WindMps, 100.0 * Map, 100.0 * Far));
    if (State.WindMps >= 18.f)
    {
        Test.TestTrue(TEXT("storm foam covers 8 to 10 percent inside and outside the map"),
            Map >= 0.08 && Map <= 0.10 && Far >= 0.08 && Far <= 0.10);
        const double WideVariance = WideSquared / Pixels.Num() - FMath::Square(Wide / Pixels.Num());
        Test.TestTrue(TEXT("the far film breaks up a resolved constant swell patch"), WideVariance > 0.0025);
    }
    else if (State.WindMps >= 12.f)
        Test.TestTrue(TEXT("strong breeze foam covers 2 to 3 percent inside and outside the map"),
            Map >= 0.02 && Map <= 0.03 && Far >= 0.02 && Far <= 0.03);
    Test.TestTrue(TEXT("distant cover agrees with the clipmap within two percentage points"), FMath::Abs(Map - Far) < 0.02);
}

void CheckFoamMotion(FAutomationTestBase& Test, uint64 Seed, uint64 Tick, const SCSeaSpectrum::FSeaState& State,
                     const UTexture2D& Film, const TArray<FFloat16Color>& Cold)
{
    if (Cold.Num() != ProbeSide * ProbeSide) return;
    FSCSeaGpu Stepped, Shifted;
    UObject& Owner = *GetTransientPackage();
    constexpr int32 ElapsedTicks = 48;
    Stepped.Update(Owner, Seed, Tick - ElapsedTicks, State, ProbeView);
    Shifted.Update(Owner, Seed, Tick - ElapsedTicks, State, ProbeView);
    FSCSeaFrame Step;
    for (uint64 T = Tick - ElapsedTicks + 12; T <= Tick; T += 12)
        Step = Stepped.Update(Owner, Seed, T, State, ProbeView);
    FSCSeaFoamView Moved = ProbeView;
    Moved.CameraM += FVector(8, -16, 0);
    const FSCSeaFrame Shift = Shifted.Update(Owner, Seed, Tick, State, Moved);
    const auto Normal = ReadFoam(Step, Film, State);
    const auto MovedPixels = ReadFoam(Shift, Film, State);
    if (Normal.Num() != Cold.Num() || MovedPixels.Num() != Cold.Num())
    {
        Test.AddError(TEXT("read both stepped foam maps"));
        return;
    }
    CheckFoam(Test, Normal, State);
    double SeedDifference = 0.0;
    float ShiftDifference = 0.f;
    for (int32 Index = 0; Index < Cold.Num(); ++Index)
    {
        SeedDifference += FMath::Abs(Normal[Index].B.GetFloat() - Cold[Index].B.GetFloat());
        ShiftDifference = FMath::Max(ShiftDifference,
            FMath::Abs(Normal[Index].B.GetFloat() - MovedPixels[Index].B.GetFloat()));
    }
    SeedDifference /= Cold.Num();
    Test.AddInfo(FString::Printf(TEXT("Foam seed mean absolute difference %.4f, toroidal overlap max difference %.4f"),
        SeedDifference, ShiftDifference));
    Test.TestTrue(TEXT("a cold seed agrees with a stepped map"), SeedDifference < 0.035);
    Test.TestTrue(TEXT("integer scrolling preserves overlapping foam"), ShiftDifference < 0.001f);

    FSCSeaFoamFrame Ramp;
    for (const float Wind : {18.25f, 18.5f, 18.75f})
        Ramp = Stepped.Update(Owner, Seed, Tick, SCSeaSpectrum::FSeaState(Wind), ProbeView).Foam;
    Test.TestTrue(TEXT("a continuous wind ramp keeps the foam frame in place"),
        Ramp.Origins == Step.Foam.Origins && FMath::IsNearlyEqual(Ramp.DriftM, Step.Foam.DriftM, 1e-4f));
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
    constexpr int32 FieldSide = SCSeaSpectrum::Side;
    const FIntPoint Grid(FMath::FloorToInt(UV.X * FieldSide), FMath::FloorToInt(UV.Y * FieldSide));
    const float X = float(UV.X * FieldSide - Grid.X);
    const float Y = float(UV.Y * FieldSide - Grid.Y);
    const auto At = [&Field](int32 U, int32 V) {
        const FFloat16Color& H = Field[(V & (FieldSide - 1)) * FieldSide + (U & (FieldSide - 1))];
        return FLinearColor(H.R.GetFloat(), H.G.GetFloat(), H.B.GetFloat(), H.A.GetFloat());
    };
    return FMath::Lerp(FMath::Lerp(At(Grid.X, Grid.Y), At(Grid.X + 1, Grid.Y), X),
        FMath::Lerp(At(Grid.X, Grid.Y + 1), At(Grid.X + 1, Grid.Y + 1), X), Y);
}
}

namespace
{
constexpr uint64 ProbeSeed = 0xcdf58e07b2a34af1ull;
constexpr uint64 ProbeTick = 731;
constexpr float Winds[] = {3.f, 8.f, 12.f, 18.f};
constexpr float Heights[] = {0.193f, 1.37f, 3.08f, 5.04f};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeaSpectrumTest, "SCBridge.Planet.SeaSpectrum",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCSeaSpectrumTest::RunTest(const FString& Parameters)
{
    using namespace SCSeaSpectrum;
    constexpr uint64 Seed = ProbeSeed;
    constexpr uint64 Tick = ProbeTick;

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeaSpectrumGpuTest, "SCBridge.Planet.SeaSpectrumGpu",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FSCSeaSpectrumGpuTest::RunTest(const FString& Parameters)
{
    using namespace SCSeaSpectrum;
    if (!TestTrue(TEXT("the sea compute shaders need a supported RHI"), FSCSeaGpu::IsSupported())) return false;
    UTexture2D* Film = LoadObject<UTexture2D>(nullptr, TEXT("/SCBridge/Materials/Textures/T_SC_SeaFoam.T_SC_SeaFoam"));
    if (!TestNotNull(TEXT("load the ranked bubble film"), Film)) return false;
#if WITH_EDITOR
    FTextureCompilingManager::Get().FinishCompilation({Film});
#endif
    constexpr uint64 Seed = ProbeSeed;
    constexpr uint64 Tick = ProbeTick;
    CheckShoreFoam(*this, Seed, Tick, *Film);
    for (int32 Wind = 0; Wind < UE_ARRAY_COUNT(Winds); ++Wind)
    {
        const FSeaState Sea(Winds[Wind]);
        FSCSeaGpu Gpu;
        const FSCSeaFrame Frame = Gpu.Update(*GetTransientPackage(), Seed, Tick, Sea, ProbeView);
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
        if (Winds[Wind] <= 4.f)
            TestNull(TEXT("calm sea does not allocate or step foam"), Frame.Foam.Texture);
        else if (TestNotNull(TEXT("allocate the foam clipmap"), Frame.Foam.Texture))
        {
            const auto Pixels = ReadFoam(Frame, *Film, Sea);
            CheckFoam(*this, Pixels, Sea);
            if (Winds[Wind] >= 18.f) CheckFoamMotion(*this, Seed, Tick, Sea, *Film, Pixels);
        }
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

    return true;
}
#endif
