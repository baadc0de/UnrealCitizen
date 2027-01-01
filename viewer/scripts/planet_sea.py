"""Material expressions for the spectral sea and the sheltered rain rings."""

from pathlib import Path
import re


_header = (Path(__file__).resolve().parents[2] /
           "game/Source/UnrealCitizen/Private/Planet/UCPlanetSea.h").read_text(encoding="utf-8")


def _constants(name):
    value = re.search(rf"\b{name}(?:\[[^]]+\])?\s*=\s*([^;]+);", _header)[1]
    return tuple(float(x) for x in re.findall(r"\d+(?:\.\d+)?", value))


SEA_CONSTANTS = {
    "max_wpo_cm": _constants("MaxWpoDisplacementCm")[0],
    "surface_bias_m": _constants("SurfaceBiasCm")[0] * 0.01,
    "wave_tier_cpd": int(_constants("WaveTierCpd")[0]),
    "ground_shore_cpd": int(_constants("GroundShoreCpd")[0]),
    "fade_start": _constants("DefaultFadeStartM"),
    "fade_end": _constants("DefaultFadeEndM"),
}
SEA_INCLUDE = "/Plugin/SCBridge/Private/SCSeaPatch.ush"
SEA_FOAM_INCLUDE = "/Plugin/SCBridge/Private/SCSeaFoam.ush"
SEA_SHORE_INCLUDE = "/Plugin/SCBridge/Private/SCSeaShore.ush"

_BODY_COORDS = """
float3 p = float3(XY, ZCell.x);
int3 origin = int3(round(float3(CellXY, ZCell.y)));
float3 up = normalize(float3(origin) + p);
"""

_SHORE_EXPOSURE = """
float exposure = 1.0;
[branch] if (Depth < 16.0 && ShorePatchSide > 0.0)
{
    float3 fromPatch = 256.0 * (float3(origin - int3(round(ShorePatchCell))) + p - ShorePatchOffset);
    exposure = SCShoreExposure(ShoreChart, ShoreChartSampler, fromPatch, ShorePatchX, ShorePatchY, ShorePatchSide, ShorePatchStep, ShoreInfluence);
}
float shoreDrive = SCShoreDrive(exposure);
"""

SEA_WPO = _BODY_COORDS + """
float3 fade = (1.0 - smoothstep(FadeStartM, FadeEndM, Metres)) *
              step(float3(0.5, 1.5, 2.5), SeaWaveEnable);
[branch] if (Depth < -SC_SHORE_RUNUP_LIMIT || fade.x <= 0.0)
    return 0.0;
""" + _SHORE_EXPOSURE + """
float height = 0.0;
float3 chop = 0.0;
[branch] if (WaveReady > 0.5 && Depth > 0.0)
{
    float phaseShift = Depth < 16.0 ? SCShorePhaseShift(Depth, ShoreSlope) * shoreDrive : 0.0;
    float3 refraction = 0.0;
    [branch] if (phaseShift > 0.0)
    {
        float2 downhill = SCShoreDirection(ShoreGradient);
        refraction = -(downhill.x * VertexTangent + downhill.y * cross(VertexNormal, VertexTangent)) * phaseShift;
    }
    float3 damp = Depth >= 16.0 ? 1.0 : float3(SCShoreWaveAmplitude(Depth, 16.0),
        SCShoreWaveAmplitude(Depth, 7.0), SCShoreWaveAmplitude(Depth, 2.5));
    damp *= SCShoreExposedSwell(Depth, exposure);
    FSCSeaBlend blend = SCSeaCells(origin, p);
    [unroll] for (int corner = 0; corner < 4; ++corner)
    {
        float w = blend.Weight[corner];
        [branch] if (w > 0.0)
        {
            float3 along, across;
            SCSeaFrame(blend.Cell[corner], up, WindDirection, along, across);
            float3 delta = blend.RelativeM[corner] + refraction;
            float2 localM = float2(dot(delta, along), dot(delta, across));
            [unroll] for (int band = 0; band < 3; ++band)
            {
                [branch] if (fade[band] > 0.0)
                {
                    float2 uv = localM / SCSeaPatchLength[band] + SCSeaOffset(blend.Cell[corner], WaveSeed, band);
                    float4 field = WaveTex.SampleLevel(WaveTexSampler, SCSeaTexel(uv, band), 0);
                    float scale = w * fade[band] * damp[band];
                    height += field.w * scale;
                    if (band != 2)
                        chop += (field.x * along + field.y * across) * scale;
                }
            }
        }
    }
    float limit = 0.55 * Depth;
    float cap = limit * rsqrt(limit * limit + height * height + 1e-6);
    height *= cap * lerp(0.32, 1.0, smoothstep(2.0, 5.0, Depth));
    chop *= cap * SCShoreHorizontal(Depth);
}
[branch] if (Depth < 4.0 && ShoreSlope > 0.002)
{
    float3 at = SCShorePosition(origin, p);
    float strength = SCShoreSet(at, ShoreState.x);
    float postM = SCShorePosts(LeafPostM, smoothstep(FadeStartM.z, FadeEndM.z, Metres), smoothstep(FadeStartM.y, FadeEndM.y, Metres));
    height += fade.x * SCShoreElevation(Depth, ShoreSlope, ShoreState.y * shoreDrive, ShoreState.z * shoreDrive, strength,
        SCShoreWave(at, ShoreState.x, strength), postM);
}
float3 displacement = (up * height + chop - up * dot(chop, up)) * 100.0;
return displacement * min(1.0, MaxWpoCm * rsqrt(max(1e-6, dot(displacement, displacement))));
"""

