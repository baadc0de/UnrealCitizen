#include "SCSeaGpu.h"

#include "Engine/TextureRenderTarget2DArray.h"
#include "GlobalShader.h"
#include "Misc/App.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SCSeaSpectrum.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

#include <cmath>

namespace
{
using namespace SCSeaSpectrum;
constexpr int32 FoamHistoryBands = 2;

class FSCSeaRowsCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaRowsCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaRowsCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FVector4f, Spectrum)
        SHADER_PARAMETER(FUintVector2, BodySeed)
        SHADER_PARAMETER(uint32, LoopTick)
        SHADER_PARAMETER_ARRAY(FVector4f, Twiddles, [Side / 2])
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, RowsA)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float2>, RowsB)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FSCSeaColumnsCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaColumnsCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaColumnsCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_ARRAY(FVector4f, Twiddles, [Side / 2])
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, InputRowsA)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float2>, InputRowsB)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, Displacement)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float2>, Slopes)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FSCSeaBreakingCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaBreakingCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaBreakingCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, DisplacementField)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float2>, SlopeField)
        SHADER_PARAMETER(float, PeakWaveNumber)
        SHADER_PARAMETER(float, HeightDeviation)
        SHADER_PARAMETER(int32, HistorySlot)
        SHADER_PARAMETER(uint32, WriteCurrent)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, Breaking)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, Surface)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FSCSeaFineMipsCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaFineMipsCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaFineMipsCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, FineSurface)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, FineMips)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

IMPLEMENT_GLOBAL_SHADER(FSCSeaRowsCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "RowsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaColumnsCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "ColumnsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaBreakingCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "BreakingCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaFineMipsCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "FineMipsCS", SF_Compute);

const TStaticArray<FVector4f, Side / 2>& TwiddleTable()
{
    static const TStaticArray<FVector4f, Side / 2> Table = [] {
        TStaticArray<FVector4f, Side / 2> Result;
        for (int32 Bin = 0; Bin < Side / 2; ++Bin)
        {
            const double Phase = TwoPi * Bin / Side;
            Result[Bin] = FVector4f(float(std::cos(Phase)), float(std::sin(Phase)), 0.f, 0.f);
        }
        return Result;
    }();
    return Table;
}

FRDGTextureRef MakeField(FRDGBuilder& Graph, EPixelFormat Format, const TCHAR* Name)
{
    return Graph.CreateTexture(FRDGTextureDesc::Create2DArray(FIntPoint(Side, Side), Format,
        FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV, CascadeCount), Name);
}

void AddSeaStep(FRDGBuilder& Graph, uint64 Seed, uint32 Tick, const FSeaState& State,
                int32 HistorySlot, bool bWriteCurrent, FRDGTextureRef Displacement,
                FRDGTextureRef Surface, FRDGTextureRef Breaking)
{
    auto* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
    const int32 Bands = bWriteCurrent ? CascadeCount : FoamHistoryBands;
    const auto& Twiddles = TwiddleTable();
    FRDGTextureRef RowsA = MakeField(Graph, PF_A32B32G32R32F, TEXT("SCSea.RowsA"));
    FRDGTextureRef RowsB = MakeField(Graph, PF_G32R32F, TEXT("SCSea.RowsB"));
    FRDGTextureRef Slopes = MakeField(Graph, PF_G16R16F, TEXT("SCSea.Slopes"));

    auto* Rows = Graph.AllocParameters<FSCSeaRowsCS::FParameters>();
    Rows->Spectrum = FVector4f(State.PeakOmega, State.LogGamma, State.Energy, State.TailEnergy);
    Rows->BodySeed = FUintVector2(uint32(Seed), uint32(Seed >> 32));
    Rows->LoopTick = Tick;
    for (int32 Bin = 0; Bin < Side / 2; ++Bin) Rows->Twiddles[Bin] = Twiddles[Bin];
    Rows->RowsA = Graph.CreateUAV(RowsA);
    Rows->RowsB = Graph.CreateUAV(RowsB);
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("SCSea Rows"), TShaderMapRef<FSCSeaRowsCS>(ShaderMap),
        Rows, FIntVector(1, Side, Bands));

    auto* Columns = Graph.AllocParameters<FSCSeaColumnsCS::FParameters>();
    for (int32 Bin = 0; Bin < Side / 2; ++Bin) Columns->Twiddles[Bin] = Twiddles[Bin];
    Columns->InputRowsA = RowsA;
    Columns->InputRowsB = RowsB;
    Columns->Displacement = Graph.CreateUAV(Displacement);
    Columns->Slopes = Graph.CreateUAV(Slopes);
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("SCSea Columns"), TShaderMapRef<FSCSeaColumnsCS>(ShaderMap),
        Columns, FIntVector(1, Side, Bands));

    auto* Fields = Graph.AllocParameters<FSCSeaBreakingCS::FParameters>();
    Fields->DisplacementField = Displacement;
    Fields->SlopeField = Slopes;
    Fields->PeakWaveNumber = FMath::Square(State.PeakOmega) / float(Gravity);
    Fields->HeightDeviation = 0.25f * State.SignificantHeightM;
    Fields->HistorySlot = HistorySlot;
    Fields->WriteCurrent = bWriteCurrent;
    Fields->Breaking = Graph.CreateUAV(Breaking);
    Fields->Surface = Graph.CreateUAV(Surface);
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("SCSea Breaking"), TShaderMapRef<FSCSeaBreakingCS>(ShaderMap),
        Fields, FIntVector(Side / 8, Side / 8, Bands));
}

