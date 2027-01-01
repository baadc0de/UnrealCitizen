// FSCSkyShelter: snapped top-down orthographic sky-openness height capture, exterior/canopy M_SC_Glass
// capture-only depth proxies, MPC_SCWeather parameter push and the sc.Weather.ShelterView debug overlay (WP-Y6 PR 1).
#include "SCSkyShelter.h"
#include "SCDirt.h"
#include "SCLook.h"
#include "SCSkyPrecip.h"
#include "SCMaterialBuilder.h"
#include "SCMeshes.h"
#include "SCRigComponent.h"
#include "SCSky.h"
#include "SCVehicle.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Math/RotationMatrix.h"
#include "ShowFlags/LightingShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialDomain.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionNormalize.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionSubstrateEngineTypes.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionBuildData.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCSkyShelter, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarShelterView(
    TEXT("sc.Weather.ShelterView"), 0,
    TEXT("Overlay the sky-openness shelter map over the scene (1 = sheltered red, open cyan; 0 = off)."),
    ECVF_Default);

TAutoConsoleVariable<int32> CVarShelterEveryFrame(
    TEXT("sc.Weather.ShelterCaptureEveryFrame"), 0,
    TEXT("Diagnostics only: force shelter depth capture every frame for ProfileGPU timing (0 = event-driven default)."),
    ECVF_Default);

// Scalar and vector names in MPC_SCWeather (shared across WP-Y6 PRs 1..4).
constexpr const TCHAR* ScalarNames[] = {
    TEXT("ShelterActive"), TEXT("ShelterInvWidth"), TEXT("ShelterTopOffset"), TEXT("ShelterSpan"), TEXT("ShelterBias"),
    TEXT("Wetness"), TEXT("Drying"), TEXT("RainIntensity"), TEXT("SnowAmount"), TEXT("SnowIntensity"), TEXT("WeatherTime"),
    TEXT("PuddleRoughnessFloor"),
};
constexpr const TCHAR* VectorNames[] = {
    TEXT("ShelterOriginHi"), TEXT("ShelterOriginLo"), TEXT("ShelterRight"), TEXT("ShelterForward"), TEXT("ShelterUp"),
    TEXT("WeatherWind"), TEXT("WeatherCamVel"), TEXT("WeatherSkyAmbient"),
};

// Session wetness override (sc.Weather.Wetness <0..1|auto>) and active shelter instances notified on change.
TOptional<float> GWetnessOverride;
TArray<FSCSkyShelter*> GActiveShelters;

int32 EffectiveReflectionQuality()
{
    const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.ReflectionQuality"));
    return Var ? Var->GetInt() : 3;
}

FAutoConsoleCommand GWetnessCmd(
    TEXT("sc.Weather.Wetness"),
    TEXT("sc.Weather.Wetness [0..1|auto]: show or force surface wetness in Outdoors (auto restores weather ramp)."),
    FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) {
        if (Args.IsValidIndex(0))
        {
            const FString& Arg = Args[0];
            if (Arg.Equals(TEXT("auto"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("off"), ESearchCase::IgnoreCase) ||
                Arg.Equals(TEXT("reset"), ESearchCase::IgnoreCase) || FCString::Atof(*Arg) < 0.f)
                FSCSkyShelter::SetWetnessOverride({});
            else
                FSCSkyShelter::SetWetnessOverride(FMath::Clamp(FCString::Atof(*Arg), 0.f, 1.f));
        }
        const float Effective = FSCSkyShelter::GetReportedWetness();
        const float Floor = FSCSkyShelter::ComputePuddleRoughnessFloor(EffectiveReflectionQuality(), false);
        const FString OverrideStr = GWetnessOverride.IsSet() ? FString::Printf(TEXT("%.3f"), *GWetnessOverride) : TEXT("auto");
        UE_LOGF(LogSCSkyShelter, Display, "WEATHER_WETNESS wetness=%.3f override=%ls reflection_quality=%d puddle_floor=%.3f",
                Effective, *OverrideStr, EffectiveReflectionQuality(), Floor);
    }));

// Game-thread list of live canopy depth proxies so other scene captures exclude them in O(proxies).
TArray<TWeakObjectPtr<UPrimitiveComponent>> GLiveShelterProxies;

void RegisterShelterProxy(UPrimitiveComponent* Proxy)
{
    GLiveShelterProxies.RemoveAllSwap([](const TWeakObjectPtr<UPrimitiveComponent>& P) { return !P.IsValid(); });
    if (Proxy) GLiveShelterProxies.AddUnique(Proxy);
}

void UnregisterShelterProxy(UPrimitiveComponent* Proxy)
{
    GLiveShelterProxies.RemoveAllSwap([Proxy](const TWeakObjectPtr<UPrimitiveComponent>& P) { return !P.IsValid() || P.Get() == Proxy; });
}

