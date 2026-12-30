//! Air: single scattering of sunlight by gas and haze over the round planet, with a share for light scattered
//! more than once. It gives the sky, the haze with distance and the light on the ground. The sun's irradiance is 1.
use std::f64::consts::PI;

use crate::maths::{RADIUS, SEA, V3, add, dot, heading, length, scale, times, unit};

const TOP: f64 = 60_000.0;
/// Six tenths of the Earth's, so that a range 40 km away keeps its forms.
const GAS: V3 = [3.5e-6, 8.1e-6, 19.9e-6];
const GAS_HEIGHT: f64 = 8_000.0;
const HAZE: f64 = 5.0e-6;
const HAZE_LOST: f64 = 5.5e-6;
const HAZE_HEIGHT: f64 = 1_500.0;
const OZONE: V3 = [0.65e-6, 1.88e-6, 0.085e-6];
/// The part of the light scattered again, spread over all directions.
const AGAIN: f64 = 0.7;

const HEIGHTS: usize = 64;
const ANGLES: usize = 256;

pub struct Sky {
    pub sun: V3,
    /// Sunlight left after the air, by height and by the cosine from the zenith.
    left: Vec<V3>,
}

fn densities(height: f64) -> [f64; 3] {
    let h = height.max(0.0);
    [
        (-h / GAS_HEIGHT).exp(),
        (-h / HAZE_HEIGHT).exp(),
        (1.0 - (h - 25_000.0).abs() / 15_000.0).max(0.0),
    ]
}

fn lost([gas, haze, ozone]: [f64; 3]) -> V3 {
    std::array::from_fn(|c| GAS[c] * gas + HAZE_LOST * haze + OZONE[c] * ozone)
}

/// Where a ray leaves the air: (enters, leaves), or None when it misses.
fn through(origin: V3, d: V3, radius: f64) -> Option<(f64, f64)> {
    let b = dot(origin, d);
    let root = b * b - dot(origin, origin) + radius * radius;
    (root > 0.0 && root.sqrt() > b).then(|| ((-b - root.sqrt()).max(0.0), root.sqrt() - b))
}

impl Sky {
    pub fn new(sun: V3) -> Self {
        let mut left = Vec::with_capacity(HEIGHTS * ANGLES);
        for h in 0..HEIGHTS {
            let height = TOP * (h as f64 / (HEIGHTS - 1) as f64).powi(2);
            for a in 0..ANGLES {
                let cos = -0.25 + 1.25 * a as f64 / (ANGLES - 1) as f64;
                let origin = [0.0, 0.0, RADIUS + SEA + height];
                let d = [(1.0 - cos * cos).max(0.0).sqrt(), 0.0, cos];
                let end = through(origin, d, RADIUS + SEA + TOP).map_or(0.0, |t| t.1);
                let steps = 40;
                let mut depth = [0.0; 3];
                for s in 0..steps {
                    let t = end * (s as f64 + 0.5) / steps as f64;
                    let p = add(origin, scale(d, t));
                    let here = lost(densities(length(p) - RADIUS - SEA));
                    depth = add(depth, scale(here, end / steps as f64));
                }
                left.push(depth.map(|d| (-d).exp()));
            }
        }
        Self { sun, left }
    }

    /// The colour of the sun at a place, black behind the planet.
    pub fn sunlight(&self, p: V3) -> V3 {
        let r = length(p);
        let height = (r - RADIUS - SEA).clamp(0.0, TOP);
        let cos = dot(p, self.sun) / r;
        let dip = -(1.0 - ((RADIUS + SEA) / r.max(RADIUS + SEA)).powi(2)).sqrt();
        let shown = ((cos - dip) / 0.0094 + 0.5).clamp(0.0, 1.0);
        if shown == 0.0 {
            return [0.0; 3];
        }
        let y = (height / TOP).sqrt() * (HEIGHTS - 1) as f64;
        let x = ((cos + 0.25) / 1.25).clamp(0.0, 1.0) * (ANGLES - 1) as f64;
        let (y0, x0) = ((y as usize).min(HEIGHTS - 2), (x as usize).min(ANGLES - 2));
        let (fy, fx) = (y - y0 as f64, x - x0 as f64);
        let at = |y: usize, x: usize| self.left[y * ANGLES + x];
        std::array::from_fn(|c| {
            let low = at(y0, x0)[c] * (1.0 - fx) + at(y0, x0 + 1)[c] * fx;
            let high = at(y0 + 1, x0)[c] * (1.0 - fx) + at(y0 + 1, x0 + 1)[c] * fx;
            shown * (low * (1.0 - fy) + high * fy)
        })
    }

    /// Light that the air adds along a ray, and the share of what lies behind that it lets through.
    pub fn air(&self, origin: V3, d: V3, end: f64, steps: usize) -> (V3, V3) {
        let (mut light, mut clear) = ([0.0; 3], [1.0; 3]);
        let Some((enter, leave)) = through(origin, d, RADIUS + SEA + TOP) else {
            return (light, clear);
        };
        let end = end.min(leave);
        let cos = dot(d, self.sun);
        let gas_phase = 3.0 / (16.0 * PI) * (1.0 + cos * cos);
        let g: f64 = 0.76;
        let haze_phase = 3.0 / (8.0 * PI) * (1.0 - g * g) * (1.0 + cos * cos)
            / ((2.0 + g * g) * (1.0 + g * g - 2.0 * g * cos).powf(1.5));
        let mut from = enter;
        for s in 1..=steps {
            let to = enter + (end - enter) * (s as f64 / steps as f64).powi(2);
            let p = add(origin, scale(d, 0.5 * (from + to)));
            let here = densities(length(p) - RADIUS - SEA);
            let gone = lost(here);
            let sun = self.sunlight(p);
            for c in 0..3 {
                let (gas, haze) = (GAS[c] * here[0], HAZE * here[1]);
                let source = sun[c]
                    * (gas * gas_phase + haze * haze_phase + (gas + haze) * AGAIN / (4.0 * PI));
                let pass = (-gone[c] * (to - from)).exp();
                light[c] += clear[c] * source * (1.0 - pass) / gone[c].max(1e-12);
                clear[c] *= pass;
            }
            from = to;
        }
        (light, clear)
    }

    pub fn sky(&self, origin: V3, d: V3, steps: usize) -> V3 {
        self.air(origin, d, f64::INFINITY, steps).0
    }

    /// The light of the whole sky on level ground.
    pub fn on_the_ground(&self, p: V3) -> V3 {
        let up = unit(p);
        let (rings, around) = (8, 16);
        let mut sum = [0.0; 3];
        for ring in 0..rings {
            // Equal shares of the cosine-weighted hemisphere.
            let sin2 = (ring as f64 + 0.5) / rings as f64;
            for a in 0..around {
                let flat = heading(up, 2.0 * PI * a as f64 / around as f64);
                let d = add(scale(flat, sin2.sqrt()), scale(up, (1.0 - sin2).sqrt()));
                sum = add(sum, self.sky(p, d, 16));
            }
        }
        times(sum, [PI / (rings * around) as f64; 3])
    }
}
