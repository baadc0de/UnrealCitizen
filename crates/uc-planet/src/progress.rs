//! Cooperative progress reporting and cancellation for planet bakes and orbit-map painting.
use std::{
    fmt,
    sync::atomic::{AtomicBool, AtomicU32, Ordering},
};

/// Error returned by a cancellable planet bake or orbit-map paint.
#[derive(Clone, Debug, Eq, PartialEq)]
pub enum BakeError {
    /// Invalid body parameters, map arguments, or thread count.
    Invalid(String),
    /// Stopped because the observer asked to cancel.
    Cancelled,
}

impl fmt::Display for BakeError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Invalid(msg) => f.write_str(msg),
            Self::Cancelled => f.write_str("bake cancelled"),
        }
    }
}

impl std::error::Error for BakeError {}

/// Observer passed into a bake or orbit-map paint.
///
/// `step` runs sequentially on the driving thread after each completed step with that step's weight;
/// returning `false` stops before the next step begins. `cancelled` is polled inside parallel and
/// long loops so an asynchronous cancel also returns within the current step.
pub trait Progress: Sync {
    /// Record one finished step of `weight` units. Return `false` to stop.
    fn step(&self, weight: u32) -> bool {
        let _ = weight;
        !self.cancelled()
    }

    /// True once the caller has asked to stop.
    fn cancelled(&self) -> bool {
        false
    }
}

/// Zero-overhead observer for non-cancellable entry points (`Planet::new`, `Planet::map`).
pub(crate) struct NoProgress;

impl Progress for NoProgress {}

/// Shared atomic progress and cancel state, safe to poll or cancel from any thread.
pub struct BakeProgress {
    done: AtomicU32,
    total: AtomicU32,
    cancel: AtomicBool,
}

impl BakeProgress {
    pub fn new(total: u32) -> Self {
        Self {
            done: AtomicU32::new(0),
            total: AtomicU32::new(total),
            cancel: AtomicBool::new(false),
        }
    }

    pub fn done(&self) -> u32 {
        self.done.load(Ordering::Acquire)
    }

    pub fn total(&self) -> u32 {
        self.total.load(Ordering::Acquire)
    }

    pub fn cancel(&self) {
        self.cancel.store(true, Ordering::Release);
    }

    pub fn is_cancelled(&self) -> bool {
        self.cancel.load(Ordering::Acquire)
    }
}

impl Progress for BakeProgress {
    fn step(&self, weight: u32) -> bool {
        if self.cancel.load(Ordering::Acquire) {
            return false;
        }
        self.done.fetch_add(weight, Ordering::AcqRel);
        !self.cancel.load(Ordering::Acquire)
    }

    fn cancelled(&self) -> bool {
        self.cancel.load(Ordering::Acquire)
    }
}

/// Advance the observer by one step of `weight`, or stop on cancellation.
#[inline]
pub(crate) fn tick(progress: &dyn Progress, weight: u32) -> Result<(), BakeError> {
    if progress.cancelled() || !progress.step(weight) {
        Err(BakeError::Cancelled)
    } else {
        Ok(())
    }
}

/// Return `Err(BakeError::Cancelled)` if the observer has asked to stop.
#[inline]
pub(crate) fn check(progress: &dyn Progress) -> Result<(), BakeError> {
    if progress.cancelled() {
        Err(BakeError::Cancelled)
    } else {
        Ok(())
    }
}

/// Integer weight for slice `index` of `slices`, summing to `total` exactly.
#[inline]
pub(crate) fn slice_weight(total: u32, slices: usize, index: usize) -> u32 {
    let base = total / slices as u32;
    let extra = total % slices as u32;
    base + u32::from((index as u32) < extra)
}
