//! WP-F8 §4.2 and the facing rows: input to desired velocity, and the walker's facing in its frame.
//!
//! - F8-3: a facing `ψ` (µdeg) gives the facing vectors `F = (cos ψ, sin ψ, 0)`, `R = (−sin ψ, cos ψ, 0)` in ppm and the
//!   yaw quaternion `(0, 0, sin ψ/2, cos ψ/2) · 2³⁰`, each half away from zero in binary64 (`libm`), the quaternion in
//!   F4 row 8's canonical sign.
//! - F8-4: the direction normalised by `⌈√(f² + r²)⌉` when longer than 10⁶ ppm, and `v_des` truncated.
//! - F8-5: the inertia step `round((v_des − u) · k_i ÷ (6 · 10⁷))`, half away from zero, exact in `i128`.
//! - F8-12: a facing from a direction, `atan2` to µdeg, half away, mod 360°.
use crate::flight::Quat;
use crate::flight::num::div_half_away;
use crate::registry::Input;

/// A full turn, µdeg.
pub const TURN_UDEG: i64 = 360_000_000;
/// v-units per µm/s (a v-unit is 1/60 µm/s).
pub const V_PER_UM_S: i64 = 60;
/// The velocity bound per axis (§3.4, §9.2): ±100 m/s in v-units.
pub const VEL_MAX: i64 = 6_000_000_000;

fn radians(udeg: u32) -> f64 {
    f64::from(udeg) * (core::f64::consts::PI / 180_000_000.0)
}

/// F8-3: the facing vectors in ppm, `(F, R)` as `([F_x, F_y], [R_x, R_y])`.
pub fn facing_vectors(facing: u32) -> ([i64; 2], [i64; 2]) {
    let psi = radians(facing);
    let (c, s) = (libm::round(libm::cos(psi) * 1e6) as i64, libm::round(libm::sin(psi) * 1e6) as i64);
    ([c, s], [-s, c])
}

/// F8-3: the yaw quaternion of a facing, canonical.
pub fn facing_quat(facing: u32) -> Quat {
    let half = radians(facing) * 0.5;
    let one = f64::from(1u32 << 30);
    let z = libm::round(libm::sin(half) * one) as i32;
    let w = libm::round(libm::cos(half) * one) as i32;
    // F4 row 8's canonical sign: w > 0, or w = 0 and the first non-zero component positive.
    if w > 0 || (w == 0 && z > 0) { Quat([0, 0, z, w]) } else { Quat([0, 0, -z, -w]) }
}

/// F8-12: a facing from an angle in radians, µdeg half away from zero, mod 360°.
pub fn facing_of_radians(psi: f64) -> u32 {
    let udeg = libm::round(psi * (180_000_000.0 / core::f64::consts::PI)) as i64;
    udeg.rem_euclid(TURN_UDEG) as u32
}

/// F8-12: a facing from a direction's frame-XY components; `None` when the direction is near vertical (`|xy|` below
/// 10⁻⁶ of its length).
pub fn facing_of_direction(v: [f64; 3]) -> Option<u32> {
    let xy = libm::sqrt(v[0] * v[0] + v[1] * v[1]);
    let len = libm::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    (len > 0.0 && xy >= 1e-6 * len).then(|| facing_of_radians(libm::atan2(v[1], v[0])))
}

/// §7.1: a `UC_CREATE` orientation for a walker: F4's conversion first, then a pure yaw required (`x = y = 0`), its yaw
/// as the facing. `None` refuses the create.
pub fn facing_of_create(raw: [i32; 4]) -> Option<u32> {
    let q = Quat::from_raw(raw)?;
    let [x, y, z, w] = q.0;
    if x != 0 || y != 0 {
        return None;
    }
    Some(facing_of_radians(2.0 * libm::atan2(f64::from(z), f64::from(w))))
}

/// The gait speed in µm/s (§4.2): a zero speed falls back to the nearest lower nonzero gait, else `defaultSpeed`.
pub fn gait_speed(speeds: &[u32; 7], gait: u32) -> u32 {
    let g = (gait as usize).min(5);
    (0..=g).rev().map(|k| speeds[k]).find(|&s| s != 0).unwrap_or(speeds[6])
}

/// The direction scale (Declared selection, §4.2), ppm: forward 10⁶; forward with strafe `strafeForwardSpeedScale`;
/// strafe alone `strafeSpeedScale`; backward `backwardSpeedScale`.
pub fn direction_scale(modifiers: &[u32; 4], m: [i64; 2]) -> i64 {
    let [f, r] = m;
    i64::from(if f > 0 && r == 0 {
        1_000_000
    } else if f > 0 {
        modifiers[1]
    } else if f == 0 && r != 0 {
        modifiers[0]
    } else if f < 0 {
        modifiers[2]
    } else {
        0
    })
}

/// The least integer at least `√n` (`n ≥ 0`).
pub fn isqrt_up(n: i128) -> i128 {
    let mut x = libm::sqrt(n as f64) as i128;
    while x * x > n {
        x -= 1;
    }
    while x * x < n {
        x += 1;
    }
    x
}
/// The greatest integer at most `√n` (`n ≥ 0`).
pub fn isqrt_down(n: i128) -> i128 {
    let mut x = libm::sqrt(n as f64) as i128;
    while x * x > n {
        x -= 1;
    }
    while (x + 1) * (x + 1) <= n {
        x += 1;
    }
    x
}

