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

## How this brief is organised: Part A and Part B (restructured in round 5)

Four design rounds re-checked three coupled PRs each time. After the pattern that made WP-F8 converge (its round-5
split), the coordinator split this brief (review r4):
- **Part A, designed for implementation: PR 1 (data) and PR 2 (the pad rules).** Every rule F7 adds to the canonical
  state: kind 9, the content resources and the pad table, the rest pose, gear contact and the contact set, the landed
  state machine and its settle step, the pad lease and spawn, hangar doors, **environment membership**
  (moved from PR 3 into PR 2 in round 5; they are rules, and Part B must only consume rules), restore,
  events, the ABI. Full contracts, rounding rows, admission bounds, tests, register rows. Sections §1–§10, §15, §16,
  §17 PR 1–2, §18 (Part A rows), §19 A, §20 A, §21 (PR 1–2), §22. Part A gets its own implement verdict and is
  implemented first.
- **Part B, a reserved design: PR 3 (the approach and the verification).** The corridor and terrain margin (§11), the
  approach controller and brain, the route witness and its replay (§12), the C2 clearance runs (§13), the contact
  gate's selectors and comparisons (§14), §17 PR 3, §19 B, §20 B. Part B consumes Part A's public functions
  (`landing::rest`, `landing::gear_query`, the contact set, the doors) and adds no state. It stays in the brief as
  written, with its **known open findings listed against it (§23)** rather than resolved now, and it is re-reviewed
  when Part A has merged and after F6 PR 3 or the owner's answer on option (a)/(b).

**F0's exit check, by part.** It is met when Part B is done.

| F0 exit item | Part A delivers (PRs 1–2) | Part B delivers (PR 3) |
|---|---|---|
| Pad grant acquired before spawn and touchdown, released after | `UC_PAD_LEASE`, the fenced spawn, `cleared` on touchdown, occupancy and vacating, their events | the route witness that orders and records them |
| Corridor margin over the elevation map recorded | — | the corridor, its margins, the brain, the witness |
| Gear-support decision on the selected pad | `landing::gear_query` (contact, seat, stands), T8–T10, the rest pose | the decision on the flown route; the gate's paired query |
| C2 swept clearance in both hangars, per obstacle | the rest pose, the doors, the contact body | the clearance runs |
| Contact gate: route coverage named | the rules side of the support decision (`contact::support`) | the selectors, the groups, `coverage.txt` |

## Deliverables, in order

1. **PR 1 (Part A) — data: the `landing` section and the content resources.** Section kind 9 (`landing`, schema 1) for every
   ship: its `VehicleLandingGearSystem` in full, every leaf classified, joined to the vehicle section's support points
   (§2). The ruleset's ship requirement `(landing, 1)`. Pads and content-frame apertures as content resources with
   64-bit identities, the pad table (orientation, volume, usability), environment boxes, the broad phase (§3). Prep,
   `scenario-verify`, the archive test, every prepared scenario re-written. **Its behaviour changes are admission only**
   (review r1, finding 14), each classified in §17 PR 1's compatibility check (r4 lists all of them, review r3,
   finding 19): a ship pack without `landing`, or whose landing data fail §2's admission, is refused at session
   creation; a bundle is refused for a zero or colliding content resource id, a landing area naming an unusable pad, an
   environment section beyond F8's extent, a body whose environments violate §3.3's depth admission `S`, a cluster whose carry charges or frame
   coordinates exceed §3.3's bounds, or more pads or frame apertures than §15 admits. The vehicle section's support
   points move to the sanitised spring (§2), a content change. No state, command, event,
   receipt, encoding or `RULES_VERSION` changes; the lanes and the mint rule that use resource ids change in PR 2, with
   the commands that use them (§3.1). Acceptance: §17 PR 1.
2. **PR 2 (Part A) — the pad rules.** The rest pose (§4), contact on the gear, the far rule and the contact set (§5),
   the landed state with its settle step and `landing::gear_query` (§6), the Pad grant, spawn and occupancy (§7),
   content-frame doors (§8), the ABI, registry encoding and checkpoint versions (§9), **environment membership** (§10),
   the corpus, the real-pack rules tests, determinism and cost. WP-F8's stand-in is replaced.
   Acceptance: §17 PR 2. **Provisional on owner questions 3 and 4** (§22): PR 2 implements the recommended answers
   (a touchdown without the grant is recorded uncleared; hangar doors open by explicit order); §22 names the contracts
   and tests each answer would change.
