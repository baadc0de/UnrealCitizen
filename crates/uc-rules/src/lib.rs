//! UnrealCitizen's canonical rules.
//! - The entity registry, its frame tree and the tick dispatch (WP-F1): `world`, `registry`, `command`, `content`,
//!   `position`, `encoding`.
//! - The flight-model seam, the reference and substitute models, orientation and the motion lattice (WP-F4): `flight`.
//! - Hull contact against a content frame's environment, stage 5 (WP-F4 PR 2): `hull`.
//! - Stage 2, gravity and the body frames' laws (WP-F5): `environment`. The stage modules F6–F8 fill: `quantum`,
//!   `landing`, `walk`.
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
pub mod hull;
pub mod landing;
pub mod placement;
pub mod position;
pub mod quantum;
pub mod registry;
pub mod terrain;
pub mod walk;
pub mod world;

pub use command::{Code, Create, Fence, Incarnation, Op, Outcome};
pub use content::{Content, ContentFrame, Requirements};
pub use flight::{FlightModel, Reference, Substitute};
pub use registry::{Entity, Frame, FrameKind, Holder, Kind, Registry, limits};
pub use world::{GravitySource, World};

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
/// vehicle asset's decoded parameters and hull box, in content order, each environment's contact geometry, and which
/// content frame carries which environment.
pub struct Rules<M: FlightModel = Reference> {
    params: Vec<M::Params>,
    hulls: Vec<Option<hull::HullBox>>,
    envs: Vec<hull::Env>,
    frame_env: std::collections::BTreeMap<u32, usize>,
}
impl<M: FlightModel> Rules<M> {
    /// Decode every vehicle asset's parameters and hull box, and every environment's geometry; content outside the
    /// model's bounds, or a hull box beyond contact admission, is refused.
    pub fn new(content: &Content) -> Result<Self, String> {
        let params = (0..content.vehicles() as u32)
            .map(|i| M::params(content, i))
            .collect::<Result<_, _>>()?;
        let hulls = (0..content.vehicles() as u32)
            .map(|i| content.vehicle(i).map_or(Ok(None), hull::HullBox::of))
            .collect::<Result<_, _>>()?;
        let envs = content.environments().into_iter().map(hull::Env::of).collect();
        let frame_env = content
            .frames()
            .iter()
            .filter_map(|f| f.environment.map(|e| (f.id, e as usize)))
            .collect();
        Ok(Self {
            params,
            hulls,
            envs,
            frame_env,
        })
    }
    pub fn params(&self, ordinal: u32) -> Option<&M::Params> {
        self.params.get(ordinal as usize)
    }
}

impl<M: FlightModel> Ruleset for Rules<M> {
    type CoreState = Entity;
    /// Stage 2's environment sample (WP-F5 §3.1): derived from state and content by `World::advance`, never logged;
    /// replay recomputes it.
    type CoreInput = Environment;
    type CoreEvent = Never;
    type Content = Content;
    const OVERFLOW_IS_CANONICAL: bool = false;
    fn id(&self) -> RulesetId {
        rules_id_of::<M>()
    }
    fn step(
        &self,
        view: &mut StateView<'_, Entity, Content>,
        inputs: &OrderedInputs<'_, Environment>,
        _rng: &mut TickRng,
    ) -> StepOutput<Never> {
        let tick = view.tick.0;
        let e = &mut *view.own;
        let start = hull::Pose {
            pos: e.pos,
            q: e.orientation,
        };
        // 2. The environment sample, from the stage-1 snapshot (WP-F5 §3.1): the world computes it for every entity
        // before any steps, and hands it in as this entity's one input.
        let env = inputs.iter().next().copied().unwrap_or_default();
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
        // 5. Contact: a ship's hull box against its content frame's environment (WP-F4 §6).
        if e.ship.is_some()
            && let Some(&env) = self.frame_env.get(&e.frame)
            && let Some(Some(hull)) = self.hulls.get(e.content as usize)
        {
            let motion = hull::Motion {
                start,
                end: hull::Pose {
                    pos: e.pos,
                    q: e.orientation,
                },
                vel: e.vel,
                ang: e.angular,
            };
            if let hull::Outcome::Changed { pose, vel, ang } = hull::contact(&self.envs[env], hull, motion) {
                e.pos = pose.pos;
                e.orientation = pose.q;
                e.vel = vel;
                e.angular = ang;
            }
        }
        // 6. Rule-generated frame transitions: the grid crossings run in `World::advance` once every entity has
        // completed stages 2–5 (WP-F5 §2.5); F7 and F8 add theirs.
        StepOutput::default()
    }
}
