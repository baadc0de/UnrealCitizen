//! Session lifetime, exclusive tick ownership, and independent monotonic deadlines. WP-F9 §4.2: a bound session takes
//! its pilot authority by its attachment's mode — a strict session only from the handles it registered.
use crate::{
    host::{Host, Publication},
    records::*,
};
use std::{
    panic::{AssertUnwindSafe, catch_unwind},
    sync::{
        Arc, Mutex, MutexGuard, TryLockError,
        atomic::{AtomicBool, AtomicU32, AtomicU64, Ordering::SeqCst},
        mpsc::{self, Receiver, SyncSender},
    },
    thread::{self, JoinHandle},
    time::{Duration, Instant},
};
use uc_core::executor::TICK_NANOS;

const MAX_CATCH_UP: u32 = 4;
const SEND_INTERVAL: Duration = Duration::from_millis(50);
static NEXT_EPOCH: AtomicU64 = AtomicU64::new(1);

pub(crate) struct Shared {
    start: Instant,
    pub host: Mutex<Host>,
    /// The session's content (immutable for its lifetime): the content queries read it without the host lock, so they
    /// never compete with a step (WP-F9 §7.2; holistic review F9-2).
    pub content: Arc<uc_rules::Content>,
    pub binding: Option<crate::registrar::Binding>,
    pub mode: u32,
    pub stopped: AtomicBool,
    pub terminal: AtomicU32,
    pub dropped: AtomicU64,
    pub lateness: AtomicU64,
    /// The scheduler's timeline (UcSchedule), written with the host lock held so a reader holding it sees one state.
    pub next_deadline: AtomicU64,
    pub origin_tick: AtomicU64,
    pub origin_ns: AtomicU64,
    pub debt_resets: AtomicU64,
    #[cfg(test)]
    pub fail_worker: AtomicBool,
    #[cfg(test)]
    pub fail_step: AtomicBool,
}
impl Shared {
    pub fn now(&self) -> u64 {
        self.start.elapsed().as_nanos().min(u128::from(u64::MAX)) as u64
    }
    pub fn step(&self, host: &mut Host) -> Result<(), u32> {
        host.step(self.now())?;
        if let Some(binding) = self.binding.as_ref().filter(|b| b.strict) {
            // WP-F9 §4.2, strict: only the ships this session registered, each read from its handle's ShipFlight; no
            // floor; transitions coalesced by (ship, generation). A ship it has not registered gets no transition.
            // The handles' ShipFlight leases are read in the same locked step that advances the registrar (holistic
            // review F9-4): no per-ship try-lock, so a busy registrar never makes a pilot transition slip a tick.
            use uc_rules::grants::Resource::ShipFlight;
            let ships: Vec<(u64, u64, u64, u64)> = host
                .world
                .entities()
                .iter()
                .filter_map(|(id, e)| {
                    let s = e.ship.as_ref()?;
                    let h = *host.handles.get(&(id.0, u64::from(e.generation)))?;
                    Some((id.0, u64::from(e.generation), s.pilot.epoch, h))
                })
                .collect();
            let reads: Vec<_> = ships.iter().map(|&(.., h)| ShipFlight(h)).collect();
            let leases = binding
                .registrar
                .advance(binding.origin.checked_add(host.tick - host.start).ok_or(UC_INVALID)?, &reads);
            for ((ship, generation, epoch, _), l) in ships.into_iter().zip(leases) {
                if l.epoch > epoch {
                    host.submit_pilot(ship, generation, l.holder, l.epoch, true);
                }
            }
            return Ok(());
        }
        if let Some(binding) = &self.binding {
            // Trusted pilot input (WP-F4 §3): a FlightControl transition newer than a ship's pilot epoch, and newer than
            // the lease its destroyed predecessor held, is applied by the host at the next tick. A renewal keeps the
            // epoch, so it submits nothing. The floor is read in the same locked step that advances the registrar to the
            // destroy's tick, so no other session's grant can fall between them.
            use uc_rules::grants::Resource::FlightControl;
            let destroyed: Vec<u64> = host.latest().tombstones.iter().map(|t| t.entity).collect();
            let reads: Vec<_> = destroyed.iter().map(|&id| FlightControl(id)).collect();
            let floors = binding
                .registrar
                .advance(binding.origin.checked_add(host.tick - host.start).ok_or(UC_INVALID)?, &reads);
            for (i, id) in destroyed.into_iter().enumerate() {
                host.pilot_floor.insert(id, floors.get(i).map_or(u64::MAX, |l| l.epoch));
            }
            let lease = |id: u64| binding.registrar.lease(FlightControl(id));
            let ships: Vec<(u64, u64, u64)> = host
                .world
                .entities()
                .iter()
                .filter_map(|(id, e)| e.ship.as_ref().map(|s| (id.0, u64::from(e.generation), s.pilot.epoch)))
                .collect();
            for (ship, generation, epoch) in ships {
                let floor = host.pilot_floor.get(&ship).copied().unwrap_or(0);
                if let Some(l) = lease(ship)
                    && l.epoch > epoch
                    && l.epoch > floor
                {
                    host.submit_pilot(ship, generation, l.holder, l.epoch, false);
                }
            }
        }
        Ok(())
    }
    fn since_start(&self, at: Instant) -> u64 {
        at.saturating_duration_since(self.start)
            .as_nanos()
            .min(u128::from(u64::MAX)) as u64
    }
    pub fn poison(&self) {
        self.stopped.store(true, SeqCst);
        self.terminal.store(UC_PANIC, SeqCst);
    }
    /// End the session through F1's terminal path with `code` (WP-F6 §8.1: `UC_INVALID` under the counter exhaustion
    /// policy): status, stop and destroy remain available; other calls report `UC_POISONED`.
    pub fn terminate(&self, code: u32) {
        self.stopped.store(true, SeqCst);
        self.terminal.store(code, SeqCst);
    }
    /// The registrar origin of a bound session (its final tick is `origin + tick - start`: the registrar's clock is the
    /// process's, and a session's start label is not time that passed on it).
    pub fn origin(&self) -> Option<u64> {
        self.binding.as_ref().map(|b| b.origin)
    }
    /// The counter exhaustion policy's preflight for `n` ticks (WP-F6 §8.1); a refusal makes the session terminal.
    pub fn preflight(&self, host: &Host, n: u64) -> Result<(), u32> {
        host.preflight(n, self.origin()).inspect_err(|&code| self.terminate(code))
    }
    pub fn lock(&self) -> Result<MutexGuard<'_, Host>, u32> {
        match self.host.try_lock() {
            Ok(host) => Ok(host),
            Err(TryLockError::WouldBlock) => Err(UC_BUSY),
            Err(TryLockError::Poisoned(_)) => Err(UC_POISONED),
        }
    }
    pub fn active(&self) -> Result<(), u32> {
        if self.terminal.load(SeqCst) != 0 {
            return Err(UC_POISONED);
        }
        if self.stopped.load(SeqCst) {
            return Err(UC_STOPPED);
        }
        Ok(())
    }
}

