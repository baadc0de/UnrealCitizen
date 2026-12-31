"""Build the shared cloud material with UnrealEditor-Cmd and -AllowCommandletRendering."""
import unreal


EDIT = unreal.MaterialEditingLibrary
PATH = "/SCBridge/Materials"
NAME = "M_SC_Cloud"
material = unreal.load_asset(f"{PATH}/{NAME}")
if material is None:
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        NAME, PATH, unreal.Material, unreal.MaterialFactoryNew())
EDIT.delete_all_material_expressions(material)
material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
material.set_editor_property("material_domain", unreal.MaterialDomain.MD_VOLUME)
material.set_editor_property("used_with_volumetric_cloud", True)


def node(kind, x, y, **settings):
    expression = EDIT.create_material_expression(material, kind, x, y)
    for key, value in settings.items():
        expression.set_editor_property(key, value)
    return expression


def link(source, target, name, pin=""):
    if not EDIT.connect_material_expressions(source, pin, target, name):
        raise RuntimeError(f"Could not connect {name}")


def custom(y, code, output, **inputs):
    pins = []
    for name in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    expression = node(unreal.MaterialExpressionCustom, -540, y, code=code, output_type=output, inputs=pins)
    for name, source in inputs.items():
        source, pin = source if isinstance(source, tuple) else (source, "")
        link(source, expression, name, pin)
    return expression


def texture(y, name, path):
    return node(unreal.MaterialExpressionTextureObjectParameter, -900, y, parameter_name=name,
                texture=unreal.load_asset(path), sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)


def vector(y, name, default):
    return node(unreal.MaterialExpressionVectorParameter, -900, y, parameter_name=name,
                default_value=unreal.LinearColor(*default, 0))


coverage = texture(0, "Coverage", "/Engine/EngineResources/DefaultTexture")
noise = texture(130, "DetailNoise", "/Engine/EngineResources/DefaultVolumeTexture")
tile = node(unreal.MaterialExpressionScalarParameter, -900, 260, parameter_name="TileKm", default_value=96)
shadow = custom(-160, """
    #if SHADER_SHADOW_PS
    uint map = RenderVolumetricCloudParameters.TraceShadowmapMode;
    if (map > 0)
    {
        // Measure from the unsnapped ground point in the light's projection.
        float3 eyeKm = DFDemote(PrimaryView.WorldCameraOrigin) * 0.00001;
        float3 center = RenderVolumetricCloudParameters.CloudLayerCenterKm;
        float3 radial = eyeKm - center;
        float altitudeKm = length(radial) - RenderVolumetricCloudParameters.PlanetRadiusKm;
        float3 sampleKm = DFDemote(Parameters.AbsoluteWorldPosition) * 0.00001;
        float3 fromGround = sampleKm - eyeKm + normalize(radial) * altitudeKm;
        float3 light = RenderVolumetricCloudParameters.CloudShadowmapLightDir[map - 1].xyz;
        float alongLight = dot(fromGround, light);
        float across2 = dot(fromGround, fromGround) - alongLight * alongLight;
        float reach2 = ReachKm * ReachKm;
        float localWeight = reach2 > 0 ? 1 - smoothstep(0.36 * reach2, reach2, across2) : 0;
        if (localWeight >= 1) return float2(1, 0);

        // The fit is spaced in sqrt(local) to resolve the mean of deep and empty rays as they fade.
        float4 weights = saturate(1 - abs(4 * sqrt(localWeight) - float4(0, 1, 2, 3)));
        float opticalDepth = dot(weights, Fill);
        float layerKm = RenderVolumetricCloudParameters.TopRadiusKm - RenderVolumetricCloudParameters.BottomRadiusKm;
        float pathScale = abs(dot(normalize(sampleKm - center), light));
        // Keep the integrated fill, with a larger mean extinction for the clamped border ray.
        float height = MaterialExpressionCloudSampleNormAltitudeInLayer(Parameters);
        float fill = height >= 1 - TopFraction ? opticalDepth * pathScale / (1000 * layerKm * TopFraction) : 0;
        return float2(localWeight, fill);
    }
    #endif
    return float2(1, 0);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT2,
    ReachKm=node(unreal.MaterialExpressionScalarParameter, -900, 1170, parameter_name="ShadowReachKm"),
    Fill=(vector(1300, "ShadowFillOpticalDepth", (0, 0, 0)), "RGBA"),
    TopFraction=node(unreal.MaterialExpressionScalarParameter, -900, 1430, parameter_name="FarShadowTopFraction", default_value=0.25))
shape = custom(0, """
    if (Shadow.x <= 0) return float4(1, 0, 0, 0);
    float3 p = DFDemote(Parameters.AbsoluteWorldPosition) * 0.00001;
    float altitude = MaterialExpressionCloudSampleAltitude(Parameters) * 0.00001;
    float2 xy = float2(dot(p, East.xyz), dot(p, North.xyz)) - Wind.xy - Wind.z * Clock * float2(0.014, 0.005);
    float3 contour = float3(xy, altitude * 1.35) / 5.7 + float3(0.17, 0.53, 0.31);
    float2 offset = Noise.SampleLevel(NoiseSampler, contour, 0).gb - 0.48;
    // Coverage is RGB: cover, base and top in normalized layer height.
    uint width, height;
    Cover.GetDimensions(width, height);
    float2 dimensions = float2(width, height);
    float2 pixel = ((xy + 2.0 * offset) / Tile + 0.5) * dimensions - 0.5;
    float2 uv = (floor(pixel) + smoothstep(0, 1, frac(pixel)) + 0.5) / dimensions;
    float3 w = Cover.SampleLevel(CoverSampler, uv, 0).rgb;
    float aboveBase = MaterialExpressionCloudSampleNormAltitudeInLayer(Parameters) - w.g;
    float h = saturate(aboveBase / max(0.04, w.b - w.g));
    float profile = smoothstep(0, 0.04, aboveBase) * lerp(0.64, 1, smoothstep(0, 0.32, h))
                  * (1 - smoothstep(0.34, 1, h));
    float density = w.r * smoothstep(0.08, 0.22, w.r) * profile;
    if (Shadow.y > 0) density = max(density, 0.0001);
    return float4(density, h, xy);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT4, Cover=coverage, Noise=noise, Tile=tile,
    East=vector(390, "East", (1, 0, 0)), North=vector(520, "North", (0, 1, 0)),
    Wind=vector(650, "WindKm", (0, 0, 0)), Clock=node(unreal.MaterialExpressionTime, -900, 780), Shadow=shadow)
