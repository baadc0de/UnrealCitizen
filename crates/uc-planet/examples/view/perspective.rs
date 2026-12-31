//! A camera in the air or on the ground: rays marched over the round planet, cast shadows, sky light, haze.
//! The posts it reads are half a pixel apart at the distance of the ground it looks at.
use std::f64::consts::PI;
use uc_planet::{Planet, paint as surface_paint};

use crate::{
    field::{Field, Reader},
    maths::{
        CELL, RADIUS, SEA, V3, add, compass, cross, dot, heading, length, mix, nearest, parallel,
        scale, sub, times, unit, walk,
    },
    paint::{display, land, linear, water},
    sky::Sky,
};

/// The whole width of the picture.
const VIEW_ANGLE: f64 = 65.0;
/// The sun stands behind the left shoulder: this far from the view's heading, this high.
const SUN_FROM_VIEW: f64 = 115.0;
const SUN_HIGH: f64 = 32.0;
const EXPOSURE: f64 = 5.2;
/// The sky's light on the ground, brighter than it is, so that ground in shadow can be judged.
const FILL: f64 = 2.6;
/// Nothing on the planet is higher.
const CEILING: f64 = 10_000.0;
const BLOCK: usize = 32;

pub struct Camera {
    position: V3,
    axes: [V3; 3],
    size: [usize; 2],
    /// The angle of a pixel at the middle of the picture.
    pixel: f64,
    sun: V3,
}

/// Half a film's curve (the fit of the ACES curve by K. Narkowicz) for contrast, half a plain exposure for the shadows.
fn film(x: f64) -> f64 {
    let curve = (x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14)).min(1.0);
    0.5 * (curve + 1.0 - (-x).exp())
}

impl Camera {
    /// `height` is above the reference sphere; `view` is a heading and `pitch` an angle above the horizontal.
    pub fn new(over: V3, height: f64, view: f64, pitch: f64, size: [usize; 2]) -> Self {
        let flat = heading(over, view);
        let ahead = add(scale(flat, pitch.cos()), scale(over, pitch.sin()));
        let right = unit(cross(ahead, over));
        let half = (VIEW_ANGLE.to_radians() / 2.0).tan();
        let to_sun = heading(over, view - SUN_FROM_VIEW.to_radians());
        let high = SUN_HIGH.to_radians();
        Self {
            position: scale(over, RADIUS + height),
            axes: [right, cross(right, ahead), ahead],
            size,

            pixel: 2.0 * half / size[0] as f64,
            sun: add(scale(to_sun, high.cos()), scale(over, high.sin())),
        }
    }

    pub fn warm_light(mut self, over: V3, sun_heading: f64) -> Self {
        let high = 17f64.to_radians();
        self.sun = add(
            scale(heading(over, sun_heading), high.cos()),
            scale(over, high.sin()),
        );
        self
    }

    fn ray(&self, px: f64, py: f64) -> V3 {
        let [w, h] = self.size.map(|s| s as f64);
        let x = (px - w / 2.0) * self.pixel;
        let y = (h / 2.0 - py) * self.pixel;
        let [right, up, ahead] = self.axes;
        unit(add(ahead, add(scale(right, x), scale(up, y))))
    }

    fn spacing(&self, distance: f64) -> f64 {
        (0.5 * self.pixel * distance).max(CELL)
    }

    /// The distance to the ground or water along a ray from the camera.
    pub fn hit(&self, reader: &mut Reader, d: V3) -> Option<f64> {
        let gap = |reader: &mut Reader, t: f64| {
            let p = add(self.position, scale(d, t));
            let r = length(p);
            let top = reader.surface(scale(p, 1.0 / r), self.spacing(t)).top;
            (r - RADIUS - top, r, dot(p, d))
        };
        let (mut t, mut before) = (0.0, 0.0);
        loop {
            let (above, r, rising) = gap(reader, t);
            if above <= 0.0 {
                let (mut lo, mut hi) = (before, t);
                for _ in 0..10 {
                    let middle = 0.5 * (lo + hi);
                    if gap(reader, middle).0 > 0.0 {
                        lo = middle
                    } else {
                        hi = middle
                    }
                }
                return Some(hi);
            }
            if r > RADIUS + CEILING && rising > 0.0 {
                return None;
            }
            before = t;
            // Ground of up to 68 degrees cannot rise into the ray within this step.
            t += (0.4 * above).max(self.pixel * t).max(0.01);
        }
    }

