//! WP-F3 §6–7: content frames from the world section, the rigid link algebra against independent oracles, the error
//! bounds, per-link admission, cross-section validation and the gravity source (§5.3).
use super::*;
use crate::content::{ContentFrame, Requirements, bundle_frames};
use uc_pack::{Body, Bundle, Pack, Pose, PoseKind, Section, Transform, world::World as WorldSection};

fn pack(json: &str) -> Pack {
    serde_json::from_str(json).unwrap()
}
fn world_section() -> WorldSection {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/world.json")).unwrap()
}
/// The fixture bundle: a ship asset, the station and hangar environments (the hangar with the landing area's pad),
/// and the world section.
fn bundle_with(w: WorldSection) -> Bundle {
    let mut hangar = pack(include_str!("../../uc-pack/fixtures/platform.json"));
    hangar.poses.push(Pose {
        id: "interior/0:a1/pad-guid".into(),
        kind: PoseKind::Pad,
        initial: Transform { origin: [0; 3], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] },
        motion: None,
        dimensions_mm: Some([30_000, 30_000, 10_000]),
    });
    // WP-F8 PR 1: every vehicle and environment carries its (inert) interior.
    crate::interior::with_inert_interiors(Bundle {
        sections: vec![
            Section::new("ship", Body::Vehicle(pack(include_str!("../../uc-pack/fixtures/vehicle.json")))),
            Section::new("ship", Body::Flight(serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap())),
            Section::new("ship", Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
            Section::new("env/station.socpak", Body::Environment(pack(include_str!("../../uc-pack/fixtures/platform.json")))),
            Section::new("env/hangar.socpak", Body::Environment(hangar)),
            Section::new("route", Body::World(w)),
        ],
    })
}
fn content(b: Bundle) -> Result<Arc<Content>, String> {
    Content::new(b, [7; 32], &Requirements::rules()).map(Arc::new)
}
fn world() -> World {
    World::new(content(bundle_with(world_section())).unwrap(), UniverseSeed([2; 32])).unwrap()
}
/// World frame k is content frame k + 1.
const STATION: u32 = 5;
const L1: u32 = 4;
const HANGAR: u32 = 6;

fn rng(seed: &mut u64) -> u64 {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 7;
    *seed ^= *seed << 17;
    *seed
}
fn signed(seed: &mut u64, bits: u32) -> i128 {
    let v = i128::from(rng(seed)) << 64 | i128::from(rng(seed));
    (v >> (128 - bits)) * if rng(seed) & 1 == 0 { 1 } else { -1 }
}
fn still(pos: Exact, vel: [i128; 3]) -> Motion {
    Motion { pos, vel, q: Quat::IDENTITY, w: [0; 3] }
}

#[test]
fn frames_follow_the_world_section() {
    let w = world();
    let frames = w.content().frames();
    assert_eq!(frames.len(), 6);
    assert_eq!((frames[0].id, frames[0].parent), (1, ROOT));
    assert_eq!((frames[4].id, frames[4].parent), (STATION, L1));
    // Exact: µm × 3,600 s-units, beyond ±2,147 km.
    assert_eq!(frames[2].translation(), [12_850_457_093_000_000 * 3_600, 0, 0]);
    assert_eq!(frames[4].translation(), [-3_998_772_246_343 * 3_600, -262_923_203_070 * 3_600, -484_614_272_233 * 3_600]);
    assert_eq!(frames[4].orientation, Quat([132_059_478, -165_480_767, -194_951_770, 1_034_452_378]));
    // Environments resolve to their section ordinals (station 0, hangar 1).
    assert_eq!((frames[4].environment, frames[5].environment), (Some(0), Some(1)));
    // The registry rows carry the orientation; a bundle without a world keeps F4's frames.
    assert!(matches!(
        w.registry().frames[&STATION].kind,
        FrameKind::Content { orientation, .. } if orientation == frames[4].orientation
    ));
    let mut plain = bundle_with(world_section());
    plain.sections.pop();
    let f = bundle_frames(&plain).unwrap();
    assert_eq!(f.iter().map(|c| (c.id, c.environment)).collect::<Vec<_>>(), [(1, Some(0)), (2, Some(1))]);
}

