# WP-W12: Living Sea

Brief for waves, lasting crest foam, shorelines, engine wash and ship wakes on our round planet (`docs/06-round-planets.md`,
`docs/07-sky-and-weather.md`, `WP-W9` §5.6), extending the merged deferred sea (`UCPlanetSea.cpp`, `viewer/scripts/planet_sea.py`).

## 1. How Star Citizen does it (LIVE 5.0)

- **(a) Waves.** Liquid oceans share the terrain patch grid, subdivide below it while skipping dry patches, and tessellate near the
  camera (`StarCitizen.exe 5.0.205.51942 sub_1429f79b0`, `PlanetOcean.cfxb`). A compute Phillips FFT displaces close vertices, fades
  out with distance, and hands normals to detail and far tilings (`WaterPreprocess.cfxb`, `PlanetOceanForwardPass.cfib`,
  `WaterOptics.cfib`). **Planet wind does not drive the waves** (spectrum wind is fixed; sampled wind is unused); weather adds rain ripples only.
- **(b) Crest foam.** Open-sea crests use instantaneous folding with **no persistence** (`WaterPreprocess.cfxb`, `PlanetOceanForwardPass.cfib`).
  Lasting foam that spreads and decays exists only inside active local simulation regions, shaded with phase-blended foam and bubble maps.
- **(c) Shore.** There is **no surf or breaker solver** (`StarCitizen.exe 5.0.205.51942 sub_142aadd00`, `PlanetOceanForwardPass.cfib`):
  shallow depth damps global waves, adds shore foam, tints toward shore colour, and adds screen-space contact foam. A deferred pass
  wets porous ground above water and projects caustics below (`DeferredCaustics.cfxb`, `StarCitizen.exe 5.0.205.51942 sub_142a26160`);
  **no coastal-spray particle record exists** in the inspected files.
- **(d) Local simulation.** A pooled GPU atlas of linked 2D damped-wave regions steps height and foam from hull shapes and Gaussian
  hits (`WaterPreprocess.cfxb`, `WaterBuffer.cfib`, `StarCitizen.exe 5.0.205.51942 sub_1409e9e80`). Quality scales active regions from
  none on Low through Very High (`sys_spec_WaterSim.cfg`, `StarCitizen.exe 5.0.205.51942 sub_1407c9500`); caustics drop on Low while wetting stays (`sys_spec_WaterCaustics.cfg`).
- **(e) Thrusters.** Thrusters smooth exhaust direction and cast async rays onto ground or water (`StarCitizen.exe 5.0.205.51942 sub_1428b5c50`,
  `StarCitizen.exe 5.0.205.51942 sub_1428b6490`). Wash scales with throttle, height, hit angle and size class, injecting Gaussian water
  depression/foam or ground-tinted dust, and **cuts off above a speed limit** where the wake takes over (`StarCitizen.exe 5.0.205.51942 sub_1428b9630`).
- **(f) Wake.** Above a minimum speed, altitude window and air density, a ship stamps a noise-swayed V-shaped trail of depression and
  foam hits behind it (`StarCitizen.exe 5.0.205.51942 sub_14285be80`, `StarCitizen.exe 5.0.205.51942 sub_1428b9630`).
- **(g) Effect records.** Surface groups (`MaterialEffects.xml`, `SurfaceTypes.xml`) resolve to `sc_ships_surface_effects.xml` (wash
  radius, foaminess, scales) and `landing_dust.xml` (mist, lateral splash, radial jet, wake spray, ground-tinted sand/soil/snow plumes);
  water entry/exit adds bubbles, mist and droplets (`master/water_tech.xml`).

## 2. The numbers (LIVE 5.0 archive)

| Quantity | Value | Unit | Source |
|---|---|---|---|
| Wave height / chop scale (`nyx1`; `pyro3` ocean) | `0.7 / 0.3`; `0.8 / 0.7` | — | `nyx1_ocean.mtl`, `pyro3_ocean.mtl` |
| Base tile / detail tiling (`nyx1`; `pyro3`) | `64` (`WaveTiling 1`), `2×`; `64`, `1×` | m / — | `*_ocean.mtl`, `PlanetOceanForwardPass.cfib` |
| Coast damping / shore wave scale (`nyx1`; `pyro3`) | `0.2 / 0.0`; `1.0 / 0.3` | — | `nyx1_ocean.mtl`, `pyro3_ocean.mtl` |
| Crest / shore / contact foam scale (`nyx1`, `pyro3`) | `3` / `1` (`1.5` `stanton1`) / `1` | — | `*_ocean.mtl` |
| Thruster cut-off speed (Gladius / Cutlass / C2) | `100` / `120` / `120` | m/s | `ThrusterMFXEntityParams` |
| Thruster throttle weight / distance falloff threshold | `0.85` / `0.75` (all three) | — | `ThrusterMFXEntityParams` |
| Thruster water-wash radius (S1 / S2 / S3) | `2.0` / `3.0` / `4.0` (`foaminess 1`) | m | `sc_ships_surface_effects.xml` |
| Water-wash mist / splash / radial jet size (S1; S2; S3) | `110/23/30`; `110/32/50`; `150/50/80` | m | `landing_dust.xml` |
| Wake speed / depth / foam range (all three ships) | `60–140` / `0–2.0` / `0.1–3.7` | m/s / m / — | `WakeMFXEntityParams` |
| Wake width-to-ship ratio (Gladius & Cutlass / C2) | `0.75` / `0.40` | — | `WakeMFXEntityParams` |

