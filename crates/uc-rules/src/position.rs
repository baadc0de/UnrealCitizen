//! Exact positions (WP-F1 §1): one integer per axis in sixtieths of a millimetre, so a tick at 60 Hz moves a position
//! by its velocity in mm/s exactly, with no rounding anywhere. The published millimetre is the Euclidean floor, which
//! makes the representation unique (equal positions hash equally).

/// Sixtieths of a millimetre per millimetre: one tick of a 1 mm/s velocity at 60 Hz.
pub const PER_MM: i128 = 60;
/// The least exact position: its millimetre is `i64::MIN`.
pub const MIN: i128 = i64::MIN as i128 * PER_MM;
/// The greatest exact position: its millimetre is `i64::MAX`.
pub const MAX: i128 = i64::MAX as i128 * PER_MM + (PER_MM - 1);

pub type Exact = [i128; 3];

/// The exact position of whole millimetres.
pub fn from_mm(mm: [i64; 3]) -> Exact {
    mm.map(|v| i128::from(v) * PER_MM)
}

/// The published millimetre of each axis: the floor of the exact position.
pub fn mm(s: Exact) -> [i64; 3] {
    s.map(|v| v.div_euclid(PER_MM) as i64)
}

/// The sub-millimetre part of each axis, in sixtieths (0 to 59).
pub fn sub_mm(s: Exact) -> [i64; 3] {
    s.map(|v| v.rem_euclid(PER_MM) as i64)
}

pub fn in_range(s: Exact) -> bool {
    s.iter().all(|v| (MIN..=MAX).contains(v))
}

/// One tick of integration: each axis moves by its velocity in sixtieths, saturating at the range. A position in range
/// plus an `i64` cannot overflow `i128`.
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
    fn floor_and_sub_millimetre_are_euclidean() {
        assert_eq!(mm([-1, 0, 59]), [-1, 0, 0]);
        assert_eq!(sub_mm([-1, 0, 59]), [59, 0, 59]);
        assert_eq!(mm([-60, -61, 60]), [-1, -2, 1]);
        assert_eq!(sub_mm([-60, -61, 60]), [0, 59, 0]);
    }

    #[test]
    fn one_tick_moves_by_the_velocity_in_sixtieths() {
        let s = advance(from_mm([0, 0, 0]), [30, -30, 60]);
        assert_eq!(s, [30, -30, 60]);
        assert_eq!(mm(s), [0, -1, 1]);
        assert_eq!(sub_mm(s), [30, 30, 0]);
    }

    #[test]
    fn integration_saturates_at_the_range() {
        let s = advance([MAX, MIN, 0], [i64::MAX, i64::MIN, 0]);
        assert_eq!(s, [MAX, MIN, 0]);
        assert_eq!(mm(s), [i64::MAX, i64::MIN, 0]);
        assert!(in_range(s));
        assert!(!in_range([MAX + 1, 0, 0]));
    }
}
