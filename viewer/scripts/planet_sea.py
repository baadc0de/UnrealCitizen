"""Body-space wave packets for the planet's deferred sea material."""

SEA_SURFACE = """
struct FSeaNoise
{
    float4 Corner(int3 Cell)
    {
        uint3 c = asuint(Cell);
        uint h = c.x * 1597334677u ^ c.y * 3812015801u ^ c.z * 2798796415u;
        h = (h ^ (h >> 16)) * 0x7feb352du;
        h = (h ^ (h >> 15)) * 0x846ca68bu;
        h ^= h >> 16;
        return float4(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u, h >> 24) / 255.0;
    }

    float4 Sample(int3 Origin, float3 Local)
    {
        int3 c = Origin + int3(floor(Local));
        float3 t = frac(Local);
        t = t * t * (3 - 2 * t);
        float4 a = lerp(Corner(c), Corner(c + int3(1, 0, 0)), t.x);
        float4 b = lerp(Corner(c + int3(0, 1, 0)), Corner(c + int3(1, 1, 0)), t.x);
        float4 d = lerp(Corner(c + int3(0, 0, 1)), Corner(c + int3(1, 0, 1)), t.x);
        float4 e = lerp(Corner(c + int3(0, 1, 1)), Corner(c + int3(1, 1, 1)), t.x);
        return lerp(lerp(a, b, t.y), lerp(d, e, t.y), t.z);
    }
};

// XYZ are whole cycles per 256 m cell. W is the component's peak slope.
// The bands span 14–40 m, 1.8–7.2 m and 0.22–0.86 m.
const float4 waves[15] = {
    float4(4, 0, -5, .033), float4(5, 3, -6, .036), float4(5, 7, -6, .044),
    float4(3, 14, -3, .035), float4(-1, 18, 3, .029),
    float4(22, -5, -28, .031), float4(31, 10, -38, .041), float4(34, 42, -40, .044),
    float4(30, 84, -31, .038), float4(6, 142, 5, .028),
    float4(181, -36, -234, .025), float4(244, 126, -300, .031), float4(244, 420, -272, .028),
    float4(170, 768, -146, .027), float4(-185, 1098, 338, .021)
};
const float3 wind = float3(.453, .731, -.511);
const float periodSeconds = 64.0;
const int cells[3] = { 8, 64, 512 };
// Envelopes drift at half the representative deep-water phase speed of each band.
const float groupSpeed[3] = { 3.06, 1.25, .40 };
const float shallowDepth[3] = { 6, 2.5, 1.1 };

float3 p = float3(XY, ZCell.x);
int3 origin = int3(round(float3(CellXY, ZCell.y)));
float3 up = normalize(float3(origin) + p);
float3 dx = ddx(p), dy = ddy(p);
float pixel = max(length(dx), length(dy));
float shorePixel = min(fwidth(Depth), .35);
float distanceFade = 1 - smoothstep(450, 2000, Metres);
float farRough = lerp(.75, .24, smoothstep(.05, 3.0, Depth));
if (distanceFade <= 0)
    return float4(0, 0, farRough, 0);

FSeaNoise noise;
float3 slope = 0;
float variance = 0;
float foam = 0;

[unroll] for (int band = 0; band < 3; ++band)
{
    float packetPixels = pixel * cells[band];
    float packetDetail = 1 - smoothstep(.16, .55, packetPixels);
    float4 packet = .5;
    [branch] if (packetDetail > 0)
    {
        float3 travel = wind * (periodSeconds * groupSpeed[band] / 256.0);
        float3 sampleAt = (p - WavePhase * travel) * cells[band];
        int3 cell = origin * cells[band];
        float4 pattern = noise.Sample(cell, sampleAt);
        // Wrap the travelling packets with a smooth crossfade. The noise never repeats in space.
        [branch] if (WavePhase > .875)
            pattern = lerp(pattern, noise.Sample(cell, sampleAt + cells[band] * travel), smoothstep(.875, 1, WavePhase));
        packet = lerp(.5, pattern, packetDetail);
    }
    float damping = smoothstep(.04, shallowDepth[band], Depth);

    [unroll] for (int wave = 0; wave < 5; ++wave)
    {
        float4 w = waves[5 * band + wave];
        float3 k = w.xyz - up * dot(w.xyz, up);
        float squaredProjection = dot(k, k) / dot(w.xyz, w.xyz);
        float gate = lerp(.09, 1.30, smoothstep(.17, .81, packet[(wave + 1) & 3]));
        float amplitude = w.w * damping * gate;
        // Count cycles across the pixel in both screen axes, including packet distortion.
        float footprint = max(abs(dot(w.xyz, dx)), abs(dot(w.xyz, dy))) + 1.15 * packetPixels;
        float visible = 1 - smoothstep(.25, .50, footprint);
        variance += .5 * amplitude * amplitude * squaredProjection * (1 - visible * visible);
        [branch] if (visible > 0)
        {
            // Round each carrier's deep-water frequency to whole cycles per period.
            float cycles = round(periodSeconds * sqrt(1.5607765 * length(w.xyz) / 256.0));
            float phase = frac(dot(w.xyz, p)) + 1.85 * (packet[wave & 3] - .5) - frac(WavePhase * cycles);
            slope += k * (rsqrt(dot(w.xyz, w.xyz)) * amplitude * visible * cos(6.2831853 * phase));
        }
    }
    if (band == 1)
    {
        float crest = Depth - lerp(.07, .46, packet.b);
        float ribbon = 1 - smoothstep(.045, .12 + shorePixel, abs(crest));
        foam = .38 * ribbon * smoothstep(.48, .73, packet.a) * packetDetail;
    }
}

// In Substrate the slope width is roughness squared. Add filtered slope variance to its square.
float base = lerp(.74, .19, smoothstep(.05, 3.0, Depth));
float width = base * base;
float roughness = sqrt(sqrt(width * width + .75 * variance));
float2 tangentSlope = float2(dot(slope, TangentX), dot(slope, TangentY));
return float4(tangentSlope * distanceFade, lerp(farRough, roughness, distanceFade), foam * distanceFade);
"""
