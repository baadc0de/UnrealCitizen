# Planet ground materials and ground cover (WP-N7, second pass)

Which Star Citizen ground textures, plants and rocks could dress a **generated** planet, what drives them and what they
cost. One biome of Hurston is followed from the planet's file to its textures and meshes. Nothing here reconstructs a
real planet (`docs/work-packages/WP-N7-planet-data-spike.md`, "Narrowed by the owner"), and whether any of it may be
used is the owner's decision (`docs/05-game-direction.md` §11).

LIVE `4.10.201.48085`, read on 2026-12-28. **[verified]**: read from the archive, or calculated from it and repeatable.
**[shader]**: read in the shader source that the archive's shader cache carries. **[inferred]**: from the client's code
(`StarCitizen.exe 4.10.201.48085 sub_<address>`), not checked in the running game.

## Answer

| Kit | What the archive has [verified] | What selects it | As a kit for a generator |
|---|---|---|---|
| Ground textures | 199 sets under `Data/Textures/planets/surface/ground` (sand 47, rock 39, soil 37, snow 26, ice 11, mud 11, city 9, gravel 8, other 11): colour, normal, smoothness, height. 77 normal maps for the medium scale under `medium` | One layer per climate cell, from tables in the planet's file | Plain tiling textures, all but a few without a colour of their own, so any layer can take any colour. The ground material has to be ours: it is one shader, not a material that the exporter writes |
| Plants, rocks | 1,982 plant and 1,032 rock meshes under `Data/Objects/planets` and `Data/Objects/planet`, nearly all with levels of detail. The presets use 961 meshes | Object presets | Meshes with levels of detail, textures and materials go through the present export. Our masters draw them ([below](#into-unreal)) |
| Placement rules | 590 object presets, `Data/Libs/ObjectPresets/**.opr`, plain JSON | Biome and ground layer | Readable in full, independent of any planet |
| Biomes | 2 to 41 brushes per body in its `.ale`: colours, layers, presets, each with weights. The reader reads 31 of the 32 bodies in LIVE and joins all 398 of their biomes that have climate cells; the other, `stanton2`, is a gas giant without brushes. | Temperature and humidity, 0–255 each | Readable in full. A generator can keep the brushes and make its own climate |

**What a generator has to supply:** temperature and humidity, height above water, the ground's normal, a spawn mask, a
random number per cell, and the distance to rivers. [The list per kit](#what-a-generator-has-to-supply) follows below.

**What one biome costs** ([numbers](#one-biome-in-numbers)): 37 MiB of ground textures, 298 MiB of textures and 52 meshes
for the plants and rocks at full size, and some 280,000 objects around the camera where they stand densest.

## The chain

1. **Planet** [verified]. `Data/ObjectContainers/PU/system/stanton/stanton1.socpak` holds `stanton1.ale` (CrCh, chunk
   type 0x11: JSON). `data.General` has the lists: `brushes` (24), `textureLayers.groundLayers` (32) and `mediumLayers`
   (16), `uniqueObjectPresetsGUIDs` (256 places, 57 set). `data` has the tables that index them.
2. **Climate tables** [verified]. 128 × 128 cells, the row is the temperature and the column the humidity:

   | Table | A cell holds |
   |---|---|
   | `brushIDLUT` | the brush: the biome |
   | `groundTexIDLUT` | bits 0–4 the ground layer, bits 5–7 the surface group (`biomeAccumulationParams.surfaceParams`: rock, gravel, sand, soil, mud) |
   | `objectPresetLUT` | the object preset (index into the GUID list) |
   | `nearColorGlossLUT`, `bedrockColorGlossLUT` | colour and smoothness of the ground and of bedrock, with mip levels |

   The game indexes them with the climate halved [inferred: sub_14043df80, sub_14043a500].
3. **Brush** [verified]. Two colours to vary between, for ground and for bedrock; ground layers with weights
   (`weightedLayerTextures`), each with a smoothness and, where wanted, an object preset that goes with this layer; sets of
   object presets with weights (`blendedObjectPresets`); presets for the banks of rivers, for coasts, cliffs and rocky
   banks (`*Dressing`).
4. **The tables follow from the brushes** [verified]. Each cell of a brush takes one of its layers and one of its sets by
   weight, and a place in the gradient. Its colour is the mix of the two gradient colours, with the cell's saturation and
   value offsets added in HSV. Recalculated over Hurston's cells, the median error is 1.6 of 255 for the ground and 0.9 for
   bedrock. A generator can therefore paint its own tables from brushes, and Hurston's tables are not needed.
5. **Object presets** [verified]. The GUIDs join to the `.opr` files: 57 of 57 for Hurston. A file carries its GUID
   inside, not in its name, so the reader reads all 590 to find one.

## Ground

**Textures** [verified]. A layer names only its diffuse file, `<name>/<name>_diff.dds`. Beside it are
`<name>_ddna.dds` (normal, with the smoothness in its alpha part) and `<name>_displ.dds` (height). The folder comes from
the client (sub_142745740), as does the ending of the height map (sub_1426fe380); the files of all layers of the biome
exist under these names. A layer also has a `surfaceTypeName` (`soil`, `rock_dense`; probably footsteps and
impacts [inferred]) and a `surfaceGroupName`: the dust, sand or mud that settles on the upper sides of rocks and
buildings that stand there, in the ground's colour [shader: `OrganicPlanetIntegration`].

**What selects a layer.** Only the climate cell. The ecosystem's climate map moves the climate by up to ±0.147 of its
range (`localTemperatureInfluence` and `localHumidityInfluence`, 75 of 255) [inferred: sub_1426bd230, sub_1425e95a0]: a
planet's coarse climate map (1024 × 1024) gets metre-scale variation from it. Slope and height choose no layer, except:

**Bedrock** [shader]. Slope is 1 − cos of the ground's angle. Beyond `fBedrockSlopeCutoff` (0.1, an angle of 26°)
the ground is bedrock: colour and smoothness from the bedrock table, the first ground layer, the first medium normal. The
amount beyond the cutoff is weighted with the local humidity, from 1 to 1.4.

**How layers meet** [shader: `PlanetTerrainPixelShader_V4`, `PlanetTerrainSurfaceShading`]. They are not blended by
weights. A pixel has one layer; noise of a tenth of a table cell breaks the border up. The large-scale
look comes from the colour table, which is filtered; the layer's textures are laid over that colour as detail. So a
layer's diffuse texture gives structure, not the ground's colour. The files agree: 182 of the 199 diffuse textures
average to middle grey, within 8 of 255 [verified]; moss, scrap metal and city ground are the exceptions.

**Game 5.0** (`5.0.205.51942`) packs the diffuse file anew: it holds no colour [shader: `PlanetTerrainPixelShader_V5`; the
files of 5 soils, 5 screes and 2 bedrocks agree]. R shifts hue and saturation by a tenth at most, 0.5 (linear) is no shift;
G is a lightness laid over the ground's colour, sRGB 0.5 changes nothing; B is the share of stones, which take the
bedrock's colour, and empty in a bedrock layer, which is stone everywhere. The roughness is the texture set's least one
(`fMinRoughness`, `fScreeMinRoughness`; 0.65 to 0.8) plus that of the smoothness file, both as GGX alpha. The ground
layers of a texture set name no tile size.

| Scale | Source | Size or range |
|---|---|---|
| Ground layer | `_diff`, `_ddna`, `_displ` | One tile is 2.67 m at the equator to 5.33 m at a pole (24 repeats per terrain UV unit of 64–128 m); repetition is hidden by random triangle tiles. Fades out from 50 m over 250 m |
| Displacement | `_displ` | 0.2 m from lowest to highest |
| Medium normal | layer ÷ 2 → `mediumLayers`; layers 28 to 31 all take the 15th, no layer the 16th | One tile is 64–128 m |
| Colour | near table; another set of tables from 80 m (`MidLUTDist`) and 1,200 m (`FarLUTDist`) | One texel is one climate cell |

The tile sizes are calculated from the shader's UV formula and Hurston's radius; the UVs are a stereographic projection
on two half spheres, so the tile grows towards a pole. A generator with its own projection can simply use 3–5 m.

## Plants and rocks

An object preset holds **groups**. Each has a probability, limits, and one of two kinds of content [verified]; how the
client uses them is [inferred] throughout this section.

**Objects** (`BrushProperties`: trees, bushes, boulders; sub_1426989f0, sub_142661430, sub_14274cf10, sub_14274e2f0).
The game spreads spawn points at least 31.5 m apart, in random order without a grid (Poisson disc sampling, 7 units of
4.5 m): about 640 per km², from a simulation with these numbers. A point takes one group; all the group's meshes gather
around it. This is the clustering.

**Ground cover** (`GroundCoverProperties`: grass, small stones; sub_1426665b0). A grid of 3.75 m cells close to the
camera. In each cell the first group that passes its limits puts all its meshes there.

| Rule | Field in the `.opr` | Meaning |
|---|---|---|
| Density | `nNumInstances`, `nInstances`, `probability` | Copies per spawn point or cell; chance of the group in per cent |
| Scale | `fMinScale`–`fMaxScale`, `fHumidScaleBias` | Uniform, evenly random; the bias lets the local climate move the upper end |
| Slope | `fMinSlope`–`fMaxSlope`; cover: `fGroundCoverMinSlope`–`Max` | 1 − cos of the angle; 0.175 is 34° |
| Height | `fMinElevation`–`fMaxElevation` | Metres above the water |
| Spawn mask | `fMinSpawnMask`–`fMaxSpawnMask` | Range of the ecosystem's mask map, 0–1: clearings and thickets |
| Bedrock | `bBedrockOnly`, `fBedrockOffset` | A group is for bedrock only, or never there |
| Clustering | `fRandomOffsetMin`–`Max`, `fXYOffset`, `iOffsetArray` | Distance from the spawn point; from the cell's centre. Or a fixed arrangement: the nodes of `objects/planets/helper_01/opr_offset_<NN>.cgf` (sub_142649350; 129 of 4,617 groups, none in the biome below). A place without an object holds `array_filler_box_01`, which nothing should draw |
| Alignment | `fAlignToNormalCoefficient`, `fAlignToSlopeCoefficient`, `bRandomRotationOnAllAxis`; cover: `bAlignToSurface` | Between upright and the ground's normal; turned down the slope; any rotation. Otherwise a random turn about the vertical |
| Evenness | `fPlaneMaxDistError` (cover) | The copy is left out where the ground is less even than this, in metres |
| Distance | `nMipLevel` (objects), `nViewDistanceRatio` (cover) | An object of level L is there up to about L + 1 km (`w_planetsideScatterLevelDist` 1,000 m; sub_1426581a0, sub_1426d5ad0). Cover exists in patches of at most 500 m |

- **There is no list of accepted surface types.** The link between ground and plants is the brush: a cell's layer and its
  preset are drawn together, and a layer with a preset of its own (`objectPresetGUID`) replaces the brush's sets.
  The only surface that a group asks for is bedrock.
- **Rivers and coasts** (sub_1426c01e0): the brush's own dressing, otherwise the planet's. The coast's preset replaces the
  biome's from `coastOPRElevationMin` to `Max` (−10,000 to 5 m) and mixes up to `coastOPRElevationBlendMax` (10 m); rivers
  reach 200 m (`riverMaxPerpDist`). What selects cliffs and rocky banks was not followed.
- **Plants change colour with the season** [shader; role `color_lookup` in
  `vendor/StarBreaker/docs/decomposed-export-contract.md`]: their colour is read from a small table, the season of the
  planet chooses the column. Parameters for a plant's health exist too (`DebugHealth`); what feeds them was not
  followed. The same mesh with another table (`corylus_02_sick`) is a new variety for one small texture.
- Presets also hold decals (234 in all files) and tokens (4: creatures). The reader lists them; the export leaves them out.
- 6 of the 590 presets name 19 meshes that the archive does not have, and one biome (`grey_obsidian_biome` of `nyx2` and
  `nyx3`) a preset that it does not have. The commands say so for each.

## One biome in numbers

Hurston's `savanna_dry_trees_01` [verified, commands below]: 549 of 16,384 climate cells, temperature rows 8–13, all
humidities. By the planet's coarse climate map it covers about 0.7 % of the surface.

**Ground.** Three layers, all of surface type `soil`:

| Layer | Texture set | Cells | Medium normal |
|---|---|---|---|
| 8 | `soil_rough_01` | 126 | `soil_rough_01` |
| 9 | `soil_rough_02` | 298 | `soil_rough_01` |
| 13 | `soil_rough_04` | 125 | `soil_rough_03` |

A set is 11.3 MiB with mips: colour 2048² BC1 (2.7), normal 2048² BC5 (5.3), smoothness 2048² BC4 (2.7), height 1024²
BC4 (0.7). A medium normal is 1024² BC5 (1.3). The biome's ground needs **36.7 MiB**; 32 layers with the 15 medium normals that
they reach, the most that a planet can use, would need 383 MiB.

**Plants and rocks.** Seven presets: four of the ground, one for river banks, two with creatures only.

| Preset | Cells | Comes with | Expected on level ground [inferred] |
|---|---|---|---|
| `savanna_shrubland_04` | 279 | layers 9 and 13 | 35 objects per point (22,000 per km²), 5,000 cover meshes per hectare |
| `savanna_woodland_01` | 128 | the brush's second set | 10 (6,400), 1,700 |
| `savanna_woodland_02` | 125 | the brush's third set | 32 (20,600), 3,200 |
| `hurston_savanna_grassland_dry_01` | 17 | the brush's first set | 9 (5,700), 1,500 |
| `stanton1_savanna_river` | – | river banks | 37 (within reach of a river), 1,200 |

They use **52 mesh files** (44 plants, 8 rocks; 18 of them as ground cover), 53 with their materials:

| | |
|---|---|
| Triangles, finest level | 123 (`corylus_02_g`) to 14,504 (`oxy_01_large_a`, a tree of 16.4 m); all 52 together 243,000 |
| Levels of detail | 3 to 6 files per mesh, each with half (plants) or two fifths (rocks) of the triangles of the one before. The last of a plant is often a few cards or an impostor, 2 to 30 triangles |
| Materials | 24 files. Leaves use the shader `Vegetation`, bark and flesh `Illum`, rocks `Organic` |
| Textures | 298 MiB for plants and rocks at full size, most of it 1024² and 2048² (the rocks have maps of their own for every mesh). With mip 1 a quarter of that |
| Export | 409 files, 348 MB; the meshes are 9 MB of it (finest level only). About ten seconds |

What it costs to draw is decided by the density, not by the meshes: 22,000 objects per km² that reach about 2 km are
280,000 instances around the camera, before ground cover [inferred]. The levels of detail and the impostors carry that.

## What is not in the archive

| Part | Evidence |
|---|---|
| Relief at the scale of metres | Made at run time from ecosystem tiles and noise (`docs/pu/planet-data.md`, "What still needs an evaluator"). A generator has its own |
| The colour tables for the middle and far distance | The shader samples them (`MidLUTDist`, `FarLUTDist`), the `.ale` has only the near and the bedrock one. Built at run time, probably from the colours of the plants [inferred] |
| The positions of plants and rocks | The `.ale` has rules and exclusion areas, no positions. They follow from the rules above and random numbers [inferred] |
| A material for a ground layer | The planet's one material (`stanton1.mtl`, shader `PlanetTerrain`) names planet-wide maps only. The layers are put together in the shader. Its source can be read, but the exporter does not translate it |

One of the 32 bodies, `nyx1`, is of another generation (`bV5Planet`: `eV5`), which places its plants on the graphics
card by geology, soil and rainfall [shader: `PlanetScattering`]. Its climate table names no presets, and it was not
followed. All others are `eV4` like Hurston [verified].

## What a generator has to supply

| Kit | Per point of the ground | Once per planet |
|---|---|---|
| Ground layer and colour | Temperature and humidity, 0–255, at two scales: a broad map, and local variation of ±0.15. Or a biome directly, with a random number for the layer and the place in the gradient | The brushes, and tables painted from them. At most 32 layers |
| Bedrock | Normal of the ground without the small detail; humidity | Cutoff |
| Medium normal | Nothing more | 15 normal maps: one for two neighbouring layers, the last for layers 28 to 31. So the order of the layers matters |
| Texture coordinates | A projection fixed to the body, 3–5 m to a tile | – |
| Objects | Height above the water, slope and normal, spawn mask, bedrock or not, local climate (scale); random numbers fixed to the place | Spawn points about 31.5 m apart |
| Ground cover | The same, for cells of 3.75 m near the camera, and the evenness of the ground across a mesh | – |
| Colour of rocks and plants | Colour and surface group of the ground below a rock | Season, 0–1 |
| Rivers, coasts | Distance to the river; height above the sea | Dressing presets |

The spawn mask is the one input that is easily forgotten: without one (all 1), the groups with an upper limit below 1
never appear, and there are no clearings.

Recommendation: what stands where decides cover, landing room and collision, so trees and boulders belong to the
canonical side (D20); the rules above are few and simple enough for the Rust core. Ground cover without collision can
stay in Unreal.

## Into Unreal

The masters are WP-W6's (`viewer/scripts/create_materials.py`); the meshes, textures and authored values are in the package.

| Kit | State | Missing |
|---|---|---|
| Ground (`M_SC_Ground`) | Up to four layers of the generated valley by vertex colour, blended by height; textures as game 5.0 packs them; `GroundColor`, `BedrockColor` and `Roughness` are ours until a planet sets them (`FSCMaterialBuilder::DescribeGround`) | Colour from a table texture or the generator, a second normal at 64–128 m, a hidden repetition |
| Plants (`Vegetation`) | The export translates the shader of 35 of the 37 `Vegetation` materials. The other two are the leaves and one billboard of `corylus_02_sick`: the shader computes a value per vertex that the graph has no input for. `M_SC_Vegetation` reads the colour table by season and health, lights the leaf from behind and bends it in the wind. A leaf card is masked, and solid only where the importer has cut that mesh's card to its outline | The grass's anisotropic light, iridescence, imposters |
| Rocks and bark (`Organic`) | Normal map, blend mask and the three layer materials are in the package. The shader is not translated for any of the 8 `Organic` materials: it has `PLANET_DRIVEN_SHADING`, which reads the planet's images. `M_SC_Organic` blends the layers by mask and height; `M_SC_Organic_Wind` also bends | The planet's colour (`BedrockColor`, `GroundColor` with `UsePlanetColors` 1) from the generator; the ground's dust on upper sides |

## Reproduce

In Git Bash, from the repository root. `list` without a name lists the biomes of a body, with one the biome's layers,
presets and meshes. `export` writes a decomposed package like that of a place: the meshes side by side as one scene.
`biome.json` beside its `scene.json` holds every rule of the table above with readable names, the package's file
for each texture and the size of each mesh. Without `--dds` the textures are PNG files, and the smoothness becomes a
roughness map; `biome.json` names the file by what it holds. Nothing is written into git; `out/` is ignored.

```bash
body=ObjectContainers/PU/system/stanton/stanton1.socpak
scripts/starbreaker.sh planet list $body
scripts/starbreaker.sh planet list $body savanna_dry_trees_01
scripts/starbreaker.sh planet export $body savanna_dry_trees_01 out/n7/savanna \
    --kind decomposed --format glb --dds --lod 0 --mip 0

export CARGO_TARGET_DIR=$PWD/target
sb="--manifest-path vendor/StarBreaker/Cargo.toml -p starbreaker-3d --lib"
cargo test $sb planet                                            # the readers, on an invented planet
cargo test $sb hurston_savanna -- --ignored --nocapture          # the biome in the installed archive
```

The readers are in `vendor/StarBreaker/crates/starbreaker-3d/src/planet/`: `layers.rs` (the `.ale`), `object_preset.rs`
(the `.opr` files), `biome.rs` (the join), `biome_export.rs`.
