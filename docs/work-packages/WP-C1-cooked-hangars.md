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
| Emissive Lumen proxies (hidden opaque copies of glowing sections Lumen cannot see) | `FSCEmissive::SetLumen` from `USCViewerSubsystem` when a prepared environment has loaded; the prep destroys them (`SCCookLibrary.cpp`) | 0.55 to 0.57 s in the frame that finishes the hangar (`build_s`; `derive_s` 0.45); 0.46 s without the decal sections (2026-12-04) | **Absent**: the build is `WITH_EDITOR` only, so a packaged game has no proxies for anything; a prepared ship has none in any build (`StepCookedShip` never asks), an imported ship has them | VIEW-2 (not done): the prep builds and saves them, see the plan below |
| Light shadow policy | `ASCVehicle::RefreshLightShadowPolicy` | not measured (a pass over the lights) | same | follows the quality settings at run time: stays |
| Dirt parameters | `FSCDirt::Push` | not measured | same | follows the look settings at run time: stays |
| The audio scene | `FSCAudioScene::LoadCooked` at `BeginPlay`; its records are read and parsed on a worker from `PostLoad` (VIEW-4) | game thread 3.3 ms for the C2, 1.7 ms for the hangar (was 68.0 and 24.7); the read itself 165 and 45 ms on a worker (`docs/work-packages/WP-A1-audio.md`, "Cooked audio at load") | same | the manifest as a saved object (not done: it needs a member of `ASCVehicle`) |

**Plan for the emissive proxies (VIEW-2).** The pieces exist: `SetLumenProxies` (derive, build, place) and the cook's
pool (`FCooker::Pool`, `Constant`, `MakePersistent`).

1. `SCEmissiveLights.cpp`: split "derive and build" from "register"; name each proxy mesh by its source (the source
   mesh's `SourcePaths` key, section, first and last triangle, count) instead of by pointer, and record it in
   `ASCVehicle::SourcePaths` so the cook pools it like any mesh; create the proxies without `RF_Transient` when asked
   for a prepared actor. The proxy meshes need a committed source description, or the editor host rebuilds them empty
   when the asset loads.
2. `SCCookLibrary.cpp:305-307`: keep the tagged components instead of destroying them; pool the opaque base per
   master (`<master path>#opaque` under `Shared/Materials`) before `Constant` turns each proxy's dynamic instance into
   a constant (its parent must be an asset, not the transient base).
3. Load: a prepared actor that carries tagged proxies builds nothing; `SetLumen(false)` turns their
   `bAffectIndirectLightingWhileHidden` off instead of destroying them. `StepCookedShip` needs no call then.
4. Open question for the look owner: every hangar load logs `Material ... MaterialInstanceConstant_N missing usage
   flag Nanite! Default Material will be used in game` for the opaque bases (the proxy meshes are Nanite, the masters
   are not marked for it), so some proxies may emit nothing today; settle that before saving them.
5. Gates: the prep tests of the report's brief (4.2), every scenario re-prepared (all have glowing sections), a
   before/after capture pair of the hangar (the look of a packaged build changes by design), the look owner's review.

Done in the meantime: a glowing section on a master that is not a surface (a deferred decal) gets no proxy (by material
domain, never by name): its opaque instance cannot compile and fell back to the default material, twice per hangar
load.

## Follow-ups

- **Animatable cooked rigs**: done in WP-O1-4b. Prep saves each rig as an asset with an editor source model (`SCRigAssets`),
  its clips and its collision; Keep as assets keeps rigs too.
- Galaxy-class ships (2026-11-13, `viewer/verification/LOOK-7.md`): the RSI Galaxy loads at runtime (47 s warm, 11-15 ms frames
  in the XL hangar). Measured, streaming its 14 interior containers by camera position would save < 1 ms once short-range
  AO follows the ray-tracing budget, so it stays one vehicle. A scenario's ships are prepared as levels with
  their moving parts since WP-O1-4b.
