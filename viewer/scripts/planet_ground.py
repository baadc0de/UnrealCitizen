"""Inputs and shader expressions shared by the ground material (valley and planet) and its tests."""

import json
import math
from pathlib import Path
import re


HERE = Path(__file__).resolve().parent
HEADER = HERE.parents[1] / "plugins/SCBridge/Source/SCBridge/Public/SCTerrainTile.h"
PERIOD_M = int(re.search(r"\bPeriodMm\s*=\s*(\d+);", HEADER.read_text(encoding="utf-8"))[1]) / 1000
PALETTE = json.loads((HERE.parents[1] / "crates/uc-planet/planet_palette.json").read_text(encoding="utf-8"))

# Alternating-row equilateral-like triangle grid for stochastic tiling.
# Both spans divide PERIOD_M (9,984 m) into even cell counts: 9984 / 6.0 = 1664, 9984 / 5.2 = 1920.
# Ratio 5.2 / 6.0 = 0.86667 (within 0.07% of sqrt(3)/2 = 0.86603); ~1.4x a 4 m tile so no 2x2 repeat forms inside a cell.
TRI_SX = 6.0
TRI_SY = 5.2
MAX_GROUND_LAYERS = 32

WRAP = "return P - floor(P / Period) * Period;"

# The frame carries the two projected ratios, their common denominator and the array slice.
FACE_FRAME = """float3 a = abs(Direction);
uint axis = a.x >= a.y && a.x >= a.z ? 0 : (a.y >= a.z ? 1 : 2);
float s = Direction[axis] < 0 ? -1 : 1;
float2 ratios = float2(Direction[(axis + 1) % 3], s * Direction[(axis + 2) % 3]) / a[axis];
return float4(ratios, a[axis], 2 * axis + (s < 0));"""

FACE = "return float3(saturate(atan(Frame.xy) * (2.0 / 3.141592653589793) + 0.5), Frame.w);"

FACE_GRADIENT = "return (Duv - UV * Dmajor) * (2.0 / 3.141592653589793) / (Major * (1 + UV * UV));"

FACE_GRADIENTS = """struct Projection {
    float2 gradient(float2 UV, float2 Duv, float Major, float Dmajor) {
        """ + FACE_GRADIENT + """
    }
};
Projection projection;
uint face = (uint)Frame.w;
uint axis = face / 2;
float s = (face & 1u) ? -1 : 1;
uint u = (axis + 1) % 3, v = (axis + 2) % 3;
return float4(projection.gradient(Frame.xy, float2(DX[u], s * DX[v]), Frame.z, s * DX[axis]),
              projection.gradient(Frame.xy, float2(DY[u], s * DY[v]), Frame.z, s * DY[axis]));"""

NEAR_COLOUR = """float3 base = Soil * Weights.r + Scree * Weights.g + Rock * Weights.b + Sand * Weights.a;
float cover = Cover.x * clamp((Weights.r + .03) / (Painted.r + .03), 0.0, 1.7);
base += (lerp(DryCover, WetCover, Climate.x) - Soil) * cover + (Litter - Soil) * Cover.y;
base += float3(1.0, .58, .26) * RockTint * Weights.b * .23;
float frost = 1 - smoothstep(75.0 / 255, 120.0 / 255, Climate.y);
float snow = frost * (1 - Weights.b * (255.0 / 320)) * (0.65 + 0.35 * Climate.x);
float3 c = saturate(lerp(base, Snow, snow) / 255);
return lerp(c / 12.92, pow((c + 0.055) / 1.055, 2.4), step(0.04045, c));"""

ROCK_AXES = """uint uAxis = ((uint)Face / 2 + 1) % 3;
float3 u = 0;
u[uAxis] = 1;
u = normalize(u - dot(u, Up) * Up);
float3 v = cross(Up, u);
float3 n = abs(float3(dot(N, u), dot(N, v), dot(N, Up)));
float3 w = pow(n, 6);
return w / max(dot(w, 1), 1e-6);"""