UMaterialParameterCollection* LoadWeatherMpc()
{
    return LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

UTextureRenderTarget2D* LoadShelterRenderTarget()
{
    return LoadObject<UTextureRenderTarget2D>(nullptr, FSCSkyShelter::RenderTargetPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

UMaterialInterface* LoadShelterDebugMaterial()
{
    return LoadObject<UMaterialInterface>(nullptr, FSCSkyShelter::DebugMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

uint64 HashCombine64(uint64 A, uint64 B)
{
    A ^= B + 0x9e3779b97f4a7c15ULL + (A << 6) + (A >> 2);
    return A;
}

uint64 QuantizeTexel(double V)
{
    return uint64(FMath::FloorToInt64(V / FSCSkyShelter::TexelCm + 0.5));
}

bool SphereOverlapsWindow(const FBoxSphereBounds& Bounds, const FSCSkyShelterBasis& Window)
{
    const FVector Rel = Bounds.Origin - Window.Origin;
    const double R = double(Bounds.SphereRadius);
    const double HalfW = double(Window.WidthCm) * 0.5 + R;
    if (FMath::Abs(Rel | Window.Right) > HalfW || FMath::Abs(Rel | Window.Forward) > HalfW) return false;
    const double H = Rel | Window.Up;
    return H + R >= double(Window.TopOffsetCm - Window.SpanCm) && H - R <= double(Window.TopOffsetCm);
}

bool IsExteriorGlassComponent(const UStaticMeshComponent* Comp)
{
    if (!Comp || !Comp->IsRegistered() || !Comp->IsVisible() || !Comp->GetStaticMesh()) return false;
    if (Comp->bVisibleInSceneCaptureOnly) return false; // skip our own proxies
    if (Comp->Bounds.SphereRadius < FSCSkyShelter::MinCanopyRadiusCm) return false;
    const FLightingChannels& C = Comp->LightingChannels;
    const bool bExterior = C.bChannel0 && !C.bChannel1 && !C.bChannel2;
    const int32 NumMats = Comp->GetNumMaterials();
    for (int32 M = 0; M < NumMats; ++M)
    {
        const UMaterialInterface* MI = Comp->GetMaterial(M);
        if (!FSCMaterialBuilder::IsGlassMaster(MI)) continue;
        // Exterior glass (channel 0) and authored canopy glass (SpecularColor.R == 0, which FSCLightAreas
        // often assigns to the cockpit room channel) both keep rain off until opened.
        if (bExterior || SCLook::SelectGlassProfile(MI, false) == SCLook::EGlassProfile::Canopy) return true;
    }
    return false;
}

#if WITH_EDITOR
// RelPos arrives pre-subtracted via two LWC MaterialExpressionSubtract nodes (WorldPos - ShelterOriginHi - ShelterOriginLo)
// so coordinates at 10,000 km retain sub-millimetre float32 accuracy before entering the custom node.
constexpr const TCHAR* ShelterDebugHlsl = TEXT(R"(
float3 col = SceneColor.rgb;
if (ShelterActive < 0.5 || SceneDepth.r > 200000.0) return col;
float2 uv = float2(dot(RelPos, ShelterRight.xyz), dot(RelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return col;
float border = (uv.x < 0.004 || uv.x > 0.996 || uv.y < 0.004 || uv.y > 0.996) ? 1.0 : 0.0;
float d = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uv, 0).r;
float h = dot(RelPos, ShelterUp.xyz);
float shelterH = ShelterTopOffset - d;
float sheltered = (d > 0.0 && h < shelterH - ShelterBias) ? 1.0 : 0.0;
float3 tint = sheltered > 0.5 ? float3(0.95, 0.22, 0.12) : float3(0.12, 0.72, 0.92);
float alpha = sheltered > 0.5 ? 0.52 : 0.16;
float3 outCol = lerp(col, tint, alpha);
return lerp(outCol, float3(1.0, 0.92, 0.25), border * 0.85);
)");

constexpr const TCHAR* WeatherSurfaceHlsl = TEXT(R"(
OutSnowBlend = 0.0;
[branch] if ((Wetness <= 0.001 && SnowAmount <= 0.001) || Exterior <= 0.001 || (Ship > 0.5 && ShelterActive <= 0.5))
{
    OutRoughness = Roughness;
    OutWorldNormal = WorldNormal;
    OutWetBlend = 0.0;
    return Albedo;
}
struct SCWetUtil
{
    float hash2(int2 p)
    {
        uint h = (uint)p.x * 1597334677u ^ (uint)p.y * 3812015801u;
        h = (h ^ (h >> 16)) * 0x7feb352du;
        return float((h ^ (h >> 15)) & 0xffffu) / 65535.0;
    }
    int2 wrap(int2 p, int period)
    {
        int2 m = p % period;
        return m + select(m < 0, period, 0);
    }
    int2 wrap2(int2 p, int2 period)
    {
        int2 m = p % period;
        return m + select(m < 0, period, 0);
    }
    float noise2p(float2 uv, int2 period)
    {
        int2 p = (int2)floor(uv);
        float2 f = frac(uv);
        float2 t = f * f * (3.0 - 2.0 * f);
        float a = hash2(wrap2(p, period));
        float b = hash2(wrap2(p + int2(1, 0), period));
        float c = hash2(wrap2(p + int2(0, 1), period));
        float d = hash2(wrap2(p + int2(1, 1), period));
        return lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
    }
    float noise2(float2 uv, int period)
    {
        return noise2p(uv, int2(period, period));
    }
    float rotNoise(float2 uTile, int a, int b, int period, float2 off)
    {
        float2 q = float2(a * uTile.x + b * uTile.y, -b * uTile.x + a * uTile.y) * float(period) + off;
        return noise2(q, period);
    }

    float2 snowGradient(int2 cell, int mask)
    {
        uint2 p = (uint2)(cell & mask);
        uint h = p.x * 1597334677u ^ p.y * 3812015801u;
        h = (h ^ (h >> 16)) * 0x7feb352du;
        h ^= h >> 15;
        float2 signXY = 2.0 * float2(h & 1u, (h >> 1) & 1u) - 1.0;
        float2 axial = (h & 4u) == 0u ? float2(1, 0) : float2(0, 1);
        return signXY * ((h & 8u) == 0u ? axial : float2(0.707107, 0.707107));
    }

    // The last two components are derivatives in lattice coordinates.
    float3 snowNoise(float2 uv, int mask)
    {
        int2 p = (int2)floor(uv);
        float2 f = frac(uv);
        float2 t = f * f * (3.0 - 2.0 * f);
        float2 dt = 6.0 * f * (1.0 - f);
        float2 a = snowGradient(p, mask), b = snowGradient(p + int2(1, 0), mask);
        float2 c = snowGradient(p + int2(0, 1), mask), d = snowGradient(p + 1, mask);
        float va = dot(a, f), vb = dot(b, f - float2(1, 0));
        float vc = dot(c, f - float2(0, 1)), vd = dot(d, f - 1.0);
        float ab = lerp(va, vb, t.x), cd = lerp(vc, vd, t.x);
        float2 grad = lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
        grad += dt * float2(lerp(vb - va, vd - vc, t.y), cd - ab);
        return float3(lerp(ab, cd, t.y), grad);
    }

    float2 snowRotate(float2 p, float2 axis)
    {
        return float2(dot(p, axis), dot(p, float2(-axis.y, axis.x)));
    }

    float groundSnowCoverage(float2 tile, float foot, float amount, float powder, float fine)
    {
        // Independently rotated 29 m, 8 m and 2.5 m octaves. Warp each finer octave with its parent.
        float3 fade = 1.0 - smoothstep(float3(640, 170, 54), float3(2350, 620, 190), foot);
        float broad = fade.x > 0.0 ? snowNoise(snowRotate(tile, float2(16, 16)) + float2(13.7, 29.3), 2047).x : 0.0;
        float mid = fade.y > 0.0 ? snowNoise(snowRotate(tile, float2(80, 16)) + broad * float2(2.4, -1.6), 4095).x : 0.0;
        float small = fade.z > 0.0 ? snowNoise(snowRotate(tile, float2(64, -256)) + mid * float2(-2.2, 1.85), 16383).x : 0.0;
        float3 amplitude = float3(0.51, 0.34, 0.23);
        float signal = dot(float3(broad, mid, small), fade * amplitude) + 0.06 * powder + 0.042 * fine;
        float threshold = lerp(0.34, -0.41, smoothstep(0.0, 0.83, amount));
        // Fit the averaged threshold to the variance of the unresolved gradient noise.
        float unresolvedVariance = dot(amplitude * amplitude, 1.0 - fade * fade);
        float width = sqrt(0.0025 + 0.16 * unresolvedVariance);
        return lerp(smoothstep(threshold - width, threshold + width, signal), 1.0, smoothstep(0.72, 0.95, amount));
    }

    float2 groundSnowRelief(float2 tile, float2 highTile, float2 along, float2 across, float foot)
    {
        float driftFade = 1.0 - smoothstep(9.0, 48.0, foot);
        float rippleFade = 1.0 - smoothstep(1.7, 7.0, foot);
        // Keep the high part in lattice units so rebasing does not move the relief.
        float2 driftA = round(along * 118.0), driftB = round(across * 226.0);
        float2 driftTile = float2(dot(tile, driftA), dot(tile, driftB))
                         + fmod(float2(dot(highTile, driftA), dot(highTile, driftB)), 256.0);
        float3 drift = snowNoise(driftTile + float2(15.8, 41.1), 255);
        float2 slope = 0.019 * driftFade * (along * drift.y + across * (1.7 * drift.z));
        [branch] if (rippleFade > 0.0)
        {
            float2 splitA = round(along * 264.0), splitB = round(across * 382.0);
            float2 splitTile = float2(dot(tile, splitA), dot(tile, splitB))
                             + fmod(float2(dot(highTile, splitA), dot(highTile, splitB)), 512.0);
            float split = snowNoise(splitTile, 511).x;
            float mask = smoothstep(-0.02, 0.16, drift.x + 0.27 * split);
            float2 waveA = round(along * 1990.0), waveB = round((along + 0.07 * across) * 2300.0);
            float phase = frac(frac(dot(highTile, waveA)) + dot(tile, waveA) + 2.25 * drift.x + 0.48 * split);
            float fork = frac(frac(dot(highTile, waveB)) + dot(tile, waveB) + 1.65 * drift.x - 0.7 * split);
            float wave = lerp(sin(6.283185 * phase), sin(6.283185 * fork), smoothstep(-0.24, 0.28, split));
            // The crest falls more steeply on the lee side.
            slope += along * (0.046 * wave * (1.0 + 0.44 * wave) * mask * rippleFade);
        }
        return slope;
    }
)");
const TCHAR* WeatherSurfaceShelterUtils = TEXT(R"(
    float sampleOpen(Texture2D tex, SamplerState samp, float2 uv, float h, float topOff, float bias)
    {
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 1.0;
        float d = Texture2DSampleLevel(tex, samp, uv, 0).r;
        if (d <= 0.0) return 1.0;
        float sh = topOff - d;
        return smoothstep(-bias - 4.0, -bias + 2.0, h - sh);
    }

    float hullOpen(Texture2D tex, SamplerState samp, float2 uv, float h, float3 face,
                   float3 right, float3 forward, float3 up, float invWidth, float topOff, float bias)
    {
        float2 t = uv * 512.0 - 0.5;
        float2 center = floor(t + 0.5);
        float2 gradient = -float2(dot(face, right), dot(face, forward)) / max(0.30, dot(face, up));
        float texelCm = rcp(512.0 * invWidth);
        float open = 0.0, sum = 0.0;
        [unroll] for (int y = -1; y <= 1; ++y)
        {
            [unroll] for (int x = -1; x <= 1; ++x)
            {
                float2 at = center + float2(x, y);
                float2 delta = at - t;
                float2 w = saturate(1.0 - abs(delta) / 1.5);
                float slopeH = h + dot(delta * texelCm, gradient);
                open += w.x * w.y * sampleOpen(tex, samp, (at + 0.5) / 512.0, slopeH, topOff, bias);
                sum += w.x * w.y;
            }
        }
        return open / sum;
    }
    float2 rippleSlope(float2 xyCm, float cellCm, int period, float timeS, float seed)
    {
        float2 g = xyCm / cellCm;
        int2 cell = (int2)floor(g);
        float2 f = frac(g);
        float2 slope = float2(0.0, 0.0);
        [unroll] for (int dy = -1; dy <= 1; ++dy)
        {
            [unroll] for (int dx = -1; dx <= 1; ++dx)
            {
                int2 c = cell + int2(dx, dy);
                int2 cw = wrap(c, period);
                float h1 = hash2(cw + int2(int(seed * 17.0), 3));
                float h2 = hash2(cw + int2(11, int(seed * 31.0)));
                float h3 = hash2(cw + int2(23, int(seed * 53.0)));
                float2 center = float2(dx, dy) + float2(0.18 + 0.64 * h1, 0.18 + 0.64 * h2);
                float2 diff = f - center;
                float dist = length(diff);
                float age = frac(timeS * (0.75 + 0.35 * h3) + h3);
                float ringR = age * 0.85;
                float band = abs(dist - ringR);
                float env = (1.0 - age) * (1.0 - age) * exp(-band * band * 160.0) * step(dist, 0.92);
                float wave = sin((dist - ringR) * 42.0);
                float2 dir = diff / max(dist, 1e-4);
                slope += dir * (wave * env);
            }
        }
        return slope;
    }
};
SCWetUtil U;

float3 tilePos = RelPos + ShelterOriginLo.xyz;
float2 pXY = float2(dot(tilePos, ShelterRight.xyz), dot(tilePos, ShelterForward.xyz));
float pH = dot(tilePos, ShelterUp.xyz);
float2 uTile = pXY / 65536.0;

// Ground pixel footprint in cm (computed in quad-uniform flow before any pixel-divergent return).
float2 dpx = ddx(pXY);
float2 dpy = ddy(pXY);
float lx = length(dpx);
float ly = length(dpy);
float footMax = max(lx, ly);
float footMean = sqrt(max(lx * ly, 1.0));

float3 nW = normalize(WorldNormal);
float upDot = dot(nW, ShelterUp.xyz);
float steepMask = smoothstep(-0.15, 0.12, upDot) * (1.0 - smoothstep(0.48, 0.82, upDot));
float levelMask = smoothstep(0.84, 0.94, upDot);

float fineOpen = 1.0;
float dampOpen = 1.0;
float edgeRunoff = 0.0;
)");
const TCHAR* WeatherSurfaceHlslPart2 = TEXT(R"(
// Precompute macro/medium/small basin octaves once when level (reused for both shelter creep breakup and puddles).
float b0 = 0.5, b1 = 0.5, b2 = 0.5, b3 = 0.5;
float s3 = 0.0;
if (Wetness > 0.001 && levelMask > 0.001)
{
    b0 = U.rotNoise(uTile, 1, 0, 32, float2(1.7, 9.3));
    float wY = U.rotNoise(uTile, 0, 1, 48, float2(13.4, 5.1));
    float2 uW = uTile + float2(b0 - 0.5, wY - 0.5) * (165.0 / 65536.0);
    float s1 = 1.0 - smoothstep(240.0, 740.0, footMean);
    float s2 = 1.0 - smoothstep(85.0, 260.0, footMean);
    s3 = 1.0 - smoothstep(22.0, 72.0, footMean);
    b1 = s1 > 0.01 ? lerp(0.5, U.rotNoise(uW, 2, 1, 48, float2(11.3, 4.9)), s1) : 0.5;
    b2 = s2 > 0.01 ? lerp(0.5, U.rotNoise(uW, 1, 3, 96, float2(23.1, 17.6)), s2) : 0.5;
    b3 = s3 > 0.01 ? lerp(0.5, U.rotNoise(uW, 3, 2, 288, float2(7.9, 31.4)), s3) : 0.5;
}

bool bInShelterMap = false;
if (Wetness > 0.001 && ShelterActive > 0.5)
{
    float2 uv = float2(dot(RelPos, ShelterRight.xyz), dot(RelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
    bInShelterMap = (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0);
    if (uv.x >= -0.02 && uv.x <= 1.02 && uv.y >= -0.02 && uv.y <= 1.02)
    {
        float h = dot(RelPos, ShelterUp.xyz);
        // Flat surfaces (floors under thin roofs, flat decks) use base ShelterBias (~8 cm); sloped exteriors add slope bias.
        float slopeTan = upDot > 0.05 ? clamp(sqrt(max(0.0, 1.0 - upDot * upDot)) / max(upDot, 0.25), 0.0, 1.6) : 0.0;
        float effBias = ShelterBias + slopeTan * 12.5;
        if (Ship > 0.5)
        {
            float3 face = normalize(Parameters.TangentToWorld[2]);
            float3 shifted = RelPos + face * 2.0;
            float2 faceUV = float2(dot(shifted, ShelterRight.xyz), dot(shifted, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
            float faceH = dot(shifted, ShelterUp.xyz);
            float softOpen = U.hullOpen(ShelterTex, ShelterTexSampler, faceUV, faceH, face,
                                        ShelterRight.xyz, ShelterForward.xyz, ShelterUp.xyz,
                                        ShelterInvWidth, ShelterTopOffset, effBias);
            fineOpen = upDot < -0.15 ? 0.0 : smoothstep(0.12, 0.94, softOpen);
            dampOpen = fineOpen;
        }
        else
        {
)");
const TCHAR* WeatherSurfaceHlslPart2b = TEXT(R"(
            float w1x = (U.noise2(pXY / 256.0, 256) - 0.5) * 34.0;
            float w1y = (U.noise2(pXY / 256.0 + 13.7, 256) - 0.5) * 34.0;
            float2 tc = (uv + float2(w1x, w1y) * ShelterInvWidth) * 512.0 - 0.5;
            float2 i0 = floor(tc);
            float2 f = frac(tc);
            float o00 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(0.5, 0.5)) / 512.0, h, ShelterTopOffset, effBias);
            float o10 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(1.5, 0.5)) / 512.0, h, ShelterTopOffset, effBias);
            float o01 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(0.5, 1.5)) / 512.0, h, ShelterTopOffset, effBias);
            float o11 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(1.5, 1.5)) / 512.0, h, ShelterTopOffset, effBias);
            float fineRaw = lerp(lerp(o00, o10, f.x), lerp(o01, o11, f.x), f.y);
            fineOpen = smoothstep(0.08, 0.92, fineRaw + (b3 - 0.5) * 0.22);

            // Wind-drift and capillary creep on level ground: soft 0.5-1.5 m organic transition, never a hard wing contour.
            if (levelMask > 0.001)
            {
                float2 uvC = uv + float2(w1x, w1y) * (1.6 * ShelterInvWidth);
                float r1 = 44.0 * ShelterInvWidth;
                float r2 = 104.0 * ShelterInvWidth;
                float ring1 = 0.25 * (
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.9239,  0.3827) * r1, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.3827,  0.9239) * r1, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.9239, -0.3827) * r1, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.3827, -0.9239) * r1, h, ShelterTopOffset, effBias));
                float ring2 = 0.25 * (
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.3827,  0.9239) * r2, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.9239,  0.3827) * r2, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.3827, -0.9239) * r2, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.9239, -0.3827) * r2, h, ShelterTopOffset, effBias));
                float s = fineRaw * 0.16 + ring1 * 0.42 + ring2 * 0.42;
                float creepN = (b2 - 0.5) * 0.65 + (b3 - 0.5) * 0.35;
                dampOpen = saturate(s + creepN * (3.6 * s * (1.0 - s)));
            }
        }

        float3 horizN = nW - ShelterUp.xyz * upDot;
        float hLen = length(horizN);
        if (steepMask > 0.001 && hLen > 0.05 && fineOpen < 0.95 && bInShelterMap)
        {
            float3 outDir = horizN / hLen;
            float2 outUV = float2(dot(outDir, ShelterRight.xyz), dot(outDir, ShelterForward.xyz)) * ShelterInvWidth;
            float o1 = U.sampleOpen(ShelterTex, ShelterTexSampler, uv + outUV * 20.0, h, ShelterTopOffset, effBias);
            float o2 = U.sampleOpen(ShelterTex, ShelterTexSampler, uv + outUV * 40.0, h, ShelterTopOffset, effBias);
            float dCenter = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uv, 0).r;
            float drop = dCenter > 0.0 ? max(0.0, (ShelterTopOffset - dCenter) - h) : 0.0;
            edgeRunoff = max(o1, o2 * 0.85) * exp(-drop / 280.0) * steepMask;
        }
    }
}

