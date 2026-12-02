//! The quantum leg (WP-F6, `docs/work-packages/WP-F6-quantum-leg.md`): spool, calibration, acceleration stages,
//! cruise, braking, cooldown and progress along a route.
//!
//! PR 1 holds the admission only (§9): every field of the quantum section (kind 6) that F6 reads, per ship asset, and
//! every quantum destination of the world section, checked at session creation and kept as admitted integers. Nothing
//! steps yet: the state machine and the leg are PR 2's.
//! - **Drives** ([`Drive::admit`]): both profiles by the same rules (PR 2 flies `normal`, PR 3 `spline`); the `f32`
//!   leaves converted once (row F6-11): calibration values to ppm half away from the exact `f32`, the angle limits to
//!   cosines `round_half_away(10⁶ cos(θ · π ÷ 180))` in binary64 with `libm::cos`, in that operation order.
//! - **Destinations** ([`destinations`]): the radii and the grid margin of every body ancestor, on the world section's
//!   content frames; `bundle_frames` runs it, so every bundle check refuses what session creation refuses.
//!
//! PR 2 adds the state machine, the leg and the arrival (§4–§8): the canonical [`state::QuantumState`] of each ship,
//! the plan ([`plan`]), the route's exact geometry ([`geometry`]), the per-asset integers the rules derive once at
//! session creation (rows F6-10, F6-11), the event and refusal codes. The world drives them (`world_quantum.rs`): stage
//! 1's orders and departure, stage 3q's spool, calibration and cooldown, stage 4q's progress and stage 6's arrival.
use crate::{
    content::ContentFrame,
    environment::EXIT_MARGIN_UM,
    flight::{aero::ppm_of_bits, num::{U256, div_half_away}},
    position::{Exact, PER_UM},
};
use uc_pack::quantum::{Profile as PackProfile, Quantum};

pub mod geometry;
pub mod plan;
pub mod state;
pub use state::{Leg, Phase, QuantumState, Sample};

/// The quantum events (§8.1), `UcEvent` codes from 64.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Code {
    Spooled = 64,
    Calibrated = 65,
    CalibrationLost = 66,
    Departed = 67,
    Arrived = 68,
    Aborted = 69,
    Dropped = 70,
    Ready = 71,
}
/// One quantum event, in emission order.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Event {
    pub entity: uc_protocol::PersistId,
    pub generation: u32,
    pub code: Code,
}

/// A command's quantum events (§8.1: an order emits at most two), in emission order.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Events([Option<Event>; 2]);
impl Events {
    pub fn push(&mut self, e: Event) {
        let slot = self.0.iter_mut().find(|s| s.is_none()).expect("at most two events a command");
        *slot = Some(e);
    }
    pub fn iter(&self) -> impl Iterator<Item = Event> + '_ {
        self.0.iter().flatten().copied()
    }
    pub fn len(&self) -> usize {
        self.iter().count()
    }
    pub fn is_empty(&self) -> bool {
        self.0[0].is_none()
    }
}

/// The order's actions (§4.2, `UC_QUANTUM.action`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Action {
    Spool = 1,
    Unspool = 2,
    Target = 3,
    ClearTarget = 4,
    Engage = 5,
    Abort = 6,
}
impl Action {
    pub fn from_code(c: u32) -> Option<Action> {
        Some(match c {
            1 => Action::Spool,
            2 => Action::Unspool,
            3 => Action::Target,
            4 => Action::ClearTarget,
            5 => Action::Engage,
            6 => Action::Abort,
            _ => return None,
        })
    }
}

/// The refusal codes (§4.4).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refusal {
    NotSpooled = 1,
    NoTarget = 2,
    NotCalibrated = 3,
    InCooldown = 4,
    InTransit = 5,
    UnknownDestination = 6,
    WithinObstruction = 7,
    Enclosed = 8,
    Docked = 9,
    AtDestination = 10,
    UnsupportedDestination = 11,
    Obstructed = 12,
    RouteBounds = 13,
    Reframe = 14,
    NotInTransit = 15,
    Braking = 16,
    WrongSpoolState = 17,
    NotAligned = 18,
    AlreadyAborted = 19,
    Unreachable = 20,
    BeyondRange = 21,
}
/// The command kind's tag in a refused receipt's high word (§8.1): `UC_QUANTUM`.
pub const RESULT_TAG: u64 = 21;
impl Refusal {
    /// The receipt's `result`: `(21 << 32) | code`.
    pub fn result(self) -> u64 {
        (RESULT_TAG << 32) | self as u64
    }
}

