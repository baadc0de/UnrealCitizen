//! `terrain-mesh` on a synthetic world and terrain (WP-F10 §7 and §8 PR 2): vertices against an independent
//! computation, the seam, the poles, winding and normals, refused resolutions, the basis witness and input identity.
use super::*;
use uc_pack::world::{Field, Interpreted, Link, Model, Provenance, Raw, SegmentKind};
use uc_pack::{Pack, Section};

fn fixture<T: serde::de::DeserializeOwned>(name: &str) -> T {
    let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../uc-pack/fixtures").join(name);
    serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap()
}
fn seg(name: &str) -> Segment {
    Segment::container(name)
}
const PLANET: u32 = 2;
/// A canonical quaternion from `f64` components (F4's rounding).
fn quat(c: [f64; 4]) -> [i32; 4] {
    uc_rules::flight::Quat::normalise(c).unwrap().0
}
/// The fixture world with a city on the planet at Cry longitude `lon`, latitude `lat` (degrees), 600 m above the
/// 1,000 km sphere, rotated; and a pad below the city, rotated again.
fn world_at(lat: f64, lon: f64) -> World {
    let mut w: World = fixture("world.json");
    let (phi, lambda) = (lat.to_radians(), lon.to_radians());
    let cry = [phi.cos() * lambda.cos(), phi.cos() * lambda.sin(), phi.sin()];
    let r_um = 1_000_600_000_000.0;
    let t = [cry[1], cry[0], cry[2]].map(|v| (v * r_um).round() as i64);
    let base = w.frames[PLANET as usize].clone();
    let mut city = base.clone();
    city.path.push(seg("city"));
    city.parent = Some(PLANET);
    city.translation_um = t;
    city.orientation = quat([0.3, -0.5, 0.2, 0.8]);
    city.kind = FrameKind::City;
    city.grid = None;
    city.link = Link { factors: vec![Provenance::Sourced], note: 0 };
    let city_index = w.frames.len() as u32;
    w.frames.push(city.clone());
    let mut pad = city;
    pad.path.push(Segment { kind: SegmentKind::Entity, name: "pad-entity".into(), occurrence: 0 });
    pad.parent = Some(city_index);
    pad.translation_um = [1_234_567, -2_345_678, 345_678];
    pad.orientation = quat([-0.1, 0.7, 0.05, 0.6]);
    pad.kind = FrameKind::Interior;
    w.frames.push(pad);
    w.validate().unwrap();
    w
}
/// A 96 × 48 terrain on the planet, Hurston's height values, deterministic samples.
fn terrain(w: &World) -> uc_pack::Terrain {
    let raw = |s: &str| Raw::parse_decimal(s).unwrap();
    let (width, height) = (96u32, 48u32);
    let samples = (0..width * height).map(|i| ((u64::from(i) * 2_654_435_761) >> 13) as u16).collect();
    uc_pack::Terrain {
        body: w.frames[PLANET as usize].path.clone(),
        width,
        height,
        samples,
        negative_offset: Interpreted::new(Field::TerrainOffset, raw("0.25"), Model::Fraction, Provenance::Declared, 0).unwrap(),
        scale_h: Interpreted::new(Field::TerrainScale, raw("4096"), Model::Metres, Provenance::Declared, 0).unwrap(),
        projection: uc_pack::terrain::Projection::N7ContainingTexel,
        projection_provenance: Provenance::Declared,
        projection_note: 0,
        notes: vec!["test".into()],
    }
}
fn bundle(w: World, with_terrain: bool) -> Bundle {
    let t = terrain(&w);
    let mut sections = vec![Section { id: "route".into(), body: SectionBody::World(w) }];
    if with_terrain {
        sections.push(Section { id: path_id(&t.body), body: SectionBody::Terrain(t) });
    }
    Bundle { sections }
}
fn city() -> Vec<Segment> {
    vec![seg("star"), seg("planet"), seg("city")]
}
fn pad() -> Vec<Segment> {
    let mut p = city();
    p.push(Segment { kind: SegmentKind::Entity, name: "pad-entity".into(), occurrence: 0 });
    p
}