void AddFineMips(FRDGBuilder& Graph, FRDGTextureRef Surface)
{
    FRDGTextureRef Mips = Graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(Side, Side), PF_FloatRGBA,
        FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("SCSea.FineMips"));
    auto* Pass = Graph.AllocParameters<FSCSeaFineMipsCS::FParameters>();
    Pass->FineSurface = Surface;
    Pass->FineMips = Graph.CreateUAV(Mips);
    TShaderMapRef<FSCSeaFineMipsCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("SCSea Fine Mips"), Shader, Pass, FIntVector(Side / 16, Side / 16, 1));
    FRHICopyTextureInfo Copy;
    Copy.DestSliceIndex = CascadeCount;
    Copy.Size = FIntVector(Side, Side, 1);
    AddCopyTexturePass(Graph, Mips, Surface, Copy);
}

UTextureRenderTarget2DArray* NewTarget(UObject& Owner, int32 Slices)
{
    UTextureRenderTarget2DArray* Texture = NewObject<UTextureRenderTarget2DArray>(&Owner, NAME_None, RF_Transient);
    Texture->bCanCreateUAV = true;
    Texture->bForceLinearGamma = true;
    Texture->Filter = TF_Bilinear;
    Texture->ClearColor = FLinearColor::Transparent;
    Texture->Init(Side, Side, Slices, PF_FloatRGBA);
    Texture->UpdateResourceImmediate(false);
    return Texture;
}
}

struct FSCSeaGpu::FResources
{
    TStrongObjectPtr<UTextureRenderTarget2DArray> Displacements[2];
    TStrongObjectPtr<UTextureRenderTarget2DArray> Surfaces[2];
    TStrongObjectPtr<UTextureRenderTarget2DArray> Breaking;
    uint64 Tick = 0;
    uint64 Seed = 0;
    float Coverage = 0.f;
    FVector4f Spectrum = FVector4f(0.f);
    int32 Current = 0;
    bool bHasHistory = false;
};

FSCSeaGpu::FSCSeaGpu() = default;
FSCSeaGpu::~FSCSeaGpu() = default;

bool FSCSeaGpu::IsSupported()
{
    return FApp::CanEverRender() && !GUsingNullRHI && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
}

void FSCSeaGpu::InvalidateHistory()
{
    if (Resources) Resources->bHasHistory = false;
}

