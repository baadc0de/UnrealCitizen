//! Holistic review CORE-4: stages 4 and 6 with the walker index and the idle-ship skip against the reference path
//! (every ship, each ship's near walkers by a scan of the entities), and the indexed near walkers against the scan.
//!
//! The walk bundle (`ucsim/builtin/walk.pack`: a hangar under gravity; a ship with a deck, a lift with its gate, a free
//! door and a sensor around it; the Player actor): two worlds take the same random commands for several hundred ticks —
//! ships created at the root and in the hangar, ships reframed into one another, walkers placed on decks, beside doors
//! and into the sensors' boxes, door orders, lift calls and walk input — one through the indexed stages, one through
//! the reference. Their encodings and walker diagnostics are equal at every tick.
//!
//! CORE-5 (review r1 of PR #115): the contact set's member list against an **independent oracle**, the list as it was
//! built before the change (`members_before`, the body of `members_in` at `29fb107`, which shares nothing with
//! `member_slots`): the same members in the same order with the same carriers, and the same identities, for every
//! frame at every tick of the random run and of a second scenario in which a ship **arrives in a walker's contact set
//! during stage 6** (it crosses into a body's grid) while penetrating the walker, so the arrival check counts.
use super::*;
use crate::command::{DoorAction, Walk};
use crate::content::Requirements;
use crate::walk::scene::{Carrier, Member, Role, Step};
use walk_rules::{REFERENCE_STAGES, ShipIndex};

/// The member list of a walker in frame `w` as `World::members_in` built it before `member_slots` existed (`29fb107`,
/// unchanged but for `self`): the oracle of the list's members, order and carriers.
fn members_before<'a>(world: &'a World, w: u32, k: u64, index: &ShipIndex) -> Option<Vec<Member<'a>>> {
    let mut out = Vec::new();
    let frame = world.registry.frames.get(&w)?;
    macro_rules! push {
        ($role:expr, $f:expr, $end:expr, $start:expr, $out:expr $(,)?) => {{
            let index = $out.len() as u32;
            if let Some(m) = world.member_for($role, $f, $end, $start, k, index) {
                $out.push(m);
            }
        }};
    }
    push!(Role::Own, w, Carrier::identity(), Carrier::identity(), &mut out);
    let ship_frames = |parent: u32| -> Vec<(PersistId, u32)> { index.get(&parent).cloned().unwrap_or_default() };
    if let FrameKind::Ship { .. } = frame.kind {
        let parent = frame.parent;
        let up_end = Step::Up(world.frame_lk(w, false)?);
        let up_start = Step::Up(world.frame_lk(w, true)?);
        push!(Role::Parent, parent, Carrier { steps: vec![up_end] }, Carrier { steps: vec![up_start] }, &mut out);
        let mut ships: Vec<(PersistId, u32)> = ship_frames(w);
        ships.extend(ship_frames(parent).into_iter().filter(|(_, f)| *f != w));
        ships.sort();
        for (_, f) in ships {
            let (end, start) = if world.registry.frames[&f].parent == w {
                (vec![Step::Down(world.frame_lk(f, false)?)], vec![Step::Down(world.frame_lk(f, true)?)])
            } else {
                (vec![up_end, Step::Down(world.frame_lk(f, false)?)], vec![up_start, Step::Down(world.frame_lk(f, true)?)])
            };
            push!(Role::Ship, f, Carrier { steps: end }, Carrier { steps: start }, &mut out);
        }
    } else {
        for (_, f) in ship_frames(w) {
            push!(
                Role::Ship,
                f,
                Carrier { steps: vec![Step::Down(world.frame_lk(f, false)?)] },
                Carrier { steps: vec![Step::Down(world.frame_lk(f, true)?)] },
                &mut out,
            );
        }
    }
    Some(out)
}