// A ship's part gets wet only when it counts as outside of every room and, inside the map, lies under the open sky.
float surfaceGate = Exterior;
if (surfaceGate <= 0.001)
{
    OutRoughness = Roughness;
    OutWorldNormal = WorldNormal;
    OutWetBlend = 0.0;
    return Albedo;
}

)");
const TCHAR* WeatherSurfaceSnowHlsl = TEXT(R"(
float3 snowCol = Albedo;
float3 snowN = nW;
float snowR = Roughness;
[branch] if (SnowAmount > 0.001 && ShelterActive > 0.5)
{
    float3 faceN = normalize(Parameters.TangentToWorld[2]);
    float slope = dot(faceN, ShelterUp.xyz);
    float slopeCover = smoothstep(0.08, 0.71, slope);
    if (slopeCover > 0.001)
    {
        float3 pos = RelPos + faceN * 3.0;
        float2 uv = float2(dot(pos, ShelterRight.xyz), dot(pos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
        float h = dot(pos, ShelterUp.xyz);
        float2 wind = float2(dot(WeatherWind.xyz, ShelterRight.xyz), dot(WeatherWind.xyz, ShelterForward.xyz));
        float2 along = normalize(wind + float2(0.001, 0.0));
        float2 across = float2(-along.y, along.x);
        float2 grainPos = pXY + float2(pH, -pH) * Ship;
        float grainFade = 1.0 - smoothstep(0.48, 2.4, footMax);
        float fine = grainFade > 0.001 ? (U.noise2(grainPos / 4.0, 16384) - 0.5) * grainFade : 0.0;
        float powderFade = 1.0 - smoothstep(3.0, 14.0, footMax);
        float powder = powderFade > 0.001 ? (U.noise2(grainPos / 16.0, 4096) - 0.5) * powderFade : 0.0;
        float open;
        if (Ship > 0.5)
        {
            float2 jitter = (float2(powder, fine) * 0.9) / 512.0;
            open = U.hullOpen(ShelterTex, ShelterTexSampler, uv + jitter, h, faceN,
                              ShelterRight.xyz, ShelterForward.xyz, ShelterUp.xyz,
                              ShelterInvWidth, ShelterTopOffset, ShelterBias + 4.0);
            open = smoothstep(0.14, 0.95, open);
        }
        else
        {
            open = 1.0;
            [branch] if (all(abs(uv - 0.5) <= 0.5 + 200.0 * ShelterInvWidth))
            {
                // A tent filter across the roof boundary. Shift it upwind so the windward rim extends farther.
                float2 spacing = float2(66.0, 58.0);
                float2 shift = float2(-21.0, 0.0) + float2(powder, fine) * 28.0;
                float2 grid = (float2(dot(pXY, along), dot(pXY, across)) + shift) / spacing;
                float2 closest = floor(grid + 0.5);
                float sum = 0.0;
                open = 0.0;
                [unroll] for (int y = -1; y <= 1; ++y)
                {
                    [unroll] for (int x = -1; x <= 1; ++x)
                    {
                        float2 delta = closest + float2(x, y) - grid;
                        float2 w = saturate(1.0 - abs(delta) / 1.5);
                        float2 cm = delta * spacing + shift;
                        float2 sampleUV = uv + (along * cm.x + across * cm.y) * ShelterInvWidth;
                        open += w.x * w.y * U.sampleOpen(ShelterTex, ShelterTexSampler, sampleUV, h, ShelterTopOffset, ShelterBias);
                        sum += w.x * w.y;
                    }
                }
                open /= sum;
                open = smoothstep(0.03, 0.97, open + 0.38 * (powder + fine * 0.38) * open * (1.0 - open));
            }
        }
        if (open > 0.001)
        {
            if (Ship > 0.5)
            {
                float basin = lerp(0.5, U.noise2(grainPos / 256.0, 256), 1.0 - smoothstep(110.0, 280.0, footMax));
                float pocket = lerp(0.5, U.noise2(grainPos / 64.0, 1024), 1.0 - smoothstep(25.0, 70.0, footMax));
                float deposit = lerp(basin, pocket, 0.34) + 0.24 * powder;
                float threshold = lerp(1.02, 0.10, smoothstep(0.0, 0.85, SnowAmount));
                float edge = lerp(0.071, 0.108, smoothstep(3.0, 30.0, footMax));
                float fill = smoothstep(threshold - edge, threshold + edge, deposit);
                fill = lerp(fill, smoothstep(0.39, 0.59, fill + 0.61 * fine), 0.66 * grainFade);
                fill = lerp(fill, 1.0, smoothstep(0.65, 1.0, SnowAmount));
                OutSnowBlend = fill * open * slopeCover * smoothstep(0.0, 0.39, SnowAmount);
                if (OutSnowBlend > 0.001)
                {
                    float rippleFade = (1.0 - smoothstep(2.5, 14.0, footMax)) * smoothstep(0.30, 0.88, SnowAmount);
                    float2 wave = round(along * 2304.0) / 65536.0;
                    float ripple = sin(6.283185 * (dot(pXY, wave) + 0.44 * pocket + 0.33 * powder)) * rippleFade * lerp(1.0, 0.40, Ship);
                    float rim = 4.0 * OutSnowBlend * (1.0 - OutSnowBlend);
                    float2 relief = along * (0.075 * ripple) + float2(powder, fine) * (0.22 + 0.23 * rim);
                    snowN = normalize(faceN + ShelterRight.xyz * relief.x + ShelterForward.xyz * relief.y);
                    float glint = smoothstep(0.16, 0.42, fine) * smoothstep(0.38, 0.85, dot(snowN, Parameters.CameraVector));
                    snowCol = float3(0.85, 0.88, 0.92) * (0.98 + 0.11 * powder + 0.13 * fine + 0.033 * ripple + 0.04 * glint);
                    snowR = 0.62 + 0.06 * fine - 0.041 * glint;
                }
            }
            else
            {
                float2 high = float2(dot(ShelterOriginHi.xyz, ShelterRight.xyz), dot(ShelterOriginHi.xyz, ShelterForward.xyz));
                float2 highTile = frac(high / 33554432.0) * 512.0;
                float fill = 1.0;
                [branch] if (SnowAmount < 0.95)
                    fill = U.groundSnowCoverage(uTile + highTile, footMax, SnowAmount, powder, fine);
                OutSnowBlend = fill * open * slopeCover * smoothstep(0.0, 0.39, SnowAmount);
                if (OutSnowBlend > 0.001)
                {
                    float2 relief = 0.035 * float2(powder, fine);
                    [branch] if (SnowAmount > 0.32 && footMax < 48.0)
                        relief += U.groundSnowRelief(uTile, highTile, along, across, footMax) * smoothstep(0.32, 0.88, SnowAmount);
                    float rim = 4.0 * OutSnowBlend * (1.0 - OutSnowBlend);
                    relief += 0.16 * rim * float2(powder, fine);
                    snowN = normalize(faceN + ShelterRight.xyz * relief.x + ShelterForward.xyz * relief.y);
                    float glint = smoothstep(0.16, 0.42, fine) * smoothstep(0.38, 0.85, dot(snowN, Parameters.CameraVector));
                    snowCol = float3(0.85, 0.88, 0.92) * (0.98 + 0.06 * powder + 0.10 * fine + 0.04 * glint);
                    snowR = 0.62 + 0.06 * fine - 0.041 * glint;
                }
            }
        }
    }
}

float dryR = saturate(Roughness);
float porous = smoothstep(0.66, 0.86, dryR);
float hullOpen = saturate(max(fineOpen, edgeRunoff * 0.88));
float surfOpen = lerp(hullOpen, dampOpen, porous * levelMask);
float maxW = saturate(Wetness * max(surfOpen, hullOpen));
if (maxW <= 0.001)
{
    OutRoughness = lerp(Roughness, snowR, OutSnowBlend);
    OutWorldNormal = normalize(lerp(nW, snowN, OutSnowBlend));
    OutWetBlend = OutSnowBlend > 0.001 ? 1.0 : 0.0;
    return lerp(Albedo, snowCol, OutSnowBlend);
}

// Drying order on porous ground: continuous Drying state (0 = wetting, 1 = drying) avoids curve pops on weather change.
float raining = saturate(1.0 - Drying);
float groundCurve = lerp(smoothstep(0.34, 0.92, Wetness), smoothstep(0.02, 0.65, Wetness), raining);
float puddleCurve = lerp(smoothstep(0.04, 0.78, Wetness), smoothstep(0.18, 0.98, Wetness), raining);
float wHull = saturate(Wetness * hullOpen);
float groundW = lerp(wHull, saturate(groundCurve * surfOpen), porous);

float darken = lerp(0.84, 0.38, dryR);
float3 wetCol = lerp(Albedo, Albedo * darken, groundW);
// Non-porous hulls keep a glossy wet film; porous matte ground stays dark and damp with a dull shine (no mirror).
float hullFilmR = lerp(min(dryR, 0.24), 0.11, saturate(dryR / 0.68));
float dampGroundR = lerp(0.48, 0.56, saturate((dryR - 0.72) / 0.28));
float targetR = lerp(max(hullFilmR, PuddleRoughnessFloor * 0.65), dampGroundR, porous);
float wetR = lerp(dryR, targetR, groundW);
float3 wetN = nW;
)");
const TCHAR* WeatherSurfaceHlslPart3 = TEXT(R"(
if (levelMask > 0.001)
{
    float smallPocket = smoothstep(0.78, 0.96, b3) * 0.075 * s3;
    float basin = b0 * 0.26 + b1 * 0.36 + b2 * 0.24 + b3 * 0.14 + smallPocket;

    if (porous > 0.01 && groundW > 0.001)
    {
        wetR = saturate(wetR + (0.5 - (b0 * 0.55 + b1 * 0.45)) * (0.14 * porous * groundW));
    }

    float puddleSupply = lerp(fineOpen, smoothstep(0.18, 0.92, dampOpen), porous);
    float puddleFill = puddleCurve * puddleSupply;
    float slopePenalty = (1.0 - smoothstep(0.86, 0.992, upDot)) * 0.22;
    float pThresh = lerp(0.765, 0.558, puddleFill) + slopePenalty;
    float edgeW = lerp(0.018, 0.052, smoothstep(10.0, 220.0, footMean));
    float puddle = levelMask * smoothstep(pThresh - edgeW, pThresh + edgeW, basin) * smoothstep(0.02, 0.12, puddleFill);

    float puddleRim = porous * levelMask * smoothstep(pThresh - 0.042, pThresh + 0.012, basin) * (1.0 - puddle)
                    * smoothstep(0.02, 0.14, puddleFill);
    if (puddleRim > 0.001)
    {
        float rimW = max(groundW, puddleRim * 0.55);
        wetCol = lerp(Albedo, Albedo * darken, rimW);
        wetR = lerp(wetR, min(wetR, 0.52), puddleRim * 0.65 * (1.0 - groundW));
    }

    if (puddle > 0.001)
    {
        float distBlur = smoothstep(70.0, 850.0, footMax);
        float puddleR = lerp(max(0.015, PuddleRoughnessFloor), max(0.26, PuddleRoughnessFloor), distBlur);
        wetCol = lerp(wetCol, Albedo * (darken * 0.82), puddle);
        wetR = lerp(wetR, puddleR, puddle);
        wetN = normalize(lerp(wetN, ShelterUp.xyz, puddle * lerp(0.95, 0.70, distBlur)));
        if (RainIntensity > 0.01 && footMax < 45.0)
        {
            float ripFade = 1.0 - smoothstep(12.0, 45.0, footMax);
            float2 r1 = U.rippleSlope(pXY, 64.0, 1024, WeatherTime, 1.0);
            float2 r2 = U.rippleSlope(pXY + 23.0, 32.0, 2048, WeatherTime * 1.18 + 3.7, 2.0);
            float2 rSlope = (r1 * 0.65 + r2 * 0.45) * (0.24 * puddle * RainIntensity * ripFade);
            wetN = normalize(wetN + ShelterRight.xyz * rSlope.x + ShelterForward.xyz * rSlope.y);
        }
    }
}

if (steepMask > 0.01)
{
    // Exact integer mixes and periods dividing 65536 cm repeat identically across coarse origin boundaries in X, Y and Z.
    float s1 = U.noise2p(float2((pXY.x + pXY.y) / 16.0, (pH + WeatherTime * 42.0) / 128.0), int2(4096, 512));
    float s2 = U.noise2p(float2((2.0 * pXY.x - pXY.y) / 32.0 + 11.4, (pH + WeatherTime * 28.0) / 256.0), int2(2048, 256));
    float streak = smoothstep(0.54, 0.82, s1 * 0.65 + s2 * 0.35) * steepMask * wHull;
    float streakR = max(0.06, PuddleRoughnessFloor * 0.55);
    wetR = lerp(wetR, min(wetR, streakR), streak * 0.85);
    wetCol = lerp(wetCol, wetCol * 0.88, streak * 0.5);
    wetN = normalize(wetN + ShelterUp.xyz * ((s1 - 0.5) * 0.14 * streak));
}

OutRoughness = lerp(wetR, snowR, OutSnowBlend);
OutWorldNormal = normalize(lerp(wetN, snowN, OutSnowBlend));
OutWetBlend = 1.0;
return lerp(wetCol, snowCol, OutSnowBlend);
)");

bool SavePluginAsset(UObject* Asset)
{
    if (!Asset) return false;
    UPackage* Package = Asset->GetOutermost();
    const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (UPackage::SavePackage(Package, Asset, *File, Args))
    {
        UE_LOGF(LogSCSkyShelter, Display, "WEATHER_ASSET saved=%ls", *File);
        return true;
    }
    UE_LOGF(LogSCSkyShelter, Error, "WEATHER_ASSET failed=%ls", *File);
    return false;
}

template <typename T> T* FindOrCreatePluginAsset(const TCHAR* Name)
{
    const FString PkgPath = FString(TEXT("/SCBridge/Materials/")) + Name;
    const FString ObjPath = PkgPath + TEXT(".") + Name;
    if (T* Existing = LoadObject<T>(nullptr, *ObjPath, nullptr, LOAD_NoWarn | LOAD_Quiet)) return Existing;
    T* Created = NewObject<T>(CreatePackage(*PkgPath), Name, RF_Public | RF_Standalone);
    FAssetRegistryModule::AssetCreated(Created);
    return Created;
}

void BakeWeatherAssets()
{
    // 1. MPC_SCWeather
    UMaterialParameterCollection* Mpc = FindOrCreatePluginAsset<UMaterialParameterCollection>(TEXT("MPC_SCWeather"));
    Mpc->PreEditChange(nullptr);
    TMap<FName, FGuid> ExistingIds;
    for (const FCollectionScalarParameter& P : Mpc->ScalarParameters) ExistingIds.Add(P.ParameterName, P.Id);
    for (const FCollectionVectorParameter& P : Mpc->VectorParameters) ExistingIds.Add(P.ParameterName, P.Id);
    Mpc->ScalarParameters.Reset();
    for (const TCHAR* Name : ScalarNames)
    {
        FCollectionScalarParameter P;
        P.ParameterName = Name;
        P.DefaultValue = 0.f;
        P.Id = ExistingIds.Contains(P.ParameterName) ? ExistingIds[P.ParameterName] : FGuid::NewGuid();
        Mpc->ScalarParameters.Add(P);
    }
    Mpc->VectorParameters.Reset();
    for (const TCHAR* Name : VectorNames)
    {
        FCollectionVectorParameter P;
        P.ParameterName = Name;
        P.DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
        P.Id = ExistingIds.Contains(P.ParameterName) ? ExistingIds[P.ParameterName] : FGuid::NewGuid();
        Mpc->VectorParameters.Add(P);
    }
    Mpc->PostEditChange();
    if (!SavePluginAsset(Mpc)) return;

    // 2. RT_SC_SkyShelter (512x512 R32f, nearest, clamped, non-sRGB; linear SceneDepth in cm)
    UTextureRenderTarget2D* RT = FindOrCreatePluginAsset<UTextureRenderTarget2D>(TEXT("RT_SC_SkyShelter"));
    RT->PreEditChange(nullptr);
    RT->RenderTargetFormat = RTF_R32f;
    RT->ClearColor = FLinearColor(FSCSkyShelter::DefaultSpanCm, 0.f, 0.f, 0.f);
    RT->bAutoGenerateMips = false;
    RT->SRGB = false;
    RT->Filter = TF_Nearest;
    RT->AddressX = TA_Clamp;
    RT->AddressY = TA_Clamp;
    RT->InitCustomFormat(FSCSkyShelter::Resolution, FSCSkyShelter::Resolution, PF_R32_FLOAT, true);
    RT->PostEditChange();
    if (!SavePluginAsset(RT)) return;

    // 3. M_SC_ShelterDebug (MD_PostProcess, BL_SceneColorAfterTonemapping)
    UMaterial* Mat = FindOrCreatePluginAsset<UMaterial>(TEXT("M_SC_ShelterDebug"));
    Mat->PreEditChange(nullptr);
    Mat->MaterialDomain = MD_PostProcess;
    Mat->BlendableLocation = BL_SceneColorAfterTonemapping;
    UMaterialEditorOnlyData* Ed = Mat->GetEditorOnlyData();
    Ed->ExpressionCollection.Expressions.Reset();

    auto AddExpr = [Mat, Ed]<typename T>() -> T* {
        T* E = NewObject<T>(Mat);
        Ed->ExpressionCollection.Expressions.Add(E);
        return E;
    };
    auto AddMpc = [&](const TCHAR* ParamName) -> UMaterialExpressionCollectionParameter* {
        auto* E = AddExpr.template operator()<UMaterialExpressionCollectionParameter>();
        E->Collection = Mpc;
        E->ParameterName = ParamName;
        for (const FCollectionScalarParameter& P : Mpc->ScalarParameters)
            if (P.ParameterName == E->ParameterName) E->ParameterId = P.Id;
        for (const FCollectionVectorParameter& P : Mpc->VectorParameters)
            if (P.ParameterName == E->ParameterName) E->ParameterId = P.Id;
        return E;
    };
    auto MaskRgb = [&](UMaterialExpression* Src) -> UMaterialExpressionComponentMask* {
        auto* M = AddExpr.template operator()<UMaterialExpressionComponentMask>();
        M->R = 1; M->G = 1; M->B = 1; M->A = 0;
        M->Input.Expression = Src;
        return M;
    };

    auto* SceneColor = AddExpr.template operator()<UMaterialExpressionSceneTexture>();
    SceneColor->SceneTextureId = PPI_PostProcessInput0;
    auto* SceneDepth = AddExpr.template operator()<UMaterialExpressionSceneTexture>();
    SceneDepth->SceneTextureId = PPI_SceneDepth;
    auto* WorldPos = AddExpr.template operator()<UMaterialExpressionWorldPosition>();
    auto* SubHi = AddExpr.template operator()<UMaterialExpressionSubtract>();
    SubHi->A.Expression = WorldPos;
    SubHi->B.Expression = MaskRgb(AddMpc(TEXT("ShelterOriginHi")));
    auto* RelPos = AddExpr.template operator()<UMaterialExpressionSubtract>();
    RelPos->A.Expression = SubHi;
    RelPos->B.Expression = MaskRgb(AddMpc(TEXT("ShelterOriginLo")));

    auto* ShelterTex = AddExpr.template operator()<UMaterialExpressionTextureObject>();
    ShelterTex->Texture = RT;
    ShelterTex->SamplerType = SAMPLERTYPE_LinearColor;

    auto* Custom = AddExpr.template operator()<UMaterialExpressionCustom>();
    Custom->Description = TEXT("SCShelterDebug");
    Custom->OutputType = CMOT_Float3;
    Custom->Code = ShelterDebugHlsl;
    Custom->Inputs.Reset();
    auto Wire = [Custom](const TCHAR* Name, UMaterialExpression* Expr) {
        FCustomInput In;
        In.InputName = Name;
        In.Input.Expression = Expr;
        Custom->Inputs.Add(MoveTemp(In));
    };
    Wire(TEXT("SceneColor"), SceneColor);
    Wire(TEXT("SceneDepth"), SceneDepth);
    Wire(TEXT("RelPos"), RelPos);
    Wire(TEXT("ShelterTex"), ShelterTex);
    Wire(TEXT("ShelterActive"), AddMpc(TEXT("ShelterActive")));
    Wire(TEXT("ShelterInvWidth"), AddMpc(TEXT("ShelterInvWidth")));
    Wire(TEXT("ShelterTopOffset"), AddMpc(TEXT("ShelterTopOffset")));
    Wire(TEXT("ShelterBias"), AddMpc(TEXT("ShelterBias")));
    Wire(TEXT("ShelterRight"), AddMpc(TEXT("ShelterRight")));
    Wire(TEXT("ShelterForward"), AddMpc(TEXT("ShelterForward")));
    Wire(TEXT("ShelterUp"), AddMpc(TEXT("ShelterUp")));

    auto* PostOut = AddExpr.template operator()<UMaterialExpressionSubstratePostProcess>();
    PostOut->Color.Expression = Custom;
    Ed->FrontMaterial.Expression = PostOut;
    Mat->PostEditChange();
    if (!SavePluginAsset(Mat)) return;

    // 4. MF_SC_WeatherSurface (shared material function for all 13 opaque/masked masters, matching create_materials.py)
    UMaterialFunction* Fn = FindOrCreatePluginAsset<UMaterialFunction>(TEXT("MF_SC_WeatherSurface"));
    Fn->PreEditChange(nullptr);
    FMaterialExpressionCollection& FnExprs = Fn->GetPartial<FMaterialFunctionBuildData>().GetExpressionCollection();
    // Preserve input/output GUIDs across re-bakes so spliced master call nodes stay bound on load.
    TMap<FName, FGuid> ExistingFnInIds, ExistingFnOutIds;
    for (UMaterialExpression* E : FnExprs.Expressions)
    {
        if (auto* I = Cast<UMaterialExpressionFunctionInput>(E); I && I->Id.IsValid())
            ExistingFnInIds.Add(I->InputName, I->Id);
        if (auto* O = Cast<UMaterialExpressionFunctionOutput>(E); O && O->Id.IsValid())
            ExistingFnOutIds.Add(O->OutputName, O->Id);
    }
    FnExprs.Expressions.Reset();

    auto AddFnExpr = [Fn, &FnExprs]<typename T>() -> T* {
        T* E = NewObject<T>(Fn);
        FnExprs.Expressions.Add(E);
        return E;
    };
    auto AddFnMpc = [&](const TCHAR* ParamName) -> UMaterialExpressionCollectionParameter* {
        auto* E = AddFnExpr.template operator()<UMaterialExpressionCollectionParameter>();
        E->Collection = Mpc;
        E->ParameterName = ParamName;
        for (const FCollectionScalarParameter& P : Mpc->ScalarParameters)
            if (P.ParameterName == E->ParameterName) E->ParameterId = P.Id;
        for (const FCollectionVectorParameter& P : Mpc->VectorParameters)
            if (P.ParameterName == E->ParameterName) E->ParameterId = P.Id;
        return E;
    };
    auto AddFnMaskRgb = [&](UMaterialExpression* Src) -> UMaterialExpressionComponentMask* {
        auto* M = AddFnExpr.template operator()<UMaterialExpressionComponentMask>();
        M->R = 1; M->G = 1; M->B = 1; M->A = 0;
        M->Input.Expression = Src;
        return M;
    };

    auto MakeFnIn = [&](const TCHAR* Name, EFunctionInputType Type, int32 Sort) -> UMaterialExpressionFunctionInput* {
        auto* In = AddFnExpr.template operator()<UMaterialExpressionFunctionInput>();
        In->InputName = Name;
        In->InputType = Type;
        In->SortPriority = Sort;
        if (const FGuid* Prev = ExistingFnInIds.Find(In->InputName)) In->Id = *Prev;
        else In->ConditionallyGenerateId(true);
        return In;
    };
    auto* InAlbedo = MakeFnIn(TEXT("Albedo"), FunctionInput_Vector3, 0);
    auto* InRough = MakeFnIn(TEXT("Roughness"), FunctionInput_Scalar, 1);
    auto* InNormal = MakeFnIn(TEXT("Normal"), FunctionInput_Vector3, 2);
    auto* InExt = MakeFnIn(TEXT("Exterior"), FunctionInput_Scalar, 3);
    auto* InShip = MakeFnIn(TEXT("Ship"), FunctionInput_Scalar, 4);
    InShip->bUsePreviewValueAsDefault = true;
    InShip->PreviewValue = FVector4f(0.f, 0.f, 0.f, 0.f);

    auto* FnWorldPos = AddFnExpr.template operator()<UMaterialExpressionWorldPosition>();
    auto* FnSubHi = AddFnExpr.template operator()<UMaterialExpressionSubtract>();
    FnSubHi->A.Expression = FnWorldPos;
    auto* FnOriginHi = AddFnMpc(TEXT("ShelterOriginHi"));
    FnSubHi->B.Expression = AddFnMaskRgb(FnOriginHi);
    auto* FnOriginLo = AddFnMpc(TEXT("ShelterOriginLo"));
    auto* FnRelPos = AddFnExpr.template operator()<UMaterialExpressionSubtract>();
    FnRelPos->A.Expression = FnSubHi;
    FnRelPos->B.Expression = AddFnMaskRgb(FnOriginLo);

    auto* WorldN = AddFnExpr.template operator()<UMaterialExpressionTransform>();
    WorldN->TransformSourceType = TRANSFORMSOURCE_Tangent;
    WorldN->TransformType = TRANSFORM_World;
    WorldN->Input.Expression = InNormal;

    auto* FnTex = AddFnExpr.template operator()<UMaterialExpressionTextureObject>();
    FnTex->Texture = RT;
    FnTex->SamplerType = SAMPLERTYPE_LinearColor;

    auto* FnCustom = AddFnExpr.template operator()<UMaterialExpressionCustom>();
    FnCustom->Description = TEXT("SCWeatherSurface");
    FnCustom->OutputType = CMOT_Float3;
    FnCustom->Code = FString(WeatherSurfaceHlsl) + WeatherSurfaceShelterUtils +
        WeatherSurfaceHlslPart2 + WeatherSurfaceHlslPart2b +
        WeatherSurfaceSnowHlsl + WeatherSurfaceHlslPart3;
    FnCustom->Inputs.Reset();
    auto FnWire = [FnCustom](const TCHAR* Name, UMaterialExpression* Expr) {
        FCustomInput In;
        In.InputName = Name;
        In.Input.Expression = Expr;
        FnCustom->Inputs.Add(MoveTemp(In));
    };
    FnWire(TEXT("Albedo"), InAlbedo);
    FnWire(TEXT("Roughness"), InRough);
    FnWire(TEXT("WorldNormal"), WorldN);
    FnWire(TEXT("Exterior"), InExt);
    FnWire(TEXT("Ship"), InShip);
    FnWire(TEXT("RelPos"), FnRelPos);
    FnWire(TEXT("ShelterTex"), FnTex);
    FnWire(TEXT("ShelterOriginHi"), FnOriginHi);
    FnWire(TEXT("ShelterOriginLo"), FnOriginLo);
    for (const TCHAR* Name : {TEXT("ShelterActive"), TEXT("ShelterInvWidth"), TEXT("ShelterTopOffset"), TEXT("ShelterBias"),
                              TEXT("Wetness"), TEXT("Drying"), TEXT("RainIntensity"), TEXT("SnowAmount"), TEXT("WeatherTime"),
                              TEXT("PuddleRoughnessFloor"), TEXT("ShelterRight"), TEXT("ShelterForward"), TEXT("ShelterUp"), TEXT("WeatherWind")})
        FnWire(Name, AddFnMpc(Name));

    FnCustom->AdditionalOutputs.Reset();
    auto AddOut = [FnCustom](const TCHAR* Name, ECustomMaterialOutputType Type) {
        FCustomOutput O;
        O.OutputName = Name;
        O.OutputType = Type;
        FnCustom->AdditionalOutputs.Add(MoveTemp(O));
    };
    AddOut(TEXT("OutRoughness"), CMOT_Float1);
    AddOut(TEXT("OutWorldNormal"), CMOT_Float3);
    AddOut(TEXT("OutWetBlend"), CMOT_Float1);
    AddOut(TEXT("OutSnowBlend"), CMOT_Float1);
    FnCustom->RebuildOutputs();

    auto* TanN = AddFnExpr.template operator()<UMaterialExpressionTransform>();
    TanN->TransformSourceType = TRANSFORMSOURCE_World;
    TanN->TransformType = TRANSFORM_Tangent;
    TanN->Input.Connect(2, FnCustom); // OutWorldNormal
    auto* NormTan = AddFnExpr.template operator()<UMaterialExpressionNormalize>();
    NormTan->VectorInput.Expression = TanN;
    auto* BlendN = AddFnExpr.template operator()<UMaterialExpressionLinearInterpolate>();
    BlendN->A.Expression = InNormal;
    BlendN->B.Expression = NormTan;
    BlendN->Alpha.Connect(3, FnCustom); // OutWetBlend

    auto MakeFnOut = [&](const TCHAR* Name, int32 Sort) -> UMaterialExpressionFunctionOutput* {
        auto* Out = AddFnExpr.template operator()<UMaterialExpressionFunctionOutput>();
        Out->OutputName = Name;
        Out->SortPriority = Sort;
        if (const FGuid* Prev = ExistingFnOutIds.Find(Out->OutputName)) Out->Id = *Prev;
        else Out->ConditionallyGenerateId(true);
        return Out;
    };
    auto* OutAlbedo = MakeFnOut(TEXT("Albedo"), 0);
    OutAlbedo->A.Connect(0, FnCustom);
    auto* OutRough = MakeFnOut(TEXT("Roughness"), 1);
    OutRough->A.Connect(1, FnCustom);
    auto* OutNormal = MakeFnOut(TEXT("Normal"), 2);
    OutNormal->A.Expression = BlendN;
    MakeFnOut(TEXT("Snow"), 3)->A.Connect(4, FnCustom);

    Fn->GetPartial<FMaterialFunctionBuildData>().UpdateDependentFunctionCandidates();
    Fn->PostEditChange();
    if (!SavePluginAsset(Fn)) return;

    // 5. Idempotently splice MF_SC_WeatherSurface into all 13 opaque/masked masters (zero new permutations).
    struct FWeatherTarget { const TCHAR* Name; bool bExteriorGated; };
    constexpr FWeatherTarget Targets[] = {
        {TEXT("M_SC_Outdoors"), false},         {TEXT("M_SC_Ground"), false},
        {TEXT("M_SC_Vegetation"), false},       {TEXT("M_SC_Vegetation_LeafTurn"), false},
        {TEXT("M_SC_Organic"), false},          {TEXT("M_SC_Organic_Wind"), false},
        {TEXT("M_SC_Layered"), true},           {TEXT("M_SC_HardSurface"), true},
        {TEXT("M_SC_Illum"), true},             {TEXT("M_SC_Illum_Blend"), true},
        {TEXT("M_SC_Fallback"), true},          {TEXT("M_SC_MeshDecal"), true},
        {TEXT("M_SC_MeshDecal_Relief"), true},
    };
    for (const FWeatherTarget& T : Targets)
    {
        const FString ObjPath = FString::Printf(TEXT("/SCBridge/Materials/%ls.%ls"), T.Name, T.Name);
        UMaterial* Master = LoadObject<UMaterial>(nullptr, *ObjPath);
        if (!Master) { UE_LOGF(LogSCSkyShelter, Error, "WEATHER_SPLICE missing=%ls", T.Name); return; }
        Master->PreEditChange(nullptr);
        UMaterialEditorOnlyData* MEd = Master->GetEditorOnlyData();

        UMaterialExpressionSubstrateSlabBSDF* Slab = nullptr;
        UMaterialExpressionScalarParameter* ExistingDirtExt = nullptr;
        UMaterialExpressionScalarParameter* ExistingWeatherShip = nullptr;
        for (UMaterialExpression* E : MEd->ExpressionCollection.Expressions)
        {
            if (auto* S = Cast<UMaterialExpressionSubstrateSlabBSDF>(E)) Slab = S;
            if (auto* SP = Cast<UMaterialExpressionScalarParameter>(E))
            {
                if (SP->ParameterName == TEXT("DirtExterior") && SP->bUseCustomPrimitiveData &&
                    SP->PrimitiveDataIndex == FSCDirt::ExteriorDataIndex)
                    ExistingDirtExt = SP;
                if (SP->ParameterName == TEXT("WeatherShip") && SP->bUseCustomPrimitiveData &&
                    SP->PrimitiveDataIndex == FSCDirt::WeatherShipDataIndex)
                    ExistingWeatherShip = SP;
            }
        }
        if (!Slab) { UE_LOGF(LogSCSkyShelter, Error, "WEATHER_SPLICE no_slab=%ls", T.Name); return; }

        // If already spliced, unwrap back to the original inputs so re-baking is 100% idempotent.
        FExpressionInput OrigAlbedo = Slab->DiffuseAlbedo;
        FExpressionInput OrigRough = Slab->Roughness;
        FExpressionInput OrigNormal = Slab->Normal;
        const bool bHasAlbedo = Slab->DiffuseAlbedo.Expression != nullptr;
        if (auto* OldCall = Cast<UMaterialExpressionMaterialFunctionCall>(Slab->Roughness.Expression);
            OldCall && OldCall->MaterialFunction == Fn)
        {
            for (const FFunctionExpressionInput& FI : OldCall->FunctionInputs)
            {
                if (!FI.ExpressionInput) continue;
                if (FI.ExpressionInput->InputName == TEXT("Albedo") && bHasAlbedo) OrigAlbedo = FI.Input;
                else if (FI.ExpressionInput->InputName == TEXT("Roughness")) OrigRough = FI.Input;
                else if (FI.ExpressionInput->InputName == TEXT("Normal")) OrigNormal = FI.Input;
            }
            MEd->ExpressionCollection.Expressions.Remove(OldCall);
        }

        auto* Call = NewObject<UMaterialExpressionMaterialFunctionCall>(Master);
        MEd->ExpressionCollection.Expressions.Add(Call);
        Call->SetMaterialFunction(Fn);
        Call->UpdateFromFunctionResource();

        int32 WiredInputs = 0;
        auto WireInput = [&](const TCHAR* Name, const FExpressionInput& Src) {
            for (FFunctionExpressionInput& FI : Call->FunctionInputs)
                if (FI.ExpressionInput && FI.ExpressionInput->InputName == Name) { FI.Input = Src; ++WiredInputs; return; }
        };
        if (bHasAlbedo)
            WireInput(TEXT("Albedo"), OrigAlbedo);
        else
        {
            auto* Dummy = NewObject<UMaterialExpressionConstant3Vector>(Master);
            Dummy->Constant = FLinearColor(0.5f, 0.5f, 0.5f, 1.f);
            MEd->ExpressionCollection.Expressions.Add(Dummy);
            FExpressionInput In; In.Expression = Dummy;
            WireInput(TEXT("Albedo"), In);
        }
        WireInput(TEXT("Roughness"), OrigRough);
        if (OrigNormal.Expression)
            WireInput(TEXT("Normal"), OrigNormal);
        else
        {
            auto* Flat = NewObject<UMaterialExpressionConstant3Vector>(Master);
            Flat->Constant = FLinearColor(0.f, 0.f, 1.f, 1.f);
            MEd->ExpressionCollection.Expressions.Add(Flat);
            FExpressionInput In; In.Expression = Flat;
            WireInput(TEXT("Normal"), In);
        }

        FExpressionInput ExtIn, ShipIn;
        if (T.bExteriorGated)
        {
            if (!ExistingDirtExt)
            {
                ExistingDirtExt = NewObject<UMaterialExpressionScalarParameter>(Master);
                ExistingDirtExt->ParameterName = TEXT("DirtExterior");
                ExistingDirtExt->DefaultValue = 0.f;
                ExistingDirtExt->Group = TEXT("Dirt");
                ExistingDirtExt->bUseCustomPrimitiveData = true;
                ExistingDirtExt->PrimitiveDataIndex = FSCDirt::ExteriorDataIndex;
                MEd->ExpressionCollection.Expressions.Add(ExistingDirtExt);
            }
            ExtIn.Expression = ExistingDirtExt;
            if (!ExistingWeatherShip)
            {
                ExistingWeatherShip = NewObject<UMaterialExpressionScalarParameter>(Master);
                ExistingWeatherShip->ParameterName = TEXT("WeatherShip");
                ExistingWeatherShip->DefaultValue = 0.f;
                ExistingWeatherShip->Group = TEXT("Weather");
                ExistingWeatherShip->bUseCustomPrimitiveData = true;
                ExistingWeatherShip->PrimitiveDataIndex = FSCDirt::WeatherShipDataIndex;
                MEd->ExpressionCollection.Expressions.Add(ExistingWeatherShip);
            }
            ShipIn.Expression = ExistingWeatherShip;
        }
        else
        {
            auto* One = NewObject<UMaterialExpressionConstant>(Master);
            One->R = 1.f;
            MEd->ExpressionCollection.Expressions.Add(One);
            ExtIn.Expression = One;
            auto* Zero = NewObject<UMaterialExpressionConstant>(Master);
            Zero->R = 0.f;
            MEd->ExpressionCollection.Expressions.Add(Zero);
            ShipIn.Expression = Zero;
        }
        WireInput(TEXT("Exterior"), ExtIn);
        WireInput(TEXT("Ship"), ShipIn);

        auto FindOut = [Call](const TCHAR* Name) -> int32 {
            for (int32 I = 0; I < Call->FunctionOutputs.Num(); ++I)
                if (Call->FunctionOutputs[I].ExpressionOutput && Call->FunctionOutputs[I].ExpressionOutput->OutputName == Name)
                    return I;
            return INDEX_NONE;
        };
        if (bHasAlbedo) Slab->DiffuseAlbedo.Connect(FindOut(TEXT("Albedo")), Call);
        Slab->Roughness.Connect(FindOut(TEXT("Roughness")), Call);
        Slab->Normal.Connect(FindOut(TEXT("Normal")), Call);

        Master->PostEditChange();
        if (!SavePluginAsset(Master)) return;
        UE_LOGF(LogSCSkyShelter, Display, "WEATHER_SPLICE ok=%ls exterior_gated=%d wired=%d", T.Name, int32(T.bExteriorGated), WiredInputs);
    }

    UE_LOGF(LogSCSkyShelter, Display, "SC_WEATHER_ASSETS_OK");
}

FAutoConsoleCommand GBakeWeatherAssetsCmd(
    TEXT("sc.Weather.BakeAssets"),
    TEXT("Save /SCBridge/Materials/MPC_SCWeather, RT_SC_SkyShelter and M_SC_ShelterDebug for cooking."),
    FConsoleCommandDelegate::CreateStatic(&BakeWeatherAssets));
#endif // WITH_EDITOR
} // namespace

FSCSkyShelterBasis FSCSkyShelterBasis::Make(const FVector& InUp, const FVector& SnappedOrigin, float InWidthCm,
                                            float InTopOffsetCm, float InSpanCm, float InBiasCm)
{
    FSCSkyShelterBasis B;
    B.Up = InUp.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    // Deterministic tangent basis: when Up == (0,0,1), choose Ref = (0,1,0) so Right = Ref x Up = (1,0,0), Forward = Up x Right = (0,1,0).
    const FVector Ref = FMath::Abs(B.Up.Y) < 0.9 ? FVector::YAxisVector : FVector::XAxisVector;
    B.Right = FVector::CrossProduct(Ref, B.Up).GetSafeNormal();
    B.Forward = FVector::CrossProduct(B.Up, B.Right).GetSafeNormal();
    B.Origin = SnappedOrigin;
    B.WidthCm = FMath::Max(InWidthCm, 100.f);
    B.TopOffsetCm = InTopOffsetCm;
    B.SpanCm = FMath::Max(InSpanCm, 100.f);
    B.BiasCm = InBiasCm;
    return B;
}

FVector FSCSkyShelterBasis::Snap(const FVector& Position, const FVector& Right, const FVector& Forward, const FVector& Up,
                                 double LateralStepCm, double VerticalStepCm)
{
    const double R = FMath::FloorToDouble((Position | Right) / LateralStepCm + 0.5) * LateralStepCm;
    const double F = FMath::FloorToDouble((Position | Forward) / LateralStepCm + 0.5) * LateralStepCm;
    const double U = FMath::FloorToDouble((Position | Up) / VerticalStepCm + 0.5) * VerticalStepCm;
    return Right * R + Forward * F + Up * U;
}

void FSCSkyShelterBasis::SplitOrigin(const FVector& InOrigin, FVector3f& OutHi, FVector3f& OutLo)
{
    const FVector Coarse(FMath::FloorToDouble(InOrigin.X / OriginGridCm) * OriginGridCm,
                         FMath::FloorToDouble(InOrigin.Y / OriginGridCm) * OriginGridCm,
                         FMath::FloorToDouble(InOrigin.Z / OriginGridCm) * OriginGridCm);
    const FVector Rest = InOrigin - Coarse;
    OutHi = FVector3f(float(Coarse.X), float(Coarse.Y), float(Coarse.Z));
    OutLo = FVector3f(float(Rest.X), float(Rest.Y), float(Rest.Z));
}

FRotator FSCSkyShelterBasis::CameraRotation() const
{
    // Camera +X (look direction) = -Up, camera +Y (screen right) = +Right, camera +Z (screen up) = (-Up) x Right = -Forward.
    // Because texture V=0 is at NDC +Y (screen up), +V maps strictly to +Forward and +U maps strictly to +Right.
    return FRotationMatrix::MakeFromXY(-Up, Right).Rotator();
}

bool FSCSkyShelterBasis::Project(const FVector& WorldPoint, FVector2D& OutUV, double& OutHeightCm) const
{
    const FVector Rel = WorldPoint - Origin;
    const double InvWidth = 1.0 / double(WidthCm);
    OutUV.X = (Rel | Right) * InvWidth + 0.5;
    OutUV.Y = (Rel | Forward) * InvWidth + 0.5;
    OutHeightCm = Rel | Up;
    return OutUV.X >= 0.0 && OutUV.X <= 1.0 && OutUV.Y >= 0.0 && OutUV.Y <= 1.0;
}

float FSCSkyShelter::ComputePuddleRoughnessFloor(int32 ReflectionQuality, bool bLow)
{
    // Viewer default top quality is Epic (@3); High (@2) and below or Low weather raise puddle roughness past Lumen's 0.40 trace cutoff.
    return (bLow || ReflectionQuality < 3) ? DegradedPuddleRoughness : MirrorPuddleRoughness;
}

void FSCSkyShelter::SetWetnessOverride(TOptional<float> Value)
{
    GWetnessOverride = Value.IsSet() ? TOptional<float>(FMath::Clamp(*Value, 0.f, 1.f)) : TOptional<float>();
    for (FSCSkyShelter* S : GActiveShelters)
        if (S) S->RefreshDebugView();
}

TOptional<float> FSCSkyShelter::GetWetnessOverride()
{
    return GWetnessOverride;
}

void FSCSkyShelter::RefreshAll()
{
    for (FSCSkyShelter* S : GActiveShelters)
        if (S) S->RefreshDebugView();
}

float FSCSkyShelter::GetReportedWetness()
{
    return GActiveShelters.IsEmpty() ? 0.f : GActiveShelters.Last()->GetEffectiveWetness();
}

void FSCSkyShelter::EvaluateGroundCurves(float Wetness, float Drying, float DryRoughness, float& OutGroundBlend,
                                         float& OutPuddleFill, float& OutRoughness)
{
    const float W = FMath::Clamp(Wetness, 0.f, 1.f);
    const float DryR = FMath::Clamp(DryRoughness, 0.f, 1.f);
    const float Porous = FMath::SmoothStep(0.66f, 0.86f, DryR);
    const float Raining = FMath::Clamp(1.f - Drying, 0.f, 1.f);
    const float GroundCurve = FMath::Lerp(FMath::SmoothStep(0.34f, 0.92f, W), FMath::SmoothStep(0.02f, 0.65f, W), Raining);
    const float PuddleCurve = FMath::Lerp(FMath::SmoothStep(0.04f, 0.78f, W), FMath::SmoothStep(0.18f, 0.98f, W), Raining);
    OutGroundBlend = FMath::Lerp(W, GroundCurve, Porous);
    OutPuddleFill = PuddleCurve;
    const float HullFilmR = FMath::Lerp(FMath::Min(DryR, 0.24f), 0.11f, FMath::Clamp(DryR / 0.68f, 0.f, 1.f));
    const float DampGroundR = FMath::Lerp(0.48f, 0.56f, FMath::Clamp((DryR - 0.72f) / 0.28f, 0.f, 1.f));
    const float TargetR = FMath::Lerp(FMath::Max(HullFilmR, MirrorPuddleRoughness * 0.65f), DampGroundR, Porous);
    OutRoughness = FMath::Lerp(DryR, TargetR, OutGroundBlend);
}

float FSCSkyShelter::EvaluateRunoffNoise(const FVector3f& TilePos, const FVector3f& Right, const FVector3f& Forward,
                                         const FVector3f& Up, float WeatherTime)
{
    auto Hash2 = [](int32 X, int32 Y) -> float {
        uint32 H = uint32(X) * 1597334677u ^ uint32(Y) * 3812015801u;
        H = (H ^ (H >> 16)) * 0x7feb352du;
        return float((H ^ (H >> 15)) & 0xffffu) / 65535.f;
    };
    auto Wrap = [](int32 V, int32 Period) -> int32 {
        const int32 M = V % Period;
        return M < 0 ? M + Period : M;
    };
    auto Noise2P = [&](float U, float V, int32 PeriodX, int32 PeriodY) -> float {
        const int32 Px = FMath::FloorToInt(U);
        const int32 Py = FMath::FloorToInt(V);
        const float Fx = U - float(Px);
        const float Fy = V - float(Py);
        const float Tx = Fx * Fx * (3.f - 2.f * Fx);
        const float Ty = Fy * Fy * (3.f - 2.f * Fy);
        const float A = Hash2(Wrap(Px, PeriodX), Wrap(Py, PeriodY));
        const float B = Hash2(Wrap(Px + 1, PeriodX), Wrap(Py, PeriodY));
        const float C = Hash2(Wrap(Px, PeriodX), Wrap(Py + 1, PeriodY));
        const float D = Hash2(Wrap(Px + 1, PeriodX), Wrap(Py + 1, PeriodY));
        return FMath::Lerp(FMath::Lerp(A, B, Tx), FMath::Lerp(C, D, Tx), Ty);
    };
    const float Px = FVector3f::DotProduct(TilePos, Right);
    const float Py = FVector3f::DotProduct(TilePos, Forward);
    const float Ph = FVector3f::DotProduct(TilePos, Up);
    const float S1 = Noise2P((Px + Py) / 16.f, (Ph + WeatherTime * 42.f) / 128.f, 4096, 512);
    const float S2 = Noise2P((2.f * Px - Py) / 32.f + 11.4f, (Ph + WeatherTime * 28.f) / 256.f, 2048, 256);
    return FMath::SmoothStep(0.54f, 0.82f, S1 * 0.65f + S2 * 0.35f);
}

float FSCSkyShelter::EvaluateSurfaceOpenness(float Exterior, float Ship, bool bShelterActive, bool bInMap,
                                             float HeightBelowRoofCm, float UpDot, float BiasCm)
{
    if (Exterior <= 0.001f || (Ship > 0.5f && !bShelterActive)) return 0.f;
    if (!bShelterActive || !bInMap) return 1.f;
    if (Ship > 0.5f && UpDot < -0.15f) return 0.f;
    const float SlopeTan = UpDot > 0.05f ? FMath::Clamp(FMath::Sqrt(FMath::Max(0.f, 1.f - UpDot * UpDot)) / FMath::Max(UpDot, 0.25f), 0.f, 1.6f) : 0.f;
    const float EffBias = BiasCm + SlopeTan * 12.5f;
    // HeightBelowRoofCm = sh - h, so h - sh = -HeightBelowRoofCm.
    return FMath::SmoothStep(-EffBias - 4.f, -EffBias + 2.f, -HeightBelowRoofCm);
}

float FSCSkyShelter::GetEffectiveWetness() const
{
    if (!bSkyOn) return 0.f;
    return FMath::Clamp(GWetnessOverride.IsSet() ? *GWetnessOverride : WeatherState.Wetness, 0.f, 1.f);
}

void FSCSkyShelter::ZeroParameters(UWorld* World)
{
    UMaterialParameterCollection* Mpc = LoadWeatherMpc();
    UMaterialParameterCollectionInstance* Inst = World && Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr;
    if (!Inst) return;
    for (const TCHAR* Name : ScalarNames) Inst->SetScalarParameterValue(Name, 0.f);
    for (const TCHAR* Name : VectorNames) Inst->SetVectorParameterValue(Name, FLinearColor(0.f, 0.f, 0.f, 0.f));
}

void FSCSkyShelter::ExcludeProxies(USceneCaptureComponent* OtherCapture)
{
    if (!OtherCapture) return;
    UWorld* World = OtherCapture->GetWorld();
    OtherCapture->HiddenComponents.RemoveAllSwap([](const TWeakObjectPtr<UPrimitiveComponent>& C) { return !C.IsValid(); });
    GLiveShelterProxies.RemoveAllSwap([](const TWeakObjectPtr<UPrimitiveComponent>& P) { return !P.IsValid(); });
    for (const TWeakObjectPtr<UPrimitiveComponent>& Proxy : GLiveShelterProxies)
    {
        if (UPrimitiveComponent* Comp = Proxy.Get(); Comp && (!World || Comp->GetWorld() == World))
            OtherCapture->HideComponent(Comp);
    }
}

bool FSCSkyShelter::ShouldCapture() const
{
    const bool bDebugView = CVarShelterView.GetValueOnGameThread() != 0;
    if (bDebugView) return true;
    const bool bHasSurfaceEffect = WeatherState.bNeedsShelter || GetEffectiveWetness() > 0.001f ||
                                   WeatherState.SnowAmount > 0.001f || WeatherState.SnowIntensity > 0.001f ||
                                   FSCSkyPrecip::GetRainOverride().Get(0.f) > 0.001f;
    return bSkyOn && bHasSurfaceEffect && !WeatherState.bLow;
}

void FSCSkyShelter::Apply(UWorld& World, const FSCSkyState& State)
{
    const bool bWorldChanged = Installed.Get() != &World;
    if (bWorldChanged) Remove();
    Installed = &World;
    GActiveShelters.AddUnique(this);
    bSkyOn = State.bOn;
    WeatherState = State.Weather;
    const FVector NewUp = State.Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    if ((NewUp | WantedUp) < 0.9999) bForceRecapture = true;
    WantedUp = NewUp;

    if (!DebugToggleHandle.IsValid())
    {
        if (IConsoleVariable* Var = CVarShelterView.AsVariable())
            DebugToggleHandle = Var->OnChangedDelegate().AddLambda([this](IConsoleVariable*) { RefreshDebugView(); });
    }

    const bool bShowDebug = CVarShelterView.GetValueOnGameThread() != 0;
    if (!ShouldCapture())
    {
        DestroyCaptureActor();
        DestroyGlassProxies();
        ApplyDebugOverlay(World, false);
        bCaptureActive = false;
        bHasCapturedOnce = false;
        bDeferredPending = false;
        LastCaptureRequest = ECaptureRequest::None;
        // Low quality still pushes Wetness / PuddleRoughnessFloor (with ShelterActive=0, gated by DirtExterior) when wet.
        const bool bLowWet = bSkyOn && WeatherState.bLow && GetEffectiveWetness() > 0.001f;
        if (bLowWet) PushParameters(World, false);
        else ClearParameters(World);
        return;
    }

    EnsureCaptureActor(World);
    ApplyDebugOverlay(World, bShowDebug);
    if (bHasView || bForceRecapture || !bHasCapturedOnce) UpdateView(LastViewPosition);
}

void FSCSkyShelter::UpdateWeather(UWorld& World, const FSCSkyWeatherState& Weather)
{
    if (Installed.Get() != &World) return;
    WeatherState = Weather;
    const bool bShowDebug = CVarShelterView.GetValueOnGameThread() != 0;
    if (!ShouldCapture())
    {
        if (CaptureActor.IsValid() || bCaptureActive)
        {
            DestroyCaptureActor();
            DestroyGlassProxies();
            ApplyDebugOverlay(World, false);
            bCaptureActive = false;
            bHasCapturedOnce = false;
            bDeferredPending = false;
            LastCaptureRequest = ECaptureRequest::None;
        }
        const bool bLowWet = bSkyOn && WeatherState.bLow && GetEffectiveWetness() > 0.001f;
        if (bLowWet) PushParameters(World, false);
        else ClearParameters(World);
        return;
    }
    EnsureCaptureActor(World);
    ApplyDebugOverlay(World, bShowDebug);
    PushParameters(World, true);
}

void FSCSkyShelter::RefreshDebugView()
{
    UWorld* World = Installed.Get();
    if (!World || World->bIsTearingDown) return;
    const bool bShowDebug = CVarShelterView.GetValueOnGameThread() != 0;
    if (!ShouldCapture())
    {
        DestroyCaptureActor();
        DestroyGlassProxies();
        ApplyDebugOverlay(*World, false);
        bCaptureActive = false;
        bHasCapturedOnce = false;
        bDeferredPending = false;
        LastCaptureRequest = ECaptureRequest::None;
        const bool bLowWet = bSkyOn && WeatherState.bLow && GetEffectiveWetness() > 0.001f;
        if (bLowWet) PushParameters(*World, false);
        else ClearParameters(*World);
        return;
    }
    EnsureCaptureActor(*World);
    ApplyDebugOverlay(*World, bShowDebug);
    bForceRecapture = true;
    UpdateView(LastViewPosition);
}

void FSCSkyShelter::EnsureCaptureActor(UWorld& World)
{
    if (CaptureActor.IsValid() && Capture.IsValid() && RenderTarget.IsValid()) return;
    DestroyCaptureActor();

    UTextureRenderTarget2D* RT = LoadShelterRenderTarget();
    if (!RT)
    {
        RT = NewObject<UTextureRenderTarget2D>(&World, NAME_None, RF_Transient);
        RT->RenderTargetFormat = RTF_R32f;
        RT->ClearColor = FLinearColor(DefaultSpanCm, 0.f, 0.f, 0.f);
        RT->Filter = TF_Nearest;
        RT->AddressX = TA_Clamp;
        RT->AddressY = TA_Clamp;
        RT->bAutoGenerateMips = false;
        RT->SRGB = false;
        RT->InitCustomFormat(Resolution, Resolution, PF_R32_FLOAT, true);
        RT->UpdateResourceImmediate(true);
    }
    RenderTarget = RT;

    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.OverrideLevel = World.PersistentLevel;
    AActor* Actor = World.SpawnActor<AActor>(Params);
    if (!Actor) return;
    CaptureActor = Actor;

    auto* Root = NewObject<USceneComponent>(Actor, TEXT("ShelterRoot"), RF_Transient);
    Actor->SetRootComponent(Root);
    Root->RegisterComponent();

    // Standalone unlit orthographic SceneDepth capture (bRenderInMainRenderer = false).
    // Running outside the main view's FDeferredShadingSceneRenderer avoids UE6's StochasticLighting
    // TileClassificationMarkGBuffer null dereference on CustomRenderPass re-capture across camera cuts.
    auto* Cap = NewObject<USceneCaptureComponent2D>(Actor, TEXT("ShelterCapture"), RF_Transient);
    Cap->SetupAttachment(Root);
    Cap->ProjectionType = ECameraProjectionMode::Orthographic;
    Cap->OrthoWidth = DefaultWidthCm;
    Cap->bAutoCalculateOrthoPlanes = false;
    Cap->bOverride_CustomNearClippingPlane = true;
    Cap->CustomNearClippingPlane = 0.f;
    Cap->MaxViewDistanceOverride = DefaultSpanCm;
    Cap->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
    Cap->bRenderInMainRenderer = false;
    Cap->bCaptureEveryFrame = false;
    Cap->bCaptureOnMovement = false;
    Cap->bAlwaysPersistRenderingState = false;
    Cap->bUseRayTracingIfEnabled = false;
    Cap->TextureTarget = RT;
    Cap->ProfilingEventName = TEXT("SCSkyShelter");
    Cap->RegisterComponent();

    // OnRegister resets ShowFlags from archetype; strip every pass that does not contribute opaque depth.
    Cap->ShowFlags.DisableFeaturesForUnlit(false);
    auto& Prim = Cap->ShowFlags.AsMutable<FPrimitiveShowFlags>();
    Prim.SetDecals(false);
    Prim.SetTranslucency(false);
    Prim.SetParticles(false);
    Prim.SetTextRender(false);
    Prim.SetPaper2DSprites(false);
    Prim.SetHair(false);
    Prim.SetWidgetComponents(false);
    Prim.SetMediaPlanes(false);
    Prim.SetInstancedGrass(false);
    auto& Light = Cap->ShowFlags.AsMutable<FLightingShowFlags>();
    Light.SetLighting(false);
    Light.SetDeferredLighting(false);
    Light.SetDeferredAtmospherePass(false);
    Light.SetDynamicShadows(false);
    Light.SetFog(false);
    Light.SetVolumetricFog(false);
    Light.SetCloud(false);
    Light.SetSkyLighting(false);
    Light.SetGlobalIllumination(false);
    Light.SetAmbientOcclusion(false);
    Light.SetScreenSpaceAO(false);
    Light.SetDistanceFieldAO(false);
    Light.SetReflectionEnvironment(false);
    Light.SetScreenSpaceReflections(false);
    Light.SetLumenGlobalIllumination(false);
    Light.SetLumenReflections(false);
    Light.SetMegaLights(false);
    Light.SetPointLights(false);
    Light.SetSpotLights(false);
    Light.SetRectLights(false);
    auto& PP = Cap->ShowFlags.AsMutable<FPostProcessShowFlags>();
    PP.SetPostProcessing(false);
    PP.SetAntiAliasing(false);
    PP.SetTemporalAA(false);
    PP.SetMotionBlur(false);
    PP.SetSeparateTranslucency(false);
    PP.SetBloom(false);
    PP.SetEyeAdaptation(false);
    PP.SetDepthOfField(false);

    Actor->AddInstanceComponent(Cap);
    Capture = Cap;
    bForceRecapture = true;
    UE_LOGF(LogSCSkyShelter, Display, "SKY_SHELTER installed rt=%ls main_renderer=0", *RT->GetPathName());
}

void FSCSkyShelter::DestroyCaptureActor()
{
    if (AActor* Actor = CaptureActor.Get(); Actor && Actor->GetWorld() && !Actor->GetWorld()->bIsTearingDown)
        Actor->Destroy();
    CaptureActor.Reset();
    Capture.Reset();
    DebugOverlay.Reset();
    RenderTarget.Reset();
}

void FSCSkyShelter::SyncGlassProxies(UWorld& World)
{
    // Remove proxies whose source canopy disappeared, hid, or stopped qualifying.
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Stale;
    for (const auto& [Source, Proxy] : GlassProxies)
    {
        if (!Source.IsValid() || !Proxy.IsValid() || !IsExteriorGlassComponent(Source.Get()))
            Stale.Add(Source);
    }
    for (const TWeakObjectPtr<UStaticMeshComponent>& Key : Stale)
    {
        if (TWeakObjectPtr<UStaticMeshComponent>* Found = GlassProxies.Find(Key); Found && Found->IsValid())
        {
            UnregisterShelterProxy(Found->Get());
            Found->Get()->DestroyComponent();
        }
        GlassProxies.Remove(Key);
    }

    const int32 PrevCount = GlassProxies.Num();
    UMaterialInterface* OpaqueMat = nullptr;
    for (TActorIterator<ASCVehicle> It(&World); It; ++It)
    {
        ASCVehicle* Vehicle = *It;
        if (!IsValid(Vehicle) || Vehicle->IsHidden()) continue;
        TInlineComponentArray<UStaticMeshComponent*> Meshes(Vehicle);
        for (UStaticMeshComponent* Comp : Meshes)
        {
            if (!IsExteriorGlassComponent(Comp) || GlassProxies.Contains(Comp)) continue;
            if (!OpaqueMat)
            {
                OpaqueMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/MI_SC_Fallback_TwoSided.MI_SC_Fallback_TwoSided"),
                                                           nullptr, LOAD_NoWarn | LOAD_Quiet);
                if (!OpaqueMat)
                    OpaqueMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
            }
            if (!OpaqueMat) return;
            UStaticMeshComponent* Proxy = nullptr;
            if (const auto* ISM = Cast<UInstancedStaticMeshComponent>(Comp))
            {
                auto* ProxyISM = NewObject<UInstancedStaticMeshComponent>(Vehicle, NAME_None, RF_Transient);
                ProxyISM->SetStaticMesh(Comp->GetStaticMesh());
                const int32 NumInst = ISM->GetInstanceCount();
                for (int32 I = 0; I < NumInst; ++I)
                {
                    FTransform InstT;
                    if (ISM->GetInstanceTransform(I, InstT, false)) ProxyISM->AddInstance(InstT, false);
                }
                Proxy = ProxyISM;
            }
            else
            {
                Proxy = NewObject<UStaticMeshComponent>(Vehicle, NAME_None, RF_Transient);
                Proxy->SetStaticMesh(Comp->GetStaticMesh());
            }
            // Isolate proxies completely from lighting, Lumen, distance fields, ray tracing, reflections and shadows.
            Proxy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Proxy->SetCastShadow(false);
            Proxy->bCastDynamicShadow = false;
            Proxy->bCastStaticShadow = false;
            Proxy->bCastContactShadow = false;
            Proxy->bAffectDynamicIndirectLighting = false;
            Proxy->bAffectIndirectLightingWhileHidden = false;
            Proxy->bAffectDistanceFieldLighting = false;
            Proxy->bVisibleInRayTracing = false;
            Proxy->bVisibleInReflectionCaptures = false;
            Proxy->bVisibleInRealTimeSkyCaptures = false;
            Proxy->SetVisibleInSceneCaptureOnly(true);
            const int32 NumMats = Comp->GetNumMaterials();
            for (int32 M = 0; M < NumMats; ++M)
            {
                UMaterialInterface* SlotMat = Comp->GetMaterial(M);
                Proxy->SetMaterial(M, FSCMaterialBuilder::IsGlassMaster(SlotMat) ? OpaqueMat : SlotMat);
            }
            // Attached with identity relative transform so animated canopies move their depth proxy in lockstep.
            Proxy->SetupAttachment(Comp);
            Proxy->SetRelativeTransform(FTransform::Identity);
            Proxy->RegisterComponent();
            GlassProxies.Add(Comp, Proxy);
            RegisterShelterProxy(Proxy);
        }
    }
    if (GlassProxies.Num() != PrevCount)
        UE_LOGF(LogSCSkyShelter, Display, "SKY_SHELTER glass_proxies=%d", GlassProxies.Num());
}

