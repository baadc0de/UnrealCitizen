//! Seam checks on the two holders and relief error at every detail.
use uc_planet::{Body, Planet, PostAddr, owner, step};

const SEED: u64 = 0x7C3A_91E5_0000_0001;
const MOON: Body = Body {
    id: 2,
    radius_m: 100_000,
    sea_mm: -10_000_000,
    relief_q16: 16384,
};

fn edge_posts(
    k: u8,
    spacing: usize,
    around_texels: bool,
    mut check: impl FnMut(PostAddr, i32, i32),
) {
    let n = 1 << k;
    let mut lines: Vec<u32> = (0..=n).step_by(spacing).collect();
    if around_texels {
        for t in (1024..n).step_by(1024) {
            lines.extend([t - 1, t + 1]);
        }
        lines.extend([1, n - 1]);
    }
    for face in 0..6 {
        for &t in &lines {
            for (i, j, di, dj) in [(0, t, -1, 0), (n, t, 1, 0), (t, 0, 0, -1), (t, n, 0, 1)] {
                check(PostAddr::new(MOON.id, face, k, i, j), di, dj);
            }
        }
    }
}

fn agree(planet: &Planet, detail: u8) {
    edge_posts(planet.k(), 16, true, |a, _, _| {
        assert_eq!(
            planet.post(a, detail),
            planet.post(owner(a), detail),
            "{a:?}"
        );
    });
}

#[test]
fn maps_agree_on_edges() {
    agree(&Planet::new(SEED, MOON).unwrap(), 0);
}

#[test]
fn posts_agree_on_edges() {
    let planet = Planet::new(SEED, MOON).unwrap();
    agree(&planet, planet.k());
}

#[test]
fn steps_across_edges() {
    let planet = Planet::new(SEED, MOON).unwrap();
    let k = planet.k();
    let mut across = [0; 2];
    let mut inside = [0; 2];
    edge_posts(k, 64, false, |a, di, dj| {
        let (_, face, _, i, j) = a.parts();
        let inwards = |offset: i32| {
            PostAddr::new(
                MOON.id,
                face,
                k,
                (i as i32 - di * offset) as u32,
                (j as i32 - dj * offset) as u32,
            )
        };
        let outside = step(a, di, dj);
        for (index, detail) in [0, k].into_iter().enumerate() {
            let h = |at| planet.post(at, detail).height_mm;
            let edge = h(a);
            across[index] = across[index]
                .max((edge - h(outside)).abs())
                .max((edge - h(inwards(1))).abs());
            inside[index] = inside[index].max((h(inwards(1024)) - h(inwards(1025))).abs());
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
    let planet = Planet::new(SEED, MOON).unwrap();
    let k = planet.k();
    let mask = (1 << k) - 1;
    let mut sample = 1u64;
    for q in 0..4000 {
        sample ^= sample << 13;
        sample ^= sample >> 7;
        sample ^= sample << 17;
        let a = PostAddr::new(
            MOON.id,
            (q % 6) as u8,
            k,
            sample as u32 & mask,
            (sample >> 32) as u32 & mask,
        );
        let full = planet.post(a, k).height_mm;
        for d in 0..=k {
            let coarse = planet.post(a, d).height_mm;
            assert!(
                (full - coarse).abs() <= planet.left_out_mm(d),
                "{a:?} detail {d}"
            );
        }
    }

    let big = Planet::new(
        SEED,
        Body {
            radius_m: 1_000_000,
            relief_q16: 65536,
            ..MOON
        },
    )
    .unwrap();
    let expected = [
        0, 35, 140, 430, 1219, 3331, 8972, 24014, 64125, 171088, 456322, 1216947,
    ];
    for dropped in 0..=big.k() {
        assert_eq!(
            big.left_out_mm(big.k() - dropped),
            expected[usize::from(dropped).min(11)]
        );
    }
}

#[test]
fn seeds_use_all_64_bits() {
    let body = Body {
        radius_m: 10_000,
        ..MOON
    };
    let low = Planet::new(0, body).unwrap();
    let high = Planet::new(0x0000_0001_0000_2000, body).unwrap();
    let k = low.k();
    let a = PostAddr::new(body.id, 0, k, (1 << k) / 3, (1 << k) / 5);
    assert_ne!(low.post(a, k), high.post(a, k));
}
