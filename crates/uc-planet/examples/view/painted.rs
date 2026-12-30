//! Low-flight and orbital views of the surface records, with example lighting.

use std::path::Path;
use uc_planet::{Planet, paint as surface};

use crate::{
    BODY,
    field::Field,
    maths::{
        N, RADIUS, V3, add, compass, dot, heading, mix, parallel, scale, to_face, unit, walk,
    },
    paint::write_png,
    perspective::Camera,
};

const SIZE: [usize; 2] = [1920, 1080];
const CONTACT: [usize; 2] = [800, 450];
const MAP_LEVEL: u8 = 10;

fn direction(lon: f64, lat: f64) -> V3 {
    let (s, c) = lat.to_radians().sin_cos();
    let (y, x) = lon.to_radians().sin_cos();
    [c * x, c * y, s]
}

fn sample(planet: &Planet, d: V3) -> uc_planet::ClimateSample {
    planet.climate_sample(d.map(|x| (x * RADIUS * 1024.0).round() as i64))
}

/// A flight path that looks along a wet valley with a visible range behind it.
fn valley(planet: &Planet, anchor: V3) -> (V3, f64) {
    let (east, north) = compass(anchor);
    let mut best = (f64::NEG_INFINITY, anchor, 0.0);
    for j in -8..=8 {
        for i in -8..=8 {
            let over = unit(add(
                anchor,
                add(
                    scale(east, f64::from(i) * 0.004),
                    scale(north, f64::from(j) * 0.004),
                ),
            ));
            let floor = sample(planet, over);
            if !(250_000..=2_450_000).contains(&floor.height_mm) || floor.rain < 28 {
                continue;
            }
            let h = f64::from(floor.height_mm) * 0.001;
            for step in 0..16 {
                let angle = std::f64::consts::TAU * f64::from(step) / 16.0;
                let forward = heading(over, angle);
                let first = sample(planet, walk(over, forward, 2200.0));
                let near = f64::from(first.height_mm) * 0.001;
                if near < 0.0 || near > h + 280.0 {
                    continue;
                }
                let centre = sample(planet, walk(over, forward, 6800.0));
                let v = f64::from(centre.height_mm) * 0.001;
                let sides = [-0.29, 0.29].map(|off| {
                    f64::from(
                        sample(planet, walk(over, heading(over, angle + off), 8700.0)).height_mm,
                    ) * 0.001
                });
                let high = [-0.35, -0.15, 0.1, 0.35]
                    .into_iter()
                    .map(|off| sample(planet, walk(over, heading(over, angle + off), 19_000.0)))
                    .max_by_key(|sample| sample.height_mm)
                    .unwrap();
                let far = f64::from(high.height_mm) * 0.001;
                let stream = f64::from(first.river.max(centre.river).max(floor.river));
                let relief = (sides[0].min(sides[1]) - v).clamp(-1600.0, 1600.0);
                let snow = (far - 2600.0).max(0.0) + f64::from((650 - high.temperature).max(0));
                let score = relief
                    + (far - h).clamp(-2200.0, 2500.0) * 0.52
                    + snow * 0.42
                    + stream * 3.2
                    + f64::from(floor.rain) * 2.5
                    - (v - h - 450.0).max(0.0) * 0.9;
                if score > best.0 {
                    best = (score, over, angle);
                }
            }
        }
    }
    (best.1, best.2)
}

fn dry_place(planet: &Planet) -> V3 {
    let mut best = (f64::NEG_INFINITY, direction(110.0, -22.0));
    for lon in (-175..=175).step_by(5) {
        for lat in (-35i32..=35).step_by(3).filter(|lat| lat.abs() >= 16) {
            let up = direction(f64::from(lon), f64::from(lat));
            let here = sample(planet, up);
            if !(180_000..=1_800_000).contains(&here.height_mm) || here.river > 0 {
                continue;
            }
            let far = sample(planet, walk(up, heading(up, 0.9), 12_000.0));
            if far.height_mm < 100_000 {
                continue;
            }
            let score = -(f64::from(here.rain) + f64::from(far.rain)) * 10.0
                + f64::from(far.height_mm - here.height_mm).clamp(-300_000.0, 1_000_000.0) / 4500.0;
            if score > best.0 {
                best = (score, up);
            }
        }
    }
    best.1
}

