//! Nine views from fixed positions on the seed-1 planet.

#[path = "view/atlas.rs"]
mod atlas;
#[path = "view/edge.rs"]
mod edge;
#[path = "view/field.rs"]
mod field;
#[path = "view/flat.rs"]
mod flat;
#[path = "view/maths.rs"]
mod maths;
#[path = "view/paint.rs"]
mod paint;
#[path = "view/painted.rs"]
mod painted;
#[path = "view/perspective.rs"]
mod perspective;
#[path = "../src/gen/v1/parallel.rs"]
mod render_work;
#[path = "view/sky.rs"]
mod sky;

use std::{fs, path::PathBuf, sync::Arc};

use field::Field;
use maths::{RADIUS, SEA, V3};
use perspective::Camera;
use uc_planet::{Body, Pieces, Planet};

const BODY: Body = Body {
    id: 0,
    radius_m: 1_000_000,
    sea_mm: 0,
    relief_q16: 65_536,
};
const K: u8 = 21;

fn main() -> Result<(), String> {
    let mut args = std::env::args_os().skip(1);
    let usage = "usage: view <library> <picture-directory> [--climate|--atlas-only|--paint|--paint-land|--paint-orbit|--edge|--edge-ablate|--edge-stats]";
    let library = PathBuf::from(args.next().ok_or(usage)?);
    let folder = PathBuf::from(args.next().ok_or(usage)?);
    let flag = args.next();
    let mode = match flag.as_ref() {
        Some(flag) => flag.to_str().ok_or(usage)?,
        None => "",
    };
    if args.next().is_some()
        || !matches!(
            mode,
            "" | "--climate"
                | "--atlas-only"
                | "--paint"
                | "--paint-land"
                | "--paint-orbit"
                | "--edge"
                | "--edge-ablate"
                | "--edge-stats"
        )
    {
        return Err(usage.into());
    }
    let threads = std::thread::available_parallelism().map_or(1, |n| n.get().min(8));
    let pieces = Arc::new(Pieces::open(&library)?);
    fs::create_dir_all(&folder).map_err(|e| format!("{}: {e}", folder.display()))?;
    if matches!(mode, "--edge" | "--edge-ablate" | "--edge-stats") {
        let bake_start = std::time::Instant::now();
        let planet = Planet::new(edge::BIG_SEED, edge::BIG_BODY, pieces, threads)?;
        let bake_s = bake_start.elapsed().as_secs_f64();
        return match mode {
            "--edge-stats" => edge::write_stats(&planet, bake_s, threads),
            "--edge-ablate" => edge::write_ablate(&folder, &planet, threads),
            _ => {
                edge::write_stats(&planet, bake_s, threads)?;
                edge::write(&folder, &planet, threads)
            }
        };
    }
    let planet = Planet::new(1, BODY, pieces, threads)?;
    if matches!(mode, "--climate" | "--atlas-only") {
        atlas::write(&folder, &planet)?;
    }
    if mode == "--atlas-only" {
        return Ok(());
    }
    if mode.starts_with("--paint") {
        return painted::write(
            &folder,
            &planet,
            threads,
            mode != "--paint-orbit",
            mode != "--paint-land",
        );
    }

    // Exact binary64 directions and headings keep the cameras on their marks.
    let [range, coast, valley, flank, approach, stand] = [
        [0x3fe9b1ccc4ee0b41, 0xbfe23e730bccc36f, 0xbfc640c1d704269f],
        [0x3fe5a501c2ce8fae, 0xbfe3a5d28412fbd1, 0xbfda096e73d59ec7],
        [0x3fe97c453c3d8ac7, 0xbfe29302e82cc5b2, 0xbfc5b8c1c6151c60],
        [0x3fe9884e4893a465, 0xbfe27e9d0c775f05, 0xbfc5ecd9c94eb02a],
        [0x3fe91f828591761b, 0xbfe33285e698d473, 0xbfc3b6fe0a67efc1],
        [0x3fea82dc36144bca, 0xbfe078a1bf273407, 0xbfcc3e63d4e291e1],
    ]
    .map(|v| v.map(f64::from_bits));
    let [along, towards, facing] =
        [0xbfed40f8936bf4e7, 0x4000cd17fd7affa9, 0x4010c152382d7365].map(f64::from_bits);

    let field = Field::new(&planet);
    let height = |up: V3| field.probe(up, 1.0).max(SEA);
    let high = height(approach) + 6000.0;
    let down = (height(range) - high - 40_000.0f64.powi(2) / (2.0 * RADIUS)) / 40_000.0;
    {
        let field = Field::new(&planet);
        paint::write_png(
            &folder,
            "ball",
            [1500; 2],
            &flat::ball(&field, 1500, threads),
        )?;
    }
    {
        let field = Field::new(&planet);
        paint::write_png(
            &folder,
            "orbit",
            [1200; 2],
            &flat::face(&field, 0, 1200, threads),
        )?;
    }
    for (name, centre, metres) in [
        ("region", range, 400_000.0),
        ("range60", range, 60_000.0),
        ("coast20", coast, 20_000.0),
        ("ground2", flank, 2_000.0),
    ] {
        let field = Field::new(&planet);
        paint::write_png(
            &folder,
            name,
            [1200; 2],
            &flat::crop(&field, centre, metres, 1200, threads),
        )?;
    }
    for (name, over, metres, heading, pitch) in [
        ("approach", approach, high, towards, down.atan()),
        (
            "pilot",
            valley,
            height(valley) + 300.0,
            along,
            -5f64.to_radians(),
        ),
        ("eye", stand, height(stand) + 1.8, facing, 4f64.to_radians()),
    ] {
        let field = Field::new(&planet);
        let size = [1600, 900];
        let camera = Camera::new(over, metres, heading, pitch, size);
        paint::write_png(&folder, name, size, &camera.picture(&field, threads))?;
    }
    Ok(())
}
