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
SEA_SHORE_LOOK_INCLUDE = "/Plugin/SCBridge/Private/SCSeaShoreLook.ush"

_BODY_COORDS = """
float3 p = float3(XY, PhaseZDepth.x);
int3 origin = int3(round(WaveCell));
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
float lead = SCShoreLeadWeight(LeadMask, Depth);
float3 fade = (1.0 - smoothstep(FadeStartM, FadeEndM, Metres)) *
              step(float3(0.5, 1.5, 2.5), SeaWaveEnable);
[branch] if (Depth < -SC_SHORE_RUNUP_LIMIT || fade.x <= 0.0 || lead >= 1.0)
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
    float wave = SCShoreWave(at, ShoreState.x, strength);
    float breaker = wave;
    [branch] if (ShoreState.y * shoreDrive > 2.0 && Metres < 170.0)
        breaker = lerp(wave, SCShoreBreakerWave(at, ShoreState.x, wave), 1.0 - smoothstep(70.0, 170.0, Metres));
    height += fade.x * SCShoreElevation(Depth, ShoreSlope, ShoreState.y * shoreDrive, ShoreState.z * shoreDrive, strength,
        wave, breaker, postM);
}
float3 displacement = (up * height + chop - up * dot(chop, up)) * 100.0;
return (1.0 - lead) * displacement * min(1.0, MaxWpoCm * rsqrt(max(1e-6, dot(displacement, displacement))));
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
OpticalPath = WaterM;
ShoreLight = 0.0;
float lead = SCShoreLeadWeight(LeadMask, Depth);
float2 leadSlope = 0.0;
float3 leadSky = 0.0;
[branch] if (lead > 0.0)
{
    float3 slope = SCShoreLeadSlope(SCShorePosition(origin, p), ShoreSeconds, pixelM);
    leadSlope = float2(dot(slope, TangentX), dot(slope, TangentY));
    float3 leadNormal = normalize(up + TangentX * leadSlope.x + TangentY * leadSlope.y);
    float skyAngle = saturate(dot(reflect(-ViewDirWS, leadNormal), up));
    float horizon = 1.0 - skyAngle;
    float fresnel = 0.0204 + 0.9796 * pow(1.0 - saturate(dot(leadNormal, ViewDirWS)), 5.0);
    leadSky = ShoreSky * (0.12 + 0.80 * horizon) * fresnel;
    [branch] if (lead >= 1.0)
    {
        CrestThin = 0.0;
        ShoreLight = leadSky;
        return float4(leadSlope, 0.14, 0.0);
    }
}
float shoreLook = 0.0;
[branch] if (Depth < 4.0 && WindSpeed > 0.45 && Metres < 88.0)
    shoreLook = smoothstep(0.45, 2.3, WindSpeed) * (1.0 - smoothstep(48.0, 88.0, Metres));
float bedDetail = 0.0;
[branch] if (shoreLook > 0.0 && Depth < 4.0 && WaterM > 0.001)
    bedDetail = shoreLook * (1.0 - smoothstep(2.5, 4.0, WaterM)) * (1.0 - smoothstep(0.11, 0.23, pixelM));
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
    [branch] if (bedDetail > 0.0)
        damp.z = max(damp.z, bedDetail * SCShoreFineFilm(Depth, WaterM));
    variance += dot(BandSlope * damp * damp, 1.0 - visible * visible);
    [branch] if (any(damp * visible > 0.0))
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
    shore = SCShoreSurface(Depth, ShoreSlope, at, ShoreSeconds, shoreWind, shoreHeight, pixelM, postM,
        1.0 - smoothstep(70.0, 170.0, Metres), shoreLook);
    float profileWeight = (1.0 - smoothstep(2.0, 4.0, Depth)) * (1.0 - smoothstep(130.0, 320.0, Metres));
    [branch] if (profileWeight > 0.0)
    {
        float grade = Depth < 0.0 ? 0.80 * ShoreSlope : shore.Grade;
        tangentSlope = lerp(tangentSlope, downhill * grade + 0.62 * tangentSlope, profileWeight);
    }


    [branch] if (shoreLook > 0.0 && WaterM < 0.72 && pixelM < 0.092)
    {
        float fine = (1.0 - smoothstep(0.023, 0.092, pixelM)) * (1.0 - smoothstep(0.20, 0.72, WaterM));
        float2 ripple = SCShoreSwashSlope(at, ShoreSeconds, shore.SwashAge, WaterM);
        float2 swash = ripple.x * downhill + ripple.y * float2(-downhill.y, downhill.x);
        float rayRipple = saturate(CausticSun) * smoothstep(0.259, 0.57, dot(SunDir, up)) * smoothstep(0.08, 0.34, WaterM);
        [branch] if (rayRipple > 0.0)
        {
            float3 relative = 256.0 * (float3(origin - int3(round(CausticCell))) + p - CausticOffset);
            float2 uv = float2(dot(relative, CausticX), dot(relative, CausticY)) / SC_CAUSTIC_TILE_M;
            float2 gradient = SCShoreShortSlope(frac(uv + CausticPhases.xy), ShoreSeconds);
            float3 slope = gradient.x * CausticX + gradient.y * CausticY;
            swash = lerp(swash, -0.54 * float2(dot(slope, TangentX), dot(slope, TangentY)), rayRipple);
        }
        tangentSlope += swash * (fine * shoreLook * shoreDrive);
    }
}
float openFoam = 0.0;
float openFoamAlbedo = 0.75;
float openFoamLimit = 0.0;
float2 openFoamAt = 0.0;
float2 openFoamAmount = 0.0;
[branch] if (FoamMeanCover > 0.0 && foamFade > 0.0 && Depth > 0.05)
{
    float3 fromAnchor = 256.0 * (float3(origin - int3(round(FoamAnchor))) + p - FoamOffset);
    float2 driftingM = float2(dot(fromAnchor, FoamAlong) - FoamDrift, dot(fromAnchor, FoamAcross));
    float swellSigma = max(0.025, 1.2 * sqrt(BandSlope.x));
    float4 mapped = SCSeaFoamAmount(FoamMap, FoamMapSampler, driftingM, FoamOrigins,
                                   swellCompression / swellSigma, FoamMeanCover, softPixel);
    openFoamLimit = foamFade * smoothstep(0.05, 1.5, Depth) * (1.0 - 0.97 * shore.Surf);
    openFoamAt = driftingM;
    openFoamAmount = mapped.xy;
    BubbleWater = smoothstep(0.013, 0.17, mapped.z) * foamFade * smoothstep(0.10, 2.0, Depth);
    if (Depth < 4.0) shoreFoamHistory = foamFade * mapped.w;
}
float shoreFoam = 0.0;
float2 foamSlope = 0.0;
float wake = min(0.24, shoreFoamHistory * exposure) * smoothstep(0.015, 0.13, shore.Foam) * (1.0 - shore.Fresh);
float rollDepth = smoothstep(0.028, 0.16, WaterM) * smoothstep(0.07, 0.22, Depth);
float rollFront = rollDepth * shore.Fresh * SCShoreRoll(shore.BreakerAge);
float toe = 0.0;
[branch] if (shore.SwashAmount > 0.002 && WaterM < 0.02)
{
    float widthM = SCShoreRimWidth(shore.SwashAge, shore.SwashSpeed);
    float footprint = max(0.012, pixelM);
    float idealFilm = Depth + SCShoreFilmLift(Depth, shore.SwashRise) - BiasM;
    float across = idealFilm / max(0.004, 0.20 * ShoreSlope);
    float rim = smoothstep(0.0, min(0.018, 0.5 * footprint), across)
        * (1.0 - smoothstep(0.48 * widthM, widthM + 0.4 * footprint, across));
    toe = rim * shore.SwashAmount * smoothstep(0.0, 0.0015, WaterM) * min(1.0, widthM / footprint) *
        lerp(0.43, 1.0, smoothstep(0.06, 1.6, shore.SwashSpeed));
}
float shoreAmount = saturate(shore.Foam + wake - 0.67 * shore.Fresh * rollDepth)
    * (1.0 - smoothstep(0.03, 0.25, rollFront));
float roller = shore.Roller * (1.0 - smoothstep(0.1, 0.43, rollFront));
// At zero film thickness the exposed backwash and the water share a pattern and material.
float joinSand = shoreLook * (1.0 - smoothstep(0.004, 0.035, WaterM));
shoreAmount = max(lerp(max(shoreAmount, 0.72 * roller), shore.Residue, joinSand), toe);
[branch] if (shoreAmount > 0.001)
{
    float resolved = 1.0 - smoothstep(0.055, 0.28, pixelM);
    float3 down = (downhill.x * TangentX + downhill.y * TangentY) * (1.0 - joinSand);
    float3 unrolled = SCShoreFoamDrift(SCShorePosition(origin, p) + down * shore.ArcM, down, shore.SwashAge);
    float toeVolume = smoothstep(0.035, 0.45, toe);
    float lip = max(max(shore.Lip * smoothstep(0.08, 0.35, WaterM), 0.20 * roller), 0.075 * toeVolume);
    float foamWet = max(max(smoothstep(0.002, 0.022, WaterM), joinSand), toeVolume);
    float rank = resolved > 0.0 ? SCShoreFilmRank(ShoreFilm, ShoreFilmSampler, unrolled, up, SCShoreFilmMip(pixelM), lip) : 0.5;
    shoreFoam = distanceFade * SCShoreLace(shoreAmount, rank, resolved) * foamWet;
    FoamAlbedo = lerp(float3(0.48, 0.57, 0.64), float3(0.82, 0.85, 0.84), shore.Lip) + 0.20 * (rank - 0.5);
    FoamAlbedo = lerp(lerp(FoamAlbedo, 0.61, joinSand), float3(0.79, 0.82, 0.82), toeVolume);
    float foamDetail = shoreLook * (1.0 - smoothstep(0.030, 0.095, pixelM)) * foamWet;
    [branch] if (foamDetail > 0.002)
    {
        FSCShoreFoamRelief relief = SCShoreFoamRelief(ShoreFilm, ShoreFilmSampler, unrolled, up, TangentX, TangentY,
            shoreAmount, lip, rank, ViewDirWS, SunDir, Metres, pixelM);
        float2 reliefSlope = (1.0 - joinSand) * tangentSlope + relief.Slope;
        float3 foamNormal = normalize(up + TangentX * reliefSlope.x + TangentY * reliefSlope.y);
        ShoreLight = foamDetail * SCShoreFoamLight(relief.Mass, relief.Shade, foamNormal, up, ViewDirWS, SunDir, Sunlight, SunLux);
        shoreFoam = lerp(shoreFoam, relief.Mass.y * distanceFade, foamDetail);
        float texture = 0.56 + 0.19 * relief.Shade + 0.25 * relief.Bubbles;
        texture = lerp(texture, 0.60 + 0.17 * relief.Shade + 0.23 * relief.Bubbles, joinSand);
        FoamAlbedo = lerp(FoamAlbedo, FoamAlbedo * texture, foamDetail);
        foamSlope = relief.Slope * (1.6 * foamDetail * relief.Mass.y);
    }
}
float spatter = rollDepth * shore.Spill;
[branch] if (rollFront > 0.002 || spatter > 0.002)
{
    float3 surface = SCShorePosition(origin, p) + WaveOffsetM;
    FSCShoreBore bore = SCShoreBore(surface, SunDir, rollFront, spatter, pixelM);
    float cover = bore.Cover * distanceFade;
    FoamAlbedo = lerp(FoamAlbedo, bore.Albedo, cover / max(0.001, cover + shoreFoam * (1.0 - cover)));
    shoreFoam = cover + shoreFoam * (1.0 - cover);
    foamSlope = lerp(foamSlope, float2(dot(bore.Slope, TangentX), dot(bore.Slope, TangentY)), cover);
}
[branch] if (shoreFoam < openFoamLimit)
{
    float2 film = SCSeaShadeFoam(BubbleTex, BubbleTexSampler, openFoamAt, softPixel, openFoamAmount);
    openFoam = film.x * openFoamLimit;
    openFoamAlbedo = film.y;
}
if (openFoam > shoreFoam) FoamAlbedo = openFoamAlbedo;
float totalFoam = saturate(max(shoreFoam, openFoam));
CrestThin = smoothstep(0.18, 1.35, crestElevM) * smoothstep(0.06, 0.25, length(tangentSlope)) *
            (1.0 - saturate(totalFoam * 1.15)) * smoothstep(2.0, 14.0, Depth) * crestFade;
float roughness = sqrt(sqrt(width * width + 0.75 * variance));
float matte = 1.0 - totalFoam;
Reflection = matte * matte;
[branch] if (shoreLook > 0.0 && Depth < 4.0)
    CrestThin = max(CrestThin, shore.Thin * shoreLook * (1.0 - 0.75 * shoreFoam));
float2 waterSlope = Depth < 3.0 ? lerp(downhill * ShoreSlope, tangentSlope, Edge) : tangentSlope;
float3 n = normalize(up + TangentX * tangentSlope.x + TangentY * tangentSlope.y);
[branch] if (bedDetail > 0.002)
{
    float3 waterNormal = normalize(up + TangentX * waterSlope.x + TangentY * waterSlope.y);
    float3 viewNormal = normalize(lerp(up, waterNormal, smoothstep(0.0, 0.13, dot(ViewDirWS, waterNormal))));
    float3 eyeRay = refract(-ViewDirWS, viewNormal, 1.0 / 1.33);
    float3 eye = float3(dot(eyeRay, TangentX), dot(eyeRay, TangentY), dot(eyeRay, up));
    float2 bedSlope = downhill * ShoreSlope;
    float3 bedHit = SCShoreBedTrace(eye, bedSlope, WaterM);
    bedHit.xy *= bedDetail;
    float3 bedOffset = bedHit.x * TangentX + bedHit.y * TangentY;
    float3 at = SCShorePosition(origin, p);
    float3 bed = at + bedOffset;
    float bedDepth = max(0.0, WaterM + dot(bedSlope, bedHit.xy));
    float3 sunRay = refract(-SunDir, up, 1.0 / 1.33);
    float fall = max(0.25, -dot(sunRay, up));
    float sunPath = bedDepth / fall;
    float3 source = bed - (sunRay - dot(sunRay, up) * up) * sunPath;
    OpticalPath = lerp(WaterM, 0.61 * (bedHit.z + sunPath), bedDetail);
    float phaseDepth = Depth + dot(bedSlope, bedHit.xy);
    float sand = lerp(1.0, SCShoreSand(bed, phaseDepth, ShoreSlope, 1.0 - smoothstep(0.06, 0.30, WaterM), pixelM), SandWeight);
    float sunUp = dot(SunDir, up);
    float daylight = smoothstep(0.035, 0.19, sunUp) * smoothstep(50.0, 5000.0, SunLux);
    float throughSurface = smoothstep(0.13, 0.53, dot(viewNormal, ViewDirWS));
    float focus = CausticSun * smoothstep(0.259, 0.43, sunUp) * throughSurface
        * (1.0 - 0.84 * saturate(RainIntensity)) * (1.0 - 0.85 * totalFoam)
        * (1.0 - smoothstep(1.65, 2.5, bedDepth)) * smoothstep(0.015, 0.12, bedDepth)
        * (1.0 - smoothstep(0.085, 0.26, pixelM));
    [branch] if (focus > 0.001)
    {
        float3 relative = 256.0 * (float3(origin - int3(round(CausticCell))) + p - CausticOffset) + bedOffset;
        float2 uv = float2(dot(relative, CausticX), dot(relative, CausticY)) / SC_CAUSTIC_TILE_M;
        float rays = SCShoreRayLight(CausticMap, CausticMapSampler, uv + CausticPhases.xy, bedDepth, pixelM);
        float repeat = 0.36 * smoothstep(3.0, 17.0, Metres);
        [branch] if (repeat > 0.0)
        {
            float2 rotated = float2(dot(uv, float2(0.64, -0.57)), dot(uv, float2(0.57, 0.64)))
                + float2(0.37, 0.11) + CausticPhases.zw;
            rays = lerp(rays, SCShoreRayLight(CausticMap, CausticMapSampler, rotated, bedDepth, pixelM), repeat);
        }
        sand *= lerp(1.0, rays, focus);
    }
    float shadowDetail = (1.0 - smoothstep(0.04, 0.09, pixelM)) * (1.0 - smoothstep(1.05, 1.3, Depth));
    [branch] if (WaterM > 0.007 && WaterM < 0.90 && shadowDetail > 0.0 && daylight > 0.0 && shoreDrive > 0.03)
    {
        float3 shadowOffset = source - at;
        float shadowDepth = Depth + dot(shadowOffset, TangentX) * bedSlope.x + dot(shadowOffset, TangentY) * bedSlope.y;
        FSCShore shadow = SCShoreSurface(shadowDepth, ShoreSlope, source, ShoreSeconds, WindSpeed * shoreDrive,
            WaveHeight * shoreDrive, pixelM, LeafPostM, 1.0 - smoothstep(70.0, 170.0, Metres), shoreLook);
        [branch] if (shadow.Foam > 0.012)
        {
            float3 down = (downhill.x * TangentX + downhill.y * TangentY) * (1.0 - joinSand);
            float3 filmAt = SCShoreFoamDrift(source + down * shadow.ArcM, down, shadow.SwashAge);
            float shadowLip = shadow.Lip * smoothstep(0.08, 0.35, WaterM);
            float2 blocker = SCShoreBubble(ShoreFilm, ShoreFilmSampler, filmAt, up, shadow.Foam, shadowLip, SCShoreFilmMip(pixelM));
            float contact = smoothstep(0.007, 0.065, WaterM) * (1.0 - smoothstep(0.40, 0.90, WaterM));
            float frontShadow = smoothstep(0.10, 0.55, shadow.Fresh * rollDepth * SCShoreRoll(shadow.BreakerAge));
            sand *= 1.0 - lerp(0.78, 0.55, smoothstep(0.32, 0.75, sunUp))
                * max(blocker.y, frontShadow) * daylight * contact * shadowDetail;
        }
    }
    float contactM = WaterM / max(0.004, 0.20 * ShoreSlope);
    float rim = smoothstep(0.004, 0.018, contactM) * (1.0 - smoothstep(0.035, 0.085, contactM));
    SandLight *= lerp(1.0, sand * (1.0 - 0.17 * rim), bedDetail);
    tangentSlope += downhill * (0.025 * rim * bedDetail);
}
float bedFresnel = 0.0;
[branch] if (Depth < 4.3)
{
    float grazing = 1.0 - saturate(dot(n, ViewDirWS));
    bedFresnel = grazing * grazing * grazing * grazing * grazing * Edge * SCShoreFresnelWeight(Depth);
    SandLight *= 1.0 - bedFresnel;
    float reflectedSky = 0.30 * shoreLook * bedFresnel * (1.0 - smoothstep(0.18, 1.1, WaterM)) * (1.0 - totalFoam);
    ShoreLight += reflectedSky * ShoreSky;
    TroughLight = lerp(1.0, TroughLight, smoothstep(0.05, 2.0, Depth));
    tangentSlope = lerp(downhill * ShoreSlope, tangentSlope, Edge);
    roughness = lerp(SCShoreWetRoughness, roughness, Edge);
}
TroughLight *= 1.0 - shore.Shade;
float eyeHeight = dot(ViewDirWS, up) * Metres;
float replacement = smoothstep(7.0, 28.0, eyeHeight) * smoothstep(0.008, 0.035, variance)
    * smoothstep(0.04, 0.13, dot(SunDir, up)) * smoothstep(1.0, 1000.0, SunLux);
float shoreGlints = shoreLook * smoothstep(0.022, 0.090, WaterM) * (1.0 - smoothstep(1.0, 2.1, WaterM))
    * (1.0 - smoothstep(5.0, 12.0, eyeHeight)) * smoothstep(0.04, 0.12, dot(SunDir, up))
    * (1.0 - smoothstep(0.24, 0.44, dot(SunDir, up))) * smoothstep(1.0, 1000.0, SunLux);
replacement = max(replacement, 0.92 * shoreGlints);
[branch] if (replacement > 0.0)
{
    float glare = SCSeaSunGlitter(BubbleTex, BubbleTexSampler, origin, p, softPixel, up, n, ViewDirWS, SunDir,
        max(variance, 0.008 * shoreGlints));
    SunGlitter = replacement * Reflection * glare * Sunlight;
    float sunward = smoothstep(-0.3, 0.38, dot(-ViewDirWS, SunDir));
    float skyReturn = shoreLook * bedFresnel * (1.0 - smoothstep(0.11, 0.80, WaterM));
    Reflection *= 1.0 - 0.94 * replacement * sunward * (1.0 - 0.88 * skyReturn);
    roughness = lerp(roughness, max(base, 0.72 * roughness), replacement);
}
roughness = lerp(roughness, 0.92, saturate(totalFoam * 1.25));
CrestThin *= 1.0 - lead;
BubbleWater *= 1.0 - lead;
SunGlitter *= 1.0 - lead;
Reflection = lerp(Reflection, 1.0, lead);
TroughLight = lerp(TroughLight, 1.0, lead);
ShoreLight = lerp(ShoreLight, leadSky, lead);
return float4(lerp(tangentSlope + foamSlope, leadSlope, lead), lerp(roughness, 0.14, lead), totalFoam * (1.0 - lead));
""".replace("SURFACE_FADE_END_M", str(_constants("SurfaceFadeEndM")[0]))