#[test]
fn cross_section_references_are_checked() {
    let refuse = |w: WorldSection, why: &str| {
        let e = content(bundle_with(w)).expect_err(why);
        println!("{why}: {e}");
    };
    let mut w = world_section();
    w.frames[4].environment = Some("env/missing.socpak".into());
    refuse(w, "a missing environment");
    let mut w = world_section();
    w.frames[4].environment = Some("ship".into());
    refuse(w, "an id of another kind");
    let mut w = world_section();
    w.frames[4].environment = Some("env/hangar.socpak".into());
    refuse(w, "an environment bound twice");
    let mut w = world_section();
    w.landing_areas[0].frame = 4;
    refuse(w, "a landing area whose frame binds another environment");
    let mut w = world_section();
    w.landing_areas[0].mount = "interior/1:a1".into();
    w.landing_areas[0].pad = "interior/1:a1/pad-guid".into();
    refuse(w, "the pad of another mount");
    let mut w = world_section();
    w.landing_areas[0].guid = "other".into();
    w.landing_areas[0].pad = "interior/0:a1/other".into();
    refuse(w, "a GUID with no pad");
    // A non-canonical orientation is refused, never normalised: a negative w, a norm beyond 2⁶⁰ ± 2³⁴.
    let mut w = world_section();
    w.frames[4].orientation = [-132_059_478, 165_480_767, 194_951_770, -1_034_452_378];
    refuse(w, "a non-canonical sign");
    let mut w = world_section();
    w.frames[4].orientation = [132_059_478, -165_480_767, -194_951_770, 1_034_552_378];
    refuse(w, "a norm off unit");
    // Given frames get the same check.
    let b = bundle_with(world_section());
    let bad = vec![ContentFrame { id: 1, orientation: Quat([0, 0, 0, 1 << 29]), ..ContentFrame::default() }];
    assert!(Content::with_frames(b, [7; 32], &Requirements::rules(), bad).is_err());
}

/// The homogeneous rotation numerators, written out here from the four words (independent of `Quat::numerators`):
/// the rotation of a vector v by q is (w² − |u|²) v + 2 (u·v) u + 2 w (u × v), over q·q.
fn numerators(q: Quat) -> [[i128; 3]; 3] {
    let [x, y, z, w] = q.0.map(i128::from);
    let u = [x, y, z];
    let s = w * w - (x * x + y * y + z * z);
    std::array::from_fn(|i| {
        std::array::from_fn(|j| {
            // Column j is the image of the unit vector e_j.
            let e = |k: usize| i128::from(k == j);
            let dot = u[j];
            let cross = [u[1] * e(2) - u[2] * e(1), u[2] * e(0) - u[0] * e(2), u[0] * e(1) - u[1] * e(0)];
            s * e(i) + 2 * dot * u[i] + 2 * w * cross[i]
        })
    })
}
/// The quantised matrix, re-derived from the stored words with the test's own half-away division.
fn oracle_matrix(q: Quat) -> [[i128; 3]; 3] {
    let n: i128 = q.0.iter().map(|&c| i128::from(c) * i128::from(c)).sum();
    let half = |num: i128, d: i128| {
        let (quo, rem) = (num.div_euclid(d), num.rem_euclid(d));
        if 2 * rem >= d { quo + 1 } else { quo }
    };
    numerators(q).map(|row| {
        row.map(|v| {
            let a = half(v.abs() * (1 << 30), n);
            if v < 0 { -a } else { a }
        })
    })
}
fn oracle_rotate(m: &[[i128; 3]; 3], c: Exact) -> Exact {
    std::array::from_fn(|i| {
        let s: i128 = (0..3).map(|j| m[i][j] * c[j]).sum();
        let (q, r) = (s.div_euclid(1 << 30), s.rem_euclid(1 << 30));
        if 2 * r > 1 << 30 || (2 * r == 1 << 30 && s > 0) { q + 1 } else { q }
    })
}
/// ⌊(N c)ᵢ ÷ q·q⌋, exactly, without a 2¹⁴⁶ product: c split at 2⁴⁰ into limbs.
fn oracle_rotate_t(m: &[[i128; 3]; 3], c: Exact) -> Exact {
    let t = std::array::from_fn(|i| std::array::from_fn(|j| m[j][i]));
    oracle_rotate(&t, c)
}
fn exact_floor(q: Quat, c: Exact) -> Exact {
    let n: i128 = q.0.iter().map(|&c| i128::from(c) * i128::from(c)).sum();
    let num = numerators(q);
    std::array::from_fn(|i| {
        let (hi, lo): (Vec<i128>, Vec<i128>) = c.iter().map(|&v| (v.div_euclid(1 << 40), v.rem_euclid(1 << 40))).unzip();
        let a: i128 = (0..3).map(|j| num[i][j] * hi[j]).sum();
        let b: i128 = (0..3).map(|j| num[i][j] * lo[j]).sum();
        let (aq, ar) = (a.div_euclid(n), a.rem_euclid(n));
        aq * (1 << 40) + (ar * (1 << 40) + b).div_euclid(n)
    })
}
fn eps(c: Exact) -> f64 {
    3f64.sqrt() * 2f64.powi(-31) * c.iter().map(|&v| (v as f64) * (v as f64)).sum::<f64>().sqrt() + 0.5
}

