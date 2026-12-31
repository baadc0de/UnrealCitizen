"""Body-space Stokes-Gerstner wave packets, lasting lacy/streaky foam, crest scatter and rain ripples for M_SC_PlanetSea.

All packet constants and carrier tables are read from UCPlanetSea.h so C++ evaluation,
tests and the GPU material share one source of numbers.
"""

import math
from pathlib import Path
import re


HERE = Path(__file__).resolve().parent
SEA_HEADER = HERE.parents[1] / "game/Source/UnrealCitizen/Private/Planet/UCPlanetSea.h"


def _load_sea_constants():
    text = SEA_HEADER.read_text(encoding="utf-8")

    def scalar(name):
        m = re.search(rf"\b{name}\s*=\s*([0-9.eE+-]+)f?\s*;", text)
        if not m:
            raise RuntimeError(f"UCPlanetSea.h: missing scalar {name}")
        return float(m.group(1))

    def array(name):
        m = re.search(rf"\b{name}\s*\[[^\]]*\]\s*=\s*\{{([^}}]+)\}}\s*;", text)
        if not m:
            raise RuntimeError(f"UCPlanetSea.h: missing array {name}")
        return [float(x.strip().rstrip("f")) for x in m.group(1).split(",") if x.strip()]

    cm = re.search(r"\bCarriers\s*\[[^\]]*\]\s*=\s*\{(.*?)\}\s*;", text, re.S)
    if not cm:
        raise RuntimeError("UCPlanetSea.h: missing Carriers table")
    carriers = [
        tuple(float(x.strip().rstrip("f")) for x in row.split(","))
        for row in re.findall(r"\{([^{}]+)\}", cm.group(1))
    ]
    if len(carriers) != int(scalar("CarrierCount")):
        raise RuntimeError(f"UCPlanetSea.h: expected {int(scalar('CarrierCount'))} carriers, found {len(carriers)}")

    return dict(
        period=scalar("PeriodSeconds"),
        cell_m=scalar("WaveCellM"),
        gravity=scalar("GravityMps2"),
        fetch_m=scalar("FetchM"),
        max_wpo_cm=scalar("MaxWpoDisplacementCm"),
        stokes=scalar("StokesSharpness"),
        lee_max=scalar("LeeAsymmetryMax"),
        depth_cap=scalar("ShallowDepthCapRatio"),
        foam_low=scalar("FoamFoldLow"),
        foam_high=scalar("FoamFoldHigh"),
        band_count=int(scalar("BandCount")),
        wpo_bands=int(scalar("WpoBandCount")),
        band_sizes=[int(v) for v in array("BandSizes")],
        wpo_carriers=int(scalar("WpoCarrierCount")),
        fade_start=array("DefaultFadeStartM"),
        fade_end=array("DefaultFadeEndM"),
        band_cells=[int(v) for v in array("BandCells")],
        band_phase_warp=array("BandPhaseWarp"),
        group_speed=array("GroupSpeedMps"),
        shallow_depth=array("ShallowDepthM"),
        foam_lags=array("FoamLagSeconds"),
        foam_weights=array("FoamLagWeights"),
        carriers=carriers,
    )


SEA_CONSTANTS = _load_sea_constants()


def _hlsl_carrier_tables(carriers, period, cell_m):
    # Precompute directional basis (cosSp, sinSp*cosRo, sinSp*sinRo) and whole-period cycle count
    # at material-build time so vertex and pixel shaders do zero constant trig/sqrt per carrier.
    basis_rows = []
    spec_rows = []
    for (w, dlnw, sp, ro, q) in carriers:
        csp, ssp = math.cos(sp), math.sin(sp)
        cro, sro = math.cos(ro), math.sin(ro)
        dir_wt = 0.45 + 0.55 * (math.cos(0.5 * sp) ** 4)
        cycles = round(period * math.sqrt(1.5607765 / w))
        basis_rows.append(f"    float4({csp:.6f}, {ssp * cro:.6f}, {ssp * sro:.6f}, {cycles:.1f})")
        spec_rows.append(f"    float4({w:.4f}, {math.sqrt(dlnw) * dir_wt:.6f}, {q:.4f}, {cell_m / w:.6f})")
    return ",\n".join(basis_rows), ",\n".join(spec_rows)


_CARRIER_BASIS, _CARRIER_SPEC = _hlsl_carrier_tables(
    SEA_CONSTANTS["carriers"], SEA_CONSTANTS["period"], SEA_CONSTANTS["cell_m"]
)
_BAND_CELLS = ", ".join(str(x) for x in SEA_CONSTANTS["band_cells"])
_BAND_PHASE_WARP = ", ".join(f"{x:.4f}" for x in SEA_CONSTANTS["band_phase_warp"])
_GROUP_SPEED = ", ".join(f"{x:.4f}" for x in SEA_CONSTANTS["group_speed"])
_SHALLOW_DEPTH = ", ".join(f"{x:.4f}" for x in SEA_CONSTANTS["shallow_depth"])
_FOAM_LAGS = ", ".join(f"{x:.4f}" for x in SEA_CONSTANTS["foam_lags"])
_FOAM_WEIGHTS = ", ".join(f"{x:.4f}" for x in SEA_CONSTANTS["foam_weights"])


