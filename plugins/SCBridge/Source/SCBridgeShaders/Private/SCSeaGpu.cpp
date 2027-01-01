#include "SCSeaGpu.h"

#include "Engine/TextureRenderTarget2DArray.h"
#include "GlobalShader.h"
#include "Misc/App.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "SCSeaSpectrum.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

#include <cmath>

namespace
{
using namespace SCSeaSpectrum;
constexpr int32 FoamSide = 512;
constexpr float FoamSpacing[] = {0.25f, 2.f};
constexpr int64 FoamStride[] = {1, 4};
constexpr int64 FoamSeedStride[] = {12, 24};
constexpr int64 FoamSeedTicks = 288;
constexpr int32 CausticSide = 256;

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
        SHADER_PARAMETER(uint32, WriteSurface)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, Breaking)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, Surface)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FSCSeaFoamStepCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaFoamStepCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaFoamStepCS, FGlobalShader);

    class FShore : SHADER_PERMUTATION_BOOL("SC_SHORE_MAP");
    using FPermutationDomain = TShaderPermutationDomain<FShore>;

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FIntVector, AnchorCell)
        SHADER_PARAMETER(FVector3f, AnchorOffset)
        SHADER_PARAMETER(FVector3f, Along)
        SHADER_PARAMETER(FVector3f, Across)
        SHADER_PARAMETER(FVector3f, WindDirection)
        SHADER_PARAMETER(FVector4f, SeedWords)
        SHADER_PARAMETER(float, SeaRadiusM)
        SHADER_PARAMETER(float, Wind)
        SHADER_PARAMETER(float, DriftM)
        SHADER_PARAMETER(float, SeedSweep)
        SHADER_PARAMETER(float, PeakOmega)
        SHADER_PARAMETER(FVector2f, Decay)
        SHADER_PARAMETER(FIntPoint, Origin)
        SHADER_PARAMETER(FIntPoint, PreviousOrigin)
        SHADER_PARAMETER(uint32, Level)
        SHADER_PARAMETER(uint32, Reset)
        SHADER_PARAMETER(FVector3f, ShoreOffsetM)
        SHADER_PARAMETER(FVector3f, ShoreAxisX)
        SHADER_PARAMETER(FVector3f, ShoreAxisY)
        SHADER_PARAMETER(FVector2f, ShoreDecay)
        SHADER_PARAMETER(float, ShoreStepM)
        SHADER_PARAMETER(float, ShoreInfluence)
        SHADER_PARAMETER(float, ShoreSeconds)
        SHADER_PARAMETER(float, ShoreHeightM)
        SHADER_PARAMETER(FVector3f, ShoreEyeM)
        SHADER_PARAMETER(float, ShoreLeafPostM)
        SHADER_PARAMETER(FVector4f, ShorePostFades)
        SHADER_PARAMETER(uint32, ShoreSide)
        SHADER_PARAMETER_SAMPLER(SamplerState, FieldSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, Breaking)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, Displacement)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, ShoreDepth)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, FoamMap)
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

class FSCSeaCausticRaysCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaCausticRaysCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaCausticRaysCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FVector3f, SunLocal)
        SHADER_PARAMETER(float, ShoreSeconds)
        SHADER_PARAMETER_SAMPLER(SamplerState, CausticSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<float4>, CausticSurface)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<uint>, RayCounts)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
    }
};

class FSCSeaCausticResolveCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaCausticResolveCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaCausticResolveCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray<uint>, Counts)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Resolved)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
    }
};

class FSCSeaCausticMipsCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSCSeaCausticMipsCS);
    SHADER_USE_PARAMETER_STRUCT(FSCSeaCausticMipsCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_SAMPLER(SamplerState, CausticSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Light)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, CausticOutput)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
    }
};

