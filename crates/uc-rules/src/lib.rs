//! Integer-only session fixture. Two persistent bodies share a root frame.
//! A seat belongs to the first body. Its executor step arbitrates all requests
//! in admission order, including requests made by the second body.
#![forbid(unsafe_code)]
pub mod grants;
pub mod contact;
use uc_core::{
    executor::{Executor, TICK_HZ},
    quantize::Quantized,
    rng::TickRng,
    ruleset::{CodecError, CoreCodec, OrderedInputs, Ruleset, StateView, StepOutput},
};
use uc_protocol::{PersistId, RulesetId, UniverseSeed};

pub const BODIES: [PersistId; 2] = [PersistId(1), PersistId(2)];
pub const SEAT_BODY: PersistId = BODIES[0];

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Body {
    pub x_mm: i64,
    pub vx_mm_s: i64,
    /// Signed fractional millimetres with denominator TICK_HZ.
    pub remainder: i64,
    pub seat_owner: u64,
}

impl Quantized for Body {
    fn quantize(&mut self) {}
}

impl CoreCodec for Body {
    fn encode(&self, out: &mut Vec<u8>) {
        for v in [self.x_mm, self.vx_mm_s, self.remainder] {
            out.extend(v.to_le_bytes());
        }
        out.extend(self.seat_owner.to_le_bytes());
    }
    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        let words = words::<4>(bytes)?;
        let body = Self {
            x_mm: words[0] as i64,
            vx_mm_s: words[1] as i64,
            remainder: words[2] as i64,
            seat_owner: words[3],
        };
        if body.remainder.unsigned_abs() >= u64::from(TICK_HZ) || body.seat_owner > BODIES[1].0 {
            return Err(CodecError("invalid body state"));
        }
        Ok(body)
    }
}

fn words<const N: usize>(bytes: &[u8]) -> Result<[u64; N], CodecError> {
    if bytes.len() != 8 * N {
        return Err(CodecError("invalid record length"));
    }
    Ok(std::array::from_fn(|i| {
        u64::from_le_bytes(bytes[i * 8..i * 8 + 8].try_into().unwrap())
    }))
}

#[derive(Clone, Copy, Debug)]
pub enum Action {
    Thrust(i64),
    Claim,
    Release,
}
#[derive(Clone, Copy, Debug)]
pub struct Input {
    pub actor: PersistId,
    pub request: u64,
    pub action: Action,
}

impl CoreCodec for Input {
    fn encode(&self, out: &mut Vec<u8>) {
        let (tag, arg) = match self.action {
            Action::Thrust(delta) => (1, delta),
            Action::Claim => (2, 0),
            Action::Release => (3, 0),
        };
        for w in [self.actor.0, self.request, tag, arg as u64] {
            out.extend(w.to_le_bytes());
        }
    }
    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        let [actor, request, tag, arg] = words(bytes)?;
        let action = match (tag, arg) {
            (1, v) => Action::Thrust(v as i64),
            (2, 0) => Action::Claim,
            (3, 0) => Action::Release,
            _ => return Err(CodecError("invalid action")),
        };
        Ok(Self {
            actor: PersistId(actor),
            request,
            action,
        })
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Outcome {
    Applied,
    Granted,
    Denied,
    Released,
}
#[derive(Clone, Copy, Debug)]
pub struct Event {
    pub actor: PersistId,
    pub request: u64,
    pub outcome: Outcome,
}

impl CoreCodec for Event {
    fn encode(&self, out: &mut Vec<u8>) {
        let tag = match self.outcome {
            Outcome::Applied => 1,
            Outcome::Granted => 2,
            Outcome::Denied => 3,
            Outcome::Released => 4,
        };
        for w in [self.actor.0, self.request, tag] {
            out.extend(w.to_le_bytes());
        }
    }
    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        let [actor, request, tag] = words(bytes)?;
        let outcome = match tag {
            1 => Outcome::Applied,
            2 => Outcome::Granted,
            3 => Outcome::Denied,
            4 => Outcome::Released,
            _ => return Err(CodecError("invalid outcome")),
        };
        Ok(Self {
            actor: PersistId(actor),
            request,
            outcome,
        })
    }
}

pub struct Toy;
impl Ruleset for Toy {
    type CoreState = Body;
    type CoreInput = Input;
    type CoreEvent = Event;
    const OVERFLOW_IS_CANONICAL: bool = false;
    fn id(&self) -> RulesetId {
        RulesetId {
            version: 1,
            digest: *include_bytes!(concat!(env!("OUT_DIR"), "/rules.digest")),
        }
    }
    fn step(
        &self,
        view: &mut StateView<'_, Body>,
        inputs: &OrderedInputs<'_, Input>,
        _: &mut TickRng,
    ) -> StepOutput<Event> {
        let mut out = StepOutput::default();
        let body = &mut *view.own;
        for input in inputs {
            let outcome = match input.action {
                _ if !BODIES.contains(&input.actor) => Outcome::Denied,
                Action::Thrust(delta) if input.actor == view.entity => {
                    body.vx_mm_s = body.vx_mm_s.saturating_add(delta);
                    Outcome::Applied
                }
                Action::Claim if view.entity == SEAT_BODY && body.seat_owner == 0 => {
                    body.seat_owner = input.actor.0;
                    Outcome::Granted
                }
                Action::Release if view.entity == SEAT_BODY && body.seat_owner == input.actor.0 => {
                    body.seat_owner = 0;
                    Outcome::Released
                }
                _ => Outcome::Denied,
            };
            out.events.push(Event {
                actor: input.actor,
                request: input.request,
                outcome,
            });
        }
        let travel = i128::from(body.vx_mm_s) + i128::from(body.remainder);
        body.x_mm = body
            .x_mm
            .saturating_add((travel / i128::from(TICK_HZ)) as i64);
        body.remainder = (travel % i128::from(TICK_HZ)) as i64;
        out
    }
}

pub fn world(seed: UniverseSeed) -> Executor<Toy> {
    let mut executor = Executor::new(Toy, seed);
    // One millimetre per tick in opposite directions in the synthetic fixture.
    for (id, sign) in BODIES.into_iter().zip([1, -1]) {
        executor.insert(
            id,
            Body {
                vx_mm_s: sign * i64::from(TICK_HZ),
                ..Body::default()
            },
        );
    }
    executor
}

/// Content identity of the synthetic pack: frame, seat location and canonical
/// initial bodies in ID order. The seed affects ticks, never the installed pack.
pub fn pack_digest() -> [u8; 32] {
    let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen toy simulation pack v1");
    hash.update(&uc_protocol::GridId::ROOT.0.to_le_bytes());
    hash.update(&SEAT_BODY.0.to_le_bytes());
    for (id, body) in world(UniverseSeed([0; 32])).states() {
        hash.update(&id.0.to_le_bytes());
        hash.update(&body.to_canonical());
    }
    *hash.finalize().as_bytes()
}
