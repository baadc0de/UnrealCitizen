//! Process registrar lifecycle and the ordered, tick-delayed in-process transport. WP-F9 §4: attachments are legacy or
//! strict (strict only through `uc_create_strict_with_pack`), strict sessions register ship incarnations under handles
//! and retire them, detach retires a strict attachment's handles, and the registrar counts each attachment's first
//! grant admissions (`uc_admitted_counts`).
use crate::records::*;
use std::{
    collections::{BTreeMap, BTreeSet, VecDeque},
    sync::{
        Arc, Mutex, MutexGuard, TryLockError,
        mpsc::{self, Receiver, SyncSender},
    },
    time::Instant,
};
use uc_core::executor::TICK_NANOS;
use uc_rules::grants::{Action, Grants, Lease, Movement, Refusal, Request, Resource, Row, Seat};

/// Session-side boundary for the Phase 2 registrar. Admission and reads must be nonblocking.
/// A successful send copies the request. A retry retrieves its first admission and terminal.
pub trait Registrar: Send + Sync {
    /// Attach `actor` (once at a time), legacy or `strict` (WP-F9 §4.3: a strict attach first releases the actor's
    /// own legacy seats and lifts). Returns the registrar's tick, the session's origin. Blocking: it waits for the
    /// registrar's lock (an open is never refused for a transient UC_BUSY).
    fn attach(&self, actor: u64, mode: u32, strict: bool) -> Result<u64, u32>;
    /// WP-F9 §4.1: a handle for a live incarnation of the strict actor's session. Nonblocking.
    fn register(&self, actor: u64, ship: u64, generation: u64, rows: &[Row]) -> Result<u64, u32>;
    /// WP-F9 §4.4: retire the actor's handle for `(ship, generation)`; `live` is the session's liveness check.
    /// `Ok(None)` when there is none. Nonblocking.
    fn retire(&self, actor: u64, ship: u64, generation: u64, live: bool) -> Result<Option<u64>, u32>;
    /// WP-F9 §5: the grant requests first admitted (`UC_ACCEPTED`) for the actor's current attachment. Nonblocking.
    fn admitted(&self, actor: u64) -> Result<u64, u32>;
    /// Whether the registrar's lock is poisoned: its state, and so any cleanup, is untrusted (WP-F9 §4.5).
    fn poisoned(&self) -> bool;
    fn submit(&self, request: Request) -> Result<UcGrantAdmission, u32>;
    fn observe(&self, target: Resource, actor: u64, request: u64) -> Result<UcGrantView, u32>;
    /// Advance to `tick` and return `read`'s leases under the same lock (the destroyed ships' FlightControl at the
    /// destroy's tick, WP-F4 §3). Like every advance, it panics if the registrar is poisoned.
    fn advance(&self, tick: u64, read: &[Resource]) -> Vec<Lease>;
    /// A resource's current lease (holder, epoch), for the session's trusted pilot input (WP-F4 §3). Nonblocking:
    /// `None` when the registrar is busy, and the session asks again next tick.
    fn lease(&self, target: Resource) -> Option<Lease>;
    /// Cancel `actor`'s waiting requests. `UC_POISONED` (nothing done) when the registrar's lock is poisoned when it is
    /// acquired: its state cannot be trusted, so no cleanup runs on it (review r5 #5).
    fn stop(&self, actor: u64) -> Result<(), u32>;
    /// Detach `actor` (a strict attachment's handles retired). `UC_POISONED` (no cleanup) as for `stop`.
    fn detach(&self, actor: u64) -> Result<(), u32>;
}

pub(crate) fn target(kind: u32, id: u64) -> Result<Resource, u32> {
    if id == 0 {
        return Err(UC_INVALID);
    }
    Ok(match kind {
        UC_SEAT => Resource::Seat(id),
        UC_DOOR => Resource::Door(id),
        UC_PAD => Resource::Pad(id),
        UC_GARAGE => Resource::Garage(id),
        UC_FLIGHT_CONTROL => Resource::FlightControl(id),
        UC_CONTACT_GROUP => Resource::ContactGroup(id),
        UC_POSE => Resource::Pose(id),
        UC_LIFT => Resource::Lift(id),
        UC_SHIP_SEAT => Resource::ShipSeat(id),
        UC_SHIP_DOOR => Resource::ShipDoor(id),
        UC_SHIP_LIFT => Resource::ShipLift(id),
        _ => return Err(UC_INVALID),
    })
}

