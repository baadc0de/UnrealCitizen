//! The quantum section's inventory (WP-F6 Appendix A, which is this file's text): every path of
//! `SCItemQuantumDriveParams`, the drive component the client's legacy `CSCItemQuantumDrive` reads, classified once.
//! The layout is `StarCitizen.exe 4.10.201.48085 sub_145641070` (`SQuantumDriveParams`, 29 members).
//! - **U** (used): read by F6's rules; a WP-F2 field keeps F2's conversion, the others are raw `f32` bits;
//! - **C** (carried): stored, unread (group travel, fuel, heat, interdiction, the travel effects for F9);
//! - **X** (excluded): not stored, with its reason;
//! - **Container**: a struct the walk expands by the layout named in `ty`.
//!
//! Each row gives its path below `SCItemQuantumDriveParams`, its class, the kind-6 field that holds it (`—` for X and
//! containers' own rows name the layout), the source type the DataCore record schema declares (as
//! [`crate::SchemaField::ty`] spells it) and its unit or reason. The archive test (`tests/quantum_data.rs`) walks the
//! record schema from its root with [`crate::flight_inventory::compare_schema`] and checks the walk against these rows
//! both ways; an always-on test checks the rows against the section's own fields. The tank's
//! `ResourceContainer.capacity.standardCargoUnits` (C, WP-F2's `tank_capacity_uscu`) is read from the fitted tank, not
//! this record.
use crate::flight_inventory::{Class, Entry, RecordType};
use Class::*;

const fn e(path: &'static str, class: Class, ty: &'static str, source: &'static str, note: &'static str) -> Entry {
    Entry { path, class, ty, source, note }
}

/// One `SQuantumDriveParams` member's rows, for `params` (kind 6 `normal`) and `splineJumpParams` (`spline`), in the
/// record schema's declaration order.
macro_rules! profile {
    ($p:literal, $k:literal) => {
        [
            e($p, Container, "SQuantumDriveParams", "SQuantumDriveParams", "sub_145641070"),
            e(concat!($p, ".driveSpeed"), U, concat!($k, ".drive_speed_mm_s (F2)"), "Single", "m/s"),
            e(concat!($p, ".cooldownTime"), U, concat!($k, ".cooldown_us (F2)"), "Single", "s"),
            e(concat!($p, ".stageOneAccelRate"), U, concat!($k, ".stage_one_accel_mm_s2 (F2)"), "Single", "m/s²"),
            e(concat!($p, ".stageTwoAccelRate"), U, concat!($k, ".stage_two_accel_mm_s2 (F2)"), "Single", "m/s²"),
            e(concat!($p, ".engageSpeed"), U, concat!($k, ".engage_speed_mm_s (F2)"), "Single", "m/s"),
            e(concat!($p, ".VFXSpoolEndVelocity"), C, concat!($k, ".effects[0]"), "Single", "m/s (F9)"),
            e(concat!($p, ".VFXPinchEffectTime"), C, concat!($k, ".effects[1]"), "Single", "s (F9)"),
            e(concat!($p, ".VFXPinchMaxVelocity"), C, concat!($k, ".effects[2]"), "Single", "m/s (F9)"),
            e(concat!($p, ".VFXEntryFlashVelocity"), C, concat!($k, ".effects[3]"), "Single", "m/s (F9)"),
            e(concat!($p, ".VFXTrailStartVelocity"), C, concat!($k, ".effects[4]"), "Single", "m/s (F9)"),
            e(concat!($p, ".VFXTravelEffectStartVelocity"), C, concat!($k, ".effects[5]"), "Single", "m/s (F9)"),
            e(concat!($p, ".VFXTravelEffectEndVelocity"), C, concat!($k, ".effects[6]"), "Single", "m/s (F9)"),
            e(concat!($p, ".VFXExitEffectVelocity"), C, concat!($k, ".effects[7]"), "Single", "m/s (F9)"),
            e(concat!($p, ".ShaderNodeEngageVelocity"), C, concat!($k, ".effects[8]"), "Single", "m/s (F9)"),
            e(concat!($p, ".ShaderNodeShutdownVelocity"), C, concat!($k, ".effects[9]"), "Single", "m/s (F9)"),
            e(concat!($p, ".ShaderNodeMaxStrengthVelocity"), C, concat!($k, ".effects[10]"), "Single", "m/s (F9)"),
            e(concat!($p, ".interdictionEffectTime"), C, concat!($k, ".interdiction_effect_time"), "Single", "s (§17)"),
            e(concat!($p, ".calibrationRate"), U, concat!($k, ".calibration_rate"), "Single", "calibration units per s"),
            e(concat!($p, ".minCalibrationRequirement"), U, concat!($k, ".min_calibration_requirement"), "Single", "calibration units"),
            e(concat!($p, ".maxCalibrationRequirement"), U, concat!($k, ".max_calibration_requirement"), "Single", "calibration units"),
            e(concat!($p, ".calibrationProcessAngleLimit"), U, concat!($k, ".calibration_process_angle_limit"), "Single", "degrees"),
            e(concat!($p, ".calibrationWarningAngleLimit"), U, concat!($k, ".calibration_warning_angle_limit"), "Single", "degrees"),
            e(concat!($p, ".calibrationDelayInSeconds"), U, concat!($k, ".calibration_delay_us (F2)"), "Single", "s"),
            e(concat!($p, ".spoolUpTime"), U, concat!($k, ".spool_up_us (F2)"), "Single", "s"),
            e(concat!($p, ".beginQuantumTravelInteraction"), X, "—", "~SSharedInteractionParams", "an interaction record, null on the route drives"),
            e(concat!($p, ".abortQuantumTravelInteraction"), X, "—", "~SSharedInteractionParams", "an interaction record, null on the route drives"),
            e(concat!($p, ".idleState"), X, "—", "~ItemResourceState", "a resource-network state (power, fuel, coolant; decision 6, no power model)"),
            e(concat!($p, ".travellingState"), X, "—", "~ItemResourceState", "a resource-network state (power, fuel, coolant; decision 6, no power model)"),
            e(concat!($p, ".effectTags"), X, "—", "*SQuantumDriveEffectBaseParams", "a presentation tag record (F9 reads it from the archive if needed)"),
        ]
    };
}
const NORMAL: [Entry; 30] = profile!("params", "normal");
const SPLINE: [Entry; 30] = profile!("splineJumpParams", "spline");
const OWN: [Entry; 10] = [
    e("heatParams", Container, "QuantumDriveHeatParams", "QuantumDriveHeatParams", "the heat draw per travel phase"),
    e("heatParams.preRampUpThermalEnergyDraw", C, "heat[0]", "Single", "thermal energy"),
    e("heatParams.rampUpThermalEnergyDraw", C, "heat[1]", "Single", "thermal energy"),
    e("heatParams.inFlightThermalEnergyDraw", C, "heat[2]", "Single", "thermal energy"),
    e("heatParams.rampDownThermalEnergyDraw", C, "heat[3]", "Single", "thermal energy"),
    e("heatParams.postRampDownThermalEnergyDraw", C, "heat[4]", "Single", "thermal energy"),
    e("tracePoint", X, "—", "String", "a string, empty on the route drives"),
    e("quantumFuelRequirement", C, "quantum_fuel_requirement", "Single", "fuel (decision 6)"),
    e("jumpRange", U, "jump_range", "Single", "m (the calibration range, WP-F6 §2.4)"),
    e("disconnectRange", C, "disconnect_range_mm (F2)", "Single", "m (group travel, §17)"),
];
const fn all() -> [Entry; 70] {
    let mut out = [OWN[0]; 70];
    let mut i = 0;
    while i < 30 {
        out[i] = NORMAL[i];
        out[30 + i] = SPLINE[i];
        i += 1;
    }
    let mut j = 0;
    while j < 10 {
        out[60 + j] = OWN[j];
        j += 1;
    }
    out
}
const ALL: [Entry; 70] = all();
/// `SCItemQuantumDriveParams`' inventory.
pub const DRIVE: RecordType = RecordType { root: "SCItemQuantumDriveParams", entries: &ALL };

