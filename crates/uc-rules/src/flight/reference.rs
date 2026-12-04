//! The reference flight model (WP-F4 §4; WP-F5 §5.4): an envelope controller driven by the game's records, verifying
//! the networking core and the rules. It is not a fidelity target; our own atmospheric model replaces it (D21).
//! - Linear: the body-frame target velocity of the demand's mode. The aerodynamic acceleration `a_b` (`aero.rs`, zero in
//!   vacuum) is a disturbance the controller compensates within its box, as it compensates gravity:
//!   `dv = clamp(t − u − g_b − a_b, −a⁻, +a⁺) + a_b` per body axis. It holds exactly when every `|t − u| ≤ 1` and the
//!   extended exact test passes: `−Mᵀg − a_b · (q·q)` inside the box at scale `q·q` (`rotation::compensation_in_box_with`).
//! - Angular: per body axis, `clamp(target − ω, ±rotationMaxAcceleration)`, exact in w-units. Lift and drag carry no
//!   torque (§5.4), so angular control stays the records' envelope.
//! - It keeps no state. It requires flight schema 2 (WP-F5 §5.2): its tag is `REF` version 2.
use super::{
    Actuation, Capabilities, Demand, Environment, FlightModel, Kinematics, Linear, Mode, Step, aero::Aero,
    envelope::Envelope, num, rotation,
};
use crate::content::Content;
use uc_core::ruleset::CodecError;
use uc_pack::Kind as SectionKind;
use uc_pack::flight::Flight;

pub struct Reference;

/// "REF" and version 2 (WP-F5 PR 2: flight schema 2 and the aerodynamics; version 1 was WP-F4's).
pub const TAG: u32 = 0x5245_4602;

/// A ship asset's parameters under the reference and substitute models: the envelope (WP-F4 §4) and the
/// aerodynamics (WP-F5 §5.3), both admitted at session creation.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Params {
    pub envelope: Envelope,
    pub aero: Aero,
}
impl Params {
    pub fn decode(f: &Flight) -> Result<Params, String> {
        Ok(Params { envelope: Envelope::decode(f)?, aero: Aero::admit(f)? })
    }
}

/// The envelope controller's angular step, shared with the substitute.
pub(crate) fn angular(p: &Envelope, k: &Kinematics, d: &Demand) -> ([i64; 3], [i32; 3]) {
    let set = d.mode.set();
    let target = p.angular_target(d);
    let mut dw = [0; 3];
    let mut applied = [0; 3];
    for i in 0..3 {
        let a = p.rate_accel[set][i];
        dw[i] = (target[i] - k.angular[i]).clamp(-a, a);
        applied[i] = num::fraction_ppm(i128::from(dw[i]), a);
    }
    (dw, applied)
}

/// Body-frame velocity and gravity (row 6), as `i128`.
pub(crate) fn body(k: &Kinematics, env: &Environment) -> ([i128; 3], [i128; 3]) {
    (
        k.matrix.rotate_t(k.velocity.map(i128::from)),
        k.matrix.rotate_t(env.gravity.map(i128::from)),
    )
}

/// The air-relative velocity in the body frame (WP-F5 §4.4, §5.3): the parent-frame velocity minus the sample's wind
/// (both `i64`, so the difference is below 2⁶⁴), rotated by row 6; below 2⁶⁵.
pub(crate) fn airflow(k: &Kinematics, env: &Environment) -> [i128; 3] {
    k.matrix.rotate_t(std::array::from_fn(|i| i128::from(k.velocity[i]) - i128::from(env.wind[i])))
}

/// The applied fractions of a body-frame compensation `c` (each axis's limit in its direction).
pub(crate) fn hold_applied(p: &Envelope, set: usize, c: [i128; 3]) -> [i32; 3] {
    std::array::from_fn(|i| num::fraction_ppm(c[i], p.limit(set, i, c[i])))
}

