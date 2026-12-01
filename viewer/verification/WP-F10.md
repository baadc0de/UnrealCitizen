# WP-F10 verification — scenario and content (PR 1: multi-environment scenarios)

Brief: `docs/work-packages/WP-F10-scenario.md`. Contracts: `docs/pu/simulation-pack.md` (the scenario bundle,
`scenario-verify`, `pad-set`, `pack-json`) and the record (`game/Source/UnrealCitizen/Public/UCScenario.h`:
`FUCPrepared`, record format 35, stamp format 34). Archive: LIVE `4.10.201.48085`, build
`80cee23f-e14a-4ecd-8ed8-3b32b208fcd0`, auto-discovered (the LIVE install's `Data.p4k`).
Logs: `out/f10/` (slices A and B) and `out/f10c/` (slice C), gitignored.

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
| Witnesses | Gateway **pass** (0.003 cm, 0.0008°); floor **2 of 4** fixed pads within 2 cm (two at 5.000 cm, data); contact gate **pass** on all four runs. See "Acceptance witnesses". |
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

**Floor** (at the fixed pads, in PIE: `contact_gate.ps1 -Environment 0`, `-UCContactPads`): a trace from 1 m above each
mapped pad origin down its up axis against the exterior's pawn-blocking collision. In the test's editor world the loaded
levels' saved collision had no bodies (none of the exterior's 34,951 query-enabled primitives had a physics state, also
after `RecreatePhysicsState`), so the witness runs in the contact gate's PIE world, where the collision is live:

| Pad (`interior/0:rs_ext_hur-l1/…`) | First hit below the pad plane | Within 2 cm |
|---|---|---|
| `46d590e9…` (the Golem's gate pad) | 5.000 cm | **no** |
| `4e31e085…` | 5.000 cm | **no** |
| `4c4efaeb…` | −0.001 cm | yes |
| `4ec53383…` | −0.001 cm | yes |

All four hit the same primitive (the exterior's instanced deck collision), and all four pad poses are the authored ones
within 2 cm, 0.1° and 2 cm at the unit-axis endpoints (`pad-set --pack`); the gateway puts the level's mapping within
0.003 cm. So two pads are authored 5 cm above the deck's collision while the other two lie on it: a fact of the data,
not of the mapping, and the contact gate's 800 pad queries on this environment agree with the rules (both hit the same
deck). The witness's 2 cm limit is not met at those two pads; whether F7 rests ships on the authored pad plane or on
the collision below it is F7's (and the owner's) decision. Lorville's and the large hangar's pads are attached (F7's; no
trace).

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
- **The floor witness at two of Green Glade's four fixed pads** (above): 5.000 cm, not within 2 cm; an owner decision.
- `c2_hangar` re-prepared with a non-default skin starting record-only (brief §8 "Paint"): the deep paint check is
  covered by `UnrealCitizen.Prepare.DeepPaint` (a stand-in resolver) and runs on every `-Check`; no second C2 paint was
  prepared.
- The prep-stage archive tests (a child given another `--p4k`, a route with the same bindings but another destination)
  and the pad-set fixtures (a duplicated or missing pad, a padless environment) are slice B's Rust and prep checks; they
  were not re-run as separate editor cases here.