/// §9's engage-time coordinate cap: `2⁶¹` µm per axis of the route frame.
pub const COORD_MAX_UM: i128 = 1 << 61;
/// The shortest route, s-units (§6.1).
pub const LENGTH_MIN: i128 = 1 << 20;
/// The progress product's bound, `max |Δᵢ| · (W_max + 1) ≤ 2¹²⁶` (§9).
pub const PROGRESS_MAX: u128 = 1 << 126;

/// `max(1?, round_half_away(t × 60 ÷ 10⁶))` ticks from µs (row F6-10).
fn ticks_of(us: i64, at_least_one: bool) -> u64 {
    let t = div_half_away(i128::from(us) * 60, 1_000_000) as u64;
    if at_least_one { t.max(1) } else { t }
}

/// The integers the rules derive once per profile at session creation (§5, §8.2, §9).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Ticks {
    pub spool: u64,
    pub delay: u64,
    pub cool: u64,
    /// `step_max = round_half_away(rate_ppm ÷ 60)` and `n_cal = ⌈min_ppm ÷ step_max⌉` (§8.2).
    pub step_max: u64,
    pub n_cal: u64,
    /// `k_min = 1 + max(spool, delay + n_cal)`.
    pub k_min: u64,
    /// `N_min`: the plan's `N` for `v₀ = E_v`, `L = 2²⁰` (§8.2), and `top_E = n₂`.
    pub n_min: u64,
    pub top_e: u64,
}

/// §9's bounds.
pub const DRIVE_SPEED_MAX_MM_S: i64 = 1 << 46;
pub const ACCEL_MAX_MM_S2: i64 = 1 << 40;
/// `n₁(v₀ = 0) + n₂`, ticks.
pub const RAMP_TICKS_MAX: i64 = 1 << 16;
pub const TIME_MAX_US: i64 = 1 << 32;
pub const RATE_MAX_PPM: i64 = 1 << 40;
pub const REQUIREMENT_MAX_PPM: i64 = 1 << 50;
/// A destination's largest arrival radius, F3's sphere cap (`uc_pack::world::SPHERE_MAX_UM`).
pub const ARRIVAL_MAX_UM: i64 = 1 << 50;
/// v-units per mm/s and µm/s² per mm/s² (F4's lattice: a v-unit is one s-unit a tick, 1/60 of 3,600 per µm).
const V_PER_MM_S: i64 = 60_000;
const A_PER_MM_S2: i64 = 1_000;
/// Ticks a second, and the calibration step's divisor `60 × 10⁶` (row F6-14).
const STEP_DIVISOR: i128 = 60 * 1_000_000;

