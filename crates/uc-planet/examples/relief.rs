//! Matched relief cuts and measurements for the seed-1, 1,000 km body.
//! Modes: sites <cuts>, pictures|bathymetry <cuts> <suffix> [folder], landing <posts> <record|compare>,
//! lake-sites <cuts>, marsh-sites <cuts>, islet-sites <cuts>, ice-sites <cuts>, coast <cuts> <record|check>, cost.

#[path = "relief/measure.rs"]
mod measure;

use std::{
    error::Error,
    f64::consts::{FRAC_PI_4, TAU},
    fs::{self, File},
    io::Write,
    path::Path,
    sync::Arc,
};
use uc_planet::{
    Body, Pieces, Planet, PostAddr, WaterLevel,
    paint::{Painter, colour},
};

const BODY: Body = Body {
    id: 3,
    radius_m: 1_000_000,
    sea_mm: 0,
    relief_q16: 65_536,
};
const PIXELS: usize = 1024;
const WATER: [u8; 3] = [32, 90, 122];

fn main() -> Result<(), Box<dyn Error>> {
    let args: Vec<_> = std::env::args().skip(1).collect();
    let [library, commands @ ..] = args.as_slice() else {
        return Err("give the canonical piece folder and a witness mode".into());
    };
    let pieces = Arc::new(Pieces::open(Path::new(library))?);
    let start = std::time::Instant::now();
    let planet = Planet::new(1, BODY, pieces, 8)?;
    println!("bake {:.3}s", start.elapsed().as_secs_f64());
    let painter = Painter::new(0.18);
    for command in commands.split(|arg| arg == "--then") {
        let [mode, rest @ ..] = command else {
            return Err("give a witness mode".into());
        };
        match (mode.as_str(), rest) {
            ("sites", [cuts]) => sites(&planet, &painter, Path::new(cuts))?,
            ("lake-sites", [cuts]) => lake_sites(&planet, Path::new(cuts))?,
            ("marsh-sites", [cuts]) => marsh_sites(&planet, &painter, Path::new(cuts))?,
            ("islet-sites", [cuts]) => measure::islet_sites(&planet, Path::new(cuts))?,
            ("ice-sites", [cuts]) => measure::ice_sites(&planet, Path::new(cuts))?,
            ("pictures" | "bathymetry", [cuts, suffix] | [cuts, suffix, _]) => {
                let folder = rest.get(2).map_or(Path::new("out/relief"), Path::new);
                fs::create_dir_all(folder)?;
                for line in fs::read_to_string(cuts)?.lines() {
                    let v: Vec<_> = line.split_whitespace().collect();
                    let [name, lat, lon, width] = v.as_slice() else {
                        return Err("invalid cut".into());
                    };
                    picture(
                        &planet,
                        &painter,
                        folder,
                        name,
                        suffix,
                        [lat.parse()?, lon.parse()?, width.parse()?],
                        mode == "bathymetry",
                    )?;
                }
            }
            ("landing", [posts, mode]) => {
                measure::landing(&planet, &painter, Path::new(posts), mode == "record")?
            }
            ("coast", [cuts, mode]) => measure::coast(&planet, Path::new(cuts), mode)?,
            ("cost", []) => measure::cost(&planet),
            _ => return Err("unknown witness mode or arguments".into()),
        }
    }
    Ok(())
}

fn mix(mut z: u64) -> u64 {
    z = (z ^ (z >> 30)).wrapping_mul(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)).wrapping_mul(0x94d049bb133111eb);
    z ^ (z >> 31)
}

fn random_post(q: u64, k: u8) -> PostAddr {
    let unit = |v| (v as u32) as f64 / 4_294_967_296.0;
    let lon = TAU * unit(mix(q));
    let z = 2.0 * unit(mix(q ^ 0x75b1)) - 1.0;
    address(direction(z.asin(), lon), k)
}

fn position(at: PostAddr) -> [f64; 2] {
    let [x, y, z] = at.direction();
    [z.asin().to_degrees(), y.atan2(x).to_degrees()]
}

