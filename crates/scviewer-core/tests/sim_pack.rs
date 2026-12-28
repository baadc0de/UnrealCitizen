//! Exercise a generated GLB in a synthetic decomposed package and the two live exports.
use scviewer_core::sim_pack;
use std::path::Path;
fn synthetic_glb(gltf: &str) -> Vec<u8> {
    let mut json = gltf.as_bytes().to_vec();
    while json.len() % 4 != 0 {
        json.push(b' ');
    }
    let mut glb = b"glTF".to_vec();
    for n in [2, 20 + json.len() as u32, json.len() as u32, 0x4e4f534a] {
        glb.extend(n.to_le_bytes());
    }
    glb.extend(json);
    glb
}
#[test]
fn animated_child_uses_the_helper_and_clip_endpoints() {
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(include_bytes!("fixtures/shutter.json"), |path| match path {
        "box.glb" => Ok(&glb),
        "move.json" => Ok(include_bytes!("fixtures/move.json")),
        _ => anyhow::bail!("unexpected fixture path {path}"),
    })
    .unwrap();
    assert_eq!(pack.apertures.len(), 1);
    let child = &pack.objects[1];
    assert_eq!(child.aperture, Some(0));
    let top = |faces: &Vec<uc_pack::Triangle>| faces.iter().flatten().map(|v| v[2]).max().unwrap();
    assert_eq!(top(&child.triangles), 5250);
    assert_eq!(top(child.open_triangles.as_ref().unwrap()), 6250);
}
#[test]
fn publish_restricts_output_and_keeps_previous_pack_on_error() {
    let dir = tempfile::tempdir().unwrap();
    let cache = dir.path().join("cache");
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let room =
        sim_pack::from_files(include_bytes!("fixtures/room.json"), |_| Ok(glb.as_slice())).unwrap();
    let mut pack = uc_pack::Bundle::single("room", uc_pack::Body::Environment(room));
    let outside = dir.path().join("elsewhere/room.ucpack");
    assert!(sim_pack::publish(&outside, &cache, &pack).is_err());
    assert!(!outside.parent().unwrap().exists());
    let path = cache.join("room.ucpack");
    let (digest, _) = sim_pack::publish(&path, &cache, &pack).unwrap();
    let uc_pack::Body::Environment(room) = &mut pack.sections[0].body else { unreachable!() };
    room.frame.clear();
    assert!(sim_pack::publish(&path, &cache, &pack).is_err());
    assert_eq!(
        uc_pack::Bundle::decode(&std::fs::read(path).unwrap())
            .unwrap()
            .1,
        digest
    );
}
#[test]
fn box_in_translated_node() {
    let scene = include_str!("fixtures/room.json");
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(scene.as_bytes(), |_| Ok(glb.as_slice())).unwrap();
    assert_eq!(pack.objects.len(), 1);
    assert_eq!(pack.objects[0].triangles.len(), 12);
    let top = pack.objects[0]
        .triangles
        .iter()
        .flatten()
        .map(|p| p[2])
        .max();
    assert_eq!(top, Some(2250));
}
#[test]
#[ignore = "reads the installed LIVE archive and writes game-derived packs under out/"]
fn live_c2_hangar() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let out = root.join("out/n6");
    std::fs::create_dir_all(&out).unwrap();
    let scenario: serde_json::Value = serde_json::from_slice(
        &std::fs::read(root.join("game/Config/Scenarios/c2_hangar.json")).unwrap(),
    )
    .unwrap();
    let session = scviewer_core::Session::open(None, Some(&out.join("cache"))).unwrap();
    for (key, file) in [
        ("vehicle", "c2.ucpack"),
        ("environment", "c2_hangar.ucpack"),
    ] {
        let section = sim_pack::export(&session, scenario[key].as_str().unwrap()).unwrap();
        let bytes = uc_pack::Bundle { sections: vec![section] }.encode().unwrap();
        std::fs::write(out.join(file), &bytes).unwrap();
        let (bundle, digest) = uc_pack::Bundle::decode(&bytes).unwrap();
        let kind = if key == "vehicle" { uc_pack::Kind::Vehicle } else { uc_pack::Kind::Environment };
        let (_, pack) = bundle.contact(kind).unwrap();
        assert!(!pack.objects.is_empty());
        println!("{file} {} bytes {} {}", bytes.len(), digest, bundle.summary().unwrap());
        if key == "vehicle" {
            assert!(
                pack.objects.iter().any(|o| o.layer == uc_pack::Layer::Hull)
                    && !pack.supports.is_empty()
            );
            assert!(pack.objects.iter().any(|o| {
                o.open_triangles
                    .as_ref()
                    .is_some_and(|open| *open != o.triangles)
            }));
            assert!(pack.poses.iter().any(|p| p.kind == uc_pack::PoseKind::Seat));
        } else {
            assert!(pack.poses.iter().any(|p| p.kind == uc_pack::PoseKind::Pad));
        }
        let report = uc_conformance::contact::report(pack, digest).unwrap();
        println!("{report}");
    }
    let report = uc_conformance::contact::pair(
        out.join("c2.ucpack").to_str().unwrap(),
        out.join("c2_hangar.ucpack").to_str().unwrap(),
    )
    .unwrap();
    println!("{report}");
}
#[test]
fn landing_gear_clip_is_an_aperture_that_starts_landed() {
    // N6b: the prepared ship rests on its gear as ASCVehicle::RestOnLandingGear presents it: every Landing_Gear clip that
    // carries Compress, merged by name as the importer merges clips, at its last keys. A Retract-only clip is not applied.
    // The sidecars carry the timing the importer requires to read a clip at all: the gear moves only the nodes its clips'
    // surviving tracks bind (WP-F8 PR 1, confirmation round, Astra finding 2).
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(include_bytes!("fixtures/gear.json"), |path| match path {
        "box.glb" => Ok(&glb),
        "gear_move.json" => Ok(include_bytes!("fixtures/gear_move.json")),
        "gear_drop.json" => Ok(include_bytes!("fixtures/gear_drop.json")),
        "gear_none.json" => Ok(include_bytes!("fixtures/gear_none.json")),
        _ => anyhow::bail!("unexpected fixture path {path}"),
    })
    .unwrap();
    assert_eq!(pack.apertures.len(), 1);
    assert_eq!(pack.apertures[0].id, "lander/Landing_Gear");
    assert_eq!(pack.apertures[0].open_tag.as_deref(), Some("Compress"));
    assert_eq!(pack.apertures[0].initial_open, Some(true));
    let hull = &pack.objects[0];
    assert_eq!(hull.layer, uc_pack::Layer::Hull);
    assert_eq!(hull.aperture, Some(0));
    let top = |faces: &Vec<uc_pack::Triangle>| faces.iter().flatten().map(|v| v[2]).max().unwrap();
    assert_eq!(
        top(hull.open_triangles.as_ref().unwrap()) - top(&hull.triangles),
        1000
    );
}
#[test]
fn a_door_clip_tagged_open_and_close_closes_at_its_first_keys() {
    // N6b (the Golem's weapon racks): one reversible clip carries both Open and Close; the game closes it by playing it
    // backwards to its first frame, so its last keys are never the closed pose.
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(include_bytes!("fixtures/rack.json"), |path| match path {
        "box.glb" => Ok(&glb),
        "move.json" => Ok(include_bytes!("fixtures/move.json")),
        _ => anyhow::bail!("unexpected fixture path {path}"),
    })
    .unwrap();
    let rack = &pack.objects[1];
    assert_eq!(rack.aperture, Some(0));
    let top = |faces: &Vec<uc_pack::Triangle>| faces.iter().flatten().map(|v| v[2]).max().unwrap();
    assert_eq!(top(&rack.triangles), 5250);
    assert_eq!(top(rack.open_triangles.as_ref().unwrap()), 6250);
}
#[test]
fn the_roots_own_door_clip_is_an_aperture_per_fragment() {
    // N6b (the Golem's entry door and component panels): a clip the root entity owns with an Open fragment is an
    // aperture `<root>/<fragment>`; a clip without Open (VTOL) is not.
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(include_bytes!("fixtures/hatch.json"), |path| match path {
        "box.glb" => Ok(&glb),
        "move.json" => Ok(include_bytes!("fixtures/move.json")),
        "drop.json" => Ok(include_bytes!("fixtures/drop.json")),
        _ => anyhow::bail!("unexpected fixture path {path}"),
    })
    .unwrap();
    assert_eq!(pack.apertures.len(), 1);
    assert_eq!(
        pack.apertures[0].id,
        "EntityClassDefinition.lander/top_hatch"
    );
    assert_eq!(pack.apertures[0].initial_open, None);
    let hull = &pack.objects[0];
    assert_eq!(hull.aperture, Some(0));
    let top = |faces: &Vec<uc_pack::Triangle>| faces.iter().flatten().map(|v| v[2]).max().unwrap();
    assert_eq!(
        top(hull.open_triangles.as_ref().unwrap()) - top(&hull.triangles),
        1000
    );
}
#[test]
fn an_empty_seat_rests_as_the_seat_runtime_presents_it() {
    // N6b (the Golem's pilot seat): a seat whose entrance does not skip deploying rests at its Retract clip's last keys.
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(include_bytes!("fixtures/seat.json"), |path| match path {
        "box.glb" => Ok(&glb),
        "move.json" => Ok(include_bytes!("fixtures/move.json")),
        _ => anyhow::bail!("unexpected fixture path {path}"),
    })
    .unwrap();
    let seat = &pack.objects[1];
    assert_eq!(seat.aperture, None);
    let top = |faces: &Vec<uc_pack::Triangle>| faces.iter().flatten().map(|v| v[2]).max().unwrap();
    assert_eq!(top(&seat.triangles), 6250);
}
fn seat_top(scene: &[u8]) -> i32 {
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(scene, |path| match path {
        "box.glb" => Ok(&glb),
        "move.json" => Ok(include_bytes!("fixtures/move.json")),
        "drop.json" => Ok(include_bytes!("fixtures/drop.json")),
        _ => anyhow::bail!("unexpected fixture path {path}"),
    })
    .unwrap();
    pack.objects[1]
        .triangles
        .iter()
        .flatten()
        .map(|v| v[2])
        .max()
        .unwrap()
}
#[test]
fn an_entry_that_skips_both_keeps_the_seat_at_bind() {
    let mut scene: serde_json::Value = serde_json::from_slice(include_bytes!("fixtures/seat.json")).unwrap();
    scene["children"][1]["seat_access"]["entrances"][0]["enter"]["skip_state"] = "SkipBoth".into();
    assert_eq!(seat_top(&serde_json::to_vec(&scene).unwrap()), 5250);
}
#[test]
fn an_empty_seat_plays_only_its_seatstate_fragment() {
    // Review r2: the seat runtime asks for the SeatState fragment. A clip of another fragment with the same tag (first
    // by name) and a SeatState option of weight zero are never the empty pose.
    assert_eq!(
        seat_top(include_bytes!("fixtures/seat_competing.json")),
        6250
    );
}
#[test]
fn an_empty_seat_retracted_by_playing_backwards_rests_at_the_first_keys() {
    // The runtime plays a fragment's animation at its speed: Retract as Deploy at speed -1 ends on the first frame.
    assert_eq!(seat_top(include_bytes!("fixtures/seat_reverse.json")), 5250);
}
