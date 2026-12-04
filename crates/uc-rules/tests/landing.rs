//! WP-F7 §17 PR 1 at the rules level: the ruleset's `(landing, 1)` requirement and the landing section's admission
//! (the lengths' range, the join by ordinal); the content resources (ids, zero and colliding ids refused, the pad table:
//! usability, orientation against an independent computation, Shepperd's branch boundaries, the volume); environment
//! boxes (the empty section's empty box); clusters; and §3.3's admission bounds with their refusal fixtures at the
//! edges (the depth admission `S` inside and outside, the static carry charge at 2²⁰ and one s-unit above, the cluster
//! coordinate bound, the body boundary round trip on the route and review r7's and r8's rotated frame `A`).
#[path = "support/bodies.rs"]
mod bodies;

use bodies::*;
use uc_pack::flight::ext::Signed;
use uc_pack::landing::{Gear, Landing, Spring, lengths_mm};
use uc_pack::world::World;
use uc_pack::{Body, Bundle, Layer, Object, Pack, Pose, PoseKind, Section, Transform};
use uc_rules::flight::Quat;
use uc_rules::landing::admission::{self, ship_figures, within_cluster_bound};
use uc_rules::landing::resources::{self, Pad, ResourceKind, check_ids, is_rotation, pad_quaternion, resource_id};
use uc_rules::landing::{LENGTH_MAX_MM, with_inert_sections};
use uc_rules::position::PER_MM;
use uc_rules::{Content, Requirements};

const ID: [[i32; 3]; 3] = [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]];

fn vehicle() -> Pack {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/vehicle.json")).unwrap()
}
fn ship(id: &str, v: Pack) -> Vec<Section> {
    vec![
        Section::new(id, Body::Vehicle(v)),
        Section::new(id, Body::Flight(flight())),
        Section::new(id, Body::Quantum(quantum())),
    ]
}
fn admit(sections: Vec<Section>) -> Result<Content, String> {
    let b = with_inert_sections(Bundle { sections });
    let frames = uc_rules::content::bundle_frames(&b);
    let c = Content::new(b, [7; 32], &Requirements::rules());
    assert_eq!(frames.is_ok(), c.is_ok(), "bundle_frames refuses what session creation refuses: {frames:?}");
    c
}
fn bits(x: f32) -> Signed {
    Signed(x.to_bits())
}
fn sprung(support: &str, lengths_m: [f32; 3]) -> Gear {
    let raw = lengths_m.map(bits);
    Gear {
        support: support.into(),
        bone: support.into(),
        mass: bits(10.0),
        spring: Some(Spring {
            raw_lengths: raw,
            lengths_mm: lengths_mm(raw).unwrap(),
            stiffness: bits(20.0),
            damping: bits(1.5),
            offset: [bits(0.0); 3],
            rotational_offset: [bits(0.0); 3],
            spring_bone: String::new(),
            follow_bone_animation: false,
        }),
    }
}
fn landing(gears: Vec<Gear>) -> Landing {
    Landing { system: "TEST_LandingSystem".into(), gears, ..Landing::none() }
}
/// One environment section with a single degenerate triangle at `at` (its box a point) and these poses.
fn env(at: [i32; 3], poses: Vec<Pose>) -> Pack {
    Pack {
        frame: "env".into(),
        objects: vec![Object { id: "floor".into(), layer: Layer::Deck, triangles: vec![[at, at, at]], aperture: None, open_triangles: None }],
        apertures: vec![],
        poses,
        supports: vec![],
    }
}
fn pad(id: &str, origin: [i32; 3], axes: [[i32; 3]; 3], dims: Option<[i32; 3]>) -> Pose {
    Pose { id: id.into(), kind: PoseKind::Pad, initial: Transform { origin, axes }, motion: None, dimensions_mm: dims }
}
/// A world of these frames with environment `envs[k].0` bound to frame index `envs[k].1`, the ship and the sections.
fn with_world(frames: &[F], envs: Vec<(&str, usize, Pack)>, edit: impl FnOnce(&mut World)) -> Result<Content, String> {
    let mut w = section(frames);
    for (id, k, _) in &envs {
        w.frames[*k].environment = Some((*id).into());
    }
    edit(&mut w);
    let mut sections = ship("ship", vehicle());
    sections.extend(envs.into_iter().map(|(id, _, p)| Section::new(id, Body::Environment(p))));
    sections.push(Section::new("route", Body::World(w)));
    admit(sections)
}
#[track_caller]
fn refused(r: Result<Content, String>, needle: &str) -> String {
    let e = r.err().unwrap_or_else(|| panic!("refused ({needle})"));
    assert!(e.contains(needle), "{e} names {needle}");
    println!("refused: {e}");
    e
}

