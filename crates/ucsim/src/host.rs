//! Serialized command admission, canonical stepping and immutable publication history (WP-F1 §2–3). Admission checks
//! shape, lanes and timing only; the world checks every precondition when the command executes. WP-F4: the host is
//! generic over the flight model (production is the reference model), publishes the motion and actuation arrays, and
//! applies the registrar's pilot transitions itself as system commands: in the one admission-ordered queue (so stage 1
//! keeps log order against caller commands), outside the caller capacity (so a full caller queue never starves a
//! revocation), one per ship, with no lane and no receipt.
//! WP-F6: `UC_QUANTUM` orders, the quantum events after the tick's command events, the `UcQuantum` array, tagged refusal
//! receipts, and the counter exhaustion policy (`Host::preflight`): a call that could exhaust a counter is refused before
//! any mutation.
use crate::records::*;
use std::{
    collections::{BTreeMap, VecDeque},
    sync::Arc,
};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, Create, Fence, FlightModel, FrameKind, Incarnation, Kind, Op, Outcome, Reference, World,
    flight::{Demand, Mode, Quat},
    limits, position,
};

#[derive(Clone)]
pub(crate) struct Publication {
    pub header: UcPublication,
    pub frames: Vec<UcFrame>,
    pub entities: Vec<UcEntityView>,
    pub receipts: Vec<UcReceipt>,
    pub events: Vec<UcEvent>,
    pub tombstones: Vec<UcTombstone>,
    pub motions: Vec<UcMotion>,
    pub actuations: Vec<UcActuation>,
    pub quantums: Vec<UcQuantum>,
}
impl Publication {
    pub fn byte_len(&self) -> u32 {
        (size_of::<UcPublication>()
            + self.frames.len() * size_of::<UcFrame>()
            + self.entities.len() * size_of::<UcEntityView>()
            + self.receipts.len() * size_of::<UcReceipt>()
            + self.events.len() * size_of::<UcEvent>()
            + self.tombstones.len() * size_of::<UcTombstone>()
            + self.motions.len() * size_of::<UcMotion>()
            + self.actuations.len() * size_of::<UcActuation>()
            + self.quantums.len() * size_of::<UcQuantum>()) as u32
    }
}

/// A lane's duplicate marks and its latest terminal receipt (`uc_lane_receipt`).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub(crate) struct Lane {
    pub seq: u64,
    pub request: u64,
    pub receipt: Option<UcReceipt>,
}

pub(crate) struct Host<M: FlightModel = Reference> {
    pub config: UcConfig,
    pub world: World<M>,
    pub tick: u64,
    pub watermark: u64,
    pub pending: Vec<UcCommand>,
    pub lanes: BTreeMap<u64, Lane>,
    pub cursor: UcCursor,
    history: VecDeque<Arc<Publication>>,
    /// How many of `pending` are system commands (outside the caller capacity).
    system: usize,
    /// Per ship id, the registrar's FlightControl epoch read at the tick its last incarnation was destroyed: a later
    /// incarnation adopts only newer transitions, never the lease its predecessor held (bound sessions).
    pub pilot_floor: BTreeMap<u64, u64>,
}

fn word(lo: u32, hi: u32) -> u64 {
    u64::from(lo) | (u64::from(hi) << 32)
}

/// Whether the payload is well formed for its kind: known enum values, every unused byte and reserved field zero.
fn payload_ok(c: &UcCommand) -> bool {
    let w = c.payload.words();
    let zero_from = |n: usize| w[n..].iter().all(|&x| x == 0);
    match c.header.kind {
        UC_THRUST => zero_from(3),
        UC_CREATE => {
            let kind = w[0] as u32;
            (kind == UC_KIND_SHIP || kind == UC_KIND_BODY) && w[1] >> 32 == 0 && zero_from(10)
        }
        UC_PILOT => zero_from(2),
        UC_DEMAND => demand(c).is_some(),
        UC_DESTROY => zero_from(0),
        UC_REFRAME => w[0] >> 32 == 0 && zero_from(1),
        UC_CLAIM | UC_RELEASE => w[0] != 0 && zero_from(2),
        UC_QUANTUM => quantum(c).is_some(),
        _ => false,
    }
}

