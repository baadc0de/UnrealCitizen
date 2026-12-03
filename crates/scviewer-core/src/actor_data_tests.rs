//! The actor writer on synthetic records (WP-F8 §3.1, §3.3): row F8-1's exact conversion, the stance selection (first
//! matching row, the character type, an unknown filter refused, a state no row matches refused), the pack basis of
//! positions, the gait from the enumeration's declared order, and a negative magnitude refused.
use super::*;
use serde_json::json;
use std::collections::BTreeMap;

#[test]
fn f8_1_converts_the_exact_f32_half_away_from_zero() {
    // 0.36f32 is 0.36000001430511474609375: 360,000.014… µm → 360,000.
    assert_eq!(convert::exact(f64::from(0.36f32), 6, "x").unwrap(), 360_000);
    assert_eq!(convert::exact(f64::from(0.15f32), 6, "x").unwrap(), 150_000);
    // 0.009999999776482582 m → 9,999.99977… µm → 10,000.
    assert_eq!(convert::exact(f64::from(0.01f32), 6, "x").unwrap(), 10_000);
    // Exact halves round away from zero: 0.5 µm and 2.5 µm (2⁻¹ × 10⁻⁶ is not an f32, so use k = 0).
    assert_eq!(convert::exact(0.5, 0, "x").unwrap(), 1);
    assert_eq!(convert::exact(-0.5, 0, "x").unwrap(), -1);
    assert_eq!(convert::exact(2.5, 0, "x").unwrap(), 3);
    assert_eq!(convert::exact(-2.5, 0, "x").unwrap(), -3);
    // 1.1f32 = 1.10000002384185791015625 m → 1,100,000.0238 µm.
    assert_eq!(convert::exact(f64::from(1.1f32), 6, "x").unwrap(), 1_100_000);
    // 5.58f32 m/s = 5.57999992370605… → 5,579,999.92 → 5,580,000 µm/s.
    assert_eq!(convert::exact(f64::from(5.58f32), 6, "x").unwrap(), 5_580_000);
    // Subnormals and large values.
    assert_eq!(convert::exact(f64::from(f32::from_bits(1)), 6, "x").unwrap(), 0);
    assert_eq!(convert::exact(f64::from(16_777_216.0f32), 6, "x").unwrap(), 16_777_216_000_000);
    // A value that is not an f32, and a negative magnitude.
    assert!(convert::exact(0.1, 6, "x").is_err());
    assert!(convert::unsigned(f64::from(-0.25f32), 6, "x").unwrap_err().to_string().contains("negative"));
    // Below half a stored unit (review round 1, Terra finding 6): the sign is checked before rounding; -0 is zero.
    assert!(convert::unsigned(f64::from(-1e-8f32), 6, "x").unwrap_err().to_string().contains("negative"));
    assert!(convert::unsigned(f64::from(-f32::from_bits(1)), 6, "x").unwrap_err().to_string().contains("negative"));
    assert_eq!(convert::unsigned(-0.0, 6, "x").unwrap(), 0);
}

