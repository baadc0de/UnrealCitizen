//! The flight envelope decoded from a ship's `flight` section (WP-F4 §4 "Parameters"; WP-F2 §3 frame, axis, port and
//! profile rules), shared by the reference and substitute models. Every value is a record field or a WP-F2 §3
//! declared rule:
//! - speeds: `IFCSParams.scmSpeed`, `maxSpeed`, `boostSpeedForward`, `boostSpeedBackward` (v-units, row 2); boost
//!   lateral speeds are `scmSpeed` × `afterburnLinSpeedMultiplierPositive` / `Negative` of the axis (row 1b);
//! - accelerations: per pack direction, min(Σ `thrustCapacity` of the assigned ports ÷ root mass (row 1),
//!   `linearMaxAcceleration`); boost × `afterburnAccelMultiplierPositive` / `Negative` (row 1b). Port assignment
//!   (WP-F2 §3): `retro` → −X only, `main rear` → +X, otherwise each axis flag;
//! - angular rates: `maxAngularVelocity` (w-units, row 2), boost × `afterburnAngVelocityMultiplier`;
//! - angular accelerations: `rotationMaxAcceleration` (µdeg/s², which is w-units per tick), boost ×
//!   `afterburnAngAccelMultiplier`;
//! - `afterburner`, not `afterburnerNew`; `thrustCapacity`, not `thrustCapacityNew`.
//!
//! Content outside the parameter bounds (2⁴⁰ of each unit; summed thrust 2⁴⁰ mN) is refused.
use super::{PARAM_MAX, num};
use crate::position::V_PER_MM_S;
use uc_pack::flight::{Direction, Flight};

/// Index 0 is SCM's set (SCM, maximum and precision); index 1 is boost's.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Envelope {
    /// v-units.
    pub scm_speed: i64,
    pub max_speed: i64,
    pub boost_forward: i64,
    pub boost_backward: i64,
    /// Boost speed limits along +Y, +Z (indices 1, 2; index 0 unused, `boost_forward` applies).
    pub boost_speed_pos: [i64; 3],
    pub boost_speed_neg: [i64; 3],
    /// µm/s² along +X, +Y, +Z and −X, −Y, −Z, per set.
    pub accel_pos: [[i64; 3]; 2],
    pub accel_neg: [[i64; 3]; 2],
    /// w-units about X, Y, Z, per set.
    pub rate: [[i64; 3]; 2],
    /// w-units per tick, per set.
    pub rate_accel: [[i64; 3]; 2],
}

fn bounded(what: &str, v: Option<i64>) -> Result<i64, String> {
    match v {
        Some(v) if (0..=PARAM_MAX).contains(&v) => Ok(v),
        _ => Err(format!("flight parameter {what} is outside 0..=2^40")),
    }
}

fn index(d: Direction) -> (usize, bool) {
    match d {
        Direction::PosX => (0, true),
        Direction::NegX => (0, false),
        Direction::PosY => (1, true),
        Direction::NegY => (1, false),
        Direction::PosZ => (2, true),
        Direction::NegZ => (2, false),
    }
}

impl Envelope {
    pub fn decode(f: &Flight) -> Result<Self, String> {
        if f.mass_g <= 0 {
            return Err("flight mass must be positive".into());
        }
        let ifcs = &f.ifcs;
        let ab = &ifcs.afterburner;
        let speed = |what, mm_s: i64| bounded(what, mm_s.checked_mul(V_PER_MM_S));
        let scm_speed = speed("scmSpeed", ifcs.scm_speed_mm_s)?;
        let max_speed = speed("maxSpeed", ifcs.max_speed_mm_s)?;
        let boost_forward = speed("boostSpeedForward", ifcs.boost_forward_mm_s)?;
        let boost_backward = speed("boostSpeedBackward", ifcs.boost_backward_mm_s)?;
        let mut boost_speed_pos = [0; 3];
        let mut boost_speed_neg = [0; 3];
        for i in 1..3 {
            boost_speed_pos[i] = bounded("boost lateral speed", num::ppm_half_away(scm_speed, ab.speed_positive_ppm[i]))?;
            boost_speed_neg[i] = bounded("boost lateral speed", num::ppm_half_away(scm_speed, ab.speed_negative_ppm[i]))?;
        }

        // Row 1: summed thrust per pack direction, then ÷ mass.
        let mut thrust = [[0i64; 3]; 2];
        for t in &f.thrusters {
            if t.capacity_mn < 0 {
                return Err(format!("thruster {} has negative capacity", t.port));
            }
            let dirs: Vec<Direction> = if t.retro {
                vec![Direction::NegX]
            } else if t.main_rear {
                vec![Direction::PosX]
            } else {
                t.axes.clone()
            };
            for d in dirs {
                let (i, pos) = index(d);
                let slot = &mut thrust[usize::from(!pos)][i];
                *slot = bounded("summed thrust", slot.checked_add(t.capacity_mn))?;
            }
        }
        let cap = bounded("linearMaxAcceleration", ifcs.linear_max_accel_mm_s2.checked_mul(1000))?;
        let accel = |sum: i64| -> Result<i64, String> {
            let a = num::div_half_away(i128::from(sum) * 1_000_000, i128::from(f.mass_g));
            Ok(bounded("acceleration", i64::try_from(a).ok())?.min(cap))
        };
        let mut accel_pos = [[0; 3]; 2];
        let mut accel_neg = [[0; 3]; 2];
        let mut rate = [[0; 3]; 2];
        let mut rate_accel = [[0; 3]; 2];
        for i in 0..3 {
            accel_pos[0][i] = accel(thrust[0][i])?;
            accel_neg[0][i] = accel(thrust[1][i])?;
            accel_pos[1][i] = bounded("boost acceleration", num::ppm_half_away(accel_pos[0][i], ab.accel_positive_ppm[i]))?;
            accel_neg[1][i] = bounded("boost acceleration", num::ppm_half_away(accel_neg[0][i], ab.accel_negative_ppm[i]))?;
            rate[0][i] = bounded("maxAngularVelocity", ifcs.max_angular_udeg_s[i].checked_mul(60))?;
            rate[1][i] = bounded("boost angular velocity", num::ppm_half_away(rate[0][i], ab.angular_velocity_ppm[i]))?;
            rate_accel[0][i] = bounded("rotationMaxAcceleration", Some(ifcs.rotation_max_accel_udeg_s2[i]))?;
            rate_accel[1][i] = bounded(
                "boost angular acceleration",
                num::ppm_half_away(rate_accel[0][i], ab.angular_accel_ppm[i]),
            )?;
        }
        Ok(Self {
            scm_speed,
            max_speed,
            boost_forward,
            boost_backward,
            boost_speed_pos,
            boost_speed_neg,
            accel_pos,
            accel_neg,
            rate,
            rate_accel,
        })
    }

