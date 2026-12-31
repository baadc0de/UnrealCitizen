//! Single-thread release measurements for round-body ground queries.
mod common;

use common::{BODY, SEED, default_piece_folder, indexes, mix, pieces};
use std::{hint::black_box, time::Instant};
use std::{path::Path, sync::Arc};
use uc_planet::Pieces;
use uc_planet::paint::Painter;
use uc_planet::{Node, PatchFrame, Planet, PostAddr};

const POSTS: usize = 1_000_000;
const CHUNKS: usize = 2_000;
const BOUNDS: usize = 10_000;
const TILES: usize = 24;
const LEVEL_BOUNDS: usize = 512;

#[test]
#[ignore = "release measurement on an idle machine with the canonical piece library"]
fn planet_cost() {
    let named = std::env::var_os("UC_PLANET_PIECES").map(std::path::PathBuf::from);
    let Some(pieces) = cost_pieces(named.as_deref(), &default_piece_folder())
        .expect("open the canonical planet piece library")
    else {
        eprintln!("UCPLANET skipped: canonical piece library is absent");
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
    tile_cost_rows(&planet);
}

fn tile_cost_rows(planet: &Planet) {
    let node = |level, q| {
        let z = mix(q + 1);
        let (i, j) = indexes(z, 1u32 << level);
        Node::new(BODY.id, (z % 6) as u8, level, i, j)
    };
    let measure = |query: fn(&Planet, Node) -> Option<uc_planet::Tile>, detail| {
        let mut times = [0.0; TILES];
        for (q, time) in times.iter_mut().enumerate() {
            let a = node(detail - 6, q as u64);
            let start = Instant::now();
            let tile = black_box(query(planet, black_box(a)).expect("tile on the body"));
            *time = start.elapsed().as_secs_f64() * 1_000.0;
            drop(tile);
        }
        median_and_tail(times)
    };
    let k = planet.k();
    for detail in [k, k - 3, k - 6, 12, 9] {
        let (heights, heights_p99) = measure(Planet::tile_heights, detail);
        let (full, full_p99) = measure(Planet::tile, detail);
        println!(
            "UCPLANET_TILE_COST detail={detail} tiles={TILES} heights_ms={heights:.3} heights_p99_ms={heights_p99:.3} full_ms={full:.3} full_p99_ms={full_p99:.3}"
        );
    }
    for level in 0..=k - 6 {
        let nodes: Vec<_> = (0..LEVEL_BOUNDS).map(|q| node(level, q as u64)).collect();
        let start = Instant::now();
        for a in nodes {
            black_box(planet.bound(black_box(a)));
        }
        let mean_us = start.elapsed().as_secs_f64() * 1_000_000.0 / LEVEL_BOUNDS as f64;
        println!("UCPLANET_BOUND_COST level={level} nodes={LEVEL_BOUNDS} mean_us={mean_us:.3}");
    }
}

fn median_and_tail(mut times: [f64; TILES]) -> (f64, f64) {
    times.sort_unstable_by(f64::total_cmp);
    (
        (times[TILES / 2 - 1] + times[TILES / 2]) * 0.5,
        times[(TILES * 99).div_ceil(100) - 1],
    )
}

#[test]
#[ignore = "release measurement on an idle machine with the canonical piece library"]
fn planet_paint_cost() {
    let named = std::env::var_os("UC_PLANET_PIECES").map(std::path::PathBuf::from);
    let Some(pieces) = cost_pieces(named.as_deref(), &default_piece_folder())
        .expect("open the canonical planet piece library")
    else {
        eprintln!("UCPLANET_PAINT skipped: canonical piece library is absent");
        return;
    };
    let step_timer = StepTimer::new();
    let planet = Planet::new_with_progress(SEED, BODY, pieces.clone(), 8, &step_timer)
        .expect("build the big body");
    let (steps, longest_ms) = step_timer.summary();
    println!("UCPLANET_BAKE_STEP_COST steps={steps} longest_step_ms={longest_ms:.1}");
    let painter = Painter::new(0.18);
    let detail = planet.k();
    let level = detail - 6;
    let (mut geometry, mut painting) = ([0.0; TILES], [0.0; TILES]);
    for q in 0..TILES {
        let z = mix(q as u64 + 1);
        let (i, j) = indexes(z, 1u32 << level);
        let node = Node::new(BODY.id, (z % 6) as u8, level, i, j);
        let start = Instant::now();
        let tile = black_box(planet.tile(black_box(node)).expect("tile on the body"));
        geometry[q] = start.elapsed().as_secs_f64() * 1000.0;
        let start = Instant::now();
        let records = black_box(
            planet
                .paint_tile(&tile, &painter)
                .expect("tile has surface fields"),
        );
        painting[q] = start.elapsed().as_secs_f64() * 1000.0;
        drop(records);
    }
    let (tile_ms, tile_p99_ms) = median_and_tail(geometry);
    let (paint_ms, paint_p99_ms) = median_and_tail(painting);
    println!(
        "UCPLANET_PAINT_COST detail={detail} tiles={TILES} tile_ms={tile_ms:.3} tile_p99_ms={tile_p99_ms:.3} paint_ms={paint_ms:.3} paint_p99_ms={paint_p99_ms:.3}"
    );
    let start = Instant::now();
    let orbit: [uc_planet::paint::PaintMap; 6] = std::array::from_fn(|face| {
        planet
            .map(face as u8, 10, &painter, 8)
            .expect("orbit map on the big body")
    });
    println!(
        "UCPLANET_ORBIT_MAP_COST texels={} threads=8 face_s={:.3}",
        orbit[0].texels.len(),
        start.elapsed().as_secs_f64() / 6.0
    );
    let dir = std::env::temp_dir().join(format!("uc-planet-cost-cache-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let refs: [&uc_planet::paint::PaintMap; 6] = std::array::from_fn(|f| &orbit[f]);
    let progress = uc_planet::BakeProgress::new(0);
    let start = Instant::now();
    uc_planet::cache::save(&dir, &planet, &refs, 10, &painter, &progress).expect("save cache");
    let save_ms = start.elapsed().as_secs_f64() * 1000.0;
    let bytes = std::fs::metadata(uc_planet::cache::file_path(&dir, BODY.id))
        .expect("cache metadata")
        .len();
    let start = Instant::now();
    let (loaded, loaded_orbit) =
        uc_planet::cache::load(&dir, SEED, BODY, pieces, 10, &painter, 8, &progress)
            .expect("load cache");
    let load_ms = start.elapsed().as_secs_f64() * 1000.0;
    assert_eq!(loaded.map_digest(), planet.map_digest());
    assert_eq!(loaded_orbit[0].texels[0], orbit[0].texels[0]);
    let _ = std::fs::remove_dir_all(&dir);
    println!("UCPLANET_CACHE_COST bytes={bytes} save_ms={save_ms:.1} load_ms={load_ms:.1}");
}

struct StepTimer {
    state: std::sync::Mutex<(Instant, usize, f64)>,
}

impl StepTimer {
    fn new() -> Self {
        Self {
            state: std::sync::Mutex::new((Instant::now(), 0, 0.0)),
        }
    }

    fn summary(&self) -> (usize, f64) {
        let g = self.state.lock().unwrap();
        (g.1, g.2)
    }
}

impl uc_planet::Progress for StepTimer {
    fn step(&self, _weight: u32) -> bool {
        let now = Instant::now();
        let mut g = self.state.lock().unwrap();
        let ms = now.duration_since(g.0).as_secs_f64() * 1000.0;
        g.0 = now;
        g.1 += 1;
        g.2 = g.2.max(ms);
        true
    }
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