/// What the tick's rules read of a member, without its borrowed sections: place, role, identity, frame, carriers,
/// collisions and carriage offsets.
type MemberKey = (u32, Role, (u32, u64, u32), u32, Carrier, Carrier, Vec<bool>, Vec<i64>, Vec<i64>);
fn keys(members: Option<Vec<Member<'_>>>) -> Option<Vec<MemberKey>> {
    members.map(|ms| {
        ms.into_iter()
            .map(|m| (m.index, m.role, (m.section_kind, m.owner, m.generation), m.frame, m.end, m.start, m.open, m.carriage_end, m.carriage_start))
            .collect()
    })
}

/// Every frame's member list and identities against the oracle; returns how many members were compared and how many
/// lists held ships both under the walker's frame and beside it (where the list's order is a merge of two sources).
fn members_are_the_oracles(w: &World, tick: u64, what: &str) -> (u64, u64) {
    let index = w.ship_index();
    let (mut members, mut merged) = (0, 0);
    for &frame in w.registry.frames.keys() {
        let oracle = keys(members_before(w, frame, tick, &index));
        assert_eq!(keys(w.members_in(frame, tick, &index)), oracle, "{what}: frame {frame}'s members are the oracle's, in its order");
        let ids = oracle.as_ref().map(|ms| ms.iter().map(|m| m.2).collect::<Vec<_>>());
        assert_eq!(w.member_ids_in(frame, &index), ids, "{what}: frame {frame}'s member identities are the oracle's, in its order");
        members += oracle.as_ref().map_or(0, |ms| ms.len() as u64);
        if let Some(Frame { kind: FrameKind::Ship { .. }, parent, .. }) = w.registry.frames.get(&frame) {
            let siblings = index.get(parent).is_some_and(|s| s.iter().any(|(_, f)| *f != frame));
            merged += u64::from(siblings && index.get(&frame).is_some_and(|s| !s.is_empty()));
        }
    }
    (members, merged)
}

fn content() -> Arc<Content> {
    let bytes = include_bytes!("../../ucsim/builtin/walk.pack");
    let (bundle, digest) = uc_pack::Bundle::decode(bytes).expect("the walk bundle decodes");
    Arc::new(Content::new(bundle, *digest.as_bytes(), &Requirements::rules()).expect("the walk bundle is admitted"))
}

struct Rng(u64);
impl Rng {
    fn next(&mut self, n: u64) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0 % n
    }
    fn range(&mut self, lo: i64, hi: i64) -> i64 {
        lo + self.next((hi - lo + 1) as u64) as i64
    }
}

fn fence(w: &World, id: PersistId) -> Fence {
    let e = &w.entities()[&id];
    Fence { entity: id, generation: u64::from(e.generation), frame: e.frame, membership: e.membership }
}
fn ships(w: &World) -> Vec<PersistId> {
    w.entities().iter().filter(|(_, e)| e.ship.is_some()).map(|(id, _)| *id).collect()
}
fn walkers(w: &World) -> Vec<PersistId> {
    w.entities().iter().filter(|(_, e)| e.walker.is_some()).map(|(id, _)| *id).collect()
}

