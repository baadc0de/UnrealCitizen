//! Stage 3 of the tick: the flight model behind its seam (WP-F4 §1; D21, `WP-F0-phase1-plan.md` "Flight-model seam").
//! - [`FlightModel`] is the one interface every model implements. The rules are generic over it: production is the
//!   [`reference::Reference`] envelope controller; [`substitute::Substitute`] exercises the seam with a second model.
//! - A model returns a change of velocity in the body frame, or a linear hold, plus an angular change; the shared
//!   integrator (`Rules::step`) moves the pose. A model never moves the pose and never resolves contact.
//! - Units are the motion lattice of `position`: v-units, s-units, µm/s² (v-units per tick), w-units and µdeg/s²
//!   (w-units per tick).
//! - The reference model's aerodynamics (WP-F5 §5) live in `aero`, behind the seam: nothing outside the models reads
//!   flight parameters or computes flight forces.
use crate::content::Content;
use crate::registry::{Latched, ShipPart};
use uc_core::ruleset::CodecError;
use uc_pack::Kind as SectionKind;

pub mod aero;
pub mod envelope;
pub mod num;
pub mod reference;
pub mod rotation;
pub mod substitute;

pub use reference::{Params, Reference};
pub use rotation::{Mat, Quat};
pub use substitute::Substitute;

/// The angular-velocity bound, per component, in w-units (about 18,325 °/s).
pub const ANGULAR_MAX: i64 = 1 << 40;
/// The parameter bound (WP-F4 §2 "Parameter bounds"): every speed, acceleration and angular limit, in its unit.
pub const PARAM_MAX: i64 = 1 << 40;
/// The longest demand hold, in ticks (the lease TTL).
pub const HOLD_MAX: u32 = 600;
/// A demand fraction's full scale.
pub const PPM: i64 = 1_000_000;

/// The flight mode a demand selects (`UC_DEMAND.mode`).
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Mode {
    Scm = 0,
    Boost = 1,
    Maximum = 2,
    Precision = 3,
}
impl Mode {
    pub fn code(self) -> u32 {
        self as u32
    }
    pub fn from_code(code: u32) -> Option<Self> {
        Some(match code {
            0 => Mode::Scm,
            1 => Mode::Boost,
            2 => Mode::Maximum,
            3 => Mode::Precision,
            _ => return None,
        })
    }
    /// Which limit set the acceleration box and angular limits come from: boost's, or SCM's for every other mode.
    pub fn set(self) -> usize {
        usize::from(self == Mode::Boost)
    }
}

/// A pilot's demand, in the body frame (WP-F4 §3).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Demand {
    /// ppm of the axis limit in that direction; in precision mode, v-units directly.
    pub linear: [i64; 3],
    /// ppm of the angular limit about each body axis.
    pub angular: [i32; 3],
    pub mode: Mode,
}
impl Demand {
    /// No demand: SCM, zero everywhere (the ship brakes to rest).
    pub const ZERO: Demand = Demand {
        linear: [0; 3],
        angular: [0; 3],
        mode: Mode::Scm,
    };
    /// Whether the values are in range for the mode (the admission check, repeated on restore).
    pub fn valid(&self) -> bool {
        let ppm = |v: i64| (-PPM..=PPM).contains(&v);
        (self.mode == Mode::Precision || self.linear.iter().all(|&v| ppm(v)))
            && self.angular.iter().all(|&v| ppm(i64::from(v)))
    }
}

/// The demand in force for a ship at `tick`: the latched one while it has not expired, the pilot is occupied, and its
/// authorising `(pilot, epoch)` is still the ship's; otherwise [`Demand::ZERO`].
pub fn effective(ship: &ShipPart, tick: u64) -> Demand {
    match ship.demand {
        Some(Latched {
            pilot,
            epoch,
            demand,
            expires,
        }) if tick < expires && ship.pilot.holder != 0 && (pilot, epoch) == (ship.pilot.holder, ship.pilot.epoch) => {
            demand
        }
        _ => Demand::ZERO,
    }
}

/// The ship's motion as a model sees it: pose and velocity in its parent frame, body angular velocity.
#[derive(Clone, Copy, Debug)]
pub struct Kinematics {
    /// s-units, parent frame (exact).
    pub position: crate::position::Exact,
    pub orientation: Quat,
    /// `orientation`'s quantised matrix (row 5), body → parent.
    pub matrix: Mat,
    /// v-units, parent frame.
    pub velocity: [i64; 3],
    /// w-units, body axes.
    pub angular: [i64; 3],
}