#[test]
fn the_rotated_link_matches_both_oracles() {
    let w = world();
    let q = Quat([132_059_478, -165_480_767, -194_951_770, 1_034_452_378]);
    let t = w.content().frames()[4].translation();
    let m = oracle_matrix(q);
    let mut seed = 0x5eed_f3u64;
    let mut cases: Vec<Exact> = (0..1000)
        .map(|k| {
            let bits = [20, 40, 60, 85][k % 4];
            std::array::from_fn(|_| signed(&mut seed, bits))
        })
        .collect();
    // The route's own offsets: a hangar 10 km out, and a point near the admitted edge.
    cases.push([10_000_000 * 3_600_000, -2_000 * 3_600_000, 500 * 3_600_000]);
    cases.push([(1 << 85) - 1, -(1 << 85) + 1, 1 << 84]);
    for c in cases {
        let vel: [i128; 3] = std::array::from_fn(|i| c[i] >> 30);
        let Some(up) = w.carry(still(c, vel), STATION, L1, &w.spins(0)) else {
            // Only a result beyond the admitted range is refused.
            let r = oracle_rotate(&m, c);
            assert!(!position::in_range(std::array::from_fn(|i| r[i] + t[i])), "refused in range: {c:?}");
            continue;
        };
        // Exactly the quantised matrix's result.
        let r = oracle_rotate(&m, c);
        assert_eq!(up.pos, std::array::from_fn(|i| r[i] + t[i]), "position {c:?}");
        assert_eq!(up.vel, oracle_rotate(&m, vel), "velocity {vel:?}");
        // Within ε(c) of the exact rotation.
        let exact = exact_floor(q, c);
        for i in 0..3 {
            let err = (r[i] - exact[i]).abs() as f64;
            assert!(err <= eps(c) + 1.0, "component {i}: {err} > ε {}", eps(c));
        }
        // Down again: within the round-trip bound.
        let back = w.carry(up, L1, STATION, &w.spins(0)).unwrap();
        let bound = 6.0 * 2f64.powi(-31) * (eps(c) + c.iter().map(|&v| (v as f64).powi(2)).sum::<f64>().sqrt()) + 3f64.sqrt() + 1.0;
        for i in 0..3 {
            assert!(((back.pos[i] - c[i]).abs() as f64) <= bound, "round trip {c:?}: {:?}", back.pos);
        }
        // Orientation composes; body rates are unchanged.
        assert_eq!(up.q, q.compose(Quat::IDENTITY));
        assert_eq!(up.w, [0; 3]);
    }
}

