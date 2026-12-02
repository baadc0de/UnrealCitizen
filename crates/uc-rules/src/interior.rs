//! WP-F8 §3.4–§3.5: the admission of the `actor` and `interior` sections where the bundle is visible — at bundle merge
//! (`check_bundle`, which runs session admission) and at session creation (`Content::new` → `bundle_frames`). The
//! single-section checks are the codec's (`uc_pack::actor`, `uc_pack::interior`, run first by `check_sections`); here:
//!
//! - **contact sections**: each vehicle and environment within its extent (every triangle vertex, both aperture
//!   endpoints, poses and supports within ±2¹⁸ mm or ±2²⁵ mm of the section origin) and under its triangle count (2¹⁸ or
//!   2²⁴, both endpoints counted), every vehicle `Grid` object closed (each undirected edge used by an even number of its
//!   triangles), and no vehicle and environment sharing an id;
//! - **the `interior` section's owner** (finding r12-7, r13-8): resolved to a vehicle or environment section of the same
//!   id, of the declared kind; its aperture count the contact section's; every carriage object in range and disjoint
//!   between lifts; every `door` aperture on a carriage object one of that lift's gates (finding r22-5); each carriage
//!   AABB recomputed over both endpoints and equal to the stored one; seat rows naming `Seat` poses one to one, the
//!   `Seat` pose ids distinct (finding r14-2), each exit end within 5 m of its seat; ladder and seat rotations canonical;
//! - **the actor's rules** (§3.4): the slope rule `r_g · sin θ · tan θ ≤ g ÷ 2` for every stance and the stance
//!   clearance rule `(g + r) · cos θ ≥ r + 2 mm` for Stand and Crouch, at `θ = maxClimbAngle`, each once in binary64
//!   with `libm` (so both targets decide alike); and the bundle's **cross-section rule**: `V_sup ÷ 60` and every lift's
//!   `MaxSpeed ÷ 60` below half the leg gap of every walking stance (Stand, Crouch) of every actor.
//!
//! An environment's grid: [`grid_rule`] converts both a world frame's grid and an `interior` grid, so a worldless and a
//! world-bound session contain the same points; with a world, a bound environment's `interior` grid must equal its
//! frame's ([`same_grid`]).
use crate::content::{Extent, GridRule};
use crate::flight::Quat;
use std::collections::{BTreeMap, BTreeSet};
use uc_pack::interior::{Interior, Owner, role};
use uc_pack::{Actor, Body, Bundle, Pack, PoseKind};

/// The fastest support a walker stands on, µm/s (`V_sup`, 10 m/s; WP-F8 §4.6).
pub const V_SUP_UM_S: u64 = 10_000_000;
/// The stance clearance rule's margin: two skins (WP-F8 §3.4, finding r11-2), µm.
pub const CLEARANCE_UM: f64 = 2_000.0;
/// Contact triangles per section, both aperture endpoints counted (WP-F8 §3.4).
pub const VEHICLE_TRIANGLES: usize = 1 << 18;
pub const ENVIRONMENT_TRIANGLES: usize = 1 << 24;
/// A seat's exit end within 5 m of its seat per axis, µm.
pub const SEAT_EXIT_REACH_UM: i64 = 5_000_000;

/// The `GridRule` of a grid given as the world pack's extractor returns it (WP-F3 §5.3; WP-F8 §3.4, finding r10-5): the
/// one conversion both a world frame's grid and an environment's `interior` grid go through.
pub fn grid_rule(
    gravity_um_s2: [i64; 3],
    inherit: bool,
    extent: &uc_pack::world::Extent,
    body_gravity_um_s2: Option<i64>,
) -> GridRule {
    use uc_pack::world::Extent as E;
    GridRule {
        gravity_um_s2,
        inherit,
        extent: match *extent {
            E::Sphere { radius_um } => Extent::Sphere(i128::from(radius_um) * crate::position::PER_UM),
            E::Box { min_um, max_um } => Extent::Box(crate::position::from_um(min_um), crate::position::from_um(max_um)),
            E::WholeFrame => Extent::WholeFrame,
        },
        body_gravity_um_s2,
    }
}
/// An `interior` grid's extent in the world section's type: the whole frame or the extractor's box, unconverted.
pub fn world_extent(g: &uc_pack::interior::Grid) -> uc_pack::world::Extent {
    match g.extent {
        None => uc_pack::world::Extent::WholeFrame,
        Some(b) => uc_pack::world::Extent::Box { min_um: b.min_um, max_um: b.max_um },
    }
}
/// The `GridRule` of an environment's `interior` grid (no body gravity: an environment is not a body).
pub fn interior_grid_rule(g: &uc_pack::interior::Grid) -> GridRule {
    grid_rule(g.gravity_um_s2, g.inherit, &world_extent(g), None)
}
/// Whether a world frame's grid and an environment's `interior` grid are one extraction: equal gravity, inheritance
/// and extent, field by field (a sphere never equals an `interior` grid; absent equals absent).
pub fn same_grid(world: Option<&uc_pack::world::Grid>, interior: Option<&uc_pack::interior::Grid>) -> bool {
    match (world, interior) {
        (None, None) => true,
        (Some(w), Some(i)) => w.gravity_um_s2 == i.gravity_um_s2 && w.inherit_gravity == i.inherit && w.extent == world_extent(i),
        _ => false,
    }
}
/// The `interior` section whose id is `id`, if the bundle has one.
pub fn interior_of<'a>(bundle: &'a Bundle, id: &str) -> Option<&'a Interior> {
    bundle.sections.iter().find_map(|s| match &s.body {
        Body::Interior(i) if s.id == id => Some(i),
        _ => None,
    })
}