FSCSeaFrame FSCSeaGpu::Update(UObject& Owner, uint64 Seed, uint64 Tick, const FSeaState& State)
{
    check(IsInGameThread());
    if (!IsSupported() || State.Energy <= 0.f)
    {
        InvalidateHistory();
        return {};
    }
    if (!Resources)
    {
        Resources = MakeUnique<FResources>();
        for (int32 Buffer = 0; Buffer < 2; ++Buffer)
        {
            Resources->Displacements[Buffer].Reset(NewTarget(Owner, CascadeCount));
            Resources->Surfaces[Buffer].Reset(NewTarget(Owner, CascadeCount + 1));
        }
        Resources->Breaking.Reset(NewTarget(Owner, FoamHistoryBands * FoamHistorySlots + CascadeCount));
    }
    FResources& Sea = *Resources;
    const int32 Prev = Sea.Current;
    const uint64 FoamTick = Tick / FoamStepTicks;
    const int32 FoamSlot = int32(FoamTick % FoamHistorySlots);
    const uint32 LoopTick = uint32(Tick % PeriodTicks);
    const float FoamTime = float(LoopTick) / 60.f;
    const FVector4f Spectrum(State.PeakOmega, State.LogGamma, State.Energy, State.TailEnergy);
    if (Sea.bHasHistory && Sea.Seed == Seed && Sea.Tick == Tick && Sea.Spectrum == Spectrum)
        return {Sea.Displacements[Prev].Get(), Sea.Displacements[Prev].Get(), Sea.Surfaces[Prev].Get(),
            Sea.Breaking.Get(), FoamSlot, FoamTime};

    const int32 Next = 1 - Prev;
    const bool bWindJump = FMath::Abs(State.FoamCoverage - Sea.Coverage) > FMath::Max(0.002f, 0.5f * Sea.Coverage);
    const bool bReset = !Sea.bHasHistory || Sea.Seed != Seed || Tick < Sea.Tick || Tick - Sea.Tick > 120 || bWindJump;
    const int32 FoamSteps = bReset ? FoamHistorySlots : int32(FoamTick - Sea.Tick / FoamStepTicks);
    FTextureRenderTargetResource* NextDisplacement = Sea.Displacements[Next]->GameThread_GetRenderTargetResource();
    FTextureRenderTargetResource* NextSurface = Sea.Surfaces[Next]->GameThread_GetRenderTargetResource();
    FTextureRenderTargetResource* BreakingTarget = Sea.Breaking->GameThread_GetRenderTargetResource();
    ENQUEUE_RENDER_COMMAND(SCSeaTransform)([=](FRHICommandListImmediate& RHICmdList)
    {
        FRDGBuilder Graph(RHICmdList, RDG_EVENT_NAME("SCSea"));
        FRDGTextureRef Displacement = RegisterExternalTexture(Graph, NextDisplacement->GetRenderTargetTexture(), TEXT("SCSea.Displacement"));
        FRDGTextureRef Surface = RegisterExternalTexture(Graph, NextSurface->GetRenderTargetTexture(), TEXT("SCSea.Surface"));
        FRDGTextureRef Breaking = RegisterExternalTexture(Graph, BreakingTarget->GetRenderTargetTexture(), TEXT("SCSea.Breaking"));

        const uint32 LastFoamTick = LoopTick - LoopTick % FoamStepTicks;
        const bool bFinalIsFoamStep = FoamSteps > 0 && LastFoamTick == LoopTick;
        const int32 Intermediates = FoamSteps - int32(bFinalIsFoamStep);
        if (Intermediates > 0)
        {
            // Save simultaneous deformation at canonical ticks. The material combines the cascades before breaking.
            FRDGTextureRef StepDisplacement = MakeField(Graph, PF_FloatRGBA, TEXT("SCSea.StepDisplacement"));
            FRDGTextureRef StepSurface = MakeField(Graph, PF_FloatRGBA, TEXT("SCSea.StepSurface"));
            for (int32 Step = FoamSteps - 1; Step >= int32(bFinalIsFoamStep); --Step)
            {
                const uint32 Past = (LastFoamTick + PeriodTicks - Step * FoamStepTicks) % PeriodTicks;
                const int32 Slot = (FoamSlot + FoamHistorySlots - Step) % FoamHistorySlots;
                AddSeaStep(Graph, Seed, Past, State, Slot, false, StepDisplacement, StepSurface, Breaking);
            }
        }
        AddSeaStep(Graph, Seed, LoopTick, State, bFinalIsFoamStep ? FoamSlot : INDEX_NONE, true,
            Displacement, Surface, Breaking);
        AddFineMips(Graph, Surface);
        Graph.SetTextureAccessFinal(Displacement, ERHIAccess::SRVMask);
        Graph.SetTextureAccessFinal(Surface, ERHIAccess::SRVMask);
        Graph.SetTextureAccessFinal(Breaking, ERHIAccess::SRVMask);
        Graph.Execute();
    });

    Sea.Current = Next;
    Sea.Tick = Tick;
    Sea.Seed = Seed;
    Sea.Spectrum = Spectrum;
    Sea.Coverage = State.FoamCoverage;
    Sea.bHasHistory = true;
    return {Sea.Displacements[Next].Get(), Sea.Displacements[bReset ? Next : Prev].Get(), Sea.Surfaces[Next].Get(),
        Sea.Breaking.Get(), FoamSlot, FoamTime};
}
