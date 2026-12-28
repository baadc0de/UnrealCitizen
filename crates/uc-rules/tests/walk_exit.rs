//! WP-F8 §8 at runtime (implementation note i29; owner 2026-12-03: the player may leave a seat at any time): the exit is
//! never refused for want of a floor or of gravity. A Golem-like ship (no walkable interior: its pilot's exit end lies
//! beside and below its hull, outside its grid) landed on a hangar pad puts the walker on the pad; hovering in gravity, the
//! walker falls and lands; moving, it starts with the exit point's transport velocity; in a frame with no gravity it
//! drifts at constant velocity (Declared, §12); each through a checkpoint and restore mid-run. A C2-like seat whose exit
//! lies on the ship's own deck lands there, in the ship's frame.
#[path = "support/sim.rs"]
mod sim;
use sim::Sim;
use std::sync::Arc;
use uc_pack::interior::{ApertureRow, Grid, Interior, Owner, Seat, playable, role};
use uc_pack::{Actor, Aperture, Body, Bundle, Layer, Object, Pack, Point, Pose, PoseKind, Section, Transform, Triangle};
use uc_protocol::PersistId;
use uc_rules::command::DoorAction;
use uc_rules::walk::start::{ExitRefusal, seated_start};
use uc_rules::world::{SeatExit, SeatExitRefused};
use uc_rules::{Code, Content, Create, Incarnation, Kind, Op, Requirements, World};

const HANGAR: u32 = 1;
const SHIP: u64 = 40;
const WALKER: u64 = 7;
const Q1: i32 = 1 << 30;

