//! The WP-F3 PR 1 archive gate (ignored; run at prep against the installed LIVE archive):
//! `cargo test -p scviewer-core --test world_pack -- --ignored --nocapture`.
//!
//! Every expected value is converted here, independently of the extractor, from N3's decimals
//! (`docs/pu/data-inventory.md` M1–M5; `out/f3/investigation.md` §1, §6–§8): decimal text to micrometres by digit
//! arithmetic, `K` as the permutation (x, y, z) → (y, x, z), quaternions (w, x, y, z) → F4's (−y, −x, −z, w).
use scviewer_core::{sim_pack, world_pack};
use std::path::Path;
use uc_pack::world::{FrameKind, Provenance, World, path_id};
use uc_pack::{Body, Bundle, PoseKind, Section};
use uc_rules::content::{Content, Requirements, bundle_frames};
use uc_rules::flight::Quat;

/// Decimal text to an integer at 10^`places`, rounded half away from zero by the first dropped digit.
fn fixed(text: &str, places: usize) -> i64 {
    let (neg, body) = match text.strip_prefix('-') {
        Some(b) => (true, b),
        None => (false, text),
    };
    assert!(!body.contains(['e', 'E']), "the M decimals carry no exponent: {text}");
    let (int, frac) = body.split_once('.').unwrap_or((body, ""));
    let mut digits = String::from(int);
    let padded = format!("{frac:0<width$}", width = places + 1);
    digits.push_str(&padded[..places]);
    let mut v: i64 = digits.parse().unwrap();
    if padded.as_bytes()[places] >= b'5' {
        v += 1;
    }
    if neg { -v } else { v }
}
fn triple(text: &str, places: usize) -> [i64; 3] {
    let v: Vec<i64> = text.split(',').map(|s| fixed(s, places)).collect();
    [v[1], v[0], v[2]] // K
}
fn quat(text: &str) -> Quat {
    let c: Vec<f64> = text.split(',').map(|s| s.parse().unwrap()).collect();
    Quat::normalise([-c[2], -c[1], -c[3], c[0]]).unwrap()
}

