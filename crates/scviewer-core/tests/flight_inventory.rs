//! WP-F5 §5.2's archive test of flight schema 2 (ignored; run at prep against the installed LIVE archive):
//! `cargo test -p scviewer-core --test flight_inventory -- --ignored --nocapture`.
//! - **The inventory, both ways:** each of the four record types' DataCore schema, walked from its root by the stopping
//!   rule, agrees with `flight_inventory.rs` (every declared field has a row with its declared type, every row is
//!   reached); every record the three ships read holds the layouts its container rows name and meets its Z rows.
//! - **Equality by encoding**, each against an independent reading of the records: S1 leaves against an integer
//!   reimplementation of WP-F2's conversion (fixed point, half away from the exact `f32`, the pack-frame mapping); the
//!   floating parts of U and C leaves bit for bit; ints, flags, enumeration codes (through the committed table, itself
//!   checked against DataCore's enumeration), names, references by GUID and then their leaves, lists by count and
//!   items.
//! - The X and Z rows printed with their reasons.
use scviewer_core::flight_data::flight;
use scviewer_core::flight_inventory::{self as inv, Class, RecordType};
use serde_json::Value as J;
use std::path::Path;
use uc_pack::flight::ext::{Leaf, MOTION_LIMITER};
use uc_pack::flight::Flight;

const HULLS: [&str; 3] = ["DRAK_Golem", "CRUS_Starlifter_C2", "AEGS_Gladius"];

fn session() -> scviewer_core::Session {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    scviewer_core::Session::open(None, Some(&root.join("cache"))).unwrap()
}
fn component<'a>(record: &'a J, kind: &str) -> &'a J {
    record["Components"].as_array().unwrap().iter().find(|c| c["__type"] == kind).unwrap()
}
fn get<'a>(v: &'a J, path: &str) -> &'a J {
    path.split('.').fold(v, |v, k| &v[k])
}

/// `value × 10^decimals` of an `f32` (exact: `m · 2^e`), rounded half away from zero, in integers: WP-F2's conversion
/// reimplemented without `f64`.
fn fixed(x: f32, decimals: u32) -> i64 {
    let bits = x.to_bits();
    let negative = bits >> 31 == 1;
    let exp = ((bits >> 23) & 0xff) as i32;
    let frac = i128::from(bits & 0x7f_ffff);
    let (m, e) = if exp == 0 { (frac, -149) } else { (frac | 1 << 23, exp - 150) };
    let n = m * 10i128.pow(decimals);
    let q = if e <= -100 {
        0 // below 2^-56 of a unit at any scale used here
    } else if e >= 0 {
        n << e
    } else {
        let d = 1i128 << -e;
        (n + d / 2) / d // half away: n ≥ 0 here, the sign applied after
    };
    let q = q as i64;
    if negative { -q } else { q }
}
fn f(v: &J) -> f32 {
    let x = v.as_f64().unwrap();
    let f = x as f32;
    assert_eq!(f64::from(f), x, "an f32 widened exactly");
    f
}
fn fixed3(v: &J, decimals: u32) -> [i64; 3] {
    ["x", "y", "z"].map(|a| fixed(f(&v[a]), decimals))
}
fn pack3(v: &J, decimals: u32) -> [i64; 3] {
    let [x, y, z] = fixed3(v, decimals);
    [y, x, z]
}