/// WP-F8 §10 PR 1's fixture migration: `bundle` with an inert `interior` section for every vehicle and environment
/// section that has none (`Interior::inert`: every aperture a `door` with zero clip ticks, empty lists), each placed
/// after the last section of its id. A vehicle's grid is absent; an environment bound by a world frame gets that frame's
/// grid (box or whole frame, unconverted; §3.4 refuses a differing one), an unbound one none; a vehicle gets one seat
/// row per `Seat` pose (coverage, §3.5), exiting at the seat in one tick. Nothing a case can see
/// changes; the built-in bundles and the test bundles that admit content under the production requirements use it.
pub fn with_inert_interiors(bundle: Bundle) -> Bundle {
    let world = bundle.sections.iter().find_map(|s| match &s.body {
        Body::World(w) => Some(w.clone()),
        _ => None,
    });
    let has: BTreeSet<String> = bundle
        .sections
        .iter()
        .filter(|s| s.body.kind() == uc_pack::Kind::Interior)
        .map(|s| s.id.clone())
        .collect();
    let mut owners: BTreeMap<String, uc_pack::Section> = BTreeMap::new();
    for s in &bundle.sections {
        let (owner, pack) = match &s.body {
            Body::Vehicle(p) => (Owner::Vehicle, p),
            Body::Environment(p) => (Owner::Environment, p),
            _ => continue,
        };
        if has.contains(&s.id) {
            continue;
        }
        let mut i = Interior::inert(owner, pack.apertures.len());
        if owner == Owner::Vehicle {
            // Seat coverage (§3.5): one row per `Seat` pose, its exit end the seat itself, one tick per body-timed action.
            i.seats = pack
                .poses
                .iter()
                .enumerate()
                .filter(|(_, p)| p.kind == PoseKind::Seat)
                .map(|(k, p)| uc_pack::interior::Seat {
                    pose: k as u32,
                    enter_ticks: 1,
                    retract_ticks: 0,
                    select_ticks: 1,
                    deselect_ticks: 1,
                    deploy_ticks: 0,
                    exit_ticks: 1,
                    exit_position_um: p.initial.origin.map(|v| v.saturating_mul(1_000)),
                    exit_rotation: Quat::IDENTITY.0,
                })
                .collect();
        }
        if owner == Owner::Environment {
            let frame_grid = world
                .as_ref()
                .and_then(|w| w.frames.iter().find(|f| f.environment.as_deref() == Some(s.id.as_str())))
                .and_then(|f| f.grid.as_ref());
            i.grid = frame_grid.and_then(|g| {
                let extent = match g.extent {
                    uc_pack::world::Extent::WholeFrame => None,
                    uc_pack::world::Extent::Box { min_um, max_um } => Some(uc_pack::interior::GridBox { min_um, max_um }),
                    uc_pack::world::Extent::Sphere { .. } => return None,
                };
                Some(uc_pack::interior::Grid { gravity_um_s2: g.gravity_um_s2, inherit: g.inherit_gravity, extent })
            });
        }
        i.provenance = i.provenance_rows().into_iter().map(|r| format!("fixture:{r}")).collect();
        owners.insert(s.id.clone(), uc_pack::Section::new(s.id.clone(), Body::Interior(i)));
    }
    let mut out = Vec::with_capacity(bundle.sections.len() + owners.len());
    for (k, s) in bundle.sections.iter().enumerate() {
        out.push(s.clone());
        let last_of_id = !bundle.sections[k + 1..].iter().any(|x| x.id == s.id);
        if last_of_id && let Some(interior) = owners.remove(&s.id) {
            out.push(interior);
        }
    }
    Bundle { sections: out }
}

