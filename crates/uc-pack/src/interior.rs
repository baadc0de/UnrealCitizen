//! The `interior` section (kind 8, schema 1; WP-F8 §3.2, §3.6): a ship's or an environment's walkable interior beside
//! its contact section of the same id — the physics grid, one row per aperture of the contact section (its door role,
//! clip timings, playable ends, authored lock and origin), and for a vehicle its lifts, door sensors, item-port door
//! links, ladders and seats.
//!
//! - **Wire** (pack v2's contract): the fields in declaration order, fixed-width little-endian bincode 1, strings and
//!   sequences prefixed by a `u64` count, an option a one-byte 0/1 tag (the grid's box is `extent u8`: 0 whole frame,
//!   1 box), a `bool` one byte. Absolute positions are `i32` millimetres (the contact section's unit and range);
//!   displacements and the seat exit end are micrometres. The record path of every row follows the numeric payload as
//!   one sequence of strings ([`Interior::provenance_rows`]).
//! - [`Interior::validate`] holds **the checks one section can make alone** (WP-F8 §3.5): lengths, tags, ranges, signs,
//!   §3.4's bounds on its own fields and the relations inside it. The cross-section checks — the owner resolved and of
//!   the declared kind, the aperture count, every object and pose ordinal, carriage objects and their AABB, carried
//!   doors, closed grid objects, seat poses — are `uc_rules::interior`'s, at bundle merge and session admission.
use anyhow::{Result, bail, ensure};
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};

/// WP-F8 §3.4's single-section bounds on the interior (each a register row, §11).
pub mod bounds {
    /// A vehicle section's extent: every contact and `interior` point within ±2¹⁸ mm of the section origin.
    pub const VEHICLE_EXTENT_MM: i64 = 1 << 18;
    /// An environment section's extent: ±2²⁵ mm.
    pub const ENVIRONMENT_EXTENT_MM: i64 = 1 << 25;
    /// Grid gravity per component, µm/s² (WP-F5's bound).
    pub const GRAVITY_MAX: i64 = 1 << 30;
    /// Apertures per vehicle.
    pub const VEHICLE_APERTURES: usize = 1_024;
    /// Door clip completion and playback ticks (2 min; the C2's rear ramp plays 1,000, `hangar_xltop_001`'s top door
    /// 3,000; WP-F8 implementation note i8), and a seat's rig-timed actions.
    pub const DOOR_TICKS: u32 = 7_200;
    /// Lifts per vehicle; stops per lift; the stops' span along their axis (mm).
    pub const LIFTS: usize = 16;
    pub const STOPS: (usize, usize) = (2, 8);
    pub const LEG_MM: i64 = 64_000;
    /// Lift `MaxSpeed`, µm/s.
    pub const LIFT_SPEED: (u32, u32) = (500_000, 10_000_000);
    /// Lift acceleration `MaxSpeed² ÷ (2 EasingDistance)`, µm/s².
    pub const LIFT_ACCEL: (u64, u64) = (100_000, 5_000_000);
    /// `OpenWaitTime`, ticks. The doors-open dwell has the same two-minute budget as door playback.
    pub const LIFT_OPEN_WAIT_TICKS: u32 = 7_200;
    /// `QueueWaitTime` and ladder remount delay, ticks.
    pub const WAIT_TICKS: u32 = 600;
    /// `IdlingPeriod`, ticks (carried, unused: 10 minutes; the C2's is 120 s, WP-F8 implementation note i9).
    pub const IDLING_TICKS: u32 = 36_000;
    /// Call sources per lift; door verbs per source.
    pub const SOURCES: usize = 64;
    pub const VERBS: usize = 8;
    /// Sensors per vehicle; the stored AABB's half extents (mm); exit delay (ticks).
    pub const SENSORS: usize = 256;
    /// Half extents: the runtime reads a trigger as `offset ± extent` (`SCImportJob.cpp`), the C2's up to 6 m (WP-F8
    /// implementation note i10).
    pub const SENSOR_HALF_MM: (i64, i64) = (50, 24_000);
    pub const SENSOR_DELAY: u32 = 120;
    /// Door links per vehicle; the deepest chain (the runtime stops following at depth 9).
    pub const LINKS: usize = 1_024;
    pub const LINK_DEPTH: usize = 8;
    /// Ladders per vehicle and their fields.
    pub const LADDERS: usize = 16;
    pub const LADDER_HEIGHT_UM: (u32, u32) = (500_000, 20_000_000);
    /// `animationTravelDistance`, ppm of a rung.
    pub const TRAVEL_PPM: (u32, u32) = (100_000, 100_000_000);
    /// The climb loop's whole-length root rise, µm; at most 2 m per rung.
    pub const RISE_UM: (u32, u32) = (100_000, 10_000_000);
    pub const RISE_PER_RUNG_UM: u64 = 2_000_000;
    /// Ladder speeds (ppm of rungs/s) and accelerations (ppm of rungs/s²), in `(0, 100]`.
    pub const RUNG_RATE_MAX: u32 = 100_000_000;
    /// The fastest climb a ladder's speeds give, µm/s.
    pub const CLIMB_MAX_UM_S: u64 = 10_000_000;
    /// Sprint scales, ppm.
    pub const SPRINT_SCALE_MAX: u32 = 2_000_000;
    /// Ladder offsets, radii and clip displacements, µm.
    pub const LADDER_REACH_UM: u32 = 5_000_000;
    /// Played (body-timed) clip durations, ticks.
    pub const PLAYED_TICKS: (u32, u32) = (1, 1 << 16);
}