pub(crate) fn bears_gravity(p: &Envelope, k: &Kinematics, env: &Environment, set: usize) -> bool {
    rotation::compensation_in_box(k.orientation, env.gravity, p.accel_pos[set], p.accel_neg[set])
}

/// The aerodynamic acceleration `a_b` in the body frame (WP-F5 §5.4): exactly zero in vacuum (zero density).
pub fn aero_acceleration(p: &Params, k: &Kinematics, env: &Environment) -> [i64; 3] {
    if env.density <= 0 {
        return [0; 3];
    }
    p.aero.acceleration(airflow(k, env), env.density)
}

impl FlightModel for Reference {
    const TAG: u32 = TAG;
    type Params = Params;
    type State = ();

    fn required() -> &'static [(SectionKind, u32)] {
        &[(SectionKind::Flight, 2)]
    }
    fn params(content: &Content, ordinal: u32) -> Result<Params, String> {
        let flight = content
            .flight(ordinal)
            .ok_or_else(|| format!("ship asset {ordinal} has no flight section"))?;
        Params::decode(flight)
    }
    fn initial(_: &Params) {}
    fn encode_state(_: &(), _: &mut Vec<u8>) {}
    fn decode_state(bytes: &[u8]) -> Result<(), CodecError> {
        if bytes.is_empty() {
            Ok(())
        } else {
            Err(CodecError("the reference model keeps no state"))
        }
    }

    fn step(p: &Params, _: &(), k: &Kinematics, d: &Demand, env: &Environment) -> Step<()> {
        let e_ = &p.envelope;
        let set = d.mode.set();
        let t = e_.target(d);
        let (u, gb) = body(k, env);
        let ab = aero_acceleration(p, k, env);
        let e: [i128; 3] = std::array::from_fn(|i| i128::from(t[i]) - u[i]);
        let mut applied = [0i32; 6];
        let held = e.iter().all(|v| v.abs() <= 1)
            && rotation::compensation_in_box_with(k.orientation, env.gravity, ab, e_.accel_pos[set], e_.accel_neg[set]);
        let linear = if held {
            let c: [i128; 3] = std::array::from_fn(|i| -gb[i] - i128::from(ab[i]));
            applied[..3].copy_from_slice(&hold_applied(e_, set, c));
            Linear::Hold
        } else {
            // The thrust clamps into the box; the aerodynamic change is added after it (|dv| ≤ 2⁴¹).
            let thrust: [i64; 3] = std::array::from_fn(|i| {
                let want = e[i] - gb[i] - i128::from(ab[i]);
                want.clamp(-i128::from(e_.accel_neg[set][i]), i128::from(e_.accel_pos[set][i])) as i64
            });
            for i in 0..3 {
                applied[i] = num::fraction_ppm(i128::from(thrust[i]), e_.limit(set, i, i128::from(thrust[i])));
            }
            Linear::Change(std::array::from_fn(|i| thrust[i] + ab[i]))
        };
        let (dw, ang) = angular(e_, k, d);
        applied[3..].copy_from_slice(&ang);
        Step {
            linear,
            dw,
            state: (),
            actuation: Actuation {
                mode: d.mode.code(),
                demanded: e_.demanded(d),
                applied,
            },
        }
    }

    /// The capability query (WP-F4 §1), unchanged by the aerodynamics (WP-F5 §5.4): `hover` answers the VTOL question
    /// (can the ship hold its position at zero airspeed in this environment, in its current orientation), and at zero
    /// airspeed the law gives no force, so it remains the exact gravity test; `min_flying_speed` stays zero.
    fn capabilities(p: &Params, _: &(), k: &Kinematics, mode: Mode, env: &Environment) -> Capabilities {
        let set = mode.set();
        Capabilities {
            hover: bears_gravity(&p.envelope, k, env, set),
            hover_if_turned: p.envelope.corner_reaches(set, env.gravity),
            min_flying_speed: 0,
        }
    }
}
