//! UnrealCitizen's canonical rules.
//! - The entity registry, its frame tree and the tick dispatch (WP-F1): `world`, `registry`, `command`, `content`,
//!   `position`, `encoding`.
//! - The flight-model seam, the reference and substitute models, orientation and the motion lattice (WP-F4): `flight`.
//! - Hull contact against a content frame's environment, stage 5 (WP-F4 PR 2): `hull`.
//! - Stage 2, gravity and the body frames' laws (WP-F5): `environment`. The stage modules F6–F8 fill: `quantum`,
//!   `landing`, `walk`.
//! - Contact queries against the simulation pack (WP-N6): `contact`.
//! - The fenced-grant fixture behind the test registrar (WP-N5): `grants`.
//! - WP-F8 PR 2: a ship's doors and lifts as canonical rows (`aboard`, `lift`), and the walker's capsule motor (`walk`).
#![forbid(unsafe_code)]
pub mod aboard;
pub mod broad;
pub mod command;
pub mod contact;
pub mod content;
pub mod encoding;
pub mod environment;
pub mod flight;
pub mod grants;
pub mod hull;
pub mod interior;
pub mod landing;
pub mod lift;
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

use flight::{ANGULAR_MAX, Environment, Kinematics};
use uc_core::{
    rng::TickRng,
    ruleset::{OrderedInputs, Ruleset, StateView, StepOutput},
};
use uc_protocol::RulesetId;

/// The rules version (`RulesetId::version`): 6 from WP-P5's lift plans, 5 from WP-F8 PR 2's walker, doors and lifts, 4 from WP-F6's quantum leg (3 was WP-F4's flight rules, 2 WP-F1's registry, 1
/// the two-body fixture).
pub const RULES_VERSION: u32 = 6;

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
    /// Each vehicle asset's derived interior (WP-F8 §6), by content ordinal.
    interiors: Vec<std::sync::Arc<aboard::ShipInterior>>,
    /// The walker index (WP-F8 §4.5): each vehicle's and each environment's forest, built once, outcome-neutral.
    vehicle_forests: Vec<broad::Forest>,
    env_forests: Vec<broad::Forest>,
}
// Test only: how many vehicle interiors `Rules::new` has derived on this thread (CORE-7: one per vehicle).
#[cfg(test)]
thread_local! {
    pub(crate) static INTERIORS_DERIVED: std::cell::Cell<u32> = const { std::cell::Cell::new(0) };
}
fn interior_derived() {
    #[cfg(test)]
    INTERIORS_DERIVED.with(|c| c.set(c.get() + 1));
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
        // Each derivation once (holistic review CORE-7): the environments' list, then each vehicle's derived interior,
        // from which its forest is built.
        let environments = content.environments();
        let envs = environments.iter().map(|p| hull::Env::of(p)).collect();
        let frame_env = content
            .frames()
            .iter()
            .filter_map(|f| f.environment.map(|e| (f.id, e as usize)))
            .collect();
        let interiors: Vec<std::sync::Arc<aboard::ShipInterior>> = (0..content.vehicles() as u32)
            .map(|i| {
                let pack = content.vehicle(i).expect("a vehicle ordinal");
                let empty;
                let interior = match content.vehicle_interior(i) {
                    Some(x) => x,
                    None => {
                        empty = uc_pack::Interior::inert(uc_pack::interior::Owner::Vehicle, pack.apertures.len());
                        &empty
                    }
                };
                interior_derived();
                std::sync::Arc::new(aboard::ShipInterior::new(pack, interior))
            })
            .collect();
        let vehicle_forests = interiors
            .iter()
            .enumerate()
            .map(|(i, si)| {
                let pack = content.vehicle(i as u32).expect("a vehicle ordinal");
                broad::Forest::build(pack, &si.carriage_of, si.lifts.len())
            })
            .collect();
        let env_forests = environments.iter().map(|p| broad::Forest::build(p, &[], 0)).collect();
        Ok(Self {
            params,
            hulls,
            envs,
            frame_env,
            interiors,
            vehicle_forests,
            env_forests,
        })
    }
    pub fn params(&self, ordinal: u32) -> Option<&M::Params> {
        self.params.get(ordinal as usize)
    }
    /// A vehicle asset's derived interior (WP-F8 §6).
    pub fn interior(&self, ordinal: u32) -> Option<&std::sync::Arc<aboard::ShipInterior>> {
        self.interiors.get(ordinal as usize)
    }
    pub fn vehicle_forest(&self, ordinal: u32) -> &broad::Forest {
        &self.vehicle_forests[ordinal as usize]
    }
    pub fn env_forest(&self, ordinal: u32) -> &broad::Forest {
        &self.env_forests[ordinal as usize]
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
            e.vel = flight::integrate_velocity(e.vel, &matrix, step.linear, env.gravity);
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
