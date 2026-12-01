# WP-F10 — Scenario and content

Phase 1, wave 1b (`docs/work-packages/WP-F0-phase1-plan.md`, row F10). Today a scenario is one environment and one
ship, and its prepared record holds one environment level and one pack digest each. F10 makes a scenario span the
route's environments:
- the Green Glade exterior;
- the Lorville XL top hangar (`Hangar_XLTop_Lorville`);
- the large station hangar (`Hangar_LargeFront_RestStop`);
- a Hurston surface mesh from the elevation map.

For F7's clearance test, F10 places the C2 in the two hangars, on their pads, and the Golem on Green Glade's gate pad.
Prep writes every level and pack, merges the scenario's simulation bundle with F3's world and terrain sections, and
records every level and pack digest in the prepared record. **Acceptance (F0):** "Prep writes every level and pack;
their digests recorded in the scenario's prepared record."

The game's session does not load the bundle yet, and the game loads one environment at a time: both are F9's (F0 row
F9, `WP-F1-entity-registry.md` §6). F10's record and bundle are what F9 and F7 read.

Sources: the survey of the scenario pipeline (§1, from the code at `8ffa0b0`), F3's route
(`game/Config/World/phase1-route.json`), `docs/pu/simulation-pack.md`, `docs/pu/planet-data.md` (N7).

## Deliverables, in order

1. **PR 1 — multi-environment scenarios.** Definition v2, record format 35 with level and pack digests, prep of every
   environment, vehicle, the world, terrain and the merged bundle, `Problem`'s two depths, every single-environment
   reader updated or declared start-only, the `phase1_route` scenario.
2. **PR 2 — the Hurston surface mesh.** A presentation mesh built in Rust from the bundle's world and terrain
   sections, placed in a frame the scenario names, prepared as its own level.

## 1. What exists (from the code)

- **Definition.** `FUCScenario` (`game/Source/UnrealCitizen/Public/UCScenario.h:8-45`, parser
  `Private/UCScenario.cpp:41-156`): one `environment` (a `.socpak`, or absent: the viewer map's own hangar, or space for
  a cargo setup), one `vehicle`, `skin`, `player` (with `player.start`, held in `FUCScenario::Start`), `cargo`,
  `music`. A cargo setup's environment must equal the scenario's (`UCScenario.cpp:149`).
- **Prepared record.** `Content/SCPrepared/<id>.json`, `FUCPrepared` (`UCScenario.h:48-169`), format 34. One
  `environment_level`, `vehicle_level`, `vehicle_pack_digest`, `environment_pack_digest`; player, cargo, music,
  traversal, the definition copies. `Problem` (`UCScenario.cpp:433-518`) checks levels and stamps, not packs. Level
  stamps (`<level>.cookformat`: format, archive build, a random save GUID, `SCPrepareCommandlet.cpp:216-235`) use the
  same `FormatVersion`.
- **Prep** (`SCPrepareCommandlet.cpp:809-973`): at most one environment level (`PrepareEnvironment` imports, presents
  the environment with rigs `open` and `PlaceOnFloor` at −5, which adds a translation found from the ship bay or a floor
  trace, `SCEnvironment.cpp:196-237`, and records hangar capacity), one vehicle, player, cargo, music, traversal, then
  one pack per source by running the CLI (`sim-pack`), moved beside its level. It never runs `world-pack` or
  `sim-pack-merge`.
- **Runtime.** `UUCScenarioSubsystem` re-parses the record's definition copy (no `game/Config` in a packaged game) and
  loads one environment through `USCViewerSubsystem::SetEnvironment`; one vehicle. The sim session uses toy content.
- **Readers of one environment:** the traversal clip key; the RPC snapshot; `scripts/contact_gate.ps1` (derives pack
  file names from level paths); `SCCargoScenarioApply.cpp`; `game/scripts/package_showcase.ps1` (cooks the singular
  levels; stages `SCPrepared`, not `.ucpack` files); the scenario tests.
