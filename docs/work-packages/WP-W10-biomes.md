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

`uc-planet` already computes bit-equal integer **temperature** (`climate::temperature`: +28 °C equator to −25 °C pole, −6.5 °C/km; add up
to +6 °C continental/dry subtropical warming or sun-side shift so hot deserts and warm swamps reach 34–38 °C), **rain** (`u8` in 1/16
mm/day per 4×4 texels → `rain * 365 / 16` mm/yr), **height** (`Texel.h`, `heights_mm`), **slope/normal** (`SurfaceFields`), **river
distance & height over river** (`bed_distance_mm`, `over_river_mm`), **flow** (`Texel.water`), and **landscape class** (`klass[8]` in bake).

| Missing quantity | Integer source (bit-equal on every machine) | Storage at `k = 21` (25.24 M texels) | Bake / post cost |
|---|---|---|---|
| **Rock kind** (limestone, granite, volcanic + ore sub-kind) | Plate crust type, marine-shelf uplift vs continental collision vs volcanic hotspots in `gen/v1/maps.rs` | `u8` per 4×4 texels = **1.58 MB** | <0.2 s bake / ~5 ns post |
| **Soil depth** (0..2,000 mm, drives soil kind 0–4) | 4×4 erosion sediment byte (`maps.rs`) combined at post time with slope, hollow/crest curvature, rain, frost, and `over_river_mm` | `u8` per 4×4 texels = **1.58 MB** | 0.2 s bake / ~15 ns post |
| **Waterlogging** (0..255 → saturated soil 4) | Post-time rule from `over_river_mm`, lake water level, slope (<4°), flow (`Texel.water`), rain, and hollow depth | **0 B** (derived) | 0 s bake / ~10 ns post |
| **Distance to coast** (0..25 km, nonlinear steps) | Integer multi-source BFS from sea texels inside `maps::coast()` | `u8` per 4×4 texels = **1.58 MB** | ~0.4 s bake / ~5 ns post |
| **Permanent ice / snow** (0..255) | Post-time rule from latitude, adjusted temperature (snow <−2 °C, glacier/sea ice <−8 °C), snowfall, and slope (<35°; `docs/07` §7) | **0 B** (derived) | 0 s bake / ~10 ns post |

Total body-map growth: **+4.7 MB** (+1.3% on 354.6 MB), <1 s on the 30 s bake, ~45 ns/post (well under the 1 µs gate); bumps
`cache::FORMAT_VERSION` and `PAINT_VERSION`. Both `rock_kind` and `soil_kind` (0–4) stay queryable per post for later ore rules.

