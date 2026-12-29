//! WP-F2: the flight sections of the C2, Golem and Gladius reproduce WP-N3's tables (`docs/pu/data-inventory.md` §1–2)
//! field by field, exactly, except the quantum fuel and range rows that decision 6 leaves out of the section
//! (`quantumFuelRequirement`, the consumption delta, `jumpRange`). Per port, an independent reimplementation of N3's
//! Appendix A join (vehicle XML thruster ports → default loadout → `SCItemThrusterParams`) must give the section's
//! thrusters port for port. Vectors are checked in the pack frame (record `(x, y, z)` stored as `(y, x, z)`).
use scviewer_core::flight_data::{flight, join};
use std::collections::BTreeMap;
use uc_pack::flight::{Direction, Flight};

/// `actual` (fixed point at `scale`) is N3's printed `expected` converted exactly as the writer converts (× scale,
/// rounded half away from zero): every value checked here is printed by N3 to at least the storage quantum, so no
/// tolerance is needed (the `decimals` argument only documents N3's printing).
fn near(what: &str, actual: i64, scale: f64, expected: f64, _decimals: i32) {
    let want = (expected * scale).round() as i64;
    assert_eq!(actual, want, "{what}: {actual} is not N3's {expected} at scale {scale}");
}
fn near3(what: &str, actual: [i64; 3], scale: f64, record_xyz: [f64; 3], decimals: i32) {
    let [x, y, z] = record_xyz;
    for (i, e) in [y, x, z].into_iter().enumerate() {
        near(&format!("{what}[{i}]"), actual[i], scale, e, decimals);
    }
}
struct Ship {
    hull: &'static str,
    controller: &'static str,
    mass_kg: (f64, i32),
    bbox: [f64; 3],
    scm: f64,
    boost: (f64, f64),
    max: f64,
    max_angular: [f64; 3],
    profile_angular: [f64; 3],
    afterburner_positive: [f64; 3],
    horizontal_fuselage: (f64, f64),
    drive: &'static str,
    tank: &'static str,
    /// driveSpeed, engageSpeed, stageOne, stageTwo, spoolUp, cooldown (params), then the spline's.
    quantum: [f64; 6],
    spline: [f64; 6],
    tank_scu: f64,
    disconnect_m: f64,
    /// item suffix → (count, group, thrustCapacity, thrustCapacityNew, pack directions over its ports, retro, main rear)
    thrusters: &'static [(&'static str, usize, &'static str, f64, f64, &'static [Direction], bool, bool)],
}
use Direction::*;
const SHIPS: [Ship; 3] = [
    Ship {
        hull: "CRUS_Starlifter_C2",
        controller: "Controller_Flight_CRUS_Starlifter",
        mass_kg: (2_339_240.06, 2),
        bbox: [94., 70., 23.],
        scm: 160.,
        boost: (320., 170.),
        max: 950.,
        max_angular: [20., 30., 18.],
        profile_angular: [60., 200., 60.],
        afterburner_positive: [1.35, 1.5, 1.3],
        horizontal_fuselage: (27., 55.),
        drive: "QDRV_JUST_S03_Kama_SCItem",
        tank: "QTNK_CRUS_Starlifter",
        quantum: [532_468_704., 190_000_000., 4_259_250., 5_427_125., 9.3, 24.],
        spline: [400_000., 1_500., 250., 50_000., 7., 22.],
        tank_scu: 20.9,
        disconnect_m: 69_893.,
        thrusters: &[
            ("Main", 4, "Main", 29_810_740., 0., &[PosX], false, false),
            ("Main_Aux", 2, "Main", 11_395_100., 0., &[PosX], false, false),
            ("Main_Aux_1", 2, "Main", 8_554_493., 0., &[PosX], false, false),
            ("Retro", 2, "Retro", 6_697_123., 0., &[NegX], true, false),
            ("Mav_Front", 4, "Maneuver", 5_497_638., 0., &[PosY, NegY, PosZ, NegZ], false, false),
            ("Mav", 10, "Maneuver", 17_292_570., 0., &[PosY, NegY, PosZ, NegZ], false, false),
            ("VTOL_Wing_Left", 1, "Main", 14_116_830., 0., &[PosZ], false, false),
            ("VTOL_Wing_Right", 1, "Main", 13_978_510., 0., &[PosZ], false, false),
            ("VTOL_Side_Left", 1, "Main", 14_908_770., 0., &[PosZ], false, false),
            ("VTOL_Side", 1, "Main", 14_908_770., 0., &[PosZ], false, false),
        ],
    },
    Ship {
        hull: "DRAK_Golem",
        controller: "Controller_Flight_DRAK_Golem",
        mass_kg: (69_217., 0),
        bbox: [7., 15.5, 5.], // (game 5.0; N3 read 15.5, 7, 5)
        scm: 203.,
        boost: (280., 210.),
        max: 1_010.,
        max_angular: [43., 140., 43.],
        profile_angular: [60., 200., 60.],
        afterburner_positive: [1.3, 1.55, 1.3],
        horizontal_fuselage: (4.5, 16.),
        drive: "QDRV_JUST_S01_Goliath_SCItem",
        tank: "QTNK_DRAK_Golem",
        quantum: [219_200_000., 1_500., 10_246_910., 24_495_000., 5.3, 14.4],
        spline: [500_000., 1_500., 250., 50_000., 4., 10.],
        tank_scu: 1.0,
        disconnect_m: 20_646.,
        thrusters: &[
            ("Main", 1, "Main", 3_352_000., 0., &[], false, true),
            ("Main_Right", 1, "Main", 3_350_000., 0., &[], false, true),
            ("Front_Retro", 2, "Retro", 1_305_000., 0., &[NegX], true, false),
            ("Mav_Fixed_Bottom", 4, "Maneuver", 1_310_000., 0., &[PosZ], false, false),
            ("Mav_Fixed_Top", 4, "Maneuver", 785_000., 0., &[NegZ], false, false),
            ("Mav_Fixed", 4, "Maneuver", 2_253_000., 0., &[PosY, NegY], false, false),
            ("Front_VTOL", 2, "Maneuver", 190_000., 0., &[NegX], true, false),
            ("VTOL_Retro_Left", 1, "Retro", 190_000., 0., &[NegX], true, false),
            ("VTOL_Retro_Right", 1, "Retro", 190_000., 0., &[NegX], true, false),
            ("Main_VTOL", 1, "Main", 380_000., 0., &[], false, true),
            ("Main_VTOL_Right", 1, "Main", 380_000., 0., &[], false, true),
        ],
    },
    Ship {
        hull: "AEGS_Gladius",
        controller: "Controller_Flight_AEGS_Gladius",
        mass_kg: (48_552.06, 2),
        bbox: [17.5, 21., 5.5],
        scm: 226.,
        boost: (520., 268.),
        max: 1_193.,
        max_angular: [68., 200., 52.],
        profile_angular: [77., 200., 55.],
        afterburner_positive: [1.3, 1.55, 1.3],
        horizontal_fuselage: (6., 13.8),
        drive: "QDRV_WETK_S01_Beacon_SCItem",
        tank: "QTNK_AEGS_Gladius",
        quantum: [161_410_896., 1_500., 9_393_000., 22_045_500., 4.4, 11.9],
        spline: [500_000., 1_500., 250., 50_000., 4., 10.],
        tank_scu: 0.6,
        disconnect_m: 21_656.,
        thrusters: &[
            ("Main", 2, "Main", 2_324_002., 2_123_176., &[], false, true),
            ("Retro", 2, "Retro", 96_000., 499_785.3125, &[PosY, NegY], true, false),
            ("Mav_Joint_01", 4, "Maneuver", 1_000_000., 1_399_399., &[PosY, NegY, NegZ], false, false),
            ("Mav_Joint_02", 4, "Maneuver", 1_625_000., 1_334_427., &[PosY, NegY, PosZ, NegZ], false, false),
        ],
    },
];