fn filter(pairs: &[(&str, &str)]) -> J {
    let mut f = serde_json::Map::new();
    f.insert("__type".into(), json!("ActorMotionStateFilter"));
    f.insert("filterName".into(), json!("f"));
    for k in FILTERS {
        f.insert(k.into(), json!("Any"));
    }
    for (k, v) in pairs {
        f.insert((*k).into(), json!(v));
    }
    J::Object(f)
}
fn dims_row(name: &str, id: &str, pairs: &[(&str, &str)], r: f32, hc: f32) -> J {
    json!({
        "__record_name": format!("ActorStanceDimensionsInfo.{name}"),
        "__record_id": id,
        "dimensions": {
            "size": { "x": r, "y": r, "z": 0.15f32 },
            "heightCollider": hc,
            "groundContactEps": 0.01f32,
            "groundTraceSpreadSizes": { "x": 0.25, "y": 0.5 },
            "capsuleAxis": { "x": 0, "y": 0, "z": 1 },
            "pivot": { "x": 0.1f32, "y": 0.15f32, "z": 0 },
            "viewOffset": { "x": 0, "y": 0.15f32, "z": 1.69f32 }
        },
        "stateFilter": filter(pairs)
    })
}
fn speeds_row(name: &str, id: &str, pairs: &[(&str, &str)], sprint: f32) -> J {
    json!({
        "__record_name": format!("ActorStanceSpeedsInfo.{name}"),
        "__record_id": id,
        "speeds": { "walkSlowSpeed": 0.9f32, "walkMidSpeed": 1.4f32, "walkFastSpeed": 2.25, "runSlowSpeed": 3.4f32,
            "runFastSpeed": 5.58f32, "sprintSpeed": sprint, "defaultSpeed": 3.4f32 },
        "stateFilter": filter(pairs)
    })
}
fn guid(n: u32) -> String {
    format!("{n:08x}-0000-0000-0000-000000000000")
}
/// A synthetic Player: the rows in specific-first order, with decoys that a wrong reading would pick.
fn world() -> (J, BTreeMap<String, J>) {
    let mut records = BTreeMap::new();
    let mut put = |id: String, v: J| {
        records.insert(id, v);
    };
    let dims = vec![
        dims_row("LadderCrouchExit", &guid(1), &[("filterByStanceState", "Crouch"), ("filterByState", "Ladder")], 0.39, 0.55),
        dims_row("Ladder", &guid(2), &[("filterByState", "Ladder")], 0.39, 1.05),
        dims_row("Stand_Carry_AI", &guid(3), &[("filterByCharacterType", "NonPlayersOnly"), ("filterByPoseState", "NoWeapon"), ("filterByStanceState", "Stand")], 0.2, 1.0),
        dims_row("Stand_NoWeapon", &guid(4), &[("filterByPoseState", "NoWeapon"), ("filterByStanceState", "Stand"), ("filterByCharacterType", "PlayersOnly")], 0.36, 1.1),
        dims_row("Stand_Weapon_Relaxed", &guid(5), &[("filterByAimStanceState", "Relaxed"), ("filterByPoseState", "Weapon"), ("filterByStanceState", "Stand")], 0.36, 1.05),
        dims_row("Stand", &guid(6), &[("filterByStanceState", "Stand")], 0.39, 1.05),
        dims_row("Crouch", &guid(7), &[("filterByStanceState", "Crouch")], 0.37, 0.77),
        dims_row("Seated", &guid(8), &[("filterByStanceState", "Seated")], 0.33, 1.2),
    ];
    let speeds = vec![
        speeds_row("Stand_NoWeapon_Hurt", &guid(20), &[("filterByLocomotionSet", "Hurt"), ("filterByPoseState", "NoWeapon"), ("filterByStanceState", "Stand")], 3.0),
        speeds_row("Stand_NoWeapon", &guid(21), &[("filterByPoseState", "NoWeapon"), ("filterByStanceState", "Stand")], 7.2),
        speeds_row("Crouch", &guid(22), &[("filterByStanceState", "Crouch")], 0.0),
    ];
    let mut dim_ids = vec!["00000000-0000-0000-0000-000000000000".to_owned()];
    for d in dims {
        dim_ids.push(d["__record_id"].as_str().unwrap().to_owned());
        put(d["__record_id"].as_str().unwrap().to_owned(), d);
    }
    let mut speed_ids = vec![];
    for s in speeds {
        speed_ids.push(s["__record_id"].as_str().unwrap().to_owned());
        put(s["__record_id"].as_str().unwrap().to_owned(), s);
    }
    put(guid(100), json!({ "__record_name": "ActorStanceConfig.ActorStanceConfig", "stanceDimensions": dim_ids, "stanceSpeeds": speed_ids }));
    let modifier = |s: f32, f: f32, b: f32| json!({ "strafeSpeedScale": s, "strafeForwardSpeedScale": f, "backwardSpeedScale": b, "groundSlopeSpeedScale": 0 });
    put(guid(101), json!({ "__record_name": "ActorMovementModifiers.PlayerMovementModifiers",
        "baseModifiers": { "standing": modifier(0.75, 0.75, 0.75), "crouched": modifier(0.7f32, 1.0, 0.7f32) } }));
    put(guid(102), json!({ "__record_name": "JumpFallLandParams.ActorJumpFallLandPlayerParams", "jumpHeight": 0.5, "useJump": true }));
    put(guid(103), json!({ "__record_name": "LocalPlayerSpeedThrottleComponent.PlayerSpeedThrottle", "params": { "defaultSpeed": "FastRun" } }));
    let class = json!({
        "__record_name": "EntityClassDefinition.Player",
        "Components": [
            { "__type": "SActorComponentParams", "stancesDataRecord": guid(100), "movementModifiersRecord": guid(101), "jumpFallLandParams": guid(102) },
            { "__type": "SSCActorPhysicsControllerComponentParams", "physType": { "Mass": 110, "airControl": 0, "airResistance": 0,
                "inertia": 50, "inertiaAccel": 50, "maxClimbAngle": 50, "minFallAngle": 50, "minSlideAngle": 75, "maxVelGround": 32,
                "timeImpulseRecover": 1 } },
            { "__type": "SpeedThrottleComponentParams", "speedThrottleParamsRecord": guid(103) }
        ]
    });
    (class, records)
}
fn gaits() -> Vec<String> {
    ["SlowWalk", "MidWalk", "FastWalk", "SlowRun", "FastRun"].map(String::from).to_vec()
}
fn run(class: &J, records: &BTreeMap<String, J>) -> Result<(Actor, Selection)> {
    from_records(class, &|g| records.get(g).cloned().with_context(|| format!("no record {g}")), &gaits())
}