pub(crate) fn decode(actor: u64, c: UcGrantCommand) -> Result<Request, u32> {
    if c.request_id == 0 {
        return Err(UC_INVALID);
    }
    let action = match (c.operation, c.value) {
        (UC_CLAIM, 0) => Action::Claim,
        (UC_RELEASE, 0) => Action::Release,
        (UC_USE, value) => Action::Use(value),
        (UC_RENEW, 0) => Action::Renew,
        (UC_SET, value) => Action::Set(value),
        _ => return Err(UC_INVALID),
    };
    Ok(Request {
        actor,
        id: c.request_id,
        target: target(c.kind, c.resource)?,
        epoch: c.epoch,
        action,
    })
}

type Delivery = (u64, Request);
struct State {
    rules: Grants,
    mode: Option<u32>,
    start: Instant,
    actors: BTreeSet<u64>,
    admitted: BTreeMap<(u64, u64), (Request, UcGrantAdmission)>,
    /// WP-F9 §5: first admissions per attached actor, since its attach.
    first_admissions: BTreeMap<u64, u64>,
    tx: SyncSender<Delivery>,
    rx: Receiver<Delivery>,
    waiting: VecDeque<Delivery>,
    outstanding: usize,
}

impl State {
    fn receive(&mut self) {
        self.waiting.extend(self.rx.try_iter());
    }

    fn clock_tick(&self, session_tick: u64) -> u64 {
        if self.mode == Some(UC_LIVE) {
            (self.start.elapsed().as_nanos() / u128::from(TICK_NANOS)).min(u128::from(u64::MAX))
                as u64
        } else {
            session_tick
        }
    }

    fn advance(&mut self, session_tick: u64) {
        let tick = self.clock_tick(session_tick);
        if tick <= self.rules.tick() {
            return;
        }
        self.receive();
        while let Some(&(due, request)) = self.waiting.front() {
            if due > tick {
                break;
            }
            self.waiting.pop_front();
            self.rules.advance(due);
            self.rules.decide(request);
            self.outstanding -= 1;
        }
        self.rules.advance(tick);
    }
}

struct InProcess {
    delay: u64,
    state: Mutex<State>,
}
impl InProcess {
    /// Phase 0 only: the test registrar learns seats as game instances place ships (N5b). Phase 2 takes the
    /// catalog from the simulation pack.
    fn add_seats(&self, seats: Vec<(u64, Seat)>) -> Result<(), u32> {
        let mut s = self.state.lock().map_err(|_| UC_POISONED)?;
        if s.rules.add_seats(seats) {
            Ok(())
        } else {
            Err(UC_INVALID)
        }
    }
    fn try_state(&self) -> Result<MutexGuard<'_, State>, u32> {
        self.state.try_lock().map_err(|e| match e {
            TryLockError::WouldBlock => UC_BUSY,
            TryLockError::Poisoned(_) => UC_POISONED,
        })
    }
}

