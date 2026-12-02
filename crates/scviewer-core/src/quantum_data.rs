//! The `quantum` section's writer (WP-F6 §3): a ship's fitted quantum drive and tank, found by the flight writer's join
//! (`crate::flight_data::join`: roles by `AttachDef.Type`, never by name), read into kind 6. A ship without a fitted
//! item of type `QuantumDrive` (or `QuantumFuelTank`) is an error naming the ship: no default drive. Nothing is
//! defaulted: a missing record field is an error naming the ship, the record and the path.
//! - The WP-F2 fields use the flight writer's own conversion (`flight_data::profile`, half away from the `f32` widened
//!   to `f64`), so they equal the flight section's `quantum` exactly.
//! - Every other leaf is the record's `f32` bits, read exactly (a JSON number that is not an `f32` widened, or is not
//!   finite, is refused).
//! - Every record is the layout its inventory row names (`crate::quantum_inventory`).
use crate::Session;
use crate::flight_data::{Join, at, component, join, profile, record_name, scaled};
use anyhow::{Context, Result, ensure};
use serde_json::Value as J;
use uc_pack::flight::ext::Signed;
use uc_pack::quantum::{EFFECTS, HEAT, Profile, Quantum};

/// A floating leaf's `f32` bits: the JSON value must be a finite `f32` widened exactly.
fn bits(v: &J, path: &str, ctx: &str) -> Result<Signed> {
    let x = at(v, path, ctx)?.as_f64().with_context(|| format!("{ctx}: {path} is not a number"))?;
    let f = x as f32;
    ensure!(f.is_finite() && f64::from(f) == x, "{ctx}: {path} = {x} is not a finite f32");
    Ok(Signed(f.to_bits()))
}

fn quantum_profile(p: &J, ctx: &str) -> Result<Profile> {
    let f2 = profile(p, ctx)?;
    let mut effects = [Signed(0); 11];
    for (slot, name) in effects.iter_mut().zip(EFFECTS) {
        *slot = bits(p, name, ctx)?;
    }
    Ok(Profile {
        drive_speed_mm_s: f2.drive_speed_mm_s,
        engage_speed_mm_s: f2.engage_speed_mm_s,
        stage_one_accel_mm_s2: f2.stage_one_accel_mm_s2,
        stage_two_accel_mm_s2: f2.stage_two_accel_mm_s2,
        spool_up_us: f2.spool_up_us,
        cooldown_us: f2.cooldown_us,
        calibration_delay_us: f2.calibration_delay_us,
        calibration_rate: bits(p, "calibrationRate", ctx)?,
        min_calibration_requirement: bits(p, "minCalibrationRequirement", ctx)?,
        max_calibration_requirement: bits(p, "maxCalibrationRequirement", ctx)?,
        calibration_process_angle_limit: bits(p, "calibrationProcessAngleLimit", ctx)?,
        calibration_warning_angle_limit: bits(p, "calibrationWarningAngleLimit", ctx)?,
        interdiction_effect_time: bits(p, "interdictionEffectTime", ctx)?,
        effects,
    })
}

/// The section from the fitted drive's and tank's `EntityClassDefinition` records, for the ship `ctx` names.
/// Exposed for the writer's synthetic tests.
pub fn from_records(drive: &J, tank: &J, ctx: &str) -> Result<Quantum> {
    let qctx = format!("{ctx}: {}", record_name(drive));
    let q = component(drive, "SCItemQuantumDriveParams", &qctx)?;
    let problems = crate::flight_inventory::check_instance(&crate::quantum_inventory::DRIVE, q);
    ensure!(problems.is_empty(), "{qctx}: {}", problems.join("; "));
    let tctx = format!("{ctx}: {}", record_name(tank));
    let container = component(tank, "ResourceContainer", &tctx)?;
    let mut heat = [Signed(0); 5];
    for (slot, name) in heat.iter_mut().zip(HEAT) {
        *slot = bits(q, &format!("heatParams.{name}"), &qctx)?;
    }
    let quantum = Quantum {
        drive: record_name(drive),
        tank: record_name(tank),
        normal: quantum_profile(at(q, "params", &qctx)?, &format!("{qctx}: params"))?,
        spline: quantum_profile(at(q, "splineJumpParams", &qctx)?, &format!("{qctx}: splineJumpParams"))?,
        jump_range: bits(q, "jumpRange", &qctx)?,
        disconnect_range_mm: scaled(q, "disconnectRange", 1e3, &qctx)?,
        quantum_fuel_requirement: bits(q, "quantumFuelRequirement", &qctx)?,
        heat,
        tank_capacity_uscu: scaled(container, "capacity.standardCargoUnits", 1e6, &tctx)?,
    };
    quantum.validate().with_context(|| format!("{ctx}: quantum section"))?;
    Ok(quantum)
}

/// The section from a ship's join: its fitted `QuantumDrive` and `QuantumFuelTank` items, each required.
pub fn from_join(j: &Join, hull: &str) -> Result<Quantum> {
    let drive = j.drive.as_ref().with_context(|| format!("{hull}: no quantum drive fitted (no item of type QuantumDrive)"))?;
    let tank = j.tank.as_ref().with_context(|| format!("{hull}: no quantum tank fitted (no item of type QuantumFuelTank)"))?;
    from_records(drive, tank, hull)
}

/// The quantum section of the ship whose hull record is `EntityClassDefinition.<hull>`.
pub fn quantum(session: &Session, hull: &str) -> Result<Quantum> {
    from_join(&join(session, hull)?, hull)
}

#[cfg(test)]
#[path = "quantum_data_tests.rs"]
mod tests;
