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

1. **Waves.** Extend the merged wave packets (`viewer/scripts/planet_sea.py`, `UCPlanetSea.cpp`) with near-camera Gerstner WPO from the
   canonical 60 Hz tick (`PhaseAtTick`, equal for all peers), driven by `uc-planet::sky::v1` `wind_low` direction and strength, plus
   `RT_SC_SkyShelter`-masked rain ripples. Try an FFT only if stills at `2 m`, `10 m` and `50 m` look regular. On the 1,000 km body
   (`K = 1.5`, `SCPlanetSelection.cpp`), the finest tile ring reaches **`123–144 m`** at **`2 m`** height (level-15 leaves, `0.75 m`
   posts; edge–centre), **`112–135 m`** at **`50 m`**, and **`0 m` of leaves** at **`300 m`** (finest drawn ring is level 13, `3 m`
   posts, **`389–491 m`**; 100 km moon leaves reach `98–115 m` at `2 m`, `85–104 m` at `50 m`). Fade WPO over `60–110 m` 3D distance
   (`≤ 0.85·K·leaf-parent edge`, zero above leaf level) so no LOD border cracks. Evaluate previous-tick WPO via `PreviousFrameSwitch` for DLSS.
2. **Lasting crest foam.** Because the packets are closed-form functions of time, evaluate folding at `2–3` earlier ticks with falling
   weight to produce lasting open-sea crest foam without a history texture — the first method to try.
3. **Shore.** Damp waves and add quartic shore foam from vertex depth (`UCPlanetSea.cpp` RG, `1/32 m` steps). On gentle beaches (depth
   and its gradient), add a thin run-up sheet with a foam edge moving up and back with the tick; a wet band in `MF_SC_WeatherSurface`
   (`M_SC_Ground`) stays dark behind it and dries. Steep shores skip run-up for a rising/falling foam line. Rock spray waits for the film.
4. **Engine wash & wake.** Run one camera/ship-centred `256²` or `512²` ping-pong height+foam RT (`64–128 m`, texel-snapped), read as
   gradient in PS and height in VS, trailing rearward along velocity behind fast ships (`≥ 60 m/s`). **Multi-ship limit:** one window
   follows the camera's ship; other ships get foam and spray without simulation. **Shared pressure interface (`FSCGroundWash` in `SCBridge`):**
   publishes per-frame `FSCExhaustStamp` (`WorldPos`, `Direction`, `Strength`, `RadiusM`, `CutoffSpeedMps`, `Kind`) from `FSCThrusterBinding`,
   `UcActuation` and `uc-pack` thrust; sea sim reads them on water, and dust, sand, snow and grass read the same stamps on land.
5. **Opaque water first.** `M_SC_PlanetSea` stays opaque deferred with tinted shallows (no seeing through). Near translucency is a later owner call.

## 4. Pull requests

| PR | Files | Done means | Test | Film (s, heights, speeds) | Waits for |
|---|---|---|---|---|---|
| **W12-1** Waves & crest foam | `planet_sea.py`, `UCPlanetSea.cpp`, `UCPlanetHost.cpp`, `UCSky.cpp` | Wind-driven Gerstner WPO in leaf ring, `PreviousFrameSwitch` velocity, 2–3-tap lasting foam, rain ripples | `UnrealCitizen.Planet.SeaWaves` | `15 s`: `2/10/50/300 m`, `0` & `30 m/s`, calm & storm | `ucsim` sky `sample` |
| **W12-2** Shore | `planet_sea.py`, `create_materials.py`, `UCPlanetSea.cpp` | Depth damping, shallow tint, quartic foam, beach run-up + drying wet sand, steep-shore line | `UnrealCitizen.Planet.SeaShore` | `15 s`: `2` & `25 m` (`0–10 m/s`), beach & cliff | W12-1 |
| **W12-3** Window & water wash | `SCGroundWash.h/.cpp`, `UCPlanetSeaSim.h/.cpp`, `planet_sea.py`, `SCBridgeFx` | `FSCGroundWash` stamps, `256²`/`512²` ping-pong sim (`0 ms` idle), thruster craters/foam, water wash FX | `SCBridge.GroundWash.Stamps` + `SeaSim` | `20 s`: Cutlass hover `5/15/40 m` (`0–20 m/s`) + idle | W12-1, wash FX |
| **W12-4** Fast-ship wake | `SCGroundWash.cpp`, `UCPlanetSeaSim.cpp`, `planet_sea.py`, `SCBridgeFx` | Trailing window, noise-swayed V-wake (`60–140 m/s`), wake spray, thruster cut-off handover | `UnrealCitizen.Planet.SeaWake` | `15 s`: Gladius & C2, `10/25 m`, `60/100/140 m/s` | W12-3 |
| **W12-5** Land pressure | `SCGroundWash.cpp`, `create_materials.py`, `SCBridgeFx` | Same `FSCExhaustStamp` feed drives ground-tinted sand/soil/snow plumes and radial grass bend | `SCBridge.GroundWash.Land` | `15 s`: Cutlass `5/15 m` (`0–30 m/s`), sand/grass/snow | W12-3, grass (WP-W10) |

## 5. Cost

- **Limits (1080p).** Merged sea: **`0.24–0.29 ms`** (RTX 4090). Whole sea with everything on: **`0.8 ms`** (RTX 4090), **`1.2 ms`**
  (RTX 3080, **`1.5×`**, matching `docs/06` / `docs/07` §10's `0.4 -> 0.6 ms` water ratio; unmeasured on 3080, where whole-frame rows use up to `2.5×`).
- **Idle guards.** **`0 ms`** when no sea is in view; **`0 ms`** simulation cost when no engine or wake stamp is near water.
- **Quality drop order.** (1) Local sim `512² -> 256²` then off on Low (keep spray/foam); (2) crest foam `3 -> 1` tap and rain ripples
  off; (3) WPO and run-up off (merged normal shading + depth foam only).

## 6. Open points (trials)

1. Do `2–3` earlier-tick folding taps read as convincing lasting crest foam, or does open sea need a small history buffer?
2. Do wind-driven Gerstner packets look natural in stills at `2 m`, `10 m` and `50 m`, or regular enough to try a `256²` FFT?
3. Which sim resolution (`256²` vs `512²`) and trailing offset hold `140 m/s` wakes and `2–4 m` craters cleanly on `0.75 m` leaf posts?
4. Does `PreviousFrameSwitch` WPO stay ghost-free under DLSS and TSR inside `0.8 ms` on the RTX 4090?
