//! The `quantum` section (kind 6, schema 1; WP-F6 §3): one ship's fitted quantum drive, every scalar leaf of
//! `SCItemQuantumDriveParams` the brief's inventory classifies as used or carried (Appendix A,
//! `scviewer-core/src/quantum_inventory.rs`), and its tank's capacity. Its id is the ship's asset id, as the `vehicle`
//! and `flight` sections'.
//!
//! - Fields WP-F2 already converts (`Flight::quantum`) keep F2's units and rounding: half away from zero from the
//!   record's `f32` widened to `f64`, in mm/s, mm/s², µs, mm and millionths of an SCU. The archive test requires them
//!   equal to the flight section's.
//! - Every other leaf is the record's raw `f32` bits ([`Signed`]: any finite value), converted by the rules once per
//!   asset at session creation (WP-F6 row F6-11). The human-readable form (the JSON fixture) writes the values.
//! - The two arrays have a fixed index order, the record schema's declaration order (WP-F6 §3; the layout of
//!   `StarCitizen.exe 4.10.201.48085 sub_145641070`): see [`HEAT`] and [`EFFECTS`].
//! - [`Quantum::validate`] is the decoder's check (names present, every `f32` finite, the converted integers in range);
//!   `Section::validate` runs it on encode, decode and in-memory admission alike. The rules' bounds (WP-F6 §9) are
//!   checked at session creation, not here.
use crate::flight::ext::Signed;
use anyhow::{Result, ensure};
use serde::{Deserialize, Serialize};

/// `heat`'s indices: `QuantumDriveHeatParams`' members in declaration order.
pub const HEAT: [&str; 5] = [
    "preRampUpThermalEnergyDraw",
    "rampUpThermalEnergyDraw",
    "inFlightThermalEnergyDraw",
    "rampDownThermalEnergyDraw",
    "postRampDownThermalEnergyDraw",
];
/// `effects`' indices: the `VFX*` and `ShaderNode*` members of `SQuantumDriveParams` in declaration order.
pub const EFFECTS: [&str; 11] = [
    "VFXSpoolEndVelocity",
    "VFXPinchEffectTime",
    "VFXPinchMaxVelocity",
    "VFXEntryFlashVelocity",
    "VFXTrailStartVelocity",
    "VFXTravelEffectStartVelocity",
    "VFXTravelEffectEndVelocity",
    "VFXExitEffectVelocity",
    "ShaderNodeEngageVelocity",
    "ShaderNodeShutdownVelocity",
    "ShaderNodeMaxStrengthVelocity",
];
/// WP-F2's writer bound on a converted field (its `fixed` requires the rounded magnitude strictly below it): a decoded
/// integer at or beyond it cannot have come from the conversion (code review r1).
pub const CONVERTED_MAX: i64 = 9_000_000_000_000_000_000;

/// One `SQuantumDriveParams` (`params` or `splineJumpParams`).
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Profile {
    /// `driveSpeed`, `engageSpeed` (mm/s), `stageOneAccelRate`, `stageTwoAccelRate` (mm/s²): F2's conversion.
    pub drive_speed_mm_s: i64,
    pub engage_speed_mm_s: i64,
    pub stage_one_accel_mm_s2: i64,
    pub stage_two_accel_mm_s2: i64,
    /// `spoolUpTime`, `cooldownTime`, `calibrationDelayInSeconds` (µs): F2's conversion.
    pub spool_up_us: i64,
    pub cooldown_us: i64,
    pub calibration_delay_us: i64,
    /// `calibrationRate` (calibration units per second), bits.
    pub calibration_rate: Signed,
    /// `minCalibrationRequirement`, `maxCalibrationRequirement` (calibration units), bits.
    pub min_calibration_requirement: Signed,
    pub max_calibration_requirement: Signed,
    /// `calibrationProcessAngleLimit`, `calibrationWarningAngleLimit` (degrees), bits.
    pub calibration_process_angle_limit: Signed,
    pub calibration_warning_angle_limit: Signed,
    /// `interdictionEffectTime`, bits: carried (WP-F6 §17).
    pub interdiction_effect_time: Signed,
    /// The `VFX*` and `ShaderNode*` leaves, bits, in [`EFFECTS`]' order: carried for F9.
    pub effects: [Signed; 11],
}
/// The section's payload.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Quantum {
    /// The fitted drive and tank (`EntityClassDefinition` names), F2's join.
    pub drive: String,
    pub tank: String,
    /// `params` and `splineJumpParams`.
    pub normal: Profile,
    pub spline: Profile,
    /// `jumpRange` (metres), bits: the calibration range (WP-F6 §2.4).
    pub jump_range: Signed,
    /// `disconnectRange`, mm: F2's conversion; carried (group travel).
    pub disconnect_range_mm: i64,
    /// `quantumFuelRequirement`, bits: carried (decision 6).
    pub quantum_fuel_requirement: Signed,
    /// `heatParams`, bits, in [`HEAT`]'s order: carried.
    pub heat: [Signed; 5],
    /// The tank's `ResourceContainer.capacity.standardCargoUnits`, millionths of an SCU: F2's conversion; carried.
    pub tank_capacity_uscu: i64,
}