**Continuous transitions:** temperature and rain shift biomes over **20–80 km**, broken up by a **2 km** meso-noise plus `paint.rs`'s
**128 m** (`PATCH_LARGE`) and **32 m** (`PATCH_SMALL`) integer patch fields so edges feather into groves rather than stripes. **Trees vs
scrub vs grass** follow `SpeciesLimits::vitality` and canopy shade: deep moist soil (≥0.9 m, ≥700 mm rain) grows broadleaf forest; drier
medium soil (0.4–1.2 m, 200–700 mm) shifts to prairie scrub and yucca/agave; shallower or cooler open ground (0.3–0.85 m) holds grass and
flowers; steep/thin ground exposes scree and bedrock. Three local overrides cut across macro climate: **coast** (`altitude < 6 m` + low
`coast_dist` → beach sand over 5–15 m), **riverbank** (`bed_distance_mm < 65 m` + low `over_river_mm` → damp silt, willows and reeds
through arid land), and **swamp** (high `waterlogging` in flat basins/deltas → soil 4 and wetland flora over 100–400 m).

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
| **Terraces & layered cliffs** (alpine limestone) | Stratified rock dials (`layers_m`, `strong_share`, `dip`, `fold_m`) + 65 m / 16 m contour `ledges()` | Fine limestone terrace pieces (4–12 m flat benches, steep risers) chosen where `rock_kind == limestone` | Talus boulders along bench feet (`nyx1` has 0 cliff meshes; optional angular cliff set later) |
| **Dunes** (sandy desert) | `erode::Arid` badlands only; no aeolian dunes | Deterministic wind-aligned asymmetric wave (40–180 m wavelength, 3–18 m high, steep lee face) perpendicular to `climate::winds()`, gated by arid sand, low slope, low rain (~25 ns/post) | Sparse yucca, agave and scrub on troughs and packed flats |
| **Boulder fields** (granite mountains) | `erode::Alpine` / `Glacial` sharp ridges and walls | Raise post `rock_ppm` aggregate output on granite scree fans and ridge shoulders | All **15** geology boulders (restoring the 4 dropped **9–16 m** boulders), clustered by geology `sizeProbabilities` |
| **Flat wet ground + water** (swamps, marshes) | `maps::mouths()` widens flat deltas up to 9 km; `maps::flood()` drains all closed basins | Retain closed-basin **lakes** (layer-1 `lake_level`, `docs/06` §13 step 5) and widen `SHORE_FADE_MM` in saturated basins for braided shallow waterways (−3.5..0 m) | Floating aquatic plants (`bSpawnOceanSurface`) on water + emergent reeds and swamp trees |
| **Island peaks & coastal islets** | 5 hotspot volcanoes + subduction arcs; `maps::coast()` sinks islets <80 m with ≤3 land neighbours | Keep steep granite/volcanic sea stacks and small nearshore islets; sharpen hotspot peak dials | Coastal boulders and beach seaweed (`H = −0.2..0.5 m`) |
| **Ice & arctic snow** | `erode::Glacial` U-troughs only; no flat ice sheets | High-latitude sea-ice / glacier-drift shelves in `water()`/`post()`; add surface tag (`snow`/`ice`) in `Post` for Step 9 low wheel grip (`docs/06` §15 #9) | Wind-scoured exposed rock outcrops (`bExcludeFromSnow` clears plants) |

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

**First three biomes:** (1) **Forest (temperate, soil 3)** — proven in `valley_meadow`, showcases dense canopy, wind, god rays and rain;
(2) **Desert (arid sand, soil 1)** — exercises the sand texture set, dune micro-relief, yucca/scrub and harsh sun; (3) **Arctic (snow)**
— exercises the newly exported snow layers, bright-albedo exposure and snow weather before the planet needs them.
**Weather fit:** `clear`, `broken`, `deck` and `storm` clouds work everywhere; biome presets pair `WP-Y6`'s `storm` (rain + wet surfaces:
forest, grassland, swamp, coast), `snow` / `blizzard` (arctic, alpine, high mountain; `T < 1 °C`), a new **dust/sand haze** preset (warm
Mie lift + low visibility, no rain — desert, arid prairie), and **low mist** (swamp, coast; `docs/07` §8).
**Time to first picture & disk:** first pick takes **~15–25 s** (kit export 4–8 s + 2 km bake <0.5 s + parallel `SCRuntimeMesh` build of
35–85 meshes 10–15 s, progress shown over plain ground); cached reloads take **<1.5 s**. Standalone kit disk is **~300–350 MB**,
deduplicated in cache to **~550–650 MB** for the first 3 biomes and **~0.9–1.1 GB** (incl. processed Nanite meshes) for all 9.

### 6.1 What the viewer can build

| Step | Works at runtime | What it needs | Cost measured |
|---|---|---|---|
| Static Nanite build | Yes | The viewer's `SCMeshBuilder` builds and installs static meshes in Win64 game targets. Forest plants use triangle Nanite at authored LOD 2, with a height-based bend and leaf hinges from cut alpha cards. | Pending the forest witness |
| Skinned Nanite build | Encoder only | `NaniteBuilder` takes bone indices and weights. The valley path needs `USkeletalMesh::Build`, the imported LOD model and the skeletal builder to produce the instancing bone map, fallback and render buffers. A packaged viewer has no equivalent of that pipeline. | No runtime asset build |
| Assembly parts | Encoder only | `BuildAssemblyPart` accepts prepared geometry and `Build` accepts assembly nodes. The skeletal assembly path needs per-part geometry, material remaps and a common bone map and reference pose. The runtime static wrapper uses individual meshes. | No assembly build |
| Wind tracks | Playback and blend | The transform provider can allocate and blend tracks at runtime from cooked clips. The valley writes animation data with the editor's animation controller and compresses the clips during prep. | No runtime clip bake |
| Instanced skinned components | Yes with ready assets | `UInstancedSkinnedMeshComponent` needs an installed skinned render asset and provider data. The forest uses instanced static components with the shared wind collection. | Pending the forest witness |
| Ground texture arrays | Yes | The importer reads the selected DDS mips, packs smoothness and height, and uploads three transient mipmapped arrays. `M_SC_Ground` reads them with the tile layer atlas. The viewer uses BGRA8 arrays up to 1024². | Pending the forest witness |
| Scatter | Yes | `uc-valley` emits transforms and per-instance data for the core and ring. The importer groups them by kit mesh, material and cover. | 2.21 s to scatter 107,645 instances in the forest export |