void FSCSkyShelter::DestroyGlassProxies()
{
    for (auto& [Source, Proxy] : GlassProxies)
    {
        if (Proxy.IsValid())
        {
            UnregisterShelterProxy(Proxy.Get());
            Proxy->DestroyComponent();
        }
    }
    GlassProxies.Reset();
}

uint64 FSCSkyShelter::ComputeVehicleFingerprint(UWorld& World, const FSCSkyShelterBasis& Window) const
{
    uint64 Hash = 14695981039346656037ULL;
    for (TActorIterator<ASCVehicle> It(&World); It; ++It)
    {
        const ASCVehicle* Vehicle = *It;
        if (!IsValid(Vehicle) || Vehicle->IsHidden()) continue;
        // Hash only visible non-proxy primitives overlapping the capture window, quantized to whole texels.
        TInlineComponentArray<UPrimitiveComponent*> Prims(Vehicle);
        for (const UPrimitiveComponent* P : Prims)
        {
            if (!FSCMeshes::IsInspectionComponent(P) || !P->IsRegistered() || !P->IsVisible() || P->bVisibleInSceneCaptureOnly) continue;
            if (!SphereOverlapsWindow(P->Bounds, Window)) continue;
            Hash = HashCombine64(Hash, uint64(P->GetUniqueID()));
            if (const auto* Rig = Cast<USCRigComponent>(P))
                Hash = HashCombine64(Hash, Rig->PoseEvaluations);
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.Origin.X));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.Origin.Y));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.Origin.Z));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.BoxExtent.X));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.BoxExtent.Y));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.BoxExtent.Z));
        }
    }
    return Hash;
}

