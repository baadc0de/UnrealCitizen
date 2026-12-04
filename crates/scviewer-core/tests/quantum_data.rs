//! WP-F6 §12 PR 1's archive test of the quantum section (kind 6), ignored; run against the installed LIVE archive:
//! `cargo test -p scviewer-core --test quantum_data -- --ignored --nocapture`.
//! - **The inventory, both ways:** `SCItemQuantumDriveParams`' DataCore schema, walked from its root, agrees with
//!   `quantum_inventory.rs` (every declared field has a row with its declared type, every row is reached); the arrays'
//!   fixed index order is the record schema's declaration order (`QuantumDriveHeatParams`, the `VFX*` and `ShaderNode*`
//!   members of `SQuantumDriveParams`).
//! - **Equality** for the Golem, C2 and Gladius, each against an independent reading of the records: WP-F2's fields
//!   through an integer reimplementation of F2's conversion, and equal to the flight section's `quantum`; every other
//!   leaf bit for bit.
//! - The codec: each section round-trips and re-encodes to its section digest; the three sections are written to
//!   `out/f6/quantum-<hull>.pack` for the cross-target comparison (`uc-bot --section-digests` on both targets).
//! - The Golem's values (WP-F6 §1's table) printed, and the `uc-pack` fixture checked to hold them.
use scviewer_core::flight_data::flight;
use scviewer_core::flight_inventory::{self as inv, Class};
use scviewer_core::quantum_data::quantum;
use scviewer_core::quantum_inventory::DRIVE;
use serde_json::Value as J;
use std::path::Path;
use uc_pack::flight::ext::Signed;
use uc_pack::quantum::{EFFECTS, HEAT, Profile, Quantum};

const HULLS: [&str; 3] = ["DRAK_Golem", "CRUS_Starlifter_C2", "AEGS_Gladius"];

fn root() -> std::path::PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../..")
}
fn session() -> scviewer_core::Session {
    scviewer_core::Session::open(None, Some(&root().join("cache"))).unwrap()
}
fn component<'a>(record: &'a J, kind: &str) -> &'a J {
    record["Components"].as_array().unwrap().iter().find(|c| c["__type"] == kind).unwrap()
}
fn f(v: &J) -> f32 {
    let x = v.as_f64().unwrap_or_else(|| panic!("{v} is not a number"));
    let f = x as f32;
    assert_eq!(f64::from(f), x, "an f32 widened exactly");
    f
}
/// WP-F2's conversion reimplemented in integers: `value × 10^decimals` of the exact `f32` (`m · 2^e`), half away.
fn fixed(x: f32, decimals: u32) -> i64 {
    let bits = x.to_bits();
    let negative = bits >> 31 == 1;
    let exp = ((bits >> 23) & 0xff) as i32;
    let frac = i128::from(bits & 0x7f_ffff);
    let (m, e) = if exp == 0 { (frac, -149) } else { (frac | 1 << 23, exp - 150) };
    let n = m * 10i128.pow(decimals);
    let q = if e >= 0 {
        n << e
    } else if -e >= 100 {
        0
    } else {
        let d = 1i128 << -e;
        (n + d / 2) / d
    };
    let q = q as i64;
    if negative { -q } else { q }
}

