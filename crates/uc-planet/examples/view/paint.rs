//! The one palette, by height above the sea, slope and the design's hints, and the pictures' files.
use std::{fs::File, io::BufWriter, path::Path};

use crate::maths::{SEA, V3, mix};

const LAND: [(f64, V3); 6] = [
    (0.0, [86.0, 122.0, 70.0]),
    (300.0, [120.0, 140.0, 80.0]),
    (900.0, [150.0, 140.0, 100.0]),
    (1800.0, [128.0, 116.0, 104.0]),
    (2900.0, [150.0, 140.0, 132.0]),
    (3300.0, [240.0, 240.0, 245.0]),
];
const ROCK: V3 = [112.0, 106.0, 100.0];
const SAND: V3 = [214.0, 200.0, 160.0];
/// Dry ground, sRGB 0..255. `slope` is the rise per metre.
pub fn land(ground_m: f64, slope: f64) -> V3 {
    let a = (ground_m - SEA).max(0.0);
    let mut colour = LAND[LAND.len() - 1].1;
    for window in LAND.windows(2) {
        let [(lo, low), (hi, high)] = [window[0], window[1]];
        if a <= hi {
            colour = mix(low, high, (a - lo) / (hi - lo));
            break;
        }
    }
    let degrees = slope.atan().to_degrees();
    let steep = ((degrees - 22.0) / 14.0).clamp(0.0, 1.0);
    colour = mix(colour, ROCK, steep);
    mix(colour, SAND, (1.0 - a / 6.0).max(0.0))
}

pub fn water(depth_m: f64) -> V3 {
    let t = (1.0 - (depth_m / 3000.0).min(1.0)).powi(2);
    mix([10.0, 30.0, 70.0], [60.0, 120.0, 170.0], t)
}

/// sRGB 0..255 to linear 0..1, and back.
pub fn linear(c: V3) -> V3 {
    c.map(|c| {
        let c = c / 255.0;
        if c <= 0.04045 {
            c / 12.92
        } else {
            ((c + 0.055) / 1.055).powf(2.4)
        }
    })
}

pub fn display(c: V3) -> V3 {
    c.map(|c| {
        let c = c.clamp(0.0, 1.0);
        255.0
            * if c <= 0.0031308 {
                c * 12.92
            } else {
                1.055 * c.powf(1.0 / 2.4) - 0.055
            }
    })
}

pub fn write_png(dir: &Path, name: &str, [w, h]: [usize; 2], pixels: &[V3]) -> Result<(), String> {
    let path = dir.join(format!("{name}.png"));
    let file = File::create(&path).map_err(|e| format!("{}: {e}", path.display()))?;
    let mut encoder = png::Encoder::new(BufWriter::new(file), w as u32, h as u32);
    encoder.set_color(png::ColorType::Rgb);
    encoder.set_depth(png::BitDepth::Eight);
    let bytes: Vec<u8> = pixels
        .iter()
        .flat_map(|p| p.map(|c| c.round().clamp(0.0, 255.0) as u8))
        .collect();
    let mut writer = encoder
        .write_header()
        .map_err(|e| format!("{}: {e}", path.display()))?;
    writer
        .write_image_data(&bytes)
        .and_then(|_| writer.finish())
        .map_err(|e| format!("{}: {e}", path.display()))
}
