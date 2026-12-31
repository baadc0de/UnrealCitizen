//! Write the six equiangular ground faces for the Unreal ground prep.

use std::{
    fs::{self, File},
    io::{BufWriter, Write},
    path::Path,
    sync::Arc,
};
use uc_planet::{
    Body, Pieces, Planet, cache,
    paint::{Painter, colour},
};

fn main() -> Result<(), String> {
    let args: Vec<_> = std::env::args().skip(1).collect();
    let [library, folder, seed, id, radius, level] = args.as_slice() else {
        return Err(
            "usage: ground_maps <pieces> <folder> <seed> <body-id> <radius-m> <level>".into(),
        );
    };
    let body = Body {
        id: id.parse().map_err(|_| "invalid body id")?,
        radius_m: radius.parse().map_err(|_| "invalid radius in metres")?,
        sea_mm: 0,
        relief_q16: 65_536,
    };
    let seed = seed.parse().map_err(|_| "invalid seed")?;
    let level: u8 = level.parse().map_err(|_| "invalid map level")?;
    if !(1..=11).contains(&level) {
        return Err("map level needs to be between 1 and 11".into());
    }
    let threads = std::thread::available_parallelism().map_or(1, |n| n.get().min(8));
    let planet = Planet::new(
        seed,
        body,
        Arc::new(Pieces::open(Path::new(library))?),
        threads,
    )?;
    let folder = Path::new(folder);
    fs::create_dir_all(folder).map_err(|e| e.to_string())?;
    let painter = Painter::new(0.18);
    let open = |name| {
        File::create(folder.join(name))
            .map(BufWriter::new)
            .map_err(|e| e.to_string())
    };
    let mut albedo = open("albedo.bgra")?;
    let mut normal = open("normal.bgra")?;
    for face in 0..6 {
        let map = planet
            .map(face, level, &painter, threads)
            .ok_or("cannot paint an orbit face")?;
        for texel in map.texels {
            let [r, g, b] = colour(texel, true).map(|c| c.round().clamp(0.0, 255.0) as u8);
            albedo
                .write_all(&[b, g, r, 255])
                .map_err(|e| e.to_string())?;
            let [x, y, z] = texel
                .normal_q15
                .map(|n| ((f64::from(n) / 32_767.0 + 1.0) * 127.5).round() as u8);
            normal
                .write_all(&[z, y, x, 255])
                .map_err(|e| e.to_string())?;
        }
    }
    albedo.flush().map_err(|e| e.to_string())?;
    normal.flush().map_err(|e| e.to_string())?;
    fs::write(folder.join("edge.txt"), (1u32 << level).to_string()).map_err(|e| e.to_string())?;
    fs::write(folder.join("key.txt"), cache::orbit_key_hex(&planet, &painter))
        .map_err(|e| e.to_string())
}
