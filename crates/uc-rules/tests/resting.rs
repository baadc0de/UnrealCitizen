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
/// gear, a raised deck whose upward-facing top lies
/// 1.5 m above a rear gear point (the secondary ray had started only 1 m above the point and found the floor below) —
/// refused by name; a ceiling plate facing down above the gear is not a buried deck, nor a roof above the root.
#[test]
fn a_gear_point_buried_deeper_than_a_metre_is_refused() {
    let top = |z: i32| Object { id: "raised".into(), layer: Layer::Deck, triangles: level_xy(z, [-2_600, 900], [-1_400, 2_100], true), aperture: None, open_triangles: None };
    let mut tall = ship();
    for s in &mut tall.supports {
        s.point[2] -= 2_000;
    }
    let e = resting(&tall, &env(vec![top(1_700)], IDENTITY), "pad").unwrap_err();
    assert!(e.contains("gear point 1 (left)") && e.contains("buried"), "{e}");
    let ceiling = Object { id: "ceiling".into(), layer: Layer::Deck, triangles: level_xy(1_700, [-2_600, 900], [-1_400, 2_100], false), aperture: None, open_triangles: None };
    assert!(resting(&tall, &env(vec![ceiling], IDENTITY), "pad").is_ok(), "a downward-facing surface above the gear");
    assert!(resting(&tall, &env(vec![top(3_500)], IDENTITY), "pad").is_ok(), "an upward-facing roof above the root");
}
/// A level rectangle at `z`, its normal up (`true`) or down.
fn level_xy(z: i32, lo: [i32; 2], hi: [i32; 2], up: bool) -> Vec<Triangle> {
    let (a, b, c, d) = ([lo[0], lo[1], z], [hi[0], lo[1], z], [hi[0], hi[1], z], [lo[0], hi[1], z]);
    if up { quad(a, b, c, d) } else { quad(a, d, c, b) }
}
