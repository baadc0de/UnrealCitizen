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
   environment, vehicle, the world and the merged bundle, `Problem`'s two depths, every single-environment reader
   updated or declared start-only, the `phase1_route` scenario **without** `terrain_mesh` (its bundle carries no
   terrain section yet). PR 1's acceptance is that scenario prepared and deep-checked.
2. **PR 2 — the Hurston surface mesh.** `terrain_mesh` in the definition and `terrain_level` in the record (both
   introduced here, so PR 1's records never carry them), the `terrain-mesh` command, the terrain level; `phase1_route`
   gains `terrain_mesh`, its bundle the terrain section. PR 2's acceptance is the same scenario re-prepared and
   deep-checked with the terrain.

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
  "terrain_mesh": {
    "frame": [
      { "kind": "Container", "name": "OOC_Stanton", "occurrence": 0 },
      { "kind": "Container", "name": "OOC_Stanton_1_Hurston", "occurrence": 0 },
      { "kind": "Container", "name": "ObjectContainer_Lorville_City", "occurrence": 0 }
    ],
    "texels": 16
  },
  "placements": [
    { "vehicle": "CRUS_Starlifter_C2", "landing_area": "4cb68bf3-6880-25e8-97ab-1cdc2d3404bf", "pilot": true },
    { "vehicle": "CRUS_Starlifter_C2", "landing_area": "49ea16e7-82ef-cbb7-ef8d-e8e70507e488" },
    { "vehicle": "DRAK_Golem", "landing_area": "46d590e9-f0bf-7437-7d9d-5db8525235b6" }
  ]
}
```

**Version.** There is no version field. A definition is version 2 when it uses any new field (`environments`,
`start_environment`, `world`, `terrain_mesh`, `placements`, `valley`); otherwise it is read exactly as today. Existing
definitions are unversioned and keep their meaning (tests parse both existing files to today's values).

**Types and absence.** Strict JSON types. Top-level unknown fields stay tolerated as today (`FUCScenario::Parse`
does not refuse them, and F10 does not change that); inside the new objects (`terrain_mesh`, each placement) an
unknown key is refused.
- **`environment`** (string) and **`environments`** (array of strings) are exclusive. Neither: no environment, as
  today (the viewer map's hangar, or space). `environment` is a one-item list. Items are unique under F3's
  `same_container` comparison.
- **`start_environment`** (integer, new; distinct from `player.start`, which keeps `FUCScenario::Start`): the index
  the game loads. Default 0 with a non-empty list; refused without one, or out of range.
  `FUCScenario::Environment` stays, defined as `Environments[StartEnvironment]` or empty, so the start-only readers of
  §5 keep their behaviour.
- **`world`** (string, a route file under `game/Config/`). Checked at source load and prep (never at runtime, §4):
  every environment a route frame binds is in `environments`, and every listed environment is bound by a route frame.
- **`terrain_mesh`** (object, requires `world`; PR 2): `frame`, a kept frame's path below the system root as
  structured segments (`kind`, `name`, `occurrence`, the route file's own form, compared segment by segment), whose
  ancestors include a body frame with a route `terrain` entry; `texels`, an integer 1 to 64. Prep then writes the route's terrain
  sections and the mesh (§6). The body is found by walking the world section's parents from `frame`, never by name.
- **`placements`** (array, requires `world`): each `{vehicle, landing_area, pilot?}`. The landing area is a route
  landing-area GUID whose environment is listed. **Rules:** a landing area at most once; a vehicle class any number of
  times (two placements are two ships); exactly one `pilot: true` when `placements` is given, and its `vehicle` must
  equal the scenario's `vehicle` (the player ship is that placement, never an extra ship). `pilot` placements are only
  meaningful in the start environment: the pilot's landing area must be in `environments[start_environment]`.
- **`cargo`.** A cargo setup must match the **loaded** environment, `environments[start_environment]` (as today with
  the one).

**Amended by WP-W6 (its S1 and S5): a generated valley.** **`valley`** (object): the scenario's one environment, made
at prep instead of read from an object container. It excludes `environment`, `environments` and `world` (and so
`placements` and `terrain_mesh`). All ten values are required, and an unknown key is refused: `body` (string, the
`.socpak` of the body whose soils, plants and rocks are used); whole numbers: `seed` and `geology` from 0; `soil` and
`region` 0 to 63; `height_mm` and `temperature_mc` (0.001 °C); `rain_mm` and `soil_mm` from 0; `season_ppm` 0 to
1,000,000. The numbers fit 32 bits with a sign.
- The record's `environments` is one entry with the source `<scenario id>.valley`, which is also the id of its pack's
  sections; its level is `EnvironmentLevelPath` of that source. `scenario-verify` requires exactly this entry.
- Prep runs `scviewer kit` (the only one of the two that reads the archive) and `scviewer valley` on every run, into
  `out/valley/<scenario id>/`; the pack that `valley` writes takes the place of the environment's `sim-pack`. The level
  is made again when its stamp differs. The stamp has four more lines: `key=`, `kit=`, `writer=` (the BLAKE3 of
  `key.json`, `kit.json` and the writer) and `pack=` (the pack's digest).
- The deep check compares them with the definition's `valley`, the record's pack and `provenance.writer`, and the writer
  that would run now with `provenance.writer`, as for the terrain level (§4).

**Amended by WP-F8 PR 2 (#107; WP-F8 §8): the player's start.** Three fields of the definition's `player` object
(`FUCScenario::Parse`, `game/Source/UnrealCitizen/Private/UCScenario.cpp`):
- **`start_seat`** (string): the full pose id of a pilot seat of the primary vehicle (`vehicles[0]`; the pilot
  placement's where there are placements). **Every first-person scenario names one**; a first-person definition
  without it is refused at source load.
- **`start_mode`** (string, needs `start_seat`): `"seated"` (the default) or `"standing"`. **As merged it decides
  what prep records**, not where the game puts the player: prep validates the seat and writes the mode into
  `player_start`, and for `"standing"` derives and records the pose at the seat's exit end. Runtime placement from it
  is pending (WP-F8 PR 4, after WP-F9): the game's start still follows `player.start` and the teleport destinations
  (`UUCScenarioSubsystem::StepStart`).
- **`exit_witness`** (boolean; `true` requires `start_seat`): `true` makes prep derive and record the exit end's pose for a
  seated start too. `true` is refused with a standing start (which derives its exit anyway); an explicit `false` is
  accepted with either mode.

The definitions as merged: `phase1_route` is the flight scenario (the Golem as `vehicle` and its only placement, the
pilot, `start_environment` 0, Lorville's pad free); the example above, with the C2 as pilot in environment 2 and three
placements, is `phase1_clearance`; `golem_showcase` and `c2_hangar` name their seats (`c2_hangar` with
`exit_witness`).

## 3. Prepared record, format 35

```json
{
  "format": 35,
  "environment_level": "<environments[start].level>",
  "environment_pack_digest": "<environments[start].pack_digest>",
  "vehicle_level": "<the pilot ship's level>",
  "vehicle_pack_digest": "<its pack digest>",
  "environments": [
    { "source": "<socpak>", "level": "<level>", "pack": "<file>", "pack_digest": "<blake3>",
      "presentation": { "level_from_authored": { "translation_cm": [0.0, 0.0, 0.0] }, "rigs": "open", "ship_bay": "<part name or empty>" } }
  ],
  "vehicles": [ { "record": "<class>", "paint_key": "<resolved variant key, empty for default>", "level": "<level>", "pack": "<file>", "pack_digest": "<blake3>" } ],
  "world": { "route": "World/phase1-route.json", "route_digest": "<blake3 of the route file>", "pack": "<file>", "pack_digest": "<blake3>" },
  "bundle": { "pack": "<file>", "digest": "<blake3>", "inputs": ["<pack digest>", "…"] },
  "placements": [ { "id": 0, "vehicle": "<class>", "vehicle_index": 0, "landing_area": "<guid>", "environment": "<socpak>", "environment_index": 2, "pad": "<mount>/<guid>", "pilot": true } ],
  "level_digests": { "<every level the record names>": "<blake3>" },
  "provenance": { "archive": "<build>", "writer": "<BLAKE3 of the scviewer executable prep ran>", "stamp_format": 36 },
  "terrain_level": { "level": "<level>", "frame": ["…"], "mesh_digest": "<blake3 of the glb>" }
}
```

(`terrain_level` exists from PR 2 on.)

**Required sets** (derived from the record's definition copy, so they hold without `game/Config`):
- `environments`: exactly the definition's list, in order, one entry each; each entry's `level` is
  `EnvironmentLevelPath` of its `source` (a pure function of the source string), so two entries' levels cannot be
  swapped while still verifying, and the level the startup streams is the one verified.
- `vehicles`: the scenario's `vehicle` first, then each placement's vehicle in definition order, deduplicated by
  the resolved class. `record` is the archive-spelled **bare class name** (the DataCore record's name without its
  `EntityClassDefinition.` qualifier, as `__record_name` gives it); definition references (`vehicle`, each
  placement's `vehicle`) are compared with it **case-insensitively**, everywhere (shallow, deep, Rust). So
  `crus_starlifter_c2` and `CRUS_Starlifter_C2` are one vehicle entry. One entry each, in that order. Each entry's
  `level` is `ShipLevelPath` of its class and its **resolved variant key** `paint_key` (recorded in the entry; empty
  for the default paint). Prep resolves the selector (the scenario's `skin`, an index or a name substring,
  `UCScenario.h:16`, for the pilot's class; `default` for every other class) to the key `SCPrepareCommandlet.cpp:62`
  builds from the manifest (palette id, subgeometry tag, display name). Shallow verification derives the level from
  class and key, with no manifest; deep verification resolves the selector again and compares keys. So a vehicle
  entry cannot name another ship's level, or another paint of the same ship, while verifying, and packaging cooks
  every ship's map.
- **Section ids.** An environment pack is written with the route's exact environment id (the string the world section
  names), not the definition's spelling, so a spelling that `same_container` accepts still merges; without `world`,
  with the definition's source. A vehicle pack's `vehicle`, `flight` and (from WP-F6 PR 1) `quantum` sections are named by the bare class name
  (the existing scenarios already use the archive's spelling, so their pack digests do not change).
- `world` and `bundle`: present exactly when `world` is set. `terrain_level` exactly when `terrain_mesh` is set.
- `placements`: one per definition placement, in order; `id` is its index; `vehicle`, `landing_area` and `pilot`
  equal the definition's (the vehicle case-insensitively); `vehicles[vehicle_index].record` equals `vehicle`
  case-insensitively; `environments[environment_index].source`
  equals `environment` (`same_container`); `pad` ends in `/<landing_area>`. These record-internal checks are shallow.
  The record alone cannot show which environment and mount a landing area has: a coordinated change of `environment`,
  `environment_index` and `pad`'s mount is consistent with the definition. So the **deep** check is authoritative for
  them: the landing-area GUID names exactly one world landing area, whose environment id is
  `environments[environment_index]`'s section id and whose pad id is `pad`, and that pad is one `Pad` pose of that
  environment's section.
- `level_digests`: exactly the set of levels the record names anywhere (environments, vehicles, `vehicle_level`,
  `environment_level`, `player_level`, cargo and obstacle levels, `terrain_level`), each once, shared levels included.
- `player_level` equals the parsed definition's `PlayerLevel()` (`UCScenario.cpp:158`), and `traversal_clips` equals
  the path derived from that player level, the pilot's vehicle level and the start environment
  (`TraversalClipsPath`, `SCPrepareCommandlet.cpp:941`; its stamp's source ids are `TraversalSources`,
  `UCScenario.cpp:258`); both shallow, so another scenario's body cannot be substituted with its
  own valid digest.
- `provenance`: the archive build (as `archive` today), the pack writer's identity and the level stamp format. The
  writer is the BLAKE3 of the `scviewer` executable prep actually ran (prep builds it once, then invokes that file
  for every pack; `-SimPackCli` names it directly), so a rebuilt writer is a different identity whatever its version
  string says.
- The singular fields equal the start environment's and the pilot ship's entries (or, without placements, the
  scenario vehicle's, `vehicles[0]`).

**Level digest.** BLAKE3 over a canonical listing: for the level package and every package it depends on under
`/Game/SC/` (the asset registry's hard and soft package dependencies, recursively), sorted by package name, one line
`<package name> <BLAKE3 of its .umap/.uasset file>`; then every loose file prep wrote for the level (its `SCAudio`
directory, `audio.json` and the impulse responses `Finish` stages, `SCPrepareAudio.cpp:49`), sorted by path
relative to `Content/`, one line `<path> <BLAKE3>`. **Encoding:** UTF-8 without a byte-order mark, forward slashes,
lowercase hex, one space, each line ended by LF (also the last); names sorted by ordinal byte order. Prep computes it
after the level is saved; it identifies the
level's content as saved, so replacing the level or any asset it uses changes it. (Saves are not bit-reproducible:
the save GUID and editor metadata change, so the digest is an integrity identity, not a reproducibility one; packs
are reproducible, §4.) A level shared with another scenario is re-hashed by that scenario's prep: if a later prep
replaces it, the earlier record's `level_digest` no longer matches and its deep `Problem` reports it stale.

**Pack digest.** A pack's digest is its BLAKE3 trailer: the hash of the bytes **before** the trailing 32 bytes, as
`Bundle::decode` computes it and the CLI prints it (`UCScenario.cpp:227` reads it the same way), never the hash of
the whole file.

**Bundle.** `inputs` lists the pack digests in merge order: the world pack, each environment pack (list order), each
vehicle pack (list order). The bundle is `sim-pack-merge` of exactly those files; merge runs F3's cross-section checks
(`check_bundle`), so a recorded bundle always derives its content frames.

**Files.** A format-35 scenario's packs live under `Content/SCPacks/<id>/` (`env-<i>.ucpack`, `vehicle-<i>.ucpack`,
`world.ucpack`, `bundle.ucpack`; `pack` fields are paths relative to `Content/`). Not under `SCPrepared`, which
`game/Config/DefaultGame.ini` stages as UFS: `SCPacks` is not staged, and loose files under `Content/` are not cooked,
so a packaged build carries no pack until F9 adds their staging. **Every** format-35 scenario keeps its packs there,
single-environment ones included: two scenarios that share a level (definitions differing only in a source's case,
say) then never overwrite each other's pack, whose section id keeps each definition's spelling. Every reader resolves
a pack from the record, never by deriving a file name; the old packs beside levels are no longer written. Each
recorded `pack` path must be exactly the one its place determines, `SCPacks/<id>/env-<i>.ucpack`,
`vehicle-<i>.ucpack`, `world.ucpack` or `bundle.ucpack` for this scenario's id and that list index (checked shallowly
and by `scenario-verify`), so a record cannot verify against another scenario's byte-identical copy. The record's
embedded `scenario` must equal the requested id (`FUCPrepared::Load(Id)` today accepts whatever id the file holds)
before any path is checked, and `scenario-verify` takes the expected id explicitly (`--scenario <id>`), so a whole
record copied from another scenario with an identical definition is refused too.

**Format 36** (WP-K4): a cargo setup's `tractor_record` is required, and `cargo_fx` is by the surface group of the
setup's boxes. The rest of this section is as written for format 35.

**Amended by WP-F8 PR 1 and PR 2 (#106, #107) and WP-F10 PR 2 (#99): fields the record gained at format 35.**
- `terrain_level` (#99), as above.
- `actor { pack, pack_digest }` (`SCPacks/<id>/actor.ucpack`) and a `bundle` in **every** record, worldless ones
  included (#106; §4).
- `player_start` (#107), exactly when the definition names `player.start_seat`:
  `{ "vehicle_index": 0, "seat": "<the definition's start_seat>", "mode": "seated" | "standing", "feet_mm": [x, y, z],
  "facing_udeg": <0 … 359,999,999> }`. `feet_mm` (whole millimetres in the ship frame, within 2²²) and `facing_udeg`
  are present together, exactly for a standing start or a seated start with `exit_witness`; they are the exit end's
  grounded, clear pose on the vehicle's own deck, derived by `scviewer scenario-start`. `Problem(Shallow)` requires
  the entry and compares the seat; the deep check re-derives it through `scenario-verify`.
- A vehicle pack holds a `landing` section (#111; §4).

None of these changed `RecordFormat`; the rule from here on is below.

**Formats.** The record format becomes 35. Level stamps keep their own format, split from the record's
(`FUCPrepared::StampFormat` stays 34, `RecordFormat` becomes 35), because a level's content does not change with the
record's schema: existing levels are reused, and only the records are rewritten. Every stamp reader
(`IsLevelCurrent`, `package_showcase.ps1`) compares stamps with `StampFormat`. (`StampFormat` has
moved on by itself since: 35 with WP-U6, 36 with the exporter's stand-in image. Its history is the constant's comment.)

**When `RecordFormat` moves** (written and accepted by the owner 2026-12-04: no rule was
written before, and the additions listed above were made at 35). `RecordFormat` moves in any PR that adds a field
`Problem(Shallow)` requires, or changes the meaning of an existing field, so that an older record is refused by its
format ("was prepared with format n, the game reads m") before any content check. A change of pack content that the
bundle digest already covers (a new required section in a pack) does not move it. Until the next such PR, a
format-35 record written before #106 or #107 is refused by the first content check that fails (no `actor`, no
`bundle`, no `player_start`), not by its format; that PR moves the format to 36 and lists 35's later additions in the
constant's comment. (WP-K4 was that PR: format 36.) `StampFormat` moves when the level writer changes ("Currency and provenance" below).

**Archive.** Prep resolves the archive once: the path the Rust session actually opened (`Session::p4k_path()`,
`crates/scviewer-core/src/lib.rs:139`), returned through a new FFI call, so auto-discovery (an empty `ArchivePath` in
the viewer, `SCViewerSubsystem.cpp:342`) gives a concrete path too. Prep passes it as `--p4k` to every
archive-reading CLI child (`sim-pack`, `world-pack`), and each child prints the build of the archive it read
(`archive=<build>`) beside its output digest. Prep refuses a child whose build differs from the session's before
writing the candidate record, since a pack's bytes do not name their archive. `provenance.archive` is that build.

**Currency and provenance.** Prep reuses a level, the traversal clips or a music wave only when its stamp's format
equals `StampFormat` **and** its archive build equals the resolved archive's. Music waves already compare the build
(`SCPrepareCommandlet.cpp:653`, `LevelBuild` against the viewer's build), kept as is; levels and the traversal clips
(`:942`, which keeps its source-id check) gain the comparison. So an ordinary prep never keeps a package its own deep
check would refuse. The build comparison is a prep-only function
(`FUCPrepared::IsLevelBuiltFrom(Level, Build)`); `IsLevelCurrent`, which the viewer also calls while streaming
prepared levels (`UnrealCitizen.cpp:84`), keeps today's archive-free check, so a record-only run never needs the
archive.
A change of level writer is a `StampFormat` change, as the format's history already records. Packs are regenerated on
every prep (as today, `SCPrepareCommandlet.cpp:951`), so each pack comes from the current archive and the current
writer, both recorded in `provenance`; the deep check refuses a record whose `provenance.archive` differs from the
installed archive's build.

## 4. Verification depths

- **`Problem(Shallow)`**, at runtime (packaged or editor): the record's format, the required sets and cardinalities,
  the singular fields consistent with the lists, every index in range, every level present (as today). It reads no
  pack and no `game/Config` file: packs are not staged in a packaged game until F9 loads them, and the definition copy
  carries every binding.
- **`Problem(Deep)`**, in `-run=SCPrepare -Check` (which `package_showcase.ps1` already runs before cooking), at the
  end of prep, and in the editor's scenario tests. In C++:
  - every level digest recomputed equals `level_digests`;
  - each environment's `presentation.level_from_authored` equals its saved level's environment actor transform
    (the level is loaded, the actor read; reused levels included), so a recorded translation F9 would invert cannot
    differ from the level's; and `ship_bay` equals the part `FindShipBay` returns on that loaded actor in its saved
    pose (empty when it finds none: no saved field is trusted, format-34 levels included);
  - for **every** scenario: the resolved archive's build equals `provenance.archive`, and so does the stamp build
    (`LevelBuild`) of **every stamped package** the record names: every level, the traversal clips and every music
    wave (the set `package_showcase.ps1` checks stamps for). The level digest excludes stamps, and `IsLevelCurrent`
    accepts any build, so this is where a stamp from another build is refused; `-ListOnly` applies the same
    comparison;
  - with `world`: `world.route` equals the definition's `world`; the route file's BLAKE3 equals `route_digest` (an
    edited route makes the record stale); and the source checks of §2 hold. At prep, `world-pack` prints the BLAKE3
    of the exact route bytes it parsed (`route=<blake3>`), and prep refuses it unless it equals the requested file's,
    before the candidate is written: a route with the same `name`, bindings and landing areas but another destination
    cannot stand in.
  - the definition and cargo copies equal the source files (as today).

  The pack checks run in Rust, through a new archive-free CLI command the commandlet calls as it calls `sim-pack`
  (`scviewer scenario-verify --scenario <requested id> --record <file>`, for the candidate and the published record
  alike, the id from `-Scenario`; exit status and one line per failure):
  - every pack file exists, its trailer is valid, and its BLAKE3 equals the recorded digest;
  - *amended by WP-F8 PR 1 (§3.5):* **a bundle in every record** (worldless ones included) and a world exactly when
    the definition names one; the record's `actor { pack, pack_digest }` (`SCPacks/<id>/actor.ucpack`, written by
    `scviewer actor-pack Player`; prep reads the class from `ActorClass` under `[UnrealCitizen.Prepare]` in
    `game/Config/DefaultGame.ini`, value `Player`, and fails naming that key when it is missing); the bundle's inputs
    `[world] + environments + vehicles + actor`, ordered by one Rust function (`scenario_verify::bundle_inputs`) and in
    Unreal by the rule the writer and `FUCPrepared::Problem` share (`FUCPrepared::BundleInputPacks`);
    an environment input exactly its `environment` and `interior` sections, a vehicle input its `vehicle`, `flight`,
    `quantum` and `interior` sections (*amended by WP-F7 PR 1, §2:* and its `landing` section: the sorted `(kind, id)`
    list is `[(vehicle, r), (flight, r), (quantum, r), (interior, r), (landing, r)]`; a pack without its landing
    section, with two, or with one under another id is refused, naming the sections found), the actor input exactly
    one `actor` section; placements checked only with a
    world, and placements without one refused;
  - **each input's exact contents**, before any merge: an environment pack holds exactly one `environment` section
    whose id is the route's environment id (without `world`, the definition's source); a vehicle pack holds exactly
    the `vehicle`, `flight` and `quantum` sections, all three under its resolved record name (*amended by WP-F6
    PR 1, §3.2*: the sorted `(kind, id)` list equals `[(vehicle, r), (flight, r), (quantum, r)]`; a pack without its
    quantum section, with one under another id, or with two, is refused, the message naming the pack and the
    sections found); the world pack holds exactly the route's
    `world` section (id = the route's `name`) and, from PR 2, exactly the `terrain` sections of the route's terrain
    bodies **when the definition has `terrain_mesh`**, and none otherwise; a scenario without `world` has no world
    pack (*amended by WP-F8 PR 1:* its bundle of environments, vehicles and the actor pack is merged and checked
    like any other);
  - the bundle's sections are exactly the concatenation of its inputs' sections, in `inputs` order (decoded with
    `uc-pack`; an input dropped, added or reordered fails), and `check_bundle` passes;
  - each placement against the bundle (§3's deep placement checks).
  - From PR 2: `terrain_level.frame` equals the definition's `terrain_mesh.frame`. The terrain level's stamp records,
    at save time, the BLAKE3 of the glb **actually imported**, the bundle digest, the structured frame, `texels` and
    the writer digest. Each must equal the record's (`mesh_digest`, `bundle.digest`, `frame`, the definition's
    `texels`, `provenance.writer`), and the glb `terrain-mesh` writes again now must hash to `mesh_digest`. The
    regeneration runs the executable prep's resolution names (`-SimPackCli`, or the built `scviewer` target); its
    BLAKE3 must equal `provenance.writer`, otherwise `-Check` refuses ("the writer changed: prepare again") without
    regenerating. So a
    changed bundle, writer, frame or `texels` makes the level stale even when the glb's bytes would not change, and a
    changed glb makes it stale even when the inputs did not (§7).
- **Packaging.** `package_showcase.ps1` cooks every level the record names (`level_digests`' keys: all environments,
  all vehicles, player, cargo, obstacles, terrain), compares stamps with `StampFormat`, and stages no `.ucpack`.
  A `-ListOnly` switch prints the levels and stamp results and stops, for tests (no packaging). An optional
  `-SimPackCli <exe>` is forwarded to its `SCPrepare -Check` run, so a record prepared with an explicit writer is
  checked with that writer. The cooked game runs
  `Problem(Shallow)` on the staged record, as today.
- **Record-only startup.** The subsystem's cooked path (no source definition: the record's copy, `Problem(Shallow)`)
  is selected today by `RequiresCookedData()`; F10 adds a test override (`-ScenarioRecordOnly`, editor builds only)
  that takes the same path in the editor. The editor test runs with the source definitions renamed away, the packs
  moved away, and archive access disabled: F10 adds a switch, `-SCNoArchive`, with which the viewer subsystem's
  initialisation skips `OpenArchive` (`SCViewerSubsystem.cpp:128`, as the `-SCPackage` harness already does); `phase1_route` and `c2_hangar` must both reach
  `Running`, and the streamed environment package must be the record's `environment_level`.
- **Not verified in F10:** a cooked, archive-free run, because packaging happens only on the owner's request
  (AGENTS.md). Its acceptance is kept for the next requested packaging: inspect the staged contents (the record staged,
  no `.ucpack`), and launch an existing format-35 scenario without the archive, the source definitions or packs.

## 5. Readers

| Reader | F10 behaviour |
|---|---|
| `UUCScenarioSubsystem` (load, start, cargo) | Start-only: loads `environment_level`, the pilot ship; no change |
| Traversal clips (body \| vehicle \| environment key) | Start-only: the start environment and the pilot ship |
| `SCCargoScenarioApply.cpp` | Start-only: the loaded environment |
| RPC snapshot (`UCRpcRoutes.cpp:305`) | Keeps `environment_level`; adds `environments` (levels) and `bundle` (digest) |
| `scripts/contact_gate.ps1` | `-Environment <i>` (default the start): reads `environments[i]`'s `pack` from the record and makes the PIE test load `environments[i].level` (not the running scenario's `GetEnvironment()`); each run records the source, level, level digest and covered pad queries. The vehicle pack is the pilot's, from the record |
| `game/scripts/package_showcase.ps1` | Cooks every level of the record, stamps against `StampFormat` (§4) |
| `FUCPrepared::IsLevelCurrent` | Unchanged in what it needs: package existence when cooked, the local stamp (format against `StampFormat`, a build present) in the editor; no archive. The build comparison is prep's `IsLevelBuiltFrom` (§3) |
| Scenario tests | Cover both record shapes (§8) |

## 6. Prep (PR 1)

For each step, outputs are written to a temporary name and moved into place. The record is written as a candidate
beside the final one (`<id>.json.candidate`), `Problem(Deep)` and `scenario-verify` read that candidate against the
new outputs, and only then is it moved over `<id>.json` (a same-volume replace). A failed prep leaves the previous
record, which its deep check then reports stale where outputs changed. Order:

1. **Each environment**, list order: its level (`EnvironmentLevelPath`, reused if its stamp is current unless
   `-Force`). **Presentation** is unchanged (rigs `open`, `PlaceOnFloor` at −5) and is recorded once, as one
   transform: `level_from_authored` is the environment actor's saved transform in the level. The import places the
   actor at the identity, and `PlaceOnFloor` adds only a world translation (`SCEnvironment.cpp:196-237`), so prep
   asserts identity rotation and unit scale and records the translation. A pack point `p_mm` is at
   `level_from_authored.TransformPosition(p_mm / 10)` in the level: exactly the contact gate's mapping
   (`UCContactGateTests.cpp:496`, the actor transform applied to millimetres ÷ 10), so no offset is ever added a second
   time. F9 places an environment at its world frame through the inverse of this transform. `ship_bay` is the bay
   part `PlaceOnFloor` used (empty when it fell back to the floor trace). Hangar capacity is recorded when it found a
   ship bay (the data's own evidence of a hangar), and not otherwise. The station exterior's branch and translation go
   in the verification record.
   **Alignment witnesses**, each environment, after the full transform (they run at step 7, once their inputs exist):
   - **Pads.** Every `Pad` pose of the environment's pack, mapped as above.
     **Attached pads** (`ParentEntityCryGUID` and `AttachmentTarget` in the SOC: a pad on a platform helper; both
     hangar pads) are checked structurally only: present exactly once (step 7's expected set). Their pose against the
     posed platform is **F7's**: F3 recorded the attachment path as a risk for F7's clearance work
     (`WP-F3-world-pack.md`, "A risk for F7"), and checking it needs the rig posed by the aperture binding the writer
     resolved, which the pack does not record. F10 saves levels with presentation unchanged and does not pose rigs for
     the witness; the verification record lists the attached pads as F7's.
     A fixed pad (no attachment) is compared with its own
     LandingArea entity's `Pos` / `Rotate`, parsed by the test from the SOC independently of the writer (exact
     decimals, `K`, millimetres), composed with the **observed** mount: the environment actor's transform in the saved
     level for the root mount, or the imported sub-container's placement for a child mount. Position within 2 cm and
     the **full orientation** within 0.1° (yaw, and the pad's up axis: the contact probes orient the hull by the
     pad's whole basis and judge gear support by its up axis, `gate.rs:641, 667`). (No other entity shares a fixed
     pad's authored pose in the station SOC, so the authored entity itself is the reference.) The witness is shown to
     catch a 5 cm in-plane shift, a 0.5° yaw, a 0.5° roll and a scale (one basis column doubled) injected into a copy
     of the pack's pose. **Basis.** The wire stores scale in the basis columns, and probes are placed through them
     (`Transform::point`, `gate.rs:622`), so every fixed pad is also compared at the three unit-axis
     endpoints (origin plus 1 m along each basis column, mapped) against the independently composed authored
     transform, within 2 cm each. Every fixed pad, **the floor witness**: a downward trace from 1 m above the mapped
     origin (in PIE, against the live collision; `scripts/contact_gate.ps1`) hits collision within 2 cm of
     **`pad plane − floor_drop`**, and what it hits is **the authored floor placement** `scviewer pad-set` names. The
     authored floor (`scviewer-core` `pad_floor`) is read from the environment's SOCs independently of the writer, in
     the pack basis and `pad-set`'s mount composition: of the placed geometry (IncludedObjects brushes, CryXML entities
     with a geometry resource), the placements whose origin lies at most 1 mm above the pad plane and at most 1 m
     below it, and whose footprint contains the pad origin's horizontal position (the vertical line through it meets
     the geometry's model bounds from the archive, placed by the placement's transform; only when the archive does not
     give the bounds, the placement's origin within the pad's own `dimensions` x/y extent, reported as such). The
     highest is the pad's floor: `floor_drop_mm` is the pad plane's height above its authored origin (0 when level);
     every candidate is reported, those within 1 mm of the highest are named. The hit is that placement when one of the
     hit component's tags names its geometry (the importer's mesh-asset tag) and the hit instance's origin lies within
     2 cm of the placement's. A pad with no authored floor fails. (Attached pads get no trace: a platform saved open can
     sit at another height than the pack's initial pose, and their pose is F7's.)
     **Owner decision (2026-12-01):** an authored recess under a pad is allowed. Green Glade's two medium pads stand
     5 cm above the central deck tiles under them, authored so in the archive (the verification record, "The two 5 cm
     pads"); the witness measures each fixed pad against the authored height of the floor under it rather than the pad
     plane, with the 2 cm tolerance kept, and never by asset name or pad size.
   - **Contact.** The contact gate's probe set for **each** environment, through the same transform, gives zero
     disagreements; the gate takes an environment selector (§5) that picks both the pack and the level it loads.
   - **Gateway** (after step 3, from the current world pack). Expected: the interior frame's `translation_um` and
     `orientation` in the **world section** (its pose relative to its parent, F3 §2); the test asserts that its parent
     is the station frame and that its link's last factor is the declared identity join (F3), so these fields are the
     gateway's pose in station coordinates. Observed: the imported `HangarDoor_LargeFront-005`
     placement root in the saved station level, which F3 found authored at the gateway's pose. The observed transform
     is taken back to station coordinates through the **inverse** of `level_from_authored` (F9's direction) and must
     equal the expected one within 2 cm and 0.1°. If the station's recorded translation is zero, the witness repeats on
     a copy of the level moved by a non-zero translation (recorded), so a missing or doubled inverse shows.
2. **Each vehicle**, in record order, once per class (as today).
3. **Packs**, in the record's order, **always regenerated** (as today), all by the one executable
   `provenance.writer` names and with `--p4k` the resolved archive: `sim-pack` per environment and vehicle; with
   `world`, `world-pack --route` (adding `--terrain` only when the definition has `terrain_mesh`), then
   `sim-pack-merge` into `bundle.ucpack`. Digests from the CLI's last line, re-verified.
4. **Placements**: each pad is found once as a `Pad` pose in its environment pack (the bundle check already requires
   it); the record's `placements` are written from the definition, the world section and the packs. F10 computes no
   ship pose: F7 owns the spawn on a pad (the resting pose from the vehicle's gear supports).
5. **Terrain level** (PR 2, §7).
6. **Level digests**, then the candidate record.
7. **Structural checks**, mandatory for every prep, against the **candidate** record: the pack, bundle and placement
   checks of §4 and, for a scenario with `world`, for every environment: the **expected pad set** first, the
   `(mount, GUID)` pairs of every `LandingArea` entity in every SOC of every mount of the environment's own hierarchy
   (`inspect_socpak_hierarchy`, enumerated by the check, not by the writer): the pack must carry **exactly one** `Pad`
   pose per expected pair and no other `Pad` pose (a duplicate id, which the decoder permits, is refused here); then the pad witnesses for those pads. An environment whose expected set is empty is valid
   and has no pad witness; a pack that omits an authored pad blocks publication.
   **Acceptance witnesses**, not part of every prep: they run for the cases §8 names, and gate F10's acceptance,
   not publication:
   - the gateway witness, for `phase1_route`'s pinned Green Glade gateway (the observed door is that route's
     evidence, F3);
   - the contact gate for `c2_hangar` and for each of `phase1_route`'s three environments. The candidate's path is
     passed through to the PIE test
     (`-ScenarioRecord=<path>`, read by the scenario subsystem in editor builds instead of `SCPrepared/<id>.json`), which
     loads the candidate's pilot level and the selected environment's level. Before any probe it identifies, for each
     probed actor, the streaming level whose `GetLoadedLevel()` is the actor's level and compares that streaming
     level's `PackageNameToLoad` with the candidate's pilot or selected environment path (the loaded package itself
     carries the PIE prefix and a `_LevelInstance_<n>` suffix, `LevelStreaming.cpp:2789-2829`, so it is not
     compared). The script reads the same candidate's packs.
   A scenario without `world` (`c2_hangar`, `golem_showcase`) has no pad witness at prep; `c2_hangar`'s contact run is
   one of §8's acceptance runs.
8. **`Problem(Deep)`** on the candidate, then the replace.

**Resources.** Prep logs wall time and peak working set per step, for the editor and for each CLI child (the merge
reads all inputs: about 420 MB for this scenario). Prep
unloads each environment and vehicle after its save, with every asset and the graphics memory they took, and once more
before the packs (`SC_PREPARE unloaded`, with the editor's private commit before and after). The cost of Green Glade's exterior (the largest yet:
193,889 objects in its pack, about 3 minutes uncached for its pack) is recorded. A warm prep reports `cache=hit(…)`
for every archive child and `evicted_mb=0`; a miss carries its reason (`why="…"`), and an eviction, pinned entries over
the cache cap or a cap below prep's need are printed as `SC_PREPARE_WARN` with the child or export and the numbers.
A level holds every texture of its source: the limit by the graphics card's memory
(`FSCTextureLimits::ImportBudget`) is the viewer's, which draws an import whole. An import over that limit leaves out the
top mips of its largest textures until it fits (`reduced=` in the `TEXTURES` line). A texture left out for another reason
(its file is missing or damaged) has its line `ASSET_WARNING material`, and `TEXTURES_LEFT_OUT` counts them.

## 7. The Hurston surface mesh (PR 2)

A presentation mesh of the elevation map around a frame, so F7's approach and F9's views have ground under the city.
**Not collision:** F7's clearance samples the `terrain` section through `uc_rules::terrain`; nothing reads this mesh's
geometry for a rule.

**The command** (Rust, archive-free):

```
scviewer terrain-mesh --pack <bundle.ucpack> --frame <path> --texels <n> <out.glb>
```

- **Arguments.** `--frame` takes the structured path as JSON (the definition's form, root-relative); the command
  prepends the world section's root segment (`frames[0].path`) and matches segment by segment.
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
- **To glTF.** The pack writer applies `C = canonical()` (`sim_pack.rs:38-40`, columns `(Y, Z, −X)`) to glTF scene
  coordinates: `p_pack = C p_gltf`, `C (x, y, z) = (−z, x, y)`. So the mesh is written as
  `p_gltf = C⁻¹ p_pack = (p_y, p_z, −p_x)`, then `f32`. `det C = −1`: the winding is decided after the mapping.
  **Witness** through the actual import: a glb of three markers written by the command's glTF writer at pack
  `+X`, `+Y`, `+Z` (1 m each), imported by the same importer path as environments; their imported positions are
  `(100, 0, 0)`, `(0, 100, 0)`, `(0, 0, 100)` cm, which is the contact gate's mapping (pack millimetres ÷ 10 in the
  level's own axes). **Precision:** within ±200 km of the origin, `f32` keeps 1.6 cm; the patch edge
  at `n` = 16 is about 85 km.
- **Triangles.** Two per quad, diagonal from `(c, r)` to `(c+1, r+1)`, ordered so that in glTF coordinates each
  triangle is counter-clockwise seen from outside the body (glTF's front face; its normal points away from the body
  centre); per-vertex normals averaged from adjacent faces.
- **Prep** imports the glb as a static mesh into its own level, records `terrain_level` (with its level digest, the
  frame and the glb's digest). F9 places it at the frame's position, like an environment.

**Tests.** Unit: a synthetic world and terrain with a rotated frame: vertices equal an independent computation within
1 µm (`f64`); the window across the seam is contiguous; a window that would reach a pole is refused; winding and
normals outward; a frame without a body ancestor, or with no terrain, refused. Archive (ignored): Lorville from the
phase 1 bundle: 33 × 33 vertices; the centre vertex is the texel (700, 313) at 866.341344 m above the 1,000 km sphere
(its distance from the body centre, recomputed); the city origin lies within one texel's footprint of it.
**Editor check:** the terrain level loaded with the Lorville XL hangar level placed through the world links (the
hangar's link from the city, composed by the command's library, then the inverse of the hangar level's
`level_from_authored`), screenshot in the verification record.

## 8. Tests and verification

**PR 1:**
- **Parser** (`UCScenarioTests.cpp`): `environments` with `environment` refused; duplicate environments refused;
  `start_environment` out of range, or without environments, refused; `player.start` unchanged; `placements` without
  `world` refused; equivalent spellings of an environment and of a vehicle class accepted and resolved to the route's
  and the archive's spelling through prep and merge (two placements spelled differently, one of them the pilot,
  give one vehicle entry); a placement whose landing area is not the route's, or whose environment is not
  listed, refused; a landing area twice refused; zero or two pilots refused; a pilot that is not the scenario vehicle,
  or not in the start environment, refused; a route frame binding an unlisted environment refused, and the reverse; a
  cargo setup for a listed but unloaded environment refused; both existing scenarios parse to their one environment
  (or none).
- **Record:** format 35 round trip. `Problem(Shallow)`, with `game/Config` unavailable, refuses: an omitted, extra or
  reordered environment or vehicle; a singular field inconsistent with its list; an index out of range; a placement
  whose vehicle, landing area, pilot flag, environment or pad disagrees with the definition or the lists, though in
  range; a `level_digests` key set that differs from the levels named; a missing level.
  `Problem(Shallow)` also refuses two environment entries with their levels swapped (and the singular alias updated).
  **Level manifest fixture:** two small synthetic prepared levels that share one asset, each with its loose audio
  (`audio.json`, `audio_interiors.json`, `SCPrepareAudio.cpp:123`, and an impulse response); both expected manifests
  are enumerated by hand in the test (the shared asset in both) and must equal the computed ones byte for byte.
  `Problem(Deep)` refuses: a replaced level, a replaced asset it uses, or a changed loose audio file only (digest); a
  changed route file; a record from another archive build (also on `c2_hangar`, which has no `world`); a placement
  moved to another environment together with its index and pad mount (consistent in the record, wrong against the
  world); a pack **file** replaced after prep by one built from another archive (its recorded digest unchanged, so the
  file's digest differs); a record whose
  `level_from_authored.translation_cm` alone was changed; a vehicle entry pointing at another ship's level (the Golem
  entry at the C2 map, its digest key removed).
  **Archive (prep stage):** prep with auto-discovery records the discovered path's build; a child deliberately given
  another `--p4k` is refused before the candidate record is written. A pack from another archive whose own digest was
  recorded cannot be told apart afterwards (a pack does not name its archive), so this prep-stage check is the only
  guard for that case, and the test says so. **Route:** a `world-pack` child given a route with the same `name` and
  bindings but another destination is refused before the candidate. **Paint:** a vehicle entry whose `level` and `paint_key`
  disagree is refused (shallow); a coordinated substitution of another valid paint (key, level, pilot alias, digest
  entry and traversal path all changed together) is refused only by the deep check, which resolves the `skin`
  selector against the manifest; `c2_hangar` re-prepared with a non-default `skin` starts record-only.
  **Player:** another scenario's `player_level` and traversal clips, with their valid digests, are refused (shallow).
  **Bay:** a record with only `ship_bay` changed is refused (deep). `scenario-verify` (Rust unit tests on synthetic packs) refuses: a missing pack, a corrupt
  trailer, a valid pack substituted for another, an input with an extra, missing or misnamed section, a bundle with an
  input dropped, added or reordered, a placement whose pad is another landing area's, or whose landing area resolves to
  another environment. Prep: a first prep (no previous record) and a prep whose candidate fails verification (the
  previous record left in place).
- **Currency:** a level, and separately a music wave, whose stamp names another archive build (only its second line
  edited) is refused by `-Check` and by `package_showcase.ps1 -ListOnly` first, then rebuilt by the next prep; the
  same for the traversal clips, after which that one ordinary prep publishes successfully; a re-prep with a rebuilt writer and every level reused writes new
  `provenance.writer` and regenerates every pack. `package_showcase.ps1 -ListOnly -SimPackCli <exe>` on a terrain
  record (PR 2) passes with the matching executable and fails with a rebuilt one.
- **Prep** (`-run=SCPrepare -Scenario=phase1_route`, PR 1's definition without `terrain_mesh`): every level and pack
  written, the record complete, the deep check passing; per-step wall time and peak working set of the editor and of
  each CLI child recorded. **Reproducibility:** a second prep from deleted outputs gives equal pack and bundle digests;
  the CLI's own `sim-pack-merge` of the recorded inputs gives the recorded bundle digest. (Level digests differ between
  the two preps, since saves are not bit-reproducible; the record of each run verifies against its own levels.)
- **Alignment witnesses** (§6) on all three environments, results in the verification record. The PIE contact run
  for a non-start environment of `phase1_route` with **no published record** (first prep) passes its package checks
  and probes. A hangar whose saved platform and packed initial pad pose sit at different heights publishes in one ordinary prep
  with its attached pad present once, and is refused with that pad missing or duplicated. Two scenarios whose
  definitions name one environment in different case, prepared one after the other, both still pass `-Check`; changing
  only A's `vehicles[0].pack` to B's (byte-identical) copy is refused; and, with A and B
  given **byte-identical** definitions and valid packs (so no definition comparison can fail first), B's whole record
  copied over `A.json` is refused for the embedded-id mismatch by shallow loading, by `-Check -Scenario=A`, and by a
  direct `scenario-verify --scenario A --record A.json`.
  A pack carrying one authored pad twice (a copy with a valid trailer, the bundle rebuilt and the candidate's digests
  matching, so only the pad check can refuse it) blocks publication. A pack missing one authored pad (removed from a copy) blocks publication even where the route names no landing area
  in that environment. A valid scenario with a bound environment that has no pads prepares and publishes (structural checks
  only).
- **Existing scenarios:** `c2_hangar` and `golem_showcase` re-prepared to format 35, their levels reused (stamp format
  34, same archive build). **Pack baseline:** the pre-F10 v2 writer (`main` at `8ffa0b0`) run on the same archive for
  both scenarios' sources; F10's packs equal it digest for digest. The local `golem_showcase` packs are v1 (pre-F2,
  which the decoder refuses): re-prepared as a migration, not compared with the v1 bytes.
- **Readers:** the contact gate on `c2_hangar`'s new record and on each `phase1_route` environment (these four runs
  gate F10; `golem_showcase` is migrated on its level and pack checks only, since its last full contact run carries a
  known Golem hull-ray normal outside agreement, `viewer/verification/WP-N6.md`, which is not F10's to change);
  `package_showcase.ps1 -ListOnly` on both records (every level listed once, stamps checked against `StampFormat`);
  the RPC snapshot; traversal and cargo on `c2_hangar` unchanged.
- **Game:** `sim-tests.ps1 -Runs 2`, the scenario tests, and the game launched on `phase1_route` reaching Running in
  the large station hangar with the C2.

**PR 2:** the parser and record tests for `terrain_mesh` / `terrain_level` (`terrain_mesh` without `world` refused, an
unknown key inside it refused); a change of `texels` on the same archive, a changed mesh writer with identical
inputs, and a substituted `terrain_level.frame` each make the terrain level stale or the record refused; **input
identity:** a bundle with only a vehicle section changed regenerates a byte-identical glb, and the old terrain
stamp is still refused (its bundle digest differs); `-Check` with a rebuilt writer refuses without regenerating; the same
route with a non-empty `terrain` list prepared both without and with `terrain_mesh` (zero and one terrain sections),
each deep-checked; §7's tests; `phase1_route` with
`terrain_mesh` re-prepared, its bundle carrying the terrain section, the deep check passing; the editor check.

## 9. Out of scope

- Loading several environments at once, the session loading the bundle, Unreal's origin following the player, staging
  packs for packaged builds (F9).
- Pad spawn, the resting pose, touchdown and clearance (F7): F10 provides the placements and the bundle.
- The pose of pads attached to platform helpers against the posed platform (F7, as F3 recorded): F10 checks those pads
  exist exactly once.
- Packaging the scenario (the owner's request only).
- Metre-scale terrain, and collision from the mesh.

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f10-brief-terra.md`) | 11 | Revised: exact required sets and `Problem`'s two depths; level digests over the level and its dependencies; packaged runtime reads no pack; the presentation offset recorded with an alignment witness; the mesh resolved from the world section and a named frame; placements recorded with ids and a pilot; `start_environment`; the readers table; the mesh equations, frame composition and precision; ordering, reproducibility, atomic outputs and resources |
| 18 | Astra (`-astra18.md`) | 0 | **Implement** |
| 17 | Astra (`-astra17.md`) | 2 | Revised: the verifier invocation carries `--scenario`; the whole-record test on byte-identical definitions, with a direct Rust invocation |
| 16 | Astra (`-astra16.md`) | 1 | Revised: the embedded scenario id must equal the requested one, `scenario-verify --scenario` |
| 15 | Astra (`-astra15.md`) | 1 | Revised: each pack path fixed by the scenario id, kind and index |
| 14 | Astra (`-astra14.md`) | 2 | Revised (the F7 handoff judged sound): the floor trace for fixed pads only; every format-35 scenario's packs under `Content/SCPacks/<id>/` |
| 13 | Astra (`-astra13.md`) | 3 | Rescoped: the pose witness for pads attached to platform helpers moves to F7, where F3 already placed that risk (it needs the rig posed by a binding the pack does not record); F10 keeps their structural check and the full witness on fixed pads, so no rig posing, pre-save pack generation or level migration is introduced |
| 12 | Astra (`-astra12.md`) | 2 | Revised: fixed or driven decided from the imported rig, fixed helpers compared on `initial` with no motion; driven rigs posed at the open endpoint by the aperture's own identity before saving, with a tagged-clip fixture outside the naming convention |
| 11 | Astra (`-astra11.md`) | 2 | Revised: the attachment's `ParentOffsetScale` in the reference; the saved open helper against `motion.open`, and `initial` against the authored starting endpoint, with fixtures |
| 10 | Astra (`-astra10.md`) | 3 | Revised: exactly one `Pad` per authored pair, a duplicate fixture; the unit-axis endpoint comparison and a scale perturbation; the music-wave branch described as it is |
| 9 | Astra (`-astra9.md`) | 3 | Revised: every stamped package reused only from the resolved build, so prep recovers by itself; the expected pad set enumerated from the hierarchy and compared before the witnesses; the fixed-pad witness on the full orientation, with a roll perturbation |
| 8 | Astra (`-astra8.md`) | 3 | Revised: the PIE check compares each actor's streaming level's `PackageNameToLoad`; structural checks gate publication, the gateway and contact witnesses gate acceptance for named cases only, a padless environment publishes; the archive build checked for every stamped package, music waves and traversal included |
| 7 | Astra (`-astra7.md`) | 5 | Revised: the candidate passed into the PIE gate, both actors asserted; witnesses scoped to `world` scenarios, the gating contact runs named, the Golem migrated on its checks; the paint acceptance split by depth, `paint_key` in the example; every level's stamp build checked deeply; `-SimPackCli` through packaging |
| 6 | Astra (`-astra6.md`) | 7 | Revised: the resolved paint key recorded and derived; the route the world pack parsed reported and compared; archive tests split by stage, the unrecoverable case stated; `ship_bay` recomputed with `FindShipBay`; the terrain input-identity test and `-Check`'s writer; `player_level` and traversal derived from the definition; witnesses after their inputs, against the candidate |
| 5 | Astra (`-astra5.md`) | 9 | Revised: the archive path from the session through the FFI, children report their build; the recorded presentation transform checked against the saved actor; vehicle levels bound to class and paint; the terrain stamp keeps its inputs and the imported glb; the gateway from the interior frame's own pose; fixed pads against their own authored entity and the observed mount, with injected errors; `IsLevelCurrent` unchanged; the v2 pack baseline, v1 as migration; two-level manifest fixture with the interiors sidecar |
| 4 | Astra (`-astra4.md`) | 9 | Revised: one archive resolved and passed to every child, its build checked for every scenario; terrain sections conditional on `terrain_mesh`; the terrain level bound to the glb it imported; environment levels derived from their sources; one vehicle rule (bare class name, case-insensitive references); the gateway witness from the world link through the inverse; pads against the helper with the SOC offset, fixed pads by an authored counterpart or reported; the record-only test without archive or packs, the build check prep-only; the manifest's encoding and a hand-enumerated fixture; the pack digest boundary |
| 3 | Astra (`-astra3.md`) | 12 | Revised: the glTF mapping `C⁻¹` with an import witness; packs always regenerated by one hashed executable; deep-only placement authority; exact contents per input, the terrain bound to its glb and parameters; section ids from the route and record names from DataCore; loose audio files in the level digest; the contact gate's environment selector; pad and gateway witnesses against imported parts; the record-only startup override; the candidate record; PR-boundary tests; `SCPacks` ignored |
| 2 | Terra (`-terra2.md`) | 9 | Revised: the terrain staged into PR 2 with each PR's acceptance; `level_digests` for every level the record names; currency by archive build and stamp format, packs always regenerated, writer identity recorded; placements checked semantically, shallow and against the bundle (`scenario-verify` in Rust); packaging enumerates every level and checks `StampFormat`, `-ListOnly`; packs under the unstaged `Content/SCPacks/`, the cooked run recorded at the next requested packaging; one presentation transform, the contact gate's own mapping, pad floor traces, the contact gate per environment, a numerical gateway witness; `C = canonical()` and the winding after it, structured frame paths; the implicit version and the unknown-field policy |