SEA_SURFACE = _BODY_COORDS + _SHORE_EXPOSURE + """
float3 dpdx = 256.0 * ddx(p), dpdy = 256.0 * ddy(p);
float pixelM = max(length(dpdx), length(dpdy));
float2 downhill = 0.0;
float phaseShift = 0.0;
float3 refraction = 0.0;
[branch] if (Depth < 16.0)
{
    downhill = SCShoreDirection(ShoreGradient);
    phaseShift = SCShorePhaseShift(Depth, ShoreSlope);
    refraction = -(downhill.x * TangentX + downhill.y * TangentY) * phaseShift * shoreDrive;
}
float base = lerp(0.25, 0.07, smoothstep(0.0, 3.0, Depth));
float width = base * base;
float variance = UnresolvedSlope * smoothstep(0.04, 0.8, Depth);
float2 tangentSlope = 0.0;
float crestElevM = 0.0;
float swellCompression = 0.0;
FoamAlbedo = 0.75;
BubbleWater = 0.0;
SunGlitter = 0.0;
Reflection = 1.0;
TroughLight = 1.0;
WaterM = max(0.0, Depth + (dot(WaveOffsetM, up) - BiasM) * (1.0 - smoothstep(0.15, 2.0, Depth)));
Edge = smoothstep(0.0007, 0.0065, WaterM);
SandLight = 1.0;
float distanceFade = 1.0 - smoothstep(750.0, SURFACE_FADE_END_M, Metres);
float foamFade = (1.0 - smoothstep(630.0, 1800.0, Metres)) * (1.0 - smoothstep(6.0, 16.0, pixelM));
float crestFade = 1.0 - smoothstep(140.0, 320.0, Metres);

// Long swells keep their normals as long as a wavelength covers several pixels.
float softPixel = max(pixelM, 1e-5);
float3 visible = float3(1.0 - smoothstep(5.0, 20.0, softPixel),
                       1.0 - smoothstep(0.6, 2.0, softPixel),
                       1.0 - smoothstep(0.35, 0.65, softPixel)) * distanceFade;
[branch] if (WaveReady > 0.5)
{
    float3 damp = Depth >= 16.0 ? 1.0 : float3(SCShoreWaveAmplitude(Depth, 16.0),
        SCShoreWaveAmplitude(Depth, 7.0), SCShoreWaveAmplitude(Depth, 2.5));
    damp *= SCShoreExposedSwell(Depth, exposure);
    variance += dot(BandSlope * damp * damp, 1.0 - visible * visible);
    [branch] if (distanceFade > 0.0 && Depth > 0.0)
    {
        FSCSeaBlend blend = SCSeaCells(origin, p);
        float stretch = Depth < 16.0 ? saturate(4.0 * ShoreSlope * shoreDrive *
            (phaseShift - SCShorePhaseShift(Depth + 0.25, ShoreSlope))) : 0.0;
        [unroll] for (int corner = 0; corner < 4; ++corner)
        {
            float w = blend.Weight[corner];
            [branch] if (w > 0.0)
            {
                float3 along, across;
                SCSeaFrame(blend.Cell[corner], up, WindDirection, along, across);
                float3 delta = blend.RelativeM[corner] + refraction;
                float2 localM = float2(dot(delta, along), dot(delta, across));
                float2 slope = 0.0;
                float3 deformation = 0.0;
                float3 resolve = damp * SCSeaBreakingResolve(pixelM);
                [unroll] for (int band = 0; band < 3; ++band)
                {
                    float2 uv = localM / SCSeaPatchLength[band] + SCSeaOffset(blend.Cell[corner], WaveSeed, band);
                    float bandWeight = damp[band] * visible[band];
                    [branch] if (bandWeight > 0.0)
                    {
                        float2 s;
                        if (band == 2 && pixelM > 0.03125)
                        {
                            float4 moment = SCSeaFineMoments(SurfaceTex, SurfaceTexSampler, uv, softPixel);
                            float resolved = w * bandWeight;
                            variance += resolved * resolved * max(0.0, moment.z - dot(moment.xy, moment.xy));
                            s = moment.xy;
                        }
                        else
                        {
                            float4 field = SurfaceTex.SampleLevel(SurfaceTexSampler, SCSeaTexel(uv, band), 0);
                            s = field.xy;
                            if (band == 0)
                            {
                                TroughLight = min(TroughLight, 1.0 - 0.63 * sqrt(w) * visible[0] * field.w);
                                crestElevM += w * damp[0] * field.z;
                            }
                        }
                        slope += s * bandWeight;
                    }
                    [branch] if (band < 2 && resolve[band] > 0.0)
                    {
                        float4 fold = BreakTex.SampleLevel(BreakTexSampler, SCSeaTexel(uv, band), 0);
                        deformation += fold.xyz * resolve[band] * SCShoreHorizontal(Depth);
                        if (band == 0 && FoamMeanCover > 0.0)
                            swellCompression += w * (1.0 - SCSeaJacobian(fold.xyz * resolve[band]));
                    }
                }
                // The horizontal deformation pinches the crest and stretches the trough.
                float3 j = deformation * distanceFade;
                float invDet = rcp(max(0.42, SCSeaJacobian(j)));
                float2 deformedSlope = float2((1.0 + j.z) * slope.x - j.y * slope.y,
                                             (1.0 + j.x) * slope.y - j.y * slope.x) * invDet;
                float3 grad = deformedSlope.x * along + deformedSlope.y * across;
                tangentSlope -= w * float2(dot(grad, TangentX), dot(grad, TangentY));

            }
        }
        [branch] if (stretch > 0.0) tangentSlope += downhill * (dot(tangentSlope, downhill) * stretch);
    }
}


// Readable rain rings at 2 m, fading cleanly out by ~15 m (strictly zero work when dry).
// Each ring fades to zero before any of the 6 faces of its 3D integer cell so zero grid seams ever appear on a sphere.
[branch] if (RainIntensity > 0.001 && Metres < 18.0)
{
    float openToSky = 1.0;
    [branch] if (ShelterActive > 0.5)
    {
        float2 suv = float2(dot(ShelterRelPos, ShelterRight), dot(ShelterRelPos, ShelterForward)) * ShelterInvWidth + 0.5;
        if (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0)
        {
            float sd = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, suv, 0).r;
            float sh = dot(ShelterRelPos, ShelterUp);
            if (sd > 0.0 && sh < (ShelterTopOffset - sd) - ShelterBias)
                openToSky = 0.0;
        }
    }
    [branch] if (openToSky > 0.0)
    {
        float rainFade = saturate(RainIntensity) * openToSky * (1.0 - smoothstep(6.0, 16.0, Metres)) * smoothstep(0.05, 0.35, Depth);
        float2 rainSlope = 0.0;
        static const float rainScales[3] = { 512.0, 384.0, 640.0 };
        [unroll] for (int layer = 0; layer < 3; ++layer)
        {
            float scale = rainScales[layer];
            float3 rp = p * scale + float3(0.37, 0.71, 0.19) * layer;
            int3 rc = origin * int(scale) + int3(floor(rp));
            float3 rf = frac(rp);
            float3 faceDist = min(rf, 1.0 - rf);
            float cellMask = smoothstep(0.0, 0.16, min(faceDist.x, min(faceDist.y, faceDist.z)));
            float4 h = SCSeaRainCorner(rc);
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
        }
        tangentSlope += rainSlope * rainFade;
    }
}

FSCShore shore = (FSCShore)0;
float shoreFoamHistory = 0.0;
[branch] if (Depth < 4.0 && ShoreSlope > 0.002 && distanceFade > 0.0)
{
    float3 at = SCShorePosition(origin, p);
    float shoreWind = WindSpeed * shoreDrive;
    float shoreHeight = WaveHeight * shoreDrive;
    float postM = SCShorePosts(LeafPostM, smoothstep(FadeStartM.z, FadeEndM.z, Metres), smoothstep(FadeStartM.y, FadeEndM.y, Metres));
    shore = SCShoreSurface(Depth, ShoreSlope, at, ShoreSeconds, shoreWind, shoreHeight, pixelM, postM);
    float profileWeight = (1.0 - smoothstep(2.0, 4.0, Depth)) * (1.0 - smoothstep(130.0, 320.0, Metres));
    [branch] if (profileWeight > 0.0)
    {
        float grade = Depth < 0.0 ? 0.80 * ShoreSlope : shore.Grade;
        tangentSlope = lerp(tangentSlope, downhill * grade + 0.62 * tangentSlope, profileWeight);
    }

    float ripple = (1.0 - smoothstep(0.09, 0.43, pixelM)) * (1.0 - smoothstep(0.4, 2.5, WaterM));
    [branch] if (ripple > 0.0)
    {
        float3 q = at * (6.2831853 / 8192.0);
        float clock = ShoreSeconds * (6.2831853 / 1024.0);
        float3 a = float3(9541, 3523, -4154), b = float3(12172, -9158, 6323);
        float u = dot(q, a) - 1550.0 * clock + 1.9 * sin(dot(q, float3(2091, 1844, -2790)) + 341.0 * clock);
        float v = dot(q, b) - 2187.0 * clock + 1.4 * sin(dot(q, float3(-1586, 2501, 2204)) - 424.0 * clock);
        float daylight = smoothstep(0.01, 0.23, dot(SunDir, up)) * smoothstep(5.0, 5000.0, SunLux);
        [branch] if (daylight > 0.0 && WaterM > 0.015)
        {
            float3 transmitted = refract(-SunDir, up, 0.75);
            float3 path = transmitted * (WaterM / max(0.30, -dot(transmitted, up)));
            float3 warp = 0.14 * sin(u) * normalize(a) + 0.10 * sin(v) * normalize(b);
            float rank = SCShoreRank(BubbleTex, BubbleTexSampler, (at + path + warp) * 1.8, up);
            float focus = smoothstep(0.64, 0.95, rank);
            SandLight += daylight * ripple * (0.17 * focus - 0.052) * smoothstep(0.015, 0.22, WaterM);
            tangentSlope += (0.012 * ripple * (rank - 0.5)) * float2(downhill.x - 0.42 * downhill.y, downhill.y + 0.42 * downhill.x);
        }
    }
}
float openFoam = 0.0;
float openFoamAlbedo = 0.75;
[branch] if (FoamMeanCover > 0.0 && foamFade > 0.0 && Depth > 0.05)
{
    float3 fromAnchor = 256.0 * (float3(origin - int3(round(FoamAnchor))) + p - FoamOffset);
    float2 driftingM = float2(dot(fromAnchor, FoamAlong) - FoamDrift, dot(fromAnchor, FoamAcross));
    float swellSigma = max(0.025, 1.2 * sqrt(BandSlope.x));
    float4 mapped = SCSeaFoamAmount(FoamMap, FoamMapSampler, driftingM, FoamOrigins,
                                   swellCompression / swellSigma, FoamMeanCover, softPixel);
    float2 film = SCSeaShadeFoam(BubbleTex, BubbleTexSampler, driftingM, softPixel, mapped.xy);
    openFoam = film.x * foamFade * smoothstep(0.05, 1.5, Depth) * (1.0 - 0.97 * shore.Surf);
    BubbleWater = smoothstep(0.013, 0.17, mapped.z) * foamFade * smoothstep(0.10, 2.0, Depth);
    if (Depth < 4.0) shoreFoamHistory = foamFade * mapped.w;
    openFoamAlbedo = film.y;
}
float shoreFoam = 0.0;
float wake = min(0.24, shoreFoamHistory * exposure) * smoothstep(0.015, 0.13, shore.Foam) * (1.0 - shore.Fresh);
float shoreAmount = saturate(shore.Foam + wake);
[branch] if (shoreAmount > 0.001)
{
    float resolved = 1.0 - smoothstep(0.30, 1.35, pixelM);
    float3 unrolled = SCShorePosition(origin, p) + (downhill.x * TangentX + downhill.y * TangentY) * shore.ArcM;
    float rank = resolved > 0.0 ? SCShoreRank(BubbleTex, BubbleTexSampler, unrolled, up) : 0.5;
    shoreFoam = distanceFade * SCShoreLace(shoreAmount, rank, resolved) * smoothstep(0.002, 0.022, WaterM);
    FoamAlbedo = lerp(float3(0.39, 0.47, 0.53), float3(0.82, 0.85, 0.84), shore.Lip) + 0.23 * (rank - 0.5);
}
if (openFoam > shoreFoam) FoamAlbedo = openFoamAlbedo;
float totalFoam = saturate(max(shoreFoam, openFoam));
CrestThin = smoothstep(0.18, 1.35, crestElevM) * smoothstep(0.06, 0.25, length(tangentSlope)) *
            (1.0 - saturate(totalFoam * 1.15)) * smoothstep(2.0, 14.0, Depth) * crestFade;
float roughness = sqrt(sqrt(width * width + 0.75 * variance));
float matte = 1.0 - totalFoam;
Reflection = matte * matte;
float3 n = normalize(up + TangentX * tangentSlope.x + TangentY * tangentSlope.y);
[branch] if (Depth < 3.0)
{
    float grazing = 1.0 - saturate(dot(n, ViewDirWS));
    float fresnel = grazing * grazing * grazing * grazing * grazing;
    SandLight *= 1.0 - 0.87 * fresnel * Edge;
    TroughLight = lerp(1.0, TroughLight, smoothstep(0.05, 2.0, Depth));
    tangentSlope = lerp(downhill * ShoreSlope, tangentSlope, Edge);
    roughness = lerp(SCShoreWetRoughness, roughness, Edge);
}
TroughLight *= 1.0 - shore.Shade;
float eyeHeight = dot(ViewDirWS, up) * Metres;
float replacement = smoothstep(7.0, 28.0, eyeHeight) * smoothstep(0.008, 0.035, variance)
    * smoothstep(0.04, 0.13, dot(SunDir, up)) * smoothstep(1.0, 1000.0, SunLux);
[branch] if (replacement > 0.0)
{
    float glare = SCSeaSunGlitter(BubbleTex, BubbleTexSampler, origin, p, softPixel, up, n, ViewDirWS, SunDir, variance);
    SunGlitter = replacement * Reflection * glare * Sunlight;
    float sunward = smoothstep(-0.3, 0.38, dot(-ViewDirWS, SunDir));
    Reflection *= 1.0 - 0.94 * replacement * sunward;
    roughness = lerp(roughness, max(base, 0.72 * roughness), replacement);
}
roughness = lerp(roughness, 0.92, saturate(totalFoam * 1.25));
return float4(tangentSlope, roughness, totalFoam);
""".replace("SURFACE_FADE_END_M", str(_constants("SurfaceFadeEndM")[0]))