/// A demand payload's values, when they are in range: a non-zero pilot, a known mode, ppm within ±10⁶ (linear in
/// v-units in precision mode), a hold of 1 to 600 ticks, and every other byte zero.
fn demand(c: &UcCommand) -> Option<(u64, u64, Demand, u32)> {
    let w = c.payload.words();
    let lo = |x: u64| x as u32;
    let hi = |x: u64| (x >> 32) as u32;
    let mode = Mode::from_code(hi(w[6]))?;
    let hold = lo(w[7]);
    let d = Demand {
        linear: [w[2] as i64, w[3] as i64, w[4] as i64],
        angular: [lo(w[5]) as i32, hi(w[5]) as i32, lo(w[6]) as i32],
        mode,
    };
    let ok = w[0] != 0
        && d.valid()
        && (1..=UC_HOLD_MAX).contains(&hold)
        && hi(w[7]) == 0
        && w[8..].iter().all(|&x| x == 0);
    ok.then_some((w[0], w[1], d, hold))
}

/// A quantum order's values, when they are well formed (WP-F6 §4.2): a non-zero pilot, an action 1 to 6, a destination
/// only with Target, and every other byte zero.
fn quantum(c: &UcCommand) -> Option<(u64, u64, uc_rules::quantum::Action, u32)> {
    let w = c.payload.words();
    let (action, destination) = (w[2] as u32, (w[2] >> 32) as u32);
    let action = uc_rules::quantum::Action::from_code(action)?;
    let ok = w[0] != 0
        && (destination == 0 || action == uc_rules::quantum::Action::Target)
        && w[3..].iter().all(|&x| x == 0);
    ok.then_some((w[0], w[1], action, destination))
}

/// The command as the rules see it. Only called on admitted commands.
pub(crate) fn op(c: &UcCommand) -> Op {
    let h = c.header;
    let w = c.payload.words();
    let fence = Fence {
        entity: PersistId(h.entity),
        generation: h.generation,
        frame: h.frame,
        membership: h.frame_epoch,
    };
    let triple = |at: usize| [w[at] as i64, w[at + 1] as i64, w[at + 2] as i64];
    let ship = Incarnation {
        entity: PersistId(h.entity),
        generation: h.generation,
    };
    match h.kind {
        UC_THRUST => Op::Thrust(fence, triple(0)),
        UC_CREATE => Op::Create(Create {
            id: (h.entity != 0).then_some(PersistId(h.entity)),
            kind: if w[0] as u32 == UC_KIND_SHIP {
                Kind::Ship
            } else {
                Kind::Body
            },
            frame: (w[0] >> 32) as u32,
            content: w[1] as u32,
            pos_mm: triple(2),
            vel_mm_s: triple(5),
            orientation: [w[8] as u32 as i32, (w[8] >> 32) as u32 as i32, w[9] as u32 as i32, (w[9] >> 32) as u32 as i32],
        }),
        UC_PILOT => Op::Pilot {
            ship,
            actor: w[0],
            epoch: w[1],
        },
        UC_DEMAND => {
            let (pilot, epoch, demand, hold) = demand(c).expect("admitted demands are well formed");
            Op::Demand {
                ship,
                pilot,
                epoch,
                demand,
                hold,
            }
        }
        UC_QUANTUM => {
            let (pilot, epoch, action, destination) = quantum(c).expect("admitted orders are well formed");
            Op::Quantum { ship, pilot, epoch, action, destination }
        }
        UC_DESTROY => Op::Destroy(fence),
        UC_REFRAME => Op::Reframe(fence, w[0] as u32),
        UC_CLAIM => Op::Claim {
            claimant: fence,
            ship: PersistId(w[0]),
            ship_generation: w[1],
        },
        UC_RELEASE => Op::Release {
            claimant: fence,
            ship: PersistId(w[0]),
            ship_generation: w[1],
        },
        _ => unreachable!("only admitted commands reach execution"),
    }
}

