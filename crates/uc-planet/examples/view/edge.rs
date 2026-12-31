//! Face-edge evidence: overhead and along-edge views plus slope-tensor and ridge-continuity metrics.

use std::{
    collections::HashMap,
    path::Path,
    sync::{Arc, Mutex, OnceLock},
};

use uc_planet::{Body, Planet, PostAddr, paint as surface};

use crate::{
    K,
    maths::{
        CELL, N, RADIUS, V3, add, compass, cross, dot, length, parallel, scale, sub, to_face, unit,
        walk,
    },
    paint::write_png,
};

pub const BIG_SEED: u64 = 0x7C3A_91E5_0000_0001;
pub const BIG_BODY: Body = Body {
    id: 3,
    radius_m: 1_000_000,
    sea_mm: 0,
    relief_q16: 65_536,
};

/// Face 2 / face 5 mountain edge used for edge evidence.
const FOUND_EDGE: V3 = [0.3738287658115964, 0.6558399400203447, -0.6558399400203447];
const PANEL: usize = 512;
const GAP_PX: usize = 2;
const TILE_CELLS: usize = 64;
const TILE_SIDE: usize = TILE_CELLS + 1;
const COARSEST: u8 = 6;
const SLOTS: usize = 1024;
const CEILING: f64 = 10_000.0;

#[derive(Clone, Copy)]
struct Site {
    name: &'static str,
    centre: V3,
    /// Unit tangent pointing along the edge (right in nadir view, forward in oblique view).
    along: V3,
    /// Unit tangent pointing across the edge (up in nadir view).
    across: V3,
}

struct Tile {
    ground: Box<[f32]>,
}

type Slot = Arc<OnceLock<Tile>>;

struct BodyField<'a> {
    planet: &'a Planet,
    body_id: u8,
    shards: Vec<Mutex<HashMap<u64, Slot>>>,
}

impl<'a> BodyField<'a> {
    fn new(planet: &'a Planet) -> Self {
        Self {
            planet,
            body_id: planet.body().id,
            shards: (0..256).map(|_| Mutex::default()).collect(),
        }
    }

    fn make(&self, key: u64) -> Tile {
        let (face, level, ti, tj) = unpack(key);
        let shift = K - level;
        let ground = (0..TILE_SIDE * TILE_SIDE)
            .map(|p| {
                let at = PostAddr::new(
                    self.body_id,
                    face,
                    K,
                    (ti * TILE_CELLS as u32 + (p % TILE_SIDE) as u32) << shift,
                    (tj * TILE_CELLS as u32 + (p / TILE_SIDE) as u32) << shift,
                );
                self.planet.post(at, level).height_mm as f32 * 0.001
            })
            .collect();
        Tile { ground }
    }
}

struct BodyReader<'f, 'a> {
    field: &'f BodyField<'a>,
    slots: Vec<Option<(u64, Slot)>>,
}

impl<'f, 'a> BodyReader<'f, 'a> {
    fn new(field: &'f BodyField<'a>) -> Self {
        Self {
            field,
            slots: vec![None; SLOTS],
        }
    }

    fn sample_level(&mut self, face: u8, x: f64, y: f64, level: u8) -> f64 {
        let step = 1.0 / f64::from(1u32 << (K - level));
        let last = (1u32 << level) - 1;
        let (x, y) = (x * step, y * step);
        let (i, j) = ((x as u32).min(last), (y as u32).min(last));
        let (fx, fy) = (x - f64::from(i), y - f64::from(j));
        let key = pack(face, level, i / TILE_CELLS as u32, j / TILE_CELLS as u32);
        let slot = &mut self.slots[(key.wrapping_mul(0x9E37_79B9_7F4A_7C15) >> 54) as usize];
        if slot.as_ref().is_none_or(|(k, _)| *k != key) {
            let shard =
                &self.field.shards[(key.wrapping_mul(0xBF58_476D_1CE4_E5B9) >> 56) as usize];
            let entry = shard.lock().unwrap().entry(key).or_default().clone();
            entry.get_or_init(|| self.field.make(key));
            *slot = Some((key, entry));
        }
        let tile = slot.as_ref().and_then(|(_, entry)| entry.get()).unwrap();
        let first = (j as usize % TILE_CELLS) * TILE_SIDE + i as usize % TILE_CELLS;
        let w = [
            (1.0 - fx) * (1.0 - fy),
            fx * (1.0 - fy),
            (1.0 - fx) * fy,
            fx * fy,
        ];
        let o = [0, 1, TILE_SIDE, TILE_SIDE + 1];
        (0..4)
            .map(|k| w[k] * f64::from(tile.ground[first + o[k]]))
            .sum()
    }

    fn height(&mut self, d: V3, spacing_m: f64) -> f64 {
        let level = level_of(spacing_m);
        let (face, x, y) = to_face(d);
        let fine = level.ceil() as u8;
        let coarse = f64::from(fine) - level;
        let a = self.sample_level(face, x, y, fine);
        if coarse < 1e-3 {
            return a;
        }
        let b = self.sample_level(face, x, y, fine - 1);
        a + (b - a) * coarse
    }

    fn slopes(&mut self, up: V3, along: [V3; 2], spacing_m: f64) -> [f64; 2] {
        along.map(|a| {
            let ahead = self.height(walk(up, a, spacing_m), spacing_m);
            let behind = self.height(walk(up, a, -spacing_m), spacing_m);
            (ahead - behind) / (2.0 * spacing_m)
        })
    }
}

fn level_of(spacing_m: f64) -> f64 {
    (f64::from(K) - (spacing_m / CELL).log2()).clamp(f64::from(COARSEST), f64::from(K))
}

fn pack(face: u8, level: u8, ti: u32, tj: u32) -> u64 {
    u64::from(face) << 56 | u64::from(level) << 48 | u64::from(ti) << 24 | u64::from(tj)
}

fn unpack(key: u64) -> (u8, u8, u32, u32) {
    let idx = |k: u64| (k & 0xFF_FFFF) as u32;
    (
        (key >> 56) as u8,
        (key >> 48) as u8,
        idx(key >> 24),
        idx(key),
    )
}

fn nearest_post(body_id: u8, d: V3, level: u8) -> PostAddr {
    let (face, x, y) = to_face(d);
    let step = f64::from(1u32 << (K - level));
    let post = |v: f64| ((v / step).round() * step) as u32;
    PostAddr::new(body_id, face, K, post(x), post(y))
}

fn height_at_detail(planet: &Planet, d: V3, detail: u8) -> f64 {
    f64::from(
        planet
            .post(nearest_post(planet.body().id, d, K), detail)
            .height_mm,
    ) * 0.001
}

/// Build an orthonormal tangent frame with `along` projected onto the tangent plane at `centre`.
fn frame_at(centre: V3, hint_along: V3) -> (V3, V3) {
    let up = unit(centre);
    let along = unit(sub(hint_along, scale(up, dot(hint_along, up))));
    let across = unit(cross(up, along));
    (along, across)
}