## 3. Our way

1. **Waves.** `SCBridgeShaders` transforms a 300 km fetch JONSWAP spectrum on three `256²` fields of `503 m`, `61 m` and `8 m`.
   The bands partition wave number. Wind sets the spectrum and the tangent frame in each body-space cell. The Donelan–Banner spread
   narrows the peak. The body seed sets phases and cell offsets. Variance-preserving weights join up to four cells across their edges.
   The dispersion frequencies loop after 1,024 seconds on the canonical 60 Hz tick. The mesh tiers fade displacement at their distance
   and depth limits. The previous displacement feeds WPO velocity. `ride_sea` evaluates height from the same modes on the CPU.
2. **Lasting crest foam.** Compute combines swell and middle-band compression into a two-level 512² map at 0.25 m and 2 m
   per texel. The fresh crest uses interpolated signed phase. Two channels hold short- and long-lived foam. The map drifts along
   the wind. Its snapped window scrolls by changing texel ownership, so overlapping foam keeps its texels.
   The inner level steps each tick and the outer level every fourth tick. A new frame seeds at coarser canonical steps and
   estimates where the crest passed between them. The map and its body-space frame are available to later foam writers.
   The surface blends coverage over a third of each level before dissolving it. Beyond the map, resolved swells shape the cover.
   A ranked bubble texture in the drifting frame uses three near scales and a 32 m octave for distant crests. Subpixel bubbles
   contribute fractional cover. Lace has partial opacity, and the slow channel also tints water under a thin film with submerged bubbles.
   Dense foam remains matte. Calm or unseen seas skip the map.
   Resolved slopes tilt the surface normal. For elevated views a Gaussian slope distribution and body-fixed glints replace most
   of the broad sun lobe, with unresolved slopes setting its width. The glints take the attenuated sunlight and average out
   as the pixel footprint grows past a metre. The deep water tint is dark, troughs lose some reflected
   light, and thin crests transmit light. The sky shelter texture masks rain ripples.
3. **Shore.** Signed depth, slope and bottom layers come from the tiles. The opaque water reflects the sky at grazing angles.
   A short bathymetry chart attenuates waves in sheltered channels. Alongshore phase offsets break up the depth-driven fronts.
   Mesh spacing limits their slope and width, and the breaking surface moves radially. The canonical tick drives overlapping
   swash on the same mesh. Billows shade the rolling front, with an opaque core and a ragged edge. Lace follows the distance
   along the face behind it. A shared height field gives the lace relief, scattering and partial cover. At the swash tip,
   a narrow rim thickens with the incoming water and dwindles as it draws back. The last bores leave lace in the backwash
   for up to 17 seconds. `M_SC_Ground` uses the peak run-up of the last minute for wet sand, fades the wind dunes with
   the same wetness and shades the remaining rims with the same bubble height as the water.
   Steep shores have reflected waves and backwash. Coastal foam decays in the drifting whitecap map.
4. **Engine wash & wake.** Run one camera/ship-centred `256²` or `512²` ping-pong height+foam RT (`64–128 m`, texel-snapped), read as
   gradient in PS and height in VS, trailing rearward along velocity behind fast ships (`≥ 60 m/s`). **Multi-ship limit:** one window
   follows the camera's ship; other ships get foam and spray without simulation. **Shared pressure interface (`FSCGroundWash` in `SCBridge`):**
   publishes per-frame `FSCExhaustStamp` (`WorldPos`, `Direction`, `Strength`, `RadiusM`, `CutoffSpeedMps`, `Kind`) from `FSCThrusterBinding`,
   `UcActuation` and `uc-pack` thrust; sea sim reads them on water, and dust, sand, snow and grass read the same stamps on land.
