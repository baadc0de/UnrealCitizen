//! The WP-F10 §7 archive gate for the Hurston surface mesh (ignored; reads the installed LIVE archive):
//! `cargo test -p scviewer-core --test terrain_mesh -- --ignored --nocapture`.
//!
//! Lorville from the phase 1 route's world pack with its terrain (the world pack `world-pack --terrain` writes and the
//! scenario bundle carries): 33 × 33 vertices at `n` = 16; the centre vertex is texel (700, 313), 866.341344 m above
//! the 1,000 km reference sphere (its distance from the body centre recomputed from the frame-space vertex); the city
//! origin lies within one texel's footprint of it.
use scviewer_core::{terrain_mesh as tm, world_pack};
use std::path::Path;
use uc_pack::world::Segment;

#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_lorville_terrain_mesh() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let session = scviewer_core::Session::open(None, Some(&root.join("cache"))).unwrap();
    let route =
        world_pack::Route::parse(&std::fs::read_to_string(root.join("game/Config/World/phase1-route.json")).unwrap())
            .unwrap();
    let bundle = world_pack::export_world(&session, &route, true).unwrap();
    let frame =
        vec![Segment::container("OOC_Stanton"), Segment::container("OOC_Stanton_1_Hurston"), Segment::container("ObjectContainer_Lorville_City")];
    let started = std::time::Instant::now();
    let patch = tm::patch(&bundle, &frame, 16).unwrap();
    let bytes = tm::glb(&patch).unwrap();
    let i = &patch.info;
    println!("{i:#?}");
    println!("glb {} bytes {} in {:.3} s", bytes.len(), blake3::hash(&bytes).to_hex(), started.elapsed().as_secs_f64());
    assert_eq!(patch.positions_m.len(), 33 * 33);
    assert_eq!(patch.triangles.len(), 32 * 32 * 2);
    assert_eq!((i.width, i.height), (1024, 1024));
    assert_eq!(i.radius_um, 1_000_000_000_000);
    assert_eq!(i.centre, (700, 313));
    assert_eq!((i.centre_sample, i.centre_height_um), (30_245, 866_341_344));
    // The centre vertex is the middle one, and its distance from the body centre, recomputed, is R + h.
    assert_eq!(patch.positions_m[33 * 33 / 2], i.centre_vertex_m);
    let above = i.centre_distance_m - 1_000_000.0;
    println!("centre vertex {above:.6} m above the sphere");
    assert!((above - 866.341_344).abs() < 1e-6, "{above}");
    // The city origin is within one texel's footprint of the centre vertex: the great-circle distance between their
    // directions, on the sphere, at most half the texel's diagonal there.
    let o = i.frame_origin_body_m;
    let v = {
        let body = tm::link(tm::world_of(&bundle).unwrap(), i.body, i.frame).unwrap();
        body.point(i.centre_vertex_m.map(|c| c * 1e6)).map(|c| c / 1e6)
    };
    let norm = |p: [f64; 3]| (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]).sqrt();
    let cos = (o[0] * v[0] + o[1] * v[1] + o[2] * v[2]) / (norm(o) * norm(v));
    let arc_m = cos.clamp(-1.0, 1.0).acos() * 1_000_000.0;
    let lat = (o[2] / norm(o)).asin();
    let (ew, ns) = (std::f64::consts::TAU * 1_000_000.0 * lat.cos() / 1024.0, std::f64::consts::PI * 1_000_000.0 / 1024.0);
    let half_diagonal = 0.5 * ew.hypot(ns);
    println!(
        "city origin {:.3} m from the body centre ({:.3} m above the sphere); {arc_m:.1} m from the centre vertex along the sphere, the texel {ew:.1} m by {ns:.1} m (half diagonal {half_diagonal:.1} m)",
        norm(o),
        norm(o) - 1_000_000.0
    );
    assert!(arc_m <= half_diagonal, "{arc_m} m > {half_diagonal} m");
    assert_eq!(uc_rules::terrain::texel(1024, 1024, o), Some((700, 313)));
    // The patch edge at n = 16 is about 85 km: inside f32's ±200 km range at 1.6 cm (§7 "Precision").
    let extent = patch.positions_m.iter().map(|p| p.iter().fold(0.0f64, |m, c| m.max(c.abs()))).fold(0.0, f64::max);
    println!("largest coordinate {extent:.1} m");
    assert!(extent < 200_000.0);
}