    /// The body-frame target velocity for a demand (WP-F4 §4 "Target velocity"), v-units.
    pub fn target(&self, d: &super::Demand) -> [i64; 3] {
        use super::Mode;
        match d.mode {
            Mode::Scm => cap(d.linear.map(|l| num::ppm_truncate(self.scm_speed, l)), self.scm_speed),
            Mode::Maximum => cap(d.linear.map(|l| num::ppm_truncate(self.max_speed, l)), self.max_speed),
            Mode::Boost => std::array::from_fn(|i| {
                let l = d.linear[i];
                let limit = match (i, l >= 0) {
                    (0, true) => self.boost_forward,
                    (0, false) => self.boost_backward,
                    (_, true) => self.boost_speed_pos[i],
                    (_, false) => self.boost_speed_neg[i],
                };
                num::ppm_truncate(limit, l)
            }),
            Mode::Precision => d.linear.map(|l| l.clamp(-self.scm_speed, self.scm_speed)),
        }
    }

    /// The angular target about each body axis, w-units (row 3; the boost multiplier is already in the limit).
    pub fn angular_target(&self, d: &super::Demand) -> [i64; 3] {
        let set = d.mode.set();
        std::array::from_fn(|i| num::ppm_truncate(self.rate[set][i], i64::from(d.angular[i])))
    }

    /// The demanded linear fractions (ppm): the demand itself, or a precision target as ppm of the SCM limit.
    pub fn demanded(&self, d: &super::Demand) -> [i32; 6] {
        let mut out = [0; 6];
        for i in 0..3 {
            out[i] = if d.mode == super::Mode::Precision {
                num::fraction_ppm(i128::from(d.linear[i]), self.scm_speed)
            } else {
                d.linear[i] as i32
            };
            out[3 + i] = d.angular[i];
        }
        out
    }

    /// The direction's acceleration limit for a signed body-axis value.
    pub fn limit(&self, set: usize, i: usize, v: i128) -> i64 {
        if v >= 0 { self.accel_pos[set][i] } else { self.accel_neg[set][i] }
    }

    /// `hover_if_turned`: the box's largest corner reaches `|g|` (exact integers, `u128`: three squares of any `i64`
    /// stay below 2¹²⁸).
    pub fn corner_reaches(&self, set: usize, g: [i64; 3]) -> bool {
        let sq = |v: u64| u128::from(v) * u128::from(v);
        let corner: u128 = (0..3)
            .map(|i| sq(self.accel_pos[set][i].max(self.accel_neg[set][i]).unsigned_abs()))
            .sum();
        let g2: u128 = g.iter().map(|&c| sq(c.unsigned_abs())).sum();
        corner >= g2
    }
}

/// The magnitude cap that never overshoots (WP-F4 §4): `L = ⌈√Σt²⌉`; when `L > cap`, each component becomes
/// `t × cap ÷ L`, truncated.
pub fn cap(t: [i64; 3], cap: i64) -> [i64; 3] {
    let s: u128 = t.iter().map(|&c| (i128::from(c) * i128::from(c)) as u128).sum();
    let l = num::ceil_sqrt(s);
    if l <= cap as u128 {
        return t;
    }
    let l = l as i128;
    t.map(|c| (i128::from(c) * i128::from(cap) / l) as i64)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_cap_never_overshoots() {
        assert_eq!(cap([1, 1, 0], 1), [0, 0, 0]);
        assert_eq!(cap([3, 4, 0], 5), [3, 4, 0]);
        assert_eq!(cap([3, 4, 0], 4), [2, 3, 0]);
        let big = (1i64 << 40) - 1;
        let t = cap([big, big, -big], big);
        let s: f64 = t.iter().map(|&c| (c as f64).powi(2)).sum();
        assert!(s.sqrt() <= big as f64);
        for a in 0..40 {
            for b in 0..40 {
                for c in 1..40 {
                    let t = cap([a, -b, 0], c);
                    assert!(t[0] * t[0] + t[1] * t[1] <= c * c, "{a} {b} {c}");
                }
            }
        }
    }
}