// ---- The requirement and the section's admission (§2) ----

#[test]
fn every_ship_needs_its_landing_section() {
    use uc_pack::Kind;
    assert!(Requirements::rules().ship.contains(&(Kind::Landing, 1)));
    assert!(Requirements::of::<uc_rules::Substitute>().ship.contains(&(Kind::Landing, 1)));
    // A pack with kinds 1, 3, 6 (and 8) only: refused.
    let old = uc_rules::interior::with_inert_interiors(Bundle { sections: ship("ship", vehicle()) });
    let e = Content::new(old, [0; 32], &Requirements::rules()).unwrap_err();
    assert!(e.contains("ship asset ship lacks its landing section (schema 1)"), "{e}");
    // With it, admitted, and visible by content ordinal.
    let c = admit(ship("ship", vehicle())).unwrap();
    assert_eq!(c.vehicle_landing(0).unwrap().n(), 2);
    // A landing section names a ship asset even when no requirement asks for it.
    let mut orphan = ship("ship", vehicle());
    orphan.push(Section::new("other", Body::Landing(Landing::none())));
    let e = admit(orphan).unwrap_err();
    assert!(e.contains("landing section other has no vehicle section"), "{e}");
}

#[test]
fn the_join_and_the_lengths_are_admitted_at_session_creation() {
    let with = |l: Landing| {
        let mut s = ship("ship", vehicle());
        s.push(Section::new("ship", Body::Landing(l)));
        admit(s)
    };
    let ok = [0.3f32, 0.69, 1.0];
    with(landing(vec![sprung("left", ok), sprung("right", ok)])).unwrap();
    // A springless gear has no support and no part in the join.
    let mut spare = sprung("x", ok);
    (spare.support, spare.spring) = (String::new(), None);
    with(landing(vec![sprung("left", ok), spare, sprung("right", ok)])).unwrap();
    refused(with(landing(vec![sprung("left", ok)])), "one to one");
    refused(with(landing(vec![sprung("left", ok), sprung("right", ok), sprung("extra", ok)])), "one to one");
    refused(with(landing(Vec::new())), "one to one");
    // By ordinal, never by name: the right names in the wrong order are refused.
    refused(with(landing(vec![sprung("right", ok), sprung("left", ok)])), "joined by ordinal");
    // The range: 0 ≤ min, max ≤ 2²⁰ mm (1,048.576 m is 2²⁰ mm exactly after F2's rounding).
    assert_eq!(lengths_mm([1048.576f32; 3].map(bits)).unwrap(), [LENGTH_MAX_MM; 3]);
    with(landing(vec![sprung("left", [0.0, 0.5, 1048.576]), sprung("right", ok)])).unwrap();
    refused(with(landing(vec![sprung("left", [0.0, 0.5, 1048.577]), sprung("right", ok)])), "2²⁰ mm");
    refused(with(landing(vec![sprung("left", [-0.001, 0.5, 1.0]), sprung("right", ok)])), "0 ≤ min");
    // A ship without support points and no landing system is admitted (n = 0).
    let mut bare = vehicle();
    bare.supports.clear();
    let mut s = ship("ship", bare);
    s.push(Section::new("ship", Body::Landing(Landing::none())));
    assert_eq!(admit(s).unwrap().vehicle_landing(0).unwrap().n(), 0);
}

#[test]
fn the_fixture_migration_puts_the_landing_section_before_the_interior() {
    let b = with_inert_sections(Bundle { sections: ship("ship", vehicle()) });
    let kinds: Vec<&str> = b.sections.iter().map(|s| s.body.kind().name()).collect();
    assert_eq!(kinds, ["vehicle", "flight", "quantum", "landing", "interior"]);
    let again = with_inert_sections(b.clone());
    assert_eq!(again, b, "idempotent");
    let l = uc_rules::landing::section::landing_of(&b, "ship").unwrap();
    assert_eq!(l.sprung().map(|(g, s)| (g.support.as_str(), s.lengths_mm)).collect::<Vec<_>>(), [("left", [0; 3]), ("right", [0; 3])]);
}

