//! WP-F8 §8: the prepared start, and where a seat's exit end puts the walker.
//!
//! **Seated and standing starts** (implementation note i29). A scenario whose `player.start_seat` names a seat starts the
//! player **seated** in it: no walker exists at prep time, and prep only validates the seat ([`seated_start`]: its full
//! pose id names exactly one `Seat` pose of the primary vehicle, whose `interior` seat row — its exit route — exists).
//! The player may leave the seat at any time (owner, 2026-12-03): **the exit is never refused for want of a floor or of
//! gravity**. At runtime ([`exit_pose`], `World::seat_exit`) the walker is created at the exit end against its full
//! contact set (ship and environment): grounded on a floor the initial support query finds within the step span, else
//! airborne under the motor's ordinary airborne law — it falls under its frame's gravity, or drifts at zero gravity
//! (Declared, §12, until the EVA work package). A **standing** start (a walker created at the exit end) and the **exit
//! witness** of a seated start whose exit lands on the vehicle's own deck (`c2_hangar`) run the full, strict §8
//! derivation on the vehicle's own section ([`prepared_start`]).
//!
//! The strict derivation ([`exit_floor`], prep and the deep check):
//! 1. **Resolution** (finding r14-2): the seat id names exactly one `Seat` pose of the vehicle's contact section, by its
//!    full pose id (admission keeps `Seat` pose ids distinct, §3.5); none refuses, naming the candidates. Its `interior`
//!    seat row gives the exit end (µm) and the exit rotation at the attachment's initial state.
//! 2. **The initial support query** (finding r14-6): §4.6's probe sphere swept down at the exit end's `x`, `y` from feet
//!    height `e_z + g + 1 mm` to `e_z − g`, start contacts kept, sorted and grouped by anchor; a triangle is admissible
//!    when it is a physical, walkable triangle whose contact satisfies `e_z − g ≤ c_z ≤ e_z + g_s`; the first group with
//!    an admissible triangle wins and its least admissible key is the support `S`.
//! 3. **Horizontal rounding first** (finding r15-3): `x`, `y` rounded to the millimetre, half away, and the query repeated
//!    there (the authored `e_z` kept); it must select the same `S`, else the start sits on a seam or an edge within half a
//!    millimetre and is refused naming both.
//! 4. **Height**: `z* = min(c_z, z_p)` at the rounded `x`, `y` (`z_p` the plane of `S` there), rounded **up** to the
//!    millimetre.
//! 5. **Final checks** at that pose: the standing capsule clear of the contact set (no penetrated or touching triangle),
//!    the stance clearance above `S`, and **the first tick executed** (finding r32-5): the walker as `UC_CREATE` makes it
//!    (airborne, zero input, the frame's gravity) stepped once by the motor must end grounded on `S`.
//! 6. **Facing** (finding r20-6): the heading of the exit rotation's forward axis (+X) in the walker's frame, F8-12's
//!    rounding; a vertical forward axis is refused by name.
//!
//! Every step is the canonical motor's own code, so `scviewer scenario-start` (prep), the deep check and the runtime exit
//! derive the same floor on both targets.
use super::input;
use super::motor::{self, Ctx, Dims, Walker};
use super::query::{Geo, InsideMemo};
use super::scene::{Carrier, Member, Role};
use crate::aboard::ShipInterior;
use crate::broad::{Forest, Key};
use crate::position::{Exact, PER_MM, PER_UM};
use std::collections::{BTreeMap, BTreeSet};
use uc_pack::interior::{Interior, Seat};
use uc_pack::{Actor, Pack, PoseKind};

/// The prepared start (§8): the record's `player_start` less its `vehicle_index` (always 0, the primary vehicle).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PlayerStart {
    /// The `Seat` pose's full id.
    pub seat: String,
    /// The feet in the ship frame, whole millimetres.
    pub feet_mm: [i64; 3],
    /// The facing, µdeg in `[0, 360°)`.
    pub facing_udeg: u32,
    /// The support `S` the walker lands on: object, endpoint, triangle of the vehicle's contact section.
    pub support: [u32; 3],
}

