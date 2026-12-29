//! Post height vectors independently calculated for WP-W7.
use uc_planet::{Body, Planet, PostAddr};

const SEED: u64 = 0x7C3A_91E5_0000_0001;

fn check(body: Body, k: u8, expected: [[i32; 3]; 4]) {
    let planet = Planet::new(SEED, body).unwrap();
    assert_eq!(planet.k(), k);
    let n = 1 << k;
    let (i, j) = (n / 3, n / 5);
    for ((face, i, j), heights) in [(0, i, j), (5, i, j), (0, 0, j), (0, 0, 0)]
        .into_iter()
        .zip(expected)
    {
        let a = PostAddr::new(body.id, face, k, i, j);
        assert_eq!(
            [k, k - 6, 0].map(|d| planet.post(a, d).height_mm),
            heights,
            "{a:?}"
        );
    }
}

#[test]
fn vectors() {
    check(
        Body {
            id: 1,
            radius_m: 10_000,
            sea_mm: 0,
            relief_q16: 4096,
        },
        14,
        [
            [163486, 163343, 149278],
            [57581, 57577, 43326],
            [47605, 47487, 49606],
            [-29077, -29038, -28531],
        ],
    );
    check(
        Body {
            id: 2,
            radius_m: 100_000,
            sea_mm: -10_000_000,
            relief_q16: 16384,
        },
        18,
        [
            [-102914, -102956, -101542],
            [174593, 174378, 160677],
            [-221403, -221411, -215827],
            [-274370, -274393, -275735],
        ],
    );
}

#[test]
#[ignore = "builds two maps of the 1,000 km body"]
fn big_vectors() {
    check(
        Body {
            id: 3,
            radius_m: 1_000_000,
            sea_mm: 0,
            relief_q16: 65536,
        },
        21,
        [
            [-1080867, -1080682, -1067522],
            [-477487, -477486, -386960],
            [-1987737, -1987809, -1940488],
            [-865355, -865124, -874445],
        ],
    );
}