The first native forest export took 19.84 s on the shared machine, including 7.30 s to forecast cover. The 96.7 MiB tar uses the
authored LOD 2 and drops one texture mip. Full-detail plant variants took over 12 s each to build in the editor host.

## 7. The work

| PR | Scope (first shows most for least) | Done criteria | Test (fails without change) |
|---|---|---|---|
| **1. `M_SC_Ground` array rework** | The trial of section 3 (how a triangle gets one set of layers); then replace `GROUND_TURN` with 3 packed `Texture2DArray`s + top-3 vertex layers, 2-tap stochastic hex tiling, macro normal fade, slope-gated biplanar rock | Compiles; fixes 13 m squares, 30 m grid repeat, and 50 reads/px (≤10 typical, ≤19 max) on `valley_meadow` and WP-W9 planet | Material stats check (samplers/reads) + editor tile-border seam test + 30 m / 300 m shots |
| **2. Exporter fixes & `sc_export_kit` FFI** | Whole-body kit with mesh/material variants, all boulder sizes, soil and water flags, plus snow, biplanar, medium and shading layers. Add `sc_export_kit` and `ISCArchive::ExportKit`. | Every resolvable native species, record-selected shared dry-ground plants, and the authored rock and layer sets. Report unresolved GUIDs. | Synthetic record and FFI tests, the nightly `nyx1` archive test, and a single-place kit file comparison |
| **3. Outdoors multi-biome places** | Biome + weather + hour in `FSCOutdoors` / `FSCSky` / Picker / `/outdoors` RPC; on-demand 2 km patch import & cache for Forest, Desert, Arctic; snow & dust weather presets | Plain ground works without install; Forest/Desert/Arctic import once (~20 s), cache, reload <1.5 s | Editor tests for preset parsing, no-archive fallback, cache hit, and `/outdoors` RPC round-trip |
| **4. Continuous biome fields in `uc-planet`** | Add 4×4 `rock_kind`, `coast_dist`, `sediment` maps (+4.7 MB) + post-time `soil_depth`, `waterlogging`, `permanent_ice`, dry warming, and continuous top-3 layer paint (`PAINT_VERSION`/`FORMAT_VERSION` bump) | All 9 biomes appear continuously on a 1,000 km seed; `rock_kind` & `soil_kind` queryable per post; bake +<2 s | Rust determinism tests (10⁵ face-edge/corner points bit-equal, Windows/Linux digest match, 9-biome coverage, weights sum to 255) |
| **5. Biome relief in `uc-planet`** | Limestone fine-terrace pieces, wind-aligned dunes, closed-basin lakes & marsh flats, small coastal islets, arctic sea-ice shelves + low-grip surface tag in `Post` | All 6 landforms present with post time ≤1 µs and intact face-edge continuity | Rust unit tests per landform (dune axis vs `winds()`, lake retention, terrace steps, ice tag, edge continuity) |
| **6. Planet scatter & WP-W11 handoff** | Move scatter into `uc-planet::scatter(node, classes)`, compile whole-body kit pack (<1.5 MB), snap `bSpawnOceanSurface` to `Ground::water()`, freeze 32-byte instance contract for WP-W11 | Deterministic blocker cut (≥20 mm stem / rock), cell independence, kit-pack digest match, tile-density report for WP-W11 | Rust unit tests for blocker cut, water-surface height, cell independence, and whole-body pack round-trip |

**Decided by the owner on 2026-12-31: yes to all three recommendations.** The questions were:
1. **Desert cacti from outside `nyx1`?** Yes. Pull request 2 applies the shared dry-ground rule in section 5.
2. **Distinct pale limestone texture set?** All 4 `nyx1` geologies share one rock texture set; the archive also holds an unused limestone
   rock set (+23 MiB @1K, +93 MiB @2K). **Recommendation:** tint `nyx1`'s rock set pale on limestone first (stays at 21 slices); add the
   second set only if alpine cliffs look too close to granite.
3. **Outdoors first-use import UX and starting trio?** **Recommendation:** ship **Forest, Desert, Arctic** first beside today's instant
   plain ground, with a one-click import notice (~300 MB, ~20 s) on the first pick of each biome instead of silent background writes.