/// One admitted profile: F2's integers as stored, and the converted calibration values.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Profile {
    pub drive_speed_mm_s: i64,
    pub engage_speed_mm_s: i64,
    pub stage_one_accel_mm_s2: i64,
    pub stage_two_accel_mm_s2: i64,
    pub spool_up_us: i64,
    pub cooldown_us: i64,
    pub calibration_delay_us: i64,
    /// Calibration ppm (one calibration unit is 10⁶) per second, and the requirement's bounds.
    pub rate_ppm: i64,
    pub min_ppm: i64,
    pub max_ppm: i64,
    /// `round_half_away(10⁶ cos θ)` of the process and warning angle limits.
    pub c_process: i64,
    pub c_warning: i64,
    /// `n₁(v₀ = 0) + n₂`: the ramp's ticks from rest (§6.4, rows F6-2 and F6-3).
    pub ramp_ticks: i64,
    /// The tick counts and restore bounds derived from the profile (§5, §8.2).
    pub ticks: Ticks,
}
impl Profile {
    /// The profile's law in lattice units (§6.4).
    pub fn law(&self) -> plan::Law {
        plan::Law::new(self.drive_speed_mm_s, self.engage_speed_mm_s, self.stage_one_accel_mm_s2, self.stage_two_accel_mm_s2)
    }
    /// `round_half_away(rate_ppm × cos_ppm ÷ (60 × 10⁶))` (row F6-14).
    pub fn step(&self, cos_ppm: i64) -> u64 {
        div_half_away(i128::from(self.rate_ppm) * i128::from(cos_ppm), STEP_DIVISOR) as u64
    }
    /// `T_abort = max(1, round_half_away(cooldown_us × 60 × min(u, D_v) ÷ (10⁶ × D_v)))` (§5.3, row F6-14).
    pub fn abort_cooldown(&self, u_abort: i128) -> u64 {
        let d_v = self.law().d_v;
        let u = u_abort.clamp(0, d_v);
        (div_half_away(i128::from(self.cooldown_us) * 60 * u, 1_000_000 * d_v) as u64).max(1)
    }
}
/// An admitted quantum section.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Drive {
    pub normal: Profile,
    pub spline: Profile,
    /// `jumpRange`'s bits: finite and positive (§9); PR 2 derives the requirement's divisor and the range test from it.
    pub jump_range_bits: u32,
    /// `range2_s` (§6.1): `None` for an unbounded range.
    pub range2: Option<U256>,
}

/// `round_half_away(10⁶ cos(θ · π ÷ 180))`, θ in degrees from its `f32` bits: binary64, `libm::cos`, in that order.
pub fn cos_ppm_of_degrees(bits: u32) -> i64 {
    let theta = f64::from(f32::from_bits(bits));
    libm::round(libm::cos(theta * core::f64::consts::PI / 180.0) * 1_000_000.0) as i64
}
/// `n₁` from rest: `⌈E_v ÷ a₁⌉` with `E_v = 60,000 E` v-units and `a₁ = 1,000 A₁` (row F6-2).
fn n1_from_rest(engage_mm_s: i64, accel_one_mm_s2: i64) -> i128 {
    let e = i128::from(engage_mm_s) * i128::from(V_PER_MM_S);
    let a = i128::from(accel_one_mm_s2) * i128::from(A_PER_MM_S2);
    (e + a - 1) / a
}
/// `n₂ = max(1, round_half_away(120 (D − E) ÷ (A₁ + A₂)))` (row F6-3).
fn n2(drive: i64, engage: i64, one: i64, two: i64) -> i128 {
    div_half_away(120 * (i128::from(drive) - i128::from(engage)), i128::from(one) + i128::from(two)).max(1)
}

