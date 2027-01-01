"""WP-U2: (re)create the SCBridge Substrate master materials and their blend/two-sided variants.

Run headless inside the Python commandlet with r.Substrate enabled (project default):
  UnrealEditor-Cmd SCViewer.uproject -run=pythonscript -script=<abs>/create_materials.py \
      -unattended -nop4 -nosplash -AllowCommandletRendering -ddc=SCViewerDDC
Names after the script's path select masters and their variants, or MF_SC_WeatherSurface to update that function in place.
(UE 5.9 refuses to compile materials under -nullrhi.) Everything lives under /SCBridge/Materials (plugins/SCBridge/Content/Materials). Parameter names are
SC-semantic and model-neutral; FSCMaterialBuilder (C++) sets them. No asset values are baked in here:
every default is a neutral identity (white, flat normal, 0/1) and the builder supplies sidecar data.
The graphs do carry shading rules of the game's own shaders (gloss -> roughness, layer blend order, macro
surface, HAL luminance range, HardSurface static wear, dirt); those are shader logic, the same for every asset, cited
where they appear. Game functions with branches or many terms are Custom (HLSL) nodes transcribed from the
shader text, so they can be read against it.
"""
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import zlib

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from planet_ground import FACE, FACE_FRAME, FACE_GRADIENTS, GROUND_SAMPLE, NEAR_COLOUR, PALETTE, ROCK_AXES, WRAP
from planet_mid_ground import MID_GROUND
from planet_sea import SEA_CONSTANTS, SEA_FOAM_INCLUDE, SEA_INCLUDE, SEA_SHORE_INCLUDE, SEA_SHORE_LOOK_INCLUDE, SEA_SURFACE, SEA_WPO
from sea_foam import foam_png, shore_lace_png
from canopy_water import beads_png, runs_png

ROOT = "/SCBridge/Materials"
TEX = ROOT + "/Textures"
mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
MP = unreal.MaterialProperty
ST = unreal.MaterialSamplerType
ONLY = frozenset(sys.argv[1:])  # the masters to make; empty: everything
LAYERS = 4  # M_SC_Layered: LayerBlend_V2 base layers 1..4 selected by blend-mask R/G/B over layer 4.


def png_bytes(rgba):
    raw = b"".join(b"\x00" + bytes(rgba) * 4 for _ in range(4))
    chunk = lambda tag, data: struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4, 4, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def default_texture(name, rgba, srgb, compression):
    path = TEX + "/" + name
    if ONLY and eal.does_asset_exist(path):
        return unreal.load_asset(path)
    folder = tempfile.mkdtemp(prefix="sc_u2_")
    file = os.path.join(folder, name + ".png")
    with open(file, "wb") as f:
        f.write(png_bytes(rgba))
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", file)
    task.set_editor_property("destination_path", TEX)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", False)
    tools.import_asset_tasks([task])
    texture = unreal.load_asset(path)
    texture.set_editor_property("srgb", srgb)
    texture.set_editor_property("compression_settings", compression)
    texture.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    eal.save_loaded_asset(texture)
    return texture


def grey_texture(name):
    """Half of white, linear. Made without a file: an import writes the file's whole path into the asset."""
    path = TEX + "/" + name
    if ONLY and eal.does_asset_exist(path):
        return unreal.load_asset(path)
    texture = tools.create_asset(name, TEX, unreal.Texture2D, unreal.Texture2DFactoryNew())  # white
    texture.set_editor_property("srgb", False)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
    texture.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    texture.set_editor_property("adjust_brightness", 0.5)
    eal.save_loaded_asset(texture)
    return texture