// ---- Content resources (§3.1, §3.2) ----

#[test]
fn resource_ids_are_derived_and_zero_or_colliding_ids_refused() {
    let a = resource_id(ResourceKind::Pad, "env/a.socpak", "mount/guid");
    assert_eq!(a, resource_id(ResourceKind::Pad, "env/a.socpak", "mount/guid"), "deterministic");
    assert_ne!(a, resource_id(ResourceKind::Aperture, "env/a.socpak", "mount/guid"), "the kind is hashed");
    assert_ne!(resource_id(ResourceKind::Pad, "ab", "c"), resource_id(ResourceKind::Pad, "a", "bc"), "lengths separate the fields");
    // Pinned: the derivation is the key, the kind byte and two length-prefixed UTF-8 fields.
    let mut h = blake3::Hasher::new_derive_key("UnrealCitizen content resource v1");
    h.update(&[1]);
    for f in ["env/a.socpak", "mount/guid"] {
        h.update(&(f.len() as u64).to_le_bytes());
        h.update(f.as_bytes());
    }
    assert_eq!(a, u64::from_le_bytes(h.finalize().as_bytes()[..8].try_into().unwrap()));
    // A synthetic table: zero refused, a collision refused naming both.
    check_ids([(1, "pad one"), (2, "pad two")]).unwrap();
    assert!(check_ids([(0, "pad zero"), (2, "pad two")]).unwrap_err().contains("pad zero has the id 0"));
    let e = check_ids([(7, "pad one"), (3, "aperture x"), (7, "pad two")]).unwrap_err();
    assert!(e.contains("pad one") && e.contains("pad two") && e.contains("0x0000000000000007"), "{e}");
}

#[test]
fn the_pad_table_orders_frames_and_poses_and_decides_usability() {
    let scaled = [[2_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]];
    let reflected = [[1_000_000, 0, 0], [0, -1_000_000, 0], [0, 0, 1_000_000]];
    let poses = vec![
        pad("good", [0; 3], ID, Some([30_000, 20_000, 10_000])),
        pad("scaled", [0; 3], scaled, Some([30_000, 20_000, 10_000])),
        pad("reflected", [0; 3], reflected, Some([30_000, 20_000, 10_000])),
        pad("no-dimensions", [0; 3], ID, None),
        pad("zero", [0; 3], ID, Some([0, 20_000, 10_000])),
        pad("too-wide", [0; 3], ID, Some([(1 << 25) + 1, 20_000, 10_000])),
        pad("widest", [0; 3], ID, Some([1 << 25, 1, 1])),
        Pose { kind: PoseKind::Frame, ..pad("a-frame", [0; 3], ID, None) },
    ];
    // Content frame 2 binds env b (listed second in the bundle), content frame 3 env a: frames in id order decide.
    let frames = [F::at(0, [0; 3]), F::at(0, [0; 3]), F::at(0, [10_000_000, 0, 0])];
    let c = with_world(&frames, vec![("env/a", 2, env([0; 3], vec![pad("a-pad", [0; 3], ID, Some([1, 1, 1]))])), ("env/b", 1, env([0; 3], poses))], |_| {}).unwrap();
    let pads = &c.landing().pads;
    let names: Vec<(&str, u32, bool)> = pads.iter().map(|p| (p.name.as_str(), p.frame, p.usable())).collect();
    assert_eq!(
        names,
        [
            ("good", 2, true),
            ("scaled", 2, false),
            ("reflected", 2, false),
            ("no-dimensions", 2, false),
            ("zero", 2, false),
            ("too-wide", 2, false),
            ("widest", 2, true),
            ("a-pad", 3, true)
        ],
        "content frames in id order, then pack order; a Frame pose is not a pad"
    );
    assert!(pads.iter().all(|p| p.id == resource_id(ResourceKind::Pad, &p.section, &p.name) && p.id != 0));
    assert!(!is_rotation(&scaled) && !is_rotation(&reflected) && is_rotation(&ID));
    // The Gram tolerance at its edge: 2 × 10⁶ ppm² admitted on the diagonal, one more refused.
    let a = 1_000_001; // a·a − 10¹² = 2,000,001
    assert!(!is_rotation(&[[a, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]]));
    let mut near = ID;
    near[0] = [1_000_000, 1_414, 0]; // 1,999,396 ppm² above 10¹² on the diagonal
    near[1] = [-1_414, 1_000_000, 0];
    assert!(is_rotation(&near));
    // A landing area naming an unusable pad refuses the bundle (§15).
    let landing_area = |guid: &str| {
        let guid = guid.to_owned();
        move |w: &mut World| {
            w.landing_areas.push(uc_pack::world::LandingArea {
                frame: 1,
                environment: "env/b".into(),
                mount: "m".into(),
                pad: format!("m/{guid}"),
                guid,
                docking: vec![],
            })
        }
    };
    let poses2 = || vec![pad("m/good", [0; 3], ID, Some([30_000, 20_000, 10_000])), pad("m/scaled", [0; 3], scaled, Some([30_000, 20_000, 10_000]))];
    with_world(&frames[..2], vec![("env/b", 1, env([0; 3], poses2()))], landing_area("good")).unwrap();
    refused(with_world(&frames[..2], vec![("env/b", 1, env([0; 3], poses2()))], landing_area("scaled")), "is unusable");
    // Frame apertures: the platform fixture's shutter, an id of kind 2.
    let platform: Pack = serde_json::from_str(include_str!("../../uc-pack/fixtures/platform.json")).unwrap();
    let c = with_world(&frames[..2], vec![("env/p", 1, platform)], |_| {}).unwrap();
    let ap = &c.landing().apertures;
    assert_eq!(ap.len(), 1);
    assert_eq!((ap[0].name.as_str(), ap[0].frame, ap[0].id), ("shutter", 2, resource_id(ResourceKind::Aperture, "env/p", "shutter")));
}