/// The triangle an exit lands on: a member's section (1 vehicle, 2 environment), its owner and the triangle's key, as
/// the walker's `Support` names it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Floor {
    pub section_kind: u32,
    pub owner: u64,
    pub generation: u32,
    pub object: u32,
    pub endpoint: u32,
    pub triangle: u32,
}
impl Floor {
    fn of(m: &Member, k: Key) -> Floor {
        Floor {
            section_kind: m.section_kind,
            owner: m.owner,
            generation: m.generation,
            object: k.object,
            endpoint: u32::from(k.endpoint),
            triangle: k.triangle,
        }
    }
    /// `[object, endpoint, triangle]`.
    pub fn key(&self) -> [u32; 3] {
        [self.object, self.endpoint, self.triangle]
    }
}

/// Why §8's strict derivation (prep: a standing start, an exit witness) refuses a seat's exit end. At runtime only `Blocked`
/// (Part B's SeatHold) and `Unqueryable` refuse an exit ([`exit_pose`]); a missing floor never does (note i29).
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum ExitRefusal {
    /// **`NoFloor`**: no walkable floor of the contact set within the step span under the exit end (`e_z − g ≤ c_z ≤
    /// e_z + g_s`): a ship hovering, or an exit over a gap.
    NoFloor,
    /// The exit end sits on a seam or an edge within half a millimetre: the support at the authored position and the
    /// one at the rounded millimetre differ.
    Seam { authored: Floor, rounded: Floor },
    /// The standing capsule at the exit meets these triangles (`(member, [object, endpoint, triangle])`).
    Blocked(Vec<(u32, Key)>),
    /// No stance clearance above the support.
    NoClearance,
    /// The exit rotation's forward axis is vertical: no heading.
    NoHeading,
    /// The walker created at the exit does not land on the selected support on its first tick.
    NotLanded { grounded: bool, support: Option<[u32; 3]> },
    /// A query or a carry the links refuse (the contact set cannot be built at the exit).
    Unqueryable,
}

impl ExitRefusal {
    /// The refusal's message for seat `seat` (prep and the deep check print it).
    pub fn message(&self, seat: &str) -> String {
        match self {
            ExitRefusal::NoFloor => format!("seat {seat}: no floor within the step span under its exit end (NoFloor)"),
            ExitRefusal::Seam { authored, rounded } => format!(
                "seat {seat}: its exit end sits on a seam or an edge within half a millimetre — the support at the authored \
                 position is {:?}, at the rounded millimetre {:?}",
                authored.key(),
                rounded.key()
            ),
            ExitRefusal::Blocked(faces) => {
                let keys: Vec<&Key> = faces.iter().map(|(_, k)| k).collect();
                format!("seat {seat}: its exit end is blocked — the standing capsule meets {keys:?}")
            }
            ExitRefusal::NoClearance => format!("seat {seat}: no stance clearance above its support"),
            ExitRefusal::NoHeading => format!("the exit end of {seat} faces straight up or down: no start heading"),
            ExitRefusal::NotLanded { grounded, support } => format!(
                "seat {seat}: the walker created at its start does not land on the selected support on its first tick \
                 (grounded {grounded}, support {support:?})"
            ),
            ExitRefusal::Unqueryable => format!("seat {seat}: its start could not be queried"),
        }
    }
}

/// Ceiling division by a positive divisor.
fn div_ceil(n: i128, d: i128) -> i128 {
    -((-n).div_euclid(d))
}

/// The forward axis (+X) of a rotation, scaled by `|q|²` (only the direction matters).
pub fn exit_forward(q: [i32; 4]) -> [f64; 3] {
    let [x, y, z, w] = q.map(f64::from);
    let n2 = x * x + y * y + z * z + w * w;
    [n2 - 2.0 * (y * y + z * z), 2.0 * (x * y + z * w), 2.0 * (x * z - y * w)]
}

