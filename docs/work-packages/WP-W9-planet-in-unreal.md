# WP-W9: the planet in Unreal

Step 2, "Ball", of [`docs/06-round-planets.md`](../06-round-planets.md) (section 13 row 2, with sections 4, 5, 8, 10, 12 and 14; "§" is that document). Released by the owner on 2026-12-30. Branches `wp/W9-<part>`, board #3. Sky, sun steps and clouds follow [`docs/07-sky-and-weather.md`](../07-sky-and-weather.md) ("docs/07"). Written against project `a6cd9ac7` and engine `f3a44774`; nothing was built or run for it.
**[M]** measured by the project, source named; **[P]** read in the code; **[C]** calculated; **[A]** assumed, to be measured.

## 1. What it is, and what done means

The ground that `uc-planet` makes from a seed (step 1, WP-W7: #209, #222, #234, #237) is drawn in Unreal, from orbit down to standing on it, with air, sun and sea. The architecture is accepted and is not reopened here. A measured number that overturns a part of it goes to the owner; the worker does not change the design.

**Done means:**

- The big body (1,000 km) and a 100 km moon are drawn from one seed, with the world fixed to the body and its centre at the world origin.
- The legs of section 7 are flown by a script and filmed; the tables of section 7 are filled from files named in the report.
- The two views of section 2 have been shown to the owner beside the reference pictures, and the owner has said what is still wrong.
- Within 50 m, 10,000 points on the finest built mesh differ from `post` by at most 1 cm (§6). Pull requests J (plain form) and L (Nanite form) build this gate.
- §10 and §13 row 2 of docs/06 carry [M] where this step measured, and every sentence that the code has overtaken is corrected in the pull request that overtakes it.

## 2. The look to aim for

From the owner's reference pictures (not in the repository). It is an interpretation, not a copy; no game value is taken over. Every colour is our own: a table in the repository, read by our own fields. The pictures of the ground layers come from the game's archive at prep, as in the valley; they hold lightness and relief, no colour [P `create_materials.py`].

**From orbit, part of the disc, sun from the side.** A thin blue rim of air, brightest on the sunlit limb, black within a few pixels. Land is warm: reddish ochre and tan, not green from this height. Water is dark, between teal and near black, and lighter and greener in the shallows along a coast. The terminator is a broad soft band where the land passes through orange and brown into black; there is no line. Relief shows as tone, not as shape. The reference has cloud over most of the disc. Cloud is docs/07 step 7, not this step: our disc is barer, so land and sea must carry the picture alone.

**Some hundred metres over hills, a warm sun not far above the horizon.** Green on valley floors, in the hollows and up the shaded flanks to the crests, in broken patches of 20 to 200 m with soft borders. Tan and ochre dry ground on crests, spurs and sun-facing sides. Only ridge lines and the steepest faces are bare grey-brown rock, with lines running down the slope; the gullies between the ribs are greener than the ribs. Colour follows form: no border runs across a slope without a cause in the ground. Blue haze lies in the valleys; each ridge behind is paler and bluer; the far peaks are flat shapes. Long soft shadows. A few dark clumps of trees stand on the floors: they are step 4.

**Where we are.** The crate's own pictures show true mountains from 40 km, and from 300 m over a valley a wall of one beige with no form near the eye (WP-W7 section 10 says so). Their colour rule turns every flank over 22° to rock [P `examples/view/paint.rs`], while the generator's hillsides rest at 27° to 32° [P `erode/landscape.rs`]: that rule is replaced, not carried over. The gap is material and light first, generator second (section 8).

## 3. What exists, what is new, where it goes

| Exists [P] | Used for |
|---|---|
| `uc-planet`: `Planet::new`, `post`, `bound`, `chunk`, `left_out_mm`, `map_amplitude`, `step`; queries take `&self` and may run on many threads | the ground. The heights alone of a 67 x 67 tile cost 1.8 to 3.5 ms on one thread [C from 0.393 and 0.786 µs a post, M]; with the fields of 5.1 about three times that |
| `SCRuntimeMesh` (module `SCMeshBuilder`, WP-U7 #211): `Build` on any thread, `Install` on the game thread, `Launch` for one build a task, `SerializeRenderData`, a page budget of 24,576 root pages | the Nanite form of a tile. Its bare test tile: about 0.2 s on a worker, 0.2 ms on the game thread, 6 pages, 14 to 20 tiles a second on the whole development machine with nothing else running [M, PR #211] |
| `SCTerrainTile::Describe` with explicit `Positions`, four layer weights in the vertex colour, two values in UV1; `FSCMeshes::BuildRuntimeNanite` and `InstallRuntimeNanite` | a tile on a sphere needs no new vertex path. Nobody calls the three together for a tile today |
| `M_SC_Ground` from `viewer/scripts/create_materials.py`: four layers, cover, litter, height blending, repeats by distance; the valley's ground instance, made at prep by `GroundMaterial` in `SCPrepareValley.cpp` from `scviewer kit` | the ground master and the way its layers are filled |
| `UCSky` (`uc_sun`, the stand-in body, the clock); `SCSky` when WP-Y3 is merged | sun direction; sun, sky light and air |
| `ValleyLoad/`: a gated actor, routes, an own camera, variants, `frames.csv` and `result.json` | the pattern for the run |
| `game/scripts/package_showcase.ps1`: `BuildCookRun` of the game, Development by default, for a prepared scenario; the nightly gate `runtime-mesh` stages the viewer the same way | the start of the staging script |

| New | Where |
|---|---|
| `tile(node)` with fields per post and a measured skirt depth; the surface rule; orbit maps; progress and cancel in the bake; maps saved and loaded; cost rows | crate `uc-planet` |
| A planet handle without a session, capability bit 25 | `ucsim` (crate, header, `docs/pu/allocations.md`); the library the game already links in every target |
| A plain mesh built on a worker, in every target | plugin `SCBridge`, Runtime module, outside `SC_WITH_MESH_BUILDER` |
| Early release of a retired Nanite mesh; the test command's planet tile, rings and plain mode | plugin `SCBridge`, module `SCMeshBuilder` and `SCRuntimeMeshTest.cpp` |
| Skirt depth, texture coordinates and a third pair of values for a tile; the two-sided ground and its planet inputs; the sea material; a body in `SCSky` | plugin `SCBridge`, Runtime; `viewer/scripts/create_materials.py` |
| Selection, tile factory, behind an interface that knows no `ucsim` | plugin `SCBridge`, Runtime, folder `Planet/` (question 1) |
| The source over `ucsim`, the stand-in list of bodies, up as a vector, the run, routes and legs; the prep of the planet's ground | game modules `UnrealCitizen` and `UnrealCitizenEditor`, folder `Planet/` |
| A stage-only mode for the Development game; the leg script; the still comparison | `game/scripts/` |

**Two hosts.** Nanite's run-time builder is compiled into Win64 game targets only (`SC_WITH_MESH_BUILDER`, `SCBridge.Build.cs` [P]); the game is started every day through the editor with `-game`, where it is 0. So the plain worker build goes into `SCBridge` itself, and **the editor host draws plain tiles only**, built on workers [A: render data filled by hand installs in an editor target; if not, that host takes `FSCMeshes::Instantiate` with `bCoarseProxy = true`, the game-thread build without Nanite, distance field and cards]. Today's full editor build is not used: at 645 ms a tile [M, valley load test] a camera place of 400 tiles would take over four minutes [C]. The editor host serves stills, material and sky work, and M1 and M2, which compare frames within one run. Every other number about tiles and frames comes from a **staged Development game** of `UnrealCitizen`, which nobody has run yet (pull request K). `result.json` names the host.

## 4. First: what could overturn the plan

Three measurements, before any part of section 5 is built on them, each on the smallest scene that can answer. The Rust parts do not wait for them: tiles are local to their own centre in any anchor.

**M1, precision at 10⁸ cm (§5).** The checker was 2 m away at 1920 × 1080 with a 20° view, exposure locked and anti-aliasing off. At the origin, pole, equator and 45° south it recorded 100 standing and 100 creeping frames at 1 cm/s. The edge limit is 1 mm.

- First round [M, `49638dcf`]. The checker passed identically at all sites (0.0069 mm standing, 0.3185 mm creeping). The interior failed against stationary origin repeats at all far sites.
- Second round [M, `70674f52`]. With three moved near spots and the largest pair as the reference, the 90° and 135° rolls passed. Only the 0° red mean failed, including after 512 warm-up frames.

**Final M1 control.** Run `game/scripts/rpc/anchor-precision.ps1 -Control` with the same lit interior, ship-local camera and 256 warm-up frames. At each roll (0°, 90°, 135°), render eight uneven offsets of 5–1,000 m at both the origin and its matched far site (pole, equator, 45° south). All 48 RGB16 stills share one session. For each channel, average the mean absolute difference and 99.9th percentile over all 28 near–near, 28 far–far and 64 far–near pairs. Pass when far–near is at most 1.2 times the larger within-distance average in all 18 comparisons. Run `game/scripts/rpc/anchor-stills.py control` on the capture folder to score the pairs and compare the average near and far pictures in eighth-code units before rounding the pictures to 16 bits.

**M1 passed [M, `a7e5e314`, Win64 editor, 1920 × 1080, HDR off].** The greatest far–near to within-distance ratio was 0.974 against 1.2. Each cell gives mean RGB / 99.9th percentile RGB in 16-bit code units.

| Roll | Near–near | Far–far | Far–near | Difference of average pictures |
|---|---:|---:|---:|---:|
| 0° | 552.90, 356.92, 367.94 / 4185.86, 2352.18, 2288.25 | 486.94, 335.06, 360.08 / 3683.14, 2187.39, 2255.54 | 501.20, 332.54, 349.33 / 3810.33, 2215.19, 2227.92 | 170.54, 102.43, 104.35 / 1032.00, 650.50, 706.63 |
| 90° | 410.86, 283.20, 304.73 / 3028.68, 1834.04, 1958.86 | 419.48, 292.60, 317.37 / 3152.04, 1897.61, 2059.82 | 389.98, 271.09, 294.35 / 2938.66, 1795.94, 1936.59 | 80.86, 54.15, 66.69 / 577.00, 493.25, 595.25 |
| 135° | 499.93, 321.74, 336.67 / 4522.43, 2596.93, 2543.79 | 451.03, 296.98, 315.95 / 4138.29, 2450.50, 2495.00 | 449.99, 296.94, 316.39 / 4176.52, 2461.98, 2474.55 | 92.58, 74.39, 91.00 / 670.13, 642.75, 788.25 |

**M2, a full re-pose (§5) [M, `70674f52`].** The editor's `valley-load.ps1 -Leg repose -Variant plants-1m` turned and moved the root 2° every 5 s with sun shadows and Lumen on. The older meadow's 145,616 source instances expanded to 19,023 components and 6,749,335 scene primitives, including 6,739,351 plant and rock instances and 1,004,172 blocking plants. The largest wall frame in a turn window was 957.730 ms against 279.221 ms between turns, an increase of 678.509 ms against 4 ms. That frame reported 105.209 ms game, 728.201 ms render and 9.123 ms GPU. The turn-window maxima were 206.567, 728.201 and 54.457 ms respectively. The body-fixed anchor stands on cost alone. The flash check was skipped.


**M3, the cost of a tile.** In the staged Development game of the viewer, which the nightly gate `runtime-mesh` already makes, by `sc.RuntimeMesh.Test`. Pull request B gave the command `collision=0`; a planet tile (8,704 triangles, skirt, three UV pairs, colours, the ground master, an optional second section); a moving camera; and logs of render-thread ms per install, bytes and pages per tile, the worst tick. `tiles count=500 workers=N` was run for N = 1, 2, 4, 8, 16, alone and beside the moving camera. `rings` builds the ground round a camera, 495 tiles on eleven levels without a gap or an overlap: 60 in the middle, 45 on each wider ring, 30 on the widest (the 15 behind the camera left out). It then measures sixteen views: 2 and 200 m up, standing and moving, tiles hidden and shown, sun at rest and in jumps of 0.1° once a second; `out=<folder>` keeps the pictures and the CSV profile. Pull request C adds the plain form and the BLAS ms. "340 tiles in 2,048 pages" was the bare tile: of the planet tile it is about 204 [C].

| Number | Limit | Measured | If it fails |
|---|---|---|---|
| One tile to its plain form: `planet_tile` with the record, the description, the plain build (the parts reported apart; the first from D's cost rows) | the sum at most 30 ms on one thread [A]: 5 to 10 ms for the tile [C], at most 10 ms for the build [A] | **holds:** 18 to 21 ms: the tile 10.2 ms (p99 12.6) [M, a6233b7a, release], the description 7.1 to 9.5, the plain build 0.5 to 0.7, 1.0 as the first of a session [M, d282cfe0] | above 30 ms a second task; above 60 ms the plain form cannot carry the stream: report, D9 is open |
| Plain tiles a second beside a running game | 30 on the RTX 4090 (§10's speed rule, N = 30) | **holds:** with 1 / 2 / 4 workers 129 / 249 / 381, beside the moving camera 129 / 225 / 445 [M, d282cfe0], without `planet_tile`, which the stand-in does not run; with it about 50 a worker [C]. Game thread mean 0.07 to 0.14 ms a tile, worst tick 1.01; render thread 0.10 to 0.12 | the speed rule takes the measured N; under 10, report |
| Nanite tiles a second, 1 / 2 / 4 / 8 / 16 workers | none | alone 5.3 / 10.3 / 18.6 / 32.1 / 48.3, beside the moving camera 5.2 / 9.8 / 18.1 / 31.2 / 46.9 [M, 652a4d5a] | nothing: D9 stands with any rate. The rate sets the Nanite queue (5.4) |
| One Nanite tile | none | build 180 ms on one worker (the first of a session 215), 311 ms on 16; about 8 ms more for the description and its conversion; 10 pages, 0.60 MB. With the sea: 293 ms as the first, 16 pages, 1.11 MB [M, 652a4d5a] | — |
| Game thread, per installed tile | 0.5 ms; 2 ms a frame | mean 0.12 to 0.16 ms, worst tile 0.70, worst tick 0.85; render thread 0.18 to 0.30 ms an install [M, 652a4d5a] | fewer installs a frame; the speed rule follows |
| `rings`, 495 tiles with their sun shadows, sun in steps, 1080p | 5 ms as Nanite (§13 row 2), and as plain, because fast low flight is drawn mostly plain (5.4) | **Nanite holds:** median 0.8 to 1.0 ms, worst frame 2.4 ms, after a jump of the sun (below) [M, 0ea2808f]. **Plain holds:** median 0.9 to 1.2 ms, worst frame 2.1 ms, also after a jump [M, d282cfe0] | over 5 ms as Nanite: report at once, this is §14's "neither tile path". Over 5 ms as plain only: report with the share of plain tiles per leg |
| BLAS build of a tile, 8,704 triangles | no limit known [A] | 0.09 to 0.24 ms on the GPU, an estimate: all geometry builds of the run above those before it, divided by the tiles; the more frames a tile has to itself, the dearer [M, d282cfe0] | a smaller fallback share for ray tracing, or far tiles out of the ray tracing scene |

**`rings` by view** [M, 0ea2808f]: GPU ms of the terrain, that is the frame less the median of the same view without tiles; median / 99th percentile of two runs, the machine reserved.

| View | Sun at rest | Sun in jumps, all frames | The 5 frames from a jump | Worst frame |
|---|---|---|---|---|
| 2 m, standing | 0.98 / 1.18 | 0.96 / 1.19 | 1.20 / 2.42 | 2.44 |
| 2 m, 10 m/s | 1.00 / 1.18 | 1.01 / 1.22 | 1.15 / 2.29 | 2.37 |
| 200 m, standing | 0.82 / 0.93 | 0.82 / 1.00 | 1.01 / 1.89 | 1.90 |
| 200 m, 100 m/s | 0.82 / 1.00 | 0.83 / 1.05 | 1.00 / 1.92 | 1.97 |

- The whole frame is 3.3 to 3.4 ms with tiles and 2.4 without (1080p, DLAA, no frame limit). All 495 tiles were drawn, 4,944 pages, no overflow warning.
- By pass, at rest: Nanite raster 0.12 to 0.14, base pass 0.14, shadow depths 0.02 to 0.09, shadow projection 0.05 to 0.06, together at most 0.41. The rest is in no pass of the terrain's own; it is taken to be the lighting of the ground's pixels [A]. Only the first two frames after a jump draw the shadows again, for 0.7 to 1.3 ms more.
- What the stand-in leaves out: a flat ground of sine relief, a one-sided material whose tile offsets are not read yet, no sea, no plants, one height of the sun (25°).
- **Plain tiles** [M, d282cfe0], two runs, by view as above: 1.13 / 1.18, 1.17 / 1.24, 0.91 / 0.98, 0.93 / 1.04 at rest; the five frames from a jump 1.24 / 2.03, 1.26 / 2.02, 1.01 / 1.47, 1.04 / 1.56. The form is chosen by build time, not by drawing cost.
- **Slow frames with Nanite tiles: the test, not the tiles.** Without a frame cap `rings` had 104 frames over 33 ms in 80 s with them shown; with `t.MaxFPS 60` none, the worst frame 16.7 ms [M, 57bcccde]. Off screen nothing waits for a picture to be shown, and without occlusion queries nothing else holds the processor back either, so the graphics queue grows until it is 0.1 s behind (`D3D12.DeleteQueueMaxEOPTimeDelta`); then the engine waits for all of it at once [P `D3D12RHI.cpp`, `RHIProcessDeleteQueue`]; each group of slow frames waits about 104 ms [M]. The cap is tested, another value of the limit is not. **For section 7:** a leg counts its slow frames with the 60 fps cap; GPU times may be taken without it.

## 5. The parts

### 5.1 `uc-planet`

- **`tile(node)`.** For a node of level T: (64 + 3)² posts at detail T + 6, the border through `step`, so that it crosses face edges; the corner border posts are not asked for (`Describe` reads the four straight neighbours only [P]). The crate returns row-major arrays: positions in mm as `f32` in a radial frame centred at the middle post, radial heights with the same bits as `post`, and the surface fields. The centre and axes are binary64. The least and greatest height cover the 65 × 65 mesh posts. Leaves are T = k − 6: 48 m wide, 16 levels on the big body [C].
- **Fields at one fixed detail.** The generator has its fields only from some detail on: below detail 12 a height is the bare map without rivers, the wall share exists from detail 15, ledges from 16 [P `gen/v1/mod.rs`]. Read at the tile's own detail, rock, banks and scree would change at every swap. So each post is evaluated more than once, always at the **shifted** place: the height at the tile's own detail, for the mesh; **all fields at detail 16** [A] (height over the river the place drains to, distance to a bed, wall share, the landscape of the chosen piece, relief strength; they exist inside `height()` today and are thrown away [P]); the height at detail 13, and at detail 9, which is the bare map and cheap.
- **Slope** uses two detail-16 neighbours on the owning face. Each lies 24 m along a face line, rounded to the nearest finest post. The gradient accounts for the two actual chord lengths and their angle. Every tile level uses the same stencil, reusing its detail-16 samples where available and querying the missing ones. **Cost:** 5 to 10 ms a tile [C], with up to two extra slope queries per post. This is in section 4's sum. A coarse tile above 15 ms is reported to the owner. The fallback is slope over the tile's own spacing and a looser comparison for those levels.
- **Skirt depth, measured on the edge.** `left_out_mm` bounds the error of one post against the full ground [P `ground_tests.rs`]. `tile` reads each edge as the neighbour one level coarser draws it (33 posts, joined by straight lines) and as a neighbour one level finer does (129 posts), where those levels exist. At each post it intersects the other edge segment with the post's radial ray. Depth is the greatest radial difference plus the sag allowance of a coarse segment and 2 cm, rounded up to whole mm. That is up to 648 more height queries [C].
- **The surface rule** (module `paint`, picture layer, outside the pins): fixed tile fields and climate in, an 8-byte record out. `paint_tile` and `map` use the same whole-number rule and 24 m normal. The example uses its own palette, light and haze. Section 5.5.
- **Orbit maps.** `map(face, level)` averages four quarter-texel samples from the same paint rule. Each texel keeps the record, a unit normal in body axes, radial height and rock tint. The orbit view reads 1,024² texels on each face. The 2,048² option needs four times the samples. Bake progress and stored maps are in pull request G.
- **Bake with progress and cancel.** `Planet::new` is one blocking call of 30 s on 8 threads with a peak of 1.28 GB [M]. An observer with a cancel flag goes through the maps' step loop, the choice of pieces and the parallel helper. Progress is weighted: the five grids are about 3, 7, 14, 25 and 51 % of the work [C]. The flag changes no bit: the pins show it.
- **Maps on disk.** Texels, tilt and choice of pieces (about 233 MB for the big body [C]) and the orbit maps (about 75 MB at 1,024² [C]), under a key of generator version, seed, body, radius and library digest, with **one digest over everything stored**: `map_digest` does not cover the choice of pieces [P]. The caller names the folder. §10's client disk line changes in that pull request.
- **Cost rows** in `tests/cost.rs`: a tile at details k, k − 3, k − 6, 12 and 9, geometry alone and with the surface fields; `bound` per tile level. Later rows cover the orbit maps, loading maps and the bake of a moon.
- **A test door:** `Planet::test_body()` makes the 10 km corpus body with `Pieces::sample()`, so a test of the whole chain takes under a second and needs no 100 MB library.

**D's Rust cost [M].** One thread, release, 24 tiles per detail on the 1,000 km body (`a6233b7a`). The detail-12 median exceeds the 10 ms estimate in section 4. Every measured tile stayed below 15 ms.

| Detail | Geometry median / p99, ms | With fields median / p99, ms |
|---|---:|---:|
| 21 | 1.513 / 2.705 | 4.242 / 8.338 |
| 18 | 1.512 / 2.995 | 5.381 / 9.392 |
| 15 | 1.504 / 2.674 | 5.645 / 10.409 |
| 12 | 2.037 / 2.320 | 10.247 / 11.905 |
| 9 | 1.258 / 1.323 | 8.109 / 12.648 |

The uncached mean `bound` cost was 25.561 ms at level 0, 13.109 ms at level 1 and 0.842 µs at level 15. The description, plain build and frame budgets are measured in Unreal in the later rows.

### 5.2 `ucsim`: the planet handle

New `crates/ucsim/src/planet.rs`; `ucsim` gains the dependency on `uc-planet`. The rules digest does not move: its inputs are `uc-pack`, `uc-protocol`, `uc-core` and `uc-rules` [P `uc-rules/build.rs`]. Every pull request here states "rules digest unchanged". Slots go at the end of `UcApi`, numbers taken at the merge, the size assertion and `cbindgen.toml` changed together. `UC_ABI_VERSION` stays.

| Call | Does |
|---|---|
| `planet_open(config)` → handle | config: seed, bodies (id, radius, sea, relief), piece folder, cache folder, threads, the corpus flag, the star's latitude for the paint rule. Returns at once; bakes on its own threads, one body after another, then the orbit maps. From pull request G it loads stored maps instead |
| `planet_status` | phase (maps, orbit maps, ready), body, done, total, result code, digests, generator version. Polled; no callback ever runs from Rust into Unreal |
| `planet_cancel`, `planet_close` | close cancels, joins, and frees after the calls in flight. Until pull request G a cancel takes effect between two bodies or two faces of the orbit maps, and a close may wait for a bake. A handle is a number that is never used twice, so a closed one is refused for the life of the process |
| `planet_body` | k, radius, sea level, level count |
| `planet_tile` | section 5.1, into the caller's buffers; any thread; as soon as the body's maps are in |
| `planet_bound`, `planet_height` | least and greatest height of a node; the height under a direction, for the camera's floor and the 1 cm gate |
| `planet_map` | an orbit map of a face and level |

A bad body, node or detail answers `UC_INVALID`: `uc-planet` panics on them [P], and `UC_PANIC` is no answer to a wrong tile. A cancelled bake answers the free return code 12. The game tests the bit and the table's size, as `HasSky` does, and an older library degrades to "no planet" with one log line. Workers call through `UCSim::Call`: a thread in another floating-point mode gets `UC_BAD_FP_MODE`. `game/scripts/build_ucsim.ps1` names `crates/uc-planet` among its sources. Left open on the handle for docs/07: nodes of a rectangle, storms, sample.

### 5.3 The tile mesh (`SCBridge`, `SCMeshBuilder`, `SCTerrainTile`)

- **Plain on a worker.** `FSCMeshes::BuildPlain` (`SCBridge`, every target) fills level 0, bounds, UV densities and the ray tracing representation from an `FSCDerivedMesh` on any thread without touching UObjects or Nanite's builder, and `FSCMeshes::InstallPlain` installs it on the game thread (populating `SectionInfoMap` before `InitResources` in editor builds so hand-filled render data installs cleanly without DDC or rebuilds); `BuildRuntime` shares the same path [P].
- **Early release.** Nanite pages come back only when the garbage collector destroys the mesh, every 61 s by the engine's default [P]. At 20 Nanite tiles a second up to about 12,200 pages would belong to dead tiles [C: 10 pages a tile], more than the 8,192 of section 5.4. New: a call that gives back the pages and render resources of a retired mesh at once.
- **Skirt depth as a parameter**; the default stays, the valley uses it. A planet tile passes the depth that `tile` measured. Skirts also hide that neighbours have turned frames, so their Nanite position grids do not coincide; the "Z on a multiple of 1,280 mm" rule holds for flat tiles only.
- **Texture coordinates from the tile's own centre.** UV0 is metres from the ground's origin as `f32` today: 6 cm steps at 1,000 km [C]. And Nanite keeps every UV with a 14-bit mantissa, with no switch (`NaniteDefinitions.h`, `NANITE_UV_FLOAT_NUM_MANTISSA_BITS` [P]): any coordinate in kilometres steps by centimetres there, while the plain form keeps `f32`, so the texture would jump at the swap. New rule: UV0 is metres from the tile's centre along the face's lattice, so Nanite's step is at most edge / 32,768: 1.5 mm at a leaf, and below a pixel on every tile from where it is drawn [C]. The tile's own offset, taken in whole lattice cells modulo one period P = 9,984 m, goes with the component as custom primitive data and is added in the material [A: custom primitive data on a static Nanite component]. Steep rock projects from three sides with radial height as the third axis, its offset in the same data.
- **The period.** P is a whole multiple of the master's 13 m cells and of its spans of 16, 96 and 384 m [C]; the macro noise of 235 m and the two sine terms are not periodic in it [P `GROUND_TURN`, `GROUND_MACRO`]. The master gets parameters whose defaults leave the valley's pictures bit for bit: a wrap length (0 = none; the planet: P), the macro length (the planet: 208 m), whole periods for the sines. `CoreHalfM` is 0 in the planet's instance: the master's square of forest floor round UV 0 would repeat every P. P is one named constant, read by the tile code and the material script. At the 12 face edges the pattern jumps: accepted for now, a triage line if it shows.
- **A third pair** (UV2: moisture, warmth), read by the material. **`SetUp` for planet tiles:** Static mobility with the mesh set before registering, the static shadow cache behaviour, no collision, no Lumen height field (with the World Cache nothing reads cards [P]).

### 5.4 Selection and the factory (plugin, `Planet/`)

- **Selection** is a pure function of (camera place in binary64, speed, body, built set) → wanted tiles. A node splits when the camera is nearer than K = 1.5 of its edges (with 3% pure hysteresis on nodes that already have a built descendant, so 1 m back-and-forth motion swaps no tiles), down to the leaves or to the speed rule's edge `e = 4(2K+1)·v/N` (§10), N being the plain rate measured over the last 2 s. A root whose highest point is under the horizon of the body's lowest ground is dropped; every split node keeps all four children (so Swap sees no partial split), and under-horizon children do not split by distance. Edge-sharing neighbours in the wanted set differ by at most one level; a node is split to keep that (tiles that touch only at a single point are not balanced, and need not be, because skirts work along edges). Measured on the 1,000 km body at 2 m / 300 m / 10 km / 100 km / 1,000 km [M, J1]: smooth off-grid 388 / 385 / 229 / 119 / 19 (on dyadic grid lines — face middle, pole, edge — up to 560 / 476 / 268 / 128 / 32); with ±4 km relief and 1–1.5 km unbuilt bounds, off-grid 544 / 544 / 244 / 135 / 20 (dyadic lines up to 632 / 632 / 293 / 128 / 32; the brief's 600 and 250 ceilings are exceeded by 10–43 tiles only on exact dyadic grid lines, where keeping all four children of split nodes propagates 2:1 balance into coarse under-horizon leaves and 16 tiles split per level). Every horizon test and every descendant fallback uses the safe bound from `planet_bound`, asked once and kept in the caller's cache, never per frame, with a per-call question budget that falls back safely to the parent's safe bound (then the body's): `planet_bound` is 1 to 1.5 km wide [M] and walks many texels; a built tile's own 65 × 65 post height range is used only for the split distance, because it misses peaks between posts. **Requests** are ordered coarse first, then along the camera's path, and include beside missing wanted leaves each missing inner node of the wanted tree needed for swaps (any unbuilt inner node except one whose whole area is covered by built tiles below it and that has no built ancestor), adding 33.2–33.3 % extra requests over leaves on a cold start at 2 m and 15.2 % extra built tiles across the stand-in factory flight [M, J1]. One that is no longer wanted is cancelled. One selection in a 1,000-step flight takes 0.133 ms median, 0.425 ms worst [M, J1].
- **Threads.** One task asks `planet_tile` and builds the plain form (a second if section 4 says so); more only for the first fill. Nanite builds go through `SCRuntimeMesh::Launch`, **one build per step**, on the worker count that M3 finds best. A build takes 180 ms on one worker and 311 ms on each of 16: 500 tiles took 94 s on one and 10 s on 16 [M, 652a4d5a].
- **Install** on the game thread from a queue, 2 ms a frame. When the page budget refuses, the parent stays and the request waits a second; it is not tried each frame.
- **Swap.** A component that has a scene proxy is drawn, and a hidden one gets no proxy [P `PrimitiveComponent.cpp`, `ShouldComponentAddToScene`]: children cannot be prepared unseen. So the four children are registered in one frame, and only after the ground material's pipelines for both forms are warm (the engine delays a proxy until its pipelines are compiled, per component [P `PSOPrecache.cpp`]). The parent goes in the frame in which all four have proxies; at most 3 frames of both drawn are allowed [A], and the test counts them. Four children go in only if no drawn neighbour of their parent is coarser than the parent: drawn neighbours then never differ by more than the one level the skirts are measured for. A Nanite form replaces a plain one the same way, as a second component.
- **Nanite follows by rate, not by build time.** What limits it is tiles a second: at 1,200 m/s the speed rule asks for 768 m tiles, 25 new ones a second, and at 300 m/s 25 of 192 m that live under 4 s [C], against 5.3 Nanite builds a second on one worker of the idle machine, 32.1 on 8 and 48.3 on 16 [M, 652a4d5a]: only 8 workers or more would keep up. So the Nanite queue takes a tile only when its expected life (way to its split or drop, by the speed) is longer than the queue's wait at the measured rate plus 2 s [A]; an entry that is no longer wanted is dropped. With fewer workers fast low flight is therefore drawn mostly plain, and its 5 ms are judged on the plain form.
- **No disk cache of tiles in this step.** It serves no leg and no limit here; it is a card of its own after pull request N, built if the first fill is too slow, through `SerializeRenderData` (§10's key).
- **Settings for a body.** `r.Nanite.Streaming.NumInitialRootPages` is read-only after the start [P `NaniteStreamingManager.cpp`]: it (8,192; the engine starts at 2,048 and grows by a copy), `r.Nanite.MaxNodes` and `r.Shadow.Virtual.MaxPhysicalPages` are given at the launch by `-ini`, as `valley-load.ps1` does, and the run reads them back and refuses in one line when they are missing. Only `r.Shadow.Virtual.Clipmap.LastLevel` 25 is set by the run and put back. Engine warnings about an overflow are captured, and a leg with one has failed.

### 5.5 Ground material and the colour rule

The record: shares of four layers (soil, scree, rock, sand), living cover, litter, moisture, warmth. The rule is in whole numbers and gives shares, each taking from what the ones before leave. Every threshold is [A], written with its unit, and **set by eye on the crate's own pictures in pull request E**, before any Unreal material exists.

Run the `view` example with `--paint` for the hills, orbit and four comparison places. The layer thresholds live in `uc-planet/src/paint.rs`. The painter and the material read `viewer/scripts/planet_palette.json`. Smooth 32 m and 128 m patches vary moisture in the body frame. The daily sun term compares the post's normal with level ground at the same place.

**E's Rust cost [M].** In a reserved release run on the 1,000 km body (`7b78d91c`), 24 finest tiles took 4.362 ms median to make and a further 1.148 ms median to paint on one thread. The respective p99s were 8.921 and 1.202 ms. One 1,024² orbit face took 1.132 s on eight threads after the body bake.

1. **Sea bed and shore:** sand below the sea and to 6 m above it; river beds are gravel and wet sand with green banks. Beds are dry grooves in the rules, so no water is painted in them.
2. **Hollow and crest** = what finer detail adds at this place: the height at detail 16 less that at 13 (ribs and gullies, some hundred metres), and at 13 less that at 9 (ridges and valleys, kilometres). Both are the same for every tile level.
3. **Rock** is not slope alone. Its share is a ramp on the slope whose start moves with hollow and crest and with the wall share: a crest or rib turns to rock from about 30°, a hollow only from about 45°. So hillsides at rest stay covered, and a gully in a steep face stays green. The landscape of the piece shifts the rock's tone. **Scree** lies only at the foot of walls (a wall share above a threshold, a slope under the rock's start), not on every flank.
4. **Moisture** = rain, plus nearness to a river and low height over it, plus hollow, less sun side, less slope. Read rain at the post's place with `Planet::rain` (docs/07 decision 9).
5. **Sun side** = the mean daily sun on the post's normal, in closed form from the normal, the latitude and the star's latitude (there are no seasons, docs/07 section 5).
6. **Cover** takes what rock, scree and sand leave; it grows with moisture and in hollows and falls on crests, on sun sides and with height; **litter** (dry ground) takes its place. **Warmth** = latitude and height; snow below a threshold set by eye, moved by slope and sun side. Not "the mean is below zero": that whitens everything poleward of about 47° [C].

**The material.** `M_SC_Ground` has a two-sided instance for the shadow from below (§10), a colour ramp read by moisture and warmth, and two six-face BC7 arrays from the orbit maps for colour and normal. Mips average colour and normal components in linear space. The material normalizes the sampled normal. The full mip chain stays resident for the projected lookup. Each array takes about 8 MiB at 1,024² a face [M] and 32 MiB at 2,048² [C]. Near the eye the vertex record decides. It fades into the body textures where a tile's posts become wider apart than a texel: from 150 to 300 km at 1,024², from 75 to 150 km at 2,048² [C]. Nearer than that the posts are finer than the texture, and a fade would blur the far ridges. The face lookup from `normalize(position)` projects the material's direction derivatives into the selected face. The lookup is one material function that docs/07's node textures will use too.

**The layers and the ramp.** The four layer slots are filled as the valley's are: its kit fills soil, scree and bedrock [P `uc-valley` `surface_mix`]; sand is a fourth ground picture, chosen through the same `scviewer kit` [A]. A prep step of the game's editor module writes the planet's ground instance and its body textures' material under `game/Content/SC/Planet/` (ignored by git, as all prepared content); the stage script cooks that folder; the run starts with `-SCNoArchive`. The colour ramp is our own table, a file in the repository beside the material script. Pull request I decides the names and writes them into `docs/development/prep.md`. **Not on the mesh:** displacement in the material is at most 1 cm within 50 m, because ships land and shots hit on the canonical ground; the gate measures the built mesh and would not see it.

### 5.6 Sea

One level per body. A tile whose lowest post is under the sea gets a second section: the tile's own grid on the sea's sphere, no posts needed. A tile wholly under the sea by more than a metre draws the sea alone. The material is **opaque and deferred**, coloured by depth (sea level less the post, in the vertex colour): Single Layer Water takes the sun's factor once per view and so has no terminator from orbit [P `BasePassCommon.ush`]. Moving normals; no wind and no rain rings until docs/07. Budget 0.4 and 0.6 ms (§10).

### 5.7 Sky and sun (docs/07 sections 5, 8, 10)

`SCSky` learns a body. It waits for WP-Y3. Until then pull request J sets a directional light and a `SkyAtmosphere` itself, at noon or at a low sun, as `AddSun` in `SCRuntimeMeshTest.cpp` does: the first stills need a low sun to be read at all.

- The body's centre and radius in place of "up and altitude at the origin"; the bottom sphere 200 m under the sea, or at the lowest dry ground where that is deeper. Height, scale heights and colours of the air from the stand-in list of bodies, set by eye. An airless body keeps its sun and an air component of zero density, so that the ground still shadows.
- The sky light is carried to the camera before the first frame and in every frame: at the centre the engine would normalize a zero vector [P `SkyAtmosphereCommonData.cpp`]. Lower hemisphere not black.
- The sun: per-pixel air transmittance on, never dimmed, turned in steps of 0.1° (`SCSky::Step`). Its direction is `uc_sun`'s body-frame vector as it is; `UCSky` gets a call that returns it before the valley's compass.
- `TransmittanceMinLightElevationAngle` 90 from the first day: with the star over the equator the pole sees the sun at 0° all day, and fog, glass and water would have a sunset colour everywhere [C]. Aerial perspective depth by altitude.
- **Not here:** clouds, shell, moon light, stars, two discs, eclipse, rain, and the mist that pools in valleys (docs/07 steps 4, 6, 7). Each ridge paler and bluer comes from the air alone. Night in Lumen and in fog waits for engine tasks E1 and E3, which have no brief yet; each is a task of its own (WP-E1).

### 5.8 Anchor, up, place

- The body's centre is the world origin for the whole stay. Offset 0, no rebase. WP-F9 section 16.3 rebases at 10 km: docs/06 counts, and a rebase during M1 would falsify it.
- Poses and tile origins are binary64; vertices are `f32` from the tile's centre. `UCPlanet::Up(p) = normalize(p)`; `UCPresent` is a name in two documents and no code. **The hundred-odd `UpVector` uses are not converted here:** nearly all wait for a walker, cargo or a ship (steps 3 and later).
- The viewer's hangar, floor, lights and primary ship stand at the origin, which is now the planet's centre. The run hides them and puts them back; it starts with `-SCShowcase -SCEnvironment=none -SCNoArchive`. The world bounds check is off while a body is loaded (the kill plane is at Z = −10.5 km [P]).

### 5.9 Routes and camera

An `ISCRpcExtension` beside the valley's, behind `uc.Planet.Enable`: `/planet/load` (seed, bodies), `/planet/status`, `/planet/pose` (latitude, longitude, altitude over ground, heading, pitch, roll), `/planet/sun` (tick or hour; rest, steps, every frame), `/planet/run` (legs), `/planet/stop`. `Activity` while tiles are wanted, so `/wait settled` holds; the snapshot has tiles per level and form, queue lengths, build and install ms, altitude, sun height and the camera. The camera is the run's own `ACameraActor`. `PoseAt(leg, t)` is a new pure function (the sky trial's branch is not on the remote): place from the centre in binary64, up = `normalize(p)`, heading carried along the great circle, so the poles are no special case. Altitude is over `planet_height`.

## 6. Pull requests

Each at most about 800 lines, with a test that fails without it. "Eyes" = needs a worker who can see pictures.

| PR | Content | Shows | Test that fails without it | Eyes | After |
|---|---|---|---|---|---|
| A | The pose route for ship and camera, the card scene, the still comparison, the re-pose leg. M1 and M2, in the editor host | the two numbers of §5 | a pose with roll on the equator comes back with its roll; the comparison of a still with itself is 0; the re-pose variant is known to `/valley/run` | yes | — |
| B | The test command: `collision=0`, the planet tile, `rings`, a camera path, the missing logs. M3's Nanite rows | section 4's table, Nanite | a planet tile has three UV pairs, colours and a skirt; `rings` makes eleven sizes | no | — |
| C | `SCBridge`: plain form on a worker in every target, its install; `SCMeshBuilder`: early release; the command's plain mode. M3's plain rows | section 4's table, plain | a plain mesh draws and holds 0 pages; a released mesh returns its pages before a collection | no | B |
| D | `uc-planet`: `tile`, fields at the fixed detail, the measured skirt, cost rows, the test door | a tile and its cost | tile heights equal `post`; an edge tile's border equals the neighbour face's posts; two neighbours of different level over a mountain edge leave no gap above their skirts; fields, slope and wall share of one place are equal through three levels | no | — |
| E | `uc-planet`: `paint`, orbit maps; the views "hills" and "orbit" in the `view` example | the colour rule, as pictures for the owner | one place through three levels gives one record within 16 of 255 [A]; a gully in a 40° face keeps cover | yes | D |
| F | `ucsim`: the handle and its calls, bit 25, allocations | a tile through the C ABI | the corpus body's tile through the ABI equals the crate's; a bad node is `UC_INVALID` | no | E |
| G | `uc-planet`: progress, cancel, maps and orbit maps on disk | a second start in under a second | a cancelled bake returns within a step; damaged stored maps are refused; pins unchanged | no | E; nothing waits for it |
| H | `SCTerrainTile`: skirt depth, UV0 from the centre with the offset, UV2, planet set-up | — | a leaf tile 1,000 km out has UV0 within 25 m, so that Nanite's 14-bit step is at most 1.5 mm (computed in the test, the mantissa named with its engine source); two tiles across a multiple of P give one material coordinate at the shared edge; the skirt has the asked depth | no | — |
| I | The ground master's wrap parameters, the two-sided ground, ramp, body textures; the prep of the planet's ground | the surface in Unreal | the valley's instance is unchanged by the new parameters; the pattern is equal on both sides of a multiple of P; `bTwoSided` gives the two-sided instance | yes | E, H |
| J1 | Selection and lattice (`SCBridge`, `Planet/`), `UCPlanet::Up` and `PoseAt` (`UnrealCitizen`, `Planet/`) | — | selection at five altitudes over middle, edge, corner, pole and off-grid (smooth and with relief), no hole or overlap, four children per split, 2:1 edge balance across all six faces and twelve edges (single-point neighbours are not balanced), speed rule, request order and swap-ready inner requests with stand-in factory, peak behind horizon before and after build, bound cache and question budget, 1 m hysteresis, 1,000-step flight median under 0.5 ms; lattice matches `ucsim` on all six faces and edges; `PoseAt` smooth over poles and date line | no | F |
| J2 | The source over `ucsim`, pose camera for the way down, `/planet/load`, `status`, `pose`, `sun`, `unload`; a low sun and air; prepared planet ground (`MI_SC_PlanetGroundBody` / `MI_SC_PlanetGround` matched by `UUCPlanetOrbitKey` against `UcPlanetBodyInfo.orbit_key`, plain fallback when absent); plain tiles in the editor host with failure back-off/give-up and obsolete-tile discard before install; shared `StepSwap` with coarsen 2:1 neighbour guard. The 1 cm gate, plain form | plain and coloured stills (`out/shots/planet_*_ground.png`); measured on the 1,000 km body in the editor host [M, J2]: 1,000 km 0.315 s / 25 tiles / 4.71 ms, 100 km 1.445 s / 138 tiles / 5.53 ms, 10 km 1.346 s / 248 tiles / 4.98 ms, 300 m 2.853 s / 473 tiles / 5.35 ms, 2 m 4.013 s / 557 tiles / 9.51 ms, airless 10 km 1.425 s / 251 tiles / 3.90 ms | 10,800 strictly-interior triangle points across 36 host-installed finest-level components on all 6 faces (with `ComponentTransform`) within 0.001 mm of canonical `(0,0)-(1,1)` diagonal ground (`Gate1Cm`, opposite diagonal 46.247 mm); ground material & orbit-key identity guard (`GroundMaterial`, `PrepareGroundKey`); `/planet/pose` wait identity on supersede/unload/reload (`PoseWaitIdentity`); failed-tile back-off & give-up (`FailedTileBackoff`); obsolete tile discard before install (`ObsoleteTileDiscard`); two load/unload cycles leak 0 tiles and 0 handles (`HostLifecycle`); coarsen 2:1 neighbour guard (`CoarsenNeighborGuard`) | yes | C, F, H, I, J1 |
| K | Stage-only mode of `package_showcase.ps1` for the Development game: a map without a prepared scenario, the piece library, a check that `ucsim.dll` is staged, the planet's content folder | the staged game starts and answers `/health` | the script refuses in one line when `ucsim.dll` is not in the stage | no | — |
| L | The factory: threads, queues, install budget, swap, the Nanite queue, speed rule, launch settings. The 1 cm gate, Nanite form | flight without holes in the staged game | with a slow stand-in builder: a parent goes in the frame its four children have proxies, at most 3 frames of both; four children wait while a neighbour is coarser; a refused install is not retried in the next frame; an unwanted Nanite entry is dropped | no | C, J2, K |
| M | Sea; `SCSky` for a body; `/planet/sun` | the two views of section 2 | an airless body keeps its sun; the sky light is at the camera in the first frame | yes | I, J2, WP-Y3 |
| N | The run: legs, `frames.csv`, `result.json`, the pass times, the script; the 100 km body | section 7's tables and films | `PoseAt` gives one pose for one time, twice, and no leg goes under `planet_height`; an unknown leg refuses in one line | yes | L, M |

A, B, D and H start together (two cargo builds, one Unreal build at a time); K fits in at any time, and early is better, because nobody has started that build. D and G are not built side by side: both change `gen/v1/mod.rs` and `planet.rs`. E1 and E3 are briefed and built beside all this, by their own process.

## 7. Budgets, legs, and how they are measured

**Budgets** (§10, §13 row 2; docs/07 section 10). RTX 4090: terrain raster 2.5 ms and its sun shadows 2.5 ms, together at most 5 ms with the sun in steps; sea 0.4 ms; air 0.2 ms; N = 30 tiles a second, K = 1.5. Measured as Nanite, on `rings` (section 4): 0.8 to 1.0 ms with the sun shadows, 2.4 ms in the worst frame after a step [M, 0ea2808f]. Tile memory: 0.60 MB a Nanite tile without its BLAS, 10 pages [M, 652a4d5a], about 360 MB for 600 [C].

**How.** Every leg is flown in the staged Development game, alone on the machine, twice. A leg sets every console variable it may set and reads back the ones given at the launch. Whole frames: wall, game thread, render thread, GPU, median and 99th percentile. **Terrain and shadow ms come from a CSV profile with GPU stats** round the leg (the passes of Nanite's raster, the base pass and the shadow depths), parsed by the script; one leg is checked by the difference with tiles hidden, which on `rings` was more than twice the sum of these passes: they alone understate the terrain. The whole-GPU number of the frame is not the terrain budget. The sun: at rest, in steps, the four or five frames after a step apart, and once with `r.Shadow.Virtual.Cache.ForceInvalidateDirectional 1` as the worst case. Per tile: build ms by form, install ms, request to first drawn frame, late tiles (over 1 s), and the share of plain tiles in each second.

| Leg | Path | Looks for |
|---|---|---|
| 1 Orbit down | from 1,000 km straight down with speed = altitude / 15 s (about 10 to 20 new tiles a second [C]), the last 2 km at 300 m/s | every level change; holes; the fade from body textures to vertices |
| 2, 3 Low | 1,200 and 300 m/s at 200 m over the ground for 60 s along the equator, across a face edge | the speed rule; late tiles; the plain share; game-thread ms per tile |
| 4, 5 Stand | on the equator and at 45° south, a slow turn | +Z habits: sky light, roll, fog, the kill plane |
| 6 Low sun | from 1 and 10 km, sun 5° up | long shadows, clipmap end, the step of the sun |
| 7 Sun table | terminator from orbit; a 5 km plateau after sunset; a ship hovering at night; a ship sunlit in orbit over the night side; the airless moon; dusk with the lit moon as far tiles | §10's table, row by row, as stills |
| 8 Small body | legs 1, 3 and 4 on the 100 km moon | k = 18; curvature near the eye |
| 9 After E1, E3 | Lumen at night; fog at night | bounced sun at night; the pole factor |

**Paper only, for the smallest machine.** Nobody has an RTX 3080 at hand (docs/07 decision 4). Its column stays [A]: 3 and 3 ms, N = 10 and 24 m posts at 1,200 m/s, 1.14 GB of video memory for the planet, body textures of 1,024². One card's numbers are not scaled to the other. The same staged build and script run there unchanged when a machine is found; a run with 4 workers on the development machine is reported as a hint for N, no more.

## 8. Not in this step, and when to stop

- **Not:** forest, plants, rocks and far forest (step 4); clouds, shell, mist, rain, moon light, stars (docs/07); walking, landing, `Ground`, patch frames, blockers (step 3); sites and edits (steps 6, 7); ships in the rules on a body, a ship that flies here (static ships only); flying by hand (question 4, decided); lakes and flowing rivers; a manifest section in `uc-pack` (a stand-in list in the game); the viewer; the disk cache of tiles; the builder in a Shipping game; packaging; any engine change; any change of `gen::v1`'s heights.
- **The climate maps** (docs/07 decision 9) changed river courses and ground. Every key holds the generator version; comparisons label pictures made before the climate correction.
- **Stop and report** when M1 fails or M2 passes; when a number of section 4 is past its "report" line; when the staged game does not start; when a leg overflows an engine limit that the settings of 5.4 do not cure; when a +Z habit turns up that §5 does not list; when the 1 cm gate fails; when a pin of `uc-planet` moves. A finding that is not about this step is a line in the report.
- **Near walls.** If the owner finds the walls at 300 m too smooth with material and light done, the order is: rock normals and strata by slope and landscape; a normal texture per coarse tile from posts two or four times finer (7 to 52 ms a tile [C]); stones as instances (step 4). Real ribs and blocks need the generator, which is the owner's choice and a task of its own.

## 9. What the owner gets, and when

| When | What |
|---|---|
| After A to C | the three measurements, one page; the jitter and re-pose pictures |
| After E | **the colour rule, from the crate alone:** "hills" (300 m over a fluvial or old landscape with moderate slopes, sun 12° to 18° up) and "orbit", beside the reference pictures. The first judgement of the look, weeks before Unreal can show it; the place of "hills" is kept as the pose for M |
| After J2 | first stills in Unreal at a low sun: orbit, 10 km, 300 m over hills, standing; and a film of the way down between them, taken frame by frame along `PoseAt`, so that the host's speed does not show. With I merged they carry the colour, else the shape alone |
| After M | **the two views of section 2**, beside the reference pictures, at picture quality, each also as a film of a slow scripted flight through it: the point where the look is judged. Also terminator, low sun, shore. Haze pooled in the valleys is not in them: it comes with docs/07 step 6 |
| After N | films of legs 1 to 3 and 8; the stills of leg 7; the tables |
| Always | everything in `out/`, not in git, listed in the report |

## 10. Questions for the owner

1. **Whose place is the planet: the game's, the viewer's, or both?** §12 puts it into the game's module; the viewer is the product that ships for certain. *Game only:* nothing more. *Both:* the viewer needs `ucsim.dll` or a planet library of its own (staging, header check), the 100 MB piece library in its package, a bake of 30 s and 1.28 GB at first start, and a place without clouds, which docs/07 decision 8 holds back for "Outdoors" already. *Recommended, and done without an answer:* selection and factory go into the shared plugin behind an interface, which costs the game nothing and lets the factory's test run under the viewer's nightly gate; the source over `ucsim` and all routes stay in the game. The viewer gets no planet in this step. §12's row changes in pull request J.
2. **The second machine.** §13 row 2 says "on both machines". *Recommended:* the step is done with the RTX 3080's column on paper and a staged build that flies the legs by itself. Staging a Development build for a measurement is done by the worker, as the nightly gate does for the viewer; handing a build to somebody else is packaging and waits for the owner's word.
3. **The leg "two bodies with air"** needs the limb shell, which docs/07 builds in its step 7. *Recommended:* fly it there. Without an answer it is not flown here and the report says so.
4. **Flying by hand: decided, no** (the owner, 2026-12-30). The machine is reached from afar and a remote desktop is no way to judge a flight: the owner judges **scripted films**. Nothing is built into the viewer pawn for it.
