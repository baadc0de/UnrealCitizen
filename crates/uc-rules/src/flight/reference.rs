//! The reference flight model (WP-F4 §4): an envelope controller driven by the game's records, verifying the
//! networking core and the rules. It is not a fidelity target; our own atmospheric model replaces it (D21).
//! - Linear: the body-frame target velocity of the demand's mode; the controller asks
//!   `dv = clamp(t − u − g_b, −a⁻, +a⁺)` per body axis, or holds exactly when every `|t − u| ≤ 1` and the ship can bear
//!   gravity in its current orientation (the exact gravity test).
//! - Angular: per body axis, `clamp(target − ω, ±rotationMaxAcceleration)`, exact in w-units.
//! - It keeps no state. Aerodynamics are zero in F4 (F5 adds them in their own file).
use super::{
    Actuation, Capabilities, Demand, Environment, FlightModel, Kinematics, Linear, Mode, Step, envelope::Envelope, num,
    rotation,
};
use crate::content::Content;
use uc_core::ruleset::CodecError;
use uc_pack::Kind as SectionKind;

pub struct Reference;

/// "REF" and version 1.
pub const TAG: u32 = 0x5245_4601;

/// The envelope controller's step, shared with the substitute's gravity and angular handling.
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

pub(crate) fn hold_applied(p: &Envelope, set: usize, gb: [i128; 3]) -> [i32; 3] {
    std::array::from_fn(|i| num::fraction_ppm(-gb[i], p.limit(set, i, -gb[i])))
}

pub(crate) fn bears_gravity(p: &Envelope, k: &Kinematics, env: &Environment, set: usize) -> bool {
    rotation::compensation_in_box(k.orientation, env.gravity, p.accel_pos[set], p.accel_neg[set])
}

impl FlightModel for Reference {
    const TAG: u32 = TAG;
    type Params = Envelope;
    type State = ();

    fn required() -> &'static [(SectionKind, u32)] {
        &[(SectionKind::Flight, 1)]
    }
    fn params(content: &Content, ordinal: u32) -> Result<Envelope, String> {
        let flight = content
            .flight(ordinal)
            .ok_or_else(|| format!("ship asset {ordinal} has no flight section"))?;
        Envelope::decode(flight)
    }
    fn initial(_: &Envelope) {}
    fn encode_state(_: &(), _: &mut Vec<u8>) {}
    fn decode_state(bytes: &[u8]) -> Result<(), CodecError> {
        if bytes.is_empty() {
            Ok(())
        } else {
            Err(CodecError("the reference model keeps no state"))
        }
    }

    fn step(p: &Envelope, _: &(), k: &Kinematics, d: &Demand, env: &Environment) -> Step<()> {
        let set = d.mode.set();
        let t = p.target(d);
        let (u, gb) = body(k, env);
        let e: [i128; 3] = std::array::from_fn(|i| i128::from(t[i]) - u[i]);
        let mut applied = [0i32; 6];
        let linear = if e.iter().all(|v| v.abs() <= 1) && bears_gravity(p, k, env, set) {
            applied[..3].copy_from_slice(&hold_applied(p, set, gb));
            Linear::Hold
        } else {
            let dv: [i64; 3] = std::array::from_fn(|i| {
                let want = e[i] - gb[i];
                want.clamp(-i128::from(p.accel_neg[set][i]), i128::from(p.accel_pos[set][i])) as i64
            });
            for i in 0..3 {
                applied[i] = num::fraction_ppm(i128::from(dv[i]), p.limit(set, i, i128::from(dv[i])));
            }
            Linear::Change(dv)
        };
        let (dw, ang) = angular(p, k, d);
        applied[3..].copy_from_slice(&ang);
        Step {
            linear,
            dw,
            state: (),
            actuation: Actuation {
                mode: d.mode.code(),
                demanded: p.demanded(d),
                applied,
            },
        }
    }

    fn capabilities(p: &Envelope, _: &(), k: &Kinematics, mode: Mode, env: &Environment) -> Capabilities {
        let set = mode.set();
        Capabilities {
            hover: bears_gravity(p, k, env, set),
            hover_if_turned: p.corner_reaches(set, env.gravity),
            min_flying_speed: 0,
        }
    }
}