    /// The share of the sun's disc that a place sees.
    fn sunlit(&self, reader: &mut Reader, up: V3, top: f64, distance: f64) -> f64 {
        const SUN_RADIUS: f64 = 0.00465;
        let spacing = self.spacing(distance);
        let origin = scale(up, RADIUS + top + 0.3 * spacing);
        let mut seen: f64 = 1.0;
        let mut t = 1.5 * spacing;
        while t < 150_000.0 {
            let p = add(origin, scale(self.sun, t));
            let r = length(p);
            if r > RADIUS + CEILING {
                break;
            }
            let here = self
                .spacing(length(sub(p, self.position)))
                .max(0.3 * SUN_RADIUS * t);
            let above = r - RADIUS - reader.surface(scale(p, 1.0 / r), here).top;
            seen = seen.min(0.5 + 0.5 * above / (SUN_RADIUS * t));
            if seen <= 0.0 {
                return 0.0;
            }
            t += (0.3 * above).max(0.7 * here);
        }
        seen * seen * (3.0 - 2.0 * seen)
    }

    /// The share of the sky that level ground sees over the horizon around it.
    fn open_sky(&self, reader: &mut Reader, up: V3, top: f64, distance: f64) -> f64 {
        const AROUND: usize = 8;
        let spacing = self.spacing(distance);
        let mut sum = 0.0;
        for a in 0..AROUND {
            let along = heading(up, 2.0 * PI * (a as f64 + 0.5) / AROUND as f64);
            let mut steepest: f64 = 0.0;
            let mut u = 3.0 * spacing;
            for _ in 0..10 {
                if u > 10_000.0 {
                    break;
                }
                let there = reader
                    .surface(walk(up, along, u), (0.3 * u).max(spacing))
                    .top;
                steepest = steepest.max((there - top - u * u / (2.0 * RADIUS)) / u);
                u *= 2.2;
            }
            sum += 1.0 / (1.0 + steepest * steepest);
        }
        sum / AROUND as f64
    }