_SEA_COMMON = f"""
struct FSeaWave
{{
    float4 Corner(int3 Cell)
    {{
        uint3 c = asuint(Cell);
        uint h = c.x * 1597334677u ^ c.y * 3812015801u ^ c.z * 2798796415u;
        h = (h ^ (h >> 16)) * 0x7feb352du;
        h = (h ^ (h >> 15)) * 0x846ca68bu;
        h ^= h >> 16;
        return float4(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u, h >> 24) / 255.0;
    }}

    float4 Sample(int3 Origin, float3 Local)
    {{
        int3 c = Origin + int3(floor(Local));
        float3 t = frac(Local);
        t = t * t * (3.0 - 2.0 * t);
        float4 a = lerp(Corner(c), Corner(c + int3(1, 0, 0)), t.x);
        float4 b = lerp(Corner(c + int3(0, 1, 0)), Corner(c + int3(1, 1, 0)), t.x);
        float4 d = lerp(Corner(c + int3(0, 0, 1)), Corner(c + int3(1, 0, 1)), t.x);
        float4 e = lerp(Corner(c + int3(0, 1, 1)), Corner(c + int3(1, 1, 1)), t.x);
        return lerp(lerp(a, b, t.y), lerp(d, e, t.y), t.z);
    }}

    // Split dot(K, Origin + Local) so 256 m cell borders have sub-micrometer phase continuity in float32.
    float SplitPhase(float3 K, int3 Origin, float3 Local)
    {{
        float3 kInt = round(K);
        float3 kRem = K - kInt;
        float3 kHi = floor(kRem * 512.0) * (1.0 / 512.0);
        float3 kLo = kRem - kHi;
        float3 o = float3(Origin);
        float3 cf = frac(kHi * o) + kLo * o;
        return frac(cf.x + cf.y + cf.z + dot(K, Local));
    }}

    // Hoisted JONSWAP (Hasselmann et al., 1973) + Pierson-Moskowitz (1964) spectrum parameters for WindSpeed.
    // Returns float4(wp, sqrt(2*alphaJ), log(gamma), calmWpo).
    float4 SpectrumParams(float windMps)
    {{
        float U = max(windMps, 0.25);
        float G = {SEA_CONSTANTS["gravity"]:.5f};
        float F = {SEA_CONSTANTS["fetch_m"]:.1f};
        float wp = max(0.855 * G / U, 22.0 * pow((G * G) / (U * F), 1.0 / 3.0));
        float alphaJ = max(0.0081, 0.076 * pow((U * U) / (G * F), 0.22));
        float gamma = 1.0 + 2.3 * smoothstep(9.0, 17.0, U);
        float calmWpo = smoothstep(0.0, 2.5, U);
        return float4(wp, sqrt(2.0 * alphaJ), log(gamma), calmWpo);
    }}

    float CarrierSlope(float wavelengthM, float rootDlnWDir, bool bRipple, float4 sp, float calmRipple)
    {{
        float w = sqrt({SEA_CONSTANTS["gravity"]:.5f} * 6.28318530718 / wavelengthM);
        float r = sp.x / w;
        float r2 = r * r;
        float pm = exp(-0.625 * r2 * r2);
        float sigma = w <= sp.x ? 0.07 : 0.09;
        float d = (w - sp.x) / (sigma * sp.x);
        float peak = exp(sp.z * 0.5 * exp(-0.5 * d * d));
        float calm = bRipple ? calmRipple : sp.w;
        float gain = bRipple ? 0.38 : 1.00;
        return sp.y * rootDlnWDir * pm * peak * calm * gain;
    }}

    // Smooth value noise plus analytical 3D gradient for stripe-free isotropic micro-ripples and foam relief.
    float3 SampleGrad(int3 Origin, float3 Local)
    {{
        int3 c = Origin + int3(floor(Local));
        float3 f = frac(Local);
        float3 t = f * f * (3.0 - 2.0 * f);
        float3 dt = 6.0 * f * (1.0 - f);
        float c000 = Corner(c).x;
        float c100 = Corner(c + int3(1, 0, 0)).x;
        float c010 = Corner(c + int3(0, 1, 0)).x;
        float c110 = Corner(c + int3(1, 1, 0)).x;
        float c001 = Corner(c + int3(0, 0, 1)).x;
        float c101 = Corner(c + int3(1, 0, 1)).x;
        float c011 = Corner(c + int3(0, 1, 1)).x;
        float c111 = Corner(c + int3(1, 1, 1)).x;
        float x00 = lerp(c000, c100, t.x), x10 = lerp(c010, c110, t.x);
        float x01 = lerp(c001, c101, t.x), x11 = lerp(c011, c111, t.x);
        float y0 = lerp(x00, x10, t.y), y1 = lerp(x01, x11, t.y);
        float gx = lerp(lerp(c100 - c000, c110 - c010, t.y), lerp(c101 - c001, c111 - c011, t.y), t.z) * dt.x;
        float gy = lerp(x10 - x00, x11 - x01, t.z) * dt.y;
        float gz = (y1 - y0) * dt.z;
        return float3(gx, gy, gz);
    }}
}};

// xyz = (cosSpread, sinSpread*cosRoll, sinSpread*sinRoll), w = whole cycles per 64 s period.
static const float4 carrierBasis[{len(SEA_CONSTANTS["carriers"])}] = {{
{_CARRIER_BASIS}
}};
// x = wavelengthM, y = sqrt(BinDlnW)*dirWeight, z = chopQ, w = WaveCellM / wavelengthM.
static const float4 carrierSpec[{len(SEA_CONSTANTS["carriers"])}] = {{
{_CARRIER_SPEC}
}};
static const int cells[4] = {{ {_BAND_CELLS} }};
static const float bandPhaseWarp[4] = {{ {_BAND_PHASE_WARP} }};
static const float groupSpeed[4] = {{ {_GROUP_SPEED} }};
static const float shallowDepth[4] = {{ {_SHALLOW_DEPTH} }};
static const float foamLags[4] = {{ {_FOAM_LAGS} }};
static const float foamWeights[4] = {{ {_FOAM_WEIGHTS} }};
const float periodSeconds = {SEA_CONSTANTS["period"]:.4f};
const float waveCellM = {SEA_CONSTANTS["cell_m"]:.4f};
const float stokesSharpness = {SEA_CONSTANTS["stokes"]:.4f};
const float leeAsymMax = {SEA_CONSTANTS["lee_max"]:.4f};
const float shallowDepthCap = {SEA_CONSTANTS["depth_cap"]:.4f};
"""


