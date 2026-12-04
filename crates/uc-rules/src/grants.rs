//! Strong, pessimistic leases. The caller supplies sealed ticks and ordered requests.
//!
//! WP-F9 §4 (incarnation handles): a strict attachment's ship seats, doors and lifts belong to a handle the registrar
//! allocates per registered ship incarnation (1 … 2⁴⁰ − 1, never reissued), with resource ids `(h << 24) | index` in
//! kinds of their own and flight control `ShipFlight(h)`. Only the exact registered rows exist; retirement and detach
//! release and remove everything under a handle at once, so F9's structures hold live handles only (§4.4–§4.7).
use std::collections::BTreeMap;
use uc_core::executor::TICK_HZ;

/// Provisional Phase 0 lease duration on the registrar clock.
pub const TTL_TICKS: u64 = 10 * TICK_HZ as u64;

#[derive(Clone, Copy, Debug, Eq, PartialEq, Ord, PartialOrd)]
pub enum Resource {
    Seat(u64),
    Door(u64),
    Pad(u64),
    Garage(u64),
    FlightControl(u64),
    ContactGroup(u64),
    Pose(u64),
    /// A lift carriage (N5b): its floor calls and the doors it drives move under one grant.
    Lift(u64),
    /// WP-F9 §4.1: a registered ship incarnation's seat, door or lift, `(h << 24) | index`.
    ShipSeat(u64),
    ShipDoor(u64),
    ShipLift(u64),
    /// WP-F9 §4.1: a handle's flight control, taken and released with its pilot seat; no caller-visible kind.
    ShipFlight(u64),
}

impl Resource {
    /// A ship resource's `(handle, kind, index)` (WP-F9 §4.1); `None` for every other kind and for `ShipFlight`.
    pub fn ship_row(self) -> Option<(u64, ShipKind, u32)> {
        let (kind, id) = match self {
            Resource::ShipSeat(id) => (ShipKind::Seat, id),
            Resource::ShipDoor(id) => (ShipKind::Door, id),
            Resource::ShipLift(id) => (ShipKind::Lift, id),
            _ => return None,
        };
        Some((id >> INDEX_BITS, kind, (id & u64::from(INDEX_LIMIT - 1)) as u32))
    }
    /// The resource of row `(kind, index)` under handle `h`.
    pub fn ship(kind: ShipKind, h: u64, index: u32) -> Resource {
        let id = ship_resource(h, index);
        match kind {
            ShipKind::Seat => Resource::ShipSeat(id),
            ShipKind::Door => Resource::ShipDoor(id),
            ShipKind::Lift => Resource::ShipLift(id),
        }
    }
    fn is_ship(self) -> bool {
        matches!(self, Resource::ShipSeat(_) | Resource::ShipDoor(_) | Resource::ShipLift(_) | Resource::ShipFlight(_))
    }
    /// Flight control of either mode: never expired on its own, never released or renewed by a caller.
    fn is_flight(self) -> bool {
        matches!(self, Resource::FlightControl(_) | Resource::ShipFlight(_))
    }
}

/// WP-F9 §4.1: the bits of a ship resource id below its handle.
pub const INDEX_BITS: u32 = 24;
/// A row's index is below 2²⁴.
pub const INDEX_LIMIT: u32 = 1 << INDEX_BITS;
/// The greatest handle, 2⁴⁰ − 1: the allocation that would pass it is refused (`Refusal::Full`).
pub const HANDLE_MAX: u64 = (1 << 40) - 1;
/// Live handles per registrar (WP-F9 §4.7, Declared).
pub const HANDLES_MAX: usize = 65_536;
/// Registered ship resource rows per registrar (WP-F9 §4.7, Declared).
pub const ROWS_MAX: usize = 65_536;
/// Rows per registration: a per-call shape limit (WP-F9 §7.1, Declared).
pub const ROWS_PER_REGISTRATION: usize = 256;

/// The id of row `index` under handle `h`: a bijection for `h ≤ HANDLE_MAX`, `index < INDEX_LIMIT`.
pub fn ship_resource(h: u64, index: u32) -> u64 {
    (h << INDEX_BITS) | u64::from(index)
}

#[derive(Clone, Copy, Debug, Eq, PartialEq, Ord, PartialOrd)]
pub enum ShipKind {
    Seat,
    Door,
    Lift,
}