impl Registrar for InProcess {
    fn attach(&self, actor: u64, mode: u32, strict: bool) -> Result<u64, u32> {
        // The blocking lock (holistic review F9-1): an open waits out another client's step inside the registrar
        // instead of being refused for a transient UC_BUSY. No caller holds a host lock here (a session attaches
        // before its workers start), so this waits on no host.
        let mut s = self.state.lock().map_err(|_| UC_POISONED)?;
        if actor == 0 || s.mode.is_some_and(|m| m != mode) || s.actors.contains(&actor) {
            return Err(UC_INVALID);
        }
        // A refused attach latches nothing (holistic review F9-7): the clock's mode and start roll back.
        let latched = (s.mode, s.start);
        if s.mode.is_none() {
            s.mode = Some(mode);
            s.start = Instant::now();
        }
        s.advance(0); // A live registrar also expires leases while clients are detached.
        // Expiry first, then the switch's releases at the registrar's current tick (WP-F9 §4.3).
        if s.rules.attach(actor, strict).is_none() {
            (s.mode, s.start) = latched;
            return Err(UC_INVALID);
        }
        s.actors.insert(actor);
        s.first_admissions.insert(actor, 0);
        Ok(s.rules.tick())
    }
    fn register(&self, actor: u64, ship: u64, generation: u64, rows: &[Row]) -> Result<u64, u32> {
        let mut s = self.try_state()?;
        s.rules.register(actor, ship, generation, rows).map_err(|r| match r {
            Refusal::Invalid => UC_INVALID,
            Refusal::Full => UC_FULL,
        })
    }
    fn retire(&self, actor: u64, ship: u64, generation: u64, live: bool) -> Result<Option<u64>, u32> {
        let mut s = self.try_state()?;
        s.rules.retire(actor, ship, generation, live).map_err(|_| UC_INVALID)
    }
    fn admitted(&self, actor: u64) -> Result<u64, u32> {
        let s = self.try_state()?;
        Ok(s.first_admissions.get(&actor).copied().unwrap_or(0))
    }
    fn poisoned(&self) -> bool {
        self.state.is_poisoned()
    }
    fn submit(&self, request: Request) -> Result<UcGrantAdmission, u32> {
        let mut s = self.try_state()?;
        // WP-F9 §4.3: a strict actor's seats and lifts are its ship kinds, and it never writes a pose sample.
        if s.rules.strict(request.actor)
            && matches!(request.target, Resource::Seat(_) | Resource::Lift(_) | Resource::Pose(_))
        {
            return Err(UC_INVALID);
        }
        let key = (request.actor, request.id);
        if let Some((original, a)) = s.admitted.get(&key) {
            return if original == &request {
                Ok(*a)
            } else {
                Err(UC_INVALID)
            };
        }
        if s.outstanding >= UC_QUEUE_CAPACITY as usize {
            return Err(UC_FULL);
        }
        let tick = s.rules.tick();
        // Admission observes the last seal. Delivery starts at send time even if the
        // scheduler has been suspended and has not yet caught up to its live clock.
        let due = s
            .clock_tick(tick)
            .checked_add(self.delay)
            .ok_or(UC_INVALID)?;
        let a = UcGrantAdmission {
            code: UC_ACCEPTED,
            actor: request.actor,
            request_id: request.id,
            tick,
            epoch: s.rules.epoch(request.target),
            due_tick: due,
            ..Default::default()
        };
        s.tx.try_send((due, request)).map_err(|_| UC_FULL)?;
        s.outstanding += 1;
        s.admitted.insert(key, (request, a));
        *s.first_admissions.entry(request.actor).or_default() += 1;
        Ok(a)
    }
    fn observe(&self, target: Resource, actor: u64, request: u64) -> Result<UcGrantView, u32> {
        let s = self.try_state()?;
        if actor == 0
            || s.admitted
                .get(&(actor, request))
                .is_some_and(|(r, _)| r.target != target)
        {
            return Err(UC_INVALID);
        }
        let row = s.rules.lease(target);
        let pose = s.rules.pose(actor);
        let mut view = UcGrantView {
            actor,
            request_id: request,
            tick: s.rules.tick(),
            holder: row.holder,
            epoch: s.rules.epoch(target),
            expires: row.expires,
            value: row.value,
            seat: pose.seat,
            frame: pose.frame,
            pose_epoch: pose.epoch,
            movement: match pose.mode() {
                Movement::Walking => UC_WALKING,
                Movement::Seated => UC_SEATED,
            },
            x_mm: pose.x_mm,
            ..Default::default()
        };
        if let Some(t) = s.rules.outcome(actor, request) {
            view.terminal = if t.granted { UC_GRANTED } else { UC_DENIED };
            view.terminal_epoch = t.epoch;
            view.effective_tick = t.tick;
            if let Some(flight) = t.flight {
                view.flight_ship = flight.ship;
                view.flight_epoch = flight.epoch;
            }
        }
        Ok(view)
    }
    fn advance(&self, tick: u64, read: &[Resource]) -> Vec<Lease> {
        let mut s = self.state.lock().expect("registrar poisoned");
        s.advance(tick);
        read.iter().map(|&r| s.rules.lease(r)).collect()
    }
    fn lease(&self, target: Resource) -> Option<Lease> {
        self.try_state().ok().map(|s| s.rules.lease(target))
    }
    fn stop(&self, actor: u64) -> Result<(), u32> {
        // The answer comes from the lock this call acquires (review r5 #5): a client that panicked inside the registrar
        // while this one waited has left untrusted state, on which nothing is cancelled.
        let mut s = self.state.lock().map_err(|_| UC_POISONED)?;
        s.receive();
        let State {
            waiting,
            rules,
            outstanding,
            ..
        } = &mut *s;
        waiting.retain(|&(_, r)| {
            if r.actor != actor {
                return true;
            }
            rules.cancel(r);
            *outstanding -= 1;
            false
        });
        Ok(())
    }
    fn detach(&self, actor: u64) -> Result<(), u32> {
        let stopped = self.stop(actor);
        // WP-F9 §4.5: a strict attachment's handles are retired with it, under the blocking lock (never UC_BUSY). Whether
        // the state can be trusted is the acquired lock's answer (review r5 #5): poisoned, no cleanup runs.
        let mut s = self.state.lock().map_err(|_| UC_POISONED)?;
        s.actors.remove(&actor);
        s.first_admissions.remove(&actor);
        s.rules.detach(actor);
        stopped
    }
}

