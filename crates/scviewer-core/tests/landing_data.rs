//! WP-F7 §17 PR 1's archive test of the `landing` section (kind 9), ignored; run against the installed LIVE archive:
//! `scripts/test.ps1 -Profile archive -Package scviewer-core -Expr 'binary(=landing_data)' -Pass '--run-ignored only'`.
//! - **The inventory, both ways:** `VehicleLandingGearSystem`'s DataCore schema, walked from its root, agrees with
//!   `landing_inventory.rs`; and the union of the leaves of every `VehicleLandingGearSystem` record (137 on LIVE
//!   4.10.2) is the inventory's leaf set. The records' counts (gears, null springs, null slots, command modules, springs
//!   the sanitation changes) are printed and every record is written and admitted by the codec.
//! - **Equality** for the Golem, C2 and Gladius: every U leaf through an integer reimplementation of F2's conversion
//!   after the client's sanitation, every C leaf bit for bit; each support point re-derived here from the record's
//!   sanitised target in its helper frame (`sim_pack::support_frames`) equals the vehicle section's exactly; no springless
//!   gear and no sanitised spring on the route, so the points are the ones before PR 1 (and equal to the prepared packs
//!   before PR 1 when `UC_PRE_F7_PACKS` names them); each spring's axis and its angle to the ship's −Z printed.
//! - **The fixtures** of §2: the 300i (three supports after its null slot: `n` = 3, `null_slots` = 1), and the Avenger's
//!   and the MOLE's repeated bone names, joined by ordinal.
//! - The three sections are written to `out/f7/landing-<hull>.pack` for the cross-target comparison
//!   (`uc-bot --section-digests` on both targets).
use glam::{DMat4, DQuat, DVec3};
use scviewer_core::flight_inventory::{self as inv, Class};
use scviewer_core::landing_data::{check_join, from_record};
use scviewer_core::landing_inventory::{ROWS, SYSTEM};
use serde_json::Value as J;
use std::collections::{BTreeMap, BTreeSet};
use std::path::Path;
use uc_pack::landing::{Landing, sanitise};

const HULLS: [&str; 3] = ["DRAK_Golem", "CRUS_Starlifter_C2", "AEGS_Gladius"];