/// The cross-section admission of a bundle's contact, `interior` and `actor` sections (the module's list). Each refusal
/// names the section and what it checked.
pub fn admit(bundle: &Bundle) -> Result<(), String> {
    let mut owners: BTreeMap<&str, (Owner, &Pack)> = BTreeMap::new();
    for s in &bundle.sections {
        let owner = match &s.body {
            Body::Vehicle(p) => (Owner::Vehicle, p),
            Body::Environment(p) => (Owner::Environment, p),
            _ => continue,
        };
        if let Some((prev, _)) = owners.insert(s.id.as_str(), owner) {
            return Err(format!("a {} section and a {} section share the id {} (WP-F8 §3.5)", prev.name(), owner.0.name(), s.id));
        }
        contact(&s.id, owner.0, owner.1)?;
    }
    for s in &bundle.sections {
        if let Body::Interior(i) = &s.body {
            let (owner, pack) = owners
                .get(s.id.as_str())
                .copied()
                .ok_or_else(|| format!("interior section {}: no vehicle or environment section has its id (WP-F8 §3.5)", s.id))?;
            interior(i, owner, pack).map_err(|e| format!("interior section {}: {e}", s.id))?;
        }
    }
    let lifts: Vec<(&str, &uc_pack::interior::Lift)> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            Body::Interior(i) => Some(i.lifts.iter().map(move |l| (s.id.as_str(), l))),
            _ => None,
        })
        .flatten()
        .collect();
    for s in &bundle.sections {
        if let Body::Actor(a) = &s.body {
            actor(a).map_err(|e| format!("actor section {}: {e}", s.id))?;
            cross_section(a, &lifts).map_err(|e| format!("actor section {}: {e} (WP-F8 §3.4, the cross-section rule)", s.id))?;
        }
    }
    Ok(())
}

/// A contact section's extent, triangle count and closed grid objects.
fn contact(id: &str, owner: Owner, pack: &Pack) -> Result<(), String> {
    let kind = owner.name();
    let extent = owner.extent_mm();
    let triangles: usize = pack.objects.iter().map(|o| o.triangles.len() + o.open_triangles.as_ref().map_or(0, Vec::len)).sum();
    check_triangle_count(owner, triangles).map_err(|e| format!("{kind} section {id}: {e}"))?;
    let beyond = |p: &[i32; 3]| p.iter().any(|v| i64::from(*v).abs() > extent);
    for o in &pack.objects {
        for t in o.triangles.iter().chain(o.open_triangles.iter().flatten()) {
            if let Some(p) = t.iter().find(|p| beyond(p)) {
                return Err(format!(
                    "{kind} section {id}: object {} has a point {p:?} mm beyond the section extent ±{extent} mm (WP-F8 §3.4)",
                    o.id
                ));
            }
        }
    }
    for p in &pack.poses {
        let origins = std::iter::once(&p.initial.origin).chain(p.motion.iter().flat_map(|m| [&m.open.origin, &m.closed.origin]));
        if let Some(o) = origins.into_iter().find(|o| beyond(o)) {
            return Err(format!("{kind} section {id}: pose {} at {o:?} mm is beyond the section extent ±{extent} mm (WP-F8 §3.4)", p.id));
        }
    }
    if let Some(s) = pack.supports.iter().find(|s| beyond(&s.point)) {
        return Err(format!("{kind} section {id}: support {} at {:?} mm is beyond the section extent ±{extent} mm", s.id, s.point));
    }
    // A ship grid is the walker's membership volume (§5.2, finding r27-7); an environment's grid is its `interior` grid.
    for o in pack.objects.iter().filter(|o| owner == Owner::Vehicle && o.layer == uc_pack::Layer::Grid) {
        if let Some((a, b)) = unpaired_edge(&o.triangles) {
            return Err(format!(
                "{kind} section {id}: grid object {} is not closed: its edge {a:?}–{b:?} mm is used by an odd number of its triangles (WP-F8 §5.2)",
                o.id
            ));
        }
    }
    Ok(())
}
/// WP-F8 §3.4's triangle bound for a contact section of `owner`, both aperture endpoints counted.
pub fn check_triangle_count(owner: Owner, triangles: usize) -> Result<(), String> {
    let limit = match owner {
        Owner::Vehicle => VEHICLE_TRIANGLES,
        Owner::Environment => ENVIRONMENT_TRIANGLES,
    };
    if triangles > limit {
        return Err(format!("{triangles} contact triangles exceed the {} bound {limit} (WP-F8 §3.4)", owner.name()));
    }
    Ok(())
}
/// The least undirected edge (as the parity test quantises it: the exact integer endpoints, ordered) used by an odd
/// number of the triangles, if any.
pub fn unpaired_edge(triangles: &[uc_pack::Triangle]) -> Option<([i32; 3], [i32; 3])> {
    let mut count: BTreeMap<([i32; 3], [i32; 3]), u32> = BTreeMap::new();
    for t in triangles {
        for k in 0..3 {
            let (a, b) = (t[k], t[(k + 1) % 3]);
            let key = if a <= b { (a, b) } else { (b, a) };
            *count.entry(key).or_default() += 1;
        }
    }
    count.into_iter().find(|(_, n)| n % 2 == 1).map(|(e, _)| e)
}