/// Sample a `(side + 2) x (side + 2)` height grid centred at `site` covering `width_m` across.
fn sample_grid(
    planet: &Planet,
    site: Site,
    width_m: f64,
    side: usize,
    detail: u8,
    threads: usize,
) -> (Vec<f64>, f64) {
    let n = side + 2;
    let step = width_m / side as f64;
    let half = (n as f64 - 1.0) * 0.5;
    let rows = parallel(
        n,
        threads,
        || (),
        |(), py| {
            let y = (half - py as f64) * step / RADIUS;
            (0..n)
                .map(|px| {
                    let x = (px as f64 - half) * step / RADIUS;
                    let up = unit(add(
                        site.centre,
                        add(scale(site.along, x), scale(site.across, y)),
                    ));
                    height_at_detail(planet, up, detail)
                })
                .collect::<Vec<_>>()
        },
    );
    (rows.concat(), step)
}

/// Render a nadir hillshade with cast shadows from a sampled `(side + 2)^2` height grid.
fn shade_grid(grid: &[f64], side: usize, step: f64, sun_elev_deg: f64, sun_az_deg: f64) -> Vec<V3> {
    let n = side + 2;
    let elev = sun_elev_deg.to_radians();
    let az = sun_az_deg.to_radians();
    let (se, ce) = elev.sin_cos();
    let (sa, ca) = az.sin_cos();
    // Sun direction in grid coordinates: +x right, +y up (which is -py).
    let sun = [ce * ca, ce * sa, se];
    let step_x = ca;
    let step_y = -sa;
    let tan_elev = se / ce.max(1e-4);
    let max_march = (10_000.0 / (tan_elev * step)).min(side as f64) as usize;
    let mut out = vec![[0.0; 3]; side * side];
    for py in 0..side {
        for px in 0..side {
            let gx = px + 1;
            let gy = py + 1;
            let h0 = grid[gy * n + gx];
            if h0 <= 0.0 {
                out[py * side + px] = [24.0, 48.0, 72.0];
                continue;
            }
            let sx = (grid[gy * n + gx + 1] - grid[gy * n + gx - 1]) / (2.0 * step);
            let sy = (grid[(gy - 1) * n + gx] - grid[(gy + 1) * n + gx]) / (2.0 * step);
            let normal = unit([-sx, -sy, 1.0]);
            let ndl = dot(normal, sun).max(0.0);
            let mut lit = 1.0;
            if ndl > 0.0 {
                let mut t = 1.0;
                for _ in 0..max_march {
                    let fx = gx as f64 + step_x * t;
                    let fy = gy as f64 + step_y * t;
                    if fx < 0.0 || fy < 0.0 || fx >= (n - 1) as f64 || fy >= (n - 1) as f64 {
                        break;
                    }
                    let ix = fx as usize;
                    let iy = fy as usize;
                    let rx = fx - ix as f64;
                    let ry = fy - iy as f64;
                    let h = (grid[iy * n + ix] * (1.0 - rx) + grid[iy * n + ix + 1] * rx)
                        * (1.0 - ry)
                        + (grid[(iy + 1) * n + ix] * (1.0 - rx) + grid[(iy + 1) * n + ix + 1] * rx)
                            * ry;
                    let dist = t * step;
                    let ray_h = h0 + dist * tan_elev + dist * dist / (2.0 * RADIUS);
                    if h > ray_h {
                        lit = 0.0;
                        break;
                    }
                    if ray_h > CEILING {
                        break;
                    }
                    t += 1.0;
                }
            }
            let v = (0.06 + 0.94 * ndl * lit).clamp(0.0, 1.0).powf(1.0 / 2.2) * 255.0;
            out[py * side + px] = [v, v, v];
        }
    }
    out
}

/// Render an oblique perspective view looking along `site.along` from `altitude_m` above the ground.
fn oblique_view(
    field: &BodyField,
    site: Site,
    altitude_m: f64,
    sun_elev_deg: f64,
    sun_az_deg: f64,
    side: usize,
    threads: usize,
) -> Vec<V3> {
    // Pitch steeply enough at 400 km that the edge fills the middle of the frame.
    let (back_m, pitch_deg): (f64, f64) = if altitude_m >= 200_000.0 {
        (160_000.0, -64.0)
    } else if altitude_m >= 20_000.0 {
        (55_000.0, -44.0)
    } else {
        (8_000.0, -30.0)
    };
    let cam_up = walk(site.centre, site.along, -back_m);
    let ground_under = height_at_detail(field.planet, cam_up, K).max(0.0);
    let position = scale(cam_up, RADIUS + ground_under + altitude_m);
    let forward_flat = unit(sub(site.centre, scale(cam_up, dot(site.centre, cam_up))));
    let pitch = pitch_deg.to_radians();
    let ahead = unit(add(
        scale(forward_flat, pitch.cos()),
        scale(cam_up, pitch.sin()),
    ));
    let right = unit(cross(ahead, cam_up));
    let up_axis = cross(right, ahead);
    let half = (48.0f64.to_radians() * 0.5).tan();
    let pixel = 2.0 * half / side as f64;
    // Sun in the site's local frame so azimuth matches the nadir views.
    let elev = sun_elev_deg.to_radians();
    let az = sun_az_deg.to_radians();
    let horiz = unit(add(
        scale(site.along, az.cos()),
        scale(site.across, az.sin()),
    ));
    let sun = unit(add(
        scale(horiz, elev.cos()),
        scale(site.centre, elev.sin()),
    ));

    let rows = parallel(
        side,
        threads,
        || BodyReader::new(field),
        |reader, py| {
            (0..side)
                .map(|px| {
                    let x = (px as f64 + 0.5 - side as f64 * 0.5) * pixel;
                    let y = (side as f64 * 0.5 - py as f64 - 0.5) * pixel;
                    let d = unit(add(ahead, add(scale(right, x), scale(up_axis, y))));
                    let spacing = |dist: f64| (0.5 * pixel * dist).max(CELL);
                    let mut t = 0.0;
                    let mut before = 0.0;
                    let hit = loop {
                        let p = add(position, scale(d, t));
                        let r = length(p);
                        let radial = scale(p, 1.0 / r);
                        let top = reader.height(radial, spacing(t)).max(0.0);
                        let above = r - RADIUS - top;
                        if above <= 0.0 {
                            let (mut lo, mut hi) = (before, t);
                            for _ in 0..8 {
                                let mid = 0.5 * (lo + hi);
                                let q = add(position, scale(d, mid));
                                let rq = length(q);
                                let tq = reader.height(scale(q, 1.0 / rq), spacing(mid)).max(0.0);
                                if rq - RADIUS - tq > 0.0 {
                                    lo = mid;
                                } else {
                                    hi = mid;
                                }
                            }
                            break Some(hi);
                        }
                        if r > RADIUS + CEILING && dot(p, d) > 0.0 {
                            break None;
                        }
                        before = t;
                        t += (0.4 * above).max(pixel * t).max(1.0);
                    };
                    let Some(t) = hit else {
                        return [14.0, 22.0, 36.0];
                    };
                    let p = add(position, scale(d, t));
                    let up = unit(p);
                    let sp = spacing(t);
                    let h = reader.height(up, sp);
                    if h <= 0.0 {
                        return [24.0, 48.0, 72.0];
                    }
                    let (east, north) = compass(up);
                    let [se, sn] = reader.slopes(up, [east, north], sp);
                    let normal = unit(add(up, add(scale(east, -se), scale(north, -sn))));
                    let ndl = dot(normal, sun).max(0.0);
                    let mut lit = 1.0;
                    if ndl > 0.0 {
                        let origin = scale(up, RADIUS + h + 0.5 * sp);
                        let mut st = 2.0 * sp;
                        while st < 120_000.0 {
                            let q = add(origin, scale(sun, st));
                            let rq = length(q);
                            if rq > RADIUS + CEILING {
                                break;
                            }
                            let hsp = spacing(length(sub(q, position))).max(0.004 * st);
                            let above =
                                rq - RADIUS - reader.height(scale(q, 1.0 / rq), hsp).max(0.0);
                            if above <= 0.0 {
                                lit = 0.0;
                                break;
                            }
                            st += (0.35 * above).max(hsp);
                        }
                    }
                    let v = (0.06 + 0.94 * ndl * lit).clamp(0.0, 1.0).powf(1.0 / 2.2) * 255.0;
                    [v, v, v]
                })
                .collect::<Vec<_>>()
        },
    );
    rows.concat()
}

