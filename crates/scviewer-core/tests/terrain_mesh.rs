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