// A generation token avoids raw registrar pointers in copied C configs. The owner
// cannot retire a token until every attached session has released its Arc. Several
// registrars may live at once (N5b: the game's shared one beside a corpus run's); each
// token names one, and tokens are never reused within the process.
struct Process {
    generation: u64,
    registrars: BTreeMap<u64, Arc<InProcess>>,
}
static PROCESS: Mutex<Process> = Mutex::new(Process {
    generation: 0,
    registrars: BTreeMap::new(),
});

pub(crate) fn create(delay: u32, seats: Vec<(u64, Seat)>) -> Result<u64, u32> {
    let rules = Grants::new(seats).ok_or(UC_INVALID)?;
    let mut p = PROCESS.lock().map_err(|_| UC_POISONED)?;
    let (tx, rx) = mpsc::sync_channel(UC_QUEUE_CAPACITY as usize);
    p.generation = p.generation.checked_add(1).ok_or(UC_INVALID)?;
    let token = p.generation;
    p.registrars.insert(
        token,
        Arc::new(InProcess {
            delay: delay.max(1).into(),
            state: Mutex::new(State {
                rules,
                mode: None,
                start: Instant::now(),
                actors: BTreeSet::new(),
                admitted: BTreeMap::new(),
                first_admissions: BTreeMap::new(),
                tx,
                rx,
                waiting: VecDeque::new(),
                outstanding: 0,
            }),
        }),
    );
    Ok(token)
}

pub(crate) fn destroy(token: u64) -> Result<(), u32> {
    let mut p = PROCESS.lock().map_err(|_| UC_POISONED)?;
    let registrar = p.registrars.get(&token).ok_or(UC_INVALID)?;
    if Arc::strong_count(registrar) != 1 {
        return Err(UC_BUSY);
    }
    p.registrars.remove(&token);
    Ok(())
}

pub(crate) fn add_seats(token: u64, seats: Vec<(u64, Seat)>) -> Result<(), u32> {
    let registrar = PROCESS
        .lock()
        .map_err(|_| UC_POISONED)?
        .registrars
        .get(&token)
        .ok_or(UC_INVALID)?
        .clone();
    registrar.add_seats(seats)
}

/// Test and fixture support (WP-F9 §9): run `f` on a registrar's rules under its lock.
#[cfg(any(test, feature = "fixtures"))]
pub fn with_rules<R>(token: u64, f: impl FnOnce(&mut Grants) -> R) -> Result<R, u32> {
    let registrar = PROCESS.lock().map_err(|_| UC_POISONED)?.registrars.get(&token).ok_or(UC_INVALID)?.clone();
    let mut s = registrar.state.lock().map_err(|_| UC_POISONED)?;
    Ok(f(&mut s.rules))
}

/// Test and fixture support (WP-F9 §4.5): poison a registrar's lock, as a panic inside it would.
#[cfg(any(test, feature = "fixtures"))]
pub fn poison(token: u64) -> Result<(), u32> {
    let registrar = PROCESS.lock().map_err(|_| UC_POISONED)?.registrars.get(&token).ok_or(UC_INVALID)?.clone();
    let _ = std::thread::spawn(move || {
        let _guard = registrar.state.lock();
        panic!("injected registrar panic");
    })
    .join();
    Ok(())
}

