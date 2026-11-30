//! The substitute flight model (WP-F4 §5 "Seam"): a damped tracker that exercises the seam with a second model whose
//! state is not empty. It reads the same envelope as the reference model, closes half of each error per tick, and
//! carries its last body-frame error and a step counter in its state. Production never instantiates it; it lives in
//! `uc-rules` so its source is in the rules digest.
use super::{
    Actuation, Capabilities, Demand, Environment, FlightModel, Kinematics, Linear, Mode, Step, envelope::Envelope, num,
    reference,
};
use crate::content::Content;
use uc_core::ruleset::CodecError;
use uc_pack::Kind as SectionKind;

pub struct Substitute;

/// "SUB" and version 1.
pub const TAG: u32 = 0x5355_4201;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Tracker {
    /// The last body-frame velocity error, v-units (saturated at `i64`).
    pub last_error: [i64; 3],
    pub steps: u64,
}

impl FlightModel for Substitute {
    const TAG: u32 = TAG;
    type Params = Envelope;
    type State = Tracker;

    fn required() -> &'static [(SectionKind, u32)] {
        &[(SectionKind::Flight, 1)]
    }
    fn params(content: &Content, ordinal: u32) -> Result<Envelope, String> {
        <reference::Reference as FlightModel>::params(content, ordinal)
    }
    fn initial(_: &Envelope) -> Tracker {
        Tracker::default()
    }
    fn encode_state(s: &Tracker, out: &mut Vec<u8>) {
        for v in s.last_error {
            out.extend(v.to_le_bytes());
        }
        out.extend(s.steps.to_le_bytes());
    }
    fn decode_state(bytes: &[u8]) -> Result<Tracker, CodecError> {
        if bytes.len() != 32 {
            return Err(CodecError("substitute state is 32 bytes"));
        }
        let word = |i: usize| <[u8; 8]>::try_from(&bytes[i * 8..i * 8 + 8]).unwrap();
        Ok(Tracker {
            last_error: [0, 1, 2].map(|i| i64::from_le_bytes(word(i))),
            steps: u64::from_le_bytes(word(3)),
        })
    }

    fn step(p: &Envelope, s: &Tracker, k: &Kinematics, d: &Demand, env: &Environment) -> Step<Tracker> {
        let set = d.mode.set();
        let t = p.target(d);
        let (u, gb) = reference::body(k, env);
        let e: [i128; 3] = std::array::from_fn(|i| i128::from(t[i]) - u[i]);
        let mut applied = [0i32; 6];
        let linear = if e.iter().all(|v| v.abs() <= 1) && reference::bears_gravity(p, k, env, set) {
            applied[..3].copy_from_slice(&reference::hold_applied(p, set, gb));
            Linear::Hold
        } else {
            let dv: [i64; 3] = std::array::from_fn(|i| {
                let want = num::div_half_away(e[i], 2) - gb[i];
                want.clamp(-i128::from(p.accel_neg[set][i]), i128::from(p.accel_pos[set][i])) as i64
            });
            for i in 0..3 {
                applied[i] = num::fraction_ppm(i128::from(dv[i]), p.limit(set, i, i128::from(dv[i])));
            }
            Linear::Change(dv)
        };
        let target = p.angular_target(d);
        let mut dw = [0; 3];
        for i in 0..3 {
            let a = p.rate_accel[set][i];
            dw[i] = (num::div_half_away(i128::from(target[i] - k.angular[i]), 2) as i64).clamp(-a, a);
            applied[3 + i] = num::fraction_ppm(i128::from(dw[i]), a);
        }
        Step {
            linear,
            dw,
            state: Tracker {
                last_error: e.map(|v| v.clamp(i128::from(i64::MIN), i128::from(i64::MAX)) as i64),
                steps: s.steps.wrapping_add(1),
            },
            actuation: Actuation {
                mode: d.mode.code(),
                demanded: p.demanded(d),
                applied,
            },
        }
    }

    /// The same envelope as the reference model, so the same answers: its state does not change what it can do.
    fn capabilities(p: &Envelope, _: &Tracker, k: &Kinematics, mode: Mode, env: &Environment) -> Capabilities {
        <reference::Reference as FlightModel>::capabilities(p, &(), k, mode, env)
    }
}
