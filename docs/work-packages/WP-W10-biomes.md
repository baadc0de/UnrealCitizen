# WP-W10 — Every biome on our planet

**Goal:** simulate every biome of Star Citizen LIVE 5.0's `nyx1` library on our own generated planet (D23, `docs/06-round-planets.md`)
with continuous blending, carry ground and rock kinds for later ore rules, and turn the viewer's Outdoors into many biome-and-weather
places without waiting for the planet. Nothing game-derived enters git; inventory scripts and full asset lists stay under `out/biomes/`.

## 1. The inventory

The table records the pre-exporter study. The whole-body export reads the library directly from the archive.

`nyx1` (LIVE 5.0) spans 4 geologies (2 limestone, 2 granite — all 4 share one rock texture set and one 15-rock boulder set, 0 cliff
assets), 5 soils (0 coastal sand, 1 arid sand → sand texture set; 2 semi-arid, 3 balanced, 4 saturated wetland → soil texture set), 4
regions (exclusion bitmask only), temperature −10..40 °C, rain 0..2,500 mm/yr, elevation −10..7,000 m, and soil depth 0..2.0 m. It has
32 ground-layer slots (19 close: 5 scree, 2 bedrock, 5 sand, 5 soil, 2 snow; 6 distant shading classes; 7 empty), 2 biplanar cliff
layers, 8 unique medium macro normals, 29 plant species (27 identified across 218 meshes; 24 exported via `scviewer kit`; 2 GUIDs
unresolved in the point-export study), and 15 rocks (11 exported). Each 2048² ground layer (4 DDS maps: BC1 colour,
BC5 normal, BC4 smoothness, BC4 height) takes 13.3 MiB (3.3 MiB at 1024²).

| Biome | Climate space (`geo`, `soil`, `H`, `T`, `R`, soil depth) | Ground layers | Species | Rocks | Distinct meshes | Tex MiB (@2K / @1K ground) | Exporter / library gaps |
|---|---|---:|---:|---:|---:|---:|---|
| Grasslands & plains | g 0–3, s 2–3, 20–1,500 m, 4–24 °C, 500–1,400 mm, 0.3–0.85 m | 12 (5 soil, 7 rock) | 7 | 15 (11 exp) | 76 | 306 / 186 | Rocky herb dropped (`rock=0`); 4 large boulders dropped |
| Prairie (semi-arid) | g 0–3, s 2, 20–1,500 m, 8–32 °C, 200–650 mm, 0.4–1.2 m | 12 (5 soil, 7 rock) | 11 | 15 (11 exp) | 105 | 328 / 208 | High-aggregate agave & snakeweed dropped (`rock=0`); 4 boulders dropped |
| Forests | g 0–3, s 3, 20–1,500 m, 2–23 °C, 700–1,700 mm, 0.9–2.0 m | 12 (5 soil, 7 rock) | 11 | 15 (11 exp) | 128 | 440 / 320 | Living+dead willow crash on shared debris mesh; broadleaf only (no conifers) |
| Swamps & wetlands | g 0–3, s 4, −3.5–30 m, 2–40 °C, 500–2,500 mm, 0.6–2.0 m | 12 (5 soil, 7 rock) | 19 | 15 (11 exp) | 179 | 504 / 384 | Willow mesh-material crash; `bSpawnOceanSurface` & soil stagnant flag unread |
| Alpine (limestone) | g 0–1, s 2–3, 2,500–5,000 m, −5–15 °C, 800–2,500 mm, 0–0.8 m | 16 (+2 snow, +2 cliff) | 5 | 15 (11 exp) | 48 | 336 / 176 | Low+alpine grass crash on shared mesh; snow/biplanar unread; no limestone tex or cliff meshes |
| Mountains (granite) | g 2–3, s 2–3, 1,500–7,000 m, −8–12 °C, 500–2,000 mm, 0–0.8 m | 16 (+2 snow, +2 cliff) | 8 | 15 (11 exp) | 76 | 361 / 201 | Grass crash; snow/biplanar unread; 4 large boulders (9–16 m) dropped |
| Deserts | g 0–3, s 1, 5–1,500 m, 8–38 °C, 0–390 mm, 0.3–1.5 m | 12 (5 sand, 7 rock) | 7 | 15 (11 exp) | 70 | 314 / 194 | Agave/snakeweed dropped (`rock=0`); yucca/scrub present, **no cacti in `nyx1`** |
| Beaches & coasts | g 0–3, s 0, −0.2–10 m, 5–35 °C, 300–1,700 mm, 0–1.5 m | 12 (5 sand, 7 rock) | 5 | 15 (11 exp) | 53 | 307 / 187 | Soil beach flag unread; coastal seaweed limited to `soil 0` |
| Arctic (snow & ice) | g 0–3, s 2–3, 0–4,000 m, −10–−1 °C, 200–1,200 mm, 0–1.0 m | 14 (+2 snow) | 3 | 15 (11 exp) | 35 | 307 / 167 | Both snow ground layers unread; no ice meshes or wheel-grip tag yet |