fn render_painted_nadir(
    planet: &Planet,
    site: Site,
    width_m: f64,
    side: usize,
    sun_elev_deg: f64,
    sun_az_deg: f64,
    threads: usize,
) -> (Vec<V3>, Vec<V3>, Vec<V3>) {
    let painter = surface::Painter::new(0.18);
    let step = width_m / side as f64;
    let half = (side as f64 - 1.0) * 0.5;
    let elev = sun_elev_deg.to_radians();
    let az = sun_az_deg.to_radians();
    let horiz = unit(add(
        scale(site.along, az.cos()),
        scale(site.across, az.sin()),
    ));
    let sun = unit(add(
        scale(horiz, elev.cos()),
        scale(site.centre, elev.sin()),
    ));
    let rows = parallel(
        side,
        threads,
        || (),
        |(), py| {
            let y = (half - py as f64) * step / RADIUS;
            (0..side)
                .map(|px| {
                    let x = (px as f64 - half) * step / RADIUS;
                    let up = unit(add(
                        site.centre,
                        add(scale(site.along, x), scale(site.across, y)),
                    ));
                    let at = nearest_post(planet.body().id, up, K);
                    let tex = planet.paint_post(at, &painter).expect("paint post");
                    if tex.height_mm <= planet.body().sea_mm {
                        let w = [24.0, 48.0, 72.0];
                        return (w, w, w);
                    }
                    let alb = surface::colour(tex, true);
                    let n = unit(tex.normal_q15.map(|c| f64::from(c) / 32767.0));
                    let ndl = dot(n, sun).max(0.0);
                    let sh = (0.06 + 0.94 * ndl).clamp(0.0, 1.0).powf(1.0 / 2.2);
                    let shaded = alb.map(|c| (c * sh).clamp(0.0, 255.0));
                    let grey = [sh * 255.0; 3];
                    (shaded, alb, grey)
                })
                .collect::<Vec<_>>()
        },
    );
    let mut shaded = Vec::with_capacity(side * side);
    let mut albedo = Vec::with_capacity(side * side);
    let mut normal_only = Vec::with_capacity(side * side);
    for row in rows {
        for (s, a, g) in row {
            shaded.push(s);
            albedo.push(a);
            normal_only.push(g);
        }
    }
    (shaded, albedo, normal_only)
}

fn compose_2x2(panels: [&[V3]; 4], side: usize) -> ([usize; 2], Vec<V3>) {
    let w = 2 * side + GAP_PX;
    let h = 2 * side + GAP_PX;
    let mut out = vec![[32.0, 32.0, 32.0]; w * h];
    let offsets = [
        (0, 0),
        (side + GAP_PX, 0),
        (0, side + GAP_PX),
        (side + GAP_PX, side + GAP_PX),
    ];
    for (p, &(ox, oy)) in panels.into_iter().zip(&offsets) {
        for y in 0..side {
            for x in 0..side {
                out[(oy + y) * w + ox + x] = p[y * side + x];
            }
        }
    }
    ([w, h], out)
}

fn compose_2x1(left: &[V3], right: &[V3], side: usize) -> ([usize; 2], Vec<V3>) {
    let w = 2 * side + GAP_PX;
    let h = side;
    let mut out = vec![[32.0, 32.0, 32.0]; w * h];
    for y in 0..side {
        for x in 0..side {
            out[y * w + x] = left[y * side + x];
            out[y * w + side + GAP_PX + x] = right[y * side + x];
        }
    }
    ([w, h], out)
}

#[derive(Clone, Copy, Default)]
struct Tensor {
    sxx: f64,
    sxy: f64,
    syy: f64,
}

impl Tensor {
    fn add_grad(&mut self, gx: f64, gy: f64) {
        self.sxx += gx * gx;
        self.sxy += gx * gy;
        self.syy += gy * gy;
    }

    fn trace(self) -> f64 {
        self.sxx + self.syy
    }

    /// Ridge orientation in degrees in [0, 180), perpendicular to dominant gradient.
    fn ridge_deg(self) -> f64 {
        let grad = 0.5 * (2.0 * self.sxy).atan2(self.sxx - self.syy);
        (grad.to_degrees() + 90.0).rem_euclid(180.0)
    }

    fn coherence(self) -> f64 {
        let tr = self.trace();
        if tr <= 1e-12 {
            0.0
        } else {
            ((self.sxx - self.syy).hypot(2.0 * self.sxy)) / tr
        }
    }

    /// Signed diagonal anisotropy 2*sxy / (sxx + syy).
    fn shear(self) -> f64 {
        let tr = self.trace();
        if tr <= 1e-12 {
            0.0
        } else {
            2.0 * self.sxy / tr
        }
    }

    fn norm_dist(self, other: Self) -> f64 {
        let (ta, tb) = (self.trace(), other.trace());
        if ta <= 1e-12 || tb <= 1e-12 {
            return 0.0;
        }
        let dxx = self.sxx / ta - other.sxx / tb;
        let dxy = self.sxy / ta - other.sxy / tb;
        let dyy = self.syy / ta - other.syy / tb;
        (dxx * dxx + 2.0 * dxy * dxy + dyy * dyy).sqrt()
    }
}

fn angle_diff_deg(a: f64, b: f64) -> f64 {
    let d = (a - b).abs() % 180.0;
    d.min(180.0 - d)
}