fn sites(planet: &Planet, painter: &Painter, path: &Path) -> Result<(), Box<dyn Error>> {
    let k = planet.k();
    let mut file = File::create(path)?;
    writeln!(file, "coast 30.980 -76.500 4000")?;
    for (i, a) in measure::coastal_sites(planet, 80_000).take(3).enumerate() {
        let [lat, lon] = position(a);
        writeln!(file, "coast-{} {lat} {lon} 4000", i + 2)?;
    }
    let channels = |a| {
        let (p, land) = planet.paint_post_with_land(a, painter).unwrap();
        if p.height_mm <= BODY.sea_mm {
            [0; 3]
        } else {
            [land.dune, land.riser, land.granite]
        }
    };
    let mut peaks = [(0, PostAddr::new(BODY.id, 0, k, 0, 0)); 3];
    for q in 0..180_000 {
        let a = random_post(q + 525, k);
        let strengths = channels(a);
        if strengths.iter().copied().max().unwrap() < 65 {
            continue;
        }
        let (_, face, _, x, y) = a.parts();
        let mut neighbourhood = [0u32; 3];
        for dy in [-896, -448, 0, 448, 896] {
            for dx in [-896, -448, 0, 448, 896] {
                let line = |x: u32, d: i64| (i64::from(x) + d).clamp(0, 1 << k) as u32;
                let b = PostAddr::new(BODY.id, face, k, line(x, dx), line(y, dy));
                for (sum, v) in neighbourhood.iter_mut().zip(channels(b)) {
                    *sum += u32::from(v);
                }
            }
        }
        for i in 0..3 {
            let score = neighbourhood[i] * u32::from(strengths[i]);
            if score > peaks[i].0 {
                peaks[i] = (score, a);
            }
        }
    }
    for (name, (score, a)) in ["dunes", "limestone", "granite"].into_iter().zip(peaks) {
        if score == 0 {
            return Err(format!("no {name} site found").into());
        }
        let [lat, lon] = position(a);
        writeln!(file, "{name}-wide {lat} {lon} 4000")?;
        writeln!(file, "{name}-close {lat} {lon} 800")?;
        println!("{name} score={score} lat={lat:.4} lon={lon:.4}");
    }
    let [lat, lon] = position(peaks[0].1);
    writeln!(file, "regional {lat} {lon} 200000")?;
    Ok(())
}

fn direction(lat: f64, lon: f64) -> [f64; 3] {
    [lat.cos() * lon.cos(), lat.cos() * lon.sin(), lat.sin()]
}

fn lake_sites(planet: &Planet, cuts: &Path) -> Result<(), Box<dyn Error>> {
    let mut lakes = std::collections::BTreeMap::new();
    for q in 0..800_000 {
        let at = random_post(mix(q + 829), planet.k());
        if let Some(WaterLevel::Lake(level)) = planet.water_at(at.direction()) {
            let p = at.place(BODY.radius_m);
            let (count, _, min, max): &mut (_, _, [i64; 3], [i64; 3]) =
                lakes.entry(level).or_insert((0, at, p, p));
            *count += 1;
            for axis in 0..3 {
                min[axis] = min[axis].min(p[axis]);
                max[axis] = max[axis].max(p[axis]);
            }
        }
    }
    let m_per_deg = std::f64::consts::PI * f64::from(BODY.radius_m) / 180.0;
    let offset = |[lat, lon]: [f64; 2], east: f64, north: f64| {
        [
            lat + north / m_per_deg,
            lon + east / (m_per_deg * lat.to_radians().cos()),
        ]
    };
    let water =
        |[lat, lon]: [f64; 2]| planet.water_at(direction(lat.to_radians(), lon.to_radians()));
    let directions = [(1., 0.), (-1., 0.), (0., 1.), (0., -1.)];
    let extents = |site, level| {
        directions.map(|(x, y)| {
            (1..=280)
                .map(|i| f64::from(i) * 125.0)
                .find(|&r| water(offset(site, x * r, y * r)) != Some(WaterLevel::Lake(level)))
                .unwrap_or(35_000.0)
        })
    };
    let mut spans = Vec::new();
    for (&level, &(samples, center, min, max)) in &lakes {
        let site = position(center);
        let ends = extents(site, level);
        let spread = (0..3).map(|k| max[k] - min[k]).max().unwrap() / 1024;
        let long = (ends[0] + ends[1])
            .max(ends[2] + ends[3])
            .max(spread as f64);
        spans.push((long as u32, samples, site, ends, level));
    }
    spans.sort_unstable_by_key(|&(length, samples, ..)| (length, samples));
    let &(longest, _, largest_site, ..) = spans.last().ok_or("no lake sampled")?;
    let &(district, _, site, _, level) = spans
        .iter()
        .rev()
        .find(|(size, _, [lat, _], _, level)| {
            (6500..=14_000).contains(size) && lat.abs() < 55.0 && *level > 12_000
        })
        .unwrap_or_else(|| spans.last().unwrap());
    let [lat, lon] = site;
    let mut file = File::create(cuts)?;
    writeln!(file, "lake-district {lat} {lon} 20000")?;
    writeln!(
        file,
        "regional {} {} 200000",
        largest_site[0], largest_site[1]
    )?;
    let mut outlet = None;
    for i in 0..32 {
        let angle = f64::from(i) * std::f64::consts::TAU / 32.0;
        let (y, x) = angle.sin_cos();
        let Some(r) = (1..=160)
            .map(|j| f64::from(j) * 125.0)
            .find(|&r| water(offset(site, x * r, y * r)) != Some(WaterLevel::Lake(level)))
        else {
            continue;
        };
        let [lat, lon] = offset(site, x * r, y * r);
        let d = direction(lat.to_radians(), lon.to_radians());
        let p = address(d, planet.k()).place(BODY.radius_m);
        let river = planet.climate_sample(p).river;
        if outlet.is_none_or(|(most, _, _)| river > most) {
            outlet = Some((river, lat, lon));
        }
    }
    let (_, lat, lon) = outlet.ok_or("no lake shore sampled")?;
    writeln!(file, "lake-shore {lat} {lon} 2000")?;
    writeln!(
        file,
        "lake-rivers {} {} {}",
        site[0],
        site[1],
        (district * 2).clamp(8000, 32_000)
    )?;
    println!(
        "lake levels={} over20km={} longest sampled span={longest}m",
        lakes.len(),
        spans.iter().filter(|(span, ..)| *span >= 20_000).count(),
    );
    Ok(())
}