#[test]
#[ignore = "reads the installed LIVE archive and writes game-derived packs under out/"]
fn live_phase1_world() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let session = scviewer_core::Session::open(None, Some(&root.join("cache"))).unwrap();
    let route =
        world_pack::Route::parse(&std::fs::read_to_string(root.join("game/Config/World/phase1-route.json")).unwrap())
            .unwrap();
    let started = std::time::Instant::now();
    let pack = world_pack::export_world(&session, &route, true).unwrap();
    println!("extracted in {:.1} s", started.elapsed().as_secs_f64());
    let Body::World(w) = &pack.sections[0].body else { panic!("not a world section") };
    assert_eq!(pack.sections[0].id, "phase1");
    assert_eq!(pack.sections[0].schema, 3, "WP-F6 §3.1: the writer writes world schema 3");
    print_world(w);

    // ---- Placements against M1–M3 (and the interiors' chains, investigation §6) ----
    let frame = |names: &[&str]| -> usize {
        w.frames
            .iter()
            .position(|f| f.path.iter().skip(1).map(|s| s.name.as_str()).eq(names.iter().copied()))
            .unwrap_or_else(|| panic!("no frame {names:?}"))
    };
    let star = frame(&["OOC_Stanton"]);
    let hurston = frame(&["OOC_Stanton", "OOC_Stanton_1_Hurston"]);
    let city = frame(&["OOC_Stanton", "OOC_Stanton_1_Hurston", "ObjectContainer_Lorville_City"]);
    let xl = frame(&[
        "OOC_Stanton",
        "OOC_Stanton_1_Hurston",
        "ObjectContainer_Lorville_City",
        "lorville_sp_ext",
        "4b02b14a-dfae-b58f-c25f-701fde9b74b1",
    ]);
    let l1 = frame(&["OOC_Stanton", "OOC_Stanton1_L1"]);
    let gg = frame(&["OOC_Stanton", "OOC_Stanton1_L1", "LOC_RR_S1_L1"]);
    let gg_hangar = frame(&["OOC_Stanton", "OOC_Stanton1_L1", "LOC_RR_S1_L1", "44f4f4af-5187-b4e5-1803-d07493c99cbe"]);
    assert_eq!(w.frames.len(), 8);
    assert_eq!(w.frames[0].kind, FrameKind::System);
    assert_eq!(w.frames[0].path[0].name, "stantonsystem");
    let um = |p: &str| triple(p, 6);
    let check = |i: usize, parent: usize, t: [i64; 3], q: Quat| {
        let f = &w.frames[i];
        assert_eq!(f.parent, Some(parent as u32), "{}", path_id(&f.path));
        assert_eq!(f.translation_um, t, "{}", path_id(&f.path));
        assert_eq!(Quat(f.orientation), q, "{}", path_id(&f.path));
    };
    check(star, 0, um("0,0,0"), quat("1,0,0,0")); // M1
    check(hurston, star, um("12850457093,0,0"), quat("1,0,0,0")); // M1
    check(l1, star, um("11565411328,0,0"), quat("1,0,0,0")); // M1
    check(
        gg,
        l1,
        um("-3998772.246343,-262923.203070,-484614.272233"), // M2, six decimals as N3 gives them
        quat("0.96340883,0.12298997,-0.15411597,-0.18156298"),
    );
    assert_eq!(w.frames[gg].translation_um, [-262_923_203_070, -3_998_772_246_343, -484_614_272_233]);
    check(
        city,
        hurston,
        um("-328989.165269,-752434.615701,572120.273853"), // M3
        quat("0.63022727,0.17366207,-0.43397915,0.61993325"),
    );
    // City ← lorville_sp_ext (identity rotation, exact) ← gateway -000: the translations add exactly.
    let sp_ext = triple("-7167.4588388972334,704.47257491329219,192.00058927270584", 6);
    let gw = triple("-808.00863416554512,-823.99837670644422,-4.313102352200076", 6);
    check(xl, city, [0, 1, 2].map(|i| sp_ext[i] + gw[i]), quat("0,0,0,1"));
    check(
        gg_hangar,
        gg,
        um("1714.8656193061088,2054.9585196432181,-105"),
        quat("0.92387897,0,0,0.38268477"),
    );
    // Every content orientation is canonical, as Content::new will require.
    assert!(w.frames.iter().all(|f| Quat(f.orientation).is_canonical()));

    // ---- Links ----
    use Provenance::{Declared, Sourced};
    assert_eq!(w.frames[xl].link.factors, [Sourced, Sourced, Declared]);
    assert_eq!(w.frames[gg_hangar].link.factors, [Sourced, Declared]);
    for i in [star, hurston, city, l1, gg] {
        assert_eq!(w.frames[i].link.factors, [Sourced]);
    }
    assert!(w.notes[w.frames[xl].link.note as usize].contains("pending the owner's choice"));

    // ---- Kinds ----
    let kind = |i: usize| (w.frames[i].kind, w.frames[i].kind_provenance);
    assert_eq!(kind(star), (FrameKind::Star, Sourced));
    assert_eq!(kind(hurston), (FrameKind::Body, Sourced));
    assert_eq!(kind(city), (FrameKind::City, Sourced));
    assert_eq!(kind(l1), (FrameKind::LagrangePoint, Declared));
    assert_eq!(kind(gg), (FrameKind::Station, Declared));
    assert_eq!(kind(xl), (FrameKind::Interior, Sourced));
    assert_eq!(kind(gg_hangar), (FrameKind::Interior, Sourced));

    // ---- Grids ----
    use uc_pack::world::Extent;
    let g = w.frames[l1].grid.as_ref().unwrap();
    assert_eq!((&g.extent, g.inherit_gravity, g.gravity_um_s2), (&Extent::Sphere { radius_um: 41_000_000_000_000 }, true, [0; 3]));
    let g = w.frames[hurston].grid.as_ref().unwrap();
    assert_eq!((&g.extent, g.extent_provenance), (&Extent::Sphere { radius_um: 2_000_000_000_000 }, Declared));
    for i in [xl, gg_hangar] {
        let g = w.frames[i].grid.as_ref().unwrap();
        assert_eq!((&g.extent, g.extent_provenance, g.inherit_gravity), (&Extent::WholeFrame, Declared, false));
        assert_eq!(g.gravity_um_s2, [0, 0, -9_810_000]);
    }
    for i in [0, star, city, gg] {
        assert!(w.frames[i].grid.is_none(), "{}", path_id(&w.frames[i].path));
    }

    // ---- Hurston's body (M4, settled items) ----
    let b = &w.bodies[0];
    assert_eq!(b.frame as usize, hurston);
    assert_eq!(b.terrain_radius_um, 1_000_000_000_000);
    assert_eq!((b.rotation_period.si, b.rotation_period.provenance), (8_928_000, Sourced));
    assert_eq!((b.rotation_phase_at_epoch.si, b.rotation_phase_at_epoch.provenance), (0, Declared));
    // WP-F5 §3.2 and §4.2: the client's laws settle these units, so their provenance is Sourced.
    assert_eq!((b.surface_pressure.si, b.surface_pressure.provenance), (91_192, Sourced));
    assert_eq!((b.surface_gravity.si, b.surface_gravity.provenance), (-9_810_000, Sourced));
    assert_eq!((b.gravity_decay_altitude.si, b.gravity_decay_altitude.provenance), (10_000_000_000, Sourced));
    for v in [&b.surface_pressure, &b.surface_gravity, &b.gravity_decay_altitude] {
        assert!(w.notes[v.note as usize].contains("sourced"), "{}", w.notes[v.note as usize]);
    }
    assert_eq!(b.spin_axis, [0, 0, 1_000_000]);
    // World schema 2 (WP-F5 §4.3): AtmoHeight "80.0" km (its text kept), the state template's 323.15 K, and t from the class.
    let height = b.atmosphere_height.unwrap();
    assert_eq!((height.si, height.raw, height.provenance), (80_000_000_000, Some(uc_pack::world::Raw::Decimal { digits: 800, scale: 1 }), Sourced));
    let t_base = b.base_temperature.unwrap();
    assert_eq!((t_base.si, t_base.raw, t_base.provenance), (323_150, Some(uc_pack::world::Raw::F32 { bits: 323.15f32.to_bits() }), Sourced));
    let t = b.pressure_linear_falloff.unwrap();
    // (0 in game 4.10)
    assert_eq!((t.si, t.raw), (500_000, Some(uc_pack::world::Raw::F32 { bits: 0.5f32.to_bits() })));
    let source = &w.notes[t.note as usize];
    assert!(source.starts_with("EntityClassDefinition.ProceduralEntity (091a3431-4336-4724-b520-ea422ddb3382)"), "{source}");
    println!("WP-F5 PressureLinearFalloffInterpolation = {} ppm from: {source}", t.si);
    // Humidity, five gases and the two optical heights stay recorded.
    assert_eq!(b.atmosphere.len(), 1 + 5 + 2);

    // ---- Destinations (M4 / investigation §8) ----
    let dest = |guid: &str| w.destinations.iter().find(|d| d.record_guid == guid).unwrap();
    let m = 1_000_000i64;
    let lorville = dest("f1759f46-e3c0-4dc1-94bc-c94488b58913");
    assert_eq!(lorville.frame as usize, city);
    assert_eq!(
        [lorville.adoption_radius_um, lorville.arrival_radius_um, lorville.obstruction_radius_um, lorville.detection_offset_um],
        [0, 20_000 * m, 0, 10_000 * m]
    );
    assert_eq!((lorville.marker_um, lorville.marker_provenance), ([0; 3], Declared));
    let h = dest("551af60b-7727-4936-acc7-763d25d7a1de");
    assert_eq!(
        [h.adoption_radius_um, h.arrival_radius_um, h.obstruction_radius_um, h.detection_offset_um],
        [128_354_896 * m, 1_050_000 * m, 1_008_900 * m, 10_000 * m]
    );
    assert_eq!((h.frame as usize, h.marker_provenance), (hurston, Sourced));
    let gd = dest("689ff011-e2e9-4f6e-b5a3-7cea4bbc86c7");
    assert_eq!(
        [gd.adoption_radius_um, gd.arrival_radius_um, gd.obstruction_radius_um, gd.detection_offset_um],
        [25_000 * m, 24_000 * m, 8_000 * m, 10_000 * m]
    );
    assert_eq!((gd.frame as usize, gd.marker_provenance), (gg, Sourced));
    // ---- World schema 3 (WP-F6 §3.1): each destination's onParentSurface, its map type's field as authored ----
    // Read here independently: the StarMapObject's `type`, then that StarMapObjectType's `onParentSurface`.
    for (name, d) in [("Lorville", lorville), ("Hurston", h), ("Green Glade", gd)] {
        let ty = session.datacore_record(&d.record_guid).unwrap()["type"].as_str().unwrap().to_owned();
        let map_type = session.datacore_record(&ty).unwrap();
        let authored = map_type["onParentSurface"].as_bool().unwrap();
        let flag = d.on_parent_surface.expect("a schema-3 destination holds its flag");
        assert_eq!(flag.value, authored, "{name}");
        let note = &w.notes[flag.note as usize];
        assert!(note.contains(&ty) && note.contains("onParentSurface"), "{name}: {note}");
        println!(
            "WP-F6 {name} {} on_parent_surface {} (map type {} {ty}: onParentSurface {authored})",
            d.record,
            flag.value,
            map_type["__record_name"].as_str().unwrap_or_default()
        );
    }
    // The surface destination is the city, not the body or the station (refusal 11, WP-F6 §6.1).
    let flags = [lorville, h, gd].map(|d| d.on_parent_surface.unwrap().value);
    assert_eq!(flags, [true, false, false]);

    // ---- The environment sections: the station's, and the two interiors' (each frame binding one must find it) ----
    let mut sections: Vec<Section> = pack.sections.clone();
    for f in &w.frames {
        if let Some(env) = &f.environment {
            let started = std::time::Instant::now();
            sections.push(sim_pack::export(&session, env).unwrap());
            println!("environment {env} in {:.1} s", started.elapsed().as_secs_f64());
        }
    }
    let bundle = Bundle { sections };

    // ---- The M5 gate: Green Glade's gate pad through the world frame and the station's environment ----
    let l = &w.landing_areas[0];
    assert_eq!(l.frame as usize, gg);
    assert_eq!(l.guid, "46d590e9-f0bf-7437-7d9d-5db8525235b6");
    assert_eq!(l.mount, "interior/0:rs_ext_hur-l1");
    assert_eq!(w.frames[gg].environment.as_deref(), Some(l.environment.as_str()));
    let env = bundle
        .sections
        .iter()
        .find_map(|s| match &s.body {
            Body::Environment(p) if s.id == l.environment => Some(p),
            _ => None,
        })
        .unwrap();
    let pads: Vec<_> = env.poses.iter().filter(|p| p.id == l.pad).collect();
    assert_eq!(pads.len(), 1, "{}", l.pad);
    let pad = pads[0];
    assert_eq!(pad.kind, PoseKind::Pad);
    // M5 Pos (1,106.442174, 20.443935, −35.999999) m and Rotate (−0.087156564, 0, 0, 0.9961946), in the writer's
    // quantisation: millimetres, half away from zero; basis columns in ppm.
    let origin = triple("1106.4421741624922,20.443935270711986,-35.999999000000003", 3);
    assert_eq!(origin, [20_444, 1_106_442, -36_000]);
    assert_eq!(pad.initial.origin, origin.map(|v| v as i32));
    let q: Vec<f64> = "-0.087156564,0,0,0.9961946".split(',').map(|s| s.parse().unwrap()).collect();
    let pq = [-q[2], -q[1], -q[3], q[0]];
    let n = pq.iter().map(|c| c * c).sum::<f64>().sqrt();
    let [x, y, z, ww] = pq.map(|c| c / n);
    let r = [
        [1. - 2. * (y * y + z * z), 2. * (x * y - ww * z), 2. * (x * z + ww * y)],
        [2. * (x * y + ww * z), 1. - 2. * (x * x + z * z), 2. * (y * z - ww * x)],
        [2. * (x * z - ww * y), 2. * (y * z + ww * x), 1. - 2. * (x * x + y * y)],
    ];
    let axes: [[i32; 3]; 3] = std::array::from_fn(|col| std::array::from_fn(|row| (r[row][col] * 1e6).round() as i32));
    println!("M5 pad origin mm {origin:?} axes ppm {axes:?}");
    assert_eq!(pad.initial.axes, axes);
    assert_eq!(pad.dimensions_mm, Some([88_000, 58_000, 32_000])); // M5 dimensions x=58 y=88 z=32 m, through K
    assert_eq!(l.pad, format!("{}/{}", l.mount, l.guid));
    // All three landing areas (investigation §7): each pad exists once as a Pad pose in its frame's environment,
    // with its docking class from the mount's landingarea.xml.
    assert_eq!(w.landing_areas.len(), 3);
    for (guid, frame, mount, class) in [
        ("46d590e9-f0bf-7437-7d9d-5db8525235b6", gg, "interior/0:rs_ext_hur-l1", 4),
        ("49ea16e7-82ef-cbb7-ef8d-e8e70507e488", xl, "interior/1:hangar_xltop_001", 6),
        ("4cb68bf3-6880-25e8-97ab-1cdc2d3404bf", gg_hangar, "interior/3:hangar_lrgfrnt_001", 5),
    ] {
        let a = w.landing_areas.iter().find(|a| a.guid == guid).unwrap();
        assert_eq!((a.frame as usize, a.mount.as_str()), (frame, mount));
        assert_eq!(w.frames[frame].environment.as_deref(), Some(a.environment.as_str()));
        let env = bundle
            .sections
            .iter()
            .find_map(|s| match &s.body {
                Body::Environment(p) if s.id == a.environment => Some(p),
                _ => None,
            })
            .unwrap();
        let poses: Vec<_> = env.poses.iter().filter(|p| p.id == a.pad).collect();
        assert_eq!(poses.len(), 1, "{}", a.pad);
        assert_eq!(poses[0].kind, PoseKind::Pad);
        let c = a.docking.iter().find(|d| d.path.ends_with("/@shipDockingClass")).unwrap();
        assert_eq!(c.raw, uc_pack::world::Raw::Decimal { digits: class, scale: 0 }, "{guid}");
        println!("landing area {} in {}: Pad pose, shipDockingClass {class}", a.pad, a.environment);
    }
    // The pad in L1 through the world frame: t + R·pad agrees with the f64 composition of M2 and M5
    // (investigation §9: Cry (−3,997,772.636824, −263,327.229907, −484,362.336995) m) within the pad's millimetre.
    let f = &w.frames[gg];
    let local = pad.initial.origin.map(|v| i128::from(v) * 1000);
    let rotated = Quat(f.orientation).matrix().rotate(local);
    let in_l1: Vec<i128> = (0..3).map(|i| i128::from(f.translation_um[i]) + rotated[i]).collect();
    let expected = [-263_327_229_907i128, -3_997_772_636_824, -484_362_336_995];
    for i in 0..3 {
        assert!((in_l1[i] - expected[i]).abs() <= 1_000, "{in_l1:?} vs {expected:?}");
    }
    println!("M5 pad in L1 µm {in_l1:?} (f64 composition {expected:?})");

    // ---- The rules consume the bundle ----
    let frames = bundle_frames(&bundle).unwrap();
    assert_eq!(frames.len(), 8);
    // (The exported environments have no interior section, which the rules require of each.)
    let bundle = uc_rules::interior::with_inert_interiors(bundle);
    let encoded = bundle.encode().unwrap();
    let (decoded, digest) = Bundle::decode(&encoded).unwrap();
    assert_eq!(decoded, bundle);
    assert_eq!(frames.len(), 8);
    let content = Content::new(decoded, *digest.as_bytes(), &Requirements::rules()).unwrap();
    assert_eq!(content.frames(), frames.as_slice());
    // Hurston's terrain is found by its content frame (world frame k is content frame k + 1).
    let t = content.terrain(hurston as u32 + 1).expect("Hurston's terrain section");
    assert_eq!(t.body, w.frames[hurston].path);
    assert!(content.terrain(city as u32 + 1).is_none());
    println!("content: {} frames, {} environments, digest {digest}", content.frames().len(), content.environments().len());
    std::fs::create_dir_all(root.join("out/f3")).unwrap();
    std::fs::write(root.join("out/f3/phase1-bundle.pack"), &encoded).unwrap();
    println!("{}", bundle.summary().unwrap());
}

