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

pub(super) fn write(folder: &Path, planet: &Planet) -> Result<(), String> {
    let panel = WIDTH * HEIGHT;
    let mut pixels = vec![[0.0; 3]; 4 * panel];
    let (mut area, mut total_rain, mut land_area, mut land_rain, mut dry) = (0., 0., 0., 0., 0.);
    let radius = f64::from(BODY.radius_m) * 1024.0;
    for y in 0..HEIGHT {
        let lat = PI * (0.5 - (y as f64 + 0.5) / HEIGHT as f64);
        let (sin, cos) = lat.sin_cos();
        for x in 0..WIDTH {
            let lon = TAU * ((x as f64 + 0.5) / WIDTH as f64 - 0.5);
            let place =
                [cos * lon.cos(), cos * lon.sin(), sin].map(|v| (v * radius).round() as i64);
            let sample = planet.climate_sample(place);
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
            pixels[i + 3 * panel] = if sample.river > 0 {
                let strength = (f64::from(sample.river) / 96.0).clamp(0.18, 1.0);
                mix(channel_base, [86., 210., 235.], strength)
            } else {
                channel_base
            };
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