/// Who the section describes, as declared on the wire; at merge and admission it must equal the kind of the contact
/// section its id resolves to.
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub enum Owner {
    Vehicle,
    Environment,
}
impl Owner {
    pub fn code(self) -> u8 {
        match self {
            Owner::Vehicle => 1,
            Owner::Environment => 2,
        }
    }
    pub fn from_code(code: u8) -> Option<Self> {
        match code {
            1 => Some(Owner::Vehicle),
            2 => Some(Owner::Environment),
            _ => None,
        }
    }
    /// The section extent of this owner, mm.
    pub fn extent_mm(self) -> i64 {
        match self {
            Owner::Vehicle => bounds::VEHICLE_EXTENT_MM,
            Owner::Environment => bounds::ENVIRONMENT_EXTENT_MM,
        }
    }
    pub fn name(self) -> &'static str {
        match self {
            Owner::Vehicle => "vehicle",
            Owner::Environment => "environment",
        }
    }
}
/// A box grid extent: the shared extractor's integer micrometre bounds, unconverted (WP-F8 §3.4, finding r10-5).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct GridBox {
    pub min_um: [i64; 3],
    pub max_um: [i64; 3],
}
/// The physics grid: a vehicle's `SVehiclePhysicsGridParams` (whole frame), or an environment container's own grid as
/// the world pack's extractor returns it (whole frame or a box; a sphere is refused by the writer).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Grid {
    /// µm/s², pack basis.
    pub gravity_um_s2: [i64; 3],
    pub inherit: bool,
    /// `None`: the whole frame (wire `extent` 0); a box (wire `extent` 1, environments only).
    pub extent: Option<GridBox>,
}
/// An aperture's role (WP-F8 §3.2): the runtime's own door classification, the writer's landing gear, or anything else.
pub mod role {
    pub const DOOR: u8 = 1;
    pub const GEAR: u8 = 2;
    pub const OTHER: u8 = 3;
}
/// `playable`'s bits: the door call has a playable outcome on every qualifying rig.
pub mod playable {
    pub const OPEN: u8 = 1;
    pub const CLOSE: u8 = 2;
    pub const BOTH: u8 = OPEN | CLOSE;
}
/// One aperture of the contact section, by its ordinal.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct ApertureRow {
    /// [`role`]: 1 door, 2 gear, 3 other.
    pub role: u8,
    /// A door's collision completion ticks; 0 otherwise.
    pub open_ticks: u32,
    pub close_ticks: u32,
    /// A door's playback ticks (each at least its completion tick); 0 otherwise.
    pub open_play_ticks: u32,
    pub close_play_ticks: u32,
    /// [`playable`]'s bits; 0 for a non-door.
    pub playable: u8,
    /// The door record's `IsLocked` (one value over every qualifying rig); false without a record or for a non-door.
    pub initial_locked: bool,
    /// A door entity's origin, mm, pack basis; zeros otherwise.
    pub origin_mm: [i32; 3],
}
impl ApertureRow {
    /// A non-door row (gear or other): every door field zero.
    pub fn fixed(role: u8) -> Self {
        ApertureRow {
            role,
            open_ticks: 0,
            close_ticks: 0,
            open_play_ticks: 0,
            close_play_ticks: 0,
            playable: 0,
            initial_locked: false,
            origin_mm: [0; 3],
        }
    }
}
/// A lift's stop: its position (mm, pack basis) and its landing-door apertures.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Stop {
    pub position_mm: [i32; 3],
    pub landing_doors: Vec<u32>,
}
/// A gateway aperture and the stops at whose arrival it closes (bit `n`: `Arrived at n`).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Gateway {
    pub aperture: u32,
    pub arrived: u8,
}
/// A door verb a call source delivers: 1 open, 2 close, 3 toggle.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct DoorVerb {
    pub aperture: u32,
    pub verb: u8,
}
/// A press that requests a stop of this lift (`FSCLiftRequest{Source, Interaction}`), with the gateway verbs the same
/// interaction delivers, in delivery order.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct CallSource {
    pub entity: String,
    pub interaction: String,
    pub stop: u32,
    pub verbs: Vec<DoorVerb>,
}
/// An entity whose class has `SCItemElevatorParams` (WP-F8 §3.2, §6.3).
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Lift {
    pub entity: String,
    pub max_speed_um_s: u32,
    pub easing_distance_um: u32,
    pub open_wait_ticks: u32,
    pub queue_wait_ticks: u32,
    /// Carried, validated, unused.
    pub idling_ticks: u32,
    /// The carriage's objects (ordinals into the contact section).
    pub carriage: Vec<u32>,
    /// The carriage's AABB at the rest stop over both aperture endpoints of every carriage object, mm.
    pub carriage_lo_mm: [i32; 3],
    pub carriage_hi_mm: [i32; 3],
    pub gates: Vec<u32>,
    pub stops: Vec<Stop>,
    pub gateways: Vec<Gateway>,
    pub rest: u32,
    pub sources: Vec<CallSource>,
}
/// A proximity sensor bound to apertures: its trigger's enclosing ship-frame AABB (mm), the apertures it opens and its
/// exit delay.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Sensor {
    pub lo_mm: [i32; 3],
    pub hi_mm: [i32; 3],
    pub apertures: Vec<u32>,
    pub exit_delay_ticks: u32,
}
/// An item-port door link: after `source`'s move with verb `on` (1 open, 2 close), `target` is told `verb` (1 open,
/// 2 close, 3 toggle).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Link {
    pub source: u32,
    pub on: u8,
    pub target: u32,
    pub verb: u8,
}
/// One end of a ladder (bottom or top).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct LadderEnd {
    pub radius_walking_um: u32,
    pub radius_running_um: u32,
    pub radius_offset_um: u32,
    /// µdeg; 0 disables the test (a record value ≤ 0 is written as 0).
    pub approach_angle_udeg: u32,
    pub facing_angle_udeg: u32,
    pub remount_delay_ticks: u32,
}
/// A played ladder clip: its root displacement and rotation relative to the character root at its start (µm and F4's
/// quaternion at 2³⁰, ladder basis) and its duration (WP-F8 §3.3's played-clip rule).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct LadderClip {
    pub displacement_um: [i32; 3],
    pub rotation: [i32; 4],
    pub duration_ticks: u32,
}
/// The nine ladder clips' order.
pub const LADDER_CLIPS: [&str; 9] = [
    "mount_bottom",
    "mount_top",
    "dismount_bottom",
    "dismount_back_left",
    "dismount_back_right",
    "dismount_left_left",
    "dismount_left_right",
    "dismount_right_left",
    "dismount_right_right",
];
/// A ladder placement (Part B uses it).
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Ladder {
    pub entity: String,
    /// Origin at the bottom, mm; rotation F4's quaternion at 2³⁰ (axis up, facing).
    pub origin_mm: [i32; 3],
    pub rotation: [i32; 4],
    pub height_um: u32,
    pub auto_mountable: bool,
    pub bottom: LadderEnd,
    pub top: LadderEnd,
    pub player_horizontal_offset_um: u32,
    pub mount_climb_from_bottom_um: u32,
    pub stop_climb_from_bottom_um: u32,
    pub stop_climb_from_top_back_um: u32,
    pub stop_climb_from_top_left_um: u32,
    pub stop_climb_from_top_right_um: u32,
    pub exit_back: bool,
    pub exit_left: bool,
    pub exit_right: bool,
    /// Ppm of rungs per second.
    pub speed_up: u32,
    pub speed_down: u32,
    /// Ppm.
    pub sprint_up_scale: u32,
    pub sprint_down_scale: u32,
    /// Ppm of rungs per second².
    pub acceleration: u32,
    pub inertia_decay_rate: u32,
    pub ignore_static_collisions: bool,
    /// Ppm of a rung.
    pub travel_ppm: u32,
    /// The climb loop's whole-length root rise, µm.
    pub climb_rise_um: u32,
    /// In [`LADDER_CLIPS`]' order.
    pub clips: [LadderClip; 9],
}
/// A `Seat` pose's actions, each on its own clock, and its exit end at the attachment's initial state.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Seat {
    /// Ordinal of a `Seat` pose of the contact section.
    pub pose: u32,
    /// Body-timed (1 to 2¹⁶): enter, select, deselect, exit. Rig-timed (0 to [`bounds::DOOR_TICKS`], 7,200, like a door's
    /// playback ticks; WP-F8 implementation note i8): retract, deploy.
    pub enter_ticks: u32,
    pub retract_ticks: u32,
    pub select_ticks: u32,
    pub deselect_ticks: u32,
    pub deploy_ticks: u32,
    pub exit_ticks: u32,
    /// The composed exit end, vehicle-local µm (unrounded to the millimetre), and its rotation (2³⁰).
    pub exit_position_um: [i32; 3],
    pub exit_rotation: [i32; 4],
}
/// The section's payload.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Interior {
    /// [`Owner::code`]: 1 vehicle, 2 environment.
    pub owner: u8,
    pub grid: Option<Grid>,
    /// Exactly the contact section's apertures, in its order.
    pub apertures: Vec<ApertureRow>,
    pub lifts: Vec<Lift>,
    pub sensors: Vec<Sensor>,
    /// By ascending `source`; each source's links in rig-id, then data order.
    pub links: Vec<Link>,
    pub ladders: Vec<Ladder>,
    pub seats: Vec<Seat>,
    /// One record path per row, in [`Interior::provenance_rows`]' order.
    pub provenance: Vec<String>,
}

