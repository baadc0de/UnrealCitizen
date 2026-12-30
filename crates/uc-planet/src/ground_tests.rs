//! Edge, seed and level-of-detail checks on the witness body.
use super::{CORPUS_SEED, Planet, PostAddr, mix};
use crate::{Node, PatchFrame, lattice, owner, step};

#[path = "../tests/common/bounds.rs"]
mod tight_bounds;

fn edge_posts(planet: &Planet, mut check: impl FnMut(PostAddr, i32, i32)) {
    let n = 1 << planet.k();
    for face in 0..6 {
        for t in (0..=n).step_by(32) {
            for (i, j, di, dj) in [(0, t, -1, 0), (n, t, 1, 0), (t, 0, 0, -1), (t, n, 0, 1)] {
                check(
                    PostAddr::new(planet.body.id, face, planet.k(), i, j),
                    di,
                    dj,
                );
            }
        }
    }
}

#[test]
fn posts_agree_on_edges() {
    let planet = Planet::corpus(CORPUS_SEED);
    edge_posts(&planet, |a, _, _| {
        for detail in [0, planet.k() - 6, planet.k()] {
            assert_eq!(
                planet.post(a, detail),
                planet.post(owner(a), detail),
                "{a:?} at {detail}"
            );
        }
    });
}

#[test]
fn steps_across_edges() {
    let planet = Planet::corpus(CORPUS_SEED);
    let mut across = [0; 2];
    let mut inside = [0; 2];
    edge_posts(&planet, |a, di, dj| {
        let (body, face, level, i, j) = a.parts();
        let inwards = |offset: i32| {
            PostAddr::new(
                body,
                face,
                level,
                (i as i32 - di * offset) as u32,
                (j as i32 - dj * offset) as u32,
            )
        };
        let control = 2 + (mix(a.0) % ((1 << level) - 3)) as i32;
        for (index, detail) in [0, planet.k()].into_iter().enumerate() {
            let h = |at| planet.post(at, detail).height_mm;
            across[index] = across[index].max((h(step(a, di, dj)) - h(a)).abs());
            inside[index] =
                inside[index].max((h(inwards(control)) - h(inwards(control + 1))).abs());
        }
    });
    for (across, inside) in across.into_iter().zip(inside) {
        assert!(
            2 * across <= 3 * inside,
            "edge step {across} mm, inner step {inside} mm"
        );
    }
}

#[test]
fn coarse_levels_keep_the_table() {
    let planet = Planet::corpus(CORPUS_SEED);
    let k = planet.k();
    let mask = (1 << k) - 1;
    for q in 0..1024 {
        let r = mix(q + 1);
        let a = PostAddr::new(
            planet.body.id,
            (q % 6) as u8,
            k,
            r as u32 & mask,
            (r >> 32) as u32 & mask,
        );
        let full = planet.post(a, k).height_mm;
        for detail in 0..=k {
            let coarse = planet.post(a, detail).height_mm;
            assert!(
                (full - coarse).abs() <= planet.left_out_mm(detail),
                "{a:?} at {detail}: {full} vs {coarse}"
            );
        }
    }
}

#[test]
fn seeds_use_all_64_bits() {
    let low = Planet::corpus(CORPUS_SEED);
    let high = Planet::corpus(CORPUS_SEED ^ (1 << 60));
    let a = PostAddr::new(low.body.id, 0, 8, 77, 134);
    assert_ne!(low.post(a, low.k()), high.post(a, high.k()));
}