3. **PR 3 (Part B, reserved design) — the approach and the route.** The corridor and its margins (§11), the approach
   brain and the route witness (§12, built for the owner's answer to WP-F6 §16), the C2 clearance runs (§13), the
   contact gate's extension and route coverage (§14), the attached-pad witness, `viewer/verification/WP-F7.md`.
   (`phase1_clearance` and the gate's `-Vehicle` and `-Placement` selectors landed with WP-F8 PR 2, #107; §13, §14.)
   Acceptance: F0's exit check (§17 PR 3), after Part B's re-review (§23).

Each PR builds, has its own exit and advertises only what it completes. **F7 is done when PR 3 passes.** PR 1's and
PR 2's exits depend on nothing Part B or an unmerged F8 PR provides (review r4, finding 16): each names, for a
scenario or a tool that may not exist yet, the condition under which it applies.

**Numbering** (review r1, finding 14). Numbers are allocated in `docs/pu/allocations.md`, under its rule (§0: a number
is fixed when the first PR that introduces it merges; capability bits are fixed at reservation, below). The
merge order this brief once had to allow for is decided: WP-F8's PR 1 (#106) and PR 2 (#107) merged before F7's PR 1
(#111), so F8 holds kinds 7–8, commands 22–25 (23 reserved), read tier 4 (v3.4), encoding 5, checkpoint v7 and
`RULES_VERSION` 5, and F7 takes what follows:
- **As merged (PR 1, #111):** pack section kind 9 `landing`, schema 1.
- **As planned (PR 2):** commands 26 `UC_PAD_LEASE`, 27 `UC_PAD_SPAWN`, 28 `UC_ENV_DOOR`; refusal tags 27 and 28 (and
  code 1 under tags 16 and 18); events 72 `UC_LANDED`, 73 `UC_LIFTED`, 74 `UC_SUPPORT_LOST`, 75 `UC_PAD_VACATED`;
  `UC_CAP_LANDING` = 524,288; read tier 5 (v3.5, `TIER_LANDING`); registry encoding 6, checkpoint v8 (`UCN1CP08`),
  `RULES_VERSION` 6.
- **As planned (PR 3):** terrain schema 2 (§11.2); the world section is unchanged.

If WP-F8's PR 3 merges before PR 2 and takes an encoding or a checkpoint number, PR 2 takes the next ones and says so
in its description (the registry's open item 2). Each PR states its final numbers in its description and changes its
rows in the registry from Planned to Merged.

**Capability bits are fixed, whatever the merge order** (coordinator's decision on review r2, finding 1): 65,536 is
merged as `UC_CAP_FP_MODE` (#105); WP-F8 reserves 131,072 (`UC_CAP_WALK`) and 262,144 (`UC_CAP_WALK_GRANTS`); **F7 takes
`UC_CAP_LANDING` = 524,288** (2¹⁹), and 1,048,576 if it ever needs a second bit (it does not). r2's table gave F7 the
merged FP-mode bit in one order and F8's reserved bit in the other. **The bit is a library capability only** (review
r3, finding 7): `uc_get_api` advertises it in the library's mask, which it receives from no caller; a session
negotiates no capability bits. What a caller receives is selected per `uc_read` call by its read tier (§9). PR 2
asserts at compile time that the merged mask (every `UC_CAP_*` in `records.rs` at #105), F8's two reserved bits and
F7's bit are pairwise disjoint, and that `uc_get_api` advertises `UC_CAP_LANDING`.

The two-column merge-order table that stood here (F8's PR first, F7's PR first, and the mixed case) is collapsed to
the outcome above. The broad phase (`uc-rules/src/broad.rs`, WP-F8 §4.5) is WP-F8's since #107; PR 2 extends it (§3.4).

## 1. What exists (from the code and the packs) — Part A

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
| Environment boxes (mm) | Lorville x [−24,000, 344,000], y ±135,008 (the open left and right third panels of the roof aperture `child/15`; r4 said ±128,005, review r4, finding 17), z [−221,249, 8,005]; large hangar x [−217,135, 3,864], y ±80,005, z [−62,423, 79,544] |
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

## 2. Data: the `landing` section (kind 9, schema 1; Part A, PR 1)

**Why.** Touchdown needs each gear's reach beyond its target-length endpoint, and the pack carries only that endpoint.
The client's lengths are data (`lengthMin`, `lengthTarget`, `lengthMax`). Following the owner's 2026-12-01 rule for
flight data (`docs/04-persistent-universe.md` §8: what a rule needs goes into the pack now, the rest carried), F7
carries the whole landing-gear record.

**The inventory, leaf by leaf, in native types** (review r4, finding 6: r4's `scalars: Vec<(String, Signed)>` stored
every system leaf as binary32 although the record has a boolean, and its springless list dropped `mass`). Read from
the exported records of LIVE 4.10.201.48085 (137 `VehicleLandingGearSystem` records, 520 gears; the Golem's and the C2's
included), and committed as `crates/scviewer-core/src/landing_inventory.rs`, which the archive test checks against the
record schema both ways, as WP-F5 Appendix A's does. Classes: U used, C carried, X not carried (with a reason), Z
checked to hold a fixed value.

| Path | Native type | Class | Carried as | Use |
|---|---|---|---|---|
| `fragment`, `fragmentDeploy`, `fragmentRetract`, `fragmentCompress` | string | X | — | animation fragments: presentation (F9) |
| `altitudeToExtraGears` | `f32` | C | `Signed` (raw bits) | carried |
| `allowReverseDockingRequest` | `bool` | C | `bool` | carried (docking, Phase 2) |
| `commandModuleParams` | nullable struct (present on 3 records) | X, with its presence C | `bool` (`command_module`) | docking of command modules, not landing; its presence is carried so a ship that has it is visible (null on the route, asserted) |
| `gears[]` | array of `VehicleLandingGear` | — | `Vec<Gear>`, record order | — |
| `gears[].bone` | string (`Name`) | C | `String` | the join's evidence |
| `gears[].mass` | `f32` | C | `Signed` | carried for a later contact model (D22), springless gears included |
| `gears[].alwaysVisible`, `.scopeContext`, `.vehicleScopeContext`, `.geometry` (`GlobalResourceGeometry.path`) | `bool`, strings, struct | X | — | presentation (the gear geometry itself comes through the vehicle section's landing-gear aperture) |
| `gears[].spring` | nullable struct, type `VehicleLandingGearSpring` (Z: no other type) | — | `Option<Spring>` | null on 6 of the 520 gears (two records), none on the route |
| `.spring.lengthMin`, `.lengthTarget`, `.lengthMax` | `f32` | U | `Signed` each and the sanitised mm (F2's rounding: the `f32` widened to `f64`, half away), `min ≤ target ≤ max` | the contact band (§6.2), the rest search (§4) |
| `.spring.stiffness`, `.damping` | `f32` | C | `Signed` | D22 |
| `.spring.offset`, `.rotationalOffset` | `Vec3` of `f32` | C | `[Signed; 3]` (x, y, z) | the support point's derivation (writer), carried |
| `.spring.springBone` | string | C | `String` | the join's evidence |
| `.spring.followBoneAnimation` | `bool` | C | `bool` | carried |

**The wire layout** (review r3, finding 12; review r4, finding 6), schema 1, bincode in declaration order as kind 6
(`uc-pack`'s `quantum.rs`); `Signed` is kind 6's raw-`f32`-bits type:

```
Landing { system: String, system_guid: [u8; 16], altitude_to_extra_gears: Signed,
          allow_reverse_docking_request: bool, command_module: bool, gears: Vec<Gear>, null_slots: u32 }
Gear    { support: String,               // the vehicle section's support id; "" exactly when `spring` is None
          bone: String, mass: Signed, spring: Option<Spring> }
Spring  { raw_lengths: [Signed; 3],      // lengthMin, lengthTarget, lengthMax as authored
          lengths_mm: [i64; 3],          // min, target, max after the client's sanitation, F2's rounding
          stiffness: Signed, damping: Signed, offset: [Signed; 3], rotational_offset: [Signed; 3],
          spring_bone: String, follow_bone_animation: bool }
```

- **Gears** stay in record order. The gears whose `spring` is present are, in that order, the vehicle section's
  supports one-to-one; `n` counts them. A springless gear keeps its bone and mass, has no support and no rule reads it.
- **Null gear slots are omitted** (review r5, finding 10). The `gears` array of a record can hold `null` where a gear
  would be (LIVE: `ORIG_300i_LandingSystem` ends with three sprung gears and one `null`, the only such slot in the
  137 records). A null slot has no bone and no mass, so it is neither a gear nor a springless gear; the writer skips
  it **before** reading any field (today's `supports` writer reads `bone` first, `sim_pack/metadata.rs`, and would fail
  on it), and the section's `null_slots: u32` (appended to `Landing`, after `gears`) counts the skipped slots as
  evidence. Support order, the `gears` order and the contact mask's bit order all follow record order with null slots
  removed. The 300i is an archive fixture: three supports, `n` = 3, mask bits 0–2, `null_slots` = 1.
- **Joining is by ordinal, never by bone name** (review r5, finding 10): the i-th sprung gear joins `supports[i]`. Bone
  names repeat within a record (the Avenger's and the MOLE's rear gears name the same two bones twice), so the
  support `id` (the bone name) is evidence only; the archive test asserts each entry's `support` equals its support's
  `id`, and the Avenger and the MOLE are archive fixtures with their repeated names.
- **No landing system**: `system` empty, `system_guid` zero, `altitude_to_extra_gears` zero bits, both flags false,
  `gears` empty (`n = 0`).
- **Golden bytes** (PR 1's codec test): a synthetic system with `allowReverseDockingRequest` true, a command module
  present, two sprung gears and one springless gear of non-default mass (12.5); and the empty system. Decode recomputes
  each `lengths_mm` from the raw bits and the sanitation, so the sanitation is checkable.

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
`scenario-verify` contract becomes exactly those kinds. Prep re-writes every prepared scenario's packs, bundles and
records: `c2_hangar`, `golem_showcase`, `phase1_route`, and `phase1_clearance` **if it exists** at PR 1 (F8's PR 2
splits it, or F7's Part B does, §13; review r4, finding 16).

**The values on the route** (sanitised, mm; target / min / max; the band `max − target`):

| Ship | Gear | Lengths | Extension band |
|---|---|---|---|
| Golem | front | 690 / 300 / 1,000 | 310 |
| Golem | rear left, rear right | 1,210 / 826 / 1,527 | 317 |
| C2 | front | 8,625 / 7,430 / 9,500 | 875 |
| C2 | left, right | 8,640 / 7,403 / 9,700 | 1,060 |

(Read from the records for this brief; the archive test is authoritative.)

## 3. Content resources: pads and frame apertures (Part A, PR 1)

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
aperture included. Computed once; used by the contact set (§5.3), membership (§10), the depth admission (below) and the
corridor's gate (§11). (r7–r10 added the pad volumes' corners for the cluster-scoped spawn query; with round 11's
global scans, §3.5, that is withdrawn. On the route the six volumes lie inside their boxes anyway, so §1's boxes are
unchanged either way.)
- **An empty environment** (review r10, finding 6). F3 admits an environment section with no objects, and the existing
  packed-session test (`ucsim/tests/pack.rs`) opens one. Its box is the **empty AABB**: it stays empty under any
  growth, meets no query box, contains no point. It therefore contributes no geometry, no contact-set or
  gear-candidate membership, and no static-charge, cluster-coordinate or depth-admission check (there are no corners).
  It can never qualify for environment entry, and a ship in its frame always fails the exit threshold. So, **for a
  non-body environment frame**, `canonical_frame` never chooses it, and a create there is refused as not canonical
  (review r11, finding 7). A **body frame** that binds an empty section qualifies by its grid sphere as any body does
  (§10.1: a body frame's membership is F5's), so creates inside its sphere apply there as usual; the empty section
  only contributes no geometry. It is not a zero-size box at the origin, which would have given it a spurious entry
  region. Its pads, if any, are still pads (§3.2), tested by §3.5's pad test. Tested (§17): that session still opens;
  a ship created in the frame of a non-body empty environment is refused (not canonical); one created in its parent
  beside the frame's origin is applied and never enters it; and a body frame binding an empty section takes a ship
  inside its sphere (applied, canonical) with an empty contact set.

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

**`E_carry`** is the sum over the path's rotated links (every link whose rotation is not the identity). A half turn
about a coordinate axis (one quaternion component ±2³⁰, the others zero: a diagonal ±1 matrix) carries **positions**
exactly, so it pays no position part; it still pays the **attitude** part (review r4, finding 7: r4 called it free,
but `Link::up` composes the orientation by `Quat::compose`, which normalises the product again, and a ship orientation
such as `Quat::from_raw([39, 9, 3, 224])` has a component that the half turn's permutation can move by one lattice
step, the review's example). F4's link algebra is unchanged; an exact signed permutation for such links would be an F4 change for under a
micrometre. On the route Lorville's hangar link is a half turn about z (attitude part only); the city's, the station's
and the large hangar's are general.
`E_carry` stays **below `E_carry,max` = 2²⁰ s-units (0.291 mm)** on every pose that reaches a narrow phase, which
keeps F4's evaluation error plus the carry (0.9 + 0.3 mm) below `Q`. **Round 7 proves it over a stated domain and
rejects everything outside that domain first** (review r6, finding 5: r6's static charge covered the box grown by
`R_max`, while a retained pivot can lie the tick's whole `‖Δ‖₁` beyond that on **each** axis, about 2.52 km in L1 at the
clamp, and r6 charged the motion only once; and nothing bounded `E_carry` for an environment far away before culling,
where one general link at a 1,000 km offset alone costs over five million s-units). Three rules, in this order:
1. **Conservative rejection, before any `E_carry` is formed or asserted.** For each environment `E′` of the cluster,
   the ship's start pivot is carried into `E′`'s frame (position only; a refused carry leaves `E′` out, as before), and
   `E′` is **rejected** when that carried pivot lies outside `E′`'s box grown per axis by
   `⌈‖Δ‖₁⌉ + R + C + Q + 3` mm (`Δ` the query's displacement: the tick's proposal at stage 5, the drop at a settle,
   zero for the doorway query), exact `i128` per axis. This is §5.2's reach-box test with the carry's contribution
   taken at its cap's ceiling (1 mm), so it needs no per-tick `E_carry`. It is sound: a pivot that can bring the body
   within `C + Q` of `E′`'s geometry lies, exactly, within `⌈‖Δ‖₁⌉ + 1 + R + C + Q` of the box (the 1 mm is the path
   bound's reserve, §5.2), hence inside the domain below, where the carried pivot is within the cap (< 1 mm) of the
   exact one.
2. **The domain.** Every retained start pivot lies within the box grown by `⌈‖Δ‖₁⌉ + R + 6` mm, and every pivot of
   the tick's path within `⌈‖Δ‖₂⌉ + 1` mm of its start (§5.2's **acceptance bound**, enforced, review r7, finding 6;
   r7 claimed slides never lengthen the displacement, which F4's away-from-zero rounding does not guarantee). Under
   the velocity clamp `‖Δ‖₁ ≤ ⌈3 · V_c ÷ 60⌉` =
   838,861 mm at stage 5; a settle's drop is at most `B_max ≤ 2²⁰ + 9` mm (§2's length cap plus `G_rest + E_ray`). So
   every pose any F7 narrow phase evaluates in `E′`'s coordinates, start or end, stage 5 or a settle, lies within
   `E′`'s box grown per axis by **`W = 2²² mm + R_max`** (2²² ≥ 2 · 838,861 + 7 and ≥ 2 · (2²⁰ + 9) + 7), with more
   than a kilometre to spare on each axis. The spawn occupancy, doorway and pad-volume tests no longer use this domain:
   since round 11 they compute each candidate's own carry bound (§3.5), so r7–r10's extra `R_max` terms are withdrawn.
3. **The proof over the domain: the admitted static charge.** Admission computes, for every frame `F` and every
   environment `E′` of each cluster, the **static charge** `S_W(F, E′)`: §3.3's formula (both parts, `R_s` from
   `R_max`) at the largest `‖d‖₁` any point of `E′`'s box grown by `W` takes at each rotated link of the path from `F`
   (the charge is monotone in `‖d‖₁`, so the box's eight corners decide), and requires **`S_W(F, E′) ≤ 2²⁰`
   s-units** (a Phase 1 restriction: trigger and consequence in §20). Every retained pose lies inside that grown box,
   so its `E_carry` is at most `S_W`. The motion needs no separate term: r6's "4,221 s-units per link" is withdrawn.

The implementation computes `E_carry` only for retained environments (after rule 1) and asserts the cap there; the
proof makes the assertion unreachable. **On the route** (re-measured on the prepared packs for r11 with the throwaway
tool, `R_max` the C2's 66,134 mm, `W` = 4,260,438 mm): the largest `S_W` is **146,134 s-units (40.6 µm)**, Green
Glade's exterior seen from the root, the star or L1 (the station's general link), **13.9 % of 2²⁰**; the large hangar
from the root, the star or L1 145,373 (two general links); the exterior from the large hangar 139,714; the large hangar
from the station 69,724; Lorville's hangar from Hurston's frame 115,483 (32.1 µm), from the city 3,549 (the half turn's
attitude part), from the hangar 0. (r8–r10's wider `W` values are superseded, and so are r4–r6's
charges over the box grown by `R_max` alone, the largest 88,789 s-units, are superseded.) A distant rotated
environment (1,000 km behind a general link) is rejected by rule 1 before any charge is formed (tested, §17).

**Cluster coordinates: an admission bound** (review r3, finding 6). Each environment's box, carried into every frame of
its cluster, lies within ±2⁶² mm of that frame's origin (route: at most 1.2 × 10¹³ mm, 2⁴³·⁴, Green Glade's boxes in the
root frame). It gives a refused carry a sound outcome (§5.3).

**Bodies: admission, a velocity clamp and canonical placement** (review r5, findings 4, 5, 9 and 12; the coordinator's
cut 1). Rounds 3–5 kept contact independent of F5's body crossings with guard spheres, holds and a trap predicate on
placements; each round found another way a hold could pin a ship or a placement could slip past (r5: a ship placed
1 mm outside a guard could never retreat; F6 has no single destination pose to check; Transit bypasses stage 5).
Round 6 removed all of it. F5's own crossings (WP-F5 §2.5) are unchanged; round 7 (review r6, findings 1 and 2) adds
one total function, `canonical_frame`, that states which frame membership chooses for a position, and makes every
placement, every F6 hand-back and stage 6 agree with it. Four rules make that safe.

- **(a) Admission: environments lie deep inside their body.** For every body `B`, with grid radius `r_B` and F5's exit
  band `h` (1 m): every corner of every non-empty environment box below `B`, carried into `B`'s
  frame, lies within `r_B − S` of its centre; and every environment box not below `B` (one below another body counted
  by that body's sphere) lies farther than `r_B + h + S`. **`S`** =
  `⌈√3 · V_c ÷ 60⌉ + B_max + R_max + C + Q + 2 mm + ⌈E_B⌉`: one tick's largest displacement outside
  Transit (below) and its 1 mm acceptance reserve (§5.2; review r7, finding 6), the largest settle drop (`B_max`, the
  bundle's largest contact band, §6.2), the largest reach (contact and membership), F4's contact allowances and
  the carry error of `B`'s centre into the testing frame (§3.3's formula; 0 on the route, whose star, L1 and Hurston
  links are unrotated). The tests are exact: per axis first (a gap beyond the radius decides with no square, as F5's
  exit test), then `u128` squares.
- **(a′) Admission: round trips at a body's boundary stay well inside F5's band** (review r8, finding 1; the
  coordinator's choice of an admission bound over a fixed-point rule). A body's sphere is tested along different paths
  on different ticks: by F5 from its parent, by `canonical_frame` from the lowest common ancestor with whatever frame
  the ship is in, and after an exit from the frame it was committed to. Each path carries the position through its own
  quantised links. Review r8's fixture shows the hazard: the rotated static frame `A` with its child body at
  `x = 10¹⁵ mm`. A ship exits the body into `A`, then F7 exits `A`. From the committed parent, the body test goes back
  down through `A`'s rotation and reads 545.06 m *inside* although the pivot is 200 m outside, so the ship re-enters.
  F5's hysteresis `h` = 1 m absorbs any path disagreement smaller than `h`. So admission bounds it. For every body
  `B` and every proper ancestor `X` of `B`, **`ε(X, B)`** is the per-link position bound of §3.3 (F5's
  `3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1` s-units per link) summed over the links from `X` down to `B`, `B`'s own link included (its
  spin at the largest admitted phase error, as WP-F5 §2.4's `ε`). It is evaluated at the farthest point of `B`'s band,
  `‖d‖₁` at each link taken over `B`'s centre in that link's child frame ± `√3 · (r_B + h)`. **Links with exact lattice
  action** (identity, a coordinate half turn: one quaternion component ±2³⁰) contribute 0. Admission requires
  **`2 · maxₓ ε(X, B) ≤ h ÷ 2`** (0.5 m). Two carries of one point into `B` along any two admitted paths then differ by
  less than half the band. An exit (beyond `r + h` along one path) cannot be followed by a re-entry (within `r` along
  another) unless the ship moves inward by more than `h ÷ 2`. A Phase 1 restriction (§20). **On the route** (measured
  for r9: the links root → star → Hurston are identities, L1's too). Hurston's only contribution is its own spinning
  link, evaluated by this formula (review r9, finding 6: r9 quoted WP-F5's 5.6 mm, which comes from F5's Euclidean
  bound and is not what PR 1's witness computes). The link's child origin is Hurston's centre, so
  `‖d‖₁ ≤ √3 · (r + h)` = `√3 · 2,000,001,000` mm, and one direction costs
  `3 · ⌈√3 · 2,000,001,000 · 3,600,000 ÷ 2³¹⌉ + 1` = **17,421,469 s-units**. The round trip is 34,842,938 s-units =
  **9.679 mm**, against the 0.5 m bound: a margin of **490.321 mm**, the static paths exact. PR 1's witness reproduces
  these figures from this formula. Review
  r8's fixture is refused at admission (one general link at 10¹⁵ mm gives about 1.4 km). Within a cluster, an
  environment's entry and exit tests differ by path by at most twice the carry cap (0.58 mm) inside the domain `W`
  (§3.3), far below its own 1 m band, so no admission term is needed there.
- **The clamp that makes `S` finite** (Declared). The bounds F4 and F5 actually enforce do not bound one tick's
  displacement usefully: F4 admits velocity components up to about 1.5 × 10¹¹ m/s (the `i64` v-unit range), 2.5 × 10⁶
  km in one tick, larger than the space between bodies, and nothing outside Transit caps speed (F5's 2²⁴ mm/s cap
  limits the aerodynamic input only). The smallest canonical clamp is that same constant applied to motion: **at
  stage 4, after the tick's velocity change and before the displacement is formed, each component of a ship's
  velocity in its frame is saturated to ±`V_c` = 2²⁴ mm/s** (16.78 km/s; 1,006,632,960,000 v-units), Transit exempt.
  One tick then moves a pivot at most 279.62 m per component, `⌈√3 · V_c ÷ 60⌉` = 484,317 mm in all; contact's slides
  never lengthen it (§5.2). A reframe can raise one component of a carried velocity by up to √3, but positions move
  only at stage 4, after the clamp. The route's fastest ordinary speed is F6's exit velocity, at most its engage speed
  of 1,500 m/s, about a tenth of `V_c`; Hurston's escape speed is under 5 km/s.
- **(b) The canonical frame: one total function** (review r6, findings 1 and 2). r6 defined canonical placement by
  three conditions, one of them "the fixed point of stage 6's steps". Two counterexamples showed that this was not
  enough. A ship in an environment-free grid `G` below a body `B` had no exit path when it left `B`'s band, since F5
  exits only from a body frame and F7 only from an environment frame. And an F6 hand-back in a route frame above `B`'s
  parent was not entered by F5, which looks only at direct child bodies. Round 7 defines
  **`canonical_frame(F, p, R)`**, for a ship in content frame `F` at position `p` (s-units in `F`, at the spins the
  caller reads) with contact-body reach `R` (§5.1). It returns the frame membership chooses, **walking the frame tree
  from the root**:
  - **Positions: the commit's own path** (review r7, finding 1). For each frame on `F`'s chain (`F`, its parent, …,
    the root), `p` is carried **up** from `F` link by link with a reframe's arithmetic (`World::carry`'s upward part)
    and **cached**. A frame `Y` off the chain is tested with `p` carried **down** from the cached position at `Y`'s
    lowest common ancestor with `F`, link by link along the tree path (`World::carry`'s downward part): exactly the
    path and arithmetic a reframe from `F` to `Y` uses. r7 carried a candidate down from the frame the walk stood at,
    so a position could round-trip through the root and back. Review r7's fixture: a static frame `A` with quaternion
    `[0, 0, 480191942, 960383884]` and a child body centred at `x = 10¹⁵ mm` in `A` with a 2,000 km grid radius. A
    pivot 100 m beyond that sphere, in `A`, tested 645.06 m *inside* after the round trip. F7 then selected the body,
    committed a direct carry 100 m outside it, and F5 exited it again the next tick. Now that pivot is tested from `A`
    (its own lowest common ancestor) and stays outside, with no membership increment. **The commit uses the tested
    motion**: the reframe to the result carries the ship's motion along that same path, whose position is the one
    the walk tested (the implementation passes the walk's carried motion to the commit rather than recomputing it).
    Nested candidates agree, since a candidate below a frame `C` the walk entered off the chain shares `C`'s lowest
    common ancestor with `F` and its path continues `C`'s.
  - **An incomplete walk** (review r7, finding 4). If `p` cannot be carried up to some ancestor of `F` (a range or link
    refusal; F4's admitted range is `i64` millimetres per axis, `position.rs`), `canonical_frame` returns
    **`Unestablished`**, never a frame. r7 started the walk below the unreachable ancestor instead. Then a leaf
    placement frame below a body, with its local X at `i64::MAX` mm, returned itself and authorized a create the rules
    exclude, and a body exit test above the break could be skipped. `Unestablished` means: a **commanded placement**
    (`UC_CREATE`, `UC_REFRAME`, `UC_PAD_SPAWN`'s step 8) is refused as not canonical; an **automatic** step (stage 6's
    canonicalization, F6's hand-back) moves nothing and is retried at each later stage 6, as a refused crossing.
    Stage 6's canonicalization is also skipped, like F5's crossings, for an entity whose gravity walk is `OutOfRange`
    (`world.rs`, the stage-6 loop; §10.3). The hand-back runs at its point of the tick whatever the gravity walk, and
    an `Unestablished` result there leaves the ship where F6 put it. A refused **down**-carry needs no special result:
    the candidate does not qualify. That is sound because the position then lies beyond `i64` millimetres in the
    candidate's frame, outside every admitted body sphere (radius at most 2⁴⁸ µm, WP-F5 §2.4) and every environment box
    (within ±2⁶² mm, §3.3).
  - **The walk.** It starts at the root, stands at a frame `X` with `p_X`, and repeats:
    1. **Bodies.** A body `C` below `X` with no other body between (through placement frames, grids and environment
       frames alike) **qualifies** when its grid sphere contains `p_C`: F5's closed entry test (`|p_C| ≤ r_C`) when
       `C` is not on `F`'s chain, and F5's exit test negated (`|p_C| ≤ r_C + h`) when it is (F5's hysteresis). The
       qualifying body on `F`'s chain wins, else the lowest frame id. The walk moves to it.
    2. **The start chain.** Otherwise, when `X` is on `F`'s chain (the walk has not left it), let `Y` be the next
       frame of `F`'s chain below `X` that is a membership frame
       (§10.1) or a placement frame below no body (the star), skipping placement frames below a body. The walk
       follows `Y` when `Y` is an environment frame (not a body) and `p_Y` lies within its **exit threshold** (box
       `± (R + h)`, §10.2), or when `Y` is an **environment-free, non-body grid** or such a placement frame
       (**sticky**: F3 and F5 define no crossing into or out of them, WP-F5 §2.5 "Bodies only"). A frame that binds an
       environment is decided by its exit threshold alone, even when it also has a grid: its grid makes it no stickier
       (review r12, finding 2; the synthetic route fixture's station and hangar each bind an environment and have a
       grid, so a literal "is a grid" kept a ship in the hangar beyond its exit band). A body `Y` is never followed
       here: it either qualified in step 1 or `p` lies beyond its exit band.
    3. **Environment entry.** Otherwise, the environment frames `E` (not bodies) that are **candidates of `X` in
       §10.1's sense** (`X` lies on the path from `P(E)` down to `E`'s parent, both inclusive) and whose **entry** test
       holds (box `± R`, §10.2) qualify. §10.2's order chooses one (the box containing the pivot, then the lowest frame
       id), and the walk moves to it. r9 took only `P(E) = X` (review r9, finding 3). Then, in an identity tree
       `root → P → E` with no bodies, `P` a placement frame and `E` a hangar, a ship created in `P` and flown into `E`'s
       entry box was kept in `P` by step 2, the sticky rule. Step 3 at `P` looked only for `P(E) = P`, but `P(E)` is the
       root, so the ship missed the hangar's gravity although §10.1 makes `E` a candidate from every frame on that path.
       At a membership frame `X` the candidates include every environment whose approach parent is `X`, as before.
       **Looking through a missed ancestor** (review r11, finding 2). When a candidate `E′` does not qualify, the
       candidates of `E′` itself (the environments whose path from `P(E)` passes through `E′`) are candidates of `X`
       too, recursively. A nested environment can lie outside its parent environment's box. In the synthetic route
       fixture (`Script::on_route`), the hangar sits 100 m along X from the station, whose geometry ends at
       `x = 1 m`, so a ship from L1 missed the station's entry box and never reached the hangar, even at its deck.
       **Order and hysteresis**: a qualifying candidate on `F`'s chain wins (tested by its exit threshold, as in step 2,
       so a ship in the hangar whose step 2 stopped at the non-qualifying station is kept by the hangar's band); then the
       shallower candidate; then §10.2's order (the box containing the pivot, then the lowest frame id). After the move,
       the walk continues from the chosen frame. Of the two options review r11 offered, this was chosen over making
       nesting a content requirement. That requirement would refuse the synthetic route bundle and force F6's frozen route
       witnesses to change. The prepared route does not need either: Green Glade's large hangar box lies inside the
       exterior's box (measured for r4), so the station qualifies first and the walk descends normally.
    4. **No match.** Otherwise (no body qualified, step 2 followed nothing, and no candidate qualifies, including every
       candidate reached by looking through), the walk **stops**, and `canonical_frame` is `X` (review r12, finding 2:
       brief revision r12 had dropped this step). So a ship in the synthetic hangar one s-unit beyond the hangar's exit
       threshold, while the station misses too, gets `canonical_frame` = L1: stage 6 reframes it from the hangar to L1
       directly, with one membership increment.

    The walk only descends, at most once per level, so it ends within F1's depth limit. It never stops at a placement
    frame below a body. A **ship frame** is outside the function's scope: a carried ship's frame is its carrier's
    choice, and `canonical_frame(F, p, R) = F` for it (F5 moves no carried ship either).
  - **The exit path for a descendant grid** (finding 1). F5 and F3 define none: WP-F5 §2.5 crosses bodies only, and F3
    gives grids no crossing rule. Under the walk, a ship in an environment-free grid `G` below `B` whose pivot passes
    `r_B + h` fails step 1 at `B`, so the walk never reaches `G`. Stage 6 (§10.3) then reframes it **directly** to its
    canonical frame above `B` in one reframe, carried through `G`'s, the intermediate frames' and `B`'s links. While its
    pivot stays within `r_B + h` it stays in `G` (sticky). A ship that is not in `G` never enters it.
  - **Placement.** A placement of a ship in content frame `F` at `p` is **canonical** exactly when
    **`F = canonical_frame(F, p, R)`** (an `Unestablished` result is not canonical), read at the spins the placement reads (`q(k − 1)` in stage 1, as a reframe).
    This subsumes r6's three conditions: no placement frame below a body; the fixed point of stage 6, which is now the
    function; and no body sphere containing `p` unless `F` is in that body's subtree. `UC_CREATE` and `UC_REFRAME` into a
    non-canonical placement are `DENIED` (result 0). `UC_PAD_SPAWN` refuses it with code 13 `NOT_CANONICAL` (§7.3).
    A placement into a ship frame is canonical, as before.
  - **F6's hand-back** (finding 2), amending WP-F6 §7 at the three points where a ship leaves Transit: after an
    **arrival** (after F6's own carry and entry loop, stage 6q), after a **drop-out** (stage 6q, the ship in the route
    frame) and after a **stage-1 abort** that drops out at once (index 0). There, `C = canonical_frame(F, p, R)` for the
    ship's frame `F` and position `p`, at the spins that step reads (`q(k)` at stage 6q, `q(k − 1)` for the stage-1
    abort, as a reframe). If `C ≠ F`, the ship is placed in `C` by **one exact carry**, a reframe with F4's
    `carry` (`World::relocate`: one membership increment, every reframe check), not by repeated crossings. A refused
    reframe (range, link, rate, depth, an exhausted epoch) or an `Unestablished` result leaves the ship where F6 put
    it, deterministically. This
    is a refused crossing, retried by stage 6's canonicalization from the next tick (§10.3). A stage-1 abort is
    canonicalized inside its own command's execution, so a later command in the same stage 1 (a spawn's occupancy
    query, a door order) sees the ship in its canonical frame. On the route nothing changes: the trip's arrival already
    ends in Hurston by F6's loop (and F6 PR 3's arrival into the city frame, §23 B-9, now ends in Hurston or the hangar).
    F6 cases that drop out or abort inside a body's sphere from a frame above its parent change (classified, §17 PR 2).
- **(c) Stage 6 agrees with it.** §10.3's stage 6 runs F5's crossings, unchanged, and then **F7's canonicalization**:
  one reframe of each Flying ship to `canonical_frame` of its end position. This replaces r6's separate F7 exit and
  entry steps. It also closes **F5's scope** for flight: a ship that *flies* into a body's sphere from a frame other
  than the body's parent (on the route: the system frame, or L1's frame towards Hurston) is entered by the
  canonicalization, so r6's declared exception is withdrawn.
- **(d) Why it closes.** After stage 6, a ship whose crossings were not refused is in `canonical_frame` of its
  position. Let `A` be its cluster's body (or the root). Step 1 did not enter any body of `A`'s cluster, so the pivot
  lies outside each of their spheres. A body nested deeper lies inside its parent's sphere (WP-F5's nesting
  admission), so the pivot lies outside those too. And the pivot lies within `r_A + h` of `A`. Admission (a) then puts
  every environment outside `A`'s cluster at least `S` from the pivot. With the clamp, nothing the ship does in the
  next tick (stage 4's displacement, stage 5's slides, stage 5L's settle drop, §10.3) brings any box of its body
  within `C + Q` of their triangles. If the tick ends with the pivot in another cluster's domain, stage 6 moves the
  ship there. So the contact set (§5.3), which looks only at the ship's own cluster, misses nothing. The spawn
  occupancy, doorway and pad-volume tests need no such argument since round 11: they scan every ship and every pad of
  the session by physical position (§3.5). One declared exception remains (§20): a **refused crossing** (F5's or the
  canonicalization's: range, link check, rate, depth, an exhausted epoch; never on Phase 1's data) leaves a ship out
  of its canonical frame until a retry commits. Meanwhile it may not feel another cluster's environments.

Guards, holds, slacks, the trap predicate and its admission and restore checks stay withdrawn. **On the route**
(the prepared packs, measured with the throwaway tool for r4, r6, r7 and r11): Hurston is the only body; `S` =
484,317 + 1,069 + 66,134 + 3 + 2 mm = 551,525 mm ≈ 551.5 m (r7–r10's two-body term withdrawn with the cluster-scoped
queries, review r10; r8's 1 mm reserve kept); the Lorville box's
farthest corner lies 1,001,011.2 m from Hurston's centre, 998,988.8 m inside its
2,000 km sphere; Green Glade's exterior, the nearest environment not below Hurston, lies about 1,289,035 km from it.
Both satisfy (a) by more than three orders of magnitude.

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

### 3.5 Global scans by physical position (round 11; review r10, the coordinator's structural cut)

Rounds 6–10 scoped the spawn occupancy query (§4 check 6), the doorway query (§8) and the create/reframe pad-volume
test (§7.2) to the target's cluster. Each round then had to keep every ship that could matter inside that cluster:
canonical placement, `S`'s two-body term, the carried-create rule, and round 10's aboard invariant (a boarding reach
test, a stage-6 deboarding, carrier-grown reaches). Round 10 broke that machinery twice. A rotated carrier's local
reach cube does not fit the environment-axis AABB the queries grew (finding 1), and a reparent moves a whole subtree
while only its root was checked (finding 2). Round 11 replaces cluster scoping with **global, conservative scans**,
and withdraws the machinery that only served it.

**Locating a candidate: `locate(entity, G)`.** An entity's pivot is carried, **position only**, from its own frame
(through any carriers' ship links) up to the lowest common ancestor with the query frame `G`, then down to `G`, link by
link, with F4's carry arithmetic. It also carries a **running error bound** `e` (s-units). `e` starts at 0. At each link
whose rotation is not of exact lattice action (a general static link, a ship link of general orientation, a body's
spinning link), `e` grows by `3 · ⌈(‖d‖₁ + e) ÷ 2³¹⌉ + 1`. That is §3.3's per-link position bound (F5's
`3 · 2⁻³¹ |d| + √3/2`), with `‖d‖₁` the computed position in that link's child frame and `e` added, because the true
input lies within `e` of the computed one. The result is `(p, e)`, or **Refused** when a link refuses the carry
(range, link check). When a body's boxes must be evaluated (the doorway's narrow phase), its orientation is carried too,
and `e` takes §3.3's attitude part `⌈R_s ÷ 2²⁶⌉ + 1` per rotated link as well.

**The conservative outcome.** A query has a region `Q` in `G`: the resting body's reach AABB for a spawn, the
environment's box for a door, the pad's volume, in pad coordinates, for a create or reframe. A candidate with reach
`r` (§5.1; 0 for an empty body or for a pivot-only test) is:
- **clear** when its carry succeeded and `p` lies outside `Q` grown per axis by `r + ⌈e⌉ + 1` s-units (exact `i128`;
  the extra s-unit covers the pad test's `rotate_t` into pad coordinates);
- **in the way** when `p` lies inside that grown region. If `⌈e⌉` exceeds **`E_lim` = 1 m** (3.6 × 10⁹ s-units), the
  outcome is named **"cannot establish clearance"**, which every query treats exactly as in the way;
- **cannot establish clearance** when the carry is **Refused**. A coordinate leaving F4's range on the path is only
  possible for a pivot within F3's frame translations of the range limit, astronomically far from any pad. Treated as in
  the way (Declared, §20).

**Why the bound grows the region instead of capping the candidate** (a refinement of the coordinator's literal rule,
"a bound above 1 m means cannot establish"). A far candidate can carry a large bound and still be certainly clear. On the route,
measured with the throwaway tool and corrected for r12 (review r11, finding 4: r11 charged Hurston's identity
rotation at tick 0 and the hangar's exact coordinate-Z half turn, both of zero position charge under the rule above).
At **spin label 0** (Hurston's spin the identity), a point at Green Glade's gate pad carried into Lorville's hangar
frame takes **`e` = 2.535427 m**: the station's link and the city's link, the only general rotations on the path.
Lorville's pad carried into the gate pad's frame takes **2.771662 m**. The separation is 1,288,716 km. At **spin
label 1** Hurston's link is a general rotation and is charged, and the spin also changes the child-frame coordinates
the later charges use (review r12, finding 3; re-measured for r13, reproducing Astra's figures). The exact per-link
charges, in s-units, in path order:

| Direction, label | Charges | `e` |
|---|---|---|
| gate pad → Lorville hangar, 0 | station up 5,851; city down 9,127,532,371 | 9,127,538,222 (2.535427 m) |
| gate pad → Lorville hangar, 1 | station up 5,851; Hurston down 6,486,467,089; city down 9,127,535,803 | 15,614,008,743 (4.337225 m) |
| Lorville pad → gate pad, 0 | city up 41,881; station down 9,977,941,885 | 9,977,983,766 (2.771662 m) |
| Lorville pad → gate pad, 1 | city up 41,881; Hurston up 8,304,778; station down 9,977,941,942 | 9,986,288,601 (2.773969 m) |

Lorville's hangar link (an exact coordinate-Z half turn) is charged nothing. `e` varies with the label: 4.337204 m
forward at label 2, and at most 5.580042 m forward (label 82,891) and 2.777361 m reverse (label 204,915) over Hurston's
whole period of 535,680 labels. Within a cluster `e` is micrometres (the gate pad into the large hangar: 14,821
s-units, 0.004 mm, at every label). Treating
every bound above 1 m as unestablished would refuse every Lorville spawn and door order while any ship sits at Green
Glade, which a Phase 1 route has. Growing `Q` by `e` keeps the result conservative: a candidate is called clear only
when it is clear under every position its error allows. `E_lim` still marks the case where an in-the-way verdict rests
on a large bound, reported the same way.

**Scope.** Every live **ship** not in Transit (Transit ships stay excluded, Declared, §4 check 6), in any frame, carried
or not, whatever its cluster. Each ship is located individually, carried ships through their own ship links, so no
subtree or carrier-grown reach is needed and a reparent changes nothing the scan depends on. For the pad-volume test,
every usable pad of the session. **Cost**: one `locate` per candidate, at most F1's depth limit (16) links up and 16
down, so a spawn or door order costs `O(N_ships × 32)` carries plus the doorway's narrow phase for candidates inside the
grown box. A create costs `O(N_pads × 32)`, a reframe `O((1 + N_subtree) × N_pads × 32)` (its whole carried
subtree is tested, §7.2). These commands are rare (at most 128 per tick), and Phase 1 has
few ships and six pads. **Withdrawn with the cut**: the aboard invariant (round 10's boarding reach test, the stage-6
deboarding and carrier-grown reaches), round 9's carried-create conditions (`NOT_ABOARD`, `CARRIER_IN_TRANSIT`,
`CARRIER_NOT_CANONICAL`: tag 16 and 18 codes 2–4, withdrawn and never reused), `S`'s two-body term, and the domain `W`'s
extra reaches. Canonical placement (§3.3) stays: contact and membership still need it.

## 4. The rest pose (`landing::rest`; Part A, PR 2)

`rest(content, vehicle, pad, facing, apertures) → Result<Rest, Refusal>`, a pure function of content and an explicit
aperture snapshot (below; review r6, finding 12). It is the pose a spawn uses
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
rounded to mm in `i128` (row F7-2) and cast only when the AABB of those rounded endpoints meets the environment's box (§6.2's early-out; review r5, finding 7; a ray that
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
  "two-sided faces: the normal faces against the travel"), done exactly. `n_T · d = 0` is no hit.
- **The parallel test is exact and comes before the closest-hit selection** (review r6, finding 8). Today `sweep`'s
  `Shape::Ray` branch (`contact.rs`) skips a triangle when the binary64 `n · travel` is exactly zero, but that dot
  product rounds. For the admitted triangle `0`, `(133109, −72752, −250065)`, `(10084770, 5466777, −13110748)` mm and a
  ray from `0` along its first edge, the exact `n_T · d` is 0 while left-to-right binary64 gives 64. `sweep` then
  computes a hit at time 0 on the vertex and keeps it as the closest. §4 has no facing normal for that hit, and
  rejecting it after selection would hide a later supporting face. PR 2 changes the shared ray path:
  in `sweep`'s `Shape::Ray` narrow phase, before a triangle's hit time is formed, the exact `i128` product of its
  integer normal with the integer travel (`end − start`) is computed, and a triangle with `n_T · d = 0` is skipped. It
  never becomes a candidate for the closest hit. Every landing ray (the rest search, gear contact, `gear_query`) and the
  gate's rules side use this one path. No rules stage casts rays before F7, so no frozen witness changes; the gate's
  route run is re-run and any changed query is listed. Pinned (§17): the example above with a second, supporting face
  farther along the ray, which is the hit.
- **Both plane dots are exact, and the segment-range check uses them** (review r7, finding 5: the exact parallel test
  alone still let a non-parallel hit be lost). For the triangle `0`, `(200001, 200000, 300031)`,
  `(200002, 200001, 20000000)` mm and the ray from `−d` to `d`, `d = (200001, 200000, 300032)`, the segment meets
  vertex zero at `t = ½`. The exact numerator and denominator of the plane time are 1 and 2, but both binary64 dots
  evaluate to zero, so today's time calculation loses the hit. In `sweep`'s `Shape::Ray` branch the plane time
  `t = num ÷ den` takes **`num = n_T · (v₀ − start)` and `den = n_T · d` in `i128`** from the integer vertex, start
  and travel (components below 2⁵³ and 2²⁶, so each product is below 2⁸⁰). `den = 0` is skipped (above). The
  **segment-range check is exact**: `0 ≤ t ≤ 1` exactly when `num` and `den` have the same sign (or `num = 0`) and
  `|num| ≤ |den|`.
- **Containment is decided by integer edge predicates before any conversion** (review r8, finding 4). r8 still passed
  the rounded binary64 hit point to `inside`, and lost an exact edge hit. Review r8's case: the level triangle
  `(0, −1, 0)`, `(10, −1, 0)`, `(0, 1, 0)` mm and the ray `(−1, 0, 1) → (48, 0, −48)` hit the interior of the `x = 0`
  edge at `t = 1/49`, where binary64 gives `x = −1 + 49 × (1/49)` = `−1.1102230246251565 × 10⁻¹⁶` and the edge test
  rejects it. A one-gear ship could lose its supporting face on that admitted fixture. Now, with `P = start + t · d`
  and `t = num ÷ den`, each edge `(a, b)` is tested on the scaled point `den · (P − a) = den · (start − a) + num · d`.
  That is an integer vector, so the edge predicate `((b − a) × (den · (P − a))) · n_T` is exact. Its sign is compared
  with `sign(den)` (scaling by a negative `den` flips it): the hit is inside when no edge's scaled predicate has the
  opposite sign, the same closed test as `inside` (`≥ 0`), done exactly. The magnitudes stay below 2¹⁹⁰ (offsets and
  edges below 2²⁶, `num` and `den` below 2⁸⁰, `n_T` below 2⁵³), so the predicate is formed in 256-bit integers, as F7-11
  already is. **The closest hit** among the exact candidates is chosen by comparing the rationals exactly
  (`num₁ · den₂` against `num₂ · den₁`, signs normalised, in 256-bit integers), ties to the first in
  `(object, triangle)` order as before. Only the winner's ratio is converted to binary64
  (`num as f64 ÷ den as f64`) for the reported distance (row F7-3) and normal. Pinned (§17): review r7's and r8's
  cases, round 6's parallel triangle, both windings of r8's triangle, and a second face behind the first (the first is
  the hit).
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
other gear hangs above its own. **`z*` is bounded before it is used** (review r4, finding 9): it is formed in 256-bit
integers, and a `z*` above 2⁴⁰ µm is refused `RANGE` (check 2) before any further operation. No admitted pad is deeper
than 2²⁵ mm (§15), so such a pose could never pass check 3; below the bound `z* · 3,600 < 2⁵²` s-units, far inside
`Mat::rotate`'s documented input bound (2⁸⁶ per component), and `z*` is at least `−1,000 · Wᵢ` µm, above −2³² µm. A
small positive denominator `n′ · m₃` (grazing incidence) therefore ends in a deterministic `RANGE`, never an overflow.
The pose is `p = O·3,600,000 + rotate(M, (0, 0, z*·3,600))` s-units (row F7-8), orientation `q`, zero velocity and
angular velocity.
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
4. at `p`, the ship **stands in the pad's environment** by §6.2: at least `min(n, 3)` gears in contact and one seated (else
   `TOO_FEW_IN_CONTACT`; review r1, finding 3: every ray can find support while an uneven floor leaves too few gears
   within their bands; review r3, finding 3: on a steep deck the deciding gear's `Gᵢ` can exceed the seat);
5. at `p`, every pair of the contact set (§5.3: a box of the ship's contact body, §5.1, and a triangle of a reachable
   environment returned by the broad phase for the body's box grown by `C + Q`) has a computed separation `ĝ > Q`: the
   ship truly clears everything at rest (else `OBSTRUCTED`);
6. the **occupancy query** (§8 shares §3.5 with it) finds no other ship whose body may overlap the resting body. It is
   a **global scan** (§3.5; round 11, review r10): every live ship of the session not in Transit, whatever its frame,
   cluster or carrier, is located into the pad's frame (`locate`, position only, with its error bound `e`). Its reach
   AABB, pivot ± (`R_other` + `⌈e⌉` + 1 s-unit), exact `i128`, is tested against the resting body's, rest pivot ± `R`. An
   overlap, or "cannot establish clearance" (a refused carry; an overlap whose `⌈e⌉` exceeds `E_lim` = 1 m), is
   `SHIP_IN_WAY` (§7.4). A carried ship is located through its carriers' ship links like any other, so a ship that
   boards a distant carrier (F1's reframe keeps its physical pose) or flies within one is still found where it is
   (review r9, finding 1; review r10, findings 1 and 2). r4 looked only at ships in the pad's frame (review r4,
   finding 10); rounds 5–10 at the pad's cluster, with the canonical-placement, two-body and aboard arguments that
   §3.5 withdraws.
   **Ships in Transit are excluded (Declared**; review r7, finding 2). A Transit ship's stored pose is in its route
   frame, and F6 already exempts it from stage-5 contact. §3.5's bound could now locate it soundly; the exclusion is
   kept so that a departing ship never blocks a spawn or a door, consistent with F6. Ships aboard a Transit carrier are
   not in Transit and are scanned. A ship that has engaged is
   physically leaving. **The overlap's real duration** (review r8, finding 6: r8 said "at most until its next tick")
   is as long as the leg keeps the ship inside the spawn region or doorway. F6 admits and tests a drive with
   `D = E = 1 mm/s` (WP-F6's flat-drive fixture), whose leg can stay within a metre-scale region for many ticks, in
   the worst case for the leg's whole duration. Throughout, spawns and door orders there ignore it. **On a hand-back
   into an occupied region**, an index-0 abort (or a drop-out) that returns the ship to Ordinary inside a region where
   a spawn or door order applied meanwhile puts it back where it physically is. It is canonicalized into that cluster
   (§3.3 (b)), overlapping the spawned ship or the moved door, with no contact between ships (declared, §7.4) and F4's
   start classes against the door's new collision (it moves out or along, or holds). If it then touches down on the
   occupied pad, it records the pad and claims it once the occupant leaves (§7.4). If that ship was the pad's
   occupant, the spawn is still refused `OCCUPIED`: the Engage lifts it first (T3) and it stays the occupant until
   stage 6's vacating, since its frame is then the route frame. No Phase 1 flow spawns or opens a door beside a ship in
   Transit. Tested (§17), each through publication, checkpoint and restore: an Engage then a spawn, and an Engage then a
   door order, in the same stage 1, each applied as declared; a slow drive (`D = E = 1 mm/s`) staying in the spawn
   region for its first 600 Transit ticks while a spawn applies beside it; an Engage, a spawn, then an index-0 abort in
   one stage 1, the aborted ship back in the pad's cluster overlapping the spawned occupant; and the occupant's own
   Engage followed by a spawn refused `OCCUPIED`. Also tested (§17): a ship hovering at the spawn pose in another
   cluster's frame and in a remote carrier's frame (`SHIP_IN_WAY` both); review r10's rotated carrier (`R_c` = 100 m,
   45° yaw, a child at local `(100, 100, 0)` m, 141.4 m along an environment axis: a spawn at the child refused); review
   r10's reparented subtree (a carrier at 9 m boarding an outer carrier while carrying a child 9 m ahead: a spawn at the
   child refused, in both persistent-id orders); and a far ship with a large bound (Green Glade while spawning at
   Lorville, `e` = 2.535427 m at spin label 0 and 4.337225 m at spin label 1, at 1,288,716 km) clear.

`spawn_check` also tests that the rest pose is a canonical placement in the pad's frame (§3.3; code 13). The whole
spawn runs as one ordered sequence (§7.3).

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

## 5. Contact on the gear (Part A, PR 2)

### 5.1 The contact body (amends WP-F4 §6)

A ship's **contact body** is its hull box (F4) plus, when its gear is deployed, one **gear box** per support: centre
`gᵢ`, half extents zero, reach `⌈‖gᵢ‖⌉ + 1`. F4's admission (`‖c‖ + 3‖h‖ ≤ 2²⁸` mm) holds for each.
- **An empty body** (review r7, finding 9). F4 admits a vehicle with no `Hull` triangles (`HullBox::of` returns
  `None`, `hull.rs`), and §2 admits a ship with no landing system, so a contact body can hold no box. Its reach is
  **`R = 0`**: the pivot alone, for membership (`canonical_frame`'s environment tests, §10.2), for the spawn
  occupancy query (a pivot AABB grown by its carry bound, §3.5) and for the reach box. Its set of collision pairs is
  **empty**: no contact runs for it (as F4 today), the doorway query finds no pair, and it never lands (`n = 0`).
  Bundle-wide, `R_max` and `B_max` are the largest over the ships that contribute boxes or gears, and **0 when none
  does** (§3.3's `S` and `W` then use 0). Tested (§17): create, an entry crossing and restore for such a vehicle.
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
mm, rounded outward, grown on every side by **`⌈‖Δ‖₁⌉ + R + C + Q + 2 + e` mm**, with `Δ` the tick's proposed
displacement (the integrator's, before contact; `‖Δ‖₁` in mm, rounded up), `R` the body's reach (§5.1) and `e` the
carry's allowance: **1 mm** for a carried environment (the ceiling of the proved cap `E_carry ≤ 2²⁰` s-units, §3.3; r6
added the per-tick `⌈E_carry⌉`, which needed `E_carry` before the environment was culled, review r6, finding 5) and 0
for the ship's own environment. Every point of the body lies within `R` of the pivot
whatever its orientation, and the pivot never moves farther than `⌈‖Δ‖₂⌉ + 1` mm from its start during the tick, by
the **acceptance bound** below (r2 used the AABB of the start and end, which a slide can leave). So a triangle
not returned has a per-axis AABB gap greater than `C + Q` from every point any box can occupy; its true distance stays
above F4's floor for the whole tick, and it is **not evaluated** in that tick (no class, no interval test, no commit
check). This is sound by F4's own guarantee (its floor is met by the true distance), but it is not
outcome-neutral against F4's full scan in one case: F4's lower bounds can be loose for a triangle that never comes
within `C + Q`, and a full scan may then stop a ship short where F7 does not. F4's and F5's corpus are re-run and must be
equal under §17 PR 2's test-only projection (encoding 6 has new bytes per ship and a fifth part, so raw bytes cannot
be equal), but for the changes classified there; a difference is reviewed with this rule.

**The acceptance bound: a displacement check before a projected pass is taken** (review r7, finding 6). r7 argued that
each of F4's slide passes "removes the normal component of the remaining displacement, which never lengthens it".
F4's `project` (`hull.rs`) instead rounds each correction component away from zero. Projecting `(−1, 0, 0)` s-units
against a positive equal-component normal gives `(0, 1, 1)`, longer by √2, and one such rounding is applied per active
normal per pass. So F7 enforces the bound rather than deriving the accumulated reserve over every normal and pass. A
pass's end pose is **accepted only when its pivot lies within `D = ⌈‖Δ‖₂⌉ + 1` mm of the tick's start pivot**:
exactly, `‖end − start‖² ≤ (3,600,000 · D)²` in `i128` s-units. Here `⌈‖Δ‖₂⌉` is the integer square root of `Δ · Δ`
(s-units), rounded up to whole millimetres. Under the clamp every component is below 2⁴⁰ s-units, so the squares fit.
This applies to the first pass's projected end when it starts intersecting, and to each slide pass's end. A pass that
fails it is not taken: the tick ends at the previous accepted pose, as when F4's `project` fails (a slide) or holds
(the first pass's projection). Every accepted pose lies in the closed ball of radius `D` about the start, and so does
every point of the path between them (the ball is convex). The 1 mm reserve exceeds any accumulation below about two
million rounded corrections (each is under √3 s-units), so on F4's and F5's frozen corpus the check never fires. PR 2
counts its firings and asserts zero there. A settle's drop is committed whole or not at all, so it has no slide.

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
  the error `E_carry` at most the cap on every retained environment (§3.3's rejection, domain and admitted charge),
  inside the slack between F4's evaluation error and `Q`; the broad-phase query grows by the cap's 1 mm (§5.2).
  Classes, floors, holds,
  intervals, the commit check and the slide passes are F4's over the union of the pairs (§5.1's order, then the
  environment's frame id before the object); a blocking pair's response normal is rotated back into `F` by the carried
  links (row F7-10). With the contact set holding only `F`'s own environment this is exactly §5.1's procedure.
- **Why it closes coverage.** Every point the body occupies during the tick lies in the reach box (§5.2), and every
  triangle of `E′` lies in `E′`'s box, so an environment whose box misses the reach box cannot be touched in that tick.
  Every environment whose geometry the body can touch is therefore in the contact set, **whatever frame the ship is
  in**: two overlapping candidates are both tested, a crossing that was refused leaves its environment tested from the
  old frame, and a ship in a hangar still feels the station exterior around the hangar's door (r1 declared that loss;
  r2 removed it). Environments of other clusters lie deep inside or far outside a body (§3.3's admission), which F5's
  crossings and the velocity clamp keep beyond one tick's reach. Membership (§10) still chooses the ship's coordinates
  and its gravity.
- **Gear rays** (§4, §6.2) are cast against the ship's **gear candidates**: every environment of its cluster whose box
  meets the AABB of at least one of the ship's rounded gear rays **formed in that environment's frame** (review r6,
  finding 3; §6.2 defines them). The contact set at zero displacement is not used for this: its box grows by
  `R + C + Q + 1` mm while a ray reaches `R + Bᵢ` below the pivot, so it could omit a deck a seated gear ray hits
  (review r6's 11 mm hull 18 mm above a sibling deck). Each ray is cast from the ship's candidate pose carried into
  that environment's frame with the exact rounding a reframe would apply (review r5, findings 6 and 7; the
  coordinator's cut 2). A touchdown records the frame of the supporting geometry and reframes the ship into it,
  committing the tested pose (§6.2). r2–r5's separate support transfer is withdrawn.
- **Cost.** One integer AABB test per environment of the cluster per ship per tick, before any triangle; the clusters of
  the route have at most two environments (§18 measures it).

## 6. Touchdown, settling and lift-off (Part A, PR 2)

### 6.1 The landed state (canonical, per ship)

Each ship carries `landing { state: Flying | Landed, pad: u32 (ordinal + 1, 0 none), cleared: bool, contacts: u32
(bitmask in support order), since: u64 (tick) }`. A created ship is Flying with `pad`, `cleared` and `contacts` zero and
`since` its creation tick. Occupancy is the pad's state, not the ship's (§7.4).

### 6.2 Gear contact

For a ship with its gear deployed and `n ≥ 1` gears, the gear test runs **per gear candidate `E′`** (§5.3; review
r5, findings 6 and 7; the coordinator's cut 2; review r6, finding 3), in frame id order, at the ship's **candidate pose
in `E′`**: its pivot, orientation and velocity carried into `E′`'s frame by F4's `carry`, with exactly the rounding a
reframe into `E′` applies (the identity when `E′` binds the ship's own frame).
- **Gear candidates.** For every environment `E′` of the ship's cluster (§3.3), in frame id order: the candidate pose
  is formed in `E′` (a refused carry: not a candidate); then the rounded ray endpoints below; `E′` is a gear candidate
  when the AABB of at least one ray's rounded endpoints meets `E′`'s box. A **pre-cull** may skip `E′` first, for cost
  only, when the carried pivot lies outside `E′`'s box grown per axis by `R + maxᵢ Bᵢ + 2` mm: every rounded endpoint
  lies within `‖gᵢ‖ + Bᵢ + 1 mm` of the pivot per axis, so the pre-cull never drops a candidate (tested against the
  un-culled definition). No `E_carry` is involved: the ray is cast in `E′` from the pose a reframe would commit.
- **A carried ship has none** (review r8, finding 3). A ship whose frame is a ship frame has **no gear candidates**:
  `gear_query` with a ship frame returns an empty list, and stage 5L skips the landing decision for it. Its pose is
  relative to a carrier whose motion is not its own, as for its empty contact set (§5.3). And `gear_query` is a pure
  function of content and pose, with no live carrier transform from which to form a report. Without this rule a
  carrier could fly until its child's feet stood over a pad, and T8 could detach the child automatically while §7.2
  refuses the same departure by command. A carried ship stays aboard, Flying, until a reframe takes it out. This
  includes a child riding a carrier in Transit, which F6 keeps Ordinary (WP-F6 §7.3).

In `E′`, gear `i` is **in contact** when a ray from its point along the body's −Z, of length `Bᵢ`, hits a supporting
face:
- the gear's point is `p′ + rotate(M′, gᵢ)` in s-units from the candidate pose `(p′, M′)`, rounded to mm in `i128`
  (row F7-2); the ray's direction is the candidate body's −Z in ppm (row F7-4), its end
  `start − round_half_away(Bᵢ · u′ ÷ 10⁶)` per component, also in `i128` mm;
- **`Bᵢ = (maxᵢ − targetᵢ) + G_rest + E_ray`** mm, `E_ray` = 4 mm: the spring's extension beyond its target length
  (Sourced lengths) plus an allowance that keeps a standing gear inside the band. A gear at a rest offset (§4's
  deciding gear, or one the settle below has placed) stands `Gᵢ` above its surface along the axis, measured with at
  most 1.4 mm of error (the search's along the ray), and this ray, its endpoints rounded to mm, reaches at least
  `Bᵢ − √3` mm below the true gear point; `1.4 + √3 < E_ray`. F4's contact gives no bound on where a block stops a
  gear (it commits the start of the first unsafe interval, WP-F4 §6), so a ship is brought onto its rest offset by the
  settle below (review r4, finding 1). On the route `Bᵢ` is 319 to 1,069 mm (§2's extension bands plus 9 mm);
- supporting: `contact::support` (§4) with the candidate body's up, the same two-sided rule as the rest search and the
  gate;
- the cast is §4's (`Deck` and `Hull`, `E′`'s current aperture collision, broad phase), against `E′` alone;
- **the early-out on the ray actually cast** (review r3, finding 6; review r4, finding 8; review r5, finding 7): the
  endpoints are formed from the candidate pose **in `E′`'s frame** and rounded first, in `i128` mm, and the AABB of
  those endpoints is tested against `E′`'s box (§3.3); a ray whose AABB misses it hits nothing. r5 culled on rays
  rounded in the member frame and then carried, which a static 1 mm translation and half-away rounding can move by a
  millimetre off the ray the destination casts. A ray that meets the box has both endpoints within the box (inside
  F8's ±2²⁵ mm extent) grown by its length (below 2²³ mm by §2's admission), so narrowing them to `contact::Point`'s
  `i32` mm cannot overflow, however far the ship stands from the frame's origin. §4's search rays take the same
  early-out on their rounded endpoints (r5's §4 text culling on the unrounded s-unit box is withdrawn).

**Seated** (review r3, finding 3; review r4, finding 1; review r5, finding 8). Gear `i` is **seated** in `E′` when its
ray's first hit is supporting, its face gives a rest offset (`n′ · m₃′ > 0` and `Gᵢ` ≤ 2⁴⁰ µm by F7-11 against the
candidate's `m₃′`), and the hit lies at most **`Gᵢ + E_ray`** from the ray's start: `1,000 tᵢ ≤ Gᵢ + 4,000` µm, `tᵢ`
the hit distance (row F7-3): 9 mm on a level deck, `G_rest ÷ cos θ + 4` mm on a slope. A hit whose face gives no rest
offset (`n′ · m₃′ ≤ 0`, or `Gᵢ` above its cap) can still count in contact but is never seated and never enters a drop.
It is read off the one cast, so a seated gear is in contact. The ship **stands in `E′`** when at least `min(n, 3)` of its
gears are in contact there **and** at least one is seated there.

**`landing::gear_query`: Part A's touchdown query contract** (review r4, finding 13; review r5, finding 11). One public
pure function, **`gear_query(content, vehicle, apertures, frame, pose) → Vec<GearReport>`**, `vehicle` the ship's
vehicle ordinal (its supports, bands, gear deployment and `n`; review r5: a Golem and a C2 at one pose give different
reports), `pose` its pivot, orientation and velocity in `frame`. It returns one report per **gear candidate** (above:
the environments of the cluster whose box meets one of the rays formed in their own frame; r6 took the contact set at
zero displacement, which can miss a seated deck, review r6, finding 3), in frame id order. A pose queried from the
parent frame and the same pose reframed into the deck's frame (by the reframe's rounding) give the same deck report.
Each report holds the environment's frame, the
candidate pose, per gear its rounded ray endpoints (`i128` mm), its first hit (object, triangle, `tᵢ`) or none,
`supported`, `Gᵢ` (or none), `in_contact` and `seated`; the mask; the nearest seated hit; and `stands`. A vehicle
with no gear, or with its gear not deployed, or a `frame` that is a ship frame (above), returns an empty list. The landing decision, T9 and T10, spawn check 4 and
restore's L2 call it; Part B's gate comparison and route witness are to compare this report at the flown pose. **The
touchdown speed**, which Part B reports, is defined here: the speed in the last Flying publication before the
touchdown tick (tick `k_t − 1`); T8 zeroes the published velocity, and stage 5 may already have removed its normal
part.

**The landing decision** (stage 5L, §10.3, for a Flying ship; review r5, findings 6 and 8; review r6, findings 7, 9
and 10). From the ship's `gear_query` at its end pose, considering only reports whose candidate does not climb
(`v′ · (M′ e_z) ≤ 0`, exact, on the **carried** velocity and attitude), F7 forms one **ranked candidate list** and
tries it in order (review r6, finding 7: r6 chose one winner and had no fallback when its commit failed, and its
settle took a minimum over an empty set when no in-contact gear gave a rest offset):
1. **Standing candidates first**: every environment where the ship stands, ranked by its nearest seated hit (smallest
   `tᵢ` over its seated gears), then the lowest frame id. **Commit condition**: when the environment does not bind the
   ship's frame, the reframe into it **with the candidate pose the report tested**, unchanged, commits (every reframe
   check: range, link, rate, the subtree depth of `World::may_move`, the epochs).
2. **Then settle candidates**: every environment where at least `min(n, 3)` gears are in contact, none is seated, and
   **at least one in-contact gear gives a rest offset** (an environment whose contact gears all have `Gᵢ` = none has no
   defined drop and is not a candidate), ranked by its drop `δ = minᵢ (1,000 tᵢ − Gᵢ)` µm over those gears (positive,
   since none is seated; at most `1,000 · maxᵢ Bᵢ`, below 2³¹ µm), then the lowest frame id. Its **settle pose** is the
   candidate pose moved by `rotate(M′, (0, 0, −3,600 δ))` s-units (§4's rest formula at the ship's own pose).
   **Commit conditions, all three**: F4's contact procedure (§5.1) commits the whole drop as a pure translation at
   zero rate over **the drop's own contact set** (§5.3's set from the candidate pose in that environment with `Δ` the
   drop vector, so its reach box is the drop's swept body box; review r6, finding 3), with no block and no hold;
   `gear_query` at the settle pose shows the ship standing in that environment (review r5, finding 8); and the reframe
   into that environment, when it does not bind the ship's frame, commits.
3. The first candidate whose conditions hold is taken: the ship takes its pose (the tested pose or the settle pose) in
   that environment's frame and touches down (T8). When no candidate's conditions hold, or the list is empty, the ship
   **stays Flying** and nothing changes in this step (Declared, §20); the next tick tries again.

**The committed pose is the ray-derived pose, not a snap to `rest(…)`** (review r6, finding 9). The hit distance `tᵢ` is
whole millimetres (row F7-3), so a settle lands the deciding gear within half a millimetre of its rest offset, not on
it: a foot 15.4 mm above a level deck reports `tᵢ` = 15 mm; with `Gᵢ` = 5 mm the drop is 10 mm and the foot ends 5.4 mm
above the deck, where `rest` (which measures from its own search ray) gives 5.0 mm. Both stand (the re-cast reports
5 mm, within the 9 mm seat). A settled pose on a pad's axis equals `rest(…)` exactly only when the arithmetic produces
it (the gear heights in whole millimetres along the axis); the tests assert the ray-derived pose and its report, and
equality only for such fixtures.

F4's own blocks can no longer pin a ship in band: on a level deck a gear 15 mm up that F4 stops at sample zero is
settled near its rest offset in the same tick. Overlapping environments cannot strand a ship either (r5's case:
feet 20 mm above A's floor and 5 mm above B's stand in B, which the ranking takes first in either frame id order; if
B's reframe is refused, A, next in the list as a settle candidate, is tried; and review r6's case, both standing with
B's seated hit nearer and B's reframe refused by the subtree depth, lands in A in its own frame). The settle and
the reframe are not evented; T8's `UC_LANDED` and the publication show the result. Velocity is left to T8, which zeroes
it. A ship whose gears are in contact only across two environments together stands in neither and stays Flying
(Declared).

**Landed ships** (T9, T10) are tested in their own frame's environment only: a touchdown makes the supporting
environment the ship's frame, and a Landed ship takes no membership step.

**Landed rule: the client's count, once settled.** A ship **touches down** when it stands. The count, at least
**min(n, 3)** gears in contact, is the client's (Sourced, `sub_142bd6b30`, `sub_14568a620`; the 3 is a client
constant). The seated gear and the settle are F7's (Declared): in the client the physics engine's springs carry a ship
whose gear is within reach down onto its target lengths; F7 has no force law. r3 froze a ship at the first tick its
count was met (up to 319–326 mm above the rest pose for the Golem); r4 waited for F4's contact to seat a gear, which
F4 does not promise; r5's settle could succeed without a seat; r6 commits a settle only when the settled ship stands.
A ship with `n = 0`, or with its gear not deployed, never lands; it can rest on its hull box under F4's contact,
flying.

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
- **stage 5L** (§10.3): T9 and T10 every tick;
- **stage 6**: none of the membership steps (§10.3 steps 1–2: its frame changes only after it lifts).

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
| T5 | Destroy | 1 | an applied `UC_DESTROY` of a ship | the row goes with the incarnation; a pad it occupies is vacated at stage 6 step 3 | the command's; `UC_PAD_VACATED` at stage 6 |
| T6 | Lift-off | 3L (after F6's 3q) | Landed, and its effective latched demand lifts | Flying; `pad`, `cleared`, `contacts` 0; `since ← k`; then stages 3–5 as any Flying ship, from zero velocity, with its stage-2 sample | `UC_LIFTED` (`subject` the pad it stood on, `request_id` 0; §9) |
| T7 | Stand | 3–5 | Landed after 3L | nothing: stages 3–5 skipped, velocity and rate 0, the model not stepped (stages 2 and 3q ran) | none (F6's 3q events are its own) |
| T8 | Touchdown | 5L | Flying, Ordinary, in a content frame (never a carried ship, §6.2), gear deployed, `n ≥ 1`, and the landing decision (§6.2) takes the first candidate of its ranked list whose commit conditions hold: its candidate pose (settled, for a settle candidate) **stands** there and does not climb (`v′ · (M′ e_z) ≤ 0`, exact, on the carried velocity and attitude), whatever its gravity walk (stage 5L is local, §10.3) | the ship reframed into the landing environment with the tested pose when that does not bind its frame (or the settle pose); Landed; `since ← k`; `contacts` ← the mask; velocity and rate 0 (**Declared**: the gear absorbs all motion); the latch cleared; `pad` ← the first usable pad (by ordinal) of the ship's frame whose volume contains its pivot (§3.2), else 0; `cleared` ← `pad ≠ 0` and the pad's holder is non-zero and equals the ship's pilot holder (§7); the occupancy claim follows at stage 6 step 4 (§7.4) | `UC_LANDED` (its fields, `subject` = the pad, in §9's table) |
| T9 | Contacts change | 5L | Landed, still stands | `contacts` ← the recomputed mask (a gear over an opened door drops out, a closed one adds it) | none (the publication shows `contacts`) |
| T10 | Support lost | 5L | Landed, no longer stands: fewer than `min(n, 3)` gears in contact, or none seated (a door opened under it, §8) | Flying; `pad`, `cleared`, `contacts` 0; `since ← k`; velocity and rate stay 0; it steps from the next tick | `UC_SUPPORT_LOST` (`subject` the pad it stood on; §9) |

- A ship lifted at T3 or T6 steps stages 3–5 in the same tick and may touch down again at T8 (`UC_LIFTED` then
  `UC_LANDED`): a scripted thrust that does not raise it, or an upward demand too weak against gravity. Its latch is then
  consumed, so it lifts again only on a newer demand (Declared, §20).
- A climbing ship never lands (`v · (M e_z) > 0`), so a lift-off is not undone by its own gear still being within reach.
- A descent with every gear within its band but none seated is settled at stage 5L (§6.2): if the drop to the
  rest offset commits (clear, standing afterwards, its reframe committed) it takes the ray-derived settle pose and lands
  in that tick; if no candidate commits it stays Flying (a hover holds it there, a
  descent retries the next tick). A Landed ship whose only seated gear loses its face (T10) flies again and is settled
  the same way.
- `UC_PAD_SPAWN` creates; it never replaces a ship (a requested id that is live is `DENIED`, §7.3).
- Every state a tick leaves satisfies §9's restore invariants; §17 PR 2 checkpoints and restores after each of T1–T10.

**Gravity while landed.** None is applied: the ship is supported (its stage-2 sample is still taken, for 3q and a
lift). **The flight model** is not stepped (its state is
unchanged; the reference model keeps none, the substitute model's counter does not advance). Trigger: a model whose
state should evolve on the ground (a later model's spool-down, D21).

**No speed limit on touchdown: Sourced** (the client found none). The route witness reports the touchdown speed beside
the client's `g_collision.vehicle.safeLandingSpeed` default of 18 m/s (`sub_142ec35a0`), as information only.

## 7. The Pad grant, spawn and occupancy (Part A, PR 2)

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
- **A bound session refuses it from callers** (`trusted_ok`, `UC_BAD_COMMAND`). The session submits it itself after
  each step, from **one read under the registrar's lock** (review r5, finding 2): the keys `Pad(id)` of every pad of
  its content go into the existing `registrar.advance(origin + K, read)` call beside the pilot-floor keys
  (`session.rs`), which advances the registrar and reads every key under one lock. r5 prescribed a separate
  `registrar.lease()` per pad, which uses `try_lock` and returns nothing under contention, so an expiry `advance` had
  just applied could be missed and a queued spawn would still see the old epoch; separate reads could also observe
  different seals. For each pad whose epoch advanced it queues a `UC_PAD_LEASE` system command (no lane, no receipt;
  one per pad, a newer replacing a queued older). A renewal keeps the epoch and submits nothing. An unbound session
  (offline, corpus) accepts `UC_PAD_LEASE` from its caller.
- **In the host** (`host.rs`): `is_system` becomes "kind `UC_PILOT` or `UC_PAD_LEASE`, `source_seq` and `request_id` zero";
  `Host::submit_pad` deduplicates by `(kind, entity)`, never by `entity` alone (a pad id and a ship id are disjoint
  lanes, §3.1, but the key states it); system commands stay outside the callers' `UC_QUEUE_CAPACITY`, at most
  `limits::LIVE` pilot and `PADS_MAX` (65,536, §15) pad commands per tick. Like `UC_PILOT`'s, each executed `UC_PAD_LEASE`
  emits one ordinary command event (`actor` 0, `request_id` 0) and no receipt: §9 counts them (review r1, finding 5).
- **Which registrar snapshot authorizes a tick, and where its transitions run** (review r4, finding 2). `submit_pilot`
  appends after every command admitted so far, so a spawn queued earlier for tick `K + 1` would run before the release,
  expiry or re-acquisition the registrar reported at the end of tick `K`, and pass against the old row. For pads: **the
  registrar state that the `advance` call after step `K` actually observed authorizes tick `K + 1`** (a shared
  registrar can already be ahead of `origin + K`; the seal is whichever that one locked read saw), and its `UC_PAD_LEASE`
  transitions run **first** in tick `K + 1`'s stage 1, in pad ordinal order, before every caller command due that tick,
  whenever those were admitted. `Host::submit_pad` places each at the head of the commands due at `K + 1` (after any
  pad transition already there); the log records that execution order, so a replay reproduces it. `UC_PILOT` keeps
  F4's ordering, unchanged. A spawn due at `K + 1` thus sees every lease change the registrar knew at the end of `K`.
- The lease's TTL and renewal are N5's adopted rows (600 ticks; the holder renews at 300 left). An expiry is a
  transition like a release (holder 0, the epoch advanced).

**The pad's canonical state**: `holder u64`, `epoch u64`, `occupant (ship u64, generation u32)` (zero when none),
initially all zero.

### 7.2 What the grant gates

- **Spawn** (§7.3): only for the pad's holder, fenced by its current lease epoch.
- **Ordinary creates never start on a pad** (review r6, finding 4). Without this, `UC_CREATE` at a level pad's integer
  rest pose in the pad's canonical frame would pass every r6 check, T1 would create the ship Flying, the landing step
  would land it in that tick and stage 6 would claim the pad, all with no fence and no spawn occupancy check, even over
  an existing occupant. So **no commanded placement puts a ship's pivot inside a pad volume, in whatever frame it is
  placed** (review r7, finding 3). F1 accepts any local `pos_mm` in a ship frame, so a create aboard a remote carrier
  can sit physically at a pad, and a reframe keeps a ship's physical pose. Since round 11 the test is **global and
  physical** (§3.5; review r10, the coordinator's structural cut, replacing rounds 8–10's carried-create and boarding
  conditions, whose codes 2–4 are withdrawn and never reused):
  - **`UC_CREATE` of a ship**, in any frame: after F1's create preconditions and the canonical-placement test (§3.3),
    the create's pivot is located (§3.5, through any carriers) into the frame of **every usable pad of the session**,
    in pad ordinal order, rotated into pad coordinates (`M_padᵀ`, F4's `rotate_t`), and tested against the pad's
    volume grown by `⌈e⌉ + 1` s-units per axis. Inside any one, or a carry that cannot establish clearance (§3.5) →
    `DENIED` with **`result = (16 << 32) | 1`, `IN_PAD_VOLUME`** (tag 16 is `UC_CREATE`'s command number; generation
    0; "inside, or not established outside").
  - **`UC_REFRAME` of a ship**, Landed or not, into any frame (content or ship): after F1's reframe checks and the
    canonical-placement test, the same global test runs on the **prospective committed pose**. That is the pivot the
    reframe would store in the destination frame (F4's carry, `World::relocate`'s arithmetic), located from there into
    every usable pad's frame. Inside a pad → `DENIED` with **`result = (18 << 32) | 1`, `IN_PAD_VOLUME`** (tag 18 is
    `UC_REFRAME`'s command number; the generation is the reframed entity's, as every reframe receipt's). The **only
    exemption** is a Landed ship's own pad, its `landing.pad`, which it already stands in legitimately (T3 lifts it
    before the reframe applies). Review r11, finding 1: r11 exempted Landed ships entirely and tested the pre-reframe
    position. F4's quantised carry can move a ship's physical position. A stationary carrier at `x = 10¹⁵ mm` with
    create orientation `[0, 0, 1, 2]`, boarded from `x = 0` and located back, puts the child at
    `x = −745,058.060386 mm`, so a ship standing on pad A could appear in pad B 745 m away. A refused reframe is T4: the
    ship stays Landed on A with both its membership and own-frame epochs unchanged (tested, §17).
    **The whole carried subtree is tested** (review r12, finding 1). `World::apply_commit` reparents the named ship's
    own frame to the destination, so every ship in its subtree (aboard it, at any depth) keeps its local pose and moves
    physically with the named ship's new pose (in the far-carrier fixture, a child 10 km above the boarding ship keeps
    its height under the Z-axis rotations and shifts 745 m horizontally with it).
    So the test locates the pivot of **the named ship and of every ship in its subtree** through the **prospective
    frame tree** (the named ship at its prospective pose in the destination, its own frame's parent the destination,
    every carried ship at its unchanged local pose under it) into every usable pad's frame, each grown by its own
    `⌈e⌉ + 1`. Any one inside a pad, or not established outside, refuses the reframe with tag 18 code 1 before anything
    commits. The own-pad exemption is confined to the Landed ship that owns it: pad `p` is skipped only for the
    pivot of the ship whose `landing.pad` is `p` (in Part A only the named ship can be Landed, since a carried ship
    never lands, §6.2). A carried ship inside the named ship's own pad volume therefore refuses the reframe (Declared,
    §20). Cost: `O((1 + N_subtree) × N_pads × 32)` carries.

  **Carried creates and boardings are covered by physical position** (re-checked for round 11). A child created
  aboard any carrier, remote, rotated, in Transit or left out of its cluster by a refused hand-back, is tested where
  it physically is, against every pad. A boarding or any other reframe is tested at the poses it would commit, for the
  named ship and every ship it carries, which can differ physically from the old ones only by F4's carry rounding
  (review r11, finding 1; review r12, finding 1), so a ship cannot reach a pad's volume by commands. A carried ship cannot land while carried
  (§6.2). It reaches a pad's deck only after a reframe out, which is refused inside a volume, or by flying in (its
  own motion or its carrier's), which is the flying touchdown below. No create or reframe can therefore put a ship on
  a pad unfenced. The carried-create proofs of rounds 8–10 (canonical carriers, `S`'s two-body term) are no longer
  needed.

  This holds in every session, bound or not. Pads are entered by a ship only through `UC_PAD_SPAWN` (fenced, with
  every rest and occupancy check) or by a **flying ship touching down** (uncleared unless its pilot holds the pad;
  provisional on owner question 3), the stage-6 canonicalization and F6's hand-back being flight, not commands. A
  body (walker) create is not a ship and is not tested. **No exception for a ship genuinely aboard a carrier standing
  on the pad**: no Phase 1 flow needs one. The route flies the Golem; F8's and the C2 scenarios carry walkers, not
  ships; and no prepared scenario creates a ship aboard a ship. A carried ship whose pivot lies in a pad volume
  therefore cannot be reframed out there. It leaves after its carrier has moved off, or after its own pivot is outside
  the volume (Declared, §20). **Fixtures re-checked**: with no reach condition on carried creates, the corpus `frames`
  case's ship 11 is legal again at its original `[200, 0, 0]` mm aboard ship 10 (§17), and `uc-rules/tests/world.rs`'s
  carried creates at offset 0 stay legal. Tested (§17): `UC_CREATE` and `UC_PAD_SPAWN` on one pad, the create refused
  with tag 16 code 1 and the spawn applied; the create over an existing occupant refused; a create just above the
  volume's `d_z` applied, descending and touching down uncleared. Then the carried cases, each refused with tag 16 code
  1 where it would sit in a pad volume: a child created 1 km off a remote carrier at the pad's rest pose; one aboard a
  carrier rotated 45° (review r10's corner); one aboard a carrier in Transit; one aboard a carrier just outside a
  body's sphere at a pad's offset deep inside it; and one aboard a carrier left in its route frame by a refused
  hand-back (review r9's case, the receipt pinned through a checkpoint). A child created aboard a carrier outside every
  volume, the carrier then flown until the child's pivot lies inside one, then reframed: refused with tag 18. A boarding
  by a ship hovering inside a pad volume: refused with tag 18. A genuine departure from a carrier parked on the pad:
  refused with tag 18 as declared, the ship staying aboard. A pad carry that cannot establish clearance (a forced
  refused carry): refused with code 1. Review r11's Landed reframe: a ship Landed on pad A boards review r11's far
  carrier (`x = 10¹⁵ mm`, orientation `[0, 0, 1, 2]`), with pad B placed around the prospective pivot 745 m away.
  The reframe is refused with tag 18 code 1, and the ship stays Landed on A with both frame epochs unchanged. The same
  reframe with no pad at the prospective pose applies (T3 lifts it), its own pad A exempt. Review r12's subtree
  variant: the same Landed ship carrying a child 10 km above it, pad B centred on the child's prospective pivot and
  initially clear, the boarding ship's own prospective pivot clear of B even grown by its carry bound: refused with tag
  18 code 1, the frame tree unchanged.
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
- **Execution: one ordered sequence** (stage 1, log order; review r5, finding 13: r5 ran F1's create preconditions
  first, so F1's own refusal of an invalid vehicle ordinal made code 2 unreachable, and the trap check needed a pose
  `rest` had not produced). The first failing step decides the receipt, the state unchanged; "F1" receipts are F1's
  refused create (`DENIED`, result 0, generation 0, WP-F1 §1), the coded ones `DENIED` with
  `result = (27 << 32) | code` and generation 0:
  1. the requested id: equal to a content resource id, or live → F1 (a tombstoned id is re-created at its generation
     plus one, WP-F1 §1);
  2. the pad: no pad has that id → 1 `UNKNOWN_PAD`;
  3. the vehicle: `content` not a vehicle ordinal → 2 `NOT_A_VEHICLE` (checked here, before F1's own ordinal test can
     see it);
  4. the pad usable → 3 `UNUSABLE_PAD`; the gear present and deployed → 4 `NO_GEAR`;
  5. the lease: the pad's stored `(holder, epoch)` is `(actor, pad_epoch)` → else 5 `NOT_HELD`; no occupant → else 6
     `OCCUPIED`;
  6. F1's remaining create preconditions for a ship in the pad's frame (depth, the frame allocator, the live limit,
     the mint cursor, and F8's ship-create capacity reservations when F8's PR 2 merged first: WP-F8 §2.4; review r4,
     finding 16) → F1;
  7. `rest`'s checks 1–5 (§4) → 7 `UNSUPPORTED`, 8 `RANGE`, 9 `OUTSIDE_VOLUME`, 10 `TOO_FEW_IN_CONTACT`,
     11 `OBSTRUCTED`;
  8. the rest pose a canonical placement in the pad's frame (§3.3) → 13 `NOT_CANONICAL`;
  9. the occupancy query (§4 check 6) → 12 `SHIP_IN_WAY`.

  When several fail, the earliest step's receipt is the one returned (tested in pairs: an invalid ordinal with an
  unknown pad gives 1; a live requested id with an unknown pad gives F1's refusal; an exhausted live limit with an
  unsupported rest gives F1's refusal).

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
| 12 | `SHIP_IN_WAY` | §4 check 6 (`spawn_check`; step 9) |
| 13 | `NOT_CANONICAL` | the rest pose is not a canonical placement in the pad's frame (§3.3; step 8; review r5) |

- **Applied** (§6.3 T2): a ship is created in the pad's frame at `rest(content, vehicle, pad, facing, apertures)` with
  the state's apertures at its execution, with F1's create fields, Landed (`pad` = this pad, its pivot inside the pad's
  volume by check 3, `cleared` = true, `contacts` = §6.2 at the rest pose, which check 4 has just computed and found to
  hold at least `min(n, 3)` gears, `since` = k), no pilot, and becomes the pad's occupant. The receipt is the create's
  (`APPLIED`, result its id). No `UC_LANDED` is emitted. Every check runs before anything is committed: a refusal at any
  code leaves the state unchanged. So every applied spawn satisfies L2 and O1 by construction, and §17 checkpoints and
  restores one at each boundary that passes (the pivot exactly at `d_z`, exactly on the plane).
- **The checkpoint validator** accepts tag 27 with codes 1–13 on a `DENIED` receipt, beside F6's tag 21 (an amendment of
  the receipt contract, WP-F1 and WP-F6 §13), **pinned by lane and generation** (review r4, finding 15; §9's restore).
- **The game** (F9) places a scenario's pad placements with it, under the pad's grant, and its ship identity under the
  requested id (§21).

### 7.4 Occupancy and vacating

**Occupancy is defined independently of the landed state** (review r1, finding 1). A pad's occupant is the ship that
took the pad and has not left its volume; whether that ship is still Landed does not matter. So a ship that lifts off
stays the occupant while it climbs through the volume, as does a ship that lost its support there.
- **Vacating** (stage 6, step 3, §10.3, after every pose and frame of the tick is final), for every pad with an occupant, in ordinal order: the occupancy ends when the
  occupant's incarnation is gone (destroyed or re-created), its frame is not the pad's, or its pivot is outside the
  pad's volume. Then `occupant ← 0` and event `UC_PAD_VACATED` (`subject` the pad; its fields in §9's table).
- **Claiming** (stage 6, step 4, after every pad has been vacated): every Landed ship (one that touched down this tick
  or stands from before) whose `pad` is non-zero and has no occupant becomes its occupant, in ship id order, without an
  event (a touchdown's `UC_LANDED` names the pad in its `subject`; a later claim shows in the `UcPad` array, a full
  baseline every publication). A spawn sets the occupant at
  stage 1 (T2). A ship that lands on an occupied pad records the pad and claims it once the occupant has left.
- **The occupancy invariants**, which every tick leaves and restore requires (§9): (O1) an occupant is a live
  **ship** incarnation (never a body: only T2 and claiming set occupants, and both name ships) **with deployed gear and
  at least one support** (T2 refuses `NO_GEAR` and T8 needs both, and both are fixed for an incarnation in Part A;
  review r11, finding 3), in the pad's frame, with its pivot inside the pad's volume, and the pad is usable; (O2) every Landed ship
  with `pad` = p ≠ 0 finds p occupied (by itself or by another ship). Vacating before claiming keeps both: step 3 leaves
  O1 and step 4 restores O2, and a Landed ship's pivot lies in its pad's volume (§9), so its claim satisfies O1.
- **The departure boundaries** (each checkpointed and restored in §17 PR 2): Landed occupant → lifted (Flying, `pad` 0,
  still the occupant) → climbing inside the volume (Flying occupant) → the pivot leaves the volume (Green Glade's gate
  pad: 32 m up) → `UC_PAD_VACATED` → the holder releases its lease → `UC_PAD_LEASE` with holder 0. The rules never release a
  registrar lease.
- **No ship-against-ship contact** (Declared): F4 left it to F7, and D22 gives it to AVBD (Phase 2). F7 refuses a spawn
  onto an occupied pad or into another ship's box (§4 check 5) and does nothing else between ships.

## 8. Hangar doors: content-frame apertures (Part A, PR 2)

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
| 4 | `DOORWAY_OCCUPIED` | an order (open or close) that would change the state, when the **doorway query** (below) finds a ship against the **destination** collision or cannot establish clearance for one (§3.5), or F8's door occupancy test finds the capsule of a walker whose F8 contact set holds the aperture's environment (below) |

- **Precedence** (review r3, finding 16): codes 1, 2 and 3 first, in that order (an order naming an unresolved or
  pad-carrying aperture is refused even when it would change nothing, since no order can act on it); then an order to
  the state the aperture is already in is `APPLIED` and changes nothing (before code 4: a no-op order never consults
  the doorway); then code 4.
- **The doorway query: stage-local, zero displacement, global** (review r3, finding 16; round 11's global scan, §3.5).
  r3 referred to the contact set, which is defined from the displacement stages 3–4 propose and does not exist at
  stage 1. The query reads the state the commands before it in log order left (two orders in one tick see each
  other's effect). It takes **every live ship of the session not in Transit** (Transit ships excluded, as in §4 check
  6: Declared, review r7, finding 2), carried or not, whatever its cluster, in id order. Each is located into the
  aperture's environment frame with its pose (§3.5, position and orientation, `e` with both parts). A ship is skipped
  when its pivot lies outside the environment's box grown per axis by `R + C + Q + 1 mm + ⌈e⌉` (its own reach, §5.1).
  For each remaining ship, every triangle of the aperture's **destination** collision (its closed triangles for a
  close, its open triangles for an open: review r4, finding 10, an initially closed door whose open panels swing into a
  parked hull) is evaluated against every box of its contact body at its located pose. The order is refused when one
  pair's computed `ĝ ≤ C + Q + ⌈e⌉` (or F4 holds the pair: no certain side), or when clearance cannot be established
  (§3.5: a refused carry, or a remaining ship whose `⌈e⌉` exceeds `E_lim` = 1 m, since F4's narrow phase is only
  meaningful within its error budget). A carried ship is located through its carriers' links like any other, so a
  door can close neither onto a ship aboard a parked carrier nor onto one that boarded a remote carrier while standing
  in the doorway (review r10, findings 1 and 2).
- **Walkers: F8's contact-set relation** (review r6, finding 10). r6 checked walkers "in that frame". An aboard walker
  also reaches its carrier's parent environment (WP-F8 §4.4, member 2), so a walker in a ship parked in the hangar can
  stand in the hangar's doorway. Code 4 therefore also fires when **F8's door occupancy test** (WP-F8 §6.2) finds a
  walker's capsule against the destination collision, for **every walker whose F8 contact set holds the aperture's
  environment section**: member 1 (a walker in the environment's frame) or member 2 (a walker in a ship frame whose
  parent is that frame). This is the same relation F8's walker sweep uses, so a walker that could be pushed by the
  door is one the order checks. Until F8's PR 2 merges there are no walkers and this clause is vacuous. The
  requirement on F8's implementation is listed in §10.3's interface note.
- **Instant: Declared.** The environment's door clips and timings are not in the pack (F8's `interior` section carries
  them for ships only), so an applied order switches the collision at once. Trigger: a ship or walker in a door's sweep
  while it moves; consequence: the door has no travel time (the close's occupancy check keeps it from closing onto a
  body).
- **No grant: Declared.** In one session nothing contends for a hangar door; a registrar `Door` resource for content
  apertures is Phase 2's (as F8 §6.1 for ship doors). The route opens the roof by order after its pad grant (§12).
- **Which aperture to open** is found from data, never by name: `landing::column_apertures` (§11.3) returns the
  apertures that block a path.

## 9. ABI v3.5, encoding 6, checkpoint v8 (Part A, PR 2)

**Capability** `UC_CAP_LANDING` = 524,288 (fixed, Deliverables) is a library capability: `uc_get_api` advertises it
when the library implements the three commands, the four events, the event record's `subject` (below) and the three
arrays. It selects nothing: a session negotiates no bits, and what a caller receives is chosen per `uc_read` call by
the read tier its `UcBuffers` and `UcPublication` prefixes select (`lib.rs`: the two prefixes must name the same tier,
else `UC_INVALID`; v3.1 adds the tombstones, v3.2 the motions and actuations, v3.3 the quantum array). F7's tier,
**`TIER_LANDING`**, is the one its PR 2 adds: tier 5 (v3.5), after WP-F8 PR 2's tier 4 (`docs/pu/allocations.md` §2).
Every new record carries its size and version (F1's extension rule).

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
1. one command event per executed command, the host's system commands (`UC_PILOT`, `UC_PAD_LEASE`) included, in log
   order (the tick's `UC_PAD_LEASE` transitions first, §7.1);
2. the stage-1 extra events in emission order: F6's quantum events and T3's `UC_LIFTED` (a command's `UC_LIFTED` before
   its own `QT_DEPARTED`);
3. F6's stage-3q events; then stage 3L's `UC_LIFTED` (T6), per ship in id order;
4. stage 5L (§10.3): `UC_LANDED` and `UC_SUPPORT_LOST` per ship in id order;
5. stage 6: F6's stage-6q events (Transit ships, id order), then `UC_PAD_VACATED` per pad in ordinal order (step 3).

**The event bound, re-derived from every source** (review r1, finding 5; WP-F6 §8.1's method):

| Source | At most per tick | Why |
|---|---:|---|
| Callers' commands | 128 | `UC_QUEUE_CAPACITY`, one event each (an expired thrust none) |
| Their stage-1 extra events | 2 × 128 | a quantum order at most 2 (F6); an Engage on a Landed ship `QT_DEPARTED` + `UC_LIFTED` = 2; a `UC_THRUST` or `UC_REFRAME` on one 1; `UC_PAD_SPAWN`, `UC_ENV_DOOR`, `UC_DESTROY` none |
| Registrar pilot transitions (system) | `limits::LIVE` = 65,536 | F6: one per ship, a command event each |
| Registrar pad transitions (system, `UC_PAD_LEASE`) | `PADS_MAX` = 65,536 | one per pad (§7.1), a command event each, no extras |
| F6's stages 3q and 6q | 2 × 65,536 | F6 |
| Stage 3L lift-offs | 65,536 | one per Landed ship |
| Stage 5L | 65,536 | T8 (a Flying ship) or T10 (a Landed one), never both |
| Stage 6 step 3 vacates | 65,536 | one per pad |

**`UC_EVENTS_PER_TICK_MAX` = 3 × `UC_QUEUE_CAPACITY` + 5 × `limits::LIVE` + 2 × `PADS_MAX` = 384 + 327,680 + 131,072 =
459,136** (r1 said 393,600, missing the `UC_PAD_LEASE` command events), published in the header; amends WP-F6 §8.1.
**Open against WP-F8 Part B** (`docs/pu/allocations.md`, open item 1): F8 §15.2 plans to keep 196,992 with one
registrar system command per live entity, a source this table does not have; the PR that merges second recomputes
from the registry's whole source table. The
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
  ship's gravity walk, §10.3); `pad` non-zero: a usable pad of the ship's frame whose volume contains its pivot (a
  touchdown takes the first such pad, a spawn names its own, so restore asks for containment, not for the first, and a
  spawn on the second of two overlapping pads restores); **`pad` zero only when no usable pad of the ship's frame
  contains its pivot** (review r8, finding 5: r8 accepted `pad = 0` whenever the ship stood, so a checkpoint of an
  uncleared touchdown with only `landing.pad` zeroed restored, and its next lift emitted `subject` 0. T2 always names
  a pad, T8 takes one whenever a usable volume holds the pivot, and a Landed ship does not move, so this is an
  end-of-tick invariant); `cleared` only with a pad; **an uncleared Landed ship names the first** (by ordinal) usable
  pad of its frame containing its pivot, since only T8 lands uncleared and T8 takes the first; **a cleared one names a
  pad whose epoch is non-zero**, since T2 needs the lease epoch (at least 1) and T8 needs a non-zero holder, and an
  epoch never decreases (review r9, finding 4: r9 restored an uncleared ship moved to the second of two overlapping
  occupied pads, changing its next lift's `subject`, and a `cleared` flag flipped on a pad that never had a holder).
  **A Landed ship naming a later containing pad** (not the first by ordinal) must be **cleared and that pad's
  occupant itself** (review r10, finding 4: r10 restored a cleared T8 touchdown moved to the second of two
  overlapping pads, whose epoch was non-zero because another ship held and occupied it). Only T2 puts a Landed ship
  on a later containing pad, T2 makes it the occupant, and a Landed ship stays the occupant while it stands there
  (§7.4: it neither moves nor leaves the frame). So a cleared spawn naming the second of two overlapping pads still
  restores. Its latched demand, evaluated as at tick `K`'s stage 3L, does not lift
  (T6 would have lifted it, and touchdown consumes an older latch).
- **Pads** (O1, O2, §7.4): ordinals in range; `epoch = 0 ⇒ holder = 0`; an occupant is a live **ship** (`Kind::Ship`,
  review r10, finding 5: a body standing inside the volume substituted for the occupant passed r10's checks, and
  vacating then kept the row and refused every later spawn `OCCUPIED`) with deployed gear and `n ≥ 1` (review r11,
  finding 3: a gearless ship flown into the volume and forged as the occupant passed r11's checks) incarnation of that
  generation, in the pad's frame, its pivot inside the volume, the pad usable (**Landed is not required**: a lifted or
  unsupported ship still inside the volume stays the occupant); every Landed ship with `pad` = p ≠ 0 finds p occupied; a
  sparse row equal to the initial row is refused (canonical encoding).
- **Frame apertures**: only an aperture that `UC_ENV_DOOR` could have changed (resolved, carrying no pad) may differ.
- **Resource ids and lanes** (review r4, finding 15; review r5, finding 3), checked against the admitted resource table
  before the checkpoint is installed: no live entity and no tombstone has a content resource id (the exclusion PR 2
  enforces at execution, §3.1, which a malformed checkpoint could otherwise undo). **Receipts are validated per lane
  kind and per refusal code**, as the union of what any command can leave there, since `UcReceipt` records no command
  kind (`records.rs`) and F1's refused create records generation 0 even for a requested id that is live
  (`world.rs`, `create`). Every F7 receipt has generation 0 except an applied spawn's (F1's create receipt):
  - a **pad** lane: `APPLIED` or `STALE`, result 0 (`UC_PAD_LEASE` from an unbound caller); `DENIED`, result 0 (any
    command F1 refuses for a non-entity id, a create or spawn requesting the id); `DENIED` with `(28 << 32) | 1`
    (`UC_ENV_DOOR` naming a pad: `UNKNOWN_APERTURE`);
  - a **frame-aperture** lane: `APPLIED`, result 0 (a door order); `DENIED` with `(28 << 32) | c`, `c` ∈ {2, 3, 4};
    `DENIED`, result 0 (F1's refusals, `UC_PAD_LEASE`'s unknown pad); never tag 28 with code 1;
  - **lane 0**: what F1 allows, tag 27 with `1 ≤ c ≤ 13` (a refused minted spawn), and tag 16 with code 1 (a minted
    `UC_CREATE` refused `IN_PAD_VOLUME`, §7.2; review r6, finding 4);
  - **any other lane** (an entity id or an unused id): what F1 and F6 allow, tag 27 with `1 ≤ c ≤ 13` (a refused
    requested spawn), tag 16 with code 1 (a requested create refused), and tag 28 with code 1 (a door
    order naming an id that is no aperture); never tag 28 with codes 2–4, never an applied door order;
  - tag 16 is never valid on a pad or frame-aperture lane (a create requesting a resource id is refused by F1 first,
    result 0), never with a code other than 1, and always with generation 0;
  - tag 18 (`UC_REFRAME` refused `IN_PAD_VOLUME`, §7.2; review r7, finding 3) only on an entity lane, code 1, with the
    entity's generation (non-zero) or that of a tombstoned incarnation, never on lane 0 or a resource lane;
  - **withdrawn codes**: tags 16 and 18 with codes 2–4 (rounds 8–10's `NOT_ABOARD`, `CARRIER_IN_TRANSIT`,
    `CARRIER_NOT_CANONICAL`, withdrawn in round 11 with the aboard rules, review r10) are refused everywhere and are
    never reused.
  F6's validator (`checkpoint.rs`, `terminal`) gains these cases and the lane's kind, which it can check now that
  restore has the content's resource table. r5 admitted tag 28 only on aperture lanes, so the receipt of a door order
  naming a pad id, which execution produces, could not be restored (finding 3). §17 round-trips every refusal through
  `uc_submit`, execution, checkpoint and restore.
- **No guard clause** (round 6): canonical placement (§3.3) is a precondition of commanded placements and the target of
  stage 6, not a state invariant (a Landed ship, which takes no membership step, or a ship whose crossing was refused,
  can legally sit outside its canonical frame), so restore checks nothing for it; r5's guard clause is withdrawn with
  the guards.
- **Tightness.** Each clause is met with equality by a reachable state, and §17 PR 2 restores one at each: a ship lifted
  inside its pad's volume (Flying occupant), one that lost support there, one Landed on an occupied pad (`pad` set, not
  the occupant), overlapping pad volumes with a spawn on the second, a Landed ship holding a horizontal latch.
- The golden bytes (`canonical_encoding_golden_bytes`) and the malformed set are written from this text.

## 10. Environment membership: entering and leaving environment frames (Part A, PR 2; moved from PR 3 in round 5)

Contact no longer depends on membership: §5.3's contact set holds every environment a ship can reach. Membership decides
the ship's **coordinates** (precision stays local to the environment it flies in), its **gravity** (a hangar's grid,
F5). Where it lands is the landing decision's (§6.2: any gear candidate of its cluster, the ship reframed into it).
F7 decides when a ship's frame becomes an environment frame, by its end state at stage 6, as F5 does for bodies. The
clusters, the admission and the carry error (§3.3) land in PR 2 with the contact set, and so, since round 5, do entry
and exit (Part A: Part B consumes them). Round 6 withdraws the support transfer (§6.2 lands a ship in whichever
environment supports it) and leaves body frames to F5 alone (review r5, finding 12). Round 7 expresses entry and exit
through `canonical_frame` (§3.3 (b)): §10.2's two tests are its steps 2 and 3, and stage 6 makes one reframe to its
result (§10.3).

### 10.1 Frames

- A **membership frame** is the root, a body frame, a frame with a grid, or a frame that binds an environment. A
  **placement frame** is any other content frame (the Lorville city; the star). An **environment frame** binds an
  environment section. **F7's entry and exit apply only to environment frames that are not body frames** (review r5,
  finding 12): F3 admits an environment bound to a body frame, and r5 let F7 exit a ship from it beyond the local box
  while F5 re-entered it by its sphere, tick after tick. A body frame's membership is F5's alone; its bound
  environment adds contact and landing geometry for its members and is never an F7 candidate.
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

### 10.2 Entry and exit (Declared)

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
- **A refused crossing** (range, link check, rate, depth, an exhausted epoch; §10.3) leaves the ship in its frame with
  every reachable environment still in its contact set, and is retried at the next tick's stage 6. Its consequences are
  bounded: a refused entry keeps the ship's coordinates and gravity those of `F` (it still lands in `E` by the landing
  decision, whose reframe is tried again); a refused exit keeps it in `E`'s coordinates. Neither loses contact within
  the cluster. (A refused reframe that would change the ship's **cluster**, into or out of a body's subtree, is §3.3
  (d)'s declared exception.)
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
  out or along, or holds). (A create or reframe at such a pose is refused since round 6: it is not canonical.)
- **Grids that are neither bodies nor environments are not crossed** (WP-F5 §2.5, "Bodies only"; F3 gives them no
  rule). A ship enters one only by placement (or by F6's arrival into it) and leaves it only when a body test above it
  says so: `canonical_frame` keeps it there (sticky) unless its pivot leaves the band of the body above it, or enters
  the sphere of a body of its cluster, and then takes it out directly (§3.3 (b), review r6, finding 1). Its grid's
  gravity follows that membership (F5 §3.1). Declared (§20).

### 10.3 Stage 5L and stage 6, in order

**Stage 5L, the landing step** (round 7; review r6, finding 10). It runs after every ship's stages 3–5 (F6's columns
as F6 states them) and **before WP-F8's lifts and walkers**. For each Flying Ordinary ship in a content frame (a
carried ship is skipped, §6.2) and each Landed ship, in
persistent-id order: the landing decision (§6.2: the ranked candidates, a settle, the reframe into the landing
environment, touchdown T8) for a Flying ship; contacts change (T9) or support lost (T10) for a Landed one. **Every
ship's pose for the tick is final after stage 5L.** From then on a ship's pose changes only by reframes, which move it
by the carry's rounding only, and by F6's arrivals and drop-outs. r6 ran the landing step inside stage 6, after
F8's walkers had read the ships' poses, so a walker could sweep against a ship that then settled onto it. F8's
arrival check counts only a ship that *joins* a walker's contact set, so it missed that same-member movement. With
stage 5L, F8's walkers read the settled pose, as WP-F8 §4.1 already states they read "ships' end-of-tick poses".

**Stage 6.** For each entity in persistent-id order, by F6's column: a Transit ship takes F6's stage 6q (an arrival or
a drop-out on its last tick), followed by the hand-back canonicalization of §3.3 (b). A Flying Ordinary ship takes:
1. **F5's crossings** (exits, then entries), as WP-F5 §2.5, unchanged;
2. **F7's canonicalization**: `C = canonical_frame(F, p, R)` (§3.3 (b)) at `q(k)` for its frame `F` and end position
   `p`; if `C ≠ F`, **one reframe** into `C`. This one step replaces r6's F7 exit and F7 entry. It also performs
   r7's new crossings: out of an environment-free descendant grid beyond its body's band (finding 1), and into a body's
   sphere from a frame other than its parent (r6's "F5's scope" exception).
   **A carried ship** (its frame a ship frame) takes no step 2: it stays in its carrier's frame until a reframe takes
   it out (round 10's stage-6 deboarding is withdrawn with the aboard invariant, review r10, findings 2 and 3; the
   occupancy and pad tests locate carried ships physically, §3.5).

Landed ships and F6's Settled ships skip steps 1–2 (§6.3). Bodies take F5's crossings only. Walkers take F8's own
relocation (below). Then, over all pads in ordinal order:
3. **vacating** (§7.4);

Then, for each Landed ship, in persistent-id order:
4. **claiming** (§7.4).

**Settle before vacating** (review r5, finding 1). r5 vacated before landing, so a Flying occupant still inside its
pad's volume could be settled onto a lower floor after the vacate test, its pivot now below the pad plane, while it
stayed the occupant: a publication that violates O1 and a checkpoint restore refuses. Now every pose and frame is
final before vacating looks at it (stage 5L, then steps 1–2); claiming comes last, so a ship touching down on a pad
its former occupant left in the same tick still claims it. PR 2 lands stage 5L and all four steps.

Each reframe is one ordinary reframe (F4's `carry`): the membership and own-frame epochs increment once; any denial
(range, link check, rate, depth, an exhausted epoch) refuses that step, keeps every step already committed, and the
next tick tries again (F5's policy; §10.2 states what a refusal leaves). An entity whose walk is `OutOfRange` skips
steps 1–2, as it skips F5's; **stage 5L runs whatever the walk** (review r3, finding 16): it reads only the ship's gear
candidates and pads, and a skip would leave a parked ship's mask stale when a door opened under it, which restore
(L2) rejects. Bodies and walkers are not moved by step 2.

**The crossing is not evented** (as F5's): the publication shows the frame and the membership epoch.

**The combined F7/F8 order: a Part A ↔ WP-F8 interface note** (review r6, finding 10). The F8 brief is not edited
here. Whichever of F7's and F8's PR 2 merges second implements this order and amends its own brief (§21). One tick:
1. stage 1, commands (F8's `UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`; F7's `UC_PAD_LEASE` first, `UC_PAD_SPAWN`,
   `UC_ENV_DOOR`; F6's quantum orders, a stage-1 abort canonicalized inside its command);
2. stage 2, the environment sample (F5, F6, F8 §5.1);
3. ships and bodies, stages 3q, 3L, 3–5 (F4–F6, F7's clamp at stage 4, F7's contact body and contact set at stage 5);
4. **stage 5L, F7's landing step** (above);
5. F8's lifts (WP-F8 §4.1 item 4);
6. F8's walkers, stages 3–5 (WP-F8 §4.1 item 5), reading every ship's pose after stage 5L;
7. stage 6: per entity F6's 6q with its hand-back, F5's crossings, F7's canonicalization; then F7's vacating and
   claiming; then F8's walker membership crossings, its sensors and deferred closes, its activation check and its
   arrival check (WP-F8 §4.1 item 6).

**What WP-F8's implementation must honour** (requirements on F8 stated by F7, tested in whichever PR 2 lands second):
- (i) walkers read ships after stage 5L. No F7 step after item 6 changes a ship's pose except by a reframe;
- (ii) F7's canonicalization reframes are stage-6 crossings in F8's sense. They run before F8's walker crossings, and
  a ship that a canonicalization brings into a walker's contact set (member 3: its new parent is the walker's frame or
  the walker's ship's parent) is counted by F8's arrival check, exactly as an F5 crossing is;
- (iii) content-frame apertures are F7's canonical state (§8, amending WP-F8 §6.2's "initial state"). F8's walkers read
  their current collision, and F8's door occupancy test is exposed for `UC_ENV_DOOR`'s code 4 over every walker whose
  contact set holds the aperture's environment (members 1 and 2; §8), at stage 1, in command order, against the
  destination collision;
- (iv) a ship that F8's prepared start or corpus places on a pad is spawned with `UC_PAD_SPAWN` under a lease (an
  unbound session leases by `UC_PAD_LEASE`), never created with `UC_CREATE` inside the pad's volume (§7.2), and its
  pose is `landing::rest` (§4).

Tested (§17 PR 2, when both have merged): a walker beside a ship that settles in its tick (the walker's sweep in that
tick tests the settled pose, compared with an independent sweep against it), and a walker aboard a ship parked in the
hangar reaching the hangar's door (a close refused with code 4).

## 11. The approach: corridor and terrain clearance (Part B, PR 3: reserved design, open items in §23)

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

## 12. The route: what is independent of the middle leg, and what each answer adds (Part B, PR 3: reserved design)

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

## 13. C2 clearance runs (Part B, PR 3: reserved design)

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

## 14. The contact gate's extension and route coverage (Part B, PR 3: reserved design)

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

## 15. Admission and bounds (Part A)

At session creation, besides §2 and §3:
- pads per bundle at most `PADS_MAX` = 65,536 (also §9's event bound); frame apertures per bundle at most 2²⁰ (the
  content state's encoding bound);
- a vehicle's gear at most 32; its gear boxes within F4's admission;
- environment boxes (an empty one has none, §3.3): F8's section extent bound (±2²⁵ mm) applies; every
  body's depth admission (§3.3: environments below it at least `S` inside its sphere, others farther than
  `r_B + h + S`); every static carry charge `S_W(F, E′)` over
  the box grown by `W = 2²² mm + R_max` ≤ 2²⁰ s-units; every environment box within ±2⁶² mm in every frame of its
  cluster; every body's boundary round trip `2 · maxₓ ε(X, B) ≤ h ÷ 2` (§3.3 (a′)) (Phase 1 restrictions, each met by
  the prepared data with a wide margin);
- a landing area's pad usable (F3's landing areas name pads; an unusable one refuses the bundle, since a route names
  it to be landed on).
Each cap's unit, reason, refusal and revisit trigger is a register row (§19 A, "Gear and length caps", "Pad and
aperture caps"; review r4, finding 18). The others are PR 1 admission changes, classified in §17 PR 1. The corridor's
own bounds (§11.3, Part B) refuse a plan, not a session.

## 16. Determinism (Part A; the corridor and brain rows are Part B)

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
beyond; `E_carry`'s two parts and the static charges; the depth admission's tests at opposite admitted extremes; the velocity clamp at its edge; the far rule's selection on the exterior; the contact set and a
non-member environment's blocking normal; `canonical_frame` on the route and on round 7's synthetic trees (hysteresis
edges, a sticky grid, a refused carry); corridor waypoints and margins on a synthetic body (seam, poles refused, an
antipode refused);
the landing corpus; the route witness (`-LandingRoute`) and the clearance report (`-Clearance`) on the prepared records.

### 16.1 Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F7-1 | a pad's basis (ppm) → quaternion: `f64`, Shepperd's method, then F4 row 8 | once per pad | F4 row 8 | usable bases only (§3.2) |
| F7-2 | a point in s-units → mm for a ray's start; a ray's end `start − round(B · u ÷ 10⁶)` per component | stages 1, 5L | half away, in `i128` mm | narrowed to `i32` only after the AABB of the rounded endpoints meets the environment's box (§6.2's early-out): then within ±(2²⁵ + 2²³) mm |
| F7-3 | a ray's hit distance `round(t × |travel|)` | stages 1, 5L | `libm::round` (existing) | ≤ the ray's length |
| F7-4 | an up axis in ppm from a quaternion's matrix: `round(10⁶ × numerator ÷ q·q)` | stages 1, 5L | half away | ≤ 10⁶ |
| F7-5 | a point carried into a pad's or an environment's frame | stages 1, 5L, 6 | F4 row 9 | F3's link bounds |
| F7-6 | corridor directions and spherical interpolation in `f64`, scaled and rounded to s-units; a piece's latitude-extremum test (§11.1) | planning | half away | positions admitted |
| F7-7 | the landing section's lengths: `f32` → mm | writer | F2's rule (half away from the widened `f64`) | ≤ 2²⁰ mm |
| F7-8 | the rest position `O + rotate(M, (0, 0, z*))`, `z*` in µm (× 3,600 s-units) | stage 1 | F4 row 6 | admitted range |
| F7-9 | a ship's start pose and motion carried into a non-member environment of its contact set | stage 5 | F4 row 9 per static link (F5's per-link error) | the cluster's link bounds |
| F7-10 | a non-member environment's blocking response normal rotated back into the ship's frame | stage 5 | F4's rotation rounding to ppm | ≤ 10⁶ per component |
| F7-11 | the rest offset `Gᵢ = ⌈⌈√(25 · 10⁶ · 2⁶⁰ · (n′·n′))⌉ ÷ (n′·m₃)⌉` µm, `m₃` the third column of F4's integer matrix | stage 1 | up, once, exact in 256-bit integers (`⌈⌈x⌉ ÷ D⌉ = ⌈x ÷ D⌉`) | radicand < 2¹⁹²; `n′·m₃ ≤ 0` refused |
| F7-12 | the carry error `E_carry = Σ (3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1 + ⌈R_s ÷ 2²⁶⌉ + 1)` s-units over the rotated links (§3.3), formed only for an environment that survived the rejection test; the static charge `S_W` at the corners of the box grown by `W` | stages 1, 5, 5L (asserted); admission | up (a bound, not a value) | ≤ `S_W` ≤ 2²⁰ s-units by admission; the queries grow by its ceiling, 1 mm |
| F7-13 | the velocity clamp: each component saturated to ±`V_c` (§3.3); the depth admission's tests, per-axis gaps then `u128` squares | stage 4; admission | saturation, exact | `V_c` = 1,006,632,960,000 v-units |
| F7-15 | `canonical_frame`'s carries: `p` up `F`'s chain (cached) and down to each tested candidate from its lowest common ancestor with `F`, link by link: the reframe's own path, its tested motion committed (§3.3 (b)); its tests exact (F5's sphere tests, §10.2's box tests) | stages 1, 6 (and 6q) | F4 row 9 per link, as `World::carry` | a refused down-carry: the candidate does not qualify; a refused up-carry: `Unestablished` |
| F7-16 | the ray narrow phase's plane dots `num = n_T · (v₀ − start)` and `den = n_T · d` (§4): `den = 0` skipped, `0 ≤ num ÷ den ≤ 1` decided exactly; containment by the scaled integer edge predicates `((b − a) × (den · (start − a) + num · d)) · n_T` against `sign(den)`; the closest hit by exact rational comparison; only the winner's ratio converted to binary64 | every ray | exact `i128` dots, 256-bit edge predicates and comparisons, then one conversion of each of `num`, `den` to `f64` and one division | normal components below 2⁵³, offset and travel components below 2²⁶; predicates below 2¹⁹⁰ |
| F7-17 | the acceptance bound `‖end − start‖² ≤ (3,600,000 · (⌈‖Δ‖₂⌉ + 1))²`, `⌈‖Δ‖₂⌉` from an integer square root (§5.2) | stage 5 | exact `i128`, the root rounded up to whole mm | components below 2⁴⁰ s-units under the clamp |
| F7-14 | the brain's targets, errors and gains (§12.2), converted to body axes | the witness (not state) | `f64` under §3, F4's `rotate_t` | demand integers |

## 17. Tests and exit checks

### PR 1 (Part A)

- **`uc-pack`:** the `landing` codec round trip; golden bytes for §2's wire layout (the synthetic system with
  `allowReverseDockingRequest` true, a command module present, two sprung gears and a springless gear of mass 12.5, and
  the empty system; findings r3-12, r4-6); the inventory's leaf table against the 137 exported records' union of
  leaves (archive); refusals (non-finite bits, lengths out of order, a gear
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
  computation; an unusable scaled pad and a reflected one in a synthetic section); environment boxes (§1's values;
  the empty section of `ucsim/tests/pack.rs` with an empty box, no admission check, and §3.3's membership cases; review
  r10, finding 6); the
  clusters (Lorville's hangar alone under Hurston; the exterior and the large hangar together); the depth admission (Hurston's
  `S` = 551,525 mm (≈ 551.5 m), its inner margin 998,988.8 m and its outer margin printed) and its refusals (a synthetic body whose
  environment lies one s-unit less than `S` inside its sphere, and one whose outside environment lies one s-unit less
  than `S` beyond `r_B + h`, each refused, and each at `S` admitted; review r5, cut 1; r6's finding-6 fixture, a pad
  just inside a sphere and a ship just outside it, moves to PR 2's global-scan cases, §3.5); the static carry charges `S_W` of every
  (frame, environment) pair of the route printed over the box grown by `W` (§3.3's values; the largest 146,134
  s-units) and a synthetic cluster whose intermediate placement frame's origin puts a charge one s-unit above 2²⁰
  refused (finding r3-9; review r6, finding 5); the cluster coordinate bound (a synthetic box at 2⁶² mm + 1 refused).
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
  apertures are refused; (vii) a body whose environments violate the depth admission `S`,
  (viii) a static carry charge `S_W` above 2²⁰ s-units, (ix) an environment box beyond ±2⁶² mm in a frame of its
  cluster and (x) a body whose boundary round trip `2 · maxₓ ε(X, B)` exceeds `h ÷ 2` (§3.3 (a′); review r8, finding 1)
  are refused (§3.3; none on the route: Hurston's round trip is 9.679 mm). Each of (vii)–(x) has a refusal fixture,
  review r7's and r8's rotated frame `A` among them.
  The vehicle sections' support points move to the sanitised target, a content change (`CHANGED_BY_F7_PR1`, none on
  the route). The corpus compared with the frozen witnesses: every case byte-equal, the changed content digests the
  only classified changes (`CHANGED_BY_F7_PR1`, content only); no receipt, event, encoding or `RULES_VERSION` changes.
  Minting and requested ids are untouched (PR 2).

### PR 2 (Part A)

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
  while a member of the first, in both frame id orders (blocked either way); a refused F7 entry (the canonicalization's reframe; exhausted epoch,
  forced) with the ship still blocked by the environment it failed to enter; a ship in a nested hangar blocked by the
  parent exterior's geometry beside the door; a non-member environment behind a rotated static link (the response
  normal rotated back); with only the own environment, byte-equal to §5.1's procedure. **Review r2's cases**: a slide
  that leaves the start-to-end AABB still finds its triangles (the reach box, finding 7); `E_carry` against an
  independent per-link computation for rotated links at `‖d‖` of 1 km and 100 km, never above the pair's admitted
  `S_W`, and the asserted cap never reached at the clamp's speed (finding 9; r6's `2¹⁹ + 135,072` withdrawn, review r6,
  finding 5). **Review r3's cases**: a
  long body (a 2²⁸ mm reach) whose path's rotated links share their origins, `E_carry`'s attitude part against an
  independent computation of the tip's error; a stationary ship near an environment behind an intermediate frame whose
  origin is 300 km away, refused at admission by the static bound, and the same at 50 km admitted with its charge
  equal to the independent value (finding 9); a carry refused by F4's range check leaving the environment out of the
  contact set (finding 6). **Round 6's cases (cut 1)**: the velocity clamp (a component at `V_c` + 1 v-unit after the
  velocity change saturated to `V_c` before the displacement; a reframe's carried component above `V_c` clamped at the
  next stage 4; Transit exempt); a ship outside a synthetic body's sphere at `V_c` towards an environment exactly `S`
  inside it, never meeting its geometry and entered by F5 at the tick its end position is inside; the refused F5 entry
  (exhausted epoch, forced) declared: the non-member does not feel the body's environment; canonical placement **as
  round 7 expects it** (review r6, finding 11: r6 expected a create at the pad in Hurston's frame to apply, although
  the pad lies inside the hangar's entry reach from Hurston, its approach parent): `UC_CREATE` at Lorville's pad
  position in the system frame, the star frame, Hurston's frame (`canonical_frame` is the hangar) and the city frame
  (a placement frame below a body), each `DENIED` with result 0; in the hangar's frame at the pad, canonical but inside
  the pad's volume, `DENIED` with tag 16 code 1 (§7.2); in the hangar's frame above the volume's `d_z` and inside the
  box, applied; in Hurston's frame at a point outside the hangar's entry reach (1 km above the box's top face along
  the pad's up), applied (the positive Hurston case); a reframe of a ship into the star frame inside Hurston's sphere
  (`DENIED`); F6's drop-out and stage-1 abort inside a body's sphere from its parent's frame (canonicalised in that
  tick, with restore at the tick and the next), with two approach directions; a body frame binding a small
  environment and a ship elsewhere inside its grid: no F7 exit, one membership epoch over 600 ticks (r5, finding 12).
- **Round 7's cases (review r6)**, each unbound and checkpointed and restored around the decisive tick:
  - *`canonical_frame`* (findings 1, 2): against an independent walk on synthetic trees: the route (every frame, the
    pad positions, both hysteresis edges of Hurston's band and of each hangar's box, exactly at the threshold and one
    s-unit beyond); a body `B` with an **environment-free descendant grid `G`** and a child body `C` of `B` beside it:
    a direct `UC_CREATE` in `G` at the physical position of an exterior pad beyond `B`'s exit band `DENIED` (result
    0), the same create within the band applied; a ship in `G` flying outward at `V_c`, reframed directly to `B`'s
    parent at the first tick its end position lies beyond `r_B + h` (one reframe, one membership increment, its
    gravity switching), and the same ship flying into `C`'s sphere entered into `C` in that tick; a ship in L1's
    frame flying into Hurston's sphere entered by the canonicalization (r6's "F5's scope" exception withdrawn); a
    refused up-carry (a position beyond the range at an ancestor) and a refused down-carry (a candidate that does not
    qualify);
  - *F6's hand-back* (finding 2): a ship in `B`, outside its quantum obstruction radius, engaging towards a destination
    whose common ancestor with it lies above `B`'s parent, then aborted at leg index 0: placed in `B` inside the abort
    command's execution, and a `UC_PAD_SPAWN` later in the same stage 1 on a pad of `B`'s cluster refused
    `SHIP_IN_WAY` because its occupancy query sees the ship (and a `UC_ENV_DOOR` close likewise refused code 4); a
    stage-6q drop-out from such a non-parent route frame placed in `B` in that tick; an arrival whose F6 frame is a
    placement frame below a body (r5's B-9 shape) placed in the body or its hangar; a refused hand-back
    reframe leaving the ship in the route frame (round 8's persistent and recoverable cases, below; review r7,
    finding 8: an exhausted epoch never recovers for that incarnation, so it cannot be the retry that commits);
  - *carry domain* (finding 5): a diagonal corner candidate (a pivot at the clamp's speed on all three axes, at the
    outer corner of a rotated environment's reach box) whose retained start and end lie inside the `W` domain, its
    `E_carry` against the independent value and below `S_W`; a distant rotated environment 1,000 km behind a general
    link rejected by the rejection test before any `E_carry` is formed (no assertion), at admission and at runtime; a
    settle drop of `B_max` beside a rotated sibling, inside the domain;
  - *gear candidates* (finding 3): review r6's fixture, a hull with one deployed foot 10 mm below the pivot
    (`R` = 11 mm), the pivot 18 mm above a level sibling deck, identity links, zero velocity: the deck is a gear
    candidate (its ray AABB meets the box though the zero-displacement contact box, 15 mm, does not), the foot seated
    at 8 mm, the same standing report from the parent frame and from the deck's frame, and the ship landing on the deck
    in that tick; the pre-cull never dropping a candidate (against the un-culled definition on random poses); a settle
    whose drop meets a triangle outside the start pose's contact box but inside the drop's swept box (not committed);
  - *ranked candidates* (finding 7): A and B both standing, B's seated hit nearer, B's reframe refused by the subtree
    depth (a carrier whose subtree would exceed 16): the ship lands in A in its own frame; a one-gear ship whose sole
    in-contact face gives no rest offset (`n′ · m₃′ ≤ 0`): no settle candidate, Flying, no arithmetic on an empty set;
    a standing candidate refused and a settle candidate after it committing;
  - *exact parallel test* (finding 8): the triangle `0`, `(133109, −72752, −250065)`, `(10084770, 5466777, −13110748)`
    mm and a ray from `0` along its first edge, with a second, supporting face farther along the ray: the first is
    skipped (exact `n_T · d = 0`, where binary64 gives 64) and the second is the hit, in `sweep`, the rest search,
    gear contact and the gate's rules side;
  - *settle pose* (finding 9): a level pad, one foot 15.4 mm above the deck on the pad's axis: `tᵢ` = 15 mm, the drop
    10 mm, the committed pose 5.4 mm above (not `rest`'s 5.0 mm), its `gear_query` report (`tᵢ` = 5 mm, seated,
    standing) asserted; a fixture with whole-millimetre heights where the settled pose equals `rest(…)` exactly;
  - *combined order with F8* (finding 10, when F8's PR 2 has merged): §10.3's interface note's two cases;
  - *create on a pad* (finding 4): `UC_CREATE` and `UC_PAD_SPAWN` on one pad in a bound session (*bound*, with its
    paired unbound case), the create refused with tag 16 code 1 and the spawn applied under the lease; a create over an
    existing occupant refused the same way; a create just above the volume, flown down, touching down uncleared and
    claiming once the occupant has left; review r7's remote-carrier cases and the declared refusal of a departure
    from a carrier parked on the pad (§7.2, tags 16 and 18); tag 16's receipts round-tripped through checkpoint and restore on lane 0 and
    on a requested id with code 1, and refused on a pad lane and with code 5 on lane 0; tag 18's on an entity lane with
    code 1, and refused on lane 0, on a pad lane and with code 5 on an entity lane; the withdrawn codes 2–4 of both
    tags appear only in the malformed set, never as round trips (review r11, finding 6). Code 5 is an unknown code
    outside the withdrawn range, on an otherwise legal lane (review r12, finding 4: brief revision r12 had dropped
    tag 16's code-5 case).
- **Round 8's cases (review r7)**, each unbound, checkpointed and restored around the decisive tick:
  - *one path* (finding 1): the walk's tested position equals, bit for bit, the position the commit stores, for every
    route candidate and for an admitted rotated synthetic tree. Review r7's frame `A` (quaternion
    `[0, 0, 480191942, 960383884]`, a child body at `x = 10¹⁵ mm`, a 2,000 km grid) is **refused at admission** by
    round 9's (a′), and so is review r8's two-tick variant (`A` with a small environment box at its origin). Both
    become admission refusal tests;
  - *round trips at body boundaries* (review r8, finding 1): `ε(X, B)` against an independent per-link computation on
    the route (Hurston: 17,421,469 s-units per direction, a 9.679 mm round trip and a 490.321 mm margin, the static links exact) and on a synthetic tree with a general link
    one s-unit inside and one s-unit outside `2 ε ≤ h ÷ 2` (admitted, refused); on an admitted tree with a rotated
    static frame above a body, review r8's two-tick outward flight (an exit by F5, an F7 exit of the environment
    frame in the same stage 6, then 100 m more outward) staying outside: exactly two membership increments, both on
    the exit tick, none on the next; checkpointed and restored at each tick;
  - *Transit excluded* (finding 2): a ship hovering at a pad's rest pose engages, and a `UC_PAD_SPAWN` on that pad later
    in the same stage 1 applies (declared: the Transit ship is not scanned); a `UC_ENV_DOOR` close whose closed panels
    meet the engaged ship applies likewise; the pad's occupant engaging, then a spawn on its pad, refused `OCCUPIED`;
    each checkpointed at the tick after; and review r8's cases (finding 6), through publication, checkpoint and restore:
    a slow drive (`D = E = 1 mm/s`) still inside the spawn region after 600 Transit ticks while a spawn beside it
    applies, and an Engage, a spawn and an index-0 abort in one stage 1, the aborted ship canonicalized back into the
    pad's cluster overlapping the new occupant, then touching down on the occupied pad and claiming it after the
    occupant leaves;
  - *incomplete walk* (finding 4): review r7's leaf placement frame below a body with a positive translation and the
    create's local X at `i64::MAX` mm: `canonical_frame` is `Unestablished` and the create `DENIED`; a ship whose
    up-carry fails at a stage 6 keeps its frame (no increment), and is canonicalized once the carry succeeds; a ship
    with an `OutOfRange` gravity walk skipping the canonicalization; an F6 hand-back whose walk is `Unestablished`
    leaving the ship in the route frame;
  - *exact plane dots* (finding 5): review r7's triangle `0`, `(200001, 200000, 300031)`, `(200002, 200001, 20000000)` mm
    and the ray from `−d` to `d`, `d = (200001, 200000, 300032)`: the exact numerator and denominator are 1 and 2, the
    hit at `t = ½` on vertex zero is found (both binary64 dots evaluate to zero), next to round 6's exactly parallel
    triangle;
  - *acceptance bound* (finding 6; tested directly, review r8, finding 8: r8's "many equal-component normals" could not
    fire, since after the first projection against `(1, 1, 1)` the remainder has a non-negative dot with it and `project`
    skips every later copy): the check itself, on an end pivot at exactly `D` from the start (accepted) and one s-unit
    beyond (refused), along an axis and along a diagonal; the **first-pass hold** and the **later-slide fallback**
    each driven through a test-only seam (`#[cfg(test)]`) that supplies an over-bound projection result to the pass
    (the first pass holds at its start pose; a second slide ends the tick at the first slide's accepted pose), each
    checkpointed and restored; `(−1, 0, 0)` s-units against an equal-component normal giving `(0, 1, 1)`, accepted
    within the reserve; the firing count zero over F4's and F5's corpus;
  - *refused hand-back* (finding 8): **persistent**, an exhausted membership epoch (forced): the hand-back and every
    later stage 6 refused, the frame and both epochs unchanged over 600 ticks; **recoverable**, a subtree-depth
    refusal (a carrier whose carried descendants would exceed 16 in the canonical frame), then the limiting descendant
    destroyed: the next stage 6 commits the canonicalization with one increment;
  - *empty body* (finding 9): a vehicle with no `Hull` triangles and no landing system: created, crossing an
    environment's entry threshold at its pivot (`R` = 0), no contact pairs, never landing, its spawn refused
    `NO_GEAR`, and restored; a bundle whose ships all have empty bodies, `R_max` = `B_max` = 0 in `S` and `W`.
- **Round 9's cases (review r8)**, each unbound, checkpointed and restored around the decisive tick (finding 1's are
  listed above with round 8's *one path*; finding 6's with *Transit excluded*; finding 8's with *acceptance bound*):
  - *carried creates* (finding 2): the cases of §7.2, all refused with code 1 by round 11's global pad test (review r8's
    cross-cluster carrier among them);
  - *carried ships never land* (finding 3): a carrier flown until its child's feet stand over a pad deck, on the tick
    the child's commanded departure is refused (tag 18): **after stage 5L** the child is still in the carrier's frame,
    Flying, with no `UC_LANDED` and `gear_query` empty; the same with the carrier in Transit (the child Ordinary, riding
    along, WP-F6 §7.3);
  - *exact containment* (finding 4): review r8's triangle `(0, −1, 0)`, `(10, −1, 0)`, `(0, 1, 0)` mm and the ray
    `(−1, 0, 1) → (48, 0, −48)`, hit on the `x = 0` edge at `t = 1/49`, in both windings, and with a second face behind
    the first (the first is the hit); a one-gear ship standing on that edge in the rest search and in gear contact;
  - *pad identity on restore* (finding 5): the one-field mutation in the malformed set (§17, "Encoding 6 and
    restore"), and a spawn on the second of two overlapping pads restored.
- **Round 10's cases (review r9)**, each unbound, checkpointed and restored around the decisive tick (finding 1's and
  2's are listed with §4 check 6 and §7.2):
  - *carried ships in occupancy* (finding 1, as round 11 answers it, §3.5; expectations corrected by review r11,
    finding 5): a Flying ship hovering at a pad's spawn pose, its pivot inside the pad's volume (rest check 3), tries to
    board a remote carrier in another cluster. The boarding is refused with tag 18 code 1 (§7.2), and a later spawn on
    that pad is refused `SHIP_IN_WAY` by the ship still hovering there. The positive carried case boards a carrier
    outside every pad volume (applied), then flies the child inside its carrier's frame onto the spawn pose: the next
    spawn is refused `SHIP_IN_WAY` because the global scan locates the child where it physically is. A door close
    refused against a ship aboard a parked carrier, and against one that boarded a remote carrier while standing in the
    doorway; review r10's rotated carrier and reparented subtree (§4 check 6, in both persistent-id orders);
  - *the refused hand-back and a carried create* (finding 2): the index-0 abort refused by the subtree depth, then a
    child created at offset 0 aboard that carrier in the same stage 1 over a body cluster's pad: tag 16 code 1 by the
    global pad test, the receipt pinned through a checkpoint and restore;
  - *entry from a placement frame* (finding 3): the identity tree `root → P → E` (no bodies, `P` a placement frame,
    `E` a hangar with a grid): a ship created in `P` outside `E`'s entry box (canonical, `P` sticky) flown in, entered
    into `E` at the stage 6 of the tick its pivot reaches `E`'s box `± R`, one membership increment, and its next
    stage-2 sample `E`'s grid gravity;
  - *named pads on restore* (finding 4): an uncleared Landed ship's `pad` changed from the first to the second of two
    overlapping occupied pads (refused); `cleared` set on an uncleared touchdown whose pad's epoch is 0 (refused); the
    cleared spawn naming the second overlapping pad (restored).
- **Round 11's cases (review r10; the global scans of §3.5)**, each unbound, checkpointed and restored around the
  decisive tick:
  - *`locate`*: its position and bound `e` against an independent per-link computation on the route (the gate pad into
    Lorville's hangar frame, 2.535427 m at spin label 0 and 4.337225 m at spin label 1; Lorville's pad into the gate
    pad's frame, 2.771662 m and 2.773969 m), each with §3.5's exact integer per-link charges pinned in both directions
    (the station's and city's general links charged at both labels, Hurston's link at label 1 only, the hangar's half
    turn never; review r12, finding 3), the gate pad into the large hangar (14,821 s-units, 0.004 mm), and through a
    rotated ship link;
  - *the three outcomes*: a candidate at exactly the grown region's boundary (in the way) and one s-unit outside
    (clear); a ship at Green Glade while a spawn and a door order run at Lorville (clear despite `e` > 1 m); a forced
    refused carry (cannot establish: the spawn refused `SHIP_IN_WAY`, the door order `DOORWAY_OCCUPIED`, a create
    `IN_PAD_VOLUME`); an in-the-way verdict with `⌈e⌉` > `E_lim` on a synthetic far-rotated tree (reported as cannot
    establish);
  - *carried and cross-cluster cases*: review r6's pad just inside a sphere with a ship just outside it (`SHIP_IN_WAY`
    by the global scan); review r10's rotated carrier (`R_c` = 100 m, 45° yaw, child at local `(100, 100, 0)` m) and its
    reparented subtree (a carrier at 9 m boarding an outer carrier, its child 9 m ahead), each refusing a spawn and a
    door close at the child, in both persistent-id orders; the withdrawn codes 2–4 of tags 16 and 18 refused by the
    validator;
  - *pads on restore* (findings 4, 5): a cleared T8 touchdown on the first of two overlapping pads, moved to the second
    (occupied by another ship, non-zero epoch): refused, since a later containing pad needs the ship to be cleared and
    the occupant itself; the genuine spawn on the second pad restored; a body standing inside a pad volume
    substituted for the occupant: refused (not a ship), beside a valid Flying occupant restored;
  - *empty environment* (finding 6): §3.3's cases on `ucsim/tests/pack.rs`'s empty section, and (review r11, finding
    7) the body-bound case.
- **Round 12's cases (review r11)**, each unbound, checkpointed and restored around the decisive tick: the Landed
  reframe of §7.2 (refused, the ship Landed on A with both epochs unchanged; the pad-free variant applied); the
  synthetic route's look-through entry (`landing-crossing`, §17's frozen-baseline list), and its hysteresis: a ship in
  the hangar inside its band but outside its entry box kept there by the exit threshold while the station does not
  qualify; review r11's corrected remote-boarding expectations (*carried ships in occupancy*, above); the forged
  gearless occupant (malformed set); `locate`'s witnesses at spin labels 0 and 1 (corrected by round 13, below).
- **Round 13's cases (review r12)**, each unbound, checkpointed and restored around the decisive tick:
  - *a reframe carrying a subtree* (finding 1, §7.2): review r11's far carrier (`x = 10¹⁵ mm`, orientation
    `[0, 0, 1, 2]`), boarded by a ship Landed on pad A that carries a child 10 km above it, pad B centred on the child's
    prospective pivot and initially clear (no pivot in it). The boarding ship's own prospective pivot clears B even
    grown by its carry bound (about 1.956 km). The reframe is refused with tag 18 code 1, and the frame tree is unchanged
    (the ship's own frame's parent and epoch, its membership, the child's frame and pose), the ship staying Landed on A;
    the same reframe with B moved off the child's prospective pivot applies;
  - *grid stickiness and the no-match step* (finding 2, §3.3 (b) steps 2 and 4): on the synthetic route, a ship in the
    hangar inside its exit band but outside its entry box, the station not qualifying, stays in the hangar (no
    increment); the same ship one s-unit beyond the hangar's exit threshold, the station still missing, is reframed by
    stage 6 directly to L1 with one membership increment;
  - *`locate` at spin label 1* (finding 3): §3.5's table, every charge and both totals, against the independent
    per-link computation (above);
  - *receipt code 5* (finding 4): tag 16 with code 5 on lane 0 and tag 18 with code 5 on an entity lane, each lane
    otherwise legal: refused (malformed set).
- **The frozen baselines, by projection** (review r4, finding 16; review r5, finding 14; WP-F6 §12's method). Encoding 6
  adds 24 bytes per ship and a fifth part, so byte equality with F4's, F5's and F6's frozen witnesses is stated through
  a **test-only encoding-5 projection** (`uc_rules::encoding::project_v5` — `project_v4` in the F7-first column —
  `#[cfg(any(test, feature = "rebaseline"))]`) that writes the previous encoding without the landing rows and the
  content part. **Unchanged cases** (every frozen case not listed below): the projection asserts every ship's landing
  row is the created one (Flying, every field zero, `since` its creation tick) and the content part empty, and the
  projected hash equals the frozen one. **Changed cases** are listed by name in `CHANGED_BY_F7`, each with its reason
  (the gear contact body and touchdown; the settle; the velocity clamp; F6's canonicalised drop-out or abort) and an
  **explicit expected witness** written by PR 2 and reviewed with it: the frozen hash is not compared, the default-row
  assertion is not applied, and the new witness (its encoding-6 hashes and its landing events) is compared instead.
  Expected members: F4's contact cases whose vehicle has deployed gear (they stop on their gear, §5.1, and may touch
  down), any case with a velocity component beyond `V_c`, F6's cases that drop out or abort inside a body's sphere
  from a frame other than the body (canonicalised at once), and **every case that places a ship where round 7 refuses
  it** (review r6, finding 11). Those are not deleted: each keeps its coverage with a legal placement, and the refusal
  is asserted separately in a new case `canonical-refusals` (`NEW_IN_F7`). Known members, checked against the actual
  bundles (review r7, finding 7). The World bundle that `Script::on_world` loads is `toy.rs`'s `generate_world`:
  the toy bundle, the glider and `uc-pack/fixtures/body.json`'s world section, **in which no frame binds an
  environment**. Its hangar frame is a gravity grid below the body, an environment-free descendant grid that
  `canonical_frame` keeps (sticky), with no pad. The 30 × 30 × 10 m pad belongs to the separate **route** bundle
  (`toy.rs`'s `hangar()`, `route.json`'s `env/hangar.socpak`). r7 had placed that pad in the World bundle.
  - `hover-body` (`scripts.rs`): its ship in the city frame (`ship(CITY, …)`) is refused (a placement frame below a
    body). It is created instead in the body frame at the same physical pose (the city's link applied once by the
    script), which keeps the gravity coverage (the city has no grid, so its gravity is the body's). Its body-frame
    ships are canonical (the World bundle has no environment to enter) and unchanged;
  - `body-spin`: its ship (entity 4) in the city frame is refused likewise and moves to the body frame at the same
    pose, flying the same demand. Its command reframes to the star and back to the city are now `DENIED`: inside the
    body's sphere a ship already in its canonical frame has no other canonical frame. The script keeps them and
    asserts the two denials. Its body entities (`body(…)`, not ships) are unaffected;
  - **`hover-grid` is unchanged**: its ships are created in the World hangar's grid frame, which has no pad and no
    environment, at canonical placements (the grid sticky, within the body's band). It stays an unchanged witness;
  - a **new route-bundle case `landing-crossing`** (`NEW_IN_F7`, `Script::on_route`, whose hangar binds the pad)
    carries the coverage r7 assigned to the World bundle. A ship created in **L1's frame** (its approach frame: the
    station's box ends at `x = 1 m` and the hangar lies 100 m beyond it) is flown, under the same full maximum-mode
    demand as `body-spin`, towards the hangar deck. It is entered **into the hangar directly from L1**, looking through
    the non-qualifying station (§3.3 (b) step 3, review r11, finding 2). The case pins the approach frame, the entry
    tick (the first whose end pivot lies within the hangar's box `± R`) and one membership increment, so the flight
    model steps across an F7 canonicalization at stage 6. The pad-top creates are made in L1 at the physical position
    of the pad's top face: the hangar's geometry ends at `z = 1 m` and pad corners no longer extend its box, so a
    create in the hangar frame 10 m up would not be canonical. A create at the top face (`d_z` = 10 m above the pad
    origin, the volume closed) is refused `IN_PAD_VOLUME` by the global pad test. The same create 1 mm above applies,
    and both receipts are pinned;
  - **the Toy bundle** (review r8, finding 7; `Script::new` selects `Pack::Toy`). Its worldless fallback binds
    `platform.json` to content frame 1 at the root origin. The platform's triangles span x ±1,000 mm, y −1,000 to
    1,500 mm (the shutter's open endpoint), z 0 to 1,000 mm, and it already carries a usable pad, `bay`, 2,000 × 2,000 ×
    2,000 mm at the origin. A ship created in the root frame within that box plus its reach has `canonical_frame` =
    frame 1 (its approach parent is the root), so the create is refused. A ship created in frame 1 inside `bay`'s volume
    is refused `IN_PAD_VOLUME`. Classified case by case:
    - **authority and flight-model cases** whose subject ship sits at or near the root origin: `ordering`, `seat`,
      `pilot`, `modes`, `turn`, `creep`, `identity`, and `frames`' ships 10, 30 and 40. Every entity of the case,
      bodies included, moves by **`+1,000,000` mm along X**, clear of the platform's box plus the toy vehicle's reach
      (asserted by the test). Relative geometry is unchanged, so `pilot`'s handoff, delayed copies and stale-epoch
      coverage, `seat`'s incarnation fences, `ordering`'s command order and the flight cases' motions are preserved
      exactly. `frames`' range-limit entities at `i64::MIN + 10` and `i64::MAX − 1` mm are already far from the
      platform and stay. `frames`' nested ship 11 stays at its original `[200, 0, 0]` mm aboard ship 10 (review r10,
      finding 7: round 10 moved it to 150 mm for the reach rule, and that rule's twin on boardings denied ship 10's
      tick-7 reframe into ship 30, about 6.32 m away, before the child's reframe ran). With round 11's cut, neither a
      carried create nor a boarding has a reach condition. So, verified against `scripts.rs`, the original placement
      works again, and the parent-then-child reframes at tick 7 (10 into 30's frame, then 20 to the root) are both
      applied. The case asserts both applied receipts and the resulting frame tree. They are far from `bay`, so the
      global pad test passes. `rotating`'s ship at `[5,000, 0, 0]` mm is checked: it moves with its
      bodies only if it falls within the platform's entry reach;
    - **the shutter cases** `contact`, `contact-turn` and `contact-overlap` create ships in frame 1 at
      `[300, −600, 3,000]` (outside `bay`, legal), `[0, 0, 1,500]`, `[−110, 0, 500]` and `[50, 0, 500]` mm (inside `bay`:
      refused). Moving them would change the shutter geometry they exist to test: the turn beside the plane `x = 0` and
      the initial intersection straddling it. So these three cases run on a **test-only Toy variant**, `Pack::ToyBare`:
      the same bundle with the platform's `bay` pose removed, the same triangles and frame. Their placements, turn and
      initial intersection stay bit-for-bit where they were. Only their gear contact and landing are new (`CHANGED_BY_F7`,
      as for every F4 contact case with deployed gear). **One exception, `contact`'s first ship** (review r9, finding
      5). Without `bay` the box's top is the shutter's highest vertex, 1,000 mm. With the toy hull's 183 mm reach and the
      1 m band, a ship stays in frame 1 only up to 2,183 mm, so the create at 3,000 mm in frame 1 is not canonical. It
      is created instead **in the root at the same physical pose and velocity**: frame 1 sits at the root origin with
      the identity link, so the pose is `[300, −600, 3,000]` mm and `[0, 0, −20,000]` mm/s unchanged. The case asserts
      its create receipt (`APPLIED`), its entry into frame 1 at the stage 6 of the tick its pivot reaches 1,183 mm (one
      membership increment) and its deck contact. Its later pilot demand runs as before. The other shutter subjects
      stay in frame 1;
    - `coast`, `thrust` and `admission` create bodies only and are unchanged.

    `uc-rules`' own tests (`tests/*.rs`) are audited the same way by PR 2. Each create or reframe refused under rounds
    7–10's rules is moved clear or listed.
  - any route-bundle case (`quantum_cases.rs`) or F8 case that creates a ship inside the route hangar's pad volume.
    These switch to `UC_PAD_SPAWN` under an unbound `UC_PAD_LEASE`, or to a create above the volume.

  PR 2 runs `canonical_frame` and the pad-volume test over every create and reframe of the frozen scripts and lists
  each refusal it finds. Any refusal not listed here, and any other change, is a finding, reviewed before the PR
  merges. `NEW_IN_F7` lists the landing corpus cases.
- **The far rule:** F4's and F5's corpus equal under the projection but for the classified changes; the exterior's selection against a full scan on
  random poses (the same outcome on every pose where no excluded triangle's computed separation is below `C + Q`, and
  the full scan's outcome otherwise reported).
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
  newer demand); swapped ids. **Review r3's cases, as round 6 expects them** (review r5, finding 14): a slow descent onto
  a level Golem deck: at the first tick its three gears are within their bands (319 and 326 mm up) the settle commits
  and the ship lands in that tick on the ray-derived settle pose, asserted against an independent computation from
  the reported `tᵢ` (equal to `rest(…)` only where the fixture's gear heights are whole millimetres; review r6,
  finding 9), checkpointed and restored on the tick before and at it (finding 3); a hover over a deck with a lip under one foot that blocks the
  drop, every gear in band and none seated, staying Flying for 600 ticks (the settle refused each tick); a clear level
  hover with every gear in band landing on its first tick (r5's "Flying for 600 ticks" expectation withdrawn: the
  settle lands it); T10 by the loss of the only seated gear, then settling and landing again;
  a ship landed in Cooldown and parked through `cooldown_end` (exactly one `UC_QT_READY` at that tick, restore
  accepted after it), a spool advancing while parked, and a lift-off under Hurston's gravity whose first flying tick
  uses the stage-2 sample (equal to an independent stage-2 computation; finding 4). **After every transition**,
  checkpoint and restore restore-equal, the next tick equal.
- **The grant** (`tests/pad_grant.rs`, and `ucsim` through the C ABI with the test registrar): `UC_PAD_LEASE` applied, stale,
  unknown; a bound session refusing it from callers and submitting the registrar's transitions itself (claim, renewal
  with no transition, release, expiry); `Host::submit_pad` and `submit_pilot` deduplicating by `(kind, entity)`; spawn:
  every code 1–13 with the state unchanged, the tagged receipts recovered through a checkpoint; a requested id equal to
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
  when too few remain), also with the ship's gravity walk `OutOfRange` (stage 5L still runs), each followed by a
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
  Landed ship whose pad does not contain its pivot, review r8's one-field mutation (a reachable uncleared touchdown on a
  usable pad with only `landing.pad` set to zero: refused, since a usable volume of its frame contains its pivot),
  review r9's two (an uncleared ship's pad moved to the second overlapping pad; `cleared` flipped on a pad of epoch 0),
  review r10's two (a cleared touchdown moved to an occupied later pad; a body substituted for an occupant), review
  r11's gearless ship flown into a pad volume and forged as its occupant (refused, beside a lifted, gear-equipped
  occupant that restores), tags 16 and 18 with the withdrawn codes 2–4 on any lane (refused), tag 16 with code 5 on
  lane 0 and tag 18 with code 5 on an entity lane (refused; review r12, finding 4),
  a Landed ship
  whose pad has no occupant, an occupant outside the volume or in another frame, a Landed ship with a live upward latch,
  a sparse row equal to the initial one, a changed elevator aperture, v7 magic). An occupant that is Flying inside the
  volume **restores** (r1's validator refused it).
- **Review r4's and r5's cases (Part A).** Unbound rules cases carry a checkpoint and restore around the decisive tick;
  the bound-session cases (marked *bound*) cannot checkpoint (`uc_checkpoint` is `UC_UNSUPPORTED` with a registrar
  bound) and are verified through their receipts and events, each paired with an unbound rules case that replays the
  same command order and is checkpointed and restored there (review r5, finding 14):
  - *settle* (r4-1, r5-8): a level deck, every gear in band, a gear 15 mm up and a model proposing the same 20 mm
    descent from rest each tick, F4 blocking at sample zero: the settle lands it in that tick on the ray-derived pose
    (the gear 15 mm up in whole millimetres, so here equal to `rest(…)` on a pad's axis; the 15.4 mm case is round 7's,
    above); a settle whose drop meets a lip (no commit, the ship Flying); r5's sloped case (the
    plane `40x − 29z = 0`, body up `(0.6, 0, 0.8)`, a 550 mm band, the foot at `(−28, 0, −49.4)` mm): the drop is clear
    but the re-cast ray reports 334 mm against a 312.791 mm seat, so the settle does not commit and the ship stays
    Flying; a face with `n′ · m₃ ≤ 0` under one gear (in contact, never seated, outside the drop);
  - *settle before vacating* (r5-1): a Flying occupant still inside its pad's volume settled onto a floor below the pad
    plane at stage 5L, vacated at stage 6 step 3 in the same tick, and a second Landed ship on that pad claiming it at
    step 4;
    the publication's O1 holds and the checkpoint restores;
  - *lease order*, *bound* (r4-2, r5-2): two bound sessions on one registrar; a spawn queued for tick `K + 1` before
    the lease's expiry, release or same-actor re-acquisition at the end of `K`: the `UC_PAD_LEASE` from the one locked
    `advance` read runs first in `K + 1` and the spawn's receipt is `NOT_HELD`; with no change, the spawn applies; a
    contended registrar (the other session holding its lock during the read) still observing the expiry;
  - *canonical placement* (cut 1): the cases listed under "The contact set" above;
  - *half-turn attitude* (r4-7): a ship at `Quat::from_raw([39, 9, 3, 224])` with an offset gear carried through a
    coordinate-Z half turn, the attitude part bounding the gear's error (an independent computation);
  - *contact-set support* (r4-8, r5-6, r5-7): a ray whose exact endpoint lies 0.4 mm above a deck at the box's face,
    rounding onto it; overlapping level environments A and B with the feet 20 mm above A's floor and 5 mm above B's:
    the ship stands in B and lands there in that tick, reframed into B with the tested pose, in both frame id orders;
    a sibling deck starting at `x = 1` mm under a vertical gear ray at `x = −0.5` mm in the member frame, carried by a
    static 1 mm translation: the destination's own rounded ray hits it and the ship lands there; two environments
    where the ship stands at once (the nearer seated hit wins, then the lower frame id); a tangential velocity whose
    carried rounding gains a positive up component in the sibling (that environment not chosen); a ship straddling
    two floors (Flying);
  - *`z*` bound* (r4-9): a positive grazing denominator `n′ · m₃ = 1` (`RANGE`, no overflow) and the largest `z*`
    below 2⁴⁰ µm (checks 2 and 3 decided);
  - *occupancy* (r4-10, r5-9): an initially closed door whose open panels enter a parked hull (open refused
    `DOORWAY_OCCUPIED`; a no-op order still `APPLIED`); a ship hovering at a spawn pose in an overlapping sibling
    (`SHIP_IN_WAY`); a create at Lorville's pad in the star frame followed by a spawn and by a door order in the same
    stage 1 (the create refused, so neither can miss it);
  - *`gear_query`* (r4-13, r5-11): the report's fields against an independent computation on a stepped deck where every
    long rest-search ray hits but fewer than `min(n, 3)` gears are in band, and where none is seated; a Golem and a C2
    at one pose (different reports); a vehicle with stowed or absent gear (empty);
  - *spawn order* (r5-13): each step's failure alone, and the pairs of §7.3 (the earliest step's receipt);
  - *receipts* (r4-15, r5-3), each produced by `uc_submit` and execution, then checkpointed and restored: a live entity
    and a tombstone on a content resource id (refused); tag 27 on lane 0 and on an entity lane with generation 0
    (accepted) and with generation 1 (refused); `UC_ENV_DOOR` naming a pad id and an unused id (tag 28, code 1:
    accepted), code 1 on an aperture lane and codes 2–4 on a pad or entity lane (refused); an applied door order on an
    entity lane (refused);
  - *kind 9 fixtures* (r5-10, archive): the 300i (three supports, `null_slots` 1, mask bits 0–2); the Avenger and the
    MOLE (repeated bone names joined by ordinal);
  - *F8's capacity* (r4-16, when F8's PR 2 merged first): a spawn that would exceed F8's reserved aperture total
    `DENIED` as `UC_CREATE` is.
- **Corpus** (model-independent fixtures on a synthetic world with a station, a hangar and pads, `uc-pack` fixtures):
  `pad-grant`, `pad-spawn`, `touchdown`, `liftoff`, `env-door`, `support-lost`; flight-dependent `landing-flight` per
  model. `NEW_IN_F7` classified; `check_determinism.ps1` equal on both targets.
- **Membership** (`tests/membership.rs`): entry at the box plus `R` from above and from the side at several speeds,
  exactly at the threshold and one s-unit outside; never a contact missed (a maximum-speed descent into the hangar,
  the contact set holding it before membership does); exit beyond `R + h`; a ship created inside the reach; refusal
  paths (range, depth, exhausted epochs) committing nothing and leaving the environment in the contact set;
  overlapping candidates in both frame id orders, the box containing the pivot preferred (finding r1-6); **landing in a
  sibling** (findings r2-8, r3-10, now through the landing decision): two overlapping sibling hangars with the pivot
  inside both boxes, the ship a member of either one and settling on the other's floor, in both frame id orders: it
  lands on the other's pad in the same tick, reframed there; the sibling rotated against the ship's frame by a general
  rotation, a foot exactly at a triangle edge and another at its band's last millimetre, the committed pose bit-equal
  to the tested candidate; a ship straddling both floors staying Flying; F5's crossings and F7's
  in one tick in §10.3's order; a Landed ship taking no membership step; **the route's crossing heights** of §10.2's
  table on the prepared packs (archive, at prep).
- **F8's tests switched** (§4) and re-run.
- **Cost** (§18).

### PR 3 (Part B, F0's exit check; a reserved design, re-reviewed with §23)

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
  altitude to the millimetre (1,000,886.575 m = 1,000,000 m + 886.575 m), and the integer F5-2 radius pinned exactly:
  **1,000,886,574,600 µm** (review r4, finding 17: r4 asked for the micrometre against the millimetre value, 400 µm
  off; the test pins the integer the rules compute, which the review read as this value).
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
the interior's world link); 1,000 ships flying a corridor in Hurston's frame (membership and contact-set tests
only, `canonical_frame` included: one up-carry per chain frame and one down-carry per tested candidate, at most a few
links on the route).
The broad phase's build
time and memory for `phase1_route` (F8's bound). The corridor's planning time for options (a) and (b). A miss is reported
and investigated before PR 3 (as F4 did).

## 19. Register rows (`docs/04-persistent-universe.md` §4)

### 19 A — Part A rows (PRs 1–2)

| Row | Value | Provenance |
|---|---|---|
| `landing` section | kind 9 schema 1, §2's wire layout: `VehicleLandingGearSystem` in full, U = the three spring lengths (mm, after the client's sanitation), C = the rest as raw bits, springless gears carried by name and mass, null gear slots omitted and counted; joined one-to-one to the support points by ordinal, never by bone name, both derived from one sanitised spring (the vehicle section's points move to the sanitised target); required of every ship `(landing, 1)` | the client's sanitation of the spring lengths **Sourced** (`sub_14560ee00`, `sub_145667ff0`); the kind-9 wire layout, its leaf classes and native types, and the section **Declared** by F7 (amends WP-F0, WP-F2, WP-F10; review r4, finding 6) |
| Landed rule | the ship **stands** in a gear candidate (an environment of its cluster whose box meets one of its rounded gear rays formed in that environment's frame): at least `min(n, 3)` gears in contact there, and at least one seated; at stage 5L, before F8's walkers, the ranked candidates (standing ones by nearest seated hit then frame id, then settle candidates by drop then frame id) are tried in order with their full commit conditions, the first that commits taken, an empty or exhausted list leaving the ship Flying; reframed with the tested pose; `landing::gear_query` the one report every consumer uses | the count **Sourced** (`sub_142bd6b30`, `sub_14568a620`, `sub_142bc59b0`; 3 a client constant); the seated gear **Declared** (no force law; review r3, finding 3; review r4, finding 13) |
| Settle | in the landing decision (stage 5L), after every standing candidate: each environment with the count met, none seated and at least one in-contact gear with a rest offset, by its drop `δ = minᵢ (1,000 tᵢ − Gᵢ)` µm over those gears (then frame id); the drop along the candidate's axis commits only when F4's contact procedure commits it whole over the drop's own contact set (its swept box), `gear_query` at the settled pose stands, and the reframe into that environment commits; the committed pose is the ray-derived one (5.4 mm above a level deck for a foot 15.4 mm up), not a snap to `rest` | **Declared** (F4 claims no stopping bound; review r4, finding 1; review r5, finding 8; review r6, findings 3, 7, 9) |
| Gear contact band | `Bᵢ = (maxᵢ − targetᵢ) + G_rest + E_ray`, `E_ray` = 4 mm, along the body's −Z; seated when the first supporting hit lies within `Gᵢ + E_ray` (9 mm level); a supporting face by `contact::support`; a ray cast only when the AABB of its **rounded** endpoints (`i128` mm) meets the environment's box | lengths **Sourced**; the allowance, its derivation (§6.2), the seat and the axis **Declared** (review r4, findings 1, 8) |
| Gear and length caps | at most 32 sprung gears per ship (the `u32` contact mask); each sanitised length `0 ≤ min ≤ target ≤ max ≤ 2²⁰` mm (1,048.6 m), so a band and a ray stay below 2²¹ mm and a ray's endpoints inside `i32` after the early-out; a ship beyond either is refused at creation (`UC_INCOMPATIBLE`); revisit for a ship with more gears (a wider mask in the landing row) or a spring beyond a kilometre (none in the 137 records) | **Declared** (review r4, finding 18) |
| Pad and aperture caps | pad dimensions 1 to 2²⁵ mm (33.6 km, F8's section extent), else the pad is unusable; at most `PADS_MAX` = 65,536 pads and 2²⁰ frame apertures per bundle (the event bound and the content part's encoding), else the bundle is refused; revisit for a bundle near either count (the route has six pads; PR 1 prints its frame-aperture count) | **Declared** (review r4, finding 18) |
| Support convention | two-sided faces: the hit triangle's exact normal oriented against the ray's travel (`n′`), supported when `n′ · up > 0`; a triangle with exact `n_T · d = 0` skipped inside the ray narrow phase before the closest-hit selection (`contact::sweep`'s `Shape::Ray`, `i128`); ties to the first hit in `(object, triangle)` order; one function for the rest search, gear contact and the gate's rules side | **Declared** (the gate's and Unreal's existing flip, made exact; review r1, finding 4; review r6, finding 8) |
| Rest pose | `rest(content, vehicle, pad, facing, apertures)`, pure under an explicit aperture snapshot; the pad's orientation (facing 0/1), the pivot over the pad origin; search half-width `Wᵢ = (max − min) + Bᵢ`; each supported gear `Gᵢ = ⌈⌈√(25·10⁶·2⁶⁰ n′·n′)⌉ ÷ (n′·m₃)⌉` µm (`G_rest ÷ cos θ` against the lattice axis `m₃` the pose moves along, exact; `n′·m₃ ≤ 0` unsupported) above its surface's plane, `G_rest = ⌈Q + E_F4 + E_⊥⌉` = 5 mm, `z*` in µm; checks 1–5 (`UNSUPPORTED`, `RANGE`, `OUTSIDE_VOLUME`, `TOO_FEW_IN_CONTACT`, `OBSTRUCTED`); `spawn_check` against the live state (check 6, `SHIP_IN_WAY`) | **Declared** (replaces WP-F8's stand-in; review r2, findings 2, 11, 12; review r3, finding 11) |
| Contact body | the hull box plus a zero-extent box per support while the gear is deployed; F4's procedure over every pair | **Declared** (amends WP-F4 §6) |
| Contact set | every environment of the ship's cluster (below its nearest body or the root, no other body between) whose box meets the tick's reach box (the carry's allowance 1 mm); pairs evaluated in each environment's coordinates, the response normal rotated back; gear rays cast in every gear candidate (the cluster's environments whose box meets a rounded gear ray formed in their own frame), each from the candidate pose carried with a reframe's rounding; pad tests in the pad's own frame | **Declared** (amends WP-F4 §6; review r1, finding 6; r2, finding 7; review r5, findings 6, 7; review r6, findings 3, 12) |
| Carry error | at the body's points: `E_carry = Σ (3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1 + ⌈R_s ÷ 2²⁶⌉ + 1)` s-units over a path's rotated links (position and attitude; a coordinate-axis half turn pays the attitude part only); an environment is first rejected when the carried start pivot lies outside its box grown by `⌈‖Δ‖₁⌉ + R + C + Q + 3` mm (no `E_carry` formed); every retained contact pose (stage 5's start and end, a settle's drop) lies in the box grown by `W = 2²² mm + R_max`, where admission requires the static charge `S_W(F, E′)` ≤ 2²⁰ s-units (0.291 mm; route 146,134 s-units, 13.9 %); the spawn, doorway and pad tests use their own per-candidate bound (§3.5); queries grow by 1 mm; asserted on retained environments; no hold | **Declared** (F5's per-link bound, F4's quaternion and matrix rounding; review r2, finding 9; review r3, finding 9; review r4, finding 7; round 6, cut 1; review r6, finding 5) |
| Cluster coordinates | every environment box within ±2⁶² mm in every frame of its cluster; a refused carry leaves the environment out of the contact set | **Declared** (review r3, finding 6) |
| Body boundary round trip | for every body `B` and every proper ancestor `X`, `ε(X, B)` = F5's per-link position bound summed over the links from `X` to `B` (`B`'s spinning link included, exact-lattice links 0) at the farthest point of `B`'s band; admitted only when `2 · maxₓ ε(X, B) ≤ h ÷ 2` (0.5 m); route: 9.679 mm (Hurston's own link, 17,421,469 s-units each way by this formula; the static links exact), a 490.321 mm margin | **Declared** (Phase 1 admission; review r8, finding 1; the coordinator's choice over a fixed-point rule) |
| Body depth admission | every non-empty environment box below a body at least `S` inside its grid sphere, every other environment farther than `r_B + h + S`; `S = ⌈√3 · V_c ÷ 60⌉ + B_max + R_max + C + Q + 2 mm + ⌈E_B⌉` for contact and membership only (r7–r10's two-body term withdrawn with the cluster-scoped queries, review r10; route 551,525 mm ≈ 551.5 m against margins of 998,988.8 m and ≈ 1.29 × 10⁶ km); exact per-axis, then `u128` tests | **Declared** (replaces r3–r5's guards; round 6, cut 1; review r5, findings 4, 5; review r6, finding 6) |
| Velocity clamp | outside Transit, each component of a ship's velocity in its frame saturated to ±`V_c` = 2²⁴ mm/s at stage 4, after the velocity change and before the displacement (the value of F5's airspeed cap; in the code two constants, `landing::admission::V_C_MM_S` and `flight::aero::AIRSPEED_CAP_MM_S`, with nothing tying them: PR 2 either asserts their equality at compile time or states that they are independent); one tick moves a pivot at most 484,317 mm | **Declared** (the smallest canonical clamp: F4's admitted velocity bound is about 1.5 × 10¹¹ m/s; round 6, cut 1) |
| Per-triangle far rule | a triangle is not evaluated in a tick when its AABB misses the reach box: the pivot's start in the environment's coordinates, in mm rounded outward, grown by `⌈‖Δ‖₁⌉ + R + C + Q + 2 + e` mm (`Δ` the proposed displacement; every pass end within `⌈‖Δ‖₂⌉ + 1` mm of the start by the acceptance bound; `e` = 1 mm, the carry cap's ceiling, for a carried environment, 0 for the own one) | **Declared** (amends WP-F4 §6; review r6, finding 5) |
| Gear deployed | the pack's presented state (the landing-gear aperture initially open); no retract, no gear drag | **Declared** |
| Landed transitions | §6.3's T1–T10: touchdown only with `v · body Z ≤ 0` when the ship stands, velocity and rate zeroed, the latch consumed; lift-off only on a live upward demand (positive body-Z linear component) applied after the touchdown, or by an applied thrust, reframe or Engage (`UC_LIFTED` either way); while landed, stages 2 and 3q run, motion (stages 3–5) and membership are skipped; contacts recomputed every tick whatever the gravity walk (T9), support lost when it no longer stands (T10) | **Declared** (review r3, findings 3, 4, 16) |
| Content resources | pads and frame apertures with BLAKE3-derived `u64` ids (zero and collisions refused, PR 1); lanes disjoint from entities and the mint cursor skipping them (PR 2) | **Declared** (amends WP-F1) |
| Pad usability and volume | dimensions present, basis a rotation within `2 × 10⁶` ppm² on every entry of its Gram matrix (against `10¹²` on the diagonal, 0 off it) and `det > 0`; volume `|x| ≤ dₓ/2`, `|y| ≤ d_y/2`, `0 ≤ z ≤ d_z`, the pivot tested | shape **Sourced** (`sub_145ed7870`); the tolerance, the pivot and the omitted 0.01 m **Declared** |
| Pad grant | `UC_PAD_LEASE` trusted transitions (as `UC_PILOT`, a system command with one command event; the registrar's resource kind `UC_PAD` = 3 unchanged); spawn only by the holder under its current epoch (`pad_epoch` in the payload, a fenced use); the registrar state that one locked `advance` read observed after tick `K` (every pad key read with the pilot-floor keys) authorizes tick `K + 1`, its pad transitions running first in stage 1; a tombstoned requested id re-created as F1's create does, with every create precondition (F8's reservations included); a touchdown cleared when the holder is the pilot, never refused | **Declared** (provisional on owner question 3; review r3, findings 1, 2; review r4, findings 2, 16) |
| Canonical placement | `canonical_frame(F, p, R)`, one total function walking the frame tree from the root: bodies by their sphere (exit band on `F`'s chain), then `F`'s chain (environment frames by their exit threshold, whether or not they have a grid; environment-free non-body grids and placement frames below no body sticky; placement frames below a body skipped), then environment entry from the approach parent, looking through a non-qualifying environment to its own candidates; otherwise the frame the walk stands at; every candidate tested at `p` carried down from its lowest common ancestor with `F` (the reframe's own path), the commit storing that tested motion; a refused up-carry gives `Unestablished` (a commanded placement refused, an automatic step not taken, retried); a ship frame is its own; `UC_CREATE`, `UC_REFRAME` and `UC_PAD_SPAWN` only when `F = canonical_frame(F, p, R)`, else `DENIED` (result 0) or spawn code 13; F6's arrival, drop-out and stage-1 abort followed by one exact carry into `canonical_frame` (a refused carry retried by stage 6); stage 6's F7 step one reframe to it, skipped for an `OutOfRange` gravity walk | **Declared** (replaces r4–r5's trap predicate and r6's three conditions; round 6, cut 1; review r5, findings 4, 9; review r6, findings 1, 2; review r7, findings 1, 4; review r11, finding 2; review r12, finding 2) |
| Commanded placements off pads | no commanded placement puts a ship's pivot inside a usable pad volume: `UC_CREATE` of a ship in any frame and `UC_REFRAME` of any ship (Landed included) into any frame are tested globally at the poses they would commit (§3.5: the pivot located through any carriers into every usable pad's frame, the volume grown by the carry bound; for a reframe, the named ship and every ship in its subtree, through the prospective frame tree), a Landed ship's own pad exempt for that ship's pivot alone; inside, or clearance not established → `(16 << 32) \| 1` (generation 0) or `(18 << 32) \| 1` (the entity's generation) `IN_PAD_VOLUME`; codes 2–4 of both tags withdrawn in round 11 and never reused; a carried ship has no gear candidates and never lands | **Declared** (review r6, finding 4; review r7, finding 3; review r8, findings 2, 3; review r10, the structural cut; review r11, finding 1; review r12, finding 1; the uncleared flying touchdown it leaves open is provisional on owner question 3) |
| Global occupancy scans | spawn occupancy, door occupancy and the pad-volume test scan every live ship not in Transit (or every usable pad) of the session by physical position: `locate` with a running per-link bound `e` (`3 · ⌈(‖d‖₁ + e) ÷ 2³¹⌉ + 1` per rotated link; the attitude part for the doorway's narrow phase), the region grown by reach + `⌈e⌉` + 1 s-unit; a refused carry, or an in-the-way verdict with `⌈e⌉` > `E_lim` = 1 m, is "cannot establish clearance", treated as occupied or refused; far candidates with large bounds stay clear (route: Green Glade → Lorville `e` = 2.535427 m at spin label 0 and 4.337225 m at label 1, at most 5.580042 m over Hurston's period, at 1,288,716 km; review r12, finding 3); `O(N_ships × 32)` carries per spawn or door order, `O(N_pads × 32)` per create, `O((1 + N_subtree) × N_pads × 32)` per reframe | **Declared** (review r10; the coordinator's structural cut, with the region grown by `e` instead of a hard 1 m cap, §3.5) |
| Stage 5L | the landing step (touchdown, settle, T9, T10) after every ship's stages 3–5 and before WP-F8's lifts and walkers; stage 6: F5's crossings, F7's canonicalization, vacating, claiming, then F8's walker steps | **Declared** (review r6, finding 10; the Part A ↔ F8 interface note, §10.3) |
| Pad occupancy | the pad's state, independent of Landed: set by a spawn or claimed by a Landed ship whose pad is free (after vacating, in ship id order); ends when the occupant's incarnation is gone, leaves the frame or the volume; invariants O1, O2 | **Declared** (review r1, finding 1) |
| Pad fit by geometry | the rest checks decide; docking classes recorded, not used | **Declared** (the client compares classes, `class_148ba50e0__vf246`; its reading of the ship's class as `SItemDefinition.Size` stays **inferred**, not used) |
| No ship-against-ship contact | spawn checks occupancy (the cross-frame reach-AABB query) only | **Declared** (D22; review r4, finding 10) |
| Content-frame doors | `UC_ENV_DOOR`, instant, no grant; codes 1–3, then a no-op `APPLIED`, then code 4; no state change into a body found by the stage-local doorway query against the destination collision (closed triangles for a close, open for an open; zero displacement, current pose, in command order; ships of the cluster, Transit ships excluded; walkers whose F8 contact set holds the environment, members 1 and 2) | **Declared** (amends WP-F8 §6.2; provisional on owner question 4; review r3, finding 16; review r4, finding 10) |
| Environment membership | approach parent; F7's entry and exit only for environment frames that are not body frames; entry when the pivot is within `R` of the box; several candidates: the one whose box holds the pivot, then the lowest frame id; exit beyond `R + 1 m`; both as steps of `canonical_frame` (entry tested from every frame of §10.1's candidate path, intermediate placement frames included), applied by one reframe at stage 6; grids that are neither bodies nor environments never entered by crossing, left directly when their body's band is left; a refused crossing retried next tick; landed ships take no step | **Declared** (r2's `L = R + V + 2⁴²` withdrawn: 2⁴² s-units is 1,221.7 m, not 1.22 m; review r2, findings 7 and 8; the support transfer withdrawn in round 6, cut 2; review r5, finding 12) |
| ABI, encoding, checkpoint, events 72–75 | §9; numbers as `docs/pu/allocations.md` (Deliverables); `UcEvent` v4 (72 bytes, `subject`) written at and above `TIER_LANDING`, the read tier F7's PR 2 adds, v3 (64 bytes) below it, `event_stride ≥ 72` required at that tier | **Declared** (review r2, finding 4; review r3, finding 7) |
| `UC_CAP_LANDING` | 524,288, fixed in every merge order (65,536 merged as `UC_CAP_FP_MODE`; 131,072 and 262,144 reserved by WP-F8); a library capability advertised by `uc_get_api`, no per-session negotiation | **Declared** (coordinator's decision on review r2, finding 1; review r3, finding 7) |
| `UC_EVENTS_PER_TICK_MAX` | 459,136 = 3 × `UC_QUEUE_CAPACITY` + 5 × `limits::LIVE` + 2 × `PADS_MAX` (open against WP-F8 Part B's bound: `docs/pu/allocations.md`, open item 1) | **Declared** (derived, §9; amends WP-F6 §8.1) |
| Rounding | rows F7-1 to F7-17 | **Declared** |

### 19 B — Part B rows (reserved with the design; re-registered after its re-review)

| Row | Value | Provenance |
|---|---|---|
| Corridor | body-fixed; explicit inputs (`α_c`, `apertures₀`); tube `ρ = R + d_t`; the arc's chord count `⌈ω R_body ÷ Δ⌉` from directions alone (`ω = 0`: no arc); waypoints at most Δ (half the smallest texel dimension) apart on the ground; terrain per piece = the maximum over its window (the endpoints' rows and columns ± 1, a row more at a latitude extremum); `h₀`, then the sag bound `⌈(R_body + h₀ + Δ) Δ² ÷ (8 R_body²)⌉` charged on every non-radial piece, then `h_c`, once; the start climb exempt with its minimum reported; the column tube (radius `R + d_c`) exempt from the map, swept from `T + d_c` to the rest pose less its `Gᵢ` against the cluster's environments with every box grown by `⌈r_b α_c⌉` and by `d_c` horizontally, gear boxes on upward faces in the touchdown window `support`, anything else clear; the finite aperture search with its no-progress refusal and the rest pose under the accepted snapshot; the map-unverified interval computed; gate `H = max(H_box, H_map)`; VTOL asked of the model for the planned pose; the plan's digest | **Declared** (review r1, findings 10 and 11; r2, finding 5; r3, findings 8, 13, 14, 15) |
| Required margin | `M_req` = the largest residual over N7's control sets (terrain schema 2) | value **data-derived**; the rule **Declared** |
| Clearance semantics | per obstacle, per phase, per environment and per clearance-body box (gear geometry included): `clear` when every interval's swept lower bound `⌊(mⱼ + mⱼ₊₁ − sⱼ) ÷ 2⌋` is positive; `contact` only in F4's confirmed class (side certain, no axis skipped, every separation below `−Q`) on a box with extents; bisection to 1 mm, else `inconclusive`; every obstacle reported; the elevator sweep excluding only the elevator aperture's objects, a stationary support `support_fixed` | **Declared** (verification; review r1, finding 7; r2, finding 6; r3, finding 17) |
| Approach brain and clearance-run parameters | tracking bounds `d_t` (default `R`) and `d_c` (default 1 m, asserted to touchdown), the orientation envelope `α_c` (default 1°), the braking curve's `a_b` (default 2 m/s²; its feasibility measured, not predicted), the attitude gain and clamp, the heading rule, the cross-track gain and cap, stops at turns above `2Δ ÷ R_body`, creep speed `c`, maximum mode at full forward on the arc until the curve is reached, precision mode after, end-plane advancement, frame conversion through the published links, hover height `d_z ÷ 2`, five candidate paths, straight elevator path, 25 m pieces at 100 mm | **comparison inputs** (verification only; review r3, findings 8, 18) |
| Contact gate tolerances | unchanged; route-coverage queries and rules-only reports listed apart | adopted (N6b); the split **Declared** |

## 20. What stays Declared

### 20 A — Part A items (PRs 1–2)

| Item | § | Trigger | Consequence |
|---|---|---|---|
| Gear always deployed; no gear drag | 5.1 | a ship flown with its gear up, or gear drag | the gear points always contact; the reference model flies without the gear's drag (the Golem's 300 × q × 5 would dominate) |
| Band along the body's −Z | 6.2 | spring axes leaning from −Z | a leaning gear's reach is measured along the wrong axis by the cosine |
| Rigid rest, no spring force law | 4, 6 | uneven floors within the band | the ship rests on its highest-requirement gear; the others hang (in contact by the band); no compression or tilt |
| Pivot over the pad origin | 4 | a ship whose landing helper is off its pivot | its placement differs from the client's by that offset |
| `G_rest` 5 mm along the surface normal | 4 | any rest; a sloped deck | 4 mm higher than F8's stand-in on a level deck (inside the gate's 2 cm), `5 ÷ cos θ` mm on a slope |
| Contact allowance `G_rest + E_ray` = 9 mm | 6.2 | a gear whose band is shorter than its rest height on a slope (short travel, steep deck) | that gear is not in contact; a spawn may be refused `TOO_FEW_IN_CONTACT`, a touchdown may not happen |
| A seated gear required, reached by the settle step | 6.2, 6.3 | a ship whose gears are within their bands above the deck (a slow descent, a hover over the pad, a stop F4 committed short) | the landing decision settles it onto its rest offset when the drop commits (F4 commits it whole, the settled ship stands, the reframe commits), and it lands in that tick; the client's springs would carry it down by a force law F7 does not have |
| A settle that does not commit | 6.2 | a drop that meets real geometry (a lip, a step) or that F4's loose lower bound blocks; a re-query that does not stand (rounding near grazing incidence); a refused reframe | the ship stays Flying, resting on its gear in band; a descent retries every tick; it lands only once a clear drop exists (tested; none on the route's level decks) |
| Velocity clamp outside Transit | 3.3 | a ship faster than 16.78 km/s in some component of its frame (none on the route: its fastest ordinary speed is F6's exit velocity, at most 1,500 m/s) | the component is saturated at stage 4; the motion is not physical beyond it; it bounds one tick's displacement for the depth admission |
| A refused crossing that changes the cluster | 3.3, 10.3 | an F5 crossing, a stage-6 canonicalization or an F6 hand-back refused (range, link, rate, depth, an exhausted epoch: never on Phase 1's data), or `canonical_frame` `Unestablished` (an up-carry refused) | the ship stays out of its canonical frame until a retry commits (never, for an exhausted epoch of that incarnation): it keeps its old frame's gravity and may not feel the other cluster's environments (it can pass through their geometry); the spawn, doorway and pad tests still find it (global, §3.5); canonical placement never creates it. (r6's second exception, "F5's scope", is withdrawn: stage 6's canonicalization enters a body from any frame of its parent's cluster, review r6, findings 1–2) |
| Grids that are neither bodies nor environments are not crossed | 3.3, 10.2 | a ship flying into an environment-free grid (a Lagrange point's, a station's) from outside it | it is not entered: it keeps its frame's gravity, as WP-F5 §2.5 already has for such grids; a ship placed in one stays (sticky) until it leaves its body's band, then leaves directly (review r6, finding 1); a grid that also binds an environment is not sticky: its environment's exit threshold decides (review r12, finding 2) |
| Commanded placements never start on a pad | 7.2 | a scenario or tool that places a ship on a pad by `UC_CREATE` or moves a flying one there by `UC_REFRAME` (F8's prepared starts, F10's pad witnesses) | refused `IN_PAD_VOLUME` (tags 16 and 18); it must spawn under the pad's lease, or be created above the volume and fly down (an uncleared touchdown unless its pilot holds the pad) |
| Transit ships excluded from pad and door occupancy | 4, 8 | a ship that engages (or flies a leg) through a pad's spawn region or a doorway, and a spawn or door order in that stage 1 (no Phase 1 flow; the pad's own departing occupant still refuses the spawn `OCCUPIED`) | the spawn or door order applies while the Transit ship itself still overlaps, for as long as its leg keeps it in the region (an Ordinary ship aboard a Transit carrier is not in Transit: the global scan still locates it and it can block the order; review r11, finding 5) (up to the leg's whole duration for a slow drive, F6 admits `D = E = 1 mm/s`); a hand-back (index-0 abort, drop-out) into the region leaves the ships overlapping with no ship contact, the returned ship meeting a moved door by F4's start classes and claiming an occupied pad only after its occupant leaves; F6 already exempts Transit from stage-5 contact (review r7, finding 2; review r8, finding 6) |
| The acceptance bound on projected passes | 5.2 | a projection whose away-from-zero rounding accumulates beyond 1 mm over `⌈‖Δ‖₂⌉` (about two million active normals; never on the frozen corpus) | that pass is not taken: the tick ends at the previous accepted pose, or holds when it is the first pass's projection (review r7, finding 6) |
| An empty contact body | 5.1 | a vehicle with no `Hull` triangles and no landing system | reach 0 (its pivot) for membership and occupancy, no collision pairs, never lands; `R_max`, `B_max` 0 for a bundle of such vehicles (review r7, finding 9) |
| Clearance that cannot be established | 3.5, 4, 7.2, 8 | a candidate whose carry is refused (a coordinate leaving F4's range on the path: only near the range limit), or whose in-the-way verdict rests on a bound above 1 m | the spawn is refused `SHIP_IN_WAY`, the door order `DOORWAY_OCCUPIED`, the create or reframe `IN_PAD_VOLUME`, although the candidate may in fact be clear (review r10) |
| Carried ships never land | 6.2, 10.3 | a carrier flying its child over a deck or pad, in or out of Transit | no gear report, no landing decision: the child stays aboard, Flying, until a reframe takes it out (review r8, finding 3) |
| Body boundary round trip (Phase 1 admission) | 3.3 | a body below a rotated static frame far from that frame's origin, or a large spinning grid (review r7's and r8's frame `A`) | the bundle is refused when `2 · maxₓ ε(X, B) > 0.5 m`; lifting it needs a fixed-point rule (the destination tested from the destination) |
| No departure from a carrier inside a pad volume | 7.2 | a ship aboard a carrier standing on a pad, its pivot inside the volume (none in Phase 1: no scenario carries a ship aboard a ship) | its reframe out is refused (tag 18); it leaves after its carrier moves off or once its pivot is outside the volume; a reframe of the carrier itself (Landed on that pad included) is refused too, since every ship it carries is tested at its prospective pose with no own-pad exemption (review r12, finding 1); an exception for genuinely contained ships is added when a flow needs it |
| Settle commits the ray-derived pose | 6.2 | a settle whose deciding gear's height is not whole millimetres | the ship rests up to half a millimetre off `rest`'s offset (5.4 mm instead of 5.0 mm in review r6's case), still standing |
| The landing step before the walkers (stage 5L) | 10.3 | a walker beside or under a ship that settles or touches down | the walker's own stage 5 meets the ship's settled pose (F8's start classes if the settle dropped the ship onto it); F8 brief amended by whichever PR 2 lands second |
| Pad leases apply first in their tick | 7.1 | a caller command and a lease change due at the same tick | the lease change wins; a use queued earlier is judged against the registrar's state at the end of the previous tick |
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
| Contact set bounded by the cluster | 3.3, 5.3 | a ship outside a body's sphere within `S` of its environments (excluded by admission), or a ship whose crossing was refused (row above) | only the declared case above can meet another cluster's geometry |
| Body depth admission (Phase 1) | 3.3, 15 | an environment within `S` (≈ 551.5 m on the route) of a body's grid sphere, inside or outside | the bundle is refused |
| Carry error at the body's points | 3.3 | a path with a large static charge over the box grown by `W` (refused at admission) | none at runtime: environments outside the domain are rejected first, the bound over the domain is proved and asserted |
| Static carry charge `S_W` ≤ 2²⁰ s-units (Phase 1 admission) | 3.3, 15 | an environment whose path from some frame of its cluster passes a rotated link whose child origin lies about 190 km or more from it in L1 (`‖d‖₁` over its box grown by `W = 2²² mm + R_max`; half that with two such links; route: at most 146,134 s-units, 13.9 % of the bound) | the bundle is refused; lifting it needs per-pair floors in F4's procedure instead of the one `Q` |
| Cluster coordinates within ±2⁶² mm (Phase 1 admission) | 3.3, 5.3 | an environment more than about 4.61 × 10¹² km (2⁶² mm) from the origin of a frame of its cluster (route: at most 1.2 × 10¹³ mm; r4 wrote 4.6 × 10⁹ km, review r4, finding 18) | the bundle is refused |
| Membership by position within `R` | 10.2 | violent acceleration at the threshold; a ship placed inside the reach | possible consecutive crossings; a ship may start inside geometry (F4's start classes); contact is unaffected (§5.3); coordinates and gravity switch within `R` of the box, not a kilometre out |
| Support per environment | 6.2 | a ship whose gears stand on two environments' floors at once, in neither alone | it stands in neither and stays Flying, resting on its gear, until it moves |
| Candidate order: the box holding the pivot, then frame id | 10.2 | two candidate environments within reach at once | the ship's coordinates, gravity and landing frame are the chosen one's; both are felt; it can land only on the chosen one's pads until it moves |
| A refused crossing is retried | 10.2–10.3 | an exhausted epoch, a link or rate refusal at a boundary | the ship keeps its old frame's coordinates and gravity and cannot land on the new frame's pads; it feels both environments meanwhile |
| The per-triangle far rule | 5.2 | a loose lower bound on a never-close triangle | F7 does not stop where F4's full scan could have |
| Spawn inside the pad's volume only | 4, 7.3 | a shallow pad or a deep recess | refused `OUTSIDE_VOLUME`; the ship can still land there by flying (then `pad` is 0 when its pivot lies outside every volume) |
| Events carry `subject` only at `TIER_LANDING` | 9 | a reader whose prefixes select a lower tier | it receives F7's events as 64-byte v3 records without the pad, whatever its stride; the `UcPad` baseline still shows occupancy |

### 20 B — Part B items (reserved with the design)

| Item | § | Trigger | Consequence |
|---|---|---|---|
| Orientation envelope `α_c` in the column | 11.3, 12.2 | a ship tilting more than `α_c` in the column, down to touchdown | `column_check` was proved for that envelope only; the witness fails |
| Touchdown window: gear boxes on upward faces are `support` | 11.3 | a gear coming down on an upward face that is not the pad's deck (a fixture's top) within the last `⌈R α_c⌉ + Gᵢ` | classified support, not an obstruction; the gear lands there, and the flown pose's gear phase reports which face |
| Braking curve, feasibility measured | 12.2 | a model that cannot decelerate at `a_b` along the path (a barely hovering ship descending, a model whose limits change with mode) | the ship overshoots its stop or leaves its tracking bound; the witness fails and names `a_b`; nothing predicts it |
| VTOL asked for the planned pose with the model's initial state | 11.3 | a model whose hover capability depends on its state | the plan's `NOT_VTOL` answer may differ from the live ship's |
| Corridor rules | 11 | a corridor near the poles, or across the antipode; a sag bound beyond Δ | refused (`POLE`, `ANTIPODAL`, `SAG`); a texel smaller than the tube is not covered |
| The start climb exempt | 11.3 | a start below `T(S) + ρ + M_req` | the vertical climb to `S_req` is not held to `M_req`; its minimum (the start margin) is reported, not gated |
| The column tube exempt from the map | 11.3 | always at Lorville | inside radius `R + d_c` of the column the map is not used; only the cluster's authored geometry is checked, and the map-unverified part is reported; geometry outside environment sections (Lorville's city) is not checked |
| Tracking bounds `d_t`, `d_c` | 11.1, 12.2 | a brain or pilot that deviates more | clearance was proved for those bounds only; the witness fails on a breach |
| `M_req` from N7's controls | 11.1 | controls that miss the map's worst error | the margin is as good as the controls |
| Clearance outcomes | 13 | an obstacle whose bound stays non-positive at 1 mm spacing without a proved contact; a gear point near a face | reported `inconclusive`, never as clear or contact; an expected clear path with one fails PR 3 |
| Straight elevator path | 13 | an elevator that moves sideways | the measured shaft margins are for a straight ride |

## 21. Contracts this package amends, per PR (PRs 1–2 Part A; PR 3 Part B)

| PR | Document | Change |
|---|---|---|
| 1 | `docs/pu/simulation-pack.md` | kind 9 `landing`, its wire layout, writer and requirement; "Contact sources": support points from the sanitised spring |
| 1 | `WP-F3-world-pack.md` (admission) | content resource ids (zero and collisions refused); environment boxes (an empty section's box empty); environment clusters; each body's depth admission `S` (environments at least `S` inside its sphere, others farther than `r_B + h + S`); the static carry charge `S_W` ≤ 2²⁰ over the box grown by `W`; each body's boundary round trip `2 · maxₓ ε(X, B) ≤ h ÷ 2` (also amends WP-F5 §2.4's body admission) |
| 1 | `WP-F0-phase1-plan.md` "Flight-model seam" → "Required sections" | a ship requires `(landing, 1)` beside `(quantum, 1)` (not the F0 F7 row, which F8's branch amends) |
| 1 | `WP-F2-flight-data.md` §1 (kinds) | the vehicle pack's sections |
| 1 | `WP-F10-scenario.md` §4 and `scenario_verify.rs` | a vehicle pack holds exactly `vehicle`, `flight`, `quantum`, `landing` (and F8's `interior`) |
| 1 | `docs/04-persistent-universe.md` §4 | PR 1's rows |
| 2 | `WP-F4-flight-rules.md` §1, §6 | the contact body (gear boxes), the contact set over the cluster's reachable environments after the carry's rejection test (the carry's allowance 1 mm), the per-triangle far rule on the reach box and the broad phase, the known limitations revisited; stage 5L after stages 3–5 (the landing step; the settle runs the contact procedure for a pure drop over its own swept contact set, §6.2); the velocity clamp at stage 4 (§3.3) |
| 2 | `WP-F1-entity-registry.md` (commands, lanes, minting, receipts, events) | commands 26–28; content resource lanes; the mint cursor skips resource ids; tagged receipts 27 (codes 1–13), 28 (codes 1–4), 16 (`UC_CREATE`) and 18 (`UC_REFRAME`), each with code 1 `IN_PAD_VOLUME` (codes 2–4 withdrawn in round 11, never reused), accepted by the checkpoint validator per lane kind (§9; review r6, findings 4, 12; review r7, finding 3; review r10); the pad-volume test of creates and reframes global and physical (§3.5); `UC_PAD_LEASE` a system command like `UC_PILOT` (the registrar's `UC_PAD` = 3 unchanged); `UC_PAD_SPAWN` uses `Create`'s requested-id path (tombstoned ids re-created) with the content-resource exclusion; `UcEvent` v4 (`subject`), its extent selected by the read tier |
| 2 | `ucsim/src/records.rs` capability list, `lib.rs` `uc_read` | `UC_CAP_LANDING` = 524,288 beside #105's mask and WP-F8's reserved bits, advertised by `uc_get_api`; `TIER_LANDING` and the event extent capped by the tier |
| 2 | `WP-F6-quantum-leg.md` §7.1, §7.3, §8.1 | an applied Engage lifts a landed ship first (`UC_LIFTED` before `QT_DEPARTED`); a Landed ship is sampled and takes stage 3q (motion skipped); `UC_EVENTS_PER_TICK_MAX` 459,136, its source table, the watermark bound and the preflight |
| 2 | `WP-N6` / `uc_conformance::gate`; `uc-rules/src/contact.rs` | the rules side's support decision through `contact::support` (exact, two-sided); `sweep`'s `Shape::Ray` skips a triangle with exact `n_T · d = 0` before the closest-hit selection (§4; the gate's route run re-run, changes listed) |
| 2 | `WP-F5-gravity-atmosphere.md` §5.3 item 4, §3.1 | gear drag stays omitted with the gear always deployed for contact; landed ships take no gravity |
| 2 | `WP-F8-capsule-motor.md` §4.1, §6.2, §8 (F8's PR 2 landed first, #107: F7's PR 2 makes this amendment) | §10.3's Part A ↔ F8 interface note: the combined tick order (stage 5L before F8's lifts and walkers; F7's stage-6 steps before F8's walker steps), F7's canonicalization reframes counted by F8's arrival check, content-frame apertures taking `UC_ENV_DOOR` with F8's door occupancy test over walkers whose contact set holds the environment (members 1–2), pad placements by `UC_PAD_SPAWN` under a lease; `placement::resting` replaced by `landing::rest` |
| 2 | `WP-N5-fenced-grants.md` key table (a requirement on F9) | the game's pad key is F7's resource id; F9 places pad placements with `UC_PAD_SPAWN` under the grant, a fenced use carrying the lease epoch |
| 2 | `docs/04-persistent-universe.md` §3, §4 | ABI v3.5, encoding 6, checkpoint v8, `UcEvent` v4; PR 2's rows; `docs/pu/allocations.md`: its rows from Planned to Merged, the events-per-tick source table |
| 3 | `WP-F3-world-pack.md` §3 | terrain schema 2 (`control_residual_max`, `control_count`) |
| 2 | `WP-F5-gravity-atmosphere.md` §2.5 | F5's crossings unchanged; stage 5L (landing) before stage 6; stage 6 then runs F7's canonicalization (one reframe to `canonical_frame`, which also enters a body from any frame of its parent's cluster and leaves an environment-free descendant grid beyond the body's band), vacating and claiming (§10.3) |
| 2 | `WP-F1-entity-registry.md` `Create`, `Reframe`; `ucsim/src/host.rs`, `session.rs` | canonical placement (`F = canonical_frame(F, p, R)`) refuses a create or reframe (§3.3); a ship create inside a pad volume refused with tag 16 code 1 (§7.2); the host places the tick's `UC_PAD_LEASE` transitions first in stage 1, from pad keys read in the session's one locked `advance` call (§7.1) |
| 2 | `WP-F6-quantum-leg.md` §7 (arrival, drop-out, abort) | after an arrival, a drop-out and a stage-1 abort, one exact carry into `canonical_frame` in that tick (the abort's inside its command), a refused carry retried by stage 6 (§3.3); the velocity clamp exempts Transit |
| 2 | `uc-conformance/src/scripts.rs`, `quantum_cases.rs` frozen cases | `hover-body` and `body-spin` (their city-frame ships) and any other refused placement moved to legal placements with their coverage kept, the refusals in `canonical-refusals`; `hover-grid` unchanged; the flown environment crossing and the top-face refusal in the new route-bundle case `landing-crossing`; the Toy cases classified (authority and flight-model cases moved +1 km along X with all their entities, `frames`' ship 11 kept at 200 mm with its tick-7 parent-then-child reframes asserted applied, `contact`'s descent ship created in the root, the shutter cases on the test-only `Pack::ToyBare` without the platform's `bay` pose) (§17 PR 2) |
| 3 | `WP-F10-scenario.md` §5, `scripts/contact_gate.ps1`, `scripts/check_determinism.ps1` | `-Pad`, route coverage, F7's groups, the attached-pad witness; `-LandingRoute`, `-Clearance` (`phase1_clearance` exists since #107) |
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

## 23. Part B: open items (review r4), to resolve at its re-review

Part B (§11–§14, §17 PR 3, §19 B, §20 B) stays as written. These review r4 findings are recorded against it, not
resolved in round 5; each carries its intended direction. Part B is re-reviewed after Part A has merged and after F6
PR 3 or the owner's (a)/(b) answer, against what Part A built (`landing::gear_query`, `landing::rest`, the doors, the
settle step).

| # | Finding (review r4) | Intended direction |
|---|---|---|
| B-1 | 4: the terminal sweep stops at `rest − Gᵢ` while the tube admits the pivot `d_c` below the rest endpoint; the `support` exception accepts any face with `n′ · m₃ > 0` and a non-positive bound | cap the tube at the rest pose (no allowance below it along the axis) instead of sweeping further; check the flown final intervals with §13's swept bound; grant `support` only to the faces `gear_query` identifies at the flown pose, by its contact test, per gear |
| B-2 | 5: the bound run's `UC_PILOT` and `UC_PAD_LEASE` cannot be replayed as caller commands (zero `source_seq` and `request_id`; caller admission rejects them) | a test-only replay path in `ucsim` that injects logged system commands at their logged positions as the host does, with checkpoints at the same boundaries; compare command, receipt and event records as well as the state hash |
| B-3 | 9 (§11–§12 part): an arbitrary admitted corridor start reaches F5's squared norm and the `i128` end-plane dot unbounded | refuse a start outside F5's radius pre-check domain (a deterministic `START_RANGE`) before any square; form end-plane dots in checked 256-bit arithmetic |
| B-4 | 11: the window's columns at the longitude seam; `M_req`'s ceiling against `Interpreted`'s ordinary conversion; the flown margin sampled at tick endpoints only | unwrap column indices across the seam before expanding and wrapping; pin the ceiling to the micrometre in the extractor with a fractional-micrometre fixture; evaluate flown pieces between publications by §11's piece rule, or label the measurement endpoint-only |
| B-5 | 12: the controller cannot resume unambiguously at a stop; constants unpinned | add a phase "at stop `j`" persisted with the stop's index, and a fixed transition order (advance, stop, level, track); pin creep speed, gains, clamps, the cross-track formula, the hold duration and the digest's encoding; the switch checkpoints for option (b) only |
| B-6 | 13 (Part B part): the gate compares the long rest-search rays and `all_gear_supported`, not the standing decision | pair the gate's query with `gear_query` at the flown pose (the `Bᵢ` endpoints, per-gear hit distances, mask, seat, `stands`); report the touchdown speed as §6.2 defines it |
| B-7 | 14: `support` classified per object can hide a hull collision with another triangle of the same object; the C2's gear-geometry boxes do not contain its feet (lowest open vertex −15,029 mm against the rear supports' −16,265 mm; 1,241 mm above the large hangar's deck at rest) | classify per (clearance-body box, triangle, endpoint) from `gear_query`'s hits; report ray-defined support and the geometry boxes' clearance separately; drop the "geometry boxes contain the feet" claim |
| B-8 | 16 (Part B parts): `phase1_clearance` and F8's gate selectors may not exist when PR 3 starts | PR 3 creates `phase1_clearance` and the `-Vehicle`/`-Placement` selectors if F8's PR 2 has not (Deliverables); PR 1 and PR 2 need neither |
| B-9 | round 6, cut 1: F6 PR 3 (option (a)) arrives in Lorville's city frame, a placement frame below a body, which canonical placement refuses | **resolved in Part A by round 7** (review r6, finding 2): every arrival is followed by one carry into `canonical_frame`, which never returns a placement frame below a body, so the ship ends in Hurston or, within the entry reach, in the hangar; Part B's re-review only confirms it on F6 PR 3's data |

## 24. Out of scope

- Gear retraction, gear drag and gear animation state (a later package, through the seam).
- Ship-against-ship contact (D22's AVBD, Phase 2); ATC (reservation and stay timers, enforcement, impound).
- Elevators run by the rules (ships stored or retrieved by their elevator: the Garage, Phase 2 or F9).
- Metre-scale terrain and Lorville's city geometry (owner decision 6); landing outside environment frames.
- Presentation: the landing HUD, gear and door animation (F9).
- A stored "arrived at" destination (WP-F6 §17): F7 does not need it.
- Walking (F8); the trip's walk-out (F8, F11).

## Design review

**The whole-brief review of Part A is closed after round 11** (coordinator, 2026-12-02). Design issues found while
implementing PRs 1–2 are answered in the PR that meets them, with this brief updated in that same PR. The next review
round only confirms the round-11 answers. Part B (§11–§14, §23) is re-reviewed when Part A has merged. Round 12 was
that confirmation; brief revision r13 answers it and is the last brief-only edit of Part A.

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f7-brief-terra1.md`) | 16 (7 P1, 8 P2, 1 P3); verdict revise | Revised (r2), every finding answered by a design change, none rebutted. **1** legal departures were unrestorable: occupancy is now the pad's own state, independent of Landed (a lifted or unsupported ship inside the volume stays the occupant), vacated at stage 6 step 4 and claimed by Landed ships at step 5; restore validates exactly invariants L1, L2, O1, O2, each tight, every departure boundary checkpointed (§6.3, §7.4, §9, §17). **2** transitions were incomplete: §6.3's table T1–T10 gives every transition's full mutation and event — create, spawn, command lift (`UC_THRUST`, `UC_REFRAME`, Engage now emit `UC_LIFTED`), no-op and failed commands, destroy, lift-off, standing, touchdown, contacts change (T9 updates the mask every tick), support lost — and the "spawn replacing a ship" text is gone; restore-equal after each. **3** spawn could create an invalid Landed ship: check 3 computes §6.2 at the rest pose and refuses `TOO_FEW_IN_CONTACT` (code 9) before committing; the spawn's `contacts` is that computation (§4, §7.3). **4** support disagreed with the gate: one two-sided `contact::support` (exact normal oriented against the ray's travel, as `sweep` and the Unreal half already flip it) for the rest search, gear contact and the gate's rules side; both windings and tied hits tested (§4, §14). **5** the event bound missed `UC_PAD` command events: re-derived per source, 459,136 = 3 × 128 + 5 × `LIVE` + 2 × `PADS_MAX`; validator and preflight take it; a bound tick with every source at once (§7.1, §9, §17). **6** lookahead coverage assumed successful entry: §5.3's contact set tests every environment of the ship's cluster within reach, whatever its frame, so overlapping candidates, refused crossings and the nested hangar/exterior case are all covered (r1's declared loss removed); membership keeps coordinates, gravity and the landing frame, with a stated candidate order and refusal behaviour (§3.3, §5.3, §10). **7** clearance was not a swept bound: per interval `⌊(mⱼ + mⱼ₊₁ − sⱼ) ÷ 2⌋` (1-Lipschitz in translation), proved contact only by `ĝ ≤ −Q` on boxes with extents, bisection to 1 mm else `inconclusive`; every obstacle per phase per environment per body box, the gear geometry swept on every path (§13). **8** the 3 mm rest offset assumed level decks: `G_rest` = 5 mm along the surface normal from a stated error budget, `Gᵢ = G_rest ÷ cos θ` exactly in µm, the band's allowance re-derived (9 mm), the search ray never zero-length (§4, §6.2). **9** a held demand could lift and reland every tick: only a positive body-Z demand lifts, and touchdown consumes the latch (§6.3). **10** the corridor was circular: the arc's chord count comes from directions alone, `h₀` → `s_chord` → `h_c` in one pass, the arc ends radially above the pad; the start climb to `S_req` is exempt with its minimum reported (§11.3). **11** the column exemption was unbounded: the map exemption is the tube of radius `R + d_c`, swept with the body grown by `d_c` against every environment of the cluster, with the map-unverified part reported; `d_c` asserted by the witness (§11.3, §12.2). **12** option (b)'s controller was inconsistent: maximum mode on the arc, precision elsewhere, the switch at the braking speed, end-plane advancement, the brain's state checkpointed with the session (§12.2, §12.4). **13** route coverage contradicted the elevator: route-coverage queries and rules-only reports are separate lists with their own counts; the gate fails only on the former (§14). **14** numbering was allocated too late: kinds at the first merge of the PR introducing them, commands and versions likewise, independently, whichever of F7 and F8 merges first taking the lower; both columns tabulated; PR 1's admission-only changes classified and the lane/mint change moved to PR 2 (Deliverables, §3.1, §17). **15** register and declared items were incomplete: §19 and §20 rewritten with the exact rules (the far rule's full growth, the basis tolerance, fit by geometry, candidate order, refused crossings, the new transition and clearance semantics). **16** the Lorville distance's unit: 1,000.886575 km (1,000,886.575 m), with a unit check in the archive witness (§1, §17). Owner questions 1–4 stay open; PR 2 is marked provisional on 3 and 4 with the affected contracts and tests (§22). |
| 2 | Terra (`out/review/f7-brief-terra2.md`) | 13 (6 P1, 6 P2, 1 P3); verdict revise | Revised (r3), every finding answered by a design change, none rebutted. **1** capability bits collided in both merge orders: by the coordinator's decision bits are fixed whatever the order, F7 taking `UC_CAP_LANDING` = 524,288 (65,536 is #105's `UC_CAP_FP_MODE`; WP-F8 reserves 131,072 and 262,144; the F8 brief is not edited); the first-merge rule stays for kinds, commands and versions; a pairwise-disjoint negotiation test (Deliverables, §9, §17). **2** a spawn could record a pad whose volume does not hold the pivot: check 3 `OUTSIDE_VOLUME` (code 9) before committing, both out-of-volume cases refused and both passing boundaries restored (§4, §7.3). **3** admission inside the grid sphere did not stop a ship outside the body's frame reaching it: per-body guards, `ρ_B` (a ship outside the body's frame holds when its tick reaches within it) and `σ_B` (the reverse), admitted around the grid radius; Hurston's `ρ_B` lies 999.0 km inside its 2,000 km sphere; refused F5 entries held (§3.3, §5.3, §17). **4** events did not name their pad: `UcEvent` version 4 appends `subject`, every field of the four events tabulated, multi-pad and same-tick cases through publication and replay (§6.3, §7.4, §9). **5** the column sweep ignored orientation: an envelope `α_c` asserted every column tick, boxes grown by `⌈r_b α_c⌉`, the sweep stopping at a column floor below which contact governs (§11.3, §12.2). **6** proved contact omitted F4's skipped-axis condition: contact only in F4's confirmed class (no axis skipped, every separation below `−Q`), else inconclusive; a near-parallel fixture (§13). **7** 2⁴² s-units is 1,221.7 m, not 1.22 m: the conservative kilometre was not intended and no smaller data-derived bound exists (F5's lift saturates only at 2⁴⁰ µm/s²), so the lookahead is withdrawn: the contact set comes from the tick's own reach box and membership from the pivot within `R` of the box; the route's crossings re-measured on the prepared packs with a throwaway tool outside the repository (Golem exits Green Glade's exterior at 696.1 m, enters Lorville's hangar at 132.9 m; r2's rule would have given 1,917.7 m and 1,355.6 m) (§5.2, §5.3, §10.2). **8** overlapping siblings could leave a supported ship Flying: the support transfer reframes a ship whose gear holds on a non-member environment's floor before touchdown, both orders tested (§10.2–§10.3). **9** the carry error is not sub-micrometre: `E_carry` computed per tick from the carried offsets, added to the broad-phase growth, capped at 2²⁰ s-units (0.291 mm) with a hold beyond; about 12–15 µm on the route (§3.3, §5.2, F7-12). **10** braking after maximum-mode cruise started 25 times too late: the target `min(v_mode, √(2 a_b d_s))` from the current speed to every stop, `a_b` half the smallest directional acceleration limit from data, the maximum-mode ppm and a continuous switch to precision (§12.2). **11** `rest` was not pure: `rest(…, apertures)` takes an explicit snapshot and runs checks 1–5; `spawn_check` reads the live state for check 6; each caller's snapshot stated (§4). **12** `⌈‖n′‖⌉` before scaling lost precision: one 256-bit integer square root of the scaled radicand, rounded up once, then one division up; `(1, 0, 1)` gives 7,072 µm in every representation (§4, F7-11). **13** the support test contradicted the two-sided rule: replaced with horizontal, inclined, vertical and near-vertical cases with their outcomes, and the rest test's "downward face" case likewise (§4, §17). Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 3 | Astra (`out/review/f7-brief-astra3.md`) | 19 (8 P1, 10 P2, 1 P3); verdict revise | Revised (r4), every finding verified against the cited code and answered by a design change, none rebutted. **1** `UC_PAD` = 3 is the registrar's resource kind in `records.rs` and `ucsim.h`: kept; the command is `UC_PAD_LEASE`, tested through one generated header (§3.1, §7.1, §17). **2** spawn was unfenced and denied tombstoned ids: the payload carries `pad_epoch`, executed only when the pad's `(holder, epoch)` is `(actor, pad_epoch)` (N5's fenced use); requested ids follow F1's create (tombstoned re-created at generation + 1) plus the content-resource exclusion; reacquisition and destroy–vacate–respawn tests (§7.2, §7.3). **3** a slow descent froze up to the band's 319/326 mm above the deck: a ship **stands** when `min(n, 3)` gears are in contact and one is **seated** within `S = G_rest + E_ray` = 9 mm; touchdown, T9, T10 and restore use it, so a ship keeps flying until a gear reaches its floor; the witness compares the flown pose and gaps with the rest pose (§6.2, §6.3, §9, §12.5). **4** the Landed column skipped F6's 3q: Landed is now selected per stage, sampled at stage 2 and taking 3q, only motion and membership skipped; parked cooldown expiry, spool and first-tick lift tested (§6.3). **5** guards existed only for bodies with environments below them, and a hold could stop progress: every body has an outer guard, the tests are exact per axis then squared, and admission requires each slack to exceed twice one tick's reach from rest (2⁴³ s-units + `R_max` + …), so a hold is safe and the ship always resumes; route slacks 998,987 m and ≈ 1,287,035 km against ≈ 5.0 km (§3.3). **6** integer domains: the guards' early-out before squaring, radii clamped below 2⁶³ s-units; gear and rest rays cast only when their `i128` box meets the environment's (then inside `i32` mm); the reach box in `i128`; a refused carry leaves the environment out of the contact set, sound under a new admission bound (environment boxes within ±2⁶² mm in every frame of their cluster; route ≤ 2⁴³·⁴ mm) (§3.3, §5.3, §6.2, F7-2, F7-13). **7** no per-session negotiation exists: `UC_CAP_LANDING` is a library bit advertised by `uc_get_api`; the event extent is selected by `uc_read`'s tier, 72-byte v4 at `TIER_LANDING` (tier 4 or 5 by merge order) with `event_stride ≥ 72`, 64-byte v3 below whatever the stride, capacities (`UC_TOO_SMALL`) before strides as today; old and new readers on one publication with guard bytes (Deliverables, §9, §17). **8** the planner now builds every argument of the seam's existing `capabilities` for the planned pose (asset params, initial state, at rest at the gate in `q_nom`, F5's sample there) for `NOT_VTOL`; braking is a commanded curve with `a_b` a comparison input whose feasibility the witness measures (overshoot, shortfall, tracking), a barely hovering model failing it through the same consumer; maximum mode runs at full forward, so no mode limit is needed (§11.3, §12.2). **9** `E_carry` charges the body's points: an attitude part `⌈R_s ÷ 2²⁶⌉ + 1` per rotated link; only coordinate-axis half turns are exact; a static charge `S(F, E′)` ≤ 2¹⁹ s-units is an admission bound (route max 88,789 s-units, 24.7 µm), so only motion above about 104 km ÷ `L` per tick reaches the cap; route values re-measured (§3.3, F7-12). **10** the support transfer tests the exact candidate reframe and commits that pose, step 5 evaluating the same pose (§10.2). **11** `Gᵢ` divides by `n′ · m₃`, the integer lattice axis the pose moves along, with `n′ · m₃ ≤ 0` unsupported; no cosine error, no slope cutoff needed (§4, F7-11). **12** one sanitised spring feeds both the support point and the landing entry, raw lengths kept; the vehicle-section change classified (none on the route); kind 9's wire layout pinned with golden bytes, the empty system defined, springless gears carried (§2, §17). **13** `plan` takes `apertures₀` and `α_c`; a finite aperture search (one door per step, a no-progress refusal, the rest pose under the accepted snapshot); the plan's digest in the brain's checkpoint; mid-approach restore in an unbound replay of the bound run's log (§11.3, §12.2, §12.5). **14** terrain per piece over a window of the endpoints' rows and columns ± 1 (a row more at a latitude extremum), `s_chord` on every non-radial piece, `ω = 0` defined, the unverified interval computed rather than asserted (§11.1, §11.3). **15** the column's span runs from `T + d_c` to the rest pose less its `Gᵢ`, with a touchdown window where only gear boxes on upward faces are `support`; the witness keeps `d_c`, `α_c` to touchdown and checks the flown pose's obstacles (§11.3, §12.5). **16** door codes 1–3, then the no-op, then code 4; a stage-local doorway query (zero displacement, command order); step 5 runs whatever the gravity walk (§8, §10.3). **17** the elevator excludes only its own aperture's objects, a stationary support reported `support_fixed`; the attached-pad trace expects `1 m − h₀` (§13, §14). **18** option (b) starts from the published `v₀` (0 to 1,500 m/s); targets in `B` carried to the ship's frame and body axes; heading, Level, stops, mode switch and arithmetic specified; Engage, transverse-chord and switch-restore tests (§12.2, §12.4). **19** regenerated with the throwaway tool from the integer inputs: the C2's `R` = 66,134 mm, r2's entries 1,354.6 / 1,411.3 / 1,362.9 m (no `h`), a zero-travel spring's 9 mm half-width and 18 mm ray; §19–§20 rewritten and every PR 1 admission change listed (§2, §4, §10.2, §11.1, §17, §19, §20). **New Declared items** (§20): settling by flight (a seated gear), springless gears not counted, the touchdown window's support class, the measured braking curve, VTOL from the initial model state, events with `subject` only at `TIER_LANDING`; **new Phase 1 admission restrictions**, each met by the prepared packs with a wide margin: guard slacks, the static carry charge ≤ 2¹⁹ s-units, cluster coordinates within ±2⁶² mm. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 4 | Astra (`out/review/f7-brief-astra4.md`) | 18 (5 P1, 12 P2, 1 P3); verdict revise | Revised (r5). **Restructured** by the coordinator's decision into Part A (PRs 1–2, for implementation) and Part B (PR 3, a reserved design re-reviewed after Part A merges and after F6 PR 3 or the owner's (a)/(b) answer); environment membership and the support transfer moved into PR 2 as rules; deliverables, exits, §17, §19, §20 and §21 split by part (organisation block, §23). Every finding verified against the cited code; Part A's answered by design changes, none rebutted; Part B's recorded as open items with their directions (§23). **1** F4 commits the start of the first unsafe interval (`hull.rs`) and claims no stopping bound: a **settle step** at stage 6 step 5 drops a non-climbing ship with the count met and none seated onto its rest offset (§4's formula at its own pose) when F4's contact procedure commits the whole drop, else changes nothing (Declared); the seat is `Gᵢ + E_ray`; r4's "< 3.9 mm after a block" withdrawn (§6.2, §6.3). **2** pad lease transitions from the registrar state read after tick `K` run first in tick `K + 1`'s stage 1, before every caller command due then, so a queued spawn is judged against the revoked lease (§7.1). **3** F5 enters a body only from its parent and exits only from its own frame: creates, spawns and reframes satisfying a **trap predicate** (inside a guard from a frame F5 cannot cross from, or with an `OutOfRange` walk) are `DENIED`, F6 destinations checked at admission, restore refuses them; a ship flying in from another frame meets the guard as a wall and can always leave (§3.3, §9, §15). **4** → §23 B-1. **5** → B-2. **6** the inventory re-read from the 137 exported records leaf by leaf in native types (the boolean, `commandModuleParams`' presence, `alwaysVisible`, `vehicleScopeContext`); springless gears keep bone and mass as `Option<Spring>`; golden bytes with the boolean set and a springless gear of mass 12.5; the sanitation attributed to the client, the layout to F7 (§2, §19). **7** a coordinate-axis half turn pays the attitude part (`Link::up`'s `Quat::compose` renormalises); route charges updated, the worst unchanged at 24.7 µm (§3.3). **8** gear rays are culled on the AABB of their rounded `i128` endpoints; the support transfer takes its candidates from the end-pose gear rays and checks the descent predicate on the carried velocity and attitude (§6.2, §10.2). **9** §4 part: `z*` above 2⁴⁰ µm refused `RANGE` before `× 3,600` and `Mat::rotate` (§4); the §11–§12 part → B-3. **10** the doorway query checks the destination collision on either state-changing order; spawn check 6 is a cross-frame reach-AABB query over the pad frame's cluster (§4, §8). **11** → B-4. **12** → B-5. **13** Part A's contract: `landing::gear_query` is the one report T8–T10, the settle, spawn, restore and the transfer use, and Part B must compare; the touchdown speed is defined (§6.2); the gate pairing → B-6. **14** → B-7. **15** restore checks live entities and tombstones against the resource table and pins tagged receipts by lane kind and generation (tag 27 on lane 0 with generation 0, tag 28 only on aperture lanes) (§9). **16** PR 1–2 part: `phase1_clearance` rewritten only if it exists; F4/F5/F6 baselines compared through a test-only encoding-5 projection with `NEW_IN_F7`/`CHANGED_BY_F7` classes; `UC_PAD_SPAWN` takes every create precondition, F8's capacity reservations included; Part B parts → B-8. **17** Lorville's box `y` ±135,008 mm (the roof's open panels; `ρ_B` unchanged at 1,001,013 m); the pad radius pinned as the integer 1,000,886,574,600 µm (§1, §17). **18** register rows for the gear, length, pad and aperture caps; 2⁶² mm ≈ 4.61 × 10¹² km; the ship-class reading kept inferred (§19, §20). **New Declared items**: the settle step and a settle F4 does not commit, trapped placements refused, the guard as a wall for other frames, pad leases first in their tick. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 5 | Astra (`out/review/f7-brief-astra5.md`), Part A | 14 (6 P1, 8 P2); verdict revise | Revised (r6). Every finding verified against the cited code. By the coordinator's decision, two **structural cuts** instead of further patches to the cross-frame machinery. **Cut 1, admission plus canonical placement** (§3.3): every environment below a body lies at least `S` inside its grid sphere and every other farther than `r_B + h + S`; the admitted bounds F4 and F5 enforce make `S` absurd (velocity components to about 1.5 × 10¹¹ m/s), so the smallest canonical clamp is proposed and declared: each velocity component saturated to ±2²⁴ mm/s at stage 4 (F5's airspeed cap constant; Transit exempt), giving `S` ≈ 551.5 m on the route against margins of 998,988.8 m and ≈ 1.29 × 10⁶ km; creates, reframes and spawns only into canonical placements (not a placement frame below a body, a fixed point of stage 6's steps 1–3, inside a body's sphere only as a member), F6's arrival, drop-out and stage-1 abort followed by the crossing steps in that tick; body entry and exit stay F5's; guards, holds, slacks, the trap predicate and their admission and restore checks withdrawn; the carry cap proved under the clamp (no hold). **Cut 2, support from the whole contact set** (§5.3, §6.2): gear rays and the settle run per environment of the contact set at the candidate pose carried with the reframe's rounding; a touchdown lands in the environment where the ship stands (nearest seated hit, then frame id), reframed with the tested pose; the support transfer deleted. **1** stage 6 reordered: membership, then landing (every pose final), then vacating in pad order, then claiming in ship order (§10.3, §7.4, §9). **2** pad keys read inside the session's one locked `registrar.advance(tick, read)` call; the authorising seal is the one that call observed (§7.1). **3** receipts validated per lane kind and per refusal code (tag 28 code 1 on any non-aperture lane, codes 2–4 only on aperture lanes; generation 0 for refused creates), each round-tripped through `uc_submit`, execution and restore (§9). **4** dissolved by cut 1 (no trap predicate; F6's exits from Transit canonicalised in the tick). **5** dissolved (no guards; the star-frame and system-frame cases rewritten as canonical-placement tests). **6** dissolved by cut 2 (r5's A/B case lands in B in either order). **7** dissolved by cut 2 (rays formed from the candidate pose in the destination frame before culling; §4's unrounded-box culling removed). **8** the post-settle `gear_query` standing is a commit condition; a face with `n′ · m₃ ≤ 0` or an over-cap `Gᵢ` counts in contact but never seats nor enters a drop; r5's sloped counterexample is a test. **9** dissolved by canonical placement (a create at Lorville's pad in the star frame is refused). **10** null gear slots omitted and counted (`null_slots`), order and mask follow record order without them; joining by ordinal, repeated bone names as evidence; the 300i, Avenger and MOLE as archive fixtures (§2). **11** `gear_query` takes the vehicle ordinal; empty for stowed or absent gear (§6.2). **12** F7's entry and exit apply only to environment frames that are not body frames (§10.1). **13** one ordered spawn sequence with code 13 `NOT_CANONICAL` and the receipt for paired failures pinned (§7.3). **14** PR 2's exit: the default-row assertion only on unchanged cases, changed cases with explicit expected witnesses, the hover expectation rewritten (a clear hover lands; a lip-blocked hover stays Flying), bound-session ordering verified by receipts and events with checkpoints on paired unbound cases (§17). **New Declared items**: the velocity clamp; a refused F5 crossing and F5's scope (a ship flying into a sphere from a non-parent frame is not entered); body depth admission; support per environment; a settle that does not commit. **Withdrawn**: guards, holds, slacks, the trap predicate, the guard wall, the support transfer. New Part B item B-9 (F6 PR 3's arrival into the city frame). Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 6 | Astra (`out/review/f7-brief-astra6.md`), Part A | 12 (5 P1, 6 P2, 1 P3); verdict revise | Revised (r7). Every finding verified against the code at `0616667` (F5's `crossings` exits only from a body frame and enters only direct child bodies, `world.rs`; F6's abort at index 0 drops out in the route frame and only the arrival runs an entry loop, `world_quantum.rs`; `trusted_ok` lets a bound caller's `UC_CREATE` through, `host.rs`; the `Shape::Ray` branch tests the binary64 `n · travel == 0`, `contact.rs`; the frozen `hover-body`, `body-spin` and `hover-grid` placements, `scripts.rs`) and answered by a design change; none rebutted. Measurements re-taken with the throwaway tool. **1–2** one total function **`canonical_frame(F, p, R)`** walks the frame tree from the root: bodies by their sphere (F5's exit band on `F`'s chain), then `F`'s chain (environment frames by their exit threshold, grids and placement frames below no body sticky, placement frames below a body skipped), then environment entry from the approach parent. Placement requires `F = canonical_frame` (r6's three conditions subsumed). F6's arrival, drop-out and index-0 abort are followed by one exact carry into it (the abort's inside its command, so a later spawn or door order in the same stage 1 sees the ship), and a refused carry is retried by stage 6. Stage 6 is F5's crossings, unchanged, then one F7 reframe to `canonical_frame`, replacing r6's F7 exit and entry. That reframe defines the missing exit from an environment-free descendant grid (neither F3 nor F5 defines one) and closes r6's "F5's scope" exception. B-9 resolved in Part A. Fixtures: direct placement and outward flight in such a grid; an immediate abort and a stage-6q drop-out from a non-parent route frame with a same-tick occupancy query (§3.3, §10, §17). **3** gear candidates are the cluster's environments whose box meets a rounded gear ray formed in their own frame (a sound pre-cull by `R + max Bᵢ + 2` mm for cost); the settle's clearance runs over the drop's own swept contact set; Astra's 11 mm / 18 mm fixture lands from either frame (§5.3, §6.2). **4** `UC_CREATE` of a ship in a content frame whose pivot lies in a usable pad volume of its cluster is refused with the new tagged receipt `(16 << 32) + 1` `IN_PAD_VOLUME`, in every session; pads are entered only by the fenced `UC_PAD_SPAWN` or by a flying ship touching down (uncleared unless its pilot holds the pad; provisional on owner question 3); the validator admits tag 16 code 1 on lane 0 and non-resource lanes; tested with a spawn on the same pad and over an occupant (§7.2, §9). **5** a conservative rejection test runs before any `E_carry` is formed (the carried start pivot against the box grown by `⌈‖Δ‖₁⌉ + R + C + Q + 2` mm); every retained pose, stage 5's, a settle's drop, the doorway and spawn queries, lies in the box grown by `W = 2²² mm + 2 R_max`, where admission requires `S_W ≤ 2²⁰` s-units. That is a coarser, simpler bound than r6's two-part one; route 147,176 s-units (40.9 µm), 14.0 %. Queries grow by the cap's 1 mm; r6's 4,221-per-link motion term is withdrawn. Fixtures: a diagonal corner candidate and a distant rotated environment (§3.3, §5.2). **6** environment boxes include their usable pads' volumes (all six route volumes already inside); `S` gains the complete two-body query volume `⌈√3 · (2 R_max + 2 mm)⌉` (route 714.5 m, margins unchanged at 998,988.8 m and 1.29 × 10⁶ km; the spawn region itself reaches 998,915.5 m inside); the occupancy and doorway queries also scan ships in Transit (§3.3, §4, §8). **7** the landing decision is a ranked list (standing candidates by nearest seated hit then frame id, then settle candidates with a defined drop by drop then frame id) tried in order with full commit conditions; an empty or exhausted list leaves the ship Flying (§6.2). **8** `sweep`'s `Shape::Ray` skips a triangle with exact `i128` `n_T · d = 0` before closest-hit selection, for every landing ray and the gate's rules side; Astra's triangle pinned with a second face (§4, F7-16). **9** the settle commits the ray-derived pose, not a snap to `rest`; the 15.4 mm foot settles 5.4 mm up and is asserted so, equality only where the arithmetic gives it (§6.2, §17). **10** the combined F7/F8 order is pinned: the landing step moves to **stage 5L**, after every ship's stages 3–5 and before F8's lifts and walkers, so walkers read settled poses (as WP-F8 §4.1 already states). F7's stage-6 steps come before F8's walker steps. Doorway occupancy uses F8's contact-set relation (members 1–2). What F8's implementation must honour is a Part A ↔ F8 interface note; the F8 brief is not edited (§8, §10.3, §21). **11** the Lorville expectations are corrected (a create at the pad in Hurston's frame is refused, its canonical frame being the hangar; the positive Hurston case lies 1 km above the box); `hover-body`, `body-spin` and `hover-grid` are classified, moved to legal placements with their coverage kept, and the refusals asserted in `canonical-refusals` (§17). **12** §19 A's contact-set row, §21's receipt codes (27: 1–13, 28: 1–4, 16: 1) and §4's `rest` signature aligned. **New Declared items** (§20): a refused crossing that changes the cluster (replacing r6's two exceptions); environment-free non-body grids not crossed (sticky); ordinary creates never start on a pad; a ship leaving a carrier on a pad is a flying ship; the settle's ray-derived pose; the landing step before the walkers (stage 5L). **Admission restrictions changed** (Phase 1, all met by the prepared data): environment boxes include pad volumes; `S` with the two-body term; the static carry charge over the `W`-grown box ≤ 2²⁰ (was ≤ 2¹⁹ over the `R_max`-grown box). **Withdrawn**: r6's three placement conditions, F7's separate exit and entry steps, the "F5's scope" exception, the per-tick `⌈E_carry⌉` growth and the 4,221-per-link motion term. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 7 | Astra (`out/review/f7-brief-astra7.md`), Part A | 9 (3 P1, 6 P2); verdict revise | Revised (r8). Every finding verified against the code at `0616667` (`World::carry` goes through the common ancestor, `world.rs`; Engage stores a Transit ship in its route frame, `world_quantum.rs`; F1's create takes any local `pos_mm` in a ship frame, `world.rs`; F5 skips an `OutOfRange` walk, `world.rs`; `sweep`'s ray branch forms both plane dots in binary64, `contact.rs`; `project` rounds each correction away from zero, `hull.rs`; `HullBox::of` may return `None`, `hull.rs`; `on_world` loads `body.json`, where no frame binds an environment, and the 30 × 30 × 10 m pad belongs to the route bundle, `toy.rs`) and answered by the simplest sound option the coordinator named; none rebutted. **1** `canonical_frame` caches `p` up `F`'s chain and tests every candidate at `p` carried down from its lowest common ancestor with `F` (the reframe's own path); the commit stores that tested motion; Astra's rotated frame `A` with a body at 10¹⁵ mm stays outside with no increments (§3.3 (b), F7-15). **2** ships in Transit are **excluded** from the spawn occupancy and doorway queries (Declared: F6 already exempts Transit from stage-5 contact, the ship is leaving and the overlap ends at its next tick; the departing occupant still refuses a spawn `OCCUPIED`; no Phase 1 flow is affected), registered with trigger and consequence; Engage followed by a spawn and by a door order in the same stage 1 tested with the declared expectation (§4, §8, §20). **3** the physical pad-volume test now covers every commanded placement: `UC_CREATE` of a ship in any frame (its pivot carried through its carriers; tag 16) and `UC_REFRAME` of a ship that is not Landed into a content frame (tag 18 code 1, the entity's generation; validated on entity lanes only). **No exception** for a ship genuinely aboard a carrier: no Phase 1 flow needs one (the route flies the Golem; the C2 and F8 scenarios carry walkers; no scenario carries a ship aboard a ship), so such a departure inside a volume is refused (Declared); the remote-carrier case and a genuine departure tested (§7.2, §9). **4** an up-carry refused gives `Unestablished`: a commanded placement is refused, an automatic step moves nothing and is retried; the canonicalization skips an `OutOfRange` walk as F5 does, the hand-back runs regardless; a refused down-carry stays "does not qualify", shown sound by the range bounds (§3.3 (b)). **5** both plane dots in `i128`, the segment range decided exactly, then the ratio converted; Astra's `t = ½` vertex case pinned beside round 6's (§4, F7-16). **6** an enforced **acceptance bound** rather than a derived reserve: a projected pass is taken only when its end pivot lies within `⌈‖Δ‖₂⌉ + 1` mm of the tick's start (exact `i128` squares), so the whole path stays in that ball; the reach box, the rejection test and `S` gain the 1 mm (route `S` still ≈ 714.5 m); the check never fires on the frozen corpus (counted) (§3.3, §5.2, F7-17). **7** corpus expectations corrected against the bundles: `hover-grid` unchanged; `hover-body` and `body-spin` move only their city-frame ships (their reframes asserted denied); the flown environment crossing and the top-face `IN_PAD_VOLUME` refusal move to a new route-bundle case `landing-crossing` (§17). **8** an exhausted epoch is a persistent-refusal test (frame and epochs unchanged); the successful retry uses a subtree-depth refusal cleared by destroying the limiting descendant (§17). **9** an empty contact body has reach 0 (its pivot) for membership and occupancy and no collision pairs; `R_max` and `B_max` are 0 when no ship contributes; create, crossing and restore tested (§5.1). **New Declared items** (§20): Transit ships excluded from pad and door occupancy; the acceptance bound on projected passes; an empty contact body; no departure from a carrier inside a pad volume (replacing r7's carried-ship exemption); `Unestablished` added to the refused-crossing row. **Admission**: `S`'s constant term rises by 1 mm; otherwise unchanged. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 8 | Astra (`out/review/f7-brief-astra8.md`), Part A | 8 (2 P1, 6 P2); verdict revise | Revised (r9). Every finding verified against the code at `0616667` (F5's exit then F7's canonicalization in one stage 6 and the next tick's test from the committed frame, `world.rs`; F4's quantised rotation, `rotation.rs`; F1's create position in a ship frame, `world.rs`; the live ship-frame transform `gear_query` lacks, `world.rs`; `inside` on the binary64 hit point, `contact.rs`; `project` skipping a normal once satisfied, `hull.rs`; `Script::new` selecting the Toy bundle, whose platform at the root origin carries the 2 × 2 × 2 m pad `bay`, `scripts.rs`, `platform.json`; F6's `D = E = 1 mm/s` fixture) and answered with the coordinator's preference for admission restrictions over runtime machinery; none rebutted. Route frame links re-measured with the throwaway tool. **1** an admission bound, (a′): for every body and every proper ancestor, the summed per-link position bound from that ancestor down to the body at the band's farthest point (exact-lattice links 0, the body's own spinning link included) must satisfy `2 · max ε ≤ h ÷ 2`; route: root → star → Hurston are identities, so Hurston's 5.6 mm (WP-F5's own round trip) against 0.5 m, a 494.4 mm margin; review r7's and r8's rotated frame `A` become admission refusal tests; the two-tick outward flight tested on an admitted tree (§3.3, §15, §17 PR 1 (x)). **2** a ship created in a ship frame must be genuinely aboard: its pivot within the outermost carrier's reach box (`NOT_ABOARD`, tag 16 code 2) and that carrier not in Transit (`CARRIER_IN_TRANSIT`, code 3); the outermost carrier is canonical, the child lies within `√3 · R_max` of it, and `S`'s two-body term `⌈√3 · (2 R_max + 2 mm)⌉` exceeds that, so the same-cluster pad scan is complete; fixtures checked: `tests/world.rs` creates aboard at offset 0 (legal), F6's carried children are created before the Engage and `quantum_cases.rs` has none aboard a Transit carrier, and only the corpus `frames` case's ship 11 moves (200 → 150 mm, inside the toy vehicle's ~183 mm reach) (§7.2, §9). **3** a ship in a ship frame has no gear candidates, `gear_query` returns empty for it, and stage 5L skips its landing decision; tested after stage 5L on the refused-departure tick, also aboard a Transit carrier (§6.2, §6.3 T8, §10.3). **4** containment by scaled integer edge predicates (`den · (P − a)` is an integer vector, the predicate in 256-bit integers against `sign(den)`), the closest hit by exact rational comparison, only the winner converted; review r8's `t = 1/49` edge hit pinned in both windings with a face behind (§4, F7-16). **5** restore requires `pad = 0` only when no usable pad of the ship's frame contains its pivot; the one-field mutation refused, a spawn on the second of two overlapping pads still restoring (§9, §17). **6** the Transit exclusion kept and its real duration documented (as long as the leg keeps the ship in the region; a whole leg at F6's 1 mm/s drive), with the hand-back into an occupied region specified (canonicalized where it is, overlapping with no ship contact, F4's start classes against a moved door, a later claim after the occupant leaves); the slow drive and the Engage–spawn–abort sequence tested through publication and restore (§4, §20). **7** the Toy cases classified: authority and flight-model cases (`ordering`, `seat`, `pilot`, `modes`, `turn`, `creep`, `identity`, `frames`) move every entity +1 km along X, preserving relative geometry and the pilot-handoff, stale-epoch and seat-fence coverage; the shutter cases run unchanged on a test-only `Pack::ToyBare` without the `bay` pose, preserving their turn and initial-intersection geometry; body-only cases unchanged; `uc-rules`' own tests audited likewise (§17). **8** the acceptance bound tested directly (an end exactly at `D` accepted, one s-unit beyond refused) and its first-pass hold and later-slide fallback driven through a test-only seam that supplies an over-bound projection; r8's repeated-normal fixture withdrawn as unable to fire (§17). **New Declared items** (§20): carried creates only genuinely aboard; carried ships never land; the body boundary round-trip admission; the Transit row's duration and hand-back consequence. **Admission added** (Phase 1, met by the route with a 494.4 mm margin): the body boundary round trip. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 9 | Astra (`out/review/f7-brief-astra9.md`), Part A | 6 (1 P1, 5 P2); verdict revise | Revised (r10). Every finding verified against the code at `0616667` (F1's reframe keeps the physical pose, `World::relocate`; carried Ordinary ships integrate their own local motion, `lib.rs`; the index-0 abort's drop-out in the route frame, `world_quantum.rs`; `platform.json`'s shutter top at 1,000 mm and the `contact` script's 3,000 mm create; the F7 per-link formula against F5's Euclidean `ε`) and answered with the coordinator's structures; none rebutted. Static charges re-measured with the throwaway tool for the wider `W`. **1** an **aboard invariant** instead of physical-pose scans across clusters: (a) a reframe into a ship frame is refused unless the pivot lies in the outermost carrier's reach box, that carrier is not in Transit and is in its canonical cluster (tag 18 codes 2, 3, 4), as for carried creates; (b) at stage 6 a carried ship whose pivot has left its outermost carrier's reach box is deboarded into its `canonical_frame` by one exact reframe, a refused one retried; (c) spawn and door occupancy test each content-frame ship with its reach grown by the largest reach aboard it (`R + A`), the doorway query also evaluating the aboard ships' bodies. The invariant holds at every stage-1 command (only stage 4 moves a carried ship, and stage 6 deboards it), so no per-tick growth is needed. `S`'s two-body term becomes `⌈√3 · (3 R_max + 2 mm)⌉` and `W` = 2²² mm + 4 `R_max`: route `S` ≈ 829.0 m against 998,988.8 m, the largest `S_W` 150,776 s-units (41.9 µm, 14.4 %); tested with a remote boarding, a legal boarding then the child flying out, and spawns before and after the deboarding (§3.3, §4, §7.2, §8, §10.3). **2** a carried create also requires the outermost carrier's physical cluster to be established (`canonical_frame` not `Unestablished` and in the carrier's frame's cluster; tag 16 code 4 `CARRIER_NOT_CANONICAL`). The cluster, not the frame, is compared, so a Landed carrier in an overlapping sibling environment is not refused. The child create right after the refused hand-back is pinned through a checkpoint (§7.2, §9). **3** the walk's environment entry tests §10.1's candidates of the frame it stands at (every frame on the path from `P(E)` to `E`'s parent), so an intermediate placement frame enters its child hangar; the `root → P → E` fixture pins the frame, the increment and the next gravity sample (§3.3 (b)). **4** restore requires an uncleared Landed ship to name the first containing usable pad and a cleared one a pad of non-zero epoch; the cleared second-pad spawn still restores; both mutations in the malformed set (§9, §17). **5** `contact`'s descent ship starts in the root at the same physical pose and velocity, its receipt, entry into frame 1 and deck contact asserted; the shutter subjects stay in frame 1 on `Pack::ToyBare` (§17). **6** the boundary witness uses the F7 formula throughout: Hurston's own link `3 · ⌈√3 · 2,000,001,000 · 3,600,000 ÷ 2³¹⌉ + 1` = 17,421,469 s-units per direction, a 9.679 mm round trip and a 490.321 mm margin, reproduced by PR 1's witness (§3.3 (a′), §17, §19). **New Declared items** (§20): carried ships only genuinely aboard (creates, boardings, deboarding at stage 6); a deboarding refusal added to the refused-crossing row; ships aboard a Transit carrier share its exclusion. **Admission changed** (Phase 1, met by the route): `S`'s two-body term `3 R_max`; `W` = 2²² mm + 4 `R_max`. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 10 | Astra (`out/review/f7-brief-astra10.md`), Part A | 8 (2 P1, 5 P2, 1 P3); verdict revise | Revised (r11), **restructured** by the coordinator's decision: both P1s were in round 10's aboard-invariant machinery, so it is cut rather than patched. Every finding verified against the code at `0616667` (a ship link's rotation, `world.rs`; F1's reframe reparenting the ship's owned frame with its subtree, `World::apply_commit`; `Kind::Body` entities in `registry.rs`; the empty environment opened by `ucsim/tests/pack.rs`; the `frames` script's tick-7 reframes). **The cut (§3.5)**: spawn occupancy, door occupancy and the create/reframe pad-volume test become **global, conservative scans by physical position**. Every live ship not in Transit (or every usable pad) in the session, carried or not, whatever its cluster, is located into the query frame by a position-only carry with a running per-link error bound `e` (§3.3's formula). The query region is grown by the candidate's reach + `⌈e⌉` + 1 s-unit. A refused carry, or an in-the-way verdict whose `⌈e⌉` exceeds `E_lim` = 1 m, is "cannot establish clearance" and counts as occupied (spawn `SHIP_IN_WAY`, door `DOORWAY_OCCUPIED`) or refuses the create or reframe (`IN_PAD_VOLUME`). Cost `O(N_ships × 32)` carries per spawn or door order, `O(N_pads × 32)` per create or reframe. **One refinement of the coordinator's rule, explained in §3.5**: a hard "bound above 1 m means cannot establish" would be unsound for a Phase 1 flow. Re-measured on the route, the gate pad carried into Lorville's hangar frame has `e` = 6.873 m (2.774 m the other way) at 1,288,716 km, so every Lorville spawn would be refused while a ship sits at Green Glade. The region is therefore grown by `e`, so a far candidate is certainly clear, and `E_lim` names only an in-the-way verdict resting on a large bound. **Withdrawn**: the aboard invariant (boarding reach test, stage-6 deboarding, carrier-grown reaches), round 9's carried-create conditions and their codes (tags 16 and 18 codes 2–4, never reused), the carrier canonical-cluster check, `S`'s two-body term (`S` back to `⌈√3 · V_c ÷ 60⌉ + B_max + R_max + C + Q + 2 mm + ⌈E_B⌉` = 551,525 mm on the route), the domain `W`'s extra reaches (`W` = 2²² mm + `R_max`; largest `S_W` re-measured 146,134 s-units, 40.6 µm, 13.9 %), and the pad volumes in environment boxes. Carried creates and boardings re-checked: they are tested where the ship physically is, against every pad, so no command puts a ship on a pad unfenced. **1** and **2** dissolve under the cut: the rotated carrier and the reparented subtree are found by the global scan, tested in both persistent-id orders (§4 check 6, §17). **3** dissolves with the deboarding (§10.3). **4** a Landed ship naming a later containing pad must be cleared and that pad's occupant itself; the genuine second-pad spawn still restores (§9). **5** an occupant must be a live ship (§7.4 O1, §9). **6** an empty environment has the empty AABB: no geometry, no admission checks, never entered or kept by box; the existing session test is kept and a nearby ship tested (§3.3). **7** with no reach condition, `frames`' ship 11 is legal again at its original 200 mm, and the tick-7 parent-then-child reframes both apply; the case asserts both receipts and the frame tree (§17). **8** moot: the two-body term is withdrawn (Astra's corrected 343,646 mm no longer appears); `S` = 551,525 mm. **New Declared items** (§20): global occupancy scans with the grown region; clearance that cannot be established. **Admission**: simplified (`S`, `W`, boxes without pad volumes); the route still meets every bound. Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 11 | Astra (`out/review/f7-brief-astra11.md`), Part A | 7 (1 P1, 5 P2, 1 P3); verdict revise | Revised (r12), the last whole-brief round for Part A (note above). Every finding verified against the code at `0616667` (F4's quantised carry, `rotation.rs`, and the reframe commit, `world.rs`; `route.json`'s hangar 100 m along X from the station; the spin at tick 0, `environment.rs`) and answered as Astra proposed; none rebutted. The cross-cluster carry bounds were re-measured with the throwaway tool and reproduce Astra's figures. **1** every `UC_REFRAME`, Landed or not, runs the global pad test on its prospective committed pose; only a Landed ship's own pad is exempt; review r11's far carrier (`x = 10¹⁵ mm`, `[0, 0, 1, 2]`, a 745 m shift) refused, the ship staying Landed with both epochs intact (§7.2). **2** the simpler option: `canonical_frame`'s step 3 looks through a non-qualifying environment to its own candidates (with chain hysteresis, then shallower first, then §10.2's order). Making nesting a content requirement would have refused the synthetic route bundle and changed F6's frozen witnesses. The prepared route needs neither, since its large hangar is nested in the exterior. `landing-crossing` starts in L1 and pins the approach frame, the entry tick and both pad-top receipts, the latter created in L1 (§3.3 (b), §17). **3** O1 requires deployed gear and at least one support; the forged gearless occupant is refused beside a legitimate lifted occupant (§7.4, §9, §17). **4** the witness figures corrected, with exact rotations charged zero: 2.535427 m forward and 2.771662 m reverse at tick 0, and 4.337245 m and 2.773969 m at a non-zero spin phase, with the per-link charges pinned; the far ship stays clear (§3.5, §17). **5** the remote-boarding case now expects tag 18 code 1 and the hovering ship's `SHIP_IN_WAY`, with the positive carried case boarding outside every pad first; §20 A's Transit row says an Ordinary ship aboard a Transit carrier is scanned and can block (§17, §20). **6** codes 2–4 of tags 16 and 18 appear only in the malformed set; round trips cover code 1 only (§17). **7** the empty-environment rule is limited to non-body environment frames; a body frame binding an empty section qualifies by its sphere, tested (§3.3). Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| 12 (confirmation) | Astra (`out/review/f7-brief-astra12.md`), Part A, the round-11 answers | 4 (1 P1, 2 P2, 1 P3); verdict revise | Revised (r13), the last brief-only edit (note above). Every finding verified against the code at `0616667` (`World::apply_commit` reparents the reframed ship's own frame, so its subtree moves with it, `world.rs`; `route.json`'s station and hangar each bind an environment and have a grid; the spin quaternion's label, `environment.rs`) and answered as Astra proposed; none rebutted. **1** a reframe tests the named ship and every ship in its subtree, located through the prospective frame tree, against every usable pad; the own-pad exemption applies only to the pivot of the Landed ship owning that pad; Astra's variant (a child 10 km above the boarding ship, pad B on its prospective pivot and initially clear) refused with tag 18 code 1 and the frame tree unchanged; the cost and §20's carrier row updated (§3.5, §7.2, §17, §19, §20). **2** step 2's stickiness is limited to environment-free, non-body grids (a frame binding an environment is decided by its exit threshold); step 4, "no candidate qualifies → `X`", restored after the look-through; the in-band hysteresis witness paired with a pivot one s-unit beyond the hangar's exit threshold, the station missing too, reframed to L1 with one membership increment (§3.3 (b), §17, §19, §20). **3** re-measured with the throwaway tool, reproducing Astra's figures: the witness is pinned at spin label 1 with its exact integer per-link charges in both directions (forward 15,614,008,743 s-units, 4.337225 m; reverse 9,986,288,601 s-units, 2.773969 m; r12's 4.337245 m was wrong), and label 0's charges beside them. The register's "≤ 4.337 m" was not a bound: over Hurston's 535,680-label period `e` reaches 5.580042 m forward and 2.777361 m reverse, the far ship still clear at 1,288,716 km (§3.5, §4 check 6, §17, §19). **4** the malformed code-5 case restored for tag 16 on lane 0, and added for tag 18 on an entity lane, each lane otherwise legal (§17). Owner questions 1–4 stay open; PR 2 stays provisional on 3 and 4 (§22). |
| impl PR 1 | Implementation (Claude, `wp/F7-landing`) | 14 notes | WP-F8 landed first, so PR 1 takes the "F8 first" column: section kind 9 `landing`. **f1** F8 owns the broad phase (`uc-rules/src/broad.rs`, §3.4): PR 1 adds no tree; its query tests are F8's, and PR 1 adds a ray comparison on the prepared route (`uc-rules/tests/landing_real.rs`: 578 vertical and slanted rays per environment through the forest's candidates equal `contact::sweep`'s full scan) and the build time and bytes (Green Glade's exterior 3.0 s in a debug build, 88.7 MB; the three environments 93.8 MB against `20 N + 32 T` = 102.3 MB). F8's ±2²⁵ mm section extent is compatibility item (v), already F8's. `phase1_clearance` exists (F8 PR 2) and is prepared with the others. **f2** F8's route split: `phase1_route` holds the Golem, `phase1_clearance` the C2 and the Golem with the same three environments. §3.3's figures with the C2's reach are `phase1_clearance`'s and are reproduced exactly there (`R_max` 66,134 mm, `B_max` 1,069 mm, `S` 551,525 mm; `S_W` 146,134, 145,373, 139,714, 115,483, 69,724 and 3,549 s-units); `phase1_route`'s are the Golem's (`R_max` 9,432 mm, `B_max` 326 mm, `S` 494,080 mm, the largest `S_W` 142,237 s-units with a 507 s-unit attitude part). Both are printed by `landing_real.rs` and `check_determinism.ps1 -Landing`. **f3** `R_max` counts every sprung gear's box whatever the landing-gear aperture's state (conservative: a larger reach only tightens `S` and `S_W`; PR 2's contact body adds gear boxes when deployed, and both route ships are). **f4** Existing fixtures the Phase 1 bounds refuse: WP-F6's `the_static_rotated_chain_drops_out` (review r8's shape: a body 10¹² m below a rotated static frame, its round trip 2.8 km) now asserts the refusal at admission; F6's runtime drop-out stays as a defence that admitted data no longer reaches. WP-F5's spinning 2⁴⁸ µm grid is refused by (a′) as §21 amends F5 §2.4 (a static one is admitted at 2⁴⁸). Two WP-F6 sample cases (`quantum_states.rs`) unbind their world's environments: a rotated frame at the system's origin lies 10¹⁶ mm from the station's (`S_W` 8.1 × 10¹⁰); their quantum outcomes are unchanged. **f5** §3.3 (a)'s parenthetical is read as: the inside test takes the body's own cluster's boxes (corners carried into its frame) and the spheres of nested bodies that hold geometry; the outside test the boxes of the cluster the body sits in and the spheres of sibling bodies that hold geometry (`|c_B − c_C| ≥ r_B + h + S + r_C`); environments farther out follow from the enclosing body's own test by the triangle inequality. A body without environments below it is not tested as a sphere. The inside corners' own carry error through rotated links is added to `S` as ⌈e⌉ mm (0 on the route). **f6** Boundaries: inside at exactly `r_B − S` and outside at exactly `r_B + h + S` are admitted (§17's "each at S admitted"); the fixtures step by 1 µm, the world section's unit, not one s-unit. **f7** The ±2⁶² mm cluster coordinate bound cannot be exceeded through a world section (translations are `i64` µm, depth ≤ 16: below 2⁵⁷ mm), so it is tested on its predicate. **f8** `landing::admit` also runs in `bundle_frames`, so every bundle check refuses what a session refuses; session creation computes it twice (about 95 ms on the route bundle, mostly the boxes). **f9** The archive test re-derives each route support point in its own code from the record's sanitised target in the helper frame the writer recorded (`sim_pack::support_frames`), equal exactly; the springs' axes are 0.0000° from −Z on the Golem, C2 and Gladius. Eight springs of four records change under the sanitation (the Avenger's two rear gears, the Prowler's two phalanges, the Paladin's three gears, the Caterpillar's `hardpoint_turret_bottom`): `CHANGED_BY_F7_PR1` for those ships' support points, none on the route (the route ships' points equal the packs before PR 1). **f10** F8 §3.4 keeps a body frame from binding an environment (an `interior` grid is never a sphere), so §3.3's "body frame binding an empty section" is unreachable; the empty-environment cases are tested in a body's cluster and without a world. **f11** The built-in bundles gain inert landing sections (one sprung gear per support, every length zero; the bytes before kept in `ucsim/builtin/pre-f7/`); their digests change, so `case-parsing.json` and `log.json` are rebaselined; `expected.json`, the substitute's and every frozen baseline are unchanged. **f12** Row F7-1 is `landing::resources::pad_quaternion`; WP-F8's stand-in `placement::pad_orientation` (normalised columns, the `trace > 0` branch) stays until PR 2 replaces it. On the route they agree for the hangars' identity pads and differ by up to 20 lattice steps (about 4 × 10⁻⁸ rad) on Green Glade's four 170° pads (the gate pad `[0, 0, 1069655824, 93583776]` against the stand-in's `[0, 0, 1069655822, 93583796]`): PR 2's rest pose moves the WP-F8 placements by that much. **f13** (review r1 of PR #111, findings 1–2) §3.3 (a′)'s `‖d‖₁` over "`B`'s centre in that link's child frame" depends on the phase once the path crosses a spinning ancestor: a moon's offset can cancel its planet's translation at the epoch and add to it half a revolution later. Above a spinning link the centre is therefore carried as a phase-independent distance bound, `|t + R c| ≤ |t| + |c|` per link with the norms bounded by L1 sums, and charged as `⌈√3 · r⌉` (computed as `r · 1.732051`); nothing is squared, so a nested body far from the root cannot overflow, and only general links form the bound. Static chains are carried exactly as before; on the route nothing changes (Hurston's round trip is its own link). **f14** (review r2 of PR #111, finding 1) f13's bound is conservative: it ignores the spin axis, so a nested body far out in a spinning body can be refused although it fits at every phase (the review's example: a static moon 50,000 km out in a spinning planet placed 50,000 km out under a rotated frame, charged about 1.13 × 10⁹ s-units against a phase-exact figure below 9 × 10⁸). The error is only ever a refusal, never an admission; it changes no figure on the prepared bundles (`landing_real`'s are unchanged by f13); a tighter, axis-aware bound is a follow-up for when content with such nesting exists. For WP-F8's note i30 PR 1 supplies what PR 2's rest pose needs: each pad's origin, `q_pad`, `u_pad` and volume, and each gear's band. **f15** (review r3 of PR #111, finding 1) `R_max`'s hull reach is `⌈‖c‖ + ‖h‖⌉ + 1` decided exactly in integers (`landing::admission::exact_reach_mm`), not F4's binary64 reach, which can round a sum just above an integer down onto it (centre `[200000, 1, 0]`, half extents `[600, 200000, 200]` mm: 400,003, not 400,002). F4's own contact reach is unchanged; the route's figures are unchanged (9,432 and 66,134 mm). **f19** (review r4 of PR #111) The exact test is `d = k² − ‖c‖² − ‖h‖² ≥ 0` and `d² ≥ 4‖c‖²‖h‖²` (round 3's form dropped `k ≥ ‖h‖`, so a centred hull got a reach of 1 mm); checked against an independent ceiling over 157,464 small vectors and in the depth admission's boundary at `S` for a centred hull (13,001 mm), a point box off the pivot (5,001 mm) and the off-centre box (400,003 mm). The route's figures are unchanged. **f16** (finding 2) Admission keeps one static-charge row per cluster, its largest; a cluster whose every link is the identity is decided in linear time from the frames' offsets (every charge zero, the cluster coordinates from the extremes); the per-pair table is produced on demand for the witnesses (`landing::admission::all_charges`). 65,536 one-triangle environments: F7's admission 71 ms in a debug build (the session's other ~6 s are WP-F8's `environment_frames`, which scans the bundle for each section's interior: a follow-up for F8's code, not F7's). Clusters with rotated links are still evaluated pair by pair (`O(F_c × E_c)`; two environments in Phase 1's largest). **f17** (finding 4) The pad and frame-aperture caps are checked on counts before any table is built; a pad or frame aperture holds its section by ordinal (no per-resource copy of the section id), each section's id is hashed once per kind, and a refusal's names are formatted only for the refusal. **f18** (findings 5, 7) The codec's mm conversion refuses a length whose rounded millimetres leave `i64` (no saturating cast). The depth witness's inner margin is `⌊(r_B − |p|) ÷ 1 mm⌋` decided exactly (exactly `S` at the admission edge; the route's 998,988.8 m unchanged). |