// ---- An independent computation: Hamilton products in f64, the projection inverted from its definition ----
fn hamilton(a: [f64; 4], b: [f64; 4]) -> [f64; 4] {
    let ([ax, ay, az, aw], [bx, by, bz, bw]) = (a, b);
    [
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
        aw * bw - ax * bx - ay * by - az * bz,
    ]
}
/// `q⁻¹ v q` for a unit `q` built from F4's integers: the inverse rotation of `v`.
fn unrotate(q: [i32; 4], v: [f64; 3]) -> [f64; 3] {
    let q = q.map(f64::from);
    let n = (q.iter().map(|c| c * c).sum::<f64>()).sqrt();
    let q = q.map(|c| c / n);
    let conj = [-q[0], -q[1], -q[2], q[3]];
    let r = hamilton(hamilton(conj, [v[0], v[1], v[2], 0.0]), q);
    [r[0], r[1], r[2]]
}
/// The body-frame point of texel (c, r) and its frame-space position, without the module's code.
fn independent(w: &World, t: &uc_pack::Terrain, frames: &[u32], c: i64, r: i64) -> [f64; 3] {
    let (wd, ht) = (f64::from(t.width), f64::from(t.height));
    let lon = std::f64::consts::TAU * (c as f64 + 0.5) / wd;
    let lat = std::f64::consts::FRAC_PI_2 - std::f64::consts::PI * (r as f64 + 0.5) / ht;
    let col = c.rem_euclid(i64::from(t.width)) as usize;
    let s = f64::from(t.samples[r as usize * t.width as usize + col]);
    // (sample/65535 − 0.25) × 4096 m, in f64 (the module rounds to the micrometre: within 0.5 µm).
    let h_m = (s / 65_535.0 - 0.25) * 4096.0;
    let rad_m = 1_000_000.0 + h_m;
    let cry = [lat.cos() * lon.cos(), lat.cos() * lon.sin(), lat.sin()];
    let mut p = [cry[1] * rad_m, cry[0] * rad_m, cry[2] * rad_m];
    for &f in frames {
        let fr = &w.frames[f as usize];
        let d = [0, 1, 2].map(|k| p[k] - fr.translation_um[k] as f64 / 1e6);
        p = unrotate(fr.orientation, d);
    }
    p
}

#[test]
fn vertices_equal_an_independent_computation_on_a_rotated_frame() {
    let w = world_at(23.0, 141.0);
    let t = terrain(&w);
    let b = bundle(w.clone(), true);
    let city_index = w.frames.len() as u32 - 2;
    for (frame, chain, n) in [(city(), vec![city_index], 4u32), (pad(), vec![city_index, city_index + 1], 3)] {
        let p = patch(&b, &frame, n).unwrap();
        let side = 2 * i64::from(n) + 1;
        assert_eq!(p.positions_m.len() as i64, side * side);
        assert_eq!(p.triangles.len() as i64, (side - 1) * (side - 1) * 2);
        // The centre: the texel containing the frame origin's direction, found here from the angles.
        let origin = {
            let mut q = [0.0f64; 3];
            for &f in chain.iter().rev() {
                let fr = &w.frames[f as usize];
                let rot = quat_matrix(fr.orientation);
                q = std::array::from_fn(|i| fr.translation_um[i] as f64 + (0..3).map(|k| rot[i][k] * q[k]).sum::<f64>());
            }
            q
        };
        let cry = [origin[1], origin[0], origin[2]];
        let u = (cry[1].atan2(cry[0]) / std::f64::consts::TAU).rem_euclid(1.0);
        let v = 0.5 - cry[2].atan2(cry[0].hypot(cry[1])) / std::f64::consts::PI;
        let (c0, r0) = ((u * 96.0) as i64, (v * 48.0) as i64);
        assert_eq!(p.info.centre, (c0 as u32, r0 as u32));
        let mut worst = 0.0f64;
        let mut k = 0;
        for r in r0 - i64::from(n)..=r0 + i64::from(n) {
            for c in c0 - i64::from(n)..=c0 + i64::from(n) {
                let want = independent(&w, &t, &chain, c, r);
                let got = p.positions_m[k];
                worst = worst.max((0..3).map(|i| (got[i] - want[i]).abs()).fold(0.0, f64::max));
                k += 1;
            }
        }
        assert!(worst < 1e-6, "worst vertex difference {worst} m (limit 1 µm)");
        // The centre vertex is the centre texel's, and it is the one Info reports.
        let centre = p.positions_m[(side * side / 2) as usize];
        assert_eq!(centre, p.info.centre_vertex_m);
        let d = independent(&w, &t, &[], c0, r0);
        assert!(((d[0] * d[0] + d[1] * d[1] + d[2] * d[2]).sqrt() - p.info.centre_distance_m).abs() < 1e-6);
    }
}

