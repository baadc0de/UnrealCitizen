//! WP-F8 §10 PR 2, "The prepared start" (§8) on synthetic vehicle packs: exact seat resolution, the initial support query
//! (competing floors, a floor just below the end, a sloped floor, the seam within half a millimetre), the first tick
//! executed (the ledge), the start facing, and blocked or floorless exits refused.
use uc_pack::interior::{Grid, Interior, Owner, Seat};
use uc_pack::{Actor, Layer, Object, Pack, Point, Pose, PoseKind, Transform, Triangle};
use uc_rules::walk::start::{PlayerStart, exit_facing, prepared_start};

const SEAT: &str = "child/3:TEST_Seat_Pilot/pos_sit_pilot";
const Q1: i32 = 1 << 30;

fn player() -> Actor {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap()
}
fn quad(a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]) -> Vec<Triangle> {
    vec![[a, b, c], [a, c, d]]
}
fn level(z: i32, lo: [i32; 2], hi: [i32; 2]) -> Vec<Triangle> {
    quad([lo[0], lo[1], z], [hi[0], lo[1], z], [hi[0], hi[1], z], [lo[0], hi[1], z])
}
fn object(id: &str, triangles: Vec<Triangle>) -> Object {
    Object { id: id.into(), layer: Layer::Deck, triangles, aperture: None, open_triangles: None }
}
/// A vehicle of `objects` with one `Seat` pose (at the origin) whose exit end is `exit_um` facing `rotation`, under
/// −9.81 m/s² over the whole frame.
fn vehicle(objects: Vec<Object>, exit_um: [i32; 3], rotation: [i32; 4]) -> (Pack, Interior) {
    let pose = Pose {
        id: SEAT.into(),
        kind: PoseKind::Seat,
        initial: Transform { origin: Point::from([0, 0, 0]), axes: [Point::from([1_000_000, 0, 0]), Point::from([0, 1_000_000, 0]), Point::from([0, 0, 1_000_000])] },
        motion: None,
        dimensions_mm: None,
    };
    let pack = Pack { frame: "vehicle".into(), objects, apertures: vec![], poses: vec![pose], supports: vec![] };
    let mut interior = Interior::inert(Owner::Vehicle, 0);
    interior.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    interior.seats = vec![Seat {
        pose: 0,
        enter_ticks: 1,
        retract_ticks: 0,
        select_ticks: 1,
        deselect_ticks: 1,
        deploy_ticks: 0,
        exit_ticks: 1,
        exit_position_um: exit_um,
        exit_rotation: rotation,
    }];
    interior.provenance = interior.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    (pack, interior)
}
fn start(objects: Vec<Object>, exit_um: [i32; 3]) -> Result<PlayerStart, String> {
    let (p, i) = vehicle(objects, exit_um, [0, 0, 0, Q1]);
    prepared_start(&p, &i, &player(), SEAT)
}
fn floor(z: i32) -> Object {
    object("floor", level(z, [-5_000, -5_000], [5_000, 5_000]))
}

/// Finding r14-2: the full pose id resolves; the bone name alone matches none and is refused, naming the candidates.
#[test]
fn exact_seat_resolution() {
    let (p, i) = vehicle(vec![floor(0)], [0, 0, 0], [0, 0, 0, Q1]);
    let s = prepared_start(&p, &i, &player(), SEAT).expect("the full id resolves");
    assert_eq!(s.seat, SEAT);
    assert_eq!(s.feet_mm, [0, 0, 0]);
    assert_eq!(s.support[0], 0, "on the floor");
    let e = prepared_start(&p, &i, &player(), "pos_sit_pilot").unwrap_err();
    assert!(e.contains("names no Seat pose") && e.contains(SEAT), "{e}");
}

/// Finding r14-6: of two level floors 200 mm apart within the interval the higher is taken; one 591 mm above the end is
/// ignored; a floor 2 mm below the end is selected (the feet on it).
#[test]
fn competing_floors() {
    let lower = object("lower", level(-200, [-2_000, -2_000], [2_000, 2_000]));
    let upper = object("upper", level(0, [-2_000, -2_000], [2_000, 2_000]));
    let s = start(vec![lower, upper], [0, 0, 100_000]).unwrap();
    assert_eq!((s.support[0], s.feet_mm), (1, [0, 0, 0]), "the higher floor");
    // A plate 591 mm above the end, met by the probe at its start (`e_z + g + 1 mm`), is not a support: the query takes
    // the floor below and the start is then refused only because the standing capsule meets the plate.
    let high = object("high", level(691, [-2_000, -2_000], [2_000, 2_000]));
    let e = start(vec![floor(100), high], [0, 0, 100_000]).unwrap_err();
    assert!(e.contains("blocked") && e.contains("object: 1"), "the plate 591 mm above the end not taken: {e}");
    let s = start(vec![floor(-2)], [0, 0, 0]).unwrap();
    assert_eq!(s.feet_mm, [0, 0, -2], "a floor 2 mm below the end");
}

