//! Serialized command admission, canonical stepping and immutable publication history.
use crate::records::*;
use std::{collections::VecDeque, sync::Arc};
use uc_core::{executor::Executor, ruleset::CoreCodec};
use uc_protocol::{GridId, PersistId, Tick, UniverseSeed};
use uc_rules::{self as rules, Action, BODIES, Input, Outcome, SEAT_BODY, Toy};

#[derive(Clone)]
pub(crate) struct Publication {
    pub header: UcPublication,
    pub frame: UcFrame,
    pub bodies: [UcEntityView; 2],
    pub receipts: Vec<UcReceipt>,
    pub events: Vec<UcEvent>,
}
impl Publication {
    pub fn byte_len(&self) -> u32 {
        (size_of::<UcPublication>()
            + size_of::<UcFrame>()
            + size_of_val(&self.bodies)
            + self.receipts.len() * size_of::<UcReceipt>()
            + self.events.len() * size_of::<UcEvent>()) as u32
    }
}

pub(crate) struct Host {
    pub config: UcConfig,
    pub executor: Executor<Toy>,
    pub tick: u64,
    pub watermark: u64,
    pub pending: Vec<UcCommand>,
    /// Per actor, the last admitted source sequence and request ID.
    pub high: [[u64; 2]; 2],
    pub cursor: UcCursor,
    history: VecDeque<Arc<Publication>>,
}
impl Host {
    pub fn new(config: UcConfig, epoch: u64) -> Self {
        let mut host = Self {
            executor: rules::world(UniverseSeed(config.seed)),
            config,
            tick: 0,
            watermark: 0,
            pending: Vec::new(),
            high: [[0; 2]; 2],
            cursor: UcCursor {
                epoch,
                revision: 1,
                ..Default::default()
            },
            history: VecDeque::new(),
        };
        host.publish(0, vec![], vec![]);
        host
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
        if cursor.epoch == self.cursor.epoch && cursor.revision == self.cursor.revision {
            if let Some(p) = self
                .history
                .iter()
                .find(|p| cursor.serial.checked_add(1) == Some(p.header.cursor.serial))
            {
                return Ok((UC_OK, p.clone()));
            }
        }
        Ok((UC_RESYNC, self.latest().clone()))
    }
    pub fn admit(&mut self, mut command: UcCommand, now: u64) -> UcAdmission {
        let mut code = Self::admission_code(&command, self.tick, &self.high, self.pending.len());
        if code == UC_ACCEPTED && self.config.mode == UC_LIVE && command.header.kind == UC_THRUST {
            if command.header.sample_ns == 0 {
                command.header.sample_ns = now;
            }
            if expired(command.header.sample_ns, now) {
                code = UC_STALE;
            }
        }
        if code == UC_ACCEPTED {
            self.high[(command.header.entity - 1) as usize] =
                [command.header.source_seq, command.header.request_id];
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
    fn well_formed_command(command: &UcCommand) -> bool {
        command.header.size == size_of::<UcCommand>() as u32
            && command.header.version == UC_ABI_VERSION
            && BODIES.contains(&PersistId(command.header.entity))
            && command.header.source_seq != 0
            && command.header.request_id != 0
            && matches!(command.header.kind, UC_THRUST | UC_CLAIM | UC_RELEASE)
            && (command.header.kind == UC_THRUST || command.thrust.delta_vx_mm_s == 0)
    }
    /// Pure admission checks shared with the offline log preflight.
    pub fn admission_code(
        command: &UcCommand,
        sealed_tick: u64,
        high: &[[u64; 2]; 2],
        pending: usize,
    ) -> u32 {
        if !Self::well_formed_command(command) {
            return UC_BAD_COMMAND;
        }
        if command.header.frame != GridId::ROOT.0
            || command.header.generation != 1
            || command.header.authority_epoch != 1
            || command.header.frame_epoch != 1
        {
            return UC_STALE;
        }
        let [seq, request] = high[(command.header.entity - 1) as usize];
        if command.header.source_seq <= seq || command.header.request_id <= request {
            return UC_DUPLICATE;
        }
        if command.header.target_tick <= sealed_tick {
            return UC_LATE;
        }
        if pending >= UC_QUEUE_CAPACITY as usize {
            return UC_FULL;
        }
        UC_ACCEPTED
    }
    pub fn step(&mut self, now: u64) -> Result<(), u32> {
        let tick = self.tick.checked_add(1).ok_or(UC_INVALID)?;
        let (due, later) = std::mem::take(&mut self.pending)
            .into_iter()
            .partition::<Vec<_>, _>(|command| command.header.target_tick == tick);
        self.pending = later;
        let mut inputs: [Vec<Input>; 2] = Default::default();
        let mut receipts = Vec::new();
        let mut events = Vec::new();
        // Each thrust is a sample for one target tick. Only the latest sample
        // from that actor applies. Every displaced sample still gets a receipt.
        let mut latest_thrust = [0; BODIES.len()];
        for command in &due {
            if command.header.kind == UC_THRUST {
                latest_thrust[(command.header.entity - 1) as usize] = command.header.source_seq;
            }
        }
        for command in due {
            let actor = PersistId(command.header.entity);
            let slot = (command.header.entity - 1) as usize;
            if command.header.kind == UC_THRUST {
                let disposition = if latest_thrust[slot] != command.header.source_seq {
                    Some(UC_SUPERSEDED)
                } else if self.config.mode == UC_LIVE && expired(command.header.sample_ns, now) {
                    Some(UC_STALE)
                } else {
                    None
                };
                if let Some(code) = disposition {
                    receipts.push(receipt(
                        command.header.entity,
                        command.header.request_id,
                        tick,
                        code,
                    ));
                    continue;
                }
            }
            let (target, action) = match command.header.kind {
                UC_THRUST => (actor, Action::Thrust(command.thrust.delta_vx_mm_s)),
                UC_CLAIM => (SEAT_BODY, Action::Claim),
                UC_RELEASE => (SEAT_BODY, Action::Release),
                _ => unreachable!("only admitted commands reach a sealed tick"),
            };
            inputs[(target.0 - 1) as usize].push(Input {
                actor,
                request: command.header.request_id,
                action,
            });
        }
        for (id, batch) in BODIES.into_iter().zip(inputs) {
            let out = self
                .executor
                .step_entity(id, Tick(tick), &batch)
                .expect("fixture body installed");
            for (seq, e) in out.events.into_iter().enumerate() {
                let code = match e.outcome {
                    Outcome::Applied => UC_APPLIED,
                    Outcome::Granted => UC_GRANTED,
                    Outcome::Denied => UC_DENIED,
                    Outcome::Released => UC_RELEASED,
                };
                receipts.push(receipt(e.actor.0, e.request, tick, code));
                events.push(UcEvent {
                    code,
                    seq: seq as u32,
                    entity: id.0,
                    generation: 1,
                    authority_epoch: 1,
                    tick,
                    actor: e.actor.0,
                    request_id: e.request,
                    ..Default::default()
                });
            }
        }
        self.tick = tick;
        self.publish(now, receipts, events);
        Ok(())
    }
    pub fn cancel(&mut self, now: u64) {
        if self.pending.is_empty() {
            return;
        }
        let receipts = self
            .pending
            .drain(..)
            .map(|command| {
                receipt(
                    command.header.entity,
                    command.header.request_id,
                    self.tick,
                    UC_CANCELLED,
                )
            })
            .collect();
        self.publish(now, receipts, vec![]);
    }
    pub fn reset_history(&mut self, previous: UcCursor, now: u64) -> Result<(), u32> {
        self.cursor = UcCursor {
            epoch: previous.epoch,
            revision: previous.revision.checked_add(1).ok_or(UC_INVALID)?,
            ..Default::default()
        };
        self.history.clear();
        self.publish(now, vec![], vec![]);
        Ok(())
    }
    fn publish(&mut self, now: u64, receipts: Vec<UcReceipt>, events: Vec<UcEvent>) {
        self.cursor.serial = self
            .cursor
            .serial
            .checked_add(1)
            .expect("publication serial exhausted");
        self.watermark = self
            .watermark
            .checked_add(events.len() as u64)
            .expect("event watermark exhausted");
        let mut hasher = blake3::Hasher::new();
        let bodies = BODIES.map(|id| {
            let body = &self.executor.states()[&id];
            hasher.update(&id.0.to_le_bytes());
            hasher.update(&body.to_canonical());
            UcEntityView {
                entity: id.0,
                frame: GridId::ROOT.0,
                generation: 1,
                authority_epoch: 1,
                sample_tick: self.tick,
                x_mm: body.x_mm,
                vx_mm_s: body.vx_mm_s,
                seat_owner: body.seat_owner,
                ..Default::default()
            }
        });
        let header = UcPublication {
            tick: self.tick,
            published_ns: now,
            cursor: self.cursor,
            event_watermark: self.watermark,
            frame_count: 1,
            entity_count: 2,
            receipt_count: receipts.len() as u32,
            event_count: events.len() as u32,
            state_hash: *hasher.finalize().as_bytes(),
            ..Default::default()
        };
        let frame = UcFrame {
            frame: GridId::ROOT.0,
            parent: GridId::ROOT.0,
            frame_epoch: 1,
            ..Default::default()
        };
        if self.history.len() == UC_HISTORY_CAPACITY as usize {
            self.history.pop_front();
        }
        self.history.push_back(Arc::new(Publication {
            header,
            bodies,
            frame,
            receipts,
            events,
        }));
    }
}
fn receipt(entity: u64, request_id: u64, tick: u64, code: u32) -> UcReceipt {
    UcReceipt {
        entity,
        request_id,
        tick,
        code,
        ..Default::default()
    }
}
fn expired(sample: u64, now: u64) -> bool {
    now.checked_sub(sample)
        .is_none_or(|age| age > UC_INPUT_LIFETIME_NS)
}