fn code(o: &Outcome) -> u32 {
    match o.code {
        Code::Applied => UC_APPLIED,
        Code::Granted => UC_GRANTED,
        Code::Released => UC_RELEASED,
        Code::Denied => UC_DENIED,
        Code::Stale => UC_STALE,
    }
}

/// A system command: the host's own registrar pilot transition (sequence and request zero, never admissible from a
/// caller).
pub(crate) fn is_system(c: &UcCommand) -> bool {
    c.header.kind == UC_PILOT && c.header.source_seq == 0 && c.header.request_id == 0
}

impl<M: FlightModel> Host<M> {
    /// A host over `content`; `UC_INCOMPATIBLE` when the flight model refuses it (parameter bounds).
    pub fn new(config: UcConfig, content: Arc<Content>, epoch: u64) -> Result<Self, u32> {
        let world = World::new(content, UniverseSeed(config.seed)).map_err(|_| UC_INCOMPATIBLE)?;
        Ok(Self::with_world(config, world, epoch))
    }
    pub fn with_world(config: UcConfig, world: World<M>, epoch: u64) -> Self {
        let mut host = Self::unpublished(config, world, epoch);
        host.publish(0, vec![], vec![], vec![]).expect("a fresh host publishes");
        host
    }
    /// A host at tick 0 with no publication yet: a restore sets its state, then publishes once at the restored tick
    /// (code review r5: a tick-0 publication would evaluate a label no step reads).
    pub(crate) fn unpublished(config: UcConfig, world: World<M>, epoch: u64) -> Self {
        Self {
            world,
            config,
            tick: 0,
            watermark: 0,
            pending: Vec::new(),
            lanes: BTreeMap::new(),
            cursor: UcCursor {
                epoch,
                revision: 1,
                ..Default::default()
            },
            history: VecDeque::new(),
            system: 0,
            pilot_floor: BTreeMap::new(),
        }
    }
    pub fn latest(&self) -> &Arc<Publication> {
        self.history.back().unwrap()
    }
    pub fn read(&self, cursor: UcCursor) -> Result<(u32, Arc<Publication>), u32> {
        if cursor.epoch == 0 && cursor.revision == 0 && cursor.serial == 0 {
            return Ok((UC_OK, self.latest().clone()));
        }
        if cursor == self.cursor {
            return Err(UC_NO_DATA);
        }
        if cursor.epoch == self.cursor.epoch
            && cursor.revision == self.cursor.revision
            && let Some(p) = self
                .history
                .iter()
                .find(|p| cursor.serial.checked_add(1) == Some(p.header.cursor.serial))
        {
            return Ok((UC_OK, p.clone()));
        }
        Ok((UC_RESYNC, self.latest().clone()))
    }
    pub fn admit(&mut self, mut command: UcCommand, now: u64) -> UcAdmission {
        let mut code = admission_code(&command, self.tick, &self.lanes, self.pending.len() - self.system);
        if code == UC_ACCEPTED && !trusted_ok(&command, &self.config) {
            code = UC_BAD_COMMAND;
        }
        if code == UC_ACCEPTED && self.config.mode == UC_LIVE && command.header.kind == UC_THRUST {
            if command.header.sample_ns == 0 {
                command.header.sample_ns = now;
            }
            if expired(command.header.sample_ns, now) {
                code = UC_STALE;
            }
        }
        if code == UC_ACCEPTED {
            let lane = self.lanes.entry(command.header.entity).or_default();
            lane.seq = command.header.source_seq;
            lane.request = command.header.request_id;
            self.pending.push(command);
        }
        UcAdmission {
            entity: command.header.entity,
            request_id: command.header.request_id,
            tick: self.tick,
            admitted_ns: now,
            code,
            ..Default::default()
        }
    }
    /// Queue a registrar pilot transition for the next tick (WP-F4 §3 "Trusted input"): `(actor or zero, epoch)` for
    /// ship `entity`'s incarnation `generation`, after every command admitted so far. One per ship: a newer one
    /// replaces a queued older one and takes its own place in the order.
    pub fn submit_pilot(&mut self, entity: u64, generation: u64, actor: u64, epoch: u64) {
        if let Some(i) = self.pending.iter().position(|c| is_system(c) && c.header.entity == entity) {
            if self.pending[i].payload.words()[1] >= epoch {
                return;
            }
            self.pending.remove(i);
            self.system -= 1;
        }
        let mut c = UcCommand::new(UC_PILOT, entity);
        c.header.generation = generation;
        // At the last tick there is no next one (WP-F6 §8.1, the counter exhaustion policy): nothing is queued.
        let Some(next) = self.tick.checked_add(1) else { return };
        c.header.target_tick = next;
        // A field assignment keeps the zeroed tail `UcCommand::new` wrote: every payload word stays initialised.
        c.payload.pilot = UcPilot {
            actor,
            flight_epoch: epoch,
        };
        self.pending.push(c);
        self.system += 1;
    }
    /// The counter exhaustion policy (WP-F6 §8.1): whether a call that advances the session by `n` ticks can complete
    /// without exhausting the tick, the event watermark (at `UC_EVENTS_PER_TICK_MAX` a tick), the publication serial (one
    /// kept in reserve for `uc_stop`'s cancellation) or a bound session's registrar final tick `origin + tick`; checked in
    /// `u128` for the whole call, before any mutation. A refusal is `UC_INVALID`; the caller makes the session terminal.
    pub fn preflight(&self, n: u64, origin: Option<u64>) -> Result<(), u32> {
        let (n, max) = (u128::from(n), u128::from(u64::MAX));
        let ok = u128::from(self.tick) + n <= max
            && u128::from(self.watermark) + n * u128::from(UC_EVENTS_PER_TICK_MAX) <= max
            && u128::from(self.cursor.serial) + n < max
            && origin.is_none_or(|o| u128::from(o) + u128::from(self.tick) + n <= max);
        if ok { Ok(()) } else { Err(UC_INVALID) }
    }
    pub fn step(&mut self, now: u64) -> Result<(), u32> {
        let tick = self.tick.checked_add(1).ok_or(UC_INVALID)?;
        let (due, later) = std::mem::take(&mut self.pending)
            .into_iter()
            .partition::<Vec<_>, _>(|command| command.header.target_tick == tick);
        self.pending = later;
        self.system = self.pending.iter().filter(|c| is_system(c)).count();
        let mut receipts = Vec::new();
        let mut events = Vec::new();
        let mut tombstones = Vec::new();
        // WP-F6 §8.1: the quantum events follow the tick's command events, in emission order.
        let mut quantum = Vec::new();
        // Stage 1: every command in admission (log) order, against the state the previous one left. A system command (a
        // registrar pilot transition) emits its event but has no lane and no receipt.
        for command in due {
            let h = command.header;
            if self.config.mode == UC_LIVE && h.kind == UC_THRUST && expired(h.sample_ns, now) {
                // Expired before execution: still the subject's generation at execution, like any non-create receipt.
                let generation = u64::from(self.world.generation_of(PersistId(h.entity)));
                receipts.push(self.receipt(h.entity, h.request_id, tick, UC_STALE, generation, 0));
                continue;
            }
            let outcome = self.world.apply(&op(&command), Tick(tick));
            let code = code(&outcome);
            if !is_system(&command) {
                receipts.push(self.receipt(
                    h.entity,
                    h.request_id,
                    tick,
                    code,
                    u64::from(outcome.generation),
                    outcome.result,
                ));
            }
            events.push(UcEvent {
                code,
                seq: events.len() as u32,
                entity: outcome.entity.0,
                generation: u64::from(outcome.generation),
                authority_epoch: 1,
                tick,
                // A system command has no submitting actor (its request id is zero too).
                actor: if is_system(&command) { 0 } else { h.entity },
                request_id: h.request_id,
                ..Default::default()
            });
            quantum.extend(outcome.events.iter());
            if let Some((id, generation)) = outcome.destroyed {
                tombstones.push(UcTombstone {
                    entity: id.0,
                    generation: u64::from(generation),
                    tick,
                    ..Default::default()
                });
            }
        }
        // Stages 2–6.
        quantum.extend(self.world.advance(Tick(tick)));
        for q in quantum {
            events.push(UcEvent {
                code: q.code as u32,
                seq: events.len() as u32,
                entity: q.entity.0,
                generation: u64::from(q.generation),
                authority_epoch: 1,
                tick,
                ..Default::default()
            });
        }
        self.tick = tick;
        self.publish(now, receipts, events, tombstones)
    }
    /// A terminal receipt, also kept as its lane's latest.
    fn receipt(&mut self, lane: u64, request_id: u64, tick: u64, code: u32, generation: u64, result: u64) -> UcReceipt {
        let receipt = UcReceipt {
            lane,
            request_id,
            tick,
            code,
            generation,
            result,
            ..Default::default()
        };
        self.lanes.entry(lane).or_default().receipt = Some(receipt);
        receipt
    }
    pub fn cancel(&mut self, now: u64) {
        if self.pending.is_empty() {
            return;
        }
        let tick = self.tick;
        self.system = 0;
        let receipts: Vec<UcReceipt> = std::mem::take(&mut self.pending)
            .into_iter()
            .filter(|c| !is_system(c))
            .map(|c| self.receipt(c.header.entity, c.header.request_id, tick, UC_CANCELLED, 0, 0))
            .collect();
        // Dropped system commands need no receipt: publish only when a caller's command was cancelled.
        if !receipts.is_empty() {
            // One publication is kept in reserve for this one (the counter exhaustion policy): it cannot fail.
            let _ = self.publish(now, receipts, vec![], vec![]);
        }
    }
    pub fn reset_history(&mut self, previous: UcCursor, now: u64) -> Result<(), u32> {
        self.cursor = UcCursor {
            epoch: previous.epoch,
            revision: previous.revision.checked_add(1).ok_or(UC_INVALID)?,
            ..Default::default()
        };
        self.history.clear();
        self.publish(now, vec![], vec![], vec![])
    }
    /// Publish the state at `self.tick`. The serial and the watermark are checked (WP-F6 §8.1): the counter exhaustion
    /// policy's preflight makes a failure unreachable from a step; a failure changes nothing.
    fn publish(
        &mut self,
        now: u64,
        receipts: Vec<UcReceipt>,
        events: Vec<UcEvent>,
        tombstones: Vec<UcTombstone>,
    ) -> Result<(), u32> {
        #[cfg(test)]
        crate::fpmode::probe::record();
        let serial = self.cursor.serial.checked_add(1).ok_or(UC_INVALID)?;
        let watermark = self.watermark.checked_add(events.len() as u64).ok_or(UC_INVALID)?;
        self.cursor.serial = serial;
        self.watermark = watermark;
        let world = &self.world;
        // The published label is the simulation's current one: pinned once, so the frames below share one evaluation
        // per spinning body and the next step reuses it (WP-F5 row F5-6; code review r5).
        world.pin_label(self.tick);
        let entities: Vec<UcEntityView> = world
            .entities()
            .iter()
            .map(|(id, e)| {
                let seat = e
                    .ship
                    .as_ref()
                    .map_or((0, 0), |s| (s.seat.id.0, u64::from(s.seat.generation)));
                UcEntityView {
                    kind: e.kind.code(),
                    frame: e.frame,
                    entity: id.0,
                    generation: u64::from(e.generation),
                    membership_epoch: e.membership,
                    authority_epoch: 1,
                    content: e.content,
                    pos_mm: position::mm(e.pos),
                    sub_mm: position::sub_mm(e.pos),
                    vel_mm_s: position::velocity_mm_s(e.vel),
                    orientation: e.orientation.0,
                    angular_velocity: e
                        .angular
                        .map(|w| uc_rules::flight::num::div_half_away(i128::from(w), 60) as i64),
                    seat_holder: seat.0,
                    seat_holder_generation: seat.1,
                    sample_tick: self.tick,
                    ..Default::default()
                }
            })
            .collect();
        let frames: Vec<UcFrame> = world
            .registry()
            .frames
            .iter()
            .map(|(&id, f)| {
                let (owner, translation, orientation) = match f.kind {
                    FrameKind::Root => (0, [0; 3], Quat::IDENTITY),
                    // A spinning body's orientation at the publication's tick, q(k): the one stage 6 used (WP-F5 §2.6).
                    FrameKind::Content { translation, orientation, .. } => {
                        (0, translation, world.content_orientation(id, self.tick).unwrap_or(orientation))
                    }
                    FrameKind::Ship { owner } => {
                        let e = &world.entities()[&owner];
                        (owner.0, e.pos, e.orientation)
                    }
                };
                UcFrame {
                    frame: id,
                    parent: f.parent,
                    kind: f.kind.code(),
                    owner,
                    epoch: f.epoch,
                    pos_mm: position::mm(translation),
                    sub_mm: position::sub_mm(translation),
                    orientation: orientation.0,
                    ..Default::default()
                }
            })
            .collect();
        let motions: Vec<UcMotion> = world
            .entities()
            .iter()
            .map(|(id, e)| UcMotion {
                entity: id.0,
                generation: u64::from(e.generation),
                s_um3600: position::remainder(e.pos),
                vel_v: e.vel,
                ang_w: e.angular,
                ..Default::default()
            })
            .collect();
        let actuations: Vec<UcActuation> = world
            .entities()
            .iter()
            .filter_map(|(id, e)| {
                let s = e.ship.as_ref()?;
                Some(UcActuation {
                    entity: id.0,
                    generation: u64::from(e.generation),
                    mode: s.actuation.mode,
                    demanded: s.actuation.demanded,
                    applied: s.actuation.applied,
                    pilot: s.pilot.holder,
                    ..Default::default()
                })
            })
            .collect();
        let quantums: Vec<UcQuantum> = world
            .entities()
            .iter()
            .filter_map(|(id, e)| {
                let v = world.quantum_view(e)?;
                Some(UcQuantum {
                    entity: id.0,
                    generation: u64::from(e.generation),
                    state: v.state,
                    phase: v.phase,
                    destination: v.destination,
                    flags: v.flags,
                    spool: v.spool,
                    spool_ticks: v.spool_ticks,
                    calibration_ppm: v.calibration_ppm,
                    route_frame: v.route_frame,
                    departure_tick: v.departure_tick,
                    arrival_tick: v.arrival_tick,
                    cooldown_end: v.cooldown_end,
                    travelled_mm: v.travelled_mm,
                    length_mm: v.length_mm,
                    speed_mm_s: v.speed_mm_s,
                    ..Default::default()
                })
            })
            .collect();
        let header = UcPublication {
            tick: self.tick,
            published_ns: now,
            cursor: self.cursor,
            event_watermark: self.watermark,
            frame_count: frames.len() as u32,
            entity_count: entities.len() as u32,
            receipt_count: receipts.len() as u32,
            event_count: events.len() as u32,
            tombstone_count: tombstones.len() as u32,
            motion_count: motions.len() as u32,
            actuation_count: actuations.len() as u32,
            quantum_count: quantums.len() as u32,
            state_hash: world.state_hash(),
            ..Default::default()
        };
        if self.history.len() == UC_HISTORY_CAPACITY as usize {
            self.history.pop_front();
        }
        self.history.push_back(Arc::new(Publication {
            header,
            frames,
            entities,
            receipts,
            events,
            tombstones,
            motions,
            actuations,
            quantums,
        }));
        Ok(())
    }
}