void FSCSkyShelter::UpdateView(const FVector& ViewPosition, double NowSec, bool bImmediateCapture)
{
    LastViewPosition = ViewPosition;
    bHasView = true;
    LastCaptureRequest = ECaptureRequest::None;

    UWorld* World = Installed.Get();
    if (!World || World->bIsTearingDown || !ShouldCapture()) return;

    EnsureCaptureActor(*World);
    USceneCaptureComponent2D* Cap = Capture.Get();
    if (!Cap) return;

    const double TimeSec = NowSec >= 0.0 ? NowSec : World->GetTimeSeconds();
    const FSCSkyShelterBasis Frame =
        FSCSkyShelterBasis::Make(WantedUp, FVector::ZeroVector, DefaultWidthCm, DefaultTopOffsetCm, DefaultSpanCm, DefaultBiasCm);
    const FVector Snapped = FSCSkyShelterBasis::Snap(ViewPosition, Frame.Right, Frame.Forward, Frame.Up, SnapStepCm, VerticalSnapCm);
    const FSCSkyShelterBasis Window =
        FSCSkyShelterBasis::Make(WantedUp, Snapped, DefaultWidthCm, DefaultTopOffsetCm, DefaultSpanCm, DefaultBiasCm);
    const uint64 VehicleHash = ComputeVehicleFingerprint(*World, Window);

    const bool bMovedCell = !bHasCapturedOnce || !Snapped.Equals(Basis.Origin, 1.0);
    const bool bUpChanged = !bHasCapturedOnce || (Window.Up | Basis.Up) < 0.9999;
    const bool bVehiclesChanged = !bHasCapturedOnce || VehicleHash != LastVehicleHash;
    const double SinceLast = TimeSec - LastCaptureTimeSec;
    const bool bImmediate = bForceRecapture || bMovedCell || bUpChanged;
    const bool bMoverDue = bVehiclesChanged && SinceLast >= MinRecaptureIntervalSec;
    // Periodic refresh while wet catches non-vehicle movers (place doors, removed roofs) without actor registration.
    const bool bPeriodicDue = bHasCapturedOnce && SinceLast >= MaxRefreshIntervalSec;
    const bool bFlushDeferred = bImmediateCapture && bDeferredPending;
    const bool bEveryFrame = CVarShelterEveryFrame.GetValueOnGameThread() != 0;
    Cap->bCaptureEveryFrame = bEveryFrame;

    if (bVehiclesChanged || !bHasCapturedOnce) SyncGlassProxies(*World);

    if (bImmediate || bMoverDue || bPeriodicDue || bFlushDeferred || bEveryFrame)
    {
        LastVehicleHash = VehicleHash;
        TriggerCapture(*World, Snapped, Window.Up, TimeSec, bImmediateCapture);
    }
    else
    {
        // Keep non-shelter weather parameters live even on idle frames where no depth recapture is needed.
        PushParameters(*World, true);
    }
}