struct WindowMetric {
    dtheta: f64,
    dshear: f64,
    jdist: f64,
    coh_a: f64,
    coh_b: f64,
    continued: usize,
    total_ridges: usize,
    cross_corr: f64,
    slope_jump_edge: f64,
    slope_jump_inner: f64,
}

/// Measure slope structure tensor on both sides of `y = 0` and ridge continuity across `y = 0`.
fn measure_window(
    grid: &[f64],
    nx: usize,
    ny: usize,
    step: f64,
    gap_rows: usize,
    band_rows: usize,
) -> WindowMetric {
    let mid = ny / 2; // line lies between row mid-1 (side A, +across) and row mid (side B, -across)
    let mut ta = Tensor::default();
    let mut tb = Tensor::default();
    let grad = |x: usize, y: usize| -> (f64, f64) {
        let gx = (grid[y * nx + x + 1] - grid[y * nx + x - 1]) / (2.0 * step);
        let gy = (grid[(y - 1) * nx + x] - grid[(y + 1) * nx + x]) / (2.0 * step);
        (gx, gy)
    };
    for y in mid.saturating_sub(gap_rows + band_rows)..mid.saturating_sub(gap_rows) {
        if y == 0 || y + 1 >= ny {
            continue;
        }
        for x in 1..nx - 1 {
            let (gx, gy) = grad(x, y);
            ta.add_grad(gx, gy);
        }
    }
    for y in (mid + gap_rows)..(mid + gap_rows + band_rows).min(ny - 1) {
        for x in 1..nx - 1 {
            let (gx, gy) = grad(x, y);
            tb.add_grad(gx, gy);
        }
    }
    // Slope jump across the centre vs 10 rows inside.
    let mut jump_edge = 0.0;
    let mut jump_in = 0.0;
    let mut count = 0usize;
    let ctrl_y = (mid / 2).max(2);
    for x in 1..nx - 1 {
        let (ax, ay) = grad(x, mid - 1);
        let (bx, by) = grad(x, mid);
        jump_edge += (ax - bx).hypot(ay - by);
        let (cx, cy) = grad(x, ctrl_y);
        let (dx, dy) = grad(x, ctrl_y + 1);
        jump_in += (cx - dx).hypot(cy - dy);
        count += 1;
    }

    // High-pass along x per row to detect ridge crests and trace them across y = 0.
    let radius = 4usize.min(nx / 8).max(2);
    let mut hp = vec![0.0; nx * ny];
    for y in 0..ny {
        for x in radius..nx - radius {
            let mean: f64 = grid[y * nx + x - radius..=y * nx + x + radius]
                .iter()
                .sum::<f64>()
                / (2 * radius + 1) as f64;
            hp[y * nx + x] = grid[y * nx + x] - mean;
        }
    }
    let mut smooth = vec![0.0; nx * ny];
    for y in 1..ny - 1 {
        for x in radius + 1..nx - radius - 1 {
            smooth[y * nx + x] =
                (hp[y * nx + x - 1] + 2.0 * hp[y * nx + x] + hp[y * nx + x + 1]) * 0.25;
        }
    }
    let delta = 3usize.min(mid - 2);
    let y0 = mid - delta;
    let y1 = mid + delta - 1;
    let row0 = &smooth[y0 * nx..(y0 + 1) * nx];
    let row1 = &smooth[y1 * nx..(y1 + 1) * nx];
    let margin = radius + 4;
    let span = (nx - 2 * margin) as f64;
    let m0 = row0[margin..nx - margin].iter().sum::<f64>() / span;
    let m1 = row1[margin..nx - margin].iter().sum::<f64>() / span;
    let (mut var0, mut var1, mut cov) = (0.0, 0.0, 0.0);
    for (&r0, &r1) in row0[margin..nx - margin]
        .iter()
        .zip(&row1[margin..nx - margin])
    {
        let a = r0 - m0;
        let b = r1 - m1;
        var0 += a * a;
        var1 += b * b;
        cov += a * b;
    }
    let cross_corr = if var0 > 1e-12 && var1 > 1e-12 {
        cov / (var0 * var1).sqrt()
    } else {
        0.0
    };
    let std0 = (var0 / span).sqrt();
    let thresh = 0.5 * std0;
    let mut total_ridges = 0usize;
    let mut continued = 0usize;
    for x in margin..nx - margin {
        let v = row0[x];
        if v <= thresh || v < row0[x - 1] || v <= row0[x + 1] {
            continue;
        }
        total_ridges += 1;
        // Trace the ridge crest row-by-row from y0 to y1 allowing ±2 columns per step.
        let mut cx = x;
        let mut ok = true;
        for y in y0 + 1..=y1 {
            let mut best_x = cx;
            let mut best_v = f64::NEG_INFINITY;
            for cand in cx.saturating_sub(2).max(margin)..=(cx + 2).min(nx - margin - 1) {
                let val = smooth[y * nx + cand];
                if val > best_v {
                    best_v = val;
                    best_x = cand;
                }
            }
            if best_v <= 0.25 * std0 {
                ok = false;
                break;
            }
            cx = best_x;
        }
        if ok && row1[cx] >= row1[cx - 1].min(row1[cx + 1]) {
            continued += 1;
        }
    }

    WindowMetric {
        dtheta: angle_diff_deg(ta.ridge_deg(), tb.ridge_deg()),
        dshear: ta.shear() - tb.shear(),
        jdist: ta.norm_dist(tb),
        coh_a: ta.coherence(),
        coh_b: tb.coherence(),
        continued,
        total_ridges,
        cross_corr,
        slope_jump_edge: jump_edge / count.max(1) as f64,
        slope_jump_inner: jump_in / count.max(1) as f64,
    }
}

fn find_corner(planet: &Planet) -> Site {
    let mut best = (0.0f64, unit([-1.0, -1.0, 1.0]));
    for sx in [-1.0, 1.0] {
        for sy in [-1.0, 1.0] {
            for sz in [-1.0, 1.0] {
                let c = unit([sx, sy, sz]);
                let (e, n) = compass(c);
                let mut slope_sum = 0.0;
                for jy in -4..=4 {
                    for ix in -4..=4 {
                        let p = unit(add(
                            c,
                            add(
                                scale(e, ix as f64 * 4_000.0 / RADIUS),
                                scale(n, jy as f64 * 4_000.0 / RADIUS),
                            ),
                        ));
                        let h0 = height_at_detail(planet, p, 16);
                        if h0 <= 0.0 {
                            continue;
                        }
                        let hx = height_at_detail(planet, walk(p, e, 250.0), 16);
                        let hy = height_at_detail(planet, walk(p, n, 250.0), 16);
                        slope_sum += ((hx - h0) / 250.0).hypot((hy - h0) / 250.0);
                    }
                }
                if slope_sum > best.0 {
                    best = (slope_sum, c);
                }
            }
        }
    }
    // Point `along` along one of the three edges meeting at the corner (constant x=y edge toward z=0).
    let c = best.1;
    let hint = [0.0, 0.0, -c[2]];
    let (along, across) = frame_at(c, hint);
    Site {
        name: "corner",
        centre: c,
        along,
        across,
    }
}