#[cfg(test)]
mod tests {
    use super::*;

    /// Every U and C row names a field the section holds, each field once; the arrays' rows follow the section's
    /// fixed index order (`uc_pack::quantum::{HEAT, EFFECTS}`).
    #[test]
    fn the_rows_name_the_sections_fields_once() {
        let stored: Vec<&str> = DRIVE.entries.iter().filter(|e| matches!(e.class, U | C)).map(|e| e.ty).collect();
        let unique: std::collections::BTreeSet<&str> = stored.iter().copied().collect();
        assert_eq!(unique.len(), stored.len(), "each field once");
        // Both profiles' 24 stored leaves, and the jump range, fuel, disconnect range and five heat values.
        assert_eq!(stored.len(), 2 * 24 + 8);
        for (i, name) in uc_pack::quantum::HEAT.iter().enumerate() {
            assert!(DRIVE.entries.iter().any(|e| e.path == format!("heatParams.{name}") && e.ty == format!("heat[{i}]")));
        }
        for (k, p) in [("normal", "params"), ("spline", "splineJumpParams")] {
            for (i, name) in uc_pack::quantum::EFFECTS.iter().enumerate() {
                assert!(
                    DRIVE.entries.iter().any(|e| e.path == format!("{p}.{name}") && e.ty == format!("{k}.effects[{i}]")),
                    "{p}.{name}"
                );
            }
        }
        // Every row's path is unique; X rows give a reason.
        let paths: std::collections::BTreeSet<&str> = DRIVE.entries.iter().map(|e| e.path).collect();
        assert_eq!(paths.len(), DRIVE.entries.len());
        assert!(DRIVE.entries.iter().filter(|e| e.class == X).all(|e| e.ty == "—" && !e.note.is_empty()));
    }
}