void FSCSkyShelter::TriggerCapture(UWorld& World, const FVector& SnappedOrigin, const FVector& Up, double NowSec,
                                   bool bImmediateCapture)
{
    USceneCaptureComponent2D* Cap = Capture.Get();
    if (!Cap) return;

    Basis = FSCSkyShelterBasis::Make(Up, SnappedOrigin, DefaultWidthCm, DefaultTopOffsetCm, DefaultSpanCm, DefaultBiasCm);
    Cap->SetWorldLocationAndRotation(Basis.CameraLocation(), Basis.CameraRotation());
    if (!Cap->bCaptureEveryFrame)
    {
        if (bImmediateCapture)
        {
            Cap->CaptureScene();
            LastCaptureRequest = ECaptureRequest::Immediate;
            bDeferredPending = false;
        }
        else
        {
            Cap->CaptureSceneDeferred();
            LastCaptureRequest = ECaptureRequest::Deferred;
            bDeferredPending = true;
        }
    }
    else
    {
        LastCaptureRequest = ECaptureRequest::Deferred;
        bDeferredPending = false;
    }

    ++CaptureCount;
    LastCaptureTimeSec = NowSec;
    bCaptureActive = true;
    bHasCapturedOnce = true;
    bForceRecapture = false;
    PushParameters(World, true);
    UE_LOGF(LogSCSkyShelter, Verbose, "SKY_SHELTER capture=%d origin=(%.0f,%.0f,%.0f) up=(%.2f,%.2f,%.2f) proxies=%d",
            CaptureCount, Basis.Origin.X, Basis.Origin.Y, Basis.Origin.Z, Basis.Up.X, Basis.Up.Y, Basis.Up.Z, GlassProxies.Num());
}

