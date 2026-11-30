//! Fixed-tick executor contract tests.
//! Origin: orrery afc8eef crates/orrery_core/src/executor.rs (MIT, Copyright (c) 2026 Bojan Šernek).
use super::*;
use crate::quantize::QPos;
use crate::rng::TickRng;
use crate::ruleset::{CodecError, CoreCodec, state_hash};
use rand_chacha::rand_core::RngCore;
use uc_protocol::RulesetId;

#[derive(Clone, Debug, Default, PartialEq)]
struct Body {
    x_metres: f64,
    travel_um_per_tick: i64,
    rolls: u32,
}

impl CoreCodec for Body {
    fn encode(&self, out: &mut Vec<u8>) {
        out.extend_from_slice(&self.x_metres.to_le_bytes());
        out.extend_from_slice(&self.travel_um_per_tick.to_le_bytes());
        out.extend_from_slice(&self.rolls.to_le_bytes());
    }

    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        let bytes: &[u8; 20] = bytes
            .try_into()
            .map_err(|_| CodecError("body is 20 bytes"))?;
        Ok(Self {
            x_metres: f64::from_le_bytes(bytes[..8].try_into().unwrap()),
            travel_um_per_tick: i64::from_le_bytes(bytes[8..16].try_into().unwrap()),
            rolls: u32::from_le_bytes(bytes[16..].try_into().unwrap()),
        })
    }
}

impl Quantized for Body {
    fn quantize(&mut self) {
        self.x_metres = QPos::from_metres(self.x_metres, 0.0, 0.0).to_metres().0;
    }
}

#[derive(Debug, Clone, Copy)]
struct Nudge(i64);

impl CoreCodec for Nudge {
    fn encode(&self, out: &mut Vec<u8>) {
        out.extend_from_slice(&self.0.to_le_bytes());
    }

    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        Ok(Self(i64::from_le_bytes(
            bytes
                .try_into()
                .map_err(|_| CodecError("nudge is 8 bytes"))?,
        )))
    }
}

struct Kinematic;
impl Ruleset for Kinematic {
    const OVERFLOW_IS_CANONICAL: bool = false;
    type CoreState = Body;
    type CoreInput = Nudge;
    type CoreEvent = (PersistId, Nudge);
    type Content = ();
    fn id(&self) -> RulesetId {
        RulesetId {
            version: 1,
            digest: [1; 32],
        }
    }
    fn step(
        &self,
        view: &mut StateView<'_, Body>,
        inputs: &OrderedInputs<'_, Nudge>,
        rng: &mut TickRng,
    ) -> StepOutput<Self::CoreEvent> {
        let mut output = StepOutput::default();
        for (index, nudge) in inputs.iter().enumerate() {
            view.own.travel_um_per_tick += nudge.0 * (index as i64 + 1) * 1000;
            output.events.push((view.entity, *nudge));
        }
        view.own.x_metres += view.own.travel_um_per_tick as f64 / 1e6;
        view.own.rolls = view.own.rolls.wrapping_add(rng.next_u32());
        output
    }
}

impl CoreCodec for (PersistId, Nudge) {
    fn encode(&self, out: &mut Vec<u8>) {
        out.extend_from_slice(&self.0.0.to_le_bytes());
        self.1.encode(out);
    }
    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        let (id, nudge) = bytes
            .split_at_checked(8)
            .ok_or(CodecError("missing emitter"))?;
        Ok((
            PersistId(u64::from_le_bytes(id.try_into().unwrap())),
            Nudge::decode(nudge)?,
        ))
    }
}

fn executor() -> Executor<Kinematic> {
    Executor::new(Kinematic, UniverseSeed([5; 32]))
}

fn run(tick: u64, inputs: &[Nudge]) -> Body {
    let mut exec = executor();
    let id = PersistId(1);
    exec.insert(id, Body::default());
    exec.step_entity(id, Tick(tick), inputs, &()).unwrap();
    exec.states()[&id].clone()
}

#[test]
fn the_same_tick_run_twice_produces_the_same_state() {
    let inputs = [Nudge(3), Nudge(5)];
    let a = run(900, &inputs);
    let b = run(900, &inputs);
    assert_eq!(state_hash(&a), state_hash(&b));
    assert_eq!(a, b);
}

#[test]
fn input_order_changes_the_outcome() {
    let a = run(900, &[Nudge(3), Nudge(5)]);
    let b = run(900, &[Nudge(5), Nudge(3)]);
    assert_ne!(state_hash(&a), state_hash(&b));
}

#[test]
fn the_tick_is_part_of_the_randomness() {
    assert_ne!(state_hash(&run(900, &[])), state_hash(&run(901, &[])));
}

#[test]
fn a_step_is_told_which_entity_it_is() {
    let mut exec = executor();
    for id in [PersistId(7), PersistId(9)] {
        exec.insert(id, Body::default());
        let output = exec.step_entity(id, Tick(900), &[Nudge(0)], &()).unwrap();
        assert_eq!(output.events[0].0, id);
    }
}

#[test]
fn states_are_sorted_by_ascending_persist_id() {
    let mut exec = executor();
    for id in [3, 1, 2] {
        exec.insert(PersistId(id), Body::default());
    }
    assert_eq!(
        exec.states().keys().copied().collect::<Vec<_>>(),
        [PersistId(1), PersistId(2), PersistId(3)]
    );
}

#[test]
fn event_collection_follows_persist_id_then_emission_order() {
    let mut exec = executor();
    for id in [2, 1] {
        exec.insert(PersistId(id), Body::default());
    }
    let mut events = Vec::new();
    for id in exec.states().keys().copied().collect::<Vec<_>>() {
        let first = id.0 as i64 * 10;
        let output = exec
            .step_entity(id, Tick(900), &[Nudge(first), Nudge(first + 1)], &())
            .unwrap();
        events.extend(output.events.into_iter().map(|(_, nudge)| nudge.0));
    }
    assert_eq!(events, [10, 11, 20, 21]);
}

#[test]
fn stepping_an_entity_preserves_the_other_entitys_state() {
    let mut exec = executor();
    let first = PersistId(1);
    let second = PersistId(2);
    exec.insert(first, Body::default());
    exec.insert(
        second,
        Body {
            x_metres: 0.050,
            ..Body::default()
        },
    );
    exec.step_entity(second, Tick(1), &[Nudge(1)], &()).unwrap();
    let before = exec.states()[&second].clone();
    assert_eq!(before.x_metres, 0.051);
    exec.step_entity(first, Tick(1), &[Nudge(3)], &()).unwrap();
    assert_eq!(exec.states()[&second], before);
}

#[test]
fn quantization_runs_after_each_step() {
    let mut exec = executor();
    let id = PersistId(1);
    exec.insert(
        id,
        Body {
            travel_um_per_tick: 500,
            ..Body::default()
        },
    );
    // A half-mm step rounds up. The second tick starts at that snapped position.
    for (tick, expected) in [(900, 0.001), (901, 0.002)] {
        exec.step_entity(id, Tick(tick), &[], &()).unwrap();
        assert_eq!(exec.states()[&id].x_metres, expected);
    }
}

#[test]
fn an_absent_entity_steps_to_nothing() {
    assert!(
        executor()
            .step_entity(PersistId(99), Tick(1), &[], &())
            .is_none()
    );
}

#[test]
fn the_tick_rate_is_a_constant_not_a_measurement() {
    assert_eq!(TICK_HZ, 60);
    assert_eq!(TICK_NANOS, 16_666_666);
}