#[test]
fn repeated_round_trips_stay_within_the_closed_form() {
    let w = world();
    let c0: Exact = [10_000_000 * 3_600_000, 0, 0];
    let (a, b) = (3.0 * 2f64.powi(-31), 3f64.sqrt() / 2.0);
    let l = 10_000_000.0 * 3_600_000.0;
    let mut m = still(c0, [0; 3]);
    for _ in 0..100 {
        m = w.carry(m, STATION, L1, &w.spins(0)).unwrap();
        m = w.carry(m, L1, STATION, &w.spins(0)).unwrap();
    }
    let e200 = ((1.0 + a).powi(200) - 1.0) * (l + b / a);
    let drift = (0..3).map(|i| ((m.pos[i] - c0[i]) as f64).powi(2)).sum::<f64>().sqrt();
    println!("UCRULES_F3_DRIFT trips=100 drift_um={:.3} bound_um={:.3}", drift / 3600.0, e200 / 3600.0);
    assert!(drift <= e200 && e200 / 3_600_000.0 <= 2.80);
}

#[test]
fn a_wide_down_path_that_rotates_into_range_succeeds() {
    // A frame 1,000 km along −x, turned 45° about Z. From the root at x = MAX, the difference exceeds the admitted
    // range on x, but the 45° turn spreads it over x and y, each about MAX ÷ √2: admitted.
    let mut b = bundle_with(world_section());
    b.sections.pop();
    let half = std::f64::consts::FRAC_PI_8;
    let q = Quat::normalise([0.0, 0.0, half.sin(), half.cos()]).unwrap();
    let frames = vec![ContentFrame { id: 1, translation_um: [-1_000_000_000_000, 0, 0], orientation: q, ..ContentFrame::default() }];
    let c = Arc::new(Content::with_frames(b, [7; 32], &Requirements::rules(), frames).unwrap());
    let w = World::<Reference>::new(c, UniverseSeed([2; 32])).unwrap();
    let p: Exact = [position::MAX, 0, 0];
    let t = w.content().frames()[0].translation();
    assert!(p[0] - t[0] > position::MAX);
    let local = w.carry(still(p, [0; 3]), ROOT, 1, &w.spins(0)).expect("the rotated result is admitted");
    assert!(position::in_range(local.pos));
    assert_eq!(local.pos, oracle_rotate_t(&oracle_matrix(q), [p[0] - t[0], 0, 0]));
}

#[test]
fn every_link_is_admitted_not_only_the_destination() {
    // Two identity-oriented siblings, each translated +1 µm from the root: from one to the other at MAX, the parent
    // step exceeds the range although the destination would fit.
    let mut b = bundle_with(world_section());
    b.sections.pop();
    let frames = vec![
        ContentFrame { id: 1, translation_um: [1, 0, 0], ..ContentFrame::default() },
        ContentFrame { id: 2, translation_um: [1, 0, 0], ..ContentFrame::default() },
    ];
    let c = Arc::new(Content::with_frames(b, [7; 32], &Requirements::rules(), frames).unwrap());
    let w = World::<Reference>::new(c, UniverseSeed([2; 32])).unwrap();
    let m = still([position::MAX, 0, 0], [0; 3]);
    assert!(w.carry(m, 1, 2, &w.spins(0)).is_none(), "refused at the parent");
    // A velocity component at exactly 2⁶⁶ is inside the inclusive bound.
    let v = still([0; 3], [1 << 66, 0, 0]);
    assert!(w.carry(v, 1, 2, &w.spins(0)).is_some());
    let v = still([0; 3], [(1 << 66) + 1, 0, 0]);
    assert!(w.carry(v, 1, 2, &w.spins(0)).is_none());
}

