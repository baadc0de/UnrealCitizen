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

/// CORE-6: `state_hash` streams the encoding into the hasher. A registry with 100,000 tombstones (1.2 MB of encoding)
/// and a few ships: the hash allocates nothing, and is BLAKE3 of the encoding.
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
