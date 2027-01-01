//! Cross-platform generation pins and the big-body checks used by the night.
#[path = "common/biomes.rs"]
mod biomes;
mod common;
#[path = "common/bounds.rs"]
mod tight_bounds;

use common::{BODY, SEED, default_piece_folder, indexes, mix, pieces};
use std::{cmp::Reverse, collections::BinaryHeap};
use uc_planet::{Node, PatchFrame, Planet, PostAddr, owner, step, witness};

const LIBRARY_DIGEST: &str = "6ada5d605016ce6ecf7c1d010ab5b8de35062ea337b70523273a4877f9ffbb06";
const MAP_DIGEST: &str = "5431587682bc6dbd5aacfc03d0a2c2903ad813bfbf76b1d686c9aea9dbe02317";
const BIG_PROBE: &str = "75aa47f7c9f9178fcfb8e7465c342a54007aa12d8f8943f6ed80354c2b857e79";
const CORPUS: &str = concat!(
    "planet lattice=219d32b8583fab932257cdd24cfb86d3e8e00ab1b94a3c9ca8572f668631e37b ",
    "probe=6d2409cf508861a346ce05bfe66cb07ee26b83ed57f1d105e9d947e77462c7e3",
);

#[test]
fn probe() {
    assert_eq!(witness(), CORPUS);
}

#[test]
#[ignore = "generates a big body and checks its ground with the canonical piece library"]
fn big_ground() {
    let folder = std::env::var_os("UC_PLANET_PIECES")
        .map_or_else(default_piece_folder, std::path::PathBuf::from);
    let pieces = pieces(&folder).expect("open the canonical planet piece library");
    let library = pieces.digest();
    let planet = Planet::new(SEED, BODY, pieces, 8).expect("build the big body");
    let hex = |digest| blake3::Hash::from_bytes(digest).to_hex().to_string();
    let map = hex(planet.map_digest());
    let probe = hex(planet.probe_hash());
    println!("planet library={} map={map} probe={probe}", hex(library));
    assert_eq!(hex(library), LIBRARY_DIGEST);
    big_edges(&planet);
    big_bounds(&planet);
    big_chunks(&planet);
    big_table(&planet);
    big_pits(&planet);
    assert_eq!(map, MAP_DIGEST);
    assert_eq!(probe, BIG_PROBE);
}

fn height(planet: &Planet, face: u8, i: u32, j: u32, detail: u8) -> i32 {
    planet
        .post(PostAddr::new(BODY.id, face, planet.k(), i, j), detail)
        .height_mm
}

fn big_edges(planet: &Planet) {
    let k = planet.k();
    let side = 1 << k;
    let full = |a| planet.post(a, k).height_mm;
    let (mut across, mut inside) = (0, 0);
    for q in 0..100_000 {
        let face = (q % 6) as u8;
        let z = mix(q + 1);
        let along = if q < 24 && q % 2 == 0 {
            0
        } else if q < 24 {
            side
        } else {
            z as u32 % (side + 1)
        };
        let (i, j, di, dj) = match q / 6 % 4 {
            0 => (0, along, -1, 0),
            1 => (side, along, 1, 0),
            2 => (along, 0, 0, -1),
            _ => (along, side, 0, 1),
        };
        let address = PostAddr::new(BODY.id, face, k, i, j);
        let shared = owner(address);
        for detail in [0, k - 6, k] {
            assert_eq!(
                planet.post(address, detail),
                planet.post(shared, detail),
                "{address:?}"
            );
        }
        assert_eq!(
            planet.water_at(address.direction()),
            planet.water_at(shared.direction())
        );
        across = across.max(full(address).abs_diff(full(step(address, di, dj))));
        let t = 2 + ((z >> 32) as u32 % (side - 3)) as i32;
        let sample = |d| {
            PostAddr::new(
                BODY.id,
                face,
                k,
                (i as i32 - di * d) as u32,
                (j as i32 - dj * d) as u32,
            )
        };
        inside = inside.max(full(sample(t)).abs_diff(full(sample(t + 1))));
    }
    // Both endpoints of each face's corners are checked against the owner.
    for face in 0..6 {
        for (i, j) in [(0, 0), (0, side), (side, 0), (side, side)] {
            let a = PostAddr::new(BODY.id, face, k, i, j);
            assert_eq!(full(a), full(owner(a)));
        }
    }
    assert!(
        2 * across <= 3 * inside,
        "edge step {across} mm, inner step {inside} mm"
    );
}