/// Every S1 row against schema 1's field, by an independent conversion.
fn check_s1(fl: &Flight, ifcs: &J, thrusters: &[J]) -> usize {
    let i = &fl.ifcs;
    let mut n = 0;
    let mut eq = |what: &str, got: Vec<i64>, want: Vec<i64>| {
        assert_eq!(got, want, "{} S1 {what}", fl.hull);
        n += 1;
    };
    eq("scmSpeed", vec![i.scm_speed_mm_s], vec![fixed(f(&ifcs["scmSpeed"]), 3)]);
    eq("boostSpeedForward", vec![i.boost_forward_mm_s], vec![fixed(f(&ifcs["boostSpeedForward"]), 3)]);
    eq("boostSpeedBackward", vec![i.boost_backward_mm_s], vec![fixed(f(&ifcs["boostSpeedBackward"]), 3)]);
    eq("maxSpeed", vec![i.max_speed_mm_s], vec![fixed(f(&ifcs["maxSpeed"]), 3)]);
    eq("maxAngularVelocity", i.max_angular_udeg_s.to_vec(), pack3(&ifcs["maxAngularVelocity"], 6).to_vec());
    eq("liftMultiplier", vec![fl.aero.lift_multiplier_ppm], vec![fixed(f(&ifcs["liftMultiplier"]), 6)]);
    eq("dragMultiplier", vec![fl.aero.drag_multiplier_ppm], vec![fixed(f(&ifcs["dragMultiplier"]), 6)]);
    eq("speedProfile.angularVelocity", i.profile_angular_udeg_s.to_vec(), pack3(get(ifcs, "speedProfile.angularVelocity"), 6).to_vec());
    let limits = &ifcs["authoredMotionLimits"];
    eq("linearMaxAcceleration", vec![i.linear_max_accel_mm_s2], vec![fixed(f(&limits["linearMaxAcceleration"]), 3)]);
    eq("rotationMaxAcceleration", i.rotation_max_accel_udeg_s2.to_vec(), pack3(&limits["rotationMaxAcceleration"], 6).to_vec());
    for (name, ab) in [("afterburner", Some(&i.afterburner)), ("afterburnerNew", i.afterburner_new.as_ref())] {
        let ab = ab.unwrap_or_else(|| panic!("{} {name}", fl.hull));
        let r = &ifcs[name];
        for (field, got) in [
            ("afterburnAccelMultiplierPositive", ab.accel_positive_ppm),
            ("afterburnAccelMultiplierNegative", ab.accel_negative_ppm),
            ("afterburnLinSpeedMultiplierPositive", ab.speed_positive_ppm),
            ("afterburnLinSpeedMultiplierNegative", ab.speed_negative_ppm),
            ("afterburnAngAccelMultiplier", ab.angular_accel_ppm),
            ("afterburnAngVelocityMultiplier", ab.angular_velocity_ppm),
            ("afterburnLinTimeToFullAccelerationMultiplier", ab.linear_time_to_full_ppm),
            ("afterburnAngTimeToFullAccelerationMultiplier", ab.angular_time_to_full_ppm),
        ] {
            eq(&format!("{name}.{field}"), got.to_vec(), pack3(&r[field], 6).to_vec());
        }
    }
    let aero = get(ifcs, "atmosphericFlightParams.aerodynamicsParams");
    eq("baseDragCoefficient", vec![fl.aero.base_drag_ppm], vec![fixed(f(&aero["baseDragCoefficient"]), 6)]);
    eq("baseLiftCoefficient", vec![fl.aero.base_lift_ppm], vec![fixed(f(&aero["baseLiftCoefficient"]), 6)]);
    eq("controlSurfaceMinLinSpeed", vec![fl.aero.control_surface_min_lin_speed_mm_s], vec![fixed(f(&aero["controlSurfaceMinLinSpeed"]), 3)]);
    let surfaces = ifcs["aeroSurfaces"].as_array().unwrap();
    assert_eq!(fl.aero.surfaces.len(), surfaces.len());
    for (s, r) in fl.aero.surfaces.iter().zip(surfaces) {
        assert_eq!(s.name, r["name"].as_str().unwrap());
        assert_eq!(s.parent_part, r["transformParentPartName"].as_str().unwrap());
        eq("size", s.size_mm.to_vec(), vec![fixed(f(&r["size"]["x"]), 3), fixed(f(&r["size"]["y"]), 3)]);
        eq("offset", s.offset_mm.to_vec(), pack3(&r["offset"], 3).to_vec());
        eq("orientation", s.orientation_record_udeg.to_vec(), fixed3(&r["orientation"], 6).to_vec());
        eq("peakLift", vec![s.peak_lift_ppm], vec![fixed(f(&r["peakLift"]), 6)]);
        eq("criticalAngle", vec![s.critical_angle_udeg], vec![fixed(f(&r["criticalAngle"]), 6)]);
        eq("fullyStalledAngle", vec![s.fully_stalled_angle_udeg], vec![fixed(f(&r["fullyStalledAngle"]), 6)]);
    }
    for (t, r) in fl.thrusters.iter().zip(thrusters) {
        assert_eq!(t.group, r["thrusterType"].as_str().unwrap());
        eq("thrustCapacity", vec![t.capacity_mn], vec![fixed(f(&r["thrustCapacity"]), 3)]);
        eq("thrustCapacityNew", vec![t.capacity_new_mn], vec![fixed(f(&r["thrustCapacityNew"]), 3)]);
    }
    n
}