- **Terrain geometry.** None (the walk spike's synthetic terrain is a test fixture).

## 2. Scenario definition, version 2

A definition keeps every field it has. New fields:

```json
{
  "environments": [
    "Data/ObjectContainers/PU/loc/mod/stanton/station/ser/reststop_ext/rs_ext_hur-l1.socpak",
    "Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_xltop_001_lorville.socpak",
    "Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_lrgfrnt_001_rest_occu.socpak"
  ],
  "start_environment": 2,
  "world": "World/phase1-route.json",
  "terrain_mesh": { "frame": ["OOC_Stanton", "OOC_Stanton_1_Hurston", "ObjectContainer_Lorville_City"], "texels": 16 },
  "placements": [
    { "vehicle": "CRUS_Starlifter_C2", "landing_area": "4cb68bf3-6880-25e8-97ab-1cdc2d3404bf", "pilot": true },
    { "vehicle": "CRUS_Starlifter_C2", "landing_area": "49ea16e7-82ef-cbb7-ef8d-e8e70507e488" },
    { "vehicle": "DRAK_Golem", "landing_area": "46d590e9-f0bf-7437-7d9d-5db8525235b6" }
  ]
}
```

**Types and absence.** Strict JSON types; an unknown field is refused, as today.
- **`environment`** (string) and **`environments`** (array of strings) are exclusive. Neither: no environment, as
  today (the viewer map's hangar, or space). `environment` is a one-item list. Items are unique under F3's
  `same_container` comparison.
- **`start_environment`** (integer, new; distinct from `player.start`, which keeps `FUCScenario::Start`): the index
  the game loads. Default 0 with a non-empty list; refused without one, or out of range.
  `FUCScenario::Environment` stays, defined as `Environments[StartEnvironment]` or empty, so the start-only readers of
  §5 keep their behaviour.
- **`world`** (string, a route file under `game/Config/`). Checked at source load and prep (never at runtime, §4):
  every environment a route frame binds is in `environments`, and every listed environment is bound by a route frame.
- **`terrain_mesh`** (object, requires `world`): `frame`, a kept frame's path below the system root, whose ancestors
  include a body frame with a route `terrain` entry; `texels`, an integer 1 to 64. Prep then writes the route's terrain
  sections and the mesh (§6). The body is found by walking the world section's parents from `frame`, never by name.
- **`placements`** (array, requires `world`): each `{vehicle, landing_area, pilot?}`. The landing area is a route
  landing-area GUID whose environment is listed. **Rules:** a landing area at most once; a vehicle class any number of
  times (two placements are two ships); exactly one `pilot: true` when `placements` is given, and its `vehicle` must
  equal the scenario's `vehicle` (the player ship is that placement, never an extra ship). `pilot` placements are only
  meaningful in the start environment: the pilot's landing area must be in `environments[start_environment]`.
- **`cargo`.** A cargo setup must match the **loaded** environment, `environments[start_environment]` (as today with
  the one).

## 3. Prepared record, format 35

```json
{
  "format": 35,
  "environment_level": "<environments[start].level>",
  "environment_pack_digest": "<environments[start].pack_digest>",
  "vehicle_level": "<the pilot ship's level>",
  "vehicle_pack_digest": "<its pack digest>",
  "environments": [
    { "source": "<socpak>", "level": "<level>", "level_digest": "<blake3>", "pack": "<file>", "pack_digest": "<blake3>",
      "presentation": { "offset_cm": [0.0, 0.0, 0.0], "rigs": "open", "ship_bay": "<part name or empty>" } }
  ],
  "vehicles": [ { "record": "<class>", "level": "<level>", "level_digest": "<blake3>", "pack": "<file>", "pack_digest": "<blake3>" } ],
  "world": { "route": "World/phase1-route.json", "route_digest": "<blake3 of the route file>", "pack": "<file>", "pack_digest": "<blake3>" },
  "bundle": { "pack": "<file>", "digest": "<blake3>", "inputs": ["<pack digest>", "…"] },
  "placements": [ { "id": 0, "vehicle": "<class>", "vehicle_index": 1, "landing_area": "<guid>", "environment_index": 2, "pad": "<mount>/<guid>", "pilot": true } ],
  "terrain_level": { "level": "<level>", "level_digest": "<blake3>", "frame": ["…"], "mesh_digest": "<blake3 of the glb>" }
}
```

**Required sets** (derived from the record's definition copy, so they hold without `game/Config`):
- `environments`: exactly the definition's list, in order, one entry each.
- `vehicles`: the scenario's `vehicle` first, then each placement's vehicle in definition order, deduplicated by exact
  class name (DataCore record names are case-sensitive identities). One entry each, in that order.
- `world` and `bundle`: present exactly when `world` is set. `terrain_level` exactly when `terrain_mesh` is set.
- `placements`: one per definition placement, in order; `id` is its index; `vehicle_index` and `environment_index`
  point into the lists; `pad` is the world section's `<mount>/<guid>`.
- The singular fields equal the start environment's and the pilot ship's entries (or, without `vehicles` lists in a
  scenario with no placements, the scenario vehicle's).

**Level digest.** BLAKE3 over a canonical listing: for the level package and every package it depends on under
`/Game/SC/` (the asset registry's hard and soft package dependencies, recursively), sorted by package name, one line
`<package name> <BLAKE3 of its .umap/.uasset file>`. Prep computes it after the level is saved; it identifies the
level's content as saved, so replacing the level or any asset it uses changes it. (Saves are not bit-reproducible:
the save GUID and editor metadata change, so the digest is an integrity identity, not a reproducibility one; packs
are reproducible, §4.) A level shared with another scenario is re-hashed by that scenario's prep: if a later prep
replaces it, the earlier record's `level_digest` no longer matches and its deep `Problem` reports it stale.

**Bundle.** `inputs` lists the pack digests in merge order: the world pack, each environment pack (list order), each
vehicle pack (list order). The bundle is `sim-pack-merge` of exactly those files; merge runs F3's cross-section checks
(`check_bundle`), so a recorded bundle always derives its content frames.

**Files.** A format-35 scenario's packs live under `Content/SCPrepared/<id>/` (`env-<i>.ucpack`, `vehicle-<i>.ucpack`,
`world.ucpack`, `bundle.ucpack`; `pack` fields are paths relative to `Content/`). Single-environment scenarios keep
their packs beside their levels, recorded by path in the same lists, so every reader resolves a pack from the record,
never by deriving a file name.

**Formats.** The record format becomes 35; level stamps keep their own format, split from the record's
(`FUCPrepared::StampFormat` stays 34), because a level's content does not change with the record's schema. So
existing levels are reused; only the records are rewritten.

## 4. Verification depths

- **`Problem(Shallow)`**, at runtime (packaged or editor): the record's format, the required sets and cardinalities,
  the singular fields consistent with the lists, every index in range, every level present (as today). It reads no
  pack and no `game/Config` file: packs are not staged in a packaged game until F9 loads them, and the definition copy
  carries every binding.
- **`Problem(Deep)`**, in `-run=SCPrepare -Check` (which `package_showcase.ps1` already runs before cooking), at the
  end of prep, and in the editor's scenario tests:
  - every pack file exists, its BLAKE3 trailer is valid (`SimPackDigest`), and it equals the recorded digest;
  - every level digest recomputed equals the record;
  - the bundle's sections are byte-for-byte the concatenation of its inputs' sections, in order (the wire is
    `magic, bincode(Vec<{kind u32, schema u32, id string, payload bytes}>), BLAKE3`, fixint little endian, read in C++);
    an input not in `inputs`, a missing one, or another order fails;
  - with `world`: the route file's BLAKE3 equals `route_digest` (an edited route makes the record stale), and the
    source checks of §2 hold;
  - the definition and cargo copies equal the source files (as today).
- **Packaging.** `package_showcase.ps1` cooks every environment level and the terrain level of a format-35 record, not
  only the singular ones; it stages no `.ucpack` (F9 adds that with loading). Its `-Check` run gives the packaged build
  the same integrity guarantee the deep check gives prep.

## 5. Readers

| Reader | F10 behaviour |
|---|---|
| `UUCScenarioSubsystem` (load, start, cargo) | Start-only: loads `environment_level`, the pilot ship; no change |
| Traversal clips (body \| vehicle \| environment key) | Start-only: the start environment and the pilot ship |
| `SCCargoScenarioApply.cpp` | Start-only: the loaded environment |
| RPC snapshot (`UCRpcRoutes.cpp:305`) | Keeps `environment_level`; adds `environments` (levels) and `bundle` (digest) |
| `scripts/contact_gate.ps1` | Reads the start environment's and the pilot vehicle's `pack` paths from the record (no derived names) |
| `game/scripts/package_showcase.ps1` | Cooks every level of the record (§4) |
| Scenario tests | Cover both record shapes (§8) |

## 6. Prep (PR 1)

For each step, outputs are written to a temporary name and moved into place; the record is written last, so a failed
prep leaves the previous record (which its deep check then reports stale where outputs changed). Order:

1. **Each environment**, list order: its level (`EnvironmentLevelPath`, reused if its stamp is current unless
   `-Force`). **Presentation** is unchanged (rigs `open`, `PlaceOnFloor` at −5) and is recorded: `offset_cm` is the
   translation `PlaceOnFloor` added (the environment actor's saved location; it was imported at the origin),
   `ship_bay` the bay part it used (empty for the floor trace). The authored frame is the level's frame minus
   `offset_cm`; F9 places an environment at its world frame through that inverse. Hangar capacity is recorded when
   `PlaceOnFloor` found a ship bay (the data's own evidence of a hangar), and not otherwise. The station exterior's
   result (which branch, which offset) is recorded in the verification record.
   **Alignment witness:** for each environment, one pad of its pack, mapped from pack millimetres to the level by the
   contact gate's mapping (`UCContactGateTests.cpp:658-663`) and `offset_cm`, lands on the imported placement of the
   same `EntityCryGUID` in the level, within 1 cm.
2. **Each vehicle**, in record order, once per class (as today).
3. **Packs**, in the record's order: `sim-pack` per environment and vehicle (cached as today: reused when its level
   was reused and its file's digest still verifies), then `world-pack --route` (`--terrain` with `terrain_mesh`), then
   `sim-pack-merge` into `bundle.ucpack`. Digests from the CLI's last line, re-verified.
4. **Placements**: each pad is found once as a `Pad` pose in its environment pack (the bundle check already requires
   it); the record's `placements` are written from the definition, the world section and the packs. F10 computes no
   ship pose: F7 owns the spawn on a pad (the resting pose from the vehicle's gear supports).
5. **Terrain level** (PR 2, §7).
6. **Level digests**, then **`Problem(Deep)`**, then the record.

**Resources.** Prep logs wall time and peak working set per step, for the editor and for each CLI child (the merge
reads all inputs: about 420 MB for this scenario). If the editor cannot hold the three environments in one run, prep
saves and unloads each environment level before the next. The cost of Green Glade's exterior (the largest yet:
193,889 objects in its pack, about 3 minutes uncached for its pack) is recorded.

## 7. The Hurston surface mesh (PR 2)

A presentation mesh of the elevation map around a frame, so F7's approach and F9's views have ground under the city.
**Not collision:** F7's clearance samples the `terrain` section through `uc_rules::terrain`; nothing reads this mesh's
geometry for a rule.

**The command** (Rust, archive-free):

```
scviewer terrain-mesh --pack <bundle.ucpack> --frame <path> --texels <n> <out.glb>
```

- **Resolution.** `frame` must be a world-section frame; its parent chain must reach exactly one `Body` frame with a
  `terrain` section; the body's `terrain_radius_um` comes from its world `Body` record. Missing, ambiguous or
  non-body ancestry is refused.
- **Centre.** The texel containing the direction of the frame's origin in the body frame
  (`uc_rules::terrain::texel`).
- **Vertices.** For each texel `(c, r)` with `|c − c₀| ≤ n`, `|r − r₀| ≤ n`: if any row leaves `[0, H)`, the command
  refuses (the window must not reach a pole; Lorville's is rows 297–329 of 1024). Columns wrap modulo `W`, and the
  grid is contiguous across the seam (longitude unwrapped). With `u = (c + ½)/W`, `v = (r + ½)/H`:
  `λ = 2πu`, `φ = π(½ − v)`, Cry direction `d = (cos φ cos λ, cos φ sin λ, sin φ)` (the exact inverse of §3's
  projection at the texel centre), pack direction `K d = (d_y, d_x, d_z)`, point `p_body = (R + h) · K d` metres, `h`
  from `height_um` of the texel's sample.
- **Into the frame.** Compose the world links from the body down to `frame` (each `p_parent = T + R(q) p_child`, F3
  §6), as `f64` from the exact `i64` translations and the canonical quaternions; `p_frame = R_totalᵀ (p_body −
  T_total)`, subtracting in `f64` before rotating, so vertices are small numbers near the frame origin.
- **To glTF.** Pack metres to glTF by the same matrix the environment exporter uses for its glb (named in PR 2 from
  the exporter's code, with a witness: an environment pad's pack pose and its glb node agree), then `f32`.
  **Precision:** within ±200 km of the origin, `f32` keeps 1.6 cm; the patch edge at `n` = 16 is about 85 km.
- **Triangles.** Two per quad, diagonal from `(c, r)` to `(c+1, r+1)`, wound counter-clockwise seen from outside the
  body (outward normal); per-vertex normals averaged from adjacent faces.
- **Prep** imports the glb as a static mesh into its own level, records `terrain_level` (with its level digest, the
  frame and the glb's digest). F9 places it at the frame's position, like an environment.

**Tests.** Unit: a synthetic world and terrain with a rotated frame: vertices equal an independent computation within
1 µm (`f64`); the window across the seam is contiguous; a window that would reach a pole is refused; winding and
normals outward; a frame without a body ancestor, or with no terrain, refused. Archive (ignored): Lorville from the
phase 1 bundle: 33 × 33 vertices; the centre vertex is the texel (700, 313) at 866.341344 m above the 1,000 km sphere
(its distance from the body centre, recomputed); the city origin lies within one texel's footprint of it.
**Editor check:** the terrain level loaded with the Lorville XL hangar level placed through the world links (the
hangar's link from the city, composed by the command's library and the hangar's `offset_cm`), screenshot in the
verification record.

## 8. Tests and verification

**PR 1:**
- **Parser** (`UCScenarioTests.cpp`): `environments` with `environment` refused; duplicate environments refused;
  `start_environment` out of range, or without environments, refused; `player.start` unchanged; `terrain_mesh` or
  `placements` without `world` refused; a placement whose landing area is not the route's, or whose environment is not
  listed, refused; a landing area twice refused; zero or two pilots refused; a pilot that is not the scenario vehicle,
  or not in the start environment, refused; a route frame binding an unlisted environment refused, and the reverse; a
  cargo setup for a listed but unloaded environment refused; both existing scenarios parse to their one environment
  (or none).
- **Record:** format 35 round trip; `Problem(Shallow)` refuses an omitted, extra or reordered environment or vehicle,
  a singular field inconsistent with its list, an index out of range, a missing level, all with `game/Config`
  unavailable; `Problem(Deep)` refuses a missing pack, a corrupt trailer, a valid pack substituted for another, a
  changed route file, a replaced level (digest), a bundle with an input dropped, added or reordered.
- **Prep** (`-run=SCPrepare -Scenario=phase1_route`): every level and pack written, the record complete, the deep check
  passing; per-step times and peak memory recorded. **Reproducibility:** a second prep from clean outputs gives equal
  pack and bundle digests (levels' digests differ only by the save GUID's packages, recorded); the CLI's own
  `sim-pack-merge` of the recorded inputs gives the recorded bundle digest.
- **Existing scenarios:** `c2_hangar` and `golem_showcase` re-prepared to format 35: their levels reused (stamp format
  34 unchanged), their pack digests unchanged.
- **Readers:** the contact gate run on `c2_hangar`'s new record; `package_showcase.ps1 -WhatIf`-style level listing on
  both records (no packaging run); the RPC snapshot; traversal and cargo on `c2_hangar` unchanged.
- **Game:** `sim-tests.ps1 -Runs 2`, the scenario tests, and the game launched on `phase1_route` reaching Running in
  the large station hangar with the C2.

**PR 2:** §7's tests; the terrain level prepared and the editor check.

## 9. Out of scope

- Loading several environments at once, the session loading the bundle, Unreal's origin following the player, staging
  packs for packaged builds (F9).
- Pad spawn, the resting pose, touchdown and clearance (F7): F10 provides the placements and the bundle.
- Packaging the scenario (the owner's request only).
- Metre-scale terrain, and collision from the mesh.

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f10-brief-terra.md`) | 11 | Revised: exact required sets and `Problem`'s two depths; level digests over the level and its dependencies; packaged runtime reads no pack; the presentation offset recorded with an alignment witness; the mesh resolved from the world section and a named frame; placements recorded with ids and a pilot; `start_environment`; the readers table; the mesh equations, frame composition and precision; ordering, reproducibility, atomic outputs and resources |