**Whole-planet deduplicated texture total:** 21 ground layers (280 MiB @2K, 70 MiB @1K) + 27 species (278 MiB incl. 49 MiB shared bark)
+ 15 boulders (108 MiB) = **~666 MiB @2K (~456 MiB @1K)** — fits inside `docs/06` §10's 0.7 GB (RTX 3080) / 1.0 GB (RTX 4090) budget.
**Beyond the nine (10th biome):** freshwater aquatic/floating bed (`H = −10..0 m`, soils 3–4: 4 water-surface species plus hot 25–40 °C
bayou trees; `nyx1` also reserves a coniferous shading slot with no conifers).
`scviewer kit --body <archive-body.socpak> <directory>` writes the whole-body kit. Its version 2 `kit.json` holds one entry per
species GUID, one mesh entry per mesh/material pair, and each variant's climate record limits through its species. The geology and
soil arrays preserve the indices used by placement rules. Rock chances are per geology. Ground, snow and shading use the body's
ground slot numbers, while projection and medium normals keep their own slot numbers. `spawn_on_water` belongs to the individual
plant variant. The valley and planet-ground preparation readers require version 1. The `--key` export uses the valley's point
selection and refuses conflicting materials on one mesh.
Whole-body kits keep harvestable variants and mark them `harvestable`. Biplanar maps come from the archive's bedrock texture folder.

`sc_export_kit` and `ISCArchive::ExportKit` return the same files as a decomposed tar, including the root `kit.json`. The archive
test compares the tar to the body and library records.

The LIVE 5.0 `nyx1` witness indexed all 35 climate-asset records in the archive and matched all 29 native GUIDs. Both formerly
unresolved records contain only harvestable variants. The dry-ground rule added one shared species, Opuntia. The kit holds
237 plant and 15 rock mesh/material pairs, including four 9–16 m boulders, with 244 GLBs and 65 material sidecars. It contains
25 ground slots including two snow and six shading slots, two biplanar layers and eight medium normals. The FFI export took
5.945 s and its tar occupied 1,036,372,480 bytes on disk with 68.5 GiB free. The saved coastal point kit matched all 139 files by SHA-256.

## 2. From climate to ground, without borders

The painter reads the generator's temperature (latitude and lapse rate), rain, relief, slope, river distance, height over the river and flow.
It adds up to 5.5 °C on warm dry ground, with the largest adjustment inland. The new rules use integer arithmetic on the sampled fields.

| Quantity | Source | Storage at k = 21 |
|---|---|---|
| Rock kind | Continental crust and collision belts give granite, marine shelves give limestone, and arcs, hotspots and oceanic crust give volcanic rock. | One byte per 4×4 texels |
| Sediment | Relief on the eroded map, rock, accumulated drainage and filled basins give a coarse sediment potential. | One byte per 4×4 texels |
| Coast distance | A flood from sea cells crosses all six faces, with finer encoding near shore and a 25 km cap. | One byte per 4×4 texels |
| Soil depth and kind | Sediment, rain, drainage, slope, hollows, crests and frost give 0–2,000 mm and five soil kinds. | Derived per post |
| Waterlogging | Gentle slopes with shallow drainage, flow and rain retain water. Filled basins contribute through sediment. Closed lakes belong to PR 5. | Derived per post |
| Lasting snow and ice | Snow starts below about −2 °C and depends on snowfall and slope. Sea ice can form below −4 °C where the pack and lead fields allow it. | Derived per post |