/// Every U and C leaf of the section against the records, by its declared mapping. Returns the number of leaves.
fn check_leaves(s: &scviewer_core::Session, fl: &Flight, ifcs: &J, thrusters: &[J]) -> usize {
    let ext = fl.ext.as_ref().expect("schema 2");
    let surfaces = ifcs["aeroSurfaces"].as_array().unwrap();
    let mut n = 0;
    ext.visit(&mut |path, leaf| {
        let (head, rest) = path.split_once('.').unwrap();
        let index = |h: &str| h.split(['[', ']']).nth(1).unwrap().parse::<usize>().unwrap();
        let root = match head {
            "IFCSParams" => ifcs,
            h if h.starts_with("AeroSurface") => &surfaces[index(h)],
            h => &thrusters[index(h)],
        };
        // A capacitor reference's own leaves are read from the referenced record.
        let mut record = None;
        let mut rel = rest.to_owned();
        for field in ["capacitorAssignmentInputOutputRegenNavMode", "capacitorAssignmentInputOutputRegen", "capacitorAssignmentInputOutputUsage"] {
            if let Some((outer, inner)) = rest.split_once(&format!("{field}.")) {
                let guid = get(root, &format!("{outer}{field}")).as_str().unwrap();
                record = Some(s.datacore_record(guid).unwrap());
                rel = inner.to_owned();
            }
        }
        let v = get(record.as_ref().unwrap_or(root), &rel);
        let bits = |v: &J| f(v).to_bits();
        let ctx = format!("{} {path}", fl.hull);
        match leaf {
            Leaf::Scalar(_, b) => assert_eq!(b, bits(v), "{ctx}"),
            Leaf::Pair(_, b) => assert_eq!(b, [bits(&v["x"]), bits(&v["y"])], "{ctx}"),
            Leaf::Triple(_, b) => assert_eq!(b, [bits(&v["x"]), bits(&v["y"]), bits(&v["z"])], "{ctx}"),
            Leaf::Int(i, _) => assert_eq!(Some(i), v.as_i64(), "{ctx}"),
            Leaf::Flag(b) => assert_eq!(Some(b), v.as_bool(), "{ctx}"),
            Leaf::Flags(fs) => {
                let a = v.as_array().unwrap();
                assert_eq!(fs.len(), a.len(), "{ctx}");
                for (x, y) in fs.iter().zip(a) {
                    assert_eq!(Some(x.0), y.as_bool(), "{ctx}");
                }
            }
            Leaf::Enum(table, code) => assert_eq!(Some(table[code as usize]), v.as_str(), "{ctx}"),
            Leaf::Curve(c) => {
                assert_eq!(Some(c.use_lut.0), v["useLUT"].as_bool(), "{ctx}");
                let points = v["points"].as_array().unwrap();
                assert_eq!(c.points.0.len(), points.len(), "{ctx}");
                for (p, q) in c.points.0.iter().zip(points) {
                    assert_eq!([p[0].0, p[1].0], [bits(&q["x"]), bits(&q["y"])], "{ctx}");
                }
            }
            Leaf::Name(t) => assert_eq!(Some(t), v.as_str(), "{ctx}"),
            Leaf::Guid(g) => assert_eq!(Some(g), v.as_str(), "{ctx}"),
        }
        n += 1;
    });
    n
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn flight_schema_2_matches_the_records_and_the_record_schema() {
    let s = session();
    // The committed enumeration table is DataCore's.
    assert_eq!(s.datacore_enum("EMotionProcessorLimiterType").unwrap(), MOTION_LIMITER.to_vec());
    // The inventory against each record type's schema, both ways.
    for t in inv::RECORD_TYPES {
        let problems = inv::compare_schema(&t, &mut |name| s.datacore_schema(name)).unwrap();
        assert!(problems.is_empty(), "{}:\n{}", t.root, problems.join("\n"));
        let count = |c: Class| t.entries.iter().filter(|e| e.class == c).count();
        println!(
            "inventory {} rows={} S1={} U={} C={} X={} Z={} containers={}",
            t.root,
            t.entries.len(),
            count(Class::S1),
            count(Class::U),
            count(Class::C),
            count(Class::X),
            count(Class::Z),
            count(Class::Container)
        );
    }
    let gimbal = s.datacore_schema("SCItemThrusterParams").unwrap();
    let overrides = gimbal.iter().find(|f| f.name == "gimbalInteractionStateOverrides").unwrap();
    println!("gimbalInteractionStateOverrides is declared {} (element {:?})", overrides.ty, overrides.target);
    for hull in HULLS {
        let fl = flight(&s, hull).unwrap();
        let controller = s.datacore_record(&format!("EntityClassDefinition.{}", fl.controller)).unwrap();
        let ifcs = component(&controller, "IFCSParams").clone();
        let thrusters: Vec<J> = fl
            .thrusters
            .iter()
            .map(|t| component(&s.datacore_record(&format!("EntityClassDefinition.{}", t.item)).unwrap(), "SCItemThrusterParams").clone())
            .collect();
        // Every record's layouts and Z rows.
        let check = |t: &RecordType, r: &J, what: &str| {
            let p = inv::check_instance(t, r);
            assert!(p.is_empty(), "{hull} {what}:\n{}", p.join("\n"));
        };
        check(&inv::IFCS, &ifcs, "controller");
        for (i, surface) in ifcs["aeroSurfaces"].as_array().unwrap().iter().enumerate() {
            check(&inv::AERO_SURFACE, surface, &format!("aero surface {i}"));
        }
        for (i, t) in thrusters.iter().enumerate() {
            check(&inv::THRUSTER, t, &format!("thruster {} ({})", i, fl.thrusters[i].port));
        }
        let mut capacitors = std::collections::BTreeSet::new();
        for ab in ["afterburner", "afterburnerNew"] {
            for r in ["capacitorAssignmentInputOutputRegen", "capacitorAssignmentInputOutputRegenNavMode", "capacitorAssignmentInputOutputUsage"] {
                capacitors.insert(ifcs[ab][r].as_str().unwrap().to_owned());
            }
        }
        for guid in &capacitors {
            check(&inv::CAPACITOR, &s.datacore_record(guid).unwrap(), &format!("capacitor {guid}"));
        }
        let s1 = check_s1(&fl, &ifcs, &thrusters);
        let leaves = check_leaves(&s, &fl, &ifcs, &thrusters);
        // The section round-trips through the codec with its schema.
        let bundle = uc_pack::Bundle::single(hull, uc_pack::Body::Flight(fl.clone()));
        let (decoded, _) = uc_pack::Bundle::decode(&bundle.encode().unwrap()).unwrap();
        assert_eq!(decoded, bundle);
        println!(
            "{hull} controller={} thrusters={} surfaces={} capacitors={} s1_checks={s1} ext_leaves={leaves} section_digest={}",
            fl.controller,
            fl.thrusters.len(),
            fl.aero.surfaces.len(),
            capacitors.len(),
            bundle.sections[0].digest().unwrap()
        );
    }
    for t in inv::RECORD_TYPES {
        for e in t.entries.iter().filter(|e| matches!(e.class, Class::X | Class::Z)) {
            println!("{:?} {}.{} ({}): {}", e.class, t.root, e.path, e.source, e.note);
        }
    }
}

/// WP-F5 §8: S1 leaves are compared through WP-F2's conversion, never as raw bits. `scmSpeed` 203.0004 m/s is stored as
/// 203,000 mm/s: it passes the F2 comparison and fails a raw-bits one, so the two rules are not mixed.
#[test]
fn an_s1_value_f2_quantises_passes_its_conversion_and_fails_raw_bits() {
    let authored = 203.0004f32;
    assert_eq!(fixed(authored, 3), 203_000);
    assert_ne!(authored.to_bits(), (203_000f32 / 1_000.0).to_bits());
    // The reimplementation agrees with the writer's own f64 conversion on awkward values, ties included.
    for x in [0.0005f32, -0.0005, 1.2, 203.0004, 8_928.0, 1e-7, -7.5e-4, 2.5e-3, 3.0e9] {
        for d in [3, 6] {
            let writer = (f64::from(x) * 10f64.powi(d as i32)).round() as i64;
            assert_eq!(fixed(x, d), writer, "{x} at 10^{d}");
        }
    }
}
