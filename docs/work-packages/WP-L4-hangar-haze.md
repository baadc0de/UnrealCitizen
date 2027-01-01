# WP-L4: Hangar haze and projector beams

Brief for adding volumetric haze and projector beams to hangars, stations and ships, building on the outdoor god-rays base (`out/l3/rays.patch`, `SCSkyRays.cpp`). Numbers are from LIVE 5.0 unless marked otherwise.

`scene.json` carries fog volumes and each light's `affects_fog` and `fog_multiplier`. The Unreal importer uses these records for saved volume meshes and fog lights.

## 1. What the data holds (LIVE 5.0)

Counted over the small (`hangar_smltop_001`), large (`hangar_lrgtop_001`) and extra-large (`hangar_xltop_001`) high-tech hangars, a rest stop galleria, and the `CRUS_Starlifter_C2` (bare and city-variant hangars carry identical fog volumes and fog lights):

| Scene | `FogVolume`s (Box / Ellipsoid) | Density (`globalDensity`) / `hdrDynamic` / noise | Total lights | `affects_fog` (enabled / sh) | Fog-only (enabled) | `fogMultiplier` min / p50 / p90 / max (non-1) | Fog projectors (all w/ gobo / unique gobos) |
|---|---:|---|---:|---:|---:|---|---:|
| Small hangar | 4 (4 / 0) | 0.02–0.05 / 0–2 / 1 pit noisy (7) | 495 | 109 (48 / 13) | 11 (2) | 0.1 / 1 / 10 / 20 (34) | 32 (32 / 7) |
| Large hangar | 6 (6 / 0) | 0.02–0.05 / 0–2 / 1 pit noisy (7) | 1,064 | 198 (93 / 14) | 24 (13) | 0.1 / 1 / 10 / 20 (51) | 52 (52 / 6) |
| XL hangar | 6 (6 / 0) | 0.02–0.05 / 0–2 / 1 pit noisy (7) | 1,693 | 373 (135 / 33) | 48 (31) | 0.1 / 1 / 10 / 20 (111) | 93 (93 / 7) |
| Rest stop | 42 (39 / 3) | 0.10–1.00 / 0–2 / 2 shops noisy (1) | 2,139 | 814 (811 / 34) | 134 (132) | 0.01 / 1 / 10 / 12 (203) | 314 (314 / 32) |
| C2 | 6 (0 / 6) | 0.10–0.30 / 1 / none | 554 | 456 (437 / 46) | 0 (0) | 1 / 1 / 1 / 10 (2) | 360 (360 / 23) |

- **Fog volumes.** Every hangar places one clean box over the main bay (`130x200x66 m` small/large, `256x360x240 m` XL, `globalDensity 0.03`, `affectsThisAreaOnly true`, `ramp 2–10 m / 0.9`), one noisy box in the lower pad pit (`0.02`, `hdrDynamic 2`, `noiseScale 7`, `ramp 0–100 m / 1.0`), and 2–4 boxes in cargo/dropoff lifts (`0.05`, `softEdges 0.1`). All hangar and C2 volumes are white `(1,1,1)` with vertical `+Z` falloff (`fallOffDirLati 90`, `fallOffScale 1`, `useGlobalFogColor false`). The rest stop has 1 tinted shop volume and 4 volumes with non-unit `fallOffScale` (`0–2`). The C2 places 6 soft ellipsoids (`softEdges 1`) in its hold, lift, front ramp, top deck and engine room.
- **Fog-only lights.** Hangars author their overhead ceiling beams as dedicated fog-only `Projector` lights (`affectsObjects false`, `affectsFog true`): in the large hangar, 8 active projectors sit ~72 m up along the upper walls angling inward/down (`I=700`, `R=60 m`, `FOV 45°`, `bulb 0.05 m`, `focused`, `fogMultiplier 1`), 10 more sit at the pit lip (`I=0` in `defaultState`, `fogMultiplier 10`), plus 5 active fog-only `Planar` wall washes. The rest stop adds 134 fog-only lights (92 `Planar`, 19 `SoftOmni`, 14 `Projector`, 9 `Omni`); the C2 has none. Across all five scenes, 131–550 lights have both flags false (flare/glow sources, already skipped).
- **`fogMultiplier` and gobos.** DataCore `Light` defaults `fogMultiplier` to `1.0`, yet 401 of 1,950 `affects_fog` lights (20.6 %) author non-unit values spanning `0.01` to `20` (2,000x; none `<= 0`). Every `affects_fog` projector in all five scenes carries a gobo texture (0 textureless).