fn quad(a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]) -> Vec<Triangle> {
    vec![[a, b, c], [a, c, d]]
}
fn cuboid(lo: [i32; 3], hi: [i32; 3]) -> Vec<Triangle> {
    let p = |x: usize, y: usize, z: usize| [if x == 0 { lo[0] } else { hi[0] }, if y == 0 { lo[1] } else { hi[1] }, if z == 0 { lo[2] } else { hi[2] }];
    [
        quad(p(0, 0, 0), p(0, 1, 0), p(1, 1, 0), p(1, 0, 0)),
        quad(p(0, 0, 1), p(1, 0, 1), p(1, 1, 1), p(0, 1, 1)),
        quad(p(0, 0, 0), p(1, 0, 0), p(1, 0, 1), p(0, 0, 1)),
        quad(p(0, 1, 0), p(0, 1, 1), p(1, 1, 1), p(1, 1, 0)),
        quad(p(0, 0, 0), p(0, 0, 1), p(0, 1, 1), p(0, 1, 0)),
        quad(p(1, 0, 0), p(1, 1, 0), p(1, 1, 1), p(1, 0, 1)),
    ]
    .concat()
}
fn object(id: &str, layer: Layer, triangles: Vec<Triangle>) -> Object {
    Object { id: id.into(), layer, triangles, aperture: None, open_triangles: None }
}
fn seat_pose(id: &str) -> Pose {
    Pose {
        id: id.into(),
        kind: PoseKind::Seat,
        initial: Transform { origin: Point::from([0, 0, 1_500]), axes: [Point::from([1_000_000, 0, 0]), Point::from([0, 1_000_000, 0]), Point::from([0, 0, 1_000_000])] },
        motion: None,
        dimensions_mm: None,
    }
}
fn seat(pose: u32, exit_um: [i32; 3]) -> Seat {
    Seat {
        pose,
        enter_ticks: 1,
        retract_ticks: 0,
        select_ticks: 1,
        deselect_ticks: 1,
        deploy_ticks: 0,
        exit_ticks: 1,
        exit_position_um: exit_um,
        exit_rotation: [0, 0, 0, Q1],
    }
}
/// A Golem-like ship: a closed hull box (x ±2 m, y ±1.5 m, z 1–3 m above its origin, its grid the same box) with no
/// walkable interior; its pilot seat (pose 0) exits beside the hull at `(3 m, 0, 0)` in its frame, outside the grid and
/// above nothing of its own. A second seat (pose 1) exits onto a small deck plate on the hull's roof (`z = 3 m`), inside
/// a grid that covers it: a C2-like exit that lands on the ship's own deck. Two more (poses 2, 3) exit 0.25 and 0.75 mm
/// beyond the pilot's.
fn ship() -> (Pack, Interior) {
    let pack = Pack {
        frame: "ship".into(),
        objects: vec![
            object("hull", Layer::Deck, cuboid([-2_000, -1_500, 1_000], [2_000, 1_500, 3_000])),
            object("grid", Layer::Grid, cuboid([-2_000, -1_500, 1_000], [2_000, 1_500, 6_000])),
        ],
        apertures: vec![],
        poses: vec![
            seat_pose("child/3:TEST_Golem_Seat_Pilot/pos_sit_pilot"),
            seat_pose("child/4:TEST_Roof_Seat/pos"),
            seat_pose("child/5:TEST_Edge_Seat/pos"),
            seat_pose("child/6:TEST_Edge_Seat/pos"),
        ],
        supports: vec![],
    };
    let mut i = Interior::inert(Owner::Vehicle, 0);
    i.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    i.seats = vec![seat(0, [3_000_000, 0, 0]), seat(1, [0, 0, 3_000_000]), seat(2, [3_000_250, 0, 0]), seat(3, [3_000_750, 0, 0])];
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    (pack, i)
}
/// The hangar: its floor at `z = 0` with a pad plate 100 mm high around the origin, under −9.81 m/s².
fn content() -> Arc<Content> {
    content_with(
        vec![
            object("floor", Layer::Deck, quad([-50_000, -50_000, -100], [50_000, -50_000, -100], [50_000, 50_000, -100], [-50_000, 50_000, -100])),
            object("pad", Layer::Deck, cuboid([-8_000, -8_000, -100], [8_000, 8_000, 0])),
        ],
        9_810_000,
    )
}
/// The same ship over a hangar of `objects` under `g` µm/s² toward −Z.
fn content_with(objects: Vec<Object>, g: i64) -> Arc<Content> {
    let (pack, interior) = ship();
    with_vehicle(pack, interior, objects, g)
}
fn with_vehicle(pack: Pack, interior: Interior, objects: Vec<Object>, g: i64) -> Arc<Content> {
    let hangar = Pack {
        frame: "hangar".into(),
        objects,
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    };
    let mut hi = Interior::inert(Owner::Environment, 0);
    hi.grid = Some(Grid { gravity_um_s2: [0, 0, -g], inherit: false, extent: None });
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
    Arc::new(Content::new(uc_rules::landing::with_inert_landings(Bundle { sections }), [4; 32], &Requirements::rules()).unwrap())
}
/// Part B's release at the next tick's stage 1: the walker created where the exit puts it, grounded on its floor when it
/// has one, queried and committed in one step (`World::exit_seat`), the exit it applies the one queried before; then the
/// tick advanced.
fn exit_now(sim: &mut Sim, pose: u32, exit: &SeatExit) -> Code {
    sim.tick += 1;
    let (code, applied) = sim.w.exit_seat(PersistId(WALKER), PersistId(SHIP), pose, 0, sim.tick);
    assert_eq!(applied.as_ref(), Ok(exit), "the exit applied is the one queried");
    sim.w.advance(uc_protocol::Tick(sim.tick));
    code
}
fn sim_with_ship(frame: u32, pos_mm: [i64; 3], vel_mm_s: [i64; 3]) -> Sim {
    sim_on(content(), frame, pos_mm, vel_mm_s)
}
fn sim_on(content: Arc<Content>, frame: u32, pos_mm: [i64; 3], vel_mm_s: [i64; 3]) -> Sim {
    let mut sim: Sim = Sim::on(content);
    let create = Op::Create(Create { id: Some(PersistId(SHIP)), kind: Kind::Ship, frame, content: 0, pos_mm, vel_mm_s, orientation: [0; 4] });
    assert_eq!(sim.step(&[create]), vec![Code::Applied]);
    sim
}
fn sim_with_ship_at(pos_mm: [i64; 3]) -> Sim {
    sim_with_ship(HANGAR, pos_mm, [0; 3])
}
/// The exit, the walker created there, and the world's twin restored from a checkpoint after `mid` ticks, run on with it to
/// `ticks`: the restored run equals the uninterrupted one at every later tick.
fn exit_and_run(sim: &mut Sim, pose: u32, mid: u64, ticks: u64, mut each: impl FnMut(&Sim, u64)) -> SeatExit {
    let exit = sim.w.seat_exit(PersistId(SHIP), pose, 0, sim.tick + 1).expect("an exit is never refused for want of a floor");
    assert_eq!(exit_now(sim, pose, &exit), Code::Applied);
    let mut twin: Option<Sim> = None;
    for k in 1..=ticks {
        each(sim, k);
        if k == mid {
            let mut t: Sim = Sim::on(sim.w.content().clone());
            t.w = World::restore(sim.w.content().clone(), sim.w.seed(), &sim.w.encode(), sim.tick).expect("the state restores");
            t.tick = sim.tick;
            twin = Some(t);
        }
        sim.run(1);
        if let Some(t) = twin.as_mut() {
            t.run(1);
            assert_eq!(t.w.state_hash(), sim.w.state_hash(), "restored at {mid}, equal at {k}");
        }
    }
    assert!(twin.is_some(), "restored mid-run");
    exit
}