/// WP-F3 PR 2's archive test: N7's two control sets, reconstructed here from the archive independently of the
/// extractor (the body's own ALE JSON and manifest), sampled through the `terrain` section alone.
#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_hurston_terrain_reproduces_n7() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let session = scviewer_core::Session::open(None, Some(&root.join("cache"))).unwrap();
    let route =
        world_pack::Route::parse(&std::fs::read_to_string(root.join("game/Config/World/phase1-route.json")).unwrap())
            .unwrap();
    let started = std::time::Instant::now();
    let pack = world_pack::export_world(&session, &route, true).unwrap();
    println!("extracted with terrain in {:.1} s", started.elapsed().as_secs_f64());
    let terrains: Vec<&uc_pack::Terrain> = pack
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            Body::Terrain(t) => Some(t),
            _ => None,
        })
        .collect();
    let [t] = terrains.as_slice() else { panic!("one terrain section") };
    assert_eq!(path_id(&t.body), "c13:stantonsystem@0;c11:OOC_Stanton@0;c21:OOC_Stanton_1_Hurston@0;");
    assert_eq!((t.width, t.height), (1024, 1024));
    assert_eq!((t.negative_offset.si, t.scale_h.si), (250_000, 4_096_000_000));
    assert_eq!((t.negative_offset.provenance, t.scale_h.provenance, t.projection_provenance), (Provenance::Declared, Provenance::Declared, Provenance::Declared));
    println!("{}", pack.summary().unwrap().lines().last().unwrap());
    // The section round-trips through the codec.
    let (decoded, _) = Bundle::decode(&pack.encode().unwrap()).unwrap();
    assert_eq!(decoded, pack);

    // ---- The independent reads: the body socpak's ALE JSON chunk and its manifest ----
    let socpak = session.p4k_read("Data/ObjectContainers/PU/system/stanton/stanton1.socpak").unwrap();
    let zip = starbreaker_p4k::P4kArchive::from_bytes(&socpak).unwrap();
    let member = |name: &str| {
        let e = zip.entries().iter().find(|e| e.name.replace('\\', "/").eq_ignore_ascii_case(name)).unwrap();
        zip.read(e).unwrap()
    };
    let ale_bytes = member("stanton1.ale");
    let starbreaker_chunks::ChunkFile::CrCh(chunks) = starbreaker_chunks::ChunkFile::from_bytes(&ale_bytes).unwrap() else {
        panic!("the ALE is a CrCh file")
    };
    let ale: serde_json::Value = chunks
        .chunks()
        .iter()
        .find_map(|c| {
            let text = std::str::from_utf8(chunks.chunk_data(c)).ok()?.trim_start_matches('\u{feff}').trim_end_matches('\0');
            text.trim_start().starts_with('{').then(|| serde_json::from_str(text).unwrap())
        })
        .unwrap();
    let data = &ale["data"];
    let radius = data["General"]["tSphere"]["fPlanetTerrainRadius"].as_f64().unwrap();
    let manifest_text = String::from_utf8(member("stanton1.xml")).unwrap();
    let manifest = roxmltree::Document::parse(manifest_text.trim_start_matches('\u{feff}')).unwrap();

    // Sample a Cry body-frame position through the section: the pack direction is K of it.
    let height_m = |cry: [f64; 3]| -> f64 {
        let (_, um) = uc_rules::terrain::sample(t, [cry[1], cry[0], cry[2]]).expect("a sample");
        um as f64 / 1e6
    };
    let springs: Vec<(f64, f64)> = data["riverParams"]["data"]
        .as_array()
        .unwrap()
        .iter()
        .map(|r| {
            let node = &r["value"]["nodes"][0];
            let p: Vec<f64> = node["position"].as_array().unwrap().iter().map(|v| v.as_f64().unwrap()).collect();
            (height_m([p[0], p[1], p[2]]), node["height"].as_f64().unwrap())
        })
        .collect();
    let root_el = manifest.root_element();
    let places: Vec<(f64, f64)> = root_el
        .children()
        .filter(|n| n.has_tag_name("ChildObjectContainers"))
        .flat_map(|c| c.children().filter(|n| n.has_tag_name("Child")))
        .filter(|n| n.attribute("class") == Some("RastarLocationEntity"))
        .map(|n| {
            let p: Vec<f64> = n.attribute("pos").unwrap().split(',').map(|v| v.trim().parse().unwrap()).collect();
            (height_m([p[0], p[1], p[2]]), (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]).sqrt() - radius)
        })
        .collect();
    let stats = |pairs: &[(f64, f64)]| -> (usize, f64, f64) {
        let n = pairs.len() as f64;
        let (a, b) = (pairs.iter().map(|p| p.0).sum::<f64>() / n, pairs.iter().map(|p| p.1).sum::<f64>() / n);
        let (mut xx, mut yy, mut xy, mut ss) = (0.0, 0.0, 0.0, 0.0);
        for &(x, y) in pairs {
            xx += (x - a) * (x - a);
            yy += (y - b) * (y - b);
            xy += (x - a) * (y - b);
            ss += (x - y) * (x - y);
        }
        (pairs.len(), xy / (xx * yy).sqrt(), (ss / n).sqrt())
    };
    let (n1, r1, rms1) = stats(&springs);
    let (n2, r2, rms2) = stats(&places);
    println!("springs n={n1} r={r1:.6} RMS={rms1:.4} m; placements n={n2} r={r2:.6} RMS={rms2:.4} m");
    // N7 (docs/pu/planet-data.md): 19 springs, r 0.9631, RMS 219.09 m; 173 placements, r 0.9793, RMS 145.91 m. Game 5.0 has five
    // placements more: 178, r 0.9789, RMS 148.49 m.
    assert_eq!((n1, n2), (19, 178));
    assert_eq!(((r1 * 1e4).round(), (r2 * 1e4).round()), (9631.0, 9789.0));
    assert_eq!(((rms1 * 100.0).round(), (rms2 * 100.0).round()), (21909.0, 14849.0));
    // Lorville's pivot selects N7's centre texel, sample 30,245 (866.34 m).
    let lorville = [-328_989.165_269, -752_434.615_701, 572_120.273_853];
    let (col, row) = uc_rules::terrain::texel(t.width, t.height, [lorville[1], lorville[0], lorville[2]]).unwrap();
    assert_eq!((col, row), (700, 313));
    assert_eq!(uc_rules::terrain::sample(t, [lorville[1], lorville[0], lorville[2]]).unwrap(), (30_245, 866_341_344));
}

