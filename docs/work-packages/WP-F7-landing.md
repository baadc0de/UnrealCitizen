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
   `scenario-verify`, the archive test, every prepared scenario re-written. **No behaviour changes.** Acceptance: §17
   PR 1.
2. **PR 2 — the pad rules.** The rest pose (§4), contact on the gear and the per-triangle far rule (§5), the landed
   state (§6), the Pad grant, spawn and occupancy (§7), content-frame doors (§8), ABI v3.5, registry encoding 6 and
   checkpoint v8 (§9), the corpus, the real-pack rules tests, determinism and cost. WP-F8's stand-in is replaced.
   Acceptance: §17 PR 2.
3. **PR 3 — the approach and the route.** Environment membership (§10), the corridor and its margins (§11), the
   approach brain and the route witness (§12, built for the owner's answer to WP-F6 §16), the C2 clearance runs (§13),
   the contact gate's extension and route coverage (§14), the attached-pad witness, `viewer/verification/WP-F7.md`.
   Acceptance: F0's exit check (§17 PR 3).

Each PR builds, has its own exit and advertises only what it completes. **F7 is done when PR 3 passes.**

**Numbering.** F7 takes the next free numbers when its PR 2 merges. This brief is written against WP-F8 Part A merged
first (F8 takes kinds 7–8, commands 22–25, ABI v3.4, encoding 5, checkpoint v7, `RULES_VERSION` 5, no events):

| Item | F7 |
|---|---|
| Pack section kind | 9 `landing` |
| Commands | 26 `UC_PAD`, 27 `UC_PAD_SPAWN`, 28 `UC_ENV_DOOR` |
| Events (`UcEvent.code`) | 72 `UC_LANDED`, 73 `UC_LIFTED`, 74 `UC_SUPPORT_LOST`, 75 `UC_PAD_VACATED` |
| Capability | `UC_CAP_LANDING` = 262,144 (F8 takes 65,536 and reserves 131,072) |
| ABI | v3.5 (`UcBuffers` and `UcPublication` v3.5) |
| Registry encoding, checkpoint, rules | encoding 6, checkpoint v8 (`UCN1CP08`), `RULES_VERSION` 6 |
| World and terrain schemas | terrain schema 2 (PR 3, §11.2); the world section is unchanged |

If F7's PR 2 merges before F8's, F7 takes F8's numbers and F8 renumbers: whichever merges first takes the lower ones.
F8's broad phase (`uc-rules/src/broad.rs`, WP-F8 §4.5) is shared: whichever lands first owns it (§3.4).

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
| The Lorville pad in Hurston's frame | 1,000,886.575 km from the centre: **886.6 m** above the reference sphere; its up axis within 0.29° of the local radial |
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
- per gear: the **support id** it joins (the vehicle section's `supports[i].id`, one-to-one), and every leaf of
  `VehicleLandingGear` and its `spring`.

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

**The join.** The writer already derives each support point from the gear's attachment and `lengthTarget`
(`sim_pack.rs`). It writes the landing entry with that support's id; a gear without a support, or a support without a
gear, is a writer error naming the ship. The archive test re-derives each support point independently from the record
(attachment, offset, rotational offset, target length) and requires the vehicle section's point exactly; it prints
each spring's axis and its angle to the ship's −Z (expected near 0 for the three ships; §6.2's band is measured along
the body's −Z, Declared).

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
- **Uses.** The id is a pad's registrar key (`Resource::Pad(id)`), the lane of `UC_PAD` and `UC_ENV_DOOR` (§7.1, §8),
  and what a spawn names (§7.3). **Lanes stay disjoint from entities**: a `UC_CREATE` or `UC_PAD_SPAWN` with a
  requested id equal to a content resource id is `DENIED`, and F1's mint cursor skips content resource ids as it skips
  live and tombstoned ones (an amendment of WP-F1's minting rule; tested at a forced cursor).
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
  left out (Declared: a pivot is never below its pad).

### 3.3 Environment boxes

Each environment section's **box**: the integer AABB (mm) of every triangle of every layer, both endpoints of every
aperture included. Computed once; used by membership (§10) and the corridor's gate (§11).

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

**Inputs.** A usable pad (§3.2); a vehicle with a landing section whose gear count `n ≥ 1` and whose landing-gear
aperture is initially open (§5.1); `facing` 0 (the ship's +X along the pad's +X) or 1 (along −X; a half turn about the
pad's up: `q = q_pad ⊗ (0, 0, 2³⁰, 0)`, canonicalised). The client aligns a landing ship's forward with the nearer of
the pad's forward and backward (`sub_145ebe060`); a spawn names it.

**The search.** Let `M = q.matrix()` and `u` its up in ppm (row F7-4). For each gear `i` with support `gᵢ` (mm) and
lengths (§2), the search half-width is `Wᵢ = maxᵢ − minᵢ` mm (the spring's whole travel). Its ray
runs, in the pad's frame, from `O + M·(gᵢₓ, gᵢᵧ, +Wᵢ)` to `O + M·(gᵢₓ, gᵢᵧ, −Wᵢ)`: the pad plane ± `Wᵢ` under the gear's
horizontal position, with the ship's pivot over the pad origin. Points are rotated by F4's `rotate` in s-units and
rounded to mm (row F7-2); the cast is `contact::sweep` with `Shape::Ray` on the `Deck` and `Hull` layers at the
apertures' current collision (§8), through the broad phase. Its first hit, if any, gives `tᵢ` (row F7-3, the existing
`distance_mm`) and the triangle.
- **Supported** when the ray hits and the hit triangle's exact integer normal `n_T` (the `i128` cross product of its
  integer edges) has `n_T · u > 0` (exact `i128`; `|n_T| < 2⁶⁷`, `|u| ≤ 10⁶`). This is the contact gate's support rule
  (`gate.rs`, `supported`: hit and upward), on the exact normal.
- **Surface height** `hᵢ = Wᵢ − tᵢ` mm (the hit's height above the pad plane along `u`).

**The height.** `z* = maxᵢ (hᵢ − gᵢ_z) + G_rest`, with **`G_rest = C + Q` = 3 mm** (F4's clearance and evaluation bound):
the gear with the highest requirement stands 3 mm above its surface, and every other gear hangs above its own. The
pose is `p = O·3,600,000 + rotate(M, (0, 0, z*·3,600,000))` s-units (row F7-8), orientation `q`, zero velocity and
angular velocity.
- **Why 3 mm.** F4's contact treats a triangle at a computed separation `ĝ ≤ 0` as intersecting or held, and a clear one
  keeps the floor `min(C + Q, ĝ)`. A gear point 3 mm above its surface is computed at `ĝ ≥ 3 − 0.9 > Q` (F4's
  evaluation error is below 0.9 mm), so the rest pose is clear by F4's own classes and the ship can lift off or slide.
  WP-F8's stand-in used 1 mm; the 2 mm difference is inside the gate's 2 cm placement tolerance.
- **The gear in contact at rest** are those with `z* + gᵢ_z − hᵢ ≤ Bᵢ` (§6.2's band), so the rest pose's contact set is
  the touchdown rule's.

**Validity**, in this order (each a spawn refusal code, §7.3):
1. every gear supported (else `UNSUPPORTED`);
2. `p` admitted (F4's range) (else `RANGE`);
3. at `p`, every pair (a box of the ship's contact body, §5.1; a triangle returned by the broad phase for the body's
   box grown by `C + Q`) has a computed separation `ĝ > Q`: the ship truly clears everything at rest (else
   `OBSTRUCTED`);
4. no other ship in the pad's frame has a hull-box AABB (pivot ± reach) that overlaps the resting body's (else
   `SHIP_IN_WAY`; §7.4).

**The values on the route** (pivot height above the pad origin along its up; the checks pass unless stated):

| Ship and pad | `z*` | Gear in contact |
|---|---|---|
| Golem on the gate pad `46d590e9` | 2,596 mm (surfaces −50) | all 3 |
| Golem on the Lorville pad `49ea16e7` | 2,653 mm (surfaces +7) | all 3 |
| C2 on the large hangar pad `4cb68bf3` | 16,268 mm | all 3 |
| C2 on the Lorville pad | 16,275 mm | all 3 |
| C2 on the gate pad | 16,268 mm; **refused `OBSTRUCTED`** (its box meets the pad's fixtures) | — |

(Computed for this brief with `contact::sweep`; PR 2's archive test is authoritative.)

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
  ship does not turn at all (§6); no spawn starts held (§4's check 3).

### 5.2 The per-triangle far rule (amends WP-F4 §6)

Each tick's contact asks the broad phase (§3.4) for the triangles whose AABB meets the **swept body box**: the
outward-rounded integer AABB of the pivot's start and end positions (mm), grown by `R + C + Q + 1` mm. A triangle not
returned has a per-axis AABB gap from every point any box can occupy during the tick greater than `C + Q`; its true
distance stays above F4's floor for the whole tick, so it is **not evaluated** in that tick (no class, no interval test,
no commit check). This is sound by F4's own guarantee (its floor is met by the true distance), but it is not
outcome-neutral against F4's full scan in one case: F4's lower bounds can be loose for a triangle that never comes
within `C + Q`, and a full scan may then stop a ship short where F7 does not. F4's and F5's corpus are re-run and must be
byte-equal; a difference is reviewed with this rule (§17 PR 2).

## 6. Touchdown, settling and lift-off (PR 2)

### 6.1 The landed state (canonical, per ship)

Each ship carries `landing { state: Flying | Landed, pad: u32 (ordinal + 1, 0 none), cleared: bool, contacts: u32
(bitmask in support order), since: u64 (tick) }`, initial `Flying` with zeros.

### 6.2 Gear contact

For a ship in a frame that binds an environment section, with its gear deployed and `n ≥ 1` gears, gear `i` is **in
contact** when a ray from its point along the body's −Z, of length `Bᵢ`, hits an upward triangle:
- the gear's point is `p + rotate(M, gᵢ)` in s-units, rounded to mm (row F7-2); the ray's direction is the body's −Z in
  ppm (row F7-4), its end `start − round_half_away(Bᵢ · u ÷ 10⁶)` per component;
- **`Bᵢ = (maxᵢ − targetᵢ) + C + Q`** mm: the spring's extension beyond its target length (Sourced lengths) plus F4's
  clearance and evaluation bound, since F4 keeps a gear point at least its floor above a surface;
- upward: the exact normal test of §4 with the body's up;
- the cast is §4's (`Deck` and `Hull`, current aperture collision, broad phase).

**Landed rule: the client's count.** A ship **touches down** when the number of gears in contact is at least
**min(n, 3)** (Sourced, `sub_142bd6b30`, `sub_14568a620`; the 3 is a client constant). A ship with `n = 0`, or with its
gear not deployed, never lands; it can rest on its hull box under F4's contact, flying.

**Measured along the body's −Z: Declared.** The springs' own axes are carried (§2) and printed; the band is applied
along the body's −Z, the direction a level ship's gear compresses in. Trigger: a ship whose spring axes lean more than a
few degrees from its −Z (the archive test reports the angle).

### 6.3 Transitions

The world's columns (`World::advance`) gain **Landed**: a landed ship takes none of stages 2–5 (`World::environment`
answers a query for it on demand), and keeps zero velocity and angular velocity; its actuation summary is zero (mode SCM, every fraction 0).
- **Touchdown** (stage 6, step 4 of §10.3's order), for an Ordinary ship that stepped this tick, Flying, in an
  environment frame, gear deployed: if its parent-frame velocity has no upward component along its body +Z
  (`v · (M e_z) ≤ 0`, the sign taken exactly from the homogeneous numerators of `M`'s third column, `i128`) and the
  landed rule holds, then:
  - `state ← Landed`, `since ← k`, `contacts ←` the gears in contact, velocity and angular velocity `← 0` (**Declared**:
    the gear absorbs all motion; no sliding once landed);
  - `pad ←` the first usable pad (by ordinal) of the ship's frame whose volume contains its pivot (§3.2), else 0;
  - `cleared ← pad ≠ 0` and the pad's grant holder is non-zero and equals the ship's pilot holder (§7);
  - if that pad has no occupant, `occupant ← (ship, generation)` (§7.4);
  - event `UC_LANDED` (`entity`, `generation`; `actor` = the pad's holder when cleared, else 0; `authority_epoch` = the
    pad's grant epoch, 0 without a pad).
  A climbing ship never lands, so a lift-off is not undone by its own gear still being within reach.
- **Lift-off** (start of stage 3): a Landed ship whose effective latched demand (F4 §3: live, its pilot tuple the
  ship's) is non-zero (any linear or angular component; a precision target other than zero) becomes Flying
  (`since ← k`; `pad`, `cleared`, `contacts` ← 0) and steps stages 3–5 normally in the same tick; event `UC_LIFTED`. A
  demand that pushes into the deck is stopped by the gear boxes, and the ship may touch down again at stage 6 of the
  same tick (`UC_LIFTED` then `UC_LANDED`).
- **Support lost** (stage 6, step 4): every Landed ship's contact count is recomputed; below `min(n, 3)` (a door opened
  under it, §8), it becomes Flying (`UC_SUPPORT_LOST`) and steps normally from the next tick.
- **Commands on a landed ship** (stage 1): an applied `UC_THRUST`, `UC_REFRAME`, `UC_PAD_SPAWN` replacing it, or WP-F6's
  Engage departure makes it Flying (`since ← k`, no event) before the command's own effect; its pad's occupancy is
  re-examined at stage 6 (§7.4). F6's Transit and Settled columns skip F7's stage 6 for that ship, as they skip F5's.

**Gravity while landed.** None is applied: the ship is supported. **The flight model** is not stepped (its state is
unchanged; the reference model keeps none, the substitute model's counter does not advance). Trigger: a model whose
state should evolve on the ground (a later model's spool-down, D21).

**No speed limit on touchdown: Sourced** (the client found none). The route witness reports the touchdown speed beside
the client's `g_collision.vehicle.safeLandingSpeed` default of 18 m/s (`sub_142ec35a0`), as information only.

## 7. The Pad grant, spawn and occupancy (PR 2)

### 7.1 Trusted pad transitions: `UC_PAD` (26)

As `UC_PILOT` carries a ship's FlightControl (WP-F4 §3), `UC_PAD` carries a pad's registrar lease into the rules.
- **Header:** `entity` = the pad's resource id (its lane), `generation`, `frame` and `frame_epoch` zero. **Payload:**
  `holder u64` (0, the actor or zero when free), `pad_epoch u64` (8, the registrar's epoch after the transition, ≥ 1);
  every other byte zero. Out of range: `UC_BAD_COMMAND` at admission.
- **Applied** when the pad exists and `pad_epoch` exceeds the stored epoch: `(holder, epoch) ← (holder, pad_epoch)`.
  An older or equal epoch is a terminal `STALE`; an unknown pad `DENIED` (result 0).
- **A bound session refuses it from callers** (`trusted_ok`, `UC_BAD_COMMAND`). The session submits it itself: after
  each step it reads `registrar.lease(Pad(id))` for every pad of its content and queues a `UC_PAD` system command (no
  lane, no receipt; one per pad, a newer replacing a queued older) when the epoch advanced, exactly as
  `Host::submit_pilot` does (`session.rs`). A renewal keeps the epoch and submits nothing. An unbound session (offline,
  corpus) accepts `UC_PAD` from its caller.
- The lease's TTL and renewal are N5's adopted rows (600 ticks; the holder renews at 300 left). An expiry is a
  transition like a release (holder 0, the epoch advanced).

**The pad's canonical state**: `holder u64`, `epoch u64`, `occupant (ship u64, generation u32)` (zero when none),
initially all zero.

### 7.2 What the grant gates

- **Spawn** (§7.3): only for the pad's holder.
- **Touchdown**: never refused; it is **cleared** when the pad's holder is the landing ship's pilot (§6.3), and the
  publication and `UC_LANDED` say so. ATC enforcement (refusing or impounding) is Phase 2's (owner question 3, §22).
- **Occupancy** is physical, not a grant: it is set at a spawn or a touchdown and cleared when the occupant leaves
  (§7.4), whoever holds the grant. A release while the pad is occupied is allowed and keeps the occupant.
- **The grant and the pad's frame.** The grant is keyed by the pad's identity, never by a position. Every pad test (the
  volume, the rest pose, contact) runs in the pad's own frame's coordinates, so a pad in a hangar under a spinning body
  (Lorville's: hangar → city → Hurston) behaves as one at rest: Hurston's spin moves the frame, not the test (F5 §2.3,
  carried children). A landed ship has zero velocity in that frame and turns with the body. The corridor (§11) is fixed
  in the body frame for the same reason.

### 7.3 Spawn on a pad: `UC_PAD_SPAWN` (27)

A create whose pose the rules compute.
- **Header:** `entity` = a requested id, or zero to mint (the lane, as `UC_CREATE`'s); `generation`, `frame` and
  `frame_epoch` zero. **Payload:** `actor u64` (0), `pad u64` (8, a resource id), `content u32` (16, a vehicle
  ordinal), `facing u32` (20, 0 or 1); every other byte zero. `actor` and `pad` non-zero; in a bound session `actor` must
  be the session's actor (`UC_BAD_COMMAND` at admission otherwise).
- **Execution** (stage 1, log order), after F1's create preconditions (a requested id live, tombstoned or equal to a
  content resource id is `DENIED`, result 0). The first failing check is the receipt's code, `DENIED` with
  `result = (27 << 32) | code`, the state unchanged:

| Code | Name | When |
|---|---|---|
| 1 | `UNKNOWN_PAD` | no pad has that id |
| 2 | `NOT_A_VEHICLE` | `content` is not a vehicle ordinal |
| 3 | `UNUSABLE_PAD` | the pad is unusable (§3.2) |
| 4 | `NO_GEAR` | the vehicle has no gear, or its gear is not deployed (§5.1) |
| 5 | `NOT_HELD` | the pad's holder is zero or not `actor` |
| 6 | `OCCUPIED` | the pad has an occupant |
| 7 | `UNSUPPORTED` | §4 check 1 |
| 8 | `RANGE` | §4 check 2 |
| 9 | `OBSTRUCTED` | §4 check 3 |
| 10 | `SHIP_IN_WAY` | §4 check 4 |

- **Applied:** a ship is created in the pad's frame at `rest(content, vehicle, pad, facing)`, with F1's create fields,
  Landed (`pad` = this pad, `cleared` = true, `contacts` = the rest pose's, `since` = k), no pilot, and becomes the
  pad's occupant. The receipt is the create's (`APPLIED`, result its id). No `UC_LANDED` is emitted.
- **The checkpoint validator** accepts tag 27 with codes 1–10 on a `DENIED` receipt, beside F6's tag 21 (an amendment of
  the receipt contract, WP-F1 and WP-F6 §13).
- **The game** (F9) places a scenario's pad placements with it, under the pad's grant, and its ship identity under the
  requested id (§21).

### 7.4 Occupancy and vacating

At stage 6, step 5 (§10.3), for every pad with an occupant, in ordinal order: the occupancy ends when the occupant's
incarnation is gone (destroyed or re-created), its frame is not the pad's, or its pivot is outside the pad's volume.
Then `occupant ← 0` and event `UC_PAD_VACATED` (`entity`, `generation` of the former occupant; `actor` = the pad's
holder; `authority_epoch` = its epoch). A ship that lands on an occupied pad records the pad but does not displace the
occupant.
- **Departure, end to end:** lift-off (§6.3) → the climb leaves the pad's volume (Green Glade's gate pad: 32 m up) →
  `UC_PAD_VACATED` → the holder releases its lease → `UC_PAD` with holder 0. The rules never release a registrar lease.
- **No ship-against-ship contact** (Declared): F4 left it to F7, and D22 gives it to AVBD (Phase 2). F7 refuses a spawn
  onto an occupied pad or into another ship's box (§4 check 4) and does nothing else between ships.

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
| 4 | `DOORWAY_OCCUPIED` | a close, when the aperture's closed triangles meet a ship's contact body (§5.1, computed `ĝ ≤ C + Q` at the stage-1 pose) or a walker's capsule (F8's occupancy test) in that frame |

  An order to the state the aperture is already in is `APPLIED` and changes nothing.
- **Instant: Declared.** The environment's door clips and timings are not in the pack (F8's `interior` section carries
  them for ships only), so an applied order switches the collision at once. Trigger: a ship or walker in a door's sweep
  while it moves; consequence: the door has no travel time (the close's occupancy check keeps it from closing onto a
  body).
- **No grant: Declared.** In one session nothing contends for a hangar door; a registrar `Door` resource for content
  apertures is Phase 2's (as F8 §6.1 for ship doors). The route opens the roof by order after its pad grant (§12).
- **Which aperture to open** is found from data, never by name: `landing::column_apertures` (§11.3) returns the
  apertures that block a path.

## 9. ABI v3.5, encoding 6, checkpoint v8 (PR 2)

**Capability** `UC_CAP_LANDING` = 262,144 covers the three commands, the four events and the three arrays. Record
versions stay 3; every new record carries its size and version (F1's extension rule).

**Commands.** `UC_PAD`, `UC_PAD_SPAWN`, `UC_ENV_DOOR` as §7–§8 state; their header `frame` and `frame_epoch` must be
zero (admission, as F4 requires of `UC_PILOT`, `UC_DEMAND` and `UC_QUANTUM`). `trusted_ok` refuses `UC_PAD` from a bound
session's callers and requires `actor` = `UcConfig.actor` for the other two.

**Events.** 72 `UC_LANDED`, 73 `UC_LIFTED`, 74 `UC_SUPPORT_LOST`, 75 `UC_PAD_VACATED`, `request_id` 0. They follow the
tick's command events and F6's quantum events, in this order: `UC_LIFTED` per ship in id order (stage 3), then
`UC_LANDED` and `UC_SUPPORT_LOST` per ship in id order (stage 6), then `UC_PAD_VACATED` per pad in ordinal order.
`UC_EVENTS_PER_TICK_MAX` grows by `2 × 65,536` (a ship lifts and lands in one tick at most) plus `65,536` (one vacate per
pad; pads are at most 65,536, §15), to **393,600** = 3 × 128 + 6 × 65,536 (amends WP-F6 §8.1 and the checkpoint
validator's watermark bound).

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

**Restore** validates, besides everything before it (every derived value equal to its recomputation, as WP-F6 §8.2):
- **Flying**: `pad`, `cleared`, `contacts` zero; `since ≤ K`.
- **Landed**: the ship in an environment frame with its gear deployed; velocity and angular velocity zero; `since ≤ K`;
  `contacts` equal to §6.2's recomputation at the restored state and content state, with at least `min(n, 3)` bits;
  `pad` equal to the volume recomputation (§6.3); `cleared` only with a pad; not in Transit or Settled.
- **Pads**: ordinals in range; `epoch = 0 ⇒ holder = 0`; an occupant is a live ship of that generation, Landed with
  `pad` = this pad, in its frame, its pivot inside the volume (the vacate rule's closure, so the next tick vacates
  nothing a restore could hide); a sparse row equal to the initial row is refused (canonical encoding).
- **Frame apertures**: only an aperture that `UC_ENV_DOOR` could have changed (resolved, carrying no pad) may differ.
- The golden bytes (`canonical_encoding_golden_bytes`) and the malformed set are written from this text.

## 10. Environment membership: entering and leaving environment frames (PR 3)

A ship has contact only with its parent frame's environment (F4). F7 decides when a ship's frame becomes an environment
frame, by its end state at stage 6, as F5 does for bodies.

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
  since a body is a membership frame), so carrying into `E` is F3's exact link algebra.

### 10.2 Lookahead entry and exit (Declared)

For a ship with pivot `p` and velocity `v` carried into `E`'s coordinates (s-units, v-units), and `E`'s box (§3.3,
mm × 3,600,000):
- **The reach** `L = R + V + A`: `R` the contact body's reach (§5.1) in s-units; `V = |vₓ| + |v_y| + |v_z|` (one tick's
  travel, an upper bound on its Euclidean length); `A = 2⁴²` s-units (1.22 m), above any one tick's change of
  displacement (`√3 (2⁴¹ + 2³¹) < 2⁴²` v-units: thrust and aerodynamics each at most 2⁴⁰ per body axis, gravity at most
  2³¹ per component, F4 and F5's bounds).
- **Entry** (a ship in `F` with candidate `E`): when on every axis `lo − L ≤ pᵢ ≤ hi + L` (exact `i128`). Then no box
  point can reach `E`'s box during the next tick unless the ship is already in `E`: by induction a ship that started
  outside enters `E` at the latest on the tick before its body can touch any of `E`'s geometry, so F4's contact sees
  `E` on every tick it matters. Several candidates qualifying: the first by frame id.
- **Exit** (a ship in `E`): when on some axis `pᵢ < lo − L − h` or `pᵢ > hi + L + h`, **`h` = 1 m** (3.6 × 10⁹
  s-units); it moves to `P(E)`.
- **On the route.** Lorville's hangar box top is 123.5 m above its pad; a descending Golem enters the hangar's frame
  when its pivot is within `R` (9.4 m) + its tick's travel + 1.2 m of that top, a C2 within 66.1 m + its travel + 1.2 m.
- **What is not claimed.** No bound on chatter beyond the band `h`: a ship accelerating hard near the threshold can exit
  and re-enter on consecutive ticks; each is one committed crossing. A ship created, reframed or arrived inside an
  environment's reach in another frame enters at stage 6 of that tick, possibly already meeting geometry (F4's start
  classes then apply: it moves out or along, or holds).

### 10.3 Stage 6, in order

For each Ordinary ship (F6's Transit and Settled columns excepted), in persistent-id order:
1. **F7 exit**: in an environment frame `E` beyond its exit threshold → reframe to `P(E)`;
2. **F5's crossings** (exits, then entries), as F5 §2.5;
3. **F7 entry**: the first qualifying candidate → reframe into it;
4. **F7 landing**: touchdown or support lost (§6.3);
Then, over all pads in ordinal order:
5. **vacating** (§7.4).

PR 2, which lands before membership, has steps 2, 4 and 5 in this order; PR 3 adds steps 1 and 3.

Each reframe is one ordinary reframe (F4's `carry`): the membership and own-frame epochs increment once; any denial
(range, link check, rate, depth, an exhausted epoch) refuses that step, keeps every step already committed, and the
next tick tries again (F5's policy). An entity whose walk is `OutOfRange` skips steps 1–4, as it skips F5's. Bodies and
walkers are not moved by steps 1 and 3 (walkers keep F8's own relocation).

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
  containing texel (rows clamped at the poles, columns wrapped).
- **The ship's reach** `R` (§5.1; Golem 9,432 mm, C2 66,135 mm) and the **tube radius `ρ = 2R`**: the brain's tracking
  bound `R` (§12.2) plus the ship's own extent.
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

`plan(content, ship asset, start: (frame, pos), pad, facing) → Result<Corridor, Refusal>`:
1. **Capability.** The ship must hover at the gate: `flight::query` capabilities with the environment sample at the gate
   say `hover` (F0's seam: a later model without VTOL refuses here, `NOT_VTOL`).
2. **The gate `T`** = `P_B + U_B·H`, on the pad's up axis, with `H = max(H_box, H_map)`:
   - `H_box`: the height of `E`'s box above the pad along its up (the maximum over the box's eight corners of
     `(corner − O)·u_pad`, exact) plus `R`: the terminal column starts above the hangar's geometry. Lorville: 123.5 m +
     `R`;
   - `H_map`: the height that puts `T`'s altitude at `T(P_B) + ρ + M_req`: `⌈(need − alt(P_B)) × 10⁶ ÷ c⌉` µm with `c`
     the floor of `U_B · P̂_B` in ppm (refused below 990,000 ppm: a pad leaning more than 8° from the radial,
     `PAD_LEANS`). `T`'s computed margin (step 5) must then meet `M_req`; a rounding shortfall `s` raises `H` by `s + 2`
     µm once, and a second shortfall refuses (`GATE`; not expected, tested by forcing it).
3. **The cruise altitude** `h_c = max(alt(T), max over the arc's waypoints of T(x) + ρ + M_req + s_chord)`, where the
   arc is step 4's and `s_chord = ⌈Δ² ÷ (8 R_body)⌉` µm bounds a chord's sag below its endpoints.
4. **Waypoints**, all at spacing at most **Δ = half the smallest texel dimension** over the corridor's latitude range
   (`π R_body ÷ H_tex` north–south, `2π R_body cos φ_max ÷ W_tex` east–west; Lorville: 1,533.98 m), refused when `ρ > Δ`
   (`POLE`: the 3 × 3 block would not cover the tube):
   - `S` (the start) → `S′`, radially to altitude `h_c` (climbing or descending), sampled every Δ;
   - `S′` → `A′` along the great circle at `h_c`: `k = ⌈ω (R_body + h_c) ÷ Δ⌉` chords, `ω` the angle between their
     directions; points by spherical interpolation in `f64` (row F7-6), each scaled to radius `R_body + h_c` and rounded
     to s-units; refused when `ω > π − 10⁻²` (`ANTIPODAL`);
   - `A′` → `T`, along `−U_B`, where `A′ = P_B + U_B·H_c` with `H_c` from step 2's formula for altitude `h_c`;
   - **the terminal column** `T` → the rest pose (§4), along `−u_pad` in the pad's frame: **exempt from the map**. The
     coarse map reads 12.3 m above Lorville's pad (§1); the column is governed by contact with `E`'s geometry, with the
     doors `column_apertures` returns open.
5. **Margins**, exact integers: for each waypoint `x`, its altitude `a = r̂ − R_body` (µm; `r̂` by F5-1/F5-2 from the
   s-unit norm), `margin(x) = a − T(x) − ρ`. **The corridor margin** is `min margin(x) − s_chord` over every waypoint
   but `S` itself when `S′` is above `S`: a start below the required margin cannot be helped, and the climb from it is
   vertical; `S`'s own margin is reported as the start margin. The corridor is admitted when its margin is at least
   `M_req` (else `MARGIN`, naming the waypoint and texel).
6. **`column_apertures`**: the ship's contact body swept down the terminal column against `E` with every aperture at its
   current state; each aperture whose object blocks is listed, the sweep repeated with it open, until clear; an aperture
   that cannot open (§8 codes 2–3) refuses (`COLUMN_BLOCKED`). Lorville: exactly the roof, `child/15` (asserted
   structurally in the archive test: one aperture, initially closed, that clears the column when open).

The corridor records its waypoints, `ρ`, `M_req`, `H`, `h_c`, the corridor margin and where it occurs, and the column's
apertures. Its arithmetic is integers except the texel selection (F3's) and the interpolation's `f64` (row F7-6).

**How it composes.**
- **F5:** the corridor is in the body frame, where F5 carries children without inertial terms; the sample (gravity, air
  density, wind 0) acts on the ship through the model. Below 10 km gravity is exactly `g₀` (F5 §3.2); the hangar's grid
  gravity takes over inside the hangar frame (−9.81 m/s² along its −Z, 0.29° from the radial).
- **F4:** the brain flies by `UC_DEMAND` in precision mode (velocity targets in v-units, clamped to SCM); the reference
  model's limits and F5's aerodynamics decide what the ship achieves; contact governs the terminal column.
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
(§19).
- **Level first:** angular demands (proportional, clamped) turn the body +Z onto `U_B` and the body +X onto the pad's
  facing; translation waits until the tilt is below the tube's tolerance.
- **Track:** for the current segment, a velocity target along it at SCM (precision mode, the SCM clamp) plus a cross-track
  correction proportional to the deviation, capped; the next segment starts when the ship passes its start's plane.
- **Brake** into the gate and down the column: the target speed is `min(SCM, √(2 a_b d))` toward the next stop, `d` the
  remaining distance, `a_b` a comparison input; the last metres at a creep speed; zero demand once Landed.
- **Tracking bound:** every tick the pivot's distance to the current segment is at most `R` (asserted by the witness).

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
- **the atmospheric descent** from 50 km at F6's exit velocity (the engage speed, 1,500 m/s), braked by the brain within
  the reference model's limits and F5's drag;
- **the cruise** at the brain's speed (SCM 203 m/s for the Golem: about 50 minutes to 3.6 hours of simulated time at
  the extremes, 180,000 to 770,000 ticks; at its `maxSpeed` 1,010 m/s about 10 to 43 minutes): the witness uses
  maximum mode for the cruise, and its length makes it a `uc-bot` run only, not a corpus case;
- the margin over the whole ground track, recorded per segment.
**F7 removes** nothing of option (a) but its start; the corridor rule is the same function.

### 12.5 The route witness

`uc-bot --landing-route RECORD [BUNDLE]` and a `ucsim` test, through the C ABI with the test registrar bound (a real
pad lease), on Windows and Linux (`check_determinism.ps1 -LandingRoute RECORD`). It reads the migrated `phase1_route`
record (WP-F8 §8: the Golem the pilot on `46d590e9`, Lorville's pad free) and runs:
1. claim the gate pad's lease; the host's `UC_PAD` applies (tick `k_g`);
2. `UC_PAD_SPAWN` the Golem there (tick `k_s > k_g`): Landed, occupant, `cleared`;
3. claim the pilot seat (FlightControl); lift off; `UC_PAD_VACATED`; release the lease; `UC_PAD` holder 0 applies;
4. leave the station frame into L1's (one committed exit);
5. F6's orders: target Hurston, spool, calibrate, engage; `QT_ARRIVED` in Hurston's frame;
6. the middle leg for the chosen option (§12.3 or §12.4);
7. claim Lorville's pad lease (renewed every 300 ticks while held); `UC_PAD` applies (tick `k_l`);
8. plan the corridor; open `column_apertures` by `UC_ENV_DOOR`; fly it; enter the hangar frame (one committed entry);
9. touch down: `UC_LANDED` with `cleared`, the pad Lorville's, all three gears in contact (the gear-support decision),
   velocity zero (tick `k_t > k_l`); the brain's demand zero;
10. release Lorville's lease (`UC_PAD` holder 0; the Golem stays the occupant).

**Witness lines** (equal on both targets): every grant tick and epoch, the spawn and touchdown ticks with their
receipts and events, every frame crossing with its tick, the corridor's margin and waypoint count, the flown minimum
margin (`alt − T(x) − R` over every flown tick in `B` before the column) and where, the maximum tracking deviation,
the touchdown speed, the final state hash. The record (`viewer/verification/WP-F7.md`) states `k_g < k_s`, `k_l < k_t`,
both releases after, and `M_req`.

## 13. C2 clearance runs (PR 3)

**Scenario.** `phase1_clearance` (WP-F8 §8's split: today's `phase1_route` under a new id, the pilot C2 on the large
hangar's pad, a second C2 on Lorville's, the Golem on the gate pad). If F8's PR 2 has not merged when F7's PR 3 starts,
F7's PR 3 makes that split (F8's §8 text, verbatim) and F8 drops it.

**The run.** `uc-bot --clearance RECORD [--vehicle <record>] [--placement <id>]` (`uc_conformance::clearance`), on both
targets (equal reports). For each selected placement (by default every C2 placement), in its environment `E`, with the
ship at `rest(…, facing 0)` (§4):
1. **Gear.** The gear-support decision (every gear supported, and in contact by §6.2), each gear's surface object, its
   gap and its normal; and the **gear geometry**: each object of the vehicle's landing-gear aperture at its open
   endpoint, as its AABB in the ship frame (a box on the ship), its margin to `E`.
2. **Approach.** Five candidate paths in the pad's frame, each from outside `E`'s box (`R` + 1 m beyond the face it
   crosses) to the **hover point** `d_z ÷ 2` above the rest pose, then straight down to rest: vertical (+`u`), and
   horizontal along ±X and ±Y at the hover height. For each: `column_apertures` on the path (the doors it needs open),
   then the swept contact body with them open: **clear** or **blocked** (the first blocking object). Expected: Lorville
   clear vertically with the roof open; the large hangar clear along +X with its front door open.
3. **Door.** For each aperture a clear path needed: its margin to the ship along that path.
4. **Elevator.** The pad's `motion`: the ship at rest on the pad, translated with the pad from its open endpoint to its
   closed one in a straight line (the clip's path is not carried: Declared, a comparison input), against `E` without
   the elevator's own aperture objects (they move with the ship), the other apertures at their initial state. Lorville:
   104.0 m of travel; the large hangar: 64.0 m.
5. **The parent environment.** The large hangar's approach parent binds Green Glade's exterior: for its paths, the same
   sweep carried into the station's coordinates through the interior's world link (F3's declared identity join, owner
   question 2) against the exterior environment, reported separately.

**The margin per obstacle.** A path is cut into straight pieces of at most 25 m, each sampled as F4 samples one tick's
motion (spacing 100 mm, so at most 251 samples, within F4's 256); at each sample every pair (a box of the body, a
triangle the broad phase returns near it) gets F4's computed separation `ĝ`. An obstacle is an environment object; its **margin** is `min ĝ − Q` over its triangles and
the path's samples, a guaranteed lower bound on the distance, in mm, with the sample where it occurs. The report lists,
per phase, every aperture involved and the twenty smallest margins, and the minimum over all objects:
`clearance <scenario> <placement> <phase> <path> object=<id> aperture=<id|-> margin_mm=<n> at=<sample>`.

**What it does not claim.** The margins are lower bounds (F4 §6: no slack bound); a margin below zero is a reported
contact (an obstruction on that path). The run measures; no rule depends on it.

## 14. The contact gate's extension and route coverage (PR 3)

The gate (`scripts/contact_gate.ps1`, `uc_conformance::gate`, WP-N6) keeps its tolerances and its comparison
(**unchanged**, register row "Contact gate tolerances": 2 mm separation and boundary band, the normal rule).
- **Selection.** F8's `-Vehicle` and `-Placement` (WP-F8 §8), plus **`-Pad <landing-area GUID>`** for a vehicle with no
  placement in the selected environment: the script's environment queries use that pad and the vehicle's pack shapes;
  the vehicle-frame queries are not run (they need the ship's actor and are covered where it is placed). The PIE half
  loads only the environment's level for such a run.
- **Route coverage named.** Every environment query carries the pad it covers (the existing `e/landing/{n}`,
  `e/pad/{n}`, `e/random/{n}`, and F7's groups below). The run writes `coverage.txt`: for each selected route pad, its
  queries by id, how many were compared, uncovered (each with its reasons) and in disagreement. **The run fails** if any
  query of a selected route pad is uncovered, or if a selected pad has no compared query.
- **F7's query groups** (environment frame, per selected pad):
  - `e/rest/{n}/gear/{id}`: §4's search rays at the rest pose, with the decision `e/rest/{n}/all_gear_supported` (the
    gate's own support rule);
  - `e/rest/{n}/hull`: the rest pose's hull box swept down 2 × (C + Q) mm (it must not hit);
  - `e/approach/{n}/{path}`: the clear approach paths of §13 as hull-box sweeps (in segments of at most 10 m, the gate's
    probe scale), with their apertures posed open through the game's door path;
  - `e/elevator/{n}`: §13's elevator sweeps, **rules-only** (Unreal cannot exclude the moving platform from its own
    collision), listed as uncovered with that reason and not counted for route coverage.
- **The attached-pad witness** (F3's "risk for F7", F10 §9): for each pad with `motion` in the selected environment, the
  PIE half poses its aperture at each endpoint through the game's door path and compares the pack's endpoint transform
  with the pad's transform as Unreal places it (the platform bone's world transform composed with the authored
  attachment offset, as the game composes it): position within 2 cm, the full orientation within 0.1°, and the three
  unit-axis endpoints within 2 cm (F10's fixed-pad tolerances). A downward trace from 1 m above the mapped pad origin
  hits the platform's own collision within 2 cm of the pad plane minus the surface height `hᵢ` the rules find there
  (§4's ray at the pad origin). This settles whether the environment writer's attachment composition
  (`metadata.rs:182-191`, without `K`'s conjugation) is right; a failure is a writer fix, not a tolerance.
- **The runs that gate F7:** `phase1_route -Vehicle DRAK_Golem -Environment 0` (the gate pad, the departure pad's
  coverage); `phase1_route -Vehicle DRAK_Golem -Environment 1 -Pad 49ea16e7-…` (Lorville's pad, the landing area's
  coverage, environment-only); `phase1_clearance -Vehicle CRUS_Starlifter_C2 -Environment 2` and `-Environment 1` (the
  C2's rest, approach and attached-pad witnesses in both hangars).

## 15. Admission and bounds

At session creation, besides §2 and §3:
- pads per bundle at most 65,536; frame apertures per bundle at most 2²⁰ (the content state's encoding bound);
- a vehicle's gear at most 32; its gear boxes within F4's admission;
- environment boxes: F8's section extent bound (±2²⁵ mm) applies;
- a landing area's pad usable (F3's landing areas name pads; an unusable one refuses the bundle, since a route names
  it to be landed on).
The corridor's own bounds (§11.3) refuse a plan, not a session.

## 16. Determinism

Everything that enters state is an exact integer or F4's quantised arithmetic, or one of these `f64` paths, each under
§3's contract (`libm`, no FMA, a fixed order) and quantised once:

| Path | When | Quantised to |
|---|---|---|
| Pad basis → quaternion (F7-1) | once per pad, at session creation | F4's canonical quaternion |
| Ray casts (`contact::sweep`, `Shape::Ray`) | rest, gear contact | whole mm (F7-3) |
| Contact on the body | stage 5 | F4's rows, unchanged |
| Spherical interpolation (F7-6) | corridor planning (not state) | s-units |
| The texel (F3) | corridor planning | a texel index |

**Witnesses** (`scripts/check_determinism.ps1`, both targets, a `uc-conformance` line each): pad quaternions for the
route's six pads and synthetic bases at Shepperd's branch boundaries; rest poses (the route's and synthetic: a ramp, a
step under one gear, a recess, facing 1); gear-contact counts at the band's edge and one mm beyond; the far rule's
selection on the exterior; corridor waypoints and margins on a synthetic body (seam, poles refused, an antipode refused);
the landing corpus; the route witness (`-LandingRoute`) and the clearance report (`-Clearance`) on the prepared records.

### 16.1 Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F7-1 | a pad's basis (ppm) → quaternion: `f64`, Shepperd's method, then F4 row 8 | once per pad | F4 row 8 | usable bases only (§3.2) |
| F7-2 | a point in s-units → mm for a ray's start; a ray's end `start − round(B · u ÷ 10⁶)` per component | stages 1, 6 | half away | mm within `i32` (the section's range) |
| F7-3 | a ray's hit distance `round(t × |travel|)` | stages 1, 6 | `libm::round` (existing) | ≤ the ray's length |
| F7-4 | an up axis in ppm from a quaternion's matrix: `round(10⁶ × numerator ÷ q·q)` | stages 1, 6 | half away | ≤ 10⁶ |
| F7-5 | a point carried into a pad's or an environment's frame | stages 1, 6 | F4 row 9 | F3's link bounds |
| F7-6 | corridor directions and spherical interpolation in `f64`, scaled and rounded to s-units | planning | half away | positions admitted |
| F7-7 | the landing section's lengths: `f32` → mm | writer | F2's rule (half away from the widened `f64`) | ≤ 2²⁰ mm |
| F7-8 | the rest position `O + rotate(M, (0, 0, z*))` | stage 1 | F4 row 6 | admitted range |

## 17. Tests and exit checks

### PR 1

- **`uc-pack`:** the `landing` codec round trip; refusals (non-finite bits, lengths out of order, a gear count beyond
  32, trailing bytes); a pack without `landing` refused under the new requirement (`uc-rules` `tests/landing.rs`,
  `ucsim` `tests/pack.rs`).
- **Archive test** (`scviewer-core/tests/landing_data.rs`, ignored, run at prep): the inventory agrees with the record
  schema both ways for the Golem, C2 and Gladius; every U leaf through F2's conversion after the client's sanitation,
  every C leaf bit for bit; each support point re-derived from the record equals the vehicle section's exactly; the
  spring axes' angles printed.
- **Content resources:** ids for the route bundle printed; zero and colliding ids refused (synthetic table); a requested
  id equal to a resource id `DENIED`, and the mint cursor skipping one (forced cursor); the pad table (Green Glade 4,
  Lorville 1, large hangar 1; usable; the gate pad's quaternion against an independent `f64` computation; an unusable
  scaled pad and a reflected one in a synthetic section); environment boxes (§1's values).
- **Broad phase** (if F7 lands it): F8 §4.5's tests; every ray through it equals `contact::sweep`'s full scan on the
  route's environments.
- **Prep and verify:** every prepared scenario re-written; `scenario-verify` refuses a vehicle pack without `landing`,
  with two, or under another id; the digests recorded on both targets.
- **No behaviour change:** the corpus compared with the frozen witnesses: every case byte-equal, the changed content
  digests the only classified changes.

### PR 2

- **Rest** (`uc-rules` `tests/rest.rs`): synthetic exact cases (a flat deck: every gear `G_rest` above; a step under one
  gear: the highest requirement decides and the others hang; a recess of 50 mm under one gear within the band: all in
  contact; beyond the band: not in contact; no upward face: `UNSUPPORTED`; a downward face hit first: `UNSUPPORTED`;
  facing 1; a rotated pad); each refusal with the state unchanged. **Real packs** (ignored, at prep): §4's table to the
  millimetre, the C2 on the gate pad `OBSTRUCTED`.
- **Contact on the gear** (`tests/contact_gear.rs`, extending F4 PR 2's): a descent onto the platform pad stops on the
  gear with the hull box clear; a maximum-speed descent does not tunnel a gear point; a gear point on a pad's edge; a
  tilted ship touching with one gear is blocked and not landed, and lands when levelled within the band; a yaw about the
  deck's normal proceeds on the ground and a pitch into it stops; F4's own cases unchanged with the gear stowed (a
  vehicle without gear).
- **The far rule:** F4's and F5's corpus byte-equal; the exterior's selection against a full scan on random poses (the
  same outcome on every pose where no excluded triangle's computed separation is below `C + Q`, and the full scan's
  outcome otherwise reported).
- **Landed state** (`tests/landing_state.rs`, scripted motion by `UC_THRUST` so the cases are model-independent, and
  again under both flight models): touchdown at speed; a climbing ship within the band never lands; lift-off by a demand,
  and `UC_LIFTED` then `UC_LANDED` in one tick when pushed down; support lost when a door opens under a ship (a synthetic
  floor aperture); `UC_THRUST`, `UC_REFRAME` and an Engage on a landed ship; a landed ship stays bit-identical for 36,000
  ticks in Lorville's hangar (body-fixed, grid gravity) and on the gate pad (no gravity); swapped ids.
- **The grant** (`tests/pad_grant.rs`, and `ucsim` through the C ABI with the test registrar): `UC_PAD` applied, stale,
  unknown; a bound session refusing it from callers and submitting the registrar's transitions itself (claim, renewal
  with no transition, release, expiry); spawn: every code 1–10 with the state unchanged, the tagged receipts recovered
  through a checkpoint; cleared and uncleared touchdowns (holder the pilot, another actor, none); occupancy and every
  vacate cause (volume, frame, destroy, re-create); a second ship landing on an occupied pad.
- **Doors:** `UC_ENV_DOOR` every code; the roof opened clears the column; a close onto a ship or a walker refused.
- **ABI v3.5:** layouts in Rust and C; v3.4 callers get none of the arrays; mixed coverage `UC_INVALID`; guard bytes;
  the game builds and its corpus run equals `uc-bot`.
- **Encoding 6 and restore:** golden bytes; restore-equal round trips at every boundary of every landing case; the
  malformed set (a landed ship with velocity, a wrong contact mask, an occupant not landed on its pad, a sparse row
  equal to the initial one, a changed elevator aperture, v7 magic).
- **Corpus** (model-independent fixtures on a synthetic world with a station, a hangar and pads, `uc-pack` fixtures):
  `pad-grant`, `pad-spawn`, `touchdown`, `liftoff`, `env-door`, `support-lost`; flight-dependent `landing-flight` per
  model. `NEW_IN_F7` classified; `check_determinism.ps1` equal on both targets.
- **F8's tests switched** (§4) and re-run.
- **Cost** (§18).

### PR 3 (F0's exit check)

- **Membership** (`tests/membership.rs`): lookahead entry from above and from the side at several speeds; never a contact
  missed (a maximum-speed descent into the hangar frame from outside its reach); exit beyond `L + h`; a ship created
  inside the reach; refusal paths (range, depth, exhausted epochs) committing nothing; the city-frame candidate; F5's
  crossings and F7's in one tick in §10.3's order.
- **Corridor** (`tests/corridor.rs`): a synthetic body and map against an independent oracle (exact margins; the 3 × 3
  block; chords' sag); the gate's two terms; `NOT_VTOL` with a ship that cannot hover; `POLE`, `ANTIPODAL`, `PAD_LEANS`,
  `MARGIN`, `GATE` (forced), `COLUMN_BLOCKED`; the route's corridor (archive, at prep): `M_req`, `H`, `h_c`, its margin.
- **Route witness** (§12.5) for the owner's option, on both targets, equal; each step asserted. **F0's items:**
  - *Pad grant:* `k_g < k_s`, `k_l < k_t`, the two releases applied after (`UC_PAD` holder 0), no expiry;
  - *corridor margin:* the designed margin ≥ `M_req` and the flown minimum margin recorded;
  - *gear-support decision:* `UC_LANDED` on Lorville's pad with all three gears in contact and every hit upward, and the
    gate's `e/rest/…/all_gear_supported` agreeing with Unreal (below).
- **Clearance** (§13): the reports for the C2 in both hangars on both targets, equal; every phase present; the expected
  clear paths; every margin recorded in `WP-F7.md`.
- **Contact gate** (§14): the four runs with zero disagreements; route coverage named for `46d590e9` and `49ea16e7`
  (every query compared, none uncovered); the attached-pad witness passing for both hangar pads at both endpoints.
- **Seam:** the landing corpus and the route's approach-and-touchdown segment (from Hurston's frame) with the substitute
  model, through the same consumers.

## 18. Cost

µs per entity-tick on Windows and Arch, against §2.4's 3 µs at p99, beside F4's and F5's figures: 1,000 ships landed on
synthetic pads (stage 6's rays only); 1,000 ships hovering 10 m above Green Glade's exterior deck (the broad phase and
the body's contact); 1,000 ships flying a corridor in Hurston's frame (membership tests only). The broad phase's build
time and memory for `phase1_route` (F8's bound). The corridor's planning time for options (a) and (b). A miss is reported
and investigated before PR 3 (as F4 did).

## 19. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| `landing` section | kind 9 schema 1: `VehicleLandingGearSystem` in full, U = the three spring lengths (mm, after the client's sanitation), C = the rest as raw bits; joined one-to-one to the support points; required of every ship `(landing, 1)` | layout and sanitation **Sourced** (`sub_14560ee00`, `sub_145667ff0`); the section **Declared** (amends WP-F0, WP-F2, WP-F10) |
| Landed rule | at least `min(n, 3)` gears in contact | **Sourced** (`sub_142bd6b30`, `sub_14568a620`, `sub_142bc59b0`; 3 a client constant) |
| Gear contact band | `Bᵢ = (max − target) + C + Q` along the body's −Z, an upward exact normal | lengths **Sourced**; the band and its axis **Declared** |
| Rest pose | the pad's orientation (facing 0/1), the pivot over the pad origin, the highest requirement `G_rest = C + Q` = 3 mm above its surface; search ± the spring's travel; checks 1–4 | **Declared** (replaces WP-F8's stand-in) |
| Contact body | the hull box plus a zero-extent box per support while the gear is deployed; F4's procedure over every pair | **Declared** (amends WP-F4 §6) |
| Per-triangle far rule | triangles beyond the tick's swept body box grown by `C + Q` not evaluated | **Declared** (amends WP-F4 §6) |
| Gear deployed | the pack's presented state (the landing-gear aperture initially open); no retract, no gear drag | **Declared** |
| Settling | touchdown only with `v · body Z ≤ 0`; velocity and rate zeroed; stages 3–5 skipped; lift-off on a live non-zero demand; support re-checked each tick | **Declared** |
| Content resources | pads and frame apertures with BLAKE3-derived `u64` ids (zero and collisions refused); lanes disjoint from entities; the mint cursor skips them | **Declared** (amends WP-F1) |
| Pad usability and volume | dimensions present, basis a rotation within `2 × 10⁶` ppm²; volume `|x| ≤ dₓ/2`, `|y| ≤ d_y/2`, `0 ≤ z ≤ d_z`, the pivot tested | shape **Sourced** (`sub_145ed7870`); the tolerance, the pivot and the omitted 0.01 m **Declared** |
| Pad grant | `UC_PAD` trusted transitions (as `UC_PILOT`); spawn only by the holder; a touchdown cleared when the holder is the pilot, never refused; occupancy physical, set at spawn or touchdown, cleared on leaving | **Declared** |
| Pad fit by geometry | the rest checks decide; docking classes recorded, not used | **Declared** (the client compares classes, `class_148ba50e0__vf246`) |
| No ship-against-ship contact | spawn checks boxes and occupancy only | **Declared** (D22) |
| Content-frame doors | `UC_ENV_DOOR`, instant, no grant; elevators and unresolved apertures refused; no close onto a body | **Declared** (amends WP-F8 §6.2) |
| Environment membership | approach parent; entry by the lookahead `L = R + V + 2⁴²`; exit beyond `L + 1 m` | **Declared** |
| Corridor | body-fixed; tube `ρ = 2R`; waypoints at most Δ (half the smallest texel dimension) apart; terrain = the 3 × 3 block's maximum; chord sag bound; the terminal column exempt; gate `H = max(H_box, H_map)`; VTOL required | **Declared** |
| Required margin | `M_req` = the largest residual over N7's control sets (terrain schema 2) | value **data-derived**; the rule **Declared** |
| Approach brain and clearance-run parameters | tracking bound `R`, braking `a_b`, creep speed, hover height `d_z ÷ 2`, five candidate paths, straight elevator path, 25 m segments | **comparison inputs** (verification only) |
| Contact gate tolerances | unchanged | adopted (N6b) |
| ABI v3.5, encoding 6, checkpoint v8, events 72–75, `UC_EVENTS_PER_TICK_MAX` 393,600 | §9 | **Declared** |
| Rounding | rows F7-1 to F7-8 | **Declared** |

## 20. What stays Declared

| Item | § | Trigger | Consequence |
|---|---|---|---|
| Gear always deployed; no gear drag | 5.1 | a ship flown with its gear up, or gear drag | the gear points always contact; the reference model flies without the gear's drag (the Golem's 300 × q × 5 would dominate) |
| Band along the body's −Z | 6.2 | spring axes leaning from −Z | a leaning gear's reach is measured along the wrong axis by the cosine |
| Rigid rest, no spring force law | 4, 6 | uneven floors within the band | the ship rests on its highest-requirement gear; the others hang (in contact by the band); no compression or tilt |
| Pivot over the pad origin | 4 | a ship whose landing helper is off its pivot | its placement differs from the client's by that offset |
| `G_rest` 3 mm | 4 | any rest | 2 mm higher than F8's stand-in; inside the gate's 2 cm |
| No speed or time on touchdown; motion zeroed | 6.3 | a fast or sliding touchdown | the ship stops dead on contact; the touchdown speed is reported |
| Climbing ships never land | 6.3 | a ship rising within its band | it does not land until it descends |
| Landed ships skip the model | 6.3 | a model with ground state | its state does not evolve while landed |
| Touchdown never refused | 7.2 | landing without the grant | recorded uncleared; no enforcement (owner question 3) |
| Occupancy first come | 7.4 | two ships on one pad | the first stays the occupant |
| No ship-against-ship contact | 7.4 | ships meeting | they pass through each other (spawn checks only) |
| Doors instant, no grant, ordered | 8 | a body in a door's sweep; contention | no travel time; Phase 2 adds a grant; the route orders the roof open (owner question 4) |
| Elevators fixed | 3.2, 8 | a ship stored by its elevator | pads stay at their initial endpoint; the elevator is measured (§13), not run |
| Lookahead membership | 10.2 | violent acceleration at the threshold; a ship placed inside the reach | possible consecutive crossings; a ship may start inside geometry (F4's start classes) |
| Contact with the frame's environment only | 10 | nested environments (the large hangar in the station) | inside the hangar's frame the station's exterior is not felt, and outside the reverse; §13 measures both |
| Corridor rules | 11 | a corridor near the poles, or across the antipode | refused; a texel smaller than the tube is not covered |
| Terminal column exempt from the map | 11.3 | always at Lorville | the map reads 12.3 m above the pad; the column is governed by the hangar's geometry |
| `M_req` from N7's controls | 11.1 | controls that miss the map's worst error | the margin is as good as the controls |
| The per-triangle far rule | 5.2 | a loose lower bound on a never-close triangle | F7 does not stop where F4's full scan could have |
| Straight elevator path | 13 | an elevator that moves sideways | the measured shaft margins are for a straight ride |

## 21. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `docs/pu/simulation-pack.md` | kind 9 `landing`, its fields, writer and requirement |
| 1 | `WP-F0-phase1-plan.md` "Flight-model seam" → "Required sections" | a ship requires `(landing, 1)` beside `(quantum, 1)` (not the F0 F7 row, which F8's branch amends) |
| 1 | `WP-F2-flight-data.md` §1 (kinds) | the vehicle pack's sections |
| 1 | `WP-F10-scenario.md` §4 and `scenario_verify.rs` | a vehicle pack holds exactly `vehicle`, `flight`, `quantum`, `landing` (and F8's `interior`) |
| 1 | `docs/04-persistent-universe.md` §4 | PR 1's rows |
| 2 | `WP-F4-flight-rules.md` §6 | the contact body (gear boxes), the per-triangle far rule and the broad phase, the known limitations revisited |
| 2 | `WP-F1-entity-registry.md` (commands, lanes, minting, receipts) | commands 26–28; content resource lanes; the mint cursor skips resource ids; tagged receipts 27 and 28 accepted by the checkpoint validator |
| 2 | `WP-F6-quantum-leg.md` §7.1, §8.1 | an Engage departure makes a landed ship Flying; `UC_EVENTS_PER_TICK_MAX` 393,600 and the watermark bound |
| 2 | `WP-F5-gravity-atmosphere.md` §5.3 item 4, §3.1 | gear drag stays omitted with the gear always deployed for contact; landed ships take no gravity |
| 2 | `WP-F8-capsule-motor.md` §6.2, §8 | content-frame apertures take `UC_ENV_DOOR`; `placement::resting` replaced by `landing::rest` (on whichever branch lands second) |
| 2 | `WP-N5-fenced-grants.md` key table (a requirement on F9) | the game's pad key is F7's resource id; F9 places pad placements with `UC_PAD_SPAWN` under the grant |
| 2 | `docs/04-persistent-universe.md` §3, §4 | ABI v3.5, encoding 6, checkpoint v8; PR 2's rows |
| 3 | `WP-F3-world-pack.md` §3 | terrain schema 2 (`control_residual_max`, `control_count`) |
| 3 | `WP-F5-gravity-atmosphere.md` §2.5 | stage 6's order with F7's environment crossings (§10.3) |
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
   the gate, 886.6 m up) and the large hangar against the station's exterior (§13 step 5). *Recommendation:* confirm both
   as pinned, with the identity join, before PR 3's acceptance.
3. **A touchdown without the grant.** *Recommendation:* record it as uncleared (§7.2) in Phase 1; Phase 2's ATC decides
   enforcement. The alternative, refusing the landed state, would leave an uncleared ship hovering on its gear.
4. **Hangar doors.** *Recommendation:* opened by explicit order (§8), the route ordering the roof open after its pad
   grant. The alternative, doors opened automatically while a pad is granted (closer to the client's ATC), needs a
   declared rule for which apertures belong to a pad; the data names none.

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
| — | — | — | pending |
