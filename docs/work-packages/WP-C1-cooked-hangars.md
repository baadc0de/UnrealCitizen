# WP-C1 — cooked hangars

Goal (owner, 2026-11-12): the few player hangars are pre-baked as UE maps for load speed and runtime cost, instead of
exporting and importing an object container on every start.

## Scope

- The environments the scenarios in `game/Config/Scenarios` name, city variants and a rest stop among them (WP-O1-4a, WP-F10).
  The first cook (2026-11) made the 14 base hangars: modern (`hightech_a`) and utility (`util_a`) x small/medium/large
  top/front + XL top.
- One plain level per hangar (not World Partition): a hangar is one ~200 m room, always loaded whole, so streaming cells
  and HLODs buy nothing. The game loads it as a level instance.
- Cooked content is game-derived: it never enters git (gitignored content folder).

## Pipeline

1. `UnrealEditor-Cmd <abs>\game\UnrealCitizen.uproject -run=SCPrepare -Scenario=<name> -AllowCommandletRendering -unattended` (WP-O1-4a) exports the scenario's environments in memory through the bridge (LOD 0, full resolution; the cook decodes each texture's blocks to an editable source via sc_texels_decode_bgra8).
2. Editor cook (commandlet): import the package as an environment (effect-only placements hidden, repeated parts
   instanced), present the door fragments' Open end pose (elevator raised), place the ship floor at the map floor,
   save the rigs with their skeletons, clips and collision, so doors and lifts still move (`bKeepRigs`, WP-O1-4b),
   keep meshes/materials/textures as assets, save the level.
3. The game: `SetEnvironment` streams the prepared level when its stamp is current, else falls back to the runtime
   export/import (not in a packaged game, which has no importer). The viewer always imports (WP-O1-3).
4. Hangar by ship size: the cook records each hangar's ship capacity in `/Game/SC/Hangars/HangarIndex`
   (`USCHangarIndex`): the ship elevator's footprint, the clear height above it (vertical traces; none = open roof) and
   whether ships enter through a roof hatch (its largest moving part above the floor lies flat) or front doors. The
   game, started without a scenario, treats the hangar of its settings as a style (the viewer loads exactly the hangar picked): after each ship loads it takes the
   smallest cooked hangar of that style whose platform holds the ship's solid footprint (centred on the elevator) and
   height, the chosen entrance kind first; none holds it: the largest. `-SCEnvironment` / `sc.Environment` load exactly
   what they name; `USCViewerSettings::bFitHangarToShip` turns it off. The prep step measures each hangar
   it prepares.

## Status (2026-11-13)

- Pipeline in place: export (`scripts/export_hangars.sh`), cook (`game/scripts/cook_hangars.py` +
  `USCCookLibrary::CookEnvironment`: rigs baked static, repeated parts instanced, meshes/textures pooled under
  `/Game/SC/Hangars/Shared`, materials as constants per hangar, texture sources decoded from the game's DDS blocks by
  `sc_texels_decode_bgra8`), viewer (`USCViewerSubsystem::CookedEnvironmentLevel`: a cooked level is streamed in when one
  exists; `-SCNoCooked` forces the runtime export/import).
- The PNG export was tried first and rejected: its derived-roughness maps and missing layer textures do not match the
  viewer's DDS path (mirror floors, lost projector gobos).
- Verified: modern top-loading hangars (small: look matches the runtime import; ship on the floor).
- Placement: the ship stands on the ship elevator, found by geometry: the largest flat moving part (under a rig,
  >= 20 m across, <= 15 m thick) in the presented pose; of moving parts at least half that area the highest (the
  platform, not the shaft cover doors; roof-hatch leaves and cargo pads are smaller; static ceilings never move). Its
  centre goes under the ship and its top to the map floor. Hangars place their origin differently (modern top-loaders
  on the roof hatch; front-loading and utility hangars on the floor or at a building corner), so the origin cannot be
  used. All 14 pick their ship elevator (cook logs `ENVIRONMENT_PLACE elevator=...`); checked in the viewer: modern
  large top/front, utility large/small top.
- All 14 cooked (`game/scripts/cook_hangars.sh`: one editor process per hangar in a memory-capped systemd scope; a
  single commandlet cooking all of them grew to ~26 GB and was OOM-killed). Content/SC/Hangars ~ the shared pool plus
  per-hangar materials and levels.
- Validation (modern large top-loader, Scorpius): hangar ready in 7.6-10.3 s cooked vs 47 s runtime; lit captures within
  3 % RMSE (cooked at full texture resolution); frames ~2 ms slower cooked (render thread +2.5-4 ms, GPU -0.7 ms). Likely
  cause (LOOK-7): traced short-range AO rebuilds the material shader binding table every frame on Vulkan, per ray-traced
  segment; game hangars now run screen-space short-range AO by budget, which removes that cost.