impl Profile {
    /// §9's admission of one profile; a refusal names the field.
    pub fn admit(p: &PackProfile) -> Result<Profile, String> {
        let (d, e, a1, a2) = (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2);
        if !(1..=DRIVE_SPEED_MAX_MM_S).contains(&d) {
            return Err(format!("drive_speed_mm_s {d} is outside 1 to 2⁴⁶"));
        }
        if !(0..=d).contains(&e) {
            return Err(format!("engage_speed_mm_s {e} is outside 0 to the drive speed {d}"));
        }
        for (a, field) in [(a1, "stage_one_accel_mm_s2"), (a2, "stage_two_accel_mm_s2")] {
            if !(1..=ACCEL_MAX_MM_S2).contains(&a) {
                return Err(format!("{field} {a} is outside 1 to 2⁴⁰"));
            }
        }
        let ramp = n1_from_rest(e, a1) + n2(d, e, a1, a2);
        if ramp > i128::from(RAMP_TICKS_MAX) {
            return Err(format!("the ramp from rest, n₁ + n₂ = {ramp} ticks, exceeds 2¹⁶ (stage accelerations)"));
        }
        for (t, field) in [
            (p.spool_up_us, "spool_up_us"),
            (p.cooldown_us, "cooldown_us"),
            (p.calibration_delay_us, "calibration_delay_us"),
        ] {
            if !(0..=TIME_MAX_US).contains(&t) {
                return Err(format!("{field} {t} is outside 0 to 2³² µs"));
            }
        }
        // The angle limits first: the rate's rule needs `c_process`. The decoder has checked every leaf finite.
        let (process, warning) =
            (p.calibration_process_angle_limit.value(), p.calibration_warning_angle_limit.value());
        if !(0.0 <= process && process <= warning && warning <= 90.0) {
            return Err(format!(
                "calibration_process_angle_limit {process} and calibration_warning_angle_limit {warning} are not \
                 0 ≤ process ≤ warning ≤ 90"
            ));
        }
        let c_process = cos_ppm_of_degrees(p.calibration_process_angle_limit.0);
        let c_warning = cos_ppm_of_degrees(p.calibration_warning_angle_limit.0);
        let rate = p.calibration_rate.value();
        let rate_ppm = ppm_of_bits(p.calibration_rate.0);
        if !(rate > 0.0) || rate_ppm > RATE_MAX_PPM {
            return Err(format!("calibration_rate {rate} ({rate_ppm} ppm) is not positive and at most 2⁴⁰ ppm"));
        }
        let step = div_half_away(i128::from(rate_ppm) * i128::from(c_process), STEP_DIVISOR);
        if step < 1 {
            return Err(format!(
                "calibration_rate {rate} ({rate_ppm} ppm) advances {step} ppm a tick at the process angle (cos {c_process} \
                 ppm): every tick inside it must advance"
            ));
        }
        let min_ppm = ppm_of_bits(p.min_calibration_requirement.0);
        let max_ppm = ppm_of_bits(p.max_calibration_requirement.0);
        if !(1..=REQUIREMENT_MAX_PPM).contains(&min_ppm) {
            return Err(format!("min_calibration_requirement {min_ppm} ppm is outside 1 to 2⁵⁰"));
        }
        if !(min_ppm..=REQUIREMENT_MAX_PPM).contains(&max_ppm) {
            return Err(format!("max_calibration_requirement {max_ppm} ppm is outside the minimum {min_ppm} to 2⁵⁰"));
        }
        Ok(Profile {
            drive_speed_mm_s: d,
            engage_speed_mm_s: e,
            stage_one_accel_mm_s2: a1,
            stage_two_accel_mm_s2: a2,
            spool_up_us: p.spool_up_us,
            cooldown_us: p.cooldown_us,
            calibration_delay_us: p.calibration_delay_us,
            rate_ppm,
            min_ppm,
            max_ppm,
            c_process,
            c_warning,
            ramp_ticks: ramp as i64,
            ticks: Ticks { spool: 0, delay: 0, cool: 0, step_max: 0, n_cal: 0, k_min: 0, n_min: 0, top_e: 0 },
        }
        .with_ticks())
    }
    /// Row F6-10's tick counts and §8.2's per-asset bounds.
    fn with_ticks(mut self) -> Profile {
        let spool = ticks_of(self.spool_up_us, true);
        let delay = ticks_of(self.calibration_delay_us, false);
        let cool = ticks_of(self.cooldown_us, true);
        let step_max = div_half_away(i128::from(self.rate_ppm), 60) as u64;
        let n_cal = (self.min_ppm as u64).div_ceil(step_max);
        let law = self.law();
        let fast = plan::Plan::new(&law, law.e_v, LENGTH_MIN).expect("the shortest route at the engage speed is short");
        self.ticks = Ticks {
            spool,
            delay,
            cool,
            step_max,
            n_cal,
            k_min: 1 + spool.max(delay + n_cal),
            n_min: fast.n(),
            top_e: law.n2(),
        };
        self
    }
}