IMPLEMENT_GLOBAL_SHADER(FSCSeaRowsCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "RowsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaColumnsCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "ColumnsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaBreakingCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "BreakingCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaFineMipsCS, "/Plugin/SCBridge/Private/SCSeaSpectrum.usf", "FineMipsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaFoamStepCS, "/Plugin/SCBridge/Private/SCSeaFoam.usf", "FoamStepCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaCausticRaysCS, "/Plugin/SCBridge/Private/SCSeaCaustics.usf", "CausticRaysCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaCausticResolveCS, "/Plugin/SCBridge/Private/SCSeaCaustics.usf", "CausticResolveCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSCSeaCausticMipsCS, "/Plugin/SCBridge/Private/SCSeaCaustics.usf", "CausticMipsCS", SF_Compute);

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
                bool bWriteCurrent, FRDGTextureRef Displacement,
                FRDGTextureRef Surface, FRDGTextureRef Breaking)
{
    auto* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
    const int32 Bands = bWriteCurrent ? CascadeCount : 2;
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
    Fields->WriteSurface = bWriteCurrent;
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

void AddCaustics(FRDGBuilder& Graph, FRDGTextureRef Surface, FRDGTextureRef Output, uint32 LoopTick, FVector3f Sun)
{
    RDG_EVENT_SCOPE(Graph, "SCSea Caustics");
    const auto* Shaders = GetGlobalShaderMap(GMaxRHIShaderPlatform);
    const FIntPoint Size(CausticSide, CausticSide);
    constexpr auto Flags = TexCreate_ShaderResource | TexCreate_UAV;
    const FRDGTextureRef Counts = Graph.CreateTexture(FRDGTextureDesc::Create2DArray(
        Size, PF_R32_UINT, FClearValueBinding::None, Flags, 4), TEXT("SCSea.CausticCounts"));
    const FRDGTextureRef Light = Graph.CreateTexture(FRDGTextureDesc::Create2D(
        Size, PF_FloatRGBA, FClearValueBinding::None, Flags), TEXT("SCSea.CausticLight"));
    auto* Rays = Graph.AllocParameters<FSCSeaCausticRaysCS::FParameters>();
    Rays->SunLocal = Sun;
    Rays->ShoreSeconds = float(LoopTick) / 60.f;
    Rays->CausticSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap>::GetRHI();
    Rays->CausticSurface = Surface;
    Rays->RayCounts = Graph.CreateUAV(Counts);
    AddClearUAVPass(Graph, Rays->RayCounts, FUintVector4(0, 0, 0, 0));
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Rays"), TShaderMapRef<FSCSeaCausticRaysCS>(Shaders),
        Rays, FIntVector(CausticSide / 4, CausticSide / 4, 1));

    auto* Resolve = Graph.AllocParameters<FSCSeaCausticResolveCS::FParameters>();
    Resolve->Counts = Counts;
    Resolve->Resolved = Graph.CreateUAV(Light);
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Resolve"), TShaderMapRef<FSCSeaCausticResolveCS>(Shaders),
        Resolve, FIntVector(CausticSide / 8, CausticSide / 8, 1));
    FRHICopyTextureInfo Copy;
    Copy.Size = FIntVector(CausticSide, CausticSide, 1);
    Copy.NumSlices = 1;
    AddCopyTexturePass(Graph, Light, Output, Copy);

    auto* Mips = Graph.AllocParameters<FSCSeaCausticMipsCS::FParameters>();
    Mips->CausticSampler = Rays->CausticSampler;
    Mips->Light = Light;
    Mips->CausticOutput = Graph.CreateUAV(Output);
    const int32 Groups = FMath::DivideAndRoundUp(CausticSide / 2 + 2, 8);
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Mips"), TShaderMapRef<FSCSeaCausticMipsCS>(Shaders),
        Mips, FIntVector(Groups, Groups, 1));
    Graph.SetTextureAccessFinal(Output, ERHIAccess::SRVMask);
}

UTextureRenderTarget2DArray* NewTarget(UObject& Owner, int32 Slices, int32 Size = Side)
{
    UTextureRenderTarget2DArray* Texture = NewObject<UTextureRenderTarget2DArray>(&Owner, NAME_None, RF_Transient);
    Texture->bCanCreateUAV = true;
    Texture->bForceLinearGamma = true;
    Texture->Filter = TF_Bilinear;
    Texture->ClearColor = FLinearColor::Transparent;
    Texture->Init(Size, Size, Slices, PF_FloatRGBA);
    Texture->UpdateResourceImmediate(false);
    return Texture;
}
}