class Graph:
    """Small helper over MaterialEditingLibrary that fails loudly on any unconnected pin."""

    def __init__(self, name, blend, lighting=None, two_sided=False, nanite=False):
        self.m = tools.create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew())
        self.m.set_editor_property("blend_mode", blend)
        self.m.set_editor_property("two_sided", two_sided)
        if lighting is not None:
            self.m.set_editor_property("translucency_lighting_mode", lighting)
        if nanite:
            self.m.set_editor_property("used_with_nanite", True)
        # Skinned parts (WP-U3 rigs, WP-P2 player body and weapons) use the same masters. A standalone (-game)
        # session cannot add a usage flag at runtime: the proxy would fall back to the engine's default
        # (WorldGrid) material, so the flag is part of the asset.
        self.m.set_editor_property("used_with_skeletal_mesh", True)
        # Environments draw repeated rigid parts as instanced static meshes (FSCInstancing, LOOK-6); same reason.
        self.m.set_editor_property("used_with_instanced_static_meshes", True)
        # Lightmapped (statically lit) meshes need the static-lighting usage; same reason.
        self.m.set_editor_property("used_with_static_lighting", True)
        # Explicit clip: mask graphs output (alpha - AlphaTest + 0.5), i.e. a texel survives when alpha >= the
        # instance's authored AlphaTest. UE's default clip (0.3333, Material.cpp) would shift every threshold.
        self.m.set_editor_property("opacity_mask_clip_value", 0.5)
        self.x, self.y = -2400, -1600

    def node(self, cls, **props):
        self.y += 140
        if self.y > 2400:
            self.x, self.y = self.x + 320, -1600
        e = mel.create_material_expression(self.m, cls, self.x, self.y)
        for k, v in props.items():
            e.set_editor_property(k, v)
        return e

    def link(self, a, out, b, inp):
        # UE 5.8 names the only input of single-input expressions (e.g. Transform) "", 5.9 names it "Input".
        if not mel.connect_material_expressions(a, out, b, inp) and not (
                inp == "Input" and mel.connect_material_expressions(a, out, b, "")):
            raise RuntimeError(f"{self.m.get_name()}: cannot link {a.get_name()}.{out!r} -> {b.get_name()}.{inp!r}")

    def out(self, a, out, prop):
        if not mel.connect_material_property(a, out, prop):
            raise RuntimeError(f"{self.m.get_name()}: cannot connect {a.get_name()}.{out!r} -> {prop}")

    def scalar(self, name, value, group="SC"):
        return (self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=value, group=group), "")

    def vector(self, name, value, group="SC"):
        return (self.node(unreal.MaterialExpressionVectorParameter, parameter_name=name,
                          default_value=unreal.LinearColor(*value), group=group), "RGB")

    def collection(self, name, vector=False, of=None):
        """A parameter of the viewer's dirt collection (MPC_SCDirt), set at run time by FSCDirt, or of the collection `of`."""
        e = (self.node(unreal.MaterialExpressionCollectionParameter, collection=of or Graph.dirt_collection, parameter_name=name), "")
        return self.op(unreal.MaterialExpressionComponentMask, e, names=("",), r=True, g=True, b=True, a=False) if vector else e

    def primitive_scalar(self, name, index, value, group="SC"):
        """A scalar read from the component's custom primitive data slot `index`."""
        return (self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=value, group=group,
                          use_custom_primitive_data=True, primitive_data_index=index), "")

    def dirt(self, albedo, f0, smooth, blend_map, vertex_wear, vertex_ao, object_space=True, detail=None):
        """layerLib.cfi CalcDirtBlendAlpha + LayerAttribs_ApplyDirt with the viewer's dirt: albedo -> DirtColor,
        F0 -> DIRT_SPECULAR, smoothness -> DIRT_GLOSS by the dirt alpha. Returns (albedo, f0, smooth, alpha)."""
        # vertexLib.cfi: objectDirt = SH2_SampleValue_Clamped(normalize(objectNormal x MeshInvSquareNormalizedBounds),
        # dirtAmountSH); the viewer's coefficients: w = DirtAmount, xyz = DirtSH (FSCDirt::DirectionCoefficients).
        # The deferred-decal domain has no world -> local transform or object bounds: decals use the world normal (the
        # viewer's ships stand level) and unit bounds.
        normal_ws = (self.node(unreal.MaterialExpressionVertexNormalWS), "")
        if object_space:
            normal = self.op(unreal.MaterialExpressionTransform, normal_ws, names=("Input",),
                             transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                             transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
            extents = (self.node(unreal.MaterialExpressionObjectLocalBounds), "Half Extents")
        else:
            normal, extents = normal_ws, self.const3((1, 1, 1))
        object_dirt = self.custom(DIRT_SH, unreal.CustomMaterialOutputType.CMOT_FLOAT1, Normal=normal, HalfExtents=extents,
                                  Amount=self.collection("DirtAmount"), SH=self.collection("DirtSH", vector=True))
        amount = self.mul(object_dirt, self.primitive_scalar("DirtExterior", DIRT_EXTERIOR_INDEX, 0.0, "Dirt"))
        colour = self.collection("DirtColor", vector=True)
        alpha = self.custom(DIRT_ALPHA, unreal.CustomMaterialOutputType.CMOT_FLOAT1, Amount=amount, VertexWear=vertex_wear,
                            BlendMap=blend_map, VertexAO=vertex_ao, DirtColor=colour,
                            Detail=detail if detail is not None else self.const(0.5))  # 0.5 = no details (identity)
        return (self.lerp(albedo, colour, alpha), self.lerp(f0, self.const3(DIRT_SPECULAR), alpha),
                self.lerp(smooth, self.const(DIRT_GLOSS), alpha), alpha)

    def vertex_illum(self):
        """Illum.cfx %VERTCOLORS (WP-U2c): (albedo factor, glow factor, blending-opacity factor) by VertexColorMode
        (0 none, 1 rgb, 2 blue/green under %USE_DAMAGE_MAP, 3 alpha) and UseVertexAlpha (set by FSCMaterialBuilder)."""
        v = self.node(unreal.MaterialExpressionVertexColor)
        mode = self.scalar("VertexColorMode", 0.0, "Vertex")
        pins = dict(R=(v, "R"), G=(v, "G"), B=(v, "B"), A=(v, "A"), Mode=mode)
        albedo = self.custom(VERTEX_ALBEDO, unreal.CustomMaterialOutputType.CMOT_FLOAT3, **pins)
        glow = self.custom(VERTEX_GLOW, unreal.CustomMaterialOutputType.CMOT_FLOAT3, **pins)
        opacity = self.lerp(self.const(1.0), (v, "A"), self.scalar("UseVertexAlpha", 0.0, "Vertex"))
        return albedo, glow, opacity

    def foliage(self):
        """Usages of what the generated ground carries; a game session cannot add them (see __init__)."""
        self.m.set_editor_property("used_with_voxels", True)  # Nanite draws distant plants as voxels

    def channels(self, index):
        """Two of a plant's vertex channels (WP-W6 S4): UV2 = flexibility, phase; UV3 = flutter, ambient occlusion."""
        e = (self.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=index), "")
        return (self.op(unreal.MaterialExpressionComponentMask, e, names=("",), r=True, g=False, b=False, a=False),
                self.op(unreal.MaterialExpressionComponentMask, e, names=("",), r=False, g=True, b=False, a=False))

    def instance(self, index, default):
        """One of the four floats of an instance (WP-W6 S4): 0 health, 1 season, 2 and 3 the wind's phase. A mesh that is
        drawn without them takes `default`, a value or a pin."""
        pin = default if isinstance(default, tuple) else None
        e = self.node(unreal.MaterialExpressionPerInstanceCustomData, data_index=index,
                      const_default_value=0.0 if pin else default)
        if pin:
            self.link_any(*pin, e, ("DefaultValue", "Default Value", ""))
        return (e, "")

    def transform(self, vector, source, target):
        return self.op(unreal.MaterialExpressionTransform, vector, names=("Input",),
                       transform_source_type=getattr(unreal.MaterialVectorCoordTransformSource, "TRANSFORMSOURCE_" + source),
                       transform_type=getattr(unreal.MaterialVectorCoordTransform, "TRANSFORM_" + target))

    def wind(self, patch=False, hinge=None):
        """The one wind function of plants (WIND), as world position offset. It works in the instance's own axes, whose Z is
        the plant's up, so it needs no up of the world and no place in it. A component switches it off with distance
        (WorldPositionOffsetDisableDistance)."""
        self.m.set_editor_property("max_world_position_offset_displacement", WIND_REACH)
        position = (self.node(unreal.MaterialExpressionLocalPosition, local_origin=unreal.LocalPositionOrigin.INSTANCE,
                              included_offsets=unreal.PositionIncludedOffsets.EXCLUDE_OFFSETS), "")
        air = self.collection("Wind", of=Graph.wind_collection)
        flexibility, phase = self.channels(2)
        flutter, _ = self.channels(3)
        if patch:
            if hinge:
                position = self.sub(position, hinge)
            flexibility = self.custom("return saturate((Position.z - Base) * InvHeight);",
                                      unreal.CustomMaterialOutputType.CMOT_FLOAT1, Position=position,
                                      Base=self.scalar("PatchBaseCm", 0., "Wind"),
                                      InvHeight=self.scalar("PatchInvHeightCm", 0., "Wind"))
            phase = flutter = self.const(0.)
        offset = self.custom(
            WIND, unreal.CustomMaterialOutputType.CMOT_FLOAT3, Position=position,
            Direction=self.transform(self.op(unreal.MaterialExpressionComponentMask, air, names=("",), r=True, g=True, b=True, a=False),
                                     "WORLD", "INSTANCE"),
            Speed=self.op(unreal.MaterialExpressionComponentMask, air, names=("",), r=False, g=False, b=False, a=True),
            Flexibility=flexibility, Phase=phase, Flutter=flutter, PhaseX=self.instance(2, 0.0), PhaseY=self.instance(3, 0.0),
            Time=(self.node(unreal.MaterialExpressionTime), ""),
            **{name: self.scalar("Wind_" + name, value, "Wind") for name, value in WIND_PARAMETERS.items()})
        world = self.transform(offset, "INSTANCE", "WORLD")
        if patch:
            return world
        self.out(*world, MP.MP_WORLD_POSITION_OFFSET)

    def detail(self, name, uv, bump, diffuse, gloss, group):
        """The game's detail map: R colour, G and A normal, B gloss, each about its middle. Returns the detail normal and
        the factors on colour and smoothness; a scale of 0 leaves the surface as it is."""
        e = self.texture(name, self.white_linear, ST.SAMPLERTYPE_MASKS, uv, group)
        packed = self.custom("float4 d = float4(G, A, R, B) * 2 - 1; return d * float4(Bump, Bump, Colour, Gloss);",
                             unreal.CustomMaterialOutputType.CMOT_FLOAT4, R=(e, "R"), G=(e, "G"), B=(e, "B"), A=(e, "A"),
                             Bump=bump, Colour=diffuse, Gloss=gloss)
        part = lambda **c: self.op(unreal.MaterialExpressionComponentMask, packed, names=("",), **{k: k in c for k in "rgba"})
        return (self.reconstruct_z(part(r=1, g=1)), self.add(self.const(1.0), part(b=1)), self.add(self.const(1.0), part(a=1)))

    def texture(self, name, default, sampler, uv, group="SC"):
        e = self.node(unreal.MaterialExpressionTextureSampleParameter2D, parameter_name=name, texture=default,
                      sampler_type=sampler, group=group,
                      sampler_source=unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS)
        self.link(*uv, e, "UVs")
        return e

    def op(self, cls, *inputs, names=("A", "B"), **props):
        e = self.node(cls, **props)
        for (src, out), inp in zip(inputs, names):
            self.link(src, out, e, inp)
        return (e, "")

    def mul(self, a, b): return self.op(unreal.MaterialExpressionMultiply, a, b)
    def add(self, a, b): return self.op(unreal.MaterialExpressionAdd, a, b)
    def sub(self, a, b): return self.op(unreal.MaterialExpressionSubtract, a, b)
    def lerp(self, a, b, t): return self.op(unreal.MaterialExpressionLinearInterpolate, a, b, t, names=("A", "B", "Alpha"))
    def one_minus(self, a): return self.op(unreal.MaterialExpressionOneMinus, a, names=("",))
    def saturate(self, a): return self.op(unreal.MaterialExpressionSaturate, a, names=("",))
    def sqrt(self, a): return self.op(unreal.MaterialExpressionSquareRoot, a, names=("",))
    def normalize(self, a): return self.op(unreal.MaterialExpressionNormalize, a, names=("VectorInput",))
    def const(self, v): return (self.node(unreal.MaterialExpressionConstant, r=v), "")
    def const3(self, v): return (self.node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(*v, 1.0)), "")

    def custom(self, code, output, outputs=(), **inputs):
        """Custom HLSL node; `inputs` are name=(expression, output) pins, usable by name in `code`."""
        e = self.node(unreal.MaterialExpressionCustom, code=code, output_type=output)
        pins = []
        for name in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", name)
            pins.append(pin)
        e.set_editor_property("inputs", pins)
        if outputs:
            out_pins = []
            for name, kind in outputs:
                op = unreal.CustomOutput()
                op.set_editor_property("output_name", name)
                op.set_editor_property("output_type", kind)
                out_pins.append(op)
            e.set_editor_property("additional_outputs", out_pins)
        for name, source in inputs.items():
            self.link(*source, e, name)
        return (e, "")

    def uv(self, tiling):
        coords = (self.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
        self.last_uv = self.mul(coords, tiling)
        return self.last_uv

    def map_smoothness(self, name, uv, group="SC"):
        """The DDNA smoothness (gloss) map as the game stores it: the _ddna alpha mips (BC4 / R8), red channel,
        filtered in smoothness space as the game samples it (WP-T1)."""
        return (self.texture(name, self.white_linear, ST.SAMPLERTYPE_MASKS, uv, group), "R")

    def smoothness(self, prefix, uv):
        """Game smoothness (gloss): lerp(<p>Smoothness, map x <p>GlossMult, <p>UseSmoothnessMap)."""
        from_map = self.mul(self.map_smoothness(prefix + "SmoothnessMap", uv), self.scalar(prefix + "GlossMult", 1.0))
        return self.lerp(self.scalar(prefix + "Smoothness", 0.0), from_map, self.scalar(prefix + "UseSmoothnessMap", 0.0))

    def gloss_to_roughness(self, smooth):
        """UE roughness from game smoothness. Game ShadeLib: GlossToRoughness(g) = (1 - min(g, 251/255))^2 is the
        GGX alpha (NDF_GGX); UE's GGX alpha is Roughness^2, so Roughness = 1 - min(g, 251/255)."""
        return self.saturate(self.one_minus(self.op(unreal.MaterialExpressionMin, smooth, self.const(251.0 / 255.0))))

    def roughness(self, prefix, uv):
        return self.gloss_to_roughness(self.smoothness(prefix, uv))

    def conserve(self, albedo, f0):
        """Game diffuse / specular energy split, on the final surface attributes (TiledShading.cfx deferred
        resolve after DecodeGBuffer, Illum.cfx forward): Albedo *= saturate(1 - GetLuminance(Reflectance)),
        GetLuminance = Rec. 709. This is the spec workflow's only "metalness": albedo and F0 are authored
        separately. UE's own view-dependent form of the same attenuation (r.Shading.EnergyPreservation) is off
        in DefaultEngine.ini so the split is not applied twice."""
        lum = self.op(unreal.MaterialExpressionDotProduct, f0, self.const3((0.2126, 0.7152, 0.0722)))
        return self.mul(albedo, self.saturate(self.one_minus(lum)))

    def reconstruct_z(self, n):
        """Game NormalsCommon ReconstructNormalZ: keep XY, z = sqrt(max(1e-6, 1 - x^2 - y^2))."""
        xy = self.op(unreal.MaterialExpressionComponentMask, n, names=("",), r=True, g=True, b=False)
        zz = self.op(unreal.MaterialExpressionMax, self.one_minus(self.op(unreal.MaterialExpressionDotProduct, xy, xy)), self.const(1.0e-6))
        return self.op(unreal.MaterialExpressionAppendVector, xy, self.sqrt(zz))

    def detail_normal(self, base, detail):
        """Game NormalsCommon AddDetailNormals (reoriented normal mapping): `detail` rotated onto `base`."""
        t = self.add(base, self.const3((0, 0, 1)))
        u = self.mul(detail, self.const3((-1, -1, 1)))
        tz = self.op(unreal.MaterialExpressionComponentMask, t, names=("",), r=False, g=False, b=True)
        dot = self.op(unreal.MaterialExpressionDotProduct, t, u)
        return self.normalize(self.sub(self.mul(t, dot), self.mul(u, tz)))

    def link_any(self, a, out, b, names):
        for name in names:
            if mel.connect_material_expressions(a, out, b, name):
                return
        raise RuntimeError(f"{self.m.get_name()}: cannot link {a.get_name()} -> {b.get_name()}.{names}")

    def glow(self, colour, alpha, ramp=False):
        """Emission = colour x Emissive x EmissiveStrength (builder: cd/m2 from the game's glow rule, FSCStarEngine; 0 when the material does not emit),
        optionally from the emittance map, gated by texture alpha above AlphaGlowCutoff: a step, or with `ramp` the
        HardSurface.cfx form saturate((alpha - cutoff) / (1 - cutoff))."""
        source = self.lerp(colour, (self.texture("EmissiveMap", self.white, ST.SAMPLERTYPE_COLOR, self.last_uv), "RGB"),
                           self.scalar("UseEmissiveMap", 0.0))
        cutoff = self.scalar("AlphaGlowCutoff", 0.0)
        slope = self.op(unreal.MaterialExpressionDivide, self.const(1.0), self.op(
            unreal.MaterialExpressionMax, self.one_minus(cutoff), self.const(1.0e-4))) if ramp else self.const(1.0e4)
        gate = self.saturate(self.mul(self.sub(alpha, cutoff), slope))
        return self.mul(self.mul(self.mul(source, self.vector("EmissiveColor", (0, 0, 0))), self.scalar("EmissiveStrength", 0.0)), gate)

    def slab(self, albedo=None, f0=None, f90=None, roughness=None, normal=None, emissive=None, mfp=None, front=True):
        e = self.node(unreal.MaterialExpressionSubstrateSlabBSDF)
        for value, pin in ((albedo, "Diffuse Albedo"), (f0, "F0"), (f90, "F90"), (roughness, "Roughness"),
                           (normal, "Normal"), (emissive, "Emissive Color"), (mfp, "SSS MFP")):
            if value is not None:
                self.link(*value, e, pin)
        if front:
            self.out(e, "", MP.MP_FRONT_MATERIAL)
        return e

    def weather(self, albedo, roughness, normal, exterior_gated=True, snow_mask=False):
        """Shared wetness and snow on surfaces exposed to the sky."""
        call = self.node(unreal.MaterialExpressionMaterialFunctionCall)
        call.set_material_function(Graph.weather_function)
        self.link(*albedo, call, "Albedo")
        self.link(*roughness, call, "Roughness")
        self.link(*normal, call, "Normal")
        ext = self.primitive_scalar("DirtExterior", DIRT_EXTERIOR_INDEX, 0.0, "Dirt") if exterior_gated else self.const(1.0)
        ship = self.primitive_scalar("WeatherShip", WEATHER_SHIP_INDEX, 0.0, "Weather") if exterior_gated else self.const(0.0)
        self.link(*ext, call, "Exterior")
        self.link(*ship, call, "Ship")
        result = ((call, "Albedo"), (call, "Roughness"), (call, "Normal"))
        return (*result, (call, "Snow")) if snow_mask else result

    def weight(self, slab, coverage):
        """Substrate coverage (MP_Opacity is only live for AlphaComposite under Substrate)."""
        w = self.node(unreal.MaterialExpressionSubstrateWeight)
        self.link(slab, "", w, "A")
        self.link(*coverage, w, "Weight")
        self.out(w, "", MP.MP_FRONT_MATERIAL)

    def save(self):
        mel.layout_material_expressions(self.m)
        errors = mel.recompile_material(self.m)
        if errors:
            raise RuntimeError(f"{self.m.get_path_name()} failed to compile:\n" + "\n".join(errors))
        eal.save_loaded_asset(self.m)
        stats = mel.get_statistics(self.m)
        unreal.log(f"SC_MATERIAL {self.m.get_path_name()} expressions={mel.get_num_material_expressions(self.m)} "
                   f"vs={stats.num_vertex_shader_instructions} ps={stats.num_pixel_shader_instructions} "
                   f"samplers={stats.num_samplers}")
        return self.m


def illum_second_layer(g, uv, diffuse, base, f0, normal, smooth):
    """Illum GetLayerBlendingFactor and GetMaterialAttribs, with the clean blend parameters."""
    vertex = g.node(unreal.MaterialExpressionVertexColor)
    mode = g.scalar("VertexColorMode", 0.0, "Vertex")
    alpha = g.custom("return Mode < 0.5 ? 1 : (Mode > 2.5 ? 0 : Alpha);",
                     unreal.CustomMaterialOutputType.CMOT_FLOAT1, Alpha=(vertex, "A"), Mode=mode)
    mask_uv = g.mul(uv, g.scalar("BlendMaskTiling", 1.0, "Second Layer"))
    mask = (g.texture("BlendMaskMap", g.white_linear, ST.SAMPLERTYPE_MASKS, mask_uv, "Second Layer"), "R")
    weight = g.custom("return HasMask ? saturate(pow(max(0, Vertex * Mask * (1 + Factor)), Falloff)) : Vertex;",
                      unreal.CustomMaterialOutputType.CMOT_FLOAT1, Vertex=alpha, Mask=mask,
                      HasMask=g.scalar("UseBlendMask", 0.0, "Second Layer"),
                      Factor=g.scalar("BlendFactor", 0.0, "Second Layer"),
                      Falloff=g.scalar("BlendFalloff", 1.0, "Second Layer"))
    uv2 = g.mul(uv, g.scalar("BlendTiling", 1.0, "Second Layer"))
    diffuse2 = g.texture("BlendDiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, uv2, "Second Layer")
    base2 = g.mul((diffuse2, "RGB"), g.vector("BlendDiffuseColor", (1, 1, 1), "Second Layer"))
    spec2 = (g.texture("BlendSpecularMap", g.white, ST.SAMPLERTYPE_COLOR, uv2, "Second Layer"), "RGB")
    f02 = g.mul(spec2, g.vector("BlendSpecularColor", (1, 1, 1), "Second Layer"))
    normal2 = (g.texture("BlendNormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv2, "Second Layer"), "RGB")
    return (g.lerp(base, base2, weight), g.lerp(f0, f02, weight), g.reconstruct_z(g.lerp(normal, normal2, weight)),
            g.lerp(smooth, g.smoothness("Blend", uv2), weight), g.lerp((diffuse, "A"), (diffuse2, "A"), weight), weight)


def surface_master(name, second=False, translucent=False):
    """M_SC_Illum / M_SC_Fallback: diffuse x colour, DDNA normal, roughness, F0 = specular colour x spec map, glow."""
    g = (Graph(name, unreal.BlendMode.BLEND_TRANSLUCENT, unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
         if translucent else Graph(name, unreal.BlendMode.BLEND_OPAQUE, nanite=True))
    if translucent:
        uv, diffuse, normal, _ = decal_surface(g, with_coverage=False, moving=True)
    else:
        uv = g.uv(g.scalar("Tiling", 1.0))
        diffuse = g.texture("DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, uv)
        normal = (g.texture("NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv), "RGB")
    base = g.mul((diffuse, "RGB"), g.vector("DiffuseColor", (1, 1, 1)))
    spec = (g.texture("SpecularMap", g.white, ST.SAMPLERTYPE_COLOR, uv), "RGB")
    f0 = g.mul(g.vector("SpecularColor", (0.04, 0.04, 0.04)), spec)
    smooth = g.smoothness("", uv)
    alpha = (diffuse, "A")
    if second:
        base, f0, normal, smooth, blend_alpha, weight = illum_second_layer(g, uv, diffuse, base, f0, normal, smooth)
        if translucent: # the glow's mask is the finished opacity, as in translucent_master
            alpha = g.saturate(g.mul(blend_alpha, g.scalar("Opacity", 1.0)))
    vertex_albedo, vertex_glow, _ = g.vertex_illum()
    emissive = g.mul(g.glow(base, alpha, ramp=second), vertex_glow)
    if second:
        emissive = g.mul(emissive, g.one_minus(g.mul(weight, g.scalar("BlendLayerMaskGlow", 0.0, "Second Layer"))))
    base = g.mul(base, vertex_albedo)
    albedo, rough = g.conserve(base, f0), g.gloss_to_roughness(smooth)
    if not translucent:
        albedo, rough, normal = g.weather(albedo, rough, normal, exterior_gated=True)
    slab = g.slab(albedo, f0, None, rough, normal, emissive, front=not translucent)
    if translucent:
        g.weight(slab, alpha)
        return g.save()
    # Coverage = diffuse alpha x a separate opacity map (HairPBR cards: TexSlot1 `opacity`, red channel);
    # the white default leaves every other family's coverage unchanged.
    coverage = blend_alpha if second else g.mul(alpha, (g.texture("OpacityMap", g.white_linear, ST.SAMPLERTYPE_MASKS, uv), "R"))
    mask = g.add(g.sub(coverage, g.scalar("AlphaTest", 0.0)), g.const(0.5))
    g.out(*mask, MP.MP_OPACITY_MASK)
    return g.save()


def hue_table(g):
    # The shared white texture is neutral with the enable parameter at its default of zero.
    return (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="HueLUT", texture=g.white_linear,
                   sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR, group="Hue"), "")


# Layer_ApplyComplementWearAndHAL: two 8³ colour grids for opposite shift directions.
# The atlas stacks their XY slices. Sample each adjacent slice within its texel centres and interpolate in Z.
HUE_LOOKUP = """[branch] if (Enabled == 0 || Shift == 0) return Colour;
float3 grid = saturate(Colour) * 7;
float bank = Shift < 0 ? 8 : 0;
float slice = floor(grid.z);
float2 uv = (grid.xy + 0.5) / float2(8, 128);
float row = uv.y + (bank + slice) / 16;
float nextRow = uv.y + (bank + min(slice + 1, 7)) / 16;
float3 a = Texture2DSampleLevel(Table, TableSampler, float2(uv.x, row), 0).rgb;
float3 b = Texture2DSampleLevel(Table, TableSampler, float2(uv.x, nextRow), 0).rgb;
return lerp(Colour, lerp(a, b, frac(grid.z)), abs(Shift));"""


def hue_shift(g, colour, table, enabled, shift):
    return g.custom(HUE_LOOKUP, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                    Colour=colour, Table=table, Enabled=enabled, Shift=shift)


def layered_master(name, count):
    """M_SC_Layered (4 layers): per-layer tiling, tint (palette x tint x diffuse) and F0.

    Layers blend like LayerBlend_V2: start from layer N-1, lerp toward layer i by blend-mask channel i (R,G,B).
    UseBlendMask=0 forces mask (1,1,1) which selects Layer0. Smoothness blends as smoothness (layerLib), and
    the material-level maps apply over the blended result (LayerAttribs_AddMacroSurface, then AO):
      MacroNormalMap / MacroSmoothnessMap (UseMacroGloss) at UV x MacroTiling (the builder sets 1: LayerBlend
        macro maps are untiled): detail-normal blend of the layer normal onto the macro normal; smoothness x
        macro smoothness.
      HalMap at the base UVs (UseHalMap): G = AO over the blend; B = luminance shift, applied to each layer
        before it is accumulated (Layer_ApplyLayerEffects): saturate(colour x (B x 0.4 + 0.8)) on albedo and
        F0 (LayerBlend_V2: lumShift = B x 2, HAL_LUM_MAX = 0.2). R then selects the signed hue shift.
    Blended layer normals accumulate XY and rebuild Z (LayerAttribs_BlendNormalize -> ReconstructNormalZ).
    """
    g = Graph(name, unreal.BlendMode.BLEND_OPAQUE, nanite=True)
    base_uv = g.uv(g.scalar("Tiling", 1.0))  # HAL map and emittance map (g.glow) UVs
    hal = g.texture("HalMap", g.white_linear, ST.SAMPLERTYPE_MASKS, base_uv, "Macro")
    use_hal = g.scalar("UseHalMap", 0.0, "Macro")
    ao = g.lerp(g.const(1.0), (hal, "G"), use_hal)
    lum = g.lerp(g.const(1.0), g.add(g.mul((hal, "B"), g.const(0.4)), g.const(0.8)), use_hal)
    hue = g.sub(g.mul((hal, "R"), g.const(2.0)), g.const(1.0))
    table = hue_table(g)
    use_hue = g.mul(use_hal, g.scalar("UseHueLUT", 0.0, "Hue"))
    layers = []
    for i in range(count):
        p = f"Layer{i}"
        uv = g.uv(g.scalar(p + "Tiling", 1.0, p))
        d = g.texture(p + "DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, uv, p)
        colour = g.mul((d, "RGB"), g.vector(p + "Tint", (1, 1, 1), p))
        f0 = g.vector(p + "Specular", (0.04, 0.04, 0.04), p)
        albedo, f0 = g.saturate(g.mul(colour, lum)), g.saturate(g.mul(f0, lum))
        albedo = hue_shift(g, albedo, table, use_hue, hue)
        f0 = hue_shift(g, f0, table, use_hue, hue)
        layers.append(dict(
            albedo=albedo, f0=f0,
            normal=(g.texture(p + "NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv, p), "RGB"),
            smoothness=g.smoothness(p, uv),
            colour=colour, alpha=(d, "A")))
    result = dict(layers[-1])
    mask_uv = g.uv(g.scalar("BlendMaskTiling", 1.0))
    mask = (g.texture("BlendMaskMap", g.white_linear, ST.SAMPLERTYPE_MASKS, mask_uv), "RGB")
    mask = g.lerp(g.const3((1, 1, 1)), mask, g.scalar("UseBlendMask", 0.0))
    channels = [g.op(unreal.MaterialExpressionComponentMask, mask, names=("",), r=c == 0, g=c == 1, b=c == 2)
                for c in range(3)]
    for i in range(count - 2, -1, -1):
        for key in ("albedo", "f0", "normal", "smoothness", "colour", "alpha"):
            result[key] = g.lerp(result[key], layers[i][key], channels[i])
    result["normal"] = g.reconstruct_z(result["normal"])
    macro_uv = g.uv(g.scalar("MacroTiling", 1.0, "Macro"))
    macro = (g.texture("MacroNormalMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, macro_uv, "Macro"), "RGB")
    normal = g.detail_normal(macro, result["normal"])
    macro_gloss = g.lerp(g.const(1.0), g.map_smoothness("MacroSmoothnessMap", macro_uv, "Macro"), g.scalar("UseMacroGloss", 0.0, "Macro"))
    smooth = g.mul(result["smoothness"], macro_gloss)
    # LayerBlend_V2.cfx: dirt after the macro surface, before AO. blendMap = WearMap (TexSlot11, R = wear/curvature) at
    # the base UVs; %WEAR_DIRT_AO_VERTEX (UseWearDirtAOVertex): vertex R = wear -> vertex dirt, vertex B multiplies AO.
    wear_map = (g.texture("WearMap", g.white_linear, ST.SAMPLERTYPE_MASKS, base_uv, "Dirt"), "R")
    colour_v = g.node(unreal.MaterialExpressionVertexColor)
    use_vertex = g.scalar("UseWearDirtAOVertex", 0.0, "Dirt")
    vertex_wear = g.lerp(g.const(0.0), (colour_v, "R"), use_vertex)
    ao = g.mul(ao, g.lerp(g.const(1.0), (colour_v, "B"), use_vertex))
    # GetAlphaBlendDetailMaps: G of the engine detail map at baseUV x DirtDetailScale (UseDirtDetail; 0.5 = none).
    detail_uv = g.op(unreal.MaterialExpressionMultiply, (g.node(unreal.MaterialExpressionTextureCoordinate), ""),
                     g.scalar("DirtDetailScale", 1.0, "Dirt"))
    detail = g.lerp(g.const(0.5), (g.texture("DirtDetailMap", g.white_linear, ST.SAMPLERTYPE_MASKS, detail_uv, "Dirt"), "G"),
                    g.scalar("UseDirtDetail", 0.0, "Dirt"))
    albedo, f0, smooth, dirt = g.dirt(result["albedo"], result["f0"], smooth, wear_map, vertex_wear, ao, detail=detail)
    albedo, f0 = g.mul(albedo, ao), g.mul(f0, ao)
    g.last_uv = base_uv
    emissive = g.mul(g.glow(result["colour"], result["alpha"]), g.one_minus(dirt))  # Emissive *= 1 - dirtAmount
    albedo, rough, normal = g.weather(g.conserve(albedo, f0), g.gloss_to_roughness(smooth), normal, exterior_gated=True)
    g.slab(albedo, f0, None, rough, normal, emissive)
    g.out(*g.add(g.sub(result["alpha"], g.scalar("AlphaTest", 0.0)), g.const(0.5)), MP.MP_OPACITY_MASK)
    return g.save()


# Illum.cfx %VERTCOLORS (WP-U2c): layer.Albedo *= Vert.Color.rgb / .bbb (%USE_DAMAGE_MAP) / .aaa (wind, transmittance,
# ocean sway); vertGlowMask = .rgb / .ggg / .aaa multiplies the glow, which is taken from the albedo before that multiply.
VERTEX_ALBEDO = """if (Mode < 0.5) return float3(1, 1, 1);
if (Mode < 1.5) return float3(R, G, B);
if (Mode < 2.5) return float3(B, B, B);
return float3(A, A, A);"""
VERTEX_GLOW = """if (Mode < 0.5) return float3(1, 1, 1);
if (Mode < 1.5) return float3(R, G, B);
if (Mode < 2.5) return float3(G, G, G);
return float3(A, A, A);"""


# Dirt (WP-U2b, docs/work-packages/WP-U2b-dirt.md). common.cfi: DIRT_SPECULAR, DIRT_GLOSS. The game drives the amount and
# colour per instance at run time (a ship's default `Dirt` is 0); the viewer feeds its own amount and colour through
# MPC_SCDirt, and FSCDirt marks exterior components (custom primitive data slot DIRT_EXTERIOR_INDEX: 1 = exterior).
DIRT_SPECULAR = (0.03, 0.03, 0.03)
DIRT_GLOSS = 0.0
DIRT_EXTERIOR_INDEX = 0
WEATHER_SHIP_INDEX = 6  # free CPD slot (0 dirt, 3-5 ground atlas, 8-28 haze)
# vertexLib.cfi ENABLE_DIRT + SphericalHarmonics.cfi SH2_SampleValue_Clamped(direction, c) = c.w + dot(direction, c.xyz),
# direction = normalize(object normal x MeshInvSquareNormalizedBounds), read as 1 / (normalised half extents)^2.
DIRT_SH = """float3 b = normalize(max(abs(HalfExtents), 1e-4));
float3 d = normalize(Normal / (b * b));
return Amount + dot(d, SH);"""
# Decals without an exported blend texture: a neutral mid mask (viewer choice, owner allowance 2026-11-12).
DECAL_DIRT_MASK = 0.5
# layerLib.cfi: `if (objectDirt)`, dirt = saturate(objectDirt - CalculateVertexDirt(wear)) with
# CalculateVertexDirt(v) = 0.95 v^2, then CalcDirtBlendAlpha(dirtColor, dirt, blendMap, AO): mask = blendMap AO^2,
# a = CalcBlendAlpha(mask, dirt, softness 1), slope = 1 - (1 - a)^2, result = lerp(slope, a,
# InverseLerpNormalized(0, 0.15, GetLuminance(dirtColor))); GetLuminance is Rec.709 (common.cfi); then
# AddBlendAlphaDetails(alpha, Detail): saturate(0.25 alpha / Detail^2), the identity at Detail 0.5 (no detail map).
DIRT_ALPHA = """if (Amount <= 0) return 0;
float dirt = saturate(Amount - 0.95 * VertexWear * VertexWear);
float mask = BlendMap * VertexAO * VertexAO;
const float maxSlopeRatio = 1.0 / 255.0;
float inMap = mask * (1 - maxSlopeRatio - 0.001) + maxSlopeRatio + 0.001;
float softSlope = saturate(2 * dirt);
float hardSlope = 1.0 / max(softSlope, maxSlopeRatio);
float softAlpha = inMap * softSlope + 1 - softSlope;
float hardAlpha = inMap * hardSlope;
float blendIn = saturate(lerp(hardAlpha, softAlpha, 1.0));
float blendOut = lerp(1.0, mask * mask, saturate(2 * dirt - 1));
float a = 1.0 - blendIn * blendOut;
float slope = 1 - (1 - a) * (1 - a);
float luminance = dot(DirtColor, float3(0.2126, 0.7152, 0.0722));
float blendAlpha = lerp(slope, a, saturate(luminance / 0.15));
return saturate(0.25 * blendAlpha / (Detail * Detail));  // AddBlendAlphaDetails (identity at Detail 0.5)"""


# Game layerLib.cfi CalcBlendAlpha(blendMap, blendAmt, softness) = 1 - CalcBlendInAlpha x CalcBlendOutAlpha.
WEAR_ALPHA = """const float maxSlopeRatio = 1.0 / 255.0;
float inMap = BlendMap * (1 - maxSlopeRatio - 0.001) + maxSlopeRatio + 0.001;
float softSlope = saturate(2 * Amount);
float hardSlope = 1.0 / max(softSlope, maxSlopeRatio);
float softAlpha = inMap * softSlope + 1 - softSlope;
float hardAlpha = inMap * hardSlope;
float blendIn = saturate(lerp(hardAlpha, softAlpha, Softness));
float blendOut = lerp(1.0, BlendMap * BlendMap, saturate(2 * Amount - 1));
return 1.0 - blendIn * blendOut;"""
# Game layerLib.cfi Layer_RemapWear: paint (SHADING_PAINT / SHADING_CLEARCOAT_PAINT) starts the wear layer at
# 1 - PaintPrimerStart (0.5), cloth at 1 - ClothComplementStart (0.75); other shading models are unchanged.
WEAR_REMAP = """float startWear = Paint * (1.0 - 0.5) + Cloth * (1.0 - 0.75);
return saturate((WearAlpha - startWear) * (1 / (1 - startWear)));"""
# Game layerLib.cfi Layer_ApplyLayerEffects, paint branch (PaintPrimerStart 0.5, PaintComplementStart 0.9), on
# the tinted primary layer. The primer colour is calculated from the original albedo before the hue lookup.
# stencilLib.cfib CalcStencilParams + GetStencilLayer_Premultiplied + ApplyStencilAsTint (non-sticker), applied to
# the Primary layer after its primer: three distance fields -> anti-aliased channel alphas (x over y over z), x
# StencilOpacity; albedo = albedo x (1 - total) + sum(colour_i x alpha_i). The breakup texture is neutral (see
# FSCMaterialBuilder HardSurfaceStencil): CalcStencilWearAlpha = 1 and no diffuse overlay. fwidth is 0 where the
# hardware has no derivatives (ray tracing; the game zeroes it under subpixel shading too): a hard step there.
STENCIL_ALPHAS = """float3 w = max(fwidth(Dist), 1e-5);
float3 a = saturate((Dist - 0.5 + 0.5 * w) / w);
a.y *= 1.0 - a.x;
a.z *= 1.0 - (a.x + a.y);
a *= Opacity;
"""
STENCIL_TINT = STENCIL_ALPHAS + """return Albedo * (1.0 - (a.x + a.y + a.z)) + C1 * a.x + C2 * a.y + C3 * a.z;
"""
# MeshDecal.cfx GetDecalAttribs_StencilOnly: the same distance fields and alphas as a decal of its own. rgb = colour,
# a = coverage. The colour carries the alphas and the blend applies the coverage again, as in the game (its decals with a
# diffuse reach the same blend with a colour that does not carry them). TODO(WP-R5): with a diffuse of its own
# (GetDecalAttribs) the game tints that decal with the stencil.
STENCIL_DECAL = STENCIL_ALPHAS + """return float4(C1 * a.x + C2 * a.y + C3 * a.z, a.x + a.y + a.z);
"""
STENCIL_PORTED = {
    "CalcStencilWearAlpha": "c8522957b2f7e32643e453e0c9fd7b85f7682444879144d71dbbf8a1d8eb8f80",
    "CalcStencilParams": "7b8d0df8643d8260eeb3f23d671f87b8f9c7178eb4ef7ca03409b60d87528a63",
    "GetStencilLayer_Premultiplied": "0106f02b8747bbf42dd223554f44b66dc9d6c93139fdc41e91ab8980b4412148",
    "ApplyStencilAsTint": "ba5b95a64be866590adbff096b8d0d47ef8213904fcc3dfaa3b7b35c3d428441",
    "GetPaletteStencilColors": "54c2f9aaf555e19d45bbeea0435e3dda0888132110b1cafb704af3c9558abbbc",
}
WEAR_PRIMER = """float primerAmount = (1 - smoothstep(0.5, 0.9, PrimaryWear)) * Paint;
float3 baseColor = sqrt(Albedo);
float maxCol = max(baseColor.r, max(baseColor.g, baseColor.b));
float minCol = min(baseColor.r, min(baseColor.g, baseColor.b));
float doubleLuminance = maxCol + minCol;
float saturation = (maxCol - minCol) / (1.0 + (1.0e-4) - abs(doubleLuminance - 1.0));
float luminance = 0.5 * doubleLuminance;
float3 blendGrey = lerp(luminance, baseColor, 0.5);
float lumBias = pow(luminance, 5);
float lumDelta = lerp(0.25, 0.33, saturation) - 0.35 * lumBias;
float3 blendSat = lerp(blendGrey, lumDelta > 0 ? 1.0 : 0.0, abs(lumDelta));
float3 primerAlbedo = pow(blendSat, 2);
float boostedGloss = 0.75 + (Smoothness * 0.25);
float loweredGloss = 0 + (Smoothness * 0.75);
float primerGloss = lerp(boostedGloss, loweredGloss, Smoothness);
return float4(lerp(ShiftedAlbedo, primerAlbedo, primerAmount), lerp(Smoothness, primerGloss, primerAmount));"""


def hardsurface_master():
    """M_SC_HardSurface: Primary layer (Layer0*) + wear layer (Wear*), blended by the game's static wear.

    Game HardSurface.cfx GetLayerAttribs / CalcAlphas_BlendBased / BlendLayers_BranchGradWear:
      vertex colour (%VERTCOLORS -> UseVertexColors; else damage 0, glow 1, AO 1, wear 0): G = glow mask,
        B = AO, A = wear; wearAmt = saturate(WearBlendBase - A x 0.95) (CalculateVertexWear; the per-instance
        wear of a flown ship is 0 here).
      wearAlpha = CalcBlendAlpha(WearBlendMap.r at UV x Layer0Tiling, wearAmt, WearFalloff)   [WEAR_ALPHA]
      Primary: (diffuse x tint, F0 = specular x Layer0SpecularMap, gloss), then Layer_ApplyLayerEffects with
        1 - wearAlpha: paint wears to primer first [WEAR_PRIMER]; weight 1 - Layer_RemapWear(wearAlpha).
      Wear: the same attributes from the Wear* parameters (the builder fills them from the separate Wear layer
        under %WEAR_LAYER, else from the Primary textures with the layer's wear tints); weight
        Layer_RemapWear(wearAlpha) [WEAR_REMAP].
      Normal XY, albedo, F0 and smoothness accumulate by weight, Z is rebuilt (LayerAttribs_BlendNormalize).
      Then LayerAttribs_AddMacroSurface (MacroNormalMap / MacroSmoothnessMap at UV x MacroTiling),
        albedo, F0 x AO, AO = vertex B x MacroAOMap.r, and the deferred energy split (Graph.conserve).
      Opacity (alpha test) is the Primary diffuse alpha; the glow is masked by vertex G (GetMaterialAttribs).
    Stencil (%STENCIL_MAP, stencilLib.cfib non-sticker): the Primary albedo after its primer is tinted by three
      anti-aliased distance-field channels of StencilMap (STENCIL_TINT), before the wear blend.
    Dirt: the viewer's uniform amount and colour (MPC_SCDirt) on exterior components (Graph.dirt), not the game's
      direction-dependent instance dirt.
    Not drawn: per-instance wear/damage, detail maps,
    retroreflective normals, %SECONDARY_LAYER, the stencil breakup texture and %STENCIL_AS_STICKER, iridescence.
    """
    g = Graph("M_SC_HardSurface", unreal.BlendMode.BLEND_OPAQUE, nanite=True)
    base_uv = g.uv(g.scalar("Tiling", 1.0))  # emittance map (g.glow) UVs
    colour_v = g.node(unreal.MaterialExpressionVertexColor)
    use_vertex = g.scalar("UseVertexColors", 0.0, "Wear")
    vertex = lambda channel, default: g.lerp(g.const(default), (colour_v, channel), use_vertex)
    vertex_glow, vertex_ao, vertex_wear = vertex("G", 1.0), vertex("B", 1.0), vertex("A", 0.0)

    def layer(p):
        uv = g.uv(g.scalar(p + "Tiling", 1.0, p))
        d = g.texture(p + "DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, uv, p)
        spec = (g.texture(p + "SpecularMap", g.white, ST.SAMPLERTYPE_COLOR, uv, p), "RGB")
        return dict(
            uv=uv, alpha=(d, "A"), colour=g.mul((d, "RGB"), g.vector(p + "Tint", (1, 1, 1), p)),
            f0=g.mul(g.vector(p + "Specular", (0.04, 0.04, 0.04), p), spec),
            normal=(g.texture(p + "NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv, p), "RGB"),
            smoothness=g.smoothness(p, uv))

    primary, wear = layer("Layer0"), layer("Wear")
    wear_amount = g.saturate(g.sub(g.scalar("WearBlendBase", 0.0, "Wear"), g.mul(vertex_wear, g.const(0.95))))
    blend_map = (g.texture("WearBlendMap", g.white_linear, ST.SAMPLERTYPE_MASKS, primary["uv"], "Wear"), "R")
    wear_alpha = g.custom(WEAR_ALPHA, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                          BlendMap=blend_map, Amount=wear_amount, Softness=g.scalar("WearFalloff", 0.5, "Wear"))
    paint = g.scalar("WearPaint", 0.0, "Wear")
    cloth = g.scalar("WearCloth", 0.0, "Wear")
    wear_weight = g.custom(WEAR_REMAP, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                           WearAlpha=wear_alpha, Paint=paint, Cloth=cloth)
    primary_wear = g.one_minus(wear_alpha)
    complement = g.custom("return 0.33 * (Paint * (1 - smoothstep(0.9, 1, Wear)) + Cloth * (1 - smoothstep(0.75, 1, Wear)));",
                          unreal.CustomMaterialOutputType.CMOT_FLOAT1, Paint=paint, Cloth=cloth, Wear=primary_wear)
    shifted = hue_shift(g, primary["colour"], hue_table(g), g.scalar("UseHueLUT", 0.0, "Hue"), complement)
    worn = g.custom(WEAR_PRIMER, unreal.CustomMaterialOutputType.CMOT_FLOAT4, Albedo=primary["colour"],
                    ShiftedAlbedo=shifted, Smoothness=primary["smoothness"], PrimaryWear=primary_wear, Paint=paint)
    worn_colour = g.op(unreal.MaterialExpressionComponentMask, worn, names=("",), r=True, g=True, b=True, a=False)
    worn_smooth = g.op(unreal.MaterialExpressionComponentMask, worn, names=("",), r=False, g=False, b=False, a=True)
    # %STENCIL_MAP (STENCIL_TINT): TexSlot7 at (UseUV2ForStencil ? UV1 : UV0) x StencilTiling; colours resolved by
    # the builder (StencilTintOverride: authored, palette main tints or palette decal colours).
    check_ported(STENCIL_PORTED)
    stencil_uv = g.mul(g.lerp((g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), ""),
                              (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=1), ""),
                              g.scalar("StencilUV2", 0.0, "Stencil")),
                       g.scalar("StencilTiling", 1.0, "Stencil"))
    stencil = (g.texture("StencilMap", g.white_linear, ST.SAMPLERTYPE_MASKS, stencil_uv, "Stencil"), "RGB")
    worn_colour = g.custom(STENCIL_TINT, unreal.CustomMaterialOutputType.CMOT_FLOAT3, Albedo=worn_colour, Dist=stencil,
                           Opacity=g.mul(g.scalar("StencilOpacity", 1.0, "Stencil"), g.scalar("UseStencil", 0.0, "Stencil")),
                           C1=g.vector("StencilColor1", (1, 1, 1), "Stencil"), C2=g.vector("StencilColor2", (1, 1, 1), "Stencil"),
                           C3=g.vector("StencilColor3", (1, 1, 1), "Stencil"))
    blend = lambda a, b: g.lerp(a, b, wear_weight)  # weights (1 - w, w) sum to 1
    albedo = blend(worn_colour, wear["colour"])
    f0 = blend(primary["f0"], wear["f0"])
    smooth = blend(worn_smooth, wear["smoothness"])
    layer_normal = g.reconstruct_z(blend(primary["normal"], wear["normal"]))

    macro_uv = g.uv(g.scalar("MacroTiling", 1.0, "Macro"))
    macro = (g.texture("MacroNormalMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, macro_uv, "Macro"), "RGB")
    normal = g.detail_normal(macro, layer_normal)
    macro_gloss = g.lerp(g.const(1.0), g.map_smoothness("MacroSmoothnessMap", macro_uv, "Macro"), g.scalar("UseMacroGloss", 0.0, "Macro"))
    smooth = g.mul(smooth, macro_gloss)
    ao = g.mul(vertex_ao, (g.texture("MacroAOMap", g.white_linear, ST.SAMPLERTYPE_MASKS, macro_uv, "Macro"), "R"))
    # HardSurface.cfx GetLayerAttribs: dirt after the macro surface, before Albedo/Reflectance *= AO; the blend map is
    # the wear blend map, the vertex dirt comes from the vertex wear and the dirt AO is the vertex AO.
    albedo, f0, smooth, dirt = g.dirt(albedo, f0, smooth, blend_map, vertex_wear, vertex_ao)
    g.last_uv = base_uv
    albedo, f0 = g.mul(albedo, ao), g.mul(f0, ao)
    # HardSurface.cfx GetMaterialAttribs: glowColour = attribs.Albedo, the wear-blended albedo after the AO multiply
    # (before the lighting energy split), x the alpha ramp x the vertex glow mask.
    emissive = g.mul(g.mul(g.glow(albedo, primary["alpha"], ramp=True), vertex_glow), g.one_minus(dirt))  # x (1 - dirt)
    albedo, rough, normal = g.weather(g.conserve(albedo, f0), g.gloss_to_roughness(smooth), normal, exterior_gated=True)
    g.slab(albedo, f0, None, rough, normal, emissive)
    g.out(*g.add(g.sub(primary["alpha"], g.scalar("AlphaTest", 0.0)), g.const(0.5)), MP.MP_OPACITY_MASK)
    return g.save()


# glassLib.cfib GlassShared. transmissiveColour = MatDifColor (palette-tinted by the builder), x IN.Color.rgb under
# %PER_VERTEX_TINT, x tintTexture under %TINT_MAP. glass.Height = saturate((IN.Color.b - 0.25) * 3) under
# %PER_VERTEX_CURVATURE, x heightTexture under %HEIGHT_MAP. colourDensity = (1 / max(colour, 0.01) - 1) * 0.1 and
# transmittanceColour = exp(-colourDensity * path). The numbers arrive as instance parameters from FSCStarEngine;
# the master defaults are inert (no absorption). This is the transmittance at normal incidence (path = Height).
GLASS_TRANSMITTANCE = """
float3 colour = Colour * lerp(float3(1, 1, 1), Vertex.rgb, UseVertexTint) * lerp(float3(1, 1, 1), TintMap, UseTintMap);
float3 density = (1.0 / max(colour, Floor) - 1.0) * DensityScale;
return exp(-density * Height);
"""
# Viewer look (not the game's; WP-U3b.md section 14.9): F0 x Scale, at least Floor where the authored F0 is not zero
# (a glass authored not to reflect keeps 0), clamped to 1. Scale 1, Floor 0 is the game's F0.
GLASS_REFLECTANCE_LOOK = "return saturate(max(F0 * Scale, Floor * step(1e-6, F0)));"
# glassLib.cfib under %HEIGHT_MAP: clip(heightMap - 0.01).
# M_SC_Screen: the same look over every screen face (no F0 > 0 condition: a screen always has its glass cover).
SCREEN_REFLECTANCE_LOOK = "return saturate(max(F0 * Scale, Floor));"
# MonitorEffects.cfib MonitorEffects_ApplyViewingAngle (StarEngineRender.json pins its token hash; WP-I1 fix pass): the
# DisplayScreen image graded by the viewing angle (fNdotV = the vertex normal against the view, GlassShared's
# NdotVVertex), the authored EmissiveContrast and EmissiveSaturation. ViewingAngle 180 (the C2 screens) gives a view
# factor of 1 at every angle.
SCREEN_VIEWING_ANGLE = """
float3 Ng = normalize(Parameters.TangentToWorld[2]);
float fNdotV = saturate(dot(Ng, Parameters.CameraVector));
float fViewingAngle = ViewingAngle * (PI / 180.0);
float fViewFactor = saturate(pow(fNdotV + 1e-9, PI - fViewingAngle));
float sat = Saturation;
float3 col = Col;
if (Mode == 0.0) {
    float fViewMask = saturate(dot(col.rgb, float3(4.0, 4.0, 4.0)));
    float3 cInvertColor = saturate(0.125 * fViewMask - col.rgb) + col.rgb * (0.5 - fViewMask);
    col = max(0.0, lerp(cInvertColor, col, fViewFactor));
} else {
    sat *= 1.0 + 0.5 * (1.0 - fViewFactor);
    col *= fViewFactor;
}
col = max(lerp(0.5, col, Contrast), 0.0);
col = lerp(dot(col, float3(0.33, 0.59, 0.11)), col, sat);
return col;
"""
# OpticsExposure.cfib GetGlobalDBAMultiplier_HDR under %DBA_GLOBAL (pinned likewise): clamp(adapted luminance,
# luminance at EV 1, at EV 14) / middle grey, in the game's scene units, so the screen keeps its displayed brightness
# whatever the exposure. The adapted luminance is ExposureState.adaptedLuminance, which CalcExposureAndNoise stores before
# it clamps the exposure (unclampedExposure = middleGray / adaptedLuminance; exposure = clamp(unclampedExposure, min,
# max)), so here MiddleGrey / the engine fork's unclamped exposure scale (EyeAdaptationUnclamped, WP-E1 E1-9; the viewer's
# exposure follows the game's, SCViewerExposure), in cd/m2; NitsPerUnit = DBA middle grey x HDR_LUMINANCE_SCALE. Below
# the exposure clamp the screen therefore dims with the room, as the game's does. A non-positive value (eye adaptation
# disabled in debug view modes, or a tiny scale flushed to zero by a half-precision MaterialFloat input) reads as the
# DBA ceiling: a vanishing scale is an adapted luminance beyond it. UseDBA 0 (no %DBA_GLOBAL) leaves the absolute glow. FSCStarEngine::ScreenDBA is this rule in C++ (SCBridge.Materials.ScreenDBA).
# The screen image's texture coordinates: an affine map of the face's UV0 (ScreenUVTransformX / Y rows: u' = X.x u + X.y v
# + X.z). Identity by default (an exported panel render covers the face's UVs); a viewer-drawn render target maps the
# face's own UV window onto itself (WP-P5 floor panel, FSCScreenFaceGeometry::ContentFromUV).
SCREEN_IMAGE_UV = """
return float2(dot(TX.xyz, float3(UV, 1.0)), dot(TY.xyz, float3(UV, 1.0)));
"""

SCREEN_DBA = """
float adapted = Unclamped > 0.0 ? ExposureGrey / Unclamped : MaxNits;
return lerp(1.0, clamp(adapted, MinNits, MaxNits) / NitsPerUnit, UseDBA);
"""
GLASS_COVERAGE ="return lerp(1.0, HeightMap < Clip ? 0.0 : 1.0, UseHeightMap);"


def pane_base_uv(g, uv):
    return g.custom(SCREEN_IMAGE_UV, unreal.CustomMaterialOutputType.CMOT_FLOAT2, UV=uv,
                    TX=g.vector("PaneUVTransformX", (1, 0, 0)), TY=g.vector("PaneUVTransformY", (0, 1, 0)))


def pane_print(g, uv):
    """GlassShared blends slot 13 as a lit layer over the clear slab."""
    uv2 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=1), "")
    sheet_uv = g.mul(g.lerp(pane_base_uv(g, uv), uv2, g.scalar("DecalUV2", 0.0)), g.scalar("DecalTiling", 1.0))
    sheet = g.texture("DecalSheet", g.black, ST.SAMPLERTYPE_COLOR, sheet_uv)
    alpha = g.mul((sheet, "A"), g.scalar("UseDecalSheet", 0.0))
    return (sheet, "RGB"), alpha, g.scalar("DecalReflectance", 0.0), g.scalar("DecalSmoothness", 0.0)


PANE_IMAGE_RAY = """
float3 V = normalize(mul((float3x3)Parameters.TangentToWorld, Parameters.CameraVector));
float rootF0 = sqrt(clamp(F0, 0.0, 0.999));
float eta = (1.0 - rootF0) / (1.0 + rootF0);
float3 ray = -refract(-V, normalize(NormalTS), eta);
float2 slope = -ray.xy / max(ray.z, 1e-4);
return float3(slope, length(float3(slope, 1.0)));
"""
PANE_IMAGE_MASK = "return all(UV >= 0.0) && all(UV <= 1.0) ? 1.0 : (1.0 - StaticImage);"
PANE_FRESNEL = """
float NoV = saturate(dot(normalize(Parameters.TangentToWorld[2]), Parameters.CameraVector));
return lerp(F0, 1.0, pow(1.0 - NoV, 5.0));
"""


def pane_image(g, uv, normal, raw_f0, surface_f0, height):
    """GlassShared image coordinates and the WP-I1 gain, shared by glass and both screens."""
    f1, f2, f3 = (unreal.CustomMaterialOutputType.CMOT_FLOAT1, unreal.CustomMaterialOutputType.CMOT_FLOAT2,
                  unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    static_image = g.scalar("ScreenStaticImage", 0.0)
    uv2 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=1), "")
    image_uv = g.lerp(pane_base_uv(g, uv), uv2, g.scalar("ScreenImageUV2", 0.0))
    base_uv = g.custom(SCREEN_IMAGE_UV, f2, UV=g.lerp(uv, image_uv, static_image),
                       TX=g.vector("ScreenUVTransformX", (1, 0, 0)), TY=g.vector("ScreenUVTransformY", (0, 1, 0)))
    ray = g.custom(PANE_IMAGE_RAY, f3, NormalTS=normal,
                   F0=g.op(unreal.MaterialExpressionComponentMask, raw_f0, names=("",), r=True, g=False, b=False, a=False))
    slope = g.op(unreal.MaterialExpressionComponentMask, ray, names=("",), r=True, g=True, b=False, a=False)
    # The editor starts masks with R and G selected. Absorption takes one path length for all three colours.
    path = g.op(unreal.MaterialExpressionComponentMask, ray, names=("",), r=False, g=False, b=True, a=False)
    offset = g.mul(slope, g.mul(height, g.scalar("ScreenImageThickness", 0.0)))
    reflection = g.scalar("ScreenImageReflection", 0.0)
    fresnel = g.custom(PANE_FRESNEL, f1,
                      F0=g.op(unreal.MaterialExpressionComponentMask, surface_f0, names=("",), r=True, g=False, b=False, a=False))

    gain = g.mul(g.scalar("EmissiveStrength", 0.0),
                 g.custom(SCREEN_DBA, f1, Unclamped=(g.node(unreal.MaterialExpressionEyeAdaptationUnclamped), ""),
                          UseDBA=g.scalar("ScreenDBA", 0.0), ExposureGrey=g.scalar("DBAExposureGrey", 0.18),
                          MinNits=g.scalar("DBAMinNits", 0.0), MaxNits=g.scalar("DBAMaxNits", 0.0),
                          NitsPerUnit=g.scalar("DBANitsPerUnit", 1.0)))
    viewing_angle = g.scalar("ViewingAngle", 180.0)
    mode = g.scalar("ViewAngleMode", 0.0)
    contrast = g.scalar("EmissiveContrast", 1.0)
    saturation = g.scalar("EmissiveSaturation", 1.0)

    def sample(uv):
        image = g.texture("ScreenImage", g.black, ST.SAMPLERTYPE_COLOR, uv)
        mask = g.custom(PANE_IMAGE_MASK, f1, UV=uv, StaticImage=static_image)
        alpha = g.mul((image, "A"), mask)
        graded = g.custom(SCREEN_VIEWING_ANGLE, f3, Col=(image, "RGB"), ViewingAngle=viewing_angle,
                          Mode=mode, Contrast=contrast, Saturation=saturation)
        return g.mul(g.mul(graded, alpha), gain), (image, "A")

    back, alpha = sample(g.add(base_uv, offset))
    front, _ = sample(g.add(base_uv, g.mul(offset, g.scalar("ScreenImageDepth", 0.0))))
    return g.mul(front, reflection), g.mul(back, g.lerp(g.const3((1, 1, 1)), fresnel, reflection)), alpha, fresnel, path


# Viewer look, not the game's (D15; WP-U3b.md section 14.10): the glass refracts the scene behind it through UE's distortion
# pass (RefractionMethod 2D offset). The pass moves the scene colour itself under every glass pixel before the translucency is
# composited, so whatever is drawn between (glass behind glass, emissive and translucent surfaces) stays itself, unrefracted;
# the first version replaced the background in the glass's own blend from a scene-colour copy, which embossed every
# translucent layer behind with a difference image of the opaque scene (section 14.10, the embossing). GLASS_REFRACTION_OFFSET
# returns the offset in viewport UV (xy, y down) and the dispersion spread (z: red at 1 - z, blue at 1 + z, the fork's distortion
# pass, WP-E1 E1-8). Two terms, as angles seen from the camera (view space, x right, y up):
# - wedge: the surface tilt of the normal map deviates the ray by (IOR - 1) x tilt x Strength, a thin prism; at the background
#   that is x (1 - glass depth / background depth), so a surface right behind the pane barely moves. The background is taken to
#   be at most RefractionDist metres behind the pane, as the material states it (CalculateRefraction's relativeBackDepth =
#   refractionDist / (pixel depth + refractionDist)): 20 m for most panes, centimetres for strongly curved or wavy glass (master default: no limit);
# - slab: a pane Thickness cm thick shifts the ray sideways by t sin(i) (1 - cos(i) / sqrt(n^2 - sin^2(i))) (zero head-on, growing
#   towards grazing incidence), seen at the background's distance.
# Dispersion spread s = GlassDispersion x (2 - N.V) (wider towards grazing). The offset is shrunk so every channel's sample stays on
# the screen, by the room towards the edge it moves to (the pass would drop it to zero there: a hard cut). Look 0
# (sc.Look.GlassRefraction 0, a diagnostic) returns zero.
GLASS_REFRACTION_OFFSET = """
if (Look <= 0.0) return float3(0.0, 0.0, 0.0);
float n = clamp(IOR, 1.0001, 3.0);
float3 Ng = normalize(Parameters.TangentToWorld[2]);
float3 V = Parameters.CameraVector;
float NoV = dot(Ng, V);
if (NoV < 0.0) { Ng = -Ng; NoV = -NoV; }
NoV = clamp(NoV, 1e-3, 1.0);
float3 Nw = normalize(mul(normalize(NormalTS), (float3x3)Parameters.TangentToWorld));
if (dot(Nw, Ng) < 0.0) Nw = -Nw;
float Zg = PixelZ;
float Zb = max(SceneZ, Zg + 0.01);
float Zw = min(Zb, Zg + max(Distance, 0.0) * 100.0);
float2 a = (TransformWorldVectorToView(Ng).xy - TransformWorldVectorToView(Nw).xy) * ((n - 1.0) * Strength * (1.0 - Zg / Zw));
float sin2 = 1.0 - NoV * NoV;
float shift = Thickness * sqrt(sin2) * (1.0 - NoV / sqrt(max(n * n - sin2, 1e-4)));
float3 D = -(Ng - NoV * V);
float lenD = length(D);
if (lenD > 1e-4) a += TransformWorldVectorToView(D / lenD).xy * (shift / Zb);
float2 O = a * float2(ResolvedView.ViewToClip[0][0], ResolvedView.ViewToClip[1][1]) * float2(0.5, -0.5);
float gap = smoothstep(25.0, 155.0, Zb - Zg);
O = O * lerp(1.0, gap, LensOffset.w) + LensOffset.xy * gap;
float s = clamp(Dispersion, 0.0, 0.95) * (2.0 - NoV);
s *= 1 - LensOffset.w;
float2 uv = GetViewportUV(Parameters);
float2 room = max(lerp(uv, 1.0 - uv, step(0.0, O)) - 0.002, 0.0);
float2 reach = abs(O) * (1.0 + s) + 1e-6;
O *= saturate(min(room.x / reach.x, room.y / reach.y));
return float3(O, s);
"""
# One depth probe along the offset: the pixel's viewport UV + Offset x K x (1 + spread), i.e. along the farthest (blue) channel.
GLASS_REFRACTION_PROBE = "return GetViewportUV(Parameters) + Offset.xy * (K * (1.0 + Offset.z));"
# The moved sample must show what lies behind the pane at about the pixel's own background depth. Where it lands on something much
# nearer (an object between the glass and the background: a rod inside the engineering cylinder, a door edge), screen-space
# refraction would draw that object a second time beside itself; the offset is then shortened to the longest of 1, 1/2, 1/4 of it
# whose sample (taken at the blue channel's reach, offset x (1 + spread)) is still at least ~3/4 of the way from the glass to the
# pixel's background (soft between 1/2 and 9/10), else 0. The
# result is converted to the distortion pass's units: DistortionCommon.ush ComputeBufferUVDistortion scales a 2D offset by
# ViewSize / BufferSize x (unscaled view width, height) x (0.00023, -0.00023) x (ViewToClip[0][0], aspect x ViewToClip[0][0]), i.e.
# both axes by unscaled width x 0.00023 x ViewToClip[0][0] and y flipped (the unscaled width is the view width / ViewResolutionFraction,
# right for temporal and spatial upscaling alike); the pass itself also drops the offset where the moved sample is in front of the
# glass (PostProcessUVDistortion with the material's refraction depth bias, 0). Returns the Refraction input: xy is the 2D offset
# (the translator takes xy only and appends the material's depth bias; z is unused). The dispersion spread reaches the fork's
# distortion pass through SCViewerRefractionDispersion (DistortAccumulatePS.usf, WP-E1 E1-8; only that pass defines
# SCVIEWER_REFRACTION_DISPERSION_PASS, every other pass compiles the node without it).
GLASS_REFRACTION_GUARD = """
#ifdef SCVIEWER_REFRACTION_DISPERSION_PASS
SCViewerRefractionDispersion = Offset.z;
#endif
float Zg = PixelZ;
float span = max(SceneZ - Zg, 1.0);
float3 d = float3(D1, D2, D4);
float3 depthRatio = (d - Zg) / span;
float3 w = saturate((depthRatio - 0.5) * 2.5);
[branch] if (LensOffset.w > 0)
{
    // Keep pane distortion out of depth edges. A lens can collect the landscape and the sky behind the trim.
    w *= lerp(1, 1 - smoothstep(1.13, 1.8, depthRatio), LensOffset.w);
    float lens = LensOffset.z * smoothstep(25.0, 155.0, span);
    w = lerp(w, saturate((d - Zg - 25) * 0.028), lens);
}
float t = max(w.x, max(0.5 * w.y, 0.25 * w.z));
float2 O = Offset.xy * t;
float k = ResolvedView.ViewSizeAndInvSize.x / max(ResolvedView.ViewResolutionFraction, 1e-3) * 0.00023 * ResolvedView.ViewToClip[0][0];
return float3(O.x / k, -O.y / k, 0.0);
"""
# The glass graph is a port of these game functions. StarEngineRender.json pins their token hashes and
# scripts/verify_star_engine_render.py re-checks them against the installed game; the master is not built from a
# fixture that no longer carries the hashes the port was written against.
GLASS_PORTED = {
    "GlassShared": "5b3dc3209d6f87c914b6f6caddf65b65084b6ac693e1ef83f529a33282751f0f",
    "ReflectanceToIOR": "96a922e87560903c7cd13017ebded86cdaca5bc81e1957ce83c9671b8da33634",
}


def check_ported(ported):
    fixture = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "plugins", "SCBridge", "Resources", "StarEngineRender.json")
    with open(fixture, encoding="utf-8") as handle:
        functions = json.load(handle)["shader_functions"]
    for name, sha in ported.items():
        if functions.get(name, {}).get("sha256") != sha:
            raise RuntimeError(f"{name}: the game shader changed since the port was written; re-derive the graph")


def glass_refraction(g, normal, lens_offset, scene_z, pixel_z):
    """The glass refraction look (viewer, not the game's; WP-U3b.md section 14.10): the master's Refraction input, a 2D offset
    for UE's distortion pass (GLASS_REFRACTION_OFFSET, shortened by GLASS_REFRACTION_GUARD from three scene-depth probes along it).
    GlassRefractionLook (master default 1: on, the shipped look; 0 only through the session diagnostic sc.Look.GlassRefraction 0)
    switches the offset off; GlassRefractionStrength and GlassDispersion (the colour fringing, through the fork's per-channel
    distortion, WP-E1 E1-8) are set per instance from the owner's profiles (SCLook.h), IOR and thickness are master defaults
    (WP-U3b.md section 14.10)."""
    f2, f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT2, unreal.CustomMaterialOutputType.CMOT_FLOAT3
    offset = g.custom(GLASS_REFRACTION_OFFSET, f3,
                      Look=g.scalar("GlassRefractionLook", 1.0, "Look"), Strength=g.scalar("GlassRefractionStrength", 1.0, "Look"),
                      IOR=g.scalar("GlassRefractionIOR", 1.5, "Look"), Thickness=g.scalar("GlassRefractionThickness", 1.5, "Look"),
                      Dispersion=g.scalar("GlassDispersion", 0.25, "Look"), Distance=g.scalar("GlassRefractionDistance", 1e6),
                      NormalTS=normal, LensOffset=lens_offset, SceneZ=scene_z, PixelZ=pixel_z)

    def depth_at(k):
        e = g.node(unreal.MaterialExpressionSceneDepth, input_mode=unreal.MaterialSceneAttributeInputMode.COORDINATES)
        g.link_any(*g.custom(GLASS_REFRACTION_PROBE, f2, Offset=offset, K=g.const(k)), e, ("Coordinates", "UV", "Input", ""))
        return (e, "")

    return g.custom(GLASS_REFRACTION_GUARD, f3, Offset=offset, D1=depth_at(1.0), D2=depth_at(0.5), D4=depth_at(0.25),
                    SceneZ=scene_z, PixelZ=pixel_z, LensOffset=lens_offset)


def glass_uv(g, base_uv=None):
    tiling = g.scalar("GlassTiling", 1.0)
    tiled = g.uv(tiling) if base_uv is None else g.mul(base_uv, tiling)
    return g.mul(tiled, g.op(unreal.MaterialExpressionAppendVector, g.const(1.0), g.scalar("GlassVStretch", 1.0)))


def glass_optics(g, uv):
    """GlassShared's height, absorption at normal incidence, and inputs to the height clip."""
    vertex = (g.node(unreal.MaterialExpressionVertexColor), "")
    height_map = (g.texture("HeightMap", g.white_linear, ST.SAMPLERTYPE_MASKS, uv), "R")
    use_height_map = g.scalar("UseHeightMap", 0.0)
    height = g.custom(
        "return lerp(1.0, saturate((Blue - Bias) * Scale), UseVertex) * lerp(1.0, Map, UseMap);",
        unreal.CustomMaterialOutputType.CMOT_FLOAT1, Blue=(vertex[0], "B"), Bias=g.scalar("GlassVertexHeightBias", 0.0),
        Scale=g.scalar("GlassVertexHeightScale", 1.0), UseVertex=g.scalar("UseVertexHeight", 0.0),
        Map=height_map, UseMap=use_height_map)
    transmittance = g.custom(
        GLASS_TRANSMITTANCE, unreal.CustomMaterialOutputType.CMOT_FLOAT3, Colour=g.vector("GlassColor", (1, 1, 1)), Vertex=vertex,
        UseVertexTint=g.scalar("UseVertexTint", 0.0), TintMap=(g.texture("TintMap", g.white, ST.SAMPLERTYPE_COLOR, uv), "RGB"),
        UseTintMap=g.scalar("UseTintMap", 0.0), Height=height, Floor=g.scalar("GlassColorFloor", 1.0),
        DensityScale=g.scalar("GlassDensityScale", 0.0))
    return height, transmittance, height_map, use_height_map


CANOPY_RAIN = """
OutWater = 0;
OutGlint = 0;
#if FRONT_LAYER_TRANSLUCENCY_PASS
// The reflection trace uses the pane normal. The main glass pass resolves the drops.
return 0;
#endif
float3 Local = WSMultiplyDemote(GetWorldPosition(Parameters), GetWorldToInstance(Parameters));
float3 localDx = ddx(Local), localDy = ddy(Local);
[branch] if (Amount <= 0.001 || Active <= 0.5 || Axis < 0.5) return 0;

float3 Rel = WSSubtractDemote(GetWorldPosition(Parameters), WSPromote(OriginHi)) - OriginLo;
float2 uv = float2(dot(Rel, Right), dot(Rel, Forward)) * InvWidth + 0.5;
[branch] if (any(uv <= 0) || any(uv >= 1)) return 0;
float depth = Top - dot(Rel, Up);
float roof = Shelter.SampleLevel(ShelterSampler, uv, 0).r;
[branch] if (depth - roof > Bias) return 0;
// Some panes overlap the trim. Keep the drops off it but still suppress pane dispersion there.
float clearance = SceneZ - PixelZ;
float paneWet = smoothstep(0.001, 0.18, Amount);
[branch] if (clearance < 25) return float4(0, 0, 0, paneWet);

float3 LocalNormal = normalize(WSMultiplyVector(Parameters.TangentToWorld[2], GetWorldToInstance(Parameters)));
// Keep the pane's projection where possible. Curved ends can turn nearly perpendicular to it.
float3 n = abs(LocalNormal);
if ((Axis < 1.5 ? n.x : (Axis < 2.5 ? n.y : n.z)) < 0.44)
    Axis = n.x > max(n.y, n.z) ? 1 : (n.y > n.z ? 2 : 3);
float2 p = Axis < 1.5 ? Local.yz : (Axis < 2.5 ? Local.zx : Local.xy);
float3 localRun = WSMultiplyVector(Run.xyz, GetWorldToInstance(Parameters));
float3 planar = localRun - LocalNormal * dot(localRun, LocalNormal);
float2 run = Axis < 1.5 ? planar.yz : (Axis < 2.5 ? planar.zx : planar.xy);
float2 dir = run * rsqrt(max(dot(run, run), 1e-4));
float2 side = float2(-dir.y, dir.x);
float flow = smoothstep(0.01, 0.30, length(run));
float moving = smoothstep(20, 60, Run.w);
float fast = smoothstep(90, 160, Run.w);
float3 localUp = WSMultiplyVector(Up, GetWorldToInstance(Parameters));
float2 paneUp = Axis < 1.5 ? localUp.yz : (Axis < 2.5 ? localUp.zx : localUp.xy);
float2 paneDx = Axis < 1.5 ? localDx.yz : (Axis < 2.5 ? localDx.zx : localDx.xy);
float2 paneDy = Axis < 1.5 ? localDy.yz : (Axis < 2.5 ? localDy.zx : localDy.xy);
float pixel = max(length(paneDx), length(paneDy));
float focus = (1 - smoothstep(0.14, 0.65, pixel)) * smoothstep(25, 78, clearance);

// Rotate the run cells away from the pane axes. Seeds keep each path and release time distinct.
float2 cellX = float2(0.808, 0.589);
float2 cellY = float2(-0.589, 0.808);
float2 q = float2(dot(p, cellX), dot(p, cellY)) / 16;
float4 seed = Runs.SampleLevel(RunsSampler, frac((floor(q) + 0.5) / 32), 0);
float2 qLocal = frac(q);
float2 inCell = (qLocal - lerp(0.32, 0.68, seed.xy)) * 16;
float2 d = inCell.x * cellX + inCell.y * cellY;
float phase = frac(Clock * (0.18 + 0.16 * seed.z + 0.46 * moving) + seed.w);
float release = 0.22 * smoothstep(0.17, 0.33, phase) + 0.78 * smoothstep(0.39, 0.76, phase);
release = lerp(release, smoothstep(0.13, 0.81, phase), moving);
float along = dot(d, dir) - lerp(-2.9, 3.5, release);
float bend = lerp(0.55, 0.14, moving) * sin(along * 0.67 + seed.w * 19)
           + lerp(0.17, 0.055, moving) * sin(along * 1.7 + seed.z * 11 + fast * Clock * 12);
float lane = dot(d, side) - bend;
float headWidth = lerp(0.40, 0.70, seed.y) * lerp(1, 0.62, fast);
float2 headPos = float2(lane, along * lerp(0.92, 0.54, moving)) / headWidth;
float head = 1 - smoothstep(0.51, 1, length(headPos));
float span = lerp(5.4, 8.8, seed.z) * lerp(1, 1.55, fast);
float wake = smoothstep(-span, -span * 0.4, along) * (1 - smoothstep(-0.38, 0.04, along));
float sweep = 1 - smoothstep(headWidth * 0.77, headWidth * 1.19, abs(lane));
float trail = wake * (1 - smoothstep(headWidth * 0.15, headWidth * lerp(0.65, 0.28, fast), abs(lane)));
float cellMask = smoothstep(0.01, 0.15, min(min(qLocal.x, 1 - qLocal.x), min(qLocal.y, 1 - qLocal.y)));
float runoff = cellMask * flow * smoothstep(0.06, 0.33, Amount - 0.53 * seed.x);
float runVisible = runoff * smoothstep(0.12, 0.23, phase) * (1 - smoothstep(0.79, 0.92, phase));
float recovery = runoff * smoothstep(0.13, 0.24, phase) * (1 - smoothstep(0.64, 1, phase));

// The atlas stores premultiplied radial offset, lens height and a rank by covered area.
float2 uvBeads = (float2(dot(p, cellY), -dot(p, cellX)) + 1.35 * sin(p.yx * float2(0.114, 0.161))) / 48;
float mip = log2(max(1, pixel * (512.0 / 48.0)));
float4 bead = Beads.SampleLevel(BeadsSampler, uvBeads, mip);
float3 beadData = bead.rga / max(bead.b, 0.008);
FPrimitiveSceneData Primitive = GetPrimitiveData(Parameters);
float3 paneMin = Primitive.LocalObjectBoundsMin, paneMax = Primitive.LocalObjectBoundsMax;
float3 paneCenter = 0.5 * (paneMin + paneMax);
float3 paneSize = paneMax - paneMin;
#if HAS_INSTANCE_WORLD_TO_LOCAL_PS
paneCenter = Primitive.InstanceLocalBoundsCenter;
paneSize = 2 * Primitive.InstanceLocalBoundsExtent;
#endif
float lower = saturate(0.54 + dot(Local - paneCenter, localUp) / max(dot(paneSize, abs(localUp)), 1.0));
float rank = saturate(beadData.z);
float coverage = 0.91 * smoothstep(0.02, 0.96, Amount) * lerp(0.67, 1, lower);
float beadMask = bead.b * smoothstep(rank - 0.038, rank + 0.038, coverage) * lerp(1, 0.18, fast);
beadMask *= 1 - 0.91 * recovery * wake * sweep * smoothstep(0.06, 0.28, rank);

float2 beadRadial = (beadData.x * 2 - 1) * cellY - (beadData.y * 2 - 1) * cellX;
float2 headRadial = side * headPos.x + dir * headPos.y;
float2 lens = -beadRadial * beadMask - headRadial * head * runVisible;
lens += side * clamp(-lane / headWidth, -1, 1) * trail * runVisible * lerp(0.14, 0.49, fast);
float3 localLens = Axis < 1.5 ? float3(0, lens) : (Axis < 2.5 ? float3(lens.y, 0, lens.x) : float3(lens, 0));
float3 viewLens = TransformWorldVectorToView(WSMultiplyVector(localLens, GetInstanceToWorld(Parameters)));
float2 clipScale = float2(1, -ResolvedView.ViewToClip[1][1] / ResolvedView.ViewToClip[0][0]);
float lensWeight = saturate(max(beadMask, head * runVisible) * 2.7) * focus;
// The lower half gathers the brighter sky. Keep this soft where there is no resolved detail to refract.
if (dot(paneUp, paneUp) < 0.1)
{
    float3 viewUp = WSMultiplyVector(ResolvedView.ViewUp, GetWorldToInstance(Parameters));
    paneUp = Axis < 1.5 ? viewUp.yz : (Axis < 2.5 ? viewUp.zx : viewUp.xy);
}
paneUp *= rsqrt(max(dot(paneUp, paneUp), 0.01));
float2 litSide = 1 - smoothstep(-0.56, 0.27, float2(dot(beadRadial, paneUp), dot(headRadial, paneUp)));
float2 body = focus * float2(beadMask, head * runVisible);
OutWater = dot(body, lerp(0.05, 0.54, 1 - litSide));
float track = trail * runVisible * focus;
OutGlint = dot(body, 0.064 * litSide) + 0.018 * track;
return float4(viewLens.xy * clipScale * (0.041 * focus), lensWeight, paneWet);
"""


def canopy_atlas(name, make_png, mipmaps):
    path = TEX + "/" + name
    version_tag = "CanopyAtlasVersion"
    texture = unreal.load_asset(path) if eal.does_asset_exist(path) else None
    if texture and eal.get_metadata_tag(texture, version_tag) == "1":
        return texture
    scratch = Path(__file__).resolve().parents[2] / "out" / "codex"
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as folder:
        file = Path(folder) / (name + ".png")
        file.write_bytes(make_png())
        task = unreal.AssetImportTask()
        task.set_editor_property("filename", str(file))
        task.set_editor_property("destination_path", TEX)
        task.set_editor_property("factory", unreal.TextureFactory())
        task.set_editor_property("automated", True)
        task.set_editor_property("replace_existing", True)
        task.set_editor_property("save", False)
        tools.import_asset_tasks([task])
    texture = unreal.load_asset(path)
    if not texture:
        raise RuntimeError(f"Cannot create {name}")
    texture.get_editor_property("asset_import_data").scripted_add_filename("", 0, "Generated by canopy_water.py")
    texture.set_editor_property("srgb", False)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
    texture.set_editor_property("mip_gen_settings",
                                unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE if mipmaps else unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    texture.set_editor_property("never_stream", True)
    eal.set_metadata_tag(texture, version_tag, "1")
    eal.save_loaded_asset(texture)
    return texture


def canopy_rain(g, scene_z, pixel_z):
    run = (g.node(unreal.MaterialExpressionVectorParameter, parameter_name="CanopyRun",
                  default_value=unreal.LinearColor(0, 0, 0, 0), use_custom_primitive_data=True,
                  primitive_data_index=28), "RGBA")
    shelter = (g.node(unreal.MaterialExpressionTextureObject, texture=Graph.canopy_shelter_rt, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), "")

    def atlas(name, make_png, mipmaps):
        return (g.node(unreal.MaterialExpressionTextureObject, texture=canopy_atlas(name, make_png, mipmaps),
                       sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), "")

    def weather(name, vector=False):
        return g.collection(name, vector=vector, of=Graph.weather_collection)

    f1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
    f4 = unreal.CustomMaterialOutputType.CMOT_FLOAT4
    lens_offset = g.custom(CANOPY_RAIN, f4, outputs=(("OutWater", f1), ("OutGlint", f1)),
                     Amount=weather("CanopyWetness"), Active=weather("ShelterActive"), Axis=g.primitive_scalar("CanopyAxis", 32, 0),
                     SceneZ=scene_z, PixelZ=pixel_z,
                     OriginHi=weather("ShelterOriginHi", True), OriginLo=weather("ShelterOriginLo", True),
                     Run=run, Clock=weather("WeatherTime"), Shelter=shelter,
                     Beads=atlas("T_SC_CanopyBeads", beads_png, True), Runs=atlas("T_SC_CanopyRuns", runs_png, False),
                     Right=weather("ShelterRight", True), Forward=weather("ShelterForward", True), Up=weather("ShelterUp", True),
                     Top=weather("ShelterTopOffset"), InvWidth=weather("ShelterInvWidth"), Bias=weather("ShelterBias"))
    return (lens_offset[0], "OutWater"), (lens_offset[0], "OutGlint"), lens_offset


def glass_master():
    """M_SC_Glass, the game's GlassPBR (viewer/verification/WP-U3b.md §14): a clear dielectric slab, albedo 0, F0 =
    SpecularColor, whose only colour is absorption through its height. The slab is a Substrate *simple volume*: UE
    evaluates it like the game does (GlassShared), refracting the view ray with the IOR of F0, taking Beer-Lambert
    transmittance along the refracted path and multiplying by (1 - Fresnel). TransmittanceToMFP converts the
    normal-incidence transmittance into the slab's mean free path. Any other sub-surface type has no transmittance
    in a translucent blend mode and draws the slab opaque. Coverage is 1: the authored Opacity is not read. Every
    glass map is read at the game's glassUV = baseUV * GlassTiling, v *= GlassVStretch. F0 takes the look's
    GlassReflectanceScale and GlassReflectanceFloor (defaults 1 and 0 = the game's value). The refraction look
    (glass_refraction, always on in the viewer's look) is the Refraction input of UE's distortion pass (2D offset): it moves
    the scene behind the glass and leaves the slab itself as the game's."""
    check_ported(GLASS_PORTED)
    g = Graph("M_SC_Glass", unreal.BlendMode.BLEND_TRANSLUCENT_COLORED_TRANSMITTANCE,
              unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    uv = glass_uv(g)
    g.last_uv = uv
    normal = (g.texture("NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv), "RGB")
    scene_z, pixel_z = (g.node(unreal.MaterialExpressionSceneDepth), ""), (g.node(unreal.MaterialExpressionPixelDepth), "")
    water, glint, lens_offset = canopy_rain(g, scene_z, pixel_z)
    f1, f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT1, unreal.CustomMaterialOutputType.CMOT_FLOAT3
    height, transmittance, height_map, use_height_map = glass_optics(g, uv)
    # Fresnel: the game's lerp(Reflectance, 1, Schlick) (F0 = SpecularColor, F90 = 1); under %THIN_FILM (UseThinFilm)
    # UE's thin-film node instead. The node is not an identity at zero thickness: it always adds the film's own
    # dielectric interface (IOR 1.44) and so raises a clear glass's F0 several-fold, which drew a milky reflection over
    # every canopy (WP-U3b.md section 14.8). It is therefore selected, not fed a zero thickness.
    # GlassReflectanceScale / GlassReflectanceFloor are viewer look values, not the game's (WP-U3b.md section 14.9):
    # F0 x scale, raised to the floor where the material reflects at all, clamped to 1, before the film selection; F90
    # stays 1. The master defaults (1, 0) are the game's reflectance; the builder sets the look's values
    # (USCViewerSettings) on every glass instance.
    raw_f0 = g.vector("SpecularColor", (0.04, 0.04, 0.04))
    f0 = g.custom(GLASS_REFLECTANCE_LOOK, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  F0=raw_f0, Scale=g.scalar("GlassReflectanceScale", 1.0),
                  Floor=g.scalar("GlassReflectanceFloor", 0.0))
    f90 = g.const3((1, 1, 1))
    film = g.node(unreal.MaterialExpressionSubstrateThinFilm)
    g.link(*normal, film, "Normal")
    g.link(*f0, film, "F0")
    g.link(*f90, film, "F90")
    g.link(*g.scalar("ThinFilmThickness", 0.0), film, "Thickness")
    use_film = g.scalar("UseThinFilm", 0.0)
    surface_f0 = g.lerp(f0, (film, "Specular Color"), use_film)
    surface_f0 = g.lerp(surface_f0, g.const3((0.027, 0.027, 0.027)), g.saturate(water))
    base_uv = g.uv(g.const(1.0))
    front, back, image_alpha, fresnel, path = pane_image(g, base_uv, normal, raw_f0, raw_f0, height)
    transmission = g.custom("return pow(T, Path);", f3, T=transmittance, Path=path)
    emissive = g.add(front, g.mul(back, g.mul(transmission, g.one_minus(fresnel))))
    sky = g.collection("WeatherSkyAmbient", vector=True, of=Graph.weather_collection)
    sky_luma = g.op(unreal.MaterialExpressionDotProduct, sky, g.const3((0.2126, 0.7152, 0.0722)))
    emissive = g.add(emissive, g.mul(sky_luma, glint))
    # EmissiveOpacity covers the background behind the glass. Convert the remaining fraction to normal incidence.
    remaining = g.one_minus(g.saturate(g.mul(image_alpha, g.scalar("ScreenImageOpacity", 0.0))))
    attenuation = g.custom("return pow(Remaining, rcp(Path));", f1, Remaining=remaining, Path=path)
    mfp = g.node(unreal.MaterialExpressionSubstrateTransmittanceToMFP)
    drop_transmittance = g.one_minus(g.mul(water, g.const(0.49)))
    g.link(*g.mul(g.mul(transmittance, attenuation), drop_transmittance), mfp, "TransmittanceColor")
    slab = g.slab(g.const3((0, 0, 0)), surface_f0,
                  g.lerp(f90, (film, "Edge Specular Color"), use_film), g.roughness("", uv), normal, emissive, (mfp, "MFP"),
                  front=False)
    slab.set_editor_property("sub_surface_type", unreal.MaterialSubSurfaceType.MSS_SIMPLE_VOLUME)
    colour, print_alpha, print_f0, print_smoothness = pane_print(g, base_uv)
    print_slab = g.slab(colour, print_f0, roughness=g.gloss_to_roughness(print_smoothness), emissive=front, front=False)
    layered = g.op(unreal.MaterialExpressionSubstrateHorizontalMixing, (slab, ""), (print_slab, ""), print_alpha,
                   names=("Background", "Foreground", "Mix"))
    coverage = g.custom(GLASS_COVERAGE, f1, HeightMap=height_map, UseHeightMap=use_height_map, Clip=g.scalar("GlassHeightClip", 0.0))
    g.weight(layered[0], coverage)
    # The refraction look: UE's distortion pass with the material's own 2D offset (GLASS_REFRACTION_OFFSET; WP-U3b.md section
    # 14.10), x the coverage (the pass writes the offset wherever the mesh is drawn, a clipped hole in the glass too). The glass
    # surface (After-DOF translucency) is composited after the distortion; a pane UE moves into standard translucency while depth
    # of field is on (behind the focus distance) is drawn into the scene colour first, so the distortion moves its own surface too
    # (WP-U3b.md section 14.10, limits).
    g.m.set_editor_property("refraction_method", unreal.RefractionMode.RM_2D_OFFSET)
    g.out(*g.mul(glass_refraction(g, normal, lens_offset, scene_z, pixel_z), g.mul(coverage, g.one_minus(print_alpha))), MP.MP_REFRACTION)
    return g.save()


def decal_surface(g, with_coverage=True, moving=False):
    """Shared decal inputs: POM (bump offset from height) UVs, TexSlot1 sample, coverage = alpha x Opacity.
    moving: the coordinate of all maps is scaled by UVTiling and slides by UVSpeed (turns of U and V per second, the diffuse slot's
    constant TexMod move and its tiling): the game applies the diffuse slot's matrix to the base coordinate, and Illum reads
    every map there."""
    base_uv = g.uv(g.scalar("Tiling", 1.0))
    if moving:
        def pair(name, value):
            v = g.node(unreal.MaterialExpressionVectorParameter, parameter_name=name, default_value=unreal.LinearColor(value, value, 0, 0), group="SC")
            return g.op(unreal.MaterialExpressionAppendVector, (v, "R"), (v, "G"))
        base_uv = g.add(g.mul(base_uv, pair("UVTiling", 1)), g.mul((g.node(unreal.MaterialExpressionTime), ""), pair("UVSpeed", 0)))
    height = (g.texture("HeightMap", g.black_linear, ST.SAMPLERTYPE_MASKS, base_uv), "R")
    bump = g.node(unreal.MaterialExpressionBumpOffset)
    g.link(*base_uv, bump, "Coordinate")
    g.link(*height, bump, "Height")
    g.link(*g.scalar("PomDisplacement", 0.0), bump, "HeightRatioInput")
    uv = (bump, "")
    g.last_uv = uv
    diffuse = g.texture("DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, uv)
    normal = (g.texture("NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv), "RGB")
    coverage = g.saturate(g.mul((diffuse, "A"), g.scalar("Opacity", 1.0))) if with_coverage else None
    return uv, diffuse, normal, coverage


def decal_master(name, colour):
    """Mesh decals rendered into the DBuffer (Substrate Convert-To-Decal: deferred-decal domain on the split
    non-Nanite mesh), so they modify the host under the decal's coverage instead of drawing their own surface.

    M_SC_MeshDecal writes colour (decal texture x colour x host tint), F0, roughness, normal and glow.
    M_SC_MeshDecal_Relief writes normal + roughness only: control-only POM / colourless decals never change
    the host's base colour, which is what produces the dark panel grooves.
    """
    g = Graph(name, unreal.BlendMode.BLEND_TRANSLUCENT)
    uv, diffuse, normal, coverage = decal_surface(g)
    if colour:
        base = g.mul(g.mul((diffuse, "RGB"), g.vector("DiffuseColor", (1, 1, 1))), g.vector("HostTint", (1, 1, 1)))
        # Stencil decals (%STENCIL_MAP, $TintPaletteDecal; STENCIL_DECAL): palettes.json decal red/green/blue chosen by the
        # stencil's distance fields, each x StencilDiffuseColor{,2,3}; coverage = the fields' alphas x StencilOpacity.
        check_ported(STENCIL_PORTED)
        stencil = g.texture("StencilMap", g.black_linear, ST.SAMPLERTYPE_MASKS, uv)
        c1, c2, c3 = (g.mul(g.vector(pal, (1, 1, 1)), g.vector(tint, (1, 1, 1)))
                      for pal, tint in (("DecalRed", "StencilTint1"), ("DecalGreen", "StencilTint2"), ("DecalBlue", "StencilTint3")))
        cut = g.custom(STENCIL_DECAL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, Dist=(stencil, "RGB"), Opacity=g.scalar("StencilOpacity", 1.0),
                       C1=c1, C2=c2, C3=c3)
        st_colour = g.op(unreal.MaterialExpressionComponentMask, cut, names=("",), r=True, g=True, b=True, a=False)
        st_cover = g.op(unreal.MaterialExpressionComponentMask, cut, names=("",), r=False, g=False, b=False, a=True)
        use = g.scalar("UseStencil", 0.0)
        base = g.lerp(base, st_colour, use)
        coverage = g.lerp(coverage, st_cover, use)
        f0 = g.mul(g.vector("SpecularColor", (0.04, 0.04, 0.04)),
                   (g.texture("SpecularMap", g.white, ST.SAMPLERTYPE_COLOR, uv), "RGB"))
        # MeshDecal.cfx dirt (WP-U2b): the decal's own attributes take the viewer dirt, AO 1. BlendTexture at baseTC x
        # WearTiling when exported (UseDirtBlendMap); without one the mask is DECAL_DIRT_MASK (viewer choice: the
        # game's default binding is not recoverable from the shader text). Vertex wear under %VERTCOLORS.
        blend_uv = g.uv(g.scalar("DirtBlendTiling", 1.0, "Dirt"))
        blend = g.lerp(g.const(DECAL_DIRT_MASK), (g.texture("DirtBlendMap", g.white_linear, ST.SAMPLERTYPE_MASKS, blend_uv, "Dirt"), "R"),
                       g.scalar("UseDirtBlendMap", 0.0, "Dirt"))
        vertex_wear = g.lerp(g.const(0.0), (g.node(unreal.MaterialExpressionVertexColor), "A"), g.scalar("UseVertexColors", 0.0, "Dirt"))
        smooth = g.smoothness("", uv)  # dirt works on smoothness (DIRT_GLOSS); converted with the game's mapping below
        g.last_uv = uv
        vertex_albedo, vertex_glow, vertex_alpha = g.vertex_illum()  # Illum decals' %VERTCOLORS (WP-U2c)
        glow = g.mul(g.glow(base, (diffuse, "A")), vertex_glow)
        base = g.mul(base, vertex_albedo)
        coverage = g.mul(coverage, vertex_alpha)
        base, f0, smooth, dirt = g.dirt(base, f0, smooth, blend, vertex_wear, g.const(1.0), object_space=False)
        albedo, rough, normal, snow = g.weather(g.conserve(base, f0), g.gloss_to_roughness(smooth), normal, snow_mask=True)
        slab = g.slab(albedo, f0, None, rough, normal, g.mul(glow, g.one_minus(dirt)), front=False)
    else:
        _, rough, normal, snow = g.weather(g.const3((0.5, 0.5, 0.5)), g.roughness("", uv), normal, snow_mask=True)
        slab = g.slab(None, None, None, rough, normal, front=False)
    decal = g.node(unreal.MaterialExpressionSubstrateConvertToDecal)
    g.link_any(slab, "", decal, ("DecalMaterial", "Decal Material"))
    g.link_any(*g.mul(coverage, g.one_minus(snow)), decal, ("Coverage",))
    g.out(decal, "", MP.MP_FRONT_MATERIAL)
    return g.save()


def projected_decal_master(channels):
    """Projected Decal uses one DBuffer pass for channels that share a blend factor."""
    g = Graph(f"M_SC_ProjectedDecal_{channels}", unreal.BlendMode.BLEND_TRANSLUCENT)
    g.m.set_editor_property("material_domain", unreal.MaterialDomain.MD_DEFERRED_DECAL)
    uv = (g.node(unreal.MaterialExpressionTextureCoordinate), "")
    color = g.texture("DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, uv)
    opacity = (g.texture("OpacityMap", g.white_linear, ST.SAMPLERTYPE_MASKS, uv), "R")
    normal = (g.node(unreal.MaterialExpressionSceneTexture,
                     scene_texture_id=unreal.SceneTextureId.PPI_WORLD_NORMAL), "Color")
    # Light Vector in the decal domain carries UV and normalized depth in the projected box.
    # Attenuation follows the game's Decal pass (StarBreaker docs/retirement/projector-composition.md).
    attenuation = g.custom("""
#if DECAL_PRIMITIVE && (PIXELSHADER || RAYCALLABLESHADER)
    float depth = saturate(abs(2.0 * ClipPosition.z - 1.0));
    float attenuation = 1.0 - pow(depth, Falloff);
    #if PIXELSHADER
        float facing = dot(Receiver.xyz, -normalize(ResolvedDecal.DecalToWorld[0].xyz));
        attenuation *= smoothstep(Angle, 1.0, facing);
    #endif
    return attenuation;
#else
    return 0.0;
#endif
""", unreal.CustomMaterialOutputType.CMOT_FLOAT1,
        ClipPosition=(g.node(unreal.MaterialExpressionLightVector), ""), Receiver=normal,
        Falloff=g.scalar("AlphaFalloff", 1.0), Angle=g.scalar("AngleFadeThreshold", 0.0))
    weight = g.mul(g.scalar("Opacity", 0.0), g.scalar("BlendFactor", 1.0))
    coverage = g.saturate(g.mul(g.mul((color, "A"), opacity), g.mul(weight, attenuation)))
    base = g.mul((color, "RGB"), g.vector("DiffuseColor", (1, 1, 1))) if channels & 1 else None
    decal_normal = None
    if channels & 2:
        # Projected DDNA uses green for U and red for V. The upload negates green.
        sample = g.texture("NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv)
        u = g.mul((sample, "G"), g.const(-1.0))
        uv_normal = g.op(unreal.MaterialExpressionAppendVector, u, (sample, "R"))
        decal_normal = g.op(unreal.MaterialExpressionAppendVector, uv_normal, (sample, "B"))
    if channels & 4:
        smoothness = g.mul(g.map_smoothness("SmoothnessMap", uv), g.scalar("GlossMult", 1.0))
        f0 = g.mul(g.vector("SpecularColor", (1, 1, 1)), (g.texture("SpecularMap", g.white, ST.SAMPLERTYPE_COLOR, uv), "RGB"))
        # DBuffer C needs a metallic value even for a gloss-only pass.
        metallic = g.custom("return Known >= 0.0 ? Known : F0RGBToMetallic(ReceiverF0);",
                            unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                            Known=g.scalar("ReceiverMetallic", -1.0), ReceiverF0=g.vector("ReceiverF0", (0, 0, 0)))
        # UE's DBuffer stores dielectric Specular, with F0 = 0.08 * Specular.
        specular = g.op(unreal.MaterialExpressionDotProduct, f0, g.const3((0.2126, 0.7152, 0.0722)))
        shading = g.node(unreal.MaterialExpressionSubstrateShadingModels)
        g.link(*metallic, shading, "Metallic")
        g.link(*g.gloss_to_roughness(smoothness), shading, "Roughness")
        g.link(*g.saturate(g.mul(specular, g.const(1.0 / 0.08))), shading, "Specular")
        if base:
            g.link_any(*base, shading, ("BaseColor", "Base Color"))
        if decal_normal:
            g.link(*decal_normal, shading, "Normal")
        # Keep the supplied metalness through Substrate's conversion back from F0 to DBuffer C.
        correction = g.node(unreal.MaterialExpressionSubstrateMetallicCorrection)
        g.link(shading, "", correction, "A")
        g.link(*metallic, correction, "Metallic")
        decal = g.node(unreal.MaterialExpressionSubstrateConvertToDecal)
        g.link_any(correction, "", decal, ("DecalMaterial", "Decal Material"))
        g.link(*coverage, decal, "Coverage")
        g.out(decal, "", MP.MP_FRONT_MATERIAL)
    else:
        g.out(*coverage, MP.MP_OPACITY)
        if base:
            g.out(*base, MP.MP_BASE_COLOR)
        if decal_normal:
            g.out(*decal_normal, MP.MP_NORMAL)
    return g.save()


def translucent_master():
    """M_SC_Translucent: lit translucent surface for faded / blended Illum (Opacity < 1, alpha_config blend):
    coverage = diffuse alpha x Opacity x vertex alpha through a Substrate weight. The glow is masked by that same coverage
    above AlphaGlowCutoff (Illum GetMaterialAttribs: alphaGlowMask of the finished opacity) and blended by it once more, so a
    surface of 1 % opacity adds a ten-thousandth of its glow. Such records are authored so: hangar fields have Glow 2 at 0.01.
    The light of the surroundings is blended by the opacity once (Reflectance_SingleColourBlend: colour and opacity apart)."""
    g = Graph("M_SC_Translucent", unreal.BlendMode.BLEND_TRANSLUCENT,
              unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    uv, diffuse, normal, coverage = decal_surface(g, moving=True)
    base = g.mul((diffuse, "RGB"), g.vector("DiffuseColor", (1, 1, 1)))
    f0 = g.mul(g.vector("SpecularColor", (0.04, 0.04, 0.04)),
               (g.texture("SpecularMap", g.white, ST.SAMPLERTYPE_COLOR, uv), "RGB"))
    vertex_albedo, vertex_glow, vertex_alpha = g.vertex_illum()  # Illum %VERTCOLORS (WP-U2c)
    coverage = g.mul(coverage, vertex_alpha)
    emissive = g.mul(g.glow(base, coverage, ramp=True), vertex_glow)
    base = g.mul(base, vertex_albedo)
    slab = g.slab(g.conserve(base, f0), f0, None, g.roughness("", uv), normal, emissive, front=False)
    g.weight(slab, coverage)
    return g.save()


def screen_master(translucent=False):
    """M_SC_Screen: the game's DisplayScreen face with a file or render target ($RenderToTexture, WP-I1): an opaque
    deferred surface in the game (alpha_config opacity 1), drawn as dark glass. Base colour = ScreenBackColor (the
    authored BackColour), F0 = SpecularColor with the look's glass reflectance (GlassReflectanceScale /
    GlassReflectanceFloor, as M_SC_Glass; here the floor applies to every screen: the face is the display's glass cover),
    roughness from the authored gloss, and the game's DisplayScreenPS emission (WP-I1 fix pass): ScreenImage graded by
    MonitorEffects_ApplyViewingAngle (SCREEN_VIEWING_ANGLE) x the image's alpha x EmissiveStrength (the builder's glow
    rule; GlassShared scales by the scalar glow, not the material's emissive colour)
    x the %DBA_GLOBAL display-brightness multiplier (SCREEN_DBA, from the fork's unclamped exposure,
    EyeAdaptationUnclamped) x transmittance. File images use GlassShared's per-pixel glass inputs, with a masked
    instance for height clipping. Render targets use ScreenTransmittance.
    ScreenImage is bound per panel instance (ui_bindings); the black default leaves an unbound screen (MFDs, lift
    buttons) as clean dark glass. The image is sampled at UV0 untiled through ScreenUVTransformX / Y (identity: the
    render target covers the face; a viewer-drawn target maps the face's UV window onto itself).
    The pixel grid and interference are omitted.
    With `translucent`: M_SC_Screen_Translucent, the same screen for a face whose data asks for partial coverage
    (authored Opacity < 1 or a blended alpha mode, e.g. a 0.6 `Flash` overlay): lit translucent, coverage = Opacity
    through a Substrate weight (as M_SC_Translucent), non-Nanite (the builder splits it into the conventional mesh)."""
    if translucent:
        g = Graph("M_SC_Screen_Translucent", unreal.BlendMode.BLEND_TRANSLUCENT,
                  unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    else:
        g = Graph("M_SC_Screen", unreal.BlendMode.BLEND_OPAQUE, nanite=True)
    uv = g.uv(g.const(1.0))
    surface_uv = uv
    if not translucent:
        static_image = g.scalar("ScreenStaticImage", 0.0)
        surface_uv = g.lerp(uv, glass_uv(g, pane_base_uv(g, uv)), static_image)
        height, transmittance, height_map, use_height_map = glass_optics(g, surface_uv)
        mask = g.custom(GLASS_COVERAGE, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                        HeightMap=height_map, UseHeightMap=use_height_map, Clip=g.scalar("GlassHeightClip", 0.0))
        g.out(*mask, MP.MP_OPACITY_MASK)
    normal = (g.texture("NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, surface_uv), "RGB")
    raw_f0 = g.vector("SpecularColor", (0.04, 0.04, 0.04))
    f0 = g.custom(SCREEN_REFLECTANCE_LOOK, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  F0=raw_f0, Scale=g.scalar("GlassReflectanceScale", 1.0),
                  Floor=g.scalar("GlassReflectanceFloor", 0.0))
    base = g.vector("ScreenBackColor", (0, 0, 0))
    colour, print_alpha, print_f0, print_smoothness = pane_print(g, uv)
    normal = g.lerp(normal, g.const3((0, 0, 1)), print_alpha)
    surface_f0 = g.lerp(f0, print_f0, print_alpha)
    smoothness = g.lerp(g.smoothness("", surface_uv), print_smoothness, print_alpha)
    front, back, _, _, path = pane_image(g, uv, normal, raw_f0, g.lerp(raw_f0, print_f0, print_alpha),
                                        g.const(1.0) if translucent else height)
    live_transmission = g.vector("ScreenTransmittance", (1, 1, 1))
    if translucent:
        transmission = g.custom("return lerp(T, pow(T, Path), StaticImage);", unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                                T=live_transmission, Path=path, StaticImage=g.scalar("ScreenStaticImage", 0.0))
    else:
        through_glass = g.custom("return pow(T, Path);", unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                                 T=transmittance, Path=path)
        transmission = g.lerp(live_transmission, through_glass, static_image)
    # DisplayScreenPS blends BackColour against GlassShared's premultiplied print and masks emission by print opacity.
    base = g.lerp(base, g.mul(colour, print_alpha), print_alpha)
    emissive = g.mul(g.mul(g.add(front, back), g.one_minus(print_alpha)), transmission)
    slab = g.slab(g.conserve(base, surface_f0), surface_f0, None, g.gloss_to_roughness(smoothness),
                  normal, emissive, front=not translucent)
    if translucent:
        g.weight(slab, g.saturate(g.scalar("Opacity", 1.0)))
    return g.save()


def unlit_master():
    """M_SC_Emissive_Unlit: additive emissive screens/holograms and forward glow cards
    (diffuse x colour x emissive x strength, optionally weighted by texture alpha)."""
    g = Graph("M_SC_Emissive_Unlit", unreal.BlendMode.BLEND_ADDITIVE)
    uv = g.uv(g.scalar("Tiling", 1.0))
    diffuse = g.texture("DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, uv)
    colour = g.mul(g.mul((diffuse, "RGB"), g.vector("DiffuseColor", (1, 1, 1))), g.vector("EmissiveColor", (1, 1, 1)))
    # Glow cards (forward-flag Illum): texture alpha weights the additive glow so soft gradients survive,
    # gated at AlphaGlowCutoff. Screens keep AlphaWeight = 0 (full image).
    alpha = (diffuse, "A")
    gate = g.saturate(g.mul(g.sub(alpha, g.scalar("AlphaGlowCutoff", 0.0)), g.const(1.0e4)))
    weight = g.lerp(g.const(1.0), g.mul(alpha, gate), g.scalar("AlphaWeight", 0.0))
    # Illum %VERTCOLORS on a glow card (WP-U2c): the glow mask and the blending opacity from the vertex colour.
    _, vertex_glow, vertex_alpha = g.vertex_illum()
    weight = g.mul(weight, vertex_alpha)
    unlit = g.node(unreal.MaterialExpressionSubstrateUnlitBSDF)
    g.link(*g.mul(g.mul(g.mul(colour, vertex_glow), g.scalar("EmissiveStrength", 0.0)), weight), unlit, "EmissiveColor")
    g.out(unlit, "", MP.MP_FRONT_MATERIAL)
    return g.save()


# Ping.cfx, the game's force fields and shields: light added to what lies behind, in two layers. Ring: how near the
# background is (within IntersectionRingSoftening metres). Rim: how grazing the view is; it fades out where the surface
# touches something (within the first metre). Each layer looks its amount up in a gradient, which turns the amount into
# contour lines, and shines only through its noise: three moving octaves, of which only the brightest lines pass (the
# eighth power). NoiseOctave0 / 1 are the tiling along U and V, not two octaves, NoiseSpeed0 / 1 likewise the speed.
# Written from the game's functions below; DepthOffset (a shift of the depth test) is left out.
PING_PORTED = {
    "PingPS": "cfb2daef65e2ed5975eead61fe14a958791cd3218dbe3c0d4e422f46517a0612",
    "ComputeDepthIntersection": "825d9fdc2e1259adb042c68de5ae9275e9b442cdc79dbc1ac5434d9a38e021ff",
    "ComputeRim": "ba11ae5e5df7dd300b19dd76e18cc34783088e06766e6f6f27e37240f1cff19f",
    "GenNoise": "6c902bd3d3d1f3926074c7d006e9615f35d6966b6c763682964244122235ad89",
}
PING = """float gap = max(SceneZ - SurfaceZ, 0.0) * 0.01;
float ring = saturate(1.0 - gap / max(RingSoftening, 1e-4));
float open = saturate(saturate(gap) / max(RimSoftening, 1e-4));
ring *= ring * IntersectionWeight;
open *= open * IntersectionWeight;
float facing = saturate(abs(dot(normalize(N), normalize(V))));
float rim = pow(max(1.0 - facing, 1e-5), OuterRimPower) * RimWeight + 0.1 * pow(max(facing, 1e-5), InnerRimPower);
rim *= RimWeight * open;
// Ours: a layer whose gradient is black here, as over most of the field, needs no lines and reads no noise.
float3 ringLight = Texture2DSample(RingGradient, View.SharedBilinearClampedSampler, float2(ring, open)).rgb * RingColour;
float3 rimLight = Texture2DSample(RimGradient, View.SharedBilinearClampedSampler, float2(rim, rim)).rgb * RimColour;
bool ringLit = any(ringLight > 0.0), rimLit = any(rimLight > 0.0);
float2 dx = DDX(UV) * Tiling.xy, dy = DDY(UV) * Tiling.xy;
float2 lines = 0.0;
[unroll] for (int i = 0; i < 3; ++i)
{
    bool fine = i == 1;
    float2 scale = fine ? float2(4.0, 2.0) : 1.0;
    float2 uv = UV * Tiling.xy * scale + (fine ? float2(0.4, 0.2) : float2(0.2, 0.7));
    uv += (fine ? Seconds : -Seconds) * Speed.xy * float2(1.0, 0.2 * i);
    float2 n = 0.0;
    [branch] if (ringLit) n.x = Texture2DSampleGrad(RingNoise, RingNoiseSampler, uv + 0.05 * lines.x, dx * scale, dy * scale).r;
    [branch] if (rimLit) n.y = Texture2DSampleGrad(RimNoise, RimNoiseSampler, uv + 0.05 * lines.y, dx * scale, dy * scale).r;
    n = saturate(2.0 * n - 1.0);
    n *= n; n *= n; n *= n;
    lines += n;
}
return (ringLight * lines.x + rimLight * lines.y) * Colour * Strength;"""


def ping_master():
    """M_SC_Ping: Ping.cfx surfaces (PING), additive, unlit and two-sided: a force field is seen from both sides.
    The gradients are white by default: a material without the ring's gradient (Glow_Walkway_Pulse) has no other light."""
    check_ported(PING_PORTED)
    g = Graph("M_SC_Ping", unreal.BlendMode.BLEND_ADDITIVE, two_sided=True)

    def picture(name, default, sampler):
        return (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name=name, texture=default,
                       sampler_type=sampler, group="SC"), "")

    def pair(u, v):
        return g.op(unreal.MaterialExpressionAppendVector, g.scalar(u, 1.0), g.scalar(v, 1.0))

    light = g.custom(PING, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                     UV=(g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), ""),
                     Seconds=(g.node(unreal.MaterialExpressionTime), ""),
                     SceneZ=(g.node(unreal.MaterialExpressionSceneDepth), ""), SurfaceZ=(g.node(unreal.MaterialExpressionPixelDepth), ""),
                     N=(g.node(unreal.MaterialExpressionVertexNormalWS), ""), V=(g.node(unreal.MaterialExpressionCameraVectorWS), ""),
                     RingNoise=picture("DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR),
                     RimNoise=picture("RimNoiseMap", g.black, ST.SAMPLERTYPE_COLOR),
                     RingGradient=picture("RingGradientMap", g.white_linear, ST.SAMPLERTYPE_MASKS),
                     RimGradient=picture("RimGradientMap", g.white_linear, ST.SAMPLERTYPE_MASKS),
                     Tiling=pair("NoiseOctave0", "NoiseOctave1"), Speed=pair("NoiseSpeed0", "NoiseSpeed1"),
                     RingColour=g.vector("DiffuseColor", (1, 1, 1)), RimColour=g.vector("SpecularColor", (1, 1, 1)),
                     Colour=g.vector("EmissiveColor", (1, 1, 1)), Strength=g.scalar("EmissiveStrength", 0.0),
                     RimWeight=g.scalar("RimWeight", 1.0), OuterRimPower=g.scalar("OuterRimPower", 1.0),
                     InnerRimPower=g.scalar("InnerRimPower", 1.0), IntersectionWeight=g.scalar("IntersectionWeight", 1.0),
                     RingSoftening=g.scalar("IntersectionRingSoftening", 1.0), RimSoftening=g.scalar("IntersectionRimSoftening", 1.0))
    unlit = g.node(unreal.MaterialExpressionSubstrateUnlitBSDF)
    g.link(*light, unlit, "EmissiveColor")
    g.out(unlit, "", MP.MP_FRONT_MATERIAL)
    return g.save()


# Flipbook sample of the particle masters (WP-K4c). The sprite's two frames (Niagara's SubImageIndex: UV0 the current,
# UV1 the next, Blend between them when the renderer blends sub-images) are read at the frame-local coordinate, which
# is optionally mirrored per particle (CryEngine RandomFlipU / RandomFlipV, from Niagara's MaterialRandom) and
# advected by a flow-vector flipbook of the same layout (CryEngine FlowTexture x FlowMapIntensity: the standard
# motion-vector frame blend, each frame pushed along its flow toward the blend point). GlowGamma > 0 replaces the
# texture with CryEngine's procedural lens-flare glow, (1 - r)^gamma on the unit disc. FlowStrength is in frame units.
# Each frame is sampled clamp-to-transparent (see the comment in the loop).
PARTICLE_SAMPLE = """float2 N = max(float2(FramesU, FramesV), 1.0);
float w, h;
Tex.GetDimensions(w, h);
float2 cellPx = float2(w, h) / N;
bool fu = FlipU > 0.5 && frac(Rand * 13.17) >= 0.5;
bool fv = FlipV > 0.5 && frac(Rand * 71.31) >= 0.5;
float2 uvs[2] = { UV0, UV1 };
float4 c[2];
float2 firstLocal = 0.5;
[unroll] for (int i = 0; i < 2; ++i)
{
    float2 cell = min(floor(uvs[i] * N), N - 1.0);
    float2 local = uvs[i] * N - cell;
    if (fu) local.x = 1.0 - local.x;
    if (fv) local.y = 1.0 - local.y;
    if (i == 0) firstLocal = local;
    // A frame is clamped to its own texels (half a texel in) and fades to 0 over its outermost texel: no bleed from
    // the neighbouring frame or, through wrap addressing, the opposite edge, and no lit quad border where a texture's
    // edge texels keep a little alpha (a 1 px rectangle at high EmissiveLighting).
    float2 edge = min(local, 1.0 - local) * cellPx;
    float edgeMask = saturate(min(edge.x, edge.y));
    local = clamp(local, 0.5 / cellPx, 1.0 - 0.5 / cellPx);
    float2 uv = (cell + local) / N;
    float2 flow = (Texture2DSample(Flow, FlowSampler, uv).rg * 2.0 - 1.0) * float2(fu ? -1.0 : 1.0, fv ? -1.0 : 1.0);
    float push = (i == 0 ? -Blend : 1.0 - Blend) * FlowStrength;
    c[i] = Texture2DSample(Tex, TexSampler, clamp(uv + flow * push / N, cell / N, (cell + 1.0) / N));
    c[i].a *= edgeMask;
}
float4 s = lerp(c[0], c[1], Blend);
if (GlowGamma > 0.0)
    s = float4(1.0, 1.0, 1.0, pow(saturate(1.0 - length(firstLocal * 2.0 - 1.0)), GlowGamma));
return s;"""


def particle_sample(g):
    """The flipbook sample (PARTICLE_SAMPLE) of a particle master: float4 colour and alpha."""
    sub = g.node(unreal.MaterialExpressionParticleSubUVProperties)
    tex = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="SpriteTexture", texture=g.white,
                  sampler_type=ST.SAMPLERTYPE_COLOR, group="SC"), "")
    flow = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="FlowTexture", texture=g.white_linear,
                   sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR, group="SC"), "")
    return g.custom(PARTICLE_SAMPLE, unreal.CustomMaterialOutputType.CMOT_FLOAT4, Tex=tex, Flow=flow,
                    UV0=(sub, "TextureCoordinate0"), UV1=(sub, "TextureCoordinate1"), Blend=(sub, "Blend"),
                    Rand=(g.node(unreal.MaterialExpressionParticleRandom), ""),
                    FramesU=g.scalar("FramesU", 1.0), FramesV=g.scalar("FramesV", 1.0),
                    FlipU=g.scalar("FlipU", 0.0), FlipV=g.scalar("FlipV", 0.0),
                    FlowStrength=g.scalar("FlowStrength", 0.0), GlowGamma=g.scalar("GlowGamma", 0.0))


def soft_fade(g):
    """Soft particles (CryEngine SoftParticle): opacity fades to 0 where the sprite meets scene depth over SoftFade cm
    (0: off)."""
    distance = g.scalar("SoftFade", 0.0)
    fade = g.node(unreal.MaterialExpressionDepthFade)
    g.link(*g.const(1.0), fade, "Opacity")
    g.link(*g.op(unreal.MaterialExpressionMax, distance, g.const(0.01)), fade, "FadeDistance")
    return g.lerp(g.const(1.0), (fade, ""), g.saturate(g.mul(distance, g.const(1.0e4))))


def particle_usages(g):
    for usage in ("used_with_niagara_sprites", "used_with_niagara_ribbons", "used_with_niagara_mesh_particles"):
        g.m.set_editor_property(usage, True)  # a standalone session cannot add the usage at run time


def particle_master(name, blend):
    """M_SC_Particle_Additive / _Translucent: the game's particle sprites (WP-K4c), unlit. Flipbook sample
    (particle_sample: frames, flow, flips, procedural glow) x particle colour x Dynamic Parameter 0 (the effect's
    EmitterStrength scales per channel, written by SCFxBuild; 1 when unused); EmissiveScale carries the scene unit of
    EmissiveLighting. Additive: weighted by texture alpha (AlphaWeight 1), particle alpha, DP alpha and the soft fade.
    Translucent: coverage = the same product."""
    g = Graph(name, blend)
    particle_usages(g)
    sample = particle_sample(g)
    particle = g.node(unreal.MaterialExpressionParticleColor)
    dp = g.node(unreal.MaterialExpressionDynamicParameter, default_value=unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
    rgb = g.op(unreal.MaterialExpressionComponentMask, sample, names=("",), r=True, g=True, b=True, a=False)
    a = g.op(unreal.MaterialExpressionComponentMask, sample, names=("",), r=False, g=False, b=False, a=True)
    # The strength scales are polynomials through the game's strengths (SCFxBuild): never below 0 between them.
    dp_rgb = g.op(unreal.MaterialExpressionMax, (dp, "RGB"), g.const(0.0))
    dp_a = g.op(unreal.MaterialExpressionMax, g.op(unreal.MaterialExpressionComponentMask, (dp, "RGBA"), names=("",),
                                                  r=False, g=False, b=False, a=True), g.const(0.0))
    colour = g.mul(g.mul(g.mul(rgb, (particle, "RGB")), dp_rgb), g.scalar("EmissiveScale", 1.0))
    # CryEngine AlphaErosion (Dynamic Parameter 1 X = the erosion over the particle's age, 0 when unused): texture alpha
    # below the threshold is cut, the rest rescaled to 0..1, so low-alpha skirts dissolve first.
    erosion = g.op(unreal.MaterialExpressionComponentMask,
                   (g.node(unreal.MaterialExpressionDynamicParameter, parameter_index=1,
                           default_value=unreal.LinearColor(0.0, 0.0, 0.0, 0.0)), "RGBA"),
                   names=("",), r=True, g=False, b=False, a=False)
    a = g.custom("return saturate((A - E) / max(1.0 - E, 1e-3));", unreal.CustomMaterialOutputType.CMOT_FLOAT1, A=a, E=erosion)
    alpha = g.mul(g.mul(g.mul(g.lerp(g.const(1.0), a, g.scalar("AlphaWeight", 1.0)), (particle, "A")), dp_a), soft_fade(g))
    unlit = g.node(unreal.MaterialExpressionSubstrateUnlitBSDF)
    if blend == unreal.BlendMode.BLEND_ADDITIVE:
        g.link(*g.mul(colour, alpha), unlit, "EmissiveColor")
        g.out(unlit, "", MP.MP_FRONT_MATERIAL)
    else:
        g.link(*colour, unlit, "EmissiveColor")
        g.weight(unlit, alpha)
    return g.save()


# Screen-space refraction of a distortion sprite (CryEngine Refraction / NormalTexture emitters): a tangent-space normal
# from NormalTexture when the emitter has one, else the sprite's own alpha as a lens (the normal tilts outward along
# the alpha gradient's disc). Strength follows Refraction.Strength x particle alpha x soft fade.
DISTORTION_NORMAL = """float2 p = UV * 2.0 - 1.0;
float3 lens = normalize(float3(p * Mask, 1.0));
float3 n = UseNormalMap > 0.5 ? Texture2DSample(NormalTex, NormalTexSampler, UV).xyz * 2.0 - 1.0 : lens;
return normalize(lerp(float3(0, 0, 1), n, saturate(Amount)));"""


def distortion_master():
    """M_SC_Particle_Distortion: unlit, fully transmissive translucent sprite that only bends the scene behind it
    (refraction by pixel-normal offset; Refraction input = 1 + RefractionStrength x coverage, an IOR-like offset)."""
    g = Graph("M_SC_Particle_Distortion", unreal.BlendMode.BLEND_TRANSLUCENT)
    particle_usages(g)
    g.m.set_editor_property("refraction_method", unreal.RefractionMode.RM_PIXEL_NORMAL_OFFSET)
    # Distortion is accumulated for translucency rendered before depth of field only: UE's default pass for a new
    # translucent material (After DOF, separate translucency) skips the distortion pass, so nothing would bend.
    g.m.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    sample = particle_sample(g)
    particle = g.node(unreal.MaterialExpressionParticleColor)
    a = g.op(unreal.MaterialExpressionComponentMask, sample, names=("",), r=False, g=False, b=False, a=True)
    coverage = g.mul(g.mul(a, (particle, "A")), soft_fade(g))
    uv = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
    normal_tex = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="NormalTexture", texture=g.flat_normal,
                         sampler_type=ST.SAMPLERTYPE_NORMAL, group="SC"), "")
    normal = g.custom(DISTORTION_NORMAL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, UV=uv, Mask=a, NormalTex=normal_tex,
                      UseNormalMap=g.scalar("UseNormalMap", 0.0), Amount=coverage)
    unlit = g.node(unreal.MaterialExpressionSubstrateUnlitBSDF)
    g.link(*g.const3((0.0, 0.0, 0.0)), unlit, "EmissiveColor")
    g.link(*g.const3((1.0, 1.0, 1.0)), unlit, "TransmittanceColor")
    # The Substrate Unlit BSDF takes a world-space normal (CompileWithDefaultNormalWS): a tangent-space normal fed as is
    # tilts the whole quad by one constant offset (a shifted rectangle, no lens).
    normal = g.op(unreal.MaterialExpressionTransform, normal, names=("Input",),
                  transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
                  transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    g.link(*normal, unlit, "Normal")
    # Coverage through a Substrate weight (refraction coverage is accounted for): the refracted scene blends in by the
    # sprite's coverage instead of replacing the scene across the whole quad; pixels without coverage are discarded.
    g.weight(unlit, g.custom("clip(C - 1e-3); return C;", unreal.CustomMaterialOutputType.CMOT_FLOAT1, C=coverage))
    g.out(*g.add(g.const(1.0), g.mul(g.scalar("RefractionStrength", 0.0), coverage)), MP.MP_REFRACTION)
    return g.save()


# ---- Plants, rocks and ground (WP-W6). The rules follow the game's Vegetation.cfx, Organic.cfx, ModificatorVT.cfi and
# layerLib.cfi of 5.0; the code is ours. Coordinates come from UV0 and the vertex channels, never from the world.
# The most that wind may move a vertex, cm: Nanite widens every cluster's bounds by it. Enough for the most flexible trees
# in a wind of about 6 m/s; a stronger wind needs more.
WIND_REACH = 100.0
# MPC_SCWind until something sets it: a light breeze (our look, not a value of the game's). XYZ direction, W speed in m/s.
WIND_DEFAULT = (0.8, 0.6, 0.0, 4.0)
# The game's names (Wind_*, its spelling) and its shaders' defaults.
WIND_PARAMETERS = dict(AssetFlexibiliy=1.0, AssetScale=5.0, AssetScale2=2.5, AssetInertia=0.0, PivotRotationInfluence=1.0,
                       AssetNoiseFreq=1.0, AssetNoiseIntensity=1.0, DetailWindResponse=0.0)
# Bend: a push along the wind (a steady part and three waves) and a sway across it, times a lever that grows with the square
# of the flexibility; the distance to the pivot is kept, so a stem bends instead of stretching. Flutter: small fast waves.
# A vertex with neither flexibility nor flutter, as at a stem's foot, stays where it is, and so does everything in still air.
WIND = """float speed = clamp(Speed, 0.0, 30.0);
float2 air = Direction.xy * rsqrt(max(dot(Direction.xy, Direction.xy), 1e-6));
float3 along = float3(air, 0), across = float3(-air.y, air.x, 0);
float3 p = Position * 0.01;
float t = Time * (0.875 + 0.25 * PhaseY);
float phase = 6.28319 * PhaseX + 3.14159 * Phase - AssetInertia * Flexibility;
float rate = 10.0 - AssetScale;
float3 wave = sin(t * rate * float3(1.0, 1.57, AssetScale2) + phase * float3(1.0, 1.3, 1.7));
float push = 0.2 * AssetFlexibiliy * speed;
float lever = 1.0 + 0.025 * speed * AssetFlexibiliy * Flexibility * Flexibility;
lever *= lever;
lever *= lever - 1.0;
float3 bent = p + lever * push * (along * (0.3 * speed + dot(wave, 1.0)) + across * sin(0.7 * rate * t + 2.0 * phase));
float reach = length(p);
bent = lerp(bent, bent * (reach / max(length(bent), 1e-4)), PivotRotationInfluence);
float gust = saturate(speed) * lerp(max(speed, 2.0), max(1.0, 10.0 * pow(speed * 0.1, 0.75)), DetailWindResponse);
float3 fast = sin(6.28319 * (Time * AssetNoiseFreq * float3(1.975, 0.793, 0.75) + PhaseX + Phase * float3(1.0, 1.0, 0.5)
                             + dot(p, float3(0.7, 0.7, 0.7))));
// Bound phase-driven strain to 10%: both the spatial gradient and the three-axis wave derivative
// can reach sqrt(3). The material only supplies the short motion of each leaf.
float flutterReach = min(0.025 * Flutter * AssetNoiseIntensity * gust, 0.10 / (6.28319 * 0.7 * 3.0));
bent += fast * flutterReach;
return (bent - p) * 100.0;"""
# The colour table: column = season, upper half the healthy rows, lower half the dying ones; the index map's G picks the row.
# Half a texel of its 256 stays free at every edge, so neither the halves nor the table's ends run into each other.
LOOKUP = """const float edge = 1.0 / 257.0;
float2 cell = float2(clamp(Season, edge, 1.0 - edge), clamp(Row * 0.5, edge, 0.5 - edge));
return lerp(UV.xyxy, float4(cell, cell + float2(0.0, 0.5)), Use);"""
# The engine turns a slab's normal on back faces; the game turns only its Z, and that only with FlipBackfaceNormals.
LEAF_NORMAL = "return float3(N.xy * Side, lerp(N.z * Side, N.z, saturate(Flip)));"
# Overlay in square-root space; A is neutral at half grey (sRGB 0.5).
OVERLAY = """const float middle = 0.46265;
float3 a = sqrt(max(A, 0.0)), b = sqrt(max(B, 0.0));
float3 c = select(a < middle, a * b / middle, 1.0 - (1.0 - a) * (1.0 - b) / (1.0 - middle));
return c * c;"""
HALF_GREY = (0.21404, 0.21404, 0.21404)
# Shares of the four layers. With the height blend each layer covers a band about its height (the map's R; half the band's
# width from G and the falloff), scaled and shifted by its parameters; the masks lift layers 2 to 4. The highest bands win
# (HeightBlendMode 1) or the lowest (0), softly where they overlap. Without it the masks cover: 4 over 3 over 2 over 1.
LAYER_SHARES = """float3 lift = Mask + Vertex;
float4 cover = float4(1, saturate(Mask) * Used.yzw);
cover.z *= 1 - cover.w;
cover.y *= 1 - cover.w - cover.z;
cover.x = 1 - cover.w - cover.z - cover.y;
float4 h = float4(H1.r, H2.r, H3.r, H4.r);
float4 r = min(0.5 * float4(H1.g, H2.g, H3.g, H4.g) + 0.25 * Falloff, min(1 - h, h));
h = ((h - 0.5) * Scale + Bias + float4(0, lift)) * (HeightBlendMode > 0.5 ? 1 : -1);
r = max(r * Scale, 1e-3);
h = lerp(-1000, h, Used);
float4 low = h - r, high = h + r;
float bottom = max(max(low.x, low.y), max(low.z, low.w));
float4 over = max(high - bottom, 0);
float4 share = over * saturate(over / (2 * r)) * Used;
share /= max(dot(share, 1), 1e-6);
return lerp(cover, share, UseHeightBlend);"""
GROUND_MACRO = """struct TileNoise {
    float corner(int2 p, int cells) {
        if (cells > 0) p = (p % cells + cells) % cells;
        uint h = (uint)p.x * 1597334677u ^ (uint)p.y * 3812015801u;
        return (((h ^ (h >> 16)) * 0x7feb352du) >> 16) / 65535.0;
    }
    float value(float2 uv, int cells) {
        int2 p = (int2)floor(uv);
        float2 t = smoothstep(0, 1, frac(uv));
        return lerp(lerp(corner(p, cells), corner(p + int2(1, 0), cells), t.x),
                    lerp(corner(p + int2(0, 1), cells), corner(p + int2(1, 1), cells), t.x), t.y);
    }
};
TileNoise noise;
float fine = noise.value(UV / 3.2, (int)round(Wrap / 3.2));
float medium = noise.value((UV + 53) / 32, (int)round(Wrap / 32));
float broad = noise.value(UV / Macro, (int)round(Wrap / Macro));
return float4(0.84 + 0.16 * medium + 0.16 * broad,
              0.17 * fine + 0.24 * medium + 0.18 * broad - 0.295, medium, broad);"""

def part(g, value, channel):
    return g.op(unreal.MaterialExpressionComponentMask, value, names=("",), **{c: c == channel for c in "rgba"})


# Our look for the blade's oscillation. The steady lean uses the authored gust separately.
LEAF_FLUTTER_LOOK_GAIN = 0.62
LEAF_TURN = """if (Encoded < .5 || Speed <= 0 || Fade <= 0) return Vector;
float id = round(Encoded) - 1;
float blade = fmod(id, 32);
float place = fmod(floor(id / 32), 8) / 8;
float phase = frac(blade * .61803399);
float sizeRate = lerp(2, 5, floor(id / 256) / 7);
float rate = round(8 * clamp(sizeRate * lerp(.7, 1.3, frac(blade * .414214)) * NoiseFreq, 2, 5)) / 8;
float gust = .68 + .32 * sin(6.2831853 * (Time * .5 + place));
float breeze = smoothstep(lerp(2.4, 4.8, phase), 6, Speed);
float mixSpeed = saturate((Speed - 6) / 4);
float sizeGain = lerp(1, .80, floor(id / 256) / 7);
float gain = breeze * gust * sizeGain * clamp(NoiseIntensity, 0, 1.35);
float3 w = Time * float3(rate, round(rate * 6) / 8, round(rate * 5) / 8) + phase * float3(1, 1.73, 2.19);
float3 a = LookGain * gain * radians(lerp(float3(25, 10, 5), float3(45, 20, 10), mixSpeed)) * sin(6.2831853 * w);
a.y -= gain * radians(3 + 3 * mixSpeed) * Air.x;
a.z += gain * radians(2) * Air.y;
a *= Fade;
float3 s, c;
sincos(a, s, c);
float3 v = float3(Vector.x, c.x * Vector.y - s.x * Vector.z, s.x * Vector.y + c.x * Vector.z);
v = float3(c.y * v.x + s.y * v.z, v.y, -s.y * v.x + c.y * v.z);
return float3(c.z * v.x - s.z * v.y, s.z * v.x + c.z * v.y, v.z);"""


def vegetation_master(rigid_leaves=False, patch=False):
    """M_SC_Vegetation: leaves and grass, and parts of other families that bend in the wind (no table, no transmission).

    Colour = the table (DiffuseMap with UseColorLookup) at the instance's season and the row of ColorIndexMap, dying to healthy
    by the instance's health, x the index map's brightness; without a table DiffuseMap is a plain picture. Lit through the
    leaf from behind: Substrate's two-sided wrap, whose light is SubsurfaceMap R x TransmittanceColorMultiplier x albedo.
    """
    name = "M_SC_Vegetation_Patch" if patch else "M_SC_Vegetation_LeafTurn" if rigid_leaves else "M_SC_Vegetation"
    g = Graph(name,
              unreal.BlendMode.BLEND_OPAQUE, nanite=True)
    if rigid_leaves:
        g.m.set_editor_property("two_sided", True)
    g.foliage()
    uv = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
    use = g.scalar("UseColorLookup", 0.0, "Colour")
    index = g.texture("ColorIndexMap", g.white_linear, ST.SAMPLERTYPE_MASKS, uv, "Colour")
    cells = g.custom(LOOKUP, unreal.CustomMaterialOutputType.CMOT_FLOAT4, UV=uv, Row=(index, "G"), Use=use,
                     Season=g.instance(1, g.scalar("Season", 0.5, "Colour")))
    # The table is read at its first mip: its cells are no picture. The gradients of a plain one are UV0's.
    smooth_uv = g.one_minus(use)
    ddx, ddy = (g.mul(g.op(cls, uv, names=("",)), smooth_uv) for cls in (unreal.MaterialExpressionDDX, unreal.MaterialExpressionDDY))
    rows = []
    for x, y in ("rg", "ba"):
        e = g.texture("DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR,
                      g.op(unreal.MaterialExpressionComponentMask, cells, names=("",), **{c: c in (x, y) for c in "rgba"}), "Colour")
        e.set_editor_property("mip_value_mode", unreal.TextureMipValueMode.TMVM_DERIVATIVE)
        g.link(*ddx, e, "DDX(UVs)")
        g.link(*ddy, e, "DDY(UVs)")
        rows.append(e)
    healthy, dying = rows
    health = g.saturate(g.instance(0, g.scalar("Health", 1.0, "Colour")))
    base_a = g.lerp((dying, "A"), (healthy, "A"), health)
    albedo = g.mul(g.lerp((dying, "RGB"), (healthy, "RGB"), health), g.vector("DiffuseColor", (1, 1, 1)))
    albedo = g.mul(albedo, g.lerp(g.const(1.0), (index, "B"), use))
    coverage = g.lerp(base_a, (index, "A"), use)
    smooth = g.mul(g.smoothness("", uv), g.lerp(g.const(1.0), base_a, use))
    f0 = g.vector("SpecularColor", (0.04, 0.04, 0.04))
    detail_n, detail_c, detail_g = g.detail(
        "DetailMap", g.mul(uv, g.scalar("DetailTilingMultiplier", 1.0, "Detail")), g.scalar("DetailBumpScale", 0.0, "Detail"),
        g.scalar("DetailDiffuseScale", 0.0, "Detail"), g.scalar("DetailGlossScale", 0.0, "Detail"), "Detail")
    normal = g.detail_normal((g.texture("NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, uv), "RGB"), detail_n)
    if rigid_leaves:
        air = g.collection("Wind", of=Graph.wind_collection)
        speed = g.op(unreal.MaterialExpressionComponentMask, air, names=("",), r=False, g=False, b=False, a=True)
        direction = g.op(unreal.MaterialExpressionComponentMask, air, names=("",), r=True, g=True, b=True, a=False)
        encoded, depth_in_blade = g.channels(3)
        turn = dict(Encoded=encoded, Speed=speed, Air=g.transform(direction, "WORLD", "TANGENT"),
                    Time=(g.node(unreal.MaterialExpressionTime), ""),
                    LookGain=g.scalar("LeafFlutterLookGain", LEAF_FLUTTER_LOOK_GAIN, "Wind"),
                    NoiseFreq=g.scalar("Wind_AssetNoiseFreq", 1.0, "Wind"),
                    NoiseIntensity=g.scalar("Wind_AssetNoiseIntensity", 1.0, "Wind"))
        # Reflections remain visible farther than individual leaf silhouettes.
        glint = g.custom("return saturate((6000 - Depth) / 3000);", unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                         Depth=(g.node(unreal.MaterialExpressionPixelDepth), ""))
        normal = g.custom(LEAF_TURN, unreal.CustomMaterialOutputType.CMOT_FLOAT3, Vector=normal, Fade=glint, **turn)
        along, across = g.channels(2)
        arm = g.op(unreal.MaterialExpressionAppendVector,
                   g.op(unreal.MaterialExpressionAppendVector, along, across), depth_in_blade)
        rotated = g.custom(LEAF_TURN, unreal.CustomMaterialOutputType.CMOT_FLOAT3, Vector=arm, Fade=g.const(1), **turn)
        offset = g.transform(g.sub(rotated, arm), "TANGENT", "WORLD")
        if patch:
            # The leaf arm is in mesh centimetres and scatter instances are uniformly scaled.
            instance_axis = g.transform(g.const3((1., 0., 0.)), "INSTANCE", "WORLD")
            scale = g.op(unreal.MaterialExpressionLength, instance_axis, names=("",))
            world_arm = g.mul(g.transform(arm, "TANGENT", "WORLD"), scale)
            hinge = g.custom("return Encoded >= .5 ? Arm : 0;", unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                             Encoded=encoded, Arm=g.transform(world_arm, "WORLD", "INSTANCE"))
            offset = g.add(g.mul(offset, scale), g.wind(patch=True, hinge=hinge))
        g.out(*offset, MP.MP_WORLD_POSITION_OFFSET)
    normal = g.custom(LEAF_NORMAL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, N=normal,
                      Side=(g.node(unreal.MaterialExpressionTwoSidedSign), ""), Flip=g.scalar("FlipBackfaceNormals", 0.0))
    lit = g.saturate(g.mul(albedo, detail_c))
    smooth = g.saturate(g.mul(smooth, detail_g))
    # The vertices' ambient occlusion darkens the colour, from VertexAOFadeInDistance metres on.
    if rigid_leaves:
        ao = (g.node(unreal.MaterialExpressionVertexColor), "A")
    else:
        _, ao = g.channels(3)
    near = g.custom("return Apply * saturate(Depth * 0.01 / max(Fade, 1e-3));", unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                    Depth=(g.node(unreal.MaterialExpressionPixelDepth), ""), Apply=g.scalar("ApplyVertexAO", 0.0, "Vertex"),
                    Fade=g.scalar("VertexAOFadeInDistance", 0.0, "Vertex"))
    lit = g.mul(lit, g.lerp(g.const(1.0), ao, near))
    mask = g.texture("SubsurfaceMap", g.white_linear, ST.SAMPLERTYPE_MASKS, uv, "Transmission")
    through = g.mul(g.mul(lit, g.vector("TransmittanceColorMultiplier", (1, 1, 1), "Transmission")), g.const(2.0))
    through = g.mul(g.saturate(through), g.mul((mask, "R"), g.scalar("UseTransmission", 0.0, "Transmission")))
    mfp = g.node(unreal.MaterialExpressionSubstrateTransmittanceToMFP)
    g.link_any(*through, mfp, ("TransmittanceColor", "Transmittance Color", ""))
    # Glow: the colour x Emissive x the authored strength where alpha passes AlphaGlowCutoff, and under UseGlowMask x the mask's G.
    gate = g.saturate(g.mul(g.sub(base_a, g.scalar("AlphaGlowCutoff", 0.0)), g.const(1.0e4)))
    glow = g.mul(g.mul(g.mul(albedo, g.vector("EmissiveColor", (0, 0, 0))), g.scalar("EmissiveStrength", 0.0)),
                 g.mul(gate, g.lerp(g.const(1.0), (mask, "G"), g.scalar("UseGlowMask", 0.0))))
    lit, rough, normal = g.weather(g.conserve(lit, f0), g.gloss_to_roughness(smooth), normal, exterior_gated=False)
    slab = g.slab(lit, f0, None, rough, normal, glow, (mfp, "MFP"))
    slab.set_editor_property("sub_surface_type", unreal.MaterialSubSurfaceType.MSS_TWO_SIDED_WRAP)
    g.out(*g.add(g.sub(coverage, g.scalar("AlphaTest", 0.0)), g.const(0.5)), MP.MP_OPACITY_MASK)
    if not rigid_leaves:
        g.wind()
    return g.save()


def organic_master(name, plant):
    """M_SC_Organic (rocks) / M_SC_Organic_Wind (bark that bends with its leaves; a rock pays nothing for the wind).

    Four layers, Layer1 to Layer4 as the game counts them, by LAYER_SHARES. Under PlanetDriven a layer's picture is a neutral
    one laid over its tint, which goes to BedrockColor or GroundColor by the layer's TerrainBlendAmount where UsePlanetColors
    says that the two are known; without them the authored tint stays. Then the whole body's normal and smoothness and
    its overlay, both fading with the vertices' alpha (of a plant: its displacement mask) under VertexColorHeightBlend."""
    g = Graph(name, unreal.BlendMode.BLEND_OPAQUE, nanite=True)
    g.foliage()
    uv = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
    vertex = g.node(unreal.MaterialExpressionVertexColor)
    by_vertex = g.scalar("VertexColorHeightBlend", 0.0, "Vertex")
    lift = (vertex, "RGB") if not plant else g.mul((vertex, "RGB"), g.const3((1, 1, 0)))
    fade = g.lerp(g.const(1.0), (vertex, "B" if plant else "A"), by_vertex)
    # WorldSpaceLayerTiling: the layers keep their size in the world whatever the instance's scale.
    scale = g.op(unreal.MaterialExpressionDistance, g.transform(g.const3((0, 0, 1)), "INSTANCE", "WORLD"), g.const3((0, 0, 0)))
    layer_uv = g.mul(uv, g.lerp(g.const(1.0), scale, g.scalar("WorldSpaceLayerTiling", 0.0)))
    planet, known = g.scalar("PlanetDriven", 0.0, "Planet"), g.scalar("UsePlanetColors", 0.0, "Planet")
    bedrock, ground = (g.vector(n, HALF_GREY, "Planet") for n in ("BedrockColor", "GroundColor"))
    layers, heights = [], {}
    for i in range(1, LAYERS + 1):
        p = f"Layer{i}"
        tc = g.mul(layer_uv, g.scalar(p + "Tiling", 1.0, p))
        picture = (g.texture(p + "DiffuseMap", g.white, ST.SAMPLERTYPE_COLOR, tc, p), "RGB")
        tint = g.vector(p + "Tint", (1, 1, 1), p)
        terrain = g.lerp(bedrock, ground, g.scalar(p + "_UseGroundLUT", 0.0, p))
        over = g.custom(OVERLAY, unreal.CustomMaterialOutputType.CMOT_FLOAT3, A=picture,
                        B=g.lerp(tint, terrain, g.mul(known, g.scalar(p + "_TerrainBlendAmount", 0.0, p))))
        detail_n, detail_c, detail_g = g.detail(p + "DetailMap", g.mul(tc, g.scalar(p + "DetailTiling", 1.0, p)),
                                                *(g.scalar(p + "Detail" + n, 0.0, p) for n in ("Bump", "Diffuse", "Gloss")), p)
        albedo = g.saturate(g.mul(g.lerp(g.mul(picture, tint), over, planet), detail_c))
        layers.append(dict(
            albedo=albedo, f0=g.vector(p + "Specular", (0.04, 0.04, 0.04), p),
            normal=g.detail_normal((g.texture(p + "NormalGlossMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, tc, p), "RGB"), detail_n),
            smoothness=g.saturate(g.mul(g.smoothness(p, tc), detail_g))))
        height = g.texture(p + "HeightMap", g.grey_linear, ST.SAMPLERTYPE_MASKS, tc, p)
        heights[f"H{i}"] = g.op(unreal.MaterialExpressionAppendVector, (height, "R"), (height, "G"))
    mask = g.mul((g.texture("BlendMaskMap", g.white_linear, ST.SAMPLERTYPE_MASKS, uv), "RGB"), g.scalar("UseBlendMask", 0.0))
    # Layers 1 to 4 in X to W.
    four = lambda n, default: (g.vector(n, default, "Layers")[0], "RGBA")
    shares = g.custom(LAYER_SHARES, unreal.CustomMaterialOutputType.CMOT_FLOAT4, **heights, Mask=mask, Vertex=g.mul(lift, by_vertex),
                      Used=four("LayersUsed", (1, 0, 0, 0)), Bias=four("LayerHeightBias", (0, 0, 0, 0)),
                      Scale=four("LayerHeightScale", (1, 1, 1, 1)), Falloff=four("LayerFalloff", (0, 0, 0, 0)),
                      HeightBlendMode=g.scalar("HeightBlendMode", 1.0), UseHeightBlend=g.scalar("UseHeightBlend", 0.0))
    result = {}
    for layer, channel in zip(layers, "rgba"):
        share = part(g, shares, channel)
        for key, value in layer.items():
            value = g.mul(value, share)
            result[key] = g.add(result[key], value) if key in result else value
    macro_uv = g.mul(uv, g.scalar("MacroTiling", 1.0, "Macro"))
    macro = (g.texture("MacroNormalMap", g.flat_normal, ST.SAMPLERTYPE_NORMAL, macro_uv, "Macro"), "RGB")
    normal = g.detail_normal(g.lerp(g.const3((0, 0, 1)), macro, fade), g.reconstruct_z(result["normal"]))
    macro_gloss = g.lerp(g.const(0.5), g.map_smoothness("MacroSmoothnessMap", macro_uv, "Macro"), fade)
    smooth = g.mul(result["smoothness"], g.lerp(g.const(1.0), macro_gloss, g.scalar("UseMacroGloss", 0.0, "Macro")))
    overlay = (g.texture("MacroOverlayMap", g.white, ST.SAMPLERTYPE_COLOR, macro_uv, "Macro"), "RGB")
    overlay = g.lerp(g.const3(HALF_GREY), overlay, g.mul(fade, g.scalar("UseMacroOverlay", 0.0, "Macro")))
    albedo = g.custom(OVERLAY, unreal.CustomMaterialOutputType.CMOT_FLOAT3, A=overlay, B=result["albedo"])
    albedo, rough, normal = g.weather(g.conserve(albedo, result["f0"]), g.gloss_to_roughness(smooth), normal, exterior_gated=False)
    g.slab(albedo, result["f0"], None, rough, normal)
    if plant:
        g.wind()
    return g.save()


def planet_face_function():
    path = ROOT + "/MF_SC_PlanetFace"
    if ONLY and eal.does_asset_exist(path):
        return unreal.load_asset(path)
    function = tools.create_asset("MF_SC_PlanetFace", ROOT, unreal.MaterialFunction, unreal.MaterialFunctionFactoryNew())
    create = lambda cls, x, y=0: mel.create_material_expression_in_function(function, cls, x, y)

    def connect(source, target, pin=""):
        if not mel.connect_material_expressions(source, "", target, pin):
            raise RuntimeError(f"Cannot connect {target.get_class().get_name()} in the planet face lookup")

    def custom(code, kind, x, y, **inputs):
        node = create(unreal.MaterialExpressionCustom, x, y)
        node.set_editor_property("code", code)
        node.set_editor_property("output_type", kind)
        pins = []
        for name in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", name)
            pins.append(pin)
        node.set_editor_property("inputs", pins)
        for name, source in inputs.items():
            connect(source, node, name)
        return node

    position = create(unreal.MaterialExpressionFunctionInput, -800)
    position.set_editor_property("input_name", "Position")
    position.set_editor_property("input_type", unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3)
    direction = create(unreal.MaterialExpressionNormalize, -600)
    connect(position, direction)
    f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
    f4 = unreal.CustomMaterialOutputType.CMOT_FLOAT4
    frame = custom(FACE_FRAME, f4, -400, 0, Direction=direction)
    lookup = custom(FACE, f3, 0, 0, Frame=frame)
    # Material derivatives carry the analytic gradients into Nanite compute shaders.
    dx = create(unreal.MaterialExpressionDDX, -400, 200)
    dy = create(unreal.MaterialExpressionDDY, -400, 360)
    connect(direction, dx)
    connect(direction, dy)
    gradients = custom(FACE_GRADIENTS, f4, 0, 220, DX=dx, DY=dy, Frame=frame)
    zero = create(unreal.MaterialExpressionConstant, 320, 570)
    for name, row, channels in (("UVFace", 0, ""), ("UVdx", 220, "rg"), ("UVdy", 420, "ba")):
        source = lookup
        if channels:
            pair = create(unreal.MaterialExpressionComponentMask, 320, row)
            for channel in "rgba":
                pair.set_editor_property(channel, channel in channels)
            connect(gradients, pair)
            # The array sampler's derivative pins take three components, including a zero slice derivative.
            source = create(unreal.MaterialExpressionAppendVector, 520, row)
            connect(pair, source, "A")
            connect(zero, source, "B")
        output = create(unreal.MaterialExpressionFunctionOutput, 720, row)
        output.set_editor_property("output_name", name)
        connect(source, output)
    mel.update_material_function(function)
    eal.save_loaded_asset(function)
    return function


def ground_array(name, source, compression=None, srgb=None):
    path = TEX + "/" + name
    if eal.does_asset_exist(path):
        texture = unreal.load_asset(path)
    else:
        unreal.SystemLibrary.execute_console_command(None, "r.AllowTexture2DArrayCreation 1")
        factory = unreal.Texture2DArrayFactory()
        texture = tools.create_asset(name, TEX, unreal.Texture2DArray, factory)
        if not texture:
            raise RuntimeError(f"Cannot create {name}")
        texture.set_editor_property("source_textures", [source])
    texture.set_editor_property(
        "compression_settings",
        compression if compression is not None else unreal.TextureCompressionSettings.TC_BC7,
    )
    if srgb is not None:
        texture.set_editor_property("srgb", srgb)
    eal.save_loaded_asset(texture)
    return texture


def planet_mid_ground(g, world, distance, up, world_normal, weights, shore_wet):
    f1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
    f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
    path = TEX + "/T_SC_GroundReliefDefault"
    fallback = unreal.load_asset(path) if eal.does_asset_exist(path) else None
    if not fallback:
        fallback = tools.create_asset("T_SC_GroundReliefDefault", TEX, unreal.VolumeTexture, unreal.VolumeTextureFactory())
        fallback.set_editor_property("srgb", False)
        eal.save_loaded_asset(fallback)
    relief = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="GroundRelief",
                     texture=fallback, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR, group="Planet"), "")
    rock = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="GroundRockDetail",
                   texture=g.grey_linear, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR, group="Planet"), "")
    translated = (g.node(unreal.MaterialExpressionWorldPosition, world_position_shader_offset=
                         unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE), "")
    dx, dy = [g.op(cls, translated, names=("",)) for cls in
              (unreal.MaterialExpressionDDX, unreal.MaterialExpressionDDY)]
    sun = (g.node(unreal.MaterialExpressionSkyAtmosphereLightDirection), "")
    return g.custom(MID_GROUND, f1, outputs=(("OutGradient", f3),
                                            ("OutWeights", unreal.CustomMaterialOutputType.CMOT_FLOAT4)),
                    Position=world, DX=dx, DY=dy, Distance=distance, Up=up, Normal=world_normal, Sun=sun,
                    Weights=weights, ShoreWet=shore_wet, Relief=relief, RockDetail=rock)


def shore_primitive_vector(g, name, index):
    parts = [g.primitive_scalar(name + channel, index + i, 0.0, "Sea") for i, channel in enumerate("XYZ")]
    append = unreal.MaterialExpressionAppendVector
    return g.op(append, g.op(append, parts[0], parts[1]), parts[2])


def shore_patch_inputs(g):
    chart = g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="ShoreExposure", texture=g.white_linear,
                   sampler_type=ST.SAMPLERTYPE_MASKS, group="Sea")
    return dict(ShoreChart=(chart, ""), ShorePatchSide=g.scalar("ShorePatchSide", 0.0, "Sea"),
                ShorePatchStep=g.scalar("ShorePatchStepM", 4.0, "Sea"),
                ShoreInfluence=g.scalar("ShoreChartInfluence", 0.0, "Sea"),
                ShorePatchCell=g.vector("ShorePatchCell", (0.0, 0.0, 0.0), "Sea"),
                ShorePatchOffset=g.vector("ShorePatchOffset", (0.0, 0.0, 0.0), "Sea"),
                ShorePatchX=g.vector("ShorePatchX", (1.0, 0.0, 0.0), "Sea"),
                ShorePatchY=g.vector("ShorePatchY", (0.0, 1.0, 0.0), "Sea"))


def ground_master():
    """M_SC_Ground (WP-W10 PR 1): up to 32 ground layers packed into 3 Texture2DArrays (GroundColorArray BC1 sRGB,
    GroundNormalArray BC5, GroundSmoothHeightArray BC5 R=smooth G=height) + GroundMediumNormalArray + shared 2D
    PF_FloatRGBA tile atlas (GroundLayerAtlas). Alternating-row periodic triangle stochastic tiling replaces
    the 13 m quarter-turn patch grid; real branches + explicit SampleGrad keep reads <=10 typical, <=19 max."""
    g = Graph("M_SC_Ground", unreal.BlendMode.BLEND_OPAQUE, nanite=True)
    uv0 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
    vertex = g.node(unreal.MaterialExpressionVertexColor)
    f1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
    f2 = unreal.CustomMaterialOutputType.CMOT_FLOAT2
    f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
    f4 = unreal.CustomMaterialOutputType.CMOT_FLOAT4
    world = (g.node(unreal.MaterialExpressionWorldPosition), "")
    distance = g.op(unreal.MaterialExpressionDistance, world, (g.node(unreal.MaterialExpressionCameraPositionWS), ""))
    join = lambda a, b: g.op(unreal.MaterialExpressionAppendVector, a, b)

    def ground_choice(parameter, enabled, disabled):
        node = g.node(unreal.MaterialExpressionStaticSwitchParameter, parameter_name=parameter, default_value=False)
        g.link_any(*enabled, node, ("True", "A"))
        g.link_any(*disabled, node, ("False", "B"))
        return (node, "")

    def planet_value(planet, valley):
        return ground_choice("PlanetGround", planet, valley)

    vertex_weights = join((vertex, "RGB"), (vertex, "A"))
    wrap = planet_value(g.scalar("GroundWrapM", 0.0, "Planet"), g.const(0.0))
    macro_length = planet_value(g.scalar("GroundMacroM", 235.0, "Planet"), g.const(235.0))
    offset = join(g.primitive_scalar("GroundOffsetX", 0, 0.0, "Planet"),
                  g.primitive_scalar("GroundOffsetY", 1, 0.0, "Planet"))
    raw_uv = g.add(uv0, offset)

    def wrap_uv(raw, original):
        return g.custom("if (Period <= 0) return Original;\n" + WRAP, f2, P=raw, Period=wrap, Original=original)

    uv = planet_value(wrap_uv(raw_uv, raw_uv), raw_uv)

    def gradients(source):
        return [g.op(cls, source, names=("",)) for cls in (unreal.MaterialExpressionDDX, unreal.MaterialExpressionDDY)]

    dx, dy = gradients(uv0)
    detail = g.custom("return 1.0 - smoothstep(5000.0, 30000.0, D);", f1, D=distance)
    grain = g.custom("return lerp(0.32, 1.0, 1.0 - smoothstep(4000.0, 35000.0, D));", f1, D=distance)
    macro = g.custom(GROUND_MACRO, f4, UV=uv, Wrap=wrap, Macro=macro_length)

    planet_up = g.normalize(world)
    up = planet_value(planet_up, g.const3((0.0, 0.0, 1.0)))
    lookup = g.node(unreal.MaterialExpressionMaterialFunctionCall)
    lookup.set_material_function(planet_face_function())
    g.link(*planet_up, lookup, "Position")
    face = (lookup, "UVFace")
    local = (g.node(unreal.MaterialExpressionLocalPosition), "")
    delta = g.transform(local, "LOCAL", "WORLD")
    radius = g.op(unreal.MaterialExpressionLength, world, names=("",))
    radial = g.custom("""
        return (2 * R * dot(Delta, Up) - dot(Delta, Delta)) / (R + length(R * Up - Delta)) * 0.01;
        """, f1, R=radius, Delta=delta, Up=planet_up)
    planet_z = g.add(radial, g.primitive_scalar("GroundOffsetZ", 2, 0.0, "Planet"))
    valley_z = g.mul(part(g, world, "b"), g.const(0.01))
    z = planet_value(planet_z, valley_z)
    dzx, dzy = gradients(z)
    world_normal = (g.node(unreal.MaterialExpressionVertexNormalWS), "")
    planet_rock_w = g.custom(ROCK_AXES, f3, Face=part(g, face, "b"), Up=planet_up, N=world_normal)
    valley_rock_w = g.custom("float3 w = pow(abs(N), 6); return w / max(dot(w, 1), 1e-6);", f3, N=world_normal)
    rock_weights = planet_value(planet_rock_w, valley_rock_w)

    # Packed Texture2DArray parameters + shared PF_FloatRGBA tile layer atlas.
    smooth_height_default = default_texture("T_SC_SmoothHeightDefault", (0, 128, 0, 255), False,
                                            unreal.TextureCompressionSettings.TC_NORMALMAP)
    color_arr = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="GroundColorArray",
                        texture=ground_array("T_SC_GroundColorDefault", g.white, unreal.TextureCompressionSettings.TC_DEFAULT, True),
                        sampler_type=ST.SAMPLERTYPE_COLOR, group="Layers"), "")
    normal_arr = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="GroundNormalArray",
                         texture=ground_array("T_SC_GroundNormalDefault", g.flat_normal, unreal.TextureCompressionSettings.TC_NORMALMAP, False),
                         sampler_type=ST.SAMPLERTYPE_NORMAL, group="Layers"), "")
    sh_arr = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="GroundSmoothHeightArray",
                     texture=ground_array("T_SC_GroundSmoothHeightDefault", smooth_height_default, unreal.TextureCompressionSettings.TC_NORMALMAP, False),
                     sampler_type=ST.SAMPLERTYPE_NORMAL, group="Layers"), "")
    med_arr = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="GroundMediumNormalArray",
                      texture=ground_array("T_SC_GroundMediumNormalDefault", g.flat_normal, unreal.TextureCompressionSettings.TC_NORMALMAP, False),
                      sampler_type=ST.SAMPLERTYPE_NORMAL, group="Layers"), "")
    atlas_tex = (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="GroundLayerAtlas",
                        texture=g.black_linear, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR, group="Layers"), "")

    layer_inputs = {}
    for k in range(8):
        lt = g.node(unreal.MaterialExpressionVectorParameter, parameter_name=f"LayerTile{k}",
                    default_value=unreal.LinearColor(4.0, 4.0, 4.0, 4.0), group="Layers")
        lf = g.node(unreal.MaterialExpressionVectorParameter, parameter_name=f"LayerFlags{k}",
                    default_value=unreal.LinearColor(0.0, 0.0, 0.0, 0.0), group="Layers")
        layer_inputs[f"LT{k}"] = (lt, "RGBA")
        layer_inputs[f"LF{k}"] = (lf, "RGBA")

    sampled = g.custom(
        GROUND_SAMPLE, f4,
        outputs=(("OutNormal", f3), ("OutRoleW", f4)),
        UV0=uv0, UV=uv, RawUV=raw_uv, DX=dx, DY=dy, Z=z, DZX=dzx, DZY=dzy,
        Wrap=wrap, D=distance, Detail=detail, Grain=grain, Breakup=part(g, macro, "g"),
        VertexW=vertex_weights,
        WorldNormal=world_normal, Up=up, RockAxesW=rock_weights,
        Atlas=atlas_tex,
        AtlasSlot=g.primitive_scalar("GroundAtlasSlot", 3, 0.0, "Layers"),
        TileStepM=g.primitive_scalar("GroundTileStepM", 4, 1.0, "Layers"),
        TileQuads=g.primitive_scalar("GroundTileQuads", 5, 64.0, "Layers"),
        CoarseEdges=g.primitive_scalar("GroundCoarseEdges", 6, 0.0, "Layers"),
        AtlasCols=g.scalar("GroundAtlasCols", 1.0, "Layers"),
        AtlasPostSide=g.scalar("GroundAtlasPostSide", 65.0, "Layers"),
        MediumStrength=g.scalar("MediumNormalStrength", 0.0, "Layers"),
        MediumTileM=g.scalar("MediumNormalTileM", 96.0, "Layers"),
        ColorArray=color_arr, NormalArray=normal_arr,
        SmoothHeightArray=sh_arr, MediumNormalArray=med_arr,
        **layer_inputs,
    )
    out_light = part(g, sampled, "r")
    out_stone = g.saturate(part(g, sampled, "g"))
    out_smooth = part(g, sampled, "b")
    out_normal = (sampled[0], "OutNormal")
    out_role_w = (sampled[0], "OutRoleW")

    f0 = g.const3((0.04, 0.04, 0.04))  # Substrate's default: a kit names no reflectance of the ground
    ground = g.vector("GroundColor", (0.083, 0.072, 0.058), "Ground")
    cover = g.vector("CoverColor", (0.071, 0.078, 0.045), "Ground")
    litter = g.vector("LitterColor", (0.083, 0.072, 0.058), "Ground")
    mask = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=1), "")
    use_cover = g.scalar("UseCoverWeights", 0.0, "Ground")
    cover_fade = g.custom("return smoothstep(2500, 8500, D);", f1, D=distance)
    core = g.custom("""
        return smoothstep(0, 8, Half - max(abs(UV.x), abs(UV.y)));
        """, f1, UV=uv, Half=g.scalar("CoreHalfM", 256.0, "Ground"))
    litter_weight = g.mul(use_cover, part(g, mask, "g"))
    forest_bed = planet_value(g.const(0.0), g.mul(litter_weight, g.mul(core, g.one_minus(cover_fade))))
    colour = g.lerp(ground, g.vector("BedrockColor", (0.19, 0.182, 0.17), "Ground"), out_stone)
    colour = g.lerp(colour, litter, g.add(g.mul(litter_weight, cover_fade), forest_bed))
    colour = g.lerp(colour, cover, g.mul(g.mul(use_cover, part(g, mask, "r")), cover_fade))
    colour = g.mul(colour, g.lerp(g.const(1.0), g.const(0.65), forest_bed))
    climate = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=2), "")
    shore_cpd = SEA_CONSTANTS["ground_shore_cpd"]
    shore_x = shore_primitive_vector(g, "ShoreTileAxisX", shore_cpd + 7)
    shore_y = shore_primitive_vector(g, "ShoreTileAxisY", shore_cpd + 10)
    shore_uv = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=3), "")
    shore_wind = g.scalar("ShoreWindMps", 0.0, "Sea")
    shore_film = g.custom("""
        OutPosition = 0.0;
        OutUp = 0.0;
        [branch] if (ShoreOn <= 0.0 || Shore.x > 0.08 || Shore.x < -1.35 || Shore.y < 0.002 || Distance > 130000.0)
            return 0.0;
        float pixelM = max(length(Dx), length(Dy));
        int3 origin = int3(round(TileCell));
        float3 p = TileOffset + (Local.x * TileX + Local.y * TileY + Local.z * cross(TileX, TileY)) / 25600.0;
        float3 up = normalize(float3(origin) + p);
        p += up * ((Shore.x - BiasM) / 256.0);
        float3 fromPatch = 256.0 * (float3(origin - int3(round(ShorePatchCell))) + p - ShorePatchOffset);
        float exposure = SCShoreExposure(ShoreChart, ShoreChartSampler, fromPatch, ShorePatchX, ShorePatchY,
            ShorePatchSide, ShorePatchStep, ShoreInfluence);
        float drive = SCShoreDrive(exposure);
        OutPosition = SCShorePosition(origin, p);
        OutUp = up;
        FSCWetBeach s = SCShoreWetBeach(Shore.x, Shore.y, OutPosition,
            Seconds, Wind * drive, Height * drive, pixelM, BiasM);
        float fade = 1.0 - smoothstep(450.0, 1300.0, Distance * 0.01);
        float wet = s.Wet * fade;
        float edge = wet * (1.0 - smoothstep(0.001, 0.008, s.FilmEdgeM));
        float rim = s.Rim * fade;
        return float3(wet, edge, rim);
        """, f3, outputs=(("OutPosition", f3), ("OutUp", f3)), Distance=distance,
        Local=local, Dx=dx, Dy=dy, BiasM=g.const(SEA_CONSTANTS["surface_bias_m"]),
        TileCell=shore_primitive_vector(g, "ShoreTileCell", shore_cpd + 1),
        TileOffset=shore_primitive_vector(g, "ShoreTileOffset", shore_cpd + 4),
        TileX=shore_x, TileY=shore_y, Shore=shore_uv,
        ShoreOn=g.primitive_scalar("SeaShoreTile", shore_cpd, 0.0, "Sea"), Seconds=g.scalar("ShoreSeconds", 0.0, "Sea"),
        Wind=shore_wind, Height=g.scalar("ShoreWaveHeightM", 0.0, "Sea"),
        **shore_patch_inputs(g))
    shore_film[0].set_editor_property("include_file_paths", [SEA_SHORE_INCLUDE])
    mid = planet_mid_ground(g, world, distance, planet_up, world_normal, out_role_w, part(g, shore_film, "r"))
    palette = {name.replace("_", " ").title().replace(" ", ""): g.const3(PALETTE[name])
               for name in ("soil", "scree", "rock", "sand", "dry_cover", "wet_cover", "litter", "snow")}
    weights = ground_choice("GroundPaletteOnly", out_role_w, (mid[0], "OutWeights"))
    near = g.custom(NEAR_COLOUR, f3, Weights=weights, Painted=out_role_w, Cover=mask,
                    Climate=climate, **palette)
    colour = g.mul(planet_value(near, colour), part(g, macro, "r"))
    albedo = g.lerp(colour, g.custom(OVERLAY, f3, A=out_light, B=colour), grain)
    # The game adds the picture's roughness to the layer's, both as GGX alpha, the square of ours.
    fine = g.gloss_to_roughness(g.lerp(g.const(0.0), out_smooth, detail))
    rough = g.sqrt(g.saturate(g.add(g.mul(fine, fine), g.scalar("Roughness", 0.8, "Ground"))))
    rough = g.lerp(rough, g.const(1.0), forest_bed)
    # The woodland floor fills the gaps between distant trees and the woods beyond them.
    use_canopy = planet_value(g.const(0.0), g.scalar("UseCanopyWeights", 0.0, "Ground"))
    canopy = g.mul(use_canopy, part(g, climate, "r"))
    far_ground = g.custom("""
        float DistanceM = DistanceCm * 0.01;
        return smoothstep(90000.0, 230400.0, min(DistanceM * DistanceM, dot(UV, UV)));
        """, f1, DistanceCm=distance, UV=uv)
    has_colour = g.scalar("UseCrownColour", 0.0, "Ground")
    mean_crown = g.lerp(cover, g.vector("MeanCrownColour", (0.0, 0.0, 0.0), "Ground"), has_colour)
    groups = part(g, macro, "b")
    canopy_mix = g.custom("""
        float Broken = Field + (Groups - 0.5) * 0.24 * saturate(Field * 6.0);
        return Far * smoothstep(0.015, 0.58, Broken);
        """, f1, Field=canopy, Groups=groups, Far=far_ground)
    shade = g.lerp(g.const(0.48), g.const(0.71), groups)
    albedo = g.lerp(albedo, g.mul(mean_crown, shade), canopy_mix)
    rough = g.lerp(rough, g.const(0.96), canopy_mix)
    normal = g.custom("""
        float2 xy = N.xy * Boost;
        return float3(xy, sqrt(max(1e-6, 1.0 - min(dot(xy, xy), 0.9999))));
        """, f3, N=out_normal, Boost=g.lerp(g.const(1.0), g.const(1.6), forest_bed))
    normal = g.lerp(normal, g.const3((0.0, 0.0, 1.0)), g.mul(canopy_mix, g.const(0.6)))
    gradient = g.transform((mid[0], "OutGradient"), "WORLD", "TANGENT")
    albedo = planet_value(g.mul(albedo, mid), albedo)
    normal = planet_value(g.custom("return N - float3(G.xy, 0);", f3, N=normal, G=gradient), normal)

    def orbit_map(parameter, fallback, sampler):
        node = g.node(unreal.MaterialExpressionTextureSampleParameter2DArray, parameter_name=parameter,
                      texture=fallback, sampler_type=sampler, group="Planet",
                      mip_value_mode=unreal.TextureMipValueMode.TMVM_DERIVATIVE)
        g.link(*face, node, "UVs")
        g.link(lookup, "UVdx", node, "DDX(UVs)")
        g.link(lookup, "UVdy", node, "DDY(UVs)")
        return (node, "RGB")

    body_albedo = orbit_map("BodyAlbedo", ground_array("T_SC_GroundBodyDefault", g.white), ST.SAMPLERTYPE_COLOR)
    body_normal = orbit_map("BodyNormal", ground_array("T_SC_GroundBodyNormalDefault", g.grey_linear), ST.SAMPLERTYPE_LINEAR_COLOR)
    body_normal = g.normalize(g.sub(g.mul(body_normal, g.const(2.0)), g.const(1.0)))
    body_normal = g.transform(body_normal, "WORLD", "TANGENT")
    fade = g.custom("return smoothstep(Start, End, D * 0.01);", f1, D=distance,
                    Start=g.scalar("BodyFadeStartM", 150000.0, "Planet"), End=g.scalar("BodyFadeEndM", 300000.0, "Planet"))
    albedo = ground_choice("PlanetBody", g.lerp(albedo, body_albedo, fade), albedo)
    normal = ground_choice("PlanetBody", g.normalize(g.lerp(normal, body_normal, fade)),
                           planet_value(g.normalize(normal), normal))
    albedo = ground_choice("GroundPaletteOnly", g.mul(near, part(g, macro, "r")), albedo)
    rough = ground_choice("GroundPaletteOnly", g.const(0.76), rough)
    normal = ground_choice("GroundPaletteOnly", g.const3((0.0, 0.0, 1.0)), normal)
    albedo, rough, normal = g.weather(g.conserve(albedo, f0), rough, normal, exterior_gated=False)
    shore = g.custom("""
        OutRough = Rough;
        OutNormal = Normal;
        OutLight = 0.0;
        float wet = Wet.x, edge = Wet.y, rim = Wet.z;
        [branch] if (wet <= 0.0 && rim <= 0.0) return Dry;
        float pixelM = max(length(Dx), length(Dy));
        OutRough = lerp(lerp(Rough, SCShoreWetRoughness, wet), 0.75, rim);
        OutNormal = normalize(lerp(Normal, float3(0, 0, 1), edge));
        float3 sediment = SCShoreSediment(Layers, Soil, Scree, Rock, Sand) * SCShoreWetTint * 0.96;
        float3 saturatedSand = Dry * lerp(1.0, SCShoreWetTint, wet);
        float3 sand = lerp(saturatedSand, sediment, edge);
        float shoreDetail = smoothstep(0.45, 2.3, Wind) * (1.0 - smoothstep(48.0, 88.0, Distance * 0.01));
        float3 foamAlbedo = 0.61;
        float sandDetail = shoreDetail * SCShoreGroundDetail(Shore.x, Shore.y, wet);
        [branch] if (sandDetail > 0.0 && pixelM < 0.12)
            sand *= lerp(1.0, SCShoreSand(at, Shore.x, Shore.y, 1.0, pixelM), Layers.w * sandDetail);
        float reliefDetail = shoreDetail * SCShoreGroundFoamDetail(pixelM) * smoothstep(0.010, 0.020, rim);
        [branch] if (reliefDetail > 0.0)
        {
            float rank = SCShoreFilmRank(Film, FilmSampler, at, up, SCShoreFilmMip(pixelM), 0.0);
            FSCShoreFoamRelief relief = SCShoreFoamRelief(Film, FilmSampler, at, up, TileX, TileY,
                rim, 0.0, rank, ViewDir, SunDir, Distance * 0.01, pixelM);
            float3 n = normalize(up + TileX * relief.Slope.x + TileY * relief.Slope.y);
            OutLight = reliefDetail * SCShoreFoamLight(relief.Mass, relief.Shade, n, up, ViewDir, SunDir, Sunlight, SunLux);
            rim = lerp(rim, relief.Mass.y, reliefDetail);
            foamAlbedo *= lerp(1.0, 0.60 + 0.17 * relief.Shade + 0.23 * relief.Bubbles, reliefDetail);
            OutNormal = normalize(OutNormal + float3(relief.Slope * (rim * reliefDetail), 0.0));
        }
        return lerp(sand, foamAlbedo, rim);
        """, f3, outputs=(("OutRough", f1), ("OutNormal", f3), ("OutLight", f3)),
        Dry=albedo, Rough=rough, Normal=normal, Distance=distance,
        Wet=shore_film, at=(shore_film[0], "OutPosition"), up=(shore_film[0], "OutUp"),
        Dx=dx, Dy=dy, Layers=vertex_weights, TileX=shore_x, TileY=shore_y, Shore=shore_uv, Wind=shore_wind,
        ViewDir=(g.node(unreal.MaterialExpressionCameraVectorWS), ""),
        SunDir=g.vector("SunDirection", (0.0, 0.0, 1.0), "Sea"), SunLux=g.scalar("SunLux", 0.0, "Sea"),
        Sunlight=(g.node(unreal.MaterialExpressionSkyAtmosphereLightIlluminance, light_index=0), ""),
        Film=(g.node(unreal.MaterialExpressionTextureObject, texture=sea_foam_texture(shore=True), sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), ""),
        **{name.title(): g.const3(PALETTE[name]) for name in ("soil", "scree", "rock", "sand")})
    shore[0].set_editor_property("include_file_paths", [SEA_SHORE_LOOK_INCLUDE])
    albedo = planet_value(shore, albedo)
    rough = planet_value((shore[0], "OutRough"), rough)
    normal = planet_value((shore[0], "OutNormal"), normal)
    # Suppress the bright grazing glints where the distant mesh smooths the forest's ridges.
    specular = g.mul(f0, g.lerp(g.const(1.0), g.const(0.025), g.mul(use_canopy, far_ground)))
    emissive = planet_value((shore[0], "OutLight"), g.const3((0.0, 0.0, 0.0)))
    g.slab(albedo, specular, None, rough, normal, emissive=emissive)
    return g.save()


def sea_foam_texture(shore=False):
    name = "T_SC_ShoreLace" if shore else "T_SC_SeaFoam"
    path = TEX + "/" + name
    texture = unreal.load_asset(path) if eal.does_asset_exist(path) else None
    version_tag = "SeaFoamRankVersion"
    version = "2" if shore else "1"
    if texture and eal.get_metadata_tag(texture, version_tag) == version:
        return texture
    scratch = Path(__file__).resolve().parents[2] / "out" / "codex"
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as folder:
        file = Path(folder) / (name + ".png")
        file.write_bytes(shore_lace_png() if shore else foam_png())
        task = unreal.AssetImportTask()
        task.set_editor_property("filename", str(file))
        task.set_editor_property("destination_path", TEX)
        task.set_editor_property("factory", unreal.TextureFactory())
        task.set_editor_property("automated", True)
        task.set_editor_property("replace_existing", True)
        task.set_editor_property("save", False)
        tools.import_asset_tasks([task])
    texture = unreal.load_asset(path)
    if not texture:
        raise RuntimeError(f"Cannot create {name}")
    texture.get_editor_property("asset_import_data").scripted_add_filename("", 0, "Generated by sea_foam.py")
    texture.set_editor_property("srgb", False)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
    texture.set_editor_property("never_stream", True)
    eal.set_metadata_tag(texture, version_tag, version)
    eal.save_loaded_asset(texture)
    return texture


def planet_sea_master():
    g = Graph("M_SC_PlanetSea", unreal.BlendMode.BLEND_OPAQUE, two_sided=True, nanite=True)
    g.m.set_editor_property("max_world_position_offset_displacement", SEA_CONSTANTS["max_wpo_cm"])
    f1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
    f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
    vertex = g.node(unreal.MaterialExpressionVertexColor)
    # Exclude WPO offsets so vertex and pixel shaders compute the exact same camera distance and shelter lookup.
    world_no_wpo = (g.node(unreal.MaterialExpressionWorldPosition,
                           world_position_shader_offset=unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS), "")
    world = (g.node(unreal.MaterialExpressionWorldPosition), "")
    wave_offset = g.mul(g.sub(world, world_no_wpo), g.const(0.01))
    distance = g.op(unreal.MaterialExpressionDistance, world_no_wpo, (g.node(unreal.MaterialExpressionCameraPositionWS), ""))
    metres = g.mul(distance, g.const(0.01))
    uv = lambda index: (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=index), "")
    uv0, uv1, uv2 = uv(0), uv(1), uv(2)
    depth = part(g, uv1, "g")
    lead_mask = part(g, uv(3), "r")
    shore_slope = g.op(unreal.MaterialExpressionLength, uv2, names=("",))
    wave_cell = shore_primitive_vector(g, "WaveCell", SEA_CONSTANTS["ground_shore_cpd"] + 1)

    wave_ready = g.scalar("WaveReady", 0.0, "Sea")
    wave_seed = (g.vector("WaveSeed", (0.0, 0.0, 0.0, 0.0), "Sea")[0], "RGBA")
    wind_dir = g.vector("WindDirection", (0.453, 0.731, -0.511), "Sea")
    prev_wind_dir = g.vector("PrevWindDirection", (0.453, 0.731, -0.511), "Sea")
    band_slope = g.vector("WaveBandSlope", (0.0, 0.0, 0.0), "Sea")
    unresolved = g.scalar("WaveUnresolvedSlope", 0.0, "Sea")
    foam_cover = g.scalar("WaveFoamCover", 0.0, "Sea")
    foam_drift = g.scalar("WaveFoamDrift", 0.0, "Sea")
    foam_anchor = g.vector("WaveFoamAnchor", (0.0, 0.0, 0.0), "Sea")
    foam_offset = g.vector("WaveFoamOffset", (0.0, 0.0, 0.0), "Sea")
    foam_along = g.vector("WaveFoamAlong", (1.0, 0.0, 0.0), "Sea")
    foam_across = g.vector("WaveFoamAcross", (0.0, 1.0, 0.0), "Sea")
    foam_origins = (g.vector("WaveFoamOrigins", (0.0, 0.0, 0.0, 0.0), "Sea")[0], "RGBA")
    fade_start = g.vector("WaveFadeStartM", tuple(SEA_CONSTANTS["fade_start"]), "Sea")
    fade_end = g.vector("WaveFadeEndM", tuple(SEA_CONSTANTS["fade_end"]), "Sea")
    sun_dir = g.vector("SunDirection", (0.0, 0.0, 1.0), "Sea")
    sun_lux = g.scalar("SunLux", 100000.0, "Sea")
    sun_light = (g.node(unreal.MaterialExpressionSkyAtmosphereLightIlluminance, light_index=0), "")
    shore_time = g.scalar("ShoreSeconds", 0.0, "Sea")
    shore_wind = g.scalar("ShoreWindMps", 0.0, "Sea")
    shore_height = g.scalar("ShoreWaveHeightM", 0.0, "Sea")
    shore_state = g.vector("ShoreState", (0.0, 0.0, 0.0), "Sea")
    prev_shore_state = g.vector("PrevShoreState", (0.0, 0.0, 0.0), "Sea")
    # Keep the WPO tier after the ground offset and layer atlas slots.
    wave_enable = g.primitive_scalar("SeaWaveEnable", SEA_CONSTANTS["wave_tier_cpd"], 3.0, "Sea")
    leaf_post = g.scalar("SeaLeafPostM", 1.0, "Sea")

    default_array = unreal.load_asset(TEX + "/T_SC_GroundSmoothHeightDefault")
    def field(name, texture=default_array):
        return (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name=name, texture=texture,
                       sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR, group="Sea"), "")

    displacement = field("WaveDisplacement")
    previous_displacement = field("PrevWaveDisplacement")
    sea_surface = field("WaveSurface")
    breaking = field("WaveBreaking")
    foam_map = field("WaveFoamMap")
    bubbles = field("WaveBubbles", sea_foam_texture())
    body = dict(XY=uv0, PhaseZDepth=uv1, WaveCell=wave_cell, Depth=depth, LeadMask=lead_mask, Metres=metres, WaveReady=wave_ready,
                WaveSeed=wave_seed, ShoreSlope=shore_slope, LeafPostM=leaf_post, ShoreGradient=uv2,
                FadeStartM=fade_start, FadeEndM=fade_end, **shore_patch_inputs(g))
    wpo_inputs = dict(SeaWaveEnable=wave_enable,
                      VertexTangent=(g.node(unreal.MaterialExpressionVertexTangentWS), ""),
                      VertexNormal=(g.node(unreal.MaterialExpressionVertexNormalWS), ""),
                      MaxWpoCm=g.const(SEA_CONSTANTS["max_wpo_cm"]))
    wpo_now = g.custom(SEA_WPO, f3, **body, **wpo_inputs, WindDirection=wind_dir, WaveTex=displacement,
                       ShoreState=shore_state)
    wpo_prev = g.custom(SEA_WPO, f3, **body, **wpo_inputs, WindDirection=prev_wind_dir, WaveTex=previous_displacement,
                        ShoreState=prev_shore_state)
    for expr in (wpo_now[0], wpo_prev[0]):
        expr.set_editor_property("include_file_paths", [SEA_INCLUDE, SEA_SHORE_INCLUDE])
    prev_switch = g.node(unreal.MaterialExpressionPreviousFrameSwitch)
    g.link_any(*wpo_now, prev_switch, ("Current Frame", "CurrentFrame"))
    g.link_any(*wpo_prev, prev_switch, ("Previous Frame", "PreviousFrame"))
    g.out(prev_switch, "", MP.MP_WORLD_POSITION_OFFSET)

    origin_hi = g.collection("ShelterOriginHi", vector=True, of=Graph.weather_collection)
    origin_lo = g.collection("ShelterOriginLo", vector=True, of=Graph.weather_collection)
    shelter_rel = g.sub(g.sub(world_no_wpo, origin_hi), origin_lo)
    shelter_tex = (g.node(unreal.MaterialExpressionTextureObject, texture=Graph.shelter_rt, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), "")
    surface = g.custom(SEA_SURFACE, unreal.CustomMaterialOutputType.CMOT_FLOAT4,
                       outputs=(("CrestThin", f1), ("TroughLight", f1), ("FoamAlbedo", f3),
                                ("BubbleWater", f1), ("SunGlitter", f3), ("Reflection", f1),
                                ("WaterM", f1), ("Edge", f1), ("SandLight", f1),
                                ("OpticalPath", f1), ("ShoreLight", f3)),
                       **body, WindDirection=wind_dir, BandSlope=band_slope, UnresolvedSlope=unresolved,
                       SurfaceTex=sea_surface, BreakTex=breaking, BubbleTex=bubbles, SandWeight=(vertex, "A"),
                       ShoreFilm=field("ShoreLace", sea_foam_texture(shore=True)),
                       CausticMap=field("ShoreCaustics"), CausticSun=g.scalar("ShoreCausticSun", 0.0, "Sea"),
                       CausticCell=g.vector("ShoreCausticCell", (0.0, 0.0, 0.0), "Sea"),
                       CausticOffset=g.vector("ShoreCausticOffset", (0.0, 0.0, 0.0), "Sea"),
                       CausticX=g.vector("ShoreCausticX", (1.0, 0.0, 0.0), "Sea"),
                       CausticY=g.vector("ShoreCausticY", (0.0, 1.0, 0.0), "Sea"),
                       CausticPhases=(g.vector("ShoreCausticPhases", (0.0, 0.0, 0.0, 0.0), "Sea")[0], "RGBA"),
                       SunDir=sun_dir, SunLux=sun_lux, Sunlight=sun_light,
                       ShoreSky=g.vector("ShoreSkyRadiance", (0.0, 0.0, 0.0), "Sea"),
                       ShoreSeconds=shore_time, WindSpeed=shore_wind, WaveHeight=shore_height, WaveOffsetM=wave_offset,
                       BiasM=g.const(SEA_CONSTANTS["surface_bias_m"]),
                       ViewDirWS=(g.node(unreal.MaterialExpressionCameraVectorWS), ""),
                       FoamMap=foam_map, FoamAnchor=foam_anchor, FoamOffset=foam_offset, FoamAlong=foam_along,
                       FoamAcross=foam_across, FoamOrigins=foam_origins, FoamDrift=foam_drift, FoamMeanCover=foam_cover,
                       TangentX=g.transform(g.const3((1, 0, 0)), "TANGENT", "WORLD"),
                       TangentY=g.transform(g.const3((0, 1, 0)), "TANGENT", "WORLD"),
                       ShelterRelPos=shelter_rel, ShelterTex=shelter_tex,
                       ShelterActive=g.collection("ShelterActive", of=Graph.weather_collection),
                       ShelterInvWidth=g.collection("ShelterInvWidth", of=Graph.weather_collection),
                       ShelterTopOffset=g.collection("ShelterTopOffset", of=Graph.weather_collection),
                       ShelterBias=g.collection("ShelterBias", of=Graph.weather_collection),
                       ShelterRight=g.collection("ShelterRight", vector=True, of=Graph.weather_collection),
                       ShelterForward=g.collection("ShelterForward", vector=True, of=Graph.weather_collection),
                       ShelterUp=g.collection("ShelterUp", vector=True, of=Graph.weather_collection),
                       RainIntensity=g.collection("RainIntensity", of=Graph.weather_collection),
                       WeatherTime=g.collection("WeatherTime", of=Graph.weather_collection))
    surface[0].set_editor_property("include_file_paths", [SEA_FOAM_INCLUDE, SEA_SHORE_LOOK_INCLUDE])
    crest_thin = (surface[0], "CrestThin")
    trough_light = (surface[0], "TroughLight")
    whitewater = part(g, surface, "a")
    view_dir_ws = (g.node(unreal.MaterialExpressionCameraVectorWS), "")
    up_ws = (g.node(unreal.MaterialExpressionVertexNormalWS), "")
    edge = (surface[0], "Edge")
    colour = g.custom("""
        float3 openWater = float3(0.008, 0.016, 0.020) + CrestThin * float3(0.002, 0.013, 0.013);
        float lead = SCShoreLeadWeight(LeadMask, Depth);
        float3 water = openWater;
        [branch] if (Depth < 26.0 && lead < 1.0)
        {
            float3 sediment = SCShoreSediment(float4(Bottom, BottomSand), Soil, Scree, Rock, Sand);
            float close = 1.0 - smoothstep(65.0, 250.0, Metres);
            float submerged = smoothstep(0.005, 0.50, WaterM);
            float3 litSand = lerp(1.0, float3(1.06, 1.18, 1.22), close * submerged);
            sediment *= litSand * lerp(SCShoreWetTint, 1.0, smoothstep(0.0, 0.60, WaterM)) * SandLight;
            float3 transmittance = exp(-OpticalPath * float3(1.28, 0.43, 0.36));
            float3 turquoise = float3(0.009, 0.075, 0.088);
            float3 shallows = sediment * transmittance + turquoise * (1.0 - transmittance);
            water = lerp(shallows, openWater, max(lead, smoothstep(1.0, 26.0, Depth)));
        }
        water *= TroughLight;
        water = lerp(water, float3(0.016, 0.043, 0.045) * TroughLight, 0.72 * BubbleWater);
        return lerp(water, FoamAlbedo, Foam);
        """, f3, Depth=depth, LeadMask=lead_mask, Foam=whitewater, CrestThin=crest_thin, Bottom=(vertex, "RGB"), BottomSand=(vertex, "A"),
        WaterM=(surface[0], "WaterM"), SandLight=(surface[0], "SandLight"), Metres=metres,
        OpticalPath=(surface[0], "OpticalPath"),
        TroughLight=trough_light, FoamAlbedo=(surface[0], "FoamAlbedo"), BubbleWater=(surface[0], "BubbleWater"),
        **{name.title(): g.const3(PALETTE[name]) for name in ("soil", "scree", "rock", "sand")})
    colour[0].set_editor_property("include_file_paths", [SEA_SHORE_INCLUDE])

    # Backlit thin-crest transmission against the sun (jade-emerald forward scatter, zero at night or away from sun).
    crest_scatter = g.custom("""
        if (CrestThin <= 0.001 || SunLux <= 1.0)
            return float3(0, 0, 0);
        float3 up = normalize(UpWS);
        float3 sDir = normalize(SunDir);
        float sunUp = dot(sDir, up);
        float sunVis = smoothstep(-0.02, 0.14, sunUp);
        float3 viewDir = normalize(ViewDirWS);
        float backAlign = saturate(dot(-viewDir, sDir));
        float lobe = pow(backAlign, 3.0) * 1.90 + pow(backAlign, 9.0) * 1.40;
        float scatter = CrestThin * sunVis * lobe * (SunLux * 0.000032);
        return float3(0.022, 0.195, 0.140) * scatter * 1000.0;
        """, f3, CrestThin=crest_thin, SunDir=sun_dir, SunLux=sun_lux, UpWS=up_ws, ViewDirWS=view_dir_ws)

    normal = g.custom("return normalize(float3(Slope.xy * (1.0 - 0.48 * Slope.w), 1));", f3, Slope=surface)
    reflection = (surface[0], "Reflection")
    f0 = g.mul(g.mul(reflection, trough_light), g.lerp(g.const(0.04), g.const(0.0204), edge))
    g.slab(g.conserve(colour, f0), f0, reflection, part(g, surface, "b"), normal,
           emissive=g.add(g.add(crest_scatter, (surface[0], "SunGlitter")), (surface[0], "ShoreLight")))
    return g.save()


OUTDOORS = """struct PlainNoise {
    float corner(int2 p) {
        uint h = (uint)p.x * 1597334677u ^ (uint)p.y * 3812015801u;
        return (((h ^ (h >> 16)) * 0x7feb352du) >> 16) / 65535.0 - 0.5;
    }
    float3 value(float2 uv) { // the value and its slope
        int2 p = (int2)floor(uv);
        float2 f = frac(uv), t = f * f * (3 - 2 * f), d = 6 * f * (1 - f);
        float a = corner(p), b = corner(p + int2(1, 0)), c = corner(p + int2(0, 1)), e = corner(p + int2(1, 1));
        float k = a - b - c + e;
        return float3(a + (b - a) * t.x + (c - a) * t.y + k * t.x * t.y, d * float2(b - a + k * t.y, c - a + k * t.x));
    }
};
PlainNoise noise;
// Edge of a grain in metres, share of the lightness, slope of the surface.
static const float3 octaves[8] = { float3(0.021, 0.16, 0.016), float3(0.067, 0.13, 0.014), float3(0.23, 0.10, 0.009), float3(0.9, 0.08, 0.004),
                                   float3(4.1, 0.08, 0), float3(19, 0.09, 0), float3(97, 0.10, 0), float3(610, 0.12, 0) };
// A pixel's edge on the ground: a grain that is smaller has gone into the mean, so nothing flickers in the distance.
float pixel = sqrt(max(length(DX) * length(DY), 1e-10));
float light = 1;
float2 slope = 0;
for (int i = 0; i < 8; ++i) {
    float seen = 1 - smoothstep(0.25, 0.8, pixel / octaves[i].x);
    if (seen <= 0) continue;
    float s, c;
    sincos(0.7 + 1.9 * i, s, c); // no two grids lie along each other
    float2 q = float2(c * P.x - s * P.y, s * P.x + c * P.y);
    float3 n = noise.value(q / octaves[i].x + 17.3 * i);
    light += seen * octaves[i].y * n.x * 2;
    slope += seen * octaves[i].z * float2(c * n.y + s * n.z, c * n.z - s * n.y);
}
return float4(-slope, light, 1);"""


def fog_volume_master():
    g = Graph("M_SC_FogVolume", unreal.BlendMode.BLEND_ADDITIVE)
    g.m.set_editor_property("used_with_skeletal_mesh", False)
    g.m.set_editor_property("material_domain", unreal.MaterialDomain.MD_VOLUME)
    p = (g.node(unreal.MaterialExpressionLocalPosition, local_origin=unreal.LocalPositionOrigin.INSTANCE,
                included_offsets=unreal.PositionIncludedOffsets.EXCLUDE_OFFSETS), "")
    depth = (g.node(unreal.MaterialExpressionPixelDepth), "")
    rel, origin_lo = _weather_rel_pos(g, exclude_wpo=True)
    # USCVolumetricFog fills these slots when a saved volume registers.
    def scalar(name, index, value=0):
        return g.primitive_scalar(name, index, value)

    def vector(name, index, value):
        return (g.node(unreal.MaterialExpressionVectorParameter, parameter_name=name,
                      default_value=unreal.LinearColor(*value), use_custom_primitive_data=True,
                      primitive_data_index=index), "RGB")

    extinction = g.custom("""
        [branch] if (SnowVeil > 0.5)
        {
            // Wind carries two broad banks above a shallow layer of spindrift.
            // Whole cycles per coarse origin cell keep the banks continuous when it changes.
            float2 q = ((WorldRel + OriginLo.xyz).xy - Wind.xy * (WeatherTime * 0.85)) / 65536.0;
            float height = saturate((P.z + 50.0) * 0.01) * 56.0;
            float range = smoothstep(2400.0, 4800.0, DepthCm) * (1.0 - smoothstep(12500.0, 16000.0, DepthCm));
            float bank = 0.5 + 0.5 * sin(6.283185307 * frac(dot(q, float2(10, 3))) + height * 0.21
                                          + 0.65 * sin(6.283185307 * frac(dot(q, float2(-3, 15)))));
            float wisps = 0.5 + 0.5 * sin(6.283185307 * frac(dot(q, float2(18, -40))) + height * 0.49 - WeatherTime * 0.39);
            float gust = 0.80 + 0.20 * cos(WeatherTime * 0.84);
            float banks = range * exp2(-height / 16.0) * (0.008 + 0.029 * bank * wisps);
            float drift = smoothstep(160.0, 1100.0, DepthCm) * (1.0 - smoothstep(6500.0, 11000.0, DepthCm))
                        * exp2(-height / 1.15) * 0.072 * smoothstep(0.25, 0.81, wisps);
            return (banks + drift) * gust;
        }
        float3 position = P / max(HalfExtent, 0.001);
        float3 axes = abs(position);
        float radius = lerp(max(axes.x, max(axes.y, axes.z)), length(position), Ellipsoid);
        float edge = smoothstep(0, max(SoftEdges, 0.0001), 1 - radius * radius);
        float height = max(0, dot(position, FalloffDirection) - FalloffShift);
        float profile = edge * exp2(-max(0, FalloffScale) * height);
        float depthM = DepthCm * 0.01;
        float ramp = smoothstep(0, 1, depthM * RampSlope + RampBias);
        return Extinction * step(radius, 1) * max(0, profile + DensityOffset - 1)
            * lerp(1, ramp, RampInfluence);
        """, unreal.CustomMaterialOutputType.CMOT_FLOAT1, P=p, DepthCm=depth, WorldRel=rel, OriginLo=origin_lo,
        SnowVeil=g.scalar("SnowVeil", 0.0), Wind=g.collection("WeatherWind", vector=True, of=Graph.weather_collection),
        WeatherTime=g.collection("WeatherTime", of=Graph.weather_collection),
        Extinction=scalar("Extinction", 8), Ellipsoid=scalar("Ellipsoid", 9),
        SoftEdges=scalar("SoftEdges", 10), FalloffScale=scalar("FalloffScale", 11),
        HalfExtent=vector("HalfExtent", 16, (50, 50, 50)), FalloffShift=scalar("FalloffShift", 28),
        FalloffDirection=vector("FalloffDirection", 20, (0, 0, 1)), DensityOffset=scalar("DensityOffset", 27, 1),
        RampSlope=scalar("RampSlope", 24), RampBias=scalar("RampBias", 25), RampInfluence=scalar("RampInfluence", 26))
    fog = g.node(unreal.MaterialExpressionSubstrateVolumetricFogCloudBSDF)
    g.link(*extinction, fog, "Extinction")
    g.link(*vector("FogColor", 12, (1, 1, 1)), fog, "Albedo")
    g.out(fog, "", MP.MP_FRONT_MATERIAL)
    return g.save()


def outdoors_master():
    """M_SC_Outdoors: the plain ground of the viewer's place "Outdoors" (SCOutdoors.cpp): matt, one colour, with grains from
    2 cm to 600 m that tell how large and how far things are. Ours, nothing of the game's. UV0 runs once over a piece of
    ground, SizeM is the edge of that piece in metres."""
    g = Graph("M_SC_Outdoors", unreal.BlendMode.BLEND_OPAQUE, nanite=True)
    uv = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
    metres = g.mul(g.sub(uv, g.const(0.5)), g.scalar("SizeM", 1.0, "Ground"))
    ddx, ddy = (g.op(cls, metres, names=("",)) for cls in (unreal.MaterialExpressionDDX, unreal.MaterialExpressionDDY))
    grain = g.custom(OUTDOORS, unreal.CustomMaterialOutputType.CMOT_FLOAT4, P=metres, DX=ddx, DY=ddy)
    f0 = g.const3((0.04, 0.04, 0.04))
    albedo = g.mul(g.vector("GroundColor", (0.18, 0.166, 0.147), "Ground"), part(g, grain, "b"))
    normal = g.custom("return normalize(float3(S.xy, 1));", unreal.CustomMaterialOutputType.CMOT_FLOAT3, S=grain)
    albedo, rough, normal = g.weather(g.conserve(albedo, f0), g.scalar("Roughness", 0.95, "Ground"), normal, exterior_gated=False)
    g.slab(albedo, f0, None, rough, normal)
    return g.save()


def variants(master, combos=(("_Masked", True, False), ("_TwoSided", False, True), ("_Masked_TwoSided", True, True))):
    """Constant instances that only override blend mode / two-sidedness (shader permutations built here)."""
    for suffix, masked, two_sided in combos:
        name = "MI" + master.get_name()[1:] + suffix
        mi = tools.create_asset(name, ROOT, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
        mel.set_material_instance_parent(mi, master)
        o = mi.get_editor_property("base_property_overrides")
        if masked:
            o.set_editor_property("override_blend_mode", True)
            o.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
        if two_sided:
            o.set_editor_property("override_two_sided", True)
            o.set_editor_property("two_sided", True)
        mi.set_editor_property("base_property_overrides", o)
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        unreal.log(f"SC_MATERIAL {mi.get_path_name()} parent={master.get_name()}")


def ground_materials():
    master = ground_master()
    variants(master, SIDED)
    name = "MI_SC_PlanetGroundFallback"
    path = ROOT + "/" + name
    fallback = unreal.load_asset(path) if eal.does_asset_exist(path) else tools.create_asset(
        name, ROOT, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    parent = unreal.load_asset(ROOT + "/MI_SC_Ground_TwoSided")
    mel.set_material_instance_parent(fallback, parent)
    mel.set_material_instance_static_switch_parameter_value(fallback, "PlanetGround", True)
    mel.set_material_instance_static_switch_parameter_value(fallback, "GroundPaletteOnly", True)
    mel.update_material_instance(fallback)
    eal.save_loaded_asset(fallback)
    unreal.log(f"SC_MATERIAL {fallback.get_path_name()} parent={parent.get_name()}")


if not unreal.SystemLibrary.get_console_variable_bool_value("r.Substrate"):
    raise RuntimeError("r.Substrate is off: the SC masters are Substrate graphs (see viewer/verification/WP-U2.md)")
# Regenerate from scratch so the checked-in assets always equal this script's output. Packages that the
# commandlet has not loaded are removed on disk first (editor-side deletion leaves them in this session).
CONTENT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "plugins", "SCBridge", "Content", "Materials")
# M_SC_LightFunction belongs to create_light_material.py (WP-U3); cloud assets belong to SCSkyClouds.cpp;
# MPC_SCWeather / RT_SC_SkyShelter / M_SC_ShelterDebug are kept or regenerated below (WP-Y6 PR 1).
KEEP = {"M_SC_LightFunction.uasset", "M_SC_Cloud.uasset", "T_SC_CloudBroken.uasset", "T_SC_CloudDeck.uasset",
        "T_SC_CloudNoise.uasset", "T_SC_CloudStorm.uasset"}
SUFFIXES = ("", "_Masked", "_TwoSided", "_Masked_TwoSided")
AGAIN = {f"{stem}{suffix}.uasset" for name in ONLY if name.startswith("M_SC_")
         for stem in (name, "MI" + name[1:]) for suffix in SUFFIXES}
WEATHER_MASTERS = frozenset((
    "M_SC_Outdoors", "M_SC_Ground", "M_SC_Vegetation", "M_SC_Vegetation_LeafTurn", "M_SC_Vegetation_Patch", "M_SC_Organic", "M_SC_Organic_Wind",
    "M_SC_Layered", "M_SC_HardSurface", "M_SC_Illum", "M_SC_Illum_Blend", "M_SC_Fallback",
    "M_SC_MeshDecal", "M_SC_MeshDecal_Relief",
))
for entry in (os.listdir(CONTENT) if os.path.isdir(CONTENT) else []):
    path = os.path.join(CONTENT, entry)
    if ONLY:
        if entry in AGAIN:
            os.remove(path)
    elif os.path.isdir(path):
        shutil.rmtree(path, ignore_errors=True)
    elif entry not in KEEP:
        os.remove(path)
def dirt_collection():
    """MPC_SCDirt: the viewer's dirt amount and colour (FSCDirt sets them from USCViewerSettings at run time)."""
    if ONLY and eal.does_asset_exist(ROOT + "/MPC_SCDirt"):
        return unreal.load_asset(ROOT + "/MPC_SCDirt")
    mpc = tools.create_asset("MPC_SCDirt", ROOT, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    amount = unreal.CollectionScalarParameter()
    amount.set_editor_property("parameter_name", "DirtAmount")
    amount.set_editor_property("default_value", 0.0)
    colour = unreal.CollectionVectorParameter()
    colour.set_editor_property("parameter_name", "DirtColor")
    colour.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 1.0))
    mpc.set_editor_property("scalar_parameters", [amount])
    sh = unreal.CollectionVectorParameter()
    sh.set_editor_property("parameter_name", "DirtSH")
    sh.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    mpc.set_editor_property("vector_parameters", [colour, sh])
    eal.save_loaded_asset(mpc)
    unreal.log(f"SC_MATERIAL {mpc.get_path_name()} collection")
    return mpc


def wind_collection():
    """MPC_SCWind: the wind that moves plants (Graph.wind)."""
    if ONLY and eal.does_asset_exist(ROOT + "/MPC_SCWind"):
        return unreal.load_asset(ROOT + "/MPC_SCWind")
    mpc = tools.create_asset("MPC_SCWind", ROOT, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    air = unreal.CollectionVectorParameter()
    air.set_editor_property("parameter_name", "Wind")
    air.set_editor_property("default_value", unreal.LinearColor(*WIND_DEFAULT))
    mpc.set_editor_property("vector_parameters", [air])
    eal.save_loaded_asset(mpc)
    unreal.log(f"SC_MATERIAL {mpc.get_path_name()} collection")
    return mpc


WEATHER_SCALARS = (
    "ShelterActive", "ShelterInvWidth", "ShelterTopOffset", "ShelterSpan", "ShelterBias",
    "Wetness", "Drying", "RainIntensity", "SnowAmount", "SnowIntensity", "WeatherTime", "PuddleRoughnessFloor", "CanopyWetness",
)
WEATHER_VECTORS = ("ShelterOriginHi", "ShelterOriginLo", "ShelterRight", "ShelterForward", "ShelterUp", "WeatherWind", "WeatherCamVel", "WeatherSkyAmbient")
WEATHER_SURFACE_HLSL = """OutSnowBlend = 0.0;
OutRoughness = Roughness;
OutWorldNormal = WorldNormal;
OutWetBlend = 0.0;
[branch] if ((Wetness <= 0.001 && SnowAmount <= 0.001) || Exterior <= 0.001 || (Ship > 0.5 && ShelterActive <= 0.5))
    return Albedo;
struct SCWetUtil
{
    float hash2(int2 p)
    {
        uint h = (uint)p.x * 1597334677u ^ (uint)p.y * 3812015801u;
        h = (h ^ (h >> 16)) * 0x7feb352du;
        return float((h ^ (h >> 15)) & 0xffffu) / 65535.0;
    }
    int2 wrap(int2 p, int period)
    {
        int2 m = p % period;
        return m + select(m < 0, period, 0);
    }
    int2 wrap2(int2 p, int2 period)
    {
        int2 m = p % period;
        return m + select(m < 0, period, 0);
    }
    float noise2p(float2 uv, int2 period)
    {
        int2 p = (int2)floor(uv);
        float2 f = frac(uv);
        float2 t = f * f * (3.0 - 2.0 * f);
        float a = hash2(wrap2(p, period));
        float b = hash2(wrap2(p + int2(1, 0), period));
        float c = hash2(wrap2(p + int2(0, 1), period));
        float d = hash2(wrap2(p + int2(1, 1), period));
        return lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
    }
    float noise2(float2 uv, int period)
    {
        return noise2p(uv, int2(period, period));
    }
    float rotNoise(float2 uTile, int a, int b, int period, float2 off)
    {
        float2 q = float2(a * uTile.x + b * uTile.y, -b * uTile.x + a * uTile.y) * float(period) + off;
        return noise2(q, period);
    }

    float2 snowGradient(int2 cell, int mask)
    {
        uint2 p = (uint2)(cell & mask);
        uint h = p.x * 1597334677u ^ p.y * 3812015801u;
        h = (h ^ (h >> 16)) * 0x7feb352du;
        h ^= h >> 15;
        float2 signXY = 2.0 * float2(h & 1u, (h >> 1) & 1u) - 1.0;
        float2 axial = (h & 4u) == 0u ? float2(1, 0) : float2(0, 1);
        return signXY * ((h & 8u) == 0u ? axial : float2(0.707107, 0.707107));
    }

    // The last two components are derivatives in lattice coordinates.
    float3 snowNoise(float2 uv, int mask)
    {
        int2 p = (int2)floor(uv);
        float2 f = frac(uv);
        float2 t = f * f * (3.0 - 2.0 * f);
        float2 dt = 6.0 * f * (1.0 - f);
        float2 a = snowGradient(p, mask), b = snowGradient(p + int2(1, 0), mask);
        float2 c = snowGradient(p + int2(0, 1), mask), d = snowGradient(p + 1, mask);
        float va = dot(a, f), vb = dot(b, f - float2(1, 0));
        float vc = dot(c, f - float2(0, 1)), vd = dot(d, f - 1.0);
        float ab = lerp(va, vb, t.x), cd = lerp(vc, vd, t.x);
        float2 grad = lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
        grad += dt * float2(lerp(vb - va, vd - vc, t.y), cd - ab);
        return float3(lerp(ab, cd, t.y), grad);
    }

    float2 snowRotate(float2 p, float2 axis)
    {
        return float2(dot(p, axis), dot(p, float2(-axis.y, axis.x)));
    }

    float groundSnowCoverage(float2 tile, float foot, float amount, float powder, float fine)
    {
        // Independently rotated 29 m, 8 m and 2.5 m octaves. Warp each finer octave with its parent.
        float3 fade = 1.0 - smoothstep(float3(640, 170, 54), float3(2350, 620, 190), foot);
        float broad = fade.x > 0.0 ? snowNoise(snowRotate(tile, float2(16, 16)) + float2(13.7, 29.3), 2047).x : 0.0;
        float mid = fade.y > 0.0 ? snowNoise(snowRotate(tile, float2(80, 16)) + broad * float2(2.4, -1.6), 4095).x : 0.0;
        float small = fade.z > 0.0 ? snowNoise(snowRotate(tile, float2(64, -256)) + mid * float2(-2.2, 1.85), 16383).x : 0.0;
        float3 amplitude = float3(0.51, 0.34, 0.23);
        float signal = dot(float3(broad, mid, small), fade * amplitude) + 0.06 * powder + 0.042 * fine;
        float threshold = lerp(0.34, -0.41, smoothstep(0.0, 0.83, amount));
        // Fit the averaged threshold to the variance of the unresolved gradient noise.
        float unresolvedVariance = dot(amplitude * amplitude, 1.0 - fade * fade);
        float width = sqrt(0.0025 + 0.16 * unresolvedVariance);
        return lerp(smoothstep(threshold - width, threshold + width, signal), 1.0, smoothstep(0.72, 0.95, amount));
    }

    float2 groundSnowRelief(float2 tile, float2 highTile, float2 along, float2 across, float foot)
    {
        float driftFade = 1.0 - smoothstep(9.0, 48.0, foot);
        float rippleFade = 1.0 - smoothstep(1.7, 7.0, foot);
        // Keep the high part in lattice units so rebasing does not move the relief.
        float2 driftA = round(along * 118.0), driftB = round(across * 226.0);
        float2 driftTile = float2(dot(tile, driftA), dot(tile, driftB))
                         + fmod(float2(dot(highTile, driftA), dot(highTile, driftB)), 256.0);
        float3 drift = snowNoise(driftTile + float2(15.8, 41.1), 255);
        float2 slope = 0.019 * driftFade * (along * drift.y + across * (1.7 * drift.z));
        [branch] if (rippleFade > 0.0)
        {
            float2 splitA = round(along * 264.0), splitB = round(across * 382.0);
            float2 splitTile = float2(dot(tile, splitA), dot(tile, splitB))
                             + fmod(float2(dot(highTile, splitA), dot(highTile, splitB)), 512.0);
            float split = snowNoise(splitTile, 511).x;
            float mask = smoothstep(-0.02, 0.16, drift.x + 0.27 * split);
            float2 waveA = round(along * 1990.0), waveB = round((along + 0.07 * across) * 2300.0);
            float phase = frac(frac(dot(highTile, waveA)) + dot(tile, waveA) + 2.25 * drift.x + 0.48 * split);
            float fork = frac(frac(dot(highTile, waveB)) + dot(tile, waveB) + 1.65 * drift.x - 0.7 * split);
            float wave = lerp(sin(6.283185 * phase), sin(6.283185 * fork), smoothstep(-0.24, 0.28, split));
            // The crest falls more steeply on the lee side.
            slope += along * (0.046 * wave * (1.0 + 0.44 * wave) * mask * rippleFade);
        }
        return slope;
    }
    float shelterDepth(Texture2D tex, SamplerState samp, float2 uv)
    {
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 0.0;
        return Texture2DSampleLevel(tex, samp, uv, 0).r;
    }
    float depthOpen(float d, float h, float topOff, float bias)
    {
        if (d <= 0.0) return 1.0;
        float sh = topOff - d;
        return smoothstep(-bias - 4.0, -bias + 2.0, h - sh);
    }
    float sampleOpen(Texture2D tex, SamplerState samp, float2 uv, float h, float topOff, float bias)
    {
        return depthOpen(shelterDepth(tex, samp, uv), h, topOff, bias);
    }

    float hullOpen(Texture2D tex, SamplerState samp, float2 uv, float h, float3 face,
                   float3 right, float3 forward, float3 up, float invWidth, float topOff, float bias)
    {
        float2 t = uv * 512.0 - 0.5;
        float2 center = floor(t + 0.5);
        float slope = dot(face, up);
        // Walls use a fixed-height bilinear check. Broaden the tent on rising faces.
        float tilt = smoothstep(0.35, 0.65, slope);
        float2 gradient = -float2(dot(face, right), dot(face, forward)) / max(0.30, slope);
        float radius = 1.0 + 0.5 * tilt;
        float texelCm = rcp(512.0 * invWidth);
        float open = 0.0, sum = 0.0;
        float planeDepth = 0.0, planeWeight = 0.0, planeSecondMoment = 0.0;
        [unroll] for (int y = -1; y <= 1; ++y)
        {
            [unroll] for (int x = -1; x <= 1; ++x)
            {
                float2 at = center + float2(x, y);
                float2 delta = at - t;
                float2 w = saturate(1.0 - abs(delta) / radius);
                // Neighboring taps soften the edge without extending the face under a roof.
                float2 faceDelta = delta * min(1.0, 0.5 / max(length(delta), 0.5));
                float slopeH = h + dot(faceDelta * texelCm, gradient) * tilt;
                float d = shelterDepth(tex, samp, (at + 0.5) / 512.0);
                open += w.x * w.y * depthOpen(d, slopeH, topOff, bias);
                sum += w.x * w.y;
                float2 linearWeights = saturate(1.0 - abs(delta));
                float weight = linearWeights.x * linearWeights.y;
                planeDepth += weight * d;
                planeWeight += weight * step(0.001, d);
                float heightAbove = topOff - h - d;
                planeSecondMoment += weight * heightAbove * heightAbove;
            }
        }
        float filtered = open / sum;
        // Interpolate depth on a continuous slope. Keep the opacity tent at roof edges.
        float span = 0.5 * texelCm * length(gradient);
        float meanHeight = topOff - h - planeDepth;
        float deviation = sqrt(max(0.0, planeSecondMoment - meanHeight * meanHeight));
        float continuous = step(0.999, planeWeight) * (1.0 - smoothstep(span + 2.0, span + 8.0, deviation));
        float exposedFace = 1.0 - smoothstep(2.0, max(4.0, 0.45 * span), meanHeight);
        float planeBlend = smoothstep(0.10, 0.28, slope) * continuous * exposedFace;
        return lerp(filtered, max(filtered, depthOpen(planeDepth, h, topOff, bias)), planeBlend);
    }
    float2 rippleSlope(float2 xyCm, float cellCm, int period, float timeS, float seed)
    {
        float2 g = xyCm / cellCm;
        int2 cell = (int2)floor(g);
        float2 f = frac(g);
        float2 slope = float2(0.0, 0.0);
        [unroll] for (int dy = -1; dy <= 1; ++dy)
        {
            [unroll] for (int dx = -1; dx <= 1; ++dx)
            {
                int2 c = cell + int2(dx, dy);
                int2 cw = wrap(c, period);
                float h1 = hash2(cw + int2(int(seed * 17.0), 3));
                float h2 = hash2(cw + int2(11, int(seed * 31.0)));
                float h3 = hash2(cw + int2(23, int(seed * 53.0)));
                float2 center = float2(dx, dy) + float2(0.18 + 0.64 * h1, 0.18 + 0.64 * h2);
                float2 diff = f - center;
                float dist = length(diff);
                float age = frac(timeS * (0.75 + 0.35 * h3) + h3);
                float ringR = age * 0.85;
                float band = abs(dist - ringR);
                float env = (1.0 - age) * (1.0 - age) * exp(-band * band * 160.0) * step(dist, 0.92);
                float wave = sin((dist - ringR) * 42.0);
                float2 dir = diff / max(dist, 1e-4);
                slope += dir * (wave * env);
            }
        }
        return slope;
    }
};
SCWetUtil U;

// Exact divisors of OriginGridCm (65536 cm) keep puddles, edge warp and runoff seamless across 2.5 m snaps and 10,000 km tiles.
float3 tilePos = RelPos + ShelterOriginLo.xyz;
float2 pXY = float2(dot(tilePos, ShelterRight.xyz), dot(tilePos, ShelterForward.xyz));
float pH = dot(tilePos, ShelterUp.xyz);
float2 uTile = pXY / 65536.0;

// Ground pixel footprint in cm (computed in quad-uniform flow before any pixel-divergent return).
float2 dpx = ddx(pXY);
float2 dpy = ddy(pXY);
float3 groundArea = cross(ddx(tilePos), ddy(tilePos));
float lx = length(dpx);
float ly = length(dpy);
float footMax = max(lx, ly);
float footMean = sqrt(max(lx * ly, 1.0));

float side = Parameters.TwoSidedSign;
float3 faceN = normalize(Parameters.TangentToWorld[2]) * side;
if (dot(faceN, ShelterUp.xyz) < -0.15) return Albedo;
float3 nW = normalize(WorldNormal) * side;
float upDot = dot(nW, ShelterUp.xyz);
float steepMask = smoothstep(-0.15, 0.12, upDot) * (1.0 - smoothstep(0.48, 0.82, upDot));
float levelMask = smoothstep(0.84, 0.94, upDot);

float fineOpen = 1.0;
float dampOpen = 1.0;
float edgeRunoff = 0.0;
// Precompute macro/medium/small basin octaves once when level (reused for both shelter creep breakup and puddles).
float b0 = 0.5, b1 = 0.5, b2 = 0.5, b3 = 0.5;
float s3 = 0.0;
if (Wetness > 0.001 && levelMask > 0.001)
{
    b0 = U.rotNoise(uTile, 1, 0, 32, float2(1.7, 9.3));
    float wY = U.rotNoise(uTile, 0, 1, 48, float2(13.4, 5.1));
    float2 uW = uTile + float2(b0 - 0.5, wY - 0.5) * (165.0 / 65536.0);
    float s1 = 1.0 - smoothstep(240.0, 740.0, footMean);
    float s2 = 1.0 - smoothstep(85.0, 260.0, footMean);
    s3 = 1.0 - smoothstep(22.0, 72.0, footMean);
    b1 = s1 > 0.01 ? lerp(0.5, U.rotNoise(uW, 2, 1, 48, float2(11.3, 4.9)), s1) : 0.5;
    b2 = s2 > 0.01 ? lerp(0.5, U.rotNoise(uW, 1, 3, 96, float2(23.1, 17.6)), s2) : 0.5;
    b3 = s3 > 0.01 ? lerp(0.5, U.rotNoise(uW, 3, 2, 288, float2(7.9, 31.4)), s3) : 0.5;
}

float2 uv = float2(dot(RelPos, ShelterRight.xyz), dot(RelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
bool bInShelterMap = ShelterActive > 0.5 && all(uv >= 0.0) && all(uv <= 1.0);
if (Wetness > 0.001 && ShelterActive > 0.5)
{
    if (uv.x >= -0.02 && uv.x <= 1.02 && uv.y >= -0.02 && uv.y <= 1.02)
    {
        float h = dot(RelPos, ShelterUp.xyz);
        // Flat surfaces (floors under thin roofs, flat decks) use base ShelterBias (~8 cm); sloped exteriors add slope bias.
        float slopeTan = upDot > 0.05 ? clamp(sqrt(max(0.0, 1.0 - upDot * upDot)) / max(upDot, 0.25), 0.0, 1.6) : 0.0;
        float effBias = ShelterBias + slopeTan * 12.5;
        if (Ship > 0.5)
        {
            float3 shifted = RelPos + faceN * 2.0;
            float2 faceUV = float2(dot(shifted, ShelterRight.xyz), dot(shifted, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
            float faceH = dot(shifted, ShelterUp.xyz);
            float softOpen = U.hullOpen(ShelterTex, ShelterTexSampler, faceUV, faceH, faceN,
                                        ShelterRight.xyz, ShelterForward.xyz, ShelterUp.xyz,
                                        ShelterInvWidth, ShelterTopOffset, effBias);
            fineOpen = upDot < -0.15 ? 0.0 : smoothstep(0.12, 0.94, softOpen);
            dampOpen = fineOpen;
        }
        else
        {
            float w1x = (U.noise2(pXY / 256.0, 256) - 0.5) * 34.0;
            float w1y = (U.noise2(pXY / 256.0 + 13.7, 256) - 0.5) * 34.0;
            float2 tc = (uv + float2(w1x, w1y) * ShelterInvWidth) * 512.0 - 0.5;
            float2 i0 = floor(tc);
            float2 f = frac(tc);
            float o00 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(0.5, 0.5)) / 512.0, h, ShelterTopOffset, effBias);
            float o10 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(1.5, 0.5)) / 512.0, h, ShelterTopOffset, effBias);
            float o01 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(0.5, 1.5)) / 512.0, h, ShelterTopOffset, effBias);
            float o11 = U.sampleOpen(ShelterTex, ShelterTexSampler, (i0 + float2(1.5, 1.5)) / 512.0, h, ShelterTopOffset, effBias);
            float fineRaw = lerp(lerp(o00, o10, f.x), lerp(o01, o11, f.x), f.y);
            fineOpen = smoothstep(0.08, 0.92, fineRaw + (b3 - 0.5) * 0.22);

            // Wind-drift and capillary creep on level ground: soft 0.5-1.5 m organic transition, never a hard wing contour.
            if (levelMask > 0.001)
            {
                float2 uvC = uv + float2(w1x, w1y) * (1.6 * ShelterInvWidth);
                float r1 = 44.0 * ShelterInvWidth;
                float r2 = 104.0 * ShelterInvWidth;
                float ring1 = 0.25 * (
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.9239,  0.3827) * r1, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.3827,  0.9239) * r1, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.9239, -0.3827) * r1, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.3827, -0.9239) * r1, h, ShelterTopOffset, effBias));
                float ring2 = 0.25 * (
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.3827,  0.9239) * r2, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.9239,  0.3827) * r2, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2(-0.3827, -0.9239) * r2, h, ShelterTopOffset, effBias) +
                    U.sampleOpen(ShelterTex, ShelterTexSampler, uvC + float2( 0.9239, -0.3827) * r2, h, ShelterTopOffset, effBias));
                float s = fineRaw * 0.16 + ring1 * 0.42 + ring2 * 0.42;
                float creepN = (b2 - 0.5) * 0.65 + (b3 - 0.5) * 0.35;
                dampOpen = saturate(s + creepN * (3.6 * s * (1.0 - s)));
            }
        }

        // Steep side just under an overhanging edge receives water running down from above; wide undersides stay dry.
        float3 horizN = nW - ShelterUp.xyz * upDot;
        float hLen = length(horizN);
        if (steepMask > 0.001 && hLen > 0.05 && fineOpen < 0.95 && bInShelterMap && (Ship < 0.5 || fineOpen > 0.001))
        {
            float3 outDir = horizN / hLen;
            float2 outUV = float2(dot(outDir, ShelterRight.xyz), dot(outDir, ShelterForward.xyz)) * ShelterInvWidth;
            float o1 = U.sampleOpen(ShelterTex, ShelterTexSampler, uv + outUV * 20.0, h, ShelterTopOffset, effBias);
            float o2 = U.sampleOpen(ShelterTex, ShelterTexSampler, uv + outUV * 40.0, h, ShelterTopOffset, effBias);
            float dCenter = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uv, 0).r;
            float drop = dCenter > 0.0 ? max(0.0, (ShelterTopOffset - dCenter) - h) : 0.0;
            edgeRunoff = max(o1, o2 * 0.85) * exp(-drop / 280.0) * steepMask;
        }
    }
}

float3 snowCol = Albedo;
float3 snowN = nW;
float snowR = Roughness;
[branch] if (SnowAmount > 0.001 && ShelterActive > 0.5)
{
    float slope = dot(faceN, ShelterUp.xyz);
    float slopeCover = smoothstep(0.08, 0.71, slope);
    if (slopeCover > 0.001)
    {
        float3 pos = RelPos + faceN * 3.0;
        float2 uv = float2(dot(pos, ShelterRight.xyz), dot(pos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
        float h = dot(pos, ShelterUp.xyz);
        float2 wind = float2(dot(WeatherWind.xyz, ShelterRight.xyz), dot(WeatherWind.xyz, ShelterForward.xyz));
        float2 along = normalize(wind + float2(0.001, 0.0));
        float2 across = float2(-along.y, along.x);
        float2 grainPos = pXY + float2(pH, -pH) * Ship;
        float grainFade = 1.0 - smoothstep(0.48, 2.4, footMax);
        float fine = grainFade > 0.001 ? (U.noise2(grainPos / 4.0, 16384) - 0.5) * grainFade : 0.0;
        float powderFade = 1.0 - smoothstep(3.0, 14.0, footMax);
        float powder = powderFade > 0.001 ? (U.noise2(grainPos / 16.0, 4096) - 0.5) * powderFade : 0.0;
        float open;
        if (Ship > 0.5)
        {
            float2 jitter = (float2(powder, fine) * 0.9) / 512.0;
            open = U.hullOpen(ShelterTex, ShelterTexSampler, uv + jitter, h, faceN,
                              ShelterRight.xyz, ShelterForward.xyz, ShelterUp.xyz,
                              ShelterInvWidth, ShelterTopOffset, ShelterBias + 4.0);
            open = smoothstep(0.14, 0.95, open);
        }
        else
        {
            open = 1.0;
            [branch] if (all(abs(uv - 0.5) <= 0.5 + 200.0 * ShelterInvWidth))
            {
                // A tent filter across the roof boundary. Shift it upwind so the windward rim extends farther.
                float2 spacing = float2(66.0, 58.0);
                float2 shift = float2(-21.0, 0.0) + float2(powder, fine) * 28.0;
                float3 windAlong = along.x * ShelterRight.xyz + along.y * ShelterForward.xyz;
                float3 windAcross = across.x * ShelterRight.xyz + across.y * ShelterForward.xyz;
                // Quantize in world space so the rotated tent retains its phase across origin cells.
                float3 tile = tilePos / 65536.0;
                float2 grid = float2(dot(tile, round(windAlong * (65536.0 / spacing.x))),
                                     dot(tile, round(windAcross * (65536.0 / spacing.y)))) + shift / spacing;
                float2 closest = floor(grid + 0.5);
                float sum = 0.0;
                open = 0.0;
                [unroll] for (int y = -1; y <= 1; ++y)
                {
                    [unroll] for (int x = -1; x <= 1; ++x)
                    {
                        float2 delta = closest + float2(x, y) - grid;
                        float2 w = saturate(1.0 - abs(delta) / 1.5);
                        float2 cm = delta * spacing + shift;
                        float2 sampleUV = uv + (along * cm.x + across * cm.y) * ShelterInvWidth;
                        open += w.x * w.y * U.sampleOpen(ShelterTex, ShelterTexSampler, sampleUV, h, ShelterTopOffset, ShelterBias);
                        sum += w.x * w.y;
                    }
                }
                open /= sum;
                open = smoothstep(0.03, 0.97, open + 0.38 * (powder + fine * 0.38) * open * (1.0 - open));
            }
        }
        if (open > 0.001)
        {
            if (Ship > 0.5)
            {
                float basin = lerp(0.5, U.noise2(grainPos / 256.0, 256), 1.0 - smoothstep(110.0, 280.0, footMax));
                float pocket = lerp(0.5, U.noise2(grainPos / 64.0, 1024), 1.0 - smoothstep(25.0, 70.0, footMax));
                float deposit = lerp(basin, pocket, 0.34) + 0.24 * powder;
                float threshold = lerp(1.02, 0.10, smoothstep(0.0, 0.85, SnowAmount));
                float edge = lerp(0.071, 0.108, smoothstep(3.0, 30.0, footMax));
                float fill = smoothstep(threshold - edge, threshold + edge, deposit);
                fill = lerp(fill, smoothstep(0.39, 0.59, fill + 0.61 * fine), 0.66 * grainFade);
                fill = lerp(fill, 1.0, smoothstep(0.65, 1.0, SnowAmount));
                OutSnowBlend = fill * open * slopeCover * smoothstep(0.0, 0.39, SnowAmount);
                if (OutSnowBlend > 0.001)
                {
                    float rippleFade = (1.0 - smoothstep(2.5, 14.0, footMax)) * smoothstep(0.30, 0.88, SnowAmount);
                    float2 wave = round(along * 2304.0) / 65536.0;
                    float ripple = sin(6.283185 * (dot(pXY, wave) + 0.44 * pocket + 0.33 * powder)) * rippleFade * lerp(1.0, 0.40, Ship);
                    float rim = 4.0 * OutSnowBlend * (1.0 - OutSnowBlend);
                    float2 relief = along * (0.075 * ripple) + float2(powder, fine) * (0.22 + 0.23 * rim);
                    snowN = normalize(faceN + ShelterRight.xyz * relief.x + ShelterForward.xyz * relief.y);
                    float glint = smoothstep(0.16, 0.42, fine) * smoothstep(0.38, 0.85, dot(snowN, Parameters.CameraVector));
                    snowCol = float3(0.85, 0.88, 0.92) * (0.98 + 0.11 * powder + 0.13 * fine + 0.033 * ripple + 0.04 * glint);
                    snowR = 0.62 + 0.06 * fine - 0.041 * glint;
                }
            }
            else
            {
                float2 high = float2(dot(ShelterOriginHi.xyz, ShelterRight.xyz), dot(ShelterOriginHi.xyz, ShelterForward.xyz));
                float2 highTile = frac(high / 33554432.0) * 512.0;
                float fill = 1.0;
                [branch] if (SnowAmount < 0.95)
                    fill = U.groundSnowCoverage(uTile + highTile, footMax, SnowAmount, powder, fine);
                OutSnowBlend = fill * open * slopeCover * smoothstep(0.0, 0.39, SnowAmount);
                if (OutSnowBlend > 0.001)
                {
                    float2 relief = 0.035 * float2(powder, fine);
                    [branch] if (SnowAmount > 0.32 && footMax < 48.0)
                        relief += U.groundSnowRelief(uTile, highTile, along, across, footMax) * smoothstep(0.32, 0.88, SnowAmount);
                    float rim = 4.0 * OutSnowBlend * (1.0 - OutSnowBlend);
                    relief += 0.16 * rim * float2(powder, fine);
                    snowN = normalize(faceN + ShelterRight.xyz * relief.x + ShelterForward.xyz * relief.y);
                    float glint = smoothstep(0.16, 0.42, fine) * smoothstep(0.38, 0.85, dot(snowN, Parameters.CameraVector));
                    snowCol = float3(0.85, 0.88, 0.92) * (0.98 + 0.06 * powder + 0.10 * fine + 0.04 * glint);
                    snowR = 0.62 + 0.06 * fine - 0.041 * glint;
                }
            }
        }
    }
}

float dryR = saturate(Roughness);
float porous = smoothstep(0.66, 0.86, dryR);
float hullOpen = saturate(max(fineOpen, edgeRunoff * 0.88));
float surfOpen = lerp(hullOpen, dampOpen, porous * levelMask);
float maxW = saturate(Wetness * max(surfOpen, hullOpen));
if (maxW <= 0.001)
{
    OutRoughness = lerp(Roughness, snowR, OutSnowBlend);
    // The caller transforms this back to tangent space before the material flips the backface.
    OutWorldNormal = normalize(lerp(nW, snowN, OutSnowBlend)) * side;
    OutWetBlend = OutSnowBlend > 0.001 ? 1.0 : 0.0;
    return lerp(Albedo, snowCol, OutSnowBlend);
}

// Drying order on porous ground: continuous Drying state (0 = wetting, 1 = drying) avoids curve pops on weather change.
float raining = saturate(1.0 - Drying);
float groundCurve = lerp(smoothstep(0.34, 0.92, Wetness), smoothstep(0.02, 0.65, Wetness), raining);
float puddleCurve = lerp(smoothstep(0.04, 0.78, Wetness), smoothstep(0.18, 0.98, Wetness), raining);
float wHull = saturate(Wetness * hullOpen);
float groundW = lerp(wHull, saturate(groundCurve * surfOpen), porous);

float darken = lerp(0.84, 0.38, dryR);
float3 wetCol = lerp(Albedo, Albedo * darken, groundW);
// Non-porous hulls keep a glossy wet film; porous matte ground stays dark and damp with a dull shine (no mirror).
float hullFilmR = lerp(min(dryR, 0.24), 0.11, saturate(dryR / 0.68));
float dampGroundR = lerp(0.48, 0.56, saturate((dryR - 0.72) / 0.28));
float targetR = lerp(max(hullFilmR, PuddleRoughnessFloor * 0.65), dampGroundR, porous);
float wetR = lerp(dryR, targetR, groundW);
float3 wetN = nW;

// World-locked multi-scale puddles (0.3-8 m) on level ground, band-limited by pixel footprint against grazing-angle merging.
if (levelMask > 0.001)
{
    float smallPocket = smoothstep(0.78, 0.96, b3) * 0.075 * s3;
    float basin = b0 * 0.26 + b1 * 0.36 + b2 * 0.24 + b3 * 0.14 + smallPocket;

    if (porous > 0.01 && groundW > 0.001)
    {
        wetR = saturate(wetR + (0.5 - (b0 * 0.55 + b1 * 0.45)) * (0.14 * porous * groundW));
    }

    float puddleSupply = lerp(fineOpen, smoothstep(0.18, 0.92, dampOpen), porous);
    float puddleFill = puddleCurve * puddleSupply;
    float groundLengthSq = dot(groundArea, groundArea);
    float basinUp = groundLengthSq > 1e-8
        ? abs(dot(groundArea, ShelterUp.xyz)) * rsqrt(groundLengthSq) : dot(faceN, ShelterUp.xyz);
    float poolMask = smoothstep(0.978, 0.996, basinUp) * (1 - smoothstep(22.0, 120.0, footMax));
    float pThresh = lerp(0.765, 0.558, puddleFill) + (1 - poolMask) * 0.12;
    float edgeW = lerp(0.018, 0.052, smoothstep(10.0, 220.0, footMean));
    float puddle = poolMask * smoothstep(pThresh - edgeW, pThresh + edgeW, basin) * smoothstep(0.02, 0.12, puddleFill);

    float puddleRim = porous * poolMask * smoothstep(pThresh - 0.042, pThresh + 0.012, basin) * (1.0 - puddle)
                    * smoothstep(0.02, 0.14, puddleFill);
    if (puddleRim > 0.001)
    {
        float rimW = max(groundW, puddleRim * 0.55);
        wetCol = lerp(Albedo, Albedo * darken, rimW);
        wetR = lerp(wetR, min(wetR, 0.52), puddleRim * 0.65 * (1.0 - groundW));
    }

    if (puddle > 0.001)
    {
        float distBlur = smoothstep(22.0, 120.0, footMax);
        float puddleR = lerp(max(0.015, PuddleRoughnessFloor), max(0.26, PuddleRoughnessFloor), distBlur);
        wetCol = lerp(wetCol, Albedo * (darken * 0.82), puddle);
        wetR = lerp(wetR, puddleR, puddle);
        wetN = normalize(lerp(wetN, ShelterUp.xyz, puddle * lerp(0.95, 0.70, distBlur)));
        if (RainIntensity > 0.01 && footMax < 45.0)
        {
            float ripFade = 1.0 - smoothstep(12.0, 45.0, footMax);
            float2 r1 = U.rippleSlope(pXY, 64.0, 1024, WeatherTime, 1.0);
            float2 r2 = U.rippleSlope(pXY + 23.0, 32.0, 2048, WeatherTime * 1.18 + 3.7, 2.0);
            float2 rSlope = (r1 * 0.65 + r2 * 0.45) * (0.24 * puddle * RainIntensity * ripFade);
            wetN = normalize(wetN + ShelterRight.xyz * rSlope.x + ShelterForward.xyz * rSlope.y);
        }
    }
}

// Glossy downward-running water streaks on steep hull sides.
if (steepMask > 0.01)
{
    // Exact integer mixes and periods dividing 65536 cm repeat identically across coarse origin boundaries in X, Y and Z.
    float s1 = U.noise2p(float2((pXY.x + pXY.y) / 16.0, (pH + WeatherTime * 42.0) / 128.0), int2(4096, 512));
    float s2 = U.noise2p(float2((2.0 * pXY.x - pXY.y) / 32.0 + 11.4, (pH + WeatherTime * 28.0) / 256.0), int2(2048, 256));
    float streak = smoothstep(0.54, 0.82, s1 * 0.65 + s2 * 0.35) * steepMask * wHull;
    float streakR = max(0.06, PuddleRoughnessFloor * 0.55);
    wetR = lerp(wetR, min(wetR, streakR), streak * 0.85);
    wetCol = lerp(wetCol, wetCol * 0.88, streak * 0.5);
    wetN = normalize(wetN + ShelterUp.xyz * ((s1 - 0.5) * 0.14 * streak));
}

OutRoughness = lerp(wetR, snowR, OutSnowBlend);
OutWorldNormal = normalize(lerp(wetN, snowN, OutSnowBlend)) * side;
OutWetBlend = 1.0;
return lerp(wetCol, snowCol, OutSnowBlend);"""
SHELTER_DEBUG_HLSL = """float3 col = SceneColor.rgb;
if (ShelterActive < 0.5 || SceneDepth.r > 200000.0) return col;
float2 uv = float2(dot(RelPos, ShelterRight.xyz), dot(RelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return col;
float border = (uv.x < 0.004 || uv.x > 0.996 || uv.y < 0.004 || uv.y > 0.996) ? 1.0 : 0.0;
float d = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uv, 0).r;
float h = dot(RelPos, ShelterUp.xyz);
float shelterH = ShelterTopOffset - d;
float sheltered = (d > 0.0 && h < shelterH - ShelterBias) ? 1.0 : 0.0;
float3 tint = sheltered > 0.5 ? float3(0.95, 0.22, 0.12) : float3(0.12, 0.72, 0.92);
float alpha = sheltered > 0.5 ? 0.52 : 0.16;
float3 outCol = lerp(col, tint, alpha);
return lerp(outCol, float3(1.0, 0.92, 0.25), border * 0.85);"""


def weather_collection():
    """MPC_SCWeather: shelter height-map frame and weather amounts (FSCSkyShelter sets them at run time, WP-Y6)."""
    if ONLY and eal.does_asset_exist(ROOT + "/MPC_SCWeather"):
        mpc = unreal.load_asset(ROOT + "/MPC_SCWeather")
        scalars = list(mpc.get_editor_property("scalar_parameters"))
        vectors = list(mpc.get_editor_property("vector_parameters"))
        have_s = {str(p.get_editor_property("parameter_name")) for p in scalars}
        have_v = {str(p.get_editor_property("parameter_name")) for p in vectors}
        changed = False
        for name in WEATHER_SCALARS:
            if name not in have_s:
                p = unreal.CollectionScalarParameter()
                p.set_editor_property("parameter_name", name)
                p.set_editor_property("default_value", 0.0)
                scalars.append(p)
                changed = True
        for name in WEATHER_VECTORS:
            if name not in have_v:
                p = unreal.CollectionVectorParameter()
                p.set_editor_property("parameter_name", name)
                p.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
                vectors.append(p)
                changed = True
        if changed:
            mpc.set_editor_property("scalar_parameters", scalars)
            mpc.set_editor_property("vector_parameters", vectors)
            eal.save_loaded_asset(mpc)
            unreal.log(f"SC_MATERIAL {mpc.get_path_name()} collection updated")
        return mpc
    mpc = tools.create_asset("MPC_SCWeather", ROOT, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    scalars = []
    for name in WEATHER_SCALARS:
        p = unreal.CollectionScalarParameter()
        p.set_editor_property("parameter_name", name)
        p.set_editor_property("default_value", 0.0)
        scalars.append(p)
    vectors = []
    for name in WEATHER_VECTORS:
        p = unreal.CollectionVectorParameter()
        p.set_editor_property("parameter_name", name)
        p.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        vectors.append(p)
    mpc.set_editor_property("scalar_parameters", scalars)
    mpc.set_editor_property("vector_parameters", vectors)
    eal.save_loaded_asset(mpc)
    unreal.log(f"SC_MATERIAL {mpc.get_path_name()} collection")
    return mpc


def shelter_render_target(name):
    """512x512 R32f orthographic SceneDepth target written by FSCSkyShelter."""
    if ONLY and eal.does_asset_exist(ROOT + "/" + name):
        return unreal.load_asset(ROOT + "/" + name)
    rt = tools.create_asset(name, ROOT, unreal.TextureRenderTarget2D, unreal.TextureRenderTargetFactoryNew())
    rt.set_editor_property("render_target_format", unreal.TextureRenderTargetFormat.RTF_R32F)
    rt.set_editor_property("size_x", 512)
    rt.set_editor_property("size_y", 512)
    rt.set_editor_property("clear_color", unreal.LinearColor(100000.0, 0.0, 0.0, 0.0))
    rt.set_editor_property("auto_generate_mips", False)
    rt.set_editor_property("srgb", False)
    rt.set_editor_property("filter", unreal.TextureFilter.TF_NEAREST)
    rt.set_editor_property("address_x", unreal.TextureAddress.TA_CLAMP)
    rt.set_editor_property("address_y", unreal.TextureAddress.TA_CLAMP)
    eal.save_loaded_asset(rt)
    unreal.log(f"SC_MATERIAL {rt.get_path_name()} render_target")
    return rt


def shelter_debug_master():
    """M_SC_ShelterDebug: post-process overlay for sc.Weather.ShelterView (WP-Y6 PR 1)."""
    g = Graph("M_SC_ShelterDebug", unreal.BlendMode.BLEND_OPAQUE)
    g.m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    g.m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_SCENE_COLOR_AFTER_TONEMAPPING)
    scene_color = (g.node(unreal.MaterialExpressionSceneTexture, scene_texture_id=unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0), "Color")
    scene_depth = (g.node(unreal.MaterialExpressionSceneTexture, scene_texture_id=unreal.SceneTextureId.PPI_SCENE_DEPTH), "Color")
    world_pos = (g.node(unreal.MaterialExpressionWorldPosition), "")
    origin_hi = g.op(unreal.MaterialExpressionComponentMask, g.collection("ShelterOriginHi", vector=True, of=Graph.weather_collection),
                     names=("",), r=True, g=True, b=True, a=False)
    origin_lo = g.op(unreal.MaterialExpressionComponentMask, g.collection("ShelterOriginLo", vector=True, of=Graph.weather_collection),
                     names=("",), r=True, g=True, b=True, a=False)
    rel_pos = g.sub(g.sub(world_pos, origin_hi), origin_lo)
    tex = (g.node(unreal.MaterialExpressionTextureObject, texture=Graph.shelter_rt, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), "")
    pins = dict(SceneColor=scene_color, SceneDepth=scene_depth, RelPos=rel_pos, ShelterTex=tex)
    for name in ("ShelterActive", "ShelterInvWidth", "ShelterTopOffset", "ShelterBias"):
        pins[name] = g.collection(name, of=Graph.weather_collection)
    for name in ("ShelterRight", "ShelterForward", "ShelterUp"):
        pins[name] = g.collection(name, vector=True, of=Graph.weather_collection)
    colour = g.custom(SHELTER_DEBUG_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, **pins)
    out = g.node(unreal.MaterialExpressionSubstratePostProcess)
    g.link(*colour, out, "Color")
    g.out(out, "", MP.MP_FRONT_MATERIAL)
    return g.save()


RAIN_SHAFTS = """
// Reconstruct from the viewport ray. The post-process quad has no useful world depth of its own.
float2 ndc = GetViewportUV(Parameters) * float2(2, -2) + float2(-1, 1);
float2 screen = ndc / float2(ResolvedView.ViewToClip[0][0], ResolvedView.ViewToClip[1][1]);
float3 dir = normalize(ResolvedView.ViewForward + screen.x * ResolvedView.ViewRight + screen.y * ResolvedView.ViewUp);
float sceneDistance = DepthCm * 0.00001 * sqrt(1 + dot(screen, screen));
float distance = min(sceneDistance, 15);
[branch] if (distance <= 0.10) return SceneColor.rgb;
float3 eye = EyeCm * 0.00001;
float3 start = float3(dot(eye, East), dot(eye, North), dot(eye, Up));
float3 ray = float3(dot(dir, East), dot(dir, North), dot(dir, Up));
float2 offset = WindKm.xy + WindKm.z * Clock * float2(0.014, 0.005);
float eyeHeight = start.z + Altitude.x + Altitude.y + dot(start.xy, start.xy) * Altitude.z;
[branch] if (eyeHeight > LayerBase + LayerHeight + 0.32) return SceneColor.rgb;
float ceiling = LayerBase;
float underDeck = 1;
[branch] if (eyeHeight > LayerBase - 0.18)
{
    float2 xy = start.xy - offset;
    float3 contour = CloudNoise.SampleLevel(CloudNoiseSampler,
        float3(xy, (LayerBase + 0.1) * 1.35) / 5.7 + float3(0.17, 0.53, 0.31), 0).rgb;
    float3 localWeather = Cover.SampleLevel(CoverSampler, (xy + 2 * (contour.gb - 0.48)) / Tile + 0.5, 0).rgb;
    float base = LayerBase + LayerHeight * localWeather.g + 0.27 * (contour.b - 0.5);
    // Cloud colour is already composited and does not write scene depth. Suppress rain behind the visible deck.
    float deck = smoothstep(0.38, 0.72, localWeather.r);
    underDeck = 1 - deck * smoothstep(base - 0.14, base + 0.04, eyeHeight);
    ceiling = lerp(LayerBase, base, smoothstep(LayerBase - 0.18, LayerBase + 0.15, eyeHeight));
    [branch] if (underDeck < 0.001) return SceneColor.rgb;
}
float integral = 0;
float illumination = 0;
const float edges[9] = {0.1, 1.2, 2.4, 3.9, 5.7, 7.8, 10.1, 12.5, 15.0};
[unroll] for (int i = 0; i < 8; ++i)
{
    float width = max(0, min(distance, edges[i + 1]) - edges[i]);
    [branch] if (width > 0)
    {
        float travel = edges[i] + 0.5 * width;
        float3 p = start + travel * ray;
        float height = p.z + Altitude.x + Altitude.y + dot(p.xy, p.xy) * Altitude.z;
        [branch] if (height - 0.5 * width * abs(ray.z) < LayerBase + 0.75)
        {
            // Follow the fall back to the weather map. Use the cloud's contour coordinates at the foot of the layer.
            float2 xy = p.xy - offset - RainWind.xy * (max(0, LayerBase + 0.1 - height) / 760);
            float3 contour = CloudNoise.SampleLevel(CloudNoiseSampler,
                float3(xy, (LayerBase + 0.1) * 1.35) / 5.7 + float3(0.17, 0.53, 0.31), 0).rgb;
            float3 w = Cover.SampleLevel(CoverSampler, (xy + 2 * (contour.gb - 0.48)) / Tile + 0.5, 0).rgb;
            float cloud = smoothstep(0.68, 0.88, w.r) * smoothstep(0.12, 0.45, w.b - w.g);
            float feed = 0.68 * contour.r + 0.32 * contour.g;
            float3 strands = CloudNoise.SampleLevel(CloudNoiseSampler,
                float3(xy / 1.26, height / 7.2) + float3(0.41, 0.27, 0.82), 0).rgb;
            float column = cloud * smoothstep(0.47, 0.74, feed + 0.09 * (strands.r - 0.5));
            column *= lerp(0.63, 1, smoothstep(0.31, 0.76, strands.g));
            float base = LayerBase + LayerHeight * w.g + 0.27 * (contour.b - 0.5);
            // Integrate the fade across this ray interval so adjacent altitude bands do not reveal the steps.
            float dh = width * (ray.z + 2 * Altitude.z * dot(p.xy, ray.xy));
            float2 t = (height + float2(-0.5, 0.5) * dh - base + 0.05) / 0.36;
            float2 s = saturate(t);
            float2 area = s * s * s * (1 - 0.5 * s) + max(0, t - 1);
            float top = abs(dh) > 0.005 ? saturate(1 - (area.y - area.x) * (0.36 / dh))
                                       : 1 - smoothstep(base - 0.05, base + 0.31, height);
            // Keep the ragged end without round holes made by a second threshold in the three-dimensional noise.
            float bottom = smoothstep(-0.22, 0.42, height - Altitude.y - (contour.g - 0.66) * 1.2
                                      - (strands.r - 0.5) * 0.22);
            float nearEdge = lerp(1.15, 0.39, smoothstep(0.31, 0.84, column));
            float range = smoothstep(0.10, nearEdge, travel) * (1 - smoothstep(12, 15, travel));
            float density = width * column * top * bottom * range;
            integral += density;
            illumination += density * lerp(0.18, 0.09, saturate((w.b - w.g) * w.r));
        }
    }
}
// Air and its existing ground fog are already composited. Added rain extinction starts beyond that fog's 100 m.
float farFade = 1 - smoothstep(75, 145, sceneDistance);
float transitionToSky = smoothstep(80, 145, sceneDistance);
float slope = ray.z + Altitude.z * (2 * dot(start.xy, ray.xy) + distance * dot(ray.xy, ray.xy));
float crossing = (ceiling - eyeHeight) / (abs(slope) > 1e-5 ? slope : (slope >= 0 ? 1e-5 : -1e-5));
float rainStart = slope < 0 ? max(0.10, crossing) : 0.10;
float rainEnd = slope >= 0 ? min(distance, crossing) : distance;
float veilDistance = max(0, rainEnd - rainStart) * farFade;
float dayExtinction = 0.68 * pow(saturate(Rain), 1.36);
float extinction = min(dayExtinction, NightExtinction + dayExtinction * Daylight);
float background = dot(SceneColor.rgb, float3(0.2126, 0.7152, 0.0722));
float shaftOpacity = 0.73 * (1 - exp2(-1.18 * Rain * integral));
float shaftDepth = -log(1 - shaftOpacity);
// Night has no emissive rain. Cap the combined curtain and veil using the scene's existing illumination.
float opacity = 1 - exp(-min(shaftDepth + extinction * veilDistance,
    lerp(NightExtinction * Rain * max(0, distance - 0.10), 80, Daylight)) * underDeck);
float shaftShare = shaftDepth / max(shaftDepth + extinction * veilDistance, 0.001);
float3 airLight = ShaftLight.rgb * lerp(0.19, min(0.15, illumination / max(integral, 0.001)), shaftShare);
airLight.b = min(airLight.b, 0.5 * (airLight.r + airLight.g));
float airLuma = dot(airLight, float3(0.2126, 0.7152, 0.0722));
float skyCap = 0.59 * background;
airLight *= lerp(1, min(1, skyCap / max(airLuma, 0.001)), transitionToSky);
return lerp(SceneColor.rgb, airLight, opacity);
"""


def rain_shafts_master():
    g = Graph("M_SC_RainShafts", unreal.BlendMode.BLEND_OPAQUE)
    g.m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    g.m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_SCENE_COLOR_BEFORE_DOF)
    scene = (g.node(unreal.MaterialExpressionSceneTexture, scene_texture_id=unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0), "Color")
    depth = part(g, (g.node(unreal.MaterialExpressionSceneTexture, scene_texture_id=unreal.SceneTextureId.PPI_SCENE_DEPTH), "Color"), "r")
    eye = (g.node(unreal.MaterialExpressionCameraPositionWS), "")

    def texture(name, asset):
        return (g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name=name,
                       texture=unreal.load_asset(ROOT + "/" + asset), sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), "")

    colour = g.custom(RAIN_SHAFTS, unreal.CustomMaterialOutputType.CMOT_FLOAT3, SceneColor=scene, DepthCm=depth,
                      EyeCm=eye, East=g.vector("East", (1, 0, 0)),
                      North=g.vector("North", (0, 1, 0)), Up=g.vector("Up", (0, 0, 1)),
                      WindKm=g.vector("WindKm", (0, 0, 0)), RainWind=g.vector("RainWind", (0, 0, 0)),
                      Altitude=g.vector("CloudAltitude", (0, 0, 0)), ShaftLight=g.vector("ShaftLight", (0, 0, 0)),
                      Clock=(g.node(unreal.MaterialExpressionTime), ""), Tile=g.scalar("TileKm", 96),
                      LayerBase=g.scalar("LayerBaseKm", 1.5), LayerHeight=g.scalar("LayerHeightKm", 5),
                      Cover=texture("Coverage", "T_SC_CloudStorm"), CloudNoise=texture("CloudNoise", "T_SC_CloudNoise"),
                      Rain=g.scalar("Rain", 0), Daylight=g.scalar("RainDaylight", 1),
                      NightExtinction=g.scalar("RainNightExtinction", 0.45))
    out = g.node(unreal.MaterialExpressionSubstratePostProcess)
    g.link(*colour, out, "Color")
    g.out(out, "", MP.MP_FRONT_MATERIAL)
    return g.save()


PRECIP_VS_HLSL = """if (PrecipAmount <= 0.001 || ShelterActive < 0.5)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float sx = UV1.x;
float sy = UV1.y;
float sz = UV2.x;
float layer = UV2.y;

bool snow = FlutterAmp > 0.01;
bool blizzard = snow && PrecipAmount > 0.95;
float gust = 0.62 * cos(WeatherTime * 0.84) + 0.38 * cos(WeatherTime * 1.47 + sz * 2.5);
float density = blizzard ? 0.91 + 0.15 * gust : PrecipAmount;
float fadeSeed = frac(layer * 7.31 + sz * 3.17);
float dropActive = smoothstep(fadeSeed * 0.85, fadeSeed * 0.85 + 0.15, density);
if (dropActive <= 0.001)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}

// Three world-locked shells concentrated in the first 30 m (all exact divisors of 65,536 cm and strictly inside the 80 m shelter map).
// The broad outer shell carries most snow sprites.
float3 B = (layer < (snow ? 0.046 : 0.25)) ? float3(819.2, 819.2, 819.2)
         : ((layer < (snow ? 0.24 : 0.65)) ? float3(1638.4, 1638.4, 1638.4)
                           : float3(3276.8, 3276.8, 2048.0));

float sizeSeed = frac(layer * 17.31 + sx * 7.13);
float alphaSeed = frac(layer * 43.17 + sy * 19.73);
float dropFall = FallSpeed * lerp(0.80, 1.25, sizeSeed);
float3 windB = float3(dot(WeatherWind.xyz, ShelterRight.xyz), dot(WeatherWind.xyz, ShelterForward.xyz), 0.0) * WindDriftScale;
float3 velB = windB + float3(0.0, 0.0, -dropFall);
float gustTravel = blizzard ? (0.32 * sin(WeatherTime * 0.84) + 0.12 * sin(WeatherTime * 1.47 + sz * 2.5)) : 0.0;

// World-space wrapping around the camera (walking or turning the head never drags a drop).
float3 camTile = CamRelPos + ShelterOriginLo.xyz;
float3 camB = float3(dot(camTile, ShelterRight.xyz), dot(camTile, ShelterForward.xyz), dot(camTile, ShelterUp.xyz));
float flutterTime = WeatherTime * FlutterFreq * lerp(0.65, 1.4, alphaSeed);
float3 flutter = FlutterAmp > 0.01
    ? float3(sin(flutterTime + layer * 62.8318), cos(flutterTime * 0.83 + sx * 62.8318), 0.0) * FlutterAmp
    : float3(0.0, 0.0, 0.0);
float3 seedPos = float3(sx, sy, sz);
[branch] if (FlutterAmp > 0.01)
{
    // Break the lattice visible when small bright flakes cross a dark background.
    uint seed = uint(sx * 65535.0) + 65537u * uint(sy * 65535.0);
    uint3 h = seed.xxx ^ uint3(0xa511e9b3u, 0x63d83595u, 0xf3cb9143u);
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    seedPos = frac(seedPos + (float3(h & 0xffffu) / 65535.0 - 0.5) * 0.12);
}
float3 baseB = seedPos * B + velB * WeatherTime + windB * gustTravel + flutter;
float3 localB = frac((baseB - camB) / B + 0.5) * B - 0.5 * B;
float3 centerOffset = ShelterRight.xyz * localB.x + ShelterForward.xyz * localB.y + ShelterUp.xyz * localB.z;

// Flight-speed cross-fade (40..80 m/s) into travel-aligned streaks with clamped length (no dotted lines at 200+ m/s).
float3 camVel = WeatherCamVel.xyz;
float speedMS = length(camVel) * 0.01;
float airborne = snow ? 1.0 : 1.0 - smoothstep(60.0, 150.0, speedMS);
if (airborne <= 0.001)
{
    OutAlpha = 0.0;
    return 0;
}
float flightBlend = smoothstep(40.0, 80.0, speedMS);
float3 velWorld = ShelterRight.xyz * velB.x + ShelterForward.xyz * velB.y + ShelterUp.xyz * velB.z;
float3 relVel = velWorld - camVel;
float relLen = length(relVel);
float3 axis = relLen > 1.0 ? (relVel / relLen) : -ShelterUp.xyz;

float lenStanding = SpriteLength * lerp(0.62, 1.45, sizeSeed);
float lenFlight = snow ? clamp(speedMS * 0.52, lenStanding, 115.0)
                       : clamp(speedMS * 1.05, lenStanding, max(lenStanding, 145.0));

// Shelter clip in VS: terminate the streak right at the sheltering surface (not at its centre), suppress outside map.
float3 centerRel = CamRelPos + centerOffset;
float2 uvS = float2(dot(centerRel, ShelterRight.xyz), dot(centerRel, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvS.x < 0.0 || uvS.x > 1.0 || uvS.y < 0.0 || uvS.y > 1.0)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float d = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvS, 0).r;
if (d <= 0.0)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float sh = ShelterTopOffset - d;
bool drift = blizzard && layer > 0.24 && layer < 0.41 && speedMS < 40.0;
if (drift)
{
    // Use the exposed surface directly below each flake. A low sheet follows wind over ground and deck.
    float height = lerp(12.0, 125.0, sz * sz);
    centerOffset += ShelterUp.xyz * (sh + height - dot(centerRel, ShelterUp.xyz));
    localB.z = dot(centerOffset, ShelterUp.xyz);
    float3 alongWind = ShelterRight.xyz * windB.x + ShelterForward.xyz * windB.y;
    axis = normalize(alongWind + float3(0, 0, -1.0));
    lenStanding = lerp(8.0, 19.0, sizeSeed);
}
else if (blizzard) lenStanding *= lerp(1.68, 3.0, alphaSeed);
float halfLen = 0.5 * lerp(lenStanding, lenFlight, flightBlend);

float3 pA = centerOffset - axis * halfLen;
float3 pB = centerOffset + axis * halfLen;
float hA = dot(CamRelPos + pA, ShelterUp.xyz);
float hB = dot(CamRelPos + pB, ShelterUp.xyz);
if (hA < hB)
{
    float th = hA; hA = hB; hB = th;
    float3 tp = pA; pA = pB; pB = tp;
}
if (hA <= sh + 2.0)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
if (hB < sh + 2.0)
{
    float tClip = saturate((hA - (sh + 2.0)) / max(hA - hB, 1e-3));
    pB = lerp(pA, pB, tClip);
}

float3 midOff = 0.5 * (pA + pB);
float dist = length(midOff);
// Keep a clean near-camera exclusion so no sprite cuts through the lens, and stay fine nearby.
float nearFade = snow ? smoothstep(120.0, 290.0, dist) : smoothstep(85.0, 220.0, dist);
if (nearFade <= 0.001)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float maxFrac = max(abs(localB.x) / (0.5 * B.x), max(abs(localB.y) / (0.5 * B.y), abs(localB.z) / (0.5 * B.z)));
float edgeFade = 1.0 - smoothstep(0.68, 0.98, maxFrac);

float3 viewDir = midOff / max(dist, 1.0);
float3 segVec = pB - pA;
float segLen = length(segVec);
float3 segDir = segLen > 1e-3 ? (segVec / segLen) : axis;
float3 sideRaw = cross(segDir, viewDir);
float sideLen = length(sideRaw);
float3 fallback = abs(dot(viewDir, ShelterUp.xyz)) < 0.95 ? cross(ShelterUp.xyz, viewDir) : cross(ShelterRight.xyz, viewDir);
float3 side = sideLen > 0.05 ? (sideRaw / sideLen) : normalize(fallback);
float3 upFallback = normalize(cross(viewDir, side));

// Keep the screen floor for streaks. Fade calm flakes before they fall below a pixel.
float nearThin = lerp(0.55, 1.0, smoothstep(85.0, 380.0, dist));
float width = SpriteWidth;
if (snow) width *= lerp(0.92, 0.68, smoothstep(350.0, 1650.0, dist)) * (blizzard ? 0.57 : 1.0);
float widthVar = snow ? lerp(0.54, 1.35, sizeSeed) : lerp(0.60, 1.40, sizeSeed);
float baseHalfW = 0.5 * lerp(width, snow ? 0.48 : 0.65, flightBlend) * nearThin
                * widthVar * lerp(1.0, 1.35, flightBlend);
float minHalfW = dist * lerp(snow ? 0.0008 : 0.00055, snow ? 0.00035 : 0.00055, flightBlend);
float flakeVisibility = 1.0;
if (snow && !blizzard && flightBlend < 1.0)
{
    // Measure the visible core of the soft flake instead of the full quad.
    float widthPixels = 0.60 * baseHalfW * ResolvedView.ViewSizeAndInvSize.x * ResolvedView.ViewToClip[0][0] / max(dist, 1.0);
    flakeVisibility = lerp(smoothstep(0.46, 0.88, widthPixels), 1.0, flightBlend);
    minHalfW *= flightBlend;
}
float halfW = max(baseHalfW, minHalfW);
float thinAtten = saturate(baseHalfW / max(halfW, 1e-4));

float vAlong = UV0.y;
float uSide = UV0.x * 2.0 - 1.0;
float headOnPad = (1.0 - smoothstep(0.05, 0.35, sideLen)) * halfW * 3.0;
float3 quadPos = lerp(pA, pB, vAlong) + side * (uSide * halfW) + upFallback * ((vAlong * 2.0 - 1.0) * headOnPad);

float opacityVar = lerp(lerp(0.28, 1.15, alphaSeed * alphaSeed), lerp(0.53, 1.15, alphaSeed), saturate(FlutterAmp));
float flightAlpha = snow ? 0.29 * smoothstep(0.15, 0.43, sideLen)
                        * lerp(1.0, 0.66, smoothstep(450.0, 1600.0, dist))
                        : smoothstep(0.04, 0.24, sideLen);
float lightSpread = snow ? 1.0 : lenStanding / max(2 * halfLen, lenStanding);
OutAlpha = SpriteOpacity * dropActive * nearFade * edgeFade * opacityVar * flakeVisibility * airborne * lightSpread
         * pow(thinAtten, snow ? 0.28 : 0.45) * lerp(drift ? 0.48 : (blizzard ? 0.78 : 1.0), flightAlpha, flightBlend);
return quadPos;"""

PRECIP_CABIN_CLIP = """
float4 hull = 0;
[branch] if (CabinSegments > 0 || CabinShelterUp.w > 0)
{
    float3 fromEye = GetTranslatedWorldPosition(Parameters) - ResolvedView.TranslatedWorldCameraOrigin;
    float4 relative = float4(fromEye, 1);
    hull = float4(dot(relative, CabinX), dot(relative, CabinY), dot(relative, CabinZ), 1);
    int cursor = 0;
    [loop] for (int i = 0; i < (int)CabinSegments; ++i)
    {
        float4 header[5];
        [unroll] for (int j = 0; j < 5; ++j)
            header[j] = CabinGeometry.Load(int3((cursor + j) % 256, (cursor + j) / 256, 0));
        cursor += 5;
        int shape = (int)header[3].w;
        int count = (int)header[4].w;
        float3 p = float3(dot(hull, header[0]), dot(hull, header[1]), dot(hull, header[2]));
        if (all(p >= header[3].xyz) && all(p <= header[4].xyz))
        {
            if (shape == 0) return 0;
            bool inside = false;
            if (shape == 1)
            {
                int prev = cursor + count - 1;
                float2 a = CabinGeometry.Load(int3(prev % 256, prev / 256, 0)).xy - p.xy;
                [loop] for (int j = cursor; j < cursor + count; ++j)
                {
                    float2 b = CabinGeometry.Load(int3(j % 256, j / 256, 0)).xy - p.xy;
                    if ((a.y > 0) != (b.y > 0) && a.x - a.y * (b.x - a.x) / (b.y - a.y) > 0) inside = !inside;
                    a = b;
                }
            }
            else
            {
                [loop] for (int j = cursor; j < cursor + count; j += 3)
                {
                    float3 v[3];
                    [unroll] for (int k = 0; k < 3; ++k)
                        v[k] = CabinGeometry.Load(int3((j + k) % 256, (j + k) / 256, 0)).xyz - p;
                    float3 e = float3(v[1].x * v[2].y - v[1].y * v[2].x,
                                      v[2].x * v[0].y - v[2].y * v[0].x,
                                      v[0].x * v[1].y - v[0].y * v[1].x);
                    // Give a shared edge to one triangle only, including when a ray hits a vertex.
                    float3 tie = float3(v[2].y - v[1].y, v[0].y - v[2].y, v[1].y - v[0].y);
                    float3 tie2 = float3(v[1].x - v[2].x, v[2].x - v[0].x, v[0].x - v[1].x);
                    bool3 side = (e > 0) | ((e == 0) & ((tie > 0) | ((tie == 0) & (tie2 > 0))));
                    float area = e.x + e.y + e.z;
                    if ((all(side) || !any(side)) && abs(area) > 1e-8 &&
                        dot(e, float3(v[0].z, v[1].z, v[2].z)) * area > 0) inside = !inside;
                }
            }
            if (inside) return 0;
        }
        cursor += count;
    }
}
"""

PRECIP_CABIN_SHELTER = """
[branch] if (CabinShelterUp.w > 0 && pixOpen > 0)
{
    float3 captured = float3(dot(hull, CabinShelterX), dot(hull, CabinShelterY), dot(hull, CabinShelterZ));
    float2 uv = float2(dot(captured, ShelterRight.xyz), dot(captured, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
    if (all(uv >= 0) && all(uv <= 1))
    {
        float depth = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uv, 0).r;
        float roofAbove = ShelterTopOffset - depth - dot(captured, ShelterUp.xyz);
        float3 roofInShip = hull.xyz + CabinShelterUp.xyz * roofAbove;
        // Attribute the captured roof to the ship. Its bounds never clip a particle by themselves.
        if (depth > 0 && all(roofInShip >= CabinRoofMin.xyz) && all(roofInShip <= CabinRoofMax.xyz))
            pixOpen = min(pixOpen, smoothstep(-2.0, 4.0, -roofAbove));
    }
}
"""

PRECIP_PS_HLSL = """if (VertexAlpha <= 0.001 || ShelterActive < 0.5) return 0.0;
""" + PRECIP_CABIN_CLIP + """
float2 uvP = float2(dot(PixRelPos, ShelterRight.xyz), dot(PixRelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvP.x < 0.0 || uvP.x > 1.0 || uvP.y < 0.0 || uvP.y > 1.0) return 0.0;
float dP = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvP, 0).r;
if (dP <= 0.0) return 0.0;
float hP = dot(PixRelPos, ShelterUp.xyz);
float pixOpen = smoothstep(-2.0, 6.0, hP - (ShelterTopOffset - dP));
""" + PRECIP_CABIN_SHELTER + """
float u = abs(UV0.x * 2.0 - 1.0);
float v = UV0.y;
float rainShape = exp(-u * u * 3.0) * (1.0 - u * u) * smoothstep(0.0, 0.28, v) * smoothstep(1.0, 0.82, v) * lerp(0.50, 1.0, v);
float shape = rainShape;
[branch] if (SpriteShape > 0.5)
{
    float flakeBlend = 1.0 - smoothstep(40.0, 80.0, length(WeatherCamVel.xyz) * 0.01);
    float softStreak = (1.0 - smoothstep(0.0, 1.0, u))
                     * (1.0 - smoothstep(0.0, 1.0, abs(2.0 * v - 1.0)));
    float2 c = UV0 * 2.0 - 1.0;
    c.x += c.y * lerp(-0.4, 0.4, UV1.x);
    c.y *= lerp(1.1, 1.6, UV1.y);
    float2 lobe = float2(lerp(-0.33, 0.33, UV1.x), lerp(-0.35, 0.35, UV1.y));
    float core = length(c);
    float edge = min(core, length(c - lobe) * 1.35);
    float snowShape = (1.0 - smoothstep(0.19, 0.89, edge));
    snowShape *= 1.0 - smoothstep(0.76, 1.0, max(u, abs(2.0 * v - 1.0)));
    float standing = lerp(snowShape, softStreak, smoothstep(0.82, 1.0, PrecipAmount) * 0.72);
    shape = lerp(softStreak, standing, flakeBlend);
}
return saturate(VertexAlpha * pixOpen * shape);"""

SPLASH_VS_HLSL = """if (PrecipAmount <= 0.001 || ShelterActive < 0.5)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}
float speedMS = length(WeatherCamVel.xyz) * 0.01;
float groundFade = 1.0 - smoothstep(25.0, 55.0, speedMS);
if (groundFade <= 0.001)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

float sx = UV1.x;
float sy = UV1.y;
float phase = UV2.x;
float layer = UV2.y;

// Short varied splash cycle (0.15-0.28 s); each cycle hops to a fresh pseudo-random position in the box.
float lifeRate = lerp(3.6, 6.8, layer);
float cycle = floor(WeatherTime * lifeRate + phase);
float age = frac(WeatherTime * lifeRate + phase);
float jx = frac(sin(cycle * 127.1 + layer * 311.7) * 43758.5453);
float jy = frac(sin(cycle * 269.5 + sx * 183.3) * 43758.5453);

float2 B = float2(2048.0, 2048.0);
float3 camTile = CamRelPos + ShelterOriginLo.xyz;
float2 camB = float2(dot(camTile, ShelterRight.xyz), dot(camTile, ShelterForward.xyz));
float2 baseB = float2(frac(sx + jx), frac(sy + jy)) * B;
float2 localB = frac((baseB - camB) / B + 0.5) * B - 0.5 * B;
float3 horizOff = ShelterRight.xyz * localB.x + ShelterForward.xyz * localB.y;

float2 uvS = float2(dot(CamRelPos + horizOff, ShelterRight.xyz), dot(CamRelPos + horizOff, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvS.x < 0.0 || uvS.x > 1.0 || uvS.y < 0.0 || uvS.y > 1.0)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}
float d = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvS, 0).r;
if (d <= 0.0)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

// More splashes on elevated hard surfaces (hull tops / wings) than on flat soil using 2 cheap VS neighbor taps.
float stepUV = 350.0 * ShelterInvWidth;
float dN1 = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, saturate(uvS + float2(stepUV, 0.0)), 0).r;
float dN2 = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, saturate(uvS + float2(0.0, stepUV)), 0).r;
float isHardElevated = step(35.0, max(dN1, dN2) - d);
float duty = lerp(0.42, 0.85, isHardElevated);
if (frac(cycle * 0.381966 + layer) > duty * PrecipAmount)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

float surfaceH = ShelterTopOffset - d;
float camH = dot(CamRelPos, ShelterUp.xyz);
// Place splash right on the wet surface (+0.3 cm) and fade out completely by 12 m.
float3 baseOff = horizOff + ShelterUp.xyz * ((surfaceH + 0.3) - camH);
float dist = length(baseOff);
float distFade = smoothstep(35.0, 90.0, dist) * (1.0 - smoothstep(650.0, 1200.0, dist));
if (distFade <= 0.001)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

float3 viewDir = baseOff / max(dist, 1.0);
float3 sideRaw = cross(ShelterUp.xyz, viewDir);
float sideLen = length(sideRaw);
float3 side = sideLen > 0.05 ? (sideRaw / sideLen) : ShelterRight.xyz;

// Strictly <= 6 cm wide (halfW <= 3.0 cm) and <= 4 cm tall for ordinary raindrops.
float sizeSeed = frac(layer * 29.7 + sy * 13.1);
float halfW = lerp(1.5, 3.0, sizeSeed) * lerp(0.60, 1.0, age);
float height = lerp(2.2, 4.0, sizeSeed);
float uSide = UV0.x * 2.0 - 1.0;
float vUp = 1.0 - UV0.y;
float3 quadPos = baseOff + side * (uSide * halfW) + ShelterUp.xyz * (vUp * height);

OutSplash = float2(0.36 * distFade * groundFade * lerp(0.85, 1.18, isHardElevated), age);
return quadPos;"""

SPLASH_PS_HLSL = """float alpha = SplashData.x;
float age = SplashData.y;
if (alpha <= 0.001 || ShelterActive < 0.5) return 0.0;
""" + PRECIP_CABIN_CLIP + """
float2 uvP = float2(dot(PixRelPos, ShelterRight.xyz), dot(PixRelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvP.x < 0.0 || uvP.x > 1.0 || uvP.y < 0.0 || uvP.y > 1.0) return 0.0;
float dP = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvP, 0).r;
if (dP <= 0.0) return 0.0;
float hP = dot(PixRelPos, ShelterUp.xyz);
float pixOpen = smoothstep(-2.0, 4.0, hP - (ShelterTopOffset - dP));
""" + PRECIP_CABIN_SHELTER + """
float x = UV0.x * 2.0 - 1.0;
float y = 1.0 - UV0.y;
// Guaranteed zero on all four quad borders so motion blur or mip edges never clip into rectangles.
float edgeMask = smoothstep(0.0, 0.16, UV0.x) * smoothstep(1.0, 0.84, UV0.x)
               * smoothstep(0.0, 0.14, y) * smoothstep(1.0, 0.84, y);
float lift = sin(age * 3.14159265);
float env = lift * pow(max(1.0 - age, 0.0), 0.35);
float spread = lerp(0.18, 0.62, age);
float peakY = lerp(0.18, 0.66, lift);

// Continuous thin flared water cup + three tiny pinpoint crown droplets (no disconnected base bar).
float cupW = abs(x) / max(spread, 0.05);
float cupH = peakY * (0.35 + 0.65 * smoothstep(0.0, 1.0, cupW));
float cup = exp(-pow((y - cupH * 0.55) / max(cupH * 0.45, 0.08), 2.0) * 2.6) * smoothstep(1.22, 0.72, cupW) * 0.38;
float2 p1d = float2(x + spread, y - peakY * 0.86);
float2 p2d = float2(x - spread, y - peakY * 0.86);
float2 p3d = float2(x, y - peakY * 1.02);
float p1 = exp(-dot(p1d, p1d) * 95.0);
float p2 = exp(-dot(p2d, p2d) * 95.0);
float p3 = exp(-dot(p3d, p3d) * 110.0);
float crown = saturate(max(cup, max(max(p1, p2), p3) * 0.85)) * edgeMask;
return saturate(alpha * env * crown * pixOpen);"""


def _weather_rel_pos(g, exclude_wpo):
    mode = (unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS
            if exclude_wpo else unreal.WorldPositionIncludedOffsets.WPT_DEFAULT)
    wp = (g.node(unreal.MaterialExpressionWorldPosition, world_position_shader_offset=mode), "")
    hi = g.op(unreal.MaterialExpressionComponentMask, g.collection("ShelterOriginHi", vector=True, of=Graph.weather_collection),
              names=("",), r=True, g=True, b=True, a=False)
    lo = g.collection("ShelterOriginLo", vector=True, of=Graph.weather_collection)
    lo_rgb = g.op(unreal.MaterialExpressionComponentMask, lo, names=("",), r=True, g=True, b=True, a=False)
    return g.sub(g.sub(wp, hi), lo_rgb), lo


def precip_cabin_geometry(g):
    planes = {name: (g.vector(name, (0, 0, 0, 0), "Weather")[0], "RGBA")
              for name in ("CabinX", "CabinY", "CabinZ", "CabinShelterX", "CabinShelterY", "CabinShelterZ",
                           "CabinShelterUp", "CabinRoofMin", "CabinRoofMax")}
    texture = g.node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="CabinGeometry",
                     texture=Graph.grey_linear, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR)
    return dict(planes, CabinSegments=g.scalar("CabinSegments", 0, "Weather"), CabinGeometry=(texture, ""))


def weather_precip_master():
    """M_SC_WeatherPrecip: camera-wrapped rain/snow streaks + flight-speed cross-fade (WP-Y6 PR 3a, TLM_VolumetricNonDirectional)."""
    g = Graph("M_SC_WeatherPrecip", unreal.BlendMode.BLEND_TRANSLUCENT,
              unreal.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL, two_sided=True)
    g.m.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_AFTER_DOF)
    g.m.set_editor_property("used_with_skeletal_mesh", False)
    g.m.set_editor_property("used_with_instanced_static_meshes", False)
    g.m.set_editor_property("used_with_static_lighting", False)
    cam_rel, origin_lo = _weather_rel_pos(g, exclude_wpo=True)
    pix_rel, _ = _weather_rel_pos(g, exclude_wpo=False)
    tex = (g.node(unreal.MaterialExpressionTextureObject, texture=Graph.shelter_rt, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), "")
    uv0 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
    uv1 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=1), "")
    uv2 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=2), "")
    f1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
    f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
    mpc_s = {n: g.collection(n, of=Graph.weather_collection)
             for n in ("ShelterActive", "ShelterInvWidth", "ShelterTopOffset", "WeatherTime")}
    mpc_v = {n: g.collection(n, vector=True, of=Graph.weather_collection)
             for n in ("ShelterRight", "ShelterForward", "ShelterUp", "WeatherWind", "WeatherCamVel")}
    precip_amount = g.scalar("PrecipAmount", 0.0, "Weather")
    sprite_shape = g.scalar("SpriteShape", 0.0, "Weather")
    vs = g.custom(
        PRECIP_VS_HLSL, f3, outputs=(("OutAlpha", f1),),
        UV0=uv0, UV1=uv1, UV2=uv2, CamRelPos=cam_rel, ShelterOriginLo=origin_lo, ShelterTex=tex,
        PrecipAmount=precip_amount,
        FallSpeed=g.scalar("FallSpeed", 900.0, "Weather"),
        WindDriftScale=g.scalar("WindDriftScale", 1.0, "Weather"),
        FlutterAmp=g.scalar("FlutterAmp", 0.0, "Weather"),
        FlutterFreq=g.scalar("FlutterFreq", 0.0, "Weather"),
        SpriteWidth=g.scalar("SpriteWidth", 0.65, "Weather"),
        SpriteLength=g.scalar("SpriteLength", 24.0, "Weather"),
        SpriteOpacity=g.scalar("SpriteOpacity", 0.55, "Weather"),
        **mpc_s, **mpc_v,
    )
    g.out(*vs, MP.MP_WORLD_POSITION_OFFSET)
    vi = g.node(unreal.MaterialExpressionVertexInterpolator)
    g.link(vs[0], "OutAlpha", vi, "Input")
    ps_alpha = g.custom(
        PRECIP_PS_HLSL, f1,
        UV0=uv0, UV1=uv1, VertexAlpha=(vi, ""), PixRelPos=pix_rel, ShelterTex=tex,
        PrecipAmount=precip_amount, SpriteShape=sprite_shape,
        ShelterActive=mpc_s["ShelterActive"], ShelterInvWidth=mpc_s["ShelterInvWidth"],
        ShelterTopOffset=mpc_s["ShelterTopOffset"],
        ShelterRight=mpc_v["ShelterRight"], ShelterForward=mpc_v["ShelterForward"], ShelterUp=mpc_v["ShelterUp"],
        WeatherCamVel=mpc_v["WeatherCamVel"],
        **precip_cabin_geometry(g),
    )
    # Full volumetric lighting (including local night lamps) + physical sky ambient bounce (0 at night) so drops never darken bright sky.
    sky_amb = g.op(unreal.MaterialExpressionComponentMask,
                   g.collection("WeatherSkyAmbient", vector=True, of=Graph.weather_collection),
                   names=("",), r=True, g=True, b=True, a=False)
    sky_amb = g.mul(sky_amb, g.lerp(g.const(1.0), g.const(1.33), sprite_shape))
    slab = g.slab(g.const3((0.95, 0.97, 1.0)), g.const3((0.04, 0.04, 0.04)), None, g.const(0.85), emissive=sky_amb, front=False)
    g.weight(slab, ps_alpha)
    return g.save()


