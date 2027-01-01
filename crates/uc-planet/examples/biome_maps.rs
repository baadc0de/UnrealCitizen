//! Paint three diagnostic maps for the seed-1, 1,000 km body.
//! Run with the canonical piece folder and optionally two latitude/longitude pairs in degrees.
//! Panels show ground colour, the dominant layer and, on the world map, biome.

use std::{
    error::Error,
    f64::consts::{FRAC_PI_4, PI, TAU},
    fs::{self, File},
    path::Path,
    sync::Arc,
};
use uc_planet::{
    Body, Pieces, Planet, PostAddr,
    paint::{Painter, colour, water},
};

const BODY: Body = Body {
    id: 3,
    radius_m: 1_000_000,
    sea_mm: 0,
    relief_q16: 65_536,
};
const BIOMES: [[u8; 3]; 9] = [
    [135, 174, 76],
    [194, 169, 96],
    [42, 105, 61],
    [37, 131, 120],
    [141, 156, 185],
    [117, 97, 112],
    [231, 173, 103],
    [242, 219, 157],
    [218, 237, 247],
];
// Soil, scree, rock and sand.
const LAYERS: [[u8; 3]; 4] = [
    [74, 145, 85],
    [165, 121, 160],
    [106, 115, 145],
    [225, 178, 80],
];

fn main() -> Result<(), Box<dyn Error>> {
    let args: Vec<_> = std::env::args().skip(1).collect();
    let (library, wide, close): (&String, [f64; 2], [f64; 2]) = match args.as_slice() {
        [library] => (library, [35.0, -77.0], [30.980, -76.500]),
        [library, a, b, c, d] => (library, [a.parse()?, b.parse()?], [c.parse()?, d.parse()?]),
        _ => {
            return Err(
                "usage: biome_maps <pieces> [wide-lat wide-lon close-lat close-lon]".into(),
            );
        }
    };
    let threads = std::thread::available_parallelism().map_or(1, |n| n.get().min(8));
    let planet = Planet::new(
        1,
        BODY,
        Arc::new(Pieces::open(Path::new(library))?),
        threads,
    )?;
    let painter = Painter::new(0.18);
    let output = Path::new("out/fields");
    fs::create_dir_all(output)?;
    write(
        output,
        "world",
        [768, 384],
        true,
        2,
        &planet,
        &painter,
        |x, y| direction((1.0 - 2.0 * y).asin(), TAU * (x - 0.5)),
    )?;
    for (name, width_m, [lat, lon]) in [("200km", 200_000.0, wide), ("4km", 4_000.0, close)] {
        let (lat, lon) = (lat.to_radians(), lon.to_radians());
        let center = direction(lat, lon);
        let east = [-lon.sin(), lon.cos(), 0.0];
        let north = direction(lat + PI / 2.0, lon);
        let scale = width_m / f64::from(BODY.radius_m);
        write(
            output,
            name,
            [640, 640],
            false,
            if width_m > 10_000.0 { 4 } else { 1 },
            &planet,
            &painter,
            |x, y| {
                std::array::from_fn(|i| {
                    center[i] + scale * ((x - 0.5) * east[i] + (0.5 - y) * north[i])
                })
            },
        )?;
    }
    Ok(())
}

fn direction(lat: f64, lon: f64) -> [f64; 3] {
    [lat.cos() * lon.cos(), lat.cos() * lon.sin(), lat.sin()]
}

fn address([x, y, z]: [f64; 3], k: u8) -> PostAddr {
    let d = [x, y, z];
    let axis = (0..3)
        .max_by(|&a, &b| d[a].abs().total_cmp(&d[b].abs()))
        .unwrap();
    let sign = d[axis].signum();
    let line = |t: f64| ((1.0 + t.atan() / FRAC_PI_4) * f64::from(1u32 << k) * 0.5).round() as u32;
    PostAddr::new(
        BODY.id,
        2 * axis as u8 + u8::from(sign < 0.0),
        k,
        line(d[(axis + 1) % 3] / d[axis].abs()),
        line(d[(axis + 2) % 3] / d[axis]),
    )
}

fn write(
    output: &Path,
    name: &str,
    [width, height]: [usize; 2],
    world: bool,
    taps: u16,
    planet: &Planet,
    painter: &Painter,
    view: impl Fn(f64, f64) -> [f64; 3],
) -> Result<(), Box<dyn Error>> {
    let panels = if world { 3 } else { 2 };
    let row = width * panels * 3;
    let mut image = vec![0; row * height];
    for y in 0..height {
        for x in 0..width {
            // Integrate each map pixel over its footprint before picking the top layer.
            let mut colours = [[0u16; 3]; 3];
            let mut layers = [0u16; 4];
            let mut land_count = 0;
            for tap in 0..taps * taps {
                let f = |axis| (f64::from(axis) + 0.5) / f64::from(taps);
                let at = address(
                    view(
                        (x as f64 + f(tap % taps)) / width as f64,
                        (y as f64 + f(tap / taps)) / height as f64,
                    ),
                    planet.k(),
                );
                let (sample, land) = planet.paint_post_with_land(at, painter).unwrap();
                if sample.height_mm < BODY.sea_mm {
                    let sea = water(f64::from(BODY.sea_mm - sample.height_mm) * 0.001);
                    for rgb in &mut colours {
                        add(rgb, sea.map(|c| c.round() as u8), 1);
                    }
                } else {
                    add(
                        &mut colours[0],
                        colour(sample, false).map(|c| c.round().clamp(0.0, 255.0) as u8),
                        1,
                    );
                    add(
                        &mut colours[2],
                        BIOMES[land.biome(sample.record) as usize],
                        1,
                    );
                    for (total, weight) in layers.iter_mut().zip(sample.record.layers) {
                        *total += u16::from(weight);
                    }
                    land_count += 1;
                }
            }
            let top = (0..4).max_by_key(|&i| layers[i]).unwrap();
            if land_count > 0 {
                let next = (0..4)
                    .filter(|&i| i != top)
                    .map(|i| layers[i])
                    .max()
                    .unwrap();
                let margin = ((layers[top] - next) / land_count * 3).min(255);
                let dominant = LAYERS[top]
                    .map(|c| ((u16::from(c) * margin + 128 * (255 - margin)) / 255) as u8);
                add(&mut colours[1], dominant, land_count);
            }
            for (panel, rgb) in colours.into_iter().take(panels).enumerate() {
                let offset = y * row + (panel * width + x) * 3;
                image[offset..offset + 3].copy_from_slice(&rgb.map(|c| (c / (taps * taps)) as u8));
            }
        }
    }
    let file = File::create(output.join(format!("{name}.png")))?;
    let mut png = png::Encoder::new(file, (width * panels) as u32, height as u32);
    png.set_color(png::ColorType::Rgb);
    png.write_header()?.write_image_data(&image)?;
    Ok(())
}

fn add(sum: &mut [u16; 3], rgb: [u8; 3], count: u16) {
    for (total, channel) in sum.iter_mut().zip(rgb) {
        *total += u16::from(channel) * count;
    }
}