fn big_bounds(planet: &Planet) {
    let k = planet.k();
    tight_bounds::targeted(planet, BODY.id);
    for q in 0..10_000 {
        let z = mix(q + 1);
        let level = 6 + (q % u64::from(k - 5)) as u8;
        let face = ((z >> 27) % 6) as u8;
        let (mut i, mut j) = indexes(z, 1 << level);
        match q % 16 {
            0 => i = 0,
            1 => j = 0,
            2 => i = (1 << level) - 1,
            3 => j = (1 << level) - 1,
            _ => {}
        }
        let node = Node::new(BODY.id, face, level, i, j);
        let (lo, hi) = planet.bound(node);
        let size = 1 << (k - level);
        for sample in 0..256 {
            let r = mix(z ^ sample);
            let (a, b) = match sample {
                0 => (0, 0),
                1 => (0, size),
                2 => (size, 0),
                3 => (size, size),
                _ => indexes(r, size + 1),
            };
            for detail in [k, (r % u64::from(k + 1)) as u8] {
                let h = height(planet, face, i * size + a, j * size + b, detail);
                assert!(
                    (lo..=hi).contains(&h),
                    "{node:?} ({a}, {b}) detail {detail}, {h} outside {lo}..={hi}"
                );
            }
        }
    }
}

fn big_chunks(planet: &Planet) {
    let k = planet.k();
    let level = k - 4;
    let side = 1 << level;
    for q in 0..64 {
        let face = (q % 6) as u8;
        let (i, j) = match q {
            0 => (0, 0),
            1 => (0, side - 1),
            2 => (side - 1, 0),
            3 => (side - 1, side - 1),
            _ => indexes(mix(q + 1), side),
        };
        let frame = PatchFrame::new(BODY.id, face, 1, i >> (level - 9), j >> (level - 9));
        let node = Node::new(BODY.id, face, level, i, j);
        let chunk = planet.chunk(frame, node).expect("chunk fits its own frame");
        let [x, y, z, origin] = frame.axes(BODY.radius_m);
        let area: [[_; 18]; 18] = std::array::from_fn(|b| {
            std::array::from_fn(|a| {
                let at = PostAddr::new(
                    BODY.id,
                    face,
                    k,
                    (16 * i + a as u32).min(1 << k),
                    (16 * j + b as u32).min(1 << k),
                );
                let direction = at.direction();
                let radius =
                    i64::from(BODY.radius_m) * 1000 + i64::from(planet.post(at, k).height_mm);
                let [u, v, w] = std::array::from_fn(|d| direction[d] * radius as f64 - origin[d]);
                [x, y, z].map(|p| libm::round((u * p[0] + v * p[1]) + w * p[2]) as i32)
            })
        });
        assert_eq!(chunk.triangles.len(), 512);
        for b in 0..16 {
            for a in 0..16 {
                let p = area[b][a];
                let east = area[b][a + 1];
                let north = area[b + 1][a];
                let corner = area[b + 1][a + 1];
                let triangle = 2 * (16 * b + a);
                assert_eq!(
                    &chunk.triangles[triangle..triangle + 2],
                    &[[p, east, corner], [p, corner, north]]
                );
            }
        }
    }
}