#[test]
fn a_fixed_fighter_seat_can_release_through_an_open_gateway() {
    let (mut pack, mut interior) = ship();
    let seat_id = "fighter/pilot";
    pack.poses[0].id = seat_id.into();
    interior.seats[0].select_ticks = 24;
    pack.apertures.push(Aperture { id: "canopy".into(), initial_open: Some(false), open_tag: Some("Open".into()), close_tag: Some("Close".into()) });
    let shell = cuboid([2_800, -500, 300], [3_200, 500, 1_300]);
    let open = shell.iter().map(|tri| tri.map(|[x, y, z]| [x, y + 3_000, z])).collect();
    pack.objects.push(Object { id: "canopy".into(), layer: Layer::Deck, triangles: shell, aperture: Some(0), open_triangles: Some(open) });
    let playback = 12;
    interior.apertures.push(ApertureRow {
        role: role::DOOR, open_ticks: playback, close_ticks: playback, open_play_ticks: playback, close_play_ticks: playback,
        playable: playable::BOTH, initial_locked: false, origin_mm: [3_000, 0, 800],
    });
    interior.provenance = interior.provenance_rows().into_iter().map(|row| format!("test:{row}")).collect();

    let pose = seated_start(&pack, &interior, seat_id).unwrap();
    let content = with_vehicle(pack, interior, vec![], 0);
    let mut sim = sim_on(content, HANGAR, [0; 3], [0; 3]);
    assert!(!sim.w.entities().contains_key(&PersistId(WALKER)));
    assert!(matches!(sim.w.seat_exit(PersistId(SHIP), pose, 0, sim.tick + 1), Err(SeatExitRefused::Exit(ExitRefusal::Blocked(_)))));
    let order = Op::DoorOrder {
        ship: Incarnation { entity: PersistId(SHIP), generation: sim.fence(SHIP).generation },
        actor: WALKER, aperture: 0, action: DoorAction::Open, access: 0,
    };
    assert_eq!(sim.step(&[order]), vec![Code::Applied]);
    sim.run(u64::from(playback));
    let exit = sim.w.seat_exit(PersistId(SHIP), pose, 0, sim.tick + 1).unwrap();
    assert_eq!(exit_now(&mut sim, pose, &exit), Code::Applied);
    assert_eq!((sim.e(WALKER).frame, exit.feet_mm), (HANGAR, [3_000, 0, 0]));
}