/// Row F7-1 against an independent `f64` computation (the largest of `4w², 4x², 4y², 4z²` first, written apart from the
/// rules' Shepperd), within one lattice step per component, for a yaw of 170° (the gate pad's) and a general rotation;
/// the quantised matrix within 3 ppm of the basis; the up axis (row F7-4).
#[test]
fn pad_orientation_matches_an_independent_computation() {
    let basis = |q: [f64; 4]| -> [[i32; 3]; 3] {
        let [x, y, z, w] = q;
        let m = [
            [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - w * z), 2.0 * (x * z + w * y)],
            [2.0 * (x * y + w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - w * x)],
            [2.0 * (x * z - w * y), 2.0 * (y * z + w * x), 1.0 - 2.0 * (x * x + y * y)],
        ];
        std::array::from_fn(|c| std::array::from_fn(|r| (m[r][c] * 1e6).round() as i32))
    };
    let independent = |a: [[i32; 3]; 3]| -> Quat {
        let m = |r: usize, c: usize| f64::from(a[c][r]) / 1e6;
        // 4w², 4x², 4y², 4z²: the largest decides which component is taken from its own diagonal combination.
        let sq = [
            1.0 + m(0, 0) + m(1, 1) + m(2, 2),
            1.0 + m(0, 0) - m(1, 1) - m(2, 2),
            1.0 - m(0, 0) + m(1, 1) - m(2, 2),
            1.0 - m(0, 0) - m(1, 1) + m(2, 2),
        ];
        let k = (0..4).fold(0, |best, i| if sq[i] > sq[best] { i } else { best });
        let big = sq[k].sqrt() / 2.0; // that component
        let f = 1.0 / (4.0 * big);
        let (wx, wy, wz) = ((m(2, 1) - m(1, 2)) * f, (m(0, 2) - m(2, 0)) * f, (m(1, 0) - m(0, 1)) * f);
        let (xy, xz, yz) = ((m(0, 1) + m(1, 0)) * f, (m(0, 2) + m(2, 0)) * f, (m(1, 2) + m(2, 1)) * f);
        let q = match k {
            0 => [wx, wy, wz, big],
            1 => [big, xy, xz, wx],
            2 => [xy, big, yz, wy],
            _ => [xz, yz, big, wz],
        };
        Quat::normalise(q).unwrap()
    };
    let yaw = 170f64.to_radians();
    for q in [[0.0, 0.0, (yaw / 2.0).sin(), (yaw / 2.0).cos()], [0.43397915, -0.17366207, -0.61993325, 0.63022727], [0.0, 0.0, 0.0, 1.0]] {
        let a = basis(q);
        assert!(is_rotation(&a));
        let got = pad_quaternion(&a).unwrap();
        let want = independent(a);
        assert!(got.is_canonical());
        for k in 0..4 {
            assert!((got.0[k] - want.0[k]).abs() <= 1, "{q:?}: {got:?} vs {want:?}");
        }
        let mat = got.matrix();
        for r in 0..3 {
            for c in 0..3 {
                let ppm = (mat.0[r][c] as f64 / (1u64 << 30) as f64 * 1e6).round() as i64;
                assert!((ppm - i64::from(a[c][r])).abs() <= 3, "{q:?}: M[{r}][{c}] {ppm} vs {}", a[c][r]);
            }
        }
        let up = resources::up_ppm(got);
        for (r, u) in up.iter().enumerate() {
            assert!((u - i64::from(a[2][r])).abs() <= 2, "the up axis is the basis's third column: {up:?} vs {:?}", a[2]);
        }
        println!("pad basis {a:?} → q {:?}, up {up:?} ppm", got.0);
    }
}