#[test]
fn the_first_matching_row_is_selected_for_each_state() {
    let (class, records) = world();
    let (a, sel) = run(&class, &records).unwrap();
    let names: Vec<&str> = sel.dimensions.iter().map(|(n, _)| n.as_str()).collect();
    assert_eq!(
        names,
        [
            "ActorStanceDimensionsInfo.Stand_NoWeapon",
            "ActorStanceDimensionsInfo.Stand_Weapon_Relaxed",
            "ActorStanceDimensionsInfo.Crouch",
            "ActorStanceDimensionsInfo.Ladder",
            "ActorStanceDimensionsInfo.Seated"
        ],
        "the AI-only row, the Hurt row and the crouched ladder exit are passed over"
    );
    assert_eq!(sel.speeds.iter().map(|(n, _)| n.as_str()).collect::<Vec<_>>(), ["ActorStanceSpeedsInfo.Stand_NoWeapon", "ActorStanceSpeedsInfo.Crouch"]);
    assert_eq!(a.stance_rows[0][..4], [0, 0, 0, 4], "the GUID's bytes in record order");
    let s = &a.stances[uc_pack::actor::STAND];
    assert_eq!((s.size_um, s.height_collider_um, s.ground_contact_eps_um), ([360_000, 360_000, 150_000], 1_100_000, 10_000));
    // Spread in record order; pivot and view offset in the pack basis (record (x, y, z) → (y, x, z)).
    assert_eq!(s.ground_trace_spread_um, [250_000, 500_000]);
    assert_eq!(s.pivot_um, [150_000, 100_000, 0]);
    assert_eq!(s.view_offset_um, [150_000, 0, 1_690_000]);
    assert_eq!(a.speeds_um_s[0], [900_000, 1_400_000, 2_250_000, 3_400_000, 5_580_000, 7_200_000, 3_400_000]);
    assert_eq!(a.modifiers_ppm, [[750_000, 750_000, 750_000, 0], [700_000, 1_000_000, 700_000, 0]]);
    assert_eq!((a.inertia_ppm, a.max_climb_angle_udeg, a.mass_g, a.max_vel_ground_um_s, a.time_impulse_recover_us), (50_000_000, 50_000_000, 110_000, 32_000_000, 1_000_000));
    assert_eq!((a.jump_height_um, a.use_jump, a.default_gait), (500_000, true, 4));
    assert_eq!(a.provenance.len(), Actor::field_names().len());
}

#[test]
fn selection_and_reading_errors_are_named() {
    // An unknown filter field.
    let (class, mut records) = world();
    let id = guid(4);
    records.get_mut(&id).unwrap()["stateFilter"]["filterByMood"] = json!("Any");
    let e = format!("{:#}", run(&class, &records).unwrap_err());
    assert!(e.contains("unknown stateFilter field filterByMood"), "{e}");
    // A state no row matches: the Seated row removed.
    let (class, mut records) = world();
    records.get_mut(&guid(8)).unwrap()["stateFilter"]["filterByStanceState"] = json!("Swim");
    let e = format!("{:#}", run(&class, &records).unwrap_err());
    assert!(e.contains("(Seated): no row matches"), "{e}");
    // A negative magnitude.
    let (class, mut records) = world();
    records.get_mut(&guid(7)).unwrap()["dimensions"]["heightCollider"] = json!(-0.77f32);
    let e = format!("{:#}", run(&class, &records).unwrap_err());
    assert!(e.contains("ActorStanceDimensionsInfo.Crouch.dimensions.heightCollider") && e.contains("negative"), "{e}");
    // A negative magnitude below half a stored unit (review round 1, Terra finding 6: -1e-8 m rounds to 0 µm): refused on
    // its sign before rounding.
    let (class, mut records) = world();
    records.get_mut(&guid(102)).unwrap()["jumpHeight"] = json!(f64::from(-1e-8f32));
    let e = format!("{:#}", run(&class, &records).unwrap_err());
    assert!(e.contains("jumpHeight") && e.contains("negative"), "{e}");
    // A gait the enumeration does not declare.
    let (class, mut records) = world();
    records.get_mut(&guid(103)).unwrap()["params"]["defaultSpeed"] = json!("Teleport");
    let e = format!("{:#}", run(&class, &records).unwrap_err());
    assert!(e.contains("\"Teleport\" is not a value"), "{e}");
    // A nonzero air control is extracted, then refused by the section's own admission.
    let (mut class, records) = world();
    class["Components"][1]["physType"]["airControl"] = json!(0.25);
    let e = format!("{:#}", run(&class, &records).unwrap_err());
    assert!(e.contains("airControl = 250000 ppm"), "{e}");
}
