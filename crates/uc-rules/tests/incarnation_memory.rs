//! WP-F9 §4.7 ("PR 1 measures what F9 owns"): the bytes of F9's structures (handles, the `(attachment, ship,
//! generation)` index, the rows, the ship leases) measured by a counting allocator around F9's operations alone and
//! asserted against the bound derived from the containers they use (`Grants::incarnation_bytes_bound`), and returned to
//! their baseline by every retirement and detach (no history is kept).
use std::{
    alloc::{GlobalAlloc, Layout, System},
    sync::atomic::{AtomicIsize, Ordering::SeqCst},
};
use uc_rules::grants::*;

struct Counting;
static LIVE: AtomicIsize = AtomicIsize::new(0);
unsafe impl GlobalAlloc for Counting {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 {
        LIVE.fetch_add(l.size() as isize, SeqCst);
        unsafe { System.alloc(l) }
    }
    unsafe fn dealloc(&self, p: *mut u8, l: Layout) {
        LIVE.fetch_sub(l.size() as isize, SeqCst);
        unsafe { System.dealloc(p, l) }
    }
    unsafe fn realloc(&self, p: *mut u8, l: Layout, size: usize) -> *mut u8 {
        LIVE.fetch_add(size as isize - l.size() as isize, SeqCst);
        unsafe { System.realloc(p, l, size) }
    }
}
#[global_allocator]
static ALLOCATOR: Counting = Counting;

fn live() -> isize {
    LIVE.load(SeqCst)
}
fn rows(n: u32) -> Vec<Row> {
    (0..n).map(|i| Row { kind: if i == 0 { ShipKind::Seat } else { ShipKind::Door }, index: i, pilot: i == 0 }).collect()
}

/// One test function for the binary: the counter is process-wide, so the two measurements must not run on parallel
/// test threads (`cargo test` runs a binary's tests concurrently; nextest gives each its own process).
#[test]
fn f9s_memory_is_bounded_and_keeps_no_history() {
    structures_stay_within_their_derived_bytes();
    registration_and_retirement_keep_no_history();
}

fn structures_stay_within_their_derived_bytes() {
    let mut g = Grants::new([]).unwrap();
    g.advance(1);
    g.attach(1, true).unwrap();
    g.attach(2, true).unwrap();
    let mut request = 0;
    for round in 0..3u64 {
        // Registrations alone: the allocator's delta is within the derived bound.
        let before = live();
        let mut registered = vec![];
        for ship in 1..=500u64 {
            let actor = 1 + ship % 2;
            let n = (ship % 7) as u32 * 9;
            g.register(actor, ship, round + 1, &rows(n)).unwrap();
            registered.push((actor, ship));
        }
        let measured = live() - before;
        let bound = g.incarnation_bytes_bound() as isize;
        assert!(measured > 0 && measured <= bound, "round {round}: registrations {measured} B, bound {bound} B");
        // Claims on every pilot seat (ShipFlight and the seat's own lease); the bytes a retirement frees are what F9
        // held for that handle, within the bound measured before it.
        for &(actor, ship) in &registered {
            if let Some(h) = g.handle_of(actor, ship, round + 1)
                && ship % 7 != 0
            {
                request += 1;
                assert!(g.decide(Request { actor, id: request, target: Resource::ShipSeat(ship_resource(h, 0)), epoch: 0, action: Action::Claim }).granted
                    || g.pose(actor).seat != 0);
            }
        }
        let bound = g.incarnation_bytes_bound() as isize;
        let before = live();
        for &(actor, ship) in &registered[..250] {
            g.retire(actor, ship, round + 1, false).unwrap();
        }
        g.detach(1);
        g.detach(2);
        let freed = before - live();
        assert!(freed > 0 && freed <= bound, "round {round}: freed {freed} B, bound {bound} B");
        assert_eq!(g.incarnation_counts(), IncarnationCounts::default());
        g.attach(1, true).unwrap();
        g.attach(2, true).unwrap();
    }
}

/// Without claims (so nothing but F9's structures can grow), a churn of registrations and retirements returns the
/// allocator exactly to its baseline after every retirement and every detach.
fn registration_and_retirement_keep_no_history() {
    let mut g = Grants::new([]).unwrap();
    g.attach(1, true).unwrap();
    g.register(1, 1, 1, &rows(3)).unwrap();
    g.retire(1, 1, 1, false).unwrap();
    let baseline = live();
    for generation in 2..2_000u64 {
        g.register(1, 1, generation, &rows((generation % 11) as u32)).unwrap();
        g.register(1, 2, generation, &rows(1)).unwrap();
        assert!(live() - baseline <= g.incarnation_bytes_bound() as isize);
        g.retire(1, 1, generation, false).unwrap();
        g.retire(1, 2, generation, false).unwrap();
        assert_eq!(live(), baseline, "generation {generation}");
    }
    g.register(1, 3, 1, &rows(5)).unwrap();
    g.detach(1);
    assert_eq!(g.incarnation_counts(), IncarnationCounts::default());
}
