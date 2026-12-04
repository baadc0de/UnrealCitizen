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
    /// The exact product of two `i128` (WP-F6 §11: every such product is below 2²⁵⁴ in magnitude).
    pub fn mul(a: i128, b: i128) -> I256 {
        let m = U256::mul(a.unsigned_abs(), b.unsigned_abs());
        let p = I256(m.0);
        if (a < 0) != (b < 0) { p.neg() } else { p }
    }
    /// A non-negative `U256` as a signed value (callers keep it below 2²⁵⁵).
    pub fn from_u256(v: U256) -> I256 {
        I256(v.0)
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

/// An unsigned 256-bit integer in four little-endian 64-bit limbs (WP-F6 §11): squares and products of `u128`, sums,
/// comparison, and one division routine, [`mul_div`]. Every operation is exact; [`U256::add`] and [`U256::mul`] cannot
/// overflow for the operands the rules give them (each sum of at most three products below 2²⁵²).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct U256(pub [u64; 4]);
impl U256 {
    pub const ZERO: U256 = U256([0; 4]);
    pub fn from_u128(v: u128) -> U256 {
        U256([v as u64, (v >> 64) as u64, 0, 0])
    }
    /// The exact product of two `u128`.
    pub fn mul(a: u128, b: u128) -> U256 {
        let (a, b) = ([a as u64, (a >> 64) as u64], [b as u64, (b >> 64) as u64]);
        let mut out = [0u64; 4];
        for (i, &x) in a.iter().enumerate() {
            let mut carry = 0u128;
            for (j, &y) in b.iter().enumerate() {
                let t = u128::from(x) * u128::from(y) + u128::from(out[i + j]) + carry;
                out[i + j] = t as u64;
                carry = t >> 64;
            }
            out[i + 2] = carry as u64;
        }
        U256(out)
    }
    pub fn square(a: u128) -> U256 {
        U256::mul(a, a)
    }
    /// `self + o`; `None` on overflow.
    pub fn checked_add(self, o: U256) -> Option<U256> {
        let mut out = [0u64; 4];
        let mut carry = 0u128;
        for (i, limb) in out.iter_mut().enumerate() {
            let s = u128::from(self.0[i]) + u128::from(o.0[i]) + carry;
            *limb = s as u64;
            carry = s >> 64;
        }
        (carry == 0).then_some(U256(out))
    }
    /// `self + o` for operands whose sum the caller has bounded below 2²⁵⁶.
    pub fn add(self, o: U256) -> U256 {
        self.checked_add(o).expect("a bounded 256-bit sum")
    }
    /// `self − o`; `None` when `o > self`.
    pub fn checked_sub(self, o: U256) -> Option<U256> {
        if o > self {
            return None;
        }
        let mut out = [0u64; 4];
        let mut borrow = 0i128;
        for (i, limb) in out.iter_mut().enumerate() {
            let d = i128::from(self.0[i]) - i128::from(o.0[i]) - borrow;
            *limb = d as u64;
            borrow = i128::from(d < 0);
        }
        Some(U256(out))
    }
    /// `self × 2ⁿ`, `n < 256`, bits shifted out discarded.
    pub fn shl(self, n: u32) -> U256 {
        U256(I256(self.0).shl(n).0)
    }
    /// `⌊self ÷ 2ⁿ⌋`, `n < 256`.
    pub fn shr(self, n: u32) -> U256 {
        let (words, bits) = ((n / 64) as usize, n % 64);
        let mut out = [0u64; 4];
        for (i, o) in out.iter_mut().enumerate().take(4 - words) {
            let lo = self.0[i + words];
            *o = lo >> bits;
            if bits > 0 && i + words + 1 < 4 {
                *o |= self.0[i + words + 1] << (64 - bits);
            }
        }
        U256(out)
    }
    /// The value as a `u128`, when it fits.
    pub fn to_u128(self) -> Option<u128> {
        (self.0[2] == 0 && self.0[3] == 0).then(|| u128::from(self.0[0]) | (u128::from(self.0[1]) << 64))
    }
    pub fn bits(self) -> u32 {
        (0..4).rev().find(|&i| self.0[i] != 0).map_or(0, |i| 64 * i as u32 + 64 - self.0[i].leading_zeros())
    }
    /// `(⌊self ÷ d⌋, self mod d)` for a positive `d` (Knuth's algorithm D on 64-bit limbs); the quotient is `None` when
    /// it does not fit a `u128`.
    pub fn div_rem(self, d: u128) -> (Option<u128>, u128) {
        assert!(d > 0, "a positive divisor");
        let mut q = [0u64; 4];
        let r;
        if d >> 64 == 0 {
            // Short division by one limb.
            let d = d as u64;
            let mut rem = 0u128;
            for i in (0..4).rev() {
                let cur = (rem << 64) | u128::from(self.0[i]);
                q[i] = (cur / u128::from(d)) as u64;
                rem = cur % u128::from(d);
            }
            r = rem;
        } else {
            // Two-limb divisor, normalised so its top bit is set.
            let s = ((d >> 64) as u64).leading_zeros();
            let dn = d << s;
            let v = [dn as u64, (dn >> 64) as u64];
            let mut u = [0u64; 5];
            u[4] = if s == 0 { 0 } else { self.0[3] >> (64 - s) };
            for i in (1..4).rev() {
                u[i] = if s == 0 { self.0[i] } else { (self.0[i] << s) | (self.0[i - 1] >> (64 - s)) };
            }
            u[0] = self.0[0] << s;
            let b = 1u128 << 64;
            for j in (0..=2).rev() {
                let num = (u128::from(u[j + 2]) << 64) | u128::from(u[j + 1]);
                let mut qhat = num / u128::from(v[1]);
                let mut rhat = num % u128::from(v[1]);
                while qhat >= b || qhat * u128::from(v[0]) > ((rhat << 64) | u128::from(u[j])) {
                    qhat -= 1;
                    rhat += u128::from(v[1]);
                    if rhat >= b {
                        break;
                    }
                }
                // Multiply and subtract.
                let mut borrow: i128 = 0;
                let mut carry: u128 = 0;
                for i in 0..2 {
                    let p = qhat * u128::from(v[i]) + carry;
                    carry = p >> 64;
                    let t = i128::from(u[i + j]) - borrow - i128::from(p as u64);
                    u[i + j] = t as u64;
                    borrow = i128::from(t < 0);
                }
                let t = i128::from(u[j + 2]) - borrow - carry as i128;
                u[j + 2] = t as u64;
                q[j] = qhat as u64;
                if t < 0 {
                    // Add back.
                    q[j] = q[j].wrapping_sub(1);
                    let mut c = 0u128;
                    for i in 0..2 {
                        let s2 = u128::from(u[i + j]) + u128::from(v[i]) + c;
                        u[i + j] = s2 as u64;
                        c = s2 >> 64;
                    }
                    u[j + 2] = u[j + 2].wrapping_add(c as u64);
                }
            }
            let rn = u128::from(u[0]) | (u128::from(u[1]) << 64);
            r = if s == 0 { rn } else { (rn >> s) | (u128::from(u[2]) << (128 - s)) };
        }
        (U256(q).to_u128(), r)
    }
}
impl PartialOrd for U256 {
    fn partial_cmp(&self, o: &Self) -> Option<std::cmp::Ordering> {
        Some(self.cmp(o))
    }
}
impl Ord for U256 {
    fn cmp(&self, o: &Self) -> std::cmp::Ordering {
        self.0.iter().rev().cmp(o.0.iter().rev())
    }
}

/// How [`mul_div`] rounds its quotient.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Rounding {
    Floor,
    HalfAway,
}

/// `a × b ÷ d`, exactly, rounded as asked (WP-F6 §11: the stage-two speeds half away, row F6-4; the positions `Z`
/// floored, row F6-5): the 256-bit product of two non-negative `u128` divided by a positive `u128` by long division.
/// The caller bounds the quotient below 2¹²⁸.
pub fn mul_div(a: u128, b: u128, d: u128, rounding: Rounding) -> u128 {
    let (q, r) = U256::mul(a, b).div_rem(d);
    let q = q.expect("a quotient below 2¹²⁸");
    match rounding {
        Rounding::Floor => q,
        Rounding::HalfAway => q + u128::from(r >= d - r),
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