/// One registered ship resource (WP-F9 §4.1): a seat's index is its `local` pose index, a door's or lift's its ordinal
/// on the prepared actor; `pilot` only for seats.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Row {
    pub kind: ShipKind,
    pub index: u32,
    pub pilot: bool,
}

/// Why a registration was refused: a broken shape or state (`Invalid`) or a registrar capacity (`Full`).
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Refusal {
    Invalid,
    Full,
}

/// A registered incarnation: its owner's attachment serial and its exact rows, sorted by `(kind, index)`.
#[derive(Clone, Debug)]
struct Handle {
    attachment: u64,
    ship: u64,
    generation: u64,
    rows: Box<[Row]>,
}
impl Handle {
    fn row(&self, kind: ShipKind, index: u32) -> Option<Row> {
        self.rows
            .binary_search_by(|r| (r.kind, r.index).cmp(&(kind, index)))
            .ok()
            .map(|i| self.rows[i])
    }
}

/// An actor's attachment (WP-F9 §4.3): a serial minted at attach, never reused within the registrar, and its mode.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Attachment {
    pub serial: u64,
    pub strict: bool,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Action {
    Claim,
    Release,
    /// Install a fenced actuator value, or a walking sample in frame-local mm.
    Use(i64),
    /// The holder extends its lease by one TTL from the sealed tick under its current fence (N5b). The epoch is
    /// unchanged. A pilot seat renews its flight-control lease with it.
    Renew,
    /// One atomic fenced write of an unheld resource's value (N5b: a door's target): granted only at the current
    /// epoch, which it advances, so a stale writer loses.
    Set(i64),
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Request {
    pub actor: u64,
    pub id: u64,
    pub target: Resource,
    pub epoch: u64,
    pub action: Action,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct FlightFence {
    pub ship: u64,
    pub epoch: u64,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Terminal {
    /// Pilot claims return both fences in the original immutable outcome.
    pub flight: Option<FlightFence>,
    pub granted: bool,
    pub epoch: u64,
    pub tick: u64,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Seat {
    pub ship: u64,
    pub pilot: bool,
}

#[derive(Clone, Copy, Default, Debug, Eq, PartialEq)]
pub struct Lease {
    pub holder: u64,
    pub epoch: u64,
    pub expires: u64,
    pub value: i64,
}

impl Lease {
    // Reserve an epoch for release/expiry before issuing a live fence.
    fn available(self) -> bool {
        self.holder == 0 && self.epoch < u64::MAX - 1
    }

    fn acquire(&mut self, actor: u64, expires: u64) {
        self.holder = actor;
        self.expires = expires;
        self.epoch += 1;
    }

    fn release(&mut self) {
        self.holder = 0;
        self.expires = 0;
        self.epoch += 1;
    }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Movement {
    Walking,
    Seated,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Pose {
    pub seat: u64,
    pub frame: u64,
    pub epoch: u64,
    pub x_mm: i64,
}

impl Default for Pose {
    fn default() -> Self {
        Self {
            seat: 0,
            frame: 0,
            epoch: 1,
            x_mm: 0,
        }
    }
}

impl Pose {
    pub fn mode(self) -> Movement {
        if self.seat == 0 {
            Movement::Walking
        } else {
            Movement::Seated
        }
    }

    fn install(&mut self, seat: u64, frame: u64) {
        self.seat = seat;
        self.frame = frame;
        self.epoch += 1;
        self.x_mm = 0; // New frame origin in the synthetic seat fixture.
    }
}

/// WP-F9 §4.7: what F9's structures hold, for the accounting and the memory tests.
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct IncarnationCounts {
    pub handles: usize,
    pub index: usize,
    pub rows: usize,
    pub ship_leases: usize,
}

pub struct Grants {
    tick: u64,
    seats: BTreeMap<u64, Seat>,
    leases: BTreeMap<Resource, Lease>,
    poses: BTreeMap<u64, Pose>,
    outcomes: BTreeMap<(u64, u64), Terminal>,
    attachments: BTreeMap<u64, Attachment>,
    serials: u64,
    // WP-F9's own structures (§4.7): entries for live handles only.
    handles: BTreeMap<u64, Handle>,
    index: BTreeMap<(u64, u64, u64), u64>,
    ship_leases: BTreeMap<Resource, Lease>,
    last_handle: u64,
    rows: usize,
}

impl Grants {
    pub fn new(seats: impl IntoIterator<Item = (u64, Seat)>) -> Option<Self> {
        let mut catalog = BTreeMap::new();
        for (id, seat) in seats {
            if id == 0 || seat.ship == 0 || catalog.insert(id, seat).is_some() {
                return None;
            }
        }
        Some(Self {
            tick: 0,
            seats: catalog,
            leases: BTreeMap::new(),
            poses: BTreeMap::new(),
            outcomes: BTreeMap::new(),
            attachments: BTreeMap::new(),
            serials: 0,
            handles: BTreeMap::new(),
            index: BTreeMap::new(),
            ship_leases: BTreeMap::new(),
            last_handle: 0,
            rows: 0,
        })
    }

    /// Add seat mappings after creation (N5b: a game instance registers a ship's seats as the ship is placed). The
    /// same mapping again is accepted. A zero id or ship, or another mapping for a known seat, refuses the batch.
    pub fn add_seats(&mut self, seats: impl IntoIterator<Item = (u64, Seat)>) -> bool {
        let mut added = BTreeMap::new();
        for (id, seat) in seats {
            if id == 0 || seat.ship == 0 {
                return false;
            }
            let known = self.seats.get(&id).or_else(|| added.get(&id));
            if known.is_some_and(|k| *k != seat) {
                return false;
            }
            added.insert(id, seat);
        }
        self.seats.extend(added);
        true
    }

    pub fn tick(&self) -> u64 {
        self.tick
    }
    pub fn lease(&self, target: Resource) -> Lease {
        self.map(target).get(&target).copied().unwrap_or_default()
    }
    pub fn pose(&self, actor: u64) -> Pose {
        self.poses.get(&actor).copied().unwrap_or_default()
    }
    pub fn outcome(&self, actor: u64, id: u64) -> Option<Terminal> {
        self.outcomes.get(&(actor, id)).copied()
    }
    fn map(&self, target: Resource) -> &BTreeMap<Resource, Lease> {
        if target.is_ship() { &self.ship_leases } else { &self.leases }
    }
    fn map_mut(&mut self, target: Resource) -> &mut BTreeMap<Resource, Lease> {
        if target.is_ship() { &mut self.ship_leases } else { &mut self.leases }
    }
    fn occupied(&mut self, target: Resource) -> &mut Lease {
        self.map_mut(target).get_mut(&target).expect("occupied lease")
    }

    // --- Attachments (WP-F9 §4.3, §4.5) ---------------------------------------------------------------------------

    /// Attach `actor` with a new serial. A strict attach first releases every legacy `Seat` and `Lift` lease the actor
    /// holds through the release path (the legacy-to-strict switch); its other leases stay. `None` when the actor is
    /// attached already or the serials are exhausted.
    pub fn attach(&mut self, actor: u64, strict: bool) -> Option<Attachment> {
        if actor == 0 || self.attachments.contains_key(&actor) {
            return None;
        }
        let serial = self.serials.checked_add(1)?;
        self.serials = serial;
        if strict {
            let held: Vec<Resource> = self
                .leases
                .iter()
                .filter(|(t, l)| matches!(t, Resource::Seat(_) | Resource::Lift(_)) && l.holder == actor)
                .map(|(&t, _)| t)
                .collect();
            for target in held {
                self.release(target);
            }
        }
        let a = Attachment { serial, strict };
        self.attachments.insert(actor, a);
        Some(a)
    }
    /// Detach `actor`: a strict attachment's handles are all retired (§4.4 step 2 each), so its ship seats are free at
    /// once; shared leases keep N5a's rule.
    pub fn detach(&mut self, actor: u64) {
        let Some(a) = self.attachments.remove(&actor) else { return };
        let owned: Vec<u64> = self.handles.iter().filter(|(_, h)| h.attachment == a.serial).map(|(&h, _)| h).collect();
        for h in owned {
            self.remove_handle(h);
        }
    }
    pub fn attachment(&self, actor: u64) -> Option<Attachment> {
        self.attachments.get(&actor).copied()
    }
    pub fn strict(&self, actor: u64) -> bool {
        self.attachment(actor).is_some_and(|a| a.strict)
    }

    // --- Handles (WP-F9 §4.1, §4.4) --------------------------------------------------------------------------------

    /// Register ship incarnation `(ship, generation)` for `actor`'s strict attachment with exactly `rows`, atomically:
    /// on success the new handle, else nothing changes. The caller has checked that the incarnation is live in the
    /// actor's session.
    pub fn register(&mut self, actor: u64, ship: u64, generation: u64, rows: &[Row]) -> Result<u64, Refusal> {
        let a = self.attachment(actor).filter(|a| a.strict).ok_or(Refusal::Invalid)?;
        if ship == 0 || rows.len() > ROWS_PER_REGISTRATION {
            return Err(Refusal::Invalid);
        }
        let mut sorted: Vec<Row> = rows.to_vec();
        sorted.sort_by_key(|r| (r.kind, r.index));
        let shape_ok = sorted.iter().all(|r| r.index < INDEX_LIMIT && (r.kind == ShipKind::Seat || !r.pilot))
            && sorted.windows(2).all(|w| (w[0].kind, w[0].index) != (w[1].kind, w[1].index));
        if !shape_ok || self.index.contains_key(&(a.serial, ship, generation)) {
            return Err(Refusal::Invalid);
        }
        if self.last_handle >= HANDLE_MAX || self.handles.len() >= HANDLES_MAX || self.rows + sorted.len() > ROWS_MAX {
            return Err(Refusal::Full);
        }
        self.last_handle += 1;
        let h = self.last_handle;
        self.rows += sorted.len();
        self.handles.insert(h, Handle { attachment: a.serial, ship, generation, rows: sorted.into_boxed_slice() });
        self.index.insert((a.serial, ship, generation), h);
        Ok(h)
    }
    /// The handle `actor`'s attachment registered for `(ship, generation)`, if any.
    pub fn handle_of(&self, actor: u64, ship: u64, generation: u64) -> Option<u64> {
        let a = self.attachment(actor)?;
        self.index.get(&(a.serial, ship, generation)).copied()
    }
    /// Retire the handle `actor`'s attachment registered for `(ship, generation)` (§4.4): absent is a no-op
    /// (`Ok(None)`); present while the caller reports the incarnation `live` is `Err(Invalid)`, nothing touched; else
    /// every lease held under it is released through the release path, then the handle, its index entry, its rows and
    /// every lease row under it are removed (`Ok(Some(h))`).
    pub fn retire(&mut self, actor: u64, ship: u64, generation: u64, live: bool) -> Result<Option<u64>, Refusal> {
        let Some(h) = self.handle_of(actor, ship, generation) else { return Ok(None) };
        if live {
            return Err(Refusal::Invalid);
        }
        self.remove_handle(h);
        Ok(Some(h))
    }
    fn remove_handle(&mut self, h: u64) {
        let rows = self.handles[&h].rows.clone();
        for r in rows.iter() {
            let target = Resource::ship(r.kind, h, r.index);
            if self.lease(target).holder != 0 {
                self.release(target);
            }
        }
        for r in rows.iter() {
            self.ship_leases.remove(&Resource::ship(r.kind, h, r.index));
        }
        self.ship_leases.remove(&Resource::ShipFlight(h));
        let handle = self.handles.remove(&h).expect("a live handle");
        self.index.remove(&(handle.attachment, handle.ship, handle.generation));
        self.rows -= handle.rows.len();
    }
    /// Whether `actor`'s own attachment owns `target`'s handle and has its exact row.
    fn owns_row(&self, actor: u64, target: Resource) -> bool {
        let (Some(a), Some((h, kind, index))) = (self.attachment(actor), target.ship_row()) else { return false };
        self.handles.get(&h).is_some_and(|handle| handle.attachment == a.serial && handle.row(kind, index).is_some())
    }
    /// The ship and generation a live handle names.
    pub fn handle_ship(&self, h: u64) -> Option<(u64, u64)> {
        self.handles.get(&h).map(|handle| (handle.ship, handle.generation))
    }
    /// What F9's structures hold now (§4.7).
    pub fn incarnation_counts(&self) -> IncarnationCounts {
        IncarnationCounts {
            handles: self.handles.len(),
            index: self.index.len(),
            rows: self.rows,
            ship_leases: self.ship_leases.len(),
        }
    }
    /// A derived upper bound of the bytes F9's structures hold for their current entries (§4.7): each `BTreeMap` at
    /// most `⌈n / 5⌉ + ⌈n / 25⌉ + 1` nodes (every node but the root holds at least five entries), each no larger than
    /// an internal node (eleven keys and values, twelve edges, a parent pointer and two `u16`s), and each handle's
    /// boxed row slice exactly `rows × size_of::<Row>()`.
    pub fn incarnation_bytes_bound(&self) -> usize {
        Self::bytes_bound_for(self.incarnation_counts())
    }
    /// The derived bound for structures holding `c`'s entries.
    pub fn bytes_bound_for(c: IncarnationCounts) -> usize {
        btree_bound::<u64, Handle>(c.handles)
            + btree_bound::<(u64, u64, u64), u64>(c.index)
            + btree_bound::<Resource, Lease>(c.ship_leases)
            + c.rows * size_of::<Row>()
    }
    /// The last allocated handle.
    pub fn last_handle(&self) -> u64 {
        self.last_handle
    }
    /// Test support (WP-F9 §9): place the handle counter, so that the next allocations reach 2⁴⁰ − 1.
    #[doc(hidden)]
    pub fn force_last_handle(&mut self, h: u64) {
        self.last_handle = h;
    }

    pub fn advance(&mut self, tick: u64) {
        if tick <= self.tick {
            return;
        }
        self.tick = tick;
        let expired: Vec<_> = self
            .leases
            .iter()
            .chain(&self.ship_leases)
            .filter_map(|(&target, lease)| {
                (lease.holder != 0 && lease.expires <= tick && !target.is_flight()).then_some(target)
            })
            .collect();
        for target in expired {
            self.release(target);
        }
    }

    fn release(&mut self, target: Resource) {
        let lease = self.occupied(target);
        let actor = lease.holder;
        lease.release();
        if let Some((h, ShipKind::Seat, index)) = target.ship_row() {
            self.poses.get_mut(&actor).expect("seated actor").install(0, 0);
            let pilot = self.handles[&h].row(ShipKind::Seat, index).expect("a held row is registered").pilot;
            if pilot {
                let flight = self.occupied(Resource::ShipFlight(h));
                flight.release();
                flight.value = 0;
            }
        }
        if let Resource::Seat(id) = target {
            self.poses
                .get_mut(&actor)
                .expect("seated actor")
                .install(0, 0);
            let seat = self.seats[&id];
            if seat.pilot {
                let flight = self
                    .leases
                    .get_mut(&Resource::FlightControl(seat.ship))
                    .expect("pilot lease");
                flight.release();
                flight.value = 0;
            }
        }
    }

    fn claim(&mut self, actor: u64, target: Resource) -> bool {
        let Some(expires) = self.tick.checked_add(TTL_TICKS) else {
            return false;
        };
        if !self.lease(target).available() {
            return false;
        }
        match target {
            Resource::ShipSeat(id) => {
                let (h, _, index) = target.ship_row().expect("a ship seat");
                let handle = &self.handles[&h];
                let (pilot, ship) = (handle.row(ShipKind::Seat, index).expect("checked in apply").pilot, handle.ship);
                let pose = self.pose(actor);
                let flight = Resource::ShipFlight(h);
                if pose.seat != 0 || pose.epoch >= u64::MAX - 1 || (pilot && !self.lease(flight).available()) {
                    return false;
                }
                if pilot {
                    self.ship_leases.entry(flight).or_default().acquire(actor, expires);
                }
                self.poses.entry(actor).or_default().install(id, ship);
            }
            Resource::ShipDoor(_) | Resource::ShipLift(_) => {}
            Resource::Seat(id) => {
                let Some(&seat) = self.seats.get(&id) else {
                    return false;
                };
                let pose = self.pose(actor);
                let flight = Resource::FlightControl(seat.ship);
                if pose.seat != 0
                    || pose.epoch >= u64::MAX - 1
                    || (seat.pilot && !self.lease(flight).available())
                {
                    return false;
                }
                if seat.pilot {
                    self.leases
                        .entry(flight)
                        .or_default()
                        .acquire(actor, expires);
                }
                self.poses.entry(actor).or_default().install(id, seat.ship);
            }
            Resource::Door(id) | Resource::Pad(id) | Resource::Garage(id) | Resource::Lift(id)
                if id != 0 => {}
            _ => return false,
        }
        self.map_mut(target).entry(target).or_default().acquire(actor, expires);
        true
    }

    fn renew(&mut self, target: Resource) -> bool {
        let Some(expires) = self.tick.checked_add(TTL_TICKS) else {
            return false;
        };
        self.occupied(target).expires = expires;
        if let Some((h, ShipKind::Seat, index)) = target.ship_row()
            && self.handles[&h].row(ShipKind::Seat, index).expect("a held row is registered").pilot
        {
            self.occupied(Resource::ShipFlight(h)).expires = expires;
        }
        if let Resource::Seat(id) = target
            && self.seats[&id].pilot
        {
            let ship = self.seats[&id].ship;
            self.leases
                .get_mut(&Resource::FlightControl(ship))
                .expect("pilot lease")
                .expires = expires;
        }
        true
    }

    fn set(&mut self, target: Resource, value: i64) -> bool {
        let (Resource::Door(id)
        | Resource::Pad(id)
        | Resource::Garage(id)
        | Resource::Lift(id)
        | Resource::ShipDoor(id)
        | Resource::ShipLift(id)) = target
        else {
            return false;
        };
        if id == 0 || !self.lease(target).available() {
            return false;
        }
        let lease = self.map_mut(target).entry(target).or_default();
        lease.epoch += 1;
        lease.value = value;
        true
    }

    pub fn epoch(&self, target: Resource) -> u64 {
        match target {
            Resource::Pose(actor) => self.pose(actor).epoch,
            _ => self.lease(target).epoch,
        }
    }

    fn apply(&mut self, r: Request) -> bool {
        if r.actor == 0 || r.id == 0 || r.epoch != self.epoch(r.target) {
            return false;
        }
        // WP-F9 §4.1, §4.3: a ship resource exists only as the exact registered row of a handle the caller's own
        // attachment owns, checked here at decision time; nothing else allocates a ship lease row. ShipFlight is
        // internal and never a request's target.
        if r.target.is_ship() && !self.owns_row(r.actor, r.target) {
            return false;
        }
        if let Resource::Pose(actor) = r.target {
            if let Action::Use(x) = r.action
                && actor == r.actor
                && self.pose(actor).mode() == Movement::Walking
            {
                self.poses.entry(actor).or_default().x_mm = x;
                return true;
            }
            return false;
        }
        match r.action {
            Action::Claim => self.claim(r.actor, r.target),
            Action::Set(value) => self.set(r.target, value),
            _ if self.lease(r.target).holder != r.actor => false,
            Action::Release if !r.target.is_flight() => {
                self.release(r.target);
                true
            }
            Action::Renew if !r.target.is_flight() => self.renew(r.target),
            Action::Use(value) => {
                self.occupied(r.target).value = value;
                true
            }
            _ => false,
        }
    }

    pub fn decide(&mut self, request: Request) -> Terminal {
        if let Some(original) = self.outcome(request.actor, request.id) {
            return original;
        }
        let granted = self.apply(request);
        self.record(request, granted)
    }

    /// Seal an admitted request whose session stopped before delivery.
    pub fn cancel(&mut self, request: Request) -> Terminal {
        self.record(request, false)
    }

    fn record(&mut self, request: Request, granted: bool) -> Terminal {
        let flight = match (granted, request.action, request.target) {
            (true, Action::Claim, Resource::ShipSeat(_)) => {
                let (h, _, index) = request.target.ship_row().expect("a ship seat");
                let handle = &self.handles[&h];
                handle.row(ShipKind::Seat, index).expect("granted on a row").pilot.then(|| FlightFence {
                    ship: handle.ship,
                    epoch: self.lease(Resource::ShipFlight(h)).epoch,
                })
            }
            (true, Action::Claim, Resource::Seat(id)) if self.seats[&id].pilot => {
                let ship = self.seats[&id].ship;
                Some(FlightFence {
                    ship,
                    epoch: self.lease(Resource::FlightControl(ship)).epoch,
                })
            }
            _ => None,
        };
        let result = Terminal {
            granted,
            flight,
            epoch: self.epoch(request.target),
            tick: self.tick,
        };
        *self
            .outcomes
            .entry((request.actor, request.id))
            .or_insert(result)
    }
}

/// A conservative byte bound for a `BTreeMap<K, V>` of `n` entries (see `Grants::incarnation_bytes_bound`).
pub fn btree_bound<K, V>(n: usize) -> usize {
    if n == 0 {
        return 0;
    }
    let align = |x: usize| x.div_ceil(8) * 8;
    let leaf = align(8 + 11 * size_of::<K>() + 11 * size_of::<V>() + 4);
    let internal = leaf + 12 * size_of::<usize>();
    (n.div_ceil(5) + n.div_ceil(25) + 1) * internal
}
