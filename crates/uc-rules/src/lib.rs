//! UnrealCitizen's canonical rules.
//! - The entity registry, its frame tree and the tick dispatch (WP-F1): `world`, `registry`, `command`, `content`,
//!   `position`, `encoding`.
//! - The flight-model seam, the reference and substitute models, orientation and the motion lattice (WP-F4): `flight`.
//! - The stage modules F5–F8 fill: `environment`, `quantum`, `landing`, `walk`.
//! - Contact queries against the simulation pack (WP-N6): `contact`.
//! - The fenced-grant fixture behind the test registrar (WP-N5): `grants`.
#![forbid(unsafe_code)]
pub mod command;
pub mod contact;
pub mod content;
pub mod encoding;
pub mod environment;
pub mod flight;
pub mod grants;
pub mod landing;
pub mod position;
pub mod quantum;
pub mod registry;
pub mod walk;
pub mod world;

pub use command::{Code, Create, Fence, Incarnation, Op, Outcome};
pub use content::{Content, ContentFrame, Requirements};
pub use flight::{FlightModel, Reference, Substitute};
pub use registry::{Entity, Frame, FrameKind, Holder, Kind, Registry, limits};
pub use world::World;

use flight::{ANGULAR_MAX, Environment, Kinematics, Linear};
use uc_core::{
    rng::TickRng,
    ruleset::{OrderedInputs, Ruleset, StateView, StepOutput},
};
use uc_protocol::RulesetId;

/// The rules version (`RulesetId::version`): 3 from WP-F4's flight rules (2 was WP-F1's registry, 1 the two-body
/// fixture).
pub const RULES_VERSION: u32 = 3;

/// No per-entity inputs or events exist yet: commands are world-level (stage 1), and cross-entity events arrive with
/// the packages that emit them.
#[derive(Clone, Copy, Debug)]
pub enum Never {}

/// The rules identity under flight model `M`: the rules version, and a digest over the canonical sources (both models
/// are among them) and the model's tag (WP-F4 §1 "Identity").
pub fn rules_id_of<M: FlightModel>() -> RulesetId {
    let mut h = blake3::Hasher::new_derive_key("UnrealCitizen rules identity v1");
    h.update(include_bytes!(concat!(env!("OUT_DIR"), "/rules.digest")));
    h.update(&M::TAG.to_le_bytes());
    RulesetId {
        version: RULES_VERSION,
        digest: *h.finalize().as_bytes(),
    }
}

/// This build's production rules identity (the reference model).
pub fn rules_id() -> RulesetId {
    rules_id_of::<Reference>()
}

/// The ruleset: stages 2–6 of one entity's tick (WP-F4 §1 tick order), generic over the flight model. It holds each
/// vehicle asset's decoded parameters, in content order.
pub struct Rules<M: FlightModel = Reference> {
    params: Vec<M::Params>,
}
impl<M: FlightModel> Rules<M> {
    /// Decode every vehicle asset's parameters; content outside the model's bounds is refused.
    pub fn new(content: &Content) -> Result<Self, String> {
        let params = (0..content.vehicles() as u32)
            .map(|i| M::params(content, i))
            .collect::<Result<_, _>>()?;
        Ok(Self { params })
    }
    pub fn params(&self, ordinal: u32) -> Option<&M::Params> {
        self.params.get(ordinal as usize)
    }
}

impl<M: FlightModel> Ruleset for Rules<M> {
    type CoreState = Entity;
    type CoreInput = Never;
    type CoreEvent = Never;
    type Content = Content;
    const OVERFLOW_IS_CANONICAL: bool = false;
    fn id(&self) -> RulesetId {
        rules_id_of::<M>()
    }
    fn step(
        &self,
        view: &mut StateView<'_, Entity, Content>,
        _inputs: &OrderedInputs<'_, Never>,
        _rng: &mut TickRng,
    ) -> StepOutput<Never> {
        let tick = view.tick.0;
        let e = &mut *view.own;
        // 2. Environment sample: zero in F4 (F5).
        let env = Environment::default();
        if let Some(ship) = &mut e.ship {
            // 3. Model step, from the state stage 1 left.
            let params = &self.params[e.content as usize];
            let matrix = e.orientation.matrix();
            let kinematics = Kinematics {
                position: e.pos,
                orientation: e.orientation,
                matrix,
                velocity: e.vel,
                angular: e.angular,
            };
            let control = flight::effective(ship, tick);
            let state = M::decode_state(&ship.model.bytes).expect("restore and create validate the model state");
            let step = M::step(params, &state, &kinematics, &control, &env);
            ship.model.bytes.clear();
            M::encode_state(&step.state, &mut ship.model.bytes);
            ship.actuation = step.actuation;
            // 4. Integration: velocity first (row 7), then the rates.
            if let Linear::Change(dv) = step.linear {
                let r = if dv == [0; 3] {
                    [0; 3]
                } else {
                    matrix.rotate(dv.map(i128::from))
                };
                for i in 0..3 {
                    let v = i128::from(e.vel[i]) + r[i] + i128::from(env.gravity[i]);
                    e.vel[i] = v.clamp(i128::from(i64::MIN), i128::from(i64::MAX)) as i64;
                }
            }
            for i in 0..3 {
                e.angular[i] = e.angular[i].saturating_add(step.dw[i]).clamp(-ANGULAR_MAX, ANGULAR_MAX);
            }
        }
        // 4. Then the pose, by the new rates.
        e.orientation = e.orientation.integrate(e.angular);
        e.pos = position::advance(e.pos, e.vel);
        // 5. Contact (PR 2, F7). 6. Rule-generated frame transitions (F7, F8): none in F4.
        StepOutput::default()
    }
}