5. **Opaque water.** `M_SC_PlanetSea` remains opaque and works on Nanite. A refracted eye ray finds the sloping bed in the
   shallows. Sand details, caustics and foam shadows share that bed point. Near a sunlit shore, compute sends rays through
   fine wave slopes to four depths in an 8 m tile. The bed interpolates between depths and filters the ray density with mips.
   Each layer preserves mean light. The ray shades the bed plane only, so submerged parts of ships and rocks are absent.
   Actual scene refraction is a later decision.

## 4. Pull requests

| PR | Files | Done means | Test | Film (s, heights, speeds) | Waits for |
|---|---|---|---|---|---|
| **W12-1** Waves & crest foam | `SCBridgeShaders`, `planet_sea.py`, `UCPlanetSea.cpp` | Directional spectrum, WPO velocity, drifting foam map and rain ripples | `SCBridge.Planet.SeaSpectrum`, `SCBridge.Planet.SeaSpectrumGpu`, `UnrealCitizen.Planet.SeaWaves` | 20–30 s from 2 m at 12 m/s to 50 m at 18 m/s, then a sunward pass up to 300 m | `ucsim` sky `sample` |
| **W12-2** Shore | `SCSeaShore.ush`, `planet_sea.py`, `create_materials.py`, `UCPlanetSea.cpp` | Shallows, refracted swell, surf and drying run-up, steep-shore backwash | `UnrealCitizen.Planet.SeaShore`, `SCBridge.Planet.SeaSpectrumGpu` | 25 s along the beach, then up to 25 m towards the steep shore | W12-1 |
| **W12-3** Window & water wash | `SCGroundWash.h/.cpp`, `UCPlanetSeaSim.h/.cpp`, `planet_sea.py`, `SCBridgeFx` | `FSCGroundWash` stamps, `256²`/`512²` ping-pong sim (`0 ms` idle), thruster craters/foam, water wash FX | `SCBridge.GroundWash.Stamps` + `SeaSim` | `20 s`: Cutlass hover `5/15/40 m` (`0–20 m/s`) + idle | W12-1, wash FX |
| **W12-4** Fast-ship wake | `SCGroundWash.cpp`, `UCPlanetSeaSim.cpp`, `planet_sea.py`, `SCBridgeFx` | Trailing window, noise-swayed V-wake (`60–140 m/s`), wake spray, thruster cut-off handover | `UnrealCitizen.Planet.SeaWake` | `15 s`: Gladius & C2, `10/25 m`, `60/100/140 m/s` | W12-3 |
| **W12-5** Land pressure | `SCGroundWash.cpp`, `create_materials.py`, `SCBridgeFx` | Same `FSCExhaustStamp` feed drives ground-tinted sand/soil/snow plumes and radial grass bend | `SCBridge.GroundWash.Land` | `15 s`: Cutlass `5/15 m` (`0–30 m/s`), sand/grass/snow | W12-3, grass (WP-W10) |

## 5. Cost

- **Targets (1080p, RTX 4090).** Transforms and foam compute up to **`0.20 ms`**, whole sea up to **`0.8 ms`** over a scene without sea.
- **Frame cost over flat sea.** Measured on an idle RTX 4090 at 1080p on `ec546e82`.

  | Height | Calm | Storm |
  |---|---:|---:|
  | 2 m | +0.10 ms | +0.09 ms |
  | 10 m | +0.21 ms | +0.14 ms |
  | 50 m | +0.20 ms | +0.44 ms |
  | 300 m | +0.26 ms | +0.50 ms |
- **Shore at 10 m/s.** Isolated RTX 4090, 1080p. Frame and base pass are median increases over the same view at calm wind.
  Compute comes from `ProfileGPU` at 55 fps so the sampled frames step the sea. The caustic pass is part of sea compute.

  | Height | Frame | Base pass | Sea compute | Caustics |
  |---|---:|---:|---:|---:|
  | 2 m | +0.63 ms | +0.44 ms | 0.158 ms | 0.047 ms |
  | 25 m | +0.62 ms | +0.35 ms | 0.137 ms | 0.049 ms |
- **Idle guards.** Sea compute runs only with a sea tile in the view. Sea sections cast no virtual shadow-map shadows.
- **Quality drop order.** Reduce the foam map update rate first. Fine slopes fade into roughness and crest foam fades beyond the
  readable range. Mesh tiers and depth limit the displaced surface.

## 6. Open points (trials)

1. PR 1 uses the directional FFT and a canonical foam map. The sea tests check height, slope energy, rendered foam coverage inside
   and beyond the map, seed convergence, toroidal overlap, variance across cells, CPU height and tick repeatability.
2. Which sim resolution (`256²` vs `512²`) and trailing offset hold `140 m/s` wakes and `2–4 m` craters cleanly on `0.75 m` leaf posts?
3. Does `PreviousFrameSwitch` WPO stay ghost-free under DLSS and TSR inside `0.8 ms` on the RTX 4090?
