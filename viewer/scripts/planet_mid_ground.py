"""Body-fixed, filtered mid-distance shading for the planet ground permutation."""

MID_GROUND = """
OutGradient = 0.0;
OutRoughness = 0.0;
[branch]
if (Distance < 1800.0 || Distance >= 210000.0) return 1.0;

float fade = smoothstep(1800.0, 9000.0, Distance) * (1.0 - smoothstep(65000.0, 210000.0, Distance));
float slope = 1.0 - saturate(dot(Up, Normal));
float frost = 1.0 - smoothstep(75.0 / 255.0, 120.0 / 255.0, Climate.y);
float snow = frost * (1.0 - smoothstep(.07, .32, slope)) * (1.0 - Weights.z * .8);
float4 ground = Weights * (1.0 - snow);
float rock = ground.z * smoothstep(.015, .24, slope);

// Reduce before demoting or a million-metre body loses centimetres. The sampler
// wraps all three axes and takes derivatives of the continuous translated position.
float3 coarseUV = WSFracDemote(WSMultiply(LWCPosition, 1.0 / 22300.0));
float4 coarse = Relief.SampleGrad(ReliefSampler, coarseUV, DX / 22300.0, DY / 22300.0) * 2.0 - 1.0;
float3 fineUV = WSFracDemote(WSMultiply(LWCPosition, 1.0 / 4100.0));
fineUV = fineUV.yzx + .018 * coarse.gba;
float4 fine = Relief.SampleGrad(ReliefSampler, fineUV, DX.yzx / 4100.0, DY.yzx / 4100.0) * 2.0 - 1.0;

// Radial beds cross the joints. Wind ripples use a distinct wavelength and
// direction, with the volume breaking their crests into patches.
float bedPhase = 6.2831853 * (Height / 13.0 + .58 * coarse.a + .12 * fine.a);
float windPhase = 6.2831853 * (fineUV.z * 11.0 + .60 * coarse.a + .24 * fine.a);
float bed, bedSlope, wind, windSlope;
sincos(bedPhase, bed, bedSlope);
sincos(windPhase, wind, windSlope);
float bedFilter = 1.0 - smoothstep(.15, .55, max(abs(HeightDX), abs(HeightDY)) / 13.0);
float windFilter = 1.0 - smoothstep(.16, .48, max(abs(DX.x), abs(DY.x)) * (11.0 / 4100.0));
float windWeight = (ground.w + .65 * snow) * windFilter;
float bedWeight = rock * bedFilter;

float cracks = dot(ground, float4(.19, .45, .70, .035)) + .07 * snow;
float grain = dot(ground, float4(.40, .61, .75, .035)) + .12 * snow;
float contrast = coarse.a * cracks + fine.a * grain + bed * bedWeight * .23 + wind * windWeight * .064;
float3 detail = coarse.rgb * cracks * .50 + fine.rgb.zxy * grain * .83;
// Across-slope normals expose streaks in loose material while the stone keeps
// its cross-joints. Add the bedding and ripple slopes along their phase axes.
float3 uphill = Up - Normal * dot(Up, Normal);
detail -= (ground.x * .50 + ground.y * .83) * uphill * dot(detail, uphill) / (.04 + dot(uphill, uphill));
detail += Up * (bedSlope * bedWeight * .30) + float3(windSlope * windWeight * .19, 0, 0);
OutGradient = fade * detail;
OutRoughness = fade * .10 * contrast;
return 1.0 + .57 * fade * contrast;
"""
