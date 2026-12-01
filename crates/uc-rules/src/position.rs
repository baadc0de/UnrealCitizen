//! Exact positions and velocities on the motion lattice (WP-F4 §2, replacing WP-F1's sixtieths of a millimetre):
//! - a position is one `i128` per axis in **s-units** (1/3,600 µm);
//! - a velocity is one `i64` per axis in **v-units** (1/60 µm/s), so a 60 Hz tick moves a position by its velocity
//!   exactly;
//! - an acceleration in µm/s² changes a velocity by exactly that many v-units per tick.
//!
//! The published millimetre is the Euclidean floor, which makes the representation unique (equal positions hash
//! equally). The admitted range is exactly the positions whose published millimetre fits an `i64`.

/// s-units per millimetre.
pub const PER_MM: i128 = 3_600_000;
/// s-units per published sixtieth of a millimetre (the ABI's legacy `sub_mm`).
pub const PER_SIXTIETH: i128 = PER_MM / 60;
/// v-units per mm/s.
pub const V_PER_MM_S: i64 = 60_000;
/// The least admitted position: its millimetre is `i64::MIN`.
pub const MIN: i128 = i64::MIN as i128 * PER_MM;
/// The greatest admitted position: its millimetre is `i64::MAX`.
pub const MAX: i128 = i64::MAX as i128 * PER_MM + (PER_MM - 1);

pub type Exact = [i128; 3];

/// s-units per micrometre.
pub const PER_UM: i128 = PER_MM / 1000;

/// The exact position of whole micrometres (WP-F3: world placements).
pub fn from_um(um: [i64; 3]) -> Exact {
    um.map(|v| i128::from(v) * PER_UM)
}

/// The exact position of whole millimetres.
pub fn from_mm(mm: [i64; 3]) -> Exact {
    mm.map(|v| i128::from(v) * PER_MM)
}

/// The published millimetre of each axis: the floor of the exact position.
pub fn mm(s: Exact) -> [i64; 3] {
    s.map(|v| v.div_euclid(PER_MM) as i64)
}

/// The position within its published millimetre, in s-units (0 to 3,599,999).
pub fn remainder(s: Exact) -> [i64; 3] {
    s.map(|v| v.rem_euclid(PER_MM) as i64)
}

/// The legacy sub-millimetre part of each axis, in sixtieths (0 to 59): the floor of the remainder.
pub fn sub_mm(s: Exact) -> [i64; 3] {
    s.map(|v| (v.rem_euclid(PER_MM) / PER_SIXTIETH) as i64)
}

/// A velocity in mm/s on the lattice; `None` when it does not fit.
pub fn velocity_from_mm_s(v: [i64; 3]) -> Option<[i64; 3]> {
    Some([
        v[0].checked_mul(V_PER_MM_S)?,
        v[1].checked_mul(V_PER_MM_S)?,
        v[2].checked_mul(V_PER_MM_S)?,
    ])
}

/// A velocity's published mm/s, half away from zero (WP-F4 rounding row 10).
pub fn velocity_mm_s(v: [i64; 3]) -> [i64; 3] {
    v.map(|c| crate::flight::num::div_half_away(i128::from(c), i128::from(V_PER_MM_S)) as i64)
}

pub fn in_range(s: Exact) -> bool {
    s.iter().all(|v| (MIN..=MAX).contains(v))
}

/// One tick of integration: each axis moves by its velocity in s-units, saturating at the admitted range. A position
/// in range plus an `i64` cannot overflow `i128`.
pub fn advance(s: Exact, velocity: [i64; 3]) -> Exact {
    std::array::from_fn(|i| (s[i] + i128::from(velocity[i])).clamp(MIN, MAX))
}

/// Checked component-wise sum; `None` when any axis overflows `i128`.
pub fn add(a: Exact, b: Exact) -> Option<Exact> {
    Some([
        a[0].checked_add(b[0])?,
        a[1].checked_add(b[1])?,
        a[2].checked_add(b[2])?,
    ])
}

/// Checked component-wise difference.
pub fn sub(a: Exact, b: Exact) -> Option<Exact> {
    Some([
        a[0].checked_sub(b[0])?,
        a[1].checked_sub(b[1])?,
        a[2].checked_sub(b[2])?,
    ])
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn floor_and_remainder_are_euclidean() {
        assert_eq!(mm([-1, 0, PER_MM - 1]), [-1, 0, 0]);
        assert_eq!(remainder([-1, 0, PER_MM - 1]), [3_599_999, 0, 3_599_999]);
        assert_eq!(sub_mm([-1, 0, PER_MM - 1]), [59, 0, 59]);
        assert_eq!(mm([-PER_MM, -PER_MM - 1, PER_MM]), [-1, -2, 1]);
        assert_eq!(sub_mm([-PER_MM, -PER_MM - 1, 60_000]), [0, 59, 1]);
    }

    #[test]
    fn one_tick_moves_by_the_velocity_in_s_units() {
        // 1 mm/s for one tick is a sixtieth of a millimetre.
        let v = velocity_from_mm_s([1, -1, 60]).unwrap();
        let s = advance(from_mm([0, 0, 0]), v);
        assert_eq!(s, [60_000, -60_000, PER_MM]);
        assert_eq!(mm(s), [0, -1, 1]);
        assert_eq!(sub_mm(s), [1, 59, 0]);
    }

    #[test]
    fn the_admitted_range_is_the_i64_millimetre() {
        assert_eq!(mm([MIN, MAX, 0]), [i64::MIN, i64::MAX, 0]);
        assert_eq!(MAX - MIN + 1, (1i128 << 64) * PER_MM);
        let s = advance([MAX, MIN, 0], [i64::MAX, i64::MIN, 0]);
        assert_eq!(s, [MAX, MIN, 0]);
        assert!(in_range(s));
        assert!(!in_range([MAX + 1, 0, 0]));
        assert!(!in_range([MIN - 1, 0, 0]));
    }

    #[test]
    fn published_velocity_rounds_half_away() {
        assert_eq!(velocity_mm_s([30_000, -30_000, 29_999]), [1, -1, 0]);
        assert_eq!(velocity_from_mm_s([i64::MAX, 0, 0]), None);
    }
}