/// A sloped floor (30°) under the end: the feet on its plane at the rounded `x`, `y`, at most 1 mm above it.
#[test]
fn a_sloped_floor() {
    // z = x · tan 30° ≈ 0.57735 x, from integer vertices (577.35 mm per metre).
    let ramp = object("ramp", quad([-3_000, -3_000, -1_732], [3_000, -3_000, 1_732], [3_000, 3_000, 1_732], [-3_000, 3_000, -1_732]));
    let s = start(vec![ramp], [400_400, 0, 231_000]).unwrap_or_else(|e| panic!("{e}"));
    assert_eq!(&s.feet_mm[..2], &[400, 0]);
    let plane = 400.0 * 1_732.0 / 3_000.0;
    let above = s.feet_mm[2] as f64 - plane;
    assert!((0.0..=1.0).contains(&above), "{} mm above the plane", above);
}

/// Findings r15-3, r16-7: a level floor of two coplanar triangles sharing the oblique edge `2x + y = 2,999` mm; an exit
/// end at `(999.6, 999.6)` mm is on the `−` side, its rounded `(1000, 1000)` on the `+` side — refused, naming both; at
/// `(999.3, 999.3)` (rounded to `(999, 999)`, both `−`) accepted.
#[test]
fn the_seam_within_half_a_millimetre() {
    let a = [1_500, -1, 0];
    let b = [500, 1_999, 0];
    let tris: Vec<Triangle> = vec![[[-5_000, -5_000, 0], a, b], [[-5_000, -5_000, 0], b, [-5_000, 5_000, 0]], [a, [5_000, -5_000, 0], [5_000, 5_000, 0]], [a, [5_000, 5_000, 0], b]];
    let e = start(vec![object("floor", tris.clone())], [999_600, 999_600, 0]).unwrap_err();
    assert!(e.contains("seam") && e.contains("[0, 0, 0]") && e.contains("[0, 0, 3]"), "{e}");
    let s = start(vec![object("floor", tris)], [999_300, 999_300, 0]).unwrap();
    assert_eq!(s.feet_mm, [999, 999, 0]);
    assert_eq!(s.support, [0, 0, 0]);
}

/// Finding r32-5: an exit end at floor height 100 mm beyond a flat ledge — the initial query (a full leg gap down) meets
/// the ledge's edge, but the first tick does not land on it: refused; an end over the ledge's tread accepted, landing.
#[test]
fn the_first_tick_is_executed() {
    let ledge = || object("ledge", [level(300, [-3_000, -3_000], [0, 3_000]), quad([0, -3_000, 0], [0, 3_000, 0], [0, 3_000, 300], [0, -3_000, 300])].concat());
    let e = start(vec![ledge()], [100_000, 0, 300_000]).unwrap_err();
    assert!(e.contains("does not land"), "{e}");
    let s = start(vec![ledge()], [-500_000, 0, 300_000]).unwrap();
    assert_eq!((s.support[0], s.feet_mm), (0, [-500, 0, 300]));
}

/// Finding r20-6: an exit end pitched 30° and rolled 10° keeps the heading of its forward axis; one facing straight down
/// is refused by name.
#[test]
fn the_start_facing() {
    // Yaw 40°, then pitch 30° (nose down), then roll 10°: q = q_yaw · q_pitch · q_roll.
    let axis = |a: [f64; 3], deg: f64| {
        let h = deg.to_radians() / 2.0;
        [a[0] * h.sin(), a[1] * h.sin(), a[2] * h.sin(), h.cos()]
    };
    let mul = |p: [f64; 4], q: [f64; 4]| {
        [
            p[3] * q[0] + p[0] * q[3] + p[1] * q[2] - p[2] * q[1],
            p[3] * q[1] - p[0] * q[2] + p[1] * q[3] + p[2] * q[0],
            p[3] * q[2] + p[0] * q[1] - p[1] * q[0] + p[2] * q[3],
            p[3] * q[3] - p[0] * q[0] - p[1] * q[1] - p[2] * q[2],
        ]
    };
    let q = mul(mul(axis([0.0, 0.0, 1.0], 40.0), axis([0.0, 1.0, 0.0], 30.0)), axis([1.0, 0.0, 0.0], 10.0));
    let raw = q.map(|c| (c * f64::from(Q1)).round() as i32);
    let facing = exit_facing(raw).unwrap();
    assert!((i64::from(facing) - 40_000_000).abs() <= 2, "heading {facing} µdeg");
    let (p, i) = vehicle(vec![floor(0)], [0, 0, 0], raw);
    assert_eq!(prepared_start(&p, &i, &player(), SEAT).unwrap().facing_udeg, facing);
    let down = axis([0.0, 1.0, 0.0], 90.0).map(|c| (c * f64::from(Q1)).round() as i32);
    let (p, i) = vehicle(vec![floor(0)], [0, 0, 0], down);
    let e = prepared_start(&p, &i, &player(), SEAT).unwrap_err();
    assert!(e.contains("faces straight up or down") && e.contains(SEAT), "{e}");
}

/// A blocked exit end (a box over it) and one with no floor within the span are refused.
#[test]
fn blocked_or_floorless() {
    let pillar = object("pillar", [level(1_000, [-200, -200], [200, 200]), quad([-200, -200, 0], [200, -200, 0], [200, -200, 1_000], [-200, -200, 1_000])].concat());
    let e = start(vec![floor(0), pillar], [0, 0, 0]).unwrap_err();
    assert!(e.contains("blocked") || e.contains("stance clearance"), "{e}");
    let e = start(vec![floor(-1_000)], [0, 0, 0]).unwrap_err();
    assert!(e.contains("no floor"), "{e}");
}