#[test]
fn the_window_across_the_seam_is_contiguous() {
    // Cry longitude 1°: the centre column is 0, so the window spans columns W−3..W−1 and 0..3.
    let w = world_at(10.0, 1.0);
    let b = bundle(w.clone(), true);
    let p = patch(&b, &city(), 3).unwrap();
    assert_eq!(p.info.centre.0, 0);
    let side = 7usize;
    // Each row's neighbours are one texel apart (about 2π × 1,000 km / 96 ≈ 65 km at the equator): no jump of a whole
    // revolution anywhere, the seam included.
    let spacing = std::f64::consts::TAU * 1_000_000.0 / 96.0;
    for row in 0..side {
        for col in 0..side - 1 {
            let (a, b) = (p.positions_m[row * side + col], p.positions_m[row * side + col + 1]);
            let d = ((a[0] - b[0]).powi(2) + (a[1] - b[1]).powi(2) + (a[2] - b[2]).powi(2)).sqrt();
            assert!(d < 1.1 * spacing, "row {row} columns {col}..{}: {d} m", col + 1);
        }
    }
    // The vertex west of the seam is the unwrapped column −1, sampled from column W−1.
    let t = terrain(&w);
    let city_index = w.frames.len() as u32 - 2;
    let want = independent(&w, &t, &[city_index], -1, i64::from(p.info.centre.1));
    let got = p.positions_m[3 * side + 2];
    assert!((0..3).all(|i| (got[i] - want[i]).abs() < 1e-6));
}

#[test]
fn a_window_that_reaches_a_pole_is_refused() {
    // Latitude 80° on a 48-row raster: the centre row is 2, so a window of 3 reaches row −1.
    let b = bundle(world_at(80.0, 40.0), true);
    let e = patch(&b, &city(), 3).unwrap_err().to_string();
    assert!(e.contains("reach a pole"), "{e}");
    assert!(patch(&b, &city(), 2).is_ok());
    let b = bundle(world_at(-80.0, 40.0), true);
    assert!(patch(&b, &city(), 3).unwrap_err().to_string().contains("reach a pole"));
}

#[test]
fn winding_and_normals_point_away_from_the_body() {
    for (lat, lon) in [(23.0, 141.0), (-35.0, -20.0), (5.0, 359.5)] {
        let b = bundle(world_at(lat, lon), true);
        let p = patch(&b, &pad(), 5).unwrap();
        let (pos, normals) = gltf_vertices(&p);
        let centre = gltf(p.body_centre_m);
        for t in &p.triangles {
            let [a, b, c] = t.map(|i| pos[i as usize]);
            let n = cross(sub(b, a), sub(c, a));
            let out = sub(a, centre);
            assert!(dot(n, out) / (dot(n, n).sqrt() * dot(out, out).sqrt()) > 0.9, "a triangle faces the body");
        }
        for (i, n) in normals.iter().enumerate() {
            let out = sub(pos[i], centre);
            assert!((dot(*n, *n) - 1.0).abs() < 1e-9);
            assert!(dot(*n, out) / dot(out, out).sqrt() > 0.9, "vertex {i}'s normal does not point outward");
        }
    }
}

