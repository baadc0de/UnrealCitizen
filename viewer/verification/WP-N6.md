# WP-N6 verification: simulation pack from prep, Unreal vs Linux contact (N6b)

Brief: [`docs/work-packages/WP-N6-simulation-pack-contact.md`](../../docs/work-packages/WP-N6-simulation-pack-contact.md).
This is the **Contact** gate of `docs/04-persistent-universe.md` §6. Pack format and queries:
[`docs/pu/simulation-pack.md`](../../docs/pu/simulation-pack.md).

## Tolerances (registered before the first Unreal run)

This section was written and committed before the comparison ran for the first time. It is not changed afterwards. If a
value proves wrong, a later section says so and gives its own justification from asset scale.

**Asset scale.** The C2 pack's hull box is 94.4 × 70.4 × 23.1 m (half extents 47,175, 35,202 and 11,542 mm about
(−5,456, −8, −2,839)). Its farthest vertex lies 52.6 m from the frame origin. The `c2_hangar` environment's pad lies
111.8 m below the hangar's frame origin. The scripted probes stay within 10 m of the hull box or 25 m of the pad.

**Error budget per contact.**
- Pack lattice: every vertex is rounded to 1 mm on each axis, so it moves at most 0.5 mm per axis and 0.87 mm in
  space. A face moves at most 0.87 mm along its normal.