/// One profile against its record; returns the number of leaves compared.
fn check_profile(hull: &str, which: &str, k6: &Profile, k3: &uc_pack::flight::QuantumProfile, r: &J) -> usize {
    let mut n = 0;
    let mut f2 = |field: &str, got: i64, mirror: i64, decimals: u32| {
        assert_eq!(got, fixed(f(&r[field]), decimals), "{hull} {which}.{field}: F2's conversion");
        assert_eq!(got, mirror, "{hull} {which}.{field}: equal to the flight section's");
        n += 1;
    };
    f2("driveSpeed", k6.drive_speed_mm_s, k3.drive_speed_mm_s, 3);
    f2("engageSpeed", k6.engage_speed_mm_s, k3.engage_speed_mm_s, 3);
    f2("stageOneAccelRate", k6.stage_one_accel_mm_s2, k3.stage_one_accel_mm_s2, 3);
    f2("stageTwoAccelRate", k6.stage_two_accel_mm_s2, k3.stage_two_accel_mm_s2, 3);
    f2("spoolUpTime", k6.spool_up_us, k3.spool_up_us, 6);
    f2("cooldownTime", k6.cooldown_us, k3.cooldown_us, 6);
    f2("calibrationDelayInSeconds", k6.calibration_delay_us, k3.calibration_delay_us, 6);
    let mut b = |field: &str, got: Signed| {
        assert_eq!(got.0, f(&r[field]).to_bits(), "{hull} {which}.{field}: the record's bits");
        n += 1;
    };
    b("calibrationRate", k6.calibration_rate);
    b("minCalibrationRequirement", k6.min_calibration_requirement);
    b("maxCalibrationRequirement", k6.max_calibration_requirement);
    b("calibrationProcessAngleLimit", k6.calibration_process_angle_limit);
    b("calibrationWarningAngleLimit", k6.calibration_warning_angle_limit);
    b("interdictionEffectTime", k6.interdiction_effect_time);
    for (i, name) in EFFECTS.iter().enumerate() {
        b(name, k6.effects[i]);
    }
    n
}