/// One tick's random commands, built from the world's current state (fences, frames, generations).
fn commands(w: &World, rng: &mut Rng, tick: u64, next_ship: &mut u64) -> Vec<Op> {
    let mut ops = Vec::new();
    let (all_ships, all_walkers) = (ships(w), walkers(w));
    // A new ship now and then: at the root (at rest: no gravity there) or in the hangar (it falls past the walkers).
    if tick % 37 == 1 && all_ships.len() < 14 {
        let hangar = rng.next(2) == 0;
        let pos_mm = if hangar {
            [rng.range(-20_000, 20_000), rng.range(-20_000, 20_000), rng.range(0, 30_000)]
        } else {
            [rng.range(-3, 3) * 40_000, rng.range(-3, 3) * 40_000, 0]
        };
        ops.push(Op::Create(Create {
            id: Some(PersistId(*next_ship)),
            kind: Kind::Ship,
            frame: u32::from(hangar),
            content: 0,
            pos_mm,
            vel_mm_s: [0; 3],
            orientation: [0, 0, rng.range(0, 1 << 29) as i32, 1 << 30],
        }));
        *next_ship += 1;
    }
    for _ in 0..rng.next(4) {
        let pick_ship = |rng: &mut Rng| (!all_ships.is_empty()).then(|| all_ships[rng.next(all_ships.len() as u64) as usize]);
        let pick_walker = |rng: &mut Rng| (!all_walkers.is_empty()).then(|| all_walkers[rng.next(all_walkers.len() as u64) as usize]);
        match rng.next(10) {
            // A door order: the free door (1) mostly, the gate (0, bound to the lift) and an aperture that does not exist.
            0..=2 => {
                let Some(ship) = pick_ship(rng) else { continue };
                let generation = u64::from(w.entities()[&ship].generation);
                let aperture = [1, 1, 1, 0, 2][rng.next(5) as usize];
                let action = DoorAction::from_code(1 + rng.next(6) as u32).unwrap();
                ops.push(Op::DoorOrder { ship: Incarnation { entity: ship, generation }, actor: 7, aperture, action, access: 0 });
            }
            // A lift call or a close.
            3 | 4 => {
                let Some(ship) = pick_ship(rng) else { continue };
                let generation = u64::from(w.entities()[&ship].generation);
                ops.push(Op::LiftCall {
                    ship: Incarnation { entity: ship, generation },
                    actor: 7,
                    lift: 0,
                    stop: rng.next(2) as u32,
                    close: rng.next(4) == 0,
                    source: 0,
                });
            }
            // A walker placed aboard a ship: on the deck, in the doorway, in the sensor's box or on the carriage.
            5 | 6 => {
                let (Some(walker), Some(ship)) = (pick_walker(rng), pick_ship(rng)) else { continue };
                let e = &w.entities()[&walker];
                let frame = w.entities()[&ship].ship.as_ref().unwrap().frame;
                let place_mm = match rng.next(4) {
                    0 => [rng.range(-900, 900), rng.range(4_700, 5_300), 0],
                    1 => [rng.range(-1_900, 1_900), rng.range(3_100, 6_900), 0],
                    2 => [rng.range(2_200, 3_800), rng.range(-800, 800), 0],
                    _ => [rng.range(-9_000, 9_000), rng.range(-9_000, 9_000), 0],
                };
                let part = e.walker.as_ref().unwrap();
                ops.push(Op::Walk(
                    fence(w, walker),
                    Walk {
                        pose_epoch: part.pose_epoch,
                        move_ppm: [0, 0],
                        facing: 0,
                        gait: 4,
                        jump_seq: part.jump_seq,
                        crouch: 0,
                        hold_ticks: 1,
                        action: 2,
                        action_ref: frame,
                        action_end: 0,
                        place_mm,
                    },
                ));
            }
            // A walker sent back to its frame's parent (out of a ship), near where the hangar's ships are created.
            7 => {
                let Some(walker) = pick_walker(rng) else { continue };
                let e = &w.entities()[&walker];
                let Some(parent) = w.registry().frames.get(&e.frame).map(|f| f.parent).filter(|_| e.frame != ROOT) else { continue };
                let part = e.walker.as_ref().unwrap();
                ops.push(Op::Walk(
                    fence(w, walker),
                    Walk {
                        pose_epoch: part.pose_epoch,
                        move_ppm: [0, 0],
                        facing: 0,
                        gait: 4,
                        jump_seq: part.jump_seq,
                        crouch: 0,
                        hold_ticks: 1,
                        action: 2,
                        action_ref: parent,
                        action_end: 0,
                        place_mm: [rng.range(-15_000, 15_000), rng.range(-15_000, 15_000), 0],
                    },
                ));
            }
            // Walk input.
            8 => {
                let Some(walker) = pick_walker(rng) else { continue };
                let part = w.entities()[&walker].walker.as_ref().unwrap();
                ops.push(Op::Walk(
                    fence(w, walker),
                    Walk {
                        pose_epoch: part.pose_epoch,
                        move_ppm: [rng.range(-1_000_000, 1_000_000) as i32, rng.range(-1_000_000, 1_000_000) as i32],
                        facing: rng.next(360_000_000) as u32,
                        gait: rng.next(6) as u32,
                        jump_seq: part.jump_seq + rng.next(2) as u32,
                        crouch: rng.next(2) as u32,
                        hold_ticks: 1 + rng.next(60) as u32,
                        action: 0,
                        action_ref: 0,
                        action_end: 0,
                        place_mm: [0; 3],
                    },
                ));
            }
            // A ship reframed into another ship's frame, or back to the hangar or the root.
            _ => {
                let (Some(ship), Some(other)) = (pick_ship(rng), pick_ship(rng)) else { continue };
                let to = match rng.next(3) {
                    0 => w.entities()[&other].ship.as_ref().unwrap().frame,
                    1 => 1,
                    _ => ROOT,
                };
                ops.push(Op::Reframe(fence(w, ship), to));
            }
        }
    }
    ops
}

