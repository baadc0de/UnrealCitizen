//! Vector arithmetic and the map projection used by the pictures.
use std::f64::consts::FRAC_PI_4;

pub use crate::render_work::parallel;
use crate::{BODY, K};
use uc_planet::PostAddr;

pub type V3 = [f64; 3];

pub const RADIUS: f64 = BODY.radius_m as f64;
pub const SEA: f64 = BODY.sea_mm as f64 * 0.001;
/// Cells along a face.
pub const N: f64 = (1u32 << K) as f64;
/// The mean width of a finest cell.
pub const CELL: f64 = RADIUS * 2.0 * FRAC_PI_4 / N;

pub fn add(p: V3, q: V3) -> V3 {
    [p[0] + q[0], p[1] + q[1], p[2] + q[2]]
}

pub fn sub(p: V3, q: V3) -> V3 {
    [p[0] - q[0], p[1] - q[1], p[2] - q[2]]
}

pub fn scale(p: V3, s: f64) -> V3 {
    [p[0] * s, p[1] * s, p[2] * s]
}

pub fn times(p: V3, q: V3) -> V3 {
    [p[0] * q[0], p[1] * q[1], p[2] * q[2]]
}

pub fn mix(p: V3, q: V3, t: f64) -> V3 {
    add(scale(p, 1.0 - t), scale(q, t))
}

pub fn dot(p: V3, q: V3) -> f64 {
    p[0] * q[0] + p[1] * q[1] + p[2] * q[2]
}

pub fn cross(p: V3, q: V3) -> V3 {
    [
        p[1] * q[2] - p[2] * q[1],
        p[2] * q[0] - p[0] * q[2],
        p[0] * q[1] - p[1] * q[0],
    ]
}

pub fn length(p: V3) -> f64 {
    dot(p, p).sqrt()
}

pub fn unit(p: V3) -> V3 {
    scale(p, 1.0 / length(p))
}

/// The face that holds a direction and the place on it in finest cells, 0..=N on both axes.
pub fn to_face(d: V3) -> (u8, f64, f64) {
    let axis = if d[0].abs() >= d[1].abs() && d[0].abs() >= d[2].abs() {
        0
    } else if d[1].abs() >= d[2].abs() {
        1
    } else {
        2
    };
    let along = |v: f64| ((v.atan() / FRAC_PI_4 + 1.0) * (N * 0.5)).clamp(0.0, N);
    let face = 2 * axis as u8 + u8::from(d[axis] < 0.0);
    (
        face,
        along(d[(axis + 1) % 3] / d[axis].abs()),
        along(d[(axis + 2) % 3] / d[axis]),
    )
}

/// The inverse of `to_face`.
pub fn from_face(face: u8, x: f64, y: f64) -> V3 {
    let tan = |x: f64| (FRAC_PI_4 * (2.0 * x / N - 1.0)).tan();
    unit(uc_planet::lattice::direction_uv(face, tan(x), tan(y)))
}

/// The nearest post of a lattice level.
pub fn nearest(d: V3, level: u8) -> PostAddr {
    let (face, x, y) = to_face(d);
    let step = f64::from(1u32 << (K - level));
    let post = |x: f64| ((x / step).round() * step) as u32;
    PostAddr::new(BODY.id, face, K, post(x), post(y))
}

/// East and north on the ground at `up`.
pub fn compass(up: V3) -> (V3, V3) {
    let pole = if up[2].abs() < 0.99999 {
        [0.0, 0.0, 1.0]
    } else {
        [0.0, 1.0, 0.0]
    };
    let east = unit(cross(pole, up));
    (east, cross(up, east))
}

/// The horizontal direction of a heading: radians, clockwise from north.
pub fn heading(up: V3, angle: f64) -> V3 {
    let (east, north) = compass(up);
    add(scale(east, angle.sin()), scale(north, angle.cos()))
}

/// The place `metres` over the ground along a horizontal direction.
pub fn walk(up: V3, along: V3, metres: f64) -> V3 {
    let a = metres / RADIUS;
    unit(add(scale(up, a.cos()), scale(along, a.sin())))
}
