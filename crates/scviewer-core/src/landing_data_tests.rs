//! WP-F7 §17 PR 1 "Writer" (finding r3-12): a synthetic record with a reversed min and max, a target ≤ 0 and a target
//! above the max; each spring is sanitised once, its raw lengths kept; null gear slots are skipped and counted, a
//! springless gear carried by name and mass; the support point uses the sanitised target.
use super::*;
use serde_json::json;

fn spring_json(min: f32, target: f32, max: f32) -> J {
    json!({"__type": "VehicleLandingGearSpring", "lengthMin": min, "lengthTarget": target, "lengthMax": max,
        "stiffness": 20.0, "damping": 1.5, "springBone": "", "followBoneAnimation": false,
        "offset": {"__type": "Vec3", "x": 0.0, "y": 0.75, "z": 0.0}, "rotationalOffset": {"__type": "Vec3", "x": 0.0, "y": 0.0, "z": 10.0}})
}
fn gear(bone: &str, mass: f32, spring: J) -> J {
    json!({"__type": "VehicleLandingGear", "bone": bone, "mass": mass, "scopeContext": "", "vehicleScopeContext": "",
        "alwaysVisible": true, "geometry": {"__type": "GlobalResourceGeometry", "path": ""}, "spring": spring})
}
fn system() -> J {
    json!({
        "__type": "VehicleLandingGearSystem", "__record_name": "VehicleLandingGearSystem.TEST_LandingSystem",
        "__record_id": "0cdff9f1-0643-4ad0-a7a7-b4096268dc94", "fragment": "Landing_Gear", "fragmentDeploy": "Deploy",
        "fragmentRetract": "Retract", "fragmentCompress": "Compress", "altitudeToExtraGears": 20.0,
        "allowReverseDockingRequest": true, "commandModuleParams": null,
        "gears": [
            gear("reversed", 10.0, spring_json(1.0, 0.69, 0.3)),
            gear("zero_target", 10.0, spring_json(0.3, 0.0, 1.0)),
            null,
            gear("spare", 12.5, J::Null),
            gear("above_max", 10.0, spring_json(0.3, 2.0, 1.0)),
        ]
    })
}

#[test]
fn each_spring_is_sanitised_once_and_its_raw_lengths_kept() {
    let l = from_record(Some(&system()), "TEST").unwrap();
    assert_eq!(l.system, "TEST_LandingSystem");
    assert_eq!(l.system_guid[..4], [0x0c, 0xdf, 0xf9, 0xf1]);
    assert_eq!((l.null_slots, l.gears.len(), l.n()), (1, 4, 3), "the null slot skipped and counted; the spare not sprung");
    assert!(l.allow_reverse_docking_request && !l.command_module);
    let lengths: Vec<[i64; 3]> = l.sprung().map(|(_, s)| s.lengths_mm).collect();
    assert_eq!(lengths, [[300, 690, 1_000], [300, 300, 1_000], [300, 1_000, 1_000]]);
    let raw: Vec<[f32; 3]> = l.sprung().map(|(_, s)| s.raw_lengths.map(|b| b.value())).collect();
    assert_eq!(raw, [[1.0, 0.69, 0.3], [0.3, 0.0, 1.0], [0.3, 2.0, 1.0]], "the raw lengths as authored");
    let spare = &l.gears[2];
    assert_eq!((spare.bone.as_str(), spare.support.as_str(), spare.mass.value(), spare.spring.is_none()), ("spare", "", 12.5, true));
    assert_eq!(l.sprung().map(|(g, _)| g.support.as_str()).collect::<Vec<_>>(), ["reversed", "zero_target", "above_max"]);
    // The writer's shared reading gives the support derivation the same sanitised targets.
    let sys = system();
    let (gears, nulls) = gears(&sys, "TEST").unwrap();
    assert_eq!(nulls, 1);
    let targets: Vec<f32> = gears.iter().filter_map(|(_, s)| s.as_ref().map(|s| s.target_m)).collect();
    assert_eq!(targets, [0.69, 0.3, 1.0]);
    for ((_, s), (_, entry)) in gears.iter().filter(|(_, s)| s.is_some()).map(|(g, s)| (g, s.as_ref().unwrap())).zip(l.sprung()) {
        assert_eq!(&s.entry, entry);
        assert_eq!(uc_pack::landing::mm(s.target_m).unwrap(), entry.lengths_mm[1], "the point's target is the entry's");
    }
}

#[test]
fn the_writer_refuses_what_it_cannot_read_and_an_incomplete_join() {
    let mut s = system();
    s["gears"][0]["spring"]["lengthMax"] = json!(0.1f64);
    assert!(from_record(Some(&s), "TEST").unwrap_err().to_string().contains("not a finite f32"));
    let mut s = system();
    s["gears"][1]["spring"]["__type"] = json!("OtherSpring");
    assert!(format!("{:#}", from_record(Some(&s), "TEST").unwrap_err()).contains("(Z)"));
    let mut s = system();
    s["gears"][4].as_object_mut().unwrap().remove("mass");
    assert!(format!("{:#}", from_record(Some(&s), "TEST").unwrap_err()).contains("no mass"));
    assert_eq!(from_record(None, "TEST").unwrap(), Landing::none());
    // The join: three sprung gears against two supports, and a name that differs, each refused naming the ship.
    let l = from_record(Some(&system()), "TEST").unwrap();
    let support = |id: &str| uc_pack::Support { id: id.into(), point: [0; 3] };
    let mut vehicle = uc_pack::Pack { frame: "v".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![support("reversed"), support("zero_target")] };
    assert!(check_join("TEST", &vehicle, &l).unwrap_err().to_string().contains("TEST: 3 sprung gears and 2 support points"));
    vehicle.supports.push(support("other"));
    assert!(check_join("TEST", &vehicle, &l).unwrap_err().to_string().contains("\"above_max\""));
    vehicle.supports[2] = support("above_max");
    check_join("TEST", &vehicle, &l).unwrap();
}