fn root() -> std::path::PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../..")
}
fn session() -> scviewer_core::Session {
    scviewer_core::Session::open(None, Some(&root().join("cache"))).unwrap()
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
/// The record's leaves as inventory paths: arrays of structs and nullable structs expanded under their member's path,
/// a struct by value (`Vec3`, `GlobalResourceGeometry`) one leaf.
fn leaves(v: &J, prefix: &str, out: &mut BTreeSet<String>) {
    let Some(o) = v.as_object() else { return };
    for (k, x) in o {
        if k.starts_with("__") {
            continue;
        }
        let path = if prefix.is_empty() { k.clone() } else { format!("{prefix}.{k}") };
        match x {
            J::Array(items) if items.iter().any(J::is_object) => {
                out.insert(path.clone());
                for i in items.iter().filter(|i| i.is_object()) {
                    leaves(i, &path, out);
                }
            }
            J::Object(m) if matches!(m.get("__type").and_then(J::as_str), Some("VehicleLandingGearSpring")) => {
                out.insert(path.clone());
                leaves(x, &path, out);
            }
            _ => {
                out.insert(path);
            }
        }
    }
}
fn landing_record(s: &scviewer_core::Session, hull: &str) -> Option<J> {
    let vehicle = s.datacore_record(&format!("EntityClassDefinition.{hull}")).unwrap();
    let pointer = vehicle["Components"].as_array().unwrap().iter().find_map(|c| c["landingSystem"].as_str().map(str::to_owned));
    pointer.filter(|g| !g.starts_with("00000000")).map(|g| s.datacore_record(&g).unwrap())
}

#[test]
#[ignore = "reads the installed LIVE archive and writes game-derived packs under out/"]
fn landing_sections_match_the_records_and_the_record_schema() {
    let s = session();
    // ---- The inventory against the record schema, both ways ----
    let problems = inv::compare_schema(&SYSTEM, &mut |name| s.datacore_schema(name)).unwrap();
    assert!(problems.is_empty(), "{}", problems.join("\n"));
    let count = |c: Class| ROWS.iter().filter(|e| e.class == c).count();
    println!(
        "inventory {} rows={} U={} C={} X={} containers={}",
        SYSTEM.root,
        ROWS.len(),
        count(Class::U),
        count(Class::C),
        count(Class::X),
        count(Class::Container)
    );
    // ---- Every record: the union of its leaves, the counts, the codec ----
    let records = s.datacore_records_of_type("VehicleLandingGearSystem").unwrap();
    let mut union = BTreeSet::new();
    let (mut gears, mut springless, mut null_slots, mut command_modules) = (0, 0, 0, 0);
    let mut sanitised = Vec::new();
    let mut out_of_range = Vec::new();
    let mut max_gears = 0;
    for r in &records {
        leaves(r, "", &mut union);
        let name = r["__record_name"].as_str().unwrap().to_owned();
        let l = from_record(Some(r), "archive").unwrap_or_else(|e| panic!("{name}: {e:#}"));
        gears += l.gears.len();
        max_gears = max_gears.max(l.gears.len());
        springless += l.gears.iter().filter(|g| g.spring.is_none()).count();
        null_slots += l.null_slots;
        command_modules += usize::from(l.command_module);
        for (g, sp) in l.sprung() {
            if sanitise(sp.raw_lengths.map(|b| b.value())) != sp.raw_lengths.map(|b| b.value()) {
                sanitised.push(format!("{name}/{}", g.bone));
            }
            let [min, _, max] = sp.lengths_mm;
            if min < 0 || max > uc_rules::landing::LENGTH_MAX_MM {
                out_of_range.push(format!("{name}/{}: {:?}", g.bone, sp.lengths_mm));
            }
        }
        let bytes = uc_pack::Bundle::single("x", uc_pack::Body::Landing(l.clone())).encode().unwrap();
        assert_eq!(uc_pack::Bundle::decode(&bytes).unwrap().0.sections[0].body, uc_pack::Body::Landing(l));
    }
    println!(
        "records={} gears={gears} (at most {max_gears} in one) springless={springless} null_slots={null_slots} command_modules={command_modules}",
        records.len()
    );
    println!("springs the sanitation changes ({}):", sanitised.len());
    for s in &sanitised {
        println!("  CHANGED_BY_F7_PR1 {s}");
    }
    println!("springs beyond 0 ≤ min, max ≤ 2²⁰ mm: {out_of_range:?}");
    let rows: BTreeSet<String> = SYSTEM.entries.iter().filter(|e| e.class != Class::Container || e.path == "gears").map(|e| e.path.to_owned()).collect();
    let inventoried: BTreeSet<String> = SYSTEM.entries.iter().map(|e| e.path.to_owned()).collect();
    let unknown: Vec<&String> = union.iter().filter(|p| !inventoried.contains(*p)).collect();
    assert!(unknown.is_empty(), "leaves with no inventory row: {unknown:?}");
    let unreached: Vec<&String> = rows.iter().filter(|p| !union.contains(*p)).collect();
    assert!(unreached.is_empty(), "inventory rows no record holds: {unreached:?}");
    assert!(max_gears <= uc_pack::landing::GEARS_MAX && out_of_range.is_empty());

    // ---- The route ships ----
    let pre: BTreeMap<String, uc_pack::Pack> = std::env::var("UC_PRE_F7_PACKS")
        .ok()
        .map(|dir| {
            std::fs::read_dir(&dir)
                .unwrap()
                .filter_map(|e| {
                    let p = e.ok()?.path();
                    let name = p.file_name()?.to_str()?.to_owned();
                    if !name.starts_with("vehicle-") {
                        return None;
                    }
                    let (b, _) = uc_pack::Bundle::decode(&std::fs::read(&p).ok()?).ok()?;
                    b.sections.into_iter().find_map(|s| match s.body {
                        uc_pack::Body::Vehicle(v) => Some((s.id, v)),
                        _ => None,
                    })
                })
                .collect()
        })
        .unwrap_or_default();
    let out = root().join("out/f7");
    std::fs::create_dir_all(&out).unwrap();
    for hull in HULLS {
        let record = landing_record(&s, hull).unwrap_or_else(|| panic!("{hull} has a landing system"));
        let l = from_record(Some(&record), hull).unwrap();
        let frames = scviewer_core::sim_pack::support_frames(&s, &format!("EntityClassDefinition.{hull}")).unwrap();
        let vehicle = uc_pack::Pack {
            frame: hull.into(),
            objects: vec![],
            apertures: vec![],
            poses: vec![],
            supports: frames.iter().map(|(_, sp, _)| sp.clone()).collect(),
        };
        check_join(hull, &vehicle, &l).unwrap();
        uc_rules::landing::section::check(hull, &vehicle, &l).unwrap();
        assert!(l.gears.iter().all(|g| g.spring.is_some()), "{hull}: no springless gear on the route");
        assert_eq!((l.null_slots, l.command_module), (0, false), "{hull}: no null slot, no command module on the route");
        let rec_gears: Vec<&J> = record["gears"].as_array().unwrap().iter().filter(|g| !g.is_null()).collect();
        // C leaves bit for bit.
        assert_eq!(l.altitude_to_extra_gears.0, f(&record["altitudeToExtraGears"]).to_bits());
        assert_eq!(l.allow_reverse_docking_request, record["allowReverseDockingRequest"].as_bool().unwrap());
        for ((g, (bone, support, m)), r) in l.gears.iter().zip(&frames).zip(&rec_gears) {
            let sp = g.spring.as_ref().unwrap();
            let rs = &r["spring"];
            assert_eq!((&g.bone, &g.support, bone), (&r["bone"].as_str().unwrap().to_owned(), &support.id, &support.id));
            assert_eq!(g.mass.0, f(&r["mass"]).to_bits());
            let raw = [f(&rs["lengthMin"]), f(&rs["lengthTarget"]), f(&rs["lengthMax"])];
            assert_eq!(sp.raw_lengths.map(|b| b.0), raw.map(f32::to_bits));
            assert_eq!(sanitise(raw), raw, "{hull} {bone}: no target is sanitised on the route");
            // U leaves: F2's conversion (integers) after the sanitation.
            assert_eq!(sp.lengths_mm, sanitise(raw).map(|x| fixed(x, 3)), "{hull} {bone}");
            for (got, key) in [(sp.stiffness, "stiffness"), (sp.damping, "damping")] {
                assert_eq!(got.0, f(&rs[key]).to_bits(), "{hull} {bone} {key}");
            }
            let v3 = |k: &str| [f(&rs[k]["x"]), f(&rs[k]["y"]), f(&rs[k]["z"])];
            assert_eq!(sp.offset.map(|b| b.0), v3("offset").map(f32::to_bits));
            assert_eq!(sp.rotational_offset.map(|b| b.0), v3("rotationalOffset").map(f32::to_bits));
            assert_eq!((sp.spring_bone.as_str(), sp.follow_bone_animation), (rs["springBone"].as_str().unwrap(), rs["followBoneAnimation"].as_bool().unwrap()));
            // The support point re-derived from the sanitised target in its helper frame.
            let m = DMat4::from_cols_array(m);
            let off = v3("offset").map(f64::from);
            let rot = v3("rotationalOffset").map(|d| f64::from(d).to_radians());
            let r = DQuat::from_euler(glam::EulerRot::ZYX, rot[2], rot[1], rot[0]);
            let local = DVec3::from_array(off) + r * (-DVec3::Z * f64::from(sanitise(raw)[1]));
            let p = (m.transform_point3(local) * 1000.0).round();
            assert_eq!(support.point, [p.x as i32, p.y as i32, p.z as i32], "{hull} {bone}: the point from the sanitised target");
            let axis = m.transform_vector3(r * -DVec3::Z).normalize();
            let angle = axis.dot(-DVec3::Z).clamp(-1.0, 1.0).acos().to_degrees();
            println!(
                "{hull} {bone}: point {:?} mm, lengths {:?} mm (band {}), axis ({:.6}, {:.6}, {:.6}), {angle:.4}° from −Z",
                support.point,
                sp.lengths_mm,
                sp.lengths_mm[2] - sp.lengths_mm[1],
                axis.x,
                axis.y,
                axis.z
            );
            if let Some(old) = pre.get(hull) {
                let was = old.supports.iter().find(|s| s.id == support.id).unwrap_or_else(|| panic!("{hull} {bone} before PR 1"));
                assert_eq!(was.point, support.point, "{hull} {bone}: unchanged from before PR 1");
            }
        }
        // The writer's own pack for the prepared ships, named as prep names it (the bare class name): its landing section
        // is this one, after its quantum section and before its interior, and its supports the ones re-derived above.
        // (The Gladius is no prepared ship: WP-F8's interior writer refuses its pilot seat's records.)
        if hull != "AEGS_Gladius" {
            let written = scviewer_core::sim_pack::export_pack(&s, hull).unwrap();
            let kinds: Vec<&str> = written.sections.iter().map(|x| x.body.kind().name()).collect();
            assert_eq!(kinds, ["vehicle", "flight", "quantum", "landing", "interior"], "{hull}");
            assert_eq!(written.sections[3].body, uc_pack::Body::Landing(l.clone()), "{hull}");
            assert_eq!(written.sections[0].body.contact().unwrap().supports, vehicle.supports, "{hull}");
        }
        let bundle = uc_pack::Bundle::single(hull, uc_pack::Body::Landing(l));
        let bytes = bundle.encode().unwrap();
        std::fs::write(out.join(format!("landing-{hull}.pack")), &bytes).unwrap();
        println!("{hull}: {}", bundle.summary().unwrap());
    }
    println!("pre-PR-1 packs compared: {}", pre.len());

    // ---- §2's fixtures: the 300i's null slot, the Avenger's and the MOLE's repeated bones ----
    let named = |part: &str| -> Landing {
        let r = records
            .iter()
            .find(|r| r["__record_name"].as_str().unwrap().to_ascii_lowercase().contains(&part.to_ascii_lowercase()))
            .unwrap_or_else(|| panic!("a {part} record"));
        from_record(Some(r), part).unwrap()
    };
    let l300 = named("ORIG_300i_LandingSystem");
    assert_eq!((l300.n(), l300.null_slots), (3, 1));
    // Their vehicle sections: three supports for the 300i, the repeated names joined by ordinal, each entry's support
    // its support's id (the writer's own join check and the rules' admission).
    for (hull, system) in [("ORIG_300i", "ORIG_300i_LandingSystem"), ("AEGS_Avenger_Titan", "Avenger"), ("ARGO_MOLE", "MOLE")] {
        let l = named(system);
        let frames = scviewer_core::sim_pack::support_frames(&s, &format!("EntityClassDefinition.{hull}")).unwrap();
        let supports: Vec<uc_pack::Support> = frames.into_iter().map(|(_, sp, _)| sp).collect();
        let vehicle = uc_pack::Pack { frame: hull.into(), objects: vec![], apertures: vec![], poses: vec![], supports };
        check_join(hull, &vehicle, &l).unwrap();
        uc_rules::landing::section::check(hull, &vehicle, &l).unwrap();
        println!("{hull}: {} supports joined by ordinal, null slots {}", vehicle.supports.len(), l.null_slots);
    }
    for part in ["Avenger", "MOLE"] {
        let l = named(part);
        let bones: Vec<&str> = l.sprung().map(|(g, _)| g.bone.as_str()).collect();
        let distinct: BTreeSet<&str> = bones.iter().copied().collect();
        println!("{part}: {} sprung gears, bones {bones:?}", l.n());
        assert!(distinct.len() < bones.len(), "{part}: a bone name repeats within the record");
        assert_eq!(l.sprung().map(|(g, _)| g.support.as_str()).collect::<Vec<_>>(), bones, "joined by ordinal");
    }
}
