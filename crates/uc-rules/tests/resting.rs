//! WP-F8 §8 (finding r12-3): `placement::resting`, the resting transform of a placement — the `Pad` pose's orientation
//! and the translation that puts the lowest gear point 1 mm above the `Deck` surface under it, every gear point at most
//! 2 mm below the surface under it (Declared until F7's rest rule).
use uc_pack::{Layer, Object, Pack, Pose, PoseKind, Support, Transform, Triangle};
use uc_rules::placement::{deck_below, pad_orientation, resting};

fn quad(a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]) -> Vec<Triangle> {
    vec![[a, b, c], [a, c, d]]
}
fn env(extra: Vec<Object>, axes: [[i32; 3]; 3]) -> Pack {
    let mut objects = vec![Object {
        id: "floor".into(),
        layer: Layer::Deck,
        triangles: quad([-20_000, -20_000, 0], [20_000, -20_000, 0], [20_000, 20_000, 0], [-20_000, 20_000, 0]),
        aperture: None,
        open_triangles: None,
    }];
    objects.extend(extra);
    Pack {
        frame: "env".into(),
        objects,
        apertures: vec![],
        poses: vec![Pose { id: "pad".into(), kind: PoseKind::Pad, initial: Transform { origin: [100, 200, 50], axes }, motion: None, dimensions_mm: None }],
        supports: vec![],
    }
}
fn ship() -> Pack {
    let s = |id: &str, point: [i32; 3]| Support { id: id.into(), point };
    Pack {
        frame: "ship".into(),
        objects: vec![],
        apertures: vec![],
        poses: vec![],
        supports: vec![s("nose", [3_000, 0, -1_200]), s("left", [-2_000, 1_500, -1_000]), s("right", [-2_000, -1_500, -1_000])],
    }
}
const IDENTITY: [[i32; 3]; 3] = [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]];

/// On a level floor: the pad's origin in plan, the lowest gear point (the nose, 1.2 m below the root) 1 mm above the floor,
/// the others 201 mm above it; the pad's orientation.
#[test]
fn a_ship_rests_on_its_gear() {
    let (r, clearance) = resting(&ship(), &env(vec![], IDENTITY), "pad").unwrap();
    assert_eq!(r.t_um, [100_000, 200_000, 1_201_000]);
    assert_eq!(r.lowest, 0);
    assert_eq!(clearance, vec![1_000, 201_000, 201_000]);
    assert_eq!(r.q, pad_orientation(&IDENTITY).unwrap());
    // A pad turned 90° about +Z: the gear points turned with it, the same heights.
    let yaw = [[0, 1_000_000, 0], [-1_000_000, 0, 0], [0, 0, 1_000_000]];
    let (r, _) = resting(&ship(), &env(vec![], yaw), "pad").unwrap();
    assert_eq!(r.t_um, [100_000, 200_000, 1_201_000]);
    let fwd = r.q.matrix().rotate([1 << 30, 0, 0]);
    assert!(fwd[0].abs() < 2 && (fwd[1] - (1 << 30)).abs() < 2, "+X turned onto +Y: {fwd:?}");
}

/// A raised plate under one rear gear point that the lowest point does not see: that point would sink more than 2 mm into
/// it — refused by name; a missing pad and a ship without gear refused.
#[test]
fn a_sunk_gear_point_is_refused() {
    let plate = Object {
        id: "plate".into(),
        layer: Layer::Deck,
        triangles: quad([-2_500, 1_000, 205], [-1_500, 1_000, 205], [-1_500, 2_000, 205], [-2_500, 2_000, 205]),
        aperture: None,
        open_triangles: None,
    };
    let e = resting(&ship(), &env(vec![plate.clone()], IDENTITY), "pad").unwrap_err();
    assert!(e.contains("gear point 1 (left)") && (e.contains("below the Deck surface") || e.contains("buried 4000 µm")), "{e}");
    // 203 mm: 2 mm below the gear point's 201 mm is accepted.
    let mut low = plate;
    for t in &mut low.triangles {
        for p in t.iter_mut() {
            p[2] = 203;
        }
    }
    assert!(resting(&ship(), &env(vec![low], IDENTITY), "pad").is_ok());
    assert!(resting(&ship(), &env(vec![], IDENTITY), "nowhere").unwrap_err().contains("no Pad pose"));
    let mut bare = ship();
    bare.supports.clear();
    assert!(resting(&bare, &env(vec![], IDENTITY), "pad").unwrap_err().contains("no gear supports"));
    assert_eq!(deck_below(&env(vec![], IDENTITY), 0, 0, 1_000), Some(0));
    assert_eq!(deck_below(&env(vec![], IDENTITY), 0, 0, -1), None, "nothing at or below the start above the floor");
}
/// Review r1 of PR #107, finding 5: a gear point buried more than a metre — on a ship whose root stands 3 m above its
/// gear, a raised deck (one solid: its top 1.5 m above a rear gear point, its underside below it; the secondary ray had
/// started only 1 m above the point and found the underside) — refused by name; a ceiling plate above the gear is not a
/// buried deck, nor a roof skin above the root.
#[test]
fn a_gear_point_buried_deeper_than_a_metre_is_refused() {
    let tall = tall();
    let e = resting(&tall, &env(vec![slab("raised", 100, 1_700, [-2_600, 900], [-1_400, 2_100], true)], IDENTITY), "pad").unwrap_err();
    assert!(e.contains("gear point 1 (left)") && e.contains("buried 1499000 µm in the raised Deck raised"), "{e}");
    assert!(resting(&tall, &env(vec![skin("ceiling", 1_700, false)], IDENTITY), "pad").is_ok(), "a ceiling above the gear");
    assert!(resting(&tall, &env(vec![skin("roof", 3_500, true)], IDENTITY), "pad").is_ok(), "a roof above the root");
}
/// A level rectangle at `z`, its normal up (`true`) or down.
fn level_xy(z: i32, lo: [i32; 2], hi: [i32; 2], up: bool) -> Vec<Triangle> {
    let (a, b, c, d) = ([lo[0], lo[1], z], [hi[0], lo[1], z], [hi[0], hi[1], z], [lo[0], hi[1], z]);
    if up { quad(a, b, c, d) } else { quad(a, d, c, b) }
}