SEA_WPO = _SEA_COMMON + """
float bandFade[3] = {
    SeaWaveEnable >= 0.5 ? (1.0 - smoothstep(FadeStartM.x, FadeEndM.x, Metres)) : 0.0,
    SeaWaveEnable >= 1.5 ? (1.0 - smoothstep(FadeStartM.y, FadeEndM.y, Metres)) : 0.0,
    SeaWaveEnable >= 2.5 ? (1.0 - smoothstep(FadeStartM.z, FadeEndM.z, Metres)) : 0.0
};
if ((bandFade[0] + bandFade[1] + bandFade[2]) <= 0.0 || WindSpeed <= 0.05 || Depth <= 0.0)
    return float3(0.0, 0.0, 0.0);

float3 p = float3(XY, ZCell.x);
int3 origin = int3(round(float3(CellXY, ZCell.y)));
float3 up = normalize(float3(origin) + p);
float windLen = length(WindDirection);
float3 w0 = windLen > 1e-5 ? (WindDirection / windLen) : normalize(float3(0.453, 0.731, -0.511));
float3 refAxis = abs(w0.z) < 0.9 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
float3 b1 = normalize(cross(refAxis, w0));
float3 b2 = cross(w0, b1);

FSeaWave sea;
float4 sp = sea.SpectrumParams(WindSpeed);
float beta = leeAsymMax * smoothstep(6.0, 16.0, WindSpeed);
float heightM = 0.0;
float3 chopM = 0.0;
int idx = 0;

[unroll] for (int band = 0; band < 3; ++band)
{
    float bf = bandFade[band];
    [branch] if (bf > 0.0)
    {
        float3 travel = w0 * (periodSeconds * groupSpeed[band] / waveCellM);
        float3 sampleAt = (p - WavePhase * travel) * cells[band];
        int3 cell = origin * cells[band];
        float4 packet = sea.Sample(cell, sampleAt);
        [branch] if (WavePhase > 0.875)
            packet = lerp(packet, sea.Sample(cell, sampleAt + cells[band] * travel), smoothstep(0.875, 1.0, WavePhase));
        float damping = smoothstep(0.04, shallowDepth[band], Depth);
        float warp = bandPhaseWarp[band];
        float gLo = band == 0 ? 0.12 : 0.10;
        float gHi = band == 0 ? 1.72 : 1.62;

        [unroll] for (int w = 0; w < 5; ++w)
        {
            float4 cb = carrierBasis[idx];
            float4 csSpec = carrierSpec[idx];
            float kMag = csSpec.w;
            float3 wVec = (w0 * cb.x + b1 * cb.y + b2 * cb.z) * kMag;
            float3 kProj = wVec - up * dot(wVec, up);
            float kLenSq = dot(kProj, kProj);
            if (kLenSq > 1e-8)
            {
                float kLen = sqrt(kLenSq);
                float3 kHat = kProj / kLen;
                float gate = lerp(gLo, gHi, smoothstep(0.14, 0.86, packet[(w + 1) & 3]));
                float peakSlope = sea.CarrierSlope(csSpec.x, csSpec.y, false, sp, 1.0) * damping * gate * (kLen / kMag);
                float ampM = peakSlope * (csSpec.x / 6.28318530718);
                float phase = sea.SplitPhase(wVec, origin, p) + warp * (packet[w & 3] - 0.5) - frac(WavePhase * cb.w);
                float sn, cs;
                sincos(6.28318530718 * phase, sn, cs);
                float stokesH = cs + 0.5 * stokesSharpness * peakSlope * (2.0 * cs * cs - 1.0);
                heightM += ampM * stokesH * bf;
                chopM -= kHat * (csSpec.z * ampM * (sn - beta * cs) * bf);
            }
            ++idx;
        }
    }
    else
    {
        idx += 5;
    }
}

// Shallow-water breaking limit: smooth ceiling strictly below 0.6 * Depth so waves never overrun land.
float maxAmpM = max(0.0, shallowDepthCap * Depth);
float dispCap = maxAmpM > 1e-4 ? (maxAmpM / sqrt(maxAmpM * maxAmpM + heightM * heightM + 1e-6)) : 0.0;
return (up * (heightM * dispCap) + chopM * dispCap) * 100.0;
"""