- Capacities (2026-11-13): small 48 x 48 m, medium 88 x 56 m, large 160 x 88 m, XL 304 x 184 m platforms, both styles;
  clear height 37-72 m (front-loaders and utility top-loaders), modern top-loaders open; entrance kind derived from
  geometry matches every hangar. Viewer (saved choice util_a large top): Cutlass (35.7 x 26.1 x 10.3 m) -> small top,
  Galaxy (134.2 x 62.5 x 23.1 m) -> large top, Cutlass again -> small top (`ENVIRONMENT_FIT` log lines).
- The runtime path exports utility hangars again: StarBreaker's physics step read character definitions (binary CryXML
  `.cdf`) as chunk files (fixed on `scviewer/cdf-cryxmlb`).

## Rebuilt at load (VIEW-2, VIEW-4; 2026-12-04)

A prepared level should need next to no work when it loads. What is still rebuilt, with its measured cost, is listed
here; the list is meant to be empty, and each entry names what removes it.

| What | Where | Cost (editor host, `c2_hangar`) | In a packaged build | Removed by |
|---|---|---|---|---|
| Light shadow policy | `ASCVehicle::RefreshLightShadowPolicy` | not measured (a pass over the lights) | same | follows the quality settings at run time: stays |
| Haze host | `USCVolumetricFog` registers saved volume inputs and sets their material data | one data write per volume at registration and one fog actor per world when enabled | same | follows `sc.Look.Haze`, `sc.Look.HazeStrength` and cloud quality at run time: stays |
| Dirt parameters | `FSCDirt::Push` | not measured | same | follows the look settings at run time: stays |
| Exterior and ship weather flags (`DirtExterior` CPD 0, `WeatherShip` CPD 6) | `FSCDirt::MarkExterior` at `ASCVehicle::BeginPlay`, `StepCookedShip`, `FSCVehicleInstances::StepStreaming` | one pass over the vehicle's primitive components (< 0.2 ms) | same | restoring transient CPD from saved `LightingChannels` avoids a prepared-level format step |
| The audio scene | `FSCAudioScene::LoadCooked` at `BeginPlay`; its records are read and parsed on a worker from `PostLoad` (VIEW-4) | game thread 3.3 ms for the C2, 1.7 ms for the hangar (was 68.0 and 24.7); the read itself 165 and 45 ms on a worker (`docs/work-packages/WP-A1-audio.md`, "Cooked audio at load") | same | the manifest as a saved object (not done: it needs a member of `ASCVehicle`) |
| Outdoors: its ground, sun, sky light and air | `FSCOutdoors::Enter`, once on going there | game thread 9 ms at the start, 21 ms from a hangar; the sky light then captures the sky over about a dozen frames | not measured: no release shows the place yet | the place has no prepared level. The cloud noise and fixed weather maps load as cooked textures |
| Outdoors precipitation field and splashes | `FSCSkyPrecip::EnsureActors`, once when rain/snow starts in Outdoors (destroyed when dry, at Low quality or on leaving Outdoors) | two transient procedural quad meshes (`<= 20,000` + `3,200` quads, `< 2 ms` once on rain start; `0 ms` dry or in hangars) | same | runtime-only procedural meshes whose drop count follows quality settings (`WeatherPrecipCounts`): stays |

**The emissive Lumen proxies are gone (VIEW-2, 2026-12-29).** They were hidden opaque copies of glowing sections that
Lumen cannot see, built at every load of a hangar in the editor (0.55 s in one frame) and never in a packaged build.
Measured with a fixed exposure as the change of the mean picture value (0 to 255), proxies on against off: the XL
hangar's five views -0.02 to +0.01 (two runs without a change differ by up to 0.03; all indirect light together is 2.1 to 11.7),
the Cutlass's views +0.07 to +0.19 (noise +0.01 to +0.13; indirect 2.0 to 3.4). With every lamp off they add nothing to the
hangar and 0.3 to 0.7 to the Cutlass. The owner decided to remove them instead of saving them in prepared levels.

## Follow-ups

- **Animatable cooked rigs**: done in WP-O1-4b. Prep saves each rig as an asset with an editor source model (`SCRigAssets`),
  its clips and its collision; Keep as assets keeps rigs too.
- Galaxy-class ships (2026-11-13, `viewer/verification/LOOK-7.md`): the RSI Galaxy loads at runtime (47 s warm, 11-15 ms frames
  in the XL hangar). Measured, streaming its 14 interior containers by camera position would save < 1 ms once short-range
  AO follows the ray-tracing budget, so it stays one vehicle. A scenario's ships are prepared as levels with
  their moving parts since WP-O1-4b.