/// The ship-frame heading of a rotation's forward axis (+X), F8-12; `None` when the axis is vertical.
pub fn exit_facing(q: [i32; 4]) -> Option<u32> {
    input::facing_of_direction(exit_forward(q))
}

/// §8 step 1: the `Seat` pose ordinal named by its full id, and its `interior` seat row (its exit route).
pub fn resolve_seat<'i>(pack: &Pack, interior: &'i Interior, seat: &str) -> Result<(u32, &'i Seat), String> {
    let seats: Vec<(usize, &uc_pack::Pose)> = pack.poses.iter().enumerate().filter(|(_, p)| p.kind == PoseKind::Seat).collect();
    let matched: Vec<usize> = seats.iter().filter(|(_, p)| p.id == seat).map(|(k, _)| *k).collect();
    let pose = match matched.as_slice() {
        [k] => *k as u32,
        [] => {
            let names: Vec<&str> = seats.iter().map(|(_, p)| p.id.as_str()).collect();
            return Err(format!("start_seat {seat:?} names no Seat pose of the primary vehicle (its Seat poses: {names:?})"));
        }
        several => return Err(format!("start_seat {seat:?} names {} Seat poses of the primary vehicle (poses {several:?})", several.len())),
    };
    let row = interior.seats.iter().find(|s| s.pose == pose).ok_or_else(|| format!("seat {seat}: no interior seat row (no exit route)"))?;
    Ok((pose, row))
}

/// A seated start (note i29): the seat resolved (step 1) and its exit route present; no floor is required. Returns the
/// `Seat` pose ordinal.
pub fn seated_start(pack: &Pack, interior: &Interior, seat: &str) -> Result<u32, String> {
    resolve_seat(pack, interior, seat).map(|(pose, _)| pose)
}

/// §8 step 2's initial support query at `xy` for an exit end at height `e_z`: the probe swept down from `e_z + g + 1 mm`
/// to `e_z − g`, the first anchored group with an admissible (physical, walkable, `e_z − g ≤ c_z ≤ e_z + g_s`) triangle,
/// its least admissible key: `(member, key, contact)`.
/// `passes(member, key, contact)` is the runtime's transport test (a support moving faster than `V_sup` is no support, as in
/// the motor's probe: review r2 of PR #107, finding 2); prep passes everything (the vehicle alone, at rest).
fn support_at(ctx: &Ctx, dims: &Dims, e_z: i128, xy: [i128; 2], passes: &dyn Fn(usize, Key, Exact) -> bool) -> Result<Option<(usize, Key, Exact)>, ExitRefusal> {
    let (contacts, groups) = motor::probe_groups(ctx, dims, xy, e_z + dims.g + PER_MM, e_z - dims.g).ok_or(ExitRefusal::Unqueryable)?;
    for group in groups {
        let best = group
            .iter()
            .map(|&i| contacts[i])
            .filter(|(_, face, mi, c)| {
                face.face == 1
                    && motor::walkable(ctx, &ctx.members[*mi], face.key)
                    && c[2] >= e_z - dims.g
                    && c[2] <= e_z + dims.g_s
                    && passes(*mi, face.key, *c)
            })
            .min_by_key(|(_, face, ..)| *face);
        if let Some((_, face, mi, c)) = best {
            return Ok(Some((mi, face.key, c)));
        }
    }
    Ok(None)
}

/// §8 step 4: the feet on support `(mi, key)` with contact `c` at the rounded `xy`: `min(c_z, z_p)` rounded up to the mm.
fn feet_on(ctx: &Ctx, mi: usize, key: Key, c: Exact, xy: [i128; 2]) -> Result<Exact, ExitRefusal> {
    let (t, n) = motor::support_plane(&ctx.members[mi], key).ok_or(ExitRefusal::Unqueryable)?;
    let z_p = libm::round(motor::plane_z(&t, n, xy[0], xy[1])) as i128;
    Ok([xy[0], xy[1], div_ceil(c[2].min(z_p), PER_MM) * PER_MM])
}

