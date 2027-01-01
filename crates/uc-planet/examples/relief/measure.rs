//! Matched coast, landing and release-cost witnesses for the relief example.

use super::{BODY, address, direction, mix, position, random_post};
use std::{
    error::Error,
    fs::{self, File},
    hint::black_box,
    io::Write,
    path::Path,
    time::Instant,
};
use uc_planet::{
    Planet, PostAddr, Surface,
    paint::{Biome, Painter},
};

pub(super) fn coastal_sites(
    planet: &Planet,
    max_height: i32,
) -> impl Iterator<Item = PostAddr> + '_ {
    let k = planet.k();
    let n = 1 << k;
    (0..50_000)
        .map(move |q| random_post(mix(q + 183), k))
        .filter(move |a| {
            let (_, face, _, x, y) = a.parts();
            let sample = |x, y| {
                planet
                    .climate_sample(PostAddr::new(BODY.id, face, k, x, y).place(BODY.radius_m))
                    .height_mm
            };
            x > 3072
                && y > 3072
                && x + 3072 < n
                && y + 3072 < n
                && (0..max_height).contains(&sample(x, y))
                && [(x - 2048, y), (x + 2048, y), (x, y - 2048), (x, y + 2048)]
                    .into_iter()
                    .any(|(x, y)| sample(x, y) < 0)
        })
}

pub(super) fn islet_sites(planet: &Planet, cuts: &Path) -> Result<(), Box<dyn Error>> {
    const SIDE: usize = 49;
    const WIDTH: f64 = 4000.0;
    let step = WIDTH / ((SIDE - 1) as f64 * f64::from(BODY.radius_m));
    let mut best: Option<(usize, f64, f64)> = None;
    for coast in coastal_sites(planet, 400_000).take(512) {
        let [lat, lon] = position(coast);
        let (a, b) = (lat.to_radians(), lon.to_radians());
        let mut height: [i32; SIDE * SIDE] = std::array::from_fn(|i| {
            let y = (i / SIDE) as f64 - (SIDE / 2) as f64;
            let x = (i % SIDE) as f64 - (SIDE / 2) as f64;
            planet.height_at(direction(a + y * step, b + x * step / a.cos()))
        });
        let mut islands = 0;
        for i in 0..height.len() {
            if height[i] <= 0 {
                continue;
            }
            let (mut count, mut peak, mut edge) = (0, 0, false);
            let mut queue = vec![i];
            while let Some(p) = queue.pop() {
                if height[p] <= 0 {
                    continue;
                }
                count += 1;
                peak = peak.max(std::mem::take(&mut height[p]));
                let (x, y) = (p % SIDE, p / SIDE);
                if x == 0 || y == 0 || x + 1 == SIDE || y + 1 == SIDE {
                    edge = true;
                }
                queue.extend(
                    [x > 0, x + 1 < SIDE, y > 0, y + 1 < SIDE]
                        .into_iter()
                        .zip([p.wrapping_sub(1), p + 1, p.wrapping_sub(SIDE), p + SIDE])
                        .filter_map(|(inside, q)| inside.then_some(q)),
                );
            }
            if !edge && (2..=90).contains(&count) && (1800..=80_000).contains(&peak) {
                islands += 1;
            }
        }
        if islands > 0 && best.is_none_or(|(n, ..)| islands > n) {
            best = Some((islands, lat, lon));
        }
    }
    let (n, lat, lon) = best.ok_or("no detached islet on the sampled coast cuts")?;
    writeln!(File::create(cuts)?, "islets {lat} {lon} {WIDTH}")?;
    println!("islets {n} detached low peaks near {lat:.4} {lon:.4}");
    Ok(())
}

pub(super) fn ice_sites(planet: &Planet, cuts: &Path) -> Result<(), Box<dyn Error>> {
    let k = planet.k();
    for coast in (0..20_000).map(|i| random_post(1800 + i, k)) {
        let [lat, lon] = position(coast);
        if !(52.0..70.0).contains(&lat.abs()) {
            continue;
        }
        let (a, b) = (lat.to_radians(), lon.to_radians());
        let cover = |step: f64| {
            let step = step / f64::from(BODY.radius_m);
            let mut ice = 0;
            for y in -2..=2 {
                for x in -2..=2 {
                    let at = address(
                        direction(a + f64::from(y) * step, b + f64::from(x) * step / a.cos()),
                        k,
                    );
                    let post = planet.post(at, k);
                    if post.surface == Surface::Ice {
                        ice += 1;
                    } else if post.height_mm >= BODY.sea_mm {
                        return 0;
                    }
                }
            }
            ice
        };
        let close = cover(350.0);
        if (8..=17).contains(&close) && (8..=17).contains(&cover(3600.0)) {
            let mut out = File::create(cuts)?;
            writeln!(out, "ice-wide {lat} {lon} 20000")?;
            writeln!(out, "ice-close {lat} {lon} 2000")?;
            println!("ice edge {close}/25 samples frozen at {lat:.4} {lon:.4}");
            return Ok(());
        }
    }
    Err("no mixed sea ice and open leads in the sampled ocean".into())
}

