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
    "fade_start": _constants("DefaultFadeStartM"),
    "fade_end": _constants("DefaultFadeEndM"),
}
SEA_INCLUDE = "/Plugin/SCBridge/Private/SCSeaPatch.ush"

_BODY_COORDS = """
float3 p = float3(XY, ZCell.x);
int3 origin = int3(round(float3(CellXY, ZCell.y)));
float3 up = normalize(float3(origin) + p);
"""

SEA_WPO = _BODY_COORDS + """
float3 fade = (1.0 - smoothstep(FadeStartM, FadeEndM, Metres)) *
              step(float3(0.5, 1.5, 2.5), SeaWaveEnable);
[branch] if (WaveReady < 0.5 || Depth <= 0.0 || fade.x + fade.y + fade.z <= 0.0)
    return 0.0;

FSCSeaBlend blend = SCSeaCells(origin, p);
float height = 0.0;
float3 chop = 0.0;
[unroll] for (int corner = 0; corner < 4; ++corner)
{
    float w = blend.Weight[corner];
    [branch] if (w > 0.0)
    {
        float3 along, across;
        SCSeaFrame(blend.Cell[corner], up, WindDirection, along, across);
        float3 delta = blend.RelativeM[corner];
        float2 localM = float2(dot(delta, along), dot(delta, across));
        [unroll] for (int band = 0; band < 3; ++band)
        {
            [branch] if (fade[band] > 0.0)
            {
                float2 uv = localM / SCSeaPatchLength[band] + SCSeaOffset(blend.Cell[corner], WaveSeed, band);
                float4 field = WaveTex.SampleLevel(WaveTexSampler, SCSeaTexel(uv, band), 0);
                float scale = w * fade[band] * smoothstep(0.04, SCSeaShallowDepth[band], Depth);
                height += field.w * scale;
                if (band != 2)
                    chop += (field.x * along + field.y * across) * scale;
            }
        }
    }
}
float limit = 0.55 * Depth;
float cap = limit * rsqrt(limit * limit + height * height + 1e-6);
float3 displacement = (up * height + chop - up * dot(chop, up)) * (100.0 * cap);
return displacement * min(1.0, MaxWpoCm * rsqrt(max(1e-6, dot(displacement, displacement))));
"""

