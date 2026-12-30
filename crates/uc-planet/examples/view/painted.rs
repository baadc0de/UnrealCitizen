//! Low-flight and orbital views of the surface records, with example lighting.

use std::path::Path;
use uc_planet::{Planet, paint as surface};

use crate::{
    BODY,
    field::Field,
    maths::{N, RADIUS, V3, add, compass, dot, heading, mix, parallel, scale, to_face, unit, walk},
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

pub fn write(
    folder: &Path,
    planet: &Planet,
    threads: usize,
    land: bool,
    orbit: bool,
) -> Result<(), String> {
    if land {
        let field = Field::new(planet);
        // Camera marks on the example's seed-1 body.
        let valley = [0.80747217881408, -0.5661383212214067, -0.16575910739941205];
        let hills = walk(valley, heading(valley, 5.105), 1720.0);
        let shore = [0.676392441255748, -0.6139919833730066, -0.4068256503291931];
        let coast = walk(shore, heading(shore, -2.35), 1100.0);
        let forest = [-0.4398152832377417, 0.8743830900775649, 0.20497982441429186];
        let peak = [
            -0.45240007009818056,
            0.8665078503216626,
            0.21094625359577487,
        ];
        for (name, up, azimuth, above_ground, pitch, size) in [
            ("hills", hills, 3.57, 750.0, -7.0, SIZE),
            ("coast", coast, -0.56, 940.0, -18.0, CONTACT),
            (
                "desert",
                direction(-115.0, -32.0),
                0.9,
                860.0,
                -12.0,
                CONTACT,
            ),
            ("forest", forest, 1.178097245096, 780.0, -6.0, CONTACT),
            ("mountains", peak, 1.338097245096, 2300.0, -12.0, CONTACT),
        ] {
            let altitude = field.probe(up, 1.0).max(0.0) + above_ground;
            let sun_side = if name == "hills" { 1.44 } else { -1.34 };
            let camera = Camera::new(up, altitude, azimuth, f64::to_radians(pitch), size)
                .warm_light(up, azimuth + sun_side);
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
    let eye = direction(-82.0, -5.0);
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
                        (x as f64 + 0.5 - 482.0) / 1410.0,
                        (1170.0 - y as f64 - 0.5) / 1410.0,
                    );
                    let plane = add(scale(right, x), scale(up, y));
                    let r2 = x * x + y * y;
                    if r2 >= 1.0 {
                        let height = (r2.sqrt() - 1.0) * RADIUS;
                        let sun = dot(unit(plane), sun);
                        let glow = add(
                            scale([57., 108., 184.], (-height / 8800.0).exp()),
                            scale([87., 100., 71.], (-height / 3200.0).exp()),
                        );
                        return scale(glow, ((sun + 0.18) / 0.7).clamp(0.04, 1.0));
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
                            unit(mix(
                                radial,
                                p.normal_q15.map(|v| f64::from(v) / 32767.0),
                                0.37,
                            ))
                        };
                        let t = (dot(radial, sun) * 1.67 + 0.19).clamp(0.0, 1.0);
                        let day = t * t * (3.0 - 2.0 * t);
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
