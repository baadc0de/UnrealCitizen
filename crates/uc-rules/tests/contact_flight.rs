//! WP-F4 PR 2: hull contact against a content frame's environment (§6). Scenes are built in code: a hull box of chosen
//! extents (from two hull triangles spanning it) and environments of decks and walls.
#[path = "support/frames.rs"]
mod frames;
use std::sync::Arc;
use uc_pack::{Aperture, Body, Bundle, Layer, Object, Pack, Section, flight::Flight};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, Create, Fence, Incarnation, Kind, Op, Requirements, World,
    flight::{Demand, Mode, Quat},
    hull, position,
};

type P = [i32; 3];
fn synthetic() -> Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap()
}
fn obj(id: &str, layer: Layer, tris: Vec<[P; 3]>) -> Object {
    Object {
        id: id.into(),
        layer,
        triangles: tris,
        aperture: None,
        open_triangles: None,
    }
}
fn pack(objects: Vec<Object>, apertures: Vec<Aperture>) -> Pack {
    Pack {
        frame: "f".into(),
        objects,
        apertures,
        poses: vec![],
        supports: vec![],
    }
}
/// A hull box centred at `c` with half extents `h` (mm), from two hull triangles spanning its corners.
fn vehicle(c: P, h: P) -> Pack {
    let lo = [c[0] - h[0], c[1] - h[1], c[2] - h[2]];
    let hi = [c[0] + h[0], c[1] + h[1], c[2] + h[2]];
    pack(vec![obj("hull", Layer::Hull, vec![[lo, [hi[0], lo[1], lo[2]], hi], [lo, [lo[0], hi[1], hi[2]], hi]])], vec![])
}
/// A square deck at height `z`, half size `s`; `flip` reverses the winding.
fn deck(z: i32, s: i32, flip: bool) -> Object {
    let (a, b, c, d) = ([-s, -s, z], [s, -s, z], [s, s, z], [-s, s, z]);
    let tris = if flip { vec![[a, c, b], [a, d, c]] } else { vec![[a, b, c], [a, c, d]] };
    obj("deck", Layer::Deck, tris)
}
/// A wall in the plane `y = y0`, spanning x in [x0, x1] and z in [−h, h].
fn wall_y(y0: i32, x0: i32, x1: i32, h: i32) -> Object {
    obj("wall", Layer::Deck, vec![[[x0, y0, -h], [x1, y0, -h], [x1, y0, h]], [[x0, y0, -h], [x1, y0, h], [x0, y0, h]]])
}
/// A wall in the plane `x = x0`, spanning y in [y0, y1] and z in [−h, h].
fn wall_x(x0: i32, y0: i32, y1: i32, h: i32) -> Object {
    obj("wall", Layer::Deck, vec![[[x0, y0, -h], [x0, y1, -h], [x0, y1, h]], [[x0, y0, -h], [x0, y1, h], [x0, y0, h]]])
}