/// What the run reached: the test fails when the scenario stops exercising what it is for.
#[derive(Debug, Default)]
struct Reached {
    own: u64,
    child: u64,
    parent: u64,
    sibling: u64,
    by_sensor: u64,
    deferred: u64,
    lift_moving: u64,
    idle_ships: u64,
    applied_orders: u64,
    members: u64,
    merged_lists: u64,
    overlaps: u64,
}

fn run(seed: u64, ticks: u64, reached: &mut Reached) {
    let content = content();
    let mut a: World = World::new(content.clone(), UniverseSeed([9; 32])).unwrap();
    let mut r: World = World::new(content, UniverseSeed([9; 32])).unwrap();
    let mut rng = Rng(seed.wrapping_mul(0x9e37_79b9_7f4a_7c15) | 1);
    let mut next_ship = 100;
    // The walkers: some in the hangar, some at the root (a walker reaches a ship frame from the ship's parent frame).
    let mut first = Vec::new();
    for k in 0..6u64 {
        first.push(Op::Create(Create {
            id: Some(PersistId(10 + k)),
            kind: Kind::Walker,
            frame: u32::from(k % 2 == 0),
            content: 0,
            pos_mm: [k as i64 * 1_500 - 4_000, 0, 10],
            vel_mm_s: [0; 3],
            orientation: [0, 0, 0, 1 << 30],
        }));
    }
    for tick in 1..=ticks {
        let mut ops = commands(&a, &mut rng, tick, &mut next_ship);
        if tick == 1 {
            ops.splice(0..0, first.drain(..));
        }
        let codes_a: Vec<Code> = ops.iter().map(|op| a.apply(op, Tick(tick)).code).collect();
        a.advance(Tick(tick));
        REFERENCE_STAGES.with(|f| f.set(true));
        let codes_r: Vec<Code> = ops.iter().map(|op| r.apply(op, Tick(tick)).code).collect();
        r.advance(Tick(tick));
        REFERENCE_STAGES.with(|f| f.set(false));
        assert_eq!(codes_a, codes_r, "seed {seed} tick {tick}: the commands' outcomes");
        assert_eq!(a.encode(), r.encode(), "seed {seed} tick {tick}: the state through the indexed stages is the reference's");
        assert_eq!(a.walk_counts(), r.walk_counts(), "seed {seed} tick {tick}: the walker diagnostics");
        if tick == 1 {
            assert!(codes_a.iter().take(6).all(|c| *c == Code::Applied), "the walkers are created: {codes_a:?}");
        }
        reached.applied_orders += ops.iter().zip(&codes_a).filter(|(op, c)| matches!(op, Op::DoorOrder { .. } | Op::LiftCall { .. }) && **c == Code::Applied).count() as u64;
        // CORE-5: every frame's member list and identities are the oracle's (the list as built before the change).
        let (members, merged) = members_are_the_oracles(&a, tick, &format!("seed {seed} tick {tick}"));
        reached.members += members;
        reached.merged_lists += merged;
        // The indexed near walkers are the scan's, for every ship of the state the tick left.
        let index = a.walker_index();
        for (id, e) in a.entities() {
            let Some(part) = &e.ship else { continue };
            let scan = a.walkers_near(*id);
            let indexed = a.walkers_near_in(*id, &index);
            let key = |n: &walk_rules::NearWalkers| -> Vec<(PersistId, [Exact; 2], [u64; 3])> {
                n.iter().map(|(id, seg, d)| (*id, *seg, [d.r_mm.to_bits(), d.h_mm.to_bits(), d.r_g_mm.to_bits()])).collect()
            };
            assert_eq!(key(&indexed), key(&scan), "seed {seed} tick {tick}: ship {} near walkers", id.0);
            let parent = a.registry().frames[&part.frame].parent;
            for (walker, ..) in &scan {
                let wf = a.entities()[walker].frame;
                if wf == part.frame {
                    reached.own += 1;
                } else if wf == parent {
                    reached.parent += 1;
                } else if a.registry().frames[&wf].parent == part.frame {
                    reached.child += 1;
                } else {
                    assert_eq!(a.registry().frames[&wf].parent, parent, "a near walker is in one of the four kinds of frame");
                    reached.sibling += 1;
                }
            }
            reached.by_sensor += part.apertures.values().filter(|d| d.by_sensor).count() as u64;
            reached.deferred += part.apertures.values().filter(|d| d.deferred).count() as u64;
            reached.lift_moving += part.lifts.values().filter(|l| l.phase == crate::aboard::phase::MOVING).count() as u64;
            reached.idle_ships += u64::from(part.apertures.is_empty() && part.lifts.is_empty() && scan.is_empty());
        }
    }
    reached.overlaps += a.walk_counts().overlaps;
}