fn finite(v: Signed, what: &str) -> Result<()> {
    ensure!(v.0 & 0x7f80_0000 != 0x7f80_0000, "{what} is not a finite f32 (bits {:#010x})", v.0);
    Ok(())
}
fn converted(v: i64, what: &str) -> Result<()> {
    ensure!((0..CONVERTED_MAX).contains(&v), "{what} = {v} is outside WP-F2's converted range 0 ..< 9 × 10¹⁸");
    Ok(())
}

impl Profile {
    fn validate(&self, what: &str) -> Result<()> {
        for (v, field) in [
            (self.drive_speed_mm_s, "drive_speed_mm_s"),
            (self.engage_speed_mm_s, "engage_speed_mm_s"),
            (self.stage_one_accel_mm_s2, "stage_one_accel_mm_s2"),
            (self.stage_two_accel_mm_s2, "stage_two_accel_mm_s2"),
            (self.spool_up_us, "spool_up_us"),
            (self.cooldown_us, "cooldown_us"),
            (self.calibration_delay_us, "calibration_delay_us"),
        ] {
            converted(v, &format!("{what}.{field}"))?;
        }
        for (v, field) in [
            (self.calibration_rate, "calibration_rate"),
            (self.min_calibration_requirement, "min_calibration_requirement"),
            (self.max_calibration_requirement, "max_calibration_requirement"),
            (self.calibration_process_angle_limit, "calibration_process_angle_limit"),
            (self.calibration_warning_angle_limit, "calibration_warning_angle_limit"),
            (self.interdiction_effect_time, "interdiction_effect_time"),
        ] {
            finite(v, &format!("{what}.{field}"))?;
        }
        for (v, field) in self.effects.iter().zip(EFFECTS) {
            finite(*v, &format!("{what}.effects ({field})"))?;
        }
        Ok(())
    }
}

impl Quantum {
    /// The decoder's check, shared by encode, decode and in-memory admission (`Section::validate`).
    pub fn validate(&self) -> Result<()> {
        ensure!(!self.drive.is_empty() && !self.tank.is_empty(), "quantum section without drive or tank");
        self.normal.validate("normal")?;
        self.spline.validate("spline")?;
        finite(self.jump_range, "jump_range")?;
        finite(self.quantum_fuel_requirement, "quantum_fuel_requirement")?;
        for (v, field) in self.heat.iter().zip(HEAT) {
            finite(*v, &format!("heat ({field})"))?;
        }
        converted(self.disconnect_range_mm, "disconnect_range_mm")?;
        converted(self.tank_capacity_uscu, "tank_capacity_uscu")?;
        Ok(())
    }
    /// One line: the drive, both drive speeds and the jump range's bits.
    pub fn summary(&self) -> String {
        format!(
            "drive={} tank={} drive_mm_s={} spline_drive_mm_s={} jump_range_bits={:#010x}",
            self.drive, self.tank, self.normal.drive_speed_mm_s, self.spline.drive_speed_mm_s, self.jump_range.0
        )
    }
}