/// The Golem landed on the pad (its origin on the pad's top): the pilot's exit lies outside the ship's grid, so the walker
/// is in the hangar's frame, its feet on the pad's top (the pad, not the ship, is the floor), at rest; created there, its
/// first tick lands it on that pad triangle and it stays grounded (through a checkpoint and restore).
#[test]
fn the_golem_exit_lands_on_the_pad() {
    let mut sim = sim_with_ship_at([0, 0, 0]);
    let exit = sim.w.seat_exit(PersistId(SHIP), 0, 0, sim.tick + 1).expect("the exit");
    assert_eq!(exit.frame, HANGAR, "outside the ship's grid: the hangar's frame");
    let floor = exit.floor.expect("a floor within the step span");
    assert_eq!((floor.section_kind, floor.object), (2, 1), "on the pad (the environment's object 1)");
    assert_eq!(exit.feet_mm[0..2], [3_000, 0]);
    assert!(exit.feet_mm[2].abs() <= 1, "on the pad's top: {:?}", exit.feet_mm);
    assert_eq!(exit.facing_udeg, 0);
    exit_and_run(&mut sim, 0, 30, 60, |sim, k| {
        let w = sim.e(WALKER).walker.unwrap();
        let s = w.support.expect("grounded from its first tick");
        assert!(w.grounded && s.section_kind == 2 && s.object == 1, "on the pad at {k}: {w:?}");
    });
}

/// The same exit with the ship hovering 3 m above the pad in gravity: no floor within the step span — never refused: the
/// walker is created airborne at the exit end, falls under the hangar's gravity and lands on the pad (through a checkpoint
/// and restore mid-fall).
#[test]
fn the_hovering_golem_exit_falls_and_lands() {
    let mut sim = sim_with_ship_at([0, 0, 3_000]);
    let exit = exit_and_run(&mut sim, 0, 10, 90, |_, _| {});
    assert_eq!((exit.frame, exit.floor), (HANGAR, None), "airborne at the exit end");
    assert!(exit.feet_mm[2] > 2_000, "{:?}", exit.feet_mm);
    let w = sim.e(WALKER).walker.unwrap();
    assert!(w.grounded && w.support.is_some_and(|s| s.section_kind == 2 && s.object == 1), "landed on the pad: {w:?}");
    assert!(sim.e(WALKER).pos[2].abs() <= 3_600_000, "on the pad's top");
}

/// Exiting a moving ship: the walker starts with the exit point's transport velocity in its new frame (the ship's velocity:
/// it does not rotate), exactly the carried value, and keeps falling with it (through a checkpoint and restore mid-fall).
#[test]
fn a_moving_exit_carries_the_transport_velocity() {
    let mut sim = sim_with_ship(HANGAR, [0, 0, 3_000], [4_000, -1_500, 0]);
    let ship = sim.e(SHIP).clone();
    let exit = sim.w.seat_exit(PersistId(SHIP), 0, 0, sim.tick + 1).expect("the exit");
    assert_eq!(ship.angular, [0; 3]);
    assert_eq!(exit.vel, ship.vel, "the exit point's transport velocity is the ship's");
    assert_eq!(exit.vel_mm_s, uc_rules::position::velocity_mm_s(ship.vel));
    assert_eq!(exit.frame, HANGAR);
    let x0 = exit.feet_mm[0];
    exit_and_run(&mut sim, 0, 5, 20, |_, _| {});
    let e = sim.e(WALKER);
    assert!(e.pos[0] / 3_600_000 - i128::from(x0) > 1_000, "carried along +X at about 4 m/s: {:?}", e.pos);
}

