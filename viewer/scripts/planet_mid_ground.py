"""Body-fixed cliff projections and filtered ground relief."""

# Integer rotations retain the texture phase when the reduced position wraps.
CLIFF_BANDS = ((40, 5, 12, 13), (8, 4, -3, 5))


def cliff_band(index):
    metres, a, b, denominator = CLIFF_BANDS[index]
    return f"""
    float3 phase{index} = WSFracDemote(WSMultiply(LWCPosition, 1.0 / {metres * 100 * denominator}.0));
    float2x2 rotate{index} = float2x2({a}, {-b}, {b}, {a});
    cliff.read(RockDetail, RockDetailSampler, phase{index}, DX, DY, rotate{index},
               1.0 / {metres * 100 * denominator}.0, projection, warp{index},
               stone{index}, normal{index});
    """


MID_GROUND = """
OutGradient = 0.0;
OutRoughness = 0.0;
OutWeights = Weights;
[branch]
if (Distance < 1600.0 || Distance >= 360000.0) return 1.0;

float nearFade = smoothstep(1600.0, 7000.0, Distance);
float rockFade = nearFade * (1.0 - smoothstep(115000.0, 320000.0, Distance));
float coverFade = nearFade * (1.0 - smoothstep(110000.0, 360000.0, Distance));
float slope = 1.0 - saturate(dot(Up, Normal));
float frost = 1.0 - smoothstep(75.0 / 255.0, 120.0 / 255.0, Climate.y);
float snow = frost * (1.0 - smoothstep(.08, .32, slope)) * (1.0 - Weights.z * .8);

// Reduce before demoting so the body keeps centimetre precision. The explicit
// derivatives describe the continuous position on both sides of each wrap.
float3 coarseUV = WSFracDemote(WSMultiply(LWCPosition, 1.0 / 22300.0));
float4 coarse = Relief.SampleGrad(ReliefSampler, coarseUV, DX / 22300.0, DY / 22300.0) * 2.0 - 1.0;
float3 fineUV = WSFracDemote(WSMultiply(LWCPosition, 1.0 / 4100.0));
fineUV = fineUV.yzx + .018 * coarse.gba;
float4 fine = Relief.SampleGrad(ReliefSampler, fineUV, DX.yzx / 4100.0, DY.yzx / 4100.0) * 2.0 - 1.0;

float windPhase = 6.2831853 * (fineUV.z * 11.0 + 1.12 * coarse.a + .48 * coarse.b + .21 * fine.a);
float wind, windSlope;
sincos(windPhase, wind, windSlope);
float windFilter = 1.0 - smoothstep(.16, .48, max(abs(DX.x), abs(DY.x)) * (11.0 / 4100.0));
float windFade = nearFade * (1.0 - smoothstep(65000.0, 210000.0, Distance));
float windWeight = (Weights.w * (1.0 - snow) + .57 * snow) * windFilter * windFade;
float vegetation = Weights.x * (1.0 - snow) * smoothstep(.20, .67, Climate.x) * (.44 + .56 * Cover);
float loose = Weights.y * (1.0 - snow);
float3 uphill = Up - Normal * dot(Up, Normal);
float3 streak = fine.rgb - .88 * uphill * dot(fine.rgb, uphill) / (.04 + dot(uphill, uphill));
float3 detail = coverFade * (vegetation * (2.1 * fine.rgb + .35 * coarse.rgb) + .32 * loose * streak);
detail += windSlope * windWeight * (float3(.19, 0, 0) + .08 * coarse.rgb + .025 * fine.rgb);
float contrast = .036 * wind * windWeight + coverFade * (vegetation * (.25 * fine.a + .07 * coarse.a) + loose * .10 * fine.a);

struct Cliff {
    void read(Texture2D tex, SamplerState samplerState, float3 phase, float3 dx, float3 dy,
              float2x2 rot, float scale, float3 weights, float3 warp, out float2 value, out float3 normal) {
        value = 0;
        normal = 0;
        [unroll]
        for (int axis = 0; axis < 3; ++axis) {
            [branch]
            if (weights[axis] > .001) {
                int u = (axis + 1) % 3, v = (axis + 2) % 3;
                float2 uv = mul(rot, float2(phase[u], phase[v])) + float2(warp[u], warp[v]);
                float4 data = tex.SampleGrad(samplerState, uv,
                    mul(rot, float2(dx[u], dx[v]) * scale), mul(rot, float2(dy[u], dy[v]) * scale)) * 2.0 - 1.0;
                float2 xy = mul(data.rg, rot) * rsqrt(dot(rot[0], rot[0]));
                normal[u] += xy.x * weights[axis];
                normal[v] += xy.y * weights[axis];
                value += data.ba * weights[axis];
            }
        }
    }
};
Cliff cliff;
float exposed = .30 + .70 * smoothstep(.035, .19, slope);
[branch]
if (Weights.z * exposed > .035 && rockFade > .001) {
    float3 faces = abs(Normal);
    int smallest = faces.x <= min(faces.y, faces.z) ? 0 : (faces.y <= faces.z ? 1 : 2);
    float maximum = max(faces.x, max(faces.y, faces.z));
    float junction = 1.0 - smoothstep(.77, .97, faces[smallest] / maximum);
    float3 projection = smoothstep(.74, .98, faces / maximum);
    projection[smallest] = 0;
    projection /= dot(projection, 1.0);
    // Keep the warp slower than either cliff projection so it bends the joints
    // without folding the rock image back on itself.
    float3 drift = sin(6.2831853 * (coarseUV.yzx + .12 * sin(6.2831853 * coarseUV.zxy)));
    float3 warp0 = .23 * drift + .043 * coarse.rgb;
    float3 warp1 = .37 * drift + .055 * coarse.rgb + .021 * fine.rgb;
    float fineFade = 1.0 - smoothstep(55000.0, 155000.0, Distance);
    float2 stone0, stone1 = 0;
    float3 normal0, normal1 = 0;
    CLIFF_COARSE
    [branch]
    if (fineFade > .001) {
        CLIFF_FINE
    }
    float relief = (.76 * stone0.x + .27 * stone1.x * fineFade) * junction;
    float land = max(1.0 - Weights.w, .001);
    float rock = Weights.z / land;
    float tear = 4.0 * rock * (1.0 - rock) * rockFade;
    float shift = land * (saturate(rock + tear * (1.45 * (rock - .5) + .38 * relief)) - rock);
    OutWeights.xy -= shift * Weights.xy / max(Weights.x + Weights.y, .001);
    OutWeights.z += shift;
    float strength = rockFade * exposed * OutWeights.z;
    detail -= strength * junction * (1.57 * normal0 + .37 * normal1 * fineFade);
    contrast += strength * (junction * (.39 * stone0.y + .14 * stone1.y * fineFade + .13 * stone0.x) + .14 * coarse.a);

    // Only the generator's limestone has bedding. Weathered breaks mask the
    // step-shaped edges, leaving wider debris shelves between the ledges.
    [branch]
    if (Geology.x > .02) {
        float strata = frac((Height + 20.0 * coarse.a + 6.0 * fine.a) / 23.0);
        float thickness = lerp(.12, .43, saturate(.5 + coarse.g));
        float ledge = smoothstep(.0, .08, strata) * (1.0 - smoothstep(thickness, thickness + .14, strata));
        float below = smoothstep(.72, .88, strata) * (1.0 - smoothstep(.94, 1.0, strata));
        float bedFilter = 1.0 - smoothstep(.15, .55, max(abs(HeightDX), abs(HeightDY)) / 23.0);
        float bed = strength * Geology.x * bedFilter * smoothstep(-.4, .45, relief + coarse.a);
        detail += Up * bed * (.48 * below - .19 * ledge);
        contrast += bed * (.09 * ledge - .16 * below);
    }
}
OutGradient = detail;
OutRoughness = contrast * .16;
return 1.0 + contrast;
""".replace("CLIFF_COARSE", cliff_band(0)).replace("CLIFF_FINE", cliff_band(1))
