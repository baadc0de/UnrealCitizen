//! Allocation contracts of the tick driver and the state hash (holistic review CORE-3, CORE-4, CORE-6): work that must
//! not allocate, or whose allocations must not grow with the ships that have nothing to do. A counting allocator, per
//! thread, so the tests of this binary can run side by side.
use std::alloc::{GlobalAlloc, Layout, System};
use std::cell::Cell;
use std::sync::Arc;
use uc_pack::{Body as Section, Bundle, Pack};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{Code, Content, Create, Kind, Op, Requirements, World, encoding};

struct Counting;
thread_local! {
    static ALLOCATIONS: Cell<u64> = const { Cell::new(0) };
}
unsafe impl GlobalAlloc for Counting {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        let _ = ALLOCATIONS.try_with(|c| c.set(c.get() + 1));
        unsafe { System.alloc(layout) }
    }
    unsafe fn dealloc(&self, p: *mut u8, layout: Layout) {
        unsafe { System.dealloc(p, layout) }
    }
    unsafe fn realloc(&self, p: *mut u8, layout: Layout, size: usize) -> *mut u8 {
        let _ = ALLOCATIONS.try_with(|c| c.set(c.get() + 1));
        unsafe { System.realloc(p, layout, size) }
    }
}
#[global_allocator]
static GLOBAL: Counting = Counting;

/// The allocations this thread makes while `f` runs.
fn allocations<T>(f: impl FnOnce() -> T) -> (u64, T) {
    let before = ALLOCATIONS.with(Cell::get);
    let out = f();
    (ALLOCATIONS.with(Cell::get) - before, out)
}

fn flight() -> uc_pack::Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap()
}
fn quantum() -> uc_pack::Quantum {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap()
}
fn vehicle() -> Pack {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/vehicle.json")).unwrap()
}

/// One ship asset (the uc-pack fixtures), no environment: every ship is created in the root frame.
fn content() -> Arc<Content> {
    let bundle = Bundle {
        sections: vec![
            uc_pack::Section::new("ship", Section::Vehicle(vehicle())),
            uc_pack::Section::new("ship", Section::Flight(flight())),
            uc_pack::Section::new("ship", Section::Quantum(quantum())),
        ],
    };
    Arc::new(Content::new(uc_rules::landing::with_inert_sections(bundle), [7; 32], &Requirements::rules()).unwrap())
}

fn ship(id: u64, x: i64) -> Op {
    Op::Create(Create {
        id: Some(PersistId(id)),
        kind: Kind::Ship,
        frame: 0,
        content: 0,
        pos_mm: [x, 0, 0],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    })
}

/// CORE-6: `state_hash` writes the encoding into the world's scratch buffer. A registry with 100,000 tombstones (1.2 MB of
/// encoding) and a few ships: after its first call the hash allocates nothing, and it is BLAKE3 of the encoding.
#[test]
fn the_state_hash_allocates_nothing() {
    let mut w: World = World::new(content(), UniverseSeed([1; 32])).unwrap();
    for i in 0..8 {
        assert_eq!(w.apply(&ship(1 + i, i as i64 * 50_000), Tick(1)).code, Code::Applied);
    }
    w.advance(Tick(1));
    let mut d = encoding::decode(&w.encode()).unwrap();
    for id in 0..100_000u64 {
        d.registry.tombstones.insert(PersistId(1_000 + id), 1 + (id % 3) as u32);
    }
    let bytes = encoding::encode(&d.registry, d.entities.iter());
    assert!(bytes.len() > 1_200_000, "{} bytes", bytes.len());
    let w: World = World::restore(w.content().clone(), w.seed(), &bytes, 1).unwrap();
    let first = w.state_hash();
    assert_eq!(first, *blake3::hash(&bytes).as_bytes(), "the hash of the encoding");
    let (n, again) = allocations(|| w.state_hash());
    assert_eq!(again, first);
    assert_eq!(n, 0, "state_hash allocated {n} times");
}

/// The walk bundle (`ucsim/builtin/walk.pack`): a ship with a lift, a free door and a sensor; a hangar; the actor.
fn walk_content() -> Arc<Content> {
    let (bundle, digest) = Bundle::decode(include_bytes!("../../ucsim/builtin/walk.pack")).unwrap();
    Arc::new(Content::new(bundle, *digest.as_bytes(), &Requirements::rules()).unwrap())
}

/// The allocations of one tick of `n` idle ships at rest at the root (each with a lift, a door and a sensor, every row
/// initial) and one walker standing in the hangar.
fn idle_tick_allocations(n: u64) -> u64 {
    let mut w: World = World::new(walk_content(), UniverseSeed([1; 32])).unwrap();
    for i in 0..n {
        assert_eq!(w.apply(&ship(1_000 + i, i as i64 * 100_000), Tick(1)).code, Code::Applied);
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
    for tick in 1..=30 {
        w.advance(Tick(tick));
    }
    allocations(|| w.advance(Tick(31))).0
}

/// CORE-3, CORE-4: a ship with nothing to do costs the tick's crossings, lifts and doors no allocation. Each further
/// idle ship adds fewer than two allocations to a tick; what it still adds is `advance`'s own snapshot (the ship's
/// pose and its lifts' offsets, one `Vec` a ship), which this change leaves alone. Before, stage 6 alone cloned each
/// ship's sensor list (two allocations) and the tick took 3.4 allocations a ship.
#[test]
fn an_idle_ship_adds_no_stage_allocations() {
    let (few, many) = (idle_tick_allocations(100), idle_tick_allocations(700));
    let per_ship = (many - few) as f64 / 600.0;
    println!("allocations a tick: {few} at 100 ships, {many} at 700: {per_ship:.2} a ship");
    assert!(per_ship < 2.0, "{per_ship:.2} allocations a tick for each idle ship");
}
