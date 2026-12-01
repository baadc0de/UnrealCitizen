# WP-F10 verification — scenario and content (PR 1: multi-environment scenarios; PR 2: the Hurston surface mesh)

Brief: `docs/work-packages/WP-F10-scenario.md`. Contracts: `docs/pu/simulation-pack.md` (the scenario bundle,
`scenario-verify`, `pad-set`, `pack-json`) and the record (`game/Source/UnrealCitizen/Public/UCScenario.h`:
`FUCPrepared`, record format 35, stamp format 34). Archive: LIVE `4.10.201.48085`, build
`80cee23f-e14a-4ecd-8ed8-3b32b208fcd0`, auto-discovered (the LIVE install's `Data.p4k`).
Logs: `out/f10/` (slices A and B), `out/f10c/` (slice C), `out/f10r1`–`out/f10r3` (PR 1 review) and `out/f10pr2/` (PR 2), gitignored.

## Design review (before implementation)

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

## PR 1

The branch `wp/F10-scenario` delivers PR 1 in three slices:
- **A** (`5589f6f`): definition v2, record format 35 split from the stamp format, the shallow check.
- **B** (`a7cf4b7`, `6d6711c`, `bde67b0`; `fc4e657`, the crate's generated header on the owner's go-ahead):
  `scenario-verify` and `pad-set` in Rust, the archive path through the FFI, prep of format-35 records,
  `Problem(Deep)`.
- **C** (`25d348c`, `3c90364` and the scripts and docs after them): the deep paint check, each CLI child's own peak
  working set, the readers, the record-only switches, the `phase1_route` scenario, its prep and the witnesses below.

### Checks

| Check | Result |
|---|---|
| Build | **Pass.** `Build.bat UnrealCitizenEditor Win64 Development -Project=<abs uproject> -WaitMutex` (`out/f10c/ue-build*.txt`): no new warnings (the pre-existing `SCViewerSubsystem.cpp:156` C4996 and `UCGrantSubsystem.cpp:421` C4701 only). `cargo build --locked -p scviewer-cli` (`pack-json`). |
| Rust | **Pass.** `cargo test --locked -p scviewer-core -p scviewer-cli`: 112 passed, 0 failed, 7 ignored (the archive tests). |
| Editor tests | **Pass.** `game/scripts/sim-tests.ps1 -Runs 1 -Filter "SCBridge.Scenario+SCBridge.Prepare+UnrealCitizen.Prepare" -Extra "-UCWitnessDoor=HangarDoor_LargeFront-005"` (`out/f10c/tests-final`): 22 of 22 green in 56 s; and `-Filter UnrealCitizen.Prepare.DeepRefusals -Extra -UCDeepScenario=phase1_route` (`out/f10c/tests-deep-phase1`): green. See "The tests" below. |
| `-run=SCPrepare -Check` | **Pass.** `phase1_route` current (45–60 s, `scenario-verify` 1.6 s), `c2_hangar` current, `golem_showcase` current (`out/f10c/check-*.log`). |
| Prep `phase1_route` | **Pass** (record published, deep check passing; process exit 1 from two importer errors, see the prep section): 2,779 s, editor peak 33,982 MB. |
| Reproducibility | **Pass.** A second prep after deleting `Content/SCPacks/phase1_route/` and `out/sim-packs/phase1_route/` (every level kept; `out/f10c/prep-phase1_route-2.log`, 588 s of packs and checks, exit 0) wrote all seven packs with the **same digests** (`env-0` `18e00fa1…`, `env-1` `317bba44…`, `env-2` `7fee320c…`, `vehicle-0` `27415aac…`, `vehicle-1` `81f69f5a…`, `world` `58c14109…`, `bundle` `224f6f8f…`), with a rebuilt writer (`59e96611…` → `9cada509…`, the CLI gained `pack-json`). `scviewer sim-pack-merge out/f10c/bundle-remerge.ucpack world env-0 env-1 env-2 vehicle-0 vehicle-1` of the recorded inputs: 224,938,774 bytes, `224f6f8f4a466ed1c6ddd52cced762bba2576fb091f88cfab2df81843ff0cff1`, the recorded bundle digest, 2.6 s. Level digests equal except `DRAK_Golem` (`e6d51dc3…` → `7366f4f2…`): the currency check rebuilt that shared level in between, and the second prep re-hashed it. |
| Witnesses | Gateway **pass** (0.003 cm, 0.0008°); fixed-pad pose on the observed mount **pass**, 4 of 4 (≤ 0.059 cm, 0.00002°; review round 1); floor **pass**, 4 of 4 against the authored floor under each pad (owner decision 2026-12-01: the two medium pads' 5 cm recess is authored and allowed; before it, 2 of 4 against the pad plane and the env-0 gate failed); contact comparison zero disagreements on all four runs. See "Acceptance witnesses", "Code review" and "Owner decision (2026-12-01)". |
| Record-only startup | **Pass.** `game/scripts/record_only_startup.ps1` (`out/f10c/record-only`, 1 min 3 s): `c2_hangar` and `phase1_route`, each with its definition renamed away, its packs moved away and `-ScenarioRecordOnly -SCNoArchive`, reach Running in 13.6 s with the archive closed (`archive_state=0`), the streamed environment package equal to the record's `environment_level` (`hightech_a_hangar_xltop_001_7a0f83b0`; `util_a_hangar_lrgfrnt_001_rest_occu_ebefb759`) and the vehicle's to `vehicle_level`; both restored. |
| Record refusals (commandlet) | **Pass**, 16 of 16 (`game/scripts/f10_record_checks.ps1`, `out/f10c/record-checks/checks.txt`, 2 min 38 s). Two byte-identical twin definitions (copies of `golem_showcase.json`) prepared and current; their vehicle packs byte-identical. A's `vehicles[0].pack` set to B's copy: refused by `-Check` ("the record names the pack SCPacks/f10_twin_b/vehicle-0.ucpack for vehicles[0], not SCPacks/f10_twin_a/…") and by `scenario-verify`. B's whole record as `f10_twin_a.json`: refused by `-Check -Scenario=f10_twin_a` at the shallow load ("is the record of scenario f10_twin_b") and by `scviewer scenario-verify --scenario f10_twin_a --record f10_twin_a.json` ("the record is scenario \"f10_twin_b\""). Restored, A passes. **Currency:** `DRAK_Golem`'s stamp with only its second line edited: refused by `-Check` ("was prepared from archive build 00000000-…") and by `package_showcase.ps1 -ListOnly` (`LEVEL STALE … build=00000000-…`); the next ordinary prep rebuilt it (no "kept"), then `-Check` and `-ListOnly` pass. |
| Packaging list | **Pass.** `package_showcase.ps1 -ListOnly`: `phase1_route` 6 levels and the traversal clips, `c2_hangar` 6 levels (three cargo boxes) and its clips, each listed once from `level_digests`, every stamp format 34 and build `80cee23f…` (the record's `provenance.archive`); no packaging. |
| RPC snapshot, game | **Pass.** `game/scripts/rpc/scenario-launch.ps1 -Scenario phase1_route` (`out/f10c/launch-phase1_route`): Running after 59 s in the large station hangar (`environment_level` `util_a_hangar_lrgfrnt_001_rest_occu_ebefb759`) with the C2 (`CRUS_Starlifter_C2`), first person; the snapshot's `environments` lists the three levels and `bundle` is `224f6f8f…`. Screenshot: `viewer/verification/wp-f10/phase1_route-start.png`. `c2_hangar` (`out/f10c/launch-c2_hangar`): Running after 57 s, `environments` its one level, `bundle` null, its cargo setup placed (9 boxes, 4 grids) and its traversal clips `Traversal_e0c70331` as before. |
| `sim-tests.ps1 -Runs 2` | **Pass** (`out/f10/game-tests`, 7 min 12 s): 42 tests per run, both green, 39 sessions opened and closed in each. |

![phase1_route running: first person in the C2, the large station hangar through the window](wp-f10/phase1_route-start.png)

### The tests

- `SCBridge.Scenario.*` (slice A's parser and record tests, plus): `ProjectFiles` reads `phase1_route` (three
  environments, start 2, its world, three placements, the pilot first, two vehicle classes, the default skin);
  `ConflictingSwitches` covers `RecordPath` (`-ScenarioRecord=`), `RecordOnly` (`-ScenarioRecordOnly`) and that
  `-SCNoArchive` is no conflicting switch.
- `UnrealCitizen.Prepare.LevelManifest`: two synthetic levels under `/Game/SC/Tests/F10Manifest` sharing one asset (a
  copy of the engine cube), each with `SCAudio/<level>/Packages/P 0/audio.json`, `audio_interiors.json` and
  `Audio/ir/1001.f32`. Both manifests are enumerated by hand (level, shared asset, the three loose files, in that order)
  and equal the computed ones byte for byte; the digest is the manifest's BLAKE3 (fixture A `f11a1f6b…`, B `3bc9c7ad…`
  in that run; saves are not bit-reproducible). A changed shared asset changes both digests, a changed impulse response
  only its level's; restored, both return.
- `UnrealCitizen.Prepare.DeepPaint`: `PaintProblem` with a stand-in resolver: the recorded key passes; another valid
  paint's key with its level (a coordinated substitution, which the shallow check accepts) is refused naming both keys;
  a skin that does not resolve is refused; a default skin asks nothing.
- `UnrealCitizen.Prepare.DeepRefusals` on `golem_showcase` and on `phase1_route`: the record passes, then each change is
  refused with its reason and every file is restored byte for byte, after which the record passes again: a replaced
  level, a replaced asset of it, a changed loose `audio.json` only, a stamp's build line only, another archive build,
  `translation_cm` alone, `ship_bay` alone, a pack file replaced by another valid pack (its recorded digest unchanged),
  another scenario's whole record (the shallow load and `scenario-verify --scenario`); on `phase1_route` also a changed
  route file, `placements[1]` moved to `environments[2]` with its index and pad mount (accepted shallowly, refused by
  `scenario-verify`: "the landing area is in …hangar_xltop_001_lorville.socpak, not environments[2] …" and its pad
  "is not the world's"), and the Golem's entry at the C2's level with its digest key
  removed.
- `UnrealCitizen.Prepare.Witnesses`: the gateway witness below.
- `UnrealCitizen.Contact.Gate` (with `-ScenarioRecord`, `-UCContactEnvironment`, `-UCContactPads`) and
  `UnrealCitizen.Scenario.RecordOnly` run through their scripts (rows above).

### `phase1_route` prep (LIVE 4.10.2)

`UnrealEditor-Cmd game/UnrealCitizen.uproject -run=SCPrepare -Scenario=phase1_route -AllowCommandletRendering -unattended`
from the repository root, every level new (the two vehicle levels and the player body kept from `c2_hangar` and
`golem_showcase`, prepared from the same build), on a 47 GB machine with a 36 GB page file
(`out/f10c/prep-phase1_route-1.log`, `.summary.txt`). The commandlet returned 0 and published the record after its deep
check (`SC_PREPARE_DONE`, 2,779 s from start to the record); the process then exited 1 because the station's import
logged two `LogImageWrapper: Error: … IHDR: CRC error` lines (a PNG the importer could not read, skipped), and the
engine turns a commandlet's logged errors into exit 1 (`Failure - 2 error(s)`). That is the importer's handling of one
archive image, not this work package's; it is reported here and not changed.

| Step | Wall time | Editor peak working set | Children (wall time, own peak working set) |
|---|---|---|---|
| resolve (archive, writer `cargo build`) | 1.9 s | 2,887 MB | — |
| environments | 2,068.0 s | 33,982 MB | — |
| … Green Glade exterior | export 320.4 s (13,308,040,192-byte tar, uncached); import 775.6 s (3,532 assets, 42,348 instances, 8,087 render meshes, 3,443 textures); cook and save 443 s (19,711 packages) | 33,982 MB | — |
| … Lorville XL top hangar | export 159.3 s (3.9 GB); import 41.5 s; save 55 s | — | — |
| … large station hangar | export 145.6 s (4.5 GB); import 39.3 s; save 65 s | — | — |
| vehicles (C2, Golem: kept) | 0.2 s | — | — |
| player (kept), traversal clips (21 clips read again: a new environment) | 27.4 s | — | — |
| presentation (each level loaded, its actor read) | 56.6 s | — | — |
| packs | 552.4 s | — | `env-0` 234.4 s, **28,449 MB** (202,758,474 bytes); `env-1` 65.6 s, 9,189 MB; `env-2` 72.6 s, 9,717 MB; `vehicle-0` 161.3 s, 8,280 MB; `vehicle-1` 12.4 s, 2,936 MB; `world` 3.8 s, 1,126 MB; merge 2.1 s, 715 MB (224,938,774 bytes) |
| level digests (6 levels) | 16.7 s | — | — |
| pad check | 8.4 s | — | `pad-set` 3.8 s, 1,446 MB (4 pads); 2.4 s, 943 MB (1); 2.2 s, 943 MB (1) |
| deep check of the candidate | 49.5 s | — | `scenario-verify` 1.5 s, 899 MB |
| **total** | **2,779 s** (process 47 min 15 s) | **33,982 MB** | |

The editor's peak working set, 33,982 MB, was reached importing Green Glade's exterior. Each environment level is
saved and the editor world replaced by an empty map before the next import (`environments[i] saved and unloaded`: in use
afterwards 15,500, 18,803 and 1,273 MB), so the §6 fallback is in the code from the start; the run did not run out of
memory. The merge read all six inputs with a 715 MB peak (the brief estimated about 420 MB).

**Record** (`game/Content/SCPrepared/phase1_route.json`, format 35):

| Entry | Level | Pack, digest |
|---|---|---|
| `environments[0]` Green Glade exterior | `reststop_ext_rs_ext_hur_l1_a9e4439f` | `env-0.ucpack` `18e00fa1…` |
| `environments[1]` Lorville XL top hangar | `util_a_hangar_xltop_001_lorville_890f82ac` | `env-1.ucpack` `317bba44…` |
| `environments[2]` large station hangar (start) | `util_a_hangar_lrgfrnt_001_rest_occu_ebefb759` | `env-2.ucpack` `7fee320c…` |
| `vehicles[0]` `CRUS_Starlifter_C2`, default paint | `CRUS_Starlifter_C2` | `vehicle-0.ucpack` `27415aac…` (equal to `c2_hangar`'s) |
| `vehicles[1]` `DRAK_Golem`, default paint | `DRAK_Golem` | `vehicle-1.ucpack` `81f69f5a…` (equal to `golem_showcase`'s) |
| `world` `World/phase1-route.json` (route `9592466c…`) | — | `world.ucpack` `58c14109…` (F3's world pack, unchanged) |
| `bundle` (world, environments 0–2, vehicles 0–1) | — | `bundle.ucpack` `224f6f8f…`, 8 sections |

Placements: 0, the C2, pilot, on `4cb68bf3…`, `environments[2]`, pad `interior/3:hangar_lrgfrnt_001/4cb68bf3…`; 1, the
C2 on `49ea16e7…`, `environments[1]`, `interior/1:hangar_xltop_001/49ea16e7…`; 2, the Golem on `46d590e9…`,
`environments[0]`, `interior/0:rs_ext_hur-l1/46d590e9…`. `level_digests`: the three environments, both ships and the
player body `Player_male_e20f3061` (shared with `c2_hangar`); traversal clips `Traversal_f630225e`. Provenance: archive
`80cee23f…`, writer `59e96611…` (the `scviewer.exe` the prep built), stamp format 34.

**Presentation.** Each environment's `level_from_authored` is a translation only (identity rotation and unit scale
asserted at prep):
- **Green Glade's exterior** (`rs_ext_hur-l1`): the **ship-bay branch** of `PlaceOnFloor`: `FindShipBay` found
  `util_docking_arm_a_LOD0` (a docking arm), so the exterior is placed with that part at the origin and its hangar
  capacity recorded. Translation (−208,900.791, −470,054.449, 84.292) cm.
- Lorville XL top hangar: ship bay `utl_hangar_ship_elev_xl_a_LOD0`, translation (−16,000.008, 0.000, 11,542.979) cm.
- The large station hangar: ship bay `utl_hangar_ship_elev_lrg_a_LOD0`, translation (10,660.002, −0.003, −457.695) cm.

**Pads** (the structural check, `pad-set --pack`, every prep): Green Glade's exterior 4 pads, all fixed; Lorville 1,
the large hangar 1, both **attached** (`ParentEntityCryGUID` and `AttachmentTarget`: a pad on the hangar's platform
helper). The attached pads, `interior/1:hangar_xltop_001/49ea16e7-82ef-cbb7-ef8d-e8e70507e488` and
`interior/3:hangar_lrgfrnt_001/4cb68bf3-6880-25e8-97ab-1cdc2d3404bf` (the pilot's), are checked present exactly once;
their pose against the posed platform is **F7's** (brief §6 step 1, F3's "A risk for F7").

### Acceptance witnesses (§6 step 7)

**Gateway** (`UnrealCitizen.Prepare.Witnesses -UCWitnessDoor=HangarDoor_LargeFront-005`, F3's evidence for the pinned
gateway): the world section's interior frame `44f4f4af-5187-b4e5-1803-d07493c99cbe` is the one interior whose parent binds
a listed environment; its parent is the Station frame (`LOC_RR_S1_L1`, bound to `rs_ext_hur-l1`) and its link ends in
the declared join. Expected (its pose in station coordinates): (205,495.852, 171,486.562, −10,500.000) cm. Observed: the
door entity `47ef8da6-30fa-5436-e656-fed82939049b`, named `HangarDoor_LargeFront-005` in the saved interaction network,
its anchor `hangar_door_front_large_half_4` at (−3,404.941, −298,567.889, −10,415.708) cm, yaw −45.000°, taken back
through the inverse of `level_from_authored`: (205,495.850, 171,486.560, −10,500.000) cm. **Deviation 0.003 cm and
0.0008°** (limits 2 cm, 0.1°). The station's recorded translation is not zero; the witness still repeats on the level
moved by (1,234.5, −678.25, 345.75) cm: the same 0.003 cm, and with the inverse missing or doubled 514,504 cm (refused,
as it must be).

**Fixed-pad pose** (review round 1, finding 1; the same test, `out/f10r1/tests-witnesses`, `out/f10r1/tests-final`): for
each environment, `scviewer pad-set` (from the SOC, archive build `80cee23f…` = the record's) gives each fixed pad's own
`Pos` / `Rotate` in its mount's frame (`local=`); it is composed with the **observed** mount in the saved level (the
environment actor for `interior/0`, the imported sub-container's anchor otherwise; never the pack's frame) and compared
with the pack's `Pad` pose mapped through the record's `level_from_authored`. Green Glade's four fixed pads all sit on the
root mount (`mount=actor SCVehicle_0` at (−208,900.791, −470,054.449, 84.292) cm); Lorville and the large hangar have
no fixed pad (one attached pad each, F7's).

| Pad (`interior/0:rs_ext_hur-l1/…`) | Position | Orientation | Worst unit-axis endpoint | Injected: 5 cm shift / 0.5° yaw / 0.5° roll / doubled column |
|---|---|---|---|---|
| `46d590e9…` | 0.0186 cm | 0.00002° | 0.0186 cm | caught: 4.991 cm / 0.5000° / 0.5000° / +y endpoint 100.016 cm |
| `4e31e085…` | 0.0338 cm | 0.00002° | 0.0338 cm | caught: 5.027 cm / 0.5000° / 0.5000° / 99.980 cm |
| `4c4efaeb…` | 0.0380 cm | 0.00002° | 0.0380 cm | caught: 4.964 cm / 0.5000° / 0.5000° / 100.011 cm |
| `4ec53383…` | 0.0588 cm | 0.00002° | 0.0588 cm | caught: 5.036 cm / 0.5000° / 0.5000° / 100.046 cm |

All four pass (limits 2 cm, 0.1°, 2 cm) and every injection into a copy of the pack pose fails the comparison. A fixed pad
on a child mount without an imported anchor, or on one hanging from a helper frame, would be reported not witnessed (a
failure); none occurs in these environments.

**Floor** (at the fixed pads, in PIE: `contact_gate.ps1 -Environment 0`, `-UCContactPads`): a trace from 1 m above each
mapped pad origin down its up axis against the exterior's pawn-blocking collision. In the test's editor world the loaded
levels' saved collision had no bodies (none of the exterior's 34,951 query-enabled primitives had a physics state, also
after `RecreatePhysicsState`), so the witness runs in the contact gate's PIE world, where the collision is live:

| Pad (`interior/0:rs_ext_hur-l1/…`) | First hit below the pad plane | Within 2 cm of the pad plane (the criterion before 2026-12-01) |
|---|---|---|
| `46d590e9…` (the Golem's gate pad) | 5.000 cm | **no** |
| `4e31e085…` | 5.000 cm | **no** |
| `4c4efaeb…` | −0.001 cm | yes |
| `4ec53383…` | −0.001 cm | yes |

All four hit the same primitive (the exterior's instanced deck collision, `Instanced_71`, different instances), and all
four pad poses are the authored ones on the observed mount (above); the gateway puts the level's mapping within
0.003 cm. The contact gate's 800 pad queries on this environment agree with the rules (both hit the same deck). The
witness's 2 cm limit is not met at those two pads, and since review round 1 the gate **fails** on them (it exits 1);
the investigation below finds the 5 cm authored in the archive. Lorville's and the large hangar's pads are attached
(F7's; no trace). Since the owner decision of 2026-12-01 the witness measures each pad against the authored floor
under it, and all four pass (the medium pads against their 50.004 mm recess, the small pads level): "Owner decision
(2026-12-01)" at the end of this record.

**The two 5 cm pads: investigation (review round 1, finding 2).** The witness and the criterion are unchanged: the gate
now fails on these pads (see "Code review"). What lies at and under each fixed pad origin:

- **The SOC `LandingArea` entities** (`rs_ext_hur-l1.soc`, its CryXML chunk; `out/f10r1/pads/rs_ext_hur-l1.soc.txt`):
  all four have `Pos` z = `-35.999999000000003` (container metres) and `alignDirection="1"`. The two failing pads are the
  two **medium** pads, the two passing ones the two **small** pads:

  | Pad | Entity `Name` | `Radius` | `dimensions` (x, y, z m) | `extraLegalBounds` maxZ | `landingarea.xml` `shipDockingClass` / `dockingClassOverride` | Floor witness |
  |---|---|---|---|---|---|---|
  | `46d590e9…` (the Golem's) | `[PROC]LandingArea_Pad_MedB_…` | 61.652252 | 58, 88, 32 | 30 | 4 / 4 | 5.000 cm |
  | `4e31e085…` | `[PROC]LandingArea_Pad_MedB-001_…` | 61.652252 | 58, 88, 32 | 30 | 4 / 4 | 5.000 cm |
  | `4c4efaeb…` | `[PROC]LandingArea_Pad_SmlB_…` | 41.569218 | 48, 48, 24 | 36 | 3 / 3 | −0.001 cm |
  | `4ec53383…` | `[PROC]LandingArea_Pad_SmlB-001_…` | 41.569218 | 48, 48, 24 | 36 | 3 / 3 | −0.001 cm |

  `landingarea.xml` (the socpak's docking metadata) carries no height or offset field (`enabled`, `allowGroundVehicles`,
  `allowSpaceships`, `canBeUsedBy`, `ATCPriority`, the docking classes, `AIOnly`, `AutoRegister`).
- **The archive's floor placements** (the `.soc`'s IncludedObjects chunk, type 0x10, read straight from the bytes of the
  extracted socpak member, not through the importer; `out/f10r1/pads/soc_tiles*.txt`): each pad's deck is tiled with
  `ext_landingpad_floor_center_32x32x02_b.cgf` (and `…_08x08x02_a` / `straight_08x08x02_a` around it). Under the
  **small** pads every tile is placed at z = −35.999999 m (the pad plane). Under each **medium** pad, the three central
  32×32 tiles (one of them under the pad origin, its origin 18.4 m from the pad's) are placed at **z = −36.050001,
  −36.050003 and −36.049997 m**, 5.000 cm below the `LandingArea`; the medium pads' other 32×32 tiles and all their
  8×8 border pieces are at −36.000 m. So each medium pad's landing surface is a recess 5 cm below its own `LandingArea`
  plane and below the deck around it, in the archive.
- **The saved station level** (a scratch editor probe of `/Game/SC/Hangars/Maps/reststop_ext_rs_ext_hur_l1_a9e4439f`,
  every primitive whose box holds the pad's xy within ±1.5 m of its plane, the render surface found by a ray against each
  mesh's render LOD 0 at the pad origin and 5 m around it; `out/f10r1/pads/probe.json`): at each medium pad the visible
  tile (`ext_landingpad_floor_center_32x32x02_b`, query collision but ignoring the pawn) has its render surface at
  **−4.999 cm**, its game-collision twin (`Instanced_71`, tagged `SCGameCollision`, blocks the pawn, complex as simple)
  at **−5.000 cm**; the tile's marking layer (a no-collision part of the same `.glb`, 0.3 cm thick) rides it 0.7 cm up
  (top −4.28 cm); a neighbouring tile 5 m away is at 0.000. At each small pad the same three parts are at +0.001,
  0.000 and +0.718 cm. The only geometry at or above a medium pad's plane at its origin is the `tint_logo_big` decal
  at +3.125 cm (zero thickness, ignores the pawn). There is **no pad plate or marker without collision** at the
  plane: render and collision agree, and both follow the archive's placement.
- The pose witness above puts each pad's mapped pack pose within 0.06 cm of its authored pose on the observed mount, and
  the gateway puts the level's mapping within 0.003 cm.

**Conclusion.** The 5 cm is **authored in the archive**, not an import, mapping or collision defect: the medium pads'
`LandingArea` entities sit at the same height as the small pads' (−36.000 m), but their central deck tiles are placed
5 cm lower (−36.050 m), in the render geometry and the collision alike. A ship resting on the collision at a medium pad
therefore sits 5 cm below that pad's `LandingArea` plane. Whether F7 rests ships on the authored pad plane or on the
deck under it, and whether the floor criterion should allow an authored recess, is the owner's decision; the 2 cm
criterion is unchanged and the gate fails on these two pads until then. **Decided 2026-12-01: the recess is allowed**
(below, "Owner decision (2026-12-01)"). One correction from the data-derived rule: the 32×32 tile placement under each
medium pad's origin is not the one named above by its origin's distance (18.4 m), but the neighbouring recessed tile
(`rs_ext_hur-l1.soc#284` and `#1930`, their origins 31.3 m from the pad origins): the tile's model bounds run from its
origin to (32, 32) m, so its origin is a corner. The PIE hit instance confirms it (within 0.05 mm of that placement).

**Contact gate** (`scripts/contact_gate.ps1`, the record's packs, rules identical on Windows and in Arch, the PIE run's
streamed packages equal to the record's levels before any probe):

| Run | Environment frame: queries / compared / uncovered / discrete disagreements | Vehicle frame (the C2) | Pad queries covered | Time |
|---|---|---|---|---|
| `c2_hangar` (env 0, start) | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | 200 / 200 | 3 min 46 s |
| `phase1_route` env 2 (start, the large hangar) | 540 / 530 / 10 / 0 | 2,800 / 2,774 / 26 / 0 | 200 / 200 | 1 min 38 s |
| `phase1_route` env 1 (Lorville), **from the candidate with no published record** | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | 200 / 200 | 1 min 48 s |
| `phase1_route` env 0 (Green Glade exterior) | 2,160 / 2,160 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | 800 / 800 | 7 min 12 s |

All four **PASS** (`out/f10c/gate-*/compare.txt`, `environment.txt`). The vehicle frame's 26 uncovered
queries, the same in all four runs, lie near the C2's apertures that are unposed or have no door (itemised in
`compare.txt`); env 2's 10 are `e/landing` queries meeting an Unreal door with no pack aperture (`medical_first-aid_1_a`), none of them a pad query. Each run recorded the
environment's source, level and level digest (`cc0e6531…`, `e1118fc6…`, `78cf1b95…`; `c2_hangar` `013753f4…`). The
env 1 run read `phase1_route.json.candidate` through `-ScenarioRecord=` with the published record moved away
(`SCENARIO record=…phase1_route.json.candidate`), loaded `environments[1]` in place of the start one
(`UCCONTACT environment 1 … in place of the start 2`) and passed its package checks and probes.

**Reproducibility.** A second prep from deleted pack outputs gives the same seven pack digests, and
`sim-pack-merge` of the recorded inputs gives the recorded bundle digest (Checks, "Reproducibility").


### Not verified in PR 1

- **A cooked, archive-free run** (brief §4): packaging happens only on the owner's request. At the next requested
  packaging: inspect the staged contents (the record staged, no `.ucpack`; `package_showcase.ps1` now refuses a package
  that stages one) and launch an existing format-35 scenario without the archive, the source definitions or packs.
  What is verified instead is the editor's record-only startup above (the cooked path selected by `-ScenarioRecordOnly`,
  no archive, no definitions, no packs).
- **The pose of the attached pads** against the posed platform: F7's.
- **Where F7 rests a ship on a recessed pad** (on the pad plane or on the deck 5 cm under it): F7's. The floor witness
  now accepts the authored recess (owner decision 2026-12-01) and passes at all four Green Glade pads.
- **The floor rule's limits**: whether a candidate placement has collision is not read archive-side (a placement
  without collision at the floor height would be named, and the witness would then fail rather than pass); the
  `pad-extent` fallback (no model bounds in the archive) did not occur in these environments.
- The pad-set fixtures (a duplicated or missing pad, a padless environment) are slice B's Rust and prep checks
  (`pad_set_tests.rs`); they were not re-run as separate editor cases.

## Code review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f10-pr1-terra.md`) | 6 (5 P2, 1 P3), fix first | Fixed (below); the floor witness at the two medium pads stays failing, authored in the archive: an owner decision (then the authored recess, below) |
| 2 | Terra (`out/review/f10-pr1-terra2.md`) | 3 (1 P2, 2 P3), fix first | Fixed: the contact gate binds both `pad-set` runs' archive build to the record's `provenance.archive` (`pad-set` prints it first too, so a failing run still names it; a record copy naming another build is refused, `out/f10r3/gate-other-archive5.txt`); a `placement_mm` that is not three finite numbers is refused and a non-finite distance never passes (Rust tests); the floor trace reaches 1 m + 2 cm + 1 cm below the pad, past the deepest accepted floor and its tolerance. Reruns: `pad_` Rust tests 18/18, the editor build clean, `contact_gate.ps1 -Scenario phase1_route -Environment 0` exit 0, floor witness 4/4 (the medium pads 49.998 mm against 50.004 mm, the small 0.005 mm against 0), 800/800 pad queries covered (`out/f10r3/gate-env0.txt`) |
| 3 | Astra (`out/review/f10-pr1-astra3.md`) | 1 (P3), fix first | Fixed: the floor trace segment is one function (`FloorTraceSegment`, 1 m above to 103 cm below) and `UnrealCitizen.Contact.FloorTraceDepth` asserts it crosses a floor 102 cm below the pad (authored 1 m down, collision 2 cm under it) on an upright and a tilted pad, and that a 100 cm segment stops short; editor build clean, the test passes (`out/f10r3/trace-depth.txt`) |
| 4 | Astra (`out/review/f10-pr1-astra4.md`) | 0 | **Merge** |

### Round 1 fixes

1. **The fixed-pad pose witness observes the mount** (P2). `UnrealCitizen.Prepare.Witnesses` composes each fixed pad's
   own SOC pose (`pad-set`'s new `local=` field) with the observed mount (the environment actor for the root mount, the
   imported sub-container's `InteriorAnchors` entry for a child mount) and compares it with the pack pose through
   `level_from_authored`; the four injections are caught (table in "Acceptance witnesses"). `pad-set` no longer falls
   back to the pack's own `Frame` pose for a mount the hierarchy does not place: such a pad is "not witnessed", a
   failure (`pad_set_tests.rs::a_pad_on_a_mount_without_a_placement_is_not_witnessed`, written first: it passed
   silently before the fix, moved frame included).
2. **The floor witness is part of the gate's verdict** (P2). `contact_gate.ps1` takes the expected fixed pads from
   `pad-set` (authored, not attached) and exits 1 unless each has exactly one trace that hit within 2 cm and no other pad
   was traced (`floor_witness … verdict=`, `gate contact_compare_exit=… floor_witness=…` in `environment.txt`). The
   2 cm criterion is unchanged; the two 5 cm pads are investigated above ("The two 5 cm pads").
3. **The world section is bound to the route's name** (P2). `scenario-verify --route-name <name>` (required for a
   record with a world, refused without one; exact comparison). `Problem(Deep)` (prep's candidate check and `-Check`)
   reads `name` from the route file and passes it. Tests: `scenario_verify_tests.rs::the_world_section_is_the_routes_by_name`
   (a renamed world section with the bundle rebuilt and every digest updated is refused; case differs: refused; no name
   with a world, a name without one: refused) and `UnrealCitizen.Prepare.DeepRefusals -UCDeepScenario=phase1_route`
   ("the world section renamed, its digests recorded": the world pack and bundle rewritten with valid trailers, the
   record's digests updated: `FAIL world pack: the world section is "xhase1", the route's name is "phase1"`). Directly:
   `scenario-verify` on the published record passes with `--route-name phase1`, and refuses without it, with `phase2`,
   and for `c2_hangar` given a name (`out/f10r1/scenario-verify-route-name.txt`).
4. **Prep-stage refusals end to end** (P2), through the commandlet, each record and pack set checked unchanged after
   (`out/f10r1/e2e/`):
   - **Another archive.** A second install: a hard link of the LIVE `Data.p4k` in a scratch directory beside a
     `build_manifest.id` naming build `f10r1000-0000-4000-8000-0000000000aa` (the archive's identity is that file,
     `scviewer-core` `build_identity`). Prep `c2_hangar` with `-SimPackCli=<wrapper>`: a test wrapper (outside the
     repository) that runs the real `scviewer.exe` with `--p4k` replaced by the second install. The session resolved
     the LIVE archive (`80cee23f…`); the first child (`sim-pack` of the hangar) read the other one and prep refused:
     `SC_PREPARE_FAILED scenario=c2_hangar scviewer sim-pack "…/hangar_xltop_001.socpak" "…/env-0.ucpack" read archive
     build "f10r1000-0000-4000-8000-0000000000aa", the session's is 80cee23f-e14a-4ecd-8ed8-3b32b208fcd0` (60 s); no
     candidate written, the record and both packs byte-identical. (A pack does not name its archive: this report is the
     only guard, as the brief says.) The link and that build's cache entries were removed afterwards.
   - **A substituted route.** The same wrapper replacing `world-pack`'s `--route` with a copy of `phase1-route.json`
     with the same `name`, frames (bindings) and landing areas and another destination list (the station's quantum
     destination removed). Prep `phase1_route` (levels kept; every environment and vehicle pack written to its
     temporary path first, 10 min) refused at the world pack: `SC_PREPARE_FAILED scenario=phase1_route world-pack
     parsed a route with digest "a2bbaeea…", …/phase1-route.json has 9592466c…`; no candidate, record and the seven
     packs byte-identical.
   - **A non-default paint, record-only.** `c2_hangar.json`'s `skin` set to `"1"` (an index): the real resolver chose
     `Paint_Starlifter_FW_Gold`; prep (410 s, a new vehicle level and traversal clips) published `vehicles[0]`
     `paint_key` `palette/starlifter_fw_gold_ab4f33ff`, level and `vehicle_level`
     `/Game/SC/Ships/Maps/CRUS_Starlifter_C2__palette_starlifter_fw_gold_ab4f33ff`, traversal `Traversal_6778616d`, the
     vehicle pack unchanged (`27415aac…`). `-Check` (the deep paint check with the real resolver): current.
     `record_only_startup.ps1 -Scenario c2_hangar`: `UCRECORDONLY scenario=c2_hangar state=running seconds=16.4
     archive_state=0`, the streamed environment and vehicle packages equal to the record's (the gold-paint level). Then
     the definition, the record and the shared Garage table were restored from copies (the record byte-identical,
     both packs unchanged) and `-Check` reported `c2_hangar` current.
5. **Wrongly typed singular fields** (P2). `FUCScenario::Parse` refuses `name`, `environment`, `vehicle`, `skin`,
   `cargo` and `music` when present and not a string. `SCBridge.Scenario.DefinitionV2` covers an object, a list, a
   number and a boolean for each (24 cases), written first: before the fix 18 of them were accepted
   (`out/f10r1/tests-parse-before`).
6. **Paths with spaces** (P3). `sim-tests.ps1 -ExtraArgs` passes one editor argument per element, quoting a value with
   spaces (`-Key="…"`); `contact_gate.ps1` calls it in-process with its arguments whole. The `c2_hangar` gate below ran
   from a record copy under `out/f10r1/gate inputs/c2 record/` into `out/f10r1/gate c2_hangar/`: the editor's command
   line carried `-ScenarioRecord="…\gate inputs\c2 record\c2_hangar.json"` and `-UCContactPads="…\gate c2_hangar\pads.json"`,
   the scenario subsystem read that record (`SCENARIO record=…/gate inputs/c2 record/c2_hangar.json`) and the gate passed.

### Round 1 runs

| Check | Result |
|---|---|
| Build | **Pass.** `Build.bat UnrealCitizenEditor Win64 Development -Project=<abs uproject> -WaitMutex` (`out/f10r1/ue-build-1.txt`, `-2.txt`, incremental): no warnings. `cargo build --locked -p scviewer-cli`. |
| Rust | **Pass.** `cargo test --locked -p scviewer-core -p scviewer-cli`: 114 passed, 0 failed, 7 ignored (`out/f10r1/rust-tests.txt`). |
| Editor tests | **Pass.** `sim-tests.ps1 -Runs 1 -Filter "SCBridge.Scenario+SCBridge.Prepare+UnrealCitizen.Prepare" -ExtraArgs @('-UCWitnessDoor=HangarDoor_LargeFront-005')` (`out/f10r1/tests-final`): 22 of 22 green in 66 s (`UCWITNESS pads witnessed=4`). `-Filter UnrealCitizen.Prepare.DeepRefusals -ExtraArgs @('-UCDeepScenario=phase1_route')` (`out/f10r1/tests-deep-phase1`): green, 181 s, every case refused with its reason, restored after. |
| `-run=SCPrepare -Check` | **Pass.** `phase1_route` current (42 s, `scenario-verify` with `--route-name`: OK), `c2_hangar` current (14 s), `golem_showcase` current (13 s) (`out/f10r1/check-*.log`). |
| Contact gate | See the table below. |

| Run | Environment frame: queries / compared / uncovered / disagreements | Vehicle frame (the C2) | Fixed pads: floor | Exit | Time |
|---|---|---|---|---|---|
| `c2_hangar` (env 0), spaced paths | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached) | **0** | 140 s |
| `phase1_route` env 2 | 540 / 530 / 10 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached) | **0** | 97 s |
| `phase1_route` env 1 | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached) | **0** | 108 s |
| `phase1_route` env 0 (Green Glade) | 2,160 / 2,160 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | 4 traced once each: `4c4efaeb…`, `4ec53383…` −0.001 cm (pass); `46d590e9…`, `4e31e085…` 5.000 cm (**fail**) | **1** | 418 s |

The env-0 gate exits 1 on the floor witness alone (`gate contact_compare_exit=0 floor_witness=FAIL`; `FAIL the floor
witness at interior/0:rs_ext_hur-l1/46d590e9-…, interior/0:rs_ext_hur-l1/4e31e085-…`), as it must while the two medium
pads' 5 cm recess (authored, above) stands against the 2 cm criterion. The other three runs pass both parts (logs
`out/f10r1/gate*/`, `out/f10r1/*.txt`).

## Owner decision (2026-12-01): the authored recess

**Decision.** An authored recess under a pad is allowed: the floor witness measures each fixed pad against the authored
height of the floor under it, not the pad plane; the 2 cm tolerance is kept. Implemented data-derived, never by asset
name or pad size (brief §6 step 1, `docs/pu/simulation-pack.md` "pad-set"; commit `bff38f7`).

**The rule** (`scviewer-core` `pad_floor.rs`; `scviewer pad-set` prints it). From the environment's SOCs, parsed
independently of the writer, in the pack basis and `pad-set`'s mount composition (mounts whose placement the hierarchy
gives): the placed geometry is every IncludedObjects brush (chunk 0x10, `starbreaker_3d::IncludedObjects`: geometry path,
3×4 transform in the container's Cry frame, `K A K`) and every CryXML entity with a `Geometry@path` (its `Pos` / `Rotate`
parsed exactly, `Scale`). A placement qualifies for a fixed pad when its origin lies at most 1 mm above and at most 1 m
below the pad plane (along the pad's up axis) and its footprint contains the pad origin's horizontal position: **rule
`bounds`** (used for every candidate here): the line through the pad origin along its up axis meets the geometry's
model bounding box, read from the archive (the IVO mesh info of the `.cgfm` / `.cgam` companion or the file,
`starbreaker_3d::parse_skin`), placed by the placement's transform; only when the archive does not give the bounds,
rule `pad-extent`: the origin within the pad's own `dimensions` x/y extent (reported with the reason; not used here).
`floor_drop_mm` is the pad plane's height above the highest candidate's origin; every candidate is printed
(`floor <pad> drop_mm=… named=… rule=… origin_um=… geometry=… id=<mount>/<soc member>#<object index>`), those within 1 mm
of the highest are named. **The verdict** (`pad-set --floor-witness <unreal.json>`, the gate's floor verdict since
`bff38f7`): exactly one PIE trace per expected fixed pad, a hit within 2 cm of `pad plane − floor_drop`, on a named
placement: one of the hit component's tags names its geometry (the importer's mesh-asset tag, the source path with
`_LOD<n>` and another extension) and the hit instance's origin (the PIE run now records the hit component's tags and
the instance's origin in pack millimetres, `placement_mm`) lies within 2 cm of the placement's. A pad without an
authored floor, a missed, doubled or stray trace fails.

**Green Glade** (`phase1_route` env 0, `rs_ext_hur-l1.socpak`; `pad-set` 4.2 s, `out/f10r2/pad-set-env0.txt`; the PIE
run `out/f10r2/gate-phase1-env0/`):

| Pad (`interior/0:rs_ext_hur-l1/…`) | Authored floor (named; `rs_ext_hur-l1.soc#…`, all `ext_landingpad_floor_center_32x32x02_b.cgf`, rule `bounds`) | `floor_drop_mm` | Other candidate (not named) | PIE hit below the plane | Hit (component, instance, tags) | Placement offset | Verdict |
|---|---|---|---|---|---|---|---|
| `46d590e9…` (MedB, the Golem's) | `#284`, origin z −36.050003 m | **50.004** | `#1308` `addon_landingpad_underneath_c`, 1000.000 | 49.998 mm | `Instanced_71` item 1, `…_32x32x02_b_LOD0.glb` + `SCGameCollision` | 0.045 mm | **pass** (−0.006 mm) |
| `4e31e085…` (MedB-001) | `#1930`, −36.050003 m | **50.004** | `#2258` `…underneath_c`, 1000.000 | 49.998 mm | `Instanced_71` item 11, same tags | 0.004 mm | **pass** (−0.006 mm) |
| `4c4efaeb…` (SmlB) | `#1412`, −35.999999 m | **0.000** | `#1613` `…underneath_a`, 1000.000 | −0.005 mm | `Instanced_71` item 8, same tags | 0.015 mm | **pass** (−0.005 mm) |
| `4ec53383…` (SmlB-001) | `#2344`, −35.999999 m | **0.000** | `#2548` `…underneath_a`, 1000.000 | −0.005 mm | `Instanced_71` item 18, same tags | 0.011 mm | **pass** (−0.005 mm) |

The decal at +3.125 cm and the tiles' marking layer are not candidates (above the plane, or part of the tile's own
mesh). **Injected** into copies of this run's Unreal outcomes (`out/f10r2/inject*.json`, `inject.txt`): unchanged,
exit 0; `46d590e9…` hit 3 cm lower (79.998 mm against 50.004): FAIL "+29.994 mm, limit 20 mm", exit 1; `4e31e085…` hit at
the pad plane (the old criterion's pass): FAIL "−50.004 mm", exit 1; `4c4efaeb…`'s hit instance 32 m away (another
instance of the same mesh): FAIL "lies 32000.000 mm from the named placement", exit 1; `4ec53383…`'s hit component tagged
with another mesh (`addon_landingpad_underneath_a`): FAIL "none of the named floor placements", exit 1.

**Runs** (2026-12-01, after `bff38f7`):

| Check | Result |
|---|---|
| Build | **Pass.** `Build.bat UnrealCitizenEditor Win64 Development -Project=<abs uproject> -WaitMutex` (`out/f10r2/ue-build-1.txt`): succeeded, no compiler warnings. `cargo build --locked -p scviewer-cli --bin scviewer`. |
| Rust | **Pass.** `cargo test --locked -p scviewer-core -p scviewer-cli` (`out/f10r2/rust-tests.txt`): 125 passed, 0 failed, 7 ignored. New: `pad_floor_tests.rs`, 11 tests: a level floor (drop 0), a recessed tile whose origin lies off the pad but whose bounds cover it (drop 50 mm, a deeper structure reported not named, a tile beside the pad and one 2 m down excluded), a decal-like entity 3.125 cm above the plane ignored (at the plane it would count, by its GUID), no floor (none), the `pad-extent` fallback, the tag matching; the verdict: the authored recess passes, a 3 cm discrepancy fails (against the recess, at the pad plane, and on a level floor), another geometry or another instance or no instance origin fails, no floor / no trace / two traces / a miss / a stray trace fail, and the Unreal outcome parses. |
| Editor tests | **Pass.** `sim-tests.ps1 -Runs 1 -Filter "SCBridge.Scenario+SCBridge.Prepare+UnrealCitizen.Prepare" -ExtraArgs @('-UCWitnessDoor=HangarDoor_LargeFront-005')` (`out/f10r2/tests-final`): 22 of 22 green, 61 s (`UCWITNESS pads witnessed=4`). |
| `-run=SCPrepare -Check` | **Pass.** `phase1_route` current (45 s, `scenario-verify --route-name phase1` 1.6 s), `c2_hangar` current (16 s), `golem_showcase` current (16 s) (`out/f10r2/check-*.log`). |

| Contact gate | Environment frame: queries / compared / uncovered / disagreements | Vehicle frame (the C2) | Fixed pads: floor | Exit | Time |
|---|---|---|---|---|---|
| `phase1_route` env 0 (Green Glade) | 2,160 / 2,160 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | 4 of 4 pass (table above), `floor_witness … verdict=PASS` | **0** | 444 s |
| `phase1_route` env 1 (Lorville) | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached), PASS | **0** | 113 s |
| `phase1_route` env 2 (the large hangar, start) | 540 / 530 / 10 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached), PASS | **0** | 99 s |
| `c2_hangar` (env 0) | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached), PASS | **0** | 125 s |

Logs `out/f10r2/gate-*/` (`environment.txt`, `compare.txt`, `unreal.json`) and `out/f10r2/gate-*.log`. Every run's
pad queries are all covered (800, 200, 200, 200). The env-0 gate, which exited 1 on the floor witness alone in round 1,
now exits 0.

## PR 2: the Hurston surface mesh

Branch `wp/F10-terrain-mesh` (from `main` after #98): `8d84a32` the `terrain-mesh` command and `scenario-verify`'s
terrain checks (Rust), `3d9bd47` `terrain_mesh` / `terrain_level`, prep step 5, the deep checks and the tests (C++),
`411d314` `phase1_route` with `terrain_mesh`, and the verification and docs after them. Brief §2 (`terrain_mesh`), §3
(`terrain_level`), §4 (the terrain deep checks), §6 step 5, §7 and §8 PR 2.

### What PR 2 adds

- **`scviewer terrain-mesh --pack <bundle> --frame <path> --texels <n> <out.glb>`** (`scviewer-core` `terrain_mesh`,
  archive-free; `docs/pu/simulation-pack.md`). The frame (the definition's structured path below the system root; the
  world section's root segment prepended) must be a world-section frame whose parent chain, itself included, holds
  exactly one `Body` frame with a `terrain` section; the radius is that body's `terrain_radius_um`. Centre: the texel
  containing the frame origin's direction (`uc_rules::terrain::texel`). The `(2n+1)²` vertices are the texel centres'
  exact inverse projection at `R + height_um(sample)`, composed into the frame in `f64` (`p_frame = R_totalᵀ (p_body −
  T_total)`, subtracted first) and written as `p_gltf = C⁻¹ p_pack = (p_y, p_z, −p_x)` in `f32`; two triangles per quad,
  wound counter-clockwise from outside the body in glTF coordinates (decided per triangle on the reference sphere, after
  the mapping); per-vertex normals averaged from the adjacent faces. A window whose rows leave `[0, H)` is refused; the
  columns wrap for the sample and stay unwrapped for the geometry. `--basis-witness` writes the three-marker witness with
  the same glTF writer. Also `world-link` (the link between two world frames, for the editor check) and `digest`.
- **`scenario-verify`**: with `--route <file>` (C++ passes it with `--route-name`), the world pack must hold exactly the
  `terrain` sections of the route's terrain bodies, in route order, when the record's definition has `terrain_mesh`, and
  none otherwise; `terrain_level` exactly then, its `frame` the definition's.
- **Definition** (`FUCScenario::TerrainMesh`): `terrain_mesh {frame, texels}`, requires `world`, `texels` a whole number
  1–64, unknown keys inside it and inside a segment refused; `CheckWorld`: the frame is a kept route frame with exactly one
  body frame listed under the route's `terrain` on its chain (itself included).
- **Record** (`FUCPrepared::TerrainLevel`): `terrain_level {level, frame, mesh_digest}`, round-tripped; `level` is
  `TerrainLevelPath(frame, texels)` (`/Game/SC/Terrain/Maps/<last segment>_t<texels>_<CRC of the frame's canonical form and
  texels>`, derived, never chosen by a name's meaning); it is among `NamedLevels` (so in `level_digests`, the build check
  and packaging). The shallow check: present exactly with `terrain_mesh`, its frame the definition's, its level the derived
  one, a digest, the level current.
- **Prep step 5** (`SCPrepareCommandlet.cpp`, `SCPrepareTerrain`): `world-pack --terrain` when the definition has
  `terrain_mesh`; after the bundle, `terrain-mesh` by the resolved writer on `bundle.ucpack` (its `bundle=` must be the
  recorded bundle digest, its printed BLAKE3 the file's); the glb imported by the environments' importer
  (`FSCMeshImporter::Derive`, `FSCMeshes::Instantiate`; source model kept, saved as `/Game/SC/Terrain/<level>/TerrainMesh`),
  one static mesh actor at the identity without collision, the level saved, then stamped with `mesh=`, `bundle=`,
  `frame=`, `texels=`, `writer=` after the format, build and save id. A level is kept only when its stamp records exactly
  this glb, bundle, frame, texels and writer (and the build).
- **`Problem(Deep)`**: before any child runs, the writer's BLAKE3 must be `provenance.writer` ("the writer changed:
  prepare again", nothing regenerated); after `scenario-verify`, the terrain stamp must equal the record (`mesh_digest`,
  `bundle.digest`, `frame`, the definition's `texels`, `provenance.writer`) and the glb `terrain-mesh` writes again must
  hash to `mesh_digest`.
- **Packaging**: the terrain level is one of `level_digests`' keys, so `package_showcase.ps1` cooks and stamp-checks it;
  with `-SimPackCli`, a terrain record's writer must be that file (its BLAKE3 by `scviewer digest`), also with `-ListOnly`.

### Checks

| Check | Result |
|---|---|
| Build | **Pass.** `Build.bat UnrealCitizenEditor Win64 Development -Project=<abs uproject> -WaitMutex` (`out/f10pr2/ue-build-1..3.txt`): succeeded; the only warnings are the pre-existing `SCViewerSubsystem.cpp:156` C4996 and `UCGrantSubsystem.cpp:421` C4701. |
| Rust | **Pass.** `cargo test --locked -p scviewer-core -p scviewer-cli` (`out/f10pr2/rust-tests.txt`, 2 min 11 s): 138 passed, 0 failed, 8 ignored. New: `terrain_mesh_tests.rs` 10 tests, `scenario_verify_tests.rs` 2 tests (below). |
| Rust, archive (ignored) | **Pass.** `cargo test --locked -p scviewer-core --test terrain_mesh -- --ignored --nocapture` (`out/f10pr2/archive-test.txt`, `vehicle-change-test.txt`): 2 passed (Lorville; the vehicle change). |
| Editor tests | **Pass.** `sim-tests.ps1 -Runs 1 -Filter "SCBridge.Scenario+SCBridge.Prepare+UnrealCitizen.Prepare" -ExtraArgs @('-UCWitnessDoor=HangarDoor_LargeFront-005')` (`out/f10pr2/tests-final`): 25 of 25 green in 55 s (`UCWITNESS pads witnessed=4`; `TerrainView` skips without `-UCTerrainView`). `-Filter UnrealCitizen.Prepare.DeepRefusals -ExtraArgs @('-UCDeepScenario=phase1_route')` (`out/f10pr2/tests-deep-phase1`): green, 311 s, every PR 1 and PR 2 case refused with its reason, then restored. |
| Prep `phase1_route` | **Pass**, exit 0: 682 s, editor peak 13,867 MB (table below). |
| `-Check` | **Pass.** Before the definition changed: the PR 1 record (no `terrain_mesh`) under PR 2's code, its world pack with zero terrain sections: current, 74 s (`out/f10pr2/check-phase1-without-terrain.log`). After the prep: current, 49 s, `scenario_verify OK` 1.5 s, `terrain regenerated 2826d9ab… = mesh_digest` (`out/f10pr2/check-phase1_route.log`). |
| Writer checks | **Pass**, 10 of 10 (`game/scripts/f10_terrain_checks.ps1`, `out/f10pr2/terrain-checks/checks.txt`; below). |
| Contact gates | **Pass**, 4 of 4: `phase1_route` env 0, 1, 2 and `c2_hangar`, exit 0 each (table below). |
| `sim-tests.ps1 -Runs 2` | **Pass** (`out/f10pr2/game-tests`): 42 tests per run, both green (292 s and 121 s), 39 sessions opened and closed in each. |
| Editor check | **Done**: `UnrealCitizen.Prepare.TerrainView`, two screenshots (below). |

### The Lorville mesh (`phase1_route`, `n` = 16)

The ignored archive test (`live_lorville_terrain_mesh`, from the world pack with its terrain as `world-pack --terrain`
writes it) and the prep's own `terrain-mesh` run on the scenario bundle print the same values:

| Value | |
|---|---|
| Frame | `c13:stantonsystem@0;c11:OOC_Stanton@0;c21:OOC_Stanton_1_Hurston@0;c29:ObjectContainer_Lorville_City@0;` (world frame 3) |
| Body | `…OOC_Stanton_1_Hurston@0;` (world frame 2), raster 1024 × 1024, `terrain_radius_um` 1,000,000,000,000 |
| Vertices, triangles | 33 × 33 = 1,089; 2,048 |
| Centre texel | (700, 313), sample 30,245, `height_um` 866,341,344 |
| Centre vertex in the city frame (pack basis) | (1,313.305745, 1,090.902630, 4.432569) m |
| Its distance from the body centre, recomputed through the links | 1,000,866.341344 m: **866.341344 m** above the 1,000 km sphere |
| City origin in the body frame | (−752,434.615701, −328,989.165269, 572,120.273853) m, 1,000,856.298 m from the centre (856.298 m above the sphere), in texel (700, 313) |
| City origin to the centre vertex, along the sphere | 1,705.8 m; the texel is 5,034.6 m by 3,068.0 m there (half diagonal 2,947.9 m): within one texel's footprint |
| Largest coordinate in the patch | 96,113.9 m (the corner; inside `f32`'s ±200 km at 1.6 cm; the brief's "about 85 km" is the edge) |
| glb | 51,552 bytes, BLAKE3 `2826d9abd64d3ce5181bca96c7d2997d3aca92973b3da3eb4d80152f782c89fc` (= the record's `mesh_digest`) |
| Imported mesh bounds (level cm) | X −8,997,616 … 9,611,388, Y −7,427,700 … 7,833,770, Z −596,481 … 123,626 |

### The tests

- **Rust** (`terrain_mesh_tests.rs`), on a synthetic world (the fixture with a city 600 m above a 1,000 km planet,
  rotated, and an entity frame below it, rotated again) and a 96 × 48 terrain: every vertex equals an independent
  computation (Hamilton products `q⁻¹ v q` frame by frame, the projection inverted from its definition, the height in
  `f64`) within 1 µm, at `n` = 4 on the city and 3 on the entity frame, and the centre is the texel the angles give; a
  window centred on column 0 is contiguous across the seam (neighbours one texel apart, the vertex at unwrapped column −1
  sampled from column W−1); a window reaching row −1 (latitude 80°) or row 48 (−80°) is refused, one row less is accepted;
  every triangle's normal and every vertex normal point away from the body centre (three places, one at longitude
  359.5°); a frame under a lagrange point ("has no body frame"), a body without terrain, an unknown frame, `texels` 0 or 65
  and a bundle without a world are refused; the glb parses (`gltf` crate) with `POSITION`, `NORMAL` and `u32` indices equal
  to `(p_y, p_z, −p_x)` in `f32`; the basis witness's markers map back by `C` to pack `+X`, `+Y`, `+Z` at 1 m; a bundle with
  only a vehicle section changed gives a byte-identical glb (also after encode and decode); the link composes outermost
  first, inverts, and is refused upward; `--frame` refuses unknown keys, unknown kinds and an empty path.
  `scenario_verify_tests.rs`: with `terrain_mesh`, the route's one terrain body passes; the same route without
  `terrain_mesh` passes with zero terrain sections; a terrain section the definition did not ask for, a world pack without
  terrain (PR 1's), another body's terrain and a missing `--route` list are refused; a substituted `terrain_level.frame`,
  a missing or stray `terrain_level`, a malformed digest and an unknown key inside `terrain_mesh` are refused.
- **Archive (ignored)**: `live_lorville_terrain_mesh` (the table above); `phase1_bundle_with_a_vehicle_section_changed`
  (after the prep): the Golem's pack with one object of its `vehicle` section removed, the bundle merged again from the
  recorded inputs (`433149c9…` → `fbc5d9a7…`): the glb is byte-identical (`2826d9ab…`, the recorded `mesh_digest`); the two
  packs are written to `out/f10pr2/vehicle-change/` for the editor case below.
- **`SCBridge.Scenario.TerrainMesh`**: parse, `FrameId` (WP-F3's `path_id`), `FrameJson`, `CheckWorld` against a route
  with structured paths. Refused: `terrain_mesh` without `world` ("\"terrain_mesh\" without \"world\""), an unknown key
  inside it ("has the unknown key \"lod\""), an unknown key in a segment, another kind, a segment without its occurrence,
  an empty frame, `texels` 0, 65, 1.5, "16", −1 and absent, a non-object; against the route: a frame with no body on its
  chain ("has 0 body frames …"), a body the route lists no terrain for, a frame the route does not keep, another case; the
  body frame itself is accepted. The record: round trip, the terrain level among the named levels; shallow refusals: no
  `terrain_level`, a substituted frame ("names the terrain frame c1:S@0;c1:B@0;, its definition …"), the level of another
  `texels` ("names the terrain level …C_t8_…, not …C_t16_…"), a malformed digest, no level digest, a missing level, a
  `terrain_level` the definition does not name. `SCBridge.Scenario.ProjectFiles` reads `phase1_route`'s `terrain_mesh`.
- **`UnrealCitizen.Prepare.TerrainBasis`** (the basis witness through the actual import): `terrain-mesh --basis-witness`
  imported by `SCPrepareTerrain::ImportMesh`; in the saved asset's source description the pack `+X`, `+Y`, `+Z` markers
  are at (100.000, 0, 0), (0, 100.000, 0), (0, 0, 100.000) cm, 0.0000 cm off each: the contact gate's mapping (pack
  millimetres ÷ 10 in the level's axes). Also the stamp lines, `QuoteArg` (MSVC rules) and a frame argument with spaces
  and quotes reaching the child whole.
- **`UnrealCitizen.Prepare.DeepRefusals -UCDeepScenario=phase1_route`**, the PR 2 cases (each refused, then restored):

  | Change | Refusal |
  |---|---|
  | the stamp's `texels` alone (16 → 8): a change of texels on the same archive | "was made from texels 8, the record's is 16" |
  | the stamp's `writer` alone: a changed mesh writer with identical inputs | "was made from the writer 0000…, the record's is f666748a…" |
  | the stamp's `mesh`, `bundle`, `frame` alone | "was made from the glb …", "… the bundle …", "… the frame [two segments]" |
  | a substituted `terrain_level.frame` (the body's) | "the record names the terrain frame c11:OOC_Stanton@0;c21:OOC_Stanton_1_Hurston@0;, its definition …" |
  | another `texels` in the definition | "scenario phase1_route changed since it was prepared" |
  | a rebuilt writer (the writer with one byte appended) | "the writer changed (… is 48d98b01…, the record's provenance.writer f666748a…)", and no writer child ran (the log captured during the call has no `SC_PREPARE writer` line) |
  | **input identity**: the bundle with only the Golem's vehicle section changed (`fbc5d9a7…`; the record's vehicle and bundle digests and input updated, so `scenario-verify` passes) | the glb regenerated from it is `2826d9ab…`, byte-identical to the recorded one; the old stamp is refused: "was made from the bundle 433149c9…, the record's is fbc5d9a7…" |

### `phase1_route` prep with the terrain (LIVE 4.10.2)

`UnrealEditor-Cmd "<abs uproject>" -run=SCPrepare -Scenario=phase1_route -AllowCommandletRendering -unattended` from the
repository root (`out/f10pr2/prep-phase1_route.log`): exit 0, **682 s**, editor peak working set **13,867 MB**; every level
from PR 1 kept (stamp format 34, build `80cee23f…`), the terrain level new.

| Step | Wall time | Children (wall time, own peak working set) |
|---|---|---|
| resolve (archive, writer `cargo build`) | 14.9 s | — |
| environments, vehicles, player, traversal (all kept) | 1.8 s | — |
| presentation | 26.6 s | — |
| packs | 561.4 s | `env-0` 248.6 s, 18,627 MB; `env-1` 79.7 s, 9,162 MB; `env-2` 61.1 s, 9,718 MB; `vehicle-0` 157.5 s, 8,265 MB; `vehicle-1` 9.1 s, 2,954 MB; `world-pack --terrain` 3.8 s, 1,126 MB; merge 1.4 s, 719 MB |
| terrain level | 3.0 s | `terrain-mesh` 0.7 s, 665 MB; import and save 2.3 s (2,048 triangles, Nanite) |
| level digests (7 levels) | 7.2 s | — |
| pad check | 8.8 s | `pad-set` 4.3 s, 2.3 s, 2.2 s |
| deep check of the candidate | 36.3 s | `scenario-verify` 1.4 s, 905 MB; `terrain-mesh` (regeneration) 0.7 s, 665 MB |

**Record** (`game/Content/SCPrepared/phase1_route.json`): the environment and vehicle packs are PR 1's, digest for digest
(`env-0` `18e00fa1…`, `env-1` `317bba44…`, `env-2` `7fee320c…`, `vehicle-0` `27415aac…`, `vehicle-1` `81f69f5a…`); the world
pack now carries Hurston's terrain: 2,112,468 bytes, `1687a9982a0f08abe3b3b929a4e935a79ba4ad3b286bcec27c0217d0fc5add0b`
(F3 PR 2's world-and-terrain pack, digest for digest); the bundle 227,037,023 bytes, 9 sections,
`433149c99769346681fd80c8199f8eb8b9448da4a386557c4d3910fbd57fdb12`. `terrain_level`: level
`/Game/SC/Terrain/Maps/ObjectContainer_Lorville_City_t16_996232d0` (level digest `7dbb7311…`, its manifest the level and
its mesh), the three-segment frame, `mesh_digest` `2826d9ab…`. Provenance: archive `80cee23f…`, writer
`f666748afdd1c046521b5d162935a73365407b2dd906199684c75362537af563`, stamp format 34. The terrain level's stamp:

```
34
80cee23f-e14a-4ecd-8ed8-3b32b208fcd0
3BCDBA1345EA1939390A5284A589361D
mesh=2826d9abd64d3ce5181bca96c7d2997d3aca92973b3da3eb4d80152f782c89fc
bundle=433149c99769346681fd80c8199f8eb8b9448da4a386557c4d3910fbd57fdb12
frame=[{"kind":"Container","name":"OOC_Stanton","occurrence":0},{"kind":"Container","name":"OOC_Stanton_1_Hurston","occurrence":0},{"kind":"Container","name":"ObjectContainer_Lorville_City","occurrence":0}]
texels=16
writer=f666748afdd1c046521b5d162935a73365407b2dd906199684c75362537af563
```

**Zero and one terrain sections** (§8 PR 2): the same route (its `terrain` list non-empty) prepared without
`terrain_mesh` (PR 1's record, deep-checked under PR 2's code before the definition changed: world pack `58c14109…`, the
world section alone, current) and with it (this record: world pack `1687a998…`, the world section and one terrain section,
current).

### Writer checks (`f10_terrain_checks.ps1`)

`out/f10pr2/terrain-checks/checks.txt`, 10 of 10: the record's writer is `target/debug/scviewer.exe` (`f666748a…`); a
genuinely rebuilt writer (the CLI's `main.rs` touched, `cargo build -p scviewer-cli --bin scviewer`: `fe828638…`), then
the prep's writer put back with a current time (cargo keeps it); `-Check -SimPackCli=<rebuilt>`: **refused** "the writer
changed (… fe828638…, the record's provenance.writer f666748a…): prepare again" in 41 s **with no writer child** (no
`SC_PREPARE_CHILD` line: neither `terrain-mesh` nor `scenario-verify` ran); `-Check -SimPackCli=<prep's writer>`: current
(45 s; children `scenario-verify`, `terrain-mesh`); a plain `-Check`: current (47 s);
`package_showcase.ps1 -ListOnly -SimPackCli <prep's writer>`: passes (`WRITER ok`, 7 levels and the traversal clips, stamp
format 34, build `80cee23f…`); with the rebuilt one: fails (`WRITER CHANGED … digest=fe828638…`). A first run of the script
failed its plain `-Check` step: the restore kept the copied file's old time, so cargo relinked the target; the script now
sets the time (`out/f10pr2/terrain-checks-1/`).

**Operational note.** The writer's identity is the file's BLAKE3, and cargo relinks `scviewer.exe` (a new BLAKE3) whenever
it rebuilds the binary: after a source change, and also when it is built from an environment whose build fingerprint
differs from the last build's (observed: a build from Git Bash after one from the editor's `cmd`, and `cargo test -p
scviewer-cli`, which builds the binary for its tests). After such a rebuild a plain `-Check` (which builds the target)
refuses `phase1_route` until it is prepared again, as §4 intends; a record prepared with `-SimPackCli=<a kept copy>` is
checked with that copy.

### Contact gates

`scripts/contact_gate.ps1` on the new records (`out/f10pr2/gate-*/`, `out/f10pr2/gate-*.log`), rules identical on
Windows and in Arch:

| Run | Environment frame: queries / compared / uncovered / disagreements | Vehicle frame (the C2) | Fixed pads: floor | Pad queries covered | Exit | Time |
|---|---|---|---|---|---|---|
| `phase1_route` env 0 (Green Glade) | 2,160 / 2,160 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | 4 of 4 pass (49.998 mm on the medium pads against their 50.004 mm recess, −0.005 mm on the small) | 800 / 800 | **0** | 426 s |
| `phase1_route` env 1 (Lorville) | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached), PASS | 200 / 200 | **0** | 112 s |
| `phase1_route` env 2 (the large hangar, start) | 540 / 530 / 10 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached), PASS | 200 / 200 | **0** | 105 s |
| `c2_hangar` (env 0) | 540 / 540 / 0 / 0 | 2,800 / 2,774 / 26 / 0 | none (1 attached), PASS | 200 / 200 | **0** | 127 s |

The same numbers as PR 1's runs (the environment and vehicle packs and levels are PR 1's; level digests `cc0e6531…`,
`e1118fc6…`, `78cf1b95…`, `013753f4…`). The gate builds `scviewer-cli` itself (`contact_gate.ps1`, from its own
environment), and that build relinked `target/debug/scviewer.exe` (`99413feb…`): the prep's writer `f666748a…` was put
back afterwards (copied with a current time; `cargo build` from the editor's `cmd` then reports it fresh and keeps it),
which the operational note above describes.

### Editor check (§7)

`UnrealEditor-Cmd "<abs uproject>" -ExecCmds="Automation RunTests UnrealCitizen.Prepare.TerrainView" -TestExit="Automation Test Queue Empty" -unattended -nosplash -nopause -nosound -UCTerrainView=<repo>/out/f10pr2/view/terrain.png`
(D3D12, RTX 4090; `out/f10pr2/view/run.log`, 40 s, green). The test loads the record's terrain level, finds every
environment frame of the world section below the terrain frame (one: Lorville's XL top hangar interior,
`…/lorville_sp_ext/4b02b14a…`, bound to `hangar_xltop_001_lorville.socpak`), takes its link from the city frame from
`scviewer world-link` (the command's library: translation (−119.5258, −7,975.4675, 187.6875) m, a 180° turn about Z), and
streams `environments[1].level` in at that link composed with the inverse of its `level_from_authored` ((−16,000.008, 0,
11,542.979) cm): level transform yaw 180°, translation `t − R·t_level`. Transient lights (a sun with a sky atmosphere and a
real-time sky light) and two scene captures, saved as PNG; nothing is saved to the levels. The nearest terrain vertex to
the hangar frame's origin is 1,417.1 m away horizontally and 100.0 m below it: the mesh is the 5 km × 3 km raster, so the
city's own ground at hangar scale is not in it (presentation only, §7).

![The terrain level with the Lorville XL hangar placed through the world links, 25 km out](wp-f10/terrain-wide.png)

![Closer: the hangar level above the terrain mesh](wp-f10/terrain-near.png)

### Not verified in PR 2

- **A cooked run with the terrain level** (packaging only on the owner's request): `-ListOnly` lists it, its stamp
  checked; the cook itself is not run.
- **F9's placement** of the terrain level at the frame's position in the running game: F9's. The editor check places it
  in the editor from the record and the world links only.

### PR 2 code review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f10-pr2-terra.md`) | 3 (2 P2, 1 P3), fix first; the executable BLAKE3 judged a sound writer identity | Fixed: `f10_terrain_checks.ps1` builds the rebuilt writer in its own target directory (`target/` never touched, nothing to restore); `package_showcase.ps1 -ListOnly` takes the writer's digest from the engine (`SCPrepare -WriterDigest=<exe>`), never from the writer, and a file that would report the recorded digest is refused; `terrain-mesh` adds radius and height checked, a non-positive or overflowing sum refused (two Rust tests; 12/12 `terrain_mesh` tests). The radius fix changed the CLI's source, so `phase1_route` was prepared again with the new writer (`abc47788…`, 568 s; every pack digest and the bundle `433149c9…` unchanged), then `f10_terrain_checks.ps1`: 11/11 (`out/f10pr2/writer-checks-r1b.txt`) |
| 2 | Terra (`out/review/f10-pr2-terra2.md`) | 1 (P2), fix first | Fixed: `package_showcase.ps1` writes the digest command line itself (`-WriterDigest="<path>"`, the quote right after `=` as `FParse::Value` reads it, through `Start-Process`); `-ListOnly -SimPackCli` from `out/f10pr2/writer path with spaces/`: the prep's writer passes (`WRITER ok`, `LISTED … levels=7`), the rebuilt one is refused; `f10_terrain_checks.ps1` keeps the spaced case |
| 3 | Astra (`out/review/f10-pr2-astra3.md`) | ASTRA3 | ASTRA3_OUTCOME |
