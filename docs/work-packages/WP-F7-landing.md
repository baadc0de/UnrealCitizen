# WP-F7 — Pad spawn, departure, approach, touchdown and C2 clearance

Phase 1, wave 3 (`docs/work-packages/WP-F0-phase1-plan.md`, row F7). F1 gave the registry and the tick dispatch, F2 the
pack format, F3 the world section (frames, landing areas, the coarse elevation map), F4 the flight-model seam and swept
hull contact, F5 gravity, the atmosphere and the spinning body frame, F6 the quantum leg to Hurston's arrival point and
F10 the multi-environment scenario. F7 lands, in `crates/uc-rules/src/landing/`:
- **the pads**: every authored `Pad` pose of a bound environment as a content resource with a stable identity, its
  volume and its canonical grant and occupancy state;
- **the rest pose**: where a ship stands on a pad, on its gear support points, from data (`landing::rest`, which
  replaces WP-F8's stand-in `uc_rules::placement::resting`);
- **contact on the gear**: the ship's contact body becomes its hull box plus one point per gear support, so a
  descending ship stops on its gear, not on its hull;
- **touchdown, settling and lift-off**: a canonical landed state, decided by the client's gear-contact rule;
- **the Pad grant in the rules**: the registrar's pad leases enter the session as trusted transitions; a ship spawns on
  a pad only under its grant, and a touchdown records whether it was cleared;
- **hangar doors**: the content-frame apertures (a hangar's roof or front door) as canonical state, opened by order;
- **environment membership**: ships entering and leaving environment frames (the hangars, the station exterior);
- **the approach**: a corridor above the coarse elevation map, its clearance margin computed and recorded, flown by a
  deterministic brain under the reference model;
- **the C2 clearance runs**: swept clearance through approach, door, gear and elevator in both hangars, per obstacle;
- **the contact gate's extension**: route coverage named, the rest pose and the approach compared with Unreal.

**Acceptance (F0, row F7).** "`scripts/contact_gate.ps1`: zero disagreements, **with route coverage named**: the
queries that cover the Green Glade departure pad and the selected Lorville landing area are listed and counted as
covered. End-to-end rule outcomes on the route: the Pad grant acquired before spawn and touchdown and released after;
the approach corridor's clearance margin over the elevation map recorded; the gear-support decision on the selected
pad. The C2: swept clearance through approach, door, gear and elevator in both hangars, reported per obstacle with its
margin." §17 PR 3 states how each item is measured. The seam's exits that need F7 run again with the substitute model
(F0, "F4's exit test for the seam").

**Sources.**
- The briefs and their amendments: WP-F3 (§2 landing areas, §3 terrain, "Amendments": the hangar pads' attachment risk),
  WP-F4 (§1 the seam and capabilities, §6 swept contact), WP-F5 (§2.4–2.5 links and crossings, §3 gravity, §4 the
  atmosphere), WP-F6 (§7 the arrival, §16 owner question 1, §18 PR 3), WP-F8 on `wp/F8-capsule` (§4.5 the broad phase,
  §6.2 apertures, §8 the scenario split and the resting stand-in), WP-F10 (§2 placements, §6 the pad witnesses, §9);
  `docs/pu/simulation-pack.md`; `viewer/verification/WP-N6.md` (the contact gate and its tolerances), WP-N5 (the Pad
  grant), WP-N3 and WP-N7 (`docs/pu/data-inventory.md`, `docs/pu/planet-data.md`); the code at `0616667`.
- **The prepared packs** of `phase1_route` (`game/Content/SCPacks/phase1_route/`, gitignored, LIVE `4.10.201.48085`),
  read for this brief with `uc_pack` and `uc_rules::contact` (§1's table).
- **DataCore**, LIVE `4.10.201.48085`: `VehicleLandingGearSystem` (`DRAK_Golem_LandingSystem`,
  `CRUS_Starlifter_LandingSystem`), `EntityClassDefinition.LandingArea`, `LandingPadSize`, and the route's
  `landingarea.xml` records (in F3's world section).
- **The client**, cited as `StarCitizen.exe 4.10.201.48085 sub_<addr>`, for what it does with these records. The brief
  describes its behaviour in its own words; the implementation is our own. Every value comes from data; the one client
  constant used (the contact count, §6.2) is cited.

**Provenance in this brief.** As in F5 and F6: **Sourced** when the values come from data and the law is the client's,
cited; **Declared** when F7 had to choose, with the reason and a register row (§19); §20 lists every declared item with
its trigger and consequence. A value used only by a verification procedure (a probe height, a path candidate) is a
**comparison input**, not a game value, as WP-N6 registered its probe sizes.

## Deliverables, in order

1. **PR 1 — data: the `landing` section and the content resources.** Section kind 9 (`landing`, schema 1) for every
   ship: its `VehicleLandingGearSystem` in full, every leaf classified, joined to the vehicle section's support points
   (§2). The ruleset's ship requirement `(landing, 1)`. Pads and content-frame apertures as content resources with
   64-bit identities, the pad table (orientation, volume, usability), environment boxes, the broad phase (§3). Prep,
   `scenario-verify`, the archive test, every prepared scenario re-written. **Its behaviour changes are admission only**
   (review r1, finding 14), each classified in §17 PR 1's compatibility check (r4 lists all of them, review r3,
   finding 19): a ship pack without `landing`, or whose landing data fail §2's admission, is refused at session
   creation; a bundle is refused for a zero or colliding content resource id, a landing area naming an unusable pad, an
   environment section beyond F8's extent, a body whose guards fail (§3.3), a cluster whose carry charges or frame
   coordinates exceed §3.3's bounds, or more pads or frame apertures than §15 admits. The vehicle section's support
   points move to the sanitised spring (§2), a content change. No state, command, event,
   receipt, encoding or `RULES_VERSION` changes; the lanes and the mint rule that use resource ids change in PR 2, with
   the commands that use them (§3.1). Acceptance: §17 PR 1.
2. **PR 2 — the pad rules.** The rest pose (§4), contact on the gear, the far rule and the contact set (§5), the landed
   state (§6), the Pad grant, spawn and occupancy (§7), content-frame doors (§8), the ABI, registry encoding and
   checkpoint versions (§9), the corpus, the real-pack rules tests, determinism and cost. WP-F8's stand-in is replaced.
   Acceptance: §17 PR 2. **Provisional on owner questions 3 and 4** (§22): PR 2 implements the recommended answers
   (a touchdown without the grant is recorded uncleared; hangar doors open by explicit order); §22 names the contracts
   and tests each answer would change.
3. **PR 3 — the approach and the route.** Environment membership (§10), the corridor and its margins (§11), the
   approach brain and the route witness (§12, built for the owner's answer to WP-F6 §16), the C2 clearance runs (§13),
   the contact gate's extension and route coverage (§14), the attached-pad witness, `viewer/verification/WP-F7.md`.
   Acceptance: F0's exit check (§17 PR 3).

Each PR builds, has its own exit and advertises only what it completes. **F7 is done when PR 3 passes.**

**Numbering** (review r1, finding 14). A number is allocated when the **first PR that introduces it merges**, and never
changes after: pack section kinds at the PR that adds the section (F7's PR 1, F8's PR 1), and commands, events, the
ABI version, the registry encoding, the checkpoint version and `RULES_VERSION` at the PR that adds the commands (F7's
PR 2, F8's PR 2). Between F7 and F8, **whichever such PR merges first takes the lower numbers**, independently for the
two groups; the other package renumbers on its branch before it merges. F8's planned numbering (kinds 7–8, commands
22–25 with 23 reserved, ABI v3.4, encoding 5, checkpoint v7, `RULES_VERSION` 5, no events) is fixed on its branch.
The body of this brief is written for the left column; each PR states its final numbers in its description and in
the contracts it amends.

**Capability bits are fixed, whatever the merge order** (coordinator's decision on review r2, finding 1): 65,536 is
merged as `UC_CAP_FP_MODE` (#105); WP-F8 reserves 131,072 (`UC_CAP_WALK`) and 262,144 (`UC_CAP_WALK_GRANTS`); **F7 takes
`UC_CAP_LANDING` = 524,288** (2¹⁹), and 1,048,576 if it ever needs a second bit (it does not). r2's table gave F7 the
merged FP-mode bit in one order and F8's reserved bit in the other. **The bit is a library capability only** (review
r3, finding 7): `uc_get_api` advertises it in the library's mask, which it receives from no caller; a session
negotiates no capability bits. What a caller receives is selected per `uc_read` call by its read tier (§9). PR 2
asserts at compile time that the merged mask (every `UC_CAP_*` in `records.rs` at #105), F8's two reserved bits and
F7's bit are pairwise disjoint, and that `uc_get_api` advertises `UC_CAP_LANDING`.

| Item | F8's PR first (as written below) | F7's PR first |
|---|---|---|
| Pack section kind (PR 1) | 9 `landing` | 7 `landing` (F8's become 8 and 9) |
| Commands (PR 2) | 26 `UC_PAD_LEASE`, 27 `UC_PAD_SPAWN`, 28 `UC_ENV_DOOR` | 22, 23, 24 (F8's become 25–28) |
| Spawn and door refusal tags | 27, 28 | 23, 24 |
| Events (`UcEvent.code`, PR 2) | 72 `UC_LANDED`, 73 `UC_LIFTED`, 74 `UC_SUPPORT_LOST`, 75 `UC_PAD_VACATED` | the same (F8 has no events) |
| Capability (PR 2) | `UC_CAP_LANDING` = 524,288 | the same (bits are fixed) |
| ABI (PR 2) and its read tier (§9) | v3.5, tier 5 | v3.4, tier 4 |
| Registry encoding, checkpoint, rules (PR 2) | encoding 6, checkpoint v8 (`UCN1CP08`), `RULES_VERSION` 6 | encoding 5, checkpoint v7 (`UCN1CP07`), `RULES_VERSION` 5 |
| World and terrain schemas | terrain schema 2 (PR 3, §11.2); the world section is unchanged | the same |

The mixed case (F7's PR 1 before F8's PR 1, F8's PR 2 before F7's PR 2) combines the two columns' rows by group. F8's
broad phase (`uc-rules/src/broad.rs`, WP-F8 §4.5) is shared: whichever lands first owns it (§3.4).

## 1. What exists (from the code and the packs)

- **The slot.** `crates/uc-rules/src/landing.rs` holds its module header only (F1's skeleton). `Rules::step`
  (`lib.rs`) runs stages 2–5; stage 6 is `World::advance`'s F5 crossings and F6's arrival (`world.rs`).
- **Ship contact** (`hull.rs`, F4 PR 2): one box per ship asset, the hull box (`contact::hull_box`: the `Hull` layer's
  enclosing box), against its content frame's environment section (`Hull` and `Deck` layers, apertures at their
  pack's initial state), conservative advancement with `C` = 1 mm, `Q` = 2 mm, at most 256 samples, every triangle
  of the environment evaluated (no broad phase: F4 §6 left it to F7). Contact runs only while the ship's parent frame
  binds an environment section.
- **Gear support points.** Each vehicle section carries `supports` (`id`, `point`, mm, ship frame): the target-length
  endpoint of each landing-gear spring in its authored helper frame (`docs/pu/simulation-pack.md`, "Contact sources").
  Nothing in the rules reads them; `uc_conformance::gate` and `uc-bot --landing` use them for pad descents.
- **Pads.** An environment section's `Pad` poses (`id` = `<mount>/<EntityCryGUID>`, `initial` transform, an optional
  `motion` between two endpoints of an aperture, `dimensions_mm` from `landingarea.xml`). F3's world section names
  three landing areas on the route (one pad each) with their recorded docking fields.
- **Grants.** The registrar (`ucsim/src/registrar.rs`, `uc_rules::grants`) has `Resource::Pad(u64)` (N5); the game keys
  it by "the environment request path and the ship elevator part's name" (WP-N5). The session reads only
  `FlightControl` leases (`ucsim/src/session.rs`) and turns them into `UC_PILOT` system commands.
- **Apertures of content frames.** F4 evaluates them at their pack's initial state; WP-F8 §6.2 keeps them there
  ("Content-frame apertures (hangar doors) stay at their initial state", Declared).
- **Frames.** F5 decides membership of **body** grids by end position at stage 6. A hangar's grid is `WholeFrame`
  (F3, Declared), so nothing decides when a ship enters a hangar frame; today a ship has contact with a hangar only if
  it was created in it.

**The packs, measured** (prepared `phase1_route`, LIVE 4.10.201.48085; root = the ship's pivot; z along the pad's up
axis; "surface" = the first upward `Deck` face under each gear):

| Item | Value |
|---|---|
| Golem supports (mm) | front (5,391, 0, −2,643); rear left (−2,511, −1,790, −2,636); rear right (−2,511, 1,811, −2,636) |
| C2 supports (mm) | front (1,800, 0, −16,250); left (−22,826, −27,432, −16,265); right (−22,826, 27,434, −16,265) |
| Hull boxes (centre; half extents, mm) | Golem (611, 2, 38); (7,698, 3,730, 2,144). C2 (−5,456, −8, −2,839); (47,175, 35,202, 11,542) |
| Lowest gear below the hull box's bottom | Golem 537 mm; C2 1,884 mm: with hull-box contact alone the gear would sink that far into a deck |
| Landing gear aperture (`<root>/Landing_Gear`) | `initial_open` true on both (presented compressed, open) |
| Green Glade gate pad `46d590e9` (env 0) | 88 × 58 × 32 m, yaw about 170°, fixed; all three Golem gear surfaces 50 mm below the pad plane (F10's authored recess); open sky above; nearest walls 35.8 m (sides), 48.1 m (front), 83.9 m (rear) from the Golem's box at rest |
| Lorville XL pad `49ea16e7` (env 1) | 272 × 160 × 64 m, identity basis; rides the ship elevator (aperture `child/16:utl_hangar_ship_elev_xl_a`, initially open): `initial` = open endpoint 115.5 m below the frame origin, closed endpoint 104.0 m lower; gear surfaces +7 mm |
| Lorville roof | aperture `child/15:hangar_door_top_xl_inner_a`, **initially closed**, 108.3 m above the pad: the Golem's box at rest meets it after 103.5 m of vertical travel, the C2's after 83.1 m; with it open the column to the sky is clear |
| Large hangar pad `4cb68bf3` (env 2) | 128 × 72 × 48 m, identity basis; elevator `child/6:utl_hangar_ship_elev_lrg_a` (initially open), 64.0 m of travel; front door `child/7:hangar_door_front_large_half` initially closed, 61.2 m ahead of the C2 at rest along the pad's +X; ceiling 36.3 m above the C2's box |
| Environment boxes (mm) | Lorville x [−24,000, 344,000], y ±128,005, z [−221,249, 8,005]; large hangar x [−217,135, 3,864], y ±80,005, z [−62,423, 79,544] |
| The Lorville pad in Hurston's frame | 1,000.886575 km (1,000,886.575 m) from the centre: **886.6 m** above the 1,000 km reference sphere; its up axis within 0.29° of the local radial (r1 corrected the unit, finding 16; §17 PR 3 asserts the consistency) |
| The coarse map at the Lorville pad | texel (701, 316), **898.8 m**: the pad lies 12.3 m **below** the coarse surface; the 3 × 3 block's maximum is 913.3 m; 3,067.6 m within 16 texels (texel 5.1 km E–W × 3.1 km N–S at 34.45°) |
| Docking classes (`landingarea.xml`) | gate pad 4 (override 4), large hangar 5, Lorville 6 |
| The C2 on Green Glade's medium pads | its hull box overlaps pad fixtures at rest (the medium pad is 88 m long; the C2's box 94.4 m) |

**What the client does** (the research behind §2, §6 and §7):
- **Gear springs are simulated by its physics engine**, not by game code: each `VehicleLandingGear.spring`
  (`lengthTarget`, `lengthMin`, `lengthMax`, `stiffness`, `damping`, `springBone`, `offset`, `rotationalOffset`,
  `followBoneAnimation`) is sent as one landing-gear parameter block per gear (`sub_14560ee00`, `sub_145667ff0`). Before
  sending, the client swaps a reversed `lengthMin`/`lengthMax`, uses `lengthMin` for a target ≤ 0 and clamps the target
  into `[min, max]`. The force law inside the engine was not traced.
- **Landed** is purely gear contact: the client counts the gears whose physics status reports contact and compares the
  count with **min(gear count, 3)** (`sub_142bd6b30`; the item path `class_148ab0f98__vf9` → `sub_14568a620`; the state
  `sub_142bc59b0`). No speed or time threshold was found. A display ship (vehicle state 4) skips physics and reports
  every gear at `lengthTarget`, in contact (`sub_142bd6b30`, `sub_142b68bc0`; medium confidence).
- **A landing area's volume**: x and y centred on the pad by its `dimensions`, z from just below the pad up to
  `dimensions.z` (`sub_145ed7870`); vehicles entering and leaving it raise events (`class_148ba50e0__vf75`, `__vf76`).
- **Pad fit** compares the pad's docking class (the largest `LandingPadSize` that fits its dimensions, `sub_144b38760`)
  with the ship's class, read from its item definition (`sub_144b3b5a0`; inferred to be `SItemDefinition.Size`: Golem
  2, C2 5), not from its geometry (`CanVehicleLand`, `class_148ba50e0__vf246`).
- **ATC timers** (time to land, stay, reservation) are DataCore data (`SCAirTrafficControllerDataManagerParams`);
  no player approach path is flown by the client (only AI ships follow landing splines).
- No check of ship size against door or elevator dimensions was found.

## 2. Data: the `landing` section (kind 9, schema 1; PR 1)

**Why.** Touchdown needs each gear's reach beyond its target-length endpoint, and the pack carries only that endpoint.
The client's lengths are data (`lengthMin`, `lengthTarget`, `lengthMax`). Following the owner's 2026-12-01 rule for
flight data (`docs/04-persistent-universe.md` §8: what a rule needs goes into the pack now, the rest carried), F7
carries the whole landing-gear record.

**What it holds**, per ship, in the order of the vehicle section's `supports`:
- the system record's name and GUID, and its scalar leaves (`altitudeToExtraGears`, …);
- per gear with a spring: the **support id** it joins (the vehicle section's `supports[i].id`, one-to-one), and every
  leaf of `VehicleLandingGear` and its `spring`;
- the gears without a spring (the writer gives them no support point today, `metadata.rs`): their bone names, carried.
  They are not gears for any rule (`n` counts the gears with a spring, which are exactly the supports); none on the
  route (the archive test asserts it).

**The wire layout** (review r3, finding 12), schema 1, bincode in declaration order as kind 6 (`uc-pack`'s
`quantum.rs`); `Signed` is the raw `f32` bits type kind 6 uses:

```
Landing { system: String, system_guid: [u8; 16], scalars: Vec<(String, Signed)>,  // record-schema order
          gears: Vec<Gear>, springless: Vec<String> }
Gear    { support: String, bone: String, spring_bone: String,
          raw_lengths: [Signed; 3],          // lengthMin, lengthTarget, lengthMax as authored
          lengths_mm: [i64; 3],              // min, target, max after the sanitation, F2's rounding
          stiffness: Signed, damping: Signed, offset: [Signed; 3], rotational_offset: [Signed; 3],
          follow_bone_animation: bool, mass: Signed }
```

A ship with no landing system writes `system` empty, `system_guid` zero and every list empty (`n = 0`). PR 1's codec
test pins this layout with golden bytes for a two-gear synthetic system and the empty one.

**The inventory** (a committed file, `crates/scviewer-core/src/landing_inventory.rs`, the archive test walking the
record schema both ways as WP-F5 Appendix A's does; classes U used, C carried, X not carried with a reason, Z checked
empty):

| Path | Class | Type | Use |
|---|---|---|---|
| `gears[].spring.lengthMin`, `.lengthTarget`, `.lengthMax` | U | lengths, mm (F2's rounding: the `f32` widened to `f64`, half away), after the client's sanitation (above): `min ≤ target ≤ max` | the contact band (§6.2), the rest search (§4) |
| `gears[].spring.stiffness`, `.damping`, `.offset`, `.rotationalOffset`, `.followBoneAnimation`, `gears[].mass` | C | raw `f32` bits (triples in record order), flag | carried for a later contact model (D22) |
| `gears[].bone`, `gears[].spring.springBone` | C | `Name` | the join's evidence |
| `altitudeToExtraGears` and the other scalar leaves of `VehicleLandingGearSystem` | C | raw `f32` bits | carried |
| animation fragment and tag names, `geometry`, `scopeContext` | X | — | presentation |

The raw bits of the three lengths are carried too, so the sanitation is checkable (decode recomputes the mm values).

**The join: one sanitised spring for both outputs** (review r3, finding 12). Today the writer derives each support
point from the gear's attachment and the **raw** `lengthTarget` (`sim_pack/metadata.rs`, `supports`), while the band
is `max − target` after the sanitation, so for a sanitised record the point and the band would start from different
targets. PR 1 changes the writer: it sanitises each spring once (the client's order: swap a reversed min and max, a
target ≤ 0 becomes the min, then the clamp into `[min, max]`), and derives **both** the support point (attachment,
offset, rotational offset, the sanitised target, in the authored helper frame as today) and the landing entry from
that one spring; the raw lengths stay in the entry as evidence. A support without a gear entry, or the reverse, is a
writer error naming the ship. A vehicle section whose support point changes by this is a content change classified
in §17 PR 1 (`CHANGED_BY_F7_PR1`, naming the ship and gear); on the route no target is sanitised (§2's values lie in
order), so the Golem's and the C2's points are unchanged (asserted). The archive test re-derives each support point
from the record's **sanitised** target independently of the writer and requires the vehicle section's point exactly;
it prints each spring's axis and its angle to the ship's −Z (expected near 0 for the three ships; §6.2's band is
measured along the body's −Z, Declared).

**Admission** (session creation): at most 32 gears per ship (the contact bitmask, §6); after the sanitation,
`0 ≤ min ≤ target ≤ max ≤ 2²⁰` mm (1,048 m) per gear; the join complete (every support has exactly one gear).

**Requirements.** The ruleset requires `(landing, 1)` of every ship, beside `(quantum, 1)` and the flight model's
pairs (`Requirements::of`). A pack with kinds 1, 3 and 6 only is refused (`UC_INCOMPATIBLE` at creation, a denied
`Create` after), tested. A ship with no landing system writes a section with zero gears; it has no gear contact (§5)
and never lands (§6).

**Writer, prep, verify.** `scviewer-core/src/landing_data.rs` from the flight writer's join; `sim-pack` writes a ship
pack's sections as `vehicle`, `flight`, `quantum`, `landing` (and F8's `interior`), all under the record name; F10's
`scenario-verify` contract becomes exactly those kinds. Prep re-writes every scenario's packs, bundles and records
(`c2_hangar`, `golem_showcase`, `phase1_route`, `phase1_clearance`).

**The values on the route** (sanitised, mm; target / min / max; the band `max − target`):

| Ship | Gear | Lengths | Extension band |
|---|---|---|---|
| Golem | front | 690 / 300 / 1,000 | 310 |
| Golem | rear left, rear right | 1,210 / 826 / 1,527 | 317 |
| C2 | front | 8,625 / 7,430 / 9,500 | 875 |
| C2 | left, right | 8,640 / 7,403 / 9,700 | 1,060 |

(Read from the records for this brief; the archive test is authoritative.)

## 3. Content resources: pads and frame apertures (PR 1)

### 3.1 Identity

A **content resource** is a pad (a `Pad` pose of an environment section bound to a content frame) or a **frame
aperture** (an aperture of such a section). Both are derived from the authenticated bundle, so the pack digest
identifies them.
- **Ordinals.** Content frames in id order; within a frame's section, its `Pad` poses in pack order (pads), and its
  apertures in pack order (frame apertures). Pads of all frames form one list; so do frame apertures.
- **Resource id** (`u64`): the first eight bytes, little-endian, of BLAKE3 `derive_key("UnrealCitizen content resource
  v1")` over `kind byte (1 pad, 2 aperture) ‖ u64 length ‖ the environment section id ‖ u64 length ‖ the pose or
  aperture id` (UTF-8). An environment section is bound by at most one frame (F3 §6), so the pair is unique in a
  bundle.
- **Admission.** `Content::new` refuses a bundle in which a resource id is zero, or two resources share one, naming
  both. (The check is tested on a synthetic id table; no collision is expected.)
- **Uses.** The id is a pad's registrar key (`Resource::Pad(id)`, the registrar's resource kind `UC_PAD` = 3, which is
  unchanged), the lane of `UC_PAD_LEASE` and `UC_ENV_DOOR` (§7.1, §8),
  and what a spawn names (§7.3). **Lanes stay disjoint from entities** (PR 2, with the commands that use the lanes): a
  `UC_CREATE` or `UC_PAD_SPAWN` with a requested id equal to a content resource id is `DENIED`, and F1's mint cursor
  skips content resource ids as it skips live and tombstoned ones (an amendment of WP-F1's minting rule; tested at a
  forced cursor). A requested id that is tombstoned is re-created at its generation plus one, as F1's create does
  (WP-F1 §1, `Create`; review r3, finding 2). PR 1 computes the ids and admits the bundle only; nothing in PR 1 reads them during
  a tick.
- **The game** (F9) keys its pad grants by this id, not by the request path and bay part name of WP-N5's table (a
  requirement on F9, §21).

### 3.2 A pad's frame, orientation, volume and usability

For each pad, once at session creation:
- **Frame**: the content frame that binds its section. Pad coordinates are that frame's (pack mm × 3,600,000 s-units).
- **Transform**: the `initial` transform: origin `O` (mm) and basis columns `a₁, a₂, a₃` (ppm). A pad with `motion`
  stands at its `initial` endpoint: F7 keeps every aperture that carries a pad at its initial state (§8).
- **Usable** when it has `dimensions_mm` (each ≥ 1 and ≤ 2²⁵ mm) and its basis is a rotation within the ppm lattice:
  `|aⱼ·aⱼ − 10¹²| ≤ 2 × 10⁶` for each column, `|aᵢ·aⱼ| ≤ 2 × 10⁶` for `i ≠ j`, and `det > 0` (exact `i128`). An
  unusable pad stays in the table (it has an identity and a grant) but never takes a spawn or a touchdown (§7). All six
  route pads are usable.
- **Orientation** `q_pad` (row F7-1): the basis as `f64` (`aⱼ ÷ 10⁶`), Shepperd's method (the branch on the largest of
  the trace and the three diagonal entries, ties to the lower index), then F4's `Quat::normalise` (row 8, canonical
  sign). `M_pad = q_pad.matrix()` (F4 row 5) is the pad's quantised rotation; its third column, scaled to ppm (row
  F7-4), is the pad's **up** `u_pad`.
- **Volume** (the client's shape, `sub_145ed7870`): in pad coordinates `|x| ≤ dₓ/2`, `|y| ≤ d_y/2`, `0 ≤ z ≤ d_z`
  (mm, exact; `d` = `dimensions_mm`). A point is tested by carrying it into pad coordinates with `M_padᵀ` from `O`
  (F4's `rotate_t`, row 9's rounding) and comparing exactly in s-units. The client's 0.01 m extension below the pad is
  left out (Declared: a spawn whose pivot would be below the pad plane is refused, §4 check 3, and a touchdown records
  only a pad whose volume holds the pivot).

### 3.3 Environment boxes and clusters

Each environment section's **box**: the integer AABB (mm) of every triangle of every layer, both endpoints of every
aperture included. Computed once; used by the contact set (§5.3), membership (§10) and the corridor's gate (§11).

The **cluster** of a frame `F` (review r1, finding 6): let `A(F)` be the nearest ancestor-or-self of `F` that is a body
frame or the root; the cluster is every environment frame below `A(F)` whose path up to `A(F)` crosses no other body
frame. Every link between two frames of one cluster is a static content link (bodies are the only spinning links, F5
§2), so a pose carried between them is F4's link algebra. On the route: Lorville's hangar is the only environment of
Hurston's cluster; Green Glade's exterior and its large hangar are in the root's cluster.

**The carry error at the body's points, computed per tick** (review r2, finding 9; review r3, finding 9). Carrying a
ship's pose into another environment's coordinates (§5.3) carries its pivot by F4's link algebra and composes its
orientation with each link's quaternion, requantised (F4 row 8); the body's points are then formed from the carried
pose. Against the exact carried body, the error has two parts per rotated link of the path:
- **position**: `3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1` s-units, F5's per-link bound `3 · 2⁻³¹ |d| + √3/2` with `‖d‖₂ ≤ ‖d‖₁`, `d` the
  carried pivot's offset from that link's child origin, the larger `‖d‖₁` of the tick's start and end positions;
- **attitude**: `⌈R_s ÷ 2²⁶⌉ + 1` s-units, `R_s` the body's reach (§5.1) in s-units. The requantised composed
  quaternion (half a lattice step per component: a rotation error below 2⁻²⁸) and the three quantised matrices
  involved (F4's `ε = 3 · 2⁻³¹` each) differ from the exact carried rotation by less than `9 · 2⁻³¹ + 2⁻²⁸ < 2⁻²⁶` in
  operator norm, applied to a point at most `R` from the pivot. r3 charged only the pivot, so a long body at coincident
  link origins was charged a few s-units while its tip moved by the attitude error.

**`E_carry`** is the sum over the path's rotated links. A link adds nothing only when its rotation acts exactly on the
lattice: the identity, or a half turn about a coordinate axis (one quaternion component ±2³⁰, the others zero: a
diagonal ±1 matrix). Any other rotation, half turns about other axes included, is a rotated link. On the route
Lorville's hangar link is a half turn about z (exact); the city's, the station's and the large hangar's are general.
`E_carry` enters every margin it touches (§5.2, §5.3) and is **capped at `E_carry,max` = 2²⁰ s-units (0.291 mm)**, which
keeps F4's evaluation error plus the carry (0.9 + 0.3 mm) below `Q`. The order is fixed: the contact set is decided
first, with the uncapped `E_carry` in each query's growth (§5.2); the ship then **holds** (F4's hold: pose unchanged,
velocity and rate zero; Declared, §20) when an environment **in** its contact set has `E_carry` above the cap.

**Static charges: an admission bound** (review r3, finding 9). Part of `E_carry` is fixed by geometry, whatever the
motion: a ship at rest anywhere it could touch `E′` has `d` within `E′`'s box grown by the bundle's largest reach
`R_max`. Admission computes this **static charge** `S(F, E′)` (both parts, zero motion) for every frame `F` and every
environment `E′` of each cluster, and requires **`S ≤ 2¹⁹` s-units**, half the cap (Phase 1 restriction: trigger and
consequence in §20). The cap can then be reached only through motion: the tick's displacement adds to `‖d‖`, and with
`L` rotated links on the path the remaining 2¹⁹ needs `‖Δ‖₁` above `2⁵⁰ ÷ 3L` s-units, about 104 km ÷ `L` in one tick.
r3 claimed this from velocity alone, which a stationary ship near an environment behind a far-off intermediate frame
origin contradicts; the bound now excludes that geometry. **On the route** (measured on the prepared packs for r4,
`R_max` the C2's 66,134 mm): Lorville's hangar from Hurston's frame 13.5 µm (the city's link, `‖d‖₁` up to 9.0 km),
from the city or the hangar 0; Green Glade's exterior from L1, the star or the root 23.0 µm (the station's link,
15.8 km), from the large hangar 24.7 µm; the large hangar from the station 1.8 µm, from L1, the star or the root 8.7 µm
(two general links). The largest, 88,789 s-units (24.7 µm), is 17 % of the bound.

**Cluster coordinates: an admission bound** (review r3, finding 6). Each environment's box, carried into every frame of
its cluster, lies within ±2⁶² mm of that frame's origin (route: at most 1.2 × 10¹³ mm, 2⁴³·⁴, Green Glade's boxes in the
root frame). It gives a refused carry a sound outcome (§5.3).

**Bodies: guards instead of margins** (review r2, finding 3; review r3, finding 5). F5 moves a ship into or out of a
body's frame only by its end position at stage 6, and a crossing can be refused, so contact must not depend on it.
r3 built guards only for bodies with environments below them, which left a ship in a body with none (an empty
cluster) free to reach a sibling station's environment during stage 5. **Every body `B`** now has guards, computed
at admission:
- **inner `ρ_B`** (a body with environments below it): the largest distance from `B`'s centre of any corner of those
  environments' boxes carried into `B`'s frame, rounded up to the metre, plus 1 m;
- **outer `σ_B`** (every body): the smallest distance from `B`'s centre to any environment box not below `B` (one below
  another body counted by that body's inner sphere, `|c| − ρ`), less 1 m; unbounded when there is none.

At stage 5, before contact, with `E_B` the carry error of `B`'s centre into the ship's frame (§3.3's formula,
uncapped; a body's centre is its link's translation):
- a ship **not** in `B`'s frame or below it **holds** (F4's hold) when its tick's reach box (§5.2) comes within
  `ρ_B + E_B` of that centre;
- a ship in `B`'s frame or below it holds when its reach box's farthest point lies beyond `σ_B − E_B`.

Both tests are exact and stay in range (review r3, finding 6): per axis first, a gap above the radius in s-units
decides with no squaring (F5's exit test does the same), and only then the squares, in `u128`, every gap at most the
radius. Radii are clamped to 2⁶³ − 1 s-units (a smaller outer radius only holds earlier, which stays sound; Hurston's
`σ_B` is 4.6 × 10¹⁸ s-units, below it), so the three squares sum below 3 · 2¹²⁶.

**A hold is safe; progress comes from slack** (review r3, finding 5). A held ship has zero velocity, so its next tick's
displacement is at most one tick's velocity change from rest: the model's change, at most 2⁴¹ v-units per body axis
(F5), plus gravity, at most 2³¹ µm/s² (F5-4), so `‖Δ‖₁ < 2⁴³` s-units (2.44 km). Admission requires both **slacks**,
`r_B − ρ_B` (the grid radius less the inner guard) and `σ_B − (r_B + h_F5)` (the outer guard less F5's exit
threshold), to be at least **`2 · (2⁴³ s-units + R_max + C + Q + 1 mm + ⌈E_B⌉)`** (the factor 2 > √3 covers the reach
box's corners). Then:
- **inner**: a ship outside `B`'s grid sphere that held starts its next tick at least the slack from the guard sphere,
  cannot reach it from rest, moves on, and enters the sphere by its end position, where F5 enters it, or refuses and
  retries every tick (the ship is then inside the sphere, and holds recur only while its reach would cross the guard).
  r3 stated the retry without this argument; a ship held outside the sphere has no entry to retry but resumes from rest;
- **outer**: the same with F5's exit.

The guards therefore never trap a ship; they can cost it ticks (Declared, §20). Every environment below `B` lies inside
its inner sphere and every other environment beyond its outer sphere, so no ship's reach box meets an environment of
another cluster, and the contact set (§5.3), which looks only at the ship's own cluster, misses nothing. **On the
route** (measured for r4): Hurston is the only body; `ρ_B` = 1,001,013 m (the Lorville box's farthest corner at
1,001,011.2 m), inner slack 998,987 m; `σ_B` ≈ 1,289,035 km (Green Glade's exterior), outer slack ≈ 1,287,035 km;
the required slack ≈ 5.0 km.

### 3.4 The broad phase

F7's contact against Green Glade's exterior (4.7 million triangles) is impossible without one. F7 adopts WP-F8 §4.5's
`broad.rs` unchanged where F8 has landed it (static bounding-volume hierarchies per section, integer node AABBs, both
aperture endpoints tagged, a query returning every eligible triangle whose AABB meets the query AABB in `(object,
endpoint, triangle)` order); if F7 lands first, its PR 1 lands that design as written, and F8 consumes it. F7 adds no
tree of its own. Its queries are:
- **ship contact** (§5): the tick's swept body box (below), filtered by each aperture's current collision (§8);
- **gear rays** (§4, §6): the ray's AABB. `contact::sweep` with a ray already culls by its AABB, so a ray through the
  broad phase returns exactly what the full scan returns (tested against it).

PR 1 tests every query against a brute-force scan (F8's tests if it owns the module), and records the build time and
memory on `phase1_route`'s bundle against F8's `20 N + 32 T` bound.

## 4. The rest pose (`landing::rest`, PR 2)

`rest(content, vehicle, pad, facing) → Result<Rest, Refusal>`, a pure function of content. It is the pose a spawn uses
(§7.3), the pose the contact gate's placement check compares with (§14), and it **replaces WP-F8's
`uc_rules::placement::resting`** (WP-F8 §8, "Declared until F7's rule lands").

**Pure geometry, state passed explicitly** (review r2, finding 11). r2's signature hid two state reads (the current
aperture collision and other live ships). r3 splits them:
- **`rest(content, vehicle, pad, facing, apertures) → Result<Rest, Refusal>`** is a pure function of its arguments:
  `apertures` is an explicit snapshot of every frame aperture's open state (the content state's aperture part, §9),
  and it runs checks 1–5 below, which read only environment geometry under that snapshot.
- **`spawn_check(state, rest, pad, actor)`**, inside `UC_PAD_SPAWN`'s execution (§7.3), reads the live state at that
  command's place in stage 1 (after the commands before it in log order): the grant, the occupancy and check 6 (other
  ships).
- **Who passes which snapshot.** A spawn passes the state's apertures at its execution; the corridor (§11.3) passes
  each candidate snapshot of its finite aperture search, and the plan keeps the rest pose under the accepted one;
  F8's callers and the contact gate's placement check pass the pack's initial states. Each records the snapshot it
  used, so a caller reproduces the result from the arguments alone.

**Inputs.** A usable pad (§3.2); a vehicle with a landing section whose gear count `n ≥ 1` and whose landing-gear
aperture is initially open (§5.1); `facing` 0 (the ship's +X along the pad's +X) or 1 (along −X; a half turn about the
pad's up: `q = q_pad ⊗ (0, 0, 2³⁰, 0)`, canonicalised). The client aligns a landing ship's forward with the nearer of
the pad's forward and backward (`sub_145ebe060`); a spawn names it.

**The search.** Let `M = q.matrix()` and `u` its up in ppm (row F7-4). For each gear `i` with support `gᵢ` (mm) and
lengths (§2), the search half-width is **`Wᵢ = (maxᵢ − minᵢ) + Bᵢ`** mm: the spring's whole travel plus §6.2's contact
band, so every ray has positive length (`Wᵢ ≥ Bᵢ ≥ 9` mm: a zero-travel spring has a 9 mm half-width and an 18 mm
ray; review r1, finding 8; r3 said "a 9 mm search ray", review r3, finding 19). Its ray
runs, in the pad's frame, from `O + M·(gᵢₓ, gᵢᵧ, +Wᵢ)` to `O + M·(gᵢₓ, gᵢᵧ, −Wᵢ)`: the pad plane ± `Wᵢ` under the gear's
horizontal position, with the ship's pivot over the pad origin. Points are rotated by F4's `rotate` in s-units and
rounded to mm (row F7-2) only after the ray's s-unit box has met the environment's box (§6.2's early-out; a ray that
misses it hits nothing); the cast is `contact::sweep` with `Shape::Ray` on the `Deck` and `Hull` layers at the
snapshot's aperture collision (§8), through the broad phase. Its first hit, if any, gives `tᵢ` (row F7-3, the existing
`distance_mm`) and the triangle.
- **Supported** when `contact::support` (below) holds for the hit with up `u`.
- **Surface height** `hᵢ = Wᵢ − tᵢ` mm (the hit's height above the pad plane along `u`).

**Support: one two-sided convention** (review r1, finding 4): `uc_rules::contact::support(pack, states, hit, start,
end, up) → bool`, used by the rest search (§4), gear contact (§6.2) and the contact gate's rules side (§14), so the
three cannot disagree on the same triangle.
- **Faces are two-sided.** Let `n_T` be the hit triangle's exact integer normal (the `i128` cross product of its integer
  edges, in its current collision set; components below 2⁵³ under F8's ±2²⁵ mm section extent) and `d = end − start`
  (integer mm). The **facing normal** is `n′ = n_T` if `n_T · d < 0` and `n′ = −n_T` if `n_T · d > 0` (exact `i128`):
  `contact::sweep`'s flip of the reported normal against the travel, and the Unreal half's (`UCContactGateTests.cpp`,
  "two-sided faces: the normal faces against the travel"), done exactly. `n_T · d = 0` is no hit (`sweep` skips a ray
  parallel to the plane).
- **Supported** when the ray hits and `n′ · up > 0` (exact `i128`; `|n′ · up| < 2⁵⁵ · 10⁶`). For a ray cast down
  along `−up`, every face it hits from above has an upward facing normal whatever its winding (horizontal or inclined:
  supported); only a face so close to vertical that the ray's rounded direction and `up` disagree on its side has
  `n′ · up ≤ 0` (not supported). A downward-facing face cannot be told apart from an upward-facing one by a downward
  ray, by design (review r2, finding 13).
- **Ties.** `sweep` keeps the first hit in `(object, triangle)` order among equal hit times. Coincident faces with
  opposite windings have the same facing normal, so such a tie cannot change the decision; two faces of different
  inclination meeting at the hit point are decided by the first in that order (Declared, §20).
- **The gate** (`gate.rs`, `supported`) stops reading the rounded `normal_ppm` and calls `contact::support` on the hit's
  object and triangle (PR 2 changes the gate's rules side; its comparison with Unreal's normal is unchanged, a
  near-vertical face staying in the gate's boundary class).

**The height** (review r1, finding 8). Each supported gear needs its point clear of its surface's plane by
**`G_rest` = 5 mm** along that plane's normal: `G_rest = ⌈Q + E_F4 + E_⊥⌉` with F4's evaluation bound `Q` = 2 mm, F4's
evaluation error `E_F4` < 0.9 mm, and the search ray's measurement error normal to the surface `E_⊥` < 1.7 mm (rounding
the ray's endpoints to mm moves its line by at most √3/2 mm across and its start by at most √3/2 mm along it; the hit
distance is rounded by ½ mm; `√((√3/2)² + (√3/2 + ½)²)` < 1.7; the bound is normal to the surface whatever its
slope). **Along the direction the pose actually moves** (review r3, finding 11): raising the pivot by `z` µm is
`rotate(M, (0, 0, 3,600 z))`, i.e. `3,600 z · m₃ ÷ 2³⁰` s-units (to within F4's √3/2 rounding), with `m₃` the third
column of `M` as F4's integer matrix holds it (entries at most 2³⁰). It moves a point away from a plane with normal `n′`
by `z (n′ · m₃) ÷ (2³⁰ ‖n′‖)`, so the gear needs
**`Gᵢ = ⌈⌈√(25 · 10⁶ · 2⁶⁰ · (n′ · n′))⌉ ÷ (n′ · m₃)⌉` µm**, i.e. `⌈5,000 · 2³⁰ · ‖n′‖ ÷ (n′ · m₃)⌉` exactly: one integer
square root of the whole scaled radicand, rounded up, then one division rounded up (`⌈⌈x⌉ ÷ D⌉ = ⌈x ÷ D⌉` for an
integer `D > 0`), in 256-bit integers (the radicand below 2¹⁹²). A gear whose `n′ · m₃ ≤ 0` (a face within rounding of
vertical that `contact::support` still accepted against the ppm `u`) is `UNSUPPORTED`. r3 divided by `n′ · u`, the
ppm-rounded up axis, while the pose moves along `m₃`: a cosine error near 10⁻⁶ is not 5 nm near grazing incidence,
where the offset `G_rest ÷ cos θ` itself grows. With `m₃` there is no such error, so no slope cutoff is needed: a
steep face gives a large `Gᵢ`, and a pose it lifts out of range or out of the pad's volume is refused by checks 2
and 3. r2 rounded `‖n′‖` up before scaling, which for a small normal such as `(1, 0, 1)` gave 10 mm instead of the
exact 7,072 µm (review r2, finding 12); on an identity basis (`m₃ = (0, 0, 2³⁰)`) the new formula gives the same
7,072 µm. `Gᵢ` is `G_rest` on a level deck and `G_rest ÷ cos θ`, rounded up, on a slope, `θ` the exact angle between
`n′` and `m₃`. The same plane in any integer representation gives the same `Gᵢ`. Then
`z* = maxᵢ (1,000 (hᵢ − gᵢ_z) + Gᵢ)` µm: the gear with the highest requirement stands `Gᵢ` above its surface, and every
other gear hangs above its own. The pose is `p = O·3,600,000 + rotate(M, (0, 0, z*·3,600))` s-units (row F7-8),
orientation `q`, zero velocity and angular velocity.
- **Why it is clear.** The heights `hᵢ` and the gear offsets are both measured along `m₃`, so the deciding gear's true
  separation from its surface's plane is at least `Gᵢ cos θ − E_⊥ − √3/2 s-units ≥ G_rest − E_⊥` − 1 nm > 3.3 mm
  exactly, on any slope, so F4 computes `ĝ` > 3.3 − 0.9 > `Q` for that pair; the other gears stand higher. Check 4 below still runs every pair and is the rule: a different triangle
  closer to a gear (a crease under it, a wall beside it) refuses the spawn as `OBSTRUCTED`, a real obstruction, not a
  rounding artefact. WP-F8's stand-in used 1 mm; the 4 mm difference on a level deck is inside the gate's 2 cm
  placement tolerance.
- **The gear in contact at rest** are §6.2's at `p`: the same function at the same pose that touchdown and restore
  compute, with no separate formula. On a slope the deciding gear stands `G_rest ÷ cos θ` above its surface; a gear whose
  band is shorter than that is not in contact, and check 4 decides.

**Validity**, in this order (each a spawn refusal code, §7.3). Checks 1–5 are `rest`'s (pure, under the snapshot);
check 6 is `spawn_check`'s (the live state):
1. every gear supported (else `UNSUPPORTED`);
2. `p` admitted (F4's range) (else `RANGE`);
3. **the pivot at `p` inside the pad's volume** (§3.2's exact test, the one restore and touchdown use; else
   `OUTSIDE_VOLUME`; review r2, finding 2): a shallow pad (`d_z` below `z*`) or a recessed surface that puts the pivot
   below the pad plane is refused, so a spawn never records a pad that invariants L2 and O1 would reject;
4. at `p`, the ship **stands** by §6.2: at least `min(n, 3)` gears in contact and one seated (else
   `TOO_FEW_IN_CONTACT`; review r1, finding 3: every ray can find support while an uneven floor leaves too few gears
   within their bands; review r3, finding 3: on a steep deck the deciding gear's `Gᵢ` can exceed the seat);
5. at `p`, every pair of the contact set (§5.3: a box of the ship's contact body, §5.1, and a triangle of a reachable
   environment returned by the broad phase for the body's box grown by `C + Q`) has a computed separation `ĝ > Q`: the
   ship truly clears everything at rest (else `OBSTRUCTED`);
6. no other ship in the pad's frame has a hull-box AABB (pivot ± reach) that overlaps the resting body's (else
   `SHIP_IN_WAY`; §7.4).

The route's pads pass check 3 by far: the pivot stands 2.6 m (Golem) and 16.3 m (C2) above pads 32 to 64 m deep.

**The values on the route** (pivot height above the pad origin along its up; the checks pass unless stated):

| Ship and pad | `z*` | Gear in contact |
|---|---|---|
| Golem on the gate pad `46d590e9` | 2,598 mm (surfaces −50) | all 3 |
| Golem on the Lorville pad `49ea16e7` | 2,655 mm (surfaces +7) | all 3 |
| C2 on the large hangar pad `4cb68bf3` | 16,270 mm | all 3 |
| C2 on the Lorville pad | 16,277 mm | all 3 |
| C2 on the gate pad | 16,270 mm; **refused `OBSTRUCTED`** (its box meets the pad's fixtures) | — |

(The surfaces were measured for this brief with `contact::sweep`; r2 recomputed `z*` from them with `G_rest` = 5 mm on
these level decks, 2 mm above r1's 3 mm values. PR 2's archive test is authoritative.)

**Pivot over the pad origin: Declared.** The client's hover target uses the ship's `landingpad_helper` node
(`sub_145ebe060`, `sub_145ebe240`), which the pack does not carry; F7 centres the pivot, as WP-F8's stand-in did.

**F8's tests switch over** (§21):
- **If F8 Part A has merged:** PR 2 deletes `placement::resting` and points its callers at `landing::rest` (same
  inputs: the vehicle section, the environment section, the pad pose id, facing 0): F8's prepared-start and walk-out
  tests, F8's corpus cases that create a ship on a pad, and `uc-bot`'s placement check for the contact gate. Assertions
  that compare a pose with the function are unchanged; any that state F8's 1 mm are restated as `G_rest`. Changed
  witnesses are classified `CHANGED_BY_F7` and compared against F8's frozen run with the ship's height as the only
  difference (WP-N2: each reviewed with the rule change).
- **If F7 merges first:** F8 calls `landing::rest` and drops its stand-in; WP-F8 §8 is amended on F8's branch.

## 5. Contact on the gear (PR 2)

### 5.1 The contact body (amends WP-F4 §6)

A ship's **contact body** is its hull box (F4) plus, when its gear is deployed, one **gear box** per support: centre
`gᵢ`, half extents zero, reach `⌈‖gᵢ‖⌉ + 1`. F4's admission (`‖c‖ + 3‖h‖ ≤ 2²⁸` mm) holds for each.
- **Gear deployed: Declared as the pack's presented state.** The gear is deployed exactly when the vehicle section's
  landing-gear aperture (the root's `Landing_Gear` clip aperture, `docs/pu/simulation-pack.md`) is initially open; both
  route ships' are. There is no retract command in F7: the aerodynamics keep F5's "gear retracted" (no gear drag, F5
  §5.3 item 4), and a later package adds gear state, its command and the drag term through the seam together (§20).
- **The procedure** is F4 §6's, run over every pair (box, triangle) instead of (hull box, triangle):
  - `R` (the motion bound's radius) is the largest reach of the body's boxes, so `M` and `n` cover every box;
  - classes, floors and the hold are per pair; any held pair holds the ship;
  - an interval is safe when it is safe for every pair; the tick blocks at the first interval unsafe for some pair, ties
    in the order (box: hull first, then gears in support order; object; triangle);
  - the commit check covers every pair; the response normal is the blocking pair's; the slide passes run on the body.
  A gear box is a point: its candidate axes are F4's (the triangle normal, the three face axes of the ship's frame, the
  nine crosses with the triangle's edges), and F4's guarantees hold per pair.
- **What it changes.** A descending ship stops when a gear point reaches its floor (about 1 mm, F4 §6: "one interval
  plus the floor"), with its hull box far above the deck (537 mm for the Golem, 1,884 mm for the C2). F4 §6's known
  limitations are revisited: a ship on its gear cannot pitch or roll into the deck (a gear point at its floor blocks a
  turn about any axis with `εᵤ > 0`; it can yaw about the deck's normal, translate along it or lift off), and a landed
  ship does not turn at all (§6); no spawn starts held (§4's check 5).

### 5.2 The per-triangle far rule (amends WP-F4 §6)

Each tick's contact asks the broad phase (§3.4) of each environment in the contact set (§5.3) for the triangles whose
AABB meets the tick's **reach box**: the pivot's start position in that environment's coordinates (carried, §5.3) in
mm, rounded outward, grown on every side by **`⌈‖Δ‖₁⌉ + R + C + Q + 1 + ⌈E_carry⌉` mm**, with `Δ` the tick's proposed
displacement (the integrator's, before contact; `‖Δ‖₁` in mm, rounded up), `R` the body's reach (§5.1) and `E_carry`
the carry's error (§3.3; 0 for the ship's own environment). Every point of the body lies within `R` of the pivot
whatever its orientation, and the pivot never moves farther than `‖Δ‖₂ ≤ ‖Δ‖₁` from its start during the tick: the
first interval moves along `Δ`, and each of F4's slide passes removes the normal component of the remaining
displacement, which never lengthens it (r2 used the AABB of the start and end, which a slide can leave). So a triangle
not returned has a per-axis AABB gap greater than `C + Q` from every point any box can occupy; its true distance stays
above F4's floor for the whole tick, and it is **not evaluated** in that tick (no class, no interval test, no commit
check). This is sound by F4's own guarantee (its floor is met by the true distance), but it is not
outcome-neutral against F4's full scan in one case: F4's lower bounds can be loose for a triangle that never comes
within `C + Q`, and a full scan may then stop a ship short where F7 does not. F4's and F5's corpus are re-run and must be
byte-equal; a difference is reviewed with this rule (§17 PR 2).

### 5.3 The contact set: every reachable environment (amends WP-F4 §6; review r1, finding 6)

F4 tests a ship against its parent frame's environment only, so coverage depended on the ship being a member of the
right frame. F7 makes coverage independent of membership. A ship in frame `F` has, each tick, a **contact set**: every
environment `E′` of `F`'s cluster (§3.3) whose box meets the tick's reach box (§5.2) carried into `E′`'s coordinates
(exact `i128` per axis, the reach box formed in `i128` s-units before any narrowing), in frame id order. **A refused
carry** (review r3, finding 6): when F4's link algebra refuses the carry at some link (a coordinate beyond its admitted
range), `E′` is not in the set, which is sound: the ship's carried point then lies at least 2⁶³ mm from that frame's
origin while `E′`'s box lies within ±2⁶² mm of it (§3.3's cluster coordinate bound), farther than any tick can reach
(F4's velocity bound keeps `‖Δ‖₁` below 2⁴³ mm per tick). `F`'s own environment, if `F` binds one, is always in it. No velocity
prediction is involved: the set is decided from the tick's own start pose and proposed displacement (r2's lookahead
reach `L` and its `2⁴²` s-unit allowance are gone, §10.2).
Contact runs whenever the contact set is non-empty (F4 ran it only while the parent frame binds an environment). A ship
whose frame is another ship's (a carried ship) has an empty contact set, as in F4: its carrier's motion is not its own.
- **Evaluation.** Each pair (a box of the body, a triangle of `E′`) is evaluated in `E′`'s coordinates: the ship's start
  pose and its tick's motion are carried into `E′` by F4's link algebra over the cluster's static links (row F7-9), with
  the error `E_carry` computed per tick and capped (§3.3), inside the slack between F4's evaluation error and `Q`; the
  broad-phase query grows by it (§5.2). Classes, floors, holds,
  intervals, the commit check and the slide passes are F4's over the union of the pairs (§5.1's order, then the
  environment's frame id before the object); a blocking pair's response normal is rotated back into `F` by the carried
  links (row F7-10). With the contact set holding only `F`'s own environment this is exactly §5.1's procedure.
- **Why it closes coverage.** Every point the body occupies during the tick lies in the reach box (§5.2), and every
  triangle of `E′` lies in `E′`'s box, so an environment whose box misses the reach box cannot be touched in that tick.
  Every environment whose geometry the body can touch is therefore in the contact set, **whatever frame the ship is
  in**: two overlapping candidates are both tested, a crossing that was refused leaves its environment tested from the
  old frame, and a ship in a hangar still feels the station exterior around the hangar's door (r1 declared that loss;
  r2 removed it). Environments of other clusters lie below a body and behind its guard (§3.3), which a ship outside
  that body's frame cannot pass. Membership (§10) still chooses the ship's coordinates, its gravity and the frame its
  pads and gear rays are tested in.
- **Gear rays** (§4, §6.2) are cast against the environment of the ship's own frame: a ship lands on the pads of the
  environment it is a member of. A ship whose gear stands on a non-member environment's deck is moved into that
  environment by §10.2's **support transfer** at stage 6 step 3, before step 5's touchdown (review r2, finding 8), so
  overlapping siblings cannot leave a supported ship Flying.
- **Cost.** One integer AABB test per environment of the cluster per ship per tick, before any triangle; the clusters of
  the route have at most two environments (§18 measures it).

## 6. Touchdown, settling and lift-off (PR 2)

### 6.1 The landed state (canonical, per ship)

Each ship carries `landing { state: Flying | Landed, pad: u32 (ordinal + 1, 0 none), cleared: bool, contacts: u32
(bitmask in support order), since: u64 (tick) }`. A created ship is Flying with `pad`, `cleared` and `contacts` zero and
`since` its creation tick. Occupancy is the pad's state, not the ship's (§7.4).

### 6.2 Gear contact

For a ship in a frame that binds an environment section, with its gear deployed and `n ≥ 1` gears, gear `i` is **in
contact** when a ray from its point along the body's −Z, of length `Bᵢ`, hits a supporting face:
- the gear's point is `p + rotate(M, gᵢ)` in s-units, rounded to mm (row F7-2); the ray's direction is the body's −Z in
  ppm (row F7-4), its end `start − round_half_away(Bᵢ · u ÷ 10⁶)` per component;
- **`Bᵢ = (maxᵢ − targetᵢ) + G_rest + E_ray`** mm, `E_ray` = 4 mm: the spring's extension beyond its target length
  (Sourced lengths) plus an allowance that keeps both standing states inside the band on a level deck. A resting gear
  (§4) stands at most `G_rest` + 1.4 mm above its surface (the search's error along the ray), a touched-down gear at
  most F4's `C + Q + E_F4` < 3.9 mm (F4's floor), and this ray, its endpoints rounded to mm, reaches at least
  `Bᵢ − √3` mm below the true gear point; `G_rest + 1.4 + √3 < G_rest + E_ray`. On the route `Bᵢ` is 319 to
  1,069 mm (§2's extension bands plus 9 mm);
- supporting: `contact::support` (§4) with the body's up, the same two-sided rule as the rest search and the gate;
- the cast is §4's (`Deck` and `Hull`, current aperture collision, broad phase), against the environment of the ship's
  own frame only (§5.3);
- **the early-out** (review r3, finding 6): the ray is formed and cast only when its box in `i128` s-units meets the
  environment's box (§3.3); otherwise it hits nothing. A ray that meets the box has both endpoints within the box
  (inside F8's ±2²⁵ mm extent) grown by its length (below 2²³ mm by §2's admission), so rounding them to
  `contact::Point`'s `i32` mm cannot overflow, however far the ship stands from its frame's origin. §4's search rays
  take the same early-out.

**Seated** (review r3, finding 3). Gear `i` is **seated** when its contact ray's first hit is supporting and lies at
most the allowance **`S = G_rest + E_ray`** = 9 mm from the ray's start (the hit distance, row F7-3). It is read off
the one cast (a separately rounded 9 mm ray would point elsewhere by up to √3/2 mm over its length), so a seated gear
is in contact. The band's derivation above puts both standing states inside `S`: a resting gear (§4's deciding gear, at
most `G_rest` + 1.4 mm above its surface) and a gear F4's contact has stopped (< 3.9 mm). A ship **stands** when at
least `min(n, 3)` of its gears are in contact **and** at least one is seated.

**Landed rule: the client's count, once settled.** A ship **touches down** when it stands. The count, at least
**min(n, 3)** gears in contact, is the client's (Sourced, `sub_142bd6b30`, `sub_14568a620`; the 3 is a client
constant). The seated gear is F7's (Declared): in the client the physics engine's springs carry a ship whose gear is
within reach down onto its target lengths; F7 has no force law, and r3, which froze a ship at the first tick its count
was met, could leave a slow descent Landed up to the band's length (319 mm for the Golem's front gear, 326 mm for its
rear) above the rest pose for ever. Now such a ship keeps flying, under its model, gravity and contact, until a gear
reaches its floor, and lands within `S` of the rest pose's height there. A ship with `n = 0`, or with its gear not
deployed, never lands; it can rest on its hull box under F4's contact, flying.

**Measured along the body's −Z: Declared.** The springs' own axes are carried (§2) and printed; the band is applied
along the body's −Z, the direction a level ship's gear compresses in. Trigger: a ship whose spring axes lean more than a
few degrees from its −Z (the archive test reports the angle).

### 6.3 Transitions

**The Landed flag, per stage** (review r3, finding 4). r3 made Landed a column that skipped stages 2–5, which skipped
F6's stage 3q (a ship parked through its `cooldown_end` kept a state F6's restore rejects) and left a ship lifting at
stage 3L without a stage-2 sample. `World::advance` keeps F6's columns (Ordinary, Transit, Settled) and selects per
stage:
- **sampling, stage 2**: a Landed ship is Ordinary: sampled from the stage-1 snapshot like every other, so a ship that
  lifts at 3L steps with the right sample on its first flying tick;
- **quantum, stage 3q**: F6's stage 3q runs for it (cooldown, spool, calibration and their events), as for every
  non-Transit ship: a parked ship's cooldown expires with exactly one `UC_QT_READY`, and a spool advances while parked;
- **motion, stages 3–5**: stage 3L (after 3q) decides lift-off (T6); a ship still Landed takes no model step, no
  gravity and no contact, keeps zero velocity and angular velocity, and its actuation summary is zero (mode SCM, every
  fraction 0);
- **stage 6**: none of the membership steps (§10.3 steps 1–3: its frame changes only after it lifts); step 5 (T9, T10)
  every tick.

F6's Transit ships are never Landed (an Engage lifts first, T3), and its Settled ships come from Transit, so neither
column meets a Landed ship.

**Which demand lifts** (review r1, finding 9). A Landed ship's effective latched demand (F4 §3: live, its pilot tuple
the ship's) **lifts** it when its linear body-Z component is positive: a positive ppm in SCM, boost and maximum modes,
a positive target velocity in precision mode. A horizontal, downward or angular demand moves nothing while landed
(Declared: the gear holds the ship; it neither slides nor turns on the ground). **Touchdown consumes the latch**: the
ship's latched demand is cleared at touchdown (T8), so a demand latched before it (a held braking thrust, a held
descent target) never lifts the ship; a lift needs a demand applied after the touchdown, and a held downward demand
can never produce `UC_LIFTED`/`UC_LANDED` pairs.

**Every transition** (review r1, findings 2 and 3). Every field of `landing` not named is unchanged; `k` is the tick.

| # | Transition | Stage | When | Mutation | Events |
|---|---|---|---|---|---|
| T1 | Create | 1 | an applied `UC_CREATE` of a ship | Flying; `pad`, `cleared`, `contacts` 0; `since ← k` | the command's |
| T2 | Spawn | 1 | an applied `UC_PAD_SPAWN` (§7.3; every check passed, checks 3 and 4 included) | a new ship at the rest pose, **Landed**, its pivot inside the pad's volume (check 3); `pad` ← the named pad; `cleared` ← 1; `contacts` ← §6.2 at the rest pose (at least `min(n, 3)` bits, by check 4); `since ← k`; velocity and rate 0; no pilot, no latch; the pad's `occupant` ← (ship, generation). The rest pose stands (check 4) | the command's; no `UC_LANDED` |
| T3 | Command lift | 1 | a Landed ship is the subject of an applied `UC_THRUST`, an applied `UC_REFRAME` or an applied `UC_QUANTUM` Engage | **before** the command's own effect: Flying; `pad`, `cleared`, `contacts` 0; `since ← k` | the command's event, then `UC_LIFTED` (`subject` the pad it stood on, `request_id` the command's; §9), before the command's own extra events (`QT_DEPARTED`) |
| T4 | Commands that change nothing | 1 | any other command naming a Landed ship: an applied `UC_DEMAND` (it latches; T6 decides), `UC_PILOT`, a `UC_QUANTUM` other than an applied Engage, every `STALE`, `DENIED` or refused command, a `UC_THRUST` expired before execution | none | the command's own (none for the expired thrust, F6) |
| T5 | Destroy | 1 | an applied `UC_DESTROY` of a ship | the row goes with the incarnation; a pad it occupies is vacated at stage 6 step 4 | the command's; `UC_PAD_VACATED` at stage 6 |
| T6 | Lift-off | 3L (after F6's 3q) | Landed, and its effective latched demand lifts | Flying; `pad`, `cleared`, `contacts` 0; `since ← k`; then stages 3–5 as any Flying ship, from zero velocity, with its stage-2 sample | `UC_LIFTED` (`subject` the pad it stood on, `request_id` 0; §9) |
| T7 | Stand | 3–5 | Landed after 3L | nothing: stages 3–5 skipped, velocity and rate 0, the model not stepped (stages 2 and 3q ran) | none (F6's 3q events are its own) |
| T8 | Touchdown | 6, step 5 | Flying, Ordinary, its frame binds an environment, gear deployed, `n ≥ 1`, `v · (M e_z) ≤ 0` (exact, from the homogeneous numerators of `M`'s third column, `i128`), and it **stands** (§6.2: at least `min(n, 3)` gears in contact and one seated), whatever its gravity walk (step 5 is local, §10.3) | Landed; `since ← k`; `contacts` ← the mask; velocity and rate 0 (**Declared**: the gear absorbs all motion); the latch cleared; `pad` ← the first usable pad (by ordinal) of the ship's frame whose volume contains its pivot (§3.2), else 0; `cleared` ← `pad ≠ 0` and the pad's holder is non-zero and equals the ship's pilot holder (§7); then the occupancy claim (§7.4) | `UC_LANDED` (its fields, `subject` = the pad, in §9's table) |
| T9 | Contacts change | 6, step 5 | Landed, still stands | `contacts` ← the recomputed mask (a gear over an opened door drops out, a closed one adds it) | none (the publication shows `contacts`) |
| T10 | Support lost | 6, step 5 | Landed, no longer stands: fewer than `min(n, 3)` gears in contact, or none seated (a door opened under it, §8) | Flying; `pad`, `cleared`, `contacts` 0; `since ← k`; velocity and rate stay 0; it steps from the next tick | `UC_SUPPORT_LOST` (`subject` the pad it stood on; §9) |

- A ship lifted at T3 or T6 steps stages 3–5 in the same tick and may touch down again at T8 (`UC_LIFTED` then
  `UC_LANDED`): a scripted thrust that does not raise it, or an upward demand too weak against gravity. Its latch is then
  consumed, so it lifts again only on a newer demand (Declared, §20).
- A climbing ship never lands (`v · (M e_z) > 0`), so a lift-off is not undone by its own gear still being within reach.
- A slow descent with every gear within its band but none seated stays Flying and keeps descending (or hovering, if
  its pilot holds it); it lands at the first tick a gear seats. A Landed ship whose only seated gear loses its face
  (T10) flies again and settles until a gear seats.
- `UC_PAD_SPAWN` creates; it never replaces a ship (a requested id that is live is `DENIED`, §7.3).
- Every state a tick leaves satisfies §9's restore invariants; §17 PR 2 checkpoints and restores after each of T1–T10.

**Gravity while landed.** None is applied: the ship is supported (its stage-2 sample is still taken, for 3q and a
lift). **The flight model** is not stepped (its state is
unchanged; the reference model keeps none, the substitute model's counter does not advance). Trigger: a model whose
state should evolve on the ground (a later model's spool-down, D21).

**No speed limit on touchdown: Sourced** (the client found none). The route witness reports the touchdown speed beside
the client's `g_collision.vehicle.safeLandingSpeed` default of 18 m/s (`sub_142ec35a0`), as information only.

## 7. The Pad grant, spawn and occupancy (PR 2)

### 7.1 Trusted pad transitions: `UC_PAD_LEASE` (26)

As `UC_PILOT` carries a ship's FlightControl (WP-F4 §3), `UC_PAD_LEASE` carries a pad's registrar lease into the rules.
**The name** (review r3, finding 1): `UC_PAD` = 3 is already the registrar's pad resource kind in `records.rs` and
`ucsim.h`, which the game passes to its grant calls; it stays. r3's command `UC_PAD` could not share the generated
header; the command is `UC_PAD_LEASE`. PR 2's `ucsim` test claims a pad through the registrar with kind `UC_PAD` and
then sees the host's `UC_PAD_LEASE` apply, both through the one generated header.
- **Header:** `entity` = the pad's resource id (its lane), `generation`, `frame` and `frame_epoch` zero. **Payload:**
  `holder u64` (0, the actor or zero when free), `pad_epoch u64` (8, the registrar's epoch after the transition, ≥ 1);
  every other byte zero. Out of range: `UC_BAD_COMMAND` at admission.
- **Applied** when the pad exists and `pad_epoch` exceeds the stored epoch: `(holder, epoch) ← (holder, pad_epoch)`.
  An older or equal epoch is a terminal `STALE`; an unknown pad `DENIED` (result 0).
- **A bound session refuses it from callers** (`trusted_ok`, `UC_BAD_COMMAND`). The session submits it itself: after
  each step it reads `registrar.lease(Pad(id))` for every pad of its content and queues a `UC_PAD_LEASE` system command (no
  lane, no receipt; one per pad, a newer replacing a queued older) when the epoch advanced, exactly as
  `Host::submit_pilot` does (`session.rs`). A renewal keeps the epoch and submits nothing. An unbound session (offline,
  corpus) accepts `UC_PAD_LEASE` from its caller.
- **In the host** (`host.rs`): `is_system` becomes "kind `UC_PILOT` or `UC_PAD_LEASE`, `source_seq` and `request_id` zero";
  `Host::submit_pad` deduplicates by `(kind, entity)`, never by `entity` alone (a pad id and a ship id are disjoint
  lanes, §3.1, but the key states it); system commands stay outside the callers' `UC_QUEUE_CAPACITY`, at most
  `limits::LIVE` pilot and `PADS_MAX` (65,536, §15) pad commands per tick. Like `UC_PILOT`'s, each executed `UC_PAD_LEASE`
  emits one ordinary command event (`actor` 0, `request_id` 0) and no receipt: §9 counts them (review r1, finding 5).
- The lease's TTL and renewal are N5's adopted rows (600 ticks; the holder renews at 300 left). An expiry is a
  transition like a release (holder 0, the epoch advanced).

**The pad's canonical state**: `holder u64`, `epoch u64`, `occupant (ship u64, generation u32)` (zero when none),
initially all zero.

### 7.2 What the grant gates

- **Spawn** (§7.3): only for the pad's holder, fenced by its current lease epoch.
- **Touchdown**: never refused; it is **cleared** when the pad's holder is the landing ship's pilot (§6.3), and the
  publication and `UC_LANDED` say so. ATC enforcement (refusing or impounding) is Phase 2's (owner question 3, §22).
- **Occupancy** is physical, not a grant: it is set at a spawn or claimed by a landed ship and cleared when the occupant
  leaves (§7.4), whoever holds the grant. A release while the pad is occupied is allowed and keeps the occupant.
- **The grant and the pad's frame.** The grant is keyed by the pad's identity, never by a position. Every pad test (the
  volume, the rest pose, contact) runs in the pad's own frame's coordinates, so a pad in a hangar under a spinning body
  (Lorville's: hangar → city → Hurston) behaves as one at rest: Hurston's spin moves the frame, not the test (F5 §2.3,
  carried children). A landed ship has zero velocity in that frame and turns with the body. The corridor (§11) is fixed
  in the body frame for the same reason.

### 7.3 Spawn on a pad: `UC_PAD_SPAWN` (27)

A create whose pose the rules compute.
- **Header:** `entity` = a requested id, or zero to mint (the lane, as `UC_CREATE`'s); `generation`, `frame` and
  `frame_epoch` zero. **Payload:** `actor u64` (0), `pad u64` (8, a resource id), `pad_epoch u64` (16, the lease epoch
  the actor holds), `content u32` (24, a vehicle ordinal), `facing u32` (28, 0 or 1); every other byte zero. `actor`,
  `pad` and `pad_epoch` non-zero; in a bound session `actor` must be the session's actor (`UC_BAD_COMMAND` at
  admission otherwise).
- **The fence** (review r3, finding 2). A spawn is a fenced use of the pad's lease (WP-N5: use requires the current
  holder **and** fence). Checking the holder alone let a spawn queued under epoch 1 execute after its actor released
  and re-acquired the pad at epoch 3. The caller takes `pad_epoch` from its claim's receipt (or the `UcPad` row) and
  submits once the publication shows the pad at that holder and epoch; at execution the pad's stored `(holder, epoch)`
  must equal `(actor, pad_epoch)`.
- **Execution** (stage 1, log order), after F1's create preconditions as F1 states them (a requested id that is live
  is `DENIED`, result 0; one that is tombstoned is re-created at its generation plus one, WP-F1 §1; r3 wrongly denied
  it), with F7's one addition: a requested id equal to a content resource id is `DENIED`, result 0. The first failing
  check is the receipt's code, `DENIED` with `result = (27 << 32) | code`, the state unchanged:

| Code | Name | When |
|---|---|---|
| 1 | `UNKNOWN_PAD` | no pad has that id |
| 2 | `NOT_A_VEHICLE` | `content` is not a vehicle ordinal |
| 3 | `UNUSABLE_PAD` | the pad is unusable (§3.2) |
| 4 | `NO_GEAR` | the vehicle has no gear, or its gear is not deployed (§5.1) |
| 5 | `NOT_HELD` | the pad's stored `(holder, epoch)` is not `(actor, pad_epoch)`: free, held by another, or a stale epoch |
| 6 | `OCCUPIED` | the pad has an occupant |
| 7 | `UNSUPPORTED` | §4 check 1 |
| 8 | `RANGE` | §4 check 2 |
| 9 | `OUTSIDE_VOLUME` | §4 check 3: the pivot at the rest pose outside the pad's volume, above `d_z` or below the plane (review r2, finding 2) |
| 10 | `TOO_FEW_IN_CONTACT` | §4 check 4: the rest pose does not stand, fewer than `min(n, 3)` gears in contact or none seated (review r1, finding 3; review r3, finding 3) |
| 11 | `OBSTRUCTED` | §4 check 5 |
| 12 | `SHIP_IN_WAY` | §4 check 6 (`spawn_check`) |

- **Applied** (§6.3 T2): a ship is created in the pad's frame at `rest(content, vehicle, pad, facing, apertures)` with
  the state's apertures at its execution, with F1's create fields, Landed (`pad` = this pad, its pivot inside the pad's
  volume by check 3, `cleared` = true, `contacts` = §6.2 at the rest pose, which check 4 has just computed and found to
  hold at least `min(n, 3)` gears, `since` = k), no pilot, and becomes the pad's occupant. The receipt is the create's
  (`APPLIED`, result its id). No `UC_LANDED` is emitted. Every check runs before anything is committed: a refusal at any
  code leaves the state unchanged. So every applied spawn satisfies L2 and O1 by construction, and §17 checkpoints and
  restores one at each boundary that passes (the pivot exactly at `d_z`, exactly on the plane).
- **The checkpoint validator** accepts tag 27 with codes 1–12 on a `DENIED` receipt, beside F6's tag 21 (an amendment of
  the receipt contract, WP-F1 and WP-F6 §13).
- **The game** (F9) places a scenario's pad placements with it, under the pad's grant, and its ship identity under the
  requested id (§21).

### 7.4 Occupancy and vacating

**Occupancy is defined independently of the landed state** (review r1, finding 1). A pad's occupant is the ship that
took the pad and has not left its volume; whether that ship is still Landed does not matter. So a ship that lifts off
stays the occupant while it climbs through the volume, as does a ship that lost its support there.
- **Vacating** (stage 6, step 4, §10.3), for every pad with an occupant, in ordinal order: the occupancy ends when the
  occupant's incarnation is gone (destroyed or re-created), its frame is not the pad's, or its pivot is outside the
  pad's volume. Then `occupant ← 0` and event `UC_PAD_VACATED` (`subject` the pad; its fields in §9's table).
- **Claiming** (stage 6, step 5, after every pad has been vacated): every Landed ship (one that touched down this tick
  or stands from before) whose `pad` is non-zero and has no occupant becomes its occupant, in ship id order, without an
  event (a touchdown's `UC_LANDED` names the pad in its `subject`; a later claim shows in the `UcPad` array, a full
  baseline every publication). A spawn sets the occupant at
  stage 1 (T2). A ship that lands on an occupied pad records the pad and claims it once the occupant has left.
- **The occupancy invariants**, which every tick leaves and restore requires (§9): (O1) an occupant is a live
  incarnation, in the pad's frame, with its pivot inside the pad's volume, and the pad is usable; (O2) every Landed ship
  with `pad` = p ≠ 0 finds p occupied (by itself or by another ship). Vacating before claiming keeps both: step 4 leaves
  O1 and step 5 restores O2, and a Landed ship's pivot lies in its pad's volume (§9), so its claim satisfies O1.
- **The departure boundaries** (each checkpointed and restored in §17 PR 2): Landed occupant → lifted (Flying, `pad` 0,
  still the occupant) → climbing inside the volume (Flying occupant) → the pivot leaves the volume (Green Glade's gate
  pad: 32 m up) → `UC_PAD_VACATED` → the holder releases its lease → `UC_PAD_LEASE` with holder 0. The rules never release a
  registrar lease.
- **No ship-against-ship contact** (Declared): F4 left it to F7, and D22 gives it to AVBD (Phase 2). F7 refuses a spawn
  onto an occupied pad or into another ship's box (§4 check 5) and does nothing else between ships.

## 8. Hangar doors: content-frame apertures (PR 2)

The Lorville XL hangar's roof is closed in its pack (§1), and the vertical approach needs it open; the large hangar's
front door likewise. F7 makes the apertures of content frames canonical state, opened and closed by order.
- **State:** per frame aperture, `open: bool`, initially its pack's `initial_open` (absent: closed). Its collision is
  its open triangles when open, its closed triangles otherwise. Ship contact (§5), gear rays (§4, §6) and F8's walkers
  read it (amending WP-F8 §6.2's "content-frame apertures stay at their initial state").
- **`UC_ENV_DOOR` (28).** Header: `entity` = the aperture's resource id (its lane), the rest zero. Payload: `actor u64`
  (0, non-zero; in a bound session the session's actor), `action u32` (8: 1 open, 2 close). Executed at stage 1;
  `DENIED` with `result = (28 << 32) | code`:

| Code | Name | When |
|---|---|---|
| 1 | `UNKNOWN_APERTURE` | no frame aperture has that id |
| 2 | `UNRESOLVED` | an object of the aperture has no open triangles |
| 3 | `CARRIES_PAD` | a pad's `motion` names the aperture (an elevator: pads stay at their initial endpoint, §3.2) |
| 4 | `DOORWAY_OCCUPIED` | a close that would change the state, when the **doorway query** (below) finds a ship, or a walker's capsule (F8's occupancy test) in that frame |

- **Precedence** (review r3, finding 16): codes 1, 2 and 3 first, in that order (an order naming an unresolved or
  pad-carrying aperture is refused even when it would change nothing, since no order can act on it); then an order to
  the state the aperture is already in is `APPLIED` and changes nothing (before code 4: a no-op close never consults
  the doorway); then code 4.
- **The doorway query: stage-local, zero displacement** (review r3, finding 16). r3 referred to the contact set, which
  is defined from the displacement stages 3–4 propose and does not exist at stage 1. The query reads the state the
  commands before it in log order left (two orders in one tick see each other's effect): for every ship in the
  aperture's cluster, in id order, whose pivot carried into the aperture's environment (§5.3's carry, `E_carry`
  included) lies within `R + C + Q + 1 mm + ⌈E_carry⌉` of the environment's box (§5.2's reach box with `Δ` = 0), every
  closed triangle of the aperture is evaluated against every box of its contact body at its current pose; the order is
  refused when one pair's computed `ĝ ≤ C + Q` (or F4 holds the pair: no certain side).
- **Instant: Declared.** The environment's door clips and timings are not in the pack (F8's `interior` section carries
  them for ships only), so an applied order switches the collision at once. Trigger: a ship or walker in a door's sweep
  while it moves; consequence: the door has no travel time (the close's occupancy check keeps it from closing onto a
  body).
- **No grant: Declared.** In one session nothing contends for a hangar door; a registrar `Door` resource for content
  apertures is Phase 2's (as F8 §6.1 for ship doors). The route opens the roof by order after its pad grant (§12).
- **Which aperture to open** is found from data, never by name: `landing::column_apertures` (§11.3) returns the
  apertures that block a path.

## 9. ABI v3.5, encoding 6, checkpoint v8 (PR 2)

**Capability** `UC_CAP_LANDING` = 524,288 (fixed, Deliverables) is a library capability: `uc_get_api` advertises it
when the library implements the three commands, the four events, the event record's `subject` (below) and the three
arrays. It selects nothing: a session negotiates no bits, and what a caller receives is chosen per `uc_read` call by
the read tier its `UcBuffers` and `UcPublication` prefixes select (`lib.rs`: the two prefixes must name the same tier,
else `UC_INVALID`; v3.1 adds the tombstones, v3.2 the motions and actuations, v3.3 the quantum array). F7's tier,
**`TIER_LANDING`**, is the one its PR 2 adds: tier 4 (v3.4) if F7's PR 2 merges before F8's, tier 5 (v3.5) after
(Deliverables). Every new record carries its size and version (F1's extension rule).

**Commands.** `UC_PAD_LEASE`, `UC_PAD_SPAWN`, `UC_ENV_DOOR` as §7–§8 state; their header `frame` and `frame_epoch` must be
zero (admission, as F4 requires of `UC_PILOT`, `UC_DEMAND` and `UC_QUANTUM`). `trusted_ok` refuses `UC_PAD_LEASE` from a bound
session's callers and requires `actor` = `UcConfig.actor` for the other two.

**Events.** 72 `UC_LANDED`, 73 `UC_LIFTED`, 74 `UC_SUPPORT_LOST`, 75 `UC_PAD_VACATED`.

**Each event names its pad** (review r2, finding 4). `UcEvent` (`records.rs`: `code`, `seq`, `entity`, `generation`,
`authority_epoch`, `tick`, `actor`, `request_id`; 64 bytes, version 3) has no field for a resource, and a baseline
cannot recover which pad an event concerns when several pads change in one tick or a ship lifts and lands again in it.
**`UcEvent` v4** (72 bytes) appends **`subject uint64_t` (64)**: the content resource the event concerns, 0 for every
event that concerns none (every event before F7's, and F7's when no pad is involved). ("v4" names the layout: the
record's `size` field reports 72 and its `version` field holds the ABI major, as every record's does.)
**Which layout a read writes** (review r3, finding 7; r3 tied it to a per-session negotiation that does not exist):
- `uc_read` takes the tier from the prefixes as today. **At `TIER_LANDING` or above** it writes 72-byte v4 events, and
  requires `event_stride ≥ 72`; **below** it writes 64-byte v3 events (the first 64 bytes, `size` 64) whatever the
  stride, a larger stride's tail zeroed as `place` does today. Today `write_strided` picks the extent from the stride
  alone, so a v3.3 reader with a 72-byte stride would receive the `subject`; PR 2 caps the event extent by the tier.
- **Order of checks, as `uc_read`'s today**: the capacities first (a short one is `UC_TOO_SMALL`, the header written with
  every count, the stride not yet examined); then every pointer and stride before the first copy, now including
  `event_stride ≥ 72` at `TIER_LANDING` (else `UC_INVALID`, nothing copied); then the copies.
- One publication serves both: an old reader and a new one read the same tick and receive the same events, the new one
  with `subject`. Tested with guard bytes after each record and each array, for both merge orders' tier numbers (a
  compile-time constant `TIER_LANDING` selects them).

Every field of F7's four events:

| Event | `entity`, `generation` | `subject` | `actor` | `authority_epoch` | `request_id` |
|---|---|---|---|---|---|
| `UC_LANDED` (T8) | the ship | the pad recorded in `landing.pad` (its resource id), 0 when none | the pad's holder when `cleared`, else 0 | the pad's grant epoch at the touchdown, 0 without a pad | 0 |
| `UC_LIFTED` (T3, T6) | the ship | the pad it stood on, 0 when none | the ship's pilot holder at the lift, 0 when vacant | the pad's grant epoch, 0 without a pad | the lifting command's (T3), 0 (T6) |
| `UC_SUPPORT_LOST` (T10) | the ship | the pad it stood on, 0 when none | 0 | the pad's grant epoch, 0 without a pad | 0 |
| `UC_PAD_VACATED` (§7.4) | the former occupant (its last generation if destroyed) | the pad | the pad's holder | the pad's grant epoch | 0 |

`tick` and `seq` are as for every event. Two pads vacated by one ship in a tick (overlapping volumes), a ship that
lifts and lands in one tick, and several pads changing at once are each told apart by `subject` and `seq`.

A tick's events, in order:
1. one command event per executed command, the host's system commands (`UC_PILOT`, `UC_PAD_LEASE`) included, in log order;
2. the stage-1 extra events in emission order: F6's quantum events and T3's `UC_LIFTED` (a command's `UC_LIFTED` before
   its own `QT_DEPARTED`);
3. F6's stage-3q events; then stage 3L's `UC_LIFTED` (T6), per ship in id order;
4. stage 6: F6's stage-6q events (Transit ships, id order), then `UC_PAD_VACATED` per pad in ordinal order (step 4),
   then `UC_LANDED` and `UC_SUPPORT_LOST` per ship in id order (step 5).

**The event bound, re-derived from every source** (review r1, finding 5; WP-F6 §8.1's method):

| Source | At most per tick | Why |
|---|---:|---|
| Callers' commands | 128 | `UC_QUEUE_CAPACITY`, one event each (an expired thrust none) |
| Their stage-1 extra events | 2 × 128 | a quantum order at most 2 (F6); an Engage on a Landed ship `QT_DEPARTED` + `UC_LIFTED` = 2; a `UC_THRUST` or `UC_REFRAME` on one 1; `UC_PAD_SPAWN`, `UC_ENV_DOOR`, `UC_DESTROY` none |
| Registrar pilot transitions (system) | `limits::LIVE` = 65,536 | F6: one per ship, a command event each |
| Registrar pad transitions (system, `UC_PAD_LEASE`) | `PADS_MAX` = 65,536 | one per pad (§7.1), a command event each, no extras |
| F6's stages 3q and 6q | 2 × 65,536 | F6 |
| Stage 3L lift-offs | 65,536 | one per Landed ship |
| Stage 6 step 5 | 65,536 | T8 (a Flying ship) or T10 (a Landed one), never both |
| Stage 6 step 4 vacates | 65,536 | one per pad |

**`UC_EVENTS_PER_TICK_MAX` = 3 × `UC_QUEUE_CAPACITY` + 5 × `limits::LIVE` + 2 × `PADS_MAX` = 384 + 327,680 + 131,072 =
459,136** (r1 said 393,600, missing the `UC_PAD_LEASE` command events), published in the header; amends WP-F6 §8.1. The
checkpoint validator accepts `watermark ≤ tick × UC_EVENTS_PER_TICK_MAX` (in `u128`), and the host's preflight
(`Host::preflight`, the counter exhaustion policy) refuses, before any mutation, a call whose `n` ticks could take the
watermark past `u64::MAX` at this rate (about 4.0 × 10¹³ ticks of headroom from zero). Neither changes shape; both take
the new constant. Tested in §17 PR 2 with a bound session whose tick carries every source at once.

**Arrays** (full baselines, published every time):

| Record | Size | Fields: name `C type` (offset) |
|---|---:|---|
| `UcLanding` (one per ship, entity id order) | 56 | `size` (0), `version` (4), `entity uint64_t` (8), `generation uint64_t` (16), `state uint32_t` (24: 0 flying, 1 landed), `pad uint32_t` (28: ordinal + 1), `cleared uint32_t` (32), `contacts uint32_t` (36), `gears uint32_t` (40), reserved `uint32_t` (44), `since uint64_t` (48) |
| `UcPad` (one per pad, ordinal order) | 56 | `size` (0), `version` (4), `pad uint64_t` (8: resource id), `frame uint32_t` (16), `usable uint32_t` (20), `holder uint64_t` (24), `epoch uint64_t` (32), `occupant uint64_t` (40), `occupant_generation uint64_t` (48) |
| `UcFrameAperture` (one per frame aperture, ordinal order) | 32 | `size` (0), `version` (4), `aperture uint64_t` (8: resource id), `frame uint32_t` (16), `index uint32_t` (20), `open uint32_t` (24), `initial_open uint32_t` (28) |

`UcBuffers` v3.5 is 232 bytes (v3.4's 184 plus three pointer, capacity and stride triples); `UcPublication` v3.5 is 168
bytes (`landing_count`, `pad_count`, `frame_aperture_count`, reserved). The three arrays are covered together; mixed
coverage is `UC_INVALID`; `UC_TOO_SMALL` writes the header with every count. Layouts are asserted in Rust and C.

**Registry encoding 6** (`docs/04-persistent-universe.md` §3), after encoding 5:
- **each ship row** gains, after F8's sparse lists, its landing state: `state`, `pad`, `cleared`, `contacts` (`u32`
  each) and `since` (`u64`): 24 bytes;
- **a fifth part, the content state** (after the entities, prefixed by its length like the others): a `u32` count, then
  the pads that differ from their initial row, `(ordinal u32, holder u64, epoch u64, occupant u64, occupant_generation
  u32)` in strictly increasing ordinal; then a `u32` count and the frame apertures that differ from their pack's initial
  state, `(ordinal u32, open u8)` in strictly increasing ordinal.
- Checkpoint v8, magic `UCN1CP08`; a v7 checkpoint is refused. The ceiling and `UC_CHECKPOINT_MAX_BYTES` are recomputed.

**Restore** validates, besides everything before it (every derived value equal to its recomputation, and F6's quantum
checks, which a parked ship now meets because 3q runs for it, §6.3; as WP-F6 §8.2),
exactly the end-of-tick invariants that T1–T10 (§6.3) and §7.4's vacating and claiming preserve (review r1, finding 1):
- **Flying** (L1): `pad`, `cleared`, `contacts` zero; `since ≤ K`. Whether it occupies a pad is the pad's (O1).
- **Landed** (L2): not in Transit; its frame binds an environment; its gear deployed and `n ≥ 1`; velocity and angular
  velocity zero; `since ≤ K`; `contacts` equal to §6.2's recomputation at the restored state and content state, and
  the ship stands there (at least `min(n, 3)` bits and one seated gear; T9 and T10 keep this every tick, whatever the
  ship's gravity walk, §10.3); `pad` zero or a usable pad of the ship's frame whose volume
  contains its pivot (a touchdown takes the first such pad, a spawn names its own, so restore asks for containment, not
  for the first); `cleared` only with a pad; its latched demand, evaluated as at tick `K`'s stage 3L, does not lift
  (T6 would have lifted it, and touchdown consumes an older latch).
- **Pads** (O1, O2, §7.4): ordinals in range; `epoch = 0 ⇒ holder = 0`; an occupant is a live incarnation of that
  generation, in the pad's frame, its pivot inside the volume, the pad usable (**Landed is not required**: a lifted or
  unsupported ship still inside the volume stays the occupant); every Landed ship with `pad` = p ≠ 0 finds p occupied; a
  sparse row equal to the initial row is refused (canonical encoding).
- **Frame apertures**: only an aperture that `UC_ENV_DOOR` could have changed (resolved, carrying no pad) may differ.
- **Tightness.** Each clause is met with equality by a reachable state, and §17 PR 2 restores one at each: a ship lifted
  inside its pad's volume (Flying occupant), one that lost support there, one Landed on an occupied pad (`pad` set, not
  the occupant), overlapping pad volumes with a spawn on the second, a Landed ship holding a horizontal latch.
- The golden bytes (`canonical_encoding_golden_bytes`) and the malformed set are written from this text.

## 10. Environment membership: entering and leaving environment frames (PR 3)

Contact no longer depends on membership: §5.3's contact set holds every environment a ship can reach. Membership decides
the ship's **coordinates** (precision stays local to the environment it flies in), its **gravity** (a hangar's grid,
F5) and **where it can land** (gear rays and pads are those of its own frame, §5.3, §6.2). F7 decides when a ship's
frame becomes an environment frame, by its end state at stage 6, as F5 does for bodies. The clusters, the guards and
the carry error (§3.3) land in PR 2 with the contact set; entry, exit and the support transfer land in PR 3.

### 10.1 Frames

- A **membership frame** is the root, a body frame, a frame with a grid, or a frame that binds an environment. A
  **placement frame** is any other content frame (the Lorville city; the star). An **environment frame** binds an
  environment section.
- The **approach parent** `P(E)` of an environment frame `E` is its nearest proper ancestor that is a membership frame:
  Lorville's hangar → Hurston (the city is a placement frame); Green Glade's large hangar → the station (it binds the
  exterior); the station → L1 (its grid).
- The **candidates** of a ship in frame `F` are the environment frames `E` for which `F` lies on the path from `P(E)`
  down to `E`'s parent (both inclusive). A ship in Hurston's frame or in the city frame (F6 PR 3's arrival frame, §12)
  has Lorville's hangar as a candidate. Ship frames are never on such a path: a carried ship enters nothing.
- The path from `F` to any candidate crosses only static content links (no body link lies strictly below `P(E)` on it,
  since a body is a membership frame), so every candidate is in `F`'s cluster (§3.3), and carrying into `E` is F4's
  link algebra over static links, within §3.3's per-tick carry error (r1 called it exact; it is exact only for
  unrotated links and half turns about a coordinate axis).

### 10.2 Entry, exit and the support transfer (Declared)

**r2's lookahead is withdrawn** (review r2, finding 7). r2 entered `E` when the pivot came within `L = R + V + A` of its
box, with `A = 2⁴²` s-units stated as 1.22 m. At 3,600,000 s-units a millimetre that is **1,221.7 m**: r2 misconverted
it by a factor of 1,000, and its derivation from admitted accelerations (2⁴⁰ µm/s² per axis, about 1.1 × 10⁶ m/s²)
really does give a kilometre. That conservative kilometre is not intended: it would have switched a ship's coordinates
and gravity (a hangar's grid pulls along the hangar's −Z) more than a kilometre from the hangar. A smaller bound derived
from data is not available either, since F5's lift is bounded only by its 2⁴⁰ µm/s² saturation. r3 needs no such bound:
coverage comes from the contact set, decided from the tick's own reach box (§5.3), so membership can follow the pivot's
position alone.

For a ship with pivot `p` carried into `E`'s coordinates (s-units) and `E`'s box (§3.3, mm × 3,600,000), with `R` the
contact body's reach (§5.1):
- **Entry** (a ship in `F` with candidate `E`): when on every axis `lo − R ≤ pᵢ ≤ hi + R` (exact `i128`): the pivot
  within the reach of the box, the closest a ship whose body touches `E`'s geometry can be. **Several candidates
  qualifying** (review r1, finding 6): the first whose box contains the pivot, then the first by frame id (Declared,
  §20). The others stay in the contact set (§5.3), so the choice changes the ship's coordinates, gravity and landing
  frame, never which geometry it feels.
- **Exit** (a ship in `E`): when on some axis `pᵢ < lo − R − h` or `pᵢ > hi + R + h`, **`h` = 1 m** (3.6 × 10⁹
  s-units); it moves to `P(E)`.
- **The support transfer** (review r2, finding 8). Overlapping sibling environments can hold a ship on the second's
  floor while its pivot stays inside the first's box, which it then never exits; r2 left it Flying there for ever. At
  step 3, a Flying ship with `v · (M e_z) ≤ 0` that does not stand in its own frame (§6.2) tries each other environment
  `E′` of its contact set in frame id order. **The tested pose is the committed pose** (review r3, finding 10; r3
  carried the gear points one by one for the test while the reframe carries the pivot and composes the attitude, so at
  a triangle edge or the band's last millimetre the two could disagree): for each `E′` the transfer forms the exact
  candidate reframe once, F4's `carry` of the pivot and the orientation through the common ancestor (all static links
  of one cluster), with its own rounding, and runs §6.2 on that candidate pose in `E′`. The first `E′` where the
  candidate stands is committed by that same reframe, the candidate pose unchanged, in place of step 3's ordinary
  entry; a refused reframe (range, link, rate, depth, an exhausted epoch) commits nothing, and the next `E′` is not
  tried. Step 5 then evaluates §6.2 on the committed pose, which is the candidate tested, so it finds the same mask and
  touches the ship down there. A ship whose gears are in contact only across two environments together is in neither's
  landed rule and stays Flying, resting on its gear (Declared, §20).
- **A refused crossing** (range, link check, rate, depth, an exhausted epoch; §10.3) leaves the ship in its frame with
  every reachable environment still in its contact set, and is retried at the next tick's stage 6. Its consequences are
  bounded: a refused entry keeps the ship's coordinates and gravity those of `F` and keeps it from landing on `E`'s pads
  (T8 needs the pad's frame) until an entry commits; a refused exit keeps it in `E`'s coordinates. Neither loses contact.
- **On the route** (re-measured for r4 on the prepared packs with a throwaway tool outside the repository, `R` by F4's
  `⌈‖c‖ + ‖h‖⌉ + 1`: Golem 9,432 mm, C2 66,134 mm; the boxes include every layer and both endpoints of every aperture):

  | Crossing | Box face along the pad's up | entry (`+ R`) / exit (`+ R + h`) | r2's rule, `V` = 0: `+ R + 2⁴²` s-units (1,221.68 m), `+ h` for an exit |
  |---|---|---|---|
  | Golem leaving Green Glade's exterior, climbing from the gate pad `46d590e9` | 685.6 m | exit at 696.1 m | 1,917.7 m |
  | Golem entering Lorville's hangar, descending onto `49ea16e7` | 123.5 m | entry at 132.9 m | 1,354.6 m |
  | C2 entering Lorville's hangar | 123.5 m | entry at 189.6 m | 1,411.3 m |
  | C2 entering the large hangar, descending onto `4cb68bf3` | 75.0 m | entry at 141.2 m | 1,362.9 m |

  (r3's last column added `h` to the entries too, a metre too high; review r3, finding 19.)

  Each ship's Lorville entry height equals the corridor's `H_box` (§11.3, the box's height above the pad plus `R`), so
  a descending ship enters the hangar's frame where the terminal column's top meets the box's reach. The large hangar's box lies inside the exterior's
  box (nested; both in the root's cluster). The exterior's box is 8.3 × 18.8 × 1.4 km; the four Green Glade pads share
  its 685.6 m face.
- **What is not claimed.** No bound on chatter beyond the band `h`: a ship accelerating hard near the threshold can exit
  and re-enter on consecutive ticks; each is one committed crossing. A ship created, reframed or arrived near an
  environment in another frame has that environment in its contact set from its first tick (§5.3) and enters at stage 6
  once its pivot is within `R` of the box, possibly already meeting geometry (F4's start classes then apply: it moves
  out or along, or holds).

### 10.3 Stage 6, in order

For each Flying Ordinary ship (F6's Transit and Settled columns excepted; Landed ships skip steps 1–3, §6.3), in
persistent-id order:
1. **F7 exit**: in an environment frame `E` beyond its exit threshold → reframe to `P(E)`;
2. **F5's crossings** (exits, then entries), as F5 §2.5;
3. **F7 entry**: the support transfer when it applies (§10.2), else the first qualifying candidate (§10.2's order) →
   reframe into it;

Then, over all pads in ordinal order:
4. **vacating** (§7.4);

Then, for each Flying Ordinary ship and each Landed ship, in persistent-id order:
5. **F7 landing**: touchdown (T8) for a Flying ship; contacts change (T9) or support lost (T10) for a Landed one; then
   the occupancy claim (§7.4).

Vacating precedes landing so that a ship touching down on a pad its former occupant left in the same tick claims it.
PR 2, which lands before membership, has steps 2, 4 and 5 in this order; PR 3 adds steps 1 and 3.

Each reframe is one ordinary reframe (F4's `carry`): the membership and own-frame epochs increment once; any denial
(range, link check, rate, depth, an exhausted epoch) refuses that step, keeps every step already committed, and the
next tick tries again (F5's policy; §10.2 states what a refusal leaves). An entity whose walk is `OutOfRange` skips
steps 1–3, as it skips F5's; **step 5 runs whatever the walk** (review r3, finding 16): it reads only the ship's own
frame's environment and pads, and r3's skip would have left a parked ship's mask stale when a door opened under it,
which restore (L2) rejects. Bodies and walkers are not moved by steps 1 and 3 (walkers keep F8's own
relocation).

**The crossing is not evented** (as F5's): the publication shows the frame and the membership epoch.

## 11. The approach: corridor and terrain clearance (PR 3)

The coarse elevation map is not a contact surface (owner decision, §8 of `docs/04-persistent-universe.md`; WP-F10 §7).
The approach's clearance over it is a **planned and measured margin**, not a rule that moves ships: a corridor is
planned from data, its margin is computed exactly and must meet a data-derived requirement, the brain flies it, and the
flown trajectory's margin is recorded.

### 11.1 Frames and inputs

- **The body frame** `B`: the nearest body ancestor of the landing area's frame (Hurston). Every corridor point is fixed
  in `B` (s-units): Lorville turns with `B`, so the corridor does not depend on the spin phase.
- **The pad in `B`**: its origin `P_B` and up `U_B` (ppm), carried up through the static links (hangar → city →
  Hurston). On the route: 886.6 m above the reference sphere, `U_B` within 0.29° of the radial.
- **The terrain** of `B` (F3's `terrain` section; refused without one), sampled by F3's containing texel and exact
  height. **The terrain under a point**, `T(x)`: the maximum height over the 3 × 3 block of texels around `x`'s
  containing texel (rows clamped at the poles, columns wrapped). **The terrain under a piece** (review r3, finding
  14), `T(a, b)` for a straight piece from `a` to `b` of ground length at most Δ (§11.3 step 5): the maximum over the
  **window** of rows `min(rₐ, r_b) − 1` to `max(rₐ, r_b) + 1` and columns `min(cₐ, c_b) − 1` to `max(cₐ, c_b) + 1`
  (wrapped; `r`, `c` the endpoints' containing texels), widened by one more row on the pole's side when the piece's
  great circle reaches its latitude extremum strictly inside the piece (decided in `f64`, row F7-6; planning only).
  A piece no longer than half the smallest texel dimension crosses at most one row and one column boundary, so every
  texel its ground track enters is in the endpoints' rows and columns, the extremum row aside; the tube (`ρ ≤ Δ`, step
  5's `POLE`) adds at most one texel each way. So `T(a, b)` bounds the map under the whole tube around the piece,
  where r3's waypoint value `T(x)` covered only the blocks at the two ends (a diagonal piece can cut a corner whose
  neighbour is in neither end's block).
- **The ship's reach** `R` (§5.1; Golem 9,432 mm, C2 66,134 mm by F4's `⌈‖c‖ + ‖h‖⌉ + 1` on §1's integer hull box, no
  gear point larger; r3 said 66,135, review r3, finding 19) and the **tracking bounds**, inputs of the plan that
  the brain (§12.2) asserts every tick: `d_t` along the corridor (default `R`) and `d_c` in the terminal column (default
  1 m; review r1, finding 11), both comparison inputs, recorded. The **tube radius** `ρ = R + d_t` (`2R` by default):
  the ship's own extent plus its tracking bound.
- **The required margin `M_req`**: the largest absolute residual between the map and N7's two control sets (the 19
  spring nodes and the 173 `RastarLocationEntity` placements, `docs/pu/planet-data.md`), rounded up to the micrometre.
  Data-derived (§11.2), Declared as the rule.

### 11.2 Terrain schema 2 (PR 3; amends WP-F3 §3)

The rules need `M_req` and cannot read the archive. `world-pack --terrain` already rebuilds N7's controls for F3's
archive test; PR 3 moves that reconstruction into the extractor and writes **terrain schema 2**: schema 1's fields plus
`control_residual_max` (`Interpreted`, µm, model `Metres` on the decimal it computed, provenance Declared, its note
naming both control sets and their counts), and `control_count u32`. Schema 1 still decodes; the corridor requires
schema 2. The archive test prints `M_req` beside N7's r and RMS (0.9631 / 219.09 m and 0.9793 / 145.91 m).

### 11.3 The corridor (`landing::corridor`, a pure function)

`plan(content, ship asset, start: (frame, pos), pad, facing, (d_t, d_c, α_c), apertures₀) → Result<Corridor,
Refusal>`, a finite, deterministic construction: steps 1–6 depend on no later step and iterate nothing (review r1,
finding 10); step 7's aperture search is bounded by the number of frame apertures (review r3, finding 13):
1. **The inputs and the capability.** `apertures₀` is an explicit aperture snapshot (the publication's at the planning
   tick), and `α_c` an explicit input beside `d_t` and `d_c` (r3 used both without passing them); both are recorded,
   so the plan is reproducible from its arguments. **The ship must hover at the gate, asked of the model for the
   planned pose** (review r3, finding 8: the seam's query reads a live ship, the planner has an asset). The planner
   builds every argument of the seam's existing `capabilities(params, state, kinematics, mode, environment)` itself:
   `params` from the asset (`FlightModel::params`), `state` the model's initial state (`FlightModel::initial`), the
   kinematics of a ship at rest at the gate in the nominal orientation `q_nom` (below), mode SCM, and F5's sample at
   the gate (gravity and density from the body's data at `T`'s position in `B`, wind 0: the functions stage 2 uses).
   `hover` false refuses `NOT_VTOL` (F0's seam: a later model without VTOL refuses here). The same call is made at
   `S` and reported. Whether the ship can also **brake** as the brain asks is not predicted: it is measured (§12.2).
2. **The gate `T`** = `P_B + U_B·H`, on the pad's up axis, with `H = max(H_box, H_map)`:
   - `H_box`: the height of `E`'s box above the pad along its up (the maximum over the box's eight corners of
     `(corner − O)·u_pad`, exact) plus `R`: the terminal column starts above the hangar's geometry. Lorville: 123.5 m +
     `R`;
   - `H_map`: the height that puts `T`'s altitude at `T(P_B) + ρ + M_req`: `⌈(need − alt(P_B)) × 10⁶ ÷ c⌉` µm with `c`
     the floor of `U_B · P̂_B` in ppm (refused below 990,000 ppm: a pad leaning more than 8° from the radial,
     `PAD_LEANS`). The margin of the piece ending at `T` (step 6) must then meet `M_req`; a shortfall `s` raises `H` by
     `s + 2` µm once, and a second shortfall refuses (`GATE`; tested by forcing it).
3. **The ground track** of the arc, independent of any altitude: from `S`'s direction `Ŝ` to the pad's direction
   `P̂_B` (the arc ends radially above the pad origin, step 5), `ω` the angle between them, refused when
   `ω > π − 10⁻²` (`ANTIPODAL`); **`k = ⌈ω R_body ÷ Δ⌉`** chords (r1 counted them at the cruise radius, which made the
   count depend on the altitude it was choosing); the `k + 1` unit directions by spherical interpolation in `f64` (row
   F7-6). **`ω = 0`** (a start straight above the pad's direction, review r3, finding 14): `k = 0`, no arc, and the
   radial from `S` ends at `A′` (slerp's division by `sin ω` never runs). Each piece's terrain `T(x̂ⱼ, x̂ⱼ₊₁)` (§11.1)
   depends on the directions alone (F3's texels), so the whole arc's terrain is known before any altitude is chosen.
4. **The cruise altitude**, in one pass: `h₀ = max(alt(T), maxⱼ T(x̂ⱼ, x̂ⱼ₊₁) + ρ + M_req)`; the **sag bound**
   `s_chord = ⌈(R_body + h₀ + Δ) · Δ² ÷ (8 R_body²)⌉` µm (a chord between directions at most `Δ ÷ R_body` apart, at
   radius `r`, sags at most `r Δ² ÷ (8 R_body²)` below its endpoints, and `r ≤ R_body + h₀ + Δ` below; any other
   straight piece at most Δ long above `R_body`, such as the connector's, dips at most `Δ² ÷ (8 R_body)` ≤ `s_chord`
   below its lower end, review r3, finding 14); then `h_c = max(alt(T), maxⱼ T(x̂ⱼ, x̂ⱼ₊₁) + ρ + M_req + s_chord)`.
   Since `h_c ≤ h₀ + s_chord`, the bound used for `r` holds whenever `s_chord ≤ Δ`, which is checked (else `SAG`; not
   expected for any `Δ` below `R_body`, tested by forcing). Lorville: `s_chord` ≈ 0.3 m.
5. **Waypoints**, all at ground spacing at most **Δ = half the smallest texel dimension** over the corridor's latitude
   range (`π R_body ÷ H_tex` north–south, `2π R_body cos φ_max ÷ W_tex` east–west; Lorville: 1,533.98 m), refused when
   `ρ > Δ` (`POLE`: the 3 × 3 block would not cover the tube):
   - **the start climb**, when `S` is below its requirement (`margin(S) < M_req`, step 6): `S` → `S_req`, radially to
     the altitude `T(S) + ρ + M_req` (rounded up to the µm); every point of it shares `S`'s direction, hence `S`'s
     texel block, so its margin grows with altitude and its minimum is `margin(S)`, at `S`;
   - `S` (or `S_req`) → `S′`, radially to altitude `h_c` (climbing or descending), sampled every Δ;
   - `S′` → `A′` along the great circle at `h_c`: step 3's directions, each scaled to radius `R_body + h_c` and rounded
     to s-units;
   - `A′` → `T`, a straight segment sampled every Δ, where `A′ = (R_body + h_c) · P̂_B` is the arc's last point (r1
     put `A′` on the pad's up axis, whose direction from the centre depends on the height; the pad's up is within 0.29°
     of the radial on the route, so the segment is nearly vertical);
   - **the terminal column** `T` → the rest pose (§4), along `−u_pad` in the pad's frame: step 7.
6. **Margins, per piece**, exact integers (review r3, finding 14): for each waypoint `x` its altitude
   `a(x) = r̂ − R_body` (µm; `r̂` by F5-1/F5-2 from the s-unit norm); for each piece `(x, y)` between consecutive
   waypoints, **`margin(x, y) = min(a(x), a(y)) − s − T(x, y) − ρ`**, `s` = `s_chord` for every piece that is not
   radial (the arc's chords, the connector `A′` → `T`) and 0 for a radial piece (its altitude is monotone). **The
   corridor margin** is the minimum over every piece from `S_req` (or `S`, without a start climb) to `T`. It is
   admitted when at least `M_req` (else `MARGIN`, naming the piece and its window). It bounds the clearance of the
   whole tube, between waypoints as well as at them. **The start climb is exempt** (a start below the requirement
   cannot be helped, and the climb from it is vertical): its minimum, `margin(S)` = `a(S) − T(S) − ρ`, is reported as
   the **start margin** with the climb's length, and the witness reports the flown minimum over it separately.
7. **The terminal column, bounded and swept** (review r1, finding 11). The map's exemption covers exactly the
   **column tube**: the points within `R + d_c` of the segment from `T` to the rest pose's pivot, nothing else (the
   approach, the gate and the arc keep the map's requirement). In it, clearance comes from authored geometry:
   - **The orientation envelope** (review r2, finding 5). In the column the ship's orientation `q` stays within angle
     `α_c` of the nominal one `q_nom` (body +Z on `u_pad`, body +X on the pad's facing): `2 arccos(|q · q_nom| ÷ (‖q‖
     ‖q_nom‖)) ≤ α_c`, a plan input like `d_c` (default 1°, a comparison input), asserted by the witness every column
     tick (§12.2). A rotation by at most `α_c` moves a point at distance `r` from the pivot by at most `2r sin(α_c ÷ 2) ≤
     r α_c`, so every point of a box with reach `r_b` stays inside that box at `q_nom` grown by `⌈r_b α_c⌉` mm on every
     axis (the Golem's hull box: 165 mm at 1°; the C2's: 1,155 mm).
   - **The span: every pose the witness admits, down to the deck** (review r3, finding 15). The witness admits the
     pivot within `d_c` of the **finite** segment from `T` to the rest pivot, which includes up to `d_c` beyond `T` along
     the axis, and it keeps asserting `d_c` and `α_c` until touchdown (§12.2). The span therefore runs from `T` raised
     by `d_c` along `u_pad` down to the rest pose lowered by its deciding gear's `Gᵢ` (the gear stands `Gᵢ` above its
     surface at rest, and contact stops it above the surface: F4's floor seats it, §6.2). r3 stopped at a column floor
     `⌈R α_c⌉` above the rest pose and left the rest to contact, while the route's verification there used a fixed
     orientation and the centreline only.
   - **`column_check`**: the contact body (§5.1) at `q_nom` with every box grown by `⌈r_b α_c⌉` on every axis and by a
     further `d_c` along the pad's two horizontal axes (a gear point at reach `r_g` becomes a box with horizontal half
     sides `⌈r_g α_c⌉ + d_c` and vertical half side `⌈r_g α_c⌉`), swept over the span, against **every environment of
     the pad frame's cluster** whose box meets the tube (§5.3's set along the whole path: the hangar, and the station
     exterior for a nested hangar), under the candidate snapshot, by §13's swept lower bound. One classification over the
     whole span: above the **touchdown window** (the span's last `⌈R α_c⌉ + Gᵢ`) every obstacle must be clear;
     inside it, a **gear box**'s non-positive bound against a triangle whose facing normal against the downward travel
     points up the lattice axis (`n′ · m₃ > 0`, exact: a face a gear can stand on) is classified `support` and allowed,
     and everything else (the hull box, a gear box against a face that does not support it) must be clear. So a lip, a
     sill's side or a wall near the floor is checked down to the deck under every admitted pose. An inconclusive
     interval refuses (`COLUMN_BLOCKED`).
   - **The aperture search** (review r3, finding 13; r3's "repeat until clear" had no initial snapshot, no order and no
     refusal when an already open aperture still blocks). Start from `A₀ = apertures₀`. At step `i`: compute
     `rest(…, Aᵢ)` (a refusal refuses the plan, `COLUMN_REST` with its code); sweep the span down to that rest pose
     under `Aᵢ`. Clear: **accept `Aᵢ`**. Blocked: take the first blocking pair in the sweep's order (path position,
     then environment frame id, object, triangle); if its object belongs to a frame aperture closed in `Aᵢ` that
     `UC_ENV_DOOR` can open (resolved, carrying no pad), `Aᵢ₊₁` is `Aᵢ` with it open; otherwise (an aperture already open
     in `Aᵢ` that still blocks: no progress; any other object) refuse `COLUMN_BLOCKED`, naming the object. Each step
     opens one more aperture, so the search ends within the cluster's frame-aperture count. **`column_apertures`** is
     what the accepted snapshot opens beyond `apertures₀`, in the order found; **the rest pose under the accepted
     snapshot** is the span's bottom and the brain's final target. Lorville: exactly the roof, `child/15`, in one step
     (asserted structurally in the archive test: one aperture, initially closed, that clears the column when open).
   - **Where the map cannot establish clearance** (review r3, finding 14): the plan computes, per piece of the span
     (pieces at most Δ), the part whose altitude in `B` lies below `T(x, y) + R + d_c + M_req`, and reports
     `column_unverified_by_map` as that interval of heights above the pad, its length and its largest deficit; there
     only the cluster's authored geometry is checked, and anything not in an environment section (Lorville's city
     geometry, owner decision 6) is not. r3 asserted "the whole column" from the pad's elevation; the gate satisfies
     `a(T) ≥ T(T) + R + d_t + M_req`, so with `d_t > d_c` the column's top can be map-verified, and the interval is
     whatever the plan computes. Lorville: below the coarse surface at the pad (12.3 m, §1) it is unverified by
     construction; the plan reports the rest on the prepared packs (§17 PR 3).

The corridor records its inputs (`apertures₀` included), its waypoints, `ρ`, `d_t`, `d_c`, `α_c`, `M_req`, `H`, `h₀`,
`s_chord`, `h_c`, the corridor margin and the piece where it occurs, the start margin and climb, the accepted snapshot
and `column_apertures`, the rest pose under it, the span's swept margins per obstacle and the unverified interval, and
its **digest** (BLAKE3 over its canonical encoding), which the brain's checkpoint carries (§12.2). Its arithmetic is
integers except the texel selection (F3's), the interpolation and the vertex test in `f64` (row F7-6).

**How it composes.**
- **F5:** the corridor is in the body frame, where F5 carries children without inertial terms; the sample (gravity, air
  density, wind 0) acts on the ship through the model. Below 10 km gravity is exactly `g₀` (F5 §3.2); the hangar's grid
  gravity takes over inside the hangar frame (−9.81 m/s² along its −Z, 0.29° from the radial).
- **F4:** the brain flies by `UC_DEMAND`, in precision mode (velocity targets in v-units, body axes, clamped to SCM by
  the model) except option (b)'s cruise in maximum mode (§12.2); the model's limits and F5's aerodynamics decide what
  the ship achieves, and the witness measures whether it kept the plan's bounds; contact governs the touchdown.
- **Data only:** `R` from the hull and supports, `M_req` from the map and N7's authored controls, `Δ` from the map's
  dimensions, `H` from the hangar's geometry and the map, the pad from F3's placement chain. No constant enters but the
  declared rules (§19).

## 12. The route: what is independent of the middle leg, and what each answer adds (PR 3)

### 12.1 Independent of the owner's answer

Spawn on Green Glade's gate pad under its grant; lift-off; vacating and release; leaving the station's frame (§10) into
L1's; F6's leg to Hurston's arrival point (1,050 km, 50 km up); the Lorville pad's grant; the roof opened; the corridor
from a start point, flown; the terminal column; touchdown, cleared, all gears in contact; the release. Every rule in §2–§11
is independent of the middle leg; only the corridor's **start** and the witness's **middle** depend on it.

### 12.2 The approach brain (`uc_conformance::approach`)

A deterministic controller, not a rule: it reads the session's publications (pose, velocity, frame, the frames'
transforms) and emits commands, which are logged; replay needs only the log. Its parameters are comparison inputs
(§19). The same controller serves both options (review r1, finding 12).
- **Its state** is `(segment j, phase, braking)` only, `j` indexing the corridor's segments in order (the start climb,
  the radial, the arc's chords, `A′` → `T`, the column) and `phase` one of Level, Track, Column, Landed, `braking`
  whether the arc's cruise has switched to precision (below). Everything else is read from the publication each tick.
  **Its checkpoint** (review r3, finding 13) is that triple, the plan's recorded inputs and the plan's digest (§11.3):
  a restore re-plans from the inputs and refuses to resume unless the digest is equal. Because a bound session cannot
  be checkpointed (`uc_checkpoint` is `UC_UNSUPPORTED` with a registrar bound, `lib.rs`), the route witness's
  mid-approach restore runs in an **unbound replay** of the bound run's log (every command, the host's system commands
  `UC_PILOT` and `UC_PAD_LEASE` included, which an unbound session accepts from its caller): the replay checkpoints and
  restores the session and the brain at the chosen ticks and must match the bound run's state hash every tick and its
  command stream exactly.
- **Frames and axes** (review r3, finding 18). The plan's targets are in `B` (positions in s-units, velocities in
  v-units). Each tick the brain carries them into the ship's current frame `F` (`B`, the city or the hangar) through
  the published static links between `F` and `B` (rotations only, for directions and velocities: F4's `rotate` and
  `rotate_t` with their rounding), and then into body axes with the ship's published orientation:
  `v_body = rotate_t(M_q, v_F)`, each component rounded to the v-unit (F4 row 9). Velocities are relative to the ship's
  frame; `B` and its static children are carried without inertial terms (F5), so no `Ω × r` enters. `UC_DEMAND`
  receives the body-axis vector.
- **Attitude.** The target orientation of each segment: body +Z on the **local up** (outside the hangar frame the
  radial `p̂` at the published pivot in `B`; inside it `u_pad`), and body +X on the segment's **heading**: on the arc,
  its direction of travel at the pivot projected onto the local horizontal; on the start climb and the radial, the
  first chord's heading (the pad's facing when `ω = 0` and there is no arc); from `A′` on, the pad's facing. A ship
  arriving with its +X across the chord (a chord transverse to its axis) therefore turns at the start, in Level,
  before it moves along the arc.
- **Advancement.** Segment `j` runs from waypoint `wⱼ` to `wⱼ₊₁`. The brain moves to `j + 1` when the pivot has passed
  segment `j`'s **end plane**: `(p − wⱼ₊₁) · (wⱼ₊₁ − wⱼ) ≥ 0` (exact `i128`, s-units in `B`, or in the pad's frame for
  the column), repeated in the same tick while it holds for the next segment (r1's "passes its start's plane" held at
  once). The column's end is the rest pose; the brain leaves it only by touchdown (phase Landed).
- **Level** (at the start, at each stop, and whenever the orientation error, the rotation angle from the published
  orientation to the target, exceeds `α_c ÷ 2`): the angular demand is the error's axis-angle vector in body axes
  times a gain, clamped (both comparison inputs); linear demand zero; mode SCM. Track resumes when the error is below
  `α_c ÷ 4`. The column is entered only once the error is below `α_c ÷ 4` at the gate, and the brain re-levels in place
  whenever it exceeds `α_c ÷ 2` there.
- **Stops.** The brain plans to stand still at every waypoint where the path turns by more than twice the arc's chord
  angle `2Δ ÷ R_body` (the start climb's top `S_req`, `S′`, `A′`, the gate `T`) and at the rest pose; the arc's own
  joints, which turn by at most `Δ ÷ R_body`, are flown through.
- **Braking: a commanded curve, its feasibility measured** (review r2, finding 10; review r3, finding 8). The speed
  target along the path is **`v_target = max(c, √(2 a_b d_s))`** while `d_s > 0`, `d_s` the path distance left to the
  next stop and `c` the creep speed; **`a_b` is a comparison input** (default 2 m/s², recorded). r3 derived `a_b` from
  directional acceleration limits and a mode speed limit that the seam's `Capabilities` (`hover`, `hover_if_turned`,
  `min_flying_speed`) does not expose, and even those limits would not bound the *net* braking of a ship whose upward
  thrust barely exceeds gravity, since F5 clamps compensation and braking into the same thrust box. So no braking
  capability is predicted: the brain commands the curve, and the model, F5's drag and gravity decide what the ship
  does. **The witness measures it**: each stop's overshoot past its end plane, the largest deceleration shortfall
  against `a_b`, and the tracking bounds below, every tick; a breach fails the witness and names `a_b`. A ship that
  cannot follow the curve (a barely hovering model on a descent) fails that way, through the same consumer for the
  reference and the substitute models.
- **Modes, per segment kind.** Arc chords (option (b)'s cruise), until braking: **maximum mode** (2), the linear demand
  `10⁶` ppm along body +X (the heading) plus a capped cross-track term in ppm, clamped to ±10⁶: full forward, so the
  brain needs no mode speed limit. **`braking`** becomes true at the first arc tick at which the published speed along
  the path reaches `√(2 a_b d_s)`, and stays true. From then on, and on every other segment (the start climb, the
  radials, `A′` → `T`, the column, and option (a)'s whole corridor): **precision mode** (3), the velocity target
  `v_target` along the segment plus a capped cross-track term, in v-units, converted to body axes as above; the model
  clamps it to SCM (F4 §3), so a ship faster than SCM at the switch decelerates at its own limits to SCM and then
  follows the curve. The demand is therefore not continuous at the switch; r3 claimed continuity from a limit the
  brain cannot read. One mode per demand, so a tick never mixes them.
- **Arrival from F6** (review r3, finding 18): the brain starts from the **published** velocity at its first tick, F6's
  `v₀` (the forward speed at Engage clamped to `[0, engageSpeed]`, 0 for a stationary Engage, at most 1,500 m/s) along
  the route, relative to the arrival frame; Level runs first only when that speed is below `c`, otherwise the brain
  tracks the radial in precision mode at once and the model brakes.
- **At a stop:** past its end plane the linear demand is zero until the published speed is below `c ÷ 2`, then Level
  runs for the next segment's attitude; zero demand once Landed (and touchdown consumes any latch, §6.3).
- **Arithmetic:** the brain's targets, errors and gains are `f64` under §3's contract (`libm`, no FMA, a fixed order),
  rounded once to the demand's integers, and it keeps no state beyond the triple, so restore reproduces its command
  stream (tested on both sides of the switch).
- **Tracking bounds:** every tick the pivot's distance to the current segment is at most `d_t`, and in the column (to
  touchdown) at most `d_c` with the orientation error at most `α_c` (asserted by the witness; a breach fails it, since
  the corridor's and the column's clearance were proved for those bounds only).

### 12.3 Option (a): F6 PR 3's surface jump (F6's recommendation)

F6 PR 3 delivers the client's spline jump from Hurston's arrival point to Lorville's destination (arrival radius 20 km),
arriving in the city frame. **F7 adds:** the corridor's start is that arrival (in the city frame, carried to `B`); the
corridor is about 20 km long (one or a few arc chords, `h_c` set by the mountains around Lorville: the map reaches
3,067.6 m within 16 texels); the witness's middle is F6's two legs. **F7 removes:** the long corridor, the phase search
and the long flight below. **Dependency:** PR 3's route witness merges after F6 PR 3; every other part of PR 3 does not
wait for it.

### 12.4 Option (b): F7 flies the gap

No F6 PR 3. **F7 adds:**
- the corridor from Hurston's arrival point (in `B`), first radially down from 50 km to `h_c`, then along the great circle
  for **about 620 to 2,600 km** depending on Hurston's spin phase at arrival (F6 §16), at most about 1,700 chords at
  Lorville's Δ;
- **the departure tick** (F6: "F11 picks the departure tick"): `landing::best_departure`, a pure function that, for every
  candidate tick over one revolution (535,680 ticks), carries F6's fixed arrival point into `B` at the arrival tick
  (`q(k)`) and takes the tick with the shortest ground distance to Lorville (ties: the earliest), so F11 and the witness
  use one rule;
- **the atmospheric descent** from 50 km starting at the published arrival velocity (F6's `v₀`: the forward speed at
  Engage clamped to `[0, engageSpeed]`, so anything from 0 to 1,500 m/s; r3 assumed the 1,500 m/s bound, review r3,
  finding 18), braked by the brain's curve within the model's limits and F5's drag, measured (§12.2);
- **the cruise** in maximum mode (§12.2; at its `maxSpeed` 1,010 m/s about 10 to 43 minutes of simulated time at the
  extremes, about 37,000 to 155,000 ticks; at SCM's 203 m/s it would be 50 minutes to 3.6 hours): its length makes it a
  `uc-bot` run only, not a corpus case;
- the margin over the whole ground track, recorded per segment.
**F7 removes** nothing of option (a) but its start; the corridor rule is the same function.

### 12.5 The route witness

`uc-bot --landing-route RECORD [BUNDLE]` and a `ucsim` test, through the C ABI with the test registrar bound (a real
pad lease), on Windows and Linux (`check_determinism.ps1 -LandingRoute RECORD`). It reads the migrated `phase1_route`
record (WP-F8 §8: the Golem the pilot on `46d590e9`, Lorville's pad free) and runs:
1. claim the gate pad's lease; the host's `UC_PAD_LEASE` applies (tick `k_g`);
2. `UC_PAD_SPAWN` the Golem there (tick `k_s > k_g`): Landed, occupant, `cleared`;
3. claim the pilot seat (FlightControl); lift off; `UC_PAD_VACATED`; release the lease; `UC_PAD_LEASE` holder 0 applies;
4. leave the station frame into L1's (one committed exit);
5. F6's orders: target Hurston, spool, calibrate, engage; `QT_ARRIVED` in Hurston's frame;
6. the middle leg for the chosen option (§12.3 or §12.4);
7. claim Lorville's pad lease (renewed every 300 ticks while held); `UC_PAD_LEASE` applies (tick `k_l`);
8. plan the corridor; open `column_apertures` by `UC_ENV_DOOR`; fly it; enter the hangar frame (one committed entry);
9. touch down: `UC_LANDED` with `cleared`, the pad Lorville's, all three gears in contact (the gear-support decision),
   velocity zero (tick `k_t > k_l`); the brain's demand zero;
10. release Lorville's lease (`UC_PAD_LEASE` holder 0; the Golem stays the occupant).

**Witness lines** (equal on both targets): every grant tick and epoch, the spawn and touchdown ticks with their
receipts and events, every frame crossing with its tick, the corridor's margin and waypoint count, the start margin
and the flown minimum over the start climb (reported, not gated), the flown minimum margin (`alt − T(x) − R` over every
flown tick in `B` after the start climb and before the column tube) and where, the maximum tracking deviation along the
corridor and in the column (against `d_t` and `d_c`), the column's largest orientation error (against `α_c`), `a_b`
with each stop's braking start, overshoot and deceleration shortfall (§12.2), the switch tick, the column's
`column_unverified_by_map` interval, the touchdown speed, the final state hash. **The touchdown pose against the rest
pose** (review r3, findings 3 and 15): the flown pose at `k_t` beside `rest(…)` under the plan's accepted snapshot
(pivot offset along `u_pad` and horizontally, orientation angle), each gear's gap to its surface at both poses, and the
seated gear; then §13's gear phase evaluated at the flown pose, in which every obstacle other than the gears'
supporting faces must be clear. The record (`viewer/verification/WP-F7.md`) states `k_g < k_s`, `k_l < k_t`, both
releases after, and `M_req`. **Restore mid-approach** runs in the unbound replay of §12.2 (on the radial, on the arc
before and after the switch, in the column, in the touchdown window), every tick's hash equal to the bound run's.

## 13. C2 clearance runs (PR 3)

**Scenario.** `phase1_clearance` (WP-F8 §8's split: today's `phase1_route` under a new id, the pilot C2 on the large
hangar's pad, a second C2 on Lorville's, the Golem on the gate pad). If F8's PR 2 has not merged when F7's PR 3 starts,
F7's PR 3 makes that split (F8's §8 text, verbatim) and F8 drops it.

**The run.** `uc-bot --clearance RECORD [--vehicle <record>] [--placement <id>]` (`uc_conformance::clearance`), on both
targets (equal reports). For each selected placement (by default every C2 placement), in its environment `E`, with the
ship at `rest(…, facing 0)` (§4).

**The clearance body** (review r1, finding 7): the contact body (§5.1) plus the **gear geometry**, each object of the
vehicle's landing-gear aperture at its open endpoint as an oriented box on the ship (its AABB in the ship frame). Every
phase sweeps the whole clearance body, so the gear geometry is measured along every path, not only at rest. **The
obstacles** are the objects of every environment of the pad frame's cluster (§3.3) — for the large hangar, its own and
Green Glade's exterior, carried through the interior's world link (F3's declared identity join, owner question 2) — with
a triangle whose AABB meets a piece's swept clearance-body box (§5.2's construction) grown by `R`. **Every** obstacle
of every phase is reported, none truncated.

**The phases:**
1. **Gear** (at the rest pose, no motion): the gear-support decision (every gear supported, and at least `min(n, 3)` in
   contact by §6.2), each gear's surface object, its gap and its normal; every obstacle's margin `ĝ − Q` to every box of
   the clearance body at that pose. The supporting objects (those the gear rays hit) are classified `support`.
2. **Approach.** Five candidate paths in the pad's frame, each from outside `E`'s box (`R` + 1 m beyond the face it
   crosses) to the **hover point** `d_z ÷ 2` above the rest pose: vertical (+`u`), and horizontal along ±X and ±Y at the
   hover height. For each: §11.3's aperture search on the path from the pack's initial snapshot (the doors it needs
   open), then the swept clearance body under the accepted snapshot.
3. **Touchdown.** From the hover point straight down to the rest pose; the `support` objects' contact at the end is
   expected and classified so; any other object's is an obstruction.
4. **Door.** For each aperture a clear path needed: its objects' swept margins along that path, with the aperture open.
5. **Elevator.** The pad's `motion`: the ship at rest on the pad, translated with the pad from its open endpoint to its
   closed one in a straight line (the clip's path is not carried: Declared, a comparison input), the other apertures
   at their initial state. **Excluded: only the objects that move with the platform** (review r3, finding 17), i.e. the
   objects of the elevator's own aperture, whose `motion` carries the pad. r3 also dropped every object a gear ray hit,
   assuming it rides the platform, so a stationary sill under a gear would have vanished from the sweep and a real
   obstruction could read clear. A `support` object that is not the elevator aperture's stays in the sweep: its contact
   at the start endpoint (the ship standing on it) is classified **`support_fixed`**, reported as a finding (the rest
   pose leans on geometry that does not descend with the pad), and every later interval against it must be clear like
   any obstacle's. Lorville: 104.0 m of travel; the large hangar: 64.0 m. Rules-only (§14).

Expected: Lorville clear vertically with the roof open; the large hangar clear along +X with its front door open.

**The swept margin per obstacle.** Every path piece is a pure translation (fixed orientation), cut into pieces of at
most 25 m, each sampled at spacing at most 100 mm (at most 251 samples, within F4's 256). For an obstacle `O` and a
box `b` of the clearance body, `mⱼ` = the minimum of F4's computed separation `ĝ` over `O`'s triangles at sample `j`,
less `Q`: a lower bound on their true distance there (F4's evaluation error is below `Q`). The true distance changes by
at most the translation's length (it is 1-Lipschitz in translation), so between samples `j` and `j + 1`, `sⱼ` mm
apart, it is at least **`⌊(mⱼ + mⱼ₊₁ − sⱼ) ÷ 2⌋`**: the interval's **swept lower bound**, whatever the obstacle's
thickness. r1's `min ĝ − Q` bounded only the sampled poses.
- **Clear**: every interval's swept lower bound is positive; the obstacle's **margin** is the least of them, in mm,
  with the interval where it occurs.
- **Contact** (proved) **only in F4's confirmed-intersection class** (review r2, finding 6): at some sample a pair of
  `O` has a certain side, **no candidate axis skipped** (F4 skips an edge cross whose squared length is at most 2⁻⁴⁰ ×
  the product of its factors' squared lengths) and **every** candidate separation below `−Q`. Then the true separation
  along every one of the thirteen axes is negative (F4's evaluation error is below `Q`), the set is complete for a box
  against a triangle, and the two intersect. r2 asked only `ĝ ≤ −Q` on a box with extents, which a skipped
  near-parallel separating axis can contradict: such a pair, and every other non-positive bound that is not confirmed,
  is refined and otherwise **inconclusive**, never contact. Reported with the first confirming sample; for a `support`
  object in the touchdown phase it is expected. A gear point's zero-extent box is never claimed in contact (its axes
  are not complete for a point); the gear geometry boxes that contain the feet carry the contact claim.
- **Refinement**: an interval whose swept lower bound is not positive, without a proved contact, is bisected (the
  midpoint sample rounded to s-units), depth-first from the path's start, until each part is clear, a contact is proved,
  or the spacing reaches 1 mm.
- **Inconclusive**: what refinement leaves; reported with the interval and its bound, and never counted as clear or as
  contact.

The report: one line per (phase, path, environment, obstacle, clearance-body box), then per phase the minimum over all
obstacles and the counts by outcome:
`clearance <scenario> <placement> <phase> <path> env=<frame> object=<id> aperture=<id|-> box=<hull|gear:i|geom:j> outcome=<clear|contact|support|support_fixed|inconclusive> margin_mm=<n> at=<interval>`.
The full report stays in `out/` (game-derived); `WP-F7.md` records its digest and each phase's summary.

**What it does not claim.** The margins are lower bounds (F4 §6: no slack bound), so a small positive margin may hide
more room. The run measures; no rule depends on it.

## 14. The contact gate's extension and route coverage (PR 3)

The gate (`scripts/contact_gate.ps1`, `uc_conformance::gate`, WP-N6) keeps its tolerances and its comparison
(**unchanged**, register row "Contact gate tolerances": 2 mm separation and boundary band, the normal rule).
- **Selection.** F8's `-Vehicle` and `-Placement` (WP-F8 §8), plus **`-Pad <landing-area GUID>`** for a vehicle with no
  placement in the selected environment: the script's environment queries use that pad and the vehicle's pack shapes;
  the vehicle-frame queries are not run (they need the ship's actor and are covered where it is placed). The PIE half
  loads only the environment's level for such a run.
- **Route coverage named** (review r1, finding 13). Two disjoint lists per selected route pad:
  - **route-coverage queries**: every gate query that carries the pad it covers (the existing `e/landing/{n}`,
    `e/pad/{n}`, `e/random/{n}`, and F7's compared groups below), each compared with Unreal;
  - **rules-only reports**: §13's measurements that Unreal cannot reproduce (the elevator sweeps), which are not gate
    queries at all: they are listed by id with their reason and their clearance outcome, and never enter the
    covered/uncovered count.
  The run writes `coverage.txt`: for each selected route pad, the route-coverage queries by id with the counts compared,
  uncovered (each with its reasons) and in disagreement, then the rules-only reports with their count and reason.
  **The run fails** if any route-coverage query of a selected route pad is uncovered or in disagreement, or if a
  selected pad has no compared query; a rules-only report never fails it (§13 states its outcome).
- **F7's query groups** (environment frame, per selected pad):
  - `e/rest/{n}/gear/{id}`: §4's search rays at the rest pose, with the decision `e/rest/{n}/all_gear_supported` (the
    rules side through `contact::support`, §4);
  - `e/rest/{n}/hull`: the rest pose's hull box swept down 2 × (C + Q) mm (it must not hit);
  - `e/approach/{n}/{path}`: the clear approach paths of §13 as hull-box sweeps (in segments of at most 10 m, the gate's
    probe scale), with their apertures posed open through the game's door path;
  - not a query: `r/elevator/{n}`, §13's elevator sweeps, **rules-only** (Unreal cannot exclude the moving platform
    from its own collision), listed under the rules-only reports.
- **The attached-pad witness** (F3's "risk for F7", F10 §9): for each pad with `motion` in the selected environment, the
  PIE half poses its aperture at each endpoint through the game's door path and compares the pack's endpoint transform
  with the pad's transform as Unreal places it (the platform bone's world transform composed with the authored
  attachment offset, as the game composes it): position within 2 cm, the full orientation within 0.1°, and the three
  unit-axis endpoints within 2 cm (F10's fixed-pad tolerances). A downward trace from 1 m above the mapped pad origin
  hits the platform's own collision at a distance within 2 cm of **`1 m − h₀`**, `h₀` the surface height **above** the
  pad plane that the rules find at the pad origin (§4's ray with a zero gear offset); the surface lies at the plane
  plus `h₀` (review r3, finding 17: r3 wrote "minus"). This settles whether the environment writer's attachment composition
  (`metadata.rs:182-191`, without `K`'s conjugation) is right; a failure is a writer fix, not a tolerance.
- **The runs that gate F7:** `phase1_route -Vehicle DRAK_Golem -Environment 0` (the gate pad, the departure pad's
  coverage); `phase1_route -Vehicle DRAK_Golem -Environment 1 -Pad 49ea16e7-…` (Lorville's pad, the landing area's
  coverage, environment-only); `phase1_clearance -Vehicle CRUS_Starlifter_C2 -Environment 2` and `-Environment 1` (the
  C2's rest, approach and attached-pad witnesses in both hangars).

## 15. Admission and bounds

At session creation, besides §2 and §3:
- pads per bundle at most `PADS_MAX` = 65,536 (also §9's event bound); frame apertures per bundle at most 2²⁰ (the
  content state's encoding bound);
- a vehicle's gear at most 32; its gear boxes within F4's admission;
- environment boxes: F8's section extent bound (±2²⁵ mm) applies; every body's guards leave both slacks of §3.3 (at
  least `2 (2⁴³ s-units + R_max + C + Q + 1 mm + ⌈E_B⌉)`); every static carry charge `S(F, E′)` ≤ 2¹⁹ s-units; every
  environment box within ±2⁶² mm in every frame of its cluster (§3.3; Phase 1 restrictions, each met by the prepared
  data with a wide margin);
- a landing area's pad usable (F3's landing areas name pads; an unusable one refuses the bundle, since a route names
  it to be landed on).
Each is a PR 1 admission change, classified in §17 PR 1. The corridor's own bounds (§11.3) refuse a plan, not a
session.

## 16. Determinism

Everything that enters state is an exact integer or F4's quantised arithmetic, or one of these `f64` paths, each under
§3's contract (`libm`, no FMA, a fixed order) and quantised once:

| Path | When | Quantised to |
|---|---|---|
| Pad basis → quaternion (F7-1) | once per pad, at session creation | F4's canonical quaternion |
| Ray casts (`contact::sweep`, `Shape::Ray`) | rest, gear contact | whole mm (F7-3) |
| Contact on the body | stage 5 | F4's rows, unchanged; a non-member environment's pairs through F7-9 and F7-10 |
| Spherical interpolation (F7-6) | corridor planning (not state) | s-units |
| The texel (F3) | corridor planning | a texel index |

**Witnesses** (`scripts/check_determinism.ps1`, both targets, a `uc-conformance` line each): pad quaternions for the
route's six pads and synthetic bases at Shepperd's branch boundaries; rest poses (the route's and synthetic: a ramp, a
steep deck, a step under one gear, a recess, a zero-travel spring, facing 1); `Gᵢ` on both windings and near grazing
incidence on a tilted basis; gear-contact counts and the seat at the band's and the allowance's edges and one mm
beyond; `E_carry`'s two parts and the static charges; the guards' tests at opposite admitted extremes; the far rule's selection on the exterior; the contact set and a
non-member environment's blocking normal; corridor waypoints and margins on a synthetic body (seam, poles refused, an
antipode refused);
the landing corpus; the route witness (`-LandingRoute`) and the clearance report (`-Clearance`) on the prepared records.

### 16.1 Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F7-1 | a pad's basis (ppm) → quaternion: `f64`, Shepperd's method, then F4 row 8 | once per pad | F4 row 8 | usable bases only (§3.2) |
| F7-2 | a point in s-units → mm for a ray's start; a ray's end `start − round(B · u ÷ 10⁶)` per component | stages 1, 6 | half away | only after the ray's `i128` s-unit box meets the environment's box (§6.2's early-out): then within ±(2²⁵ + 2²³) mm, inside `i32` |
| F7-3 | a ray's hit distance `round(t × |travel|)` | stages 1, 6 | `libm::round` (existing) | ≤ the ray's length |
| F7-4 | an up axis in ppm from a quaternion's matrix: `round(10⁶ × numerator ÷ q·q)` | stages 1, 6 | half away | ≤ 10⁶ |
| F7-5 | a point carried into a pad's or an environment's frame | stages 1, 6 | F4 row 9 | F3's link bounds |
| F7-6 | corridor directions and spherical interpolation in `f64`, scaled and rounded to s-units; a piece's latitude-extremum test (§11.1) | planning | half away | positions admitted |
| F7-7 | the landing section's lengths: `f32` → mm | writer | F2's rule (half away from the widened `f64`) | ≤ 2²⁰ mm |
| F7-8 | the rest position `O + rotate(M, (0, 0, z*))`, `z*` in µm (× 3,600 s-units) | stage 1 | F4 row 6 | admitted range |
| F7-9 | a ship's start pose and motion carried into a non-member environment of its contact set | stage 5 | F4 row 9 per static link (F5's per-link error) | the cluster's link bounds |
| F7-10 | a non-member environment's blocking response normal rotated back into the ship's frame | stage 5 | F4's rotation rounding to ppm | ≤ 10⁶ per component |
| F7-11 | the rest offset `Gᵢ = ⌈⌈√(25 · 10⁶ · 2⁶⁰ · (n′·n′))⌉ ÷ (n′·m₃)⌉` µm, `m₃` the third column of F4's integer matrix | stage 1 | up, once, exact in 256-bit integers (`⌈⌈x⌉ ÷ D⌉ = ⌈x ÷ D⌉`) | radicand < 2¹⁹²; `n′·m₃ ≤ 0` refused |
| F7-12 | the carry error `E_carry = Σ (3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1 + ⌈R_s ÷ 2²⁶⌉ + 1)` s-units over the rotated links (§3.3) | stage 5, admission (static charges) | up (a bound, not a value) | capped at 2²⁰ s-units for contact; static part ≤ 2¹⁹ |
| F7-13 | the guards' tests: per-axis gaps, then squares (§3.3) | stage 5 | exact | radii clamped below 2⁶³ s-units; sums < 3 · 2¹²⁶ |
| F7-14 | the brain's targets, errors and gains (§12.2), converted to body axes | the witness (not state) | `f64` under §3, F4's `rotate_t` | demand integers |

## 17. Tests and exit checks

### PR 1

- **`uc-pack`:** the `landing` codec round trip; golden bytes for §2's wire layout (a two-gear synthetic system with
  one springless gear, and the empty system; finding r3-12); refusals (non-finite bits, lengths out of order, a gear
  count beyond 32, trailing bytes); a pack without `landing` refused under the new requirement (`uc-rules`
  `tests/landing.rs`, `ucsim` `tests/pack.rs`).
- **Writer** (finding r3-12): a synthetic record with a reversed min and max, a target ≤ 0 and a target above the max:
  the support point and the landing entry both come from the one sanitised spring, the raw lengths kept; the support
  point equals an independent derivation from the sanitised target.
- **Archive test** (`scviewer-core/tests/landing_data.rs`, ignored, run at prep): the inventory agrees with the record
  schema both ways for the Golem, C2 and Gladius; every U leaf through F2's conversion after the client's sanitation,
  every C leaf bit for bit; each support point re-derived from the record's sanitised target equals the vehicle
  section's exactly, and the route ships' points are unchanged from before PR 1; no springless gear on the route; the
  spring axes' angles printed.
- **Content resources:** ids for the route bundle printed; zero and colliding ids refused (synthetic table); the pad
  table (Green Glade 4, Lorville 1, large hangar 1; usable; the gate pad's quaternion against an independent `f64`
  computation; an unusable scaled pad and a reflected one in a synthetic section); environment boxes (§1's values); the
  clusters (Lorville's hangar alone under Hurston; the exterior and the large hangar together); the guards (Hurston's
  `ρ_B` = 1,001,013 m, `σ_B` and both slacks printed) and their admission (a synthetic body whose inner slack, and one
  whose outer slack, falls one s-unit below §3.3's requirement, each refused, and each at the requirement admitted; a
  body with no environment below it gets an outer guard, finding r3-5); the static carry charges of every (frame,
  environment) pair of the route printed (§3.3's values; the largest 88,789 s-units) and a synthetic cluster whose
  intermediate placement frame's origin puts a charge one s-unit above 2¹⁹ refused (finding r3-9); the cluster
  coordinate bound (a synthetic box at 2⁶² mm + 1 refused).
- **Broad phase** (if F7 lands it): F8 §4.5's tests; every ray through it equals `contact::sweep`'s full scan on the
  route's environments.
- **Prep and verify:** every prepared scenario re-written; `scenario-verify` refuses a vehicle pack without `landing`,
  with two, or under another id; the digests recorded on both targets.
- **Compatibility** (review r1, finding 14; every change listed, review r3, finding 19): PR 1's behaviour changes are
  admission only, each classified and tested: (i) a ship pack without `landing` is refused at creation
  (`UC_INCOMPATIBLE`, a denied `Create` after); (ii) a ship whose landing data fail §2's admission (more than 32 gears,
  lengths out of order or beyond 2²⁰ mm after the sanitation, an incomplete join) is refused; (iii) a bundle with a
  zero or colliding content resource id is refused, and the route's and every built-in bundle's ids are distinct and
  non-zero (printed); (iv) a landing area naming an unusable pad refuses the bundle (§15); (v) an environment section
  beyond F8's ±2²⁵ mm extent is refused (if F7 lands the bound first); (vi) more than `PADS_MAX` pads or 2²⁰ frame
  apertures are refused; (vii) a body whose guards leave too little slack, (viii) a static carry charge above 2¹⁹
  s-units and (ix) an environment box beyond ±2⁶² mm in a frame of its cluster are refused (§3.3; none on the route).
  The vehicle sections' support points move to the sanitised target, a content change (`CHANGED_BY_F7_PR1`, none on
  the route). The corpus compared with the frozen witnesses: every case byte-equal, the changed content digests the
  only classified changes (`CHANGED_BY_F7_PR1`, content only); no receipt, event, encoding or `RULES_VERSION` changes.
  Minting and requested ids are untouched (PR 2).

### PR 2

- **Rest** (`uc-rules` `tests/rest.rs`): synthetic exact cases (a flat deck: the deciding gear `G_rest` above; a step
  under one gear: the highest requirement decides and the others hang; a recess of 50 mm under one gear within the
  band: all in contact; beyond the band: not in contact; no face under a gear: `UNSUPPORTED`; a near-vertical face hit
  first: `UNSUPPORTED`; facing 1; a rotated pad); **review r1's cases**: an uneven floor where every ray hits but only
  one gear is within its band (`TOO_FEW_IN_CONTACT`, the state unchanged; finding 3); a steep upward-facing deck
  (`Gᵢ = ⌈G_rest ÷ cos θ⌉`, check 5 passing, the pose restored equal) and a zero-travel spring (a 9 mm half-width,
  an 18 mm ray; finding 8); **review r3's cases**: a tilted pad whose basis makes `m₃` differ from the ppm `u`, with a
  deck near grazing incidence (`Gᵢ` against an independent 256-bit oracle using `m₃`, the true normal separation at
  least `G_rest − E_⊥`), the largest offset still inside the pad's volume accepted and the next refused
  `OUTSIDE_VOLUME` or `RANGE`, and a face with `n′ · m₃ ≤ 0` refused `UNSUPPORTED` (finding 11); a ship far from its
  frame's origin (beyond `i32` mm) whose rays miss the environment's box (no hit, no overflow) and a ray just inside
  the box's boundary that does hit (finding 6); **review r2's cases**: a pad with `d_z` below `z*` and a recess that puts the pivot below the plane, each
  `OUTSIDE_VOLUME` with the state unchanged, and the two passing boundaries (pivot exactly at `d_z`, exactly on the
  plane) spawned, checkpointed and restored equal (finding 2); `Gᵢ` for the plane `(1, 0, 1)` = 7,072 µm and for
  `(1000, 0, 1000)` and `(2³⁰, 0, 2³⁰)` the same, against an independent 256-bit oracle (finding 12); the same pad with
  a door snapshot that opens a hole under one gear and with the pack's initial snapshot (different results, each
  reproducible from the arguments), and `spawn_check` on it with and without another ship in the way and with the pad
  occupied (finding 11); each refusal with the state unchanged. **Real packs** (ignored, at prep): §4's table to the
  millimetre, the C2 on the gate pad `OBSTRUCTED`.
- **Support** (`tests/support.rs`; findings r1-4 and r2-13), every case cast downward along `−up` with both windings,
  each giving the same decision in the rest search, in gear contact and in the gate's rules side: a horizontal face
  (supported); faces inclined at 30°, 60° and 89° (supported); a vertical face, which a vertical ray cannot hit (no
  hit, not supported); a face within the ray's rounding of vertical whose facing normal falls on the far side of `up`
  (not supported); coincident faces of opposite windings at the same hit time, in both `(object, triangle)` orders (the
  same decision); two inclined faces meeting under the ray in both orders (the first decides, as declared). r2's
  "downward-facing face hit from above is not support" case is withdrawn: under the two-sided convention a downward ray
  orients every face it hits upward. The gate's rules side agrees with `contact::support` on every route rest query.
- **Contact on the gear** (`tests/contact_gear.rs`, extending F4 PR 2's): a descent onto the platform pad stops on the
  gear with the hull box clear; a maximum-speed descent does not tunnel a gear point; a gear point on a pad's edge; a
  tilted ship touching with one gear is blocked and not landed, and lands when levelled within the band; a yaw about the
  deck's normal proceeds on the ground and a pitch into it stops; F4's own cases unchanged with the gear stowed (a
  vehicle without gear).
- **The contact set** (`tests/contact_set.rs`; finding 6): a ship in a frame without an environment blocked by a
  reachable environment's geometry; two overlapping candidate environments, the ship touching the second's geometry
  while a member of the first, in both frame id orders (blocked either way); a refused entry (exhausted epoch, forced)
  with the ship still blocked by the environment it failed to enter; a ship in a nested hangar blocked by the parent
  exterior's geometry beside the door; a non-member environment behind a rotated static link (the response normal
  rotated back); with only the own environment, byte-equal to §5.1's procedure. **Review r2's cases**: a slide that
  leaves the start-to-end AABB still finds its triangles (the reach box, finding 7); `E_carry` against an independent
  per-link computation for rotated links at `‖d‖` of 1 km, 100 km and just below and above the 208 km cap (the last
  holding the ship), with the broad-phase query grown by it (finding 9); **the body guards** (finding 3): a synthetic
  body with an environment near its grid boundary, a ship outside the body's frame whose tick reaches it (held before
  F5's entry, never touching the geometry), the same with F5's entry refused (exhausted epoch: held every tick until it
  commits), a ship inside the body's frame reaching for an environment just outside (held by the outer guard), and the
  route's Hurston guard never triggering in ordinary flight; admission refusing `ρ_B` at or beyond the grid radius and
  `σ_B` inside it. **Review r3's cases**: a long body (a 2²⁸ mm reach) whose path's rotated links share their origins,
  `E_carry`'s attitude part against an independent computation of the tip's error (finding 9); a stationary ship near
  an environment behind an intermediate frame whose origin is 300 km away, refused at admission by the static bound,
  and the same at 50 km admitted with its charge equal to the independent value (finding 9); a body with no
  environment below it whose sibling station a ship in the body's frame reaches in one tick (held by the outer guard,
  never touching the station; finding 5); a ship outside a body's grid sphere held by the inner guard at high speed,
  then resuming from rest the next tick, entering the sphere and F5's frame (the hold safe, progress by the slack;
  finding 5); the guards' tests at opposite admitted extremes (a ship near +2⁸⁵ s-units against a body near −2⁸⁵, the
  per-axis early-out deciding without squaring) and just inside the radius (the squares deciding; finding 6); a carry
  refused by F4's range check leaving the environment out of the contact set (finding 6).
- **The far rule:** F4's and F5's corpus byte-equal; the exterior's selection against a full scan on random poses (the
  same outcome on every pose where no excluded triangle's computed separation is below `C + Q`, and the full scan's
  outcome otherwise reported).
- **Landed state** (`tests/landing_state.rs`, scripted motion by `UC_THRUST` so the cases are model-independent, and
  again under both flight models), one case per row of §6.3 (findings 2 and 9): T1 and T2's fields; T3 for `UC_THRUST`,
  `UC_REFRAME` and an Engage (`UC_LIFTED` after the command event, before `QT_DEPARTED`); T4 for an applied horizontal
  and a downward demand, a `UC_PILOT`, a `STALE` thrust, a `DENIED` reframe and an expired thrust on a landed ship (no
  landing change, no `UC_LIFTED`); T5 (destroy, then the vacate); T6 by a fresh upward demand; T7 bit-identical for
  36,000 ticks in Lorville's hangar (body-fixed, grid gravity) and on the gate pad (no gravity); T8 at speed, and a
  climbing ship within the band never landing; T9 a gear's support opened by a floor aperture while the other gears hold
  (the mask changes, no event); T10 when too few remain; **a held downward precision target through touchdown and
  for 600 ticks after**: one `UC_LANDED`, no `UC_LIFTED`; a held braking thrust latched before touchdown does not lift,
  a newer upward demand does; a weak upward demand (`UC_LIFTED` then `UC_LANDED` in one tick, then standing until a
  newer demand); swapped ids. **Review r3's cases**: a slow descent onto a level Golem deck whose three gears enter
  their bands 319 and 326 mm up (Flying, no `UC_LANDED`, still descending), landing only when a gear seats, the final
  pose and each gear's gap compared with `rest(…)` (the pivot within `S` of it along the up axis), checkpointed and
  restored inside the bands, at the seating tick and after it (finding 3); a hover held with every gear in its band
  and none seated staying Flying for 600 ticks; T10 by the loss of the only seated gear, then settling and landing again;
  a ship landed in Cooldown and parked through `cooldown_end` (exactly one `UC_QT_READY` at that tick, restore
  accepted after it), a spool advancing while parked, and a lift-off under Hurston's gravity whose first flying tick
  uses the stage-2 sample (equal to an independent stage-2 computation; finding 4). **After every transition**,
  checkpoint and restore restore-equal, the next tick equal.
- **The grant** (`tests/pad_grant.rs`, and `ucsim` through the C ABI with the test registrar): `UC_PAD_LEASE` applied, stale,
  unknown; a bound session refusing it from callers and submitting the registrar's transitions itself (claim, renewal
  with no transition, release, expiry); `Host::submit_pad` and `submit_pilot` deduplicating by `(kind, entity)`; spawn:
  every code 1–12 with the state unchanged, the tagged receipts recovered through a checkpoint; a requested id equal to
  a resource id `DENIED`, and the mint cursor skipping one (forced cursor); **the fence** (finding r3-2): a spawn
  queued under epoch 1 executing after the same actor released and re-acquired the pad at epoch 3 (`NOT_HELD`, state
  unchanged), and one with the current epoch applied; destroy, vacate and re-spawn under the original requested id
  (a tombstoned id re-created at generation + 1, as F1's create; the receipts and generations recovered through a
  checkpoint); cleared and uncleared touchdowns (holder the
  pilot, another actor, none); occupancy and every vacate cause (volume, frame, destroy, re-create); a second ship
  landing on an occupied pad and claiming it after the first leaves; **the departure boundaries of §7.4, each
  checkpointed and restored** (finding 1): landed occupant, lifted inside the volume, climbing inside it, support lost
  inside it, just vacated.
- **The event bound** (finding 5): (i) **bound, measured**: one tick with a full caller queue (Engages and thrusts on
  landed ships among them, each emitting its extras), registrar pilot transitions for many ships **and pad transitions
  for many pads**, stage-3q events, stage-3L lift-offs, touchdowns and vacates; the events counted by source (each
  `UC_PAD_LEASE` with its command event), each source within its row of §9's table and the total within 459,136, the
  watermark advancing by exactly that total; no checkpoint attempted (`UC_UNSUPPORTED`); (ii) **unbound, round trips**: a session restored with its
  watermark at exactly `u64::MAX − UC_EVENTS_PER_TICK_MAX` steps one tick, checkpoints and restores, and refuses its
  next step under the preflight; the validator refuses a watermark one above `tick × UC_EVENTS_PER_TICK_MAX`.
- **Doors:** `UC_ENV_DOOR` every code; the roof opened clears the column; a close onto a ship (in the frame, and in
  another frame of the cluster within the doorway query's reach) or a walker refused. **Review r3's cases** (finding
  16): the precedence (a close of an already closed door with a ship in the doorway `APPLIED`, no change; a no-op
  order to an unresolved or pad-carrying aperture refused with codes 2 and 3); two orders in one tick, the second's
  doorway query seeing the first's result, in both orders; a floor aperture opened under a parked ship (T9, then T10
  when too few remain), also with the ship's gravity walk `OutOfRange` (step 5 still runs), each followed by a
  checkpoint and restore.
- **ABI v3.5:** layouts in Rust and C; v3.4 callers get none of the arrays; mixed coverage `UC_INVALID`; guard bytes;
  the game builds and its corpus run equals `uc-bot`. **Names** (finding r3-1): through the one generated header, a
  registrar claim with kind `UC_PAD` (3) followed by the host's `UC_PAD_LEASE` applying. **Capabilities** (findings
  r2-1, r3-7): every `UC_CAP_*` merged at #105, F8's reserved 131,072 and 262,144 and `UC_CAP_LANDING` = 524,288
  pairwise disjoint (a compile-time assertion over the list), and `uc_get_api` advertising `UC_CAP_LANDING`; no
  per-session negotiation exists or is tested. **Events** (findings r2-4, r3-7): `UcEvent` v4's layout (72 bytes,
  `subject` at 64) in Rust and C; on one publication, a reader at `TIER_LANDING` (stride 72) and a reader one tier below
  with stride 64 and with stride 72, each with guard bytes after every record and array: the first receives 72-byte
  records with `subject`, the other two 64-byte records (`size` 64; the 72-byte stride's tail zero, the guard bytes
  untouched); a `TIER_LANDING` reader with `event_stride` 64 refused `UC_INVALID` with nothing copied, and with too
  small a capacity `UC_TOO_SMALL` with the header's counts before any stride is examined; the tier constant for both
  merge orders; one tick in which two pads are
  vacated by one ship (overlapping volumes), a third pad's ship lifts and lands again, and a fourth's loses support,
  each event's every field as §9's table states, through publication and through a replay of the log, equal.
- **Encoding 6 and restore:** golden bytes; restore-equal round trips at every boundary of every landing case; each
  clause of §9's invariants met with equality by a restored reachable state (its "Tightness" list); the malformed set
  (a landed ship with velocity, a wrong contact mask, a Landed ship with its gears in their bands but none seated, a
  Landed ship whose pad does not contain its pivot, a Landed ship
  whose pad has no occupant, an occupant outside the volume or in another frame, a Landed ship with a live upward latch,
  a sparse row equal to the initial one, a changed elevator aperture, v7 magic). An occupant that is Flying inside the
  volume **restores** (r1's validator refused it).
- **Corpus** (model-independent fixtures on a synthetic world with a station, a hangar and pads, `uc-pack` fixtures):
  `pad-grant`, `pad-spawn`, `touchdown`, `liftoff`, `env-door`, `support-lost`; flight-dependent `landing-flight` per
  model. `NEW_IN_F7` classified; `check_determinism.ps1` equal on both targets.
- **F8's tests switched** (§4) and re-run.
- **Cost** (§18).

### PR 3 (F0's exit check)

- **Membership** (`tests/membership.rs`): entry at the box plus `R` from above and from the side at several speeds,
  exactly at the threshold and one s-unit outside; never a contact missed (a maximum-speed descent into the hangar,
  the contact set holding it before membership does); exit beyond `R + h`; a ship created inside the reach; refusal
  paths (range, depth, exhausted epochs) committing nothing and leaving the environment in the contact set;
  overlapping candidates in both frame id orders, the box containing the pivot preferred (finding r1-6); **the support
  transfer** (finding r2-8): two overlapping sibling hangars with the pivot inside both boxes, the ship a member of
  either one and settling on the other's floor, in both frame id orders: transferred and touched down on the other's
  pad in the same tick; **review r3's case** (finding 10): the sibling rotated against the ship's frame by a general
  rotation, a foot exactly at a triangle edge and another at its band's last millimetre, the committed pose bit-equal
  to the tested candidate and step 5's mask equal to the transfer's; a ship straddling both floors staying Flying; the city-frame candidate; F5's crossings and F7's
  in one tick in §10.3's order; a Landed ship taking no membership step; **the route's crossing heights** of §10.2's
  table on the prepared packs (archive, at prep).
- **Corridor** (`tests/corridor.rs`): a synthetic body and map against an independent oracle (exact margins; the
  pieces' windows; chords' sag); the gate's two terms; `NOT_VTOL` with a ship that cannot hover; `POLE`, `ANTIPODAL`,
  `PAD_LEANS`, `MARGIN`, `GATE` (forced), `SAG` (forced), `COLUMN_BLOCKED`, `COLUMN_REST`; **review r1's cases** (findings 10 and 11): a low start
  (the start climb exempt, `S_req` meeting `M_req`, the start margin reported, and a terrain maximum under the next
  waypoint still tested), a terrain maximum under an arc direction that only a longer chord count at the cruise radius
  would have sampled (the count is altitude-independent, so it is found), the plan identical when `h_c` changes; a
  column with an obstacle inside `d_c` of the tube (blocked) and just outside it (clear), parent-environment geometry
  beside the column (checked), terrain beside the column (reported in `column_unverified_by_map`); **review r3's
  cases**: a start straight above the pad (`ω = 0`, no arc; finding 14); a short diagonal piece crossing a row and a
  column boundary at different points next to a high corner texel in neither end's 3 × 3 block (found by the piece's
  window; finding 14); a connector whose mid-point dips below its ends (charged `s_chord`); the unverified interval at
  a gate decided by `H_box` and by `H_map` (finding 14); the aperture search from an explicit initial snapshot (one
  door, two doors in order, an already open door still blocking refused for no progress, the rest pose recomputed
  under the accepted snapshot when a door changes the floor; finding 13); a lip 10 mm high beside a gear's footprint
  inside the touchdown window (blocked) and an obstacle within `d_c` above the gate (blocked; finding 15); `NOT_VTOL`
  from the planned-pose capability query with a synthetic model that cannot hover (finding 8); the route's corridor
  (archive, at prep): `M_req`, `H`, `h₀`, `s_chord`, `h_c`, its margin, the column's unverified length, and the
  **unit check** (finding 16): the Lorville pad's distance from Hurston's centre equals the reference radius plus its
  altitude, 1,000,886.575 m = 1,000,000 m + 886.575 m, to the micrometre of the pack's values.
- **Brain** (`uc_conformance::approach` tests; finding 12): a synthetic corridor of several arc chords and radials flown
  under the reference model; the segment index advancing exactly at each end plane (never on the first tick of a
  segment); maximum mode on the arc and precision elsewhere, the switch at the braking condition; a checkpoint and
  restore mid-approach (on the arc, after the switch, in the column) giving the same command stream as the
  uninterrupted run; a forced deviation beyond `d_c` in the column failing the witness's tracking assertion. **Review
  r2's cases**: a long cruise at `v_max` braking from that speed to a stop at `A′` and through the gate within `d_t`
  under the reference model at the default `a_b`, checkpointed and restored just before and just after the switch
  (finding 10; the r3 claim of a continuous demand is withdrawn, §12.2); a ship tracked within `d_c` but tilted to just inside `α_c` beside an obstacle that a level ship clears and
  `column_check` (grown by `⌈r_b α_c⌉`) reports blocked, and a tilt beyond `α_c` failing the witness's orientation
  assertion (finding 5). **Review r3's cases**: a stationary Engage (`v₀` = 0) and a moving one (`v₀` = 1,500 m/s) as
  the start, a first chord transverse to the ship's +X (Level turns it before the arc), a ship in the city frame and
  in the hangar frame (the frame conversion against an independent one), restore on both sides of the switch (the
  command stream equal; finding 18); a model that barely hovers (upward acceleration 0.05 m/s² above gravity) on a
  descent, failing the witness's braking measurement with `a_b` named, run for the reference and the substitute models
  through the same consumer (finding 8); the unbound replay of a bound run's log restored mid-approach with every
  tick's hash equal (finding 13).
- **Route witness** (§12.5) for the owner's option, on both targets, equal; each step asserted. **F0's items:**
  - *Pad grant:* `k_g < k_s`, `k_l < k_t`, the two releases applied after (`UC_PAD_LEASE` holder 0), no expiry;
  - *corridor margin:* the designed margin ≥ `M_req` and the flown minimum margin recorded;
  - *gear-support decision:* `UC_LANDED` on Lorville's pad with all three gears in contact, one seated and every hit
    upward, the flown pose and per-gear gaps beside the rest pose's (§12.5), every non-support obstacle clear at the
    flown pose, and the gate's `e/rest/…/all_gear_supported` agreeing with Unreal (below).
- **Clearance** (§13): the reports for the C2 in both hangars on both targets, equal; every phase present with every
  obstacle reported per environment (the large hangar's with Green Glade's exterior); the expected clear paths, each
  obstacle on them `clear` with its swept margin, and no `inconclusive` on an expected clear path; contacts only
  `support` in the touchdown phase; the gear geometry boxes swept on every path; each phase's summary and the report's
  digest recorded in `WP-F7.md`. **Unit cases** (`clearance` tests; finding 7): a thin obstacle between two samples
  100 mm apart, both sampled margins positive, reported by its swept lower bound and refined to its true outcome; an
  obstacle proved in contact; one left inconclusive at 1 mm spacing (forced); a gear-geometry box hitting an obstacle the
  hull box clears; **a nearly parallel separating axis** (finding r2-6): a box and a triangle truly separated only
  along an edge cross that F4 skips, every computed separation of the other axes below `−Q`, reported inconclusive, not
  contact; **an elevator with a stationary sill** under one gear (finding r3-17): the sill reported `support_fixed` at
  the start and as an obstruction where the descending ship's gear geometry meets it, never excluded.
- **Contact gate** (§14): the four runs with zero disagreements; route coverage named for `46d590e9` and `49ea16e7`
  (every route-coverage query compared, none uncovered), the elevator listed only under the rules-only reports with its
  count and reason (finding 13); the attached-pad witness passing for both hangar pads at both endpoints, the trace
  distance compared with `1 m − h₀` (finding r3-17).
- **Seam:** the landing corpus and the route's approach-and-touchdown segment (from Hurston's frame) with the substitute
  model, through the same consumers.

## 18. Cost

µs per entity-tick on Windows and Arch, against §2.4's 3 µs at p99, beside F4's and F5's figures: 1,000 ships landed on
synthetic pads (stage 6's rays only); 1,000 ships hovering 10 m above Green Glade's exterior deck (the broad phase and
the body's contact); 1,000 ships hovering in the large hangar's doorway (a contact set of two environments, one through
the interior's world link); 1,000 ships flying a corridor in Hurston's frame (membership, contact-set and guard tests
only).
The broad phase's build
time and memory for `phase1_route` (F8's bound). The corridor's planning time for options (a) and (b). A miss is reported
and investigated before PR 3 (as F4 did).

## 19. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| `landing` section | kind 9 (by the first-merge rule) schema 1, §2's wire layout: `VehicleLandingGearSystem` in full, U = the three spring lengths (mm, after the client's sanitation), C = the rest as raw bits, springless gears carried by name; joined one-to-one to the support points, both derived from one sanitised spring (the vehicle section's points move to the sanitised target); required of every ship `(landing, 1)` | layout and sanitation **Sourced** (`sub_14560ee00`, `sub_145667ff0`); the section **Declared** (amends WP-F0, WP-F2, WP-F10) |
| Landed rule | the ship **stands**: at least `min(n, 3)` gears in contact, and at least one seated | the count **Sourced** (`sub_142bd6b30`, `sub_14568a620`, `sub_142bc59b0`; 3 a client constant); the seated gear **Declared** (no force law; review r3, finding 3) |
| Gear contact band | `Bᵢ = (maxᵢ − targetᵢ) + G_rest + E_ray`, `E_ray` = 4 mm, along the body's −Z; seated within `S = G_rest + E_ray` = 9 mm; a supporting face by `contact::support`; a ray cast only when its box meets the environment's | lengths **Sourced**; the allowance, its derivation (§6.2), the seat and the axis **Declared** |
| Support convention | two-sided faces: the hit triangle's exact normal oriented against the ray's travel (`n′`), supported when `n′ · up > 0`; ties to the first hit in `(object, triangle)` order; one function for the rest search, gear contact and the gate's rules side | **Declared** (the gate's and Unreal's existing flip, made exact; review r1, finding 4) |
| Rest pose | `rest(content, vehicle, pad, facing, apertures)`, pure under an explicit aperture snapshot; the pad's orientation (facing 0/1), the pivot over the pad origin; search half-width `Wᵢ = (max − min) + Bᵢ`; each supported gear `Gᵢ = ⌈⌈√(25·10⁶·2⁶⁰ n′·n′)⌉ ÷ (n′·m₃)⌉` µm (`G_rest ÷ cos θ` against the lattice axis `m₃` the pose moves along, exact; `n′·m₃ ≤ 0` unsupported) above its surface's plane, `G_rest = ⌈Q + E_F4 + E_⊥⌉` = 5 mm, `z*` in µm; checks 1–5 (`UNSUPPORTED`, `RANGE`, `OUTSIDE_VOLUME`, `TOO_FEW_IN_CONTACT`, `OBSTRUCTED`); `spawn_check` against the live state (check 6, `SHIP_IN_WAY`) | **Declared** (replaces WP-F8's stand-in; review r2, findings 2, 11, 12; review r3, finding 11) |
| Contact body | the hull box plus a zero-extent box per support while the gear is deployed; F4's procedure over every pair | **Declared** (amends WP-F4 §6) |
| Contact set | every environment of the ship's cluster (below its nearest body or the root, no other body between) whose box meets the tick's reach box; pairs evaluated in each environment's coordinates, the response normal rotated back; gear rays and pads only in the ship's own frame | **Declared** (amends WP-F4 §6; review r1, finding 6; r2, finding 7) |
| Carry error | at the body's points: `E_carry = Σ (3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1 + ⌈R_s ÷ 2²⁶⌉ + 1)` s-units per tick over a path's rotated links (position and attitude; only the identity and coordinate-axis half turns exact); added to the broad-phase growth; capped at 2²⁰ s-units (0.291 mm), the ship holding when an environment in its contact set exceeds it; the static charge `S(F, E′)` ≤ 2¹⁹ s-units at admission | **Declared** (F5's per-link bound, F4's quaternion and matrix rounding; review r2, finding 9; review r3, finding 9) |
| Cluster coordinates | every environment box within ±2⁶² mm in every frame of its cluster; a refused carry leaves the environment out of the contact set | **Declared** (review r3, finding 6) |
| Body guards | every body: inner `ρ_B` (the farthest environment corner below it + 1 m; a ship outside its frame holds when its reach box comes within `ρ_B + E_B`) and outer `σ_B` (the nearest environment not below it − 1 m; a ship in its frame or below holds when its reach box goes beyond `σ_B − E_B`); per-axis then squared tests, radii clamped below 2⁶³ s-units; both slacks at least `2 (2⁴³ s-units + R_max + C + Q + 1 mm + ⌈E_B⌉)`, so a held ship always resumes from rest | **Declared** (review r2, finding 3; review r3, findings 5, 6) |
| Per-triangle far rule | a triangle is not evaluated in a tick when its AABB misses the reach box: the pivot's start in the environment's coordinates, in mm rounded outward, grown by `⌈‖Δ‖₁⌉ + R + C + Q + 1 + ⌈E_carry⌉` mm (`Δ` the proposed displacement; slides never lengthen it) | **Declared** (amends WP-F4 §6) |
| Gear deployed | the pack's presented state (the landing-gear aperture initially open); no retract, no gear drag | **Declared** |
| Landed transitions | §6.3's T1–T10: touchdown only with `v · body Z ≤ 0` when the ship stands, velocity and rate zeroed, the latch consumed; lift-off only on a live upward demand (positive body-Z linear component) applied after the touchdown, or by an applied thrust, reframe or Engage (`UC_LIFTED` either way); while landed, stages 2 and 3q run, motion (stages 3–5) and membership are skipped; contacts recomputed every tick whatever the gravity walk (T9), support lost when it no longer stands (T10) | **Declared** (review r3, findings 3, 4, 16) |
| Content resources | pads and frame apertures with BLAKE3-derived `u64` ids (zero and collisions refused, PR 1); lanes disjoint from entities and the mint cursor skipping them (PR 2) | **Declared** (amends WP-F1) |
| Pad usability and volume | dimensions present, basis a rotation within `2 × 10⁶` ppm² on every entry of its Gram matrix (against `10¹²` on the diagonal, 0 off it) and `det > 0`; volume `|x| ≤ dₓ/2`, `|y| ≤ d_y/2`, `0 ≤ z ≤ d_z`, the pivot tested | shape **Sourced** (`sub_145ed7870`); the tolerance, the pivot and the omitted 0.01 m **Declared** |
| Pad grant | `UC_PAD_LEASE` trusted transitions (as `UC_PILOT`, a system command with one command event; the registrar's resource kind `UC_PAD` = 3 unchanged); spawn only by the holder under its current epoch (`pad_epoch` in the payload, a fenced use); a tombstoned requested id re-created as F1's create does; a touchdown cleared when the holder is the pilot, never refused | **Declared** (provisional on owner question 3; review r3, findings 1, 2) |
| Pad occupancy | the pad's state, independent of Landed: set by a spawn or claimed by a Landed ship whose pad is free (after vacating, in ship id order); ends when the occupant's incarnation is gone, leaves the frame or the volume; invariants O1, O2 | **Declared** (review r1, finding 1) |
| Pad fit by geometry | the rest checks decide; docking classes recorded, not used | **Declared** (the client compares classes, `class_148ba50e0__vf246`) |
| No ship-against-ship contact | spawn checks boxes and occupancy only | **Declared** (D22) |
| Content-frame doors | `UC_ENV_DOOR`, instant, no grant; codes 1–3, then a no-op `APPLIED`, then code 4; no close onto a body found by the stage-local doorway query (zero displacement, current pose, in command order) | **Declared** (amends WP-F8 §6.2; provisional on owner question 4; review r3, finding 16) |
| Environment membership | approach parent; entry when the pivot is within `R` of the box; several candidates: the one whose box holds the pivot, then the lowest frame id; exit beyond `R + 1 m`; the support transfer to a non-member environment where the exact candidate reframe stands, that pose committed unchanged; a refused crossing retried next tick; landed ships take no step | **Declared** (r2's `L = R + V + 2⁴²` withdrawn: 2⁴² s-units is 1,221.7 m, not 1.22 m; review r2, findings 7 and 8) |
| Corridor | body-fixed; explicit inputs (`α_c`, `apertures₀`); tube `ρ = R + d_t`; the arc's chord count `⌈ω R_body ÷ Δ⌉` from directions alone (`ω = 0`: no arc); waypoints at most Δ (half the smallest texel dimension) apart on the ground; terrain per piece = the maximum over its window (the endpoints' rows and columns ± 1, a row more at a latitude extremum); `h₀`, then the sag bound `⌈(R_body + h₀ + Δ) Δ² ÷ (8 R_body²)⌉` charged on every non-radial piece, then `h_c`, once; the start climb exempt with its minimum reported; the column tube (radius `R + d_c`) exempt from the map, swept from `T + d_c` to the rest pose less its `Gᵢ` against the cluster's environments with every box grown by `⌈r_b α_c⌉` and by `d_c` horizontally, gear boxes on upward faces in the touchdown window `support`, anything else clear; the finite aperture search with its no-progress refusal and the rest pose under the accepted snapshot; the map-unverified interval computed; gate `H = max(H_box, H_map)`; VTOL asked of the model for the planned pose; the plan's digest | **Declared** (review r1, findings 10 and 11; r2, finding 5; r3, findings 8, 13, 14, 15) |
| Required margin | `M_req` = the largest residual over N7's control sets (terrain schema 2) | value **data-derived**; the rule **Declared** |
| Clearance semantics | per obstacle, per phase, per environment and per clearance-body box (gear geometry included): `clear` when every interval's swept lower bound `⌊(mⱼ + mⱼ₊₁ − sⱼ) ÷ 2⌋` is positive; `contact` only in F4's confirmed class (side certain, no axis skipped, every separation below `−Q`) on a box with extents; bisection to 1 mm, else `inconclusive`; every obstacle reported; the elevator sweep excluding only the elevator aperture's objects, a stationary support `support_fixed` | **Declared** (verification; review r1, finding 7; r2, finding 6; r3, finding 17) |
| Approach brain and clearance-run parameters | tracking bounds `d_t` (default `R`) and `d_c` (default 1 m, asserted to touchdown), the orientation envelope `α_c` (default 1°), the braking curve's `a_b` (default 2 m/s²; its feasibility measured, not predicted), the attitude gain and clamp, the heading rule, the cross-track gain and cap, stops at turns above `2Δ ÷ R_body`, creep speed `c`, maximum mode at full forward on the arc until the curve is reached, precision mode after, end-plane advancement, frame conversion through the published links, hover height `d_z ÷ 2`, five candidate paths, straight elevator path, 25 m pieces at 100 mm | **comparison inputs** (verification only; review r3, findings 8, 18) |
| Contact gate tolerances | unchanged; route-coverage queries and rules-only reports listed apart | adopted (N6b); the split **Declared** |
| ABI, encoding, checkpoint, events 72–75 | §9; numbers by the first-merge rule (Deliverables); `UcEvent` v4 (72 bytes, `subject`) written at and above `TIER_LANDING`, the read tier F7's PR 2 adds, v3 (64 bytes) below it, `event_stride ≥ 72` required at that tier | **Declared** (review r2, finding 4; review r3, finding 7) |
| `UC_CAP_LANDING` | 524,288, fixed in every merge order (65,536 merged as `UC_CAP_FP_MODE`; 131,072 and 262,144 reserved by WP-F8); a library capability advertised by `uc_get_api`, no per-session negotiation | **Declared** (coordinator's decision on review r2, finding 1; review r3, finding 7) |
| `UC_EVENTS_PER_TICK_MAX` | 459,136 = 3 × `UC_QUEUE_CAPACITY` + 5 × `limits::LIVE` + 2 × `PADS_MAX` | **Declared** (derived, §9; amends WP-F6 §8.1) |
| Rounding | rows F7-1 to F7-14 | **Declared** |

## 20. What stays Declared

| Item | § | Trigger | Consequence |
|---|---|---|---|
| Gear always deployed; no gear drag | 5.1 | a ship flown with its gear up, or gear drag | the gear points always contact; the reference model flies without the gear's drag (the Golem's 300 × q × 5 would dominate) |
| Band along the body's −Z | 6.2 | spring axes leaning from −Z | a leaning gear's reach is measured along the wrong axis by the cosine |
| Rigid rest, no spring force law | 4, 6 | uneven floors within the band | the ship rests on its highest-requirement gear; the others hang (in contact by the band); no compression or tilt |
| Pivot over the pad origin | 4 | a ship whose landing helper is off its pivot | its placement differs from the client's by that offset |
| `G_rest` 5 mm along the surface normal | 4 | any rest; a sloped deck | 4 mm higher than F8's stand-in on a level deck (inside the gate's 2 cm), `5 ÷ cos θ` mm on a slope |
| Contact allowance `G_rest + E_ray` = 9 mm | 6.2 | a gear whose band is shorter than its rest height on a slope (short travel, steep deck) | that gear is not in contact; a spawn may be refused `TOO_FEW_IN_CONTACT`, a touchdown may not happen |
| Settling by flight: a seated gear required | 6.2, 6.3 | a ship whose gears are within their bands above the deck (a slow descent, a hover over the pad) | it stays Flying, under its model, gravity and contact, until a gear seats within 9 mm of its surface; the client's springs would carry it down and count it landed earlier; a ship hovering on its extended gear is not landed |
| Springless gears are not gears | 2 | a landing system with a gear without a spring | carried by name; no support, not counted in `n` (the client's `min(gear count, 3)` may count it) |
| Every gear supported at rest | 4 | a ship with more than three gears, one over a hole | refused `UNSUPPORTED` although `min(n, 3)` gears would land it |
| Support ties to the first hit | 4 | two faces of different inclination at the same hit time under a ray | the first in `(object, triangle)` order decides support; the gate uses the same function, so they agree |
| Pad basis tolerance `2 × 10⁶` ppm² | 3.2 | an authored pad basis further from a rotation (a scaled or sheared pad) | the pad is unusable: it keeps its identity and grant but takes no spawn or touchdown; a landing area naming it refuses the bundle (§15) |
| Pad fit by geometry, not the client's class check | 4, 19 | a ship that fits geometrically on a pad whose docking class is smaller than its size, or the reverse | F7 spawns or lands it where the client's ATC would refuse it (or refuses on geometry where the client would allow); the classes are recorded for comparison |
| No speed or time on touchdown; motion zeroed | 6.3 | a fast or sliding touchdown | the ship stops dead on contact; the touchdown speed is reported |
| Climbing ships never land | 6.3 | a ship rising within its band | it does not land until it descends |
| Only an upward demand lifts; no sliding or turning while landed | 6.3 | a pilot strafing or yawing on the ground | nothing moves until the pilot lifts (positive body-Z demand) |
| Touchdown consumes the latch | 6.3 | a demand held across a touchdown | it never lifts the ship; a newer demand is needed |
| Lift and land in one tick | 6.3 | an upward demand too weak against gravity; a scripted thrust that does not raise the ship | `UC_LIFTED` then `UC_LANDED` in that tick (counted in §9's bound); then standing until a newer demand |
| Landed ships skip motion and membership (not sampling or 3q) | 6.3, 10.3 | a model with ground state; a landed ship inside another environment's entry reach | its model state does not evolve while landed (its quantum drive's cooldown, spool and calibration do); its frame changes only after it lifts |
| Touchdown never refused | 7.2 | landing without the grant | recorded uncleared; no enforcement (owner question 3; PR 2 provisional, §22) |
| Occupancy claimed in ship id order | 7.4 | two ships Landed on one pad | the first to take it stays the occupant; when it leaves, the lowest-id Landed ship on the pad claims it at the same tick |
| No ship-against-ship contact | 7.4 | ships meeting | they pass through each other (spawn checks only) |
| Doors instant, no grant, ordered | 8 | a body in a door's sweep; contention | no travel time; Phase 2 adds a grant; the route orders the roof open (owner question 4; PR 2 provisional, §22) |
| Elevators fixed | 3.2, 8 | a ship stored by its elevator | pads stay at their initial endpoint; the elevator is measured (§13), not run |
| Contact set bounded by the cluster, with body guards | 3.3, 5.3 | a ship outside a body's frame whose tick reaches within `ρ_B` of its centre, or one in it (or below) whose tick reaches beyond `σ_B`, for every body, one without environments included (a reach of about 999 km at Hurston; or an F5 crossing refused tick after tick) | the ship holds (pose unchanged, velocity and rate zero) for that tick and resumes from rest, which the admitted slack keeps clear of the guard; it never touches another cluster's geometry; repeated holds only while an F5 crossing is refused |
| Guard slack (Phase 1 admission) | 3.3, 15 | an environment within about 5 km plus twice the largest reach of a body's grid sphere or of F5's exit threshold (Hurston: 999 km of slack) | the bundle is refused |
| Carry error at the body's points, capped | 3.3 | a ship moving more than about 104 km ÷ `L` in one tick near an environment behind `L` rotated links | `E_carry` exceeds 0.291 mm and the ship holds for the tick |
| Static carry charge ≤ 2¹⁹ s-units (Phase 1 admission) | 3.3, 15 | an environment whose path from some frame of its cluster passes a rotated link whose child origin lies about 100 km or more from it (`‖d‖₁`, its box grown by `R_max`; route: at most 15.8 km, 17 % of the bound) | the bundle is refused; lifting it needs per-pair floors in F4's procedure instead of the one `Q` |
| Cluster coordinates within ±2⁶² mm (Phase 1 admission) | 3.3, 5.3 | an environment more than 4.6 × 10⁹ km from the origin of a frame of its cluster (route: at most 1.2 × 10¹³ mm) | the bundle is refused |
| Membership by position within `R` | 10.2 | violent acceleration at the threshold; a ship placed inside the reach | possible consecutive crossings; a ship may start inside geometry (F4's start classes); contact is unaffected (§5.3); coordinates and gravity switch within `R` of the box, not a kilometre out |
| Support transfer per environment | 10.2 | a ship whose gear stands on two environments' floors at once | neither environment's landed rule holds; the ship rests on its gear, Flying, until it moves |
| Orientation envelope `α_c` in the column | 11.3, 12.2 | a ship tilting more than `α_c` in the column, down to touchdown | `column_check` was proved for that envelope only; the witness fails |
| Touchdown window: gear boxes on upward faces are `support` | 11.3 | a gear coming down on an upward face that is not the pad's deck (a fixture's top) within the last `⌈R α_c⌉ + Gᵢ` | classified support, not an obstruction; the gear lands there, and the flown pose's gear phase reports which face |
| Braking curve, feasibility measured | 12.2 | a model that cannot decelerate at `a_b` along the path (a barely hovering ship descending, a model whose limits change with mode) | the ship overshoots its stop or leaves its tracking bound; the witness fails and names `a_b`; nothing predicts it |
| VTOL asked for the planned pose with the model's initial state | 11.3 | a model whose hover capability depends on its state | the plan's `NOT_VTOL` answer may differ from the live ship's |
| Candidate order: the box holding the pivot, then frame id | 10.2 | two candidate environments within reach at once | the ship's coordinates, gravity and landing frame are the chosen one's; both are felt; it can land only on the chosen one's pads until it moves |
| A refused crossing is retried | 10.2–10.3 | an exhausted epoch, a link or rate refusal at a boundary | the ship keeps its old frame's coordinates and gravity and cannot land on the new frame's pads; it feels both environments meanwhile |
| Corridor rules | 11 | a corridor near the poles, or across the antipode; a sag bound beyond Δ | refused (`POLE`, `ANTIPODAL`, `SAG`); a texel smaller than the tube is not covered |
| The start climb exempt | 11.3 | a start below `T(S) + ρ + M_req` | the vertical climb to `S_req` is not held to `M_req`; its minimum (the start margin) is reported, not gated |
| The column tube exempt from the map | 11.3 | always at Lorville | inside radius `R + d_c` of the column the map is not used; only the cluster's authored geometry is checked, and the map-unverified part is reported; geometry outside environment sections (Lorville's city) is not checked |
| Tracking bounds `d_t`, `d_c` | 11.1, 12.2 | a brain or pilot that deviates more | clearance was proved for those bounds only; the witness fails on a breach |
| `M_req` from N7's controls | 11.1 | controls that miss the map's worst error | the margin is as good as the controls |
| The per-triangle far rule | 5.2 | a loose lower bound on a never-close triangle | F7 does not stop where F4's full scan could have |
| Clearance outcomes | 13 | an obstacle whose bound stays non-positive at 1 mm spacing without a proved contact; a gear point near a face | reported `inconclusive`, never as clear or contact; an expected clear path with one fails PR 3 |
| Straight elevator path | 13 | an elevator that moves sideways | the measured shaft margins are for a straight ride |
| Spawn inside the pad's volume only | 4, 7.3 | a shallow pad or a deep recess | refused `OUTSIDE_VOLUME`; the ship can still land there by flying (then `pad` is 0 when its pivot lies outside every volume) |
| Events carry `subject` only at `TIER_LANDING` | 9 | a reader whose prefixes select a lower tier | it receives F7's events as 64-byte v3 records without the pad, whatever its stride; the `UcPad` baseline still shows occupancy |

## 21. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `docs/pu/simulation-pack.md` | kind 9 `landing` (its number by the first-merge rule), its wire layout, writer and requirement; "Contact sources": support points from the sanitised spring |
| 1 | `WP-F3-world-pack.md` (admission) | content resource ids (zero and collisions refused); environment clusters; each body's guard radii, `ρ_B` below and `σ_B` beyond its grid radius |
| 1 | `WP-F0-phase1-plan.md` "Flight-model seam" → "Required sections" | a ship requires `(landing, 1)` beside `(quantum, 1)` (not the F0 F7 row, which F8's branch amends) |
| 1 | `WP-F2-flight-data.md` §1 (kinds) | the vehicle pack's sections |
| 1 | `WP-F10-scenario.md` §4 and `scenario_verify.rs` | a vehicle pack holds exactly `vehicle`, `flight`, `quantum`, `landing` (and F8's `interior`) |
| 1 | `docs/04-persistent-universe.md` §4 | PR 1's rows |
| 2 | `WP-F4-flight-rules.md` §6 | the contact body (gear boxes), the contact set over the cluster's reachable environments with the per-tick carry error, the body guards' holds, the per-triangle far rule on the reach box and the broad phase, the known limitations revisited |
| 2 | `WP-F1-entity-registry.md` (commands, lanes, minting, receipts, events) | commands 26–28 (or 22–24, first-merge rule); content resource lanes; the mint cursor skips resource ids; tagged receipts 27 (codes 1–12) and 28 accepted by the checkpoint validator; `UC_PAD_LEASE` a system command like `UC_PILOT` (the registrar's `UC_PAD` = 3 unchanged); `UC_PAD_SPAWN` uses `Create`'s requested-id path (tombstoned ids re-created) with the content-resource exclusion; `UcEvent` v4 (`subject`), its extent selected by the read tier |
| 2 | `ucsim/src/records.rs` capability list, `lib.rs` `uc_read` | `UC_CAP_LANDING` = 524,288 beside #105's mask and WP-F8's reserved bits, advertised by `uc_get_api`; `TIER_LANDING` and the event extent capped by the tier |
| 2 | `WP-F6-quantum-leg.md` §7.1, §7.3, §8.1 | an applied Engage lifts a landed ship first (`UC_LIFTED` before `QT_DEPARTED`); a Landed ship is sampled and takes stage 3q (motion skipped); `UC_EVENTS_PER_TICK_MAX` 459,136, its source table, the watermark bound and the preflight |
| 2 | `WP-N6` / `uc_conformance::gate` | the rules side's support decision through `contact::support` (exact, two-sided) |
| 2 | `WP-F5-gravity-atmosphere.md` §5.3 item 4, §3.1 | gear drag stays omitted with the gear always deployed for contact; landed ships take no gravity |
| 2 | `WP-F8-capsule-motor.md` §6.2, §8 | content-frame apertures take `UC_ENV_DOOR` (its close checks every ship whose contact set holds the environment); `placement::resting` replaced by `landing::rest` (on whichever branch lands second) |
| 2 | `WP-N5-fenced-grants.md` key table (a requirement on F9) | the game's pad key is F7's resource id; F9 places pad placements with `UC_PAD_SPAWN` under the grant, a fenced use carrying the lease epoch |
| 2 | `docs/04-persistent-universe.md` §3, §4 | ABI v3.5, encoding 6, checkpoint v8 (or v3.4, 5, v7, first-merge rule), `UcEvent` v4; PR 2's rows |
| 3 | `WP-F3-world-pack.md` §3 | terrain schema 2 (`control_residual_max`, `control_count`) |
| 3 | `WP-F5-gravity-atmosphere.md` §2.5 | stage 6's order with F7's environment crossings, vacating and landing (§10.3) |
| 3 | `WP-F10-scenario.md` §5, `scripts/contact_gate.ps1`, `scripts/check_determinism.ps1` | `-Pad`, route coverage, F7's groups, the attached-pad witness; `-LandingRoute`, `-Clearance`; `phase1_clearance` if F8 has not split |
| 3 | `WP-F0-phase1-plan.md` row F7 exit wording, through the owner's answer | names the route witness and the clearance runs (coordinated with F8's amendment of the same row) |
| 3 | `docs/04-persistent-universe.md` §4 | PR 3's rows |

## 22. Owner questions

1. **How the trip reaches Lorville** (WP-F6 §16, pending). F7 is designed for both: §12.3 and §12.4 state exactly what
   each adds and removes. F6 recommends (a), the client's own path; with it F7's corridor is about 20 km long. (b)
   exercises the corridor over 620–2,600 km of the map, with a phase choice and a long atmospheric descent, and its
   witness runs minutes to hours of simulated time. PR 1, PR 2 and every part of PR 3 except the route witness's middle
   proceed either way.
2. **The pinned gateways and the declared identity join** (WP-F3 §4: Lorville `-000` of three XL top gateways, Green
   Glade `_005` of six). F7's acceptance depends on them: the Lorville pad's position in Hurston's frame (the corridor,
   the gate, 886.6 m up) and the large hangar against the station's exterior (the contact set through the interior's
   world link, §5.3, and §13's obstacles). *Recommendation:* confirm both as pinned, with the identity join, before PR 3's
   acceptance.
3. **A touchdown without the grant.** *Recommendation:* record it as uncleared (§7.2) in Phase 1; Phase 2's ATC decides
   enforcement. The alternative, refusing the landed state, would leave an uncleared ship hovering on its gear.
4. **Hangar doors.** *Recommendation:* opened by explicit order (§8), the route ordering the roof open after its pad
   grant. The alternative, doors opened automatically while a pad is granted (closer to the client's ATC), needs a
   declared rule for which apertures belong to a pad; the data names none.

All four stay open. **PR 2 is provisional on questions 3 and 4** (reviews r1 and r2): it is not independent of them, since it
implements the recommendations. It may merge on the owner's answer, or on the owner's explicit acceptance of the
recommendations as provisional; another answer changes these, and nothing else:
- **Question 3, if a touchdown without the grant is refused:** §6.3 T8 (a new precondition: the pad's holder is the
  pilot, else no touchdown and the ship stays Flying on its gear), `cleared` (always 1 on a Landed ship with a pad, so
  `UcLanding.cleared` and the encoding's field become redundant and are kept, fixed at 1), `UC_LANDED.actor`, §7.2, §9's
  restore clause for `cleared`, the register row "Pad grant"; tests: `tests/pad_grant.rs`'s uncleared touchdowns (become
  "no touchdown" cases), `tests/landing_state.rs` T8, the `touchdown` corpus case and its golden bytes.
- **Question 4, if doors open automatically under a pad grant:** `UC_ENV_DOOR` (command 28, its refusal tag and codes)
  is withdrawn before it is numbered (or kept for tests only) and replaced by a declared pad-to-aperture rule
  (`column_apertures` at grant time is the natural candidate) applied when a `UC_PAD_LEASE` transition applies; §8,
  `UcFrameAperture` (unchanged layout), the encoding's frame-aperture part (unchanged), the register row
  "Content-frame doors", §21's WP-F8 §6.2 amendment; tests: the "Doors" set, the `env-door` corpus case, the route
  witness's step 8, the door clauses of §17 PR 2. The event bound is unchanged (a door change emits no event).
PR 1 and PR 3's rules are independent of both answers; PR 3's route witness follows them.

## 23. Out of scope

- Gear retraction, gear drag and gear animation state (a later package, through the seam).
- Ship-against-ship contact (D22's AVBD, Phase 2); ATC (reservation and stay timers, enforcement, impound).
- Elevators run by the rules (ships stored or retrieved by their elevator: the Garage, Phase 2 or F9).
- Metre-scale terrain and Lorville's city geometry (owner decision 6); landing outside environment frames.
- Presentation: the landing HUD, gear and door animation (F9).
- A stored "arrived at" destination (WP-F6 §17): F7 does not need it.
- Walking (F8); the trip's walk-out (F8, F11).

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f7-brief-terra1.md`) | 16 (7 P1, 8 P2, 1 P3); verdict revise | Revised (r2), every finding answered by a design change, none rebutted. **1** legal departures were unrestorable: occupancy is now the pad's own state, independent of Landed (a lifted or unsupported ship inside the volume stays the occupant), vacated at stage 6 step 4 and claimed by Landed ships at step 5; restore validates exactly invariants L1, L2, O1, O2, each tight, every departure boundary checkpointed (§6.3, §7.4, §9, §17). **2** transitions were incomplete: §6.3's table T1–T10 gives every transition's full mutation and event — create, spawn, command lift (`UC_THRUST`, `UC_REFRAME`, Engage now emit `UC_LIFTED`), no-op and failed commands, destroy, lift-off, standing, touchdown, contacts change (T9 updates the mask every tick), support lost — and the "spawn replacing a ship" text is gone; restore-equal after each. **3** spawn could create an invalid Landed ship: check 3 computes §6.2 at the rest pose and refuses `TOO_FEW_IN_CONTACT` (code 9) before committing; the spawn's `contacts` is that computation (§4, §7.3). **4** support disagreed with the gate: one two-sided `contact::support` (exact normal oriented against the ray's travel, as `sweep` and the Unreal half already flip it) for the rest search, gear contact and the gate's rules side; both windings and tied hits tested (§4, §14). **5** the event bound missed `UC_PAD` command events: re-derived per source, 459,136 = 3 × 128 + 5 × `LIVE` + 2 × `PADS_MAX`; validator and preflight take it; a bound tick with every source at once (§7.1, §9, §17). **6** lookahead coverage assumed successful entry: §5.3's contact set tests every environment of the ship's cluster within reach, whatever its frame, so overlapping candidates, refused crossings and the nested hangar/exterior case are all covered (r1's declared loss removed); membership keeps coordinates, gravity and the landing frame, with a stated candidate order and refusal behaviour (§3.3, §5.3, §10). **7** clearance was not a swept bound: per interval `⌊(mⱼ + mⱼ₊₁ − sⱼ) ÷ 2⌋` (1-Lipschitz in translation), proved contact only by `ĝ ≤ −Q` on boxes with extents, bisection to 1 mm else `inconclusive`; every obstacle per phase per environment per body box, the gear geometry swept on every path (§13). **8** the 3 mm rest offset assumed level decks: `G_rest` = 5 mm along the surface normal from a stated error budget, `Gᵢ = G_rest ÷ cos θ` exactly in µm, the band's allowance re-derived (9 mm), the search ray never zero-length (§4, §6.2). **9** a held demand could lift and reland every tick: only a positive body-Z demand lifts, and touchdown consumes the latch (§6.3). **10** the corridor was circular: the arc's chord count comes from directions alone, `h₀` → `s_chord` → `h_c` in one pass, the arc ends radially above the pad; the start climb to `S_req` is exempt with its minimum reported (§11.3). **11** the column exemption was unbounded: the map exemption is the tube of radius `R + d_c`, swept with the body grown by `d_c` against every environment of the cluster, with the map-unverified part reported; `d_c` asserted by the witness (§11.3, §12.2). **12** option (b)'s controller was inconsistent: maximum mode on the arc, precision elsewhere, the switch at the braking speed, end-plane advancement, the brain's state checkpointed with the session (§12.2, §12.4). **13** route coverage contradicted the elevator: route-coverage queries and rules-only reports are separate lists with their own counts; the gate fails only on the former (§14). **14** numbering was allocated too late: kinds at the first merge of the PR introducing them, commands and versions likewise, independently, whichever of F7 and F8 merges first taking the lower; both columns tabulated; PR 1's admission-only changes classified and the lane/mint change moved to PR 2 (Deliverables, §3.1, §17). **15** register and declared items were incomplete: §19 and §20 rewritten with the exact rules (the far rule's full growth, the basis tolerance, fit by geometry, candidate order, refused crossings, the new transition and clearance semantics). **16** the Lorville distance's unit: 1,000.886575 km (1,000,886.575 m), with a unit check in the archive witness (§1, §17). Owner questions 1–4 stay open; PR 2 is marked provisional on 3 and 4 with the affected contracts and tests (§22). |
| 2 | Terra (`out/review/f7-brief-terra2.md`) | 13 (6 P1, 6 P2, 1 P3); verdict revise | Revised (r3), every finding answered by a design change, none rebutted. **1** capability bits collided in both merge orders: by the coordinator's decision bits are fixed whatever the order, F7 taking `UC_CAP_LANDING` = 524,288 (65,536 is #105's `UC_CAP_FP_MODE`; WP-F8 reserves 131,072 and 262,144; the F8 brief is not edited); the first-merge rule stays for kinds, commands and versions; a pairwise-disjoint negotiation test (Deliverables, §9, §17). **2** a spawn could record a pad whose volume does not hold the pivot: check 3 `OUTSIDE_VOLUME` (code 9) before committing, both out-of-volume cases refused and both passing boundaries restored (§4, §7.3). **3** admission inside the grid sphere did not stop a ship outside the body's frame reaching it: per-body guards, `ρ_B` (a ship outside the body's frame holds when its tick reaches within it) and `σ_B` (the reverse), admitted around the grid radius; Hurston's `ρ_B` lies 999.0 km inside its 2,000 km sphere; refused F5 entries held (§3.3, §5.3, §17). **4** events did not name their pad: `UcEvent` version 4 appends `subject`, every field of the four events tabulated, multi-pad and same-tick cases through publication and replay (§6.3, §7.4, §9). **5** the column sweep ignored orientation: an envelope `α_c` asserted every column tick, boxes grown by `⌈r_b α_c⌉`, the sweep stopping at a column floor below which contact governs (§11.3, §12.2). **6** proved contact omitted F4's skipped-axis condition: contact only in F4's confirmed class (no axis skipped, every separation below `−Q`), else inconclusive; a near-parallel fixture (§13). **7** 2⁴² s-units is 1,221.7 m, not 1.22 m: the conservative kilometre was not intended and no smaller data-derived bound exists (F5's lift saturates only at 2⁴⁰ µm/s²), so the lookahead is withdrawn: the contact set comes from the tick's own reach box and membership from the pivot within `R` of the box; the route's crossings re-measured on the prepared packs with a throwaway tool outside the repository (Golem exits Green Glade's exterior at 696.1 m, enters Lorville's hangar at 132.9 m; r2's rule would have given 1,917.7 m and 1,355.6 m) (§5.2, §5.3, §10.2). **8** overlapping siblings could leave a supported ship Flying: the support transfer reframes a ship whose gear holds on a non-member environment's floor before touchdown, both orders tested (§10.2–§10.3). **9** the carry error is not sub-micrometre: `E_carry` computed per tick from the carried offsets, added to the broad-phase growth, capped at 2²⁰ s-units (0.291 mm) with a hold beyond; about 12–15 µm on the route (§3.3, §5.2, F7-12). **10** braking after maximum-mode cruise started 25 times too late: the target `min(v_mode, √(2 a_b d_s))` from the current speed to every stop, `a_b` half the smallest directional acceleration limit from data, the maximum-mode ppm and a continuous switch to precision (§12.2). **11** `rest` was not pure: `rest(…, apertures)` takes an explicit snapshot and runs checks 1–5; `spawn_check` reads the live state for check 6; each caller's snapshot stated (§4). **12** `⌈‖n′‖⌉` before scaling lost precision: one 256-bit integer square root of the scaled radicand, rounded up once, then one division up; `(1, 0, 1)` gives 7,072 µm in every representation (§4, F7-11). **13** the support test contradicted the two-sided rule: replaced with horizontal, inclined, vertical and near-vertical cases with their outcomes, and the rest test's "downward face" case likewise (§4, §17). Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 3 | Astra (`out/review/f7-brief-astra3.md`) | 19 (8 P1, 10 P2, 1 P3); verdict revise | Revised (r4), every finding verified against the cited code and answered by a design change, none rebutted. **1** `UC_PAD` = 3 is the registrar's resource kind in `records.rs` and `ucsim.h`: kept; the command is `UC_PAD_LEASE`, tested through one generated header (§3.1, §7.1, §17). **2** spawn was unfenced and denied tombstoned ids: the payload carries `pad_epoch`, executed only when the pad's `(holder, epoch)` is `(actor, pad_epoch)` (N5's fenced use); requested ids follow F1's create (tombstoned re-created at generation + 1) plus the content-resource exclusion; reacquisition and destroy–vacate–respawn tests (§7.2, §7.3). **3** a slow descent froze up to the band's 319/326 mm above the deck: a ship **stands** when `min(n, 3)` gears are in contact and one is **seated** within `S = G_rest + E_ray` = 9 mm; touchdown, T9, T10 and restore use it, so a ship keeps flying until a gear reaches its floor; the witness compares the flown pose and gaps with the rest pose (§6.2, §6.3, §9, §12.5). **4** the Landed column skipped F6's 3q: Landed is now selected per stage, sampled at stage 2 and taking 3q, only motion and membership skipped; parked cooldown expiry, spool and first-tick lift tested (§6.3). **5** guards existed only for bodies with environments below them, and a hold could stop progress: every body has an outer guard, the tests are exact per axis then squared, and admission requires each slack to exceed twice one tick's reach from rest (2⁴³ s-units + `R_max` + …), so a hold is safe and the ship always resumes; route slacks 998,987 m and ≈ 1,287,035 km against ≈ 5.0 km (§3.3). **6** integer domains: the guards' early-out before squaring, radii clamped below 2⁶³ s-units; gear and rest rays cast only when their `i128` box meets the environment's (then inside `i32` mm); the reach box in `i128`; a refused carry leaves the environment out of the contact set, sound under a new admission bound (environment boxes within ±2⁶² mm in every frame of their cluster; route ≤ 2⁴³·⁴ mm) (§3.3, §5.3, §6.2, F7-2, F7-13). **7** no per-session negotiation exists: `UC_CAP_LANDING` is a library bit advertised by `uc_get_api`; the event extent is selected by `uc_read`'s tier, 72-byte v4 at `TIER_LANDING` (tier 4 or 5 by merge order) with `event_stride ≥ 72`, 64-byte v3 below whatever the stride, capacities (`UC_TOO_SMALL`) before strides as today; old and new readers on one publication with guard bytes (Deliverables, §9, §17). **8** the planner now builds every argument of the seam's existing `capabilities` for the planned pose (asset params, initial state, at rest at the gate in `q_nom`, F5's sample there) for `NOT_VTOL`; braking is a commanded curve with `a_b` a comparison input whose feasibility the witness measures (overshoot, shortfall, tracking), a barely hovering model failing it through the same consumer; maximum mode runs at full forward, so no mode limit is needed (§11.3, §12.2). **9** `E_carry` charges the body's points: an attitude part `⌈R_s ÷ 2²⁶⌉ + 1` per rotated link; only coordinate-axis half turns are exact; a static charge `S(F, E′)` ≤ 2¹⁹ s-units is an admission bound (route max 88,789 s-units, 24.7 µm), so only motion above about 104 km ÷ `L` per tick reaches the cap; route values re-measured (§3.3, F7-12). **10** the support transfer tests the exact candidate reframe and commits that pose, step 5 evaluating the same pose (§10.2). **11** `Gᵢ` divides by `n′ · m₃`, the integer lattice axis the pose moves along, with `n′ · m₃ ≤ 0` unsupported; no cosine error, no slope cutoff needed (§4, F7-11). **12** one sanitised spring feeds both the support point and the landing entry, raw lengths kept; the vehicle-section change classified (none on the route); kind 9's wire layout pinned with golden bytes, the empty system defined, springless gears carried (§2, §17). **13** `plan` takes `apertures₀` and `α_c`; a finite aperture search (one door per step, a no-progress refusal, the rest pose under the accepted snapshot); the plan's digest in the brain's checkpoint; mid-approach restore in an unbound replay of the bound run's log (§11.3, §12.2, §12.5). **14** terrain per piece over a window of the endpoints' rows and columns ± 1 (a row more at a latitude extremum), `s_chord` on every non-radial piece, `ω = 0` defined, the unverified interval computed rather than asserted (§11.1, §11.3). **15** the column's span runs from `T + d_c` to the rest pose less its `Gᵢ`, with a touchdown window where only gear boxes on upward faces are `support`; the witness keeps `d_c`, `α_c` to touchdown and checks the flown pose's obstacles (§11.3, §12.5). **16** door codes 1–3, then the no-op, then code 4; a stage-local doorway query (zero displacement, command order); step 5 runs whatever the gravity walk (§8, §10.3). **17** the elevator excludes only its own aperture's objects, a stationary support reported `support_fixed`; the attached-pad trace expects `1 m − h₀` (§13, §14). **18** option (b) starts from the published `v₀` (0 to 1,500 m/s); targets in `B` carried to the ship's frame and body axes; heading, Level, stops, mode switch and arithmetic specified; Engage, transverse-chord and switch-restore tests (§12.2, §12.4). **19** regenerated with the throwaway tool from the integer inputs: the C2's `R` = 66,134 mm, r2's entries 1,354.6 / 1,411.3 / 1,362.9 m (no `h`), a zero-travel spring's 9 mm half-width and 18 mm ray; §19–§20 rewritten and every PR 1 admission change listed (§2, §4, §10.2, §11.1, §17, §19, §20). **New Declared items** (§20): settling by flight (a seated gear), springless gears not counted, the touchdown window's support class, the measured braking curve, VTOL from the initial model state, events with `subject` only at `TIER_LANDING`; **new Phase 1 admission restrictions**, each met by the prepared packs with a wide margin: guard slacks, the static carry charge ≤ 2¹⁹ s-units, cluster coordinates within ±2⁶² mm. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
