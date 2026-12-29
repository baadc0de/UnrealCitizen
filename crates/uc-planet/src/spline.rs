//! Tensor-product Catmull–Rom with one rounding after both axes.

pub(crate) fn weights(f: i64) -> [i64; 4] {
    let f2 = f * f;
    let f3 = f2 * f;
    [
        -f3 + 2048 * f2 - 1048576 * f,
        3 * f3 - 5120 * f2 + 2147483648,
        -3 * f3 + 4096 * f2 + 1048576 * f,
        f3 - 1024 * f2,
    ]
}

/// Interpolate three interleaved channels. The first texel is at (ti-1, tj-1).
pub(crate) fn sample(texels: &[[i32; 3]], stride: usize, wi: [i64; 4], wj: [i64; 4]) -> [i64; 3] {
    let mut sums = [0i128; 3];
    for (a, weight) in wi.into_iter().enumerate() {
        let mut column = [0i64; 3];
        for (&texel, w) in texels[a * stride..a * stride + 4].iter().zip(wj) {
            for channel in 0..3 {
                column[channel] += w * i64::from(texel[channel]);
            }
        }
        for channel in 0..3 {
            sums[channel] += i128::from(weight) * i128::from(column[channel]);
        }
    }
    sums.map(|s| ((s + (1 << 61)) >> 62) as i64)
}

#[cfg(test)]
mod tests {
    //! Spline weight vectors at a texel offset and at the midpoint.
    use super::weights;

    #[test]
    fn vectors() {
        assert_eq!(weights(1), [-1046529, 2147478531, 1052669, -1023]);
        assert_eq!(
            weights(512),
            [-134217728, 1207959552, 1207959552, -134217728]
        );
    }
}