## 2. How the game turns these into a picture

From the data, prior shader checks (`WP-L3`, `StarEngineRender.notes.md`), and CryEngine/StarEngine's froxel pipeline:

1. Active `FogVolume` boxes and ellipsoids (`FogVolumeComponentParams`) are voxelized into a camera-aligned 3D froxel grid (`volumetricfog.cfxb`), applying colour, vertical falloff, edge softening, depth ramp and animated 3D noise.
2. Lights with `affectsFog` inject single-scattered radiance into the froxel grid, scaled by `fogMultiplier`, sampled through the projector's square-frustum gobo when present, shadowed by the light's shadow map, clamped to a fog attenuation bulb of at least `0.4 m` (`WP-L3` part 4, avoiding near-fixture hot spots), and faded over the final `20 %` of `lightRadius` (`volumetricfog.cfxb` passes `1 / 0.2f`).
3. Froxels are temporally reprojected and ray-marched front-to-back into an integrated scattering + transmittance volume, which opaque deferred shading, translucency and glass sample at view depth.

PR 4's shader findings and UE calibration are below the format step. Remaining questions are the game's noise profile and scattering phase, how `affectsThisAreaOnly` clips a volume, and how the fog bulb floor interacts with focused beam length.

## 3. How we draw it

*UE6 fork citations below are under `Engine/Source/Runtime/Renderer/Private/` (including `MegaLights/` and `Lumen/`) and `Engine/Source/Runtime/Engine/Private/`.*

**One fog system.** `USCVolumetricFog` owns one transient `AExponentialHeightFog` per world and holds the shared grid and history CVars while any world needs fog. The host enables volumetric fog with a 150 cm near fade and suppresses analytical fog. `SCSkyRays.cpp` supplies the outdoor density under `sc.Sky.Rays`. The indoor host uses a global `FogDensity` floor of `1e-6` to keep voxelization active for the authored volumes.

- **Exporter.** `LightInfo` and `scene.json` carry `fog_multiplier: Option<f32>` from `miscParams.fogMultiplier` via `LightResolver`. When the property is missing from both the entity and its class, the export omits the field.
- **Fog volumes -> `MD_Volume` primitives (not `ULocalFogVolumeComponent`).** `ULocalFogVolumeComponent` forces uniform spherical scale (`LocalFogVolumeSceneProxy.cpp:27-33`, `MaximumAxisScale`), caps volumetric injection at `0.01` (`LocalFogVolumeRendering.cpp:54-56`), and skips translucency by default (`:59-60`), so it cannot represent oriented hangar boxes or stretched C2 ellipsoids. Instead, `SCPackageReader` reads `fog_volumes[]` and the importer spawns non-colliding `MD_Volume` box/sphere meshes with one shared master `M_SC_FogVolume` (density, colour, vertical falloff, soft edges, optional noise) voxelized into `VBufferA`/`VBufferB` by `VoxelizeFogVolumePrimitives` (`VolumetricFog.cpp:1805-1812`, `VolumetricFogVoxelization.cpp`). Prepared levels save these components (no editor-only visual path; `WP-C1-cooked-hangars.md` lists only the runtime host toggle).
- **Lights -> `VolumetricScatteringIntensity` and fog-only lights.** UE defaults `VolumetricScatteringIntensity` to `1.0` (`LightComponent.cpp:452`): set it to `0` on every `affects_fog == false` light so 584–1,325 non-fog lights stay out of the fog. On `affects_fog == true` lights, map `fog_multiplier` (times a single calibrated scale, no asset constants) and set `SetCastVolumetricShadow(true)` (`LightComponent.cpp:107-111`, `LightSceneInfo.cpp:343-344`). Import fog-only lights (`!affects_objects && affects_fog`, skipping textureless projectors) with `DiffuseScale=0`, `SpecularScale=0`, `IndirectLightingIntensity=0`, `bAffectTranslucentLighting=false`, `bAffectReflection=false`, and `bAffectGlobalIllumination=false`. Points and spots use the `0.4 m` bulb floor. Rect lights keep their size-based luminance and area falloff.
  - **Engine finding (blocking for fog-only lights):** `GetLightWeightEstimate` (`LightGridInjection.cpp:891-903`) scales `LightPower` by `max(DiffuseScale, SpecularScale)` and ignores `VolumetricScatteringIntensity`. With default `r.LightCulling.MinSampleWeight = 0.001` (`LightGridInjection.cpp:250-263, 293-308, 1435`), `FLightGridInjectionCS` culls every fog-only light from the light grid (verified below). `LightingChannels = 0` cannot substitute (`LightSceneInfo.cpp:143` drops it without `View.bUsesLightingChannels`, and `MegaLightsRayTracing.cpp:1618` filters volume shadow rays by channel). Fix: include `VolumetricScatteringIntensity` in `GetLightWeightEstimate` (`LightGridInjection.cpp:891-903` and shader `ComputeLightPower`).