/// Opaque. The caller detaches all users before destroy.
pub struct UcSession {
    pub(crate) shared: Arc<Shared>,
    pub(crate) pack: Option<uc_pack::Bundle>,
    workers: Vec<JoinHandle<()>>,
    rx: Mutex<Receiver<(u64, Publication)>>,
}
impl UcSession {
    pub fn simulation_pack(&self) -> Option<&uc_pack::Bundle> {
        self.pack.as_ref()
    }
    pub(crate) fn new(
        config: UcConfig,
        content: Arc<uc_rules::Content>,
        strict: bool,
        start: u64,
    ) -> Result<Box<Self>, u32> {
        // The timeline's first tick; the last label has none after it.
        let first = start.checked_add(1).ok_or(UC_INVALID)?;
        let epoch = NEXT_EPOCH
            .try_update(SeqCst, SeqCst, |n| n.checked_add(1))
            .map_err(|_| UC_INVALID)?;
        let shared = Arc::new(Shared {
            start: Instant::now(),
            content: content.clone(),
            host: Mutex::new(Host::starting(config, content, epoch, start)?),
            binding: crate::registrar::Binding::open(config, strict)?,
            mode: config.mode,
            stopped: AtomicBool::new(false),
            terminal: AtomicU32::new(0),
            dropped: AtomicU64::new(0),
            lateness: AtomicU64::new(0),
            next_deadline: AtomicU64::new(TICK_NANOS),
            origin_tick: AtomicU64::new(first),
            origin_ns: AtomicU64::new(TICK_NANOS),
            debt_resets: AtomicU64::new(0),
            #[cfg(test)]
            fail_worker: AtomicBool::new(false),
            #[cfg(test)]
            fail_step: AtomicBool::new(false),
        });
        let (tx, rx) = mpsc::sync_channel(UC_HISTORY_CAPACITY as usize);
        let mut session = Box::new(Self {
            shared,
            workers: vec![],
            pack: None,
            rx: Mutex::new(rx),
        });
        if config.mode == UC_LIVE {
            session.spawn("ucsim-tick", scheduler)?;
            session.spawn("ucsim-loopback", move |shared| sender(shared, tx))?;
        }
        Ok(session)
    }
    fn spawn(&mut self, name: &str, run: impl FnOnce(&Shared) + Send + 'static) -> Result<(), u32> {
        let shared = self.shared.clone();
        #[cfg(test)]
        let fake = crate::fpmode::fake::get();
        let handle = thread::Builder::new()
            .name(name.into())
            .spawn(move || {
                #[cfg(test)]
                crate::fpmode::fake::set(fake);
                // A thread Rust spawned starts in the platform's default floating-point mode; debug builds assert it
                // (`fpmode`, which never writes MXCSR). A failed assertion is a worker panic: the terminal UC_PANIC.
                let start = |shared: &Shared| {
                    debug_assert!(crate::fpmode::check().is_ok(), "the worker's FP mode {:#x}", crate::fpmode::current());
                    run(shared)
                };
                if catch_unwind(AssertUnwindSafe(|| start(&shared))).is_err() {
                    shared.poison()
                }
            })
            .map_err(|_| UC_INVALID)?;
        self.workers.push(handle);
        Ok(())
    }
    fn request_stop(&self) {
        self.shared.stopped.store(true, SeqCst);
        for w in &self.workers {
            w.thread().unpark();
        }
    }
    /// Stop: `UC_POISONED` when the bound registrar is poisoned, so the detach cleanup cannot be trusted (WP-F9 §4.5);
    /// the session stops either way. The answer is taken after the waits (review r5 #5): from the registrar lock the
    /// cancellation acquires, and a final look at the registrar once every lock has been waited for.
    pub(crate) fn stop(&self) -> Result<(), u32> {
        self.request_stop();
        let mut cancelled = Ok(());
        // A poisoned guard may hold a partially mutated host. Teardown can
        // always join the workers without trying to publish that state.
        if let Ok(mut host) = self.shared.host.lock()
            && self.shared.terminal.load(SeqCst) == 0
        {
            host.cancel(self.shared.now());
            if let Some(binding) = &self.shared.binding {
                cancelled = binding.registrar.stop(binding.actor);
            }
        }
        if self.shared.binding.as_ref().is_some_and(|b| b.registrar.poisoned()) {
            return Err(UC_POISONED);
        }
        cancelled
    }
    /// Stop and join every worker (destroy and drop).
    pub(crate) fn join_workers(&mut self) {
        self.request_stop();
        for w in self.workers.drain(..) {
            let _ = w.join();
        }
    }

