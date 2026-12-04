//! The host's tick cost (holistic review, ucsim §5.1): what one tick holds the session lock for, and what the rules
//! spend inside it. Heavy and `#[ignore]`d: run on request with
//! `scripts/test.ps1 -Profile archive -Package ucsim -Expr 'binary(=cost)' -Pass '--run-ignored only --no-capture'`.
//!
//! Two layers over the same scenarios, each a built-in bundle with `N` idle ships (N = 10, 100, 1,000 through
//! `UC_CREATE`), the walk bundle's with one walker standing in the hangar:
//! - **the host**, through the C ABI on an offline session: `uc_step(1)` wall time (the lock-hold time of a live
//!   tick), allocations and allocated bytes per tick (a counting allocator), the publication's bytes
//!   (`Publication::byte_len`'s definition, from the header's counts) and the checkpoint's size (the registry
//!   encoding plus a fixed prefix: the state hash's input);
//! - **the rules**, on a `uc_rules::World` holding the same entities: `World::advance` and `World::state_hash` timed
//!   and counted apart, so the hash's share of a step is a measurement.
//!
//! The assertions are loose ceilings that fail on an order-of-magnitude regression only; the table is the deliverable
//! (printed, and written to the file `UC_COST_OUT` names when it is set). Times are of the build under test: the dev
//! profile compiles the canonical crates at `opt-level = 1`.
use std::alloc::{GlobalAlloc, Layout, System};
use std::fmt::Write as _;
use std::ptr;
use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering};
use std::time::Instant;
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{Code, Content, Create, Kind, Op, World};
use ucsim::*;

/// Counts every allocation and reallocation of the process, and their bytes.
struct Counting;
static ALLOCATIONS: AtomicU64 = AtomicU64::new(0);
static ALLOCATED: AtomicU64 = AtomicU64::new(0);
unsafe impl GlobalAlloc for Counting {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        ALLOCATIONS.fetch_add(1, Ordering::Relaxed);
        ALLOCATED.fetch_add(layout.size() as u64, Ordering::Relaxed);
        unsafe { System.alloc(layout) }
    }
    unsafe fn dealloc(&self, p: *mut u8, layout: Layout) {
        unsafe { System.dealloc(p, layout) }
    }
    unsafe fn realloc(&self, p: *mut u8, layout: Layout, size: usize) -> *mut u8 {
        ALLOCATIONS.fetch_add(1, Ordering::Relaxed);
        ALLOCATED.fetch_add(size as u64, Ordering::Relaxed);
        unsafe { System.realloc(p, layout, size) }
    }
}
#[global_allocator]
static GLOBAL: Counting = Counting;

fn counts() -> (u64, u64) {
    (ALLOCATIONS.load(Ordering::Relaxed), ALLOCATED.load(Ordering::Relaxed))
}

/// The ticks stepped before measuring, and the ticks measured.
const WARM: u64 = 20;
const TICKS: u64 = 120;

/// One measured operation over `TICKS` ticks: its least and median wall time (the least is the figure to compare: the
/// work is the same every tick, and a shared machine only adds to it) and its allocations per tick.
#[derive(Clone, Copy, Debug, Default)]
struct Cost {
    min_us: f64,
    median_us: f64,
    allocations: f64,
    bytes: f64,
}
struct Meter {
    ns: Vec<u64>,
    allocations: u64,
    bytes: u64,
}
impl Meter {
    fn new() -> Self {
        Self { ns: Vec::with_capacity(TICKS as usize), allocations: 0, bytes: 0 }
    }
    fn time<T>(&mut self, f: impl FnOnce() -> T) -> T {
        let (a0, b0) = counts();
        let t = Instant::now();
        let out = f();
        let ns = t.elapsed().as_nanos() as u64;
        let (a1, b1) = counts();
        self.ns.push(ns);
        self.allocations += a1 - a0;
        self.bytes += b1 - b0;
        out
    }
    fn cost(mut self) -> Cost {
        let n = self.ns.len() as f64;
        self.ns.sort_unstable();
        Cost {
            min_us: self.ns[0] as f64 / 1e3,
            median_us: self.ns[self.ns.len() / 2] as f64 / 1e3,
            allocations: self.allocations as f64 / n,
            bytes: self.bytes as f64 / n,
        }
    }
}

/// Where a scenario's ships are created.
#[derive(Clone, Copy)]
struct Scenario {
    name: &'static str,
    digest: fn() -> [u8; 32],
    content: fn() -> Arc<Content>,
    /// The ships' frame; ship `i` is created at [`ship_pos`].
    frame: u32,
    /// Ships packed onto a 90 m square (inside the walk hangar's floor) instead of a 100 m lattice.
    packed: bool,
    /// A walker standing in content frame 1 (the walk bundle's hangar).
    walker: bool,
}

const SHIP0: u64 = 1_000;
const WALKER: u64 = 7;