namespace
{
struct FFoamStep
{
    int64 Tick = 0;
    int32 Level = 0;
    float DriftM = 0.f;
    FIntPoint Origin;
    FIntPoint PreviousOrigin;
    int32 ElapsedTicks = 0;
    bool bReset = false;
};

int64 FoamTickAtOrBefore(int64 Tick, int64 Stride)
{
    return Tick - (Tick % Stride + Stride) % Stride;
}

uint32 WaveLoopTick(int64 Tick)
{
    return uint32((Tick % PeriodTicks + PeriodTicks) % PeriodTicks);
}

void AddFoamStep(FRDGBuilder& Graph, uint64 Seed, const FSCSeaFoamView& View, const FSCSeaFoamFrame& Frame,
                 const FSeaState& State, const FFoamStep& Step, FRDGTextureRef Breaking,
                 FRDGTextureRef Displacement, FRDGTextureRef Map, FRDGBufferSRVRef Shore)
{
    auto* Pass = Graph.AllocParameters<FSCSeaFoamStepCS::FParameters>();
    Pass->AnchorCell = Frame.AnchorCell;
    Pass->AnchorOffset = Frame.AnchorOffset;
    Pass->Along = Frame.Along;
    Pass->Across = Frame.Across;
    Pass->WindDirection = FVector3f(View.Wind);
    Pass->SeedWords = FVector4f(float(Seed & 65535), float((Seed >> 16) & 65535),
        float((Seed >> 32) & 65535), float(Seed >> 48));
    Pass->SeaRadiusM = float(View.SeaRadiusM);
    Pass->Wind = State.WindMps;
    Pass->DriftM = Step.DriftM;
    const float Seconds = float(Step.ElapsedTicks) / 60.f;
    Pass->SeedSweep = Step.ElapsedTicks > FoamStride[Step.Level] ? Seconds : 0.f;
    Pass->PeakOmega = FMath::Max(0.01f, State.PeakOmega);
    Pass->Decay = FVector2f(FMath::Exp(-Seconds / 0.9f), FMath::Exp(-Seconds / 3.5f));
    Pass->Origin = Step.Origin;
    Pass->PreviousOrigin = Step.PreviousOrigin;
    Pass->Level = Step.Level;
    Pass->Reset = Step.bReset;
    Pass->FieldSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap>::GetRHI();
    Pass->Breaking = Breaking;
    Pass->Displacement = Displacement;
    Pass->FoamMap = Graph.CreateUAV(Map);
    if (Shore)
    {
        const FVector Anchor = (FVector(Frame.AnchorCell) + FVector(Frame.AnchorOffset)) * MeshCellM;
        Pass->ShoreOffsetM = FVector3f(Anchor - View.Shore->CentreM);
        Pass->ShoreAxisX = FVector3f(View.Shore->AxisX);
        Pass->ShoreAxisY = FVector3f(View.Shore->AxisY);
        Pass->ShoreDecay = FVector2f(FMath::Exp(-Seconds / 0.62f), FMath::Exp(-Seconds / 2.8f));
        Pass->ShoreStepM = FSCSeaShorePatch::StepM;
        Pass->ShoreInfluence = View.ShoreInfluence;
        Pass->ShoreSide = FSCSeaShorePatch::Side;
        Pass->ShoreSeconds = float(WaveLoopTick(Step.Tick)) / 60.f;
        Pass->ShoreHeightM = State.SignificantHeightM;
        Pass->ShoreEyeM = FVector3f(View.CameraM - Anchor);
        Pass->ShoreLeafPostM = View.ShoreLeafPostM;
        Pass->ShorePostFades = View.ShorePostFades;
    }
    Pass->ShoreDepth = Shore;
    FSCSeaFoamStepCS::FPermutationDomain Permutation;
    Permutation.Set<FSCSeaFoamStepCS::FShore>(Shore != nullptr);
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("SCSea Foam"),
        TShaderMapRef<FSCSeaFoamStepCS>(GetGlobalShaderMap(GMaxRHIShaderPlatform), Permutation), Pass,
        FIntVector(FoamSide / 8, FoamSide / 8, 1));
}
}

