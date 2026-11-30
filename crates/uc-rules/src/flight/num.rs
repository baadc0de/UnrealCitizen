//! Integer rounding helpers for the flight rules (WP-F4 §2 "Every operation that rounds"). "Half away" rounds to the
//! nearest integer with ties away from zero; "truncate" rounds toward zero (Rust's `/`).

/// `n ÷ d` rounded half away from zero. `d` must be positive.
pub fn div_half_away(n: i128, d: i128) -> i128 {
    debug_assert!(d > 0);
    let a = n.unsigned_abs();
    let d = d as u128;
    let q = (a / d + u128::from((a % d) * 2 >= d)) as i128;
    if n < 0 { -q } else { q }
}

/// `⌈√s⌉`: the floor integer square root, plus one unless its square is exact.
pub fn ceil_sqrt(s: u128) -> u128 {
    let r = s.isqrt();
    if r * r == s { r } else { r + 1 }
}

/// `limit × ppm ÷ 10⁶`, half away (WP-F4 row 1b); `None` when the product overflows.
pub fn ppm_half_away(limit: i64, ppm: i64) -> Option<i64> {
    let p = i128::from(limit).checked_mul(i128::from(ppm))?;
    i64::try_from(div_half_away(p, 1_000_000)).ok()
}

/// `value × ppm ÷ 10⁶`, truncated toward zero (WP-F4 row 3).
pub fn ppm_truncate(value: i64, ppm: i64) -> i64 {
    (i128::from(value) * i128::from(ppm) / 1_000_000) as i64
}

/// `part ÷ whole` in signed ppm, truncated and saturated at ±10⁶; a zero `whole` gives 0 (WP-F4 row 11).
pub fn fraction_ppm(part: i128, whole: i64) -> i32 {
    if whole <= 0 {
        return 0;
    }
    (part.saturating_mul(1_000_000) / i128::from(whole)).clamp(-1_000_000, 1_000_000) as i32
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn half_away_ties_go_away_from_zero() {
        assert_eq!(div_half_away(5, 2), 3);
        assert_eq!(div_half_away(-5, 2), -3);
        assert_eq!(div_half_away(4, 3), 1);
        assert_eq!(div_half_away(-4, 3), -1);
        assert_eq!(div_half_away(3, 2), 2);
        assert_eq!(div_half_away(1, 3), 0);
        assert_eq!(div_half_away(i128::MIN + 1, 1), i128::MIN + 1);
    }

    #[test]
    fn ceil_sqrt_is_exact_on_squares() {
        assert_eq!(ceil_sqrt(0), 0);
        assert_eq!(ceil_sqrt(1), 1);
        assert_eq!(ceil_sqrt(2), 2);
        assert_eq!(ceil_sqrt(16), 4);
        assert_eq!(ceil_sqrt(17), 5);
        let big = (1u128 << 60) - 1;
        assert_eq!(ceil_sqrt(big * big), big);
        assert_eq!(ceil_sqrt(big * big + 1), big + 1);
    }

    #[test]
    fn ppm_rounding() {
        assert_eq!(ppm_half_away(60, 1_500_000), Some(90));
        assert_eq!(ppm_half_away(1, 500_000), Some(1));
        assert_eq!(ppm_truncate(90, 12_500), 1);
        assert_eq!(ppm_truncate(-90, 12_500), -1);
        assert_eq!(ppm_truncate(60, 12_500), 0);
        assert_eq!(fraction_ppm(5, 10), 500_000);
        assert_eq!(fraction_ppm(-50, 10), -1_000_000);
        assert_eq!(fraction_ppm(5, 0), 0);
    }
}
