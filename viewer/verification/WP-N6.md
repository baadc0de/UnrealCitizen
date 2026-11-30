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
