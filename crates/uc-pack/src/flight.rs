//! The `flight` section (kind 3, schema 1; WP-F2): one ship's typed flight, aerodynamic and quantum records, read by
//! prep from DataCore and the vehicle XML so rules hold no flight constants. Values are fixed-point integers in the
//! units their names state. Vectors are in the pack frame (X forward, Y right, Z up): a record vector `(x, y, z)` (X
//! right, Y forward, Z up) is stored as `(y, x, z)`; an angular triple as its magnitudes about pack X (roll), Y (pitch)
//! and Z (yaw). Fields named `_record` keep the record's own order: the bounding box and the aero-surface orientations, whose
//! convention is not established.
use anyhow::{Result, ensure};
use serde::{Deserialize, Serialize};

/// A thrust direction in the pack frame.
#[derive(Copy, Clone, Debug, PartialEq, Eq, PartialOrd, Ord, Deserialize, Serialize)]
pub enum Direction {
    PosX,
    NegX,
    PosY,
    NegY,
    PosZ,
    NegZ,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Afterburner {
    /// `afterburnAccelMultiplierPositive` / `Negative`: linear acceleration, parts per million, pack axes.
    pub accel_positive_ppm: [i64; 3],
    pub accel_negative_ppm: [i64; 3],
    /// `afterburnLinSpeedMultiplierPositive` / `Negative`: linear speed, parts per million, pack axes.
    pub speed_positive_ppm: [i64; 3],
    pub speed_negative_ppm: [i64; 3],
    /// `afterburnAngAccelMultiplier` and `afterburnAngVelocityMultiplier`: about pack X, Y, Z, parts per million.
    pub angular_accel_ppm: [i64; 3],
    pub angular_velocity_ppm: [i64; 3],
    /// `afterburnLinTimeToFullAccelerationMultiplier` (pack axes) and `afterburnAngTimeToFullAccelerationMultiplier`
    /// (about pack X, Y, Z), parts per million.
    pub linear_time_to_full_ppm: [i64; 3],
    pub angular_time_to_full_ppm: [i64; 3],
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Ifcs {
    pub scm_speed_mm_s: i64,
    pub boost_forward_mm_s: i64,
    pub boost_backward_mm_s: i64,
    pub max_speed_mm_s: i64,
    /// `maxAngularVelocity`, µdeg/s about pack X, Y, Z.
    pub max_angular_udeg_s: [i64; 3],
    /// `speedProfile.angularVelocity`, µdeg/s about pack X, Y, Z.
    pub profile_angular_udeg_s: [i64; 3],
    /// `authoredMotionLimits.linearMaxAcceleration`.
    pub linear_max_accel_mm_s2: i64,
    /// `authoredMotionLimits.rotationMaxAcceleration`, µdeg/s² about pack X, Y, Z.
    pub rotation_max_accel_udeg_s2: [i64; 3],
    pub afterburner: Afterburner,
    pub afterburner_new: Option<Afterburner>,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Thruster {
    /// The vehicle XML port and the fitted item (its `EntityClassDefinition` name).
    pub port: String,
    pub item: String,
    /// `SCItemThrusterParams.thrusterType` (Main, Retro, Maneuver, …).
    pub group: String,
    pub capacity_mn: i64,
    pub capacity_new_mn: i64,
    /// The port's `ItemPort/@flags` as authored.
    pub flags: String,
    /// Its axis tokens (`+X`, `-Z`, …) mapped to the pack frame, in token order.
    pub axes: Vec<Direction>,
    pub retro: bool,
    /// The `main` and `rear` tokens both present.
    pub main_rear: bool,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct AeroSurface {
    pub name: String,
    /// `size` (x, y), record order.
    pub size_mm: [i64; 2],
    /// `offset`, pack frame.
    pub offset_mm: [i64; 3],
    /// `orientation` (degrees about record x, y, z), record order: the angles' rotation order is not established, so
    /// they cannot be carried through the frame's reflection; F5 declares it.
    pub orientation_record_udeg: [i64; 3],
    pub peak_lift_ppm: i64,
    pub critical_angle_udeg: i64,
    pub fully_stalled_angle_udeg: i64,
    pub parent_part: String,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Aero {
    pub base_drag_ppm: i64,
    pub base_lift_ppm: i64,
    pub drag_multiplier_ppm: i64,
    pub lift_multiplier_ppm: i64,
    pub control_surface_min_lin_speed_mm_s: i64,
    pub surfaces: Vec<AeroSurface>,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct QuantumProfile {
    pub drive_speed_mm_s: i64,
    pub engage_speed_mm_s: i64,
    pub stage_one_accel_mm_s2: i64,
    pub stage_two_accel_mm_s2: i64,
    pub spool_up_us: i64,
    pub cooldown_us: i64,
    pub calibration_delay_us: i64,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Quantum {
    /// The fitted drive and tank (`EntityClassDefinition` names).
    pub drive: String,
    pub tank: String,
    pub params: QuantumProfile,
    pub spline: QuantumProfile,
    pub disconnect_range_mm: i64,
    /// `ResourceContainer.capacity.standardCargoUnits`, millionths of an SCU.
    pub tank_capacity_uscu: i64,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Flight {
    /// The hull and its fitted flight controller (`EntityClassDefinition` names).
    pub hull: String,
    pub controller: String,
    /// The vehicle XML's root part mass.
    pub mass_g: i64,
    /// `maxBoundingBoxSize`, record order: its axis convention is not established. Beside the contact hulls' pack-frame
    /// extents, the C2's (94, 70, 23) and the Golem's (15.5, 7, 5) resemble (forward, right, up) and the Gladius's
    /// (17.5, 21, 5.5) against a 19.7 × 17.4 m hull resembles (right, forward, up); that is suggestive, not established.
    pub bounding_box_record_mm: [i64; 3],
    pub ifcs: Ifcs,
    pub thrusters: Vec<Thruster>,
    pub aero: Aero,
    pub quantum: Quantum,
}
impl Flight {
    pub(crate) fn validate(&self) -> Result<()> {
        ensure!(
            !self.hull.is_empty() && !self.controller.is_empty(),
            "flight without hull or controller"
        );
        ensure!(self.mass_g > 0, "flight mass must be positive");
        let mut ports = std::collections::BTreeSet::new();
        for t in &self.thrusters {
            ensure!(
                !t.port.is_empty() && ports.insert(t.port.as_str()),
                "thruster port empty or repeated: {}",
                t.port
            );
        }
        Ok(())
    }
    /// One line: the hull, mass, speeds and how many thrusters, surfaces.
    pub fn summary(&self) -> String {
        format!(
            "hull={} controller={} mass_g={} scm_mm_s={} max_mm_s={} thrusters={} aero_surfaces={} quantum_drive={}",
            self.hull,
            self.controller,
            self.mass_g,
            self.ifcs.scm_speed_mm_s,
            self.ifcs.max_speed_mm_s,
            self.thrusters.len(),
            self.aero.surfaces.len(),
            self.quantum.drive
        )
    }
}
