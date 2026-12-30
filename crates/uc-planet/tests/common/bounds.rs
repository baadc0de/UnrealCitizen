//! Exhaustive finest-post checks of nodes near the edges and gentle-strength knee.
use super::{Node, Planet, PostAddr, mix};

pub(super) fn targeted(planet: &Planet, body: u8) {
    let k = planet.k();
    let level = k - 3;
    let side = 1u32 << level;
    let check = |face, i, j| {
        let node = Node::new(body, face, level, i, j);
        let (lo, hi) = planet.bound(node);
        let mut min = i32::MAX;
        let mut max = i32::MIN;
        for b in 0..=8 {
            for a in 0..=8 {
                let at = PostAddr::new(body, face, k, i * 8 + a, j * 8 + b);
                let h = planet.post(at, k).height_mm;
                min = min.min(h);
                max = max.max(h);
            }
        }
        assert!(
            lo <= min && max <= hi,
            "{node:?}: {min}..={max} outside {lo}..={hi}"
        );
    };
    // At this level a texel spans 128 nodes. Include the narrow strip just past two.
    for face in 0..6 {
        for d in [0, 64, 128, 192, 256, 264, 272, 280, 320, 383] {
            for along in [d, side / 2 + d, side - 1 - d] {
                check(face, d, along);
                check(face, side - 1 - d, along);
                check(face, along, d);
                check(face, along, side - 1 - d);
            }
        }
    }
    let mut found = 0;
    for q in 0..4096 {
        let r = mix(q + 1);
        let face = (r % 6) as u8;
        let (i, j) = (r as u32 % side, (r >> 32) as u32 % side);
        let center = PostAddr::new(body, face, level + 1, i * 2 + 1, j * 2 + 1);
        if (13..=19).contains(&planet.map_amplitude(center)) {
            check(face, i, j);
            found += 1;
            if found == 32 {
                break;
            }
        }
    }
    assert_eq!(found, 32, "nodes in the gentle-strength band");
}
