//! Exact integer square roots for post distances and weights.

const fn estimates() -> [u64; 4096] {
    let mut result = [0; 4096];
    let mut bin = 1024u64;
    while bin < 4096 {
        let value = (bin << 48).isqrt();
        let derivative = ((1u64 << 46) / bin).isqrt();
        result[bin as usize] = value | (derivative << 32);
        bin += 1;
    }
    result
}

static ESTIMATES: [u64; 4096] = estimates();

#[inline]
pub(super) fn floor_sqrt(n: u64) -> u64 {
    if n < 4096 {
        return n.isqrt();
    }
    // Scale by an even power of two to bring the argument into [1024, 4096).
    // The Q24 tangent misses the root there by less than 2^-17. After
    // rescaling and rounding, one Newton step brings the estimate within
    // one integer of the floor, from above.
    let shift = (n.ilog2() - 10) & !1;
    let fraction = (n << (64 - shift)) >> 40;
    let entry = ESTIMATES[(n >> shift) as usize];
    let value = u64::from(entry as u32);
    let derivative = entry >> 32;
    let seed = ((value + ((derivative * fraction) >> 24)) << (shift / 2)) >> 24;
    let guess = (seed + n / seed) >> 1;
    guess - u64::from(u128::from(guess) * u128::from(guess) > u128::from(n))
}

#[cfg(test)]
mod tests {
    //! Compare the interpolated estimate and correction with the integer root.
    use super::*;
    use crate::hash::mix;

    #[test]
    fn roots_match_at_squares_and_across_magnitudes() {
        for n in 0..4096 {
            assert_eq!(floor_sqrt(n), n.isqrt());
        }
        for k in 0..65_536 {
            let n = mix(k + 1);
            let square = n.isqrt().pow(2);
            for value in [n >> (k % 64), square - 1, square, square + 1] {
                assert_eq!(floor_sqrt(value), value.isqrt(), "{value}");
            }
        }
        assert_eq!(floor_sqrt(u64::MAX), u64::MAX.isqrt());
    }
}