/// §8 step 5's capsule check: the standing capsule at `feet` meets no triangle (penetrated or touching). The position
/// bound's faces are no triangles: the exit bounds its final feet itself (note i37).
fn capsule_clear(ctx: &Ctx, dims: &Dims, feet: Exact) -> Result<(), ExitRefusal> {
    let mut clear = motor::cast(ctx, dims, feet, [0; 3], Geo::End, &BTreeSet::new()).ok_or(ExitRefusal::Unqueryable)?;
    clear.touching.retain(|c| c.key.0 != motor::BOUND_MEMBER);
    if !clear.penetrated.is_empty() || !clear.touching.is_empty() {
        let faces = clear.penetrated.iter().map(|(f, _)| (f.member, f.key)).chain(clear.touching.iter().map(|c| (c.key.0, c.key.1))).collect();
        return Err(ExitRefusal::Blocked(faces));
    }
    Ok(())
}

/// The millimetre rounding of an exact coordinate, half away from zero.
fn round_mm(v: i128) -> i128 {
    crate::flight::num::div_half_away(v, PER_MM) * PER_MM
}

/// §8 steps 2–6 against a contact set (prep's derivation: a standing start, an exit witness): the exit end `e` (walker
/// frame, s-units) and its facing (`None`: vertical) land on a floor at whole-millimetre feet, or the refusal. `ctx`'s
/// members are the walker's contact set at the exit, their start geometry equal to their end geometry (no motion swept).
pub fn exit_floor(ctx: &Ctx, dims: &Dims, e: Exact, facing: Option<u32>) -> Result<(Exact, u32, Floor), ExitRefusal> {
    // 2. The initial support query at the authored exit end.
    let (m_auth, k_auth, _) = support_at(ctx, dims, e[2], [e[0], e[1]], &|_, _, _| true)?.ok_or(ExitRefusal::NoFloor)?;
    // 3. Horizontal rounding first.
    let xy = [round_mm(e[0]), round_mm(e[1])];
    let (mi, key, c) = support_at(ctx, dims, e[2], xy, &|_, _, _| true)?.ok_or(ExitRefusal::NoFloor)?;
    let floor = Floor::of(&ctx.members[mi], key);
    if (mi, key) != (m_auth, k_auth) {
        return Err(ExitRefusal::Seam { authored: Floor::of(&ctx.members[m_auth], k_auth), rounded: floor });
    }
    // 4. Height.
    let feet = feet_on(ctx, mi, key, c, xy)?;
    // 5. Final checks.
    capsule_clear(ctx, dims, feet)?;
    if !motor::stance_clear(ctx, dims, feet, &BTreeSet::new()) {
        return Err(ExitRefusal::NoClearance);
    }
    // 6. Facing (needed for the create the first tick runs).
    let facing = facing.ok_or(ExitRefusal::NoHeading)?;
    // The first tick, executed: the walker as UC_CREATE makes it, zero input.
    let mut part = crate::registry::WalkerPart::created(facing);
    let mut walker = Walker { pos: feet, vel: [0; 3], part: &mut part };
    motor::step(ctx, &mut walker);
    let landed = walker.part.grounded
        && walker.part.support.is_some_and(|s| {
            (s.section_kind, s.owner, s.object, s.endpoint, s.triangle) == (floor.section_kind, floor.owner, floor.object, floor.endpoint, floor.triangle)
        });
    if !landed {
        return Err(ExitRefusal::NotLanded {
            grounded: walker.part.grounded,
            support: walker.part.support.map(|s| [s.object, s.endpoint, s.triangle]),
        });
    }
    Ok((feet, facing, floor))
}

