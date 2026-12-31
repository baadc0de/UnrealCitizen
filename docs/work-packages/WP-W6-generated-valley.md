# WP-W6 — One generated valley, and the plant load test

**Goal:** a scenario in a valley made by our own rules: flat meadow at the ship, forest, boulders, hills to the horizon,
dressed with Star Citizen's plants, rocks and ground textures, imported at prep. Trunks and boulders stop players, ships
and shots. Then the measurement: do 300,000 plants, and 500 terrain tiles appearing at 300 m/s, hold 60 fps on an RTX
4090? Decided by the owner on 2026-12-29. Nothing game-derived in Git, no hard-coded game value, no branch on an
asset's name.

## Parts

One part is one pull request; "after" means merges after: all but D and H2 **start at once** on the fixtures in A's
first commit. Unreal builds queue: C, E, G, F. Codex Sol suits A, B, E, H; Claude Opus the rest.

- **A Generator:** new `crates/uc-valley`; `uc-bot`, `scripts/build_linux.sh`; the CLI's `main.rs`, new `valley.rs`.
- **B Kit:** `scviewer-core`: new `climate_library.rs`, `kit_export.rs`; the CLI's `main.rs`, new `kit.rs`. StarBreaker,
  one submodule step (it empties the package cache): public functions over `placed_meshes_to_decomposed` and
  `LooseTextures`; roles for Organic slots 10, 11, Vegetation 10; submaterials unused by level 0 dropped.
- **C Level:** `UCScenario.*`, `SCViewerSubsystem.cpp`, `scenario_verify.rs`, `SCPrepareCommandlet.cpp`,
  `SCPrepareDeep.cpp`, new `SCPrepareValley.*`, `SCTerrainTile.*`.
- **D First look,** after A, B, C: new `game/Config/Scenarios/valley_meadow.json`, prep, repairs; three views and a
  walk in today's materials. E, F, G repeat the views.
- **E Foliage switch, plant meshes:** both `DefaultEngine.ini`, `SCProcessedMeshCache.cpp`, `SCMeshes.h`,
  `SCMeshBuild.cpp`, `SCMeshImporter.*`. All shaders and Nanite meshes build again: announce the merge.
  `RenderFormat()` gets the switch, `AllowVoxels`, `AllowAssemblies`, or old meshes load.
- **F Leaf cutter,** after E: new `SCLeafOutline.*`; `SCMeshImporter.*`, `SCImportJob.cpp`, `SCMeshBuild.cpp`.
- **G Masters,** after C: `create_materials.py`, `SCMaterialBuilder.*`, `SCMaterialDescribe.cpp`, the masters; the
  ground's material in `SCPrepareValley.*`.
- **H1 Load test tool,** after C: new `ValleyLoad/` in the game module, `game/scripts/rpc/valley-load.ps1`.
- **H2 Measurement,** after D, F, G, H1: a record in `viewer/verification/`.
- **I Mesh Terrain trial,** after A, C; merged only if it passes. Tried on 2026-12-30, not adopted: `WP-W6-I-mesh-terrain.md`.

## The seams

Pack axes: X forward, Y right, Z up; origin: the valley's middle, ground height 0. Game (x, y, z) → (y, x, z); glTF →
(−z, x, y); Unreal cm: mm/10. Integers: `_mm`, `_mc` (0.001 °C), `_mdeg`, `_ppm` (1,000,000 is 1), rounded half away
from zero. Files little endian, digests BLAKE3.

Fixtures, in `crates/uc-valley/tests/fixtures/`: `key.json`; `kit_min/` (tree with stem, grass without contact, rock;
made-up GLBs and textures); `valley_min/` (core 129 posts of 1 m, ring 33 of 8 m, tiles of 64 m, nine instances with
wind phases).

### S1 The key: definition → C, A, B

```json
"valley": { "seed": 1, "body": "<object container>.socpak", "geology": 2, "soil": 3, "region": 1,
  "height_mm": 1899000, "temperature_mc": 10400, "rain_mm": 1187, "soil_mm": 2000, "season_ppm": 500000 }
```