fn interior(i: &Interior, owner: Owner, pack: &Pack) -> Result<(), String> {
    // The codec's own checks first: a bundle need not come from the decoder.
    i.validate().map_err(|e| format!("{e:#}"))?;
    let declared = i.owner().expect("validated");
    if declared != owner {
        return Err(format!("declares a {} owner, but its id names a {} section (WP-F8 §3.5, finding r13-8)", declared.name(), owner.name()));
    }
    if i.apertures.len() != pack.apertures.len() {
        return Err(format!("{} aperture rows, but its contact section has {} apertures", i.apertures.len(), pack.apertures.len()));
    }
    let objects = pack.objects.len();
    let mut carried: BTreeMap<u32, &str> = BTreeMap::new();
    for lift in &i.lifts {
        let name = lift.entity.as_str();
        let mut lo = [i32::MAX; 3];
        let mut hi = [i32::MIN; 3];
        for &o in &lift.carriage {
            let object = pack
                .objects
                .get(o as usize)
                .ok_or_else(|| format!("lift {name}: carriage object {o} is not below the object count {objects}"))?;
            if let Some(other) = carried.insert(o, name) {
                return Err(format!("lift {name}: carriage object {o} ({}) is also lift {other}'s", object.id));
            }
            if let Some(a) = object.aperture
                && i.apertures.get(a as usize).is_some_and(|r| r.role == role::DOOR)
                && !lift.gates.contains(&a)
            {
                return Err(format!(
                    "lift {name}: door aperture {a} ({}) rides its carriage (object {}) but is not one of its gates (WP-F8 §3.2, finding r22-5)",
                    pack.apertures[a as usize].id, object.id
                ));
            }
            for p in object.triangles.iter().chain(object.open_triangles.iter().flatten()).flatten() {
                for k in 0..3 {
                    lo[k] = lo[k].min(p[k]);
                    hi[k] = hi[k].max(p[k]);
                }
            }
        }
        if lift.carriage.is_empty() {
            return Err(format!("lift {name}: no carriage object"));
        }
        for k in 0..3 {
            if lo[k] != lift.carriage_lo_mm[k] || hi[k] != lift.carriage_hi_mm[k] {
                return Err(format!(
                    "lift {name}: the stored carriage AABB on axis {k} is [{}, {}] mm, its objects over both endpoints span [{}, {}] mm (WP-F8 §3.5)",
                    lift.carriage_lo_mm[k], lift.carriage_hi_mm[k], lo[k], hi[k]
                ));
            }
        }
    }
    // Seats: one row per `Seat` pose, each naming a `Seat` pose, distinct pose ids.
    let mut ids = BTreeSet::new();
    for p in pack.poses.iter().filter(|p| p.kind == PoseKind::Seat) {
        if !ids.insert(p.id.as_str()) {
            return Err(format!("two Seat poses share the id {} (WP-F8 §3.5, finding r14-2)", p.id));
        }
    }
    let mut rows = BTreeSet::new();
    for s in &i.seats {
        let pose = pack
            .poses
            .get(s.pose as usize)
            .ok_or_else(|| format!("seat row names pose {}, not below the pose count {}", s.pose, pack.poses.len()))?;
        if pose.kind != PoseKind::Seat {
            return Err(format!("seat row names pose {} ({}), a {:?} pose, not a Seat", s.pose, pose.id, pose.kind));
        }
        if !rows.insert(s.pose) {
            return Err(format!("two seat rows name the Seat pose {} ({})", s.pose, pose.id));
        }
        for k in 0..3 {
            let d = i64::from(s.exit_position_um[k]) - i64::from(pose.initial.origin[k]) * 1_000;
            if d.abs() > SEAT_EXIT_REACH_UM {
                return Err(format!("seat {}: its exit end is {d} µm from the seat on axis {k}, beyond 5 m", pose.id));
            }
        }
        if !Quat(s.exit_rotation).is_canonical() {
            return Err(format!("seat {}: its exit rotation {:?} is not a canonical quaternion", pose.id, s.exit_rotation));
        }
    }
    if let Some((k, p)) = pack.poses.iter().enumerate().find(|(k, p)| p.kind == PoseKind::Seat && !rows.contains(&(*k as u32))) {
        return Err(format!("the Seat pose {k} ({}) has no seat row (WP-F8 §3.5, finding r14-2)", p.id));
    }
    for l in &i.ladders {
        if !Quat(l.rotation).is_canonical() {
            return Err(format!("ladder {}: its rotation {:?} is not a canonical quaternion", l.entity, l.rotation));
        }
        for (name, c) in uc_pack::interior::LADDER_CLIPS.iter().zip(&l.clips) {
            if !Quat(c.rotation).is_canonical() {
                return Err(format!("ladder {}: clip {name}'s rotation {:?} is not a canonical quaternion", l.entity, c.rotation));
            }
        }
    }
    Ok(())
}

