//! WP-F8 PR 2 (§10 PR 2): the walker on synthetic packs — creation, falling and landing, the grounded law at gait, the
//! jump witness, steps (589, 590 and 591 mm), a wall, the input latch and its fences, `Place`, and the encoding and
//! restore of a walking state.
#[path = "support/sim.rs"]
mod sim;
use sim::Sim;
use std::sync::Arc;
use uc_pack::interior::{Grid, Interior, Owner};
use uc_pack::{Actor, Body, Bundle, Layer, Object, Pack, Section, Triangle};
use uc_protocol::PersistId;
use uc_rules::command::Walk;
use uc_rules::{Code, Content, Create, Kind, Op, Requirements, encoding};

const S: i128 = 3_600_000;
const HANGAR: u32 = 1;

fn actor() -> Actor {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap()
}
fn floor(z: i32, half: i32) -> Vec<Triangle> {
    vec![
        [[-half, -half, z], [half, -half, z], [half, half, z]],
        [[-half, -half, z], [half, half, z], [-half, half, z]],
    ]
}
/// A closed axis-aligned box `[lo, hi]` (12 triangles).
fn cuboid(lo: [i32; 3], hi: [i32; 3]) -> Vec<Triangle> {
    let p = |x: usize, y: usize, z: usize| [if x == 0 { lo[0] } else { hi[0] }, if y == 0 { lo[1] } else { hi[1] }, if z == 0 { lo[2] } else { hi[2] }];
    let quad = |a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]| vec![[a, b, c], [a, c, d]];
    [
        quad(p(0, 0, 0), p(1, 0, 0), p(1, 1, 0), p(0, 1, 0)),
        quad(p(0, 0, 1), p(0, 1, 1), p(1, 1, 1), p(1, 0, 1)),
        quad(p(0, 0, 0), p(0, 0, 1), p(1, 0, 1), p(1, 0, 0)),
        quad(p(0, 1, 0), p(1, 1, 0), p(1, 1, 1), p(0, 1, 1)),
        quad(p(0, 0, 0), p(0, 1, 0), p(0, 1, 1), p(0, 0, 1)),
        quad(p(1, 0, 0), p(1, 0, 1), p(1, 1, 1), p(1, 1, 0)),
    ]
    .concat()
}
fn object(id: &str, layer: Layer, triangles: Vec<Triangle>) -> Object {
    Object { id: id.into(), layer, triangles, aperture: None, open_triangles: None }
}
/// A hangar with a floor at z = 0, three boxes along +Y at x = 0 (heights 589, 590, 591 mm, 600 mm deep in X) and a
/// wall at y = −3 m, under −9.81 m/s² along −Z over the whole frame.
fn hangar() -> Arc<Content> {
    let pack = Pack {
        frame: "hangar".into(),
        objects: vec![
            object("floor", Layer::Deck, floor(0, 20_000)),
            object("step589", Layer::Deck, cuboid([0, 2_000, 0], [600, 4_000, 589])),
            object("step590", Layer::Deck, cuboid([0, 6_000, 0], [600, 8_000, 590])),
            object("step591", Layer::Deck, cuboid([0, 10_000, 0], [600, 12_000, 591])),
            object("wall", Layer::Hull, cuboid([-5_000, -3_100, 0], [5_000, -3_000, 3_000])),
        ],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    };
    let mut interior = Interior::inert(Owner::Environment, 0);
    interior.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    interior.provenance = interior.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    let sections = vec![
        Section::new("hangar", Body::Environment(pack)),
        Section::new("hangar", Body::Interior(interior)),
        Section::new("Player", Body::Actor(actor())),
    ];
    Arc::new(Content::new(uc_rules::landing::with_inert_landings(Bundle { sections }), [3; 32], &Requirements::rules()).unwrap())
}
fn create_walker(id: u64, frame: u32, pos_mm: [i64; 3]) -> Op {
    Op::Create(Create { id: Some(PersistId(id)), kind: Kind::Walker, frame, content: 0, pos_mm, vel_mm_s: [0; 3], orientation: [0; 4] })
}
fn walk(move_ppm: [i32; 2], facing: u32, gait: u32, jump_seq: u32) -> Walk {
    Walk {
        pose_epoch: 1,
        move_ppm,
        facing,
        gait,
        jump_seq,
        crouch: 0,
        hold_ticks: 60,
        action: 0,
        action_ref: 0,
        action_end: 0,
        place_mm: [0; 3],
    }
}
fn feet_mm(sim: &Sim, id: u64) -> [f64; 3] {
    sim.e(id).pos.map(|v| v as f64 / S as f64)
}
fn grounded(sim: &Sim, id: u64) -> bool {
    sim.e(id).walker.as_ref().unwrap().grounded
}

