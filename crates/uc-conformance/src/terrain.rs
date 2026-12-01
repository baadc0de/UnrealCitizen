//! WP-F3 PR 2 cross-target witness (`docs/work-packages/WP-F3-world-pack.md` §3, §7): N7's containing-texel
//! projection and the exact height formula (`uc_rules::terrain`) over synthetic directions, hashed into one line that
//! `scripts/check_determinism.ps1` compares between Windows and Linux. The directions cover the seam from both sides,
//! both poles (the south-pole clamp), the octants, near-axis and near-texel-boundary cases, and Lorville's body-frame
//! position; the heights cover the formula's ends and its rounding.
use uc_rules::terrain::{height_um, texel};

/// Pack-basis directions (the body's Cry axes are `K⁻¹` of them).
fn directions() -> Vec<[f64; 3]> {
    let mut d = vec![
        [0.0, 1.0, 0.0],
        [-1e-12, 1.0, 0.0],
        [1e-12, 1.0, 0.0],
        [-5e-324, 1.0, 0.0],
        [0.0, -1.0, 0.0],
        [0.0, 0.0, 1.0],
        [0.0, 0.0, -1.0],
        [1e-9, 1e-9, -1.0],
        [-1e-9, 1e-9, 1.0],
        // Lorville's pivot in Hurston's frame, pack basis (Cry (−328989.165269, −752434.615701, 572120.273853)).
        [-752_434.615_701, -328_989.165_269, 572_120.273_853],
        [1.0, 1.0, 1.0],
        [-1.0, 1.0, -1.0],
        [-1.0, -1.0, 1.0],
        [1.0, -1.0, -1.0],
        [3.0, 4.0, 0.0],
        [1e300, 1e300, 1e300],
        [1e-300, -1e-300, 1e-300],
    ];
    // A sweep across the seam and through the latitudes, in exact binary fractions.
    for i in -8i32..=8 {
        let a = f64::from(i) / 1024.0;
        d.push([a, 1.0, a * 0.5]);
        d.push([1.0, a, -a]);
    }
    d
}

/// One line: `terrain <digest> directions=<n> heights=<n>`.
pub fn witness() -> String {
    let mut h = blake3::Hasher::new();
    let dirs = directions();
    for (w, ht) in [(1024u32, 1024u32), (512, 512), (1023, 511), (1, 1)] {
        for d in &dirs {
            let t = texel(w, ht, *d).map_or([u32::MAX; 2], |(c, r)| [c, r]);
            h.update(&t[0].to_le_bytes());
            h.update(&t[1].to_le_bytes());
        }
    }
    let mut heights = 0;
    for s in [0u16, 1, 16_383, 16_384, 32_767, 32_768, 65_534, 65_535] {
        for (neg, scale) in [(250_000, 4_096_000_000), (0, 1), (1_000_000, i64::MAX), (123_457, 7_777_777)] {
            h.update(&height_um(s, neg, scale).unwrap_or(i64::MIN).to_le_bytes());
            heights += 1;
        }
    }
    format!("terrain {} directions={} heights={heights}", h.finalize(), dirs.len())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_witness_is_stable_in_shape() {
        let w = witness();
        assert!(w.starts_with("terrain ") && w.ends_with(" directions=51 heights=32"), "{w}");
        // Lorville's direction selects N7's centre texel (700, 313) on the 1024 × 1024 map.
        assert_eq!(texel(1024, 1024, [-752_434.615_701, -328_989.165_269, 572_120.273_853]), Some((700, 313)));
    }
}
