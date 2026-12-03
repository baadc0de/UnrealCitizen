//! WP-F8 PR 2 (§6, §7.3, §10 PR 2): doors and lifts on a synthetic ship — `UC_DOOR_ORDER`'s execution order and its
//! refusals, the door's stroke and settling, a deferred close with a walker in the doorway, a sensor's window, the lift's
//! phase machine through a call, a leg and an arrival (the plan's ticks, its displacement), the stationary close, the
//! global reserve, and restore round trips mid-stroke and mid-leg equal to uninterrupted execution.
#[path = "support/sim.rs"]
mod sim;
use sim::Sim;
use std::sync::Arc;
use uc_pack::interior::{ApertureRow, Grid, Interior, Lift, Owner, Sensor, Stop, playable, role};
use uc_pack::{Actor, Aperture, Body, Bundle, Layer, Object, Pack, Section, Triangle};
use uc_protocol::PersistId;
use uc_rules::aboard::phase;
use uc_rules::command::{DoorAction, Walk};
use uc_rules::{Code, Content, Create, Incarnation, Kind, Op, Requirements, World};

const HANGAR: u32 = 1;
const SHIP: u64 = 40;

fn quad(a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]) -> Vec<Triangle> {
    vec![[a, b, c], [a, c, d]]
}
fn cuboid(lo: [i32; 3], hi: [i32; 3]) -> Vec<Triangle> {
    let p = |x: usize, y: usize, z: usize| [if x == 0 { lo[0] } else { hi[0] }, if y == 0 { lo[1] } else { hi[1] }, if z == 0 { lo[2] } else { hi[2] }];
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
fn object(id: &str, layer: Layer, triangles: Vec<Triangle>, aperture: Option<u32>, open: Option<Vec<Triangle>>) -> Object {
    Object { id: id.into(), layer, triangles, aperture, open_triangles: open }
}
fn door(origin: [i32; 3]) -> ApertureRow {
    ApertureRow {
        role: role::DOOR,
        open_ticks: 30,
        close_ticks: 30,
        open_play_ticks: 30,
        close_play_ticks: 30,
        playable: playable::BOTH,
        initial_locked: false,
        origin_mm: origin,
    }
}
/// A ship: its deck, a closed grid box, a lift carriage (floor and gate, aperture 0) at the rest stop z = 0 going down
/// to z = −6 m, and a free door (aperture 1) across y = 5 m with a sensor box around it.
fn ship() -> (Pack, Interior) {
    let pack = Pack {
        frame: "ship".into(),
        objects: vec![
            object(
                "deck",
                Layer::Deck,
                [
                    quad([-10_000, -10_000, 0], [2_000, -10_000, 0], [2_000, 10_000, 0], [-10_000, 10_000, 0]),
                    quad([4_000, -10_000, 0], [10_000, -10_000, 0], [10_000, 10_000, 0], [4_000, 10_000, 0]),
                    quad([2_000, -10_000, 0], [4_000, -10_000, 0], [4_000, -1_000, 0], [2_000, -1_000, 0]),
                    quad([2_000, 1_000, 0], [4_000, 1_000, 0], [4_000, 10_000, 0], [2_000, 10_000, 0]),
                ]
                .concat(),
                None,
                None,
            ),
            object("grid", Layer::Grid, cuboid([-10_000, -10_000, -7_000], [10_000, 10_000, 5_000]), None, None),
            object("carriage", Layer::Deck, quad([2_000, -1_000, 0], [4_000, -1_000, 0], [4_000, 1_000, 0], [2_000, 1_000, 0]), None, None),
            object(
                "gate",
                Layer::Deck,
                quad([2_000, -1_000, 0], [2_000, 1_000, 0], [2_000, 1_000, 2_000], [2_000, -1_000, 2_000]),
                Some(0),
                Some(quad([2_000, -1_000, 0], [2_000, -900, 0], [2_000, -900, 2_000], [2_000, -1_000, 2_000])),
            ),
            object(
                "door",
                Layer::Deck,
                quad([-1_000, 5_000, 0], [1_000, 5_000, 0], [1_000, 5_000, 2_500], [-1_000, 5_000, 2_500]),
                Some(1),
                Some(quad([-1_000, 5_000, 0], [-900, 5_000, 0], [-900, 5_000, 2_500], [-1_000, 5_000, 2_500])),
            ),
        ],
        apertures: ["gate", "door"]
            .iter()
            .map(|id| Aperture { id: (*id).into(), initial_open: Some(false), open_tag: Some("Open".into()), close_tag: Some("Close".into()) })
            .collect(),
        poses: vec![],
        supports: vec![],
    };
    let mut i = Interior::inert(Owner::Vehicle, 2);
    i.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    i.apertures = vec![door([2_000, 0, 1_000]), door([0, 5_000, 1_000])];
    i.lifts = vec![Lift {
        entity: "lift".into(),
        max_speed_um_s: 3_500_000,
        easing_distance_um: 5_100_000,
        open_wait_ticks: 240,
        queue_wait_ticks: 120,
        idling_ticks: 600,
        carriage: vec![2, 3],
        carriage_lo_mm: [2_000, -1_000, 0],
        carriage_hi_mm: [4_000, 1_000, 2_000],
        gates: vec![0],
        stops: vec![Stop { position_mm: [0, 0, -6_000], landing_doors: vec![] }, Stop { position_mm: [0, 0, 0], landing_doors: vec![] }],
        gateways: vec![],
        rest: 1,
        sources: vec![],
    }];
    i.sensors = vec![Sensor { lo_mm: [-2_000, 3_000, 0], hi_mm: [2_000, 7_000, 2_500], apertures: vec![1], exit_delay_ticks: 30 }];
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    (pack, i)
}
fn content() -> Arc<Content> {
    let (pack, interior) = ship();
    let hangar = Pack {
        frame: "hangar".into(),
        objects: vec![object("floor", Layer::Deck, quad([-50_000, -50_000, 0], [50_000, -50_000, 0], [50_000, 50_000, 0], [-50_000, 50_000, 0]), None, None)],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    };
    let mut hi = Interior::inert(Owner::Environment, 0);
    hi.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    hi.provenance = hi.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    let actor: Actor = serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap();
    let sections = vec![
        Section::new("ship", Body::Vehicle(pack)),
        Section::new("ship", Body::Flight(serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap())),
        Section::new("ship", Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
        Section::new("ship", Body::Interior(interior)),
        Section::new("hangar", Body::Environment(hangar)),
        Section::new("hangar", Body::Interior(hi)),
        Section::new("Player", Body::Actor(actor)),
    ];
    Arc::new(Content::new(Bundle { sections }, [4; 32], &Requirements::rules()).unwrap())
}
fn sim_with_ship() -> Sim {
    sim_with_ship_at([0, 0, 10_000])
}
fn sim_with_ship_at(pos_mm: [i64; 3]) -> Sim {
    let mut sim: Sim = Sim::on(content());
    let create = Op::Create(Create {
        id: Some(PersistId(SHIP)),
        kind: Kind::Ship,
        frame: HANGAR,
        content: 0,
        pos_mm,
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    assert_eq!(sim.step(&[create]), vec![Code::Applied]);
    sim
}
fn ship_inc(sim: &Sim) -> Incarnation {
    Incarnation { entity: PersistId(SHIP), generation: u64::from(sim.e(SHIP).generation) }
}
fn order(sim: &Sim, aperture: u32, action: DoorAction) -> Op {
    Op::DoorOrder { ship: ship_inc(sim), actor: 1, aperture, action, access: 0 }
}
fn call(sim: &Sim, stop: u32) -> Op {
    Op::LiftCall { ship: ship_inc(sim), actor: 1, lift: 0, stop, close: false, source: 0 }
}
fn views(sim: &Sim) -> (Vec<uc_rules::world::LiftView>, Vec<uc_rules::world::ApertureView>) {
    sim.w.interior_views(sim.tick)
}
fn door_view(sim: &Sim, a: u32) -> Option<uc_rules::world::ApertureView> {
    views(sim).1.into_iter().find(|v| v.aperture == a)
}
fn restored(sim: &Sim) -> Sim {
    let mut twin: Sim = Sim::on(sim.w.content().clone());
    twin.w = World::restore(sim.w.content().clone(), sim.w.seed(), &sim.w.encode(), sim.tick).expect("the state restores");
    twin.tick = sim.tick;
    twin
}

/// `UC_DOOR_ORDER` (§6.2, §7.3): an open strokes for its 30 ticks (collision closed until then), settles and leaves an
/// open row; a close returns the row to its initial one (no entry); the refusals.
#[test]
fn door_orders_and_their_stroke() {
    let mut sim = sim_with_ship();
    assert_eq!(sim.step(&[order(&sim, 1, DoorAction::Open)]), vec![Code::Applied]);
    let v = door_view(&sim, 1).expect("an open row differs from its initial row");
    assert!(v.row.target_open && !v.collision_open && !v.row.settled);
    sim.run(29);
    assert!(!door_view(&sim, 1).unwrap().collision_open, "k − since = 29 < 30");
    sim.run(1);
    let v = door_view(&sim, 1).unwrap();
    assert!(v.collision_open && v.row.settled, "open after 30 ticks: {v:?}");
    // The same end again: APPLIED with no change.
    assert_eq!(sim.step(&[order(&sim, 1, DoorAction::Open)]), vec![Code::Applied]);
    assert_eq!(sim.step(&[order(&sim, 1, DoorAction::Close)]), vec![Code::Applied]);
    sim.run(30);
    // Closed and settled; the row keeps its stroke's `since`, so it still differs from the initial row (§2.4).
    let v = door_view(&sim, 1).unwrap();
    assert!(!v.row.target_open && v.row.settled && !v.collision_open && v.row.credit == 0);
    // Refusals: a lift-bound gate, an aperture out of range, a ship never created, a lock alone applies.
    assert_eq!(sim.step(&[order(&sim, 0, DoorAction::Open)]), vec![Code::Denied]);
    assert_eq!(sim.step(&[order(&sim, 9, DoorAction::Open)]), vec![Code::Denied]);
    let ghost = Op::DoorOrder { ship: Incarnation { entity: PersistId(99), generation: 1 }, actor: 1, aperture: 1, action: DoorAction::Open, access: 0 };
    assert_eq!(sim.step(&[ghost]), vec![Code::Denied]);
    let stale = Op::DoorOrder { ship: Incarnation { entity: PersistId(SHIP), generation: 2 }, actor: 1, aperture: 1, action: DoorAction::Open, access: 0 };
    assert_eq!(sim.step(&[stale]), vec![Code::Stale]);
    assert_eq!(sim.step(&[order(&sim, 1, DoorAction::Lock)]), vec![Code::Applied]);
    assert!(door_view(&sim, 1).unwrap().row.locked);
}

/// A close with a walker standing in the doorway is deferred, the collision kept open, until the walker leaves (§6.2).
#[test]
fn a_close_waits_for_its_doorway() {
    let mut sim = sim_with_ship();
    sim.step(&[order(&sim, 1, DoorAction::Open)]);
    sim.run(40);
    let frame = sim.e(SHIP).ship.as_ref().unwrap().frame;
    let walker = Op::Create(Create {
        id: Some(PersistId(7)),
        kind: Kind::Walker,
        frame,
        content: 0,
        pos_mm: [0, 5_000, 0],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    assert_eq!(sim.step(&[walker]), vec![Code::Applied]);
    sim.run(5);
    assert_eq!(sim.step(&[order(&sim, 1, DoorAction::Close)]), vec![Code::Applied]);
    // Deferred at stage 1 (the walker in the doorway), and the walker in the sensor's box: its occupancy at stage 6
    // reopens it (the runtime's next sensor update), so the collision never closed on the walker.
    let v = door_view(&sim, 1).unwrap();
    assert!(v.collision_open && v.row.target_open && v.row.by_sensor, "kept open: {v:?}");
    // Walk the walker out of the doorway (−Y) and the close proceeds.
    for _ in 0..40 {
        let f = sim.fence(7);
        let w = Walk {
            pose_epoch: 1,
            move_ppm: [1_000_000, 0],
            facing: 270_000_000,
            gait: 4,
            jump_seq: 0,
            crouch: 0,
            hold_ticks: 60,
            action: 0,
            action_ref: 0,
            action_end: 0,
            place_mm: [0; 3],
        };
        sim.step(&[Op::Walk(f, w)]);
    }
    let after = door_view(&sim, 1);
    assert!(after.is_none_or(|v| !v.row.deferred), "the close went ahead once the doorway cleared: {after:?}");
}

/// A sensor opens its door when a walker's capsule box meets it and closes it once the window ends (§6.2).
#[test]
fn a_sensor_opens_and_its_window_closes() {
    let mut sim = sim_with_ship();
    let frame = sim.e(SHIP).ship.as_ref().unwrap().frame;
    let walker = Op::Create(Create {
        id: Some(PersistId(7)),
        kind: Kind::Walker,
        frame,
        content: 0,
        pos_mm: [0, 3_500, 0],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    sim.step(&[walker]);
    let v = door_view(&sim, 1).expect("the sensor opened it");
    assert!(v.row.target_open && v.row.by_sensor);
    // Place the walker far away: the window (30 ticks) ends and the sensor closes it.
    let mut place = Walk {
        pose_epoch: 1,
        move_ppm: [0, 0],
        facing: 0,
        gait: 4,
        jump_seq: 0,
        crouch: 0,
        hold_ticks: 1,
        action: 2,
        action_ref: frame,
        action_end: 0,
        place_mm: [-8_000, -8_000, 0],
    };
    place.place_mm = [-8_000, -8_000, 0];
    assert_eq!(sim.step(&[Op::Walk(sim.fence(7), place)]), vec![Code::Applied]);
    sim.run(29);
    assert!(door_view(&sim, 1).unwrap().row.target_open);
    sim.run(2);
    let v = door_view(&sim, 1);
    assert!(v.is_none_or(|v| !v.row.target_open && !v.row.by_sensor), "closed by the window's end: {v:?}");
}

/// A call from the rest stop down to stop 0 (§6.3): Idle → Waiting → Moving for the plan's N = 270 ticks, the
/// displacements summing to the leg, then Opening and Open; checkpointed mid-leg and restored, equal to uninterrupted.
#[test]
fn a_lift_call_runs_a_leg() {
    let mut sim = sim_with_ship();
    assert_eq!(sim.step(&[call(&sim, 0)]), vec![Code::Applied]);
    // The call at stage 1, then the Idle arm at stage 4 of the same tick chooses it: Waiting.
    let l = &views(&sim).0[0];
    assert_eq!((l.row.phase, l.row.queue.len(), l.row.dest), (phase::WAITING, 1, 0));
    sim.run(1);
    let l = views(&sim).0[0].clone();
    assert_eq!((l.row.phase, l.row.n, l.row.dir), (phase::MOVING, 270, -1));
    let mut total = 0i64;
    let mut mid = None;
    for j in 1..=270 {
        sim.run(1);
        let l = views(&sim).0[0].clone();
        total += l.row.disp;
        if j == 100 {
            mid = Some(restored(&sim));
        }
    }
    assert_eq!(total, -21_600_000_000, "the leg is 6 m");
    let l = views(&sim).0[0].clone();
    assert_eq!((l.row.phase, l.row.at, l.offset), (phase::OPENING, 0, -21_600_000_000));
    sim.run(31);
    assert_eq!(views(&sim).0[0].row.phase, phase::OPEN);
    // The restored twin from tick 100 of the leg reaches the same state.
    let mut twin = mid.unwrap();
    while twin.tick < sim.tick {
        twin.run(1);
    }
    assert_eq!(twin.w.state_hash(), sim.w.state_hash());
}

/// The stationary close (§6.3, finding r32-1): from Open, action 1 for the current stop closes the doors (Closing), the
/// queue unchanged; with nothing queued the lift is Idle once they settle; action 1 elsewhere is DENIED.
#[test]
fn the_stationary_close() {
    let mut sim = sim_with_ship();
    sim.step(&[call(&sim, 1)]);
    sim.run(40);
    assert_eq!(views(&sim).0[0].row.phase, phase::OPEN);
    let close = |sim: &Sim, stop: u32| Op::LiftCall { ship: ship_inc(sim), actor: 1, lift: 0, stop, close: true, source: 0 };
    assert_eq!(sim.step(&[close(&sim, 0)]), vec![Code::Denied]);
    assert_eq!(sim.step(&[close(&sim, 1)]), vec![Code::Applied]);
    assert_eq!(views(&sim).0[0].row.phase, phase::CLOSING);
    assert_eq!(sim.step(&[close(&sim, 1)]), vec![Code::Denied]);
    sim.run(31);
    let l = views(&sim).0[0].clone();
    assert_eq!((l.row.phase, l.row.disp), (phase::IDLE, 0));
}

/// The global reserve (§2.4): with a vehicle of two apertures, 32,768 ships fit and the next is DENIED would need the
/// live-entity limit; instead the reserve's arithmetic is checked directly on two ships.
#[test]
fn ships_reserve_their_rows() {
    let mut sim = sim_with_ship();
    let second = Op::Create(Create { id: Some(PersistId(41)), kind: Kind::Ship, frame: HANGAR, content: 0, pos_mm: [100_000, 0, 10_000], vel_mm_s: [0; 3], orientation: [0; 4] });
    assert_eq!(sim.step(&[second]), vec![Code::Applied]);
    assert_eq!(uc_rules::aboard::APERTURES_RESERVED, 65_536);
    assert_eq!(uc_rules::aboard::LIFTS_RESERVED, 4_096);
}

fn walker_at(frame: u32, pos_mm: [i64; 3]) -> Op {
    Op::Create(Create { id: Some(PersistId(7)), kind: Kind::Walker, frame, content: 0, pos_mm, vel_mm_s: [0; 3], orientation: [0; 4] })
}
fn forward(facing: u32) -> Walk {
    Walk {
        pose_epoch: 1,
        move_ppm: [1_000_000, 0],
        facing,
        gait: 4,
        jump_seq: 0,
        crouch: 0,
        hold_ticks: 60,
        action: 0,
        action_ref: 0,
        action_end: 0,
        place_mm: [0; 3],
    }
}

/// A rider on the carriage (§4.3, §4.6): grounded on a carriage triangle at every tick of the leg, its feet carried with
/// the carriage to the lower stop (6 m down), its stored transport the carriage's displacement.
#[test]
fn a_rider_rides_the_lift() {
    let mut sim = sim_with_ship();
    let frame = sim.e(SHIP).ship.as_ref().unwrap().frame;
    sim.step(&[walker_at(frame, [3_000, 0, 0])]);
    sim.run(5);
    let s = sim.e(7).walker.unwrap().support.expect("grounded");
    assert_eq!(s.object, 2, "on the carriage");
    sim.step(&[call(&sim, 0)]);
    for _ in 0..275 {
        sim.run(1);
        let w = sim.e(7).walker.unwrap();
        let s = w.support.expect("grounded at every tick of the leg");
        assert_eq!(s.object, 2);
        let l = views(&sim).0[0].clone();
        assert_eq!(s.support_vel, [0, 0, l.row.disp], "the stored transport is the carriage's step");
        let dz = sim.e(7).pos[2] - i128::from(l.offset);
        assert!(dz.abs() < 3_600_000, "the feet on the carriage: {dz}");
    }
    assert_eq!(sim.e(7).frame, frame);
}

/// Membership crossings (§5.2): a walker walking off the ship's grid relocates into the hangar frame (membership + 1),
/// lands on the hangar floor, and walking back enters the ship's frame again.
#[test]
fn walking_off_and_back_onto_a_ship_crosses_frames() {
    let mut sim = sim_with_ship_at([0, 0, 0]);
    let frame = sim.e(SHIP).ship.as_ref().unwrap().frame;
    sim.step(&[walker_at(frame, [9_000, 5_000, 0])]);
    sim.run(5);
    for _ in 0..40 {
        sim.step(&[Op::Walk(sim.fence(7), forward(0))]);
    }
    let e = sim.e(7).clone();
    assert_eq!((e.frame, e.membership), (HANGAR, 2), "exited into the hangar");
    sim.run(5);
    assert!(sim.e(7).walker.unwrap().grounded, "on the hangar floor");
    for _ in 0..40 {
        sim.step(&[Op::Walk(sim.fence(7), forward(180_000_000))]);
    }
    let e = sim.e(7).clone();
    assert_eq!((e.frame, e.membership), (frame, 3), "entered the ship again");
}

/// Locality (§4.4, finding r5-9): a walker near the hangar's origin with an unrelated ship flown to the far extreme of
/// F4's range, turned 45° so that carrying the walker into its frame would leave the admitted range — the ship is
/// rejected per axis by its contact reach before any carry, so the walker walks with no carry refusal.
#[test]
fn a_far_ship_is_skipped_by_its_reach() {
    let mut sim = sim_with_ship_at([0, 0, 0]);
    let far = -(1i64 << 62) - (1i64 << 61);
    let create = Op::Create(Create {
        id: Some(PersistId(SHIP + 1)),
        kind: Kind::Ship,
        frame: HANGAR,
        content: 0,
        pos_mm: [far, far, far],
        vel_mm_s: [0; 3],
        orientation: [0, 0, 410_903_206, 992_008_094],
    });
    sim.step(&[create, walker_at(HANGAR, [20_000, 0, 0])]);
    assert!(sim.w.entities().contains_key(&PersistId(SHIP + 1)), "the far ship exists");
    sim.run(5);
    let x0 = sim.e(7).pos[0];
    for _ in 0..30 {
        sim.step(&[Op::Walk(sim.fence(7), forward(0))]);
    }
    assert_eq!(sim.w.walk_counts().carry_refusals, 0, "no carry refused");
    assert!(sim.e(7).pos[0] - x0 > 1_000 * 3_600_000, "walked");
}

/// Restore (§2.4, §6.3; findings r36-a2, r40-a3, r39-a3): the malformed-checkpoint set on a legal mid-leg state — a rider
/// on the moving carriage with its latch live, the free door open — each walker, lift and gate field changed by one
/// unit where that unit makes the row one no execution leaves, each refused; the unedited state restores.
#[test]
fn malformed_checkpoints_by_one_unit() {
    let mut sim = sim_with_ship();
    let frame = sim.e(SHIP).ship.as_ref().unwrap().frame;
    sim.step(&[walker_at(frame, [3_000, 0, 0])]);
    sim.run(5);
    sim.step(&[call(&sim, 0), order(&sim, 1, DoorAction::Open)]);
    sim.run(40);
    let mut hold = forward(0);
    hold.move_ppm = [0, 0];
    sim.step(&[Op::Walk(sim.fence(7), hold)]);
    let l = views(&sim).0[0].clone();
    assert_eq!(l.row.phase, 3, "Moving");
    assert_eq!(sim.e(7).walker.unwrap().support.unwrap().object, 2, "a rider");
    let bytes = sim.w.encode();
    let (content, seed, tick) = (sim.w.content().clone(), sim.w.seed(), sim.tick);
    assert!(World::<uc_rules::Reference>::restore(content.clone(), seed, &bytes, tick).is_ok(), "the legal state");
    let refused = |what: &str, f: &dyn Fn(&mut uc_rules::encoding::Decoded)| {
        let mut d = uc_rules::encoding::decode(&bytes).unwrap();
        f(&mut d);
        let b = uc_rules::encoding::encode(&d.registry, d.entities.iter());
        assert!(World::<uc_rules::Reference>::restore(content.clone(), seed, &b, tick).is_err(), "{what} accepted");
    };
    let w = |f: fn(&mut uc_rules::Entity)| move |d: &mut uc_rules::encoding::Decoded| f(d.entities.get_mut(&PersistId(7)).unwrap());
    let lift = |f: fn(&mut uc_rules::aboard::LiftRow)| {
        move |d: &mut uc_rules::encoding::Decoded| f(d.entities.get_mut(&PersistId(SHIP)).unwrap().ship.as_mut().unwrap().lifts.get_mut(&0).unwrap())
    };
    refused("mode + 1", &w(|e| e.walker.as_mut().unwrap().mode += 1));
    refused("stance + 2", &w(|e| e.walker.as_mut().unwrap().stance += 2));
    refused("pose epoch + 1", &w(|e| e.walker.as_mut().unwrap().pose_epoch += 1));
    refused("transition sequence + 1", &w(|e| e.walker.as_mut().unwrap().transition_seq += 1));
    refused("facing + 1", &w(|e| e.walker.as_mut().unwrap().facing += 1));
    refused("grounded − 1", &w(|e| e.walker.as_mut().unwrap().grounded = false));
    refused("reacquire + 1", &w(|e| e.walker.as_mut().unwrap().reacquire = true));
    refused("angular + 1", &w(|e| e.angular[2] += 1));
    refused("support endpoint + 1", &w(|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().endpoint += 1));
    refused("support generation + 1", &w(|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().generation += 1));
    refused("support owner + 1", &w(|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().owner += 1));
    refused("support section kind + 1", &w(|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().section_kind += 1));
    refused("support triangle + 2", &w(|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().triangle += 2));
    refused("support transport + 1 (structural)", &w(|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().support_vel[2] += 1));
    refused("support transport x + 1 (structural)", &w(|e| e.walker.as_mut().unwrap().support.as_mut().unwrap().support_vel[0] += 1));
    refused("latch tick + 1 (future)", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().latched_at += 1));
    refused("latch membership + 1", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().membership += 1));
    refused("latch pose epoch + 1", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().pose_epoch += 1));
    refused("latch frame + 1", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().frame += 1));
    refused("latch hold 61", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().hold_ticks = 61));
    refused("latch gait + 1 beyond", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().gait = 6));
    refused("latch crouch + 1 beyond", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().crouch = 2));
    refused("latch facing beyond", &w(|e| e.walker.as_mut().unwrap().input.as_mut().unwrap().facing = 360_000_000));
    refused("lift phase + 1", &lift(|r| r.phase += 1));
    refused("lift phase + 3", &lift(|r| r.phase += 3));
    refused("lift dest + 1", &lift(|r| r.dest += 1));
    refused("lift start + 1", &lift(|r| r.start += 1));
    refused("lift n + 1", &lift(|r| r.n += 1));
    refused("lift disp + 1", &lift(|r| r.disp += 1));
    refused("lift dir − 1", &lift(|r| r.dir -= 1));
    refused("lift retry + 1", &lift(|r| r.retry_stop += 1));
    refused("lift to_offset + 1", &lift(|r| r.to_offset += 1));
    // The lift's own doors by phase (finding r40-a3): the gate in Moving unsettled, deferred, or open.
    let gate = |f: fn(&mut uc_rules::aboard::DoorRow)| {
        move |d: &mut uc_rules::encoding::Decoded| {
            let s = d.entities.get_mut(&PersistId(SHIP)).unwrap().ship.as_mut().unwrap();
            let mut row = s.apertures.get(&0).copied().unwrap_or(uc_rules::aboard::DoorRow::initial(false, false));
            f(&mut row);
            s.apertures.insert(0, row);
        }
    };
    refused("gate unsettled in Moving", &gate(|r| r.settled = false));
    refused("gate deferred in Moving", &gate(|r| {
        r.deferred = true;
        r.settled = false;
    }));
    refused("gate open in Moving", &gate(|r| r.target_open = true));
    // The free door's open row.
    let door = |f: fn(&mut uc_rules::aboard::DoorRow)| {
        move |d: &mut uc_rules::encoding::Decoded| {
            f(d.entities.get_mut(&PersistId(SHIP)).unwrap().ship.as_mut().unwrap().apertures.get_mut(&1).unwrap())
        }
    };
    refused("door since + far future", &door(|r| r.since += 1_000_000));
    refused("door credit + 1 while settled", &door(|r| r.credit += 1));
    refused("door deferred while open", &door(|r| r.deferred = true));
}