fn marsh_sites(planet: &Planet, painter: &Painter, cuts: &Path) -> Result<(), Box<dyn Error>> {
    let m_per_deg = std::f64::consts::PI * f64::from(BODY.radius_m) / 180.0;
    let k = planet.k();
    let mut best: Option<(usize, f64, f64, usize, usize)> = None;
    for coast in measure::coastal_sites(planet, 80_000).take(384) {
        let [lat, lon] = position(coast);
        let point = |x: i32, y: i32| {
            let a = lat + f64::from(y) / m_per_deg;
            let b = lon + f64::from(x) / (lat.to_radians().cos() * m_per_deg);
            ([a, b], direction(a.to_radians(), b.to_radians()))
        };
        for y in (-1600..=1600).step_by(250) {
            for x in (-1600..=1600).step_by(250) {
                let ([a, b], d) = point(x, y);
                let (_, land) = planet.paint_post_with_land(address(d, k), painter).unwrap();
                if land.marsh < 175 || land.temperature_centi < 850 {
                    continue;
                }
                let (mut wet, mut dry) = (0, 0);
                for dy in [-150, -75, 0, 75, 150] {
                    for dx in [-150, -75, 0, 75, 150] {
                        let d = point(x + dx, y + dy).1;
                        let (_, land) =
                            planet.paint_post_with_land(address(d, k), painter).unwrap();
                        if land.marsh > 76 {
                            if planet.water_at(d).is_some() {
                                wet += 1;
                            } else {
                                dry += 1;
                            }
                        }
                    }
                }
                let score = wet.min(dry) * 25 + wet + dry;
                if wet >= 2 && dry >= 2 && best.is_none_or(|(most, ..)| score > most) {
                    best = Some((score, a, b, wet, dry));
                }
            }
        }
    }
    let (_, a, b, wet, dry) = best.ok_or("no marsh cut sampled")?;
    let mut out = File::create(cuts)?;
    writeln!(out, "marsh-wide {a} {b} 4000")?;
    writeln!(out, "marsh-close {a} {b} 800")?;
    println!("marsh witness {wet} wet and {dry} dry marsh samples of 25 near {a:.4} {b:.4}");
    Ok(())
}

fn address(d: [f64; 3], k: u8) -> PostAddr {
    let axis = (0..3)
        .max_by(|&a, &b| d[a].abs().total_cmp(&d[b].abs()))
        .unwrap();
    let line = |v: f64| ((1.0 + v.atan() / FRAC_PI_4) * f64::from(1u32 << k) * 0.5).round() as u32;
    PostAddr::new(
        BODY.id,
        2 * axis as u8 + u8::from(d[axis] < 0.0),
        k,
        line(d[(axis + 1) % 3] / d[axis].abs()),
        line(d[(axis + 2) % 3] / d[axis]),
    )
}