D's values: a place on Nyx 1; `geology`, `soil`, `region` index the body's lists. Excludes `environment`, `environments`,
`world`; the source is `<scenario id>.valley`. Prep writes the object to `key.json`.

### S2 `kit.json`: B → A, C

`scviewer kit --key <key.json> <dir>` writes a decomposed package and `<dir>/kit.json`. Last line: `<path> <bytes>
bytes <digest> meshes=<n> archive=<build>`. `meshes` go by `id`, the rest by GUID, then file order.

```text
{version:1,archive,key,gravity_um_s2,meshes[],species[],rocks[],ground[],ground_tint_srgb?,cover_tint_srgb?,litter_tint_srgb?,bedrock_slope_mdeg?,missing[]{source,field}}
meshes[]    {id,glb,kind,surface,min_mm,max_mm,stem_mm,crown_mm,points_mm,triangles}
species[]   {guid,limits,no_soils,no_regions,dominance_ppm,sparsity_ppm,season_ppm,shade_ppm[],
             growth{weight_ppm[3][3],mode[3]},variants[]}
rocks[]     {guid,limits,chance_ppm,variants[1]}
variants[]  {mesh,size_mm,weight,stages[2],cover,canopy_mm?,litter?,scale_ppm[2],z_mm[2],
             turn_min_mdeg[3],turn_max_mdeg[3],turn_step_mdeg[3],slope_align_ppm}
ground[]    {layer,use,surface,color,normal,smoothness,height,tile_mm}
limits      {height_mm,temperature_mc,rain_mm,soil_mm,rock_ppm,slope_mdeg,light_ppm}{min,max,low_ppm,high_ppm}
```

- `gravity_um_s2`: the body's, down negative. `id`: archive path, lower case; `kind`: `plant`, `rock`; `surface`: its
  type; `stem_mm`, `crown_mm`: radii.
- `no_soils`, `no_regions`: bit masks. `shade_ppm`: per growth stage. `weight_ppm`: by noise size and band; `mode`: by
  band. `stages`: first, last.
- `chance_ppm`: the geology's bin for the rock's **own** lowest rock size; cover 1,000,000.
- `slope_align_ppm`: the record's. It is 1,000,000 when all materials of the mesh carry `CONFORM_TO_TERRAIN`: the
  client's shader bends such cover to the ground, our rigid instances lie along the slope instead.
- `use`: `soil`, `scree`, `bedrock`; pictures are package paths; a gloss file of kind roughness counts as missing.
  When the ground record has no authored tile period, write `tile_mm: null` and record it in `missing`; G draws
  such a layer with 4 m a tile.
- `ground[].color` holds codes, not a colour: G is a lightness laid over the ground's colour, B the share of stones
  that take the bedrock's colour (`docs/pu/planet-materials.md`).
- `ground_tint_srgb` samples the body's near-colour lookup at the kit's temperature and rainfall.
  Living cover uses its species' far lookup, and litter uses their under-canopy ground-cover lookups.
  The bedrock slope comes from the body's cutoff in one minus cos(angle).
- A limit's factor is the product of its two sides. A null side is not tested at all, even outside `min..max`.
  A present side gives 0 beyond its bound. Inside the bound, an impact of 0 gives 1 and a positive impact raises
  the smoothstep from that bound to the middle to the given power. Slope uses 0 on both sides. For `soil_mm`,
  species use null `high_ppm` and rocks use null `low_ppm`. Rocks have only soil, rock and slope limits.
- Use the mesh's authored collision shapes at any height. Represent a capsule or cylinder as an open 8-sided
  prism. The capsule's axial half-extent is its segment half-height plus its radius. Keep authored triangles
  with (b−a)×(c−a) outward.
- Generate contact only for non-cover variants. For a rock without a shape, use a convex hull of visible LOD 0
  with at most 64 triangles. For a plant without a shape, measure the basal closed section up the stem. For
  cards, scale the closest-height non-cover variant's authored stem contact within the same species to the
  card mesh height. Generate an open 8-sided prism for a stem of at least 20 mm radius if its top at the
  largest variant scale reaches the standing walker's leg gap. Below that gap, leave contact empty and set
  `stem_mm` to 0. Empty points and triangles mean the mesh does not block. List each generated shape in
  `missing` with field `collision`. Turns about X, Y, Z are −(game y, x, z), limits swapped.