/// Shepperd's branch boundaries (§16 witnesses): ties between the trace and a diagonal entry, and between two diagonal
/// entries, go to the lower index; every branch gives the exact quaternion of these exact bases.
#[test]
fn shepperds_branches_at_their_boundaries() {
    let one = 1 << 30;
    let half = 759_250_125; // 2³⁰ ÷ √2, rounded
    for (name, a, want) in [
        ("identity (trace)", ID, [0, 0, 0, one]),
        ("x half turn (m00)", [[1_000_000, 0, 0], [0, -1_000_000, 0], [0, 0, -1_000_000]], [one, 0, 0, 0]),
        ("y half turn (m11)", [[-1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, -1_000_000]], [0, one, 0, 0]),
        ("z half turn (m22)", [[-1_000_000, 0, 0], [0, -1_000_000, 0], [0, 0, 1_000_000]], [0, 0, one, 0]),
        // trace 1 = m00 1: the trace wins the tie.
        ("x quarter turn (trace = m00)", [[1_000_000, 0, 0], [0, 0, 1_000_000], [0, -1_000_000, 0]], [half, 0, 0, half]),
        // A quarter turn about y: trace 1 = m11 1, the trace wins.
        ("y quarter turn (trace = m11)", [[0, 0, -1_000_000], [0, 1_000_000, 0], [1_000_000, 0, 0]], [0, half, 0, half]),
        // A half turn about (1, 1, 0)/√2: m00 = m11 = 0 > m22 = −1, trace −1: m00 wins the tie with m11.
        ("diagonal half turn (m00 = m11)", [[0, 1_000_000, 0], [1_000_000, 0, 0], [0, 0, -1_000_000]], [half, half, 0, 0]),
    ] {
        let got = pad_quaternion(&a).unwrap();
        assert_eq!(got.0, want, "{name}");
        println!("shepperd {name}: {:?}", got.0);
    }
}

#[test]
fn the_pad_volume_is_the_clients_shape_tested_exactly() {
    let yaw90 = [[0, 1_000_000, 0], [-1_000_000, 0, 0], [0, 0, 1_000_000]];
    for (axes, along) in [(ID, [1i128, 0, 0]), (yaw90, [0, 1, 0])] {
        let p = Pad {
            id: 1,
            frame: 1,
            environment: 0,
            section: "e".into(),
            pose: 0,
            name: "p".into(),
            origin_mm: [100, 200, 300],
            axes,
            rule: None,
        };
        let pose = pad("p", [100, 200, 300], axes, Some([10_000, 6_000, 4_000]));
        let c = with_world(&[F::at(0, [0; 3]), F::at(0, [0; 3])], vec![("e", 1, env([0; 3], vec![pose]))], |_| {}).unwrap();
        let p = Pad { rule: c.landing().pads[0].rule, ..p };
        let at = |d: [i128; 3]| -> [i128; 3] { std::array::from_fn(|k| (i128::from(p.origin_mm[k]) * PER_MM) + d[k]) };
        let x = |s: i128| -> [i128; 3] { std::array::from_fn(|k| along[k] * s) };
        // Half the length along the pad's x (5 m) is inside; one s-unit beyond is outside.
        assert!(p.volume_contains(at(x(5_000 * PER_MM))));
        assert!(!p.volume_contains(at(x(5_000 * PER_MM + 1))));
        assert!(p.volume_contains(at([0, 0, 0])) && p.volume_contains(at([0, 0, 4_000 * PER_MM])));
        assert!(!p.volume_contains(at([0, 0, -1])), "below the pad plane: the client's 0.01 m is left out");
        assert!(!p.volume_contains(at([0, 0, 4_000 * PER_MM + 1])));
    }
}