#[test]
#[ignore = "reads the installed LIVE archive and writes game-derived packs under out/"]
fn quantum_sections_match_the_records_and_the_record_schema() {
    let s = session();
    // ---- The inventory against the record schema, both ways ----
    let problems = inv::compare_schema(&DRIVE, &mut |name| s.datacore_schema(name)).unwrap();
    assert!(problems.is_empty(), "{}", problems.join("\n"));
    let count = |c: Class| DRIVE.entries.iter().filter(|e| e.class == c).count();
    println!(
        "inventory {} rows={} U={} C={} X={} containers={}",
        DRIVE.root,
        DRIVE.entries.len(),
        count(Class::U),
        count(Class::C),
        count(Class::X),
        count(Class::Container)
    );
    for e in DRIVE.entries.iter().filter(|e| e.class == Class::X) {
        println!("X {}.{} ({}): {}", DRIVE.root, e.path, e.source, e.note);
    }
    // ---- The arrays' index order: the LIVE schema's declaration order ----
    let heat: Vec<String> = s.datacore_schema("QuantumDriveHeatParams").unwrap().into_iter().map(|f| f.name).collect();
    assert_eq!(heat, HEAT, "QuantumDriveHeatParams' declaration order");
    let effects: Vec<String> = s
        .datacore_schema("SQuantumDriveParams")
        .unwrap()
        .into_iter()
        .map(|f| f.name)
        .filter(|n| n.starts_with("VFX") || n.starts_with("ShaderNode"))
        .collect();
    assert_eq!(effects, EFFECTS, "the VFX and ShaderNode members' declaration order");
    println!("heat order {heat:?}");
    println!("effects order {effects:?}");

    let out = root().join("out/f6");
    std::fs::create_dir_all(&out).unwrap();
    let mut golem = None;
    for hull in HULLS {
        let q = quantum(&s, hull).unwrap();
        let fl = flight(&s, hull).unwrap();
        let k3 = &fl.quantum;
        assert_eq!((&q.drive, &q.tank), (&k3.drive, &k3.tank), "{hull}: F2's join");
        let drive = s.datacore_record(&format!("EntityClassDefinition.{}", q.drive)).unwrap();
        let tank = s.datacore_record(&format!("EntityClassDefinition.{}", q.tank)).unwrap();
        let r = component(&drive, "SCItemQuantumDriveParams");
        let p = inv::check_instance(&DRIVE, r);
        assert!(p.is_empty(), "{hull}: {}", p.join("\n"));
        let mut n = check_profile(hull, "params", &q.normal, &k3.params, &r["params"]);
        n += check_profile(hull, "splineJumpParams", &q.spline, &k3.spline, &r["splineJumpParams"]);
        for (got, field) in [(q.jump_range, "jumpRange"), (q.quantum_fuel_requirement, "quantumFuelRequirement")] {
            assert_eq!(got.0, f(&r[field]).to_bits(), "{hull} {field}");
            n += 1;
        }
        for (i, name) in HEAT.iter().enumerate() {
            assert_eq!(q.heat[i].0, f(&r["heatParams"][*name]).to_bits(), "{hull} heatParams.{name}");
            n += 1;
        }
        assert_eq!(q.disconnect_range_mm, fixed(f(&r["disconnectRange"]), 3), "{hull} disconnectRange");
        assert_eq!(q.disconnect_range_mm, k3.disconnect_range_mm);
        let scu = &component(&tank, "ResourceContainer")["capacity"]["standardCargoUnits"];
        assert_eq!(q.tank_capacity_uscu, fixed(f(scu), 6), "{hull} tank");
        assert_eq!(q.tank_capacity_uscu, k3.tank_capacity_uscu);
        n += 2;
        // The codec: a round trip, and the decoded section re-encodes to the same section digest.
        let bundle = uc_pack::Bundle::single(hull, uc_pack::Body::Quantum(q.clone()));
        let bytes = bundle.encode().unwrap();
        let (decoded, digest) = uc_pack::Bundle::decode(&bytes).unwrap();
        assert_eq!(decoded, bundle);
        let section = decoded.sections[0].digest().unwrap();
        assert_eq!(section, bundle.sections[0].digest().unwrap());
        std::fs::write(out.join(format!("quantum-{hull}.pack")), &bytes).unwrap();
        println!(
            "{hull} drive={} tank={} leaves={n} tracePoint={:?} jump_range_bits={:#010x} section_digest={section} pack_digest={digest}",
            q.drive, q.tank, r["tracePoint"], q.jump_range.0
        );
        if hull == "DRAK_Golem" {
            golem = Some((q, r.clone()));
        }
    }
    // ---- The Golem's drive (WP-F6 §1), and the fixture that carries it ----
    let (q, r) = golem.unwrap();
    let p = &r["params"];
    let v = |x: &J| f64::from(f(x));
    println!("Golem {} (SCItemQuantumDriveParams, params):", q.drive);
    for field in [
        "driveSpeed",
        "engageSpeed",
        "stageOneAccelRate",
        "stageTwoAccelRate",
        "spoolUpTime",
        "cooldownTime",
        "calibrationRate",
        "minCalibrationRequirement",
        "maxCalibrationRequirement",
        "calibrationProcessAngleLimit",
        "calibrationWarningAngleLimit",
        "calibrationDelayInSeconds",
    ] {
        println!("  {field:<30} {}", v(&p[field]));
    }
    println!("  {:<30} {:e} (f32 bits {:#010x}; f32::MAX is {:#010x})", "jumpRange", v(&r["jumpRange"]), q.jump_range.0, f32::MAX.to_bits());
    println!("  {:<30} {} m", "disconnectRange", v(&r["disconnectRange"]));
    let s1 = &r["splineJumpParams"];
    println!(
        "  splineJumpParams: driveSpeed {} engageSpeed {} stageOne {} stageTwo {} spoolUp {} cooldown {} delay {}",
        v(&s1["driveSpeed"]),
        v(&s1["engageSpeed"]),
        v(&s1["stageOneAccelRate"]),
        v(&s1["stageTwoAccelRate"]),
        v(&s1["spoolUpTime"]),
        v(&s1["cooldownTime"]),
        v(&s1["calibrationDelayInSeconds"])
    );
    // The uc-pack fixture is the Golem's drive (its names are synthetic): both profiles, the jump range's extracted
    // bits, the fuel requirement, the heat and the disconnect range as extracted.
    let fixture: Quantum = serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap();
    assert_eq!(fixture.normal, q.normal, "the fixture's normal profile is the Golem's");
    assert_eq!(fixture.spline, q.spline, "the fixture's spline profile is the Golem's");
    assert_eq!(fixture.jump_range, q.jump_range, "the fixture pins the Golem's extracted jump range");
    assert_eq!(
        (fixture.quantum_fuel_requirement, fixture.heat, fixture.disconnect_range_mm),
        (q.quantum_fuel_requirement, q.heat, q.disconnect_range_mm)
    );
    println!(
        "fixture: the Golem's drive (tank capacity {} µSCU in the fixture, {} extracted)",
        fixture.tank_capacity_uscu, q.tank_capacity_uscu
    );
}
