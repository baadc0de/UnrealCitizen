//! Ordered results from independent work on scoped threads.
use std::sync::{
    Mutex,
    atomic::{AtomicBool, AtomicUsize, Ordering},
};

/// Runs `work` for 0..count, in order of the result, each thread with a state of its own.
#[allow(dead_code)]
pub fn parallel<S, T: Send>(
    count: usize,
    threads: usize,
    state: impl Fn() -> S + Sync,
    work: impl Fn(&mut S, usize) -> T + Sync,
) -> Vec<T> {
    parallel_try(count, threads, &|| false, state, work).expect("uncancellable parallel")
}

/// Runs `work` for 0..count, in order of the result, each thread with a state of its own,
/// stopping before the next item when `cancelled()` turns true.
pub fn parallel_try<S, T: Send>(
    count: usize,
    threads: usize,
    cancelled: &(dyn Fn() -> bool + Sync),
    state: impl Fn() -> S + Sync,
    work: impl Fn(&mut S, usize) -> T + Sync,
) -> Option<Vec<T>> {
    if cancelled() {
        return None;
    }
    let next = AtomicUsize::new(0);
    let stopped = AtomicBool::new(false);
    let done = Mutex::new(Vec::with_capacity(count));
    std::thread::scope(|scope| {
        for _ in 0..threads.clamp(1, count.max(1)) {
            scope.spawn(|| {
                let mut state = state();
                let mut mine = Vec::new();
                loop {
                    if stopped.load(Ordering::Relaxed) || cancelled() {
                        stopped.store(true, Ordering::Relaxed);
                        break;
                    }
                    let index = next.fetch_add(1, Ordering::Relaxed);
                    if index >= count {
                        break;
                    }
                    mine.push((index, work(&mut state, index)));
                }
                if !stopped.load(Ordering::Relaxed) {
                    done.lock().unwrap().extend(mine);
                }
            });
        }
    });
    if stopped.load(Ordering::Relaxed) || cancelled() {
        return None;
    }
    let mut done = done.into_inner().unwrap();
    done.sort_unstable_by_key(|(index, _)| *index);
    Some(done.into_iter().map(|(_, result)| result).collect())
}