- **MegaLights + fog in our UE6 fork.** `r.MegaLights.Volume=1` and `r.MegaLights.Volume.Unified=1` (`MegaLights.cpp:222-234, 566`) share one `8 px x 128 Z` volume grid (`:243-253`, half-res 2x2x2 `:257-263`, HZB cull `:266-267`, 2 samples/voxel `:273-277`, history-guided `:289-294`) across volumetric fog and translucency (`SetupStageOne`, `:1362-1363`). Because translucency volume already runs, fog reuses sample generation (`FVolumeGenerateLightSamplesCS`, `MegaLightsSampling.cpp:450-491`, reading `ForwardLightStruct` + `LightFunctionAtlas`, `MegaLights.cpp:1600, 1624, 1648` — square-frustum gobos work directly) and Inline HWRT volume shadows (`FVolumeHardwareRayTraceLightSamplesCS`, `MegaLightsRayTracing.cpp:1607-1634`). `ShadeVolumeLightSamples` (`MegaLightsResolve.cpp:843-860`) feeds `View.GetMegaLightsVolume().Texture` into `FVolumetricFogLightScatteringCS` (`VolumetricFog.cpp:1850, 1957, 1981, 1993`). Under Basic lighting (no MegaLights), `LightNeedsSeparateInjectionIntoVolumetricFogForOpaqueShadow` (`VolumetricFog.cpp:759-781`, `LightGridInjection.cpp:1913-1918`) injects VSM-shadowed lights via `RenderLocalLightsForVolumetricFog` (`VolumetricFog.cpp:910-955`): keep `bCastVolumetricShadow` to authored casters only when MegaLights is off.
- **Translucency, glass and reflections.** `DeferredShadingRenderer.cpp` runs `ComputeVolumetricFog` (`:3199`) -> `RenderFog` (`:3364`, opaque) -> `UE::Translucency::Render` (`:3577`, `M_SC_Translucent`/`M_SC_Glass` apply foreground `IntegratedLightScattering`, `FogRendering.cpp:202-205`) -> `UE::Distortion::Render` (`:3598`, refracts already-fogged opaque pixels). `M_SC_Glass` currently leaves `bComputeFogPerPixel` off (`HLSLMaterialTranslator.cpp:2394, 15555`); enable it only if large canopy panes show vertex-fog banding across close beams. Reflections: `LumenTracingUtils.cpp:31-73` applies only analytical height fog (`r.Lumen.HeightFog`) to Lumen rays, not volumetric froxels; with analytical fog suppressed, Lumen reflections stay clear-air while screen-space reflections reflect already-fogged opaque pixels.
- **Glow cards (no double beams).** Across all five scenes, 0 `LightBeam` shader materials and 0 fake cone meshes exist, and `flareEnabled` is false on all 1,950 `affects_fog` lights. Forward-flag (`0x8000`) `M_SC_Emissive_Unlit` cards (`GeomLink`-ed to 38–242 `affects_fog` projectors and 11/24 large-hangar fog-only lights) are small fixture-face lens halos, not long beams. Keep them; gate `LightBeam` shader materials by shader family if met on other assets, and dim `GeomLink` cards with light state as a separate follow-up.

## 4. First numbers