    fn colour(
        &self,
        reader: &mut Reader,
        sky: &Sky,
        skylight: V3,
        d: V3,
        paint: Option<(&Planet, &surface_paint::Painter)>,
    ) -> V3 {
        let Some(t) = self.hit(reader, d) else {
            return sky.sky(self.position, d, 24);
        };
        let p = add(self.position, scale(d, t));
        let up = unit(p);
        let spacing = self.spacing(t);
        let surface = reader.surface(up, spacing);
        let sun = sky.sunlight(p);
        let light = if surface.wet() {
            let cos = -dot(d, up);
            let mirrored = unit(add(d, scale(up, 2.0 * cos)));
            let share = 0.02 + 0.98 * (1.0 - cos.clamp(0.0, 1.0)).powi(5);
            let lit = self.sunlit(reader, up, surface.top, t) * dot(up, self.sun).max(0.0);
            let depth = surface.top - surface.ground;
            let colour = if paint.is_some() {
                surface_paint::water(depth)
            } else {
                water(depth)
            };
            let body = times(
                linear(colour),
                scale(add(scale(sun, lit), skylight), 0.5 / PI),
            );
            add(
                scale(body, 1.0 - share),
                scale(sky.sky(p, mirrored, 12), share),
            )
        } else {
            let (east, north) = compass(up);
            let [se, sn] = reader.slopes(up, [east, north], spacing);
            let normal = unit(add(up, add(scale(east, -se), scale(north, -sn))));
            let facing = dot(normal, self.sun).max(0.0);
            let lit = if facing > 0.0 {
                facing * self.sunlit(reader, up, surface.top, t)
            } else {
                0.0
            };
            let open = self.open_sky(reader, up, surface.top, t);
            let bounced = 0.12 * (1.0 - open) + 0.04;
            let colour = paint.map_or_else(
                || land(surface.ground, se.hypot(sn)),
                |(planet, painter)| {
                    let texel = planet
                        .paint_post(nearest(up, crate::K), painter)
                        .expect("paint hit on the planet");
                    painter.preview_colour(texel, p.map(|x| (1024.0 * x).round() as i64), spacing)
                },
            );
            let albedo = linear(colour);
            // The sky's light comes a little more from the side away from the sun: it shows the forms in shadow.
            let away = unit(sub(scale(up, 1.0 + dot(up, self.sun)), self.sun));
            let fill = open * (0.55 + 0.55 * dot(normal, away));
            let falls = add(scale(sun, lit + bounced), scale(skylight, fill));
            scale(times(albedo, falls), 1.0 / PI)
        };
        let (haze, clear) = sky.air(self.position, d, t, 12);
        let colour = add(times(light, clear), haze);
        if paint.is_some() {
            // Blue valley haze is strongest close to the ground and accumulates with distance.
            let low = 0.32 + 0.68 * (-surface.top.max(0.0) / 2300.0).exp();
            let fog = 1.0 - (-t * low / 30_000.0).exp();
            mix(colour, [0.055, 0.084, 0.127], 0.82 * fog)
        } else {
            colour
        }
    }

    pub fn picture(&self, field: &Field, threads: usize) -> Vec<V3> {
        self.draw(field, threads, None)
    }

    pub fn painted_picture(&self, field: &Field, planet: &Planet, threads: usize) -> Vec<V3> {
        let painter = surface_paint::Painter::new(self.sun[2].asin());
        self.draw(field, threads, Some((planet, &painter)))
    }

    fn draw(
        &self,
        field: &Field,
        threads: usize,
        paint: Option<(&Planet, &surface_paint::Painter)>,
    ) -> Vec<V3> {
        let sky = Sky::new(self.sun);
        let over = unit(self.position);
        let ground = scale(over, RADIUS + SEA + 500.0);
        let skylight = scale(sky.on_the_ground(ground), FILL);
        // White is what level ground gets, so that the palette looks as it does on the maps.
        let level = add(scale(sky.sunlight(ground), dot(over, self.sun)), skylight);
        let white = level.map(|l| EXPOSURE * (level[0] + level[1] + level[2]) / (3.0 * l));
        let [w, h] = self.size;
        let across = w.div_ceil(BLOCK);
        let blocks = parallel(
            across * h.div_ceil(BLOCK),
            threads,
            || Reader::new(field),
            |reader, b| {
                let (x0, y0) = (b % across * BLOCK, b / across * BLOCK);
                let mut pixels = Vec::with_capacity(BLOCK * BLOCK);
                for y in y0..(y0 + BLOCK).min(h) {
                    for x in x0..(x0 + BLOCK).min(w) {
                        let mut sum = [0.0; 3];
                        let samples = [
                            (0.375, 0.125),
                            (0.875, 0.375),
                            (0.125, 0.625),
                            (0.625, 0.875),
                        ];
                        let count = if paint.is_some() { 2 } else { 4 };
                        for &(dx, dy) in &samples[..count] {
                            let d = self.ray(x as f64 + dx, y as f64 + dy);
                            let light = self.colour(reader, &sky, skylight, d, paint);
                            sum = add(sum, times(light, white).map(film));
                        }
                        pixels.push((y * w + x, display(scale(sum, 1.0 / count as f64))));
                    }
                }
                pixels
            },
        );
        let mut picture = vec![[0.0; 3]; w * h];
        for (at, colour) in blocks.into_iter().flatten() {
            picture[at] = colour;
        }
        picture
    }
}