// ---- Environment boxes and clusters (§3.3) ----

#[test]
fn environment_boxes_and_clusters() {
    let platform: Pack = serde_json::from_str(include_str!("../../uc-pack/fixtures/platform.json")).unwrap();
    assert_eq!(admission::environment_box(&platform), Some(([-1_000, -1_000, 0], [1_000, 1_500, 1_000])), "both aperture endpoints");
    let empty = Pack { frame: "empty".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
    assert_eq!(admission::environment_box(&empty), None);
    // system (1) → station (2, env a) → hangar (3, env b); system → body H (4) → city (5) → hangar (6, env c);
    // system → empty (7, env d: no triangles, no admission check).
    let frames = [
        F::at(0, [0; 3]),
        F::at(0, [5_000_000_000_000_000, 0, 0]),
        F::at(1, [100_000_000, 0, 0]),
        F::body(0, HURSTON_UM, BodySpec::default()),
        F::at(3, [0, 0, 1_000_866_000_000]),
        F::at(4, [0; 3]),
        F::at(0, [7_000_000_000, 0, 0]),
    ];
    let c = with_world(
        &frames,
        vec![("a", 1, env([0; 3], vec![])), ("b", 2, env([0; 3], vec![])), ("c", 5, env([0; 3], vec![])), ("d", 6, empty)],
        |_| {},
    )
    .unwrap();
    let adm = &c.landing().admitted;
    assert_eq!(adm.clusters.get(&0), Some(&vec![2, 3, 7]));
    assert_eq!(adm.clusters.get(&4), Some(&vec![6]));
    assert_eq!(adm.boxes[3], None, "the empty section's box is empty");
    println!("clusters {:?}, depth {:?}", adm.clusters, adm.depth);
}

// ---- §3.3's admission bounds at their edges ----

/// A ship with its hull box and support points (the vehicle fixture): `S` from its figures.
fn s_mm() -> i64 {
    let b = with_inert_sections(Bundle { sections: ship("ship", vehicle()) });
    let f = ship_figures(&b);
    assert_eq!(f.b_max_mm, 9, "the inert gears' zero band plus G_rest and E_ray");
    assert_eq!(admission::tick_reach_mm(), 484_317);
    f.s_base_mm()
}

#[test]
fn the_depth_admission_at_s_inside_and_outside() {
    let s = s_mm();
    let r_um = 2_000 * KM;
    let h_um = 1_000_000;
    println!("S = {s} mm for the fixture ship");
    // Inside: the environment's (point) box at r − S along x from the body's centre is admitted; 1 µm farther refused
    // (µm is the world section's step; the test is exact in s-units).
    let inside = |dx_um: i64| {
        let frames = [F::at(0, [0; 3]), F::body(0, [0; 3], BodySpec::default()), F::at(1, [r_um - s * 1_000 + dx_um, 0, 0])];
        with_world(&frames, vec![("e", 2, env([0; 3], vec![]))], |_| {})
    };
    let c = inside(0).unwrap();
    println!("inside at S: {:?}", c.landing().admitted.depth);
    refused(inside(1), "within S");
    // Outside: a box at r + h + S from the centre (a sibling of the body) is admitted; 1 µm nearer refused.
    let outside = |dx_um: i64| {
        let frames = [F::at(0, [0; 3]), F::body(0, [0; 3], BodySpec::default()), F::at(0, [r_um + h_um + s * 1_000 - dx_um, 0, 0])];
        with_world(&frames, vec![("e", 2, env([0; 3], vec![]))], |_| {})
    };
    let c = outside(0).unwrap();
    println!("outside at S: {:?}", c.landing().admitted.depth);
    refused(outside(1), "r_B + h + S");
    // An empty environment in the body's cluster: admitted, its box empty, no check (F8 §3.4 keeps a body frame from
    // binding an environment: an `interior` grid is never a sphere).
    let empty = Pack { frame: "empty".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
    let frames = [F::at(0, [0; 3]), F::body(0, [0; 3], BodySpec::default()), F::at(1, [r_um + 1_000_000_000, 0, 0])];
    let c = with_world(&frames, vec![("e", 2, empty)], |_| {}).unwrap();
    assert_eq!(c.landing().admitted.depth[0].inner_mm, None);
}

/// §3.3 rule 3 (finding r3-9; review r6, finding 5): one general link whose child origin lies far from an environment
/// of its cluster. `S_W = 3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1 + ⌈R_s ÷ 2²⁶⌉ + 1`; at `k = 349,524` intervals the position part is
/// 1,048,573, so a 20 mm reach (attitude 3) gives 2²⁰ exactly (admitted) and a 40 mm reach (attitude 4) one s-unit
/// above (refused).
#[test]
fn the_static_carry_charge_at_two_to_the_twenty() {
    let q = Quat::normalise([0.1, 0.2, 0.3, 0.9]).unwrap().0;
    let run = |reach_mm: i32| {
        let mut v = vehicle();
        v.objects.clear();
        v.supports = vec![uc_pack::Support { id: "g".into(), point: [reach_mm - 1, 0, 0] }];
        let figures = ship_figures(&with_inert_sections(Bundle { sections: ship("ship", v.clone()) }));
        assert_eq!(figures.r_max_mm, i64::from(reach_mm));
        let w = figures.w_mm();
        // ‖d‖₁ = 3,600 · X_um + 3 · W · 3,600,000 s-units, at most k · 2³¹.
        let k: i128 = 349_524;
        let x_um = ((k << 31) - 3 * i128::from(w) * PER_MM) / 3_600;
        let l1 = 3_600 * x_um + 3 * i128::from(w) * PER_MM;
        assert!(l1 <= k << 31 && l1 > (k - 1) << 31);
        let frames = [F::at(0, [0; 3]), F::at(0, [0; 3]).turned(q), F::at(1, [x_um as i64, 0, 0])];
        let mut w = section(&frames);
        w.frames[2].environment = Some("e".into());
        let mut sections = ship("ship", v);
        sections.push(Section::new("e", Body::Environment(env([0; 3], vec![]))));
        sections.push(Section::new("route", Body::World(w)));
        admit(sections)
    };
    let c = run(20).unwrap();
    let worst = c.landing().admitted.charges.iter().map(|c| c.s_units).max().unwrap();
    assert_eq!(worst, 1 << 20);
    let e = refused(run(40), "exceeds 2²⁰");
    assert!(e.contains("1048577"), "{e}");
}

#[test]
fn the_cluster_coordinate_bound() {
    // Unreachable through a world section (translations are i64 µm, at most 2⁵³ mm a link, depth ≤ 16): the predicate.
    let edge = (1i128 << 62) * PER_MM;
    assert!(within_cluster_bound([edge, -edge, 0]));
    assert!(!within_cluster_bound([edge + 1, 0, 0]));
    assert!(!within_cluster_bound([0, 0, -edge - 1]));
}

/// §3.3 (a′): Hurston's round trip on the route is its own spinning link, 17,421,469 s-units each way (9.679 mm);
/// review r7's and r8's rotated static frame `A` with a child body 10¹⁵ mm out is refused; a static body is exact.
#[test]
fn the_body_boundary_round_trip() {
    let c = content(&route());
    let rt = c.landing().admitted.round_trips.iter().find(|r| r.body == HURSTON).unwrap();
    assert_eq!(rt.epsilon, 17_421_469);
    assert_eq!(2 * rt.epsilon, 34_842_938);
    println!("Hurston: ε = {} s-units from frame {}, round trip {:.3} mm", rt.epsilon, rt.worst_ancestor, 2.0 * rt.epsilon as f64 / 3.6e6);
    let a = F::at(0, [0; 3]).turned([0, 0, 480_191_942, 960_383_884]);
    let frames = [F::at(0, [0; 3]), a, F::body(1, [1_000_000_000_000_000_000, 0, 0], BodySpec::default())];
    let e = refused(content_with(section(&frames), flight()).map(|c| (*c).clone()), "boundary round trip");
    assert!(e.contains("body frame 3"), "{e}");
    let still = BodySpec { period_ms: 0, ..BodySpec::default() };
    let c = content(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, HURSTON_UM, still)]);
    assert_eq!(c.landing().admitted.round_trips[0].epsilon, 0, "a static, unrotated chain is exact");
}