fn find_control(planet: &Planet) -> Site {
    let mut best = (0.0f64, [1.0, 0.0, 0.0]);
    for face in 0..6u8 {
        for ky in 3..=5 {
            for kx in 3..=5 {
                let u = (kx as f64 - 4.0) * 0.15;
                let v = (ky as f64 - 4.0) * 0.15;
                let c = unit(uc_planet::lattice::direction_uv(face, u, v));
                let (e, n) = compass(c);
                let mut slope_sum = 0.0;
                for jy in -3..=3 {
                    for ix in -3..=3 {
                        let p = unit(add(
                            c,
                            add(
                                scale(e, ix as f64 * 4_000.0 / RADIUS),
                                scale(n, jy as f64 * 4_000.0 / RADIUS),
                            ),
                        ));
                        let h0 = height_at_detail(planet, p, 16);
                        if h0 <= 0.0 {
                            continue;
                        }
                        let hx = height_at_detail(planet, walk(p, e, 250.0), 16);
                        let hy = height_at_detail(planet, walk(p, n, 250.0), 16);
                        slope_sum += ((hx - h0) / 250.0).hypot((hy - h0) / 250.0);
                    }
                }
                if slope_sum > best.0 {
                    best = (slope_sum, c);
                }
            }
        }
    }
    let (along, across) = compass(best.1);
    Site {
        name: "control",
        centre: best.1,
        along,
        across,
    }
}

/// All 12 cube edges as (axis_along, sign_a, sign_b): the two other axes have |x| = |y|.
fn cube_edges() -> [(usize, f64, f64); 12] {
    std::array::from_fn(|k| {
        (
            k / 4,
            if k & 2 == 0 { -1.0 } else { 1.0 },
            if k & 1 == 0 { -1.0 } else { 1.0 },
        )
    })
}

fn edge_site(axis: usize, sa: f64, sb: f64, v: f64) -> Site {
    let mut d = [0.0; 3];
    d[axis] = v;
    d[(axis + 1) % 3] = sa;
    d[(axis + 2) % 3] = sb;
    let centre = unit(d);
    let mut hint = [0.0; 3];
    hint[axis] = 1.0;
    let (along, across) = frame_at(centre, hint);
    Site {
        name: "edge",
        centre,
        along,
        across,
    }
}

fn measure_all_edges_at(planet: &Planet, width_m: f64, side: usize, threads: usize) {
    let step_m = width_m / side as f64;
    println!(
        "\n=== ALL-12-EDGES MOUNTAIN SURVEY (width={:.0} m, step={:.1} m) ===",
        width_m, step_m
    );
    // Collect mountainous edge windows grouped by |v| (cube shear magnitude).
    let mut windows: Vec<(usize, f64, Site)> = Vec::new();
    for (axis, sa, sb) in cube_edges() {
        for &v in &[-0.85, -0.60, -0.35, -0.10, 0.10, 0.35, 0.60, 0.85] {
            let site = edge_site(axis, sa, sb, v);
            let h = height_at_detail(planet, site.centre, 16);
            if h < 400.0 {
                continue;
            }
            // Check mean slope across a small sample so we only keep mountainous windows.
            let mut ssum = 0.0;
            let mut land = 0;
            for ky in -2..=2 {
                for kx in -2..=2 {
                    let p = walk(
                        walk(site.centre, site.along, kx as f64 * 5_000.0),
                        site.across,
                        ky as f64 * 5_000.0,
                    );
                    let h0 = height_at_detail(planet, p, 16);
                    if h0 > 100.0 {
                        let hx = height_at_detail(planet, walk(p, site.along, 300.0), 16);
                        let hy = height_at_detail(planet, walk(p, site.across, 300.0), 16);
                        ssum += ((hx - h0) / 300.0).hypot((hy - h0) / 300.0);
                        land += 1;
                    }
                }
            }
            if land >= 20 && ssum / land as f64 >= 0.14 {
                let bucket = if v.abs() < 0.25 {
                    0 // mid-edge (near zero shear)
                } else if v.abs() < 0.75 {
                    1 // sheared edge (|v| ~ 0.35..0.60)
                } else {
                    2 // near-corner (|v| ~ 0.85)
                };
                windows.push((bucket, v, site));
            }
        }
    }
    println!(
        "Found {} mountainous edge windows across all 12 edges.",
        windows.len()
    );
    let bucket_names = [
        "mid-edge |v|<0.25",
        "sheared |v|=0.35..0.6",
        "near-corner |v|=0.85",
    ];
    let nx = side;
    let ny = side;
    // Shift control inside the face by 0.6 * width_m (at least 12 km so it is well clear of the edge).
    let ctrl_shift = (width_m * 0.6).max(12_000.0);
    // Also check signed shear jump aligned with the cube face's grid shear sign on side A (+across).
    let shear_sign = |site: Site| -> f64 {
        let a = walk(site.centre, site.across, 5_000.0);
        let (face, x, y) = to_face(a);
        let step_c = 64.0;
        let p0 = crate::maths::from_face(face, x, y);
        let pu = sub(crate::maths::from_face(face, (x + step_c).min(N), y), p0);
        let pv = sub(crate::maths::from_face(face, x, (y + step_c).min(N)), p0);
        let (tu, tv) = (unit(pu), unit(pv));
        // Project onto (along, across): pick whichever of (tu, tv) runs across the edge.
        let cross_t = if dot(tu, site.across).abs() > dot(tv, site.across).abs() {
            tu
        } else {
            tv
        };
        let s = dot(cross_t, site.along) * dot(cross_t, site.across).signum();
        if s >= 0.0 { 1.0 } else { -1.0 }
    };
    let painter = surface::Painter::new(0.18);
    for &(label, mode) in &[
        ("detail=9 (maps only)", 0u8),
        ("detail=13 (maps+great)", 1),
        ("great_only (13 - 9)", 2),
        ("detail=16 (+small)", 3),
        ("small_only (16 - 13)", 4),
        ("detail=21 (full)", 5),
        ("painted_albedo_lum", 6),
    ] {
        println!(
            "\nLayer: {label} ({:.0} m window, {:.1} m step)",
            width_m, step_m
        );
        for (bucket, &bucket_name) in bucket_names.iter().enumerate() {
            let group: Vec<_> = windows.iter().filter(|w| w.0 == bucket).collect();
            if group.is_empty() {
                continue;
            }
            for is_ctrl in [false, true] {
                let mut sum_dt = 0.0;
                let mut sum_ds_signed = 0.0;
                let mut sum_ds_abs = 0.0;
                let mut sum_jd = 0.0;
                let mut sum_cc = 0.0;
                let mut sum_cont = 0usize;
                let mut sum_tot = 0usize;
                let mut sum_je = 0.0;
                let mut sum_ji = 0.0;
                for &&(_, _, mut site) in &group {
                    let sgn = shear_sign(site);
                    if is_ctrl {
                        site.centre = walk(site.centre, site.across, ctrl_shift);
                    }
                    let (grid, step) = if mode == 6 {
                        let step = width_m / nx as f64;
                        let half = (nx as f64 - 1.0) * 0.5;
                        let rows = parallel(
                            ny,
                            threads,
                            || (),
                            |(), py| {
                                let y = (half - py as f64) * step / RADIUS;
                                (0..nx)
                                    .map(|px| {
                                        let x = (px as f64 - half) * step / RADIUS;
                                        let up = unit(add(
                                            site.centre,
                                            add(scale(site.along, x), scale(site.across, y)),
                                        ));
                                        let tex = planet
                                            .paint_post(
                                                nearest_post(planet.body().id, up, K),
                                                &painter,
                                            )
                                            .expect("paint");
                                        let c = surface::colour(tex, true);
                                        0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]
                                    })
                                    .collect::<Vec<_>>()
                            },
                        );
                        (rows.concat(), step)
                    } else {
                        let (g, st) = match mode {
                            0 => sample_grid(planet, site, width_m, nx - 2, 9, threads),
                            1 => sample_grid(planet, site, width_m, nx - 2, 13, threads),
                            2 => {
                                let (a, st) =
                                    sample_grid(planet, site, width_m, nx - 2, 13, threads);
                                let (b, _) = sample_grid(planet, site, width_m, nx - 2, 9, threads);
                                (a.into_iter().zip(b).map(|(x, y)| x - y).collect(), st)
                            }
                            3 => sample_grid(planet, site, width_m, nx - 2, 16, threads),
                            4 => {
                                let (a, st) =
                                    sample_grid(planet, site, width_m, nx - 2, 16, threads);
                                let (b, _) =
                                    sample_grid(planet, site, width_m, nx - 2, 13, threads);
                                (a.into_iter().zip(b).map(|(x, y)| x - y).collect(), st)
                            }
                            _ => sample_grid(planet, site, width_m, nx - 2, K, threads),
                        };
                        (g, st)
                    };
                    let m = measure_window(&grid, nx, ny, step, 3, 40);
                    sum_dt += m.dtheta;
                    sum_ds_signed += m.dshear * sgn;
                    sum_ds_abs += m.dshear.abs();
                    sum_jd += m.jdist;
                    sum_cc += m.cross_corr;
                    sum_cont += m.continued;
                    sum_tot += m.total_ridges;
                    sum_je += m.slope_jump_edge;
                    sum_ji += m.slope_jump_inner;
                }
                let n = group.len() as f64;
                let pct = 100.0 * sum_cont as f64 / sum_tot.max(1) as f64;
                let kind = if is_ctrl { "CTRL" } else { "EDGE" };
                println!(
                    "  {:21} {} (n={:2}): dtheta={:5.1} deg | sgn_dS={:+.3} |dS|={:.3} | Jdist={:.3} | ridges={:3}/{:3} ({:4.1}%) | corr={:+.3} | slope_ratio={:.2}",
                    bucket_name,
                    kind,
                    group.len(),
                    sum_dt / n,
                    sum_ds_signed / n,
                    sum_ds_abs / n,
                    sum_jd / n,
                    sum_cont,
                    sum_tot,
                    pct,
                    sum_cc / n,
                    sum_je / sum_ji.max(1e-9),
                );
            }
        }
    }
}

