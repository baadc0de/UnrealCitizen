//! Strong, pessimistic leases. The caller supplies sealed ticks and ordered requests.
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

pub struct Grants {
    tick: u64,
    seats: BTreeMap<u64, Seat>,
    leases: BTreeMap<Resource, Lease>,
    poses: BTreeMap<u64, Pose>,
    outcomes: BTreeMap<(u64, u64), Terminal>,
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
        self.leases.get(&target).copied().unwrap_or_default()
    }
    pub fn pose(&self, actor: u64) -> Pose {
        self.poses.get(&actor).copied().unwrap_or_default()
    }
    pub fn outcome(&self, actor: u64, id: u64) -> Option<Terminal> {
        self.outcomes.get(&(actor, id)).copied()
    }

    pub fn advance(&mut self, tick: u64) {
        if tick <= self.tick {
            return;
        }
        self.tick = tick;
        let expired: Vec<_> = self
            .leases
            .iter()
            .filter_map(|(&target, lease)| {
                (lease.holder != 0
                    && lease.expires <= tick
                    && !matches!(target, Resource::FlightControl(_)))
                .then_some(target)
            })
            .collect();
        for target in expired {
            self.release(target);
        }
    }

    fn release(&mut self, target: Resource) {
        let lease = self.leases.get_mut(&target).expect("occupied lease");
        let actor = lease.holder;
        lease.release();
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
        self.leases
            .entry(target)
            .or_default()
            .acquire(actor, expires);
        true
    }

    fn renew(&mut self, target: Resource) -> bool {
        let Some(expires) = self.tick.checked_add(TTL_TICKS) else {
            return false;
        };
        self.leases
            .get_mut(&target)
            .expect("occupied lease")
            .expires = expires;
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
        let (Resource::Door(id) | Resource::Pad(id) | Resource::Garage(id) | Resource::Lift(id)) =
            target
        else {
            return false;
        };
        if id == 0 || !self.lease(target).available() {
            return false;
        }
        let lease = self.leases.entry(target).or_default();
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
            Action::Release if !matches!(r.target, Resource::FlightControl(_)) => {
                self.release(r.target);
                true
            }
            Action::Renew if !matches!(r.target, Resource::FlightControl(_)) => {
                self.renew(r.target)
            }
            Action::Use(value) => {
                self.leases
                    .get_mut(&r.target)
                    .expect("occupied lease")
                    .value = value;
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