/// Review round 1 of PR #111 (Terra, finding 1): a moon inside a spinning planet, the planet below a rotated static frame
/// `A`. At the planet's epoch the moon's offset `c` cancels the planet's translation `T` in `A`; half a revolution later it
/// reinforces it. The two placements (`c = −T` and `c = +T`) are the same set of phases, so the moon's bound is the same
/// for both, and at least the charge of the reinforcing phase (`|T| + |c|` along `A`'s link, `|c|` along the planet's).
#[test]
fn a_moon_of_a_spinning_planet_is_bounded_at_every_phase() {
    use uc_rules::landing::admission::position_charge;
    let q = Quat::normalise([0.1, 0.2, 0.3, 0.9]).unwrap().0;
    let planet = BodySpec { grid_um: 30_000 * KM, period_ms: 1_000_000_000, ..BodySpec::default() };
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: 200 * KM, period_ms: 0, ..BodySpec::default() };
    let t_um = 14_000 * KM;
    let run = |sign: i64| {
        let frames = [
            F::at(0, [0; 3]),
            F::at(0, [0; 3]).turned(q),
            F::body(1, [t_um, 0, 0], planet),
            F::body(2, [sign * t_um, 0, 0], moon),
        ];
        let c = content_with(section(&frames), flight()).unwrap_or_else(|e| panic!("c = {sign} T: {e}"));
        let rt = *c.landing().admitted.round_trips.iter().find(|r| r.body == 4).unwrap();
        println!("c = {sign} T: ε = {} from frame {}", rt.epsilon, rt.worst_ancestor);
        rt.epsilon
    };
    let (cancelling, reinforcing) = (run(-1), run(1));
    assert_eq!(cancelling, reinforcing, "the bound does not depend on the epoch phase");
    // The reinforcing phase's own charges: |c| plus the band on the planet's link, 2|T| plus the band on A's.
    let s = |um: i64| u128::try_from(um).unwrap() * 3_600;
    let band = s(200 * KM + 1_000_000) * 1_732_051 / 1_000_000;
    let worst_phase = position_charge(s(t_um) + band) + position_charge(2 * s(t_um) + band);
    assert!(cancelling >= worst_phase, "{cancelling} ≥ {worst_phase}");
}