#[test]
fn a_frame_without_a_body_or_without_terrain_is_refused() {
    let w = world_at(23.0, 141.0);
    // The station hangs from a lagrange point: no body on its chain.
    let b = bundle(w.clone(), true);
    let e = patch(&b, &[seg("star"), seg("l1"), seg("station")], 2).unwrap_err().to_string();
    assert!(e.contains("has no body frame"), "{e}");
    // The city is on the planet, but the bundle has no terrain for it.
    let b = bundle(w.clone(), false);
    let e = patch(&b, &city(), 2).unwrap_err().to_string();
    assert!(e.contains("has a terrain section"), "{e}");
    // An unknown frame, a collapsed wrapper (not a kept frame), and texels out of range.
    let b = bundle(w, true);
    assert!(patch(&b, &[seg("star"), seg("nowhere")], 2).unwrap_err().to_string().contains("is not a frame"));
    for n in [0, MAX_TEXELS + 1] {
        assert!(patch(&b, &city(), n).unwrap_err().to_string().contains("is not 1 to 64"));
    }
    // No world section at all.
    let none = Bundle { sections: vec![] };
    assert!(patch(&none, &city(), 2).unwrap_err().to_string().contains("0 world sections"));
}

#[test]
fn the_glb_is_valid_and_carries_the_vertices_in_gltf_axes() {
    let b = bundle(world_at(23.0, 141.0), true);
    let p = patch(&b, &pad(), 4).unwrap();
    let bytes = glb(&p).unwrap();
    let g = gltf::Gltf::from_slice(&bytes).unwrap();
    let blob = g.blob.as_deref().unwrap();
    let mesh = g.meshes().next().unwrap();
    let prim = mesh.primitives().next().unwrap();
    let reader = prim.reader(|_| Some(blob));
    let positions: Vec<[f32; 3]> = reader.read_positions().unwrap().collect();
    let normals: Vec<[f32; 3]> = reader.read_normals().unwrap().collect();
    let indices: Vec<u32> = reader.read_indices().unwrap().into_u32().collect();
    assert_eq!(positions.len(), 81);
    assert_eq!(normals.len(), 81);
    assert_eq!(indices.len(), p.triangles.len() * 3);
    for (i, q) in p.positions_m.iter().enumerate() {
        // p_gltf = (p_y, p_z, −p_x), then f32.
        assert_eq!(positions[i], [q[1] as f32, q[2] as f32, -q[0] as f32]);
    }
    assert_eq!(indices, p.triangles.iter().flatten().copied().collect::<Vec<_>>());
}

#[test]
fn the_basis_witness_has_its_markers_on_the_pack_axes() {
    let bytes = basis_witness().unwrap();
    let g = gltf::Gltf::from_slice(&bytes).unwrap();
    let blob = g.blob.as_deref().unwrap();
    let prim = g.meshes().next().unwrap().primitives().next().unwrap();
    let reader = prim.reader(|_| Some(blob));
    let positions: Vec<[f32; 3]> = reader.read_positions().unwrap().collect();
    let indices: Vec<u32> = reader.read_indices().unwrap().into_u32().collect();
    assert_eq!(indices.len(), 9);
    for axis in 0..3 {
        let tri = &indices[axis * 3..axis * 3 + 3];
        let centroid: [f64; 3] = std::array::from_fn(|k| tri.iter().map(|&i| f64::from(positions[i as usize][k])).sum::<f64>() / 3.0);
        // Back to the pack by C (x, y, z) = (−z, x, y).
        let pack = [-centroid[2], centroid[0], centroid[1]];
        let mut want = [0.0; 3];
        want[axis] = 1.0;
        assert!((0..3).all(|k| (pack[k] - want[k]).abs() < 1e-6), "marker {axis}: {pack:?}");
    }
}