fn check(f: &Flight, s: &Ship) {
    let h = s.hull;
    assert_eq!(f.controller, s.controller, "{h} controller");
    near(&format!("{h} mass"), f.mass_g, 1e3, s.mass_kg.0, s.mass_kg.1);
    for (i, e) in s.bbox.into_iter().enumerate() {
        near(&format!("{h} bbox[{i}]"), f.bounding_box_record_mm[i], 1e3, e, 1);
    }
    let i = &f.ifcs;
    near(&format!("{h} scmSpeed"), i.scm_speed_mm_s, 1e3, s.scm, 0);
    near(&format!("{h} boostSpeedForward"), i.boost_forward_mm_s, 1e3, s.boost.0, 0);
    near(&format!("{h} boostSpeedBackward"), i.boost_backward_mm_s, 1e3, s.boost.1, 0);
    near(&format!("{h} maxSpeed"), i.max_speed_mm_s, 1e3, s.max, 0);
    near3(&format!("{h} maxAngularVelocity"), i.max_angular_udeg_s, 1e6, s.max_angular, 0);
    near3(&format!("{h} speedProfile.angularVelocity"), i.profile_angular_udeg_s, 1e6, s.profile_angular, 0);
    near(&format!("{h} linearMaxAcceleration"), i.linear_max_accel_mm_s2, 1e3, 400., 0);
    near3(&format!("{h} rotationMaxAcceleration"), i.rotation_max_accel_udeg_s2, 1e6, [400.; 3], 0);
    near3(&format!("{h} afterburnAccelMultiplierPositive"), i.afterburner.accel_positive_ppm, 1e6, s.afterburner_positive, 2);
    let a = &f.aero;
    near(&format!("{h} baseDragCoefficient"), a.base_drag_ppm, 1e6, 1.2, 1);
    near(&format!("{h} baseLiftCoefficient"), a.base_lift_ppm, 1e6, 8., 0);
    near(&format!("{h} controlSurfaceMinLinSpeed"), a.control_surface_min_lin_speed_mm_s, 1e3, 30., 0);
    near(&format!("{h} dragMultiplier"), a.drag_multiplier_ppm, 1e6, 5., 0);
    near(&format!("{h} liftMultiplier"), a.lift_multiplier_ppm, 1e6, 7., 0);
    assert_eq!(a.surfaces.len(), 8, "{h} aeroSurfaces");
    let fuselage = a.surfaces.iter().find(|s| s.name == "HorizontalFuselage").expect("HorizontalFuselage");
    near(&format!("{h} fuselage size x"), fuselage.size_mm[0], 1e3, s.horizontal_fuselage.0, 1);
    near(&format!("{h} fuselage size y"), fuselage.size_mm[1], 1e3, s.horizontal_fuselage.1, 1);
    near(&format!("{h} criticalAngle"), fuselage.critical_angle_udeg, 1e6, 16., 0);
    near(&format!("{h} fullyStalledAngle"), fuselage.fully_stalled_angle_udeg, 1e6, 20., 0);
    let q = &f.quantum;
    assert_eq!((q.drive.as_str(), q.tank.as_str()), (s.drive, s.tank), "{h} quantum items");
    for (what, p, e) in [("params", &q.params, s.quantum), ("splineJumpParams", &q.spline, s.spline)] {
        let ctx = |n: &str| format!("{h} {what}.{n}");
        near(&ctx("driveSpeed"), p.drive_speed_mm_s, 1e3, e[0], 0);
        near(&ctx("engageSpeed"), p.engage_speed_mm_s, 1e3, e[1], 0);
        near(&ctx("stageOneAccelRate"), p.stage_one_accel_mm_s2, 1e3, e[2], 0);
        near(&ctx("stageTwoAccelRate"), p.stage_two_accel_mm_s2, 1e3, e[3], 0);
        near(&ctx("spoolUpTime"), p.spool_up_us, 1e6, e[4], 1);
        near(&ctx("cooldownTime"), p.cooldown_us, 1e6, e[5], 1);
        near(&ctx("calibrationDelayInSeconds"), p.calibration_delay_us, 1e6, 1.5, 1);
    }
    near(&format!("{h} tank SCU"), q.tank_capacity_uscu, 1e6, s.tank_scu, 1);
    near(&format!("{h} disconnectRange"), q.disconnect_range_mm, 1e3, s.disconnect_m, 0);
    // Thrusters, grouped by item suffix as N3's table groups them.
    let prefix = format!("{h}_Thruster_");
    let prefix = if h == "CRUS_Starlifter_C2" { "CRUS_Starlifter_Thruster_".to_owned() } else { prefix };
    let mut groups = BTreeMap::<String, Vec<_>>::new();
    for t in &f.thrusters {
        let suffix = t.item.strip_prefix(&prefix).unwrap_or_else(|| panic!("{h}: thruster item {} lacks {prefix}", t.item));
        groups.entry(suffix.to_owned()).or_default().push(t);
    }
    assert_eq!(groups.len(), s.thrusters.len(), "{h} thruster item types: {:?}", groups.keys());
    for &(suffix, count, group, capacity, capacity_new, dirs, retro, main_rear) in s.thrusters {
        let ports = groups.get(suffix).unwrap_or_else(|| panic!("{h}: no {suffix} thrusters"));
        let ctx = format!("{h} {suffix}");
        assert_eq!(ports.len(), count, "{ctx} count");
        let mut seen: Vec<Direction> = ports.iter().flat_map(|t| t.axes.iter().copied()).collect();
        seen.sort();
        seen.dedup();
        let mut want = dirs.to_vec();
        want.sort();
        assert_eq!(seen, want, "{ctx} directions (flags {:?})", ports.iter().map(|t| &t.flags).collect::<Vec<_>>());
        for t in ports {
            assert_eq!(t.group, group, "{ctx} group");
            near(&format!("{ctx} thrustCapacity"), t.capacity_mn, 1e3, capacity, 0);
            near(&format!("{ctx} thrustCapacityNew"), t.capacity_new_mn, 1e3, capacity_new, 4);
            assert_eq!(t.retro, retro, "{ctx} retro ({})", t.flags);
            assert_eq!(t.main_rear, main_rear, "{ctx} main rear ({})", t.flags);
        }
    }
}