/// F8-4: the move direction, normalised when longer than 10⁶ ppm: `⌊m · 10⁶ ÷ ⌈√(f² + r²)⌉⌋` (toward zero).
pub fn direction(m: [i32; 2]) -> [i64; 2] {
    let (f, r) = (i64::from(m[0]), i64::from(m[1]));
    let n2 = i128::from(f) * i128::from(f) + i128::from(r) * i128::from(r);
    if n2 <= 1_000_000_000_000 {
        return [f, r];
    }
    let n = isqrt_up(n2);
    [(i128::from(f) * 1_000_000 / n) as i64, (i128::from(r) * 1_000_000 / n) as i64]
}

/// §4.2: the desired velocity in frame axes (v-units, horizontal): `⌊s · c ÷ 10⁶⌋ · (f F + r R) ÷ 10¹²` per axis,
/// truncated. `speeds` and `modifiers` are the stance's rows.
pub fn desired(input: &Input, facing: u32, speeds: &[u32; 7], modifiers: &[u32; 4]) -> [i64; 2] {
    let m = direction(input.move_ppm);
    if m == [0, 0] {
        return [0, 0];
    }
    let s = i128::from(gait_speed(speeds, input.gait)) * i128::from(V_PER_UM_S);
    let c = i128::from(direction_scale(modifiers, m));
    let k = s * c / 1_000_000;
    let (fv, rv) = facing_vectors(facing);
    std::array::from_fn(|i| {
        let dir = i128::from(m[0]) * i128::from(fv[i]) + i128::from(m[1]) * i128::from(rv[i]);
        (k * dir / 1_000_000_000_000) as i64
    })
}

/// F8-5: one inertia step of `u` toward `v` at `k_i` ppm of 1/s, rounded half away from zero.
pub fn inertia_step(u: i64, v: i64, k_i: u32) -> i64 {
    let step = div_half_away((i128::from(v) - i128::from(u)) * i128::from(k_i), 60_000_000);
    (i128::from(u) + step) as i64
}

/// F8-6: the jump impulse `60 · ⌊√(2 · |g_z| · h)⌋` in v-units (`h` µm, `g_z` µm/s²).
pub fn jump_impulse(g_z: i64, height_um: u32) -> i64 {
    let radicand = 2 * i128::from(g_z.unsigned_abs() as i64) * i128::from(height_um);
    (60 * isqrt_down(radicand)) as i64
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The §4.3 witness: `v_j` = 187,925,460 v-units under −9.81 m/s² for a 0.5 m jump.
    #[test]
    fn the_jump_witness() {
        assert_eq!(jump_impulse(-9_810_000, 500_000), 187_925_460);
    }

    /// F8-5's rounding (finding r29-k4, r31-6): signed half ties at 30/s, 0.4 and 0.6 at 36/s, the endpoints.
    #[test]
    fn the_inertia_step_rounds_half_away() {
        assert_eq!(inertia_step(0, 3, 30_000_000), 2);
        assert_eq!(inertia_step(0, -3, 30_000_000), -2);
        assert_eq!(inertia_step(0, 4, 36_000_000), 2);
        assert_eq!(inertia_step(5, 4, 36_000_000), 4);
        assert_eq!(inertia_step(3, -1, 36_000_000), 1);
        assert_eq!(inertia_step(-3, 1, 36_000_000), -1);
        assert_eq!(inertia_step(0, 1, 36_000_000), 1);
        assert_eq!(inertia_step(0, -1, 36_000_000), -1);
        assert_eq!(inertia_step(0, 1_000, 60_000_000), 1_000);
        assert_eq!(inertia_step(0, 12, 25_000_000), 5);
    }

    /// F8-3 and F8-12: the identity, a quarter turn, and F4's `[0, 0, 1, 2³⁰]` (facing 0, the identity orientation).
    #[test]
    fn facings_round_trip() {
        assert_eq!(facing_quat(0), Quat::IDENTITY);
        assert_eq!(facing_vectors(90_000_000), ([0, 1_000_000], [-1_000_000, 0]));
        assert_eq!(facing_of_create([0, 0, 1, 1 << 30]), Some(0));
        assert_eq!(facing_of_create([0; 4]), Some(0));
        assert_eq!(facing_of_create([1, 0, 0, 1 << 30]), None);
        let q = facing_quat(270_000_000);
        assert_eq!(facing_of_create(q.0), Some(270_000_000));
        assert!(q.is_canonical());
    }

    /// The gait conversion (finding r29-k8): `s` is 60 × the stored µm/s, exact.
    #[test]
    fn the_gait_conversion_is_a_multiplication() {
        let speeds = [900_000, 1_400_000, 2_250_000, 3_400_000, 7_200_001, 7_200_000, 3_400_000];
        let input = Input {
            move_ppm: [1_000_000, 0],
            facing: 0,
            gait: 4,
            jump_seq: 0,
            crouch: 0,
            hold_ticks: 1,
            frame: 0,
            membership: 1,
            pose_epoch: 1,
            latched_at: 0,
        };
        assert_eq!(desired(&input, 0, &speeds, &[750_000, 750_000, 750_000, 0]), [432_000_060, 0]);
    }
}