Uncommitted console trial (`sc.Fog.Trial`) in `hangar_lrgtop_001` with `DRAK_Cutlass_Black` on pad A1, 1080p native TSR (`r.NGX.DLSS.Enable=0`, RTX 4090), uniform `FogDensity 0.018`, `PhaseG 0.65`, `Distance 180 m`, `NearFadeIn 150 cm`, 268 enabled `affects_fog` + 13 enabled fog-only lights, 595 non-fog lights zeroed, `r.LightCulling.MinSampleWeight 0` (to bypass the `LightGridInjection.cpp:894` cull without touching the engine):

| Quality (`ProfileGPU`, median of 3 frames) | `ComputeVolumetricFog` | `ExponentialHeightFog` | MegaLights Volume (`VolumeShade` / total) | Incremental fog delta |
|---|---:|---:|---:|---:|
| Fog off (baseline) | 0.000 ms | 0.000 ms | 0.000 / 0.191 ms | 0.000 ms |
| Default (`GridPixelSize 8`, `GridSizeZ 64`, `rays.patch`) | 0.113 ms | 0.058 ms | 0.082 / 0.294 ms | **+0.274 ms** |
| Next lower (`GridPixelSize 16`, `GridSizeZ 64`) | 0.071 ms | 0.055 ms | 0.018 / 0.246 ms | **+0.181 ms** |
| Low + `r.MegaLights.Volume` `16x64` (1 unpreempted frame) | 0.068 ms | 0.062 ms | 0.024 / 0.186 ms | **+0.125 ms** |

*Caveat:* GPU times beside other work on this machine are only a first idea — 4 s CSV whole-frame `GPUTime` swung `7.4–16.8 ms` from host preemption (and one `MLVol 16x64` frame preempted by +2.4 ms), and `MD_Volume` voxelization was not active yet. Idle-machine re-timing belongs in PR 4.

**Visual inspection (all six A/B PNGs + diagnostics read; under `out/shots/`, not in git):**
- **Looking up at projectors** (`out/shots/l4_up_off.png` vs `l4_up_on.png`): four soft volumetric cones descend cleanly from the upper-wall fixtures above the Cutlass thruster nacelle with zero wall spill and no double-drawn glow cards; the pitch-black roof lifts into faint depth. Restoring `MinSampleWeight 0.001` (`out/shots/l4_up_cull_check.png`) wipes out all four beams while leaving uniform haze — directly confirming the `LightGridInjection.cpp:894` cull.
- **Across the hangar** (`out/shots/l4_across_off.png` vs `l4_across_on.png`, `l4_across_low.png`): the Cutlass stays crisp on pad A1 while the 160 m bay gains soft depth separation and visible upper-right beams; `16x64` softens only the thin overhead cones slightly.
- **Through cockpit glass** (`out/shots/l4_cockpit_off.png` vs `l4_cockpit_on.png`): cabin struts, MFDs and cables stay haze-free (`NearFadeIn 150 cm`) while the hangar wall and an overhead projector beam read cleanly through the upper canopy glass (`M_SC_Glass`) with intact refraction/dispersion and no sorting or vertex-fog seam.

## 5. The work

**Pull requests in order:**
1. **PR 1 — Exporter (`vendor/StarBreaker` + `scviewer-core`).** Export `fog_multiplier` (`miscParams.fogMultiplier`, class-inherited) and move both formats from 85 to 86. The `socpak_light_tests` unit test covers property resolution. The `hangar_lrgtop_001` archive check covers the packaged value.
2. **PR 2 — UE6 engine fork (WP-E1 follow-up).** Include `VolumetricScatteringIntensity` in `GetLightWeightEstimate` (`LightGridInjection.cpp:891-903`) and shader `ComputeLightPower`. *Done:* `DiffuseScale=0, SpecularScale=0` fog-only lights survive light-grid culling at default `MinSampleWeight 0.001`; *Test:* witness shot/check with beams visible and 0 surface lux via `FSCLights::Probe`.
3. **PR 3 — Shared fog host, volumes and fog lights (`SCBridge`, `SCBridgeImport`, `UnrealCitizenEditor`).** `USCVolumetricFog` serves both the sky and saved `M_SC_FogVolume` box and ellipsoid components from `SCPackageReader`. The light importer applies `affects_fog`, `fog_multiplier`, the fog-only bulb floor and the Basic lighting shadow policy. `sc.Look.Haze` controls local haze. The format step is shared by the package cache and the level stamp. Tests cover fog lights, volume import, viewer geometry and the outdoor rays.
4. **PR 4 — Calibration and idle-machine GPU gate.** Calibrate `globalDensity`/`fogMultiplier`/falloff/noise on hangars, rest stop and C2; verify Basic lighting VSM cost and `bComputeFogPerPixel` on canopies; record clean 1080p/4K numbers on RTX 4090 (and RTX 3080 when available).

