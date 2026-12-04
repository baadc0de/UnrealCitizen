//! WP-F8 §5.2 with WP-F5's body crossings (Astra r4 of PR #107, finding 1): a walker's recorded support is reconciled with
//! the frame tree stage 6 leaves, so every tick's state restores.
#[path = "support/bodies.rs"]
mod bodies;
#[path = "support/sim.rs"]
mod sim;
use bodies::*;
use sim::*;
use std::sync::Arc;
use uc_pack::interior::{Grid, Interior, Owner};
use uc_pack::{Actor, Body as SectionBody, Bundle, Layer, Object, Pack, Section, Triangle};
use uc_protocol::PersistId;
use uc_rules::{Code, Content, Create, Kind, Op, Requirements, World};

const B: u32 = 3;
const R_MM: i64 = 2_000_000_000; // the body's grid radius
const DECKED: u64 = 40;
const GRIDDED: u64 = 41;
const WALKER: u64 = 7;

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
fn vehicle(id: &str, objects: Vec<Object>, grid: Option<Grid>) -> Vec<Section> {
    let pack = Pack { frame: id.into(), objects, apertures: vec![], poses: vec![], supports: vec![] };
    let mut i = Interior::inert(Owner::Vehicle, 0);
    i.grid = grid;
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    vec![
        Section::new(id, SectionBody::Vehicle(pack)),
        Section::new(id, SectionBody::Flight(flight())),
        Section::new(id, SectionBody::Quantum(quantum())),
        Section::new(id, SectionBody::Interior(i)),
    ]
}

/// A static body 5,000 km out in the star frame (its grid 2,000 km); vehicle 0 a gridless deck 1 m below its origin,
/// vehicle 1 a gridded box (x, y ±5 m, z ±3 m, −9.81 m/s²) with no geometry of its own.
fn content() -> Arc<Content> {
    let spec = BodySpec { period_ms: 0, ..BodySpec::default() };
    let world = section(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [5_000 * KM, 0, 0], spec)]);
    let deck = Object { id: "deck".into(), layer: Layer::Deck, triangles: quad([-20_000, -20_000, -1_000], [20_000, -20_000, -1_000], [20_000, 20_000, -1_000], [-20_000, 20_000, -1_000]), aperture: None, open_triangles: None };
    let grid = Object { id: "grid".into(), layer: Layer::Grid, triangles: cuboid([-5_000, -5_000, -3_000], [5_000, 5_000, 3_000]), aperture: None, open_triangles: None };
    let actor: Actor = serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap();
    let mut sections = vehicle("decked", vec![deck], None);
    sections.extend(vehicle("gridded", vec![grid], Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None })));
    sections.push(Section::new("route", SectionBody::World(world)));
    sections.push(Section::new("Player", SectionBody::Actor(actor)));
    Arc::new(Content::new(uc_rules::landing::with_inert_landings(Bundle { sections }), [3; 32], &Requirements::rules()).unwrap())
}

fn restored(sim: &Sim) -> Sim {
    let mut twin: Sim = Sim::on(sim.w.content().clone());
    twin.w = World::restore(sim.w.content().clone(), sim.w.seed(), &sim.w.encode(), sim.tick).unwrap_or_else(|e| panic!("tick {}: {e}", sim.tick));
    twin.tick = sim.tick;
    twin
}

/// A walker in a gridded ship's frame at the body's pole, standing on a sibling ship's deck that rises through the
/// grid's surface: the decked ship's origin crosses into the star frame while the gridded ship and the walker stay in the
/// body. On that tick the walker cannot keep a support that left its contact set: it is airborne, its support cleared,
/// and the tick's checkpoint restores (before, restore refused it: "a support's owner is not a live member of the
/// walker's contact set"), every tick's restored twin stepping on equal.
#[test]
fn a_support_that_leaves_the_frame_tree_is_cleared_on_that_tick() {
    let mut sim: Sim = Sim::on(content());
    let create = |id: u64, frame: u32, content: u32, pos_mm: [i64; 3], kind: Kind| {
        Op::Create(Create { id: Some(PersistId(id)), kind, frame, content, pos_mm, vel_mm_s: [0; 3], orientation: [0; 4] })
    };
    let low = R_MM - 2_000;
    assert_eq!(sim.step(&[create(GRIDDED, B, 1, [0, 0, low], Kind::Ship), create(DECKED, B, 0, [0, 0, low + 600], Kind::Ship)]), vec![Code::Applied, Code::Applied]);
    let frame = sim.e(GRIDDED).ship.as_ref().unwrap().frame;
    assert_eq!(sim.step(&[create(WALKER, frame, 0, [0, 0, -400], Kind::Walker)]), vec![Code::Applied]);
    sim.run(20);
    let part = sim.e(WALKER).walker.unwrap();
    assert!(part.support.is_some_and(|s| s.owner == DECKED), "standing on the sibling's deck: {part:?}");
    // The decked ship put 1 mm inside the grid's surface, rising 50 mm a tick; the walker moved up with it, its support's
    // transport the ship's.
    let v = 50 * 3_600_000i64;
    sim.edit(|d| {
        let a = d.entities.get_mut(&PersistId(DECKED)).unwrap();
        let lift = i128::from(R_MM + 990) * 3_600_000 - a.pos[2];
        a.pos[2] += lift;
        a.vel = [0, 0, v];
        let w = d.entities.get_mut(&PersistId(WALKER)).unwrap();
        w.pos[2] += lift;
        w.vel = [0, 0, v];
        let p = w.walker.as_mut().unwrap();
        p.support.as_mut().unwrap().support_vel = [0, 0, v];
    });
    restored(&sim);
    for _ in 0..120 {
        sim.run(1);
        restored(&sim);
        if sim.e(DECKED).frame != B {
            break;
        }
        let part = sim.e(WALKER).walker.unwrap();
        assert!(part.support.is_some_and(|s| s.owner == DECKED), "riding the rising deck: {part:?}");
    }
    let w = sim.e(WALKER).clone();
    assert_ne!(sim.e(DECKED).frame, B, "the decked ship crossed out of the body's grid");
    assert_eq!((w.frame, sim.e(GRIDDED).frame), (frame, B), "the gridded ship and the walker stayed");
    let part = w.walker.unwrap();
    assert!(!part.grounded && part.support.is_none(), "the support left the contact set: {part:?}");
    let mut twin = restored(&sim);
    for _ in 0..10 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}