#[test]
fn the_indexed_stages_are_the_reference_stages() {
    let mut reached = Reached::default();
    for seed in 1..=6 {
        run(seed, 500, &mut reached);
    }
    println!("{reached:?}");
    // Every kind of near frame, sensor-opened and deferred doors, moving lifts, applied orders, and ships the indexed
    // stages pass over.
    assert!(reached.own > 100 && reached.child > 0 && reached.parent > 100 && reached.sibling > 100, "{reached:?}");
    assert!(reached.by_sensor > 100 && reached.deferred > 0 && reached.lift_moving > 100, "{reached:?}");
    assert!(reached.applied_orders > 200 && reached.idle_ships > 1_000, "{reached:?}");
    // Contact sets with ships in them, lists that merge a ship frame's own ships with its siblings, and overlaps counted
    // (the motor's and the doors' activation check; no ship crosses frames in stage 6 on this bundle: the arrival is
    // `a_ship_arriving_in_stage_six_is_a_member_and_is_counted`).
    assert!(reached.members > 10_000 && reached.merged_lists > 100 && reached.overlaps > 0, "{reached:?}");
}

const STAR: u32 = 1;
const BODY: u32 = 2;
const KM: i64 = 1_000_000_000;
/// The body's grid radius, mm, and its centre in the star frame, µm.
const R_MM: i64 = 2_000_000_000;
const C_UM: [i64; 3] = [12_850_457_093_000_000, 0, 0];
const GRIDDED: u64 = 40;
const DECKED: u64 = 41;
const WALKER: u64 = 7;