fn ship_pos(s: &Scenario, i: u64, n: u64) -> [i64; 3] {
    let side = (n as f64).sqrt().ceil() as i64;
    let (x, y) = (i as i64 % side, i as i64 / side);
    if s.packed {
        let step = 90_000 / side;
        [-45_000 + x * step, -45_000 + y * step, 3_000]
    } else {
        [x * 100_000, y * 100_000, 1_000_000]
    }
}

/// The creates of a scenario, in the order both layers apply them.
fn creates(s: &Scenario, n: u64) -> Vec<Create> {
    let mut out: Vec<Create> = (0..n)
        .map(|i| Create {
            id: Some(PersistId(SHIP0 + i)),
            kind: Kind::Ship,
            frame: s.frame,
            content: 0,
            pos_mm: ship_pos(s, i, n),
            vel_mm_s: [0; 3],
            orientation: [0, 0, 0, 1 << 30],
        })
        .collect();
    if s.walker {
        out.push(Create {
            id: Some(PersistId(WALKER)),
            kind: Kind::Walker,
            frame: 1,
            content: 0,
            pos_mm: [0, 0, 10],
            vel_mm_s: [0; 3],
            orientation: [0, 0, 0, 1 << 30],
        });
    }
    out
}

struct HostCost {
    step: Cost,
    publication_bytes: u64,
    checkpoint_bytes: u64,
    entities: u32,
    state_hash: [u8; 32],
}

/// The host layer: an offline session, the creates through `uc_submit` (at most 100 a tick), then the measured steps.
fn host(s: &Scenario, n: u64) -> HostCost {
    unsafe {
        let config = UcConfig { pack_digest: (s.digest)(), ..UcConfig::toy() };
        let mut session = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut session), UC_OK);
        let mut tick = 0u64;
        for batch in creates(s, n).chunks(100) {
            let commands: Vec<UcCommand> = batch
                .iter()
                .map(|c| {
                    let id = c.id.unwrap().0;
                    let mut u = UcCommand::new(UC_CREATE, id);
                    (u.header.source_seq, u.header.request_id, u.header.target_tick) = (1, id, tick + 1);
                    let kind = if c.kind == Kind::Walker { UC_KIND_WALKER } else { UC_KIND_SHIP };
                    u.payload.raw = create_words(kind, c.frame, c.content, c.pos_mm, c.vel_mm_s);
                    let word = |a: i32, b: i32| u64::from(a as u32) | (u64::from(b as u32) << 32);
                    u.payload.raw[8] = word(c.orientation[0], c.orientation[1]);
                    u.payload.raw[9] = word(c.orientation[2], c.orientation[3]);
                    u
                })
                .collect();
            let mut admissions = vec![UcAdmission::default(); commands.len()];
            assert_eq!(uc_submit(session, commands.as_ptr(), commands.len() as u32, admissions.as_mut_ptr()), UC_OK);
            assert!(admissions.iter().all(|a| a.code == UC_ACCEPTED), "{}: a create was not accepted", s.name);
            assert_eq!(uc_step(session, 1), UC_OK);
            tick += 1;
        }
        assert_eq!(uc_step(session, WARM as u32), UC_OK);
        let mut meter = Meter::new();
        for _ in 0..TICKS {
            assert_eq!(meter.time(|| uc_step(session, 1)), UC_OK);
        }
        let mut h = UcPublication::default();
        let rc = uc_read(session, &UcCursor::default(), &UcBuffers::empty(), &mut h);
        assert!(matches!(rc, UC_OK | UC_TOO_SMALL), "{rc}");
        let expected = n as u32 + u32::from(s.walker);
        assert_eq!(h.entity_count, expected, "{}: every create applied", s.name);
        let publication_bytes = size_of::<UcPublication>()
            + h.frame_count as usize * size_of::<UcFrame>()
            + h.entity_count as usize * size_of::<UcEntityView>()
            + h.receipt_count as usize * size_of::<UcReceipt>()
            + h.event_count as usize * size_of::<UcEvent>()
            + h.tombstone_count as usize * size_of::<UcTombstone>()
            + h.motion_count as usize * size_of::<UcMotion>()
            + h.actuation_count as usize * size_of::<UcActuation>()
            + h.quantum_count as usize * size_of::<UcQuantum>()
            + h.walker_count as usize * size_of::<UcWalker>()
            + h.lift_count as usize * size_of::<UcLiftState>()
            + h.aperture_count as usize * size_of::<UcAperture>();
        let mut len = 0;
        assert_eq!(uc_checkpoint(session, ptr::null_mut(), 0, &mut len), UC_TOO_SMALL);
        assert_eq!(uc_destroy(session), UC_OK);
        HostCost {
            step: meter.cost(),
            publication_bytes: publication_bytes as u64,
            checkpoint_bytes: u64::from(len),
            entities: h.entity_count,
            state_hash: h.state_hash,
        }
    }
}