/// N3's Appendix A, reimplemented apart from the writer: for each `Part` whose `ItemPort/Types/Type/@type` contains
/// `Thruster`, its top-level default loadout entry and that item's `SCItemThrusterParams`. Rows: port, item record name,
/// group, thrustCapacity, thrustCapacityNew, raw flags; sorted by port. `parts`: the file that has the hull's parts, when
/// it is not its `vehicleDefinition`.
fn appendix_a(session: &scviewer_core::Session, hull: &str, parts: Option<&str>) -> Vec<(String, String, String, f64, f64, String)> {
    let comp = |r: &serde_json::Value, t: &str| -> serde_json::Value {
        r["Components"]
            .as_array()
            .unwrap()
            .iter()
            .find(|c| c["__type"] == t)
            .cloned()
            .unwrap_or_else(|| panic!("{hull}: no {t}"))
    };
    let record = session.datacore_record(&format!("EntityClassDefinition.{hull}")).unwrap();
    let vehicle = comp(&record, "VehicleComponentParams");
    let definition = parts.unwrap_or_else(|| vehicle["vehicleDefinition"].as_str().unwrap());
    let xml = session.p4k_read_xml(&format!("Data/{definition}")).unwrap();
    let doc = roxmltree::Document::parse(xml.trim_start_matches('\u{feff}')).unwrap();
    let entries = comp(&record, "SEntityComponentDefaultLoadoutParams")["loadout"]["entries"].clone();
    let mut rows = Vec::new();
    for part in doc.descendants().filter(|n| n.has_tag_name("Part")) {
        let Some(port) = part.children().find(|n| n.has_tag_name("ItemPort")) else {
            continue;
        };
        let typed = port
            .children()
            .filter(|n| n.has_tag_name("Types"))
            .flat_map(|t| t.children().filter(|n| n.has_tag_name("Type")))
            .any(|t| t.attribute("type").is_some_and(|t| t.contains("Thruster")));
        let name = part.attribute("name").unwrap();
        let Some(entry) = entries.as_array().unwrap().iter().find(|e| e["itemPortName"] == name) else {
            continue;
        };
        if !typed {
            continue;
        }
        let class = entry["entityClassName"].as_str().unwrap();
        let id = if class.is_empty() {
            entry["entityClassReference"].as_str().unwrap().to_owned()
        } else {
            format!("EntityClassDefinition.{class}")
        };
        let item = session.datacore_record(&id).unwrap();
        let Some(t) = item["Components"].as_array().unwrap().iter().find(|c| c["__type"] == "SCItemThrusterParams") else {
            continue;
        };
        rows.push((
            name.to_owned(),
            item["__record_name"].as_str().unwrap().trim_start_matches("EntityClassDefinition.").to_owned(),
            t["thrusterType"].as_str().unwrap().to_owned(),
            t["thrustCapacity"].as_f64().unwrap(),
            t["thrustCapacityNew"].as_f64().unwrap(),
            port.attribute("flags").unwrap_or_default().to_owned(),
        ));
    }
    rows.sort_by(|a, b| a.0.cmp(&b.0));
    rows
}
/// A flag token as a pack direction, independently of the writer: `[+-][XYZ]` in either case, record → pack.
fn token_direction(token: &str) -> Option<Direction> {
    let t = token.to_ascii_uppercase();
    let (sign, axis) = (t.chars().next()?, t.chars().nth(1)?);
    if t.len() != 2 || !matches!(sign, '+' | '-') {
        return None;
    }
    let plus = sign == '+';
    Some(match (axis, plus) {
        ('Y', true) => PosX,
        ('Y', false) => NegX,
        ('X', true) => PosY,
        ('X', false) => NegY,
        ('Z', true) => PosZ,
        ('Z', false) => NegZ,
        _ => return None,
    })
}
fn per_port(f: &Flight, rows: &[(String, String, String, f64, f64, String)]) {
    let h = &f.hull;
    assert_eq!(f.thrusters.len(), rows.len(), "{h}: thruster ports against Appendix A");
    for (t, (port, item, group, cap, cap_new, flags)) in f.thrusters.iter().zip(rows) {
        let ctx = format!("{h} {port}");
        assert_eq!((&t.port, &t.item, &t.group, &t.flags), (port, item, group, flags), "{ctx}");
        near(&format!("{ctx} thrustCapacity"), t.capacity_mn, 1e3, *cap, 0);
        near(&format!("{ctx} thrustCapacityNew"), t.capacity_new_mn, 1e3, *cap_new, 0);
        let lower = flags.to_ascii_lowercase();
        let tokens: Vec<&str> = lower.split_whitespace().collect();
        let axes: Vec<Direction> = tokens.iter().filter_map(|t| token_direction(t)).collect();
        assert_eq!(t.axes, axes, "{ctx} axes of {flags:?}");
        assert_eq!(t.retro, tokens.contains(&"retro"), "{ctx} retro");
        assert_eq!(t.main_rear, tokens.contains(&"main") && tokens.contains(&"rear"), "{ctx} main rear");
    }
}

