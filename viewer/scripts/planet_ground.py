"""Inputs and shader expressions shared by the planet ground material and its tests."""

import json
import math
from pathlib import Path
import re


HERE = Path(__file__).resolve().parent
HEADER = HERE.parents[1] / "plugins/SCBridge/Source/SCBridge/Public/SCTerrainTile.h"
PERIOD_M = int(re.search(r"\bPeriodMm\s*=\s*(\d+);", HEADER.read_text(encoding="utf-8"))[1]) / 1000
SINE_PERIODS = tuple(round(PERIOD_M * frequency / math.tau) for frequency in (0.31, 0.27))
PALETTE = json.loads((HERE / "planet_palette.json").read_text(encoding="utf-8"))

WRAP = "return P - floor(P / Period) * Period;"

PATCH_JOIN = "return Straight + Blend * (Turned - Straight);"

FACE = """float3 p = normalize(Position);
float3 a = abs(p);
uint axis = a.x >= a.y && a.x >= a.z ? 0 : (a.y >= a.z ? 1 : 2);
float s = p[axis] < 0 ? -1 : 1;
float2 ratios = float2(p[(axis + 1) % 3], s * p[(axis + 2) % 3]) / a[axis];
return float3(saturate(atan(ratios) * (2.0 / 3.141592653589793) + 0.5), 2 * axis + (s < 0));"""

NEAR_COLOUR = """float3 base = Soil * Weights.r + Scree * Weights.g + Rock * Weights.b + Sand * Weights.a;
base += (lerp(DryCover, WetCover, Climate.x) - Soil) * Cover.x + (Litter - Soil) * Cover.y;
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
