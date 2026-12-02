//! The floating-point mode the canonical rules run in. Their binary64 arithmetic (F4's error bounds, F5's aerodynamics,
//! F6's calibration) is bit-identical on Windows and Linux only under the IEEE defaults: round to nearest, subnormals
//! kept (no flush-to-zero, no denormals-are-zero). On x86-64 that mode is the SSE control register MXCSR, which belongs
//! to the thread. `ucsim.dll` runs inside the Unreal process and its offline entry points run on the caller's thread,
//! where a plugin or a driver may have changed it; so every C ABI entry point pins [`FpModeGuard::CANONICAL`] for the
//! call and restores the caller's value, sticky exception flags included, on return. The live session's worker threads
//! pin it once at start (`docs/04-persistent-universe.md` §3). On other architectures the guard is a no-op.
use std::marker::PhantomData;

/// MXCSR: the current value (on other architectures, [`FpModeGuard::CANONICAL`]).
#[cfg(target_arch = "x86_64")]
pub fn current() -> u32 {
    let mut value = 0u32;
    // SAFETY: `stmxcsr` stores four bytes to the local; it changes no register state.
    unsafe {
        core::arch::asm!("stmxcsr [{}]", in(reg) &raw mut value, options(nostack, preserves_flags));
    }
    value
}
#[cfg(not(target_arch = "x86_64"))]
pub fn current() -> u32 {
    FpModeGuard::CANONICAL
}

/// Whether this thread runs in the canonical mode (whatever exception flags its arithmetic has raised).
pub fn is_canonical() -> bool {
    current() & !FpModeGuard::FLAGS == FpModeGuard::CANONICAL
}

/// Load `value` into MXCSR (a no-op on other architectures).
///
/// # Safety
/// Compiled Rust assumes the default floating-point environment: run no Rust floating-point code under another value
/// except to observe its effect, and restore the previous value on the same thread.
#[cfg(target_arch = "x86_64")]
pub unsafe fn set(value: u32) {
    // SAFETY: `ldmxcsr` reads four bytes from the local; a reserved bit set would fault, which the caller's contract
    // (a value read from MXCSR or built from the documented bits) excludes.
    unsafe {
        core::arch::asm!("ldmxcsr [{}]", in(reg) &raw const value, options(nostack, preserves_flags, readonly));
    }
}
#[cfg(not(target_arch = "x86_64"))]
pub unsafe fn set(value: u32) {
    let _ = value;
}

/// Pins the canonical mode until dropped, then restores the value it found exactly. Bound to its thread.
#[must_use = "the mode is pinned only while the guard lives"]
pub struct FpModeGuard {
    saved: u32,
    _thread: PhantomData<*const ()>,
}
impl FpModeGuard {
    /// Every exception masked, round to nearest, FTZ and DAZ off, no exception flag set: the x86-64 reset value.
    pub const CANONICAL: u32 = 0x1F80;
    /// Flush-to-zero: subnormal results become zero.
    pub const FTZ: u32 = 1 << 15;
    /// Denormals-are-zero: subnormal operands read as zero.
    pub const DAZ: u32 = 1 << 6;
    /// The exception flags (bits 0–5): sticky status, raised by the arithmetic itself; the other bits are the mode.
    pub const FLAGS: u32 = 0x3F;
    /// The rounding control set to round toward zero.
    pub const ROUND_TOWARD_ZERO: u32 = 0b11 << 13;

    /// Save the thread's mode and pin [`Self::CANONICAL`].
    pub fn canonical() -> Self {
        let saved = current();
        // SAFETY: the canonical value is the environment compiled Rust assumes; drop restores the caller's.
        unsafe { set(Self::CANONICAL) };
        Self { saved, _thread: PhantomData }
    }
}
impl Drop for FpModeGuard {
    fn drop(&mut self) {
        // SAFETY: the value this thread held before the guard, restored on that thread.
        unsafe { set(self.saved) };
    }
}