The three grids add **4,718,592 bytes**. Cache format 2 stores them and paint version 3 selects the new surface rule.
`Planet::paint_post_with_land` returns the rock and soil kind along with the other local fields.

Climate makes the broad transitions. Kilometre-scale variation and the 128 m and 32 m patch fields break up their edges.
Moist, deep soils carry more cover, thin and steep ground exposes rock and scree, and dry warm ground takes sand.
Low ground close to the sea gets beach sand. Close to a river the banks retain moisture and grow cover through dry country.
The painter fades out the smallest share and normalizes the remaining three among the atlas's existing soil, scree, rock and sand slots.
Lasting snow drives the atlas snow overlay. The nine biome names are derived from the fields for maps and queries.

## 3. The ground material for many layers

Four fixed texture slots cannot cover soil, sand, scree, bedrock, snow, and biplanar cliffs across biomes. Comparing the three designs:

| Option | Draw calls / setup | VRAM (21 layers, 3080) | Reads / pixel | Tile borders |
|---|---|---|---|---|
| **Texture2DArrays + top-3 layers per vertex** (first choice, with the condition below) | 1 shared material instance for the planet; vertex holds `layer_id[3]` (UV3) + `weight[3]` (RGB), `A` = snow/wetness overlay | **70 MiB** @1024² (mip-1) / 280 MiB @2048² + ~10 MiB medium normals | **~7–10 typical**, 19 max (branched on `w > 1e-3`) | None between tiles: shared edge posts carry identical `(id[3], w[3])`; inside a tile see below |
| **Index map** (per-tile or per-face ID texture) | 1 material, but extra splat texture per tile (~100+ MB for 500 tiles) | 70 MiB + ~100 MiB splat pool | 4-corner manual gather = **24–48+** | Needs 1-texel border padding on every tile |
| **Per-tile fixed 4-layer set** (Custom Primitive Data or 4× `Texture2D`) | Splits batching with `Texture2D`; per-tile palette pick | 70–280 MiB | ~8–16 | **Seams** where neighbours pick different 4-layer sets |

**Layout (`M_SC_Ground` rework):** pack all 21 slices (19 close + 2 biplanar) into **3 `Texture2DArray`s** (our fork already creates them
in `viewer/scripts/create_materials.py` via `ground_array`): `GroundColor` (BC1 sRGB, 4 bpp — keeps V5 G=lightness/B=stone and any chroma),
`GroundNormal` (BC5, 8 bpp), and `GroundSmoothHeight` (BC5, 8 bpp: R=smoothness, G=height — merges two BC4 maps at the same 20 bpp while
cutting reads 25%), plus a small `GroundMediumNormal` array (8 macro normals, BC5, ~10 MiB). On the 10 GB RTX 3080, mip-1 (1024²) takes
**~80 MiB** VRAM (leaving >600 MiB of the 0.7 GB kit budget for plants/rocks); the RTX 4090 keeps 2048² (**~290 MiB**). Keeping snow in
vertex `A` (fixed snow slice) prevents snow from evicting underlying layers and leaves `GroundOffset` CPD slots 0–2 untouched for
`WP-Y6`'s `MF_SC_WeatherSurface`; skirts inherit their parent edge's `(id[3], w[3])`.

**The condition: layer numbers do not blend.** The rasterizer interpolates vertex values, so a triangle whose corners name different layers would read layers that none of them
means. Every triangle needs one set of three numbers at all its corners. Two ways, and pull request 1 begins with a short trial of both on one tile over a place where five layers meet:
(a) the tile builder picks the three layers per block of the lattice (for example 4×4 cells) and splits the vertices where blocks with different sets meet; the painter lets a
layer fade to nothing before a block drops it, else the block's edge shows as a step; to be counted: extra vertices, and what Nanite's reduction does along the split edges; (b) a small
picture per tile with the numbers and weights at the posts (67² texels, two of 4 bytes: about 36 KB, 22 MB for 600 tiles, not the 100 MB of the table), read at the four corners
of the lattice cell and blended by hand; no split vertices, one more texture array that the tile factory has to fill. The one with fewer reads and no visible step wins.