pub fn write(folder: &Path, planet: &Planet, threads: usize) -> Result<(), String> {
    let painter = surface::Painter::new(0.18);
    let found_tex = planet
        .paint_post(nearest_post(planet.body().id, FOUND_EDGE, K), &painter)
        .expect("paint at found edge");
    println!(
        "BIG BODY seed={:#x} id={} at FOUND_EDGE: h={:.1} m normal={:?} albedo={:?}",
        planet.seed(),
        planet.body().id,
        f64::from(found_tex.height_mm) * 0.001,
        found_tex.normal_q15,
        surface::colour(found_tex, true)
    );

    let (edge_along, edge_across) = frame_at(FOUND_EDGE, [1.0, 0.0, 0.0]);
    let mut edge = Site {
        name: "edge",
        centre: FOUND_EDGE,
        along: edge_along,
        across: edge_across,
    };
    let site_slope = |site: Site| -> f64 {
        let (mut sum, mut land) = (0.0, 0usize);
        for ky in -3..=3 {
            for kx in -3..=3 {
                let p = walk(
                    walk(site.centre, site.along, kx as f64 * 4_000.0),
                    site.across,
                    ky as f64 * 4_000.0,
                );
                let h0 = height_at_detail(planet, p, 16);
                if h0 > 100.0 {
                    let hx = height_at_detail(planet, walk(p, site.along, 250.0), 16);
                    let hy = height_at_detail(planet, walk(p, site.across, 250.0), 16);
                    sum += ((hx - h0) / 250.0).hypot((hy - h0) / 250.0);
                    land += 1;
                }
            }
        }
        if land >= 30 { sum / land as f64 } else { 0.0 }
    };
    let found_slope = site_slope(edge);
    println!("FOUND_EDGE mean slope in 24 km box: {found_slope:.3}");
    if found_slope < 0.12 {
        let mut best = (0.0f64, edge);
        for (axis, sa, sb) in cube_edges() {
            for &v in &[-0.65, -0.50, 0.50, 0.65] {
                let s = edge_site(axis, sa, sb, v);
                let sc = site_slope(s);
                if sc > best.0 {
                    best = (sc, s);
                }
            }
        }
        edge = best.1;
        println!(
            "Switched edge site to steepest sheared mountain edge (slope {:.3})",
            best.0
        );
    }
    let corner = find_corner(planet);
    let control = find_control(planet);
    println!("Site edge:    {:?}", edge.centre);
    println!("Site corner:  {:?}", corner.centre);
    println!("Site control: {:?}", control.centre);

    let field = BodyField::new(planet);
    // Sun azimuth 135 deg puts the sun across the edge from upper-left, lighting both ±45 deg ridges.
    let sun_az = 135.0;

    // 1. Render 9 site x altitude sheets (400 km, 60 km, 5 km), each 2x2:
    //    top: looking down at 10 deg and 40 deg sun; bottom: looking along edge at 10 deg and 40 deg sun.
    for site in [edge, corner, control] {
        for &(tag, alt_m, width_m) in &[
            ("400km", 400_000.0, 320_000.0),
            ("60km", 60_000.0, 48_000.0),
            ("5km", 5_000.0, 4_000.0),
        ] {
            let detail = if alt_m >= 200_000.0 { 16 } else { K };
            let (grid, step) = sample_grid(planet, site, width_m, PANEL, detail, threads);
            let down10 = shade_grid(&grid, PANEL, step, 10.0, sun_az);
            let down40 = shade_grid(&grid, PANEL, step, 40.0, sun_az);
            let along10 = oblique_view(&field, site, alt_m, 10.0, sun_az, PANEL, threads);
            let along40 = oblique_view(&field, site, alt_m, 40.0, sun_az, PANEL, threads);
            let (size, img) = compose_2x2([&down10, &down40, &along10, &along40], PANEL);
            let name = format!("{}_{}", site.name, tag);
            write_png(folder, &name, size, &img)?;
            // Print site-specific structure tensor and ridge continuity at this scale, plus inside-face control.
            let m = measure_window(&grid, PANEL + 2, PANEL + 2, step, 4, PANEL / 5);
            println!(
                "VIEW {:14} (step={:5.1} m): dtheta={:5.1} deg | dShear={:+.3} | coh=({:.2},{:.2}) | Jdist={:.3} | ridges={:2}/{:2} ({:4.1}%) | corr={:+.3} | slope_ratio={:.2}",
                name,
                step,
                m.dtheta,
                m.dshear,
                m.coh_a,
                m.coh_b,
                m.jdist,
                m.continued,
                m.total_ridges,
                100.0 * m.continued as f64 / m.total_ridges.max(1) as f64,
                m.cross_corr,
                m.slope_jump_edge / m.slope_jump_inner.max(1e-9),
            );
            if site.name == "edge" {
                let mut inside_site = site;
                inside_site.centre = walk(site.centre, site.across, width_m * 0.4);
                let (ig, _) = sample_grid(planet, inside_site, width_m, PANEL, detail, threads);
                let im = measure_window(&ig, PANEL + 2, PANEL + 2, step, 4, PANEL / 5);
                println!(
                    "CTRL {:14} (step={:5.1} m): dtheta={:5.1} deg | dShear={:+.3} | coh=({:.2},{:.2}) | Jdist={:.3} | ridges={:2}/{:2} ({:4.1}%) | corr={:+.3} | slope_ratio={:.2}",
                    name,
                    step,
                    im.dtheta,
                    im.dshear,
                    im.coh_a,
                    im.coh_b,
                    im.jdist,
                    im.continued,
                    im.total_ridges,
                    100.0 * im.continued as f64 / im.total_ridges.max(1) as f64,
                    im.cross_corr,
                    im.slope_jump_edge / im.slope_jump_inner.max(1e-9),
                );
            }
        }
    }

    // 2. Layer ablation pictures over the mountain edge at 400 km and 60 km (sun 10 deg):
    //    TL=maps(9), TR=maps+great(13), BL=maps+great+small(16, greyscale), BR=painted(orbit albedo*normal).
    for &(tag, width_m) in &[("400km", 320_000.0), ("60km", 48_000.0)] {
        let (g9, st) = sample_grid(planet, edge, width_m, PANEL, 9, threads);
        let (g13, _) = sample_grid(planet, edge, width_m, PANEL, 13, threads);
        let (g16, _) = sample_grid(planet, edge, width_m, PANEL, 16, threads);
        let p9 = shade_grid(&g9, PANEL, st, 10.0, sun_az);
        let p13 = shade_grid(&g13, PANEL, st, 10.0, sun_az);
        let p16 = shade_grid(&g16, PANEL, st, 10.0, sun_az);
        let (painted, albedo, normal_only) =
            render_painted_nadir(planet, edge, width_m, PANEL, 10.0, sun_az, threads);
        let (size, img) = compose_2x2([&p9, &p13, &p16, &painted], PANEL);
        write_png(folder, &format!("ablation_{tag}"), size, &img)?;
        if tag == "400km" {
            let (sz, img) = compose_2x1(&albedo, &normal_only, PANEL);
            write_png(folder, "ablation_paint_vs_normal_400km", sz, &img)?;
        }
    }

    // 3. Full planet 12-edge quantitative survey across all layers and shear buckets.
    measure_all_edges_at(planet, 64_000.0, 128, threads);
    Ok(())
}