/// A created walker falls onto the floor and lands within a few ticks, its feet on the floor within a millimetre.
#[test]
fn a_walker_falls_and_lands() {
    let mut sim: Sim = Sim::on(hangar());
    assert_eq!(sim.step(&[create_walker(7, HANGAR, [0, 0, 50])]), vec![Code::Applied]);
    let w = sim.e(7).walker.unwrap();
    assert_eq!((w.mode, w.stance, w.pose_epoch, w.grounded), (0, 0, 1, false));
    for _ in 0..30 {
        sim.run(1);
        if grounded(&sim, 7) {
            break;
        }
    }
    assert!(grounded(&sim, 7), "landed");
    let f = feet_mm(&sim, 7);
    assert!(f[2].abs() < 1.0, "feet at the floor: {f:?}");
    sim.run(120);
    assert!(grounded(&sim, 7));
    assert_eq!(sim.e(7).vel, [0, 0, 0]);
    assert!(feet_mm(&sim, 7)[2].abs() < 1.0);
}

/// Sprint forward reaches 432,000,000 v-units (7.2 m/s) and keeps the walker on the floor.
#[test]
fn sprint_reaches_its_speed_on_the_floor() {
    let mut sim: Sim = Sim::on(hangar());
    sim.step(&[create_walker(7, HANGAR, [-8_000, -1_000, 0])]);
    sim.run(5);
    assert!(grounded(&sim, 7));
    let f = sim.fence(7);
    for _ in 0..30 {
        let codes = sim.step(&[Op::Walk(sim.fence(7), walk([1_000_000, 0], 270_000_000, 5, 0))]);
        assert_eq!(codes, vec![Code::Applied]);
    }
    let _ = f;
    let v = sim.e(7).vel;
    assert_eq!(v[2], 0);
    assert!(grounded(&sim, 7));
    // Facing 270°: forward is −Y.
    assert_eq!(v[0], 0);
    assert_eq!(v[1], -432_000_000, "{v:?}");
}

/// The §4.3 witness: on a flat floor at rest under −9.81 m/s², `v_j` = 187,925,460 v-units; the feet rise for 20 ticks
/// by 1,894,609,200 s-units, then descend and land.
#[test]
fn the_jump_witness() {
    let mut sim: Sim = Sim::on(hangar());
    sim.step(&[create_walker(7, HANGAR, [0, -1_000, 0])]);
    sim.run(10);
    assert!(grounded(&sim, 7));
    let z0 = sim.e(7).pos[2];
    sim.step(&[Op::Walk(sim.fence(7), walk([0, 0], 0, 4, 1))]);
    assert_eq!(sim.e(7).vel[2], 187_925_460);
    assert!(!grounded(&sim, 7));
    let mut top = 0;
    for _ in 0..19 {
        sim.run(1);
        top = top.max(sim.e(7).pos[2] - z0);
    }
    assert_eq!(top, 1_894_609_200);
    for _ in 0..40 {
        sim.run(1);
        if grounded(&sim, 7) {
            break;
        }
    }
    assert!(grounded(&sim, 7), "landed again");
    assert!((sim.e(7).pos[2] - z0).abs() < S);
}

/// Walking into the 589 mm and 590 mm boxes climbs onto them; the 591 mm box blocks (Stand's leg gap is 590 mm).
#[test]
fn steps_of_589_and_590_mm_are_climbed_and_591_is_refused() {
    for (y, height, climbs) in [(3_000, 589.0, true), (7_000, 590.0, true), (11_000, 591.0, false)] {
        let mut sim: Sim = Sim::on(hangar());
        sim.step(&[create_walker(7, HANGAR, [-500, y, 0])]);
        sim.run(5);
        assert!(grounded(&sim, 7));
        let mut on_top = false;
        for _ in 0..60 {
            sim.step(&[Op::Walk(sim.fence(7), walk([1_000_000, 0], 0, 4, 0))]);
            let f = feet_mm(&sim, 7);
            if (f[2] - height).abs() < 1.0 && grounded(&sim, 7) {
                on_top = true;
            }
        }
        assert_eq!(on_top, climbs, "{height} mm: feet {:?}", feet_mm(&sim, 7));
        if !climbs {
            let f = feet_mm(&sim, 7);
            assert!(f[0] < 0.0 && f[2].abs() < 1.0, "blocked at the riser on the floor: {f:?}");
        }
    }
}

