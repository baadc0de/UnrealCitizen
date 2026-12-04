//! The floating-point mode the canonical rules require. Their binary64 arithmetic (F4's error bounds, F5's aerodynamics,
//! F6's calibration) is bit-identical on Windows and Linux only under the default x86-64 SSE mode, MXCSR `0x1F80`: every
//! exception masked, round to nearest, subnormals kept (FTZ and DAZ off). Every call requires that mode: on Windows the
//! caller's obligation under the x64 calling convention (the standard MXCSR control bits at a call), on Linux a ucsim
//! precondition (System V only obliges a callee to preserve the caller's mode). Rust may not change the control bits
//! itself, so the library never writes MXCSR: the game's `UCSim::Call` scope establishes the mode. Every `uc_*` entry
//! point but the bootstrap reads MXCSR and refuses a call made in any other mode with `UC_BAD_FP_MODE` before it reads
//! or changes any state: best-effort detection of a caller that broke the contract, not a guarantee (no compiled entry
//! can make such a call sound). The live session's worker threads, which Rust spawns, start in the platform default;
//! debug builds assert it (`docs/04-persistent-universe.md` §3). The sticky exception flags (bits 0–5) are status, not
//! mode, and are ignored. On other architectures every mode is accepted.
use crate::records::{UC_BAD_FP_MODE, UC_MXCSR_DEFAULT, UC_MXCSR_FLAGS};

/// Whether an MXCSR value is the default mode: its control bits (masks, rounding, FTZ, DAZ) are those of `0x1F80`,
/// whatever exception flags are raised.
pub const fn is_default(mxcsr: u32) -> bool {
    mxcsr & !UC_MXCSR_FLAGS == UC_MXCSR_DEFAULT
}

/// This thread's MXCSR (on other architectures, the default value).
#[cfg(target_arch = "x86_64")]
fn read() -> u32 {
    let mut value = 0u32;
    // SAFETY: `stmxcsr` stores the four bytes of MXCSR to the local it is given and changes no register: neither
    // MXCSR (its flags included) nor RFLAGS, hence `preserves_flags`; it writes memory, so neither `nomem` nor
    // `readonly`.
    unsafe {
        core::arch::asm!("stmxcsr [{}]", in(reg) &raw mut value, options(nostack, preserves_flags));
    }
    value
}
#[cfg(not(target_arch = "x86_64"))]
fn read() -> u32 {
    UC_MXCSR_DEFAULT
}

/// This thread's MXCSR, as the entry points see it (a test may substitute the value read, never the register).
pub fn current() -> u32 {
    #[cfg(test)]
    if let Some(value) = fake::get() {
        return value;
    }
    read()
}

/// The entry check: `UC_BAD_FP_MODE` unless this thread runs in the default mode.
pub fn check() -> Result<(), u32> {
    if is_default(current()) { Ok(()) } else { Err(UC_BAD_FP_MODE) }
}

/// Test only: a value the entry check reads in place of MXCSR on this thread. The register itself is never written, so
/// no Rust code runs in another mode; a session's workers inherit the creating thread's value.
#[cfg(test)]
pub(crate) mod fake {
    use std::cell::Cell;
    thread_local! {
        static VALUE: Cell<Option<u32>> = const { Cell::new(None) };
    }
    pub(crate) fn get() -> Option<u32> {
        VALUE.get()
    }
    pub(crate) fn set(value: Option<u32>) {
        VALUE.set(value)
    }
    /// The substituted value for one scope; cleared on drop, on panic too.
    pub(crate) struct Scope;
    impl Scope {
        pub(crate) fn new(value: u32) -> Self {
            set(Some(value));
            Self
        }
    }
    impl Drop for Scope {
        fn drop(&mut self) {
            set(None);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const FTZ: u32 = 1 << 15;
    const DAZ: u32 = 1 << 6;
    const ROUND_TOWARD_ZERO: u32 = 0b11 << 13;
    const ROUND_UP: u32 = 0b10 << 13;

    /// The classification on given values: the mode bits decide, the exception flags do not.
    #[test]
    fn the_mode_bits_decide_and_the_flags_do_not() {
        assert!(is_default(0x1F80));
        // Every combination of the six sticky flags (invalid, denormal, divide by zero, overflow, underflow, precision).
        for flags in 0..=UC_MXCSR_FLAGS {
            assert!(is_default(0x1F80 | flags), "flags {flags:#x}");
        }
        for (what, value) in [
            ("FTZ", 0x1F80 | FTZ),
            ("DAZ", 0x1F80 | DAZ),
            ("FTZ | DAZ", 0x1F80 | FTZ | DAZ),
            ("round toward zero", 0x1F80 | ROUND_TOWARD_ZERO),
            ("round up", 0x1F80 | ROUND_UP),
            ("precision unmasked", 0x1F80 & !(1 << 12)),
            ("invalid unmasked", 0x1F80 & !(1 << 7)),
            ("all unmasked", 0),
            ("FTZ | DAZ | round toward zero with flags", 0x1F80 | FTZ | DAZ | ROUND_TOWARD_ZERO | 0x21),
        ] {
            assert!(!is_default(value), "{what}: {value:#x}");
        }
    }

    /// The test thread itself runs in the default mode (the Rust runtime's), and the check passes.
    #[test]
    fn the_test_thread_runs_in_the_default_mode() {
        assert!(is_default(read()), "{:#x}", read());
        assert_eq!(check(), Ok(()));
        let _fake = fake::Scope::new(0x1F80 | FTZ | DAZ);
        assert_eq!(check(), Err(UC_BAD_FP_MODE));
    }
}