/// Exiting in a zero-gravity frame (the root frame, in space; Declared, §12): never refused — the walker is created
/// airborne at the exit end with the ship's velocity (its flight model slowing it from the created 1.1 m/s) and drifts: its velocity constant and its feet advancing by exactly
/// that velocity every tick for 120 ticks (through a checkpoint and restore mid-drift). The roof seat's exit lies inside
/// the ship's grid, whose gravity is the ship's own, so it lands on the roof.
#[test]
fn a_zero_g_exit_drifts() {
    let mut sim = sim_with_ship(0, [0; 3], [1_000, 500, -250]);
    let frame = sim.e(SHIP).ship.as_ref().unwrap().frame;
    let roof = sim.w.seat_exit(PersistId(SHIP), 1, 0, sim.tick + 1).expect("the ship's grid gravity holds on its roof");
    assert_eq!((roof.frame, roof.floor.map(|f| f.owner)), (frame, Some(SHIP)));
    let ship_vel = sim.e(SHIP).vel;
    let mut last: Option<(uc_rules::position::Exact, [i64; 3])> = None;
    let exit = exit_and_run(&mut sim, 0, 60, 120, |sim, k| {
        let e = sim.e(WALKER);
        assert!(!e.walker.unwrap().grounded, "airborne at {k}");
        if let Some((p, v)) = last {
            assert_eq!(e.vel, v, "a constant velocity at {k}");
            assert_eq!(e.pos, std::array::from_fn(|i| p[i] + i128::from(v[i])), "drifting by its velocity at {k}");
        }
        last = Some((e.pos, e.vel));
    });
    assert_eq!((exit.frame, exit.floor), (0, None));
    assert_eq!(exit.vel, ship_vel, "the ship's velocity at the exit (it does not rotate)");
    assert!(exit.vel != [0; 3]);
}

/// The seat's own data: a pose that is no `Seat` pose, an unknown ship.
#[test]
fn exits_of_no_seat() {
    let sim = sim_with_ship_at([0, 0, 0]);
    assert_eq!(sim.w.seat_exit(PersistId(SHIP), 4, 0, sim.tick + 1), Err(SeatExitRefused::NoSeat));
    assert_eq!(sim.w.seat_exit(PersistId(99), 0, 0, sim.tick + 1), Err(SeatExitRefused::NoShip));
}

/// A C2-like exit onto the ship's own deck (its roof plate, inside its grid): the walker is in the ship's frame, on the
/// ship's triangle, at rest in that frame, wherever the ship is (hovering included) — that floor is its own.
#[test]
fn an_exit_onto_the_ships_own_deck() {
    for z in [0, 3_000] {
        let sim = sim_with_ship_at([0, 0, z]);
        let frame = sim.e(SHIP).ship.as_ref().unwrap().frame;
        let exit = sim.w.seat_exit(PersistId(SHIP), 1, 0, sim.tick + 1).expect("the roof is the floor");
        let floor = exit.floor.expect("on its own deck");
        assert_eq!((exit.frame, floor.section_kind, floor.owner, exit.vel), (frame, 1, SHIP, [0; 3]));
        assert_eq!(exit.feet_mm, [0, 0, 3_000]);
    }
}

/// Review r1 of PR #107, finding 2: an exit that finds a floor creates the walker **grounded** on it, never leaving it to
/// the first tick's crossing — under an admitted, very weak gravity (10 µm/s²) over a sloped floor `z = x ÷ 1000` whose
/// height at the exit is 0.5 mm (the feet rounded up to 1 mm, half a millimetre above it): grounded on the floor at
/// creation and at every one of the next 120 ticks (before the fix it stayed airborne, the first tick's fall too short to
/// cross); checkpointed and restored mid-run.
#[test]
fn a_floor_found_starts_the_walker_grounded() {
    let slope = vec![object("slope", Layer::Deck, quad([-20_000, -20_000, -20], [20_000, -20_000, 20], [20_000, 20_000, 20], [-20_000, 20_000, -20]))];
    let mut sim = sim_on(content_with(slope, 10), HANGAR, [-2_500, 0, 0], [0; 3]);
    let exit = sim.w.seat_exit(PersistId(SHIP), 0, 0, sim.tick + 1).expect("the exit");
    let s = exit.support.expect("the sloped floor under the exit");
    assert_eq!((s.section_kind, s.object, s.support_vel), (2, 0, [0; 3]));
    assert_eq!(exit.feet_mm[2], 1, "rounded up half a millimetre above the floor: {:?}", exit.feet_mm);
    exit_and_run(&mut sim, 0, 60, 120, |sim, k| {
        let w = sim.e(WALKER).walker.unwrap();
        assert!(w.grounded && w.support.is_some_and(|x| x.section_kind == 2), "tick {k}: grounded on the floor: {w:?}");
    });
}