# Reworked M_SC_Ground core sampler (WP-W10 PR 1):
# - Reads up to 32 layers from 3 packed Texture2DArrays (Color BC1, Normal BC5, SmoothHeight BC5 R=smooth G=height)
#   plus GroundMediumNormalArray (macro normals) and GroundLayerAtlas (PF_FloatRGBA shared 2D tile atlas).
# - Alternating-row periodic triangle stochastic tiling (random continuous rotation + offset per cell, local UV from
#   each cell vertex so arbitrary angles wrap seamlessly across Wrap = 9,984 m).
# - Real branches + explicit SampleGrad derivatives; slope-gated 2-plane biplanar rock when 1 - dot(N, Up) > 0.13.
# - Texture reads per pixel (excluding the 4 L1 atlas Loads):
#     1-layer interior (1 cell): 3 near / 4 mid / 2 far
#     1-layer cell join (2 cells): 6 near / 7 mid / 3 far
#     1-layer triple core (3 cells): 9 near / 10 mid / 4 far
#     3-layer border or steep rock cliff (max 6 taps x 3 arrays + 1 macro): 19 hard max.
GROUND_SAMPLE = """
// 1. Decode top-3 layer IDs & weights (1-based AtlasSlot > 0 reads shared PF_FloatRGBA atlas; 0 = VertexColor RGBA fallback,
// because unset Custom Primitive Data defaults to 0.0 in Unreal's GPU Scene).
uint topId[3] = { 0u, 1u, 2u };
float topW[3] = { 1.0, 0.0, 0.0 };
float4 roleW = float4(0.0, 0.0, 0.0, 0.0);
float snowW = 0.0;

[branch]
if (AtlasSlot > 0.5)
{
    int slot = (int)round(AtlasSlot) - 1;
    int cols = max(1, (int)round(AtlasCols));
    int postSide = max(2, (int)round(AtlasPostSide));
    int quads = max(1, (int)round(TileQuads));
    int2 slotOrigin = int2(slot % cols, slot / cols) * postSide;
    float2 gp = UV0 / max(TileStepM, 1e-4) + quads * 0.5;
    int2 c0 = clamp((int2)floor(gp), int2(0, 0), int2(quads - 1, quads - 1));
    float2 f = saturate(gp - (float2)c0);
    float cb[4] = { (1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y };
    int2 p[4] = { c0, c0 + int2(1, 0), c0 + int2(0, 1), c0 + int2(1, 1) };

    // On a 2:1 edge whose neighbour is coarser (4-bit CoarseEdges mask: 1=-X, 2=+X, 4=-Y, 8=+Y), replace the
    // fine tile's odd edge post with the mean of its two adjacent even posts (0 extra texture reads).
    uint coarseMask = (uint)round(max(CoarseEdges, 0.0));
    if (coarseMask != 0u)
    {
        if ((coarseMask & 1u) != 0u && c0.x == 0)
        {
            if ((c0.y & 1) == 0) { cb[0] += 0.5 * cb[2]; cb[2] *= 0.5; p[2].y += 1; }
            else                 { cb[2] += 0.5 * cb[0]; cb[0] *= 0.5; p[0].y -= 1; }
        }
        if ((coarseMask & 2u) != 0u && c0.x == quads - 1)
        {
            if ((c0.y & 1) == 0) { cb[1] += 0.5 * cb[3]; cb[3] *= 0.5; p[3].y += 1; }
            else                 { cb[3] += 0.5 * cb[1]; cb[1] *= 0.5; p[1].y -= 1; }
        }
        if ((coarseMask & 4u) != 0u && c0.y == 0)
        {
            if ((c0.x & 1) == 0) { cb[0] += 0.5 * cb[1]; cb[1] *= 0.5; p[1].x += 1; }
            else                 { cb[1] += 0.5 * cb[0]; cb[0] *= 0.5; p[0].x -= 1; }
        }
        if ((coarseMask & 8u) != 0u && c0.y == quads - 1)
        {
            if ((c0.x & 1) == 0) { cb[2] += 0.5 * cb[3]; cb[3] *= 0.5; p[3].x += 1; }
            else                 { cb[3] += 0.5 * cb[2]; cb[2] *= 0.5; p[2].x -= 1; }
        }
    }

    uint uid[4] = { 255u, 255u, 255u, 255u };
    float uw[4] = { 0.0, 0.0, 0.0, 0.0 };
    int nU = 0;

    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        uint4 h = f32tof16(Atlas.Load(int3(slotOrigin + p[k], 0)));
        uint cid[4] = {
            (((h.r >> 10) & 31u) - 1u) * 4u + ((h.r >> 8) & 3u),
            (((h.g >> 10) & 31u) - 1u) * 4u + ((h.g >> 8) & 3u),
            (((h.b >> 10) & 31u) - 1u) * 4u + ((h.b >> 8) & 3u),
            (((h.a >> 10) & 31u) - 1u) * 4u + ((h.a >> 8) & 3u)
        };
        uint w0i = h.r & 255u;
        uint w1i = h.g & 255u;
        uint w2i = h.b & 255u;
        uint w3i = (w0i + w1i + w2i < 255u) ? (255u - (w0i + w1i + w2i)) : 0u;
        float cw[4] = { w0i / 255.0, w1i / 255.0, w2i / 255.0, w3i / 255.0 };
        snowW += cb[k] * ((h.a & 255u) / 255.0);

        [unroll]
        for (int s = 0; s < 4; ++s)
        {
            float contrib = cb[k] * cw[s];
            if (contrib > 1e-4)
            {
                uint lid = min(cid[s], 31u);
                if (lid == 0u) roleW.x += contrib;
                else if (lid == 1u) roleW.y += contrib;
                else if (lid == 2u) roleW.z += contrib;
                else if (lid == 3u) roleW.w += contrib;

                bool found = false;
                [unroll]
                for (int u = 0; u < 4; ++u)
                {
                    if (u < nU && uid[u] == lid) { uw[u] += contrib; found = true; break; }
                }
                if (!found)
                {
                    if (nU < 4) { uid[nU] = lid; uw[nU] = contrib; nU++; }
                    else
                    {
                        int mi = 0;
                        if (uw[1] < uw[mi]) mi = 1;
                        if (uw[2] < uw[mi]) mi = 2;
                        if (uw[3] < uw[mi]) mi = 3;
                        if (contrib > uw[mi]) { uid[mi] = lid; uw[mi] = contrib; }
                    }
                }
            }
        }
    }

    // Sort descending into top-3 layers and normalize.
    [unroll]
    for (int i = 0; i < 3; ++i)
    {
        [unroll]
        for (int j = i + 1; j < 4; ++j)
        {
            if (uw[j] > uw[i])
            {
                float tw = uw[i]; uw[i] = uw[j]; uw[j] = tw;
                uint ti = uid[i]; uid[i] = uid[j]; uid[j] = ti;
            }
        }
        topId[i] = uid[i] < 32u ? uid[i] : 0u;
        topW[i] = uw[i];
    }
    float tsum = topW[0] + topW[1] + topW[2];
    if (tsum > 1e-4) { topW[0] /= tsum; topW[1] /= tsum; topW[2] /= tsum; }
    else { topId[0] = 0u; topW[0] = 1.0; topW[1] = 0.0; topW[2] = 0.0; }
    float rsum = roleW.x + roleW.y + roleW.z + roleW.w;
    if (rsum > 1e-4) roleW /= rsum;
}
else
{
    float4 vw = max(VertexW, 0.0);
    float vsum = vw.x + vw.y + vw.z + vw.w;
    roleW = vsum > 1e-4 ? vw / vsum : float4(1.0, 0.0, 0.0, 0.0);
    uint ids[4] = { 0u, 1u, 2u, 3u };
    float ws[4] = { roleW.x, roleW.y, roleW.z, roleW.w };
    [unroll]
    for (int i = 0; i < 3; ++i)
    {
        [unroll]
        for (int j = i + 1; j < 4; ++j)
        {
            if (ws[j] > ws[i])
            {
                float tw = ws[i]; ws[i] = ws[j]; ws[j] = tw;
                uint ti = ids[i]; ids[i] = ids[j]; ids[j] = ti;
            }
        }
        topId[i] = ids[i];
        topW[i] = ws[i];
    }
    float tsum = topW[0] + topW[1] + topW[2];
    if (tsum > 1e-4) { topW[0] /= tsum; topW[1] /= tsum; topW[2] /= tsum; }
}
OutRoleW = roleW;

// 2. Per-layer metadata (uniform registers, 0 texture reads).
float4 tilePack[8] = { LT0, LT1, LT2, LT3, LT4, LT5, LT6, LT7 };
float4 flagPack[8] = { LF0, LF1, LF2, LF3, LF4, LF5, LF6, LF7 };
float layerTile[3];
float layerRock[3];
uint layerMed[3];
[unroll]
for (int i = 0; i < 3; ++i)
{
    uint g = topId[i] >> 2;
    uint c = topId[i] & 3u;
    float t = tilePack[g][c];
    layerTile[i] = max(t > 0.0 ? t : 4.0, 0.1);
    uint fl = (uint)round(max(flagPack[g][c], 0.0));
    layerRock[i] = (fl & 1u) ? 1.0 : 0.0;
    layerMed[i] = fl >> 1;
}

// 3. Alternating-row periodic triangle grid (6.0 m x 5.2 m; divides 9,984 m into 1,664 x 1,920 even cells).
float gy = UV.y / 5.2;
int ry = (int)floor(gy);
float fy = gy - (float)ry;
int topShift = ry & 1;
float gx = UV.x / 6.0 - 0.5 * (float)topShift;
int rx = (int)floor(gx);
float fx = gx - (float)rx;

int2 cellIdx[3];
float cellBary[3];
if (fx < 0.5 * fy)
{
    cellIdx[0] = int2(rx, ry);
    cellIdx[1] = int2(rx - 1 + topShift, ry + 1);
    cellIdx[2] = int2(rx + topShift, ry + 1);
    cellBary[0] = 1.0 - fy;
    cellBary[1] = 0.5 * fy - fx;
    cellBary[2] = fx + 0.5 * fy;
}
else if (fx > 1.0 - 0.5 * fy)
{
    cellIdx[0] = int2(rx + 1, ry);
    cellIdx[1] = int2(rx + topShift, ry + 1);
    cellIdx[2] = int2(rx + 1 + topShift, ry + 1);
    cellBary[0] = 1.0 - fy;
    cellBary[1] = 1.0 - fx + 0.5 * fy;
    cellBary[2] = fx - 1.0 + 0.5 * fy;
}
else
{
    cellIdx[0] = int2(rx, ry);
    cellIdx[1] = int2(rx + 1, ry);
    cellIdx[2] = int2(rx + topShift, ry + 1);
    cellBary[0] = 1.0 - fx - 0.5 * fy;
    cellBary[1] = fx - 0.5 * fy;
    cellBary[2] = fy;
}

// Local vector from each cell vertex (identical across Wrap) + wrapped cell ID for hash.
float2 cellLocal[3];
uint cellHash[3];
float cellW[3];
int nx = Wrap > 0.0 ? max(1, (int)round(Wrap / 6.0)) : 0;
int ny = Wrap > 0.0 ? max(2, 2 * (int)round(Wrap / 10.4)) : 0;
float wSumC = 0.0;
[unroll]
for (int k = 0; k < 3; ++k)
{
    int2 ci = cellIdx[k];
    float2 origin = float2(((float)ci.x + 0.5 * (float)(ci.y & 1)) * 6.0, (float)ci.y * 5.2);
    cellLocal[k] = UV - origin;
    int2 wi = ci;
    if (nx > 0) wi.x = (wi.x % nx + nx) % nx;
    if (ny > 0) wi.y = (wi.y % ny + ny) % ny;
    uint h = (uint)wi.x * 1597334677u ^ (uint)wi.y * 3812015801u;
    h = (h ^ (h >> 16)) * 0x7feb352du;
    cellHash[k] = h ^ (h >> 15);
    float sb = max(cellBary[k] - 0.28, 0.0);
    float sw = sb * sb * sb;
    cellW[k] = sw;
    wSumC += sw;
}
if (wSumC > 1e-6) { cellW[0] /= wSumC; cellW[1] /= wSumC; cellW[2] /= wSumC; }
else { cellW[0] = cellBary[0]; cellW[1] = cellBary[1]; cellW[2] = cellBary[2]; }

// Sort the 3 cells descending so cellW[0] >= cellW[1] >= cellW[2].
[unroll]
for (int i = 0; i < 2; ++i)
{
    [unroll]
    for (int j = i + 1; j < 3; ++j)
    {
        if (cellW[j] > cellW[i])
        {
            float tw = cellW[i]; cellW[i] = cellW[j]; cellW[j] = tw;
            float2 tl = cellLocal[i]; cellLocal[i] = cellLocal[j]; cellLocal[j] = tl;
            uint th = cellHash[i]; cellHash[i] = cellHash[j]; cellHash[j] = th;
        }
    }
}

// 4. Sample active layers with real branches and explicit SampleGrad derivatives.
bool bDetail = Detail > 1e-3;
float slope = 1.0 - abs(dot(WorldNormal, Up));

// Pre-sort the 3 orthogonal planes (0: YZ, 1: XZ, 2: XY) for slope-gated 2-plane biplanar rock.
int bpIdx[3] = { 0, 1, 2 };
float bpW[3] = { RockAxesW.x, RockAxesW.y, RockAxesW.z };
[unroll]
for (int i = 0; i < 2; ++i)
{
    [unroll]
    for (int j = i + 1; j < 3; ++j)
    {
        if (bpW[j] > bpW[i])
        {
            float tw = bpW[i]; bpW[i] = bpW[j]; bpW[j] = tw;
            int ti = bpIdx[i]; bpIdx[i] = bpIdx[j]; bpIdx[j] = ti;
        }
    }
}
float bpSum = max(bpW[0] + bpW[1], 1e-4);
bpW[0] /= bpSum;
bpW[1] /= bpSum;

float lLight[3] = { 0.5, 0.5, 0.5 };
float lStone[3] = { 0.0, 0.0, 0.0 };
float lSmooth[3] = { 0.0, 0.0, 0.0 };
float lHeight[3] = { 0.5, 0.5, 0.5 };
float3 lNorm[3] = { float3(0, 0, 1), float3(0, 0, 1), float3(0, 0, 1) };

[unroll]
for (int li = 0; li < 3; ++li)
{
    [branch]
    if (topW[li] > 1e-3)
    {
        float slice = (float)topId[li];
        float tileM = layerTile[li];
        float invTile = 1.0 / tileM;
        // Blend planar and 2-plane rock across ~26-33 deg (slope 0.10..0.16); outside the band read only one path.
        float biplanarBlend = (layerRock[li] > 0.5) ? smoothstep(0.10, 0.16, slope) : 0.0;

        float bpG = 0.5, bpB = 0.0, bpSmooth = 0.0, bpHeight = 0.5;
        float2 bpNxy = 0.0;
        [branch]
        if (biplanarBlend > 0.0)
        {
            // Slope-gated 2-plane biplanar projection (at most 2 taps); snap tile to divide Wrap cleanly.
            float bpTile = Wrap > 0.0 ? Wrap / max(1.0, round(Wrap / tileM)) : tileM;
            float invBpTile = 1.0 / max(bpTile, 0.1);
            float pColG[2] = { 0.5, 0.5 };
            float pColB[2] = { 0.0, 0.0 };
            float2 pNxy[2] = { float2(0, 0), float2(0, 0) };
            float pSm[2] = { 0.0, 0.0 };
            float pHt[2] = { 0.5, 0.5 };
            float pW[2] = { bpW[0], bpW[1] };

            [unroll]
            for (int p = 0; p < 2; ++p)
            {
                [branch]
                if (pW[p] > 1e-3)
                {
                    int plane = bpIdx[p];
                    float2 puv = plane == 0 ? float2(RawUV.y, Z) : (plane == 1 ? float2(RawUV.x, Z) : UV);
                    float2 pdx = plane == 0 ? float2(DX.y, DZX) : (plane == 1 ? float2(DX.x, DZX) : DX);
                    float2 pdy = plane == 0 ? float2(DY.y, DZY) : (plane == 1 ? float2(DY.x, DZY) : DY);
                    float2 tc = puv * invBpTile;
                    float2 tdx = pdx * invBpTile;
                    float2 tdy = pdy * invBpTile;
                    float3 c = ColorArray.SampleGrad(ColorArraySampler, float3(tc, slice), tdx, tdy).rgb;
                    pColG[p] = c.g;
                    pColB[p] = c.b;
                    [branch]
                    if (bDetail)
                    {
                        pNxy[p] = NormalArray.SampleGrad(NormalArraySampler, float3(tc, slice), tdx, tdy).rg * 2.0 - 1.0;
                        float2 sh = SmoothHeightArray.SampleGrad(SmoothHeightArraySampler, float3(tc, slice), tdx, tdy).rg;
                        pSm[p] = sh.r;
                        pHt[p] = sh.g;
                    }
                }
            }
            if (bDetail && pW[1] > 1e-3)
            {
                float h0 = pW[0] + (pHt[0] - 0.5) * 0.35;
                float h1 = pW[1] + (pHt[1] - 0.5) * 0.35;
                float hc = max(h0, h1) - 0.12;
                float w0 = max(h0 - hc, 0.0), w1 = max(h1 - hc, 0.0);
                float ws = w0 + w1;
                if (ws > 1e-4) { pW[0] = w0 / ws; pW[1] = w1 / ws; }
            }
            bpG = pColG[0] * pW[0] + pColG[1] * pW[1];
            bpB = pColB[0] * pW[0] + pColB[1] * pW[1];
            bpNxy = pNxy[0] * pW[0] + pNxy[1] * pW[1];
            bpSmooth = pSm[0] * pW[0] + pSm[1] * pW[1];
            bpHeight = pHt[0] * pW[0] + pHt[1] * pW[1];
        }

        float plG = 0.5, plB = 0.0, plSmooth = 0.0, plHeight = 0.5;
        float2 plNxy = 0.0;
        [branch]
        if (biplanarBlend < 1.0)
        {
            // Stochastic triangle-grid tiling (1 cell on ~60%, 2 on cell joins, 3 on the ~2.6% round a triangle's centre).
            float cG[3] = { 0.5, 0.5, 0.5 };
            float cB[3] = { 0.0, 0.0, 0.0 };
            float2 cN[3] = { float2(0, 0), float2(0, 0), float2(0, 0) };
            float cSm[3] = { 0.0, 0.0, 0.0 };
            float cHt[3] = { 0.5, 0.5, 0.5 };
            float cW[3] = { cellW[0], cellW[1], cellW[2] };

            [unroll]
            for (int c = 0; c < 3; ++c)
            {
                [branch]
                if (cW[c] > 1e-3)
                {
                    uint h = cellHash[c] ^ (topId[li] * 2654435761u);
                    float angle = ((h & 65535u) / 65535.0) * 6.283185307179586;
                    float2 ofs = float2(((h >> 16) & 255u) / 255.0, ((h >> 24) & 255u) / 255.0);
                    float sn, cs;
                    sincos(angle, sn, cs);
                    float2 loc = cellLocal[c] * invTile;
                    float2 tc = float2(cs * loc.x - sn * loc.y, sn * loc.x + cs * loc.y) + ofs;
                    float2 dxi = DX * invTile, dyi = DY * invTile;
                    float2 tdx = float2(cs * dxi.x - sn * dxi.y, sn * dxi.x + cs * dxi.y);
                    float2 tdy = float2(cs * dyi.x - sn * dyi.y, sn * dyi.x + cs * dyi.y);

                    float3 col = ColorArray.SampleGrad(ColorArraySampler, float3(tc, slice), tdx, tdy).rgb;
                    cG[c] = col.g;
                    cB[c] = col.b;
                    [branch]
                    if (bDetail)
                    {
                        float2 rn = NormalArray.SampleGrad(NormalArraySampler, float3(tc, slice), tdx, tdy).rg * 2.0 - 1.0;
                        // Rotate tangent normal back from the cell's rotated frame to the tile's frame.
                        cN[c] = float2(cs * rn.x + sn * rn.y, -sn * rn.x + cs * rn.y);
                        float2 sh = SmoothHeightArray.SampleGrad(SmoothHeightArraySampler, float3(tc, slice), tdx, tdy).rg;
                        cSm[c] = sh.r;
                        cHt[c] = sh.g;
                    }
                }
            }
            // Height-sharpened cell join blend so transitions stay crisp instead of blurring.
            if (bDetail && cW[1] > 1e-3)
            {
                float h0 = cW[0] + (cHt[0] - 0.5) * 0.30 * saturate(4.0 * cW[0]);
                float h1 = cW[1] + (cHt[1] - 0.5) * 0.30 * saturate(4.0 * cW[1]);
                float h2 = cW[2] > 1e-3 ? (cW[2] + (cHt[2] - 0.5) * 0.30 * saturate(4.0 * cW[2])) : -10.0;
                float hc = max(max(h0, h1), h2) - 0.14;
                float w0 = max(h0 - hc, 0.0) * step(1e-3, cW[0]);
                float w1 = max(h1 - hc, 0.0) * step(1e-3, cW[1]);
                float w2 = max(h2 - hc, 0.0) * step(1e-3, cW[2]);
                float ws = w0 + w1 + w2;
                if (ws > 1e-4) { cW[0] = w0 / ws; cW[1] = w1 / ws; cW[2] = w2 / ws; }
            }
            plG = cG[0] * cW[0] + cG[1] * cW[1] + cG[2] * cW[2];
            plB = cB[0] * cW[0] + cB[1] * cW[1] + cB[2] * cW[2];
            plNxy = cN[0] * cW[0] + cN[1] * cW[1] + cN[2] * cW[2];
            plSmooth = cSm[0] * cW[0] + cSm[1] * cW[1] + cSm[2] * cW[2];
            plHeight = cHt[0] * cW[0] + cHt[1] * cW[1] + cHt[2] * cW[2];
        }

        lLight[li] = lerp(plG, bpG, biplanarBlend);
        lStone[li] = max(lerp(plB, bpB, biplanarBlend) * Grain, layerRock[li]);
        lSmooth[li] = lerp(plSmooth, bpSmooth, biplanarBlend);
        lHeight[li] = lerp(plHeight, bpHeight, biplanarBlend);
        float2 accNxy = lerp(plNxy, bpNxy, biplanarBlend);
        lNorm[li] = float3(accNxy, sqrt(max(1e-6, 1.0 - min(dot(accNxy, accNxy), 0.9999))));
    }
}

// 5. Height-blended layer shares across the top-3 layers (exact GROUND_SHARES rule).
float3 lw = float3(topW[0], topW[1], topW[2]);
float3 lh = lw + (float3(lHeight[0], lHeight[1], lHeight[2]) - 0.5) * Detail * saturate(4.0 * lw)
          + float3(layerRock[0], layerRock[1], layerRock[2]) * Breakup;
float lcut = max(max(lh.x, lh.y), lh.z) - 0.115;
float3 ls = max(lh - lcut, 0.0) * step(1e-4, lw);
float lsum = ls.x + ls.y + ls.z;
float3 share = lsum > 1e-4 ? ls / lsum : lw;

float outLight = lLight[0] * share.x + lLight[1] * share.y + lLight[2] * share.z;
float outStone = lStone[0] * share.x + lStone[1] * share.y + lStone[2] * share.z;
float outSmooth = lSmooth[0] * share.x + lSmooth[1] * share.y + lSmooth[2] * share.z;
float2 outNxy = (lNorm[0].xy * share.x + lNorm[1].xy * share.y + lNorm[2].xy * share.z) * Detail;

// 6. Medium macro normal fade (64-128 m), 1 read gated by distance and strength.
float medFade = smoothstep(2000.0, 15000.0, D) * (1.0 - smoothstep(150000.0, 400000.0, D)) * MediumStrength;
[branch]
if (medFade > 1e-3)
{
    float invMed = 1.0 / max(MediumTileM, 1.0);
    float2 mxy = MediumNormalArray.SampleGrad(MediumNormalArraySampler,
        float3(UV * invMed, (float)layerMed[0]), DX * invMed, DY * invMed).rg * 2.0 - 1.0;
    outNxy = outNxy + mxy * medFade;
}
OutNormal = float3(outNxy, sqrt(max(1e-6, 1.0 - min(dot(outNxy, outNxy), 0.9999))));
return float4(outLight, outStone, outSmooth, snowW);
"""