/// The brief's port assignment (§3, declared): `retro` → −X only; `main rear` → +X; otherwise each axis flag. Returns
/// the summed `thrustCapacity` per pack direction, in newtons, and one line per port.
fn assignment(f: &Flight) -> (BTreeMap<Direction, f64>, Vec<String>) {
    let mut sum = BTreeMap::new();
    let mut lines = Vec::new();
    for t in &f.thrusters {
        let dirs: Vec<Direction> = if t.retro {
            vec![NegX]
        } else if t.main_rear {
            vec![PosX]
        } else {
            t.axes.clone()
        };
        for d in &dirs {
            *sum.entry(*d).or_insert(0.) += t.capacity_mn as f64 / 1e3;
        }
        lines.push(format!("  {} {} [{}] -> {:?}", t.port, t.item, t.flags, dirs));
    }
    (sum, lines)
}

/// Ships that share a vehicle file have the mass and the thruster ports of their own modification of it, read here apart
/// from the writer: the Titan and the Hoplite set the mass by a line of the shared file (the archive also has a patch file
/// with the Hoplite's name, which its modification does not name), the Freelancer MAX brings its own parts in a patch file.
#[test]
#[ignore = "reads the installed LIVE archive"]
fn variants_have_their_own_mass_and_thrusters() {
    let out = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/f2");
    let session = scviewer_core::Session::open(None, Some(&out.join("cache"))).unwrap();
    let folder = "Scripts/Entities/Vehicles/Implementations/Xml";
    let read = |file: &str| session.p4k_read_xml(&format!("Data/{folder}/{file}")).unwrap();
    let grams = |text: &str| (text.parse::<f64>().unwrap() * 1e3).round() as u64;
    for (hull, base, file, modification) in [
        ("AEGS_Avenger_Titan", "AEGS_Avenger_Stalker", "AEGS_Avenger.xml", "Titan"),
        ("AEGS_Vanguard_Hoplite", "AEGS_Vanguard", "AEGS_Vanguard.xml", "Hoplite"),
    ] {
        let xml = read(file);
        let doc = roxmltree::Document::parse(xml.trim_start_matches('\u{feff}')).unwrap();
        let lines = doc.descendants().find(|n| n.has_tag_name("Modification") && n.attribute("name") == Some(modification)).unwrap();
        let mass = lines.descendants().find(|n| n.has_tag_name("Elem") && n.attribute("name") == Some("mass")).unwrap();
        let f = flight(&session, hull).unwrap();
        assert_eq!(f.mass_g as u64, grams(mass.attribute("value").unwrap()), "{hull}");
        assert_ne!(f.mass_g, flight(&session, base).unwrap().mass_g, "{hull} is not {base}");
    }
    let patch = "Modifications/MISC_Freelancer_MAX.xml";
    let xml = read(patch);
    let doc = roxmltree::Document::parse(xml.trim_start_matches('\u{feff}')).unwrap();
    let root = doc.descendants().find(|n| n.has_tag_name("Part")).unwrap();
    let f = flight(&session, "MISC_Freelancer_MAX").unwrap();
    assert_eq!(f.mass_g as u64, grams(root.attribute("mass").unwrap()));
    per_port(&f, &appendix_a(&session, "MISC_Freelancer_MAX", Some(&format!("{folder}/{patch}"))));
}