- Unreal vertices: Unreal stores collision as float32 centimetres in each component's frame. At the largest
  coordinates above (5,263 cm in the C2's frame, 11,180 cm if a hangar component's frame were the hangar's origin), the
  float32 spacing is 0.005 mm and 0.010 mm. Chaos returns the sweep distance as float32 centimetres. At the probes'
  ≤ 10 m travel this is ≤ 0.001 mm.
- Chaos solver: GJK sweeps and ray-triangle tests converge to well under 0.1 mm at this scale. The budget allows
  0.1 mm.
- Sum: ≤ 0.98 mm. Orrery spike #1044 measured a 1 mm p99 and a 3 mm maximum for float32 trimesh rays at up to 217 m,
  twice this range, on raw distance along random ray directions (not projected on the normal).

**Values.**

| Quantity | Tolerance | Why |
| --- | --- | --- |
| Contact separation: `|d_U − d_R| · |n_R · û|` (travel difference projected on the rules' contact normal; raw `|d_U − d_R|` for a contact at zero travel) | ≤ 2 mm | Twice the 0.98 mm budget, in whole millimetres. Surface error lies along the normal, so travel error grows as 1/cos at grazing incidence. Raw Δd is reported as well. |
| Gear clearance (gear support rays, which are head-on) | ≤ 2 mm | As above. |
| Contact normal | ≤ max(5°, atan(2 × 0.87 mm / h)), where h is the smallest altitude of the rules' hit face | 5° is twice the 2.5° tilt that 0.87 mm gives over the smallest probe radius, 20 mm. A face smaller than that tilts by its own quantization bound. Normals are not compared for contacts at zero travel, where neither side defines a unique normal. |
| Hit object | The rules' object, or an object whose own first contact is within 2 mm of the rules' first contact, has a face within 2 mm of Unreal's contact point | Contacts closer than the tolerance cannot be ordered. A contact on a seam belongs to both objects. |
| Discrete outcomes: hit/miss per query, hit object, walk grid membership, all gear supported per descent | Exact | The gate requires zero disagreements. |

**Boundary rule (discrete outcomes).** A hit/miss or grid membership difference counts as a disagreement unless the rules
themselves decide both ways for inputs within the 2 mm tolerance. The perturbed inputs are: the shape grown or shrunk
by 2 mm (a ray grows into a 2 mm sphere), the end moved 2 mm along the travel, and the probe moved ±2 mm across the
travel. For grid membership they are the axis moved ±2 mm along each axis and its half length changed by ±2 mm. Such
cases are counted and listed as *boundary*, not hidden. A support decision that differs only because one of its rays is
a boundary case is also boundary.

**Coverage rule.** Unreal poses each aperture through the game's door path: the doors of the aperture's placement entity,
played to the endpoint. If Unreal cannot pose an aperture, every query whose swept box meets that aperture's collision
(closed and open) is counted as *uncovered* and not compared. Uncovered queries are listed per frame.

**Collision class.** The pack carries the game's CryPhysics colliders that block an actor. They are P3's pawn obstacles,
with render triangles only for assets without physics records. The Unreal side therefore queries the primitives of the
frame's actor tree that block `ECC_Pawn`, never visibility or camera traces. The hull set is the root's colliders
(`SCHullCollision`), the deck set is the rest, and the walk set follows the pawn rule.

The constants live in `crates/uc-conformance/src/gate.rs` (`TOLERANCE_MM`, `NORMAL_DEG`, `LATTICE_OFFSET_MM`).

## Verdict

The runs are from 2026-11-30 on the development machine: Ryzen 9 9950X3D and RTX 4090, Windows 11. The editor is the
SCViewer fork of UE 5.9 (`scviewer/5.9`), running the UnrealCitizen editor target with `-nullrhi`. Arch is the WSL2
`archlinux` distribution with Rust 1.100.0, `x86_64-unknown-linux-gnu`, `-Ctarget-cpu=x86-64`. The archive is LIVE
4.10.2. These numbers are from the run after Codex Terra's review (`out/review/n6b-terra.md`, "merge after fixes").
Its four findings and their fixes are listed below; the earlier numbers are superseded.

| Item | Result |
| --- | --- |
| Prep writes the packs | **Pass.** `-run=SCPrepare -Scenario=c2_hangar` and `-Scenario=golem_showcase` write `<level>.ucpack` beside each prepared vehicle and environment level, checked in C++ against the digest the writer printed. The scenario record carries both digests. |
| Windows and Arch load the prep-written packs with identical digests | **Pass.** `uc-bot --pack` reads the record's digest from every pack on both. The full rules output is byte-identical on both: SHA-256 `6C9F7059…23599E` for `c2_hangar`, `669B9E40…FC14D` for `golem_showcase`. |
| A mismatched digest is refused | **Pass**, on both targets. A pack with one byte flipped fails ("simulation pack checksum mismatch"). `uc_create_with_pack` accepts each pack under its recorded digest (`UC_OK`) and refuses it (`UC_INCOMPATIBLE`) with one digest bit or one pack byte flipped. |
| **Contact gate** (C2 deck with its rear ramp and doors at both endpoints; the hangar's landing pad) | **Pass.** Coverage: 2,774 of the C2's 2,800 queries and all 540 pad queries are compared, and 26 are uncovered (itemized below). Among the compared queries there are zero discrete disagreements, 10 of 10 support decisions agree, and every geometric value is within the registered tolerances. Two witnessed boundary cases are listed. |

## The packs from prep

| Scenario | Asset | Pack beside the level | Bytes | Content digest |
| --- | --- | --- | ---: | --- |
| `c2_hangar` | `CRUS_Starlifter_C2` | `Content/SC/Ships/Maps/CRUS_Starlifter_C2.ucpack` | 3,073,970 | `ed09a612fabca303b8488726db55ad3cb9cdb2206f19bc2c079c605caaded2a6` |
| `c2_hangar` | `hangar_xltop_001.socpak` | `Content/SC/Hangars/Maps/hightech_a_hangar_xltop_001_7a0f83b0.ucpack` | 17,058,007 | `cd353faddfab8e17cf143e4a87eb080ffbebfc62d0287ce498be1913ccbb7bc0` |
| `golem_showcase` | `DRAK_Golem` | `Content/SC/Ships/Maps/DRAK_Golem.ucpack` | 463,287 | `1fa6aeb5029ec6ffa5aaabb5e3920b7a9481922232f8217884ad1fc9ef1c85a6` |
| `golem_showcase` | `hangar_smltop_001.socpak` | `Content/SC/Hangars/Maps/hightech_a_hangar_smltop_001_23097751.ucpack` | 5,208,642 | `ca1d2c09efe73bc90c1ebd8d2b10fac05a4869923b554f6649d604477fc128e2` |

The writer added about 15 s (C2) and 3 s (Golem) to a prep run whose levels were current (`out/n6/prep7-*.log`). The
environment digests equal N6a's witnesses. The vehicle digests changed with the writer fixes below.

## Contact gate (`scripts/contact_gate.ps1 -Scenario c2_hangar`, `out/n6/gate-c2-final2`)

The script holds 2,800 vehicle queries and 540 environment queries:
- **Deck drops, along-ship sweeps and hull approaches**, each at the initial apertures and with every aperture with
  endpoints open.
- **Aperture probes:** 28 apertures with endpoints, probed through their largest closed and open faces at both
  endpoints.
- **The rear ramp:** its deck (the aperture with the largest walkable *moving* surface, `child/61 … Rear_Ramp`) at both
  endpoints, and a pawn walking it in 500 mm steps.
- **The pawn rule** along and across the ship.
- **Pad queries:** 10 scripted descents onto the pad with all-gear-supported decisions, and pad drops.
- **Seeded random sweeps.**

Unreal run `4fd400b923f84c188657987d51a8977a` answered all of them for the script's packs.

| Frame | Queries | Compared | Uncovered | Both hit | Both miss | Discrete disagreements | Boundary (witnessed) | Ties | Outside tolerance | Decisions (disagree) | Raw Δd max / p99 | Separation max / p99 | Normal max / p99 | Gear clearance max |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- | --- | --- | --- | --- |
| Vehicle (C2) | 2,800 | 2,774 | 26 | 1,019 | 1,755 | **0** | 2 | 14 | 0 | — | 7.69 / 2.19 mm | 0.89 / 0.77 mm | 4.88° / 0.16° | — |
| Environment (hangar pad) | 540 | 540 | 0 | 302 | 238 | **0** | 0 | 0 | 0 | 10 (**0**) | 0.53 / 0.49 mm | 0.52 / 0.39 mm | 0.00° / 0.00° | 0.02 mm |

**Coverage.** Of the C2's 46 apertures:
- 28 have endpoints and a door, posed and verified in every group. This includes the rear ramp, the front ramp and
  doors, the elevator doors and the interior doors. Each door was at its state with its driving clip layer stopped at
  its end. The diagnostic distance between each door's own collision box and the pack's endpoint box is at most 1.1 mm.
- The landing gear is checked as presented, open. Its 6 closed-state probes are uncovered.
- 17 apertures have no Unreal door. They are interior doors and lockers the pack keeps at rest, and they are reported
  unposed for every group.
- Six Unreal doors have no pack aperture (four modular locker doors and the two bridge component doors). Their regions
  are uncovered.

The 26 uncovered queries are itemized in `compare.txt`, one `UNCOVERED <query>: <reasons>` line each with every reason
that applies (regenerated from this run's outputs after Terra's second review):

| Reason | Queries |
| --- | ---: |
| The landing gear (`EntityClassDefinition.CRUS_Starlifter_C2/Landing_Gear`) wanted closed: never posed. These are `v/aperture/0/{closed,open}-face/closed/{ray,capsule,box}`. | 6 |
| An aperture unposed in every group (no Unreal door): six of the 17 are met. `…/1216 …-011` 2, `…/1219 …-008` 2, `…/1221 …-009` 2, `…/1225 …-010` 1, `interior/5:modular_c2/222 …Breachable-001` 1, `interior/7:top_deck_c2_Add/0 …-000` 2 (`v/ramp/{closed,open}/drop/7-{0,2,5,7}/capsule`, `v/random/21`, `v/random/250`). | 10 |
| Unreal modular locker doors with no pack aperture: `v/drop/{initial,open}/{5,7}-5/{capsule,box}` and `v/walk/{initial,open}/y/1`. Each meets two or three locker boxes, and every box is listed. The two bridge component doors meet no query. | 10 |
| **Total** (each query has one reason class) | **26** |

On the environment, every door was posed and verified by its clip state. The diagnostic box distance is large for
three of them: the two cargo pads (4.5 m), the roof door (12 cm) and the ship elevator (7.3 cm). Their membership
differs from the pack's (parts riding their frames). All 302 pad hits on the ship elevator's deck still agree within
0.53 mm.

**The two boundary cases**, with their witnesses as saved:
- `v/walk/initial/y/0` and `v/walk/open/y/0`. The pawn capsule grazes `Tail_Right` within its 1 mm band; the rules miss
  it at radius 299 mm. Unreal passes it and hits `Body` at 30,241.56 mm. Witness: the capsule shrunk by 2 mm gives
  `Body` at 30,252 mm with normal (−0.402, 0.226, −0.887), Unreal's object and normal.

## Review fixes (Codex Terra, `out/review/n6b-terra.md`)

1. **Aperture coverage.** Previously, any catalog clip with an aperture's open tag could pose an unmatched aperture,
   and doors mismatched after the retries still counted.
   - Clip apertures are now bound to their owner and fragment (`<owner>/<fragment>`).
   - A door's endpoint is verified (state, and its driving clip layer stopped at its end).
   - Unmatched or unestablished apertures, doors mismatched after the retries, and Unreal doors without a pack aperture
     make their queries uncovered. Uncovered queries are itemized and excluded from the pass count.
   - The aperture region is its *moving* objects, because the gear's root keys tag static parts too. The rear ramp
     selection uses the same measure.
   - Coverage on the C2 stays at 2,774 of 2,800, the rear ramp included, so this is still the "C2 deck with an
     animated ramp or door".
2. **Boundary rule.** A boundary case now needs a witness: a perturbation whose first contact is what Unreal reports.
   That is no contact where Unreal missed, or else the object at Unreal's contact point, the separation within the
   tolerance plus the perturbation's own 2 mm, and the normal within its limit.
   - Hit/miss flips must reach Unreal's contact point.
   - Regression tests (`gate.rs`): a valid graze with Unreal's later contact as its witness is a boundary case; the
     same graze with a later contact 60 mm late, or at no pack face, is a disagreement; a hit/miss flip elsewhere along
     the sweep is a disagreement; outcomes for another script are refused.
   - The witnesses are printed in `compare.txt`. The hull-top case of the previous run no longer occurs (the pack
     changed), and no new disagreement appeared.
3. **Golem pack.** Real fix, not marking: the writer now derives the presented poses.
   - The landing gear is open as `RestOnLandingGear` shows it: every `Landing_Gear` clip carrying `Compress`, merged by
     name. The Golem's legs were at rest before.
   - Reversible door clips tagged both `Open` and `Close` close at their first keys (the weapon racks).
   - The root's own doors and panels are apertures `<root>/<fragment>` (entry door, component panels, fuel port,
     personal storage). The harness had mapped those seven Unreal doors to the gear and opened them.
   - An empty seat rests as the seat runtime presents it (its `SeatState` Retract or Deploy clip).
   - Regression tests in `crates/scviewer-core/tests/sim_pack.rs`, one per rule.
   - The repeated Golem comparison is below.
4. **`contact_gate.ps1`.**
   - The output directory must be new or empty.
   - Unreal's output must not exist before the run, the editor test run must exit 0, and the output must be newer
     than the launch.
   - The output must carry this run's id (`-UCContactRun`) and the record's pack digests. The comparator refuses
     outcomes whose digests differ from the script's.

## Second review (Codex Terra, `out/review/n6b-terra-r2.md`)

- **Empty-seat clip selection.** The lookup required neither the `SeatState` fragment nor the runtime's choice. It now
  follows `ASCVehicle::PlayFragmentAt` (`motion::fragment_play`): the `SeatState` fragment only, a positive option
  weight, clips binding the seat, no aliases, and the seat's own clips first. Of the options, the heaviest is taken,
  ties by key. Each clip ends at its last keys, or its first when played backwards. Tests were written first and failed
  first: `an_empty_seat_plays_only_its_seatstate_fragment` (competing same-tag fragments and a zero-weight option) and
  `an_empty_seat_retracted_by_playing_backwards_rests_at_the_first_keys`. The writer output is **unchanged** for both
  vehicles (C2 `ed09a612…`, Golem `1fa6aeb5…`), so the gate runs stand.
- **The uncovered report.** Every uncovered query is now listed with all its reasons, and per-class totals are given
  (table above; regression test `every_uncovered_query_is_listed_with_all_its_reasons`). The C2 report lists all 26.

## History before the review

- **r1:** 141 disagreements. Causes: the gangway ground stop (held off at the authored endpoint), the registrar
  re-presenting the front doors (fenced door path), and unmatched interior doors.
- **r2:** 21 disagreements. The C2's landing gear was retracted in the pack.
- **r3–r5:** the harness's clip snaps moved the C2's turrets.
- **r6:** 0 disagreements under the first amended rule, which the review replaced with the witness rule.

The object-level graze remains a declared widening of the registered boundary rule's scope. The witness now ties it to
Unreal's contact. The registered tolerance values are unchanged.

## `golem_showcase` (`out/n6/gate-golem-final2`, not a gate asset)

- **Coverage:** 2,290 of 2,296 Golem queries compared. The 6 uncovered are the landing gear's closed state.
- **Discrete:** 0 disagreements, down from 60 before the writer fixes.
- **Geometric:** separation within 0.91 mm. One query in two states is **outside tolerance**:
  `v/hull/*/2-1/0-0/ray` has a normal 26.75° off.
  - The ray meets the `m_body_rear` face at a 0.14° incidence.
  - Unreal hits the neighbouring face. A ray grown by 2 mm reproduces Unreal's face exactly: normal (−0.334, −0.893,
    −0.303) at 3,359 mm.
  - It is a grazing case the registered normal rule does not cover, and it is reported as outside, not reclassified.
- **The small hangar's pad agrees:** 540 queries, separation within 0.78 mm, 10 of 10 decisions.

## Deferred

- **Intermediate ramp and door poses.** Pack v1 carries the endpoints only; mid-stroke needs keyed motion, which is a
  format change.
- **Gangway ground stop** (WP-G1). The canonical rule needs it from pack data.
- **The closed (retracted) landing gear in Unreal.** It is never posed, so its probes are uncovered.
- **17 C2 apertures without an Unreal door, and six Unreal doors without a pack aperture.** Both are uncovered.
- **Grazing-ray normals** (the Golem case above).
- **An RPC route.** The Unreal half is an editor automation test.
- **Packaged builds.** Packaging happens only at the owner's request.

## Commands

```powershell
UnrealEditor-Cmd game/UnrealCitizen.uproject -run=SCPrepare -Scenario=c2_hangar -AllowCommandletRendering -unattended
UnrealEditor-Cmd game/UnrealCitizen.uproject -run=SCPrepare -Scenario=golem_showcase -AllowCommandletRendering -unattended
powershell -ExecutionPolicy Bypass -File scripts/contact_gate.ps1 -Scenario c2_hangar -OutDir out/n6/gate-c2-final2
powershell -ExecutionPolicy Bypass -File scripts/contact_gate.ps1 -Scenario golem_showcase -OutDir out/n6/gate-golem-final2
powershell -ExecutionPolicy Bypass -File scripts/check_determinism.ps1     # PASS 8 cases 22 ticks, Windows = Arch
powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 1 -Filter "SCBridge.Scenario+UnrealCitizen.Contact"
cargo test --locked -p uc-pack -p uc-rules -p uc-conformance -p uc-bot
cargo test --locked -p scviewer-core --test sim_pack
```