- **Selection:** species with vitality ≥ 0.4 at the key's climate, rock size 0, level ground; no `eHarvestable`
  variants; rocks whose rock limit starts at 0.5 or less. Expected: 6 species, 75 plant and 11 rock meshes.
- An absent field goes to `missing`. `.geoasset` repeats `bGravityAligned`: parse to a JSON value first.

### S3 The valley's files: A → C, H, I

`scviewer valley --kit <kit.json> --key <key.json> --id <scenario id> <dir>/env.ucpack` writes all files; last line in
`WritePack`'s form.

- `valley.json`: `{version:1,kit,core,ring,far,ground[],tiles[]{grid,ix,iy,first,count},files{name:digest}}`; `kit`: digest;
  `core`, `ring`, `far`: `{posts,step_mm,tile_quads}`; `ground`: up to 4 kit indexes
- `height_{core,ring,far}.bin`: `i32` mm per post; `ground_{core,ring,far}.bin`: `u8`×4 layer weights, sum 255.
  The far grid draws the same relief out to 4,096 m from centre at 32 m spacing. Its inner edge joins the playable
  ring. It contributes no tile rows, plants or contact.
- `cover_{core,ring,far}.bin`: two bytes per post for living cover and litter. Prospective small-cell cover uses
  the scatter rules and local crown shade beyond the core. Prep puts these weights in UV1.
- `contact.bin`, the pack's triangles for C++: per tile `u32` count, then per triangle `i32`×9 mm and `u32`: 0 ground,
  else 1 + `meshes` index
- `instances.bin`, 32 bytes each:

```text
 0 u16    index into kit `meshes`
 2 u16    bit 0 blocks, 1 cover, 2 rock
 4 i32×3  position, mm
16 i16×4  quaternion x y z w /32,767, w≥0; turns applied X, Y, Z; positive yaw takes X to Y
24 u16    scale /10,000
26 u8×2   health (255 = well), season (column of the colour table)
28 u16×2  wind phase X, Y, from the cell's hash
```

**Grids** are centred; post iy·N+ix, from the lowest X and Y. Core: 513 posts of 1 m, tiles of 64 quads. Ring: 257 of
8 m, tiles of 32, none over the core. Quads split from (ix, iy) to (ix+1, iy+1). On the core's border ring heights are
multiples of 8 mm, core posts lie on the line between. Order: core, ring, then iy, ix; in a tile large cells first.
The origin has a flat 72 m radius pad and a 60 m radius clear of blockers to fit the C2.

**Contact** is baked from these rounded values. Bundle: `environment` and `interior`, both with id `<scenario
id>.valley`; ground `Deck`, one object per tile; blockers `Hull`; the kit's gravity on Z; no apertures.

**Placement:** cells of 16, 8, 4, 2, 1 m (ring: 16, 8), one random point each, large first. Each slot tries a rock, then
a plant. Cover rocks and plants go in the separate cover slot, available only up to 4 m. Integer hash; noise of
200, 20, 2 m on every field; only `libm::pow` is float. Hash, noise, limits and
scatter are to serve round bodies later: they take seed, level, ix, iy, the cell's edge in mm and the field values, and
know neither the grids nor flat ground.

1. Share: the largest cell L up to `size_mm` gets `1−(size−L)/L`, cell 2L the rest; past either end the last cell all.
2. Vitality v: the factors without light, times nine growth noises n (size, band; the same for all species) of weight w,
   clamped to 0–1 each time: `dependency` `lerp(1,n,w)`, `exclude` `lerp(1,1−n,w)`, `midgrey` `2((n−½)w+½)`.
3. Stage s: v × number of stages. A variant's effect: `smoothstep(first−1→first)·smoothstep(last+2→last+1)`.
4. Chance for plants: `share·sparsity·v·effect·light`. For cover plants, use `share·smoothstep(0→0.01)` of
   `v·effect·light`. Rocks in either slot use `share·chance·factors`.
5. One random number against the best chance. Choose the species by chance × dominance, then the variant by weight ×
   its own chance from rule 4.