/// Finding 2, moving exits: the Golem landed on the pad but lifting off (500 mm/s upward at creation): the exit grounds the
/// walker on the pad (the environment's, no transport) with the exit point's velocity kept — the ship's — and the next
/// ticks keep it grounded on the pad (its support-relative velocity resolved by the grounded law).
#[test]
fn a_moving_exit_starts_grounded_with_its_velocity() {
    let mut sim = sim_with_ship(HANGAR, [0, 0, 0], [0, 0, 500]);
    let ship_vel = sim.e(SHIP).vel;
    assert!(ship_vel[2] > 0, "the ship rising: {ship_vel:?}");
    let exit = sim.w.seat_exit(PersistId(SHIP), 0, 0, sim.tick + 1).expect("the exit");
    assert_eq!(exit.vel, ship_vel, "the exit point's transport velocity");
    let s = exit.support.expect("the pad under the exit");
    assert_eq!((s.section_kind, s.object, s.support_vel), (2, 1, [0; 3]));
    assert_eq!(exit_now(&mut sim, 0, &exit), Code::Applied);
    for k in 0..10 {
        let w = sim.e(WALKER).walker.unwrap();
        assert!(w.grounded && w.support.is_some_and(|x| x.section_kind == 2 && x.object == 1), "tick {k}: on the pad: {w:?}");
        sim.run(1);
    }
}

/// Review r1 of PR #107, finding 4: the final feet are bounded, not the exit end — an exit 100 mm below `+2²²` mm with a
/// floor at exactly `2²²` mm is admitted (the feet at the bound); with the floor one millimetre higher the feet would
/// leave it: `OutOfRange`.
#[test]
fn the_position_bound_applies_to_the_final_feet() {
    let top = 1i32 << 22;
    for (floor, ok) in [(top, true), (top + 1, false)] {
        let plate = vec![object("plate", Layer::Deck, quad([-20_000, -20_000, floor], [20_000, -20_000, floor], [20_000, 20_000, floor], [-20_000, 20_000, floor]))];
        let sim = sim_on(content_with(plate, 9_810_000), HANGAR, [0, 0, i64::from(top) - 100], [0; 3]);
        let r = sim.w.seat_exit(PersistId(SHIP), 0, 0, sim.tick + 1);
        if ok {
            let exit = r.expect("the feet at the bound");
            assert_eq!(exit.feet_mm[2], i64::from(top));
            assert!(exit.support.is_some());
        } else {
            assert_eq!(r, Err(SeatExitRefused::OutOfRange));
        }
    }
}

/// Astra r3 of PR #107, finding 6: the position bound applies to the final feet only — in zero gravity, an exit end 0.25 mm
/// past `+2²²` mm rounds onto the bound and is admitted (the feet at `2²²` mm); 0.75 mm past rounds beyond it: `OutOfRange`.
#[test]
fn an_exit_end_past_the_bound_that_rounds_onto_it_is_admitted() {
    let top = 1i64 << 22;
    let sim = sim_on(content_with(vec![], 0), HANGAR, [top - 3_000, 0, 10_000], [0; 3]);
    let exit = sim.w.seat_exit(PersistId(SHIP), 2, 0, sim.tick + 1).expect("rounded onto the bound");
    assert_eq!((exit.frame, exit.feet_mm[0], exit.floor), (HANGAR, top, None));
    assert_eq!(sim.w.seat_exit(PersistId(SHIP), 3, 0, sim.tick + 1), Err(SeatExitRefused::OutOfRange));
}