/// A star frame and a static body in it (its grid 2,000 km, far above its atmosphere), given directly; vehicle 0 a
/// gridless deck 1 m below its origin, vehicle 1 the same deck inside a grid box under 9.81 m/s²; the Player actor.
fn body_content() -> Arc<Content> {
    use uc_pack::interior::{Grid, Interior, Owner};
    use uc_pack::{Body, Bundle, Layer, Object, Pack, Section, Triangle};
    fn quad(a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]) -> Vec<Triangle> {
        vec![[a, b, c], [a, c, d]]
    }
    let corner = |lo: [i32; 3], hi: [i32; 3], x: usize, y: usize, z: usize| [[lo[0], hi[0]][x], [lo[1], hi[1]][y], [lo[2], hi[2]][z]];
    let cuboid = |lo: [i32; 3], hi: [i32; 3]| -> Vec<Triangle> {
        let p = |x, y, z| corner(lo, hi, x, y, z);
        [
            quad(p(0, 0, 0), p(0, 1, 0), p(1, 1, 0), p(1, 0, 0)),
            quad(p(0, 0, 1), p(1, 0, 1), p(1, 1, 1), p(0, 1, 1)),
            quad(p(0, 0, 0), p(1, 0, 0), p(1, 0, 1), p(0, 0, 1)),
            quad(p(0, 1, 0), p(0, 1, 1), p(1, 1, 1), p(1, 1, 0)),
            quad(p(0, 0, 0), p(0, 0, 1), p(0, 1, 1), p(0, 1, 0)),
            quad(p(1, 0, 0), p(1, 1, 0), p(1, 1, 1), p(1, 0, 1)),
        ]
        .concat()
    };
    let deck = || Object {
        id: "deck".into(),
        layer: Layer::Deck,
        triangles: quad([-20_000, -20_000, -1_000], [20_000, -20_000, -1_000], [20_000, 20_000, -1_000], [-20_000, 20_000, -1_000]),
        aperture: None,
        open_triangles: None,
    };
    let grid = Object { id: "grid".into(), layer: Layer::Grid, triangles: cuboid([-5_000, -5_000, -3_000], [5_000, 5_000, 3_000]), aperture: None, open_triangles: None };
    let vehicle = |id: &str, objects: Vec<Object>, gravity: Option<Grid>| -> Vec<Section> {
        let pack = Pack { frame: id.into(), objects, apertures: vec![], poses: vec![], supports: vec![] };
        let mut i = Interior::inert(Owner::Vehicle, 0);
        i.grid = gravity;
        i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
        vec![
            Section::new(id, Body::Vehicle(pack)),
            Section::new(id, Body::Flight(serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap())),
            Section::new(id, Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
            Section::new(id, Body::Interior(i)),
        ]
    };
    let mut sections = vehicle("decked", vec![deck()], None);
    sections.extend(vehicle("gridded", vec![deck(), grid], Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None })));
    sections.push(Section::new("Player", Body::Actor(serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap())));
    let rule = crate::environment::BodyRule {
        terrain_radius_um: 1_000 * KM,
        surface_gravity_um_s2: -9_810_000,
        decay_altitude_um: 10 * KM,
        atmosphere_height_um: 80 * KM,
        r1_um: 1_010 * KM,
        r_out_um: 1_080 * KM,
        grid_radius_um: R_MM * 1_000,
        period_ms: 0,
        omega: [0; 3],
        atmosphere: None,
    };
    let frames = vec![
        crate::content::ContentFrame { id: STAR, ..Default::default() },
        crate::content::ContentFrame {
            id: BODY,
            parent: STAR,
            translation_um: C_UM,
            grid: Some(crate::content::GridRule {
                gravity_um_s2: [0; 3],
                inherit: false,
                extent: Extent::Sphere(rule.grid_radius()),
                body_gravity_um_s2: Some(rule.surface_gravity_um_s2),
            }),
            body: Some(rule),
            ..Default::default()
        },
    ];
    let bundle = crate::landing::with_inert_landings(Bundle { sections });
    Arc::new(Content::with_frames(bundle, [3; 32], &Requirements::rules(), frames).expect("the body content is admitted"))
}