struct RulesCost {
    advance: Cost,
    hash: Cost,
    state_bytes: usize,
    state_hash: [u8; 32],
}

/// The rules layer: the same creates at the same ticks on a `World`, then `advance` and `state_hash` measured apart.
fn rules(s: &Scenario, n: u64) -> RulesCost {
    let mut world = World::<uc_rules::Reference>::new((s.content)(), UniverseSeed([0; 32])).unwrap();
    let mut tick = 0u64;
    for batch in creates(s, n).chunks(100) {
        tick += 1;
        for c in batch {
            assert_eq!(world.apply(&Op::Create(*c), Tick(tick)).code, Code::Applied, "{}: a create", s.name);
        }
        world.advance(Tick(tick));
    }
    for _ in 0..WARM {
        tick += 1;
        world.advance(Tick(tick));
    }
    // The host hashed during its warm-up; the rules' first hash grows the world's scratch buffer: not a steady tick.
    world.state_hash();
    let (mut advance, mut hash) = (Meter::new(), Meter::new());
    let mut state_hash = [0; 32];
    for _ in 0..TICKS {
        tick += 1;
        advance.time(|| world.advance(Tick(tick)));
        state_hash = hash.time(|| world.state_hash());
    }
    RulesCost { advance: advance.cost(), hash: hash.cost(), state_bytes: world.encode().len(), state_hash }
}

const SCENARIOS: [Scenario; 4] = [
    Scenario { name: "toy, ships at the root", digest: toy::digest, content: toy::content, frame: 0, packed: false, walker: false },
    Scenario { name: "route, ships at the root", digest: toy::route_digest, content: toy::route_content, frame: 0, packed: false, walker: false },
    Scenario { name: "walk, ships at the root, one walker", digest: toy::walk_digest, content: toy::walk_content, frame: 0, packed: false, walker: true },
    Scenario { name: "walk, ships in the hangar, one walker", digest: toy::walk_digest, content: toy::walk_content, frame: 1, packed: true, walker: true },
];

#[test]
#[ignore = "heavy: the cost measurement, on request (see the module header)"]
fn the_cost_of_one_tick() {
    let sizes: Vec<u64> = match std::env::var("UC_COST_SHIPS") {
        Ok(v) => v.split(',').map(|n| n.trim().parse().expect("UC_COST_SHIPS: ship counts")).collect(),
        Err(_) => vec![10, 100, 1_000],
    };
    let mut table = String::new();
    writeln!(
        table,
        "| scenario | ships | step µs (min / median) | step allocs / tick | step alloc bytes / tick | advance µs (min / median) | advance allocs / tick | hash µs (min / median) | hash allocs / tick | hash share of a step (estimate, minima) | state bytes | checkpoint bytes | publication bytes |"
    )
    .unwrap();
    writeln!(table, "|---|---|---|---|---|---|---|---|---|---|---|---|---|").unwrap();
    for s in &SCENARIOS {
        for &n in &sizes {
            let h = host(s, n);
            let r = rules(s, n);
            // Both layers ran the same creates and ticks: one state.
            assert_eq!(h.state_hash, r.state_hash, "{} at {n} ships: the host's state is the rules'", s.name);
            // An estimate from separate timings: the rules layer's hash against the host's whole step.
            let share = r.hash.min_us / h.step.min_us;
            writeln!(
                table,
                "| {} | {n} | {:.1} / {:.1} | {:.1} | {:.0} | {:.1} / {:.1} | {:.1} | {:.1} / {:.1} | {:.1} | {:.0} % | {} | {} | {} |",
                s.name,
                h.step.min_us,
                h.step.median_us,
                h.step.allocations,
                h.step.bytes,
                r.advance.min_us,
                r.advance.median_us,
                r.advance.allocations,
                r.hash.min_us,
                r.hash.median_us,
                r.hash.allocations,
                share * 100.0,
                r.state_bytes,
                h.checkpoint_bytes,
                h.publication_bytes,
            )
            .unwrap();
            // Loose ceilings (an order of magnitude above the figures measured when the test was written, dev
            // profile): a tick with ten idle ships within 1 ms, and at most 40 allocations per entity per tick.
            let entities = f64::from(h.entities);
            assert!(h.step.allocations <= 40.0 * entities + 200.0, "{} at {n}: {} allocations a tick", s.name, h.step.allocations);
            if n <= 10 && !s.walker {
                assert!(h.step.min_us < 1_000.0, "{} at {n}: a tick took {} µs", s.name, h.step.min_us);
            }
        }
    }
    println!("{table}");
    if let Ok(path) = std::env::var("UC_COST_OUT") {
        std::fs::write(&path, &table).unwrap_or_else(|e| panic!("{path}: {e}"));
    }
}