/// Every vehicle of the viewer's catalogue joins to its items, whatever else their records hold (the Corsair's own record
/// and the Idris's turret cover cannot be read whole), also one whose loadout names an item that the game does not have
/// (the Javelin).
#[test]
#[ignore = "reads the installed LIVE archive"]
fn every_vehicle_of_the_catalogue_joins() {
    let out = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/f2");
    let session = scviewer_core::Session::open(None, Some(&out.join("cache"))).unwrap();
    let vehicles = session.viewer_catalog().unwrap().vehicles;
    let failed: Vec<String> = vehicles.iter().filter_map(|v| join(&session, &v.id).err().map(|e| format!("{e:#}"))).collect();
    assert!(vehicles.len() > 200, "{} vehicles", vehicles.len());
    assert!(failed.is_empty(), "{} of {}:\n{}", failed.len(), vehicles.len(), failed.join("\n"));
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn flight_sections_reproduce_n3() {
    let out = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/f2");
    let session = scviewer_core::Session::open(None, Some(&out.join("cache"))).unwrap();
    for ship in &SHIPS {
        let f = flight(&session, ship.hull).unwrap();
        check(&f, ship);
        per_port(&f, &appendix_a(&session, ship.hull, None));
        // The R5 reference (SCM, thrustCapacity, root mass, capped by linearMaxAcceleration): every pack direction must
        // be reachable under the declared assignment, as the brief expects.
        let (sum, lines) = assignment(&f);
        println!("{} port assignment:\n{}", ship.hull, lines.join("\n"));
        let mass = f.mass_g as f64 / 1e3;
        let cap = f.ifcs.linear_max_accel_mm_s2 as f64 / 1e3;
        for d in [PosX, NegX, PosY, NegY, PosZ, NegZ] {
            let force = sum.get(&d).copied().unwrap_or(0.);
            assert!(force > 0., "{}: no port reaches {d:?}", ship.hull);
            println!(
                "{} R5 {d:?}: {force:.0} N / {mass:.2} kg = {:.4} m/s^2 -> reference {:.4} m/s^2",
                ship.hull,
                force / mass,
                (force / mass).min(cap)
            );
        }
        let bundle = uc_pack::Bundle::single(ship.hull, uc_pack::Body::Flight(f));
        let (decoded, _) = uc_pack::Bundle::decode(&bundle.encode().unwrap()).unwrap();
        assert_eq!(decoded, bundle, "{} round trip", ship.hull);
        println!("{}", bundle.summary().unwrap());
    }
}

/// The hull's rear module carries the quantum drive in its own port.
#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_hull_c_uses_the_nested_quantum_drive() {
    let session = scviewer_core::Session::open(None, None).unwrap();
    let hull = "MISC_Hull_C";
    let fitted = join(&session, hull).unwrap();
    let loadout = fitted.record["Components"].as_array().unwrap().iter()
        .find(|c| c["__type"] == "SEntityComponentDefaultLoadoutParams").unwrap();
    let rear = loadout["loadout"]["entries"].as_array().unwrap().iter()
        .find(|e| e["itemPortName"] == "hardpoint_body_int_rear").unwrap();
    let drive = rear["loadout"]["entries"].as_array().unwrap().iter()
        .find(|e| e["itemPortName"] == "hardpoint_rear_quantum_drive").unwrap();
    let expected = drive["entityClassName"].as_str().unwrap();

    let flight = flight(&session, hull).unwrap();
    let quantum = scviewer_core::quantum_data::from_join(&fitted, hull).unwrap();
    assert_eq!(flight.quantum.drive, expected);
    assert_eq!(quantum.drive, expected);
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_root_tank_keeps_its_role_with_a_nested_auxiliary_tank() {
    let session = scviewer_core::Session::open(None, None).unwrap();
    let fitted = join(&session, "DRAK_Cutter_Rambler").unwrap();
    let root_tank = fitted.by_port.values().find(|item| item["Components"].as_array().unwrap().iter().any(|c| {
        c["__type"] == "SAttachableComponentParams" && c["AttachDef"]["Type"] == "QuantumFuelTank"
    })).unwrap();
    assert_eq!(fitted.tank.as_ref().unwrap(), root_tank);
}
