//! Terrain sampling (WP-F3 §3): N7's containing-texel projection and the exact height formula over a `terrain`
//! section. Directions are in the pack basis, relative to the body frame's origin; the body's Cry axes (Z north, the
//! seam at +X) are `K⁻¹` of them. Steps 1–3 run in `f64` through `libm`, as N7's did; the texel index is what crosses
//! targets, and `uc-conformance`'s terrain witness pins it at the seam and the poles. The height is exact integers.
use crate::position::Exact;
use uc_pack::terrain::{Projection, Terrain};

/// The containing texel `(column, row)` of a pack-basis direction, or `None` for a zero or non-finite direction.
pub fn texel(width: u32, height: u32, dir: [f64; 3]) -> Option<(u32, u32)> {
    if width == 0 || height == 0 || dir.iter().any(|c| !c.is_finite()) || dir.iter().all(|&c| c == 0.0) {
        return None;
    }
    // K⁻¹ = K: pack (x, y, z) is Cry (y, x, z).
    let [x, y, z] = [dir[1], dir[0], dir[2]];
    let tau = 2.0 * core::f64::consts::PI;
    let u = libm::fmod(libm::atan2(y, x) / tau + 1.0, 1.0);
    let v = 0.5 - libm::atan2(z, libm::hypot(x, y)) / core::f64::consts::PI;
    // u ∈ [0, 1] and v ∈ [0, 1]: the products are non-negative, so truncation is the floor.
    let col = ((u * f64::from(width)) as u64 % u64::from(width)) as u32;
    let row = ((v * f64::from(height)) as u64).min(u64::from(height) - 1) as u32;
    Some((col, row))
}
/// A pack-basis direction from an exact position (s-units): each component as the nearest `f64`.
pub fn direction(p: Exact) -> [f64; 3] {
    p.map(|c| c as f64)
}
/// The height above the reference sphere, µm, exactly:
/// `round_half_away((sample × 10⁶ − negative_offset × 65,535) × scale_h ÷ (65,535 × 10⁶))`,
/// with `negative_offset` in ppm and `scale_h` in µm. `None` only for a `scale_h` the section would refuse.
pub fn height_um(sample: u16, negative_offset_ppm: i64, scale_h_um: i64) -> Option<i64> {
    let den: i128 = 65_535 * 1_000_000;
    let num = (i128::from(sample) * 1_000_000 - i128::from(negative_offset_ppm) * 65_535).checked_mul(i128::from(scale_h_um))?;
    let (q, r) = (num / den, num % den);
    let q = if 2 * r.abs() >= den { q + num.signum() } else { q };
    i64::try_from(q).ok()
}
/// The sample and height (µm) a direction selects in the section.
pub fn sample(t: &Terrain, dir: [f64; 3]) -> Option<(u16, i64)> {
    match t.projection {
        Projection::N7ContainingTexel => {
            let (col, row) = texel(t.width, t.height, dir)?;
            let s = *t.samples.get(row as usize * t.width as usize + col as usize)?;
            Some((s, height_um(s, t.negative_offset.si, t.scale_h.si)?))
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_height_formula_is_n7s_without_floating_point() {
        // Hurston: negative offset 0.25 (250,000 ppm), scale 4096 m.
        let h = |s| height_um(s, 250_000, 4_096_000_000).unwrap();
        assert_eq!(h(0), -1_024_000_000);
        assert_eq!(h(65_535), 3_072_000_000);
        // 16,384/65,535 − 0.25 = 0.25000381…: 4096 m × that − 1024 m = 0.0156252…m.
        assert_eq!(h(16_384), 15_625);
        // Exact quotients, both signs.
        assert_eq!(height_um(1, 0, 131_070), Some(2));
        assert_eq!(height_um(0, 1, 131_070_000_000), Some(-131_070));
        // Ties go half away from zero, both signs: ±0.5 µm.
        assert_eq!(height_um(65_535, 500_000, 1), Some(1));
        assert_eq!(height_um(0, 500_000, 1), Some(-1));
        // Just inside a tie rounds toward it.
        assert_eq!(height_um(65_534, 500_000, 1), Some(0));
        assert_eq!(height_um(0, 0, i64::MAX), Some(0));
    }

    #[test]
    fn the_seam_and_the_poles() {
        let (w, h) = (1024, 512);
        // Pack (x, y, z) = Cry (y, x, z): Cry +X (the seam) is pack +Y.
        assert_eq!(texel(w, h, [0.0, 1.0, 0.0]), Some((0, 256)));
        // Just south of the seam's west side (Cry y < 0, tiny): u → 1⁻, the last column.
        assert_eq!(texel(w, h, [-1e-9, 1.0, 0.0]), Some((1023, 256)));
        assert_eq!(texel(w, h, [1e-9, 1.0, 0.0]), Some((0, 256)));
        // Cry +Y (east, u = 0.25) is pack +X.
        assert_eq!(texel(w, h, [1.0, 0.0, 0.0]), Some((256, 256)));
        // The north pole is row 0; the south pole clamps to the last row.
        assert_eq!(texel(w, h, [0.0, 0.0, 1.0]), Some((0, 0)));
        assert_eq!(texel(w, h, [0.0, 0.0, -1.0]), Some((0, 511)));
        assert_eq!(texel(w, h, [0.0, 0.0, 0.0]), None);
        assert_eq!(texel(w, h, [f64::NAN, 0.0, 1.0]), None);
    }
}