void FSCSkyShelter::ClearParameters(UWorld& World)
{
    if (!bParametersPushed) return;
    ZeroParameters(&World);
    bParametersPushed = false;
}

void FSCSkyShelter::PushParameters(UWorld& World, bool bActive)
{
    UMaterialParameterCollection* Mpc = LoadWeatherMpc();
    UMaterialParameterCollectionInstance* Inst = Mpc ? World.GetParameterCollectionInstance(Mpc) : nullptr;
    if (!Inst) return;

    const float Wet = GetEffectiveWetness();
    bParametersPushed = true;
    FVector3f OriginHi, OriginLo;
    FSCSkyShelterBasis::SplitOrigin(Basis.Origin, OriginHi, OriginLo);

    Inst->SetScalarParameterValue(TEXT("ShelterActive"), bActive ? 1.f : 0.f);
    Inst->SetScalarParameterValue(TEXT("ShelterInvWidth"), 1.f / Basis.WidthCm);
    Inst->SetScalarParameterValue(TEXT("ShelterTopOffset"), Basis.TopOffsetCm);
    Inst->SetScalarParameterValue(TEXT("ShelterSpan"), Basis.SpanCm);
    Inst->SetScalarParameterValue(TEXT("ShelterBias"), Basis.BiasCm);
    Inst->SetScalarParameterValue(TEXT("Wetness"), Wet);
    Inst->SetScalarParameterValue(TEXT("Drying"), FMath::Clamp(WeatherState.Drying, 0.f, 1.f));
    Inst->SetScalarParameterValue(TEXT("RainIntensity"), WeatherState.RainIntensity);
    Inst->SetScalarParameterValue(TEXT("SnowAmount"), WeatherState.bLow ? 0.f : WeatherState.SnowAmount);
    Inst->SetScalarParameterValue(TEXT("SnowIntensity"), WeatherState.bLow ? 0.f : WeatherState.SnowIntensity);
    Inst->SetScalarParameterValue(TEXT("WeatherTime"), WeatherState.WeatherTime);
    Inst->SetScalarParameterValue(TEXT("PuddleRoughnessFloor"),
                                  ComputePuddleRoughnessFloor(EffectiveReflectionQuality(), WeatherState.bLow));

    Inst->SetVectorParameterValue(TEXT("ShelterOriginHi"), FLinearColor(OriginHi.X, OriginHi.Y, OriginHi.Z, 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterOriginLo"), FLinearColor(OriginLo.X, OriginLo.Y, OriginLo.Z, 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterRight"), FLinearColor(float(Basis.Right.X), float(Basis.Right.Y), float(Basis.Right.Z), 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterForward"), FLinearColor(float(Basis.Forward.X), float(Basis.Forward.Y), float(Basis.Forward.Z), 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterUp"), FLinearColor(float(Basis.Up.X), float(Basis.Up.Y), float(Basis.Up.Z), 0.f));
    Inst->SetVectorParameterValue(TEXT("WeatherWind"), FLinearColor(float(WeatherState.WindCmS.X), float(WeatherState.WindCmS.Y), float(WeatherState.WindCmS.Z), 0.f));
}

