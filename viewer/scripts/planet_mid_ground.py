"""Body-fixed cliff projections and dune ripples."""

# Integer rotations retain the texture phase when the reduced position wraps.
CLIFF_BANDS = ((40, 5, 12, 13), (8, 4, -3, 5))


def cliff_band(index):
    metres, a, b, denominator = CLIFF_BANDS[index]
    return f"""
    float3 phase{index} = WSFracDemote(WSMultiply(LWCPosition, 1.0 / {metres * 100 * denominator}.0));
    float2x2 rotate{index} = float2x2({a}, {-b}, {b}, {a});
    cliff.read(RockDetail, RockDetailSampler, phase{index}, DX, DY, rotate{index},
               1.0 / {metres * 100 * denominator}.0, projection, warp, {str(index == 1).lower()},
               stone{index}, normal{index});
    """


MID_GROUND = """
OutGradient = 0.0;
OutWeights = Weights;
[branch]
if (Distance < 1600.0 || Distance >= 210000.0) return 1.0;

float nearFade = smoothstep(1600.0, 7000.0, Distance);
bool windOn = Weights.w > .001 && ShoreWet < 1.0;
bool rockOn = Weights.z > .035 && Distance < 95000.0;
[branch]
if (!windOn && !rockOn) return 1.0;

float normalSq = dot(Normal, Normal);
float3 surface = normalSq > 1e-8 ? Normal * rsqrt(max(normalSq, 1e-8)) : Up;

// Reduce before demoting so the body keeps centimetre precision. The explicit
// derivatives describe the continuous position on both sides of each wrap.
float3 coarseUV = WSFracDemote(WSMultiply(LWCPosition, 1.0 / 22300.0));
float4 coarse = Relief.SampleGrad(ReliefSampler, coarseUV, DX / 22300.0, DY / 22300.0) * 2.0 - 1.0;
float contrast = 0.0;

struct Ripple {
    float wave(float3 axis, float coordinate, float3 surface, float3 dx, float3 dy,
               float phaseWarp, float3 gradientWarp, out float3 gradient) {
        float3 tangent = axis - surface * dot(axis, surface);
        float footprint = max(abs(dot(dx, tangent)), abs(dot(dy, tangent))) * (11.0 / 4100.0);
        float filter = 1.0 - smoothstep(.16, .48, footprint);
        float phase = 6.2831853 * (coordinate * 11.0 + phaseWarp);
        float wind, windSlope;
        sincos(phase, wind, windSlope);
        gradient = windSlope * filter * (.19 * tangent + gradientWarp);
        return wind * filter;
    }
};
[branch]
if (windOn) {
    float3 fineUV = WSFracDemote(WSMultiply(LWCPosition, 1.0 / 4100.0));
    fineUV = fineUV.yzx + .018 * coarse.gba;
    float4 fine = Relief.SampleGrad(ReliefSampler, fineUV, DX.yzx / 4100.0, DY.yzx / 4100.0) * 2.0 - 1.0;
    // Both phases are body-fixed. Fade away an axis before it gets too steep
    // to describe distances on the ground.
    float xMix = smoothstep(.40, .72, 1.0 - surface.x * surface.x);
    float phaseWarp = 1.12 * coarse.a + .48 * coarse.b + .21 * fine.a;
    float3 gradientWarp = .08 * coarse.rgb + .025 * fine.zxy;
    gradientWarp -= surface * dot(gradientWarp, surface);
    Ripple ripple;
    float3 xGradient = 0, yGradient = 0;
    float xWind = 0, yWind = 0;
    [branch]
    if (xMix > 0) {
        xWind = ripple.wave(float3(1, 0, 0), fineUV.z, surface, DX, DY, phaseWarp, gradientWarp, xGradient);
    }
    [branch]
    if (xMix < 1) {
        yWind = ripple.wave(float3(0, 1, 0), fineUV.x, surface, DX, DY, phaseWarp, gradientWarp, yGradient);
    }
    float windFade = nearFade * (1.0 - smoothstep(65000.0, 210000.0, Distance));
    float windWeight = Weights.w * windFade * (1.0 - ShoreWet);
    OutGradient = lerp(yGradient, xGradient, xMix) * windWeight;
    contrast = .036 * lerp(yWind, xWind, xMix) * windWeight;
}

struct Cliff {
    void read(Texture2D tex, SamplerState samplerState, float3 phase, float3 dx, float3 dy,
              float2x2 rot, float scale, float3 weights, float3 warp, bool withNormal,
              out float2 value, out float3 normal) {
        value = 0;
        normal = 0;
        [unroll]
        for (int axis = 0; axis < 3; ++axis) {
            [branch]
            if (weights[axis] > 0) {
                int u = (axis + 1) % 3, v = (axis + 2) % 3;
                float2 uv = mul(rot, float2(phase[u], phase[v])) + float2(warp[u], warp[v]);
                float4 data = tex.SampleGrad(samplerState, uv,
                    mul(rot, float2(dx[u], dx[v]) * scale), mul(rot, float2(dy[u], dy[v]) * scale)) * 2.0 - 1.0;
                if (withNormal) {
                    float2 xy = mul(data.rg, rot) * rsqrt(dot(rot[0], rot[0]));
                    normal[u] += xy.x * weights[axis];
                    normal[v] += xy.y * weights[axis];
                }
                value += data.ba * weights[axis];
            }
        }
    }
};
Cliff cliff;
[branch]
if (rockOn) {
    float3 faces = abs(surface);
    float maximum = max(faces.x, max(faces.y, faces.z));
    float3 projection = smoothstep(.74, .98, faces / max(maximum, .001));
    // Remove the shared minimum to keep two reads and fade out at three-way corners.
    projection -= min(projection.x, min(projection.y, projection.z));
    projection /= max(1.0, dot(projection, 1.0));
    float3 warp = .21 * coarse.rgb + .12 * coarse.gba;
    float fineFade = 1.0 - smoothstep(5500.0, 14000.0, Distance);
    float2 stone0, stone1 = 0;
    float3 normal0, normal1 = 0;
    CLIFF_COARSE
    [branch]
    if (fineFade > .001) {
        CLIFF_FINE
    }
    float rockFade = nearFade * (1.0 - smoothstep(21000.0, 95000.0, Distance));
    float relief = .76 * stone0.x + .27 * stone1.x * fineFade;
    float land = max(1.0 - Weights.w, .001);
    float rock = Weights.z / land;
    float tear = 4.0 * rock * (1.0 - rock) * rockFade;
    float shift = land * (saturate(rock + tear * (1.45 * (rock - .5) + .38 * relief)) - rock);
    OutWeights.xy -= shift * Weights.xy / max(Weights.x + Weights.y, .001);
    OutWeights.z += shift;
    float slope = 1.0 - saturate(dot(Up, surface));
    float strength = rockFade * (.30 + .70 * smoothstep(.035, .19, slope)) * OutWeights.z;
    contrast += strength * (.39 * stone0.y + .14 * stone1.y * fineFade + .13 * stone0.x + .14 * coarse.a);

    // At grazing sun, keep the added gradient shorter than the smooth
    // normal's sunward component so the detail cannot cross the terminator.
    [branch]
    if (Distance < 10000.0) {
        float normalFade = 1.0 - smoothstep(2500.0, 10000.0, Distance);
        float3 offset = normal1 * (strength * normalFade);
        float limit = .44 * saturate(dot(surface, Sun));
        OutGradient -= offset * min(1.0, limit * rsqrt(max(dot(offset, offset), 1e-8)));
    }
}
return 1.0 + contrast;
""".replace("CLIFF_COARSE", cliff_band(0)).replace("CLIFF_FINE", cliff_band(1))