SEA_SURFACE = _SEA_COMMON + f"""
CrestThin = 0.0;
float3 p = float3(XY, ZCell.x);
int3 origin = int3(round(float3(CellXY, ZCell.y)));
float3 up = normalize(float3(origin) + p);
float3 dx = ddx(p), dy = ddy(p);
float pixel = max(length(dx), length(dy));
float shorePixel = min(fwidth(Depth), 0.35);
float distanceFade = 1.0 - smoothstep(600.0, 2800.0, Metres);
float bandFade[3] = {{
    SeaWaveEnable >= 0.5 ? (1.0 - smoothstep(FadeStartM.x, FadeEndM.x, Metres)) : 0.0,
    SeaWaveEnable >= 1.5 ? (1.0 - smoothstep(FadeStartM.y, FadeEndM.y, Metres)) : 0.0,
    SeaWaveEnable >= 2.5 ? (1.0 - smoothstep(FadeStartM.z, FadeEndM.z, Metres)) : 0.0
}};
float base = lerp(0.68, 0.07, smoothstep(0.05, 3.0, Depth));
float width = base * base;

FSeaWave sea;
float4 sp = sea.SpectrumParams(WindSpeed);
float calmRipple = 0.28 + 0.72 * smoothstep(0.0, 7.0, max(WindSpeed, 0.25));

// Precompute per-carrier slopes once for analytical farRough and the main wave loop.
float baseSlopes[20];
float farVar = 0.0;
if (WindSpeed > 0.05)
{{
    int fi = 0;
    [unroll] for (int b = 0; b < 4; ++b)
    {{
        float damp = smoothstep(0.04, shallowDepth[b], Depth);
        [unroll] for (int w = 0; w < 5; ++w)
        {{
            float s = sea.CarrierSlope(carrierSpec[fi].x, carrierSpec[fi].y, b == 3, sp, calmRipple) * damp;
            baseSlopes[fi] = s;
            farVar += 0.34 * s * s;
            ++fi;
        }}
    }}
}}
float farRough = sqrt(sqrt(width * width + 0.75 * farVar));
if (distanceFade <= 0.0 || WindSpeed <= 0.05)
    return float4(0.0, 0.0, farRough, 0.0);

float windLen = length(WindDirection);
float3 w0 = windLen > 1e-5 ? (WindDirection / windLen) : normalize(float3(0.453, 0.731, -0.511));
float3 refAxis = abs(w0.z) < 0.9 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
float3 b1 = normalize(cross(refAxis, w0));
float3 b2 = cross(w0, b1);
float beta = leeAsymMax * smoothstep(6.0, 16.0, WindSpeed);

float2 gradWpo = 0.0;
float2 gradRipple = 0.0;
float jxxN = 1.0, jyyN = 1.0, jxyN = 0.0;
float jxxF[4] = {{ 1.0, 1.0, 1.0, 1.0 }};
float jyyF[4] = {{ 1.0, 1.0, 1.0, 1.0 }};
float jxyF[4] = {{ 0.0, 0.0, 0.0, 0.0 }};
float crestElevM = 0.0;
float gustPatch = 1.0;
float variance = 0.0;
float shoreFoam = 0.0;
int idx = 0;

[unroll] for (int band = 0; band < 4; ++band)
{{
    float packetPixels = pixel * cells[band];
    float packetDetail = 1.0 - smoothstep(0.16, 0.55, packetPixels);
    float4 packet = 0.5;
    [branch] if (packetDetail > 0.0)
    {{
        float3 travel = w0 * (periodSeconds * groupSpeed[band] / waveCellM);
        float3 sampleAt = (p - WavePhase * travel) * cells[band];
        int3 cell = origin * cells[band];
        float4 pattern = sea.Sample(cell, sampleAt);
        [branch] if (WavePhase > 0.875)
            pattern = lerp(pattern, sea.Sample(cell, sampleAt + cells[band] * travel), smoothstep(0.875, 1.0, WavePhase));
        packet = lerp(0.5, pattern, packetDetail);
    }}
    // Reuse Band 1's 32 m drifting packet noise as natural wind-gust ("cat's paw") patches for short ripples.
    if (band == 1)
        gustPatch = lerp(0.42, 1.62, smoothstep(0.16, 0.84, packet.w));

    float warp = bandPhaseWarp[band];
    float gLo = band == 0 ? 0.12 : 0.10;
    float gHi = band == 0 ? 1.72 : 1.62;
    float bf = band < 3 ? bandFade[band] : 0.0;

    [unroll] for (int w = 0; w < 5; ++w)
    {{
        float4 cb = carrierBasis[idx];
        float4 csSpec = carrierSpec[idx];
        float kMag = csSpec.w;
        float3 wVec = (w0 * cb.x + b1 * cb.y + b2 * cb.z) * kMag;
        float3 kProj = wVec - up * dot(wVec, up);
        float kLenSq = dot(kProj, kProj);
        if (kLenSq > 1e-8)
        {{
            float kLen = sqrt(kLenSq);
            float3 kHat = kProj / kLen;
            float projRatio = kLen / kMag;
            float gate = lerp(gLo, gHi, smoothstep(0.14, 0.86, packet[(w + 1) & 3]));
            float gustMod = band >= 2 ? gustPatch : 1.0;
            float peakSlope = baseSlopes[idx] * gate * projRatio * gustMod;
            float footprint = max(abs(dot(wVec, dx)), abs(dot(wVec, dy))) + 0.55 * packetPixels;
            // Gate visibility by packetDetail so un-modulated straight plane waves never emerge at grazing horizon angles.
            float visible = (1.0 - smoothstep(0.18, 0.44, footprint)) * smoothstep(0.0, 0.35, packetDetail);
            variance += 0.5 * peakSlope * peakSlope * (1.0 - visible * visible);

            [branch] if (visible > 0.0 || band < 2)
            {{
                float basePhase = sea.SplitPhase(wVec, origin, p) + warp * (packet[w & 3] - 0.5);
                float phase0 = basePhase - frac(WavePhase * cb.w);
                float sn0, cs0;
                sincos(6.28318530718 * phase0, sn0, cs0);
                float kx = dot(kHat, TangentX);
                float ky = dot(kHat, TangentY);

                if (band < 3)
                {{
                    float dhDth = -peakSlope * (sn0 + 2.0 * stokesSharpness * peakSlope * sn0 * cs0);
                    gradWpo += float2(kx, ky) * (dhDth * visible);
                    float ampM = peakSlope * (csSpec.x / 6.28318530718);
                    float stokesH = cs0 + 0.5 * stokesSharpness * peakSlope * (2.0 * cs0 * cs0 - 1.0);
                    crestElevM += ampM * stokesH * (band < 2 ? 1.0 : visible);

                    float qs = csSpec.z * peakSlope;
                    float asym0 = cs0 + beta * sn0;
                    float qsN = qs * visible * bf;
                    jxxN -= qsN * asym0 * kx * kx;
                    jyyN -= qsN * asym0 * ky * ky;
                    jxyN -= qsN * asym0 * kx * ky;

                    float qsF = qs * (band < 2 ? 1.0 : visible);
                    jxxF[0] -= qsF * asym0 * kx * kx;
                    jyyF[0] -= qsF * asym0 * ky * ky;
                    jxyF[0] -= qsF * asym0 * kx * ky;
                    if (band < 2)
                    {{
                        [unroll] for (int tap = 1; tap < 4; ++tap)
                        {{
                            float pastP = frac(WavePhase - foamLags[tap] / periodSeconds);
                            float snT, csT;
                            sincos(6.28318530718 * (basePhase - frac(pastP * cb.w)), snT, csT);
                            float asymT = csT + beta * snT;
                            jxxF[tap] -= qsF * asymT * kx * kx;
                            jyyF[tap] -= qsF * asymT * ky * ky;
                            jxyF[tap] -= qsF * asymT * kx * ky;
                        }}
                    }}
                }}
                else if (visible > 0.0)
                {{
                    gradRipple += float2(kx, ky) * (-peakSlope * visible * sn0);
                }}
            }}
        }}
        ++idx;
    }}
    if (band == 2)
    {{
        float crest = Depth - lerp(0.07, 0.46, packet.b);
        float ribbon = 1.0 - smoothstep(0.045, 0.12 + shorePixel, abs(crest));
        shoreFoam = 0.42 * ribbon * smoothstep(0.45, 0.72, packet.a) * packetDetail;
    }}
}}

// Match WPO shallow-water breaking ceiling in the surface normal and crest elevation.
float maxAmpM = max(0.0, shallowDepthCap * Depth);
float dispCap = maxAmpM > 1e-4 ? (maxAmpM / sqrt(maxAmpM * maxAmpM + crestElevM * crestElevM + 1e-6)) : 0.0;
crestElevM *= dispCap;

// Exact displaced-surface normal T1 x T2 for the Stokes-Gerstner WPO bands, plus fine wind ripple slope.
float detN = max(0.16, jxxN * jyyN - jxyN * jxyN);
float2 slopeWpo = float2(jxyN * gradWpo.y - jyyN * gradWpo.x, jxyN * gradWpo.x - jxxN * gradWpo.y) * (dispCap / detN);
float2 tangentSlope = slopeWpo - gradRipple * smoothstep(0.05, 0.8, Depth);

// Multi-scale isotropic analytical-gradient ripples (1.5 m, 0.42 m, 0.13 m) modulated by wind-gust patches
// so neither 50 m views nor 2 m downward views ever show parallel fan or corduroy lines.
[branch] if (Metres < 75.0 && Depth > 0.05)
{{
    float depthMask = smoothstep(0.05, 0.8, Depth);
    float windAmp = lerp(0.055, 0.165, saturate(WindSpeed / 16.0)) * depthMask * gustPatch;
    float f0 = (1.0 - smoothstep(26.0, 75.0, Metres)) * (1.0 - smoothstep(0.16, 0.46, pixel * 171.0));
    if (f0 > 0.0)
    {{
        float3 t0 = w0 * (periodSeconds * 0.72 / waveCellM);
        float3 p0 = (p - WavePhase * t0) * 171.0;
        float3 g0 = sea.SampleGrad(origin * 171, p0);
        [branch] if (WavePhase > 0.875)
            g0 = lerp(g0, sea.SampleGrad(origin * 171, p0 + 171.0 * t0), smoothstep(0.875, 1.0, WavePhase));
        tangentSlope += float2(dot(g0, TangentX), dot(g0, TangentY)) * (windAmp * 0.85 * f0);
    }}
    float f1 = (1.0 - smoothstep(8.0, 24.0, Metres)) * (1.0 - smoothstep(0.16, 0.46, pixel * 608.0));
    if (f1 > 0.0)
    {{
        float3 t1 = w0 * (periodSeconds * 0.42 / waveCellM);
        float3 p1 = (p - WavePhase * t1) * 608.0;
        float3 g1 = sea.SampleGrad(origin * 608, p1);
        [branch] if (WavePhase > 0.875)
            g1 = lerp(g1, sea.SampleGrad(origin * 608, p1 + 608.0 * t1), smoothstep(0.875, 1.0, WavePhase));
        tangentSlope += float2(dot(g1, TangentX), dot(g1, TangentY)) * (windAmp * 0.90 * f1);
    }}
    float f2 = (1.0 - smoothstep(2.5, 10.0, Metres)) * (1.0 - smoothstep(0.16, 0.46, pixel * 1968.0));
    if (f2 > 0.0)
    {{
        float3 t2 = w0 * (periodSeconds * 0.22 / waveCellM);
        float3 p2 = (p - WavePhase * t2) * 1968.0;
        float3 g2 = sea.SampleGrad(origin * 1968, p2);
        [branch] if (WavePhase > 0.875)
            g2 = lerp(g2, sea.SampleGrad(origin * 1968, p2 + 1968.0 * t2), smoothstep(0.875, 1.0, WavePhase));
        tangentSlope += float2(dot(g2, TangentX), dot(g2, TangentY)) * (windAmp * 0.65 * f2);
    }}
}}

// Lasting crest foam: dense breaking crest -> lacy web -> wind-aligned streaks -> growing holes & bubbles.
float fold0 = max(0.0, 1.0 - (jxxF[0] * jyyF[0] - jxyF[0] * jxyF[0]));
float depthFoam = smoothstep(0.05, 1.5, Depth);
float foldTrailMax = 0.0;
[unroll] for (int tap = 1; tap < 4; ++tap)
{{
    float foldT = max(0.0, 1.0 - (jxxF[tap] * jyyF[tap] - jxyF[tap] * jxyF[tap]));
    foldTrailMax = max(foldTrailMax, foldT * foamWeights[tap]);
}}
// Slightly wider branch guard so noise-feathered lace edges never clip at the branch boundary.
float guardFold = max(fold0, foldTrailMax) * depthFoam;
float rawCrest = max(
    smoothstep({SEA_CONSTANTS["foam_low"]:.4f}, {SEA_CONSTANTS["foam_high"]:.4f}, fold0),
    smoothstep({SEA_CONSTANTS["foam_low"]:.4f}, {SEA_CONSTANTS["foam_high"]:.4f}, foldTrailMax)) * depthFoam;

float crestFoam = 0.0;
[branch] if (guardFold > {max(0.05, SEA_CONSTANTS["foam_low"] - 0.12):.4f})
{{
    float3 fDrift = w0 * (periodSeconds * 0.55 / waveCellM);
    float coarseDetail = 1.0 - smoothstep(0.18, 0.55, pixel * 64.0);
    float laceDetail = 1.0 - smoothstep(0.18, 0.55, pixel * 256.0);
    float bubbleDetail = 1.0 - smoothstep(0.18, 0.55, pixel * 1024.0);
    float microDetail = (1.0 - smoothstep(6.0, 26.0, Metres)) * (1.0 - smoothstep(0.18, 0.55, pixel * 3072.0));

    float4 cN = 0.5;
    [branch] if (coarseDetail > 0.0)
    {{
        float3 sC = (p - WavePhase * fDrift) * 64.0;
        cN = sea.Sample(origin * 64, sC);
        [branch] if (WavePhase > 0.875)
            cN = lerp(cN, sea.Sample(origin * 64, sC + 64.0 * fDrift), smoothstep(0.875, 1.0, WavePhase));
        cN = lerp(0.5, cN, coarseDetail);
    }}
    float4 lN = 0.5;
    [branch] if (laceDetail > 0.0)
    {{
        // Domain-warp by the continuous 4 m noise so lace tendrils twist organically with zero 256 m cell seam.
        float3 warpOff = (cN.xyz - 0.5) * 0.90;
        float3 sL = (p - WavePhase * fDrift * 0.75) * 256.0 + warpOff;
        lN = sea.Sample(origin * 256, sL);
        [branch] if (WavePhase > 0.875)
            lN = lerp(lN, sea.Sample(origin * 256, sL + 256.0 * fDrift * 0.75), smoothstep(0.875, 1.0, WavePhase));
        lN = lerp(0.5, lN, laceDetail);
    }}
    float4 bN = 0.5;
    [branch] if (bubbleDetail > 0.0)
    {{
        float3 sB = (p - WavePhase * fDrift * 0.5) * 1024.0 + (lN.xyz - 0.5) * 0.50;
        bN = sea.Sample(origin * 1024, sB);
        [branch] if (WavePhase > 0.875)
            bN = lerp(bN, sea.Sample(origin * 1024, sB + 1024.0 * fDrift * 0.5), smoothstep(0.875, 1.0, WavePhase));
        bN = lerp(0.5, bN, bubbleDetail);
    }}
    float3 mGrad = 0.0;
    float mVal = 0.5;
    [branch] if (microDetail > 0.0)
    {{
        float3 sM = (p - WavePhase * fDrift * 0.35) * 3072.0;
        mGrad = sea.SampleGrad(origin * 3072, sM) * microDetail;
        mVal = lerp(0.5, sea.Sample(origin * 3072, sM).x, microDetail);
    }}

    // Seamless wind-aligned foam streaks (cross-wind phase via SplitPhase so zero 256 m seam).
    float3 crossW = cross(up, w0);
    float cwLen = length(crossW);
    crossW = cwLen > 1e-4 ? (crossW / cwLen) : TangentX;
    float streakPhase1 = sea.SplitPhase(crossW * 135.0, origin, p) + (cN.x - 0.5) * 0.65 + (lN.z - 0.5) * 0.18;
    float streakPhase2 = sea.SplitPhase(crossW * 245.0, origin, p) + (cN.y - 0.5) * 0.55;
    float sWave1 = pow(0.5 + 0.5 * cos(6.2831853 * streakPhase1), 3.0);
    float sWave2 = pow(0.5 + 0.5 * cos(6.2831853 * streakPhase2), 4.0);
    float windStreak = saturate(0.72 * sWave1 + 0.48 * sWave2) * smoothstep(0.14, 0.74, cN.w);

    // Cellular lace web with growing dark-water holes as foam ages, plus mandatory <= 0.25 m bubble breakup.
    float ridge1 = 1.0 - abs(lN.x * 2.0 - 1.0);
    float ridge2 = 1.0 - abs(lN.y * 2.0 - 1.0);
    float web = max(ridge1 * ridge1, ridge2 * ridge2 * 0.90);
    float fineWeb = 1.0 - abs(bN.x * 2.0 - 1.0);
    float fineCells = smoothstep(0.22, 0.76, bN.y * 0.55 + fineWeb * 0.45);
    float microPores = smoothstep(0.18, 0.76, mVal * 0.65 + bN.z * 0.35);

    // Feather the fold contour itself with lace & wind streaks so whitecap silhouettes are torn froth, never smooth ovals.
    float edgePerturb = ((cN.x - 0.5) * 0.12 + (web - 0.45) * 0.10 + (windStreak - 0.25) * 0.09) * laceDetail;
    float freshCrest = smoothstep({SEA_CONSTANTS["foam_low"]:.4f}, {SEA_CONSTANTS["foam_high"]:.4f}, fold0 + edgePerturb) * depthFoam;
    float trailCrest = smoothstep({max(0.15, SEA_CONSTANTS["foam_low"] - 0.05):.4f}, {SEA_CONSTANTS["foam_high"]:.4f}, foldTrailMax + edgePerturb * 1.25) * depthFoam;

    // Age: 0 at fresh breaking crest, 1 in trailing wake behind crest.
    float foamAge = saturate((trailCrest - freshCrest * 0.55) / max(max(freshCrest, trailCrest), 1e-4));

    // Fresh crest: dense aerated froth, ALWAYS broken by 0.25 m bubble clusters & 0.08 m pores (no flat white > 0.3 m).
    float freshField = saturate(0.42 * web + 0.38 * fineCells + 0.20 * cN.w);
    float freshCut = smoothstep(lerp(0.62, 0.18, freshCrest), lerp(0.88, 0.54, freshCrest), freshField);
    float poreCarve = smoothstep(0.12, 0.72, 0.48 * fineCells + 0.30 * web + 0.22 * microPores);
    float freshMask = freshCrest * freshCut * poreCarve;

    // Aging wake: cellular lace with age-growing holes + wind-aligned streaks dissolving into bubbles.
    float ageHoleLo = lerp(0.28, 0.56, foamAge);
    float ageHoleHi = lerp(0.62, 0.88, foamAge);
    float laceWake = smoothstep(ageHoleLo, ageHoleHi, 0.60 * web + 0.40 * fineWeb);
    float streakWake = smoothstep(lerp(0.20, 0.44, foamAge), lerp(0.60, 0.82, foamAge),
                                  windStreak * (0.60 + 0.40 * fineCells) + 0.34 * web);
    float trailMask = trailCrest * max(laceWake * 0.92, streakWake * 0.90) * lerp(0.30, 1.0, microPores);

    float nearFoam = saturate(max(freshMask * 0.96, trailMask * 0.90));
    float farFoam = 1.0 - smoothstep(420.0, 1900.0, Metres);
    float distPatch = lerp(0.26 + 0.74 * smoothstep(0.18, 0.82, cN.w * 0.60 + windStreak * 0.40), 1.0, 1.0 - coarseDetail);
    crestFoam = saturate(lerp(rawCrest * 0.50 * distPatch, nearFoam, laceDetail)) * farFoam;

    // Add subtle 3D bubbly micro-normal relief on top of the wave slope so foam catches sun/sky lighting.
    float2 foamBump = float2(dot(mGrad, TangentX), dot(mGrad, TangentY)) * 0.34;
    tangentSlope += foamBump * saturate(crestFoam * 1.4);
}}

// Readable rain rings at 2 m, fading cleanly out by ~15 m (strictly zero work when dry).
// Each ring fades to zero before any of the 6 faces of its 3D integer cell so zero grid seams ever appear on a sphere.
[branch] if (RainIntensity > 0.001 && Metres < 18.0)
{{
    float openToSky = 1.0;
    [branch] if (ShelterActive > 0.5)
    {{
        float2 suv = float2(dot(ShelterRelPos, ShelterRight), dot(ShelterRelPos, ShelterForward)) * ShelterInvWidth + 0.5;
        if (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0)
        {{
            float sd = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, suv, 0).r;
            float sh = dot(ShelterRelPos, ShelterUp);
            if (sd > 0.0 && sh < (ShelterTopOffset - sd) - ShelterBias)
                openToSky = 0.0;
        }}
    }}
    [branch] if (openToSky > 0.0)
    {{
        float rainFade = saturate(RainIntensity) * openToSky * (1.0 - smoothstep(6.0, 16.0, Metres)) * smoothstep(0.05, 0.35, Depth);
        float2 rainSlope = 0.0;
        static const float rainScales[3] = {{ 512.0, 384.0, 640.0 }};
        [unroll] for (int layer = 0; layer < 3; ++layer)
        {{
            float scale = rainScales[layer];
            float3 rp = p * scale + float3(0.37, 0.71, 0.19) * layer;
            int3 rc = origin * int(scale) + int3(floor(rp));
            float3 rf = frac(rp);
            float3 faceDist = min(rf, 1.0 - rf);
            float cellMask = smoothstep(0.0, 0.16, min(faceDist.x, min(faceDist.y, faceDist.z)));
            float4 h = sea.Corner(rc);
            float age = frac(WeatherTime * (0.85 + 0.40 * h.w) + h.z);
            float3 delta = rf - (0.36 + 0.28 * h.xyz);
            delta -= up * dot(delta, up);
            float dist = length(delta);
            float ringR = age * 0.34;
            // Two crisp concentric expanding ripples + early splash impact dimple, strictly seamless across 3D cells.
            float env = exp(-abs(dist - ringR) * 16.0) * (1.0 - age) * smoothstep(0.0, 0.06, age) * cellMask;
            float wave = (cos((dist - ringR) * 56.0) + 0.35 * cos((dist - ringR * 0.65) * 76.0)) * env;
            float splash = exp(-dist * 34.0) * (1.0 - smoothstep(0.0, 0.22, age)) * 0.85 * cellMask;
            float3 dir = dist > 1e-4 ? (delta / dist) : float3(0.0, 0.0, 0.0);
            rainSlope += float2(dot(dir, TangentX), dot(dir, TangentY)) * ((wave + splash) * 0.48);
        }}
        tangentSlope += rainSlope * rainFade;
    }}
}}

float totalFoam = saturate(max(shoreFoam, crestFoam));
// Thin elevated pinched crests transmit greener backlit sun scatter at near/mid range where not covered by opaque foam.
float crestDistFade = 1.0 - smoothstep(140.0, 320.0, Metres);
CrestThin = smoothstep(0.18, 1.35, crestElevM) * smoothstep(0.08, 0.45, fold0) *
            (1.0 - saturate(totalFoam * 1.15)) * smoothstep(2.0, 14.0, Depth) * crestDistFade;

float roughness = sqrt(sqrt(width * width + 0.75 * variance));
roughness = lerp(farRough, roughness, distanceFade);
// Matte scene-lit foam (high roughness, never glossy white paint).
roughness = lerp(roughness, 0.88, saturate(totalFoam * 1.25));
return float4(tangentSlope * distanceFade, roughness, totalFoam * distanceFade);
"""