#[test]
fn a_bundle_with_only_a_vehicle_section_changed_gives_the_same_glb() {
    // Input identity (§8 PR 2): the mesh depends on the world and terrain sections only.
    let w = world_at(23.0, 141.0);
    let mut a = bundle(w.clone(), true);
    let mut b = bundle(w, true);
    let vehicle: Pack = fixture("vehicle.json");
    let mut changed = vehicle.clone();
    assert!(changed.objects.pop().is_some());
    a.sections.push(Section { id: "ship".into(), body: SectionBody::Vehicle(vehicle) });
    b.sections.push(Section { id: "ship".into(), body: SectionBody::Vehicle(changed) });
    assert_ne!(a.encode().unwrap(), b.encode().unwrap());
    assert_eq!(glb(&patch(&a, &city(), 6).unwrap()).unwrap(), glb(&patch(&b, &city(), 6).unwrap()).unwrap());
    // And the encoded bundle decodes to the same mesh.
    let (decoded, _) = Bundle::decode(&a.encode().unwrap()).unwrap();
    assert_eq!(glb(&patch(&decoded, &city(), 6).unwrap()).unwrap(), glb(&patch(&a, &city(), 6).unwrap()).unwrap());
}

#[test]
fn the_link_composes_outermost_first_and_inverts() {
    let w = world_at(23.0, 141.0);
    let city_index = w.frames.len() as u32 - 2;
    let l = link(&w, PLANET, city_index + 1).unwrap();
    let p = [12.5e6, -3.25e6, 7.0e6];
    let body = l.point(p);
    let back = l.inverse_point(body);
    assert!((0..3).all(|k| (back[k] - p[k]).abs() < 1e-3), "{back:?}"); // µm
    // Not an ancestor: refused.
    assert!(link(&w, city_index + 1, PLANET).is_err());
    // The quaternion reproduces the matrix.
    let q = l.quaternion();
    let m = {
        let s = 1u64 << 30;
        quat_matrix(q.map(|c| (c * s as f64).round() as i32))
    };
    assert!((0..3).all(|i| (0..3).all(|j| (m[i][j] - l.r[i][j]).abs() < 1e-8)));
}

#[test]
fn the_frame_argument_is_strict() {
    assert_eq!(
        parse_frame(r#"[{"kind":"Container","name":"star","occurrence":0}]"#).unwrap(),
        vec![seg("star")]
    );
    assert!(parse_frame(r#"[{"kind":"Container","name":"star","occurrence":0,"extra":1}]"#).is_err());
    assert!(parse_frame(r#"[{"kind":"Folder","name":"star","occurrence":0}]"#).is_err());
    assert!(parse_frame("[]").is_err());
}

/// Review r1: a radius the pack allows that overflows, or ends non-positive, with a texel's height is refused, never
/// wrapped or panicked on.
#[test]
fn an_unrepresentable_surface_radius_is_refused() {
    let mut w = world_at(10.0, 40.0);
    w.bodies[0].terrain_radius_um = i64::MAX - 1;
    let e = patch(&bundle(w, true), &city(), 1).unwrap_err().to_string();
    assert!(e.contains("not a positive i64"), "{e}");
    // Heights reach −1,024 m (sample 0 at offset 0.25 and scale 4096 m): a 1 µm radius ends non-positive.
    let mut w = world_at(10.0, 40.0);
    w.bodies[0].terrain_radius_um = 1;
    let e = patch(&bundle(w, true), &city(), 1).unwrap_err().to_string();
    assert!(e.contains("not a positive i64"), "{e}");
}