**Repairing the three known `M_SC_Ground` faults (`viewer/scripts/create_materials.py`):**
1. **13 m squares (`GROUND_TURN` line 1615):** `floor(UV / 13)` hard-switches discrete `scale` (`1`, `12`, `48`), `detail`, and `grain`
   with no edge blend. Delete the 13 m hash switch; fade close detail smoothly with distance into `GroundMediumNormal` (64–128 m) and mips.
2. **Grid repetition from 30 m up:** 16 m cells repeat 4 m tiles 4×4 with quarter-turns only and snap back to an unturned grid at every
   seam (`PATCH_JOIN`). Replace with **2-tap stochastic hex/triangle tiling** (per-cell random UV offset + rotation, height-weighted blend).
3. **~50 texture reads/pixel:** today every layer samples both `turned` and `straight`, and Layer 3 runs 3-axis triplanar on both
   (`3×4×2 + 1×4×6 + 2 orbit = 50`). Branching `if (w > 1e-3)` over top 3 layers × 2-tap stochastic × 3 packed arrays + 1 macro normal +
   slope-gated **2-plane biplanar** rock (only when `1 − N.z > 0.13`) cuts reads to **~7–10 typical** (**19 max** on 3-way junctions/cliffs).

## 4. Relief that belongs to a biome