pub fn write_ablate(folder: &Path, planet: &Planet, threads: usize) -> Result<(), String> {
    let (edge_along, edge_across) = frame_at(FOUND_EDGE, [1.0, 0.0, 0.0]);
    let edge = Site {
        name: "edge",
        centre: FOUND_EDGE,
        along: edge_along,
        across: edge_across,
    };
    let sun_az = 135.0;
    // 5 km ablation image (4 km wide, sun 40 deg so shadows do not mask the crease):
    // TL=detail 9 (maps), TR=detail 13 (+great), BL=detail 16 (+small+ledges), BR=detail 21 (full).
    let (g9, st) = sample_grid(planet, edge, 4_000.0, PANEL, 9, threads);
    let (g13, _) = sample_grid(planet, edge, 4_000.0, PANEL, 13, threads);
    let (g16, _) = sample_grid(planet, edge, 4_000.0, PANEL, 16, threads);
    let (g21, _) = sample_grid(planet, edge, 4_000.0, PANEL, K, threads);
    let p9 = shade_grid(&g9, PANEL, st, 40.0, sun_az);
    let p13 = shade_grid(&g13, PANEL, st, 40.0, sun_az);
    let p16 = shade_grid(&g16, PANEL, st, 40.0, sun_az);
    let p21 = shade_grid(&g21, PANEL, st, 40.0, sun_az);
    let (size, img) = compose_2x2([&p9, &p13, &p16, &p21], PANEL);
    write_png(folder, "ablation_5km", size, &img)?;

    // Also render a mid-edge (|v| = 0, zero grid shear) mountain control at 400 km and 60 km!
    let mut best_mid = (0.0f64, edge);
    for (axis, sa, sb) in cube_edges() {
        for &v in &[-0.08, 0.0, 0.08] {
            let s = edge_site(axis, sa, sb, v);
            let mut sum = 0.0;
            let mut land = 0;
            for ky in -3..=3 {
                for kx in -3..=3 {
                    let p = walk(
                        walk(s.centre, s.along, kx as f64 * 4_000.0),
                        s.across,
                        ky as f64 * 4_000.0,
                    );
                    let h0 = height_at_detail(planet, p, 16);
                    if h0 > 100.0 {
                        let hx = height_at_detail(planet, walk(p, s.along, 250.0), 16);
                        let hy = height_at_detail(planet, walk(p, s.across, 250.0), 16);
                        sum += ((hx - h0) / 250.0).hypot((hy - h0) / 250.0);
                        land += 1;
                    }
                }
            }
            if land >= 35 && sum / land as f64 > best_mid.0 {
                best_mid = (sum / land as f64, s);
            }
        }
    }
    println!(
        "Best mid-edge (|v|~0) mountain site: {:?} slope={:.3}",
        best_mid.1.centre, best_mid.0
    );
    let (m400, st400) = sample_grid(planet, best_mid.1, 320_000.0, PANEL, 16, threads);
    let (m60, st60) = sample_grid(planet, best_mid.1, 48_000.0, PANEL, K, threads);
    let (m5, st5) = sample_grid(planet, best_mid.1, 4_000.0, PANEL, K, threads);
    let (sz, img) = compose_2x2(
        [
            &shade_grid(&m400, PANEL, st400, 10.0, sun_az),
            &shade_grid(&m60, PANEL, st60, 10.0, sun_az),
            &shade_grid(&m5, PANEL, st5, 40.0, sun_az),
            &shade_grid(&g13, PANEL, st, 40.0, sun_az),
        ],
        PANEL,
    );
    write_png(folder, "midedge_comparison", sz, &img)?;

    // Multi-scale layer ablation on FOUND_EDGE (400 km, 60 km, 5 km):
    println!("\n=== FOUND_EDGE MULTI-SCALE LAYER ABLATION ===");
    for &(tag, width_m) in &[("400km", 320_000.0), ("60km", 48_000.0), ("5km", 4_000.0)] {
        let (a9, s) = sample_grid(planet, edge, width_m, 256, 9, threads);
        let (a13, _) = sample_grid(planet, edge, width_m, 256, 13, threads);
        let (a16, _) = sample_grid(planet, edge, width_m, 256, 16, threads);
        let (a21, _) = sample_grid(planet, edge, width_m, 256, K, threads);
        let dg: Vec<f64> = a13.iter().zip(&a9).map(|(x, y)| x - y).collect();
        let ds: Vec<f64> = a16.iter().zip(&a13).map(|(x, y)| x - y).collect();
        for (lname, g) in [
            ("detail=9 (maps)", &a9),
            ("detail=13 (+great)", &a13),
            ("great_only (13-9)", &dg),
            ("detail=16 (+small)", &a16),
            ("small_only (16-13)", &ds),
            ("detail=21 (full)", &a21),
        ] {
            let m = measure_window(g, 258, 258, s, 2, 56);
            println!(
                "  {:5} {:18} (step={:5.1} m): dtheta={:5.1} deg | dS={:+.3} | Jdist={:.3} | ridges={:2}/{:2} ({:4.1}%) | corr={:+.3} | slope_ratio={:.2}",
                tag,
                lname,
                s,
                m.dtheta,
                m.dshear,
                m.jdist,
                m.continued,
                m.total_ridges,
                100.0 * m.continued as f64 / m.total_ridges.max(1) as f64,
                m.cross_corr,
                m.slope_jump_edge / m.slope_jump_inner.max(1e-9),
            );
        }
    }

    // All-12-edges survey at 60 km fine scale (16 km window, 125 m step) and 5 km scale (4 km window, 31 m step).
    measure_all_edges_at(planet, 16_000.0, 128, threads);
    measure_all_edges_at(planet, 4_000.0, 128, threads);
    Ok(())
}

