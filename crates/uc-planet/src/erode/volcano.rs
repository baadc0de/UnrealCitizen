//! Volcanoes: built in one go, then worn by the steps that follow.
use super::{
    grid::Grid,
    noise::{greatest, least, octaves},
    place::{Cone, Place},
};

/// Slope of a cinder cone: loose stones at rest.
pub(super) const CINDER_SLOPE: f64 = 0.55;
/// Height of the ridges that flows of lava leave down the flanks of a large cone, m.
const FLOW_M: f64 = 70.0;

/// Adds the large cones to the ground.
pub(super) fn raise_cones(place: &Place, grid: &mut Grid) {
    for (k, cone) in place.cones.iter().enumerate() {
        let caldera = place.dials.volcanoes.caldera && k == 0;
        add(grid, cone, f64::INFINITY, |far, angle| {
            large(cone, caldera, far, angle)
        });
    }
}

/// Adds the small ones.
pub(super) fn raise_cinder_cones(place: &Place, grid: &mut Grid) {
    for cone in &place.cinder_cones {
        add(grid, cone, cone.radius_m, |far, angle| {
            let flank = cone.height_m - CINDER_SLOPE * far;
            let bowl = cone.height_m * 0.45 + 0.5 * CINDER_SLOPE * far;
            least(flank, bowl) * (0.9 + 0.2 * around(cone.seed, angle, 2.0, 0.0, 2))
        });
    }
}

/// Adds a height by the distance from the cone's middle and the direction, up to `reach_m`.
fn add(grid: &mut Grid, cone: &Cone, reach_m: f64, height: impl Fn(f64, f64) -> f64) {
    let middle = |k: usize| (k as f64 + 0.5) * grid.cell_m;
    for (cell, ground) in grid.height.iter_mut().enumerate() {
        let x = middle(cell % grid.cells) - cone.x;
        let y = middle(cell / grid.cells) - cone.y;
        let far = libm::sqrt(x * x + y * y);
        if far <= reach_m {
            *ground += height(far, libm::atan2(y, x));
        }
    }
}

/// Noise on a circle of the plane, `radius` units wide and shifted by `shift`: it closes on itself.
fn around(seed: u64, angle: f64, radius: f64, shift: f64, count: u32) -> f64 {
    let (x, y) = (libm::cos(angle) * radius, libm::sin(angle) * radius);
    octaves(seed, x + shift, y, count)
}

/// A cone with concave flanks, lobes of lava, ridges of flows, and a crater or a caldera.
fn large(cone: &Cone, caldera: bool, far: f64, angle: f64) -> f64 {
    let profile = |t: f64| cone.height_m * (libm::exp(-t) * 0.75 + 0.25 * libm::exp(-t * t * 0.35));
    let lobes = 1.0
        + 0.22 * around(cone.seed, angle, 2.5, 7.0, 3)
        + 0.10 * around(cone.seed ^ 5, angle, 9.0, far / 2500.0, 2);
    let radius = cone.radius_m * lobes;
    let t = far / radius;
    let mut height = profile(t);
    if caldera {
        // Inside the rim a floor at 0.62 of its height, which rises steeply to the rim.
        let rim = 0.55 * radius;
        if far < rim {
            let edge = profile(0.55);
            let s = (far / rim) * (far / rim);
            height = edge * (0.62 + 0.38 * (s * (s * s))) + 0.03 * (height - edge);
        }
    } else {
        let crater = 0.085 * cone.radius_m;
        if far < 2.0 * crater {
            let s = far / crater;
            let bowl = 1.0 - least(s * s / 2.0, 1.0);
            height -= 0.144 * cone.height_m * bowl * (1.0 - 0.25 * s);
        }
    }
    let ridges = around(cone.seed ^ 9, angle, 6.0, far / 9000.0, 3);
    let ridge = greatest(1.0 - libm::fabs(ridges) * 2.2, 0.0);
    height + FLOW_M * ridge * least(t * 1.2, 1.0) * libm::exp(-t * 0.5)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_large_cone_has_no_seam_where_the_angle_starts_again() {
        let half_turn = std::f64::consts::PI;
        for seed in 0..50 {
            let cone = Cone {
                seed,
                x: 0.0,
                y: 0.0,
                height_m: 3000.0,
                radius_m: 8000.0,
            };
            for far in [500.0, 3000.0, 9000.0, 16_000.0] {
                let height = |angle| large(&cone, seed % 2 == 0, far, angle);
                let step = libm::fabs(height(half_turn - 1e-7) - height(1e-7 - half_turn));
                assert!(step < 0.01, "seed {seed}, {far} m out: a step of {step} m");
            }
        }
    }
}
