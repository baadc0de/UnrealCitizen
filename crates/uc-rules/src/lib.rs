//! UnrealCitizen's canonical rules.
//! - The entity registry, its frame tree and the tick dispatch (WP-F1): `world`, `registry`, `command`, `content`,
//!   `position`, `encoding`.
//! - The stage modules F4–F8 fill: `environment`, `flight`, `quantum`, `landing`, `walk`. They are empty in F1.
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

pub use command::{Code, Create, Fence, Op, Outcome};
pub use content::{Content, ContentFrame, Requirements};
pub use registry::{Entity, Frame, FrameKind, Holder, Kind, Registry, limits};
pub use world::World;

use uc_core::{
    rng::TickRng,
    ruleset::{OrderedInputs, Ruleset, StateView, StepOutput},
};
use uc_protocol::RulesetId;

/// The rules version (`RulesetId::version`): 2 from WP-F1's registry (1 was the two-body fixture).
pub const RULES_VERSION: u32 = 2;

/// No per-entity inputs or events exist yet: commands are world-level (stage 1), and cross-entity events arrive with
/// the packages that emit them.
#[derive(Clone, Copy, Debug)]
pub enum Never {}

/// The ruleset: stages 2–6 of one entity's tick (WP-F1 §2, `WP-F0` "Flight-model seam").
pub struct Rules;
impl Ruleset for Rules {
    type CoreState = Entity;
    type CoreInput = Never;
    type CoreEvent = Never;
    type Content = Content;
    const OVERFLOW_IS_CANONICAL: bool = false;
    fn id(&self) -> RulesetId {
        RulesetId {
            version: RULES_VERSION,
            digest: *include_bytes!(concat!(env!("OUT_DIR"), "/rules.digest")),
        }
    }
    fn step(
        &self,
        view: &mut StateView<'_, Entity, Content>,
        _inputs: &OrderedInputs<'_, Never>,
        _rng: &mut TickRng,
    ) -> StepOutput<Never> {
        // 2. Environment sample (F5). 3. Model step (F4): no-ops in F1.
        // 4. Integration.
        view.own.pos = position::advance(view.own.pos, view.own.vel);
        // 5. Contact (F4, F7). 6. Rule-generated frame transitions (F7, F8): no-ops in F1.
        StepOutput::default()
    }
}

/// This build's rules identity.
pub fn rules_id() -> RulesetId {
    Rules.id()
}