/// The trusted-input rules of a bound session (WP-F4 §3): callers never submit `UC_PILOT`, and a demand names the
/// session's own actor; its seats come from the registrar, so the world's test-seat commands are refused too. An
/// unbound session (offline, toy, corpus) accepts all of them from its caller.
pub(crate) fn trusted_ok(c: &UcCommand, config: &UcConfig) -> bool {
    if config.registrar == 0 {
        return true;
    }
    match c.header.kind {
        UC_PILOT | UC_CLAIM | UC_RELEASE => false,
        UC_DEMAND | UC_QUANTUM => c.payload.words()[0] == config.actor,
        _ => true,
    }
}

/// Admission (WP-F1 §2): shape, lanes and timing only. Shared with checkpoint validation.
pub(crate) fn admission_code(
    command: &UcCommand,
    sealed_tick: u64,
    lanes: &BTreeMap<u64, Lane>,
    pending: usize,
) -> u32 {
    let h = &command.header;
    let create = h.kind == UC_CREATE;
    if h.size != size_of::<UcCommand>() as u32
        || h.version != UC_ABI_VERSION
        || h.source_seq == 0
        || h.request_id == 0
        || h.authority_epoch != 1
        || !payload_ok(command)
        || (create && (h.generation != 0 || h.frame != 0 || h.frame_epoch != 0))
        || (matches!(h.kind, UC_PILOT | UC_DEMAND | UC_QUANTUM) && (h.frame != 0 || h.frame_epoch != 0))
        || (!create && h.entity == 0)
    {
        return UC_BAD_COMMAND;
    }
    match lanes.get(&h.entity) {
        Some(lane) if h.source_seq <= lane.seq || h.request_id <= lane.request => {
            return UC_DUPLICATE;
        }
        None if lanes.len() >= limits::LANES => return UC_FULL,
        _ => {}
    }
    if h.target_tick <= sealed_tick {
        return UC_LATE;
    }
    if pending >= UC_QUEUE_CAPACITY as usize {
        return UC_FULL;
    }
    UC_ACCEPTED
}