/// Test probe: the MXCSR values seen where a call publishes (`Host::publish`), on this thread.
#[cfg(test)]
pub(crate) mod probe {
    use std::cell::RefCell;
    thread_local! {
        static SEEN: RefCell<Vec<u32>> = const { RefCell::new(Vec::new()) };
    }
    pub(crate) fn record() {
        let value = super::current();
        SEEN.with_borrow_mut(|seen| seen.push(value));
    }
    pub(crate) fn take() -> Vec<u32> {
        SEEN.with_borrow_mut(std::mem::take)
    }
}

#[cfg(all(test, target_arch = "x86_64"))]
mod tests {
    use super::*;
    use std::hint::black_box;

    /// The test thread's mode for one test: set on creation, its previous value restored on drop, on panic too.
    pub(crate) struct Outer(u32);
    impl Outer {
        pub(crate) fn set(value: u32) -> Self {
            let previous = current();
            unsafe { set(value) };
            Self(previous)
        }
    }
    impl Drop for Outer {
        fn drop(&mut self) {
            unsafe { set(self.0) };
        }
    }
    const HOSTILE: u32 = FpModeGuard::CANONICAL | FpModeGuard::FTZ | FpModeGuard::DAZ | FpModeGuard::ROUND_TOWARD_ZERO;

    #[test]
    fn the_guard_pins_the_canonical_mode_and_restores_the_outer_one_exactly() {
        // With a sticky flag (precision, bit 5) too: the caller's flags come back as they were.
        let outer_value = HOSTILE | 1 << 5;
        let _outer = Outer::set(outer_value);
        assert_eq!(current(), outer_value);
        {
            let _guard = FpModeGuard::canonical();
            assert_eq!(current(), FpModeGuard::CANONICAL);
            // A nested guard (an entry point called from a guarded one) leaves the canonical mode in place.
            drop(FpModeGuard::canonical());
            assert_eq!(current(), FpModeGuard::CANONICAL);
            // An inexact operation sets the precision flag inside; it does not leak out.
            black_box(black_box(1.0f64) / black_box(3.0f64));
        }
        assert_eq!(current(), outer_value);
    }

    #[test]
    fn the_guard_restores_the_outer_mode_on_unwind() {
        let _outer = Outer::set(HOSTILE);
        let result = std::panic::catch_unwind(|| {
            let _guard = FpModeGuard::canonical();
            panic!("unwinding through the guard");
        });
        assert!(result.is_err());
        assert_eq!(current(), HOSTILE);
    }

    /// The direct witness: a guarded computation that produces a subnormal, reads one, or rounds a tie away from zero
    /// returns the IEEE result although the caller set FTZ, DAZ and round toward zero. Unguarded, each differs.
    #[test]
    fn a_guarded_computation_keeps_subnormals_and_rounds_to_nearest_under_a_hostile_caller() {
        let compute = || {
            (
                black_box(black_box(f64::MIN_POSITIVE) * black_box(0.5)).to_bits(),
                black_box(black_box(f64::from_bits(1)) * black_box(2.0)).to_bits(),
                black_box(black_box(1.0f64) + black_box(3.0 * 2f64.powi(-54))).to_bits(),
            )
        };
        let ieee = (1u64 << 51, 2, 1.0f64.to_bits() + 1);
        let outer = Outer::set(HOSTILE);
        let guarded = {
            let _guard = FpModeGuard::canonical();
            compute()
        };
        let after = current();
        let unguarded = compute();
        drop(outer);
        assert_eq!(after, HOSTILE, "the caller's mode, its flags untouched");
        assert_eq!(guarded, ieee, "guarded under FTZ | DAZ | round toward zero");
        assert_eq!(unguarded, (0, 0, 1.0f64.to_bits()), "the hostile mode itself, unguarded");
    }
}

#[cfg(all(test, target_arch = "x86_64"))]
pub(crate) use tests::Outer;