**Format step.** PR 1 moved `CACHE_FORMAT_VERSION` and `FUCPrepared::StampFormat` from 85 to 86 for `fog_multiplier`. PR 3 moved both to 87 for saved fog volumes and fog-only lights. PR 4 moves both from 88 to 89 because the volume component now saves its authored inputs.

`sc.Look.Haze 0` disables the authored volumes and local light scattering. Low cloud quality keeps both and changes `r.VolumetricFog.GridPixelSize` from 8 to 16 while authored haze is active. The grid updates immediately when quality changes and the last host restores the prior CVar setting. The sky's god rays share the fog actor and use the 8-pixel grid at Default. At Low, the sky keeps its edge bloom and cloud shadow on air, and the sky's volumetric shafts are off. If requests overlap, active Low haze takes priority for the shared grid.

`sc.Look.HazeStrength` defaults to 1 and changes the volume extinction immediately in both imported and prepared scenes.

The Vulkan `VolumetricFog` compute passes `InjectFogDensityCS` and `RaymarchCS` use a smoothstep in camera-forward metres, blended with full density by `rampInfluence`. At the near end, 10% remains in the hangar bays and 0% in the main hold volume. The shader combines soft edges and exponential height falloff before adding the density offset relative to its neutral value of 1. `hdrDynamic` scales the colour by powers of two in `StarCitizen.exe 5.0.205.51942 sub_147455180`. The client supplies a default extinction factor of 0.3 in `sub_140ba3530` and `sub_140828620`.

UE keeps the previous 0.25 calibration and caps the unshaped optical depth across the longest dimension at 2 before applying the live strength, depth ramp and shape profile. The height term uses the volume's normalized bounds because a metre-based falloff hid the upper projectors in the picture check. The material clamps scattering colour to the UE albedo range. Density noise is outside this calibration.

**Proposed 1080p incremental fog budgets and fallback order:**
- **RTX 4090 (60 fps):** **0.45 ms** target / **0.60 ms** cap (measured `+0.27 ms` uniform + headroom for `MD_Volume` voxelization and station light counts).
- **RTX 3080 (30 fps):** **0.75 ms** target / **1.00 ms** cap (estimated ~2x 4090; unmeasured on 3080).
- **Fallback order.** Low cloud quality applies the first step, `r.VolumetricFog.GridPixelSize 8 -> 16` (`GridSizeZ 64`, ~34 % saving). The later steps are to coarsen the MegaLights grid (`GridPixelSize 8 -> 16`, `GridSizeZ 128 -> 64`, ~54 % total saving), drop `MD_Volume` 3D noise, shorten volumetric distance from 180 to 100 m and restrict `bCastVolumetricShadow` to authored casters, then lower `sc.Look.HazeStrength`.
- **Measured with the machine to itself** (2027-01-01, RTX 4090, 1080p, the haze on against off): the hangar bay **+0.163 ms**, the C2's hold **+0.121 ms** of GPU time. The RTX 3080 is not measured.

**Decided by the owner on 2026-12-31: yes to all three recommendations.** The questions were:
1. **Budgets:** Adopt **0.45 ms (0.60 ms cap)** on RTX 4090 and **0.75 ms (1.00 ms cap)** on RTX 3080 at 1080p with the five-step degradation order above? *Recommendation: yes.*
2. **Engine fork change (PR 2):** Approve the small `LightGridInjection.cpp:891-903` (+ shader) fix so `DiffuseScale=0, SpecularScale=0` fog-only lights are not culled at default `r.LightCulling.MinSampleWeight`? *Recommendation: yes — disabling culling globally costs MegaLights performance across 1,000+ lights.*
3. **Ship interior `FogVolume`s:** Enable authored ellipsoids inside ships (C2 hold/deck, Cutlass cockpit/body) through the same PR 3 path, or gate ship interiors until PR 4 calibration? *Recommendation: import both with one data-driven rule, calibrate on hangars first, and tune density scale in PR 4 so cabins stay clear.*
