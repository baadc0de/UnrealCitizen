//! Session lifetime, exclusive tick ownership, and independent monotonic deadlines.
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
    pub binding: Option<crate::registrar::Binding>,
    pub mode: u32,
    pub stopped: AtomicBool,
    pub terminal: AtomicU32,
    pub dropped: AtomicU64,
    pub lateness: AtomicU64,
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
        if let Some(binding) = &self.binding {
            binding
                .registrar
                .advance(binding.origin.checked_add(host.tick).ok_or(UC_INVALID)?);
        }
        Ok(())
    }
    pub fn poison(&self) {
        self.stopped.store(true, SeqCst);
        self.terminal.store(UC_PANIC, SeqCst);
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
    pub(crate) pack: Option<uc_pack::Pack>,
    workers: Vec<JoinHandle<()>>,
    rx: Mutex<Receiver<(u64, Publication)>>,
}
impl UcSession {
    pub fn simulation_pack(&self) -> Option<&uc_pack::Pack> {
        self.pack.as_ref()
    }
    pub(crate) fn new(config: UcConfig) -> Result<Box<Self>, u32> {
        let epoch = NEXT_EPOCH
            .try_update(SeqCst, SeqCst, |n| n.checked_add(1))
            .map_err(|_| UC_INVALID)?;
        let shared = Arc::new(Shared {
            start: Instant::now(),
            host: Mutex::new(Host::new(config, epoch)),
            binding: crate::registrar::Binding::open(config)?,
            mode: config.mode,
            stopped: AtomicBool::new(false),
            terminal: AtomicU32::new(0),
            dropped: AtomicU64::new(0),
            lateness: AtomicU64::new(0),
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
        let handle = thread::Builder::new()
            .name(name.into())
            .spawn(move || {
                if catch_unwind(AssertUnwindSafe(|| run(&shared))).is_err() {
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
    pub(crate) fn stop(&self) {
        self.request_stop();
        // A poisoned guard may hold a partially mutated host. Teardown can
        // always join the workers without trying to publish that state.
        let Ok(mut host) = self.shared.host.lock() else {
            return;
        };
        if self.shared.terminal.load(SeqCst) == 0 {
            host.cancel(self.shared.now());
            if let Some(binding) = &self.shared.binding {
                binding.registrar.stop(binding.actor);
            }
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
        self.request_stop();
        for w in self.workers.drain(..) {
            let _ = w.join();
        }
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
            let now = Instant::now();
            shared
                .lateness
                .store(now.duration_since(deadline).as_nanos() as u64, SeqCst);
            shared.step(&mut host).expect("live tick exhausted");
            drop(host);
            deadline += interval;
            if deadline > Instant::now() {
                break;
            }
        }
        // A suspended client discards excess wall-clock debt. No canonical tick is skipped.
        let now = Instant::now();
        if deadline <= now {
            deadline = now + interval;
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