/// Stage 2's sample, in the parent frame (WP-F5 §3.1, §4): gravity, the atmosphere's membership and density at the
/// entity's position, and the air's velocity in its parent frame. All zero in vacuum and in F4's fixtures.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Environment {
    /// µm/s², which is v-units per tick.
    pub gravity: [i64; 3],
    pub in_atmosphere: bool,
    /// mg/m³.
    pub density: i64,
    /// v-units.
    pub wind: [i64; 3],
}

/// The linear part of a step.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Linear {
    /// The velocity stays exactly as it is: no thrust, no gravity.
    Hold,
    /// A change of velocity in the body frame, v-units; the integrator adds `R dv` and gravity.
    Change([i64; 3]),
}

/// The shared integrator's velocity rule (WP-F4 §1 tick order, row 7), which `Rules::step` applies after every model
/// step: a hold keeps the velocity exactly; a change adds `R dv` (the quantised matrix, half away; nothing for a zero
/// change) and the sample's gravity, saturating at `i64`.
pub fn integrate_velocity(vel: [i64; 3], matrix: &Mat, linear: Linear, gravity: [i64; 3]) -> [i64; 3] {
    let Linear::Change(dv) = linear else { return vel };
    let r = if dv == [0; 3] { [0; 3] } else { matrix.rotate(dv.map(i128::from)) };
    std::array::from_fn(|i| {
        let v = i128::from(vel[i]) + r[i] + i128::from(gravity[i]);
        v.clamp(i128::from(i64::MIN), i128::from(i64::MAX)) as i64
    })
}

/// The model-independent actuation summary (WP-F4 §1), published as `UcActuation`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Actuation {
    pub mode: u32,
    /// Signed ppm of each axis limit demanded: linear X, Y, Z, then angular X, Y, Z.
    pub demanded: [i32; 6],
    /// Signed ppm of each direction's acceleration limit used, gravity compensation included.
    pub applied: [i32; 6],
}
impl Actuation {
    pub fn valid(&self) -> bool {
        let ppm = |v: &i32| (-1_000_000..=1_000_000).contains(v);
        self.mode <= Mode::Precision.code() && self.demanded.iter().all(ppm) && self.applied.iter().all(ppm)
    }
}

/// One model step's result.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Step<S> {
    pub linear: Linear,
    /// w-units, body axes.
    pub dw: [i64; 3],
    pub state: S,
    pub actuation: Actuation,
}

/// The capability query (WP-F4 §1).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Capabilities {
    /// Whether the ship can hold position at zero airspeed in its current orientation.
    pub hover: bool,
    /// Whether some orientation lets it hover.
    pub hover_if_turned: bool,
    /// µm/s.
    pub min_flying_speed: i64,
}

/// The flight-model seam. One implementation per model; the rules are generic over it.
pub trait FlightModel: Send + Sync + Sized + 'static {
    /// The model's identity, version included: part of the rules identity and of every checkpoint.
    const TAG: u32;
    type Params: Send + Sync + 'static;
    type State: Clone + std::fmt::Debug + PartialEq;
    /// The sections every ship asset needs beside its `vehicle` section.
    fn required() -> &'static [(SectionKind, u32)];
    /// Decode a vehicle asset's parameters, refusing content outside the model's bounds.
    fn params(content: &Content, ordinal: u32) -> Result<Self::Params, String>;
    fn initial(params: &Self::Params) -> Self::State;
    /// The state's canonical encoding, at most `MODEL_STATE_BYTES`.
    fn encode_state(state: &Self::State, out: &mut Vec<u8>);
    fn decode_state(bytes: &[u8]) -> Result<Self::State, CodecError>;
    fn step(
        params: &Self::Params,
        state: &Self::State,
        kinematics: &Kinematics,
        control: &Demand,
        environment: &Environment,
    ) -> Step<Self::State>;
    fn capabilities(
        params: &Self::Params,
        state: &Self::State,
        kinematics: &Kinematics,
        mode: Mode,
        environment: &Environment,
    ) -> Capabilities;
}

/// The encoded initial state of a model, as a new ship's slot holds it.
pub fn initial_bytes<M: FlightModel>(params: &M::Params) -> Vec<u8> {
    let mut out = Vec::new();
    M::encode_state(&M::initial(params), &mut out);
    out
}
