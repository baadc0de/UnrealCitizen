//! Edge, seed and level-of-detail checks on the witness body.
use super::{CORPUS_SEED, Planet, PostAddr, mix};
use crate::{owner, step};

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