#[test]
fn bounds_hold() {
    let mut planet = Planet::corpus(CORPUS_SEED);
    let body = planet.body.id;
    let k = planet.k();
    tight_bounds::targeted(&planet, body);
    for (sea, relief) in [(0, 65_536), (-12_345, 16_384), (99, 0)] {
        planet.body.sea_mm = sea;
        planet.body.relief_q16 = relief;
        for level in [0, 4, 8, k] {
            let size = 1 << (k - level);
            let mask = (1 << level) - 1;
            for q in 0..24 {
                let r = mix(q + 1);
                let (i, j) = (r as u32 & mask, (r >> 32) as u32 & mask);
                let node = Node::new(body, (q % 6) as u8, level, i, j);
                let (lo, hi) = planet.bound(node);
                for (a, b) in [
                    (0, 0),
                    (size, 0),
                    (0, size),
                    (size, size),
                    (size / 2, size / 2),
                ] {
                    let post = PostAddr::new(body, (q % 6) as u8, k, i * size + a, j * size + b);
                    for detail in 0..=k {
                        let h = planet.post(post, detail).height_mm;
                        assert!(
                            (lo..=hi).contains(&h),
                            "{node:?} {post:?} detail {detail}, {h} outside {lo}..={hi}"
                        );
                    }
                }
            }
        }
    }
}

#[test]
fn chunk_alone() {
    let planet = Planet::corpus(CORPUS_SEED);
    let (body, k) = (planet.body.id, planet.k());
    let frame = PatchFrame::new(body, 0, 1, 0, 0);
    let left = planet
        .chunk(frame, Node::new(body, 0, k - 4, 0, 0))
        .unwrap();
    let right = planet
        .chunk(frame, Node::new(body, 0, k - 4, 1, 0))
        .unwrap();
    let [x, y, z, origin] = frame.axes(planet.body.radius_m);
    let expected = |i, j| {
        let address = PostAddr::new(body, 0, k, i, j);
        let d = address.direction();
        let radius =
            i64::from(planet.body.radius_m) * 1000 + i64::from(planet.post(address, k).height_mm);
        let offset = std::array::from_fn(|axis| d[axis] * radius as f64 - origin[axis]);
        [x, y, z].map(|axis| libm::round(lattice::dot(offset, axis)) as i32)
    };
    for (column, chunk) in [(0, left), (16, right)] {
        assert_eq!(chunk.triangles.len(), 512);
        let mut z = (i32::MAX, i32::MIN);
        for j in 0..16 {
            for i in 0..16 {
                let i0 = i + column;
                let [a, b, c, d] = [
                    expected(i0, j),
                    expected(i0 + 1, j),
                    expected(i0 + 1, j + 1),
                    expected(i0, j + 1),
                ];
                let start = (j * 32 + i * 2) as usize;
                assert_eq!(&chunk.triangles[start..start + 2], &[[a, b, c], [a, c, d]]);
                for p in [a, b, c, d] {
                    z = (z.0.min(p[2]), z.1.max(p[2]));
                }
            }
        }
        assert_eq!(chunk.z, z);
    }
    let distant = PatchFrame::new(body, 1, 1, 0, 0);
    assert!(
        planet
            .chunk(distant, Node::new(body, 0, k - 4, 0, 0))
            .is_none()
    );
}

#[test]
fn probe_covers_heights_outside_the_patch_limit() {
    let mut planet = Planet::corpus(CORPUS_SEED);
    let normal = planet.probe_hash();
    planet.body.sea_mm = 100_000_000;
    let frame = PatchFrame::new(planet.body.id, 0, 1, 0, 0);
    let node = Node::new(planet.body.id, 0, planet.k() - 4, 0, 0);
    assert!(planet.chunk(frame, node).is_none());
    assert_ne!(planet.probe_hash(), normal);
}

#[test]
fn post_scales_about_sea_level() {
    let mut planet = Planet::corpus(CORPUS_SEED);
    let at = PostAddr::new(planet.body.id, 0, 8, 77, 134);
    let full = planet.post(at, planet.k()).height_mm;
    assert_ne!(full, 0);
    planet.body.sea_mm = 123_456;
    planet.body.relief_q16 = 32_768;
    assert_eq!(planet.post(at, planet.k()).height_mm, 123_456 + (full >> 1));
    planet.body.relief_q16 = 0;
    assert_eq!(planet.post(at, planet.k()).height_mm, 123_456);
    assert_eq!(planet.left_out_mm(0), 0);
}
