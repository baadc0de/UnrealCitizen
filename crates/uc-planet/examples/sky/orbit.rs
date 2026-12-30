//! The clouds from orbit under a low sun, to judge their shapes: relief from the cover, cast shadows, warm light at the
//! terminator, a blue rim. No renderer: clouds are a height over the ball, two to sixteen times that of the weather, and the
//! sun stands still over the view.
use std::thread;

use uc_planet::sky::{Body, Node, v1::Weather};

use crate::{HEIGHT, Vec3, WIDTH, mix, project, whole};

/// Kilometres above the ground, and the place under the camera: latitude and longitude.
const CAMERA_KM: f64 = 520.0;
const OVER: [f64; 2] = [38.0, 0.0];
/// The view's heading from north to east, its angle under the horizontal, and its roll.
const VIEW: [f64; 3] = [60.0, 58.0, 24.0];
const VIEW_ANGLE: f64 = 56.0;
/// The sun over the place under the camera: heading and height.
const SUN: [f64; 2] = [105.0, 7.0];
/// Drawn height of the thickest cloud, km.
const CLOUD_KM: f32 = 22.0;

pub struct Orbit<'a> {
    pub weather: &'a Weather,
    pub body: Body,
    pub level: u8,
    pub threads: usize,
    radius: f64,
    camera: Vec3,
    axes: [Vec3; 3],
    sun: Vec3,
    ground: Vec<[f32; 3]>,
}

/// Height, share of the ground that is hidden, high deck.
type Cloud = [f32; 3];

fn dot(p: Vec3, q: Vec3) -> f64 {
    p[0] * q[0] + p[1] * q[1] + p[2] * q[2]
}

fn cross(p: Vec3, q: Vec3) -> Vec3 {
    std::array::from_fn(|k| p[(k + 1) % 3] * q[(k + 2) % 3] - p[(k + 2) % 3] * q[(k + 1) % 3])
}

/// `p * a + q * b`.
fn sum(p: Vec3, a: f64, q: Vec3, b: f64) -> Vec3 {
    std::array::from_fn(|k| p[k] * a + q[k] * b)
}

fn unit(p: Vec3) -> Vec3 {
    let far = dot(p, p).sqrt();
    p.map(|c| c / far)
}