| Landform | Already in `uc-planet` (`gen/v1`, `erode`) | Add to piece library / generator rules | Game mesh via scatter |
|---|---|---|---|
| **Shore and river mouths** | Eroded coastal control heights and fitted stream beds | Sediment and bedrock vary the shore. A radial fit curves the shore, larger forms carry offshore, and the coastal profile holds around river outlets. | Beach sand follows the shore |
| **Terraces & layered cliffs** | Stratified pieces | In exposed limestone, thin beds separate 8–30 m resistant beds. Scree buries the beds below a riser, and gullies interrupt the benches. | Rock on risers, scree below and soil on benches |
| **Dunes** | Arid badland pieces | Rounded windward ramps and short lee faces cross the low wind. Crests vary in spacing and height and break into low tips at the field margin. | Sand with slightly different coverage on the lee face |
| **Granite shoulders** | Alpine and glacial ridges | Round domes rise on steep granite shoulders and weather into the surrounding rock. | Exposed rock on shoulders |
| **Flat wet ground + water** (swamps, marshes) | `maps::mouths()` widens flat deltas up to 9 km. Crust and erosion depressions can keep level lakes where inflow supports them, and dry pans where it does not. | Saturated flats follow the water stage, with shallow branching channels, pools and hummocks | Floating aquatic plants (`bSpawnOceanSurface`) on water + emergent reeds and swamp trees |
| **Island peaks & coastal islets** | Hotspot and subduction islands, and coastal relief before wave cutting | Retain granite and volcanic outcrops in exposed groups off high shores, with shallow shelves around them | Coastal boulders and beach seaweed (`H = −0.2..0.5 m`) |
| **Ice & arctic snow** | `erode::Glacial` U-troughs, cold ocean patches and lasting snow | Floating sheets with pressure ridges, leads and floes. The post tags sea ice and lasting snow for Step 9 low wheel grip (`docs/06` §15 #9). | Wind-scoured exposed rock outcrops (`bExcludeFromSnow` clears plants) |

The dune cross-section follows dry sand moving up the windward slope and settling on a steep lee face. Limestone benches use differential erosion of beds of unequal thickness.
[NPS aeolian landforms](https://www.nps.gov/subjects/geology/aeolian-landforms.htm) and [USGS Guadalupe Mountains geology](https://npshistory.com/publications/geology/pp/215/sec6.htm).
Resistant headlands shelter sandy beaches where sediment can accumulate. [USGS, Types of Coasts](https://pubs.usgs.gov/circ/c1075/types.html).
Rocky outcrops can survive the retreat of the shore as detached stacks. [NPS, Rocky Coast Landforms](https://home.nps.gov/articles/rocky-coast-landforms.htm).
Rocky shores gain length faster than sedimentary shores as the ruler gets shorter. [How winding is the coast of Britain?](https://doi.org/10.1029/2007GL033093)
Enclosed basins can leave sediment and salt flats when inflow is too low to sustain a lake. [USGS, Playas](https://pubs.usgs.gov/of/2004/1007/playas.html).
Marsh creeks dissect low sediment platforms, with pools and firmer hummocks between them. [NOAA, Guide to the Salt Marshes and Tidal Creeks](https://repository.library.noaa.gov/view/noaa/42007/noaa_42007_DS1.pdf#page=17).
Leads separate ice floes and pressure ridges form where floes converge. [NSIDC, Science of Sea Ice](https://nsidc.org/learn/parts-cryosphere/sea-ice/science-sea-ice).

## 5. Plants and rocks at planet scale

The whole-body kit supplements native species with shared records whose rainfall range reaches the body's dry end, whose
temperature, soil depth, soil and region masks allow dry sandy ground there, and which have land variants. Those species are
marked `shared_dry` for placement. The land variants keep the limits from their own records.

**Density per biome** (`docs/06` §10: 0.75–0.95 M trees to 4 km on 4090, 0.15 M to 1.6 km on 3080; grass to 80 m / 30 m): **Forests**
800–1,400 non-cover plants/ha (15k–25k blocking trunks/km²) + 30k–60k grass/ha; **Swamps** 400–900 trees/ha + dense emergent/floating
cover; **Grasslands / Prairie** 20–150 shrubs/trees/ha + continuous grass/forbs; **Deserts** 15–80 yucca/agave/scrub/ha + rocks; **Alpine
/ Mountains** 0–40 alpine herbs/ha + **150–600 boulders/km²**; **Beaches / Arctic** near-zero plants (coastal seaweed / rare tundra) + rocks.

**Canonical blockers vs drawn-only (`docs/06` §7):** move `uc-valley`'s per-cell hash scatter (`scatter(node, classes)`, rocks before
plants, large before small) into `uc-planet`. **Canonical blockers** (`uc-pack` kit section + `Ground::blockers`, ~1–4% of instances):
all 12 non-cover boulders (1–16 m, convex hulls ≤64 tris) + non-cover plants with basal stem ≥20 mm reaching the walker leg gap (trunks,
dead willows, mature yucca, thick hazels — capsules/8-sided prisms). **Drawn-only** (~96–99%, never on servers): grass, flowers, seaweed,
floating aquatic plants, litter, small rock groups (`bGroundCover`), thin saplings/cards. **Memory:** canonical kit pack (~233 meshes,
~120 blocking shapes) is **<1.5 MB**; client planet VRAM (all biomes resident) is **456–666 MiB** textures + ~60 MiB Nanite meshes +
**24 MB** (4090) / **5 MB** (3080) instance buffers.

**What WP-W11 (`WP-W11-gpu-terrain.md`) needs from here:** WP-W11 keeps canonical ground and blockers on CPU and moves decorative
plants/rocks to GPU placement first. From WP-W10 it needs: (1) stable per-cell IDs plus a frozen 32-byte `uc-planet` instance record
(mesh ID, flags: blocks/cover/rock/water-surface, quantized local position, yaw/tilt, scale, season/health, wind phase) so CPU blockers
and GPU decorative placement stay bit-compatible; (2) three draw-distance bands — large blockers/trees (4 km / 1.6 km, shadowed), mid
shrubs/boulders (600–1,200 m), cover/grass/aquatic (80 m / 30 m, unshadowed) — plus far-cover tile tint from `shading_classes` (layers
26–31); (3) merged/indirect per-mesh GPU instancing across tiles (233 meshes total, 15–60 active per tile — avoids ~30k
`UInstancedStaticMeshComponent`s over 500 tiles), smooth wind-heading updates (`docs/07` §8), and `bSpawnOceanSurface` snapping to
`Ground::water()`; (4) gate: ≤3.5 ms (4090) / ≤3.0 ms (3080) for plants + shadows, ≤1.14 GB planet VRAM on 3080.

## 6. Outdoors as many places

A viewer place becomes **`(biome, weather, hour)`** in `FSCOutdoors` + `FSCSky` (Picker UI + `/outdoors` and `/sky` RPC), keeping today's
zero-import plain `M_SC_Outdoors` ground as the instant default. The viewer calls `sc_export_biome_patch` / `ISCArchive::ExportBiomePatch`
for the selected climate from the user's installation. The v2 kit and the files from `uc-valley`'s ~2 km patch generator (flat pad
to 72 m from the centre, biome hills and a far ring to 4 km) share a tar. The viewer renders ground via the reworked
`M_SC_Ground` arrays, and caches Nanite plant/rock meshes through `SCRuntimeMesh`.

**First three biomes:** (1) **Forest** — the current preset samples the overlap of authored canopies and their allowed soils and regions;
(2) **Desert (arid sand, soil 1)** — exercises the sand texture set, dune micro-relief, yucca/scrub and harsh sun; (3) **Arctic (snow)**
— exercises the newly exported snow layers, bright-albedo exposure and snow weather before the planet needs them.
**Weather fit:** `clear`, `broken`, `deck` and `storm` clouds work everywhere; biome presets pair `WP-Y6`'s `storm` (rain + wet surfaces:
forest, grassland, swamp, coast), `snow` / `blizzard` (arctic, alpine, high mountain; `T < 1 °C`), a new **dust/sand haze** preset (warm
Mie lift + low visibility, no rain — desert, arid prairie), and **low mist** (swamp, coast; `docs/07` §8).
**Time to first picture & disk** targets are **~15–25 s** while the plain ground shows progress and **<1.5 s** for a cached reload.
The cache budget is **~550–650 MB** for the first 3 biomes and **~0.9–1.1 GB** for all 9, including processed Nanite meshes.

### 6.1 What the viewer can build

| Step | Works at runtime | What it needs | Cost measured |
|---|---|---|---|
| Static Nanite build | Yes | The viewer's `SCMeshBuilder` builds and installs static meshes in Win64 game targets. Forest plants use triangle Nanite at authored LOD 2. Each connected cut leaf has one hinge and moves with the bend at that hinge. | 26.82 s total worker build time for 85 cold meshes |
| Skinned Nanite build | Encoder only | `NaniteBuilder` takes bone indices and weights. The valley path needs `USkeletalMesh::Build`, the imported LOD model and the skeletal builder to produce the instancing bone map, fallback and render buffers. A packaged viewer has no equivalent of that pipeline. | No runtime asset build |
| Assembly parts | Encoder only | `BuildAssemblyPart` accepts prepared geometry and `Build` accepts assembly nodes. The skeletal assembly path needs per-part geometry, material remaps and a common bone map and reference pose. The runtime static wrapper uses individual meshes. | No assembly build |
| Wind tracks | Playback and blend | The transform provider can allocate and blend tracks at runtime from cooked clips. The valley writes animation data with the editor's animation controller and compresses the clips during prep. | No runtime clip bake |
| Instanced skinned components | Yes with ready assets | `UInstancedSkinnedMeshComponent` needs an installed skinned render asset and provider data. The forest uses instanced static components with the shared wind collection. | 65 static scatter groups in the forest witness |
| Ground texture arrays | Yes | The importer reads the selected DDS mips, packs smoothness and height, and uploads three transient mipmapped arrays. `M_SC_Ground` reads them with the tile layer atlas. The viewer uses BGRA8 arrays up to 1024². | 0.39 s to prepare three 1024² arrays of four layers on the cold visit |
| Scatter | Yes | `uc-valley` emits transforms and per-instance data for the core and ring. The importer groups them by kit mesh, material and cover. | 21 ms to read and group 105,963 instances on the cold visit |

The kit uses authored LOD 2, filters non-cover quad impostors, and drops one texture mip. Full-resolution grass coverage masks
add 1 MiB, for a 97.6 MiB export.
The viewer instances the kit's contact shapes for rocks and trunks. Cover and plants shorter than the archive's standing capsule
are passable. Leaving a biome destroys its terrain and scatter and schedules a full purge of their transient assets.
The Win64 game target builds the forest's plant and rock render meshes on workers and installs their Nanite data before showing
the patch. Reopening the forest restores the meshes from the processed cache.
The cooked Win64 Development viewer on the shared RTX 4090 opened the forest in 47.11 s with an empty processed cache.
The 245.68 MiB cache opened in 1.44 s on a second visit and 1.27 s on a fresh launch, measured from the start of patch
preparation. From process launch to the ready forest took 54.04 s cold and 8.09 s with the cache. From the second visit's
RPC request to the ready poll took 2.09 s. Both cached visits restored 85 meshes and built zero.
At eye height, 1920×1080 and 5 m/s wind, GPU time over 300 frames was 11.69 ms median and 13.75 ms p95, with 3,564 MiB
peak process video memory. WP-W6 specifies a 16.7 ms p95 load-test target on the RTX 4090.

### 6.2 Choosing a place

Plain starts immediately. The first Forest choice asks permission to use the local archive and shows the estimated build time
and cache size. Build saves the acknowledgement for that biome. Not now leaves Plain available and asks again on the next choice.
The plain ground stays usable while the forest builds. Cancelling or failing discards the place's pending cache writes.

The viewer uses 1 m, 4 m and 16 m terrain posts from the clearing to the far ring. It joins height and paint across the grids
and reuses the kit's normals for distant texture. Tree groves follow the terrain and taper through the rings, with rocks
clustered below exposed slopes. The prepared valley uses its original layout. In the Win64 game target up to four mesh slots
prepare their Nanite data ahead of installation.

With the machine reserved, the cooked Win64 Development viewer on the RTX 4090 prepared an empty-cache forest in 25.01 s
(31.04 s from process launch). The second visit took 1.44 s from the request. A fresh launch with the cache took 6.89 s,
including 1.23 s of patch preparation. The processed cache was 248.71 MiB. Both cached visits built zero meshes.
The cold run reached four workers, 7,847 MiB peak process working set and 3,681 MiB sampled peak dedicated video memory.
At 1920×1080 with a 5 m/s wind, median and p95 GPU times over 300 frames were 6.06 and 6.11 ms at eye height and
4.45 and 4.50 ms at 200 m. The 3a figures above were measured on the shared machine.

## 7. The work

| PR | Scope (first shows most for least) | Done criteria | Test (fails without change) |
|---|---|---|---|
| **1. `M_SC_Ground` array rework** | The trial of section 3 (how a triangle gets one set of layers); then replace `GROUND_TURN` with 3 packed `Texture2DArray`s + top-3 vertex layers, 2-tap stochastic hex tiling, macro normal fade, slope-gated biplanar rock | Compiles; fixes 13 m squares, 30 m grid repeat, and 50 reads/px (≤10 typical, ≤19 max) on `valley_meadow` and WP-W9 planet | Material stats check (samplers/reads) + editor tile-border seam test + 30 m / 300 m shots |
| **2. Exporter fixes & `sc_export_kit` FFI** | Whole-body kit with mesh/material variants, all boulder sizes, soil and water flags, plus snow, biplanar, medium and shading layers. Add `sc_export_kit` and `ISCArchive::ExportKit`. | Every resolvable native species, record-selected shared dry-ground plants, and the authored rock and layer sets. Report unresolved GUIDs. | Synthetic record and FFI tests, the nightly `nyx1` archive test, and a single-place kit file comparison |
| **3a. Forest** | Runtime patch import and cache behind `-SCOutdoors` and `/outdoors` | Plain works without the archive. Forest draws its Nanite meshes and restores them on a revisit. | The forest test in the cooked Win64 Development gate |
| **3b. Choosing a place** | Plain and Forest in the picker, first-use notice, cancellation, distant ground and parallel mesh builds | The player sees progress over Plain and can cancel a build or retry after failure. | Headless choice and cancellation tests, cooked Forest test and camera witnesses |
| **3c. Forest surroundings** | Wear an 8.2 km landscape with `uc-planet` beside the archive export. Fit the existing clearing into it. Paint and scatter from the catchments and slopes. | Forest extends along the valleys. Past the last trees, the same density field paints sheltered slopes and drains out to about 3 km. Arid and glacial settings produce their own relief. | Drainage, clearing join, density, canopy handoff and byte-repeat tests. Hillshades and the Forest viewer witness. |
| **3c. Desert and Arctic** | New biome entries and dust and snow weather | Both biomes open from the player's archive. | Cooked biome witnesses |
| **4. Continuous biome fields in `uc-planet`** | Store rock, sediment and coast distance at 4×4 texels. Derive soil, waterlogging and ice and paint the existing atlas layers. | All nine biomes on the 1,000 km body with seed 1. Rock and soil kind queryable at any post. Cache 2 and paint 3. | `pin::biomes` checks area, 100,000 paired face posts, three weights summing to 255 and the Windows/Linux digest. `biome_maps` writes the atlas and two cut-outs. |
| **5a. Dry biome relief in `uc-planet`** | Smooth and curve the shore, shape dunes, limestone beds and granite shoulders, and paint their exposed surfaces | Generator 3 and paint 4. Preserve downhill streams, landing sites and face-edge equality. | Coast orientation, landing coverage, release height cost, height and paint pins |
| **5b. Wet biome relief** | Multiscale shores with stacks, closed lakes, marsh flats and sea ice. | Generator 4, paint 5, retained water levels and ice/snow tags | Shore variation, lake retention, marsh flats, ice leads and edge continuity |
| **5c. Ground detail** | Wander the dune ripples, reproject bedrock at 8 and 40 m for colour and torn soil borders, and use the 8 m normal close to the ground. | Ground prep 3. Colour and normals. | Wrapped cliff lookups, low-sun stills, and GPU cost. |
| **5d. Coastal detail** | Rock-dependent coves, rounded lake banks with dry sills, connected river cuts and larger vegetation patches. Generator 4 smoothed the finest coastal posts, and 5d restores their relief, with diagonal differences over 1 cm in 11.2% of steep coast cells in generator 3 and 13.1% in generator 5, each measured on its own coast of the 100 km body. | Generator 5 and paint 6 | Shoreline length by ruler size, lake and ditch regressions, height and paint pins |
| **6. Planet scatter & WP-W11 handoff** | Move scatter into `uc-planet::scatter(node, classes)`, compile whole-body kit pack (<1.5 MB), snap `bSpawnOceanSurface` to `Ground::water()`, freeze 32-byte instance contract for WP-W11 | Deterministic blocker cut (≥20 mm stem / rock), cell independence, kit-pack digest match, tile-density report for WP-W11 | Rust unit tests for blocker cut, water-surface height, cell independence, and whole-body pack round-trip |

5c tried shading blocks, ledges and ground cover into smooth terrain. Strong cliff normals made the rock look furry and broke into bright and dark flecks at low sun. Ground-cover normals made dark pits. Blocks, cracks and ledges need terrain height to change silhouettes and cast shadows, and PR 6 adds bushes as plants. The bedrock normal now fades out by 100 m and weakens near the sun's terminator.

**Decided by the owner on 2026-12-31: yes to all three recommendations.** The questions were:
1. **Desert cacti from outside `nyx1`?** Yes. Pull request 2 applies the shared dry-ground rule in section 5.
2. **Distinct pale limestone texture set?** All 4 `nyx1` geologies share one rock texture set; the archive also holds an unused limestone
   rock set (+23 MiB @1K, +93 MiB @2K). **Recommendation:** tint `nyx1`'s rock set pale on limestone first (stays at 21 slices); add the
   second set only if alpine cliffs look too close to granite.
3. **Outdoors first-use import UX and starting trio?** **Recommendation:** ship **Forest, Desert, Arctic** first beside today's instant
   plain ground, with a one-click import notice (~300 MB, ~20 s) on the first pick of each biome instead of silent background writes.