struct FSCSeaGpu::FResources
{
    TStrongObjectPtr<UTextureRenderTarget2DArray> Displacements[2];
    TStrongObjectPtr<UTextureRenderTarget2DArray> Surfaces[2];
    TStrongObjectPtr<UTextureRenderTarget2DArray> Breaking;
    TStrongObjectPtr<UTextureRenderTarget2DArray> Foam;
    TStrongObjectPtr<UTextureRenderTarget2DArray> Caustics;
    decltype(FSCSeaFrame::Caustics) CausticFrame;
    FVector CausticAnchorM = FVector::ZeroVector;
    FVector3f CausticSun = FVector3f::ZeroVector;
    bool bHasCaustics = false;
    uint64 Tick = 0;
    uint64 Seed = 0;
    float Coverage = 0.f;
    FVector4f Spectrum = FVector4f(0.f);
    int32 Current = 0;
    bool bHasWaves = false;
    bool bHasFoam = false;
    int64 FoamEpoch = 0;
    double FoamDriftBase = 0.0;
    FVector FoamAnchorM = FVector::ZeroVector;
    FVector FoamWind = FVector::ZeroVector;
    FVector2d LastCameraPlane = FVector2d::ZeroVector;
    float FoamWindSpeed = 0.f;
    FIntPoint FoamOrigins[2] = {};
    int64 FoamTicks[2] = {};
    FSCSeaFoamFrame FoamFrame;
};

FSCSeaGpu::FSCSeaGpu() = default;
FSCSeaGpu::~FSCSeaGpu() = default;

bool FSCSeaGpu::IsSupported()
{
    return FApp::CanEverRender() && !GUsingNullRHI && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
}

void FSCSeaGpu::Invalidate()
{
    if (Resources) Resources->bHasWaves = false;
    InvalidateFoam();
}

void FSCSeaGpu::InvalidateFoam()
{
    if (Resources) Resources->bHasFoam = false;
}