fn expired(sample: u64, now: u64) -> bool {
    now.checked_sub(sample)
        .is_none_or(|age| age > UC_INPUT_LIFETIME_NS)
}

/// The payload of a create, for callers building commands.
pub fn create_words(kind: u32, frame: u32, content: u32, pos_mm: [i64; 3], vel_mm_s: [i64; 3]) -> [u64; 12] {
    let mut w = [0u64; 12];
    w[0] = word(kind, frame);
    w[1] = u64::from(content);
    for i in 0..3 {
        w[2 + i] = pos_mm[i] as u64;
        w[5 + i] = vel_mm_s[i] as u64;
    }
    w
}

#[cfg(test)]
mod tests {
    use super::*;

    fn thrust_on(lane: u64, seq: u64) -> UcCommand {
        let mut c = UcCommand::new(UC_THRUST, lane);
        c.header.source_seq = seq;
        c.header.request_id = seq;
        c.header.target_tick = 1;
        c
    }

    /// Lanes are session-lifetime state: at the limit a new lane is refused at admission, a known one is not.
    #[test]
    fn a_new_lane_at_the_lane_limit_is_refused() {
        let lanes: BTreeMap<u64, Lane> = (1..=limits::LANES as u64)
            .map(|id| (id, Lane { seq: 1, request: 1, receipt: None }))
            .collect();
        assert_eq!(admission_code(&thrust_on(limits::LANES as u64 + 1, 1), 0, &lanes, 0), UC_FULL);
        assert_eq!(admission_code(&thrust_on(7, 2), 0, &lanes, 0), UC_ACCEPTED);
    }

    /// The checkpoint ceiling covers a registry at its limits, every lane and a full queue.
    #[test]
    fn the_checkpoint_ceiling_is_bounded_and_covers_the_limits() {
        let ceiling = crate::checkpoint::MAX_BYTES;
        assert!(ceiling > uc_rules::encoding::MAX_BYTES);
        assert!(ceiling < u32::MAX as usize, "uc_restore takes a u32 length");
    }
}