/// The stances that walk (Stand and Crouch): the clearance and cross-section rules' subjects.
const WALKING: [usize; 2] = [uc_pack::actor::STAND, uc_pack::actor::CROUCH];

/// The slope rule for every stance and the stance clearance rule for the walking stances (WP-F8 §3.4).
pub fn actor(a: &Actor) -> Result<(), String> {
    a.validate().map_err(|e| format!("{e:#}"))?;
    let theta = f64::from(a.max_climb_angle_udeg) * 1e-6 * core::f64::consts::PI / 180.0;
    let (s, c, t) = (libm::sin(theta), libm::cos(theta), libm::tan(theta));
    for (k, st) in a.stances.iter().enumerate() {
        let name = uc_pack::actor::STANCES[k];
        let g = f64::from(st.leg_gap_um().expect("validated"));
        let r_g = f64::from(st.probe_diameter_um()) / 2.0;
        if r_g * s * t > g / 2.0 {
            return Err(format!(
                "{name}: the slope rule r_g · sin θ · tan θ = {:.3} µm exceeds g ÷ 2 = {:.1} µm at maxClimbAngle {} µdeg (WP-F8 §3.4)",
                r_g * s * t,
                g / 2.0,
                a.max_climb_angle_udeg
            ));
        }
        if WALKING.contains(&k) {
            let r = f64::from(st.radius_um());
            if (g + r) * c < r + CLEARANCE_UM {
                return Err(format!(
                    "{name}: the stance clearance rule (g + r) · cos θ = {:.3} µm is below r + 2 mm = {:.0} µm at maxClimbAngle {} µdeg (WP-F8 §3.4)",
                    (g + r) * c,
                    r + CLEARANCE_UM,
                    a.max_climb_angle_udeg
                ));
            }
        }
    }
    Ok(())
}

/// The cross-section rule (WP-F8 §3.4): `V_sup ÷ 60` and every lift's `MaxSpeed ÷ 60` strictly below half of each
/// walking stance's leg gap, compared exactly as `2 v < 60 g`.
pub fn cross_section(a: &Actor, lifts: &[(&str, &uc_pack::interior::Lift)]) -> Result<(), String> {
    for k in WALKING {
        let name = uc_pack::actor::STANCES[k];
        let g = u64::from(a.stances[k].leg_gap_um().expect("validated"));
        if 2 * V_SUP_UM_S >= 60 * g {
            return Err(format!(
                "{name}: its leg gap {g} µm is not above twice V_sup ÷ 60 (166,666⅔ µm per tick); the least admitted is 333,334 µm"
            ));
        }
        for (section, lift) in lifts {
            if 2 * u64::from(lift.max_speed_um_s) >= 60 * g {
                return Err(format!(
                    "{name}: lift {} of {section} steps {} µm/s ÷ 60 per tick, not below half its leg gap {g} µm",
                    lift.entity, lift.max_speed_um_s
                ));
            }
        }
    }
    Ok(())
}