struct Scene {
    w: World,
    tick: u64,
}
impl Scene {
    /// A content frame 1 at `offset` (mm) carrying `env`; the ship asset has hull box (c, h).
    fn new(c: P, h: P, env: Pack, offset: [i64; 3]) -> Self {
        let bundle = Bundle {
            sections: vec![
                Section::new("ship", Body::Vehicle(vehicle(c, h))),
                Section::new("ship", Body::Flight(synthetic())),
                Section::new("ship", Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
                Section::new("env", Body::Environment(env)),
                frames::world(&[frames::F {
                    parent: None,
                    translation_um: uc_rules::content::um(offset),
                    environment: Some("env"),
                }]),
            ],
        };
        let content = Arc::new(Content::new(uc_rules::interior::with_inert_interiors(bundle), [3; 32], &Requirements::rules()).unwrap());
        Self { w: World::new(content, UniverseSeed([1; 32])).unwrap(), tick: 0 }
    }
    fn step(&mut self, ops: &[Op]) {
        self.tick += 1;
        for op in ops {
            let o = self.w.apply(op, Tick(self.tick));
            assert!(matches!(o.code, Code::Applied), "{op:?}: {o:?}");
        }
        self.w.advance(Tick(self.tick));
    }
    fn ship(&mut self, frame: u32, pos_mm: [i64; 3], vel_mm_s: [i64; 3], q: [i32; 4]) {
        let op = Op::Create(Create { id: Some(PersistId(1)), kind: Kind::Ship, frame, content: 0, pos_mm, vel_mm_s, orientation: q });
        let o = self.w.apply(&op, Tick(self.tick));
        assert_eq!(o.code, Code::Applied);
        let inc = Incarnation { entity: PersistId(1), generation: 1 };
        assert_eq!(self.w.apply(&Op::Pilot { ship: inc, actor: 7, epoch: 1 }, Tick(self.tick)).code, Code::Applied);
    }
    fn fly(&mut self, linear: [i64; 3], angular: [i32; 3], mode: Mode) {
        let demand = Demand { linear, angular, mode };
        let inc = Incarnation { entity: PersistId(1), generation: 1 };
        self.step(&[Op::Demand { ship: inc, pilot: 7, epoch: 1, demand, hold: 1 }]);
    }
    fn e(&self) -> &uc_rules::Entity {
        &self.w.entities()[&PersistId(1)]
    }
    /// The hull box's lowest point (mm, f64) for a level ship, from the exact position.
    fn bottom(&self, c: P, h: P) -> f64 {
        self.e().pos[2] as f64 / 3.6e6 + f64::from(c[2] - h[2])
    }
}
const V: i64 = 60_000; // v-units per mm/s

#[test]
fn a_maximum_speed_descent_does_not_tunnel() {
    let (c, h) = ([0, 0, 0], [5000, 3000, 1000]);
    let mut s = Scene::new(c, h, pack(vec![deck(0, 50_000, false)], vec![]), [0; 3]);
    // 5 m above the deck, falling at 1,010 m/s: 16.8 m per tick.
    s.ship(1, [0, 0, 6_000], [0, 0, -1_010_000], [0; 4]);
    s.step(&[]);
    let b = s.bottom(c, h);
    println!("UCRULES_CONTACT_DESCENT bottom_mm={b:.3} vel={:?}", s.e().vel);
    assert!(b >= hull::C, "the box bottom is {b} mm above the deck");
    assert!(b < 400.0, "stopped within the slack ({b} mm)");
    assert!(s.e().vel[2] >= 0, "no velocity into the deck");
    // It stays above the deck as the pilot keeps pushing down.
    for _ in 0..120 {
        s.fly([0, 0, -1_000_000], [0; 3], Mode::Scm);
        assert!(s.bottom(c, h) >= hull::C);
    }
    println!("UCRULES_CONTACT_REST bottom_mm={:.4}", s.bottom(c, h));
}

#[test]
fn a_grazing_pass_keeps_its_tangential_speed() {
    let (c, h) = ([0, 0, 0], [2000, 2000, 500]);
    let mut s = Scene::new(c, h, pack(vec![deck(0, 1_000_000, false)], vec![]), [0; 3]);
    s.ship(1, [-500_000, 0, 520], [0, 0, 0], [0; 4]);
    // Precision demand: 50 m/s along X, 10 mm/s down into the deck. Once at speed, contact never takes it away.
    let mut at_speed = None;
    for k in 0..400 {
        s.fly([50_000 * V, 0, -10 * V], [0; 3], Mode::Precision);
        assert!(s.bottom(c, h) >= hull::C, "tick {k}");
        if s.e().vel[0] == 50_000 * V {
            at_speed.get_or_insert(k);
        }
        if let Some(k0) = at_speed {
            assert_eq!(s.e().vel[0], 50_000 * V, "tick {k} (at speed since {k0}): tangential speed kept");
        }
    }
    assert!(at_speed.is_some());
    // It slides along the deck: 50 m/s for the ticks at speed, within the slide passes' reach.
    let travelled = (s.e().pos[0] + 500_000 * 3_600_000) as f64 / 3.6e9;
    println!("UCRULES_CONTACT_GRAZE travelled_m={travelled:.1}");
    assert!(travelled > 250.0, "it travelled along the deck: {travelled} m");
}

#[test]
fn resting_contact_slides_lifts_and_yaws_but_does_not_push_in() {
    let (c, h) = ([0, 0, 0], [2000, 1000, 500]);
    let mut s = Scene::new(c, h, pack(vec![deck(0, 1_000_000, false)], vec![]), [0; 3]);
    s.ship(1, [0, 0, 600], [0; 3], [0; 4]);
    for _ in 0..120 {
        s.fly([0, 0, -1_000_000], [0; 3], Mode::Scm); // settle on the deck
    }
    let rest = s.bottom(c, h);
    assert!(rest >= hull::C && rest < 120.0, "{rest}");
    // Pushing in: never below the clearance.
    for _ in 0..60 {
        s.fly([0, 0, -1_000_000], [0; 3], Mode::Scm);
        assert!(s.bottom(c, h) >= hull::C);
    }
    // Slide along it.
    let x0 = s.e().pos[0];
    for _ in 0..60 {
        s.fly([100 * V, 0, -V], [0; 3], Mode::Precision);
    }
    assert!(s.e().pos[0] > x0 + 3_600_000 * 50, "slid {} s-units", s.e().pos[0] - x0);
    // Yaw about the deck normal.
    let q0 = s.e().orientation;
    for _ in 0..60 {
        s.fly([0, 0, -V], [0, 0, 1_000_000], Mode::Precision);
    }
    assert_ne!(s.e().orientation, q0, "it yawed on the deck");
    assert!(s.bottom_rotated(c, h) >= hull::C - 1e-6);
    // Lift off.
    let z0 = s.e().pos[2];
    for _ in 0..30 {
        s.fly([0, 0, 1_000_000], [0, 0, 0], Mode::Scm);
    }
    assert!(s.e().pos[2] > z0 + 3_600_000 * 100);
}

impl Scene {
    /// The lowest box point for any orientation (mm), from the stored quaternion's matrix.
    fn bottom_rotated(&self, c: P, h: P) -> f64 {
        let m = self.e().orientation.matrix();
        let one = (1u64 << 30) as f64;
        let cz: f64 = (0..3).map(|k| m.0[2][k] as f64 / one * f64::from(c[k])).sum();
        let r: f64 = (0..3).map(|k| (m.0[2][k] as f64 / one).abs() * f64::from(h[k])).sum();
        self.e().pos[2] as f64 / 3.6e6 + cz - r
    }
}

#[test]
fn a_box_beside_a_walls_edge_cannot_slide_into_it() {
    // A wall in the plane x = 0 for y in [0, 20 m]. The box straddles that plane, 1 mm beside the edge y = 0.
    let (c, h) = ([0, 0, 0], [1000, 1000, 500]);
    for flip in [false, true] {
        let mut w = wall_x(0, 0, 20_000, 5_000);
        if flip {
            for t in &mut w.triangles {
                t.swap(1, 2);
            }
        }
        let mut s = Scene::new(c, h, pack(vec![w], vec![]), [0; 3]);
        s.ship(1, [0, -1001, 0], [0; 3], [0; 4]);
        for _ in 0..120 {
            s.fly([0, 1_000 * V, 0], [0; 3], Mode::Precision);
            let top = s.e().pos[1] as f64 / 3.6e6 + 1000.0;
            assert!(top <= 0.0, "flip {flip}: the box entered the wall (y top {top})");
        }
    }
}

#[test]
fn turning_toward_a_wall_stops_and_away_turns() {
    // A long box from the pivot out to x = 10 m (centre offset 5 m), a wall at y = 600 mm along it.
    let (c, h) = ([5000, 0, 0], [5000, 500, 500]);
    let run = |yaw: i32| {
        let mut s = Scene::new(c, h, pack(vec![wall_y(600, -1000, 30_000, 5_000)], vec![]), [0; 3]);
        s.ship(1, [0, 0, 0], [0; 3], [0; 4]);
        for _ in 0..120 {
            s.fly([0; 3], [0, 0, yaw], Mode::Scm);
            // The farthest corners' y must stay below the wall less the clearance.
            let m = s.e().orientation.matrix();
            let one = (1u64 << 30) as f64;
            let cy: f64 = (0..3).map(|k| m.0[1][k] as f64 / one * f64::from(c[k])).sum();
            let r: f64 = (0..3).map(|k| (m.0[1][k] as f64 / one).abs() * f64::from(h[k])).sum();
            let top = s.e().pos[1] as f64 / 3.6e6 + cy + r;
            assert!(top <= 600.0 - hull::C + 1e-6, "yaw {yaw}: corner at y {top}");
        }
        let m = s.e().orientation.matrix();
        (m.0[1][0] as f64 / (1u64 << 30) as f64).asin().to_degrees()
    };
    let toward = run(1_000_000);
    let away = run(-1_000_000);
    println!("UCRULES_CONTACT_TURN toward_deg={toward:.3} away_deg={away:.3}");
    assert!(toward.abs() < 2.0, "turning toward the wall stops early ({toward}°)");
    assert!(away < -20.0, "turning away is free ({away}°)");
}

#[test]
fn an_initial_intersection_moves_out_or_along_never_in() {
    let (c, h) = ([0, 0, 0], [1000, 1000, 500]);
    for flip in [false, true] {
        let mut s = Scene::new(c, h, pack(vec![deck(0, 100_000, flip)], vec![]), [0; 3]);
        // The box bottom 5 mm below the deck.
        s.ship(1, [0, 0, 495], [0; 3], [0; 4]);
        let z0 = s.e().pos[2];
        // In: removed.
        for _ in 0..20 {
            s.fly([0, 0, -100 * V], [0; 3], Mode::Precision);
            assert!(s.e().pos[2] >= z0, "flip {flip}: moved deeper");
        }
        // Along: allowed.
        let x0 = s.e().pos[0];
        for _ in 0..20 {
            s.fly([100 * V, 0, 0], [0; 3], Mode::Precision);
        }
        assert!(s.e().pos[0] > x0, "flip {flip}: slid along");
        // Out: allowed, and it ends clear.
        for _ in 0..60 {
            s.fly([0, 0, 100 * V], [0; 3], Mode::Precision);
        }
        assert!(s.bottom(c, h) > hull::C, "flip {flip}: out to {}", s.bottom(c, h));
    }
}

#[test]
fn a_translated_environment_gives_the_same_result() {
    let (c, h) = ([0, 0, 0], [5000, 3000, 1000]);
    let mut a = Scene::new(c, h, pack(vec![deck(0, 50_000, false)], vec![]), [0; 3]);
    let mut b = Scene::new(c, h, pack(vec![deck(0, 50_000, false)], vec![]), [1_000_000, -2_000_000, 3_000]);
    for s in [&mut a, &mut b] {
        s.ship(1, [10, 20, 6_000], [0, 0, -1_010_000], [0; 4]);
        for _ in 0..30 {
            s.fly([0, 0, -1_000_000], [0; 3], Mode::Scm);
        }
    }
    assert_eq!((a.e().pos, a.e().vel), (b.e().pos, b.e().vel));
}

#[test]
fn a_closed_aperture_blocks_and_an_open_one_does_not() {
    let (c, h) = ([0, 0, 0], [500, 500, 500]);
    let shutter = |open: bool| {
        let mut o = wall_x(0, -5_000, 5_000, 5_000);
        o.aperture = Some(0);
        o.open_triangles = Some(vec![]);
        pack(vec![o], vec![Aperture { id: "s".into(), initial_open: Some(open), open_tag: None, close_tag: None }])
    };
    for open in [false, true] {
        let mut s = Scene::new(c, h, shutter(open), [0; 3]);
        s.ship(1, [-3_000, 0, 0], [0; 3], [0; 4]);
        for _ in 0..120 {
            s.fly([10_000 * V, 0, 0], [0; 3], Mode::Precision);
        }
        let x = s.e().pos[0] as f64 / 3.6e6;
        if open {
            assert!(x > 1_000.0, "open: passed ({x})");
        } else {
            assert!(x + 500.0 <= -hull::C, "closed: stopped ({x})");
        }
    }
}

#[test]
fn no_contact_outside_a_content_frame_or_against_grid_volumes() {
    let (c, h) = ([0, 0, 0], [1000, 1000, 500]);
    // In the root frame the deck's coordinates are not the ship's: it passes.
    let mut s = Scene::new(c, h, pack(vec![deck(0, 50_000, false)], vec![]), [0; 3]);
    s.ship(0, [0, 0, 2_000], [0, 0, -100_000], [0; 4]);
    for _ in 0..60 {
        s.fly([0, 0, -1_000_000], [0; 3], Mode::Scm);
    }
    assert!(s.e().pos[2] < 0);
    // Grid volumes do not block.
    let grid = obj("g", Layer::Grid, deck(0, 50_000, false).triangles);
    let mut s = Scene::new(c, h, pack(vec![grid], vec![]), [0; 3]);
    s.ship(1, [0, 0, 2_000], [0, 0, -100_000], [0; 4]);
    for _ in 0..60 {
        s.fly([0, 0, -1_000_000], [0; 3], Mode::Scm);
    }
    assert!(s.e().pos[2] < 0);
}

/// WP-F4 §6 refuses a hull box beyond 2²⁸ mm at `World::new`; WP-F8 §3.4 now refuses every vehicle point beyond
/// ±2¹⁸ mm at session admission, so such a box is refused there first, by name (F4's check stays as a defence).
#[test]
fn a_hull_box_beyond_admission_is_refused() {
    let big = 1 << 27;
    let bundle = Bundle {
        sections: vec![
            Section::new("ship", Body::Vehicle(vehicle([0, 0, 0], [big, big, 0]))),
            Section::new("ship", Body::Flight(synthetic())),
            Section::new("ship", Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
        ],
    };
    let e = Content::new(uc_rules::interior::with_inert_interiors(bundle), [3; 32], &Requirements::rules()).unwrap_err();
    assert!(e.contains("beyond the section extent ±262144 mm"), "{e}");
}

#[test]
fn checkpoint_and_replay_across_a_contact() {
    let (c, h) = ([0, 0, 0], [5000, 3000, 1000]);
    let flight = |s: &mut Scene, n: u64| {
        for _ in 0..n {
            let side = if (s.tick / 40) % 2 == 0 { 1 } else { -1 };
            s.fly([side * 30_000 * V, 5_000 * V, -2_000 * V], [0, 0, 300_000 * side as i32], Mode::Precision);
            let b = s.bottom_rotated(c, h);
            assert!(b >= hull::C - 1e-6, "tick {}: bottom {b} mm at {:?} {:?}", s.tick, s.e().pos, s.e().orientation);
        }
    };
    let mut a = Scene::new(c, h, pack(vec![deck(0, 500_000, false), wall_y(20_000, -500_000, 500_000, 5_000)], vec![]), [0; 3]);
    a.ship(1, [0, 0, 3_000], [0, 0, -500_000], [0; 4]);
    flight(&mut a, 100);
    let mut b = Scene {
        w: World::restore(a.w.content().clone(), a.w.seed(), &a.w.encode(), a.tick).unwrap(),
        tick: a.tick,
    };
    flight(&mut a, 200);
    flight(&mut b, 200);
    assert_eq!(a.w.encode(), b.w.encode());
    assert!(a.bottom_rotated(c, h) >= hull::C - 1e-6);
}

/// Information: stages 2–6 with contact for one ship on the platform fixture, µs per tick. Release:
/// `cargo test --release -p uc-rules --test contact_flight -- --ignored --nocapture contact_cost`.
#[test]
#[ignore]
fn contact_cost() {
    let platform: Pack = serde_json::from_str(include_str!("../../uc-pack/fixtures/platform.json")).unwrap();
    let (c, h) = ([0, 0, -40], [100, 100, 0]);
    let mut s = Scene::new(c, h, platform, [0; 3]);
    s.ship(1, [0, 0, 2_000], [0; 3], [0; 4]);
    let start = std::time::Instant::now();
    let ticks = 20_000u64;
    for k in 0..ticks {
        let dir = if (k / 100) % 2 == 0 { 1 } else { -1 };
        s.fly([dir * 200 * V, 0, -50 * V], [0, 0, 100_000], Mode::Precision);
    }
    let per = start.elapsed().as_secs_f64() * 1e6 / ticks as f64;
    println!("UCRULES_CONTACT_COST us_per_tick={per:.3} (one ship, platform pack, stage 1 included)");
}

#[allow(dead_code)]
fn unused(_: Fence, _: Quat) -> i128 {
    position::PER_MM
}

impl Scene {
    /// Set the ship's angular velocity directly (rates the controller would not reach), through the encoding.
    fn spin(&mut self, w: [i64; 3]) {
        let mut d = uc_rules::encoding::decode(&self.w.encode()).unwrap();
        d.entities.get_mut(&PersistId(1)).unwrap().angular = w;
        let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
        self.w = World::restore(self.w.content().clone(), self.w.seed(), &bytes, self.tick).unwrap();
    }
}

/// Review r4's witness: a 1 mm box 1,000 m off the pivot, turning 2 rad in a tick about body Z with body Z horizontal,
/// whose path rises 7.6 mm above both endpoints within the first interval: the world turn axis stops it.
#[test]
fn a_fast_turn_about_a_horizontal_body_axis_is_stopped_by_its_curvature() {
    let (c, h) = ([200_000, 0, 0], [1, 1, 1]);
    // Body Z horizontal: 90° about world X.
    let q = Quat::normalise([std::f64::consts::FRAC_1_SQRT_2, 0.0, 0.0, std::f64::consts::FRAC_1_SQRT_2]).unwrap().0;
    // A horizontal deck just above the arc's start, which the arc passes through.
    let mut s = Scene::new(c, h, pack(vec![deck(9, 2_000_000, false)], vec![]), [0; 3]);
    s.ship(1, [0, 0, 0], [0; 3], q);
    // 2 rad per tick about body Z: w-units = 2 rad × 180/π × 10⁶ µdeg × 60 per s ÷ (1/60 s) ... per tick.
    let w = (2.0f64.to_degrees() * 1e6 * 60.0 * 60.0) as i64;
    s.spin([0, 0, w]);
    let q0 = s.e().orientation;
    s.step(&[]);
    let e = s.e();
    let m = e.orientation.matrix();
    let one = (1u64 << 30) as f64;
    let top = e.pos[2] as f64 / 3.6e6 + (0..3).map(|k| m.0[2][k] as f64 / one * f64::from(c[k])).sum::<f64>() + 1.7321;
    assert!(top <= 9.0 - hull::C + 1e-6 || e.orientation == q0, "the box crossed the deck: top {top}");
}

/// A corner: a deck and a wall; a ship pushed down and into the wall at once stays clear of both.
#[test]
fn a_corner_resolves_both_surfaces() {
    let (c, h) = ([0, 0, 0], [1000, 1000, 500]);
    let mut s = Scene::new(c, h, pack(vec![deck(0, 100_000, false), wall_y(1200, -100_000, 100_000, 5_000)], vec![]), [0; 3]);
    s.ship(1, [0, 0, 600], [0; 3], [0; 4]);
    for _ in 0..240 {
        s.fly([0, 500 * V, -500 * V], [0; 3], Mode::Precision);
        assert!(s.bottom(c, h) >= hull::C);
        assert!(s.e().pos[1] as f64 / 3.6e6 + 1000.0 <= 1200.0 - hull::C);
    }
}

/// A small offset box turning almost a full revolution in one tick past a wall is stopped, whatever the end pose.
#[test]
fn a_near_full_turn_past_a_wall_is_stopped() {
    let (c, h) = ([50, 0, 0], [5, 5, 5]);
    // A wall at y = 40 mm, spanning x in [0, 200]: the box's centre circle (radius 50) crosses it.
    let mut s = Scene::new(c, h, pack(vec![wall_y(40, 0, 200, 500)], vec![]), [0; 3]);
    s.ship(1, [0, 0, 0], [0; 3], [0; 4]);
    // 5.2 rad (298°) per tick, within the admitted angular bound (2⁴⁰ w-units, about 5.33 rad per tick).
    let w = (5.2f64.to_degrees() * 1e6 * 60.0 * 60.0) as i64;
    s.spin([0, 0, w]);
    s.step(&[]);
    // It stops before the wall (at some sample short of it), not at the end pose past it.
    assert_eq!(s.e().angular, [0; 3], "the turn is stopped");
    let m = s.e().orientation.matrix();
    let one = (1u64 << 30) as f64;
    let cy: f64 = (0..3).map(|k| m.0[1][k] as f64 / one * f64::from(c[k])).sum();
    let r: f64 = (0..3).map(|k| (m.0[1][k] as f64 / one).abs() * f64::from(h[k])).sum();
    assert!(cy + r <= 40.0 - hull::C, "the box reached y {}", cy + r);
    assert!(cy > 0.0, "it stopped on the wall's near side, before passing it");
}

/// Review r3's near-parallel triangle with a skipped axis, at a start the rules cannot classify safely: the ship holds
/// under a sustained demand that moves it on the same tick without the triangle. WP-F8 PR 1: the needle is within the
/// vehicle extent (±2¹⁸ mm, was 80 km) and the triangle within the environment's (±2²⁵ mm), its edges still within
/// 2⁻²⁰ rad of the needle's axis (the skip threshold) and one of them through the needle's centre.
#[test]
fn an_unclassifiable_start_holds() {
    let (c, h) = ([0, 0, 0], [260_000, 1, 1]);
    let tri = obj("t", Layer::Deck, vec![[[-30_000_000, -15, -15], [30_000_000, 15, 15], [0, 5, 0]]]);
    for (env, holds) in [(pack(vec![], vec![]), false), (pack(vec![tri], vec![]), true)] {
        // From rest, so only the demand can move it.
        let mut s = Scene::new(c, h, env, [0; 3]);
        s.ship(1, [0, 0, 0], [0; 3], [0; 4]);
        let p0 = s.e().pos;
        for _ in 0..2 {
            s.fly([0, 100 * V, 0], [0; 3], Mode::Precision);
            if holds {
                // A skipped axis and no separation found: it holds, velocities zero, every tick.
                assert_eq!((s.e().pos, s.e().vel, s.e().angular), (p0, [0; 3], [0; 3]));
            }
        }
        if !holds {
            assert!(s.e().pos[1] > p0[1] && s.e().vel[1] > 0, "the demand moves it without the triangle");
        }
    }
}

/// PR 2 review r2: a content frame's environment ordinal round-trips through the frame row's owner field, up to
/// `u32::MAX` (owner 2³²).
#[test]
fn an_environment_ordinal_round_trips_through_the_frame_row() {
    let s = Scene::new([0; 3], [1000, 1000, 500], pack(vec![deck(0, 50_000, false)], vec![]), [0; 3]);
    let mut d = uc_rules::encoding::decode(&s.w.encode()).unwrap();
    for env in [None, Some(0), Some(7), Some(u32::MAX)] {
        let uc_rules::FrameKind::Content { environment, .. } = &mut d.registry.frames.get_mut(&1).unwrap().kind else {
            panic!("frame 1 is a content frame")
        };
        *environment = env;
        let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
        let back = uc_rules::encoding::decode(&bytes).unwrap();
        assert_eq!(format!("{:?}", back.registry.frames[&1]), format!("{:?}", d.registry.frames[&1]), "{env:?}");
    }
}

/// PR 2 code review: the environment binding is canonical state, so a checkpoint is refused by content that binds the
/// frame otherwise.
#[test]
fn a_checkpoint_is_refused_under_another_environment_binding() {
    let (c, h) = ([0, 0, 0], [1000, 1000, 500]);
    let mut s = Scene::new(c, h, pack(vec![deck(0, 50_000, false)], vec![]), [0; 3]);
    s.ship(1, [0, 0, 2_000], [0; 3], [0; 4]);
    s.step(&[]);
    let bytes = s.w.encode();
    // The same bundle with its frame unbound: frames always come from the bundle.
    let mut bundle = s.w.content().bundle().clone();
    let at = bundle.sections.iter().position(|x| x.body.kind() == uc_pack::Kind::World).unwrap();
    bundle.sections[at] = frames::world(&[frames::F { parent: None, translation_um: [0; 3], environment: None }]);
    let unbound = Content::new(uc_rules::interior::with_inert_interiors(bundle), s.w.content().digest(), &Requirements::rules()).unwrap();
    assert!(World::<uc_rules::Reference>::restore(Arc::new(unbound), s.w.seed(), &bytes, s.tick).is_err());
    assert!(World::<uc_rules::Reference>::restore(s.w.content().clone(), s.w.seed(), &bytes, s.tick).is_ok());
}