/// The ship with its gear 3 m below its root.
fn tall() -> Pack {
    let mut tall = ship();
    for s in &mut tall.supports {
        s.point[2] -= 2_000;
    }
    tall
}
/// One `Deck` object: a level box from `under` to `top` over the plan rectangle, its faces wound outward (`out`) or inward.
fn slab(id: &str, under: i32, top: i32, lo: [i32; 2], hi: [i32; 2], out: bool) -> Object {
    let triangles = [level_xy(top, lo, hi, out), level_xy(under, lo, hi, !out)].concat();
    Object { id: id.into(), layer: Layer::Deck, triangles, aperture: None, open_triangles: None }
}
/// One level `Deck` face over the rear-left gear point.
fn skin(id: &str, z: i32, up: bool) -> Object {
    Object { id: id.into(), layer: Layer::Deck, triangles: level_xy(z, [-2_600, 900], [-1_400, 2_100], up), aperture: None, open_triangles: None }
}

/// Review r2 of PR #107, finding 4: a thick raised deck — one solid, its top 3.5 m up (above the ship root at 3.2 m), its
/// underside 0.1 m up (below the rear gear point at 0.2 m) — encloses the gear point and is refused by name, with no root
/// height bounding the test. The object's crossings of the vertical tell a solid from an overhead roof (odd above and odd
/// at or below), whatever its winding and when the line runs along a shared diagonal edge; a box standing on the floor
/// (its underside on the floor's surface) encloses. Controls: a roof slab above the root, a lone roof skin over the floor
/// (the C2 hangar's case: `walk_real.rs`'s `c2_prepared_start` rests the C2 on its pad), a top and an underside that are
/// separate objects (neither encloses alone).
#[test]
fn a_gear_point_inside_a_thick_deck_rising_above_the_root_is_refused() {
    let tall = tall();
    let (lo, hi) = ([-2_600, 900], [-1_400, 2_100]);
    let refused = |o: Object| resting(&tall, &env(vec![o], IDENTITY), "pad").unwrap_err();
    let e = refused(slab("thick", 100, 3_500, lo, hi, true));
    assert!(e.contains("gear point 1 (left)") && e.contains("buried 3299000 µm in the raised Deck thick"), "{e}");
    assert!(refused(slab("inward", 100, 3_500, lo, hi, false)).contains("buried 3299000 µm"), "wound inward");
    // The gear point's plan position (−1,900, 1,700) mm lies on the faces' diagonal from (−2,600, 1,000) to (−1,200, 2,400).
    assert!(refused(slab("edge", 100, 3_500, [-2_600, 1_000], [-1_200, 2_400], true)).contains("buried 3299000 µm"), "on an edge");
    assert!(refused(slab("box", 0, 3_500, lo, hi, true)).contains("buried 3299000 µm"), "a box on the floor");
    let ok = |o: Vec<Object>| resting(&tall, &env(o, IDENTITY), "pad").is_ok();
    assert!(ok(vec![slab("roof", 3_400, 3_600, lo, hi, true)]), "a roof slab");
    assert!(ok(vec![skin("skin", 112_000, true)]), "a roof skin over the floor");
    assert!(ok(vec![skin("top", 3_500, true), skin("under", 100, false)]), "a top and an underside apart");
}

/// Astra r3 of PR #107, finding 14: the crossings are compared as exact rationals. The thick deck around the rear gear
/// point (top 3.5 m, underside 0.1 m) gains, in the same object, a flat face at 2 m and a face crossing the gear's
/// vertical 0.4 µm above it (integer-millimetre vertices): three crossings above, one below — enclosed, refused. Rounded
/// to the micrometre the two merged and the parity flipped, accepting the buried point.
#[test]
fn crossings_under_a_micrometre_apart_stay_two() {
    let tall = tall();
    let mut thick = slab("thick", 100, 3_500, [-2_600, 900], [-1_400, 2_100], true);
    thick.triangles.extend(level_xy(2_000, [-2_600, 900], [-1_400, 2_100], true));
    // A face 2000 mm high along y = 1699 mm, rising 1 mm over 2,500 mm: 2000.0004 mm at the gear's (−1900, 1700) mm.
    thick.triangles.push([[-5_000, 1_699, 2_000], [5_000, 1_699, 2_000], [-1_900, 4_199, 2_001]]);
    let e = resting(&tall, &env(vec![thick], IDENTITY), "pad").unwrap_err();
    assert!(e.contains("gear point 1 (left)") && e.contains("buried"), "{e}");
}