impl Drive {
    /// §9's admission of a ship's quantum section: both profiles, and the jump range finite and positive.
    pub fn admit(q: &Quantum) -> Result<Drive, String> {
        let normal = Profile::admit(&q.normal).map_err(|e| format!("normal profile: {e}"))?;
        let spline = Profile::admit(&q.spline).map_err(|e| format!("spline profile: {e}"))?;
        let range = q.jump_range.value();
        if !(range.is_finite() && range > 0.0) {
            return Err(format!("jump_range {range} is not finite and positive"));
        }
        Ok(Drive { normal, spline, jump_range_bits: q.jump_range.0, range2: geometry::range2_s(q.jump_range.0) })
    }
}

/// An admitted quantum destination of the world section (§9).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Destination {
    /// Its content frame (world frame k is content frame k + 1).
    pub frame: u32,
    /// Its marker in that frame, s-units.
    pub marker: Exact,
    pub arrival_um: i64,
    pub obstruction_um: i64,
    pub record_guid: String,
    /// World schema 3's flag (§3.1).
    pub on_parent_surface: bool,
}

/// §9's admission of the world section's destinations on its content frames (in order, parents first): each
/// destination's arrival radius `≥ 1`, above its obstruction radius `≥ 0`, at most 2⁵⁰ µm; its frame a content frame;
/// and for **every** body ancestor `B` of its frame, the frame inclusive, `|marker in B| + arrival + 1 m ≤ r_B`, with the
/// marker carried up the content links (each frame's stored orientation; positions only, exactly) and compared per
/// axis first, then by squares. Several destinations may share a frame.
pub fn destinations(w: &uc_pack::World, frames: &[ContentFrame]) -> Result<Vec<Destination>, String> {
    let by_id: std::collections::BTreeMap<u32, &ContentFrame> = frames.iter().map(|f| (f.id, f)).collect();
    let mut out = Vec::with_capacity(w.destinations.len());
    for d in &w.destinations {
        let what = || format!("destination {} ({})", d.record, d.record_guid);
        let (arrival, obstruction) = (d.arrival_radius_um, d.obstruction_radius_um);
        if !(1..=ARRIVAL_MAX_UM).contains(&arrival) {
            return Err(format!("{}: arrival_radius_um {arrival} is outside 1 to 2⁵⁰", what()));
        }
        if !(0..arrival).contains(&obstruction) {
            return Err(format!(
                "{}: obstruction_radius_um {obstruction} is not below the arrival radius {arrival} and at least 0",
                what()
            ));
        }
        let frame = d.frame + 1;
        let Some(start) = by_id.get(&frame) else {
            return Err(format!("{}: frame {} is not a content frame", what(), d.frame));
        };
        let marker = crate::position::from_um(d.marker_um);
        // Every body ancestor, the destination's own frame first.
        let mut c = marker;
        let mut f = *start;
        loop {
            if let Some(body) = f.body {
                let room = PER_UM * (i128::from(body.grid_radius_um) - i128::from(arrival) - i128::from(EXIT_MARGIN_UM));
                let inside = room >= 0
                    && c.iter().all(|v| v.abs() <= room)
                    && c.iter().map(|v| v * v).sum::<i128>() <= room * room;
                if !inside {
                    return Err(format!(
                        "{}: its marker, arrival radius and 1 m reach beyond body frame {}'s grid ({} µm)",
                        what(),
                        f.id,
                        body.grid_radius_um
                    ));
                }
            }
            // Up one link, while a body ancestor remains (F3's walk of a point: the range checked after each link).
            let mut above = by_id.get(&f.parent).copied();
            while let Some(a) = above.filter(|a| a.body.is_none()) {
                above = by_id.get(&a.parent).copied();
            }
            if above.is_none() {
                break;
            }
            let parent = by_id[&f.parent];
            let r = f.orientation.matrix().rotate(c);
            c = crate::position::add(f.translation(), r)
                .filter(|p| crate::position::in_range(*p))
                .ok_or_else(|| format!("{}: its marker leaves the admitted range", what()))?;
            f = parent;
        }
        out.push(Destination {
            frame,
            marker,
            arrival_um: arrival,
            obstruction_um: obstruction,
            record_guid: d.record_guid.clone(),
            on_parent_surface: d.on_parent_surface.is_some_and(|s| s.value),
        });
    }
    Ok(out)
}