/// Input identity (WP-F10 §8 PR 2; WP-F8 PR 1: inputs by `bundle_inputs`), on the prepared `phase1_route` (ignored: reads its game-derived packs, run after its
/// prep): its last vehicle pack with one object of its `vehicle` section removed, the bundle merged again from the recorded
/// inputs with it, gives a byte-identical glb. The two packs go to `out/f10pr2/vehicle-change/` for the editor's
/// `UnrealCitizen.Prepare.DeepRefusals`, which shows the old terrain stamp refused for its bundle digest.
#[test]
#[ignore = "reads the prepared phase1_route packs (game-derived) and writes out/f10pr2/vehicle-change"]
fn phase1_bundle_with_a_vehicle_section_changed() {
    use uc_pack::{Body, Bundle};
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let content = root.join("game/Content");
    let record: serde_json::Value =
        serde_json::from_str(&std::fs::read_to_string(content.join("SCPrepared/phase1_route.json")).unwrap()).unwrap();
    let mesh = scviewer_core::scenario_verify::definition_terrain_mesh(record["definition"].as_str().unwrap()).unwrap().expect("terrain_mesh");
    let read = |rel: &str| Bundle::decode(&std::fs::read(content.join(rel)).unwrap()).unwrap();
    // WP-F8 PR 1 (finding r10-12): the inputs in `scenario_verify::bundle_inputs` order ([world] + environments +
    // vehicles + actor), each pack found by its recorded digest; the changed vehicle chosen by its `vehicles[]` index.
    let parsed: scviewer_core::scenario_verify::Record = serde_json::from_value(record.clone()).unwrap();
    let mut by_digest = std::collections::BTreeMap::new();
    let world = parsed.world.as_ref().expect("phase1_route has a world");
    by_digest.insert(world.pack_digest.to_ascii_lowercase(), world.pack.clone());
    for e in &parsed.environments {
        by_digest.insert(e.pack_digest.to_ascii_lowercase(), e.pack.clone());
    }
    for v in &parsed.vehicles {
        by_digest.insert(v.pack_digest.to_ascii_lowercase(), v.pack.clone());
    }
    let actor = parsed.actor.as_ref().expect("every record has its actor pack");
    by_digest.insert(actor.pack_digest.to_ascii_lowercase(), actor.pack.clone());
    let order = scviewer_core::scenario_verify::bundle_inputs(&parsed);
    let mut inputs: Vec<Bundle> = order.iter().map(|d| read(&by_digest[d]).0).collect();
    let (bundle, digest) = read(record["bundle"]["pack"].as_str().unwrap());
    assert_eq!(digest.to_hex().as_str(), record["bundle"]["digest"].as_str().unwrap());
    // The changed vehicle: the last one (by its index among the vehicles, not the last input, which is the actor), one
    // object of its vehicle section removed.
    let last = parsed.vehicles.len() - 1;
    let input = 1 + parsed.environments.len() + last;
    let changed = &mut inputs[input];
    let section = changed.sections.iter_mut().find(|s| matches!(s.body, Body::Vehicle(_))).unwrap();
    let changed_id = section.id.clone();
    let Body::Vehicle(pack) = &mut section.body else { unreachable!() };
    assert!(pack.objects.pop().is_some());
    let vehicle_bytes = changed.encode().unwrap();
    let merged = Bundle::merge(inputs).unwrap();
    scviewer_core::world_pack::check_bundle(&merged).unwrap();
    // The witness, tightened: the re-merged bundle differs from the recorded one in that vehicle section only (every
    // other section, the actor and interior sections included, equal).
    assert_eq!(merged.sections.len(), bundle.sections.len());
    for (a, b) in merged.sections.iter().zip(&bundle.sections) {
        let is_changed = a.id == changed_id && matches!(a.body, Body::Vehicle(_));
        assert_eq!(a == b, !is_changed, "section {} {}", a.body.kind().name(), a.id);
    }
    let merged_bytes = merged.encode().unwrap();
    let (_, merged_digest) = Bundle::decode(&merged_bytes).unwrap();
    assert_ne!(merged_digest, digest);
    let a = tm::glb(&tm::patch(&bundle, &mesh.path(), mesh.texels).unwrap()).unwrap();
    let b = tm::glb(&tm::patch(&merged, &mesh.path(), mesh.texels).unwrap()).unwrap();
    assert_eq!(a, b, "the glb depends on the world and terrain sections only");
    assert_eq!(blake3::hash(&a).to_hex().as_str(), record["terrain_level"]["mesh_digest"].as_str().unwrap());
    let out = root.join("out/f10pr2/vehicle-change");
    std::fs::create_dir_all(&out).unwrap();
    std::fs::write(out.join(format!("vehicle-{last}.ucpack")), &vehicle_bytes).unwrap();
    std::fs::write(out.join("bundle.ucpack"), &merged_bytes).unwrap();
    println!(
        "vehicles[{last}] changed: bundle {digest} -> {merged_digest}; glb {} bytes {} (equal, = mesh_digest)",
        a.len(),
        blake3::hash(&a).to_hex()
    );
}