6. Start with full light and multiply by 1 − shade for each kept plant in a larger cell. Interpolate the authored
   shade by growth stage and taper it to zero at the authored canopy radius. Evaluate living plants' light limits
   on the light left. Younger variants favour light gaps in patches along the clearing. Untagged cover and untagged
   non-upright sub-assets are litter. Their chance follows the strongest nearby canopy of a litter-bearing plant,
   independent of light.
7. A living blocker falls when a higher-ranked one (cell, rock, hash), kept or not, lies within both stem radii and a gap.
   The litter pass reads these settled plants, including crowns of its own cell size. Loose litter thins out from
   the crowns' centres. Fallen wood uses its authored variant frequency and projected contact shape to clear stems.

### S4 In the engine: C, E, F, G, H

- **Tile (C):** in the plugin module `SCBridge`, exported. `UStaticMesh* SCTerrainTile::Build(const
  FSCTerrainTile&, UObject* Outer, FName)` feeds `FSCMeshes`, so the game target gets WP-U7's builder.
  `SetUp(UStaticMeshComponent&, UMaterialInterface*)`: `bLumenHeightfield`, ray tracing, no collision. `FSCTerrainTile`:
  `{Quads,StepMm,CentreMm,Heights,Weights,Positions}`, (Quads+3)² posts, one beyond each edge for normals. `Positions`,
  empty here: the posts' places from the centre in cm, for tiles that are not flat grids. Vertices from the tile's centre;
  UV0: X, Y in metres from the origin; vertex colour RGBA: weight/255; a skirt.
- **Instances (C, H → G):** `NumCustomDataFloats` 4: health, season, wind phase X, Y, each over its integer's maximum.
  Plants get `WorldPositionOffsetDisableDistance`.
- **Plant (E):** `FSCDerivedMesh::bPlant`: a used slot is of family `Vegetation` or has token `WIND_BENDING_VEGETATION`,
  `ORGANIC_WIND_BENDING` or `WIND_BENDING_MAIN` (GLB `materials[].extras`).
- **Vertex channels (E → G)**, plants only, unpacked before `SRGBToLinear`:

```text
     meaning                                     plain  packed
UV2  flexibility, phase                          R, G   (R>>1)/127, ((G&0xE0)+(A&0x1F))/224
UV3  flutter, AO                                 B, A   (B>>6)/3, (A>>5)/7
RGB  bark layers 2 and 3, displacement mask      white  ((B>>2)&15)/15, ((G>>1)&15)/15, (B>>1)&1
```

Packed: `Organic` with `ORGANIC_WIND_BENDING`; `Vegetation` with `PackedVertexData` 1. Alpha belongs to the voxels.

- **Leaf cutter (F):** `int32 SCLeafOutline::Cut(FMeshDescription&, int32 Slot, const FSCCoverage&, uint8 Limit, float
  ErrorTexels)` returns the triangles left. `FSCCoverage`: `{Width,Height,Alpha}`, row 0 at V 0, wrapping. Cut: slots of
  the Vegetation master with `AlphaTest` > 0 (the limit); coverage: alpha of slot 3, other families slot 1. `Derive` sees
  only the GLB: the job hands it the mesh's material sidecar, which names the exported texture. Decode its first mip up
  to 1,024 texels; its hash and the cutter's version join `ContentHash`. No texture: warn, do not cut.
  `sc.Import.CutLeaves` is in the mesh key: E adds it at 0, F sets it to 1. The cutter records the slots it cut in
  `FSCDerivedMesh::CutLeafSlots`; G draws those opaque and every other one masked.
  The default is 6 texels. Closing fills the thinnest gaps first. Weighted by the real cards, the cut covers more area
  than the mask by 46% for tall grass, 43% for grass seeds, 37% for achillea, 6% for birch, 5% for nettle, 2% for hazel,
  and about 3% for poplar.