advanced = node(unreal.MaterialExpressionVolumetricAdvancedMaterialOutput, -160, 0,
                const_phase_g=-0.55, const_phase_g2=0.2, const_phase_blend=0.16,
                gray_scale_material=True, ground_contribution=True, multi_scattering_approximation_octave_count=2,
                const_multi_scattering_contribution=0.8)
link(shape, advanced, "ConservativeDensity")
occlusion = node(unreal.MaterialExpressionConstant, -540, 130, r=0.67)
link(occlusion, advanced, "MultiScatteringOcclusion")

extinction = custom(240, """
    if (Shape.x <= 0 || Shadow.x <= 0) return Shadow.y;
    float altitude = MaterialExpressionCloudSampleAltitude(Parameters) * 0.00001;
    float3 p = float3(Shape.zw, altitude);
    float broad = Noise.SampleLevel(NoiseSampler, p / 18.8, 0).r;
    float body = saturate((broad + Shape.x - 1) / max(Shape.x, 0.01));
    if (body <= 0.1) return Shadow.y;
    float upper = smoothstep(0.06, 0.72, Shape.y);
    float medium = Noise.SampleLevel(NoiseSampler, p / 5.2 + float3(0.39, 0.13, 0.53), 0).g;
    float fine = Noise.SampleLevel(NoiseSampler, p.zxy / 1.32 + float3(0.23, 0.71, 0.39), 0).g;
    float erosion = 0.28 * (1 - medium) + lerp(0.16, 0.43, upper) * (1 - fine);
    float density = saturate((body - erosion) / (1 - erosion)) * smoothstep(0.10, 0.32, body);
    [branch] if (density > 0 && density < 0.78 && MaterialExpressionVolumeSampleShadowSampleDistance(Parameters) <= 0)
    {
        float3 delta = (GetTranslatedWorldPosition(Parameters) - ResolvedView.TranslatedWorldCameraOrigin) * 0.00001;
        float d2 = dot(delta, delta);
        [branch] if (d2 < 72)
        {
            float3 angle = p * 3.8 + float3(0.4, 2.0, 3.1);
            float3 warp = 0.035 * sin(angle.yzx + angle.zxy);
            float cell = Noise.SampleLevel(NoiseSampler, (p.yzx + warp) / 0.44, 0).g;
            float wear = (1 - cell) * lerp(0.17, 0.55, upper) * (1 - smoothstep(9, 72, d2));
            [branch] if (d2 < 9)
            {
                float fray = Noise.SampleLevel(NoiseSampler, (p.zxy - warp * 0.7) / 0.14, 0).g;
                wear += (1 - fray) * lerp(0.10, 0.33, upper) * (1 - smoothstep(0.36, 9, d2));
            }
            density = saturate(density - wear * (1 - smoothstep(0.17, 0.78, density)));
        }
    }
    return 0.022 * density * Shadow.x + Shadow.y;
""", unreal.CustomMaterialOutputType.CMOT_FLOAT1, Shape=shape, Noise=noise, Shadow=shadow)
albedo = node(unreal.MaterialExpressionConstant, -540, 460, r=0.985)
fill = node(unreal.MaterialExpressionScalarParameter, -900, 910, parameter_name="DiffuseBounce", default_value=350)
sky = node(unreal.MaterialExpressionScalarParameter, -900, 1040, parameter_name="SkyBounce", default_value=1)
ambient = custom(600, "return Sky * lerp(0.42, 0.72, Shape.y);",
                 unreal.CustomMaterialOutputType.CMOT_FLOAT1, Shape=shape, Sky=sky)
bounce = custom(750, """
    // Approximate neutral diffuse light scattered through the cloud interior.
    float light = Fill * lerp(0.28, 1.0, smoothstep(0.12, 0.8, Shape.y));
    return float3(1, 0.98, 0.94) * Extinction * light;
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, Shape=shape, Extinction=extinction, Fill=fill)
cloud = node(unreal.MaterialExpressionSubstrateVolumetricFogCloudBSDF, -160, 240)
link(extinction, cloud, "Extinction")
link(albedo, cloud, "Albedo")
link(ambient, cloud, "AmbientOcclusion")
link(bounce, cloud, "EmissiveColor")
assert EDIT.connect_material_property(cloud, "", unreal.MaterialProperty.MP_FRONT_MATERIAL)
EDIT.recompile_material(material)
assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
unreal.log("SC_CLOUD_MATERIAL_OK")