/// A wall stops the walker; it never passes through it and stays on the floor.
#[test]
fn a_wall_blocks() {
    let mut sim: Sim = Sim::on(hangar());
    sim.step(&[create_walker(7, HANGAR, [0, -2_000, 0])]);
    sim.run(5);
    for _ in 0..60 {
        sim.step(&[Op::Walk(sim.fence(7), walk([1_000_000, 0], 270_000_000, 5, 0))]);
    }
    let f = feet_mm(&sim, 7);
    assert!(f[1] > -3_000.0 + 359.0, "stopped short of the wall: {f:?}");
    assert!(grounded(&sim, 7));
}

/// `UC_WALK`'s fences (§5.4, §7.2): a stale membership or pose epoch is `STALE`; `MountLadder` is `DENIED`; a thrust
/// or reframe naming a walker is `DENIED`; `Place` relocates (membership + 1, discontinuity + 1) and the old fence is
/// then `STALE` in the same tick.
#[test]
fn walk_fences_and_place() {
    let mut sim: Sim = Sim::on(hangar());
    sim.step(&[create_walker(7, HANGAR, [0, 0, 0])]);
    let f = sim.fence(7);
    let mut stale = walk([0, 0], 0, 4, 0);
    stale.pose_epoch = 2;
    assert_eq!(sim.now(Op::Walk(f, stale)), Code::Stale);
    let mut ladder = walk([0, 0], 0, 4, 0);
    ladder.action = 1;
    assert_eq!(sim.now(Op::Walk(f, ladder)), Code::Denied);
    assert_eq!(sim.now(Op::Thrust(f, [1, 0, 0])), Code::Denied);
    let mut place = walk([0, 0], 90_000_000, 4, 0);
    place.action = 2;
    place.action_ref = HANGAR;
    place.place_mm = [1_000, 1_000, 0];
    let codes = sim.step(&[Op::Walk(f, place), Op::Walk(f, walk([0, 0], 0, 4, 0))]);
    assert_eq!(codes, vec![Code::Applied, Code::Stale]);
    let e = sim.e(7);
    let w = e.walker.unwrap();
    assert_eq!((e.membership, w.discontinuity, w.facing), (2, 1, 90_000_000));
}

/// A walking state's encoding round-trips through restore, and the restored world continues exactly as the original.
#[test]
fn a_walking_state_restores_and_continues_identically() {
    let mut sim: Sim = Sim::on(hangar());
    sim.step(&[create_walker(7, HANGAR, [0, -1_000, 0])]);
    sim.run(5);
    sim.step(&[Op::Walk(sim.fence(7), walk([700_000, 300_000], 45_000_000, 3, 0))]);
    let bytes = sim.w.encode();
    let d = encoding::decode(&bytes).unwrap();
    assert!(d.entities[&PersistId(7)].walker.as_ref().unwrap().input.is_some());
    let mut twin: Sim = Sim::on(sim.w.content().clone());
    twin.w = uc_rules::World::restore(sim.w.content().clone(), sim.w.seed(), &bytes, sim.tick).unwrap();
    twin.tick = sim.tick;
    for _ in 0..30 {
        sim.run(1);
        twin.run(1);
        assert_eq!(sim.w.state_hash(), twin.w.state_hash());
    }
}

/// §10 PR 2 "Speeds": strafe at RunFast reaches 251,100,000 v-units (5.58 m/s × 0.75) exactly; crouched, forward at
/// RunFast reaches 138,000,000 (2.3 m/s), the stance changed by the latched crouch.
#[test]
fn strafe_and_crouched_speeds() {
    let mut sim: Sim = Sim::on(hangar());
    sim.step(&[create_walker(7, HANGAR, [-8_000, 0, 0])]);
    sim.run(5);
    for _ in 0..30 {
        sim.step(&[Op::Walk(sim.fence(7), walk([0, 1_000_000], 0, 4, 0))]);
    }
    assert_eq!(sim.e(7).vel, [0, 251_100_000, 0]);
    let mut crouched = walk([1_000_000, 0], 90_000_000, 4, 0);
    crouched.crouch = 1;
    for _ in 0..40 {
        sim.step(&[Op::Walk(sim.fence(7), crouched)]);
    }
    let w = sim.e(7).walker.unwrap();
    assert_eq!(w.stance, 1);
    assert!(w.grounded);
    assert_eq!(sim.e(7).vel, [0, 138_000_000, 0]);
}