fn in_extent(what: &str, p: [i32; 3], extent_mm: i64) -> Result<()> {
    for (axis, v) in p.iter().enumerate() {
        ensure!(
            i64::from(*v).abs() <= extent_mm,
            "{what}: {} mm on axis {axis} is beyond the section extent ±{extent_mm} mm (WP-F8 §3.4)",
            v
        );
    }
    Ok(())
}
fn in_extent_um(what: &str, p: [i32; 3], extent_mm: i64) -> Result<()> {
    for (axis, v) in p.iter().enumerate() {
        ensure!(
            i64::from(*v).abs() <= extent_mm * 1_000,
            "{what}: {} µm on axis {axis} is beyond the section extent ±{extent_mm} mm (WP-F8 §3.4)",
            v
        );
    }
    Ok(())
}
/// A stored orientation `(x, y, z, w)` at 2³⁰ (the rules' `Quat`): the canonical sign (`w > 0`, or `w = 0` and the first
/// non-zero of `x, y, z` positive) and unit within `2⁶⁰ ± 2³⁴`. All its operands are the section's, so the codec checks
/// it (review round 3, Astra finding 11: it was admission's alone).
fn canonical_rotation(what: &str, q: [i32; 4]) -> Result<()> {
    let sign = match q[3] {
        w if w > 0 => true,
        0 => q[..3].iter().find(|&&v| v != 0).is_some_and(|&v| v > 0),
        _ => false,
    };
    let norm: i128 = q.iter().map(|&c| i128::from(c) * i128::from(c)).sum();
    ensure!(sign && (norm - (1i128 << 60)).abs() <= 1i128 << 34, "{what} {q:?} is not a canonical quaternion (WP-F8 §3.6)");
    Ok(())
}
fn at_most(what: &str, v: u32, max: u32) -> Result<()> {
    ensure!(v <= max, "{what} = {v} exceeds {max} (WP-F8 §3.4)");
    Ok(())
}
fn within(what: &str, v: u32, (lo, hi): (u32, u32)) -> Result<()> {
    ensure!((lo..=hi).contains(&v), "{what} = {v} is outside the admitted [{lo}, {hi}] (WP-F8 §3.4)");
    Ok(())
}
fn verb_ok(v: u8) -> bool {
    matches!(v, 1..=3)
}

