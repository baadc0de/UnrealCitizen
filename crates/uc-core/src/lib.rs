//! Engine-neutral fixed-tick execution and canonical state encoding.
//! Origin: orrery afc8eef crates/orrery_core/src/lib.rs (MIT, Copyright (c) 2026 Bojan Šernek).
//!
//! # The determinism rules
//!
//! Contractual for any code reachable from a `Ruleset` method. CI enforces what
//! it can; the rest is review discipline.
//!
//! | | Rule |
//! |---|---|
//! | VC-1 | Fixed tick. State advances only in `step`, at exactly 60 Hz. `dt` is a constant, never a measurement. |
//! | VC-2 | Total input order. The authority's log *is* the normative order; replay never re-sorts. |
//! | VC-3 | Seeded RNG from `(universe_seed, entity, absolute tick)`. No `thread_rng`, ever. |
//! | VC-4 | No unordered iteration. `BTreeMap`/`BTreeSet` or sorted `Vec`s — std hash iteration order is randomized per process. |
//! | VC-5 | Integer math for discrete outcomes, compared bit-exact. This is where the persistent value lives. |
//! | VC-6 | `libm` for continuous math, compared within tolerance bands. |
//! | VC-7 | Quantization at tick boundaries; the quantized value is what the next tick reads. |
//! | VC-8 | No ambient inputs — no clocks, no environment, no address hashing, no allocation-order dependence. |
//!
//! VC-4 and VC-8 are the two that fail silently, so the test strategy targets
//! them directly: running an identical tick twice in-process and comparing
//! state hashes catches hash-iteration order and address hashing immediately,
//! which is why those tests exist at the session boundary.

#![forbid(unsafe_code)]

pub mod executor;
pub mod invariants;
pub mod quantize;
pub mod rng;
pub mod ruleset;

#[test]
fn plain_integer_overflow_has_the_shipping_behavior() {
    let maximum = std::hint::black_box(u64::MAX);
    assert_eq!(maximum + 1, 0);
}