pub fn write(
    folder: &Path,
    planet: &Planet,
    threads: usize,
    land: bool,
    orbit: bool,
) -> Result<(), String> {
    if land {
        let field = Field::new(planet);
        let (hills, along) = valley(planet, direction(116.0, 11.6));
        let (forest, forest_heading) = valley(planet, direction(-35.5, -10.0));
        let peak = walk(hills, heading(hills, along), 16_000.0);
        for (name, up, azimuth, above_ground, pitch, size) in [
            ("hills", hills, along, 610.0, -5.0, SIZE),
            (
                "coast",
                direction(-42.0, -24.3),
                0.17,
                1800.0,
                -21.0,
                CONTACT,
            ),
            ("desert", dry_place(planet), 0.9, 1150.0, -11.0, CONTACT),
            ("forest", forest, forest_heading, 1050.0, -8.0, CONTACT),
            ("mountains", peak, along + 0.16, 2300.0, -12.0, CONTACT),
        ] {
            let altitude = field.probe(up, 1.0).max(0.0) + above_ground;
            let camera = Camera::new(up, altitude, azimuth, f64::to_radians(pitch), size)
                .warm_light(up, azimuth - 1.34);
            write_png(
                folder,
                name,
                size,
                &camera.painted_picture(&field, planet, threads),
            )?;
            println!("wrote {name} up={up:?} heading={azimuth:.12} altitude_m={altitude:.1}");
        }
    }
    if orbit {
        let pixels = orbital(planet, threads)?;
        write_png(folder, "orbit", SIZE, &pixels)?;
        println!("wrote orbit");
    }
    Ok(())
}

fn orbital(planet: &Planet, threads: usize) -> Result<Vec<V3>, String> {
    let eye = direction(-117.0, 24.0);
    let (right, up) = compass(eye);
    let sun = unit(add(
        scale(right, 0.66),
        add(scale(up, 0.68), scale(eye, 0.26)),
    ));
    let painter = surface::Painter::new(sun[2].asin());
    let maps = (0..6)
        .map(|face| {
            planet
                .map(face, MAP_LEVEL, &painter, threads)
                .ok_or_else(|| "orbit map does not fit the body's lattice".to_owned())
        })
        .collect::<Result<Vec<_>, _>>()?;
    let rows = parallel(
        SIZE[1],
        threads,
        || (),
        |(), y| {
            (0..SIZE[0])
                .map(|x| {
                    let (x, y) = (
                        (x as f64 + 0.5 - 645.0) / 1090.0,
                        (1003.0 - y as f64 - 0.5) / 1090.0,
                    );
                    let plane = add(scale(right, x), scale(up, y));
                    let r2 = x * x + y * y;
                    if r2 >= 1.0 {
                        let height = (r2.sqrt() - 1.0) * RADIUS;
                        let sun = dot(unit(plane), sun);
                        return scale(
                            [57., 108., 198.],
                            (-height / 8800.0).exp() * ((sun + 0.18) / 0.7).clamp(0.04, 1.0),
                        );
                    }
                    let z = (1.0 - r2).sqrt();
                    let radial = add(plane, scale(eye, z));
                    let (face, i, j) = to_face(radial);
                    let map = &maps[usize::from(face)];
                    let i = (i * map.side as f64 / N - 0.5).clamp(0.0, (map.side - 1) as f64);
                    let j = (j * map.side as f64 / N - 0.5).clamp(0.0, (map.side - 1) as f64);
                    let read = |di: usize, dj: usize| {
                        let p = map.texels[(j as usize + dj).min(map.side - 1) * map.side
                            + (i as usize + di).min(map.side - 1)];
                        let water = p.height_mm < BODY.sea_mm;
                        let albedo = if water {
                            surface::water(f64::from(BODY.sea_mm - p.height_mm) * 0.001)
                        } else {
                            surface::colour(p, true)
                        };
                        let normal = if water {
                            radial
                        } else {
                            p.normal_q15.map(|v| f64::from(v) / 32767.0)
                        };
                        let day = (dot(radial, sun) * 2.8 + 0.20).clamp(0.0, 1.0);
                        let diffuse = 0.015 + day * (0.32 + dot(normal, sun).max(0.0) * 0.87);
                        let dusk = (1.0 - day) * 0.73;
                        let ground = [
                            albedo[0],
                            albedo[1] * (1.0 - 0.34 * dusk),
                            albedo[2] * (1.0 - 0.60 * dusk),
                        ];
                        let limb = (1.0 - z).powi(5) * (0.56 * day + 0.035);
                        mix(scale(ground, diffuse), [104., 162., 218.], limb)
                    };
                    mix(
                        mix(read(0, 0), read(1, 0), i.fract()),
                        mix(read(0, 1), read(1, 1), i.fract()),
                        j.fract(),
                    )
                })
                .collect::<Vec<_>>()
        },
    );
    Ok(rows.into_iter().flatten().collect())
}