/// The runtime exit's pose (note i29, owner 2026-12-03: the player may leave a seat at any time): where gravity pulls
/// toward −Z and the initial support query at the exit end's rounded millimetre finds a floor, the feet on it (§8 steps
/// 2–4, the floor returned; the motor's first tick grounds the walker); otherwise — no floor within the step span, or no
/// gravity — the exit end itself rounded to the millimetre per axis, half away, no floor (the walker is airborne and the
/// motor's airborne law takes over: it falls, or drifts at zero gravity). Refused only when the standing capsule at that
/// pose meets geometry (`Blocked`: Part B's SeatHold) or a query cannot be built.
pub fn exit_pose(ctx: &Ctx, dims: &Dims, e: Exact, passes: &dyn Fn(usize, Key, Exact) -> bool) -> Result<(Exact, Option<Floor>), ExitRefusal> {
    let xy = [round_mm(e[0]), round_mm(e[1])];
    // A candidate is tested at the feet it would give, the point its support is then recorded at (Astra r3 of PR #107,
    // finding 5).
    let at_feet = |mi: usize, key: Key, c: Exact| feet_on(ctx, mi, key, c, xy).is_ok_and(|feet| passes(mi, key, feet));
    let found = if ctx.gravity[2] < 0 { support_at(ctx, dims, e[2], xy, &at_feet)? } else { None };
    let (feet, floor) = match found {
        Some((mi, key, c)) => (feet_on(ctx, mi, key, c, xy)?, Some(Floor::of(&ctx.members[mi], key))),
        None => ([xy[0], xy[1], round_mm(e[2])], None),
    };
    capsule_clear(ctx, dims, feet)?;
    Ok((feet, floor))
}

/// §8 (a standing start, and a seated start's exit witness): the start of `seat` on a vehicle (its contact section `pack`
/// and `interior` section) for `actor`, grounded on the vehicle's own section (the ship frame's member 1, which needs no
/// placement of the ship).
pub fn prepared_start(pack: &Pack, interior: &Interior, actor: &Actor, seat: &str) -> Result<PlayerStart, String> {
    let (_, row) = resolve_seat(pack, interior, seat)?;
    let Some(grid) = interior.grid else {
        return Err(format!("seat {seat}: the primary vehicle has no physics grid, so no gravity to land the start by"));
    };

    // The vehicle's own section as the ship frame's member 1, at its initial doors and lifts.
    let si = ShipInterior::new(pack, interior);
    let forest = Forest::build(pack, &si.carriage_of, si.lifts.len());
    let open = (0..pack.apertures.len() as u32).map(|a| si.collision_open(a, &si.door(&BTreeMap::new(), a), 0)).collect();
    let carriages: Vec<i64> = (0..si.lifts.len() as u32)
        .map(|l| crate::World::<crate::flight::Reference>::carriage_offset(&si, l, &si.lift(&BTreeMap::new(), l), 0))
        .collect();
    let member = Member {
        index: 0,
        role: Role::Own,
        section_kind: 1,
        owner: 0,
        generation: 0,
        frame: 0,
        pack,
        forest: &forest,
        interior: Some(&si),
        end: Carrier::identity(),
        start: Carrier::identity(),
        open,
        carriage_end: carriages.clone(),
        carriage_start: carriages,
    };
    let cos_climb = libm::cos(f64::from(actor.max_climb_angle_udeg) * (core::f64::consts::PI / 180_000_000.0));
    let members = [member];
    let ctx = Ctx {
        members: &members,
        actor,
        gravity: grid.gravity_um_s2.map(i64::from),
        tick: 1,
        cos_climb,
        refused: false,
        memo: InsideMemo::default(),
        bound_met: Default::default(),
    };
    let dims = Dims::of(&actor.stances[uc_pack::actor::STAND]);
    let e: Exact = row.exit_position_um.map(|v| i128::from(v) * PER_UM);
    let (feet, facing, floor) = exit_floor(&ctx, &dims, e, exit_facing(row.exit_rotation)).map_err(|r| r.message(seat))?;
    Ok(PlayerStart { seat: seat.to_string(), feet_mm: feet.map(|v| (v / PER_MM) as i64), facing_udeg: facing, support: floor.key() })
}