fn picture(
    planet: &Planet,
    painter: &Painter,
    folder: &Path,
    name: &str,
    suffix: &str,
    [lat, lon, width]: [f64; 3],
    bathymetry: bool,
) -> Result<(), Box<dyn Error>> {
    let (lat, lon) = (lat.to_radians(), lon.to_radians());
    let center = direction(lat, lon);
    let east = [-lon.sin(), lon.cos(), 0.0];
    let north = direction(lat + std::f64::consts::FRAC_PI_2, lon);
    let scale = width / f64::from(BODY.radius_m);
    let mut rgb = vec![0; PIXELS * PIXELS * 3];
    let mut heights = vec![0; PIXELS * PIXELS];
    std::thread::scope(|scope| {
        let span = PIXELS * PIXELS / 8;
        for (slice, (rows, samples)) in rgb
            .chunks_mut(span * 3)
            .zip(heights.chunks_mut(span))
            .enumerate()
        {
            scope.spawn(move || {
                for (pixel, (dst, h)) in rows.chunks_exact_mut(3).zip(samples).enumerate() {
                    let x = (pixel % PIXELS) as f64 + 0.5;
                    let y = (pixel / PIXELS + slice * PIXELS / 8) as f64 + 0.5;
                    let (u, v) = (x / PIXELS as f64 - 0.5, 0.5 - y / PIXELS as f64);
                    let d =
                        std::array::from_fn(|i| center[i] + scale * (u * east[i] + v * north[i]));
                    let at = address(d, planet.k());
                    let p = planet.paint_post(at, painter).unwrap();
                    let length = d.iter().map(|x| x * x).sum::<f64>().sqrt();
                    let (height, water) = planet.height_and_water_at(d.map(|x| x / length));
                    *h = if bathymetry {
                        height
                    } else {
                        water.map_or(height, WaterLevel::level_mm)
                    };
                    let rgb = if let Some(level) = water.filter(|_| bathymetry) {
                        let depth = ((level.level_mm() - height) as f64 / 360_000.0)
                            .clamp(0.0, 1.0)
                            .sqrt();
                        [
                            42.0 - 26.0 * depth,
                            130.0 - 85.0 * depth,
                            149.0 - 70.0 * depth,
                        ]
                        .map(|c| c.round() as u8)
                    } else if water.is_some() {
                        WATER
                    } else {
                        colour(p, false).map(|c| c.round().clamp(0.0, 255.0) as u8)
                    };
                    dst.copy_from_slice(&rgb);
                }
            });
        }
    });
    let metres = width / PIXELS as f64;
    let reach = (5.0 / metres).ceil().max(1.0) as usize;
    let at = |x, y| f64::from(heights[y * PIXELS + x]) / 1000.0;
    for (i, dst) in rgb.chunks_exact_mut(3).enumerate() {
        if !bathymetry && dst == WATER {
            continue;
        }
        let (x, y) = (i % PIXELS, i / PIXELS);
        let (x0, x1) = (x.saturating_sub(reach), (x + reach).min(PIXELS - 1));
        let (y0, y1) = (y.saturating_sub(reach), (y + reach).min(PIXELS - 1));
        let gx = (at(x1, y) - at(x0, y)) / ((x1 - x0) as f64 * metres);
        let gy = (at(x, y0) - at(x, y1)) / ((y1 - y0) as f64 * metres);
        let light = ((0.63 + 0.55 * gx - 0.54 * gy) / (1.0 + gx * gx + gy * gy).sqrt()).max(0.0);
        for c in dst {
            *c = (f64::from(*c) * (0.42 + 0.92 * light))
                .round()
                .clamp(0.0, 255.0) as u8;
        }
    }
    let file = File::create(folder.join(format!("{name}-{suffix}.png")))?;
    let mut png = png::Encoder::new(file, PIXELS as u32, PIXELS as u32);
    png.set_color(png::ColorType::Rgb);
    png.write_header()?.write_image_data(&rgb)?;
    println!("{suffix} {name} {lat:.3} {lon:.3} {width:.0}m");
    Ok(())
}