fn big_table(planet: &Planet) {
    let k = planet.k();
    let mut worst = vec![0; usize::from(k) + 1];
    let mut cliffs = 0;
    let painter = uc_planet::paint::Painter::new(0.18);
    for q in 0..50_000 {
        let z = mix(q + 1);
        let (i, j) = indexes(z, (1 << k) + 1);
        let face = (q % 6) as u8;
        let fine = height(planet, face, i, j, k);
        for detail in 0..=k {
            let coarse = height(planet, face, i, j, detail);
            let difference = fine.abs_diff(coarse);
            let slot = &mut worst[usize::from(detail)];
            *slot = (*slot).max(difference);
        }
        if cliffs < 32 && i >= 32 && j >= 32 && i + 32 <= 1 << k && j + 32 <= 1 << k {
            let at = PostAddr::new(BODY.id, face, k, i, j);
            let local = |x, y| height(planet, face, x, y, k);
            let steep = local(i - 8, j)
                .abs_diff(local(i + 8, j))
                .max(local(i, j - 8).abs_diff(local(i, j + 8)))
                > 18_000;
            if steep
                && planet
                    .paint_post_with_land(at, &painter)
                    .unwrap()
                    .1
                    .rock_kind
                    == uc_planet::paint::RockKind::Limestone
            {
                cliffs += 1;
                for y in (j - 32..=j + 32).step_by(2) {
                    for x in (i - 32..=i + 32).step_by(2) {
                        let fine = local(x, y);
                        for (detail, slot) in worst.iter_mut().enumerate() {
                            *slot = (*slot).max(fine.abs_diff(height(
                                planet,
                                face,
                                x,
                                y,
                                detail as u8,
                            )));
                        }
                    }
                }
            }
        }
    }
    assert!(cliffs >= 8, "sampled only {cliffs} steep limestone windows");
    println!("height omissions with {cliffs} steep limestone windows {worst:?} mm");
    let limits: Vec<_> = (0..=k)
        .map(|detail| planet.left_out_mm(detail) as u32)
        .collect();
    assert!(
        worst.iter().zip(&limits).all(|(a, b)| a <= b),
        "detail errors {worst:?} mm exceed {limits:?} mm"
    );
}

fn big_pits(planet: &Planet) {
    const SIDE: usize = 1152;
    const WINDOWS: usize = 12;
    // Spacings in finest lattice cells, about 32 m and 4.4 m on this body.
    const STEPS: [u32; 2] = [43, 6];
    let k = planet.k();
    let side = 1 << k;
    let span = SIDE as u32 * STEPS[0];
    let mut windows = Vec::new();
    for q in 0..100_000 {
        let z = mix(99 + q);
        let face = (z % 6) as u8;
        let (i, j) = indexes(z, side - span);
        let (mut lo, mut hi) = (i32::MAX, i32::MIN);
        for b in 0..7 {
            for a in 0..7 {
                let h = height(planet, face, i + span * a / 6, j + span * b / 6, 0);
                lo = lo.min(h);
                hi = hi.max(h);
            }
        }
        if lo > 1_000 && hi - lo > 2_200_000 {
            windows.push((face, i, j));
            if windows.len() == WINDOWS {
                break;
            }
        }
    }
    assert_eq!(windows.len(), WINDOWS, "mountain windows");
    for step in STEPS {
        let inset = (span - SIDE as u32 * step) / 2;
        let total: usize = windows
            .iter()
            .map(|&(face, i, j)| {
                let z: Vec<_> = (0..SIDE * SIDE)
                    .map(|p| {
                        height(
                            planet,
                            face,
                            i + inset + p as u32 % SIDE as u32 * step,
                            j + inset + (p / SIDE) as u32 * step,
                            k,
                        )
                    })
                    .collect();
                count_deep_pits(&z, SIDE)
            })
            .sum();
        let count = SIDE * SIDE * WINDOWS;
        println!("planet pits cells={step} deep={total} sampled={count}");
        assert!(
            total * 100 <= count,
            "{total} mountain samples out of {count} in pits over 2 m"
        );
    }
}

/// Flood from the sea and the window border in rising spill-height order.
fn count_deep_pits(z: &[i32], width: usize) -> usize {
    let mut seen = vec![false; z.len()];
    let mut queue = BinaryHeap::new();
    for (p, &height) in z.iter().enumerate() {
        let (x, y) = (p % width, p / width);
        if x == 0 || y == 0 || x + 1 == width || y + 1 == width || height <= 0 {
            seen[p] = true;
            queue.push(Reverse((height, p)));
        }
    }
    let mut deep = 0;
    while let Some(Reverse((spill, p))) = queue.pop() {
        let (x, y) = (p % width, p / width);
        for j in y.saturating_sub(1)..=(y + 1).min(width - 1) {
            for i in x.saturating_sub(1)..=(x + 1).min(width - 1) {
                let at = j * width + i;
                if !seen[at] {
                    seen[at] = true;
                    deep += usize::from(spill - z[at] > 2_000);
                    queue.push(Reverse((spill.max(z[at]), at)));
                }
            }
        }
    }
    deep
}