impl Interior {
    /// The declared owner.
    pub fn owner(&self) -> Option<Owner> {
        Owner::from_code(self.owner)
    }
    /// An interior that carries nothing a case can see: no grid, every aperture a `door` with zero clip ticks, no
    /// playable end, no lock, empty lists (WP-F8 §10 PR 1's fixture migration).
    pub fn inert(owner: Owner, apertures: usize) -> Self {
        let mut i = Interior {
            owner: owner.code(),
            grid: None,
            apertures: vec![ApertureRow::fixed(role::DOOR); apertures],
            lifts: vec![],
            sensors: vec![],
            links: vec![],
            ladders: vec![],
            seats: vec![],
            provenance: vec![],
        };
        i.provenance = i.provenance_rows().into_iter().map(|r| format!("fixture:{r}")).collect();
        i
    }
    /// The rows the provenance sequence follows: the grid (when present), each aperture, lift, sensor, link, ladder
    /// and seat.
    pub fn provenance_rows(&self) -> Vec<String> {
        let mut rows = Vec::new();
        if self.grid.is_some() {
            rows.push("grid".to_owned());
        }
        rows.extend((0..self.apertures.len()).map(|i| format!("aperture[{i}]")));
        rows.extend((0..self.lifts.len()).map(|i| format!("lift[{i}]")));
        rows.extend((0..self.sensors.len()).map(|i| format!("sensor[{i}]")));
        rows.extend((0..self.links.len()).map(|i| format!("link[{i}]")));
        rows.extend((0..self.ladders.len()).map(|i| format!("ladder[{i}]")));
        rows.extend((0..self.seats.len()).map(|i| format!("seat[{i}]")));
        rows
    }
    /// The apertures bound to a lift (gate, landing door or gateway of any lift), by aperture.
    pub fn lift_bound(&self) -> BTreeMap<u32, usize> {
        let mut bound = BTreeMap::new();
        for (l, lift) in self.lifts.iter().enumerate() {
            for a in lift.gates.iter().chain(lift.stops.iter().flat_map(|s| &s.landing_doors)).chain(lift.gateways.iter().map(|g| &g.aperture)) {
                bound.entry(*a).or_insert(l);
            }
        }
        bound
    }
    /// The single-section checks (WP-F8 §3.5), each refusal naming the part and the value.
    pub fn validate(&self) -> Result<()> {
        use bounds::*;
        let Some(owner) = self.owner() else { bail!("owner {} is neither 1 (vehicle) nor 2 (environment)", self.owner) };
        let extent = owner.extent_mm();
        let vehicle = owner == Owner::Vehicle;
        if !vehicle {
            for (part, n) in [
                ("lifts", self.lifts.len()),
                ("sensors", self.sensors.len()),
                ("door links", self.links.len()),
                ("ladders", self.ladders.len()),
                ("seats", self.seats.len()),
            ] {
                ensure!(n == 0, "an environment's interior carries {n} {part}; they are vehicle-only (WP-F8 §3.5)");
            }
        }
        if let Some(g) = &self.grid {
            for (axis, c) in g.gravity_um_s2.iter().enumerate() {
                ensure!(c.unsigned_abs() <= GRAVITY_MAX as u64, "grid gravity {c} µm/s² on axis {axis} exceeds 2³⁰ (WP-F5 §3.1)");
            }
            match (&g.extent, vehicle) {
                (Some(_), true) => bail!("a vehicle grid is the whole frame; this one carries a box"),
                (Some(b), false) => {
                    for axis in 0..3 {
                        ensure!(b.min_um[axis] <= b.max_um[axis], "grid box min {} > max {} µm on axis {axis}", b.min_um[axis], b.max_um[axis]);
                        for v in [b.min_um[axis], b.max_um[axis]] {
                            ensure!(
                                v.unsigned_abs() <= (extent * 1_000) as u64,
                                "grid box bound {v} µm on axis {axis} is beyond the section extent ±{extent} mm (WP-F8 §3.4)"
                            );
                        }
                    }
                }
                (None, _) => {}
            }
        }
        if vehicle {
            ensure!(self.apertures.len() <= VEHICLE_APERTURES, "{} apertures exceed {VEHICLE_APERTURES} per vehicle", self.apertures.len());
        }
        let count = self.apertures.len();
        for (i, a) in self.apertures.iter().enumerate() {
            let what = format!("aperture {i}");
            match a.role {
                role::DOOR => {
                    for (name, completion, play) in
                        [("open", a.open_ticks, a.open_play_ticks), ("close", a.close_ticks, a.close_play_ticks)]
                    {
                        at_most(&format!("{what}: {name}_ticks"), completion, DOOR_TICKS)?;
                        at_most(&format!("{what}: {name}_play_ticks"), play, DOOR_TICKS)?;
                        ensure!(
                            play >= completion,
                            "{what}: {name}_play_ticks {play} is below its completion tick {completion} (WP-F8 §3.6)"
                        );
                    }
                    ensure!(a.playable & !playable::BOTH == 0, "{what}: playable {:#04x} has bits other than 0 and 1", a.playable);
                    in_extent(&format!("{what}: door origin"), a.origin_mm, extent)?;
                }
                role::GEAR | role::OTHER => {
                    ensure!(
                        *a == ApertureRow::fixed(a.role),
                        "{what}: {} aperture carries door fields (every door field must be zero)",
                        if a.role == role::GEAR { "a gear" } else { "an other" }
                    );
                }
                r => bail!("{what}: role {r} is not 1 (door), 2 (gear) or 3 (other)"),
            }
        }
        let aperture = |what: &str, a: u32| -> Result<&ApertureRow> {
            self.apertures.get(a as usize).ok_or_else(|| anyhow::anyhow!("{what}: aperture {a} is not below the aperture count {count}"))
        };
        // ---- Lifts ----
        ensure!(self.lifts.len() <= LIFTS, "{} lifts exceed {LIFTS} per vehicle", self.lifts.len());
        let mut owner_lift: BTreeMap<u32, &str> = BTreeMap::new();
        for lift in &self.lifts {
            let name = &lift.entity;
            ensure!(!name.is_empty(), "a lift without an entity id");
            within(&format!("lift {name}: MaxSpeed (µm/s)"), lift.max_speed_um_s, LIFT_SPEED)?;
            ensure!(
                lift.easing_distance_um >= 1,
                "lift {name}: EasingDistance is 0, an instant ramp the acceleration bound does not admit (WP-F8 §3.4)"
            );
            let v2 = u64::from(lift.max_speed_um_s).pow(2);
            let twice_e = 2 * u64::from(lift.easing_distance_um);
            // a = v² ÷ (2E) in [0.1, 5] m/s², compared exactly: a_lo · 2E ≤ v² ≤ a_hi · 2E.
            ensure!(
                LIFT_ACCEL.0 * twice_e <= v2 && v2 <= LIFT_ACCEL.1 * twice_e,
                "lift {name}: acceleration MaxSpeed² ÷ (2 EasingDistance) = {v2} ÷ {twice_e} µm/s² is outside [0.1, 5] m/s² \
                 (EasingDistance must be at least ⌈v² ÷ 10⁷⌉ = {} µm; WP-F8 §3.4)",
                v2.div_ceil(10_000_000)
            );
            at_most(&format!("lift {name}: OpenWaitTime (ticks)"), lift.open_wait_ticks, LIFT_OPEN_WAIT_TICKS)?;
            at_most(&format!("lift {name}: QueueWaitTime (ticks)"), lift.queue_wait_ticks, WAIT_TICKS)?;
            at_most(&format!("lift {name}: IdlingPeriod (ticks)"), lift.idling_ticks, IDLING_TICKS)?;
            for axis in 0..3 {
                ensure!(
                    lift.carriage_lo_mm[axis] <= lift.carriage_hi_mm[axis],
                    "lift {name}: carriage AABB lo > hi on axis {axis}"
                );
            }
            in_extent(&format!("lift {name}: carriage AABB lo"), lift.carriage_lo_mm, extent)?;
            in_extent(&format!("lift {name}: carriage AABB hi"), lift.carriage_hi_mm, extent)?;
            let n = lift.stops.len();
            ensure!((STOPS.0..=STOPS.1).contains(&n), "lift {name}: {n} stops; 2 to 8 are admitted");
            ensure!((lift.rest as usize) < n, "lift {name}: rest stop {} is not below its {n} stops", lift.rest);
            for (s, stop) in lift.stops.iter().enumerate() {
                in_extent(&format!("lift {name}: stop {s}"), stop.position_mm, extent)?;
            }
            // Strictly monotone along exactly one pack axis, the other two constant (no bends, Declared).
            let first = lift.stops[0].position_mm;
            let moving: Vec<usize> = (0..3).filter(|&k| lift.stops.iter().any(|s| s.position_mm[k] != first[k])).collect();
            let [axis] = moving.as_slice() else {
                bail!("lift {name}: its stops move along {} pack axes; exactly one is admitted (no bends)", moving.len())
            };
            let along: Vec<i64> = lift.stops.iter().map(|s| i64::from(s.position_mm[*axis])).collect();
            let rising = along.windows(2).all(|w| w[0] < w[1]);
            let falling = along.windows(2).all(|w| w[0] > w[1]);
            ensure!(rising || falling, "lift {name}: its stops are not strictly monotone along axis {axis}");
            let span = (along[n - 1] - along[0]).abs();
            ensure!(span <= LEG_MM, "lift {name}: its longest leg {span} mm exceeds {LEG_MM} mm");
            // Gate, landing doors (of all stops) and gateways: pairwise disjoint within the lift.
            let mut roles: BTreeMap<u32, String> = BTreeMap::new();
            let mut claim = |a: u32, what: String| -> Result<()> {
                if let Some(prev) = roles.insert(a, what.clone()) {
                    bail!("lift {name}: aperture {a} is both {prev} and {what} (WP-F8 §3.4, finding r7-12)");
                }
                Ok(())
            };
            for g in &lift.gates {
                claim(*g, "a gate".into())?;
            }
            for (s, stop) in lift.stops.iter().enumerate() {
                for d in &stop.landing_doors {
                    claim(*d, format!("a landing door of stop {s}"))?;
                }
            }
            for g in &lift.gateways {
                claim(g.aperture, "a gateway".into())?;
                ensure!(
                    u32::from(g.arrived) >> n == 0,
                    "lift {name}: gateway {} closes on arrival at a stop beyond its {n} stops ({:#04x})",
                    g.aperture,
                    g.arrived
                );
            }
            for (a, what) in &roles {
                let row = aperture(&format!("lift {name}: {what}"), *a)?;
                ensure!(row.role == role::DOOR, "lift {name}: aperture {a} ({what}) has role {}; a lift binds doors only", row.role);
                ensure!(
                    row.playable == playable::BOTH,
                    "lift {name}: door {a} ({what}) lacks a playable {} end; no lift waits on an inert door (WP-F8 §3.2)",
                    if row.playable & playable::OPEN == 0 { "open" } else { "close" }
                );
                if let Some(other) = owner_lift.insert(*a, name) {
                    bail!("aperture {a} is bound to two lifts, {other} and {name}");
                }
            }
            ensure!(lift.sources.len() <= SOURCES, "lift {name}: {} call sources exceed {SOURCES}", lift.sources.len());
            let gateways: BTreeSet<u32> = lift.gateways.iter().map(|g| g.aperture).collect();
            for w in lift.sources.windows(2) {
                let (a, b) = (&w[0], &w[1]);
                ensure!(
                    (a.entity.as_bytes(), a.interaction.as_bytes()) < (b.entity.as_bytes(), b.interaction.as_bytes()),
                    "lift {name}: call sources ({}, {}) and ({}, {}) are not strictly ordered by entity, then interaction",
                    a.entity,
                    a.interaction,
                    b.entity,
                    b.interaction
                );
            }
            for src in &lift.sources {
                let who = format!("lift {name}: call source ({}, {})", src.entity, src.interaction);
                ensure!(!src.entity.is_empty() && !src.interaction.is_empty(), "{who}: an empty entity or interaction");
                ensure!((src.stop as usize) < n, "{who}: stop {} is not below its {n} stops", src.stop);
                ensure!(src.verbs.len() <= VERBS, "{who}: {} door verbs exceed {VERBS}", src.verbs.len());
                for v in &src.verbs {
                    ensure!(verb_ok(v.verb), "{who}: verb {} is not 1, 2 or 3", v.verb);
                    ensure!(gateways.contains(&v.aperture), "{who}: its verb reaches aperture {}, not one of the lift's gateways", v.aperture);
                }
            }
        }
        // ---- Sensors ----
        ensure!(self.sensors.len() <= SENSORS, "{} sensors exceed {SENSORS} per vehicle", self.sensors.len());
        let lift_bound = self.lift_bound();
        let mut sensor_bound = BTreeSet::new();
        for (i, s) in self.sensors.iter().enumerate() {
            let what = format!("sensor {i}");
            in_extent(&format!("{what}: lo corner"), s.lo_mm, extent)?;
            in_extent(&format!("{what}: hi corner"), s.hi_mm, extent)?;
            for axis in 0..3 {
                let width = i64::from(s.hi_mm[axis]) - i64::from(s.lo_mm[axis]);
                ensure!(width >= 0, "{what}: lo > hi on axis {axis}");
                // Half extents in [50, 24,000] mm (`SENSOR_HALF_MM`, implementation note i10), compared on the width:
                // [100, 48,000] mm.
                ensure!(
                    (2 * SENSOR_HALF_MM.0..=2 * SENSOR_HALF_MM.1).contains(&width),
                    "{what}: half extent {}.{} mm on axis {axis} is outside [{}, {}] mm (WP-F8 §3.4)",
                    width / 2,
                    if width % 2 == 0 { 0 } else { 5 },
                    SENSOR_HALF_MM.0,
                    SENSOR_HALF_MM.1
                );
            }
            at_most(&format!("{what}: exit delay (ticks)"), s.exit_delay_ticks, SENSOR_DELAY)?;
            ensure!(!s.apertures.is_empty(), "{what}: binds no aperture");
            for a in &s.apertures {
                let row = aperture(&what, *a)?;
                ensure!(row.role == role::DOOR, "{what}: aperture {a} has role {}; a sensor binds doors only", row.role);
                ensure!(row.playable == playable::BOTH, "{what}: door {a} lacks a playable end; a sensor binds only doors with both");
                sensor_bound.insert(*a);
            }
        }
        // ---- Door links ----
        ensure!(self.links.len() <= LINKS, "{} door links exceed {LINKS} per vehicle", self.links.len());
        for w in self.links.windows(2) {
            ensure!(w[0].source <= w[1].source, "door links are not ordered by ascending source ({} after {})", w[1].source, w[0].source);
        }
        let mut graph: BTreeMap<u32, Vec<u32>> = BTreeMap::new();
        for (i, l) in self.links.iter().enumerate() {
            let what = format!("door link {i} ({} → {})", l.source, l.target);
            ensure!(matches!(l.on, 1 | 2), "{what}: on {} is not 1 (open) or 2 (close)", l.on);
            ensure!(verb_ok(l.verb), "{what}: verb {} is not 1, 2 or 3", l.verb);
            for (end, a) in [("source", l.source), ("target", l.target)] {
                let row = aperture(&what, a)?;
                ensure!(row.role == role::DOOR, "{what}: its {end} {a} has role {}; links join doors only", row.role);
                if let Some(lift) = lift_bound.get(&a) {
                    bail!("{what}: its {end} {a} is bound to lift {}; a lift-bound door takes its target from its lift only", self.lifts[*lift].entity);
                }
            }
            ensure!(!sensor_bound.contains(&l.source), "{what}: its source {} is bound to a sensor (WP-F8 §3.2, finding r33-5)", l.source);
            graph.entry(l.source).or_default().push(l.target);
        }
        // Acyclic, and no chain longer than 8 links.
        fn depth(a: u32, graph: &BTreeMap<u32, Vec<u32>>, memo: &mut BTreeMap<u32, usize>, on: &mut BTreeSet<u32>) -> Result<usize> {
            if let Some(d) = memo.get(&a) {
                return Ok(*d);
            }
            ensure!(on.insert(a), "door links form a cycle through aperture {a}");
            let mut d = 0;
            for t in graph.get(&a).map(Vec::as_slice).unwrap_or_default() {
                d = d.max(1 + depth(*t, graph, memo, on)?);
            }
            on.remove(&a);
            memo.insert(a, d);
            Ok(d)
        }
        let mut memo = BTreeMap::new();
        for a in graph.keys() {
            let d = depth(*a, &graph, &mut memo, &mut BTreeSet::new())?;
            ensure!(d <= LINK_DEPTH, "door links from aperture {a} form a chain of {d} links; at most {LINK_DEPTH} are followed");
        }
        // ---- Ladders ----
        ensure!(self.ladders.len() <= LADDERS, "{} ladders exceed {LADDERS} per vehicle", self.ladders.len());
        for l in &self.ladders {
            Self::check_ladder(l, extent)?;
            canonical_rotation(&format!("ladder {}: its rotation", l.entity), l.rotation)?;
            for (name, c) in LADDER_CLIPS.iter().zip(&l.clips) {
                canonical_rotation(&format!("ladder {}: clip {name}'s rotation", l.entity), c.rotation)?;
            }
        }
        // ---- Seats ----
        for s in &self.seats {
            let what = format!("seat (pose {})", s.pose);
            for (field, v) in [("enter", s.enter_ticks), ("select", s.select_ticks), ("deselect", s.deselect_ticks), ("exit", s.exit_ticks)] {
                within(&format!("{what}: {field}_ticks"), v, PLAYED_TICKS)?;
            }
            for (field, v) in [("retract", s.retract_ticks), ("deploy", s.deploy_ticks)] {
                at_most(&format!("{what}: {field}_ticks"), v, DOOR_TICKS)?;
            }
            in_extent_um(&format!("{what}: exit end"), s.exit_position_um, extent)?;
            canonical_rotation(&format!("{what}: its exit rotation"), s.exit_rotation)?;
        }
        let rows = self.provenance_rows();
        ensure!(
            self.provenance.len() == rows.len(),
            "provenance has {} entries, expected one per row ({})",
            self.provenance.len(),
            rows.len()
        );
        if let Some(i) = self.provenance.iter().position(String::is_empty) {
            bail!("provenance of {} is empty", rows[i]);
        }
        Ok(())
    }
    fn check_ladder(l: &Ladder, extent: i64) -> Result<()> {
        use bounds::*;
        let name = &l.entity;
        ensure!(!name.is_empty(), "a ladder without an entity id");
        in_extent(&format!("ladder {name}: origin"), l.origin_mm, extent)?;
        within(&format!("ladder {name}: height (µm)"), l.height_um, LADDER_HEIGHT_UM)?;
        within(&format!("ladder {name}: animationTravelDistance (ppm of a rung)"), l.travel_ppm, TRAVEL_PPM)?;
        within(&format!("ladder {name}: climb loop rise (µm)"), l.climb_rise_um, RISE_UM)?;
        // ρ = rise ÷ travel ≤ 2 m per rung: rise_um · 10⁶ ≤ 2 · 10⁶ µm · travel_ppm.
        ensure!(
            u64::from(l.climb_rise_um) * 1_000_000 <= RISE_PER_RUNG_UM * u64::from(l.travel_ppm),
            "ladder {name}: rise {} µm over {} ppm of a rung exceeds 2 m per rung",
            l.climb_rise_um,
            l.travel_ppm
        );
        for (field, v) in [("movementSpeedUpwards", l.speed_up), ("movementSpeedDownwards", l.speed_down)] {
            within(&format!("ladder {name}: {field} (ppm of rungs/s)"), v, (1, RUNG_RATE_MAX))?;
        }
        for (field, v) in [("movementAcceleration", l.acceleration), ("movementInertiaDecayRate", l.inertia_decay_rate)] {
            within(&format!("ladder {name}: {field} (ppm of rungs/s²)"), v, (1, RUNG_RATE_MAX))?;
        }
        for (field, v) in [("movementSprintUpSpeedScale", l.sprint_up_scale), ("movementSprintDownSpeedScale", l.sprint_down_scale)] {
            at_most(&format!("ladder {name}: {field} (ppm)"), v, SPRINT_SCALE_MAX)?;
        }
        // The climb targets: speed × max(1, sprint scale) × ρ ≤ 10 m/s, exactly:
        // speed_ppm · scale_ppm · rise_um ≤ 10⁷ µm/s · travel_ppm · 10⁶ (scale at least 10⁶ ppm).
        for (dir, speed, scale) in [("up", l.speed_up, l.sprint_up_scale), ("down", l.speed_down, l.sprint_down_scale)] {
            let lhs = u128::from(speed) * u128::from(scale.max(1_000_000)) * u128::from(l.climb_rise_um);
            let rhs = u128::from(CLIMB_MAX_UM_S) * u128::from(l.travel_ppm) * 1_000_000;
            ensure!(lhs <= rhs, "ladder {name}: its fastest climb {dir} exceeds 10 m/s");
        }
        for (field, v) in [
            ("playerHorizontalOffset", l.player_horizontal_offset_um),
            ("bottom radiusWhenWalking", l.bottom.radius_walking_um),
            ("bottom radiusWhenRunning", l.bottom.radius_running_um),
            ("bottom radiusOffset", l.bottom.radius_offset_um),
            ("top radiusWhenWalking", l.top.radius_walking_um),
            ("top radiusWhenRunning", l.top.radius_running_um),
            ("top radiusOffset", l.top.radius_offset_um),
        ] {
            at_most(&format!("ladder {name}: {field} (µm)"), v, LADDER_REACH_UM)?;
        }
        for (end, e) in [("bottom", &l.bottom), ("top", &l.top)] {
            at_most(&format!("ladder {name}: {end} remountDelay (ticks)"), e.remount_delay_ticks, WAIT_TICKS)?;
        }
        for (clip, c) in LADDER_CLIPS.iter().zip(&l.clips) {
            for (axis, d) in c.displacement_um.iter().enumerate() {
                ensure!(
                    d.unsigned_abs() <= LADDER_REACH_UM,
                    "ladder {name}: clip {clip}'s displacement {d} µm on axis {axis} exceeds 5 m"
                );
            }
            within(&format!("ladder {name}: clip {clip} duration (ticks)"), c.duration_ticks, PLAYED_TICKS)?;
        }
        // A nonempty climb interval and legal mount heights: the interval [stopBottom, height − max(stopTop over the
        // allowed exits)], nonempty (strict); the bottom mount height and the top mount's landing height inside it.
        let tops = [(l.exit_back, l.stop_climb_from_top_back_um), (l.exit_left, l.stop_climb_from_top_left_um), (l.exit_right, l.stop_climb_from_top_right_um)];
        let top_stop = tops.iter().filter(|(on, _)| *on).map(|(_, v)| i64::from(*v)).max().unwrap_or(0);
        let lo = i64::from(l.stop_climb_from_bottom_um);
        let hi = i64::from(l.height_um) - top_stop;
        ensure!(lo < hi, "ladder {name}: an empty climb interval [{lo}, {hi}] µm (stopClimbDistanceFromBottom ≥ height − stopClimbDistanceFromTop)");
        let mount_bottom = i64::from(l.mount_climb_from_bottom_um);
        ensure!(
            (lo..=hi).contains(&mount_bottom),
            "ladder {name}: mountClimbDistanceFromBottom {mount_bottom} µm is outside the climb interval [{lo}, {hi}] µm"
        );
        let mount_top = i64::from(l.height_um) + i64::from(l.clips[1].displacement_um[2]);
        ensure!(
            (lo..=hi).contains(&mount_top),
            "ladder {name}: the top mount lands at {mount_top} µm, outside the climb interval [{lo}, {hi}] µm"
        );
        Ok(())
    }
    pub fn summary(&self) -> String {
        let roles = |r| self.apertures.iter().filter(|a| a.role == r).count();
        format!(
            "owner={} grid={} apertures={} doors/gear/other={}/{}/{} lifts={} sensors={} links={} ladders={} seats={}",
            self.owner().map_or("?", Owner::name),
            self.grid.is_some(),
            self.apertures.len(),
            roles(role::DOOR),
            roles(role::GEAR),
            roles(role::OTHER),
            self.lifts.len(),
            self.sensors.len(),
            self.links.len(),
            self.ladders.len(),
            self.seats.len()
        )
    }
}