#[test]
fn encoding_v3_round_trips_and_refuses_other_words() {
    let w = world();
    let bytes = w.encode();
    let d = encoding::decode(&bytes).unwrap();
    assert_eq!(d.registry.frames, w.registry().frames);
    assert!(World::<Reference>::restore(w.content().clone(), w.seed(), &bytes, 0).is_ok());
    // Change one content frame's orientation by one quantum: the words stay valid, but the content refuses them.
    let mut r = d.registry.clone();
    if let FrameKind::Content { orientation, .. } = &mut r.frames.get_mut(&STATION).unwrap().kind {
        orientation.0[3] += 1;
    }
    let one = encoding::encode(&r, d.entities.iter());
    assert!(encoding::decode(&one).is_ok());
    assert!(World::<Reference>::restore(w.content().clone(), w.seed(), &one, 0).is_err());
    // A root with a non-identity word, and a non-canonical content orientation, are malformed rows.
    let tamper = |frame: u32, words: [i32; 4]| {
        let mut r = d.registry.clone();
        match &mut r.frames.get_mut(&frame).unwrap().kind {
            FrameKind::Content { orientation, .. } => orientation.0 = words,
            _ => unreachable!(),
        }
        encoding::encode(&r, d.entities.iter())
    };
    assert!(encoding::decode(&tamper(STATION, [-132_059_478, 165_480_767, 194_951_770, -1_034_452_378])).is_err());
    assert!(encoding::decode(&tamper(STATION, [0; 4])).is_err());
    // The root row's words sit after its translation: byte-patch them.
    let mut root = bytes.clone();
    let at = root
        .windows(16)
        .position(|win| win == [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 64])
        .unwrap();
    root[at] = 1;
    assert!(encoding::decode(&root).is_err());
}

/// The shape checks on caller-given frames (reachable only here): a repeated id and a parent that is not earlier.
/// A small terrain on a body path: 2 × 1 samples.
fn terrain_on(body: Vec<uc_pack::world::Segment>) -> Section {
    use uc_pack::world::{Field, Interpreted, Model, Provenance, Raw};
    let raw = |s: &str| Raw::parse_decimal(s).unwrap();
    let t = uc_pack::Terrain {
        body,
        width: 2,
        height: 1,
        samples: vec![16_384, 65_535],
        negative_offset: Interpreted::new(Field::TerrainOffset, raw("0.25"), Model::Fraction, Provenance::Declared, 0).unwrap(),
        scale_h: Interpreted::new(Field::TerrainScale, raw("4096"), Model::Metres, Provenance::Declared, 0).unwrap(),
        projection: uc_pack::terrain::Projection::N7ContainingTexel,
        projection_provenance: Provenance::Declared,
        projection_note: 0,
        notes: vec!["test".into()],
    };
    Section::new(uc_pack::world::path_id(&t.body), Body::Terrain(t))
}

/// WP-F3 §6 (PR 2): a terrain names a body frame of the world section, one per body, and the content finds it by
/// content frame.
#[test]
fn terrain_sections_are_checked_against_the_world() {
    let w = world_section();
    let body = w.frames[2].path.clone();
    let mut b = bundle_with(w.clone());
    b.sections.push(terrain_on(body.clone()));
    let c = content(b).unwrap();
    // World frame 2 is content frame 3.
    let t = c.terrain(3).unwrap();
    assert_eq!(t.body, body);
    assert!(c.terrain(4).is_none() && c.terrain(0).is_none());
    // The containing texel of Cry +X (pack +Y) is column 0: sample 16,384, 0.0156 m above the reference sphere.
    assert_eq!(crate::terrain::sample(t, [0.0, 1.0, 0.0]), Some((16_384, 15_625)));
    // A lagrange point is not a body; an unknown path; a terrain without a world.
    let mut b = bundle_with(w.clone());
    b.sections.push(terrain_on(w.frames[3].path.clone()));
    assert!(content(b).unwrap_err().contains("not a body"));
    let mut b = bundle_with(w.clone());
    b.sections.push(terrain_on(vec![uc_pack::world::Segment::container("nowhere")]));
    assert!(content(b).unwrap_err().contains("no such world frame"));
    // A malformed terrain built directly, not decoded, is refused by its own contract (review r1).
    let mut bad_id = terrain_on(body.clone());
    bad_id.id = "Hurston".into();
    let mut bad_dims = terrain_on(body.clone());
    if let Body::Terrain(t) = &mut bad_dims.body {
        t.samples.pop();
    }
    let mut bad_value = terrain_on(body.clone());
    if let Body::Terrain(t) = &mut bad_value.body {
        t.scale_h.si += 1;
    }
    for (bad, why) in [(bad_id, "canonical form"), (bad_dims, "samples"), (bad_value, "")] {
        let mut b = bundle_with(w.clone());
        b.sections.push(bad);
        let e = content(b).unwrap_err();
        assert!(e.starts_with("terrain section") && e.contains(why), "{e}");
    }
    let mut b = bundle_with(w);
    b.sections.retain(|s| s.body.kind() != uc_pack::Kind::World);
    b.sections.push(terrain_on(body));
    assert!(content(b).unwrap_err().contains("needs the world section"));
}

