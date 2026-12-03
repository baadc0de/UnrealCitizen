//! The `actor` section (kind 7, schema 1; WP-F8 §3.1, §3.6): one walking actor's stances, speeds, inertia, slopes and
//! jump, every value a DataCore field converted once at write time (WP-F8 row F8-1: half away from zero from the exact
//! `f32`; metres to µm, m/s to µm/s, rates and scales to ppm, degrees to µdeg). Its id is the entity class the writer
//! was given (`Player`).
//!
//! - **Wire** (pack v2's contract): the fields below in declaration order, fixed-width little-endian, no padding; a GUID
//!   is 16 bytes in record order; `bool` one byte (any value but 0 or 1 refused by the decoder); magnitudes unsigned,
//!   so a negative height, radius or speed cannot be encoded. The record path of every field follows the numeric
//!   payload as one sequence of strings in [`Actor::field_names`]' order.
//! - **Extents keep record component order** (`size`, `groundTraceSpreadSizes`); positions (`capsuleAxis`, `pivot`,
//!   `viewOffset`) are in the pack basis (record `(x, y, z)` → `(y, x, z)`, WP-F2's convention).
//! - [`Actor::validate`] is the codec's check and the single-section admission bounds of WP-F8 §3.4 on these fields
//!   (`Section::validate` runs it on encode, decode and in-memory admission alike). The rules that need trigonometry
//!   (the slope and stance clearance rules) and the bundle's cross-section rule are `uc_rules::interior`'s, at merge
//!   and at session admission, where they are evaluated once with `libm`.
use anyhow::{Result, ensure};
use serde::{Deserialize, Serialize};

/// The five stance rows the writer selects (WP-F8 §3.1.1), in wire order.
pub const STANCES: [&str; 5] = ["Stand", "StandArmed", "Crouch", "Ladder", "Seated"];
/// Index of each stance in [`Actor::stances`] and [`Actor::stance_rows`].
pub const STAND: usize = 0;
pub const STAND_ARMED: usize = 1;
pub const CROUCH: usize = 2;
pub const LADDER: usize = 3;
pub const SEATED: usize = 4;
/// The speed rows' fields (`ActorStanceSpeeds`), in wire order.
pub const SPEEDS: [&str; 7] = [
    "walkSlowSpeed",
    "walkMidSpeed",
    "walkFastSpeed",
    "runSlowSpeed",
    "runFastSpeed",
    "sprintSpeed",
    "defaultSpeed",
];
/// The movement modifiers' fields (`baseModifiers.standing` / `.crouched`), in wire order.
pub const MODIFIERS: [&str; 4] = ["strafeSpeedScale", "strafeForwardSpeedScale", "backwardSpeedScale", "groundSlopeSpeedScale"];
/// The gait codes (WP-F8 §4.2: 0 WalkSlow … 5 Sprint), one per speed row entry but `defaultSpeed`; the actor's default
/// gait is one of them (the Player's `FastRun` = 4, the speed row's `runFastSpeed`).
pub const GAITS: [&str; 6] = ["WalkSlow", "WalkMid", "WalkFast", "RunSlow", "RunFast", "Sprint"];

/// WP-F8 §3.4's single-section bounds on the actor (each a register row, §11).
pub mod bounds {
    /// Stance radius `size[0]`, µm.
    pub const RADIUS: (u32, u32) = (150_000, 800_000);
    /// Stance half-segment `size[2]`, µm.
    pub const HALF_SEGMENT: (u32, u32) = (25_000, 300_000);
    /// The stance clearance rule's margin: two skins (WP-F8 §3.4, finding r11-2), µm.
    pub const CLEARANCE_UM: f64 = 2_000.0;
    /// Leg gap `g = hc − h − r`, µm: the codec's range (an admitted bundle's floor is the cross-section rule's).
    pub const LEG_GAP: (u32, u32) = (175_000, 1_200_000);
    /// Each `groundTraceSpreadSizes` entry, µm.
    pub const SPREAD: (u32, u32) = (125_000, 1_000_000);
    /// `jumpHeight`, µm (0: no jump).
    pub const JUMP_HEIGHT_MAX: u32 = 1_000_000;
    /// Every gait speed, µm/s.
    pub const SPEED_MAX: u32 = 15_000_000;
    /// The direction scales, ppm.
    pub const SCALE_MAX: u32 = 1_000_000;
    /// `inertia`, `inertiaAccel`, ppm of 1/s.
    pub const INERTIA: (u32, u32) = (25_000_000, 60_000_000);
    /// `maxClimbAngle`, µdeg.
    pub const CLIMB_ANGLE: (u32, u32) = (20_000_000, 70_000_000);
    /// `minFallAngle`, `minSlideAngle`, µdeg.
    pub const ANGLE_MAX: u32 = 90_000_000;
    /// The capsule axis required of the stances that stand or climb (Stand, Crouch, Ladder), ppm.
    pub const UPRIGHT: [i32; 3] = [0, 0, 1_000_000];
}