/// Test support (WP-F9 §9): hold a registrar's lock until the returned guard's sender is dropped, so that nonblocking
/// calls see contention (`UC_BUSY`).
#[cfg(any(test, feature = "fixtures"))]
pub fn hold(token: u64) -> Result<impl Drop, u32> {
    let registrar = PROCESS.lock().map_err(|_| UC_POISONED)?.registrars.get(&token).ok_or(UC_INVALID)?.clone();
    let (locked_tx, locked_rx) = mpsc::channel::<()>();
    let (release_tx, release_rx) = mpsc::channel::<()>();
    let worker = std::thread::spawn(move || {
        let _guard = registrar.state.lock();
        let _ = locked_tx.send(());
        let _ = release_rx.recv();
    });
    let _ = locked_rx.recv();
    struct Held(Option<mpsc::Sender<()>>, Option<std::thread::JoinHandle<()>>);
    impl Drop for Held {
        fn drop(&mut self) {
            drop(self.0.take());
            if let Some(w) = self.1.take() {
                let _ = w.join();
            }
        }
    }
    Ok(Held(Some(release_tx), Some(worker)))
}

/// Test support (review r5 #5): hold a registrar's lock, and when the returned guard is dropped, panic while still holding
/// it — a client panicking inside the registrar while another one waits for its lock (shutdown included).
#[cfg(any(test, feature = "fixtures"))]
pub fn hold_then_poison(token: u64) -> Result<impl Drop, u32> {
    let registrar = PROCESS.lock().map_err(|_| UC_POISONED)?.registrars.get(&token).ok_or(UC_INVALID)?.clone();
    let (locked_tx, locked_rx) = mpsc::channel::<()>();
    let (release_tx, release_rx) = mpsc::channel::<()>();
    let worker = std::thread::spawn(move || {
        let _guard = registrar.state.lock();
        let _ = locked_tx.send(());
        let _ = release_rx.recv();
        panic!("injected registrar panic while another client waits");
    });
    let _ = locked_rx.recv();
    struct Poisoning(Option<mpsc::Sender<()>>, Option<std::thread::JoinHandle<()>>);
    impl Drop for Poisoning {
        fn drop(&mut self) {
            drop(self.0.take());
            if let Some(w) = self.1.take() {
                let _ = w.join();
            }
        }
    }
    Ok(Poisoning(Some(release_tx), Some(worker)))
}

pub(crate) struct Binding {
    pub registrar: Arc<dyn Registrar>,
    pub actor: u64,
    pub origin: u64,
    /// WP-F9 §4.3: opened by `uc_create_strict_with_pack` (or the offline strict fixture).
    pub strict: bool,
    /// Detached once: by `uc_destroy` (which reports the result) or on drop.
    pub detached: std::sync::atomic::AtomicBool,
}

impl Binding {
    pub fn open(cfg: UcConfig, strict: bool) -> Result<Option<Self>, u32> {
        if cfg.registrar == 0 {
            return if cfg.actor == 0 {
                Ok(None)
            } else {
                Err(UC_INVALID)
            };
        }
        let p = PROCESS.lock().map_err(|_| UC_POISONED)?;
        let registrar: Arc<dyn Registrar> =
            p.registrars.get(&cfg.registrar).ok_or(UC_INVALID)?.clone();
        let origin = registrar.attach(cfg.actor, cfg.mode, strict)?;
        Ok(Some(Self {
            registrar,
            actor: cfg.actor,
            origin,
            strict,
            detached: std::sync::atomic::AtomicBool::new(false),
        }))

    }
}

impl Binding {
    /// Detach the actor once; `UC_POISONED` when the registrar's state could not be trusted for its cleanup.
    pub fn detach(&self) -> Result<(), u32> {
        if self.detached.swap(true, std::sync::atomic::Ordering::SeqCst) {
            return Ok(());
        }
        self.registrar.detach(self.actor)
    }
}
impl Drop for Binding {
    fn drop(&mut self) {
        let _ = self.detach();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::Duration;

    #[test]
    fn resume_does_not_backdate_a_new_live_claim_into_a_suspension() {
        let token = create(3, vec![]).unwrap();
        let cfg = UcConfig {
            registrar: token,
            actor: 1,
            mode: UC_LIVE,
            ..UcConfig::toy()
        };
        let binding = Binding::open(cfg, false).unwrap().unwrap();

        // Keep the scheduler parked while the admission clock advances.
        std::thread::sleep(Duration::from_nanos(TICK_NANOS * 5));
        let a = binding
            .registrar
            .submit(Request {
                actor: 1,
                id: 1,
                epoch: 0,
                target: Resource::Pad(19),
                action: Action::Claim,
            })
            .unwrap();
        assert!(a.due_tick >= 8, "backdated admission {a:?}");
        assert_eq!(a.tick, 0);
        drop(binding);
        destroy(token).unwrap();
    }
}