/// Review r1 of PR #115: a ship that **arrives in a walker's contact set during stage 6**. A walker stands on the deck
/// of a gridded ship just inside a body's grid; a second ship comes down from the star frame, crosses into the body's
/// grid in stage 6 (F5's entry) and so becomes a sibling of the walker's ship, its deck inside the walker's capsule.
/// On that tick the member list and the identities gain it where the oracle has it, and the arrival check — whose
/// shortcut reads the identities — counts the walker once, as the reference path (every member built, no shortcut)
/// does. Every tick's lists are compared with the oracle's.
#[test]
fn a_ship_arriving_in_stage_six_is_a_member_and_is_counted() {
    let content = body_content();
    let mut a: World = World::new(content.clone(), UniverseSeed([9; 32])).unwrap();
    let mut r: World = World::new(content.clone(), UniverseSeed([9; 32])).unwrap();
    let clock = std::cell::Cell::new(0u64);
    // One tick of both worlds, the second through the reference path; equal states, diagnostics and outcomes.
    let step = |a: &mut World, r: &mut World, ops: &[Op]| -> u64 {
        clock.set(clock.get() + 1);
        let tick = clock.get();
        let codes_a: Vec<Code> = ops.iter().map(|op| a.apply(op, Tick(tick)).code).collect();
        a.advance(Tick(tick));
        REFERENCE_STAGES.with(|f| f.set(true));
        let codes_r: Vec<Code> = ops.iter().map(|op| r.apply(op, Tick(tick)).code).collect();
        r.advance(Tick(tick));
        REFERENCE_STAGES.with(|f| f.set(false));
        assert!(codes_a.iter().all(|c| *c == Code::Applied), "tick {tick}: {codes_a:?}");
        assert_eq!(codes_a, codes_r, "tick {tick}: the commands' outcomes");
        assert_eq!(a.encode(), r.encode(), "tick {tick}: the state is the reference's");
        assert_eq!(a.walk_counts(), r.walk_counts(), "tick {tick}: the walker diagnostics are the reference's");
        members_are_the_oracles(a, tick, &format!("tick {tick}"));
        tick
    };
    let create = |id: u64, kind: Kind, frame: u32, content: u32, pos_mm: [i64; 3]| {
        Op::Create(Create { id: Some(PersistId(id)), kind, frame, content, pos_mm, vel_mm_s: [0; 3], orientation: [0, 0, 0, 1 << 30] })
    };
    // The gridded ship 0.9 m inside the grid at the pole; the decked ship above it, 10 mm outside, in the star frame.
    let centre_mm = C_UM.map(|c| c / 1_000);
    step(&mut a, &mut r, &[
        create(GRIDDED, Kind::Ship, BODY, 1, [0, 0, R_MM - 900]),
        create(DECKED, Kind::Ship, STAR, 0, [centre_mm[0], centre_mm[1], centre_mm[2] + R_MM + 10]),
    ]);
    let frame = a.entities()[&PersistId(GRIDDED)].ship.as_ref().unwrap().frame;
    step(&mut a, &mut r, &[create(WALKER, Kind::Walker, frame, 0, [0, 0, -990])]);
    for _ in 0..30 {
        step(&mut a, &mut r, &[]);
    }
    let walker = a.entities()[&PersistId(WALKER)].clone();
    let part = walker.walker.unwrap();
    assert!(walker.frame == frame && part.grounded && part.support.is_some_and(|s| s.owner == GRIDDED), "standing on its ship's deck: {part:?}");
    assert_eq!(a.entities()[&PersistId(DECKED)].frame, STAR, "the decked ship waits outside the grid");
    let ids_before = a.member_ids_in(frame, &a.ship_index()).unwrap();
    assert!(!ids_before.iter().any(|&(_, owner, _)| owner == DECKED), "not yet in the walker's contact set: {ids_before:?}");
    // The decked ship set moving down 50 mm a tick (both worlds through the same edited encoding).
    let now = clock.get();
    let moving = |w: &World| -> World {
        let mut d = encoding::decode(&w.encode()).unwrap();
        d.entities.get_mut(&PersistId(DECKED)).unwrap().vel = [0, 0, -50 * 3_600_000];
        World::restore(content.clone(), w.seed(), &encoding::encode(&d.registry, d.entities.iter()), now).unwrap()
    };
    (a, r) = (moving(&a), moving(&r));
    let mut arrived = None;
    for _ in 0..4 {
        let overlaps = a.walk_counts().overlaps;
        let k = step(&mut a, &mut r, &[]);
        if a.entities()[&PersistId(DECKED)].frame == BODY {
            arrived = Some((k, a.walk_counts().overlaps - overlaps));
            break;
        }
        assert_eq!(a.walk_counts().overlaps, overlaps, "tick {k}: nothing to count before the arrival");
    }
    let (k, counted) = arrived.expect("the decked ship crossed into the body's grid");
    // It arrived in stage 6: the walker's stage that tick did not have it, the list after the tick does, as a sibling
    // after the walker's own ship in persistent-id order.
    let ids = a.member_ids_in(frame, &a.ship_index()).unwrap();
    assert_eq!(ids, [(1, GRIDDED, 1), (1, DECKED, 1)], "tick {k}: the walker's ship, then the arrival");
    assert_eq!(a.entities()[&PersistId(WALKER)].frame, frame, "the walker stayed");
    assert_eq!(counted, 1, "tick {k}: the arrival check counted the walker the new ship penetrates, once");
    for _ in 0..5 {
        step(&mut a, &mut r, &[]);
    }
}