void FSCSkyShelter::ApplyDebugOverlay(UWorld& World, bool bShow)
{
    if (!bShow)
    {
        if (UPostProcessComponent* PP = DebugOverlay.Get())
        {
            PP->bEnabled = false;
            PP->DestroyComponent();
        }
        DebugOverlay.Reset();
        return;
    }

    AActor* Actor = CaptureActor.Get();
    UMaterialInterface* DebugMat = LoadShelterDebugMaterial();
    if (!Actor || !DebugMat) return;

    UPostProcessComponent* PP = DebugOverlay.Get();
    if (!PP)
    {
        PP = NewObject<UPostProcessComponent>(Actor, TEXT("ShelterDebugOverlay"), RF_Transient);
        PP->bUnbound = true;
        PP->Priority = 200;
        PP->Settings.AddBlendable(DebugMat, 1.f);
        PP->SetupAttachment(Actor->GetRootComponent());
        PP->RegisterComponent();
        Actor->AddInstanceComponent(PP);
        DebugOverlay = PP;
    }
    PP->bEnabled = true;
}

void FSCSkyShelter::Remove()
{
    GActiveShelters.Remove(this);
    if (DebugToggleHandle.IsValid())
    {
        if (IConsoleVariable* Var = CVarShelterView.AsVariable()) Var->OnChangedDelegate().Remove(DebugToggleHandle);
        DebugToggleHandle.Reset();
    }
    DestroyGlassProxies();
    DestroyCaptureActor();
    if (UWorld* World = Installed.Get(); World && !World->bIsTearingDown) ClearParameters(*World);
    bParametersPushed = false;
    Installed.Reset();
    bDeferredPending = false;
    LastCaptureRequest = ECaptureRequest::None;
    WeatherState = {};
    WantedUp = FVector::UpVector;
    LastVehicleHash = 0;
    LastCaptureTimeSec = -1e9;
    bSkyOn = false;
    bHasView = false;
    bCaptureActive = false;
    bForceRecapture = false;
    bHasCapturedOnce = false;
}