def weather_splash_master():
    """M_SC_WeatherSplash: shelter-snapped ground and hull-top rain splashes (WP-Y6 PR 3a, TLM_VolumetricNonDirectional)."""
    g = Graph("M_SC_WeatherSplash", unreal.BlendMode.BLEND_TRANSLUCENT,
              unreal.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL, two_sided=True)
    g.m.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_AFTER_DOF)
    g.m.set_editor_property("used_with_skeletal_mesh", False)
    g.m.set_editor_property("used_with_instanced_static_meshes", False)
    g.m.set_editor_property("used_with_static_lighting", False)
    cam_rel, origin_lo = _weather_rel_pos(g, exclude_wpo=True)
    pix_rel, _ = _weather_rel_pos(g, exclude_wpo=False)
    tex = (g.node(unreal.MaterialExpressionTextureObject, texture=Graph.shelter_rt, sampler_type=ST.SAMPLERTYPE_LINEAR_COLOR), "")
    uv0 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0), "")
    uv1 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=1), "")
    uv2 = (g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=2), "")
    f1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
    f2 = unreal.CustomMaterialOutputType.CMOT_FLOAT2
    f3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
    mpc_s = {n: g.collection(n, of=Graph.weather_collection)
             for n in ("ShelterActive", "ShelterInvWidth", "ShelterTopOffset", "WeatherTime")}
    mpc_v = {n: g.collection(n, vector=True, of=Graph.weather_collection)
             for n in ("ShelterRight", "ShelterForward", "ShelterUp", "WeatherCamVel")}
    vs = g.custom(
        SPLASH_VS_HLSL, f3, outputs=(("OutSplash", f2),),
        UV0=uv0, UV1=uv1, UV2=uv2, CamRelPos=cam_rel, ShelterOriginLo=origin_lo, ShelterTex=tex,
        PrecipAmount=g.scalar("PrecipAmount", 0.0, "Weather"),
        **mpc_s, **mpc_v,
    )
    g.out(*vs, MP.MP_WORLD_POSITION_OFFSET)
    vi = g.node(unreal.MaterialExpressionVertexInterpolator)
    g.link(vs[0], "OutSplash", vi, "Input")
    ps_alpha = g.custom(
        SPLASH_PS_HLSL, f1,
        UV0=uv0, SplashData=(vi, ""), PixRelPos=pix_rel, ShelterTex=tex,
        ShelterActive=mpc_s["ShelterActive"], ShelterInvWidth=mpc_s["ShelterInvWidth"],
        ShelterTopOffset=mpc_s["ShelterTopOffset"],
        ShelterRight=mpc_v["ShelterRight"], ShelterForward=mpc_v["ShelterForward"], ShelterUp=mpc_v["ShelterUp"],
        **precip_cabin_geometry(g),
    )
    sky_amb = g.mul(g.op(unreal.MaterialExpressionComponentMask,
                         g.collection("WeatherSkyAmbient", vector=True, of=Graph.weather_collection),
                         names=("",), r=True, g=True, b=True, a=False), g.const(1.10))
    slab = g.slab(g.const3((0.92, 0.95, 1.0)), g.const3((0.04, 0.04, 0.04)), None, g.const(0.85), emissive=sky_amb, front=False)
    g.weight(slab, ps_alpha)
    return g.save()