#[test]
fn caller_frames_are_checked_for_shape() {
    let f = |id, parent| ContentFrame { id, parent, ..ContentFrame::default() };
    let b = || Bundle { sections: vec![] };
    let rules = Requirements { ship: vec![], environment: vec![], session: vec![] };
    assert!(Content::with_frames(b(), [0; 32], &rules, vec![f(1, 0), f(2, 1)]).is_ok());
    assert!(Content::with_frames(b(), [0; 32], &rules, vec![f(1, 0), f(1, 0)]).is_err());
    assert!(Content::with_frames(b(), [0; 32], &rules, vec![f(1, 5)]).is_err());
}

/// Review r1: the gravity walk is position-only, so a rotating ship's rate never makes a query out of range.
#[test]
fn a_rotating_ship_frame_does_not_decide_gravity() {
    let mut w = world();
    let create = Op::Create(Create {
        id: Some(PersistId(1)),
        kind: Kind::Ship,
        frame: STATION,
        content: 0,
        pos_mm: [0; 3],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    assert_eq!(w.apply(&create, Tick(0)).code, Code::Applied);
    let ship_frame = *w.registry().frames.iter().find(|(_, f)| matches!(f.kind, FrameKind::Ship { .. })).unwrap().0;
    // An admissible rate, set through the encoding.
    let mut d = encoding::decode(&w.encode()).unwrap();
    d.entities.get_mut(&PersistId(1)).unwrap().angular = [0, 0, 1 << 30];
    let bytes = encoding::encode(&d.registry, d.entities.iter());
    let w = World::<Reference>::restore(w.content().clone(), w.seed(), &bytes, 0).unwrap();
    // Beyond the rotating-link offset bound (2⁵² s-units), yet in range: the walk continues to the station's chain.
    assert_eq!(w.gravity_source(ship_frame, [(1 << 52) + 1, 0, 0], 0), GravitySource::Zero);
}

#[test]
fn the_gravity_source_follows_the_decision_table() {
    // WP-F3 §5.3 as WP-F5 §3.1 amends it: rows 1–2 add "within R_out"; rows 4–5 follow the client's grid rule.
    let w = world();
    let um = |v: [i64; 3]| position::from_um(v);
    // Row 4: the hangar's declared WholeFrame grid, nonzero and not inheriting, governs anywhere in the hangar frame.
    assert_eq!(
        w.gravity_source(HANGAR, um([9_000_000_000, 0, 0]), 0),
        GravitySource::Grid { frame: HANGAR, gravity_um_s2: [0, 0, -9_810_000] }
    );
    // Row 5: the station's zero inheriting box passes the walk on: L1's zero inheriting sphere, the star, the system:
    // Zero (row 7).
    assert_eq!(w.gravity_source(STATION, [0; 3], 0), GravitySource::Zero);
    // Row 1: inside the body grid and within R_out (1,080 km): Body, although its grid's vector is zero and inherits.
    assert_eq!(
        w.gravity_source(3, um([1_079_999_999_999, 0, 0]), 0),
        GravitySource::Body { frame: 3, surface_um_s2: -9_810_000 }
    );
    let r_out = 1_080_000_000_000i128 * 3_600;
    assert!(matches!(w.gravity_source(3, [r_out, 0, 0], 0), GravitySource::Body { .. }));
    // Row 2: inside the grid but beyond R_out, and outside the grid: the parent's source (Zero up the chain).
    assert_eq!(w.gravity_source(3, [r_out + 1, 0, 0], 0), GravitySource::Zero);
    assert_eq!(w.gravity_source(3, um([1_999_999_999_999, 0, 0]), 0), GravitySource::Zero);
    let r = 2_000_000_000_000i128 * 3_600;
    assert_eq!(w.gravity_source(3, [r + 1, 0, 0], 0), GravitySource::Zero);
    // A distant admitted point, 2⁸⁰ s-units out: decided per axis, no overflow.
    assert_eq!(w.gravity_source(3, [1 << 80, 1 << 80, 1 << 80], 0), GravitySource::Zero);
    // Row 5 changed (WP-F5): a zero, non-inheriting box no longer gives Zero; it takes its parent's gravity. Under an L1
    // with an authored, non-inheriting vector the station's face and one µm beyond both reach L1 (row 4).
    let mut ws = world_section();
    ws.frames[4].grid.as_mut().unwrap().inherit_gravity = false;
    let l1 = ws.frames[3].grid.as_mut().unwrap();
    l1.gravity_um_s2 = [0, 0, -1];
    l1.inherit_gravity = false;
    let w2 = World::<Reference>::new(content(bundle_with(ws)).unwrap(), UniverseSeed([2; 32])).unwrap();
    let l1_grid = GravitySource::Grid { frame: L1, gravity_um_s2: [0, 0, -1] };
    assert_eq!(w2.gravity_source(STATION, um([500_000_000, 0, 0]), 0), l1_grid);
    assert_eq!(w2.gravity_source(STATION, um([500_000_001, 0, 0]), 0), l1_grid);
    // A nonzero, inheriting grid takes its parent's: L1 inherits, so its own vector is passed over to Zero.
    let mut ws = world_section();
    ws.frames[3].grid.as_mut().unwrap().gravity_um_s2 = [0, 0, -1];
    let w3 = World::<Reference>::new(content(bundle_with(ws)).unwrap(), UniverseSeed([2; 32])).unwrap();
    assert_eq!(w3.gravity_source(STATION, [0; 3], 0), GravitySource::Zero);
    // A nonzero, non-inheriting grid overrides its parent's: the station's own vector wins over L1's.
    let mut ws = world_section();
    let station = ws.frames[4].grid.as_mut().unwrap();
    station.gravity_um_s2 = [0, 0, -2];
    station.inherit_gravity = false;
    let l1 = ws.frames[3].grid.as_mut().unwrap();
    l1.gravity_um_s2 = [0, 0, -1];
    l1.inherit_gravity = false;
    let w3b = World::<Reference>::new(content(bundle_with(ws)).unwrap(), UniverseSeed([2; 32])).unwrap();
    assert_eq!(w3b.gravity_source(STATION, [0; 3], 0), GravitySource::Grid { frame: STATION, gravity_um_s2: [0, 0, -2] });
    // A rotated, translated child inside a body grid: put the station under the body, 1,000 km out (below R_out);
    // its origin lies within the body's range only if the walk carries the position into the body's coordinates.
    let mut ws = world_section();
    ws.frames[4].parent = Some(2);
    ws.frames[4].translation_um = [1_000_000_000_000, 0, 0];
    let w4 = World::<Reference>::new(content(bundle_with(ws)).unwrap(), UniverseSeed([2; 32])).unwrap();
    assert!(matches!(w4.gravity_source(STATION, [0; 3], 0), GravitySource::Body { frame: 3, .. }));
    // 999 km along the station's rotated local x leaves R_out from the body's centre: the body passes the walk on.
    assert_eq!(w4.gravity_source(STATION, um([999_000_000_000, 0, 0]), 0), GravitySource::Zero);
    // Out of range at some step.
    let mut b = bundle_with(world_section());
    b.sections.pop();
    let frames = vec![ContentFrame { id: 1, translation_um: [1, 0, 0], ..ContentFrame::default() }];
    let c = Arc::new(Content::with_frames(b, [7; 32], &Requirements::rules(), frames).unwrap());
    let w5 = World::<Reference>::new(c, UniverseSeed([2; 32])).unwrap();
    assert_eq!(w5.gravity_source(1, [position::MAX, 0, 0], 0), GravitySource::OutOfRange);
}
