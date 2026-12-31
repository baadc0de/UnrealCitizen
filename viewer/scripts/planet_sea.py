"""Body-space Gerstner wave packets, lasting crest foam and rain ripples for M_SC_PlanetSea.

All packet constants and carrier tables are read from UCPlanetSea.h so C++ evaluation,
tests and the GPU material share one source of numbers.
"""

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
        fade_start_m=scalar("DefaultFadeStartM"),
        fade_end_m=scalar("DefaultFadeEndM"),
        max_wpo_cm=scalar("MaxWpoDisplacementCm"),
        foam_low=scalar("FoamFoldLow"),
        foam_high=scalar("FoamFoldHigh"),
        band_sizes=[int(v) for v in array("BandSizes")],
        wpo_carriers=int(scalar("WpoCarrierCount")),
        band_cells=[int(v) for v in array("BandCells")],
        band_phase_warp=array("BandPhaseWarp"),
        group_speed=array("GroupSpeedMps"),
        shallow_depth=array("ShallowDepthM"),
        foam_lags=array("FoamLagSeconds"),
        foam_weights=array("FoamLagWeights"),
        carriers=carriers,
    )


SEA_CONSTANTS = _load_sea_constants()


def _hlsl_carrier_table(carriers):
    rows = [f"    float4({w:.4f}, {d:.4f}, {s:.4f}, {r:.4f})" for (w, d, s, r, _q) in carriers]
    qvals = ", ".join(f"{q:.3f}" for (_w, _d, _s, _r, q) in carriers)
    return ",\n".join(rows), qvals


_CARRIER_ROWS, _CARRIER_Q = _hlsl_carrier_table(SEA_CONSTANTS["carriers"])
_BAND_CELLS = ", ".join(str(x) for x in SEA_CONSTANTS["band_cells"])
_BAND_SIZES = ", ".join(str(x) for x in SEA_CONSTANTS["band_sizes"])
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
        float alphaJ = 0.076 * pow((U * U) / (G * F), 0.22);
        float gamma = 1.0 + 2.3 * saturate((U - 3.5) / 14.5);
        float calmWpo = min(1.0, pow(U / 5.0, 0.6));
        return float4(wp, sqrt(2.0 * alphaJ), log(gamma), calmWpo);
    }}

    float CarrierSlope(float wavelengthM, float binDlnW, bool bRipple, float4 sp, float calmRipple)
    {{
        float w = sqrt({SEA_CONSTANTS["gravity"]:.5f} * 6.28318530718 / wavelengthM);
        float r = sp.x / w;
        float r2 = r * r;
        float pm = exp(-0.625 * r2 * r2);
        float sigma = w <= sp.x ? 0.07 : 0.09;
        float d = (w - sp.x) / (sigma * sp.x);
        float peak = exp(sp.z * 0.5 * exp(-0.5 * d * d));
        float calm = bRipple ? calmRipple : sp.w;
        float gain = bRipple ? 0.72 : 1.08;
        return sp.y * sqrt(binDlnW) * pm * peak * calm * gain;
    }}

    // Smooth value noise plus analytical 3D gradient for stripe-free close-up micro-ripples.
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

static const float4 carriers[{len(SEA_CONSTANTS["carriers"])}] = {{
{_CARRIER_ROWS}
}};
static const float carrierQ[{len(SEA_CONSTANTS["carriers"])}] = {{ {_CARRIER_Q} }};
static const int bandSizes[3] = {{ {_BAND_SIZES} }};
static const int cells[3] = {{ {_BAND_CELLS} }};
static const float bandPhaseWarp[3] = {{ {_BAND_PHASE_WARP} }};
static const float groupSpeed[3] = {{ {_GROUP_SPEED} }};
static const float shallowDepth[3] = {{ {_SHALLOW_DEPTH} }};
static const float foamLags[4] = {{ {_FOAM_LAGS} }};
static const float foamWeights[4] = {{ {_FOAM_WEIGHTS} }};
const float periodSeconds = {SEA_CONSTANTS["period"]:.4f};
const float waveCellM = {SEA_CONSTANTS["cell_m"]:.4f};
"""


SEA_WPO = _SEA_COMMON + """
float wpoFade = SeaWaveEnable * (1.0 - smoothstep(FadeStartM, FadeEndM, Metres));
if (wpoFade <= 0.0 || WindSpeed <= 0.05)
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
float heightM = 0.0;
float3 chopM = 0.0;
int idx = 0;