/// One stance's `ActorStanceDimensions` (WP-F8 §3.1; layout `StarCitizen.exe 4.10.201.48085 sub_142f32530`).
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Stance {
    /// `size`, µm, record component order: radius `size[0]`, `size[1]` (carried, unused), half-segment `size[2]`.
    pub size_um: [u32; 3],
    /// `heightCollider`: the capsule centre above the feet along `capsuleAxis`, µm.
    pub height_collider_um: u32,
    /// `groundContactEps`, µm (carried, validated, unused).
    pub ground_contact_eps_um: u32,
    /// `groundTraceSpreadSizes`, µm, record component order.
    pub ground_trace_spread_um: [u32; 2],
    /// `capsuleAxis`, ppm, pack basis.
    pub capsule_axis_ppm: [i32; 3],
    /// `pivot`, µm, pack basis (carried, unused).
    pub pivot_um: [i32; 3],
    /// `viewOffset`, µm, pack basis (the eye; presentation only).
    pub view_offset_um: [i32; 3],
}
impl Stance {
    pub fn radius_um(&self) -> u32 {
        self.size_um[0]
    }
    pub fn half_segment_um(&self) -> u32 {
        self.size_um[2]
    }
    /// The leg gap `g = hc − h − r` (WP-F8 §3.1.2), when `hc > r + h`.
    pub fn leg_gap_um(&self) -> Option<u32> {
        let below = u64::from(self.radius_um()) + u64::from(self.half_segment_um());
        u64::from(self.height_collider_um)
            .checked_sub(below)
            .filter(|g| *g > 0)
            .and_then(|g| u32::try_from(g).ok())
    }
    /// The ground probe's radius `r_g = min(spread) ÷ 2`, µm (exact: half a micrometre where the spread is odd).
    pub fn probe_diameter_um(&self) -> u32 {
        self.ground_trace_spread_um[0].min(self.ground_trace_spread_um[1])
    }
}
/// The section's payload.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Actor {
    /// The selected `stanceDimensions[]` rows' GUIDs, in [`STANCES`]' order (Stand, StandArmed, Crouch, Ladder, Seated).
    pub stance_rows: [[u8; 16]; 5],
    /// Each selected row's dimensions, in [`STANCES`]' order.
    pub stances: [Stance; 5],
    /// `stanceSpeeds[]` for Stand and Crouch, µm/s, each in [`SPEEDS`]' order.
    pub speeds_um_s: [[u32; 7]; 2],
    /// `baseModifiers.standing` and `.crouched`, ppm, each in [`MODIFIERS`]' order.
    pub modifiers_ppm: [[u32; 4]; 2],
    /// `inertia`, `inertiaAccel`: ppm of 1/s.
    pub inertia_ppm: u32,
    pub inertia_accel_ppm: u32,
    /// `airControl`, `airResistance`: ppm; admitted only at 0 (the airborne law has neither).
    pub air_control_ppm: u32,
    pub air_resistance_ppm: u32,
    /// `maxClimbAngle`, `minFallAngle`, `minSlideAngle`: µdeg (the last two carried, unused).
    pub max_climb_angle_udeg: u32,
    pub min_fall_angle_udeg: u32,
    pub min_slide_angle_udeg: u32,
    /// `Mass` (g), `maxVelGround` (µm/s), `timeImpulseRecover` (µs): carried, validated, unused.
    pub mass_g: u32,
    pub max_vel_ground_um_s: u32,
    pub time_impulse_recover_us: u32,
    /// `jumpHeight`, µm, and `useJump`.
    pub jump_height_um: u32,
    pub use_jump: bool,
    /// `PlayerSpeedThrottle.params.defaultSpeed` as a [`GAITS`] index.
    pub default_gait: u8,
    /// The record path of each field, in [`Actor::field_names`]' order.
    pub provenance: Vec<String>,
}
fn within(field: &str, value: u32, (lo, hi): (u32, u32)) -> Result<()> {
    ensure!((lo..=hi).contains(&value), "{field} = {value} is outside the admitted [{lo}, {hi}] (WP-F8 §3.4)");
    Ok(())
}
impl Actor {
    /// The field names the provenance sequence follows: the five stance rows, each stance's seven dimension fields,
    /// the two speed rows, the two modifier rows, then the scalars in wire order.
    pub fn field_names() -> Vec<String> {
        let mut out: Vec<String> = STANCES.iter().map(|s| format!("stance_row.{s}")).collect();
        for s in STANCES {
            for f in ["size", "heightCollider", "groundContactEps", "groundTraceSpreadSizes", "capsuleAxis", "pivot", "viewOffset"] {
                out.push(format!("{s}.{f}"));
            }
        }
        out.extend(["speeds.Stand", "speeds.Crouch", "modifiers.standing", "modifiers.crouched"].map(String::from));
        out.extend(
            [
                "inertia",
                "inertiaAccel",
                "airControl",
                "airResistance",
                "maxClimbAngle",
                "minFallAngle",
                "minSlideAngle",
                "Mass",
                "maxVelGround",
                "timeImpulseRecover",
                "jumpHeight",
                "useJump",
                "defaultSpeed",
            ]
            .map(String::from),
        );
        out
    }
    /// The codec's check and WP-F8 §3.4's single-section bounds, each refusal naming the field, its value and the bound.
    pub fn validate(&self) -> Result<()> {
        use bounds::*;
        for (i, s) in self.stances.iter().enumerate() {
            let name = STANCES[i];
            within(&format!("{name}: radius size[0] (µm)"), s.radius_um(), RADIUS)?;
            within(&format!("{name}: half-segment size[2] (µm)"), s.half_segment_um(), HALF_SEGMENT)?;
            let gap = s.leg_gap_um();
            ensure!(
                gap.is_some(),
                "{name}: heightCollider {} µm must exceed radius + half-segment ({} + {} µm)",
                s.height_collider_um,
                s.radius_um(),
                s.half_segment_um()
            );
            within(&format!("{name}: leg gap hc − h − r (µm)"), gap.unwrap(), LEG_GAP)?;
            for (k, spread) in s.ground_trace_spread_um.iter().enumerate() {
                within(&format!("{name}: groundTraceSpreadSizes[{k}] (µm)"), *spread, SPREAD)?;
            }
            if matches!(i, STAND | CROUCH | LADDER) {
                ensure!(
                    s.capsule_axis_ppm == UPRIGHT,
                    "{name}: capsuleAxis {:?} ppm is not exactly {UPRIGHT:?} (WP-F8 §3.4)",
                    s.capsule_axis_ppm
                );
            }
        }
        for (row, speeds) in ["Stand", "Crouch"].iter().zip(&self.speeds_um_s) {
            for (field, v) in SPEEDS.iter().zip(speeds) {
                within(&format!("{row}: {field} (µm/s)"), *v, (0, SPEED_MAX))?;
            }
        }
        for (row, scales) in ["standing", "crouched"].iter().zip(&self.modifiers_ppm) {
            for (field, v) in MODIFIERS.iter().zip(scales) {
                within(&format!("{row}: {field} (ppm)"), *v, (0, SCALE_MAX))?;
            }
            ensure!(scales[3] == 0, "{row}: groundSlopeSpeedScale = {} ppm; only 0 is admitted (WP-F8 §4.2)", scales[3]);
        }
        within("inertia (ppm of 1/s)", self.inertia_ppm, INERTIA)?;
        within("inertiaAccel (ppm of 1/s)", self.inertia_accel_ppm, INERTIA)?;
        ensure!(self.air_control_ppm == 0, "airControl = {} ppm; only 0 is admitted (WP-F8 §3.1)", self.air_control_ppm);
        ensure!(self.air_resistance_ppm == 0, "airResistance = {} ppm; only 0 is admitted (WP-F8 §3.1)", self.air_resistance_ppm);
        within("maxClimbAngle (µdeg)", self.max_climb_angle_udeg, CLIMB_ANGLE)?;
        within("minFallAngle (µdeg)", self.min_fall_angle_udeg, (0, ANGLE_MAX))?;
        within("minSlideAngle (µdeg)", self.min_slide_angle_udeg, (0, ANGLE_MAX))?;
        within("jumpHeight (µm)", self.jump_height_um, (0, JUMP_HEIGHT_MAX))?;
        ensure!(
            usize::from(self.default_gait) < GAITS.len(),
            "default gait {} is not a gait code (0–{})",
            self.default_gait,
            GAITS.len() - 1
        );
        self.slope_and_clearance()?;
        let names = Self::field_names();
        ensure!(
            self.provenance.len() == names.len(),
            "provenance has {} entries, expected one per field ({})",
            self.provenance.len(),
            names.len()
        );
        if let Some(i) = self.provenance.iter().position(String::is_empty) {
            anyhow::bail!("provenance of {} is empty", names[i]);
        }
        Ok(())
    }
    /// The slope rule for every stance and the stance clearance rule for the walking stances (Stand, Crouch): all their
    /// operands are this section's, so the codec checks them (WP-F8 §3.4; review round 3, Astra finding 11: they were
    /// admission's alone). `libm`'s `sin`, `cos`, `tan` in `f64`.
    fn slope_and_clearance(&self) -> Result<()> {
        let theta = f64::from(self.max_climb_angle_udeg) * 1e-6 * core::f64::consts::PI / 180.0;
        let (s, c, t) = (libm::sin(theta), libm::cos(theta), libm::tan(theta));
        for (k, st) in self.stances.iter().enumerate() {
            let name = STANCES[k];
            let g = f64::from(st.leg_gap_um().expect("checked above"));
            let r_g = f64::from(st.probe_diameter_um()) / 2.0;
            ensure!(
                r_g * s * t <= g / 2.0,
                "{name}: the slope rule r_g · sin θ · tan θ = {:.3} µm exceeds g ÷ 2 = {:.1} µm at maxClimbAngle {} µdeg (WP-F8 §3.4)",
                r_g * s * t,
                g / 2.0,
                self.max_climb_angle_udeg
            );
            if matches!(k, STAND | CROUCH) {
                let r = f64::from(st.radius_um());
                ensure!(
                    (g + r) * c >= r + bounds::CLEARANCE_UM,
                    "{name}: the stance clearance rule (g + r) · cos θ = {:.3} µm is below r + 2 mm = {:.0} µm at maxClimbAngle {} µdeg (WP-F8 §3.4)",
                    (g + r) * c,
                    r + bounds::CLEARANCE_UM,
                    self.max_climb_angle_udeg
                );
            }
        }
        Ok(())
    }
    pub fn summary(&self) -> String {
        let s = &self.stances[STAND];
        let c = &self.stances[CROUCH];
        format!(
            "stand_r_h_hc_um={}/{}/{} crouch_r_h_hc_um={}/{}/{} sprint_um_s={} inertia_ppm={} climb_udeg={} jump_um={}",
            s.radius_um(),
            s.half_segment_um(),
            s.height_collider_um,
            c.radius_um(),
            c.half_segment_um(),
            c.height_collider_um,
            self.speeds_um_s[0][5],
            self.inertia_ppm,
            self.max_climb_angle_udeg,
            self.jump_height_um
        )
    }
}