/// §7.1 (finding r8-11): `UC_CREATE` with F4's `[0, 0, 1, 2³⁰]` gives facing 0 and the identity orientation; a rolled
/// orientation is `DENIED`; a velocity beyond ±100 m/s is `DENIED`.
#[test]
fn walker_creates_are_canonical() {
    let mut sim: Sim = Sim::on(hangar());
    let mut c = Create { id: Some(PersistId(7)), kind: Kind::Walker, frame: HANGAR, content: 0, pos_mm: [0; 3], vel_mm_s: [0; 3], orientation: [0, 0, 1, 1 << 30] };
    assert_eq!(sim.step(&[Op::Create(c)]), vec![Code::Applied]);
    assert_eq!((sim.e(7).walker.unwrap().facing, sim.e(7).orientation), (0, uc_rules::flight::Quat::IDENTITY));
    c.id = Some(PersistId(8));
    c.orientation = [1 << 29, 0, 0, 1 << 30];
    assert_eq!(sim.step(&[Op::Create(c)]), vec![Code::Denied]);
    c.orientation = [0; 4];
    c.vel_mm_s = [100_001, 0, 0];
    assert_eq!(sim.step(&[Op::Create(c)]), vec![Code::Denied]);
    c.vel_mm_s = [100_000, 100_000, 100_000];
    assert_eq!(sim.step(&[Op::Create(c)]), vec![Code::Applied]);
    c.id = Some(PersistId(9));
    c.vel_mm_s = [0; 3];
    c.content = 1;
    assert_eq!(sim.step(&[Op::Create(c)]), vec![Code::Denied], "no second actor section");
}

/// §2.4's PR 2 walker invariants at restore (finding r6-8): a pose epoch other than 1, a non-zero angular velocity, an
/// orientation that disagrees with the facing, `grounded` without a support, `reacquire` while grounded, a latch from
/// the future, a velocity beyond ±100 m/s, a Part B tag set — each refused; the unedited state restores.
#[test]
fn restore_refuses_forged_walkers() {
    let mut sim: Sim = Sim::on(hangar());
    sim.step(&[create_walker(7, HANGAR, [0, 0, 0])]);
    sim.run(5);
    sim.step(&[Op::Walk(sim.fence(7), walk([1_000_000, 0], 0, 4, 0))]);
    let bytes = sim.w.encode();
    let content = sim.w.content().clone();
    let seed = sim.w.seed();
    let tick = sim.tick;
    assert!(uc_rules::World::<uc_rules::Reference>::restore(content.clone(), seed, &bytes, tick).is_ok());
    let forged = |f: &dyn Fn(&mut uc_rules::Entity)| {
        let mut d = encoding::decode(&bytes).unwrap();
        f(d.entities.get_mut(&PersistId(7)).unwrap());
        let b = encoding::encode(&d.registry, d.entities.iter());
        uc_rules::World::<uc_rules::Reference>::restore(content.clone(), seed, &b, tick).is_err()
    };
    assert!(forged(&|e| e.walker.as_mut().unwrap().pose_epoch = 2));
    assert!(forged(&|e| e.angular = [1, 0, 0]));
    assert!(forged(&|e| e.walker.as_mut().unwrap().facing = 1));
    assert!(forged(&|e| e.walker.as_mut().unwrap().support = None));
    assert!(forged(&|e| e.walker.as_mut().unwrap().reacquire = true));
    assert!(forged(&|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().latched_at = tick + 1));
    assert!(forged(&|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().membership = 2));
    assert!(forged(&|e| e.vel = [6_000_000_001, 0, 0]));
    assert!(forged(&|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().support_vel = [600_000_000, 0, 0]));
    assert!(forged(&|e| e.walker.as_mut().unwrap().mode = 1));
    // A Part B tag on the wire: the decoder refuses it.
    let mut b = bytes.clone();
    let n = b.len();
    b[n - 1] = 1;
    assert!(uc_rules::World::<uc_rules::Reference>::restore(content.clone(), seed, &b, tick).is_err());
}
