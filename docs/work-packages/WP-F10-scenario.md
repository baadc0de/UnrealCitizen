# WP-F10 — Scenario and content

Phase 1, wave 1b (`docs/work-packages/WP-F0-phase1-plan.md`, row F10). Today a scenario is one environment and one
ship, and its prepared record holds one environment level and one pack digest each. F10 makes a scenario span the
route's environments:
- the Green Glade exterior;
- the Lorville XL top hangar (`Hangar_XLTop_Lorville`);
- the large station hangar (`Hangar_LargeFront_RestStop`);
- a Hurston surface mesh from the elevation map.

For F7's clearance test, F10 places the C2 in the two hangars, on their pads. Prep writes every level and pack, merges
the scenario's simulation bundle with F3's world and terrain sections, and records every digest in the prepared record.
The game's session does not load the bundle yet: that is F9's (F0 row F9, `WP-F1-entity-registry.md` §6).

Sources: the survey of the scenario pipeline (this brief's §1, from the code at `8ffa0b0`), F3's route
(`game/Config/World/phase1-route.json`), `docs/pu/simulation-pack.md`, `docs/pu/planet-data.md` (N7).

## Deliverables, in order

1. **PR 1 — multi-environment scenarios.**
   - Scenario definition and prepared record, schema with lists.
   - Prep builds each environment's level and pack, each vehicle's, the world and terrain sections, and the merged
     scenario bundle.
   - `Problem` verifies every recorded pack.
   - The `phase1_route` scenario.
2. **PR 2 — the Hurston surface mesh.** A presentation mesh from the `terrain` section, built in Rust from the
   section and placed in the Lorville city frame, prepared as its own level.

## 1. What exists (from the code)

- **Definition.** `FUCScenario` (`game/Source/UnrealCitizen/Public/UCScenario.h:8-45`, parser
  `Private/UCScenario.cpp:41-156`): one `environment` (a `.socpak`), one `vehicle`, `skin`, `player`, `cargo`, `music`.
  A cargo setup's environment must equal the scenario's one environment (`UCScenario.cpp:149`).
- **Prepared record.** `Content/SCPrepared/<id>.json`, `FUCPrepared` (`UCScenario.h:48-169`), format 34: one
  `environment_level`, one `vehicle_level`, `vehicle_pack_digest`, `environment_pack_digest`, plus player, cargo,
  music, traversal and the definition copies. `Problem` (`UCScenario.cpp:433-518`) checks levels and stamps, **not the
  pack files or digests**.
- **Prep** (`SCPrepareCommandlet.cpp:809-973`): at most one environment level (`PrepareEnvironment`, which imports,
  presents it as a hangar at floor −5 and records hangar capacity), one vehicle, player, cargo, music, traversal, then
  one pack per source by running the CLI (`sim-pack`), moved to `Content/<level path>.ucpack`. It never runs
  `world-pack` or `sim-pack-merge`.
- **Runtime.** `UUCScenarioSubsystem` loads one environment through `USCViewerSubsystem::SetEnvironment`, which holds
  one; one vehicle. The sim session uses toy content (`UCSimSession.cpp:178-183`).
- **Single-environment readers.** The traversal clip key (body | vehicle | environment), the RPC snapshot's
  `environment_level`, `scripts/contact_gate.ps1`, `SCCargoScenarioApply.cpp`, `package_showcase.ps1`, the scenario
  tests.
- **Terrain geometry.** None: only the walk spike's synthetic terrain (a test fixture).

## 2. Scenario definition, version 2

A definition keeps every field it has, and gains:

```json
{
  "environments": [
    "Data/ObjectContainers/PU/loc/mod/stanton/station/ser/reststop_ext/rs_ext_hur-l1.socpak",
    "Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_xltop_001_lorville.socpak",
    "Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_lrgfrnt_001_rest_occu.socpak"
  ],
  "start": 0,
  "world": "World/phase1-route.json",
  "terrain": true,
  "placements": [
    { "vehicle": "CRUS_Starlifter_C2", "landing_area": "49ea16e7-82ef-cbb7-ef8d-e8e70507e488" },
    { "vehicle": "CRUS_Starlifter_C2", "landing_area": "4cb68bf3-6880-25e8-97ab-1cdc2d3404bf" },
    { "vehicle": "DRAK_Golem", "landing_area": "46d590e9-f0bf-7437-7d9d-5db8525235b6" }
  ]
}
```

- **`environments`** (new) or `environment` (existing), never both. `environment` is read as a one-item list, so the
  two existing scenarios keep their meaning and their files. Items are unique (compared as F3's `same_container`).
- **`start`**: the index of the environment the game loads (default 0). Until F9 loads several, the runtime loads
  only this one, as today.
- **`world`**: a route file under `game/Config/`. With it, every environment the route's frames bind must be in
  `environments`, and every listed environment must be bound by a route frame (the scenario and its world agree).
- **`terrain`**: requires `world`; prep writes the route's terrain sections (`world-pack --terrain`).
- **`placements`**: ships on landing areas, by the route's landing-area GUID. Each GUID must be a route landing area
  whose environment is in `environments`. The pose is the pad's, from the environment pack (`<mount>/<GUID>` Pad
  pose), never a coordinate in the definition. `vehicle` keeps its meaning (the scenario's player ship); every
  placement's vehicle is prepared like it.
- **Cargo.** A cargo setup's environment must be one of `environments` (it was: the one).

`FUCScenario` holds `TArray<FString> Environments`, `Start`, `World`, `bTerrain`, `Placements`. `Environment` stays as
an accessor for `Environments[Start]` for the readers listed in §1, so their behaviour is unchanged.

## 3. Prepared record, format 35

```json
{
  "format": 35,
  "environment_level": "<Environments[start]'s level>",
  "environment_pack_digest": "<its pack's digest>",
  "environments": [ { "source": "<socpak>", "level": "<level>", "pack": "<.ucpack>", "pack_digest": "<blake3>" } ],
  "vehicles": [ { "record": "<class>", "level": "<level>", "pack": "<.ucpack>", "pack_digest": "<blake3>" } ],
  "world": { "route": "World/phase1-route.json", "pack": "<.ucpack>", "pack_digest": "<blake3>" },
  "bundle": { "pack": "<.ucpack>", "digest": "<blake3>", "sections": 9 },
  "terrain_level": "<level>"
}
```

- `environment_level`, `vehicle_level` and their digests stay, naming the start environment and the player ship, so
  single-environment readers keep working; the lists are the whole.
- **`bundle`** is `sim-pack-merge` of the world pack (with terrain), every environment pack and every vehicle pack, in
  that order. Merge runs F3's cross-section checks (`check_bundle`), so a bundle that prep writes always derives its
  content frames.
- **Files.** Every pack lives under `Content/SCPrepared/<id>/` (`<level name>.ucpack`, `world.ucpack`,
  `bundle.ucpack`), not beside a level shared with another scenario. A level's own pack stays where it is today for
  the single-environment scenarios (no change to them).
- **`Problem`** gains, for each recorded pack: the file exists, its BLAKE3 trailer is valid (`SimPackDigest`) and equals
  the recorded digest. A format-34 record is stale (prep again), as any format change is.

## 4. Prep (PR 1)

In `SCPrepareCommandlet.cpp`, for a scenario with `world` or more than one environment:
1. **Each environment**: its level as today (`EnvironmentLevelPath`, kept if current unless `-Force`).
   - **Presentation.** `PrepareEnvironment` presents a hangar (floor at −5, hangar capacity). The station exterior is
     not a hangar: PR 1 records what each step does to it, and a step that does not apply is skipped by what the
     environment is (whether the socpak has a hangar capacity record, or a `LandingArea` the importer finds), never by
     its name. The investigation's result goes in the verification record.
   - **Level path.** `EnvironmentLevelPath` puts every environment under `/Game/SC/Hangars/Maps/`. Kept: the path is an
     identity used by caches, stamps and the traversal key, and moving it would invalidate every prepared hangar.
2. **Each vehicle** (the player ship and every placement's), once per class.
3. **Packs**: one `sim-pack` per environment and vehicle (as today, CLI), then `world-pack --route --terrain` when
   `terrain` is set, then `sim-pack-merge` into `bundle.ucpack`. Each output's digest is the CLI's last line,
   re-verified by `SimPackDigest`.
4. **Placements**: each landing area's pad is found in its environment pack by `<mount>/<GUID>` (the world section
   names the mount); a missing pad fails prep. Prep records nothing more for placements in PR 1: F7 reads the pad from
   the bundle.
5. **Record**: format 35 as §3.

**Cost.** Green Glade's exterior pack took about 3 minutes uncached (F3); its UE import is the largest environment yet
(193,889 objects in the pack). PR 1 records prep times per step, and whether the editor's memory holds the three
environments in one run; if not, prep releases each environment's level before the next (the `-Force` path already
imports one at a time).

## 5. The Hurston surface mesh (PR 2)

**What.** A presentation mesh of Hurston's elevation map around Lorville, so the approach (F7) and F9's views have
ground under the city. It is not collision: F7's approach clearance samples the `terrain` section through
`uc_rules::terrain`, never this mesh.

**Built in Rust**, from the `terrain` section alone (the scenario bundle's), by a CLI command:

```
scviewer terrain-mesh --pack <bundle.ucpack> --frame <city path> --texels <n> <out.glb>
```

- **Vertices.** For each texel within `n` columns and rows of the texel that contains the frame's origin direction
  (Lorville: (700, 313), `n` default 16), its centre direction (u, v at the texel centre, back through N7's projection
  and `K`), scaled to the reference radius plus the texel's exact height (`uc_rules::terrain::height_um`); rows clamp
  at the poles, columns wrap.
- **Frame.** Positions are moved from Hurston's body frame into the city frame through the world section's link (the
  inverse of the city's rigid link, F3 §6), so the mesh sits where the city environment does. In `f64`, metres, glTF
  Y-up as the environment exports are; the conversion is the same one environment exports use.
- **Triangles.** Two per texel quad, consistent winding (outward normal up in the city frame); per-vertex normals
  from the grid.
- **Sizes.** At `n` = 16, 33 × 33 vertices, about 165 km east–west by 100 km north–south near Lorville (N7: 5.03 km by
  3.07 km per texel).
- **Prep** imports the glTF as a static mesh into its own level, `terrain_level` in the record, placed at the city
  frame's origin. The level's stamp records the bundle digest it was built from.

**Tests.** The CLI command: vertex count, the centre vertex's height equals `height_um` of N7's centre sample (30,245
at Lorville: 866.341344 m above the reference sphere), a vertex at the seam and a clamped pole row on a synthetic
terrain, winding. The archive test (ignored): the mesh around Lorville from the phase 1 bundle, its centre vertex
within a texel of the city origin's direction.

## 6. Scenario `phase1_route`

`game/Config/Scenarios/phase1_route.json`: §2's example, with the C2 as the player ship (`vehicle`), `skin`
`default`, `player` `{ "camera": "first" }`, `start` 2 (the large station hangar, where the C2 starts), no cargo.
Prep writes every level and pack; the record lists them all.

## 7. Tests and verification

**PR 1:**
- Parser (`UCScenarioTests.cpp`): `environments` and `environment` both given refused; duplicate environments refused;
  `start` out of range refused; `terrain` without `world` refused; a placement whose landing area is not the route's,
  or whose environment is not listed, refused; a route frame binding an unlisted environment refused, and the
  reverse; the two existing scenarios parse to one environment, unchanged.
- Record: format 35 round trip; `Problem` reports a missing pack, a corrupted pack (trailer) and a digest mismatch.
- Prep (`-run=SCPrepare -Scenario=phase1_route`): every level, pack and the bundle written; the record lists three
  environments, two vehicles (C2, Golem), the world and the bundle, each digest re-verified; prep times and memory
  recorded. `scviewer sim-pack-merge` of the same packs gives the same bundle digest (prep's digest reproduced from
  the CLI).
- The existing scenarios prepare unchanged (`c2_hangar`: same levels, same pack digests as before).
- Game: `sim-tests.ps1 -Runs 2`, the scenario tests, and the game launched on `phase1_route` reaching Running in its
  start environment.

**PR 2:**
- The CLI command's unit tests (§5); the archive test; the terrain level prepared and loaded beside the city in the
  editor, screenshot in the verification record.

## 8. Out of scope

- Loading several environments at once, the session loading the bundle, Unreal's origin following the player (F9).
- Pad spawn, touchdown and clearance outcomes (F7): F10 provides the placements and the bundle.
- Packaging the scenario (owner's request only); `package_showcase.ps1` staging `.ucpack` files is noted for F9, which
  first needs them at runtime.
- Metre-scale terrain and collision from the mesh.