[unroll] for (int band = 0; band < 2; ++band)
{
    float3 travel = w0 * (periodSeconds * groupSpeed[band] / waveCellM);
    float3 sampleAt = (p - WavePhase * travel) * cells[band];
    int3 cell = origin * cells[band];
    float4 packet = sea.Sample(cell, sampleAt);
    [branch] if (WavePhase > 0.875)
        packet = lerp(packet, sea.Sample(cell, sampleAt + cells[band] * travel), smoothstep(0.875, 1.0, WavePhase));
    float damping = smoothstep(0.04, shallowDepth[band], Depth);
    float warp = bandPhaseWarp[band];

    [unroll] for (int w = 0; w < 6; ++w)
    {
        float4 c = carriers[idx];
        float kMag = waveCellM / c.x;
        float sSp, cSp, sRo, cRo;
        sincos(c.z, sSp, cSp);
        sincos(c.w, sRo, cRo);
        float3 wVec = (w0 * cSp + (b1 * cRo + b2 * sRo) * sSp) * kMag;
        float3 kProj = wVec - up * dot(wVec, up);
        float kLenSq = dot(kProj, kProj);
        if (kLenSq > 1e-8)
        {
            float kLen = sqrt(kLenSq);
            float3 kHat = kProj / kLen;
            float gate = lerp(0.08, 1.60, smoothstep(0.16, 0.84, packet[(w + 1) & 3]));
            float peakSlope = sea.CarrierSlope(c.x, c.y, false, sp, 1.0) * damping * gate * (kLen / kMag);
            float ampM = peakSlope * (c.x / 6.28318530718);
            float cycles = round(periodSeconds * sqrt(1.5607765 * kMag / waveCellM));
            float phase = sea.SplitPhase(wVec, origin, p) + warp * (packet[w & 3] - 0.5) - frac(WavePhase * cycles);
            float sn, cs;
            sincos(6.28318530718 * phase, sn, cs);
            heightM += ampM * cs * wpoFade;
            chopM -= kHat * (carrierQ[idx] * ampM * sn * wpoFade);
        }
        ++idx;
    }
}

return (up * heightM + chopM) * 100.0;
"""


SEA_SURFACE = _SEA_COMMON + f"""
float3 p = float3(XY, ZCell.x);
int3 origin = int3(round(float3(CellXY, ZCell.y)));
float3 up = normalize(float3(origin) + p);
float3 dx = ddx(p), dy = ddy(p);
float pixel = max(length(dx), length(dy));
float shorePixel = min(fwidth(Depth), 0.35);
float distanceFade = 1.0 - smoothstep(500.0, 2600.0, Metres);
float wpoFade = SeaWaveEnable * (1.0 - smoothstep(FadeStartM, FadeEndM, Metres));
float base = lerp(0.68, 0.07, smoothstep(0.05, 3.0, Depth));
float width = base * base;

FSeaWave sea;
float4 sp = sea.SpectrumParams(WindSpeed);
float calmRipple = 0.28 + 0.72 * smoothstep(0.0, 7.0, max(WindSpeed, 0.25));