pub(super) fn coast(planet: &Planet, cuts: &Path, mode: &str) -> Result<(), Box<dyn Error>> {
    let sites: Vec<_> = if mode == "record" {
        let sites: Vec<_> = coastal_sites(planet, 80_000).take(64).collect();
        let mut file = File::create(cuts)?;
        for at in &sites {
            writeln!(file, "{}", at.0)?;
        }
        sites
    } else {
        fs::read_to_string(cuts)?
            .lines()
            .map(|line| line.parse().map(PostAddr))
            .collect::<Result<_, _>>()?
    };
    if sites.len() != 64 {
        return Err("give the 64 recorded coast cuts".into());
    }
    let mut axes = 0;
    let mut diagonals = 0;
    let mut middle = 0;
    let mut n = 0;
    let (mut shore_axes, mut shore_total) = (0, 0);
    for a in sites {
        let (_, face, k, i, j) = a.parts();
        // Map-scale detail at roughly 48 m spacing. Classify the dominant
        // curvature axis within 15 degrees of the face axes or diagonals.
        let mut cell = [[0i64; 49]; 49];
        for (y, row) in cell.iter_mut().enumerate() {
            for (x, h) in row.iter_mut().enumerate() {
                let at = PostAddr::new(
                    BODY.id,
                    face,
                    k,
                    i - 1536 + x as u32 * 64,
                    j - 1536 + y as u32 * 64,
                );
                *h = i64::from(planet.post(at, k).height_mm);
            }
        }
        for y in 1..48 {
            for x in 1..48 {
                let h = cell[y][x];
                if h.abs() > 200_000 {
                    continue;
                }
                let xx = cell[y][x - 1] + cell[y][x + 1] - 2 * h;
                let yy = cell[y - 1][x] + cell[y + 1][x] - 2 * h;
                let xy2 = (cell[y - 1][x - 1] + cell[y + 1][x + 1]
                    - cell[y - 1][x + 1]
                    - cell[y + 1][x - 1])
                    / 2;
                let axial = (xx - yy).abs();
                let diagonal = xy2.abs();
                if axial.max(diagonal) < 1_000 {
                    continue;
                }
                if axial * 577 > diagonal * 1000 {
                    axes += 1;
                } else if diagonal * 577 > axial * 1000 {
                    diagonals += 1;
                } else {
                    middle += 1;
                }
            }
        }
        for y in 0..48 {
            for x in 0..48 {
                let [a, b, c, d] = [
                    cell[y][x],
                    cell[y][x + 1],
                    cell[y + 1][x],
                    cell[y + 1][x + 1],
                ];
                if a.min(b).min(c).min(d) >= 0 || a.max(b).max(c).max(d) < 0 {
                    continue;
                }
                // Estimate the waterline normal from the bilinear cell slope.
                let dx = (b + d - a - c).abs();
                let dy = (c + d - a - b).abs();
                shore_total += 1;
                shore_axes += u32::from(dx.min(dy) * 1000 < dx.max(dy) * 268);
            }
        }
        n += 1;
    }
    let total = (axes + diagonals + middle) as f64;
    let axial_share = f64::from(axes) / total;
    println!(
        "coast cuts={n} axes={axes} ({:.2}%) diagonals={diagonals} ({:.2}%) intermediate={middle}",
        100.0 * axial_share,
        100.0 * f64::from(diagonals) / total
    );
    println!(
        "waterline axes={shore_axes}/{shore_total} ({:.2}%)",
        100.0 * f64::from(shore_axes) / f64::from(shore_total)
    );
    if mode == "check" && !(axial_share < 0.4) {
        return Err("at least 40% of coastal bends align with the cube axes".into());
    }
    Ok(())
}

fn fits(planet: &Planet, at: PostAddr) -> bool {
    let (_, face, k, i, j) = at.parts();
    let edge = (1 << k) - 1;
    if i < 32 || j < 32 || i > edge - 32 || j > edge - 32 {
        return false;
    }
    let h = |x: i32, y: i32| {
        let at = PostAddr::new(
            BODY.id,
            face,
            k,
            (i as i32 + x) as u32,
            (j as i32 + y) as u32,
        );
        let (height, water) = planet.height_and_water_at(at.direction());
        if water.is_some() { BODY.sea_mm } else { height }
    };
    let center = h(0, 0);
    center > 0
        && [(28, 0), (0, 28), (20, 20), (-20, 20)]
            .into_iter()
            .all(|(x, y)| {
                let a = h(x, y);
                let b = h(-x, -y);
                a.min(b) > 0 && a.abs_diff(b) <= 6_800 && (a + b - 2 * center).abs() <= 2_000
            })
}

pub(super) fn landing(
    planet: &Planet,
    painter: &Painter,
    path: &Path,
    record: bool,
) -> Result<(), Box<dyn Error>> {
    let mut trials = [0u32; 9];
    let mut passes = [0u32; 9];
    if record {
        let mut f = File::create(path)?;
        for q in 0.. {
            let a = random_post(q + 4_300, planet.k());
            let (sample, land) = planet.paint_post_with_land(a, painter).unwrap();
            if sample.height_mm <= 0 {
                continue;
            }
            let biome = land.biome(sample.record) as usize;
            if trials[biome] == 2_000 {
                continue;
            }
            trials[biome] += 1;
            passes[biome] += u32::from(fits(planet, a));
            writeln!(f, "{} {biome}", a.0)?;
            if trials.iter().all(|&n| n == 2_000) {
                break;
            }
        }
    } else {
        for line in fs::read_to_string(path)?.lines() {
            let (a, biome) = line.split_once(' ').ok_or("invalid landing record")?;
            let a = PostAddr(a.parse()?);
            let biome: usize = biome.parse()?;
            trials[biome] += 1;
            passes[biome] += u32::from(fits(planet, a));
        }
    }
    for (i, biome) in Biome::ALL.into_iter().enumerate() {
        println!("landing {biome:?} {}/{}", passes[i], trials[i]);
    }
    Ok(())
}

pub(super) fn cost(planet: &Planet) {
    let k = planet.k();
    let posts: Vec<_> = (0..1_000_000).map(|q| random_post(q + 341, k)).collect();
    let start = Instant::now();
    for a in posts {
        black_box(planet.post(black_box(a), k));
    }
    println!("post {:.1} ns", start.elapsed().as_secs_f64() * 1_000.0);
}
