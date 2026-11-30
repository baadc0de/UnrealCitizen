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
    let mut pack =
        sim_pack::from_files(include_bytes!("fixtures/room.json"), |_| Ok(glb.as_slice())).unwrap();
    let outside = dir.path().join("elsewhere/room.ucpack");
    assert!(sim_pack::publish(&outside, &cache, &pack).is_err());
    assert!(!outside.parent().unwrap().exists());
    let path = cache.join("room.ucpack");
    let (digest, _) = sim_pack::publish(&path, &cache, &pack).unwrap();
    pack.frame.clear();
    assert!(sim_pack::publish(&path, &cache, &pack).is_err());
    assert_eq!(
        uc_pack::Pack::decode(&std::fs::read(path).unwrap())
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
        let pack = sim_pack::export(&session, scenario[key].as_str().unwrap()).unwrap();
        let bytes = pack.encode().unwrap();
        std::fs::write(out.join(file), &bytes).unwrap();
        let (pack, digest) = uc_pack::Pack::decode(&bytes).unwrap();
        assert!(!pack.objects.is_empty());
        println!("{file} {} bytes {} {}", bytes.len(), digest, pack.summary());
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
        let report = uc_conformance::contact::report(&pack, digest).unwrap();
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
    // N6b: the prepared ship rests on its gear (Deploy's last keys); the pack carried only the rest pose.
    let glb = synthetic_glb(include_str!("fixtures/box.gltf.json"));
    let pack = sim_pack::from_files(include_bytes!("fixtures/gear.json"), |path| match path {
        "box.glb" => Ok(&glb),
        "move.json" => Ok(include_bytes!("fixtures/move.json")),
        _ => anyhow::bail!("unexpected fixture path {path}"),
    })
    .unwrap();
    assert_eq!(pack.apertures.len(), 1);
    assert_eq!(pack.apertures[0].id, "lander/landing_gear");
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
