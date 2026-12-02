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

/// A signed 256-bit integer, two's complement in four little-endian 64-bit limbs: the exact sign of the curve
/// bisection (WP-F5 §5.4, row F5-11). Only what that sign needs: construction, negation, addition, multiplication of a
/// non-negative value by a `u64`, a left shift, and the sign. Callers keep every value inside ±2²⁵⁵; nothing here
/// detects overflow.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct I256([u64; 4]);
impl I256 {
    pub const ZERO: I256 = I256([0; 4]);
    pub fn from_u128(v: u128) -> I256 {
        I256([v as u64, (v >> 64) as u64, 0, 0])
    }
    pub fn from_i128(v: i128) -> I256 {
        let m = I256::from_u128(v.unsigned_abs());
        if v < 0 { m.neg() } else { m }
    }
    pub fn neg(self) -> I256 {
        I256(self.0.map(|l| !l)).add(I256::from_u128(1))
    }
    pub fn add(self, o: I256) -> I256 {
        let mut out = [0u64; 4];
        let mut carry = 0u128;
        for (i, limb) in out.iter_mut().enumerate() {
            let s = u128::from(self.0[i]) + u128::from(o.0[i]) + carry;
            *limb = s as u64;
            carry = s >> 64;
        }
        I256(out)
    }
    pub fn sub(self, o: I256) -> I256 {
        self.add(o.neg())
    }
    /// `self × k` for a non-negative `self`.
    pub fn mul_u64(self, k: u64) -> I256 {
        debug_assert!(!self.is_negative());
        let mut out = [0u64; 4];
        let mut carry = 0u128;
        for (i, limb) in out.iter_mut().enumerate() {
            let p = u128::from(self.0[i]) * u128::from(k) + carry;
            *limb = p as u64;
            carry = p >> 64;
        }
        I256(out)
    }
    /// `self × 2ⁿ`, `n < 256` (two's complement: exact for negative values too while the result fits).
    pub fn shl(self, n: u32) -> I256 {
        debug_assert!(n < 256);
        let (words, bits) = ((n / 64) as usize, n % 64);
        let mut out = [0u64; 4];
        for i in (words..4).rev() {
            let lo = self.0[i - words];
            out[i] = lo << bits;
            if bits > 0 && i > words {
                out[i] |= self.0[i - words - 1] >> (64 - bits);
            }
        }
        I256(out)
    }
    pub fn is_negative(self) -> bool {
        self.0[3] >> 63 == 1
    }
    /// −1, 0 or 1.
    pub fn signum(self) -> i32 {
        if self.is_negative() {
            -1
        } else if self == I256::ZERO {
            0
        } else {
            1
        }
    }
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
    fn i256_arithmetic_is_exact_at_its_extremes() {
        let big = (1u128 << 127) - 1;
        let a = I256::from_u128(big).mul_u64(u64::MAX).mul_u64(1 << 60);
        assert!(!a.is_negative() && a.signum() == 1);
        assert_eq!(a.sub(a), I256::ZERO);
        assert_eq!(I256::from_i128(-5).add(I256::from_i128(5)), I256::ZERO);
        assert_eq!(I256::from_i128(-3).shl(200).signum(), -1);
        assert_eq!(I256::from_i128(-3).shl(70), I256::from_i128(-3 << 60).shl(10));
        assert_eq!(I256::from_i128(1).shl(254).sub(I256::from_i128(1).shl(254)), I256::ZERO);
        assert_eq!(I256::from_u128(u128::MAX).add(I256::from_u128(1)), I256::from_u128(1).shl(128));
        assert_eq!(I256::from_i128(i128::MIN).neg().neg(), I256::from_i128(i128::MIN));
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
