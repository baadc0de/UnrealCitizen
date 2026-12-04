//! Holistic review CORE-4: stages 4 and 6 with the walker index and the idle-ship skip against the reference path
//! (every ship, each ship's near walkers by a scan of the entities), and the indexed near walkers against the scan.
//!
//! The walk bundle (`ucsim/builtin/walk.pack`: a hangar under gravity; a ship with a deck, a lift with its gate, a free
//! door and a sensor around it; the Player actor): two worlds take the same random commands for several hundred ticks —
//! ships created at the root and in the hangar, ships reframed into one another, walkers placed on decks, beside doors
//! and into the sensors' boxes, door orders, lift calls and walk input — one through the indexed stages, one through
//! the reference. Their encodings and walker diagnostics are equal at every tick.
use super::*;
use crate::command::{DoorAction, Walk};
use crate::content::Requirements;
use walk_rules::REFERENCE_STAGES;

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
        // CORE-5: a contact set's identities are its members' (kind, owner, generation), in order, for every frame.
        let ship_index = a.ship_index();
        for &frame in a.registry().frames.keys() {
            let built = a.members_in(frame, tick, &ship_index).map(|ms| ms.iter().map(|m| (m.section_kind, m.owner, m.generation)).collect::<Vec<_>>());
            assert_eq!(a.member_ids_in(frame, &ship_index), built, "seed {seed} tick {tick}: frame {frame}'s member identities");
            reached.members += built.map_or(0, |ms| ms.len() as u64);
        }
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
    // Contact sets with ships in them, and overlaps counted (the motor's and the doors' activation check; no ship
    // crosses frames in stage 6 on this bundle, so the arrival check finds no new ship here: its shortcut rests on the
    // member identities compared above).
    assert!(reached.members > 10_000 && reached.overlaps > 0, "{reached:?}");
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