fn print_world(w: &World) {
    let p = |v: Provenance| match v {
        Provenance::Sourced => "Sourced",
        Provenance::Declared => "Declared",
    };
    for (i, f) in w.frames.iter().enumerate() {
        println!(
            "frame {i} {:?} ({}) parent {:?} t_um {:?} q {:?} link {:?} env {:?}",
            f.kind,
            p(f.kind_provenance),
            f.parent,
            f.translation_um,
            f.orientation,
            f.link.factors.iter().map(|&v| p(v)).collect::<Vec<_>>(),
            f.environment
        );
        println!("    path {}", path_id(&f.path));
        println!("    link note: {}", w.notes[f.link.note as usize]);
        if let Some(g) = &f.grid {
            println!("    grid {:?} ({}) gravity {:?} inherit {}: {}", g.extent, p(g.extent_provenance), g.gravity_um_s2, g.inherit_gravity, w.notes[g.note as usize]);
        }
    }
    for b in &w.bodies {
        for (name, v) in [
            ("rotation_period", &b.rotation_period),
            ("rotation_phase_at_epoch", &b.rotation_phase_at_epoch),
            ("surface_pressure", &b.surface_pressure),
            ("surface_gravity", &b.surface_gravity),
            ("gravity_decay_altitude", &b.gravity_decay_altitude),
        ] {
            println!("body {} {name}: si {} {:?} raw {:?} ({}): {}", b.frame, v.si, v.model, v.raw, p(v.provenance), w.notes[v.note as usize]);
        }
        println!("body {} terrain_radius_um {} spin_axis {:?}", b.frame, b.terrain_radius_um, b.spin_axis);
        for r in &b.atmosphere {
            println!("    recorded {}: {:?}", r.path, r.raw);
        }
    }
    for l in &w.landing_areas {
        println!("landing area frame {} pad {} ({} docking fields)", l.frame, l.pad, l.docking.len());
    }
    for d in &w.destinations {
        println!(
            "destination {} frame {} marker {:?} ({}) radii {:?} on_parent_surface {:?}: {}",
            d.record,
            d.frame,
            d.marker_um,
            p(d.marker_provenance),
            [d.adoption_radius_um, d.arrival_radius_um, d.obstruction_radius_um, d.detection_offset_um],
            d.on_parent_surface.map(|f| f.value),
            w.notes[d.note as usize]
        );
    }
}