- **Masters (G):** `M_SC_Vegetation` (also other families but `Organic` with a wind token, without table and
  transmission), `M_SC_Organic`, `M_SC_Ground`. One wind function, the game's parameter names; leaves two-sided;
  `used_with_voxels` and instancing on. Ground: packed `Texture2DArray` parameters (`GroundColorArray`,
  `GroundNormalArray`, `GroundSmoothHeightArray`, `GroundMediumNormalArray`) with `LayerTile0`–`7`, `LayerFlags0`–`7`
  and the shared `GroundLayerAtlas`, bound from `valley.json`'s `ground` in place of C's Illum master with layer 1.
  The ground tiles layers on a periodic triangle grid with random rotations and offsets, height-sharpened joins, and
  slope-blended two-plane rock projection; a medium normal array adds distant relief while close detail fades out.
  Three scales of noise break the soil–rock boundary and fine height resolves the near overlap. The smallest scatter
  cells thin where the baked forecast carries their colour. In the core, overlapping crowns and metre-scale noise give
  the close forest floor its rough litter bed.

### S5 The level: C

`EnvironmentLevelPath` accepts `.valley`. `kit` runs through `RunWriter`; C compares `FileDigest` and `archive=` itself:
`WritePack` takes only packs. `valley` runs through `WritePack`, its other files are checked against `files`. C imports
the package and replaces its display parts:

- Every component tagged with a GLB's path, but not `SCGameCollision`, becomes one instanced component per tile and cover
  bit, with mesh **and** override materials.