fn smooth(x: f64, lo: f64, hi: f64) -> f64 {
    let t = ((x - lo) / (hi - lo)).clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

impl<'a> Orbit<'a> {
    pub fn new(
        weather: &'a Weather,
        body: Body,
        level: u8,
        threads: usize,
        ground: Vec<[f32; 3]>,
    ) -> Self {
        // PROTOTYPE
        let mut v = [CAMERA_KM, OVER[0], OVER[1], VIEW[0], VIEW[1], VIEW[2], SUN[0], SUN[1]];
        if let Ok(text) = std::env::var("ORBIT") {
            for (to, word) in v.iter_mut().zip(text.split(',')) {
                *to = word.parse().unwrap();
            }
        }
        let (camera_km, over, view, sun) = (v[0], [v[1], v[2]], [v[3], v[4], v[5]], [v[6], v[7]]);
        let [lat, lon] = over.map(f64::to_radians);
        let up = [lat.cos() * lon.cos(), lat.cos() * lon.sin(), lat.sin()];
        // (the body turns so that the sun rises on this side, against the longitude)
        let east = [lon.sin(), -lon.cos(), 0.0];
        let north = [-lat.sin() * lon.cos(), -lat.sin() * lon.sin(), lat.cos()];
        let towards = |heading: f64, high: f64| {
            let (heading, high) = (heading.to_radians(), high.to_radians());
            let flat = sum(north, heading.cos(), east, heading.sin());
            sum(flat, high.cos(), up, high.sin())
        };
        let ahead = towards(view[0], -view[1]);
        let right = unit(cross(ahead, up));
        let top = cross(right, ahead);
        let (s, c) = view[2].to_radians().sin_cos();
        let radius = f64::from(body.radius_m) / 1e3;
        Self {
            weather,
            body,
            level,
            threads,
            radius,
            camera: up.map(|c| c * (radius + camera_km)),
            axes: [sum(right, c, top, -s), sum(right, s, top, c), ahead],
            sun: towards(sun[0], sun[1]),
            ground,
        }
    }

    pub fn clouds(&self, keyframe: u32) -> Vec<Vec<Cloud>> {
        let cloud = |n: &Node| {
            let [low, high] = [n.cover_low, n.cover_high].map(|c| f32::from(c) / 255.0);
            let thick = (n.top_m() - n.base_m()) as f32 / 1_000.0;
            [(low * (5.0 + 2.5 * thick)).min(CLOUD_KM), low, high]
        };
        whole(self.weather, self.body, self.level, keyframe, self.threads)
            .iter()
            .map(|face| face.iter().map(cloud).collect())
            .collect()
    }

    /// `share` of the way from the clouds of one keyframe to those of the next.
    pub fn frame(&self, clouds: [&[Vec<Cloud>]; 2], share: f32) -> Vec<u8> {
        let mut image = vec![0; WIDTH * HEIGHT * 3];
        let rows = std::sync::Mutex::new(image.chunks_mut(WIDTH * 3).enumerate());
        thread::scope(|scope| {
            for _ in 0..self.threads {
                scope.spawn(|| {
                    loop {
                        let Some((y, row)) = rows.lock().unwrap().next() else {
                            return;
                        };
                        for (x, rgb) in row.chunks_mut(3).enumerate() {
                            rgb.copy_from_slice(&self.pixel(clouds, share, x, y));
                        }
                    }
                });
            }
        });
        image
    }

    fn cloud(&self, clouds: [&[Vec<Cloud>]; 2], share: f32, d: Vec3) -> Cloud {
        let side = (self.weather.nodes_a_side(self.body.id) >> self.level) as usize;
        let (face, i, j) = project(d);
        let line = |v: f64| {
            let v = v.clamp(0.0, 1.0) * side as f64;
            let node = (v as usize).min(side - 1);
            (node, (v - node as f64) as f32)
        };
        let ((i, s), (j, t)) = (line(i), line(j));
        let at = j * (side + 1) + i;
        let read = |clouds: &[Vec<Cloud>]| {
            let face = &clouds[usize::from(face)];
            let near = mix(face[at], face[at + 1], s);
            mix(near, mix(face[at + side + 1], face[at + side + 2], s), t)
        };
        mix(read(clouds[0]), read(clouds[1]), share)
    }

    fn pixel(&self, clouds: [&[Vec<Cloud>]; 2], share: f32, x: usize, y: usize) -> [u8; 3] {
        let scale = 2.0 * (VIEW_ANGLE.to_radians() / 2.0).tan() / WIDTH as f64;
        let a = (x as f64 + 0.5 - WIDTH as f64 / 2.0) * scale;
        let b = (HEIGHT as f64 / 2.0 - y as f64 - 0.5) * scale;
        let [right, top, ahead] = self.axes;
        let ray = unit(sum(sum(right, a, top, b), 1.0, ahead, 1.0));
        let along = dot(self.camera, ray);
        let nearest = sum(self.camera, 1.0, ray, -along);
        let miss = dot(nearest, nearest).sqrt();
        let blue = [0.25f32, 0.5, 1.0];
        let mut light = [0f32; 3];
        if miss < self.radius {
            let far = -along - (self.radius * self.radius - miss * miss).sqrt();
            let up = unit(sum(self.camera, 1.0, ray, far));
            light = self.lit(clouds, share, up);
            let slant = -dot(ray, up);
            let air = 1.0 - (-0.035 / (slant + 0.02)).exp();
            let day = smooth(dot(up, self.sun), -0.12, 0.25);
            light = std::array::from_fn(|k| {
                light[k] * (1.0 - air as f32) + blue[k] * (air * day * 0.8) as f32
            });
        } else {
            let day = smooth(dot(unit(nearest), self.sun), -0.15, 0.3);
            let rim = (-(miss - self.radius) / 16.0).exp() * day;
            light = std::array::from_fn(|k| light[k] + blue[k] * rim as f32 * 0.9);
        }
        light.map(|c| ((1.0 - (-1.5 * c).exp()).powf(1.0 / 2.2) * 255.0).round() as u8)
    }

    /// Light from a place on the ball.
    fn lit(&self, clouds: [&[Vec<Cloud>]; 2], share: f32, up: Vec3) -> [f32; 3] {
        let cloud = |d: Vec3| self.cloud(clouds, share, d);
        let [height, hidden, high] = cloud(up);
        let sine = dot(up, self.sun);
        let flat = unit(sum(self.sun, 1.0, up, -sine));
        let side = cross(up, flat);
        // The slope of the cloud's top towards the sun, over 6 km, tilts it to or from the light.
        let step = 3.0 / self.radius;
        let near = |along: Vec3, s: f64| f64::from(cloud(unit(sum(up, 1.0, along, s * step)))[0]);
        let slope = [flat, side].map(|along| (near(along, 1.0) - near(along, -1.0)) / 6.0);
        let level = (1.0 - sine * sine).sqrt();
        let tilted =
            (sine - slope[0] * level) / (1.0 + slope[0] * slope[0] + slope[1] * slope[1]).sqrt();
        // What stands between the place and the sun.
        let shaded = |from: f64| {
            let mut seen = 1f64;
            for n in 1..=20 {
                let s = 3.0 * f64::from(n) * (1.0 + 0.12 * f64::from(n));
                let ray = from + s * sine + s * s / (2.0 * self.radius);
                if ray > f64::from(CLOUD_KM) || seen <= 0.0 {
                    break;
                }
                let q = unit(sum(up, 1.0, flat, s / self.radius));
                seen = seen.min(1.0 - (f64::from(cloud(q)[0]) - ray) / 3.0);
            }
            seen.clamp(0.0, 1.0)
        };
        let day = smooth(sine, -0.06, 0.1);
        let path = 1.0 / (sine.max(0.0) + 0.06);
        let sun = [0.035, 0.075, 0.16].map(|t: f64| (-t * path).exp() * day * 1.9);
        let sky = [0.055, 0.075, 0.11].map(|c| c * smooth(sine, -0.16, 0.3));
        let shine = |colour: [f32; 3], lit: f64| -> [f32; 3] {
            std::array::from_fn(|k| colour[k] * (sun[k] * lit + sky[k]) as f32)
        };
        let latitude = (up[2].asin().to_degrees() + 90.0).min(179.9);
        let row = latitude as usize;
        let ground = mix(
            self.ground[row],
            self.ground[row + 1],
            latitude.fract() as f32,
        );
        let ground = ground.map(|c| (c / 255.0).powf(2.2) * 0.8);
        let below = shine(ground, sine.max(0.0) * shaded(0.0));
        let white = shine(
            [0.92; 3],
            (0.25 * sine.max(0.0) + 0.75 * tilted.max(0.0)) * shaded(f64::from(height) + 0.5),
        );
        let veil = shine([0.9; 3], sine.max(0.0));
        let hidden = smooth(f64::from(hidden), 0.12, 0.6) as f32;
        mix(mix(below, white, hidden), veil, high * 0.25)
    }
}
