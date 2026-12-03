//! WP-F8 §8: the prepared start — `player.start_seat` resolved on the primary vehicle's own section (the ship frame's
//! member 1, which needs no placement of the ship) to the walker's `player_start`: feet in whole millimetres in the ship
//! frame, a facing in µdeg, and the support it lands on.
//!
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
//! 5. **Final checks** at that pose: the standing capsule clear of the section (no penetrated or touching triangle), the
//!    stance clearance above `S`, and **the first tick executed** (finding r32-5): the walker as `UC_CREATE` makes it
//!    (airborne, zero input, the frame's grid gravity) stepped once by the motor must end grounded on `S`.
//! 6. **Facing** (finding r20-6): the ship-frame heading of the exit rotation's forward axis (+X), F8-12's rounding; a
//!    vertical forward axis is refused by name.
//!
//! Every step is the canonical motor's own code on the vehicle pack alone, so `scviewer scenario-start` (prep) and the
//! deep check derive the same start on both targets.
use super::input;
use super::motor::{self, Ctx, Dims, Walker};
use super::query::{Geo, InsideMemo};
use super::scene::{Carrier, Member, Role};
use crate::aboard::ShipInterior;
use crate::broad::Forest;
use crate::position::{Exact, PER_MM, PER_UM};
use std::collections::{BTreeMap, BTreeSet};
use uc_pack::interior::Interior;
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

/// Ceiling division by a positive divisor.
fn div_ceil(n: i128, d: i128) -> i128 {
    -((-n).div_euclid(d))
}

/// The ship-frame heading of a rotation's forward axis (+X), F8-12; `None` when the axis is vertical.
pub fn exit_facing(q: [i32; 4]) -> Option<u32> {
    let [x, y, z, w] = q.map(f64::from);
    // R(q) · (1, 0, 0), scaled by |q|² (only the direction matters).
    let n2 = x * x + y * y + z * z + w * w;
    let f = [n2 - 2.0 * (y * y + z * z), 2.0 * (x * y + z * w), 2.0 * (x * z - y * w)];
    input::facing_of_direction(f)
}

/// §8: the prepared start of `seat` on a vehicle (its contact section `pack` and `interior` section) for `actor`.
pub fn prepared_start(pack: &Pack, interior: &Interior, actor: &Actor, seat: &str) -> Result<PlayerStart, String> {
    // 1. Resolution.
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
    let row = interior.seats.iter().find(|s| s.pose == pose).ok_or_else(|| format!("seat {seat}: no interior seat row"))?;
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
    let ctx = Ctx {
        members: vec![member],
        actor,
        gravity: grid.gravity_um_s2.map(i64::from),
        tick: 1,
        cos_climb,
        refused: false,
        memo: InsideMemo::default(),
    };
    let dims = Dims::of(&actor.stances[uc_pack::actor::STAND]);

    // 2. The initial support query at a position (the authored exit end's height kept).
    let e: Exact = row.exit_position_um.map(|v| i128::from(v) * PER_UM);
    let query = |xy: [i128; 2]| -> Option<([u32; 3], Exact)> {
        let (contacts, groups) = motor::probe_groups(&ctx, &dims, xy, e[2] + dims.g + PER_MM, e[2] - dims.g)?;
        for group in groups {
            let best = group
                .iter()
                .map(|&i| contacts[i])
                .filter(|(_, face, mi, c)| {
                    face.face == 1
                        && motor::walkable(&ctx, &ctx.members[*mi], face.key)
                        && c[2] >= e[2] - dims.g
                        && c[2] <= e[2] + dims.g_s
                })
                .min_by_key(|(_, face, ..)| *face);
            if let Some((_, face, _, c)) = best {
                let k = face.key;
                return Some(([k.object, u32::from(k.endpoint), k.triangle], c));
            }
        }
        None
    };
    let none = || format!("seat {seat}: no floor within the step span under its exit end");
    let (s_auth, _) = query([e[0], e[1]]).ok_or_else(none)?;
    // 3. Horizontal rounding first.
    let round_mm = |v: i128| crate::flight::num::div_half_away(v, PER_MM) * PER_MM;
    let xy = [round_mm(e[0]), round_mm(e[1])];
    let (s, c) = query(xy).ok_or_else(none)?;
    if s != s_auth {
        return Err(format!(
            "seat {seat}: its exit end sits on a seam or an edge within half a millimetre — the support at the authored \
             position is {s_auth:?}, at the rounded millimetre {s:?}"
        ));
    }
    // 4. Height: min(c_z, z_p) at the rounded x, y, rounded up to the millimetre.
    let key = crate::broad::Key { object: s[0], endpoint: s[1] as u8, triangle: s[2] };
    let (t, n) = motor::support_plane(&ctx.members[0], key).ok_or_else(|| format!("seat {seat}: its support has no plane"))?;
    let z_p = libm::round(motor::plane_z(&t, n, xy[0], xy[1])) as i128;
    let z = div_ceil(c[2].min(z_p), PER_MM) * PER_MM;
    let feet: Exact = [xy[0], xy[1], z];

    // 5. Final checks.
    let clear = motor::cast(&ctx, dims.centre(feet), [0; 3], dims.h_mm, dims.r_mm, Geo::End, &BTreeSet::new())
        .ok_or_else(|| format!("seat {seat}: its start could not be queried"))?;
    if !clear.penetrated.is_empty() || !clear.touching.is_empty() {
        let faces: Vec<_> = clear.penetrated.iter().map(|(f, _)| f.key).chain(clear.touching.iter().map(|c| c.key.1)).collect();
        return Err(format!("seat {seat}: its exit end is blocked — the standing capsule meets {faces:?}"));
    }
    if !motor::stance_clear(&ctx, &dims, feet, &BTreeSet::new()) {
        return Err(format!("seat {seat}: no stance clearance above its support"));
    }
    // 6. Facing (needed for the create the first tick runs).
    let facing = exit_facing(row.exit_rotation)
        .ok_or_else(|| format!("the exit end of {seat} faces straight up or down: no start heading"))?;
    // The first tick, executed: the walker as UC_CREATE makes it, zero input.
    let mut part = crate::registry::WalkerPart::created(facing);
    let mut walker = Walker { pos: feet, vel: [0; 3], part: &mut part };
    motor::step(&ctx, &mut walker);
    let landed = walker.part.grounded
        && walker.part.support.is_some_and(|sup| [sup.object, sup.endpoint, sup.triangle] == s);
    if !landed {
        return Err(format!(
            "seat {seat}: the walker created at its start does not land on the selected support {s:?} on its first tick \
             (grounded {}, support {:?})",
            walker.part.grounded,
            walker.part.support.map(|sup| [sup.object, sup.endpoint, sup.triangle])
        ));
    }
    Ok(PlayerStart { seat: seat.to_string(), feet_mm: feet.map(|v| (v / PER_MM) as i64), facing_udeg: facing, support: s })
}