def weather_surface_function():
    """MF_SC_WeatherSurface: shared weather surface modifier (WP-Y6 PR 2 wetness/puddles/runoff; PR 4 snow)."""
    path = ROOT + "/MF_SC_WeatherSurface"
    if ONLY and not (ONLY & WEATHER_MASTERS) and "MF_SC_WeatherSurface" not in ONLY and eal.does_asset_exist(path):
        return unreal.load_asset(path)
    # Edit in place when present so FunctionInput/FunctionOutput nodes keep their existing GUIDs
    # and rebuilding one master (e.g. M_SC_Ground) never breaks the other twelve callers.
    kept_in, kept_out = {}, {}
    if eal.does_asset_exist(path):
        fn = unreal.load_asset(path)
        for expr in list(mel.get_material_function_expressions(fn)):
            if isinstance(expr, unreal.MaterialExpressionFunctionInput):
                kept_in[str(expr.get_editor_property("input_name"))] = expr
            elif isinstance(expr, unreal.MaterialExpressionFunctionOutput):
                kept_out[str(expr.get_editor_property("output_name"))] = expr
            else:
                mel.delete_material_expression_in_function(fn, expr)
    else:
        fn = tools.create_asset("MF_SC_WeatherSurface", ROOT, unreal.MaterialFunction, unreal.MaterialFunctionFactoryNew())
    create = lambda cls, x, y=0: mel.create_material_expression_in_function(fn, cls, x, y)

    def link(src, out_pin, dst, in_pin=""):
        if not mel.connect_material_expressions(src, out_pin, dst, in_pin):
            raise RuntimeError(f"MF_SC_WeatherSurface: cannot link {src.get_name()}.{out_pin} -> {dst.get_name()}.{in_pin}")

    def mpc_param(name, x, y):
        node = create(unreal.MaterialExpressionCollectionParameter, x, y)
        node.set_editor_property("collection", Graph.weather_collection)
        node.set_editor_property("parameter_name", name)
        return node

    def mask_rgb(src, x, y):
        m = create(unreal.MaterialExpressionComponentMask, x, y)
        m.set_editor_property("r", True)
        m.set_editor_property("g", True)
        m.set_editor_property("b", True)
        m.set_editor_property("a", False)
        link(src, "", m, "")
        return m

    def get_in(name, typ, x, y, sort):
        node = kept_in.get(name) or create(unreal.MaterialExpressionFunctionInput, x, y)
        node.set_editor_property("input_name", name)
        node.set_editor_property("input_type", typ)
        node.set_editor_property("sort_priority", sort)
        return node

    in_albedo = get_in("Albedo", unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -1200, -300, 0)
    in_rough = get_in("Roughness", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -1200, -140, 1)
    in_normal = get_in("Normal", unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -1200, 20, 2)
    in_ext = get_in("Exterior", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -1200, 180, 3)
    in_ship = get_in("Ship", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -1200, 300, 4)
    in_ship.set_editor_property("use_preview_value_as_default", True)
    in_ship.set_editor_property("preview_value", unreal.Vector4(0.0, 0.0, 0.0, 0.0))

    # Two-part LWC world-origin subtraction (WorldPos - ShelterOriginHi - ShelterOriginLo) for 10,000 km precision.
    world_pos = create(unreal.MaterialExpressionWorldPosition, -1200, 360)
    sub_hi = create(unreal.MaterialExpressionSubtract, -720, 360)
    link(world_pos, "", sub_hi, "A")
    origin_hi = mpc_param("ShelterOriginHi", -1200, 480)
    link(mask_rgb(origin_hi, -960, 480), "", sub_hi, "B")
    origin_lo = mpc_param("ShelterOriginLo", -1200, 600)
    rel_pos = create(unreal.MaterialExpressionSubtract, -480, 360)
    link(sub_hi, "", rel_pos, "A")
    link(mask_rgb(origin_lo, -960, 600), "", rel_pos, "B")

    world_n = create(unreal.MaterialExpressionTransform, -720, 20)
    world_n.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
    world_n.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    link(in_normal, "", world_n, "Input")

    tex = create(unreal.MaterialExpressionTextureObject, -720, 720)
    tex.set_editor_property("texture", Graph.shelter_rt)
    tex.set_editor_property("sampler_type", ST.SAMPLERTYPE_LINEAR_COLOR)

    custom = create(unreal.MaterialExpressionCustom, -120, 0)
    custom.set_editor_property("description", "SCWeatherSurface")
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("code", WEATHER_SURFACE_HLSL)

    inputs = [
        ("Albedo", in_albedo), ("Roughness", in_rough), ("WorldNormal", world_n), ("Exterior", in_ext),
        ("Ship", in_ship), ("RelPos", rel_pos), ("ShelterTex", tex), ("ShelterOriginHi", origin_hi), ("ShelterOriginLo", origin_lo),
    ]
    for idx, name in enumerate(("ShelterActive", "ShelterInvWidth", "ShelterTopOffset", "ShelterBias",
                                "Wetness", "Drying", "RainIntensity", "SnowAmount", "WeatherTime", "PuddleRoughnessFloor")):
        inputs.append((name, mpc_param(name, -720, 840 + idx * 80)))
    for idx, name in enumerate(("ShelterRight", "ShelterForward", "ShelterUp", "WeatherWind")):
        inputs.append((name, mpc_param(name, -480, 840 + idx * 80)))

    custom_pins = []
    for name, _ in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        custom_pins.append(pin)
    custom.set_editor_property("inputs", custom_pins)

    extra_outputs = []
    for out_name, out_type in (("OutRoughness", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                               ("OutWorldNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                               ("OutWetBlend", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                               ("OutSnowBlend", unreal.CustomMaterialOutputType.CMOT_FLOAT1)):
        o = unreal.CustomOutput()
        o.set_editor_property("output_name", out_name)
        o.set_editor_property("output_type", out_type)
        extra_outputs.append(o)
    custom.set_editor_property("additional_outputs", extra_outputs)

    for name, node in inputs:
        link(node, "", custom, name)

    # Dry fast path outputs OutWetBlend = 0 -> lerp(Normal, ..., 0) keeps input Normal bit-identical.
    tan_n = create(unreal.MaterialExpressionTransform, 220, 140)
    tan_n.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
    tan_n.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
    link(custom, "OutWorldNormal", tan_n, "Input")
    norm_tan = create(unreal.MaterialExpressionNormalize, 440, 140)
    link(tan_n, "", norm_tan, "VectorInput")
    blend_n = create(unreal.MaterialExpressionLinearInterpolate, 640, 140)
    link(in_normal, "", blend_n, "A")
    link(norm_tan, "", blend_n, "B")
    link(custom, "OutWetBlend", blend_n, "Alpha")

    def get_out(name, x, y, sort):
        node = kept_out.get(name) or create(unreal.MaterialExpressionFunctionOutput, x, y)
        node.set_editor_property("output_name", name)
        node.set_editor_property("sort_priority", sort)
        return node

    out_albedo = get_out("Albedo", 900, -140, 0)
    link(custom, "", out_albedo, "")
    out_rough = get_out("Roughness", 900, 0, 1)
    link(custom, "OutRoughness", out_rough, "")
    out_normal = get_out("Normal", 900, 140, 2)
    link(blend_n, "", out_normal, "")
    out_snow = get_out("Snow", 900, 300, 3)
    link(custom, "OutSnowBlend", out_snow, "")

    mel.update_material_function(fn)
    eal.save_loaded_asset(fn)
    unreal.log(f"SC_MATERIAL {fn.get_path_name()} function")
    return fn


Graph.dirt_collection = dirt_collection()
Graph.wind_collection = wind_collection()
Graph.weather_collection = weather_collection()
Graph.shelter_rt = shelter_render_target("RT_SC_SkyShelter")
Graph.canopy_shelter_rt = shelter_render_target("RT_SC_CanopyShelter")
Graph.weather_function = weather_surface_function()
Graph.white = default_texture("T_SC_White", (255, 255, 255, 255), True, unreal.TextureCompressionSettings.TC_DEFAULT)
Graph.white_linear = default_texture("T_SC_WhiteLinear", (255, 255, 255, 255), False, unreal.TextureCompressionSettings.TC_MASKS)
Graph.black_linear = default_texture("T_SC_BlackLinear", (0, 0, 0, 255), False, unreal.TextureCompressionSettings.TC_MASKS)
Graph.grey_linear = grey_texture("T_SC_GreyLinear")
Graph.flat_normal = default_texture("T_SC_FlatNormal", (128, 128, 255, 255), False, unreal.TextureCompressionSettings.TC_NORMALMAP)
Graph.black = default_texture("T_SC_Black", (0, 0, 0, 255), True, unreal.TextureCompressionSettings.TC_DEFAULT)
SIDED = (("_TwoSided", False, True),)
MASTERS = {
    "M_SC_Illum": lambda n: variants(surface_master(n)),
    "M_SC_Illum_Blend": lambda n: variants(surface_master(n, second=True)),
    "M_SC_Illum_Blend_Translucent": lambda n: variants(surface_master(n, second=True, translucent=True), SIDED),
    "M_SC_HardSurface": lambda n: variants(hardsurface_master()),
    "M_SC_Layered": lambda n: variants(layered_master(n, LAYERS)),
    "M_SC_Fallback": lambda n: variants(surface_master(n)),
    "M_SC_Glass": lambda n: glass_master(),
    "M_SC_Screen": lambda n: variants(screen_master(), (("_Masked", True, False),)),
    "M_SC_Screen_Translucent": lambda n: screen_master(translucent=True),
    # is_double_sided decals keep reverse-facing triangles
    "M_SC_MeshDecal": lambda n: variants(decal_master(n, True), SIDED),
    "M_SC_MeshDecal_Relief": lambda n: variants(decal_master(n, False), SIDED),
    "M_SC_Translucent": lambda n: variants(translucent_master(), SIDED),
    **{f"M_SC_ProjectedDecal_{c}": lambda n, c=c: projected_decal_master(c) for c in range(1, 8)},
    "M_SC_Emissive_Unlit": lambda n: unlit_master(),
    "M_SC_Ping": lambda n: ping_master(),
    "M_SC_Particle_Additive": lambda n: particle_master(n, unreal.BlendMode.BLEND_ADDITIVE),
    "M_SC_Particle_Translucent": lambda n: particle_master(n, unreal.BlendMode.BLEND_TRANSLUCENT),
    "M_SC_Particle_Distortion": lambda n: distortion_master(),
    "M_SC_Vegetation": lambda n: variants(vegetation_master()),
    "M_SC_Vegetation_LeafTurn": lambda n: vegetation_master(rigid_leaves=True),
    "M_SC_Vegetation_Patch": lambda n: vegetation_master(rigid_leaves=True, patch=True),
    "M_SC_Organic": lambda n: variants(organic_master(n, False), SIDED),
    "M_SC_Organic_Wind": lambda n: variants(organic_master(n, True), SIDED),
    "M_SC_Ground": lambda n: ground_materials(),
    "M_SC_PlanetSea": lambda n: planet_sea_master(),
    "M_SC_Outdoors": lambda n: outdoors_master(),
    "M_SC_FogVolume": lambda n: fog_volume_master(),
    "M_SC_ShelterDebug": lambda n: shelter_debug_master(),
    "M_SC_RainShafts": lambda n: rain_shafts_master(),
    "M_SC_WeatherPrecip": lambda n: weather_precip_master(),
    "M_SC_WeatherSplash": lambda n: weather_splash_master(),
}
material_targets = set(MASTERS) | {"MF_SC_WeatherSurface"}
if ONLY - material_targets:
    raise RuntimeError(f"no such material: {sorted(ONLY - material_targets)}; known: {sorted(material_targets)}")
for master, make in MASTERS.items():
    if not ONLY or master in ONLY:
        make(master)
unreal.log("WP-U2 MATERIALS_OK")
