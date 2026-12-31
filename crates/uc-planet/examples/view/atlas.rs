//! Equirectangular height, rain, temperature and river panels.
use super::{
    BODY,
    maths::{V3, mix},
    paint,
};
use std::{
    f64::consts::{PI, TAU},
    path::Path,
};
use uc_planet::Planet;

const WIDTH: usize = 1024;
const HEIGHT: usize = WIDTH / 2;
const DRY_RAIN_STEP: u8 = 16;
const RIVER_TAPS: usize = 4;

fn place(x: f64, y: f64, radius: f64) -> [i64; 3] {
    let lat = PI * (0.5 - y / HEIGHT as f64);
    let lon = TAU * (x / WIDTH as f64 - 0.5);
    let (sin, cos) = lat.sin_cos();
    [cos * lon.cos(), cos * lon.sin(), sin].map(|v| (v * radius).round() as i64)
}

pub(super) fn write(folder: &Path, planet: &Planet) -> Result<(), String> {
    let panel = WIDTH * HEIGHT;
    let mut pixels = vec![[0.0; 3]; 4 * panel];
    let (mut area, mut total_rain, mut land_area, mut land_rain, mut dry) = (0., 0., 0., 0., 0.);
    let radius = f64::from(BODY.radius_m) * 1024.0;
    for y in 0..HEIGHT {
        let lat = PI * (0.5 - (y as f64 + 0.5) / HEIGHT as f64);
        let cos = lat.cos();
        for x in 0..WIDTH {
            let sample = planet.climate_sample(place(x as f64 + 0.5, y as f64 + 0.5, radius));
            let height = f64::from(sample.height_mm - BODY.sea_mm) / 1000.0;
            let rain = f64::from(sample.rain) / 16.0;
            let temperature = f64::from(sample.temperature) / 100.0;
            area += cos;
            total_rain += cos * rain;

            let (topography, channel_base) = if height > 0.0 {
                land_area += cos;
                land_rain += cos * rain;
                if sample.rain < DRY_RAIN_STEP {
                    dry += cos;
                }
                (
                    paint::land(height, 0.0),
                    mix([24., 24., 19.], [101., 94., 83.], (height / 4000.).min(1.)),
                )
            } else {
                (paint::water(-height), [9., 15., 26.])
            };
            let i = y * WIDTH + x;
            pixels[i] = topography;
            pixels[i + panel] = ramp(
                rain / 9.0,
                [[173., 86., 42.], [225., 218., 153.], [34., 108., 194.]],
            );
            pixels[i + 2 * panel] = ramp(
                (temperature + 38.0) / 66.0,
                [[40., 67., 141.], [218., 232., 224.], [198., 57., 37.]],
            );
            // Max pooling preserves narrow channels that do not cross the sample at pixel centre.
            let mut river = sample.river;
            if height > -100.0 {
                for j in 0..RIVER_TAPS {
                    for i in 0..RIVER_TAPS {
                        let offset = |k| (k as f64 + 0.5) / RIVER_TAPS as f64;
                        let p = place(x as f64 + offset(i), y as f64 + offset(j), radius);
                        river = river.max(planet.climate_sample(p).river);
                    }
                }
            }
            let strength = (f64::from(river.saturating_sub(32)) / 64.0).min(1.0);
            pixels[i + 3 * panel] = mix(channel_base, [86., 210., 235.], strength);
        }
    }
    println!(
        "mean rain {:.2} mm/day globally, {:.2} on land; {:.2}% of land below 1 mm/day",
        total_rain / area,
        land_rain / land_area,
        100.0 * dry / land_area
    );
    paint::write_png(folder, "atlas", [WIDTH, 4 * HEIGHT], &pixels)
}

fn ramp(position: f64, [low, mid, high]: [V3; 3]) -> V3 {
    let t = position.clamp(0.0, 1.0) * 2.0;
    if t < 1.0 {
        mix(low, mid, t)
    } else {
        mix(mid, high, t - 1.0)
    }
}