/// Measure bake time, single-thread `post` time, and whole-body mountain character stats.
pub fn write_stats(planet: &Planet, bake_s: f64, _threads: usize) -> Result<(), String> {
    let k = planet.k();
    let side = 1u32 << k;
    let mix = |mut z: u64| -> u64 {
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^ (z >> 31)
    };
    const TIMED_POSTS: usize = 200_000;
    let scattered: Vec<PostAddr> = (0..TIMED_POSTS as u64)
        .map(|q| {
            let z = mix(q + 1);
            PostAddr::new(
                planet.body().id,
                (z % 6) as u8,
                k,
                z as u32 % (side + 1),
                (z >> 32) as u32 % (side + 1),
            )
        })
        .collect();
    let walk_addrs: Vec<PostAddr> = (0..TIMED_POSTS as u32)
        .map(|q| PostAddr::new(planet.body().id, 0, k, (side - TIMED_POSTS as u32) / 2 + q, side / 2))
        .collect();
    let time_posts = |addrs: &[PostAddr]| -> f64 {
        let start = std::time::Instant::now();
        let mut acc = 0i64;
        for &a in addrs {
            acc = acc.wrapping_add(i64::from(std::hint::black_box(planet.post(std::hint::black_box(a), k)).height_mm));
        }
        std::hint::black_box(acc);
        start.elapsed().as_nanos() as f64 / addrs.len() as f64
    };
    let scattered_ns = time_posts(&scattered);
    let walk_ns = time_posts(&walk_addrs);

    // Whole-body land & mountain character statistics over 60,000 scattered samples.
    let (mut min_h, mut max_h, mut sum_h) = (f64::INFINITY, f64::NEG_INFINITY, 0.0f64);
    let (mut land_n, mut flat_n, mut slope_sum) = (0usize, 0usize, 0.0f64);
    let (mut mtn_n, mut mtn_h_sum, mut mtn_slope_sum) = (0usize, 0.0f64, 0.0f64);
    for q in 0..60_000u64 {
        let z = mix(0xBEEF ^ (q + 1));
        let a = PostAddr::new(
            planet.body().id,
            (z % 6) as u8,
            k,
            z as u32 % (side + 1),
            (z >> 32) as u32 % (side + 1),
        );
        let d = a.direction();
        let h = f64::from(planet.post(a, k).height_mm) * 0.001;
        if h <= 0.0 {
            continue;
        }
        land_n += 1;
        min_h = min_h.min(h);
        max_h = max_h.max(h);
        sum_h += h;
        let (e, n) = compass(d);
        let hx = height_at_detail(planet, walk(d, e, 250.0), k);
        let hy = height_at_detail(planet, walk(d, n, 250.0), k);
        let sl = ((hx - h) / 250.0).hypot((hy - h) / 250.0);
        slope_sum += sl;
        if sl < 0.0875 {
            // < 5 degrees
            flat_n += 1;
        }
        if h > 500.0 && sl > 0.14 {
            mtn_n += 1;
            mtn_h_sum += h;
            mtn_slope_sum += sl;
        }
    }
    let hex = |bytes: [u8; 32]| -> String {
        let mut s = String::with_capacity(64);
        for b in bytes {
            use std::fmt::Write as _;
            let _ = write!(s, "{b:02x}");
        }
        s
    };
    println!(
        "DIGESTS map={} probe={}",
        hex(planet.map_digest()),
        hex(planet.probe_hash()),
    );
    println!(
        "STATS bake_s={bake_s:.3} scattered_ns={scattered_ns:.1} walk_ns={walk_ns:.1} | land_n={land_n} h_min={min_h:.1} h_mean={:.1} h_max={max_h:.1} slope_mean={:.4} flat_pct={:.1}% | mtn_n={mtn_n} mtn_h_mean={:.1} mtn_slope_mean={:.4}",
        sum_h / land_n.max(1) as f64,
        slope_sum / land_n.max(1) as f64,
        100.0 * flat_n as f64 / land_n.max(1) as f64,
        mtn_h_sum / mtn_n.max(1) as f64,
        mtn_slope_sum / mtn_n.max(1) as f64,
    );
    Ok(())
}
