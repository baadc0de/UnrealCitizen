//! The substitute flight model (WP-F4 §5 "Seam"; WP-F5 §5.5): a damped tracker that exercises the seam with a second
//! model whose state is not empty. It reads the same envelope as the reference model, closes half of each error per
//! tick, and carries its last body-frame error and a step counter in its state. Production never instantiates it; it
//! lives in `uc-rules` so its source is in the rules digest.
//!
//! It reads the environment sample as the reference model does: gravity as F4 had it, and the density through a trivial
//! linear damping of its own (declared, §5.5), so a test proves that the atmosphere crosses the seam to a second model.
//! It has no aerodynamics. With `u_air` the air-relative velocity in body axes (row 6, `i128`):
//! - **hold branch** (every `|e_i| ≤ 1` and the exact gravity test passes): the damping acts on the airflow the hold
//!   keeps, `w = u_air`. Zero damping is `Linear::Hold`, as in F4 (a ship hovering in still air holds); otherwise
//!   `Change(k + d)`, `k` the hold's own compensation `−g_b` clamped to the box;
//! - **tracker branch:** F4's tracker change `c`, and the damping on what airflow the step leaves,
//!   `w = u_air + c + g_b`; `Change(c + d)`;
//! - **the impulse** `d_i = −(density · w_i) ÷ 2³⁰`, truncated, clamped between `−w_i` and 0 and then to `±2⁴⁰`: it never
//!   reverses the airflow on the body axes (nothing is claimed in the parent frame).
//!
//! It requires flight schema 2 like the reference model; its tag is `SUB` version 2.
use super::{
    Actuation, Capabilities, Demand, Environment, FlightModel, Kinematics, Linear, Mode, Step, num,
    reference::{self, Params},
};
use crate::content::Content;
use uc_core::ruleset::CodecError;
use uc_pack::Kind as SectionKind;

pub struct Substitute;

/// "SUB" and version 2 (WP-F5 PR 2: flight schema 2 and the density's damping; version 1 was WP-F4's).
pub const TAG: u32 = 0x5355_4202;

/// The damping's divisor: `d = −(density · w) ÷ 2³⁰` (density in mg/m³, `w` in v-units).
pub const DAMPING_SHIFT: u32 = 30;
/// The impulse's cap per body axis, v-units.
pub const DAMPING_MAX: i128 = 1 << 40;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Tracker {
    /// The last body-frame velocity error, v-units (saturated at `i64`).
    pub last_error: [i64; 3],
    pub steps: u64,
}

/// The damping impulse for the airflow `w` (body axes, v-units, below 2⁶⁶) in air of `density` mg/m³ (at most 2⁴⁰, so
/// the product stays below 2¹⁰⁷): truncated, clamped between `−w_i` and 0, then to `±2⁴⁰` (§5.5).
pub fn damping(density: i64, w: [i128; 3]) -> [i128; 3] {
    std::array::from_fn(|i| {
        let d = -(i128::from(density) * w[i]) / (1i128 << DAMPING_SHIFT);
        let d = match w[i] {
            v if v > 0 => d.clamp(-v, 0),
            v if v < 0 => d.clamp(0, -v),
            _ => 0,
        };
        d.clamp(-DAMPING_MAX, DAMPING_MAX)
    })
}

impl FlightModel for Substitute {
    const TAG: u32 = TAG;
    type Params = Params;
    type State = Tracker;

    fn required() -> &'static [(SectionKind, u32)] {
        &[(SectionKind::Flight, 2)]
    }
    fn params(content: &Content, ordinal: u32) -> Result<Params, String> {
        <reference::Reference as FlightModel>::params(content, ordinal)
    }
    fn initial(_: &Params) -> Tracker {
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

    fn step(params: &Params, s: &Tracker, k: &Kinematics, d: &Demand, env: &Environment) -> Step<Tracker> {
        let p = &params.envelope;
        let set = d.mode.set();
        let t = p.target(d);
        let (u, gb) = reference::body(k, env);
        let u_air = reference::airflow(k, env);
        let e: [i128; 3] = std::array::from_fn(|i| i128::from(t[i]) - u[i]);
        let mut applied = [0i32; 6];
        let box_of = |v: i128, i: usize| v.clamp(-i128::from(p.accel_neg[set][i]), i128::from(p.accel_pos[set][i]));
        let linear = if e.iter().all(|v| v.abs() <= 1) && reference::bears_gravity(p, k, env, set) {
            applied[..3].copy_from_slice(&reference::hold_applied(p, set, gb.map(|g| -g)));
            let damp = damping(env.density, u_air);
            if damp == [0; 3] {
                Linear::Hold
            } else {
                // The hold's own compensation, clamped to the box, with the impulse (each below 2⁴¹).
                Linear::Change(std::array::from_fn(|i| (box_of(-gb[i], i) + damp[i]) as i64))
            }
        } else {
            let c: [i128; 3] = std::array::from_fn(|i| box_of(num::div_half_away(e[i], 2) - gb[i], i));
            for i in 0..3 {
                applied[i] = num::fraction_ppm(c[i], p.limit(set, i, c[i]));
            }
            let w: [i128; 3] = std::array::from_fn(|i| u_air[i] + c[i] + gb[i]);
            let damp = damping(env.density, w);
            Linear::Change(std::array::from_fn(|i| (c[i] + damp[i]) as i64))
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
    fn capabilities(p: &Params, _: &Tracker, k: &Kinematics, mode: Mode, env: &Environment) -> Capabilities {
        <reference::Reference as FlightModel>::capabilities(p, &(), k, mode, env)
    }
}
