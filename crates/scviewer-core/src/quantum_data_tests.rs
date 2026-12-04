//! The quantum writer on synthetic records (archive-free): the `uc-pack` fixture's values written as DataCore JSON
//! read back to the fixture, every refusal naming the ship and the path. The archive's three ships are
//! `tests/quantum_data.rs`.
use super::*;
use serde_json::{Value as J, json};

fn fixture() -> Quantum {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap()
}
/// A profile as DataCore writes it: every member, the excluded ones as the route drives hold them.
fn profile_json(p: &Profile) -> J {
    let f = |b: Signed| json!(f64::from(b.value()));
    let mut o = json!({
        "__type": "SQuantumDriveParams",
        "driveSpeed": p.drive_speed_mm_s as f64 / 1e3,
        "engageSpeed": p.engage_speed_mm_s as f64 / 1e3,
        "stageOneAccelRate": p.stage_one_accel_mm_s2 as f64 / 1e3,
        "stageTwoAccelRate": p.stage_two_accel_mm_s2 as f64 / 1e3,
        "spoolUpTime": f64::from(p.spool_up_us as f32 / 1e6),
        "cooldownTime": f64::from(p.cooldown_us as f32 / 1e6),
        "calibrationDelayInSeconds": f64::from(p.calibration_delay_us as f32 / 1e6),
        "calibrationRate": f(p.calibration_rate),
        "minCalibrationRequirement": f(p.min_calibration_requirement),
        "maxCalibrationRequirement": f(p.max_calibration_requirement),
        "calibrationProcessAngleLimit": f(p.calibration_process_angle_limit),
        "calibrationWarningAngleLimit": f(p.calibration_warning_angle_limit),
        "interdictionEffectTime": f(p.interdiction_effect_time),
        "beginQuantumTravelInteraction": null,
        "abortQuantumTravelInteraction": null,
        "idleState": {"__type": "ItemResourceState"},
        "travellingState": {"__type": "ItemResourceState"},
        "effectTags": {"__type": "SQuantumDriveEffectTemplateRef"},
    });
    for (name, v) in EFFECTS.iter().zip(p.effects) {
        o[*name] = f(v);
    }
    o
}
fn records(q: &Quantum) -> (J, J) {
    let f = |b: Signed| json!(f64::from(b.value()));
    let mut heat = json!({"__type": "QuantumDriveHeatParams"});
    for (name, v) in HEAT.iter().zip(q.heat) {
        heat[*name] = f(v);
    }
    let drive = json!({
        "__record_name": format!("EntityClassDefinition.{}", q.drive),
        "Components": [{
            "__type": "SCItemQuantumDriveParams",
            "params": profile_json(&q.normal),
            "splineJumpParams": profile_json(&q.spline),
            "heatParams": heat,
            "tracePoint": "",
            "quantumFuelRequirement": f(q.quantum_fuel_requirement),
            "jumpRange": f(q.jump_range),
            "disconnectRange": q.disconnect_range_mm as f64 / 1e3,
        }],
    });
    let tank = json!({
        "__record_name": format!("EntityClassDefinition.{}", q.tank),
        "Components": [{"__type": "ResourceContainer", "capacity": {"standardCargoUnits": q.tank_capacity_uscu as f64 / 1e6}}],
    });
    (drive, tank)
}

#[test]
fn the_fixtures_records_read_back_to_the_fixture() {
    let want = fixture();
    let (drive, tank) = records(&want);
    let got = from_records(&drive, &tank, "ship").unwrap();
    assert_eq!(got, want);
    assert_eq!(got.jump_range.0, 0x7f7f_fffd);
}

#[test]
fn refusals_name_the_ship_and_the_path() {
    let (drive, tank) = records(&fixture());
    let refused = |drive: &J, tank: &J, why: &str, names: &[&str]| {
        let e = format!("{:#}", from_records(drive, tank, "ship").expect_err(why));
        for n in names {
            assert!(e.contains(n), "{why}: {e} names {n}");
        }
        println!("{why}: {e}");
    };
    let mut missing = drive.clone();
    missing["Components"][0]["splineJumpParams"].as_object_mut().unwrap().remove("calibrationRate");
    refused(&missing, &tank, "a missing leaf", &["ship", "synthetic_drive", "splineJumpParams", "calibrationRate"]);
    let mut not_f32 = drive.clone();
    not_f32["Components"][0]["jumpRange"] = json!(0.1f64);
    refused(&not_f32, &tank, "a value that is not an f32", &["ship", "jumpRange", "not a finite f32"]);
    let mut nan = drive.clone();
    nan["Components"][0]["heatParams"]["inFlightThermalEnergyDraw"] = J::Null;
    refused(&nan, &tank, "a non-finite leaf (DataCore writes it null)", &["inFlightThermalEnergyDraw"]);
    let mut other = drive.clone();
    other["Components"][0]["params"]["__type"] = json!("SQuantumDriveParams_NEW");
    refused(&other, &tank, "a profile of another layout", &["params", "SQuantumDriveParams_NEW"]);
    let mut negative = drive.clone();
    negative["Components"][0]["params"]["driveSpeed"] = json!(-1.0);
    refused(&negative, &tank, "a negative converted field", &["ship", "drive_speed_mm_s"]);
    let mut no_component = drive.clone();
    no_component["Components"] = json!([]);
    refused(&no_component, &tank, "a drive without its component", &["ship", "SCItemQuantumDriveParams"]);
    let mut no_tank = tank.clone();
    no_tank["Components"] = json!([]);
    refused(&drive, &no_tank, "a tank without its container", &["ship", "ResourceContainer"]);
}

/// WP-F6 §3: a ship whose join holds no item of type `QuantumDrive` is an error naming the ship; there is no default.
#[test]
fn a_ship_without_a_fitted_drive_is_an_error_naming_it() {
    let (drive, tank) = records(&fixture());
    let base = Join {
        record: json!({}),
        mass: 1.0,
        ports: Default::default(),
        by_port: Default::default(),
        controller: None,
        drive: Some(drive),
        tank: Some(tank),
    };
    assert!(from_join(&base, "DRAK_Synthetic").is_ok());
    let e = from_join(&Join { drive: None, ..base.clone() }, "DRAK_Synthetic").unwrap_err().to_string();
    assert!(e.contains("DRAK_Synthetic: no quantum drive fitted"), "{e}");
    let e = from_join(&Join { tank: None, ..base.clone() }, "DRAK_Synthetic").unwrap_err().to_string();
    assert!(e.contains("DRAK_Synthetic: no quantum tank fitted"), "{e}");
}