SEA_SURFACE = _BODY_COORDS + """
float3 dpdx = 256.0 * ddx(p), dpdy = 256.0 * ddy(p);
float pixelM = max(length(dpdx), length(dpdy));
float shorePixel = min(fwidth(Depth), 0.35);
float base = lerp(0.68, 0.07, smoothstep(0.05, 3.0, Depth));
float width = base * base;
float variance = UnresolvedSlope * smoothstep(0.04, 0.8, Depth);
float2 tangentSlope = 0.0;
float crestElevM = 0.0;
float crestFoam = 0.0;
FoamTone = 1.0;
float distanceFade = 1.0 - smoothstep(600.0, 2800.0, Metres);
float foamFade = 1.0 - smoothstep(400.0, 1800.0, Metres);
float crestFade = 1.0 - smoothstep(140.0, 320.0, Metres);

// Pass subpixel slopes to the microfacet lobe. The shortest band has energy over several octaves.
float softPixel = max(pixelM, 1e-5);
float visible[3] = {
    (1.0 - smoothstep(3.0, 10.0, softPixel)) * distanceFade,
    (1.0 - smoothstep(0.6, 2.0, softPixel)) * distanceFade,
    (1.0 - smoothstep(0.35, 0.65, softPixel)) * distanceFade
};
[branch] if (WaveReady > 0.5)
{
    [unroll] for (int band = 0; band < 3; ++band)
    {
        float damp = smoothstep(0.04, SCSeaShallowDepth[band], Depth);
        variance += BandSlope[band] * damp * damp * (1.0 - visible[band] * visible[band]);
    }
    [branch] if (distanceFade > 0.0 && Depth > 0.0)
    {
        FSCSeaBlend blend = SCSeaCells(origin, p);
        [unroll] for (int corner = 0; corner < 4; ++corner)
        {
            float w = blend.Weight[corner];
            [branch] if (w > 0.0)
            {
                float3 along, across;
                SCSeaFrame(blend.Cell[corner], up, WindDirection, along, across);
                float3 delta = blend.RelativeM[corner];
                float2 localM = float2(dot(delta, along), dot(delta, across));
                float2 foam = 0.0;
                float2 slope = 0.0;
                [unroll] for (int band = 0; band < 3; ++band)
                {
                    float foamDetail = 1.0 - smoothstep(SCSeaPatchLength[band] / 128.0,
                                                       SCSeaPatchLength[band] / 32.0, pixelM);
                    [branch] if (visible[band] > 0.0 || (foamFade > 0.0 && foamDetail > 0.0) || (band == 0 && crestFade > 0.0))
                    {
                        float2 uv = localM / SCSeaPatchLength[band] + SCSeaOffset(blend.Cell[corner], WaveSeed, band);
                        float3 texel = SCSeaTexel(uv, band);
                        float damp = smoothstep(0.04, SCSeaShallowDepth[band], Depth);
                        float4 field;
                        if (band == 2 && pixelM > 0.03125)
                        {
                            float4 moment = SCSeaFineMoments(SurfaceTex, SurfaceTexSampler, uv, softPixel);
                            float resolved = w * visible[band] * damp;
                            variance += resolved * resolved * max(0.0, moment.z - dot(moment.xy, moment.xy));
                            field = float4(moment.xy, moment.w, 0);
                        }
                        else
                        {
                            field = SurfaceTex.SampleLevel(SurfaceTexSampler, texel, 0);
                        }
                        slope += field.xy * (damp * visible[band]);
                        foam = max(foam, field.zw * foamDetail);
                        [branch] if (band == 0 && crestFade > 0.0)
                            crestElevM += w * damp * DispTex.SampleLevel(DispTexSampler, texel, 0).z;
                    }
                }
                float3 grad = slope.x * along + slope.y * across;
                tangentSlope -= w * float2(dot(grad, TangentX), dot(grad, TangentY));

                [branch] if (foam.x > 0.02 && foamFade > 0.0)
                {
                    float fresh = smoothstep(0.30, 0.80, foam.y / max(foam.x, 0.001));
                    float2 offset = SCSeaOffset(blend.Cell[corner], WaveSeed, 0);
                    float2 dx = float2(dot(dpdx, along), dot(dpdx, across));
                    float2 dy = float2(dot(dpdy, along), dot(dpdy, across));
                    // Coarser, wind-stretched bubbles keep the foam envelope irregular at distance.
                    float2 streakScale = float2(0.095, 0.36);
                    float3 streakPattern = BubbleTex.SampleGrad(BubbleTexSampler, localM * streakScale + offset,
                        dx * streakScale, dy * streakScale).rgb;
                    float detail = 1.0 - smoothstep(0.035, 0.20, pixelM);
                    float2 froth = float2(0.32, 0.46);
                    [branch] if (detail > 0.0)
                    {
                        float2 bubbleScale = float2(2.57, 3.83);
                        float2 foamUV = localM * bubbleScale + offset.yx + 0.30 * streakPattern.gr;
                        float2 grain = BubbleTex.SampleGrad(BubbleTexSampler, foamUV, dx * bubbleScale, dy * bubbleScale).rg;
                        froth = lerp(froth, grain, detail);
                    }
                    float edge = 0.23 * (streakPattern.g - 0.40) + 0.10 * (froth.x - 0.32);
                    float dense = smoothstep(0.20, 0.70, foam.y + edge) * lerp(0.86, 1.0, froth.x);
                    float net = smoothstep(0.13, 0.46, foam.x + edge);
                    float lace = net * lerp(0.48, 0.98, smoothstep(0.15, 0.75, froth.y));
                    float wake = 0.40 * smoothstep(0.035, 0.22, foam.x) * smoothstep(0.14, 0.72, streakPattern.b);
                    float patchFoam = sqrt(w) * lerp(max(lace, wake), max(dense, lace), fresh);
                    if (patchFoam > crestFoam)
                    {
                        crestFoam = patchFoam;
                        float grainLight = 0.33 + 0.53 * smoothstep(0.13, 0.67, streakPattern.g) + 0.22 * froth.x;
                        FoamTone = lerp(0.75, 1.0, saturate(grainLight));
                    }
                }
            }
        }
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

float shoreFoam = 0.32 * (1.0 - smoothstep(0.06, 0.16 + shorePixel, abs(Depth - 0.24)));
float totalFoam = saturate(max(shoreFoam * distanceFade, crestFoam * foamFade * smoothstep(0.05, 1.5, Depth)));
CrestThin = smoothstep(0.18, 1.35, crestElevM) * smoothstep(0.06, 0.25, length(tangentSlope)) *
            (1.0 - saturate(totalFoam * 1.15)) * smoothstep(2.0, 14.0, Depth) * crestFade;
float roughness = sqrt(sqrt(width * width + 0.75 * variance));
roughness = lerp(roughness, 0.88, saturate(totalFoam * 1.25));
return float4(tangentSlope, roughness, totalFoam);
"""
