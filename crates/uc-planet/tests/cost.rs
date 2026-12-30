//! Single-thread release measurements for round-body ground queries.
mod common;

use common::{BODY, SEED, default_piece_folder, indexes, mix, pieces};
use std::{hint::black_box, time::Instant};
use std::{path::Path, sync::Arc};
use uc_planet::Pieces;
use uc_planet::{Node, PatchFrame, Planet, PostAddr};

const POSTS: usize = 1_000_000;
const CHUNKS: usize = 2_000;
const BOUNDS: usize = 10_000;

#[test]
#[ignore = "release measurement on an idle machine with the canonical piece library"]
fn planet_cost() {
    let named = std::env::var_os("UC_PLANET_PIECES").map(std::path::PathBuf::from);
    let Some(pieces) = cost_pieces(named.as_deref(), &default_piece_folder())
        .expect("open the canonical planet piece library")
    else {
        eprintln!("UCPLANET_LIBRARY skipped: canonical piece library is absent");
        return;
    };
    let start = Instant::now();
    let planet = Planet::new(SEED, BODY, pieces, 8).expect("build the big body");
    let face_s = start.elapsed().as_secs_f64() / 6.0;
    let k = planet.k();
    let side = 1 << k;
    let scattered: Vec<_> = (0..POSTS as u64)
        .map(|q| {
            let z = mix(q + 1);
            let (i, j) = indexes(z, side + 1);
            PostAddr::new(BODY.id, (z % 6) as u8, k, i, j)
        })
        .collect();
    let walk: Vec<_> = (0..POSTS as u32)
        .map(|q| PostAddr::new(BODY.id, 0, k, (side - POSTS as u32) / 2 + q, side / 2))
        .collect();
    let per_post = |addresses: &[PostAddr]| {
        let start = Instant::now();
        for &a in addresses {
            black_box(planet.post(black_box(a), k));
        }
        start.elapsed().as_nanos() / addresses.len() as u128
    };
    let scattered_ns = per_post(&scattered);
    let walk_ns = per_post(&walk);
    println!(
        "UCPLANET_POST_COST posts={POSTS} scattered_ns={scattered_ns} walk_ns={walk_ns} face_s={face_s:.3}"
    );

    let mut times = Vec::with_capacity(CHUNKS);
    let level = k - 4;
    for q in 0..CHUNKS as u64 {
        let z = mix(q + 1);
        let face = (z % 6) as u8;
        let (i, j) = indexes(z, 1 << level);
        let frame = PatchFrame::new(BODY.id, face, 1, i >> (level - 9), j >> (level - 9));
        let node = Node::new(BODY.id, face, level, i, j);
        let start = Instant::now();
        let chunk = black_box(planet.chunk(frame, node).expect("chunk fits its own frame"));
        times.push(start.elapsed().as_secs_f64() * 1_000_000.0);
        drop(chunk);
    }
    times.sort_unstable_by(f64::total_cmp);
    let mean = times.iter().sum::<f64>() / CHUNKS as f64;
    let p99 = times[(CHUNKS * 99).div_ceil(100) - 1];
    println!("UCPLANET_CHUNK_COST chunks={CHUNKS} mean_us={mean:.1} p99_us={p99:.1}");

    let mean_width = |level| {
        let sum: i64 = (0..BOUNDS as u64)
            .map(|q| {
                let z = mix(q + 1);
                let (i, j) = indexes(z, 1u32 << level);
                let (lo, hi) = planet.bound(Node::new(BODY.id, (z % 6) as u8, level, i, j));
                i64::from(hi) - i64::from(lo)
            })
            .sum();
        sum / BOUNDS as i64
    };
    println!(
        "UCPLANET_BOUND_WIDTH k4_mm={} k8_mm={}",
        mean_width(k - 4),
        mean_width(k - 8)
    );
}

fn cost_pieces(named: Option<&Path>, default: &Path) -> Result<Option<Arc<Pieces>>, String> {
    if named.is_none() && !default.try_exists().map_err(|error| error.to_string())? {
        return Ok(None);
    }
    pieces(named.unwrap_or(default)).map(Some)
}

#[test]
fn absent_default_library_skips_but_a_named_folder_fails() {
    let missing = Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/planet_cost_missing_library");
    assert!(matches!(cost_pieces(None, &missing), Ok(None)));
    assert!(cost_pieces(Some(&missing), &missing).is_err());
}