- Collision: one hidden mesh per tile from `contact.bin`, a slot per `surface` (ground: the first layer's), tagged
  `SCGameCollision`, out of shadows, ray tracing and distance fields. Profile `BlockAll`, not the Pawn-only responses of
  ship colliders. Visible meshes have none.
- `CookEnvironment`, run last, saves only what `ASCVehicle::SourcePaths` holds: add tiles, colliders, ground textures as
  `<scenario id>.valley/<file>/<tile>`.

One plain `ASCVehicle` holds the place at Z −5 cm; sun and sky as in `Viewer_Daylight`. Stamp lines: digests of
key, kit, pack, writer. `RecordFormat` stays.

### S6 Load test routes: H1

Gate `uc.Valley.Enable`. `/valley/load` `{plants}`, `/valley/run` `{leg,variant}`, `/valley/stop`, `/valley/status`.
Launch the prepared map with `valley-load.ps1 -Map <level> -ValleyDir <generated files>`. Its load request passes the
files as `dir`, which defaults to `out/valley/<scenario>` when the game was started with `-Scenario`. Use the
corresponding prepared map for the foliage-off and masked asset variants.
The million-plant load also sets `variant` to `plants-1m` to select the reduced copies before allocating instances.
Each measured leg writes the walk spike's `frames.csv` and `result.json` with frame percentiles in ms, sampled peak local video
memory in bytes, core area in m², component and rendered instance counts, actual placement counts, warnings and late
tiles. Each flight tile records game-thread build time and time from request to first renderer visibility, both in ms.
Flight tiles use per-primitive visibility so Nanite supplies that timestamp.

## Load test

- **Scene:** copies of the core, every second one mirrored so that heights meet, until `plants` **blocking** plants stand
  (bit 0, not 2): about 4 km square. One instanced component per copy, mesh, cover bit and draw part. The reader uses
  the manifest's tile order to pick core instances from level-wide skinned components. Copies reuse the skinned mesh
  and its shared wind provider. The no-wind variant holds the skinned meshes in their reference pose. In the
  1,000,000-plant variant, copies beyond the base's 300,000 carry only blocking plants and rocks, to fit the GPU Scene limit.
- **Flight:** 500 tiles of 128 m (64 quads), five wide, built while flying: in the game target after WP-U7, until then
  in the editor.
- **Legs:** stand in the forest, 20 s; at its edge, 20 s; walk 5 m/s, 30 s; fly 300 m/s at 50 m, 43 s; look along the
  forest from 1,000 m, 20 s. 1920×1080 and 3840×2160, `t.MaxFPS 0`, first pass discarded.
- **Base,** in brackets the variants, one change each: `r.Nanite.Foliage` 1 in both projects (0, foliage-off);
  eligible plants Voxelize, `NumRays` 64, `bVoxelNDF`, no `bVoxelOpacity` (100,000; 1,000,000; not in ray tracing).
  When neither foliage nor `r.Nanite.AllowVoxels` enables voxels, these plants use PreserveArea. Plant and `Organic`
  fallbacks use relative error 1. Cut leaves use `r.MegaLights.HardwareRayTracing.EvaluateMaterialMode`
  0 (masked, 1); `WorldPositionOffsetDisableDistance` up to 100 m (50, 200, no wind). For voxel meshes, prep caps it
  before the first projected voxel transition at the shorter test resolution. Prep disables material offsets if it cannot read the voxel size.
  `r.RayTracing.Nanite.Mode` 0 (2); `r.RayTracing.Culling.Radius` 30000 (60000); `r.Nanite.Streaming.StreamingPoolSize`
  1024 (512, 2048); Lumen World Cache on, sun at rest (stepped sun), DLAA (TSR).
- **Leaf comparisons:** prepare with `-LeafErrorTexels=6`, `12`, `24`, or `-UncutLeaves`. The valley stamp includes the
  leaf settings and the cutter version for cut levels, so each preparation reuses only a matching level.
- **Valley wind:** format 84 saves instanced skinned meshes and shared 0, 3, 6 and 10 m/s tracks for living trees and bushes.
  Their bones carry the stem, branches and sprays through the voxel transition. Ground cover uses material wind to
  40 m where the mesh can stay in triangles that far, and a three-bone rig where it would voxelize sooner.
  The wind preparation also saves rigid leaf regions where a cut atlas and a uniform skin transform support them.
  These meshes use triangle Nanite for the leaf material's rotation and lighting. Ground blades stay on their root bend.
  An unsafe atlas uses the original rig and materials.
  Skinned instances with the same mesh and drawing flags share a level-wide component to fit Nanite's transform buffer.
  The kit's biome tags and litter flags keep stumps, fallen logs and litter static with material wind disabled.
  Each instance picks a track from its position along the wind and its own phase.
  `sc.PlantWind <m/s> [heading]` sets the shared wind and blends the saved strengths. Contact stays on the tile colliders.
  While a prepared plant actor is active, the shadow biases are at least 3.5 for Nanite LOD and −0.5 for directional VSM pages.
  After the last such actor leaves, the current user settings take effect again.
- **Pass** (H2, base): p95 at most 16.7 ms on every leg, no overflow warning, every tile drawn within 1 s of its request;
  a hangar and a ship look as before the switch.

## Mesh Terrain trial (one day): I

At prep, without World Partition: 16 bases of 128 m from `height_core.bin`, four weight channels, one Boolean overhang,
beside own tiles. **Pass:** builds unattended, reopens the same; 10,000 heights outside the overhang within 1 cm; weights
within 1/255; no cracks to 500 m; the overhang lit like rocks; GPU time and memory within 5 % of own tiles; the game
target compiles. **Stop** at the first failure.

## Checks: what fails without the change

- **A:** a walker, a ship's box and a `Shape::Ray` stop at the trunk, not at grass; a tile computed alone equals the
  same tile of the whole in the nightly run; one `uc-bot` witness line.
- **B:** a made-up library gives the expected `kit.json`; archive test: S2's counts.
- **C:** `valley_min` as a level, reloaded: heights and transforms equal the files, no component lacks mesh or material,
  tiles have `bLumenHeightfield`; an `ECC_Visibility` trace and a Pawn sweep stop at ground and trunk, not at grass.
- **E:** S4's channels from both layouts; Nanite settings of plant and rock; the switch changes the cache key;
  `SCBridge.Look.ConfigParity`.
- **F:** a card with a disc as alpha, through `Derive`: area within 2 %, attributes interpolated; another texture,
  another key.
- **G:** each family gets its master, none the fallback; the valley's ground `M_SC_Ground`.
- **H1:** a run on `valley_min` writes both files.

## Left out on purpose

Planet code, height fields as a pack kind, GPU grass, Nanite assemblies, DynamicWind, far forest, passing seasons,
harvest, weather, water, packaging; ships' broad phase (WP-F7 PR 2).

## Other documents

A: `docs/pu/simulation-pack.md`; the layout in `AGENTS.md`. C: `WP-F10-scenario.md`.
G: `docs/pu/planet-materials.md`, "Into Unreal".
