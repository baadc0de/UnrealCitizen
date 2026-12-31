# WP-W11 — What belongs on the GPU

Keep the canonical ground and blockers on the CPU. Try GPU placement for decorative plants and rocks first, using Unreal's existing instance path.
Keep the WP-W9 plain-to-Nanite plan until a flight with the tile factory shows where it misses its budget.

## What Star Citizen 5.0 does on Nyx I

**Said —** CIG describes GPU generation and spawning, GPU culling by default, and a CPU implementation of scatter for physics spawning.
It also describes shading distant ground to match its vegetation and rocks. [5.0 LIVE notes](https://robertsspaceindustries.com/en/comm-link/Patch-Notes/21486-Star-Citizen-Alpha-50)

**Read —** Nyx I ships a 16-bit, 4,096 × 2,048 elevation map and matching splat and offset maps. These are body inputs in stereographic coordinates on two half-spheres.
The client subdivides the render surface in patches and queues mesh builds and virtual-texture pages. StarCitizen.exe 5.0.205.51942 sub_142ac5370, sub_1429c6fc0, sub_1407d1000.

**Read —** In the Vulkan shader cache, `PlanetTerrainVT` samples the global height and blends local terrain pieces, their medium detail and modifiers into patch-space height and normal data.
`PlanetTerrainVertTessShaders_V5` samples the height page, welds it at LOD transitions and displaces tessellated quads. The near path also samples bedrock displacement.
The hull shader takes four control points per quad and caps adaptive tessellation at 16. The shipped default VT config caps shading tiles at 512², a separate grid from the geometry.

**Inferred —** The GPU resolves relief from authored maps and eroded pieces, then adds local and material displacement. The height bake passes show sampling and blending.
They provide no evidence of a live hydraulic or thermal erosion solve. The exact render patch mesh resolution varies with the path and was not established.

**Read —** `PlanetTerrainVT` elects ground cells and prepares cached height, surface properties and distant vegetation coverage. `PlanetTerrainPixelShader_V5`
uses the page data and blends near ground textures and triplanar bedrock by weight and height. [Planet materials](../pu/planet-materials.md)

**Read —** `PlanetScattering` evaluates candidate points from geology, soil, climate and asset rules, compacts instances by asset and writes indirect draw arguments.
`Planet_SpawnPointGenerator` places them in nested cells on cube-face patches. The client chooses the patch level per asset's effective draw distance.
Levels 6–14 give nominal edges of 31.25 km to 122 m on this body. StarCitizen.exe 5.0.205.51942 sub_1429edad0, sub_1408ad700.

**Read —** `InstanceCulling` tests per-instance frustum and distance, selects and cross-fades LODs, and finalizes indirect counts.
The client exposes debug readbacks for scatter buffers and a cliff probe that compares rendered and CPU physics heights. StarCitizen.exe 5.0.205.51942 sub_1409aaef0, sub_1409564b0, sub_142acfdb0.

**Read —** Local collision requests build CPU meshes on demand. The CPU builder starts with a square patch grid with 128 intervals, thinned by powers of two to 8, and can trim it to the request.
The client also samples terrain height directly on the CPU. StarCitizen.exe 5.0.205.51942 sub_146b422d0, sub_1429ccc90, sub_1429baee0, sub_142a6ade0.

**Inferred —** Collision uses the CPU terrain and scatter paths. The evidence supports debug comparisons and scatter readbacks, with no evidence that normal physics consumes a readback of rendered vertices or the render height page.

## Where our time goes

Release Rust at `6d146025`, Ryzen 9 9950X3D, idle reservation. One 1,000 km radius corpus body and the canonical piece library. Times are median/p99 where paired.
The eight-thread ground bake took 30.33 s after opening the pieces, before orbit maps. A separately timed random post took 1.00/2.60 µs with warm maps and 0.00/0.10 µs timer-only overhead.
In batches of one million queries a single worker averaged 0.933 µs/post scattered and 0.542 µs/post along a row.

| Detail and nominal tile | Geometry and skirt, ms | With surface fields, ms |
|---|---:|---:|
| 21, 48 m | 2.22 / 4.02 | 7.11 / 15.04 |
| 19, 192 m | 2.78 / 4.02 | 7.72 / 12.21 |
| 17, 767 m | 2.60 / 4.64 | 7.37 / 16.69 |

24 tiles per row. `tile_heights` measures the 67² height grid minus four unused corners, its local positions and the skirt. The full path also evaluates fields and slopes.
[WP-W9 §4](WP-W9-planet-in-unreal.md) measured the 8,704-triangle stand-in in staged Win64 Development. The plain description took 7.1–9.5 ms and the plain build 0.5–0.7 ms
(`d282cfe0`). The Nanite description and conversion took about 8 ms and the builder 180 ms on one worker, or 311 ms per tile with 16 workers (`652a4d5a`).
The moving stand-in sustained 129 plain tiles/s on one worker without Rust, and 5.2 / 31.2 / 46.9 Nanite tiles/s on 1 / 8 / 16 workers.

| Low flight at 200 m | Finest level, 64 intervals per edge | New requests/s |
|---|---|---:|
| 300 m/s | 13, 3 m posts | 31.55 (1,576) |
| 1,200 m/s | 11, 12 m posts | 31.31 (1,564) |

Optimized standalone replay of the current selection and lattice C++ at `6d146025`, with the `Selection.Flight1000` relief, 50 ms steps and an instantly ready factory.
Both legs cross the same equatorial face edge. Counts exclude the initial cut. At 300 m/s the count matches the existing editor test.
The speed formula predicts about 25/s at either rounded edge. These are measured requests, with installed throughput still pending the live factory.
The code has the Rust tile source, selection and separate worker mesh builders. Their integration into the planet actor is still ahead in WP-W9.

## What could move

| Work | Gain | Cost and risk |
|---|---|---|
| (a) Compute visible tile posts | Geometry-only work is 2.2–2.8 ms a tile in the measured rows. GPU results pay off most when consumed on the GPU. | Upload maps and sheets, match signed rounding, shifts and address ownership, and compare seams and edited ground to 10 mm. With CPU Nanite, readback adds latency before a roughly 180 ms build. Even removing the whole geometry-only time saves under 2% of that build time. |
| (b) Displace a fixed near grid | Reuse topology or a stock Nanite base mesh. Could cut description, mesh-build and upload work at the levels that turn over fastest. | Use body-fixed shared height samples with local coordinates. Check skirts, 2:1 swaps, conservative bounds, VSM, Lumen and ray-tracing fallback. Tessellation interpolates between samples and must pass WP-W9's 1 cm gate near contact. Leave the existing mesh path available. |
| (c) Scatter and cull plants and rocks | With nine biomes, decoration can stay in GPU buffers from rule evaluation through culling. Reduce CPU instance construction and uploads. | Give cells stable IDs. Generate blockers once on the CPU and feed those same transforms to the client. A later shared rule must agree on ID, asset and collision transform before duplicating blockers on the GPU. Test edges, edits, LOD fades, overflow and shadows. |
| (d) Ground pictures per tile | A small colour/coverage page can avoid repeated distant blend work and carry far vegetation, as the VT study suggested. | Try 128² after measuring vertex fields. 600 RGBA8 pages with mips use 50 MiB before borders and pooling, or 100 MiB for two RGBA8 surfaces per tile. Budget page churn, gutters, seam-safe mips and invalidation on edits. Keep detail in the material. |
| (e) Ground bake | Potentially faster startup on cache misses. | Drainage and erosion have wide intermediates, dependent passes and shared state. A GPU path would still need a headless CPU equivalent and bit-stable output. Cached maps already reload in 0.26 s in release ([planet design §10](../06-round-planets.md#10-drawing)). |

**Arithmetic for (a).** `PostAddr::place` uses binary64 tangent, normalization and rounding before the fixed-point evaluator.
`gen/v1/mod.rs` uses `i64` coordinates, noise, interpolation, piece and river arithmetic, with `u64` seeds and wrapping hashes.
`planet.rs` scales in `i64` and returns `i32` millimetres. Tile axes, slopes and skirts use binary64 and local mesh positions use binary32.
The bake also uses 128-bit intermediates, including drainage in `gen/v1/maps.rs`. Supply canonical coordinates or a verified projection to any GPU port.

**Engine pin `f3a44774`.** Paths below are relative to the engine checkout.

- GPU Scene uploads primitive and instance data in `Engine/Source/Runtime/Renderer/Private/GPUScene.cpp:864` and `:1000`.
  The draw culler consumes it in `Engine/Shaders/Private/InstanceCulling/BuildInstanceDrawCommands.usf:141` and `:456`.
- PCG's GPU mesh-spawner parity test is in `Engine/Plugins/PCG/Source/PCG/Private/Tests/Compute/PCGStaticMeshSpawnerGPUTest.cpp:217`.
  Its GPU instance writer hooks into scene updates at `Engine/Plugins/PCG/Source/PCG/Private/Compute/DataInterfaces/PCGInstanceDataInterface.cpp:491`
  and writes instances in `Engine/Plugins/PCG/Shaders/Private/PCGSceneWriter.usf:66`.
- Nanite enables runtime material tessellation in `Engine/Source/Runtime/Renderer/Private/Nanite/NaniteCullRaster.cpp:101` and `:6921`.
  The raster shader evaluates the displaced domain at `Engine/Shaders/Private/Nanite/NaniteRasterizer.usf:1097`.
  This still consumes a base Nanite resource. Our CPU build calls the engine builder in `SCRuntimeMesh.cpp:409`.
- UE can render runtime VT pages in `Engine/Source/Runtime/Renderer/Private/VT/RuntimeVirtualTextureRender.cpp:2483`.
  Our tile cache policy and its surface-page producer would still be project work.

## Experiment and order

**Ran (c)** under `reserve.ps1` on the RTX 4090, driver 621.47. Standalone D3D11 compute used 147,456 samples from the baked climate of one face and nine trial rules,
then applied a view wedge and distance cutoff to append 18,345 visible instances on the last view. Test readback matched all placement slots and visible IDs with their records.
For 120 timed samples after 20 warm-ups, placement was 0.0051/0.0072 ms and culling 0.0051/0.0072 ms on the GPU (timestamp median/p99).
The optimized single-thread CPU equivalent took 0.878/1.006 ms and 0.481/0.547 ms. Scratch buffers totalled about 5.1 MiB.
This tests resident inputs and output compaction. Draws, engine submission, shadows, uploads, the real recipes and validation readback are outside the GPU timings.
Sources, logs and trial data are in ignored `out/gpu/`.

1. Finish WP-W9's tile factory and one low-flight baseline. Keep ground, contact and bake on CPU and use the cache. Use the plain form to bridge slow Nanite builds.
2. After WP-W10 supplies climate/species weights and blocker rules, try decorative placement through PCG/GPU Scene. On the RTX 3080 10 GB, compare with cached CPU placements on
   the same 150,000-instance leg. Stop if placement and culling exceed 0.3 ms p99, fail to save frame time, lose deterministic blockers, or break the 3 ms plant-and-shadow budget.
3. If distant colour or blend cost needs it, try one capped page pool and account for it within the 1.14 GB planet budget on the 3080. Measure alongside foliage and shadows.
4. Try near-grid displacement only if the measured factory or shadow budget misses. Require the 1 cm gate and a full-frame saving on the 3080. Defer wholesale post and bake ports.
   Consider a fork change only after a stock-engine trial isolates a bottleneck large enough to justify carrying the change upstream.