// Precompute per-carrier slopes once for both analytical farRough and the main wave loop.
float baseSlopes[17];
float farVar = 0.0;
if (WindSpeed > 0.05)
{{
    int fi = 0;
    [unroll] for (int b = 0; b < 3; ++b)
    {{
        float damp = smoothstep(0.04, shallowDepth[b], Depth);
        int count = bandSizes[b];
        for (int w = 0; w < count; ++w)
        {{
            float s = sea.CarrierSlope(carriers[fi].x, carriers[fi].y, b == 2, sp, calmRipple) * damp;
            baseSlopes[fi] = s;
            farVar += 0.35 * s * s;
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

float2 gradWpo = 0.0;
float2 gradRipple = 0.0;
float jxxN = 1.0, jyyN = 1.0, jxyN = 0.0;
float jxxF[4] = {{ 1.0, 1.0, 1.0, 1.0 }};
float jyyF[4] = {{ 1.0, 1.0, 1.0, 1.0 }};
float jxyF[4] = {{ 0.0, 0.0, 0.0, 0.0 }};
float variance = 0.0;
float shoreFoam = 0.0;
int idx = 0;

[unroll] for (int band = 0; band < 3; ++band)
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
    float warp = bandPhaseWarp[band];
    int count = bandSizes[band];

    for (int w = 0; w < count; ++w)
    {{
        float4 c = carriers[idx];
        float kMag = waveCellM / c.x;
        float sSp, cSp, sRo, cRo;
        sincos(c.z, sSp, cSp);
        sincos(c.w, sRo, cRo);
        float3 wVec = (w0 * cSp + (b1 * cRo + b2 * sRo) * sSp) * kMag;
        float3 kProj = wVec - up * dot(wVec, up);
        float kLenSq = dot(kProj, kProj);
        if (kLenSq > 1e-8)
        {{
            float kLen = sqrt(kLenSq);
            float3 kHat = kProj / kLen;
            float projRatio = kLen / kMag;
            float gate = lerp(0.08, 1.60, smoothstep(0.16, 0.84, packet[(w + 1) & 3]));
            float peakSlope = baseSlopes[idx] * gate * projRatio;
            float footprint = max(abs(dot(wVec, dx)), abs(dot(wVec, dy))) + 0.55 * packetPixels;
            // Gate visibility by packetDetail so un-modulated straight plane waves never emerge at grazing horizon angles.
            float visible = (1.0 - smoothstep(0.18, 0.44, footprint)) * smoothstep(0.0, 0.35, packetDetail);
            variance += 0.5 * peakSlope * peakSlope * (1.0 - visible * visible);

            [branch] if (visible > 0.0 || band < 2)
            {{
                float cycles = round(periodSeconds * sqrt(1.5607765 * kMag / waveCellM));
                float basePhase = sea.SplitPhase(wVec, origin, p) + warp * (packet[w & 3] - 0.5);
                float phase0 = basePhase - frac(WavePhase * cycles);
                float sn0, cs0;
                sincos(6.28318530718 * phase0, sn0, cs0);
                float kx = dot(kHat, TangentX);
                float ky = dot(kHat, TangentY);

                if (band < 2)
                {{
                    gradWpo += float2(kx, ky) * (-peakSlope * visible * sn0);
                    float qs = carrierQ[idx] * peakSlope;
                    float qsN = qs * visible * wpoFade;
                    jxxN -= qsN * cs0 * kx * kx;
                    jyyN -= qsN * cs0 * ky * ky;
                    jxyN -= qsN * cs0 * kx * ky;

                    float qsF = qs * (band == 0 ? 1.0 : visible);
                    jxxF[0] -= qsF * cs0 * kx * kx;
                    jyyF[0] -= qsF * cs0 * ky * ky;
                    jxyF[0] -= qsF * cs0 * kx * ky;
                    [unroll] for (int tap = 1; tap < 4; ++tap)
                    {{
                        float pastP = frac(WavePhase - foamLags[tap] / periodSeconds);
                        float csT = cos(6.28318530718 * (basePhase - frac(pastP * cycles)));
                        jxxF[tap] -= qsF * csT * kx * kx;
                        jyyF[tap] -= qsF * csT * ky * ky;
                        jxyF[tap] -= qsF * csT * kx * ky;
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
    if (band == 1)
    {{
        float crest = Depth - lerp(0.07, 0.46, packet.b);
        float ribbon = 1.0 - smoothstep(0.045, 0.12 + shorePixel, abs(crest));
        shoreFoam = 0.42 * ribbon * smoothstep(0.45, 0.72, packet.a) * packetDetail;
    }}
}}

// Exact displaced-surface normal T1 x T2 for the Gerstner WPO bands, plus fine capillary ripple slope.
float detN = max(0.22, jxxN * jyyN - jxyN * jxyN);
float2 slopeWpo = float2(jxyN * gradWpo.y - jyyN * gradWpo.x, jxyN * gradWpo.x - jxxN * gradWpo.y) / detN;
float2 tangentSlope = slopeWpo - gradRipple;

// Close-up isotropic micro-capillary ripples (two analytical-gradient octaves: 50 cm + 14 cm)
// so looking straight down at 2 m shows organic water texture with zero parallel corduroy stripes.
[branch] if (Metres < 22.0 && Depth > 0.05)
{{
    float depthMask = smoothstep(0.05, 0.6, Depth);
    float windAmp = lerp(0.035, 0.105, saturate(WindSpeed / 16.0)) * depthMask;
    float f1 = (1.0 - smoothstep(7.0, 22.0, Metres)) * (1.0 - smoothstep(0.16, 0.46, pixel * 512.0));
    if (f1 > 0.0)
    {{
        float3 t1 = w0 * (periodSeconds * 0.42 / waveCellM);
        float3 p1 = (p - WavePhase * t1) * 512.0;
        float3 g1 = sea.SampleGrad(origin * 512, p1);
        [branch] if (WavePhase > 0.875)
            g1 = lerp(g1, sea.SampleGrad(origin * 512, p1 + 512.0 * t1), smoothstep(0.875, 1.0, WavePhase));
        tangentSlope += float2(dot(g1, TangentX), dot(g1, TangentY)) * (windAmp * 0.85 * f1);
    }}
    float f2 = (1.0 - smoothstep(3.0, 11.0, Metres)) * (1.0 - smoothstep(0.16, 0.46, pixel * 1792.0));
    if (f2 > 0.0)
    {{
        float3 t2 = w0 * (periodSeconds * 0.22 / waveCellM);
        float3 p2 = (p - WavePhase * t2) * 1792.0;
        float3 g2 = sea.SampleGrad(origin * 1792, p2);
        [branch] if (WavePhase > 0.875)
            g2 = lerp(g2, sea.SampleGrad(origin * 1792, p2 + 1792.0 * t2), smoothstep(0.875, 1.0, WavePhase));
        tangentSlope += float2(dot(g2, TangentX), dot(g2, TangentY)) * (windAmp * 0.55 * f2);
    }}
}}

// Lasting crest foam: fresh crest core (tap 0) + trailing lacy wake (taps 1..3), broken up by
// domain-warped two-scale ridged cellular noise (4 m patches + 1 m lace tendrils + 0.25 m bubbles).
float freshCrest = smoothstep({SEA_CONSTANTS["foam_low"]:.4f}, {SEA_CONSTANTS["foam_high"]:.4f},
                              max(0.0, 1.0 - (jxxF[0] * jyyF[0] - jxyF[0] * jxyF[0])));
float trailCrest = 0.0;
[unroll] for (int tap = 1; tap < 4; ++tap)
{{
    float fold = max(0.0, 1.0 - (jxxF[tap] * jyyF[tap] - jxyF[tap] * jxyF[tap]));
    float c = smoothstep({SEA_CONSTANTS["foam_low"]:.4f}, {SEA_CONSTANTS["foam_high"]:.4f}, fold);
    trailCrest = max(trailCrest, c * foamWeights[tap]);
}}
float rawCrest = max(freshCrest, trailCrest);

float crestFoam = 0.0;
[branch] if (rawCrest > 0.002)
{{
    float3 fDrift = w0 * (periodSeconds * 0.45 / waveCellM);
    float coarseDetail = 1.0 - smoothstep(0.18, 0.55, pixel * 64.0);
    float laceDetail = 1.0 - smoothstep(0.18, 0.55, pixel * 256.0);
    float bubbleDetail = 1.0 - smoothstep(0.18, 0.55, pixel * 1024.0);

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
        // Domain-warp by the continuous 4 m noise so tendrils twist organically with zero 256 m cell seam.
        float3 warpOff = (cN.xyz - 0.5) * 0.65;
        float3 sL = (p - WavePhase * fDrift * 0.75) * 256.0 + warpOff;
        lN = sea.Sample(origin * 256, sL);
        [branch] if (WavePhase > 0.875)
            lN = lerp(lN, sea.Sample(origin * 256, sL + 256.0 * fDrift * 0.75), smoothstep(0.875, 1.0, WavePhase));
        lN = lerp(0.5, lN, laceDetail);
    }}
    float4 bN = 0.5;
    [branch] if (bubbleDetail > 0.0)
    {{
        float3 sB = (p - WavePhase * fDrift * 0.5) * 1024.0;
        bN = sea.Sample(origin * 1024, sB);
        [branch] if (WavePhase > 0.875)
            bN = lerp(bN, sea.Sample(origin * 1024, sB + 1024.0 * fDrift * 0.5), smoothstep(0.875, 1.0, WavePhase));
        bN = lerp(0.5, bN, bubbleDetail);
    }}

    // Frothy cellular lace web with feathered edges and internal bubble pores (never flat solid white islands).
    float ridge1 = 1.0 - abs(lN.x * 2.0 - 1.0);
    float ridge2 = 1.0 - abs(lN.y * 2.0 - 1.0);
    float web = max(ridge1 * ridge1, ridge2 * ridge2 * 0.88);
    float fineWeb = 1.0 - abs(bN.x * 2.0 - 1.0);
    float patchMask = smoothstep(0.20, 0.85, cN.w * 0.60 + bN.y * 0.40);
    float froth = saturate(0.46 * web + 0.30 * patchMask + 0.24 * fineWeb);
    float freshMask = smoothstep(lerp(0.76, 0.30, freshCrest), lerp(0.96, 0.72, freshCrest), froth);
    float trailMask = smoothstep(lerp(0.86, 0.46, trailCrest), lerp(0.98, 0.76, trailCrest), 0.66 * web + 0.34 * fineWeb);
    float bubblePores = lerp(0.55, 1.08, bN.z * 0.65 + fineWeb * 0.35);
    float nearFoam = max(freshCrest * freshMask * 0.92, trailCrest * trailMask * 0.68) * bubblePores;
    float farFoam = 1.0 - smoothstep(380.0, 1800.0, Metres);
    float distMod = lerp(0.30 + 0.70 * patchMask, 1.0, 1.0 - coarseDetail);
    crestFoam = saturate(lerp(rawCrest * 0.50 * distMod, nearFoam, laceDetail)) * farFoam;
}}

// Rain ripples where FSCSkyShelter reports open sky, strictly gated on active rain (zero work when dry).
[branch] if (RainIntensity > 0.001 && Metres < 36.0)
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
        float rainFade = saturate(RainIntensity) * openToSky * (1.0 - smoothstep(14.0, 36.0, Metres)) * smoothstep(0.05, 0.35, Depth);
        float2 rainSlope = 0.0;
        [unroll] for (int layer = 0; layer < 2; ++layer)
        {{
            float scale = layer == 0 ? 512.0 : 384.0;
            float3 rp = p * scale + float3(0.37, 0.71, 0.19) * layer;
            int3 rc = origin * int(scale) + int3(floor(rp));
            float3 rf = frac(rp);
            float4 h = sea.Corner(rc);
            float age = frac(WeatherTime * (0.75 + 0.35 * h.w) + h.z);
            float3 delta = rf - (0.2 + 0.6 * h.xyz);
            delta -= up * dot(delta, up);
            float dist = length(delta);
            float ringR = age * 0.48;
            float env = exp(-abs(dist - ringR) * 18.0) * (1.0 - age) * smoothstep(0.0, 0.08, age);
            float wave = cos((dist - ringR) * 42.0) * env;
            float3 dir = dist > 1e-4 ? (delta / dist) : float3(0.0, 0.0, 0.0);
            rainSlope += float2(dot(dir, TangentX), dot(dir, TangentY)) * (wave * 0.16);
        }}
        tangentSlope += rainSlope * rainFade;
    }}
}}

float totalFoam = saturate(max(shoreFoam, crestFoam));
float roughness = sqrt(sqrt(width * width + 0.75 * variance));
roughness = lerp(farRough, roughness, distanceFade);
roughness = lerp(roughness, 0.76, saturate(totalFoam * 1.15));
return float4(tangentSlope * distanceFade, roughness, totalFoam * distanceFade);
"""