/// Review round 1 of PR #111 (Terra, finding 2): a spinning body with a moon, under an identity static frame placed
/// near the `i64` µm limit from the root. The moon's centre carried above the spinning link reaches about 2⁷⁵ s-units,
/// whose square overflowed `i128`; the identity links above charge nothing, and the bundle is admitted.
#[test]
fn a_moon_far_from_the_root_does_not_overflow_the_round_trip() {
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: 200 * KM, period_ms: 0, ..BodySpec::default() };
    let frames = [
        F::at(0, [0; 3]),
        F::at(0, [i64::MAX / 2, 0, 0]),
        F::body(1, [0; 3], BodySpec::default()),
        F::body(2, [1_000 * KM, 0, 0], moon),
    ];
    let c = content_with(section(&frames), flight()).unwrap();
    for r in &c.landing().admitted.round_trips {
        println!("body {}: ε = {} from {}", r.body, r.epsilon, r.worst_ancestor);
    }
    // The moon's bound: its own static link 0, the planet's link at |c| plus its band, the identity links above 0.
    use uc_rules::landing::admission::{Centre, position_charge};
    let s = |um: i64| u128::try_from(um).unwrap() * 3_600;
    let band = uc_rules::flight::num::ceil_sqrt(3 * s(200 * KM + 1_000_000).pow(2));
    let moon = c.landing().admitted.round_trips.iter().find(|r| r.body == 4).unwrap();
    assert_eq!(moon.epsilon, position_charge(s(1_000 * KM) + band));
    // The bound itself at the far frame's scale (about 2⁷⁵ s-units): no square, no wrap.
    let far = (i128::MAX >> 52, 1i128 << 74);
    assert_eq!(Centre::Exact([far.0, -far.1, far.1]).l1_bound(), (far.0 + 2 * far.1) as u128);
    let r = 1u128 << 75;
    let b = Centre::Within(r).l1_bound();
    assert!(b > r * 1_732_050 / 1_000_000 && b <= r * 1_732_051 / 1_000_000 + 1);
}