/// The work the doors' and lifts' walker queries do in a tick is bounded by the entities (one pass to index them) and
/// the walkers near, not by ships × entities: 300 ships at rest at the root, each with a sensor and a lift, one walker
/// in the hangar.
#[test]
fn stage_six_does_not_scan_the_entities_per_ship() {
    let mut w: World = World::new(content(), UniverseSeed([9; 32])).unwrap();
    let n = 300u64;
    for k in 0..n {
        let op = Op::Create(Create {
            id: Some(PersistId(100 + k)),
            kind: Kind::Ship,
            frame: ROOT,
            content: 0,
            pos_mm: [(k % 20) as i64 * 100_000, (k / 20) as i64 * 100_000, 0],
            vel_mm_s: [0; 3],
            orientation: [0, 0, 0, 1 << 30],
        });
        assert_eq!(w.apply(&op, Tick(1)).code, Code::Applied);
    }
    let walker = Op::Create(Create {
        id: Some(PersistId(7)),
        kind: Kind::Walker,
        frame: 1,
        content: 0,
        pos_mm: [0, 0, 10],
        vel_mm_s: [0; 3],
        orientation: [0, 0, 0, 1 << 30],
    });
    assert_eq!(w.apply(&walker, Tick(1)).code, Code::Applied);
    w.advance(Tick(1));
    let entities = w.entities().len() as u64;
    let before = w.walker_scans();
    for tick in 2..=11 {
        w.advance(Tick(tick));
    }
    let per_tick = (w.walker_scans() - before) / 10;
    assert!(per_tick <= 2 * entities, "{per_tick} entities examined a tick for {entities} entities (a scan per ship examines {})", n * entities);
    // The reference path, for the figure it replaces.
    REFERENCE_STAGES.with(|f| f.set(true));
    let before = w.walker_scans();
    w.advance(Tick(12));
    REFERENCE_STAGES.with(|f| f.set(false));
    assert!(w.walker_scans() - before >= n * entities, "the reference scans every entity for every ship");
}