FSCSeaFrame FSCSeaGpu::Update(UObject& Owner, uint64 Seed, uint64 Tick, const FSeaState& State, const FSCSeaFoamView& View)
{
    check(IsInGameThread());
    if (!IsSupported() || State.Energy <= 0.f)
    {
        Invalidate();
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
        Resources->Breaking.Reset(NewTarget(Owner, CascadeCount));
    }
    FResources& Sea = *Resources;
    const int32 Prev = Sea.Current;
    const uint32 LoopTick = uint32(Tick % PeriodTicks);
    const FVector4f Spectrum(State.PeakOmega, State.LogGamma, State.Energy, State.TailEnergy);
    const bool bNewWaves = !Sea.bHasWaves || Sea.Seed != Seed || Sea.Tick != Tick || Sea.Spectrum != Spectrum;
    const bool bWindJump = FMath::Abs(State.FoamCoverage - Sea.Coverage) > FMath::Max(0.002f, 0.5f * Sea.Coverage);
    const bool bResetWaves = !Sea.bHasWaves || Sea.Seed != Seed || Tick < Sea.Tick || Tick - Sea.Tick > 120 || bWindJump;

    TArray<FFoamStep, TInlineAllocator<40>> Steps;
    const bool bWantFoam = State.WindMps > 4.f && View.SeaRadiusM > 1.0 && View.CameraM.SizeSquared() > 1.0;
    Sea.bHasFoam &= bWantFoam;
    if (bWantFoam)
    {
        if (!Sea.Foam) Sea.Foam.Reset(NewTarget(Owner, 2, FoamSide));
        auto& Frame = Sea.FoamFrame;
        const int64 Now = int64(Tick);
        FVector Delta = View.CameraM - Sea.FoamAnchorM;
        FVector2d CameraPlane(FVector::DotProduct(Delta, FVector(Frame.Along)), FVector::DotProduct(Delta, FVector(Frame.Across)));
        const bool bReseed = !Sea.bHasFoam || bResetWaves || CameraPlane.SizeSquared() > FMath::Square(1024.0)
            || FVector2d::DistSquared(CameraPlane, Sea.LastCameraPlane) > FMath::Square(96.0)
            || FMath::Abs(State.WindMps - Sea.FoamWindSpeed) > 0.5f || FVector::DotProduct(Sea.FoamWind, View.Wind) < 0.998
            || Now - Sea.FoamEpoch > 36000;
        if (bReseed)
        {
            const FVector Up = View.CameraM.GetSafeNormal();
            const FVector Reference = FMath::Abs(Up.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector;
            const FVector Along = (View.Wind - Up * FVector::DotProduct(View.Wind, Up)).GetSafeNormal(
                UE_SMALL_NUMBER, FVector::CrossProduct(Reference, Up).GetSafeNormal());
            Sea.FoamAnchorM = Up * View.SeaRadiusM;
            const FVector Grid = Sea.FoamAnchorM / MeshCellM;
            Frame.AnchorCell = FIntVector(FMath::FloorToInt(Grid.X), FMath::FloorToInt(Grid.Y), FMath::FloorToInt(Grid.Z));
            Frame.AnchorOffset = FVector3f(Grid - FVector(Frame.AnchorCell));
            Frame.Along = FVector3f(Along);
            Frame.Across = FVector3f(FVector::CrossProduct(Up, Along));
            Frame.Texture = Sea.Foam.Get();
            Sea.FoamEpoch = Now;
            Sea.FoamWind = View.Wind;
            Sea.FoamWindSpeed = State.WindMps;
            // Put independently seeded frames on the same physical texel grid.
            const double AbsoluteDrift = double(Now) * Sea.FoamWindSpeed * (0.03 / 60.0);
            Sea.FoamDriftBase = FMath::FloorToDouble(AbsoluteDrift / FoamSpacing[1]) * FoamSpacing[1];
            CameraPlane = FVector2d::ZeroVector;
            for (int32 Level = 0; Level < 2; ++Level)
                Sea.FoamTicks[Level] = FoamTickAtOrBefore(Now, FoamStride[Level]) - FoamSeedTicks;
        }
        else if (State.WindMps != Sea.FoamWindSpeed)
        {
            // Change the drift rate from this tick while keeping the map's current position.
            Sea.FoamDriftBase += double(Now) * (State.WindMps - Sea.FoamWindSpeed) * (0.03 / 60.0);
            Sea.FoamWindSpeed = State.WindMps;
        }

        const double DriftPerTick = (0.03 / 60.0) * Sea.FoamWindSpeed;
        bool ResetLevel[] = {bReseed, bReseed};
        const int64* Stride = bReseed ? FoamSeedStride : FoamStride;
        const int64 First = FMath::Min(Sea.FoamTicks[0] + Stride[0], Sea.FoamTicks[1] + Stride[1]);
        for (int64 StepTick = First; StepTick <= Now; ++StepTick)
        {
            for (int32 Level = 0; Level < 2; ++Level)
            {
                if (StepTick != Sea.FoamTicks[Level] + Stride[Level]) continue;
                const float Drift = float(double(StepTick) * DriftPerTick - Sea.FoamDriftBase);
                const double Spacing = FoamSpacing[Level];
                const FIntPoint Origin(FMath::FloorToInt((CameraPlane.X - Drift) / Spacing) - FoamSide / 2,
                                       FMath::FloorToInt(CameraPlane.Y / Spacing) - FoamSide / 2);
                Steps.Add({StepTick, Level, Drift, Origin, Sea.FoamOrigins[Level], int32(Stride[Level]), ResetLevel[Level]});
                Sea.FoamOrigins[Level] = Origin;
                Sea.FoamTicks[Level] = StepTick;
                ResetLevel[Level] = false;
            }
        }
        Frame.Origins = FVector4f(float(Sea.FoamOrigins[0].X), float(Sea.FoamOrigins[0].Y),
            float(Sea.FoamOrigins[1].X), float(Sea.FoamOrigins[1].Y));
        Frame.DriftM = float(double(Now) * DriftPerTick - Sea.FoamDriftBase);
        Frame.MeanCover = FMath::Min(1.f, 1.30f * State.FoamCoverage);
        Sea.LastCameraPlane = CameraPlane;
        Sea.bHasFoam = true;
    }

    const int32 Next = bNewWaves ? 1 - Prev : Prev;
    const FVector Up = View.CameraM.GetSafeNormal();
    const float SunUp = float(Up | View.Sun);
    const bool bWantCaustics = GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM6 && View.Shore
        && View.Shore->bHasNearShallows && View.SeaRadiusM > 1.0 && State.WindMps > 0.45f
        && FMath::Abs(View.CameraM.Size() - View.SeaRadiusM) < 88.0 && SunUp > 0.2588f && View.DirectSun > 0.01f;
    bool bTraceCaustics = false;
    if (bWantCaustics)
    {
        auto& Frame = Sea.CausticFrame;
        const FVector Site = Up * View.SeaRadiusM;
        if (!Sea.Caustics || FVector::DistSquared(Site, Sea.CausticAnchorM) > FMath::Square(256.0))
        {
            const bool bNewFrame = !Sea.Caustics;
            if (bNewFrame) Sea.Caustics.Reset(NewTarget(Owner, 3, CausticSide));
            const FVector X(Frame.AxisX), Y(Frame.AxisY);
            if (!bNewFrame)
            {
                // Preserve both tile lookups at the new origin before rebasing the split position.
                const FVector Delta = (Site - Sea.CausticAnchorM) / 8.0;
                const double U = Delta | X, V = Delta | Y;
                const auto Wrap = [](double Value) { return float(Value - FMath::FloorToDouble(Value)); };
                Frame.Phases = FVector4f(Wrap(Frame.Phases.X + U), Wrap(Frame.Phases.Y + V),
                    Wrap(Frame.Phases.Z + 0.64 * U - 0.57 * V), Wrap(Frame.Phases.W + 0.57 * U + 0.64 * V));
            }
            Sea.CausticAnchorM = Site;
            const FVector Grid = Site / MeshCellM;
            Frame.Cell = FIntVector(FMath::FloorToInt(Grid.X), FMath::FloorToInt(Grid.Y), FMath::FloorToInt(Grid.Z));
            Frame.Offset = FVector3f(Grid - FVector(Frame.Cell));
            if (bNewFrame || ((X ^ Y) | Up) < 0.999)
            {
                const FVector Reference = FMath::Abs(Up.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector;
                Frame.AxisX = FVector3f((Reference ^ Up).GetSafeNormal());
                Frame.AxisY = FVector3f(Up ^ FVector(Frame.AxisX));
            }
            Frame.Texture = Sea.Caustics.Get();
            Sea.bHasCaustics = false;
        }
        const FVector3f Sun(View.Sun);
        const FVector3f Local(Sun | Frame.AxisX, Sun | Frame.AxisY, Sun | (Frame.AxisX ^ Frame.AxisY));
        bTraceCaustics = !Sea.bHasCaustics || bNewWaves || !Sea.CausticSun.Equals(Local, 0.001f);
        Sea.CausticSun = Local;
        Frame.DirectSun = View.DirectSun;
    }
    Sea.bHasCaustics = bWantCaustics;
    if (bNewWaves || !Steps.IsEmpty() || bTraceCaustics)
    {
        FTextureRenderTargetResource* NextDisplacement = Sea.Displacements[Next]->GameThread_GetRenderTargetResource();
        FTextureRenderTargetResource* NextSurface = Sea.Surfaces[Next]->GameThread_GetRenderTargetResource();
        FTextureRenderTargetResource* BreakingTarget = Sea.Breaking->GameThread_GetRenderTargetResource();
        FTextureRenderTargetResource* FoamTarget = Steps.IsEmpty() ? nullptr : Sea.Foam->GameThread_GetRenderTargetResource();
        FTextureRenderTargetResource* CausticTarget = bTraceCaustics ? Sea.Caustics->GameThread_GetRenderTargetResource() : nullptr;
        const FVector3f CausticSun = Sea.CausticSun;
        const FSCSeaFoamFrame FoamFrame = Sea.FoamFrame;
        ENQUEUE_RENDER_COMMAND(SCSeaTransform)([=, Steps = MoveTemp(Steps)](FRHICommandListImmediate& RHICmdList)
        {
            FRDGBuilder Graph(RHICmdList, RDG_EVENT_NAME("SCSea"));
            FRDGTextureRef Displacement = RegisterExternalTexture(Graph, NextDisplacement->GetRenderTargetTexture(), TEXT("SCSea.Displacement"));
            FRDGTextureRef Surface = RegisterExternalTexture(Graph, NextSurface->GetRenderTargetTexture(), TEXT("SCSea.Surface"));
            FRDGTextureRef Breaking = RegisterExternalTexture(Graph, BreakingTarget->GetRenderTargetTexture(), TEXT("SCSea.Breaking"));
            if (FoamTarget)
            {
                FRDGTextureRef Map = RegisterExternalTexture(Graph, FoamTarget->GetRenderTargetTexture(), TEXT("SCSea.Foam"));
                FRDGBufferSRVRef Shore = nullptr;
                if (View.Shore && View.Shore->DepthExposure.Num() == FMath::Square(FSCSeaShorePatch::Side))
                    Shore = Graph.CreateSRV(CreateStructuredBuffer(Graph, TEXT("SCSea.ShoreDepth"), View.Shore->DepthExposure));
                FRDGTextureRef PastDisplacement = nullptr;
                FRDGTextureRef PastBreaking = nullptr;
                int64 LastPast = TNumericLimits<int64>::Min();
                for (const FFoamStep& Step : Steps)
                {
                    if (Step.Tick == int64(Tick)) break;
                    if (!PastDisplacement)
                    {
                        PastDisplacement = MakeField(Graph, PF_FloatRGBA, TEXT("SCSea.PastDisplacement"));
                        PastBreaking = MakeField(Graph, PF_FloatRGBA, TEXT("SCSea.PastBreaking"));
                    }
                    if (Step.Tick != LastPast)
                    {
                        AddSeaStep(Graph, Seed, WaveLoopTick(Step.Tick), State, false, PastDisplacement, Surface, PastBreaking);
                        LastPast = Step.Tick;
                    }
                    AddFoamStep(Graph, Seed, View, FoamFrame, State, Step, PastBreaking, PastDisplacement, Map, Shore);
                }
                if (bNewWaves) AddSeaStep(Graph, Seed, LoopTick, State, true, Displacement, Surface, Breaking);
                for (const FFoamStep& Step : Steps)
                    if (Step.Tick == int64(Tick)) AddFoamStep(Graph, Seed, View, FoamFrame, State, Step, Breaking, Displacement, Map, Shore);
                Graph.SetTextureAccessFinal(Map, ERHIAccess::SRVMask);
            }
            else if (bNewWaves) AddSeaStep(Graph, Seed, LoopTick, State, true, Displacement, Surface, Breaking);

            if (bNewWaves) AddFineMips(Graph, Surface);
            if (CausticTarget)
            {
                FRDGTextureRef Light = RegisterExternalTexture(Graph, CausticTarget->GetRenderTargetTexture(), TEXT("SCSea.Caustics"));
                AddCaustics(Graph, Surface, Light, LoopTick, CausticSun);
            }
            Graph.SetTextureAccessFinal(Displacement, ERHIAccess::SRVMask);
            Graph.SetTextureAccessFinal(Surface, ERHIAccess::SRVMask);
            Graph.SetTextureAccessFinal(Breaking, ERHIAccess::SRVMask);
            Graph.Execute();
        });
    }

    Sea.Current = Next;
    Sea.Tick = Tick;
    Sea.Seed = Seed;
    Sea.Spectrum = Spectrum;
    Sea.Coverage = State.FoamCoverage;
    Sea.bHasWaves = true;
    return {Sea.Displacements[Next].Get(), Sea.Displacements[bResetWaves ? Next : Prev].Get(), Sea.Surfaces[Next].Get(),
        Sea.Breaking.Get(), Sea.bHasFoam ? Sea.FoamFrame : FSCSeaFoamFrame{},
        Sea.bHasCaustics ? Sea.CausticFrame : decltype(Sea.CausticFrame){}};
}