    pub(crate) fn sample(&self) -> Result<UcSendSample, u32> {
        if self.shared.mode != UC_LIVE {
            return Err(UC_UNSUPPORTED);
        }
        let rx = self.rx.try_lock().map_err(|_| UC_BUSY)?;
        let (sent_ns, p) = rx.try_recv().map_err(|_| UC_NO_DATA)?;
        Ok(UcSendSample {
            tick: p.header.tick,
            bytes: p.byte_len(),
            sent_ns,
            ..Default::default()
        })
    }
}
impl Drop for UcSession {
    fn drop(&mut self) {
        self.join_workers();
    }
}

/// Longest sleep between checks for stop.
const STOP_POLL: Duration = Duration::from_millis(4);

/// Sleep until the deadline in bounded slices, checking for stop between them. `thread::sleep` uses a
/// high-resolution waitable timer on Windows. A timed park follows the process's system timer resolution
/// instead: 15.6 ms unless raised, and Windows 11 ignores the request of a hidden or minimized window (WP-N1b).
fn wait(shared: &Shared, deadline: Instant) -> bool {
    while !shared.stopped.load(SeqCst) {
        let now = Instant::now();
        if now >= deadline {
            return true;
        }
        thread::sleep((deadline - now).min(STOP_POLL));
    }
    false
}
fn scheduler(shared: &Shared) {
    let interval = Duration::from_nanos(TICK_NANOS);
    let mut deadline = shared.start + interval;
    while wait(shared, deadline) {
        for _ in 0..MAX_CATCH_UP {
            let mut host = shared.host.lock().unwrap();
            if shared.stopped.load(SeqCst) {
                return;
            }
            #[cfg(test)]
            if shared.fail_worker.swap(false, SeqCst) {
                panic!("injected worker panic")
            }
            // WP-F6 §8.1: under the host lock and before anything the tick writes, the lateness store included.
            if shared.preflight(&host, 1).is_err() {
                return;
            }
            let now = Instant::now();
            shared
                .lateness
                .store(now.duration_since(deadline).as_nanos() as u64, SeqCst);
            debug_assert!(crate::fpmode::check().is_ok(), "the worker's FP mode {:#x}", crate::fpmode::current());
            if let Err(code) = shared.step(&mut host) {
                shared.terminate(code);
                return;
            }
            deadline += interval;
            // Published with the tick it follows: a reader holding the host lock sees one timeline.
            shared
                .next_deadline
                .store(shared.since_start(deadline), SeqCst);
            drop(host);
            if deadline > Instant::now() {
                break;
            }
        }
        // A suspended client discards excess wall-clock debt. No canonical tick is skipped.
        // The timeline restarts at the next tick, which callers read through uc_schedule.
        let now = Instant::now();
        if deadline <= now {
            let host = shared.host.lock().unwrap();
            deadline = now + interval;
            let at = shared.since_start(deadline);
            // No next tick after the last one (WP-F6 §8.1): the timeline is left as it is.
            let Some(next) = host.tick.checked_add(1) else { continue };
            shared.origin_tick.store(next, SeqCst);
            shared.origin_ns.store(at, SeqCst);
            shared.next_deadline.store(at, SeqCst);
            shared.debt_resets.fetch_add(1, SeqCst);
        }
    }
}
fn sender(shared: &Shared, tx: SyncSender<(u64, Publication)>) {
    let mut deadline = shared.start + SEND_INTERVAL;
    while wait(shared, deadline) {
        let latest = Arc::clone(shared.host.lock().unwrap().latest());
        // Exercise a publication-sized transfer to the loopback sink.
        let message = latest.as_ref().clone();
        if shared.stopped.load(SeqCst) {
            return;
        }
        if tx.try_send((shared.now(), message)).is_err() {
            shared.dropped.fetch_add(1, SeqCst);
        }
        deadline += SEND_INTERVAL;
        let now = Instant::now();
        if deadline <= now {
            deadline = now + SEND_INTERVAL;
        }
    }
}
