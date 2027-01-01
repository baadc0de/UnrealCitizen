//! Ground tiles in radial frames, with fixed-detail fields and measured skirts.

use super::{Node, Planet, PostAddr, REFERENCE_DETAIL, lattice};
use crate::{owner, step};

const TILE_SHIFT: u8 = 6;
const CELLS: usize = 1 << TILE_SHIFT;
/// Row width of a tile, including the two border posts.
pub const TILE_SIDE: usize = CELLS + 3;
const SLOPE_RUN_MM: f64 = 24_000.0;
const SKIRT_MARGIN_MM: f64 = 20.0;

/// Surface inputs sampled at fixed generator details on every tile level.
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct SurfaceFields {
    pub surface: crate::Surface,
    /// The rendered bed was lifted to the edge of sea ice at this post.
    pub ice_lead: bool,
    /// Standing water covering the tile post, if any.
    pub water: Option<crate::WaterLevel>,
    /// Nearby lake level, also present on its dry shore.
    pub lake_level_mm: Option<i32>,
    pub lake_shore: u8,
    /// Wetland cover and the stage of its small channels beside a river.
    pub marsh: u8,
    pub marsh_level_mm: Option<i32>,
    /// Heights above the reference sphere at generator details 9, 13 and 16, in mm.
    pub heights_mm: [i32; 3],
    /// Height over the drainage receiver, capped at 60 m by the ground map.
    pub over_river_mm: u32,
    /// Distance to the closest bed in range of the river sampler, in mm.
    pub bed_distance_mm: Option<u32>,
    /// Steep-wall share, 65,536 = 1.
    pub wall_q16: u32,
    /// Landscape of the large piece with the greatest blend weight.
    pub landscape: Option<u8>,
    /// Large-piece relief multiplier, 65,536 = 1.
    pub relief_q16: u32,
    /// Magnitude of the detail-16 gradient, 65,536 = 1.
    pub slope_q16: u32,
    /// Detail-16 normal in the body frame, 32,767 = 1.
    pub normal_q15: [i16; 3],
    /// Continuous rain in sixteenths of a millimetre per day.
    pub rain: u8,
    /// Retained sediment potential at the map scale, 0 to 255.
    pub sediment: u8,
    /// Distance from a coarse cell touching the sea, capped at 25 km.
    pub coast_m: u16,
    /// Rock of the nearest coarse cell.
    pub rock_kind: crate::paint::RockKind,
    /// Continuous bias of the underlying rock to exposed faces.
    pub rock_bias: i8,
    /// Drainage area in eighths of a power of two of the map texels drained.
    pub flow: u8,
    /// Kilometre-scale variation of the local climate.
    pub meso: i8,
    /// Share of the post shaped by dunes, limestone risers, bench feet or granite shoulders.
    pub dune: u8,
    pub riser: u8,
    pub bench: u8,
    pub granite: u8,
}

/// A 64-cell tile. All post arrays are row-major with a one-post border.
/// The four border corners have default values and are unused.
pub struct Tile {
    pub(super) node: Node,
    /// Body-frame centre in mm.
    pub center_mm: [f64; 3],
    /// Body-frame unit vectors for the tile's local axes, with +Z radial.
    pub axes: [[f64; 3]; 3],
    pub positions_mm: Vec<[f32; 3]>,
    pub heights_mm: Vec<i32>,
    pub surface: Vec<SurfaceFields>,
    /// Least and greatest radial height on the 65 by 65 interior grid.
    pub height_range_mm: [i32; 2],
    pub skirt_mm: u32,
}

struct Grid {
    body: u8,
    face: u8,
    detail: u8,
    first: [i64; 2],
}

impl Grid {
    fn address(&self, i: usize, j: usize) -> PostAddr {
        let n = 1 << self.detail;
        let x = self.first[0] + i as i64 - 1;
        let y = self.first[1] + j as i64 - 1;
        let at = PostAddr::new(
            self.body,
            self.face,
            self.detail,
            x.clamp(0, n) as u32,
            y.clamp(0, n) as u32,
        );
        match (x, y) {
            (-1, _) => step(at, -1, 0),
            (_, -1) => step(at, 0, -1),
            (x, _) if x > n => step(at, 1, 0),
            (_, y) if y > n => step(at, 0, 1),
            _ => at,
        }
    }

    fn index_of(&self, a: PostAddr, k: u8) -> Option<usize> {
        let (_, face, _, i, j) = a.parts();
        let stride = 1 << (k - self.detail);
        let x = i64::from(i / stride) - self.first[0] + 1;
        let y = i64::from(j / stride) - self.first[1] + 1;
        (face == self.face
            && i % stride == 0
            && j % stride == 0
            && (0..TILE_SIDE as i64).contains(&x)
            && (0..TILE_SIDE as i64).contains(&y)
            && !corner(x as usize, y as usize))
        .then(|| y as usize * TILE_SIDE + x as usize)
    }
}

fn corner(i: usize, j: usize) -> bool {
    let edge = |a| a == 0 || a == TILE_SIDE - 1;
    edge(i) && edge(j)
}

impl Tile {
    pub(super) fn address(&self, index: usize) -> Option<PostAddr> {
        let (i, j) = (index % TILE_SIDE, index / TILE_SIDE);
        if corner(i, j) {
            return None;
        }
        let (body, face, level, ci, cj) = self.node.parts();
        let grid = Grid {
            body,
            face,
            detail: level + TILE_SHIFT,
            first: [ci, cj].map(|c| i64::from(c) << TILE_SHIFT),
        };
        Some(grid.address(i, j))
    }
}

impl Planet {
    /// Read a tile at depth `node.level + 6`, with border, fields and skirt.
    pub fn tile(&self, node: Node) -> Option<Tile> {
        self.make_tile::<true>(node)
    }

    /// Time the geometry path without evaluating surface fields.
    #[doc(hidden)]
    pub fn tile_heights(&self, node: Node) -> Option<Tile> {
        self.make_tile::<false>(node)
    }

    fn make_tile<const SURFACE: bool>(&self, node: Node) -> Option<Tile> {
        let (body, face, level, ci, cj) = node.parts();
        if body != self.body.id
            || face >= 6
            || level > self.k - TILE_SHIFT
            || ci >= 1 << level
            || cj >= 1 << level
        {
            return None;
        }
        let detail = level + TILE_SHIFT;
        let first = [ci, cj].map(|cell| i64::from(cell) << TILE_SHIFT);
        let grid = Grid {
            body,
            face,
            detail,
            first,
        };
        let [u, v] = first.map(|first| {
            std::array::from_fn::<_, TILE_SIDE, _>(|i| {
                lattice::coord((first + i as i64 - 1).clamp(0, 1 << detail), 1 << detail)
            })
        });
        let size = TILE_SIDE * TILE_SIDE;
        let mut directions = vec![[0.0; 3]; size];
        let mut heights_mm = vec![0; size];
        let mut surface = if SURFACE {
            vec![SurfaceFields::default(); size]
        } else {
            Vec::new()
        };
        let mut height_range_mm = [i32::MAX, i32::MIN];
        for (j, t) in v.into_iter().enumerate() {
            for (i, s) in u.into_iter().enumerate() {
                if corner(i, j) {
                    continue;
                }
                let at = grid.address(i, j);
                let direction = if at.parts().1 == face {
                    lattice::direction_uv(face, s, t)
                } else {
                    at.direction()
                };
                let place = lattice::place(direction, self.body.radius_m);
                let k = j * TILE_SIDE + i;
                directions[k] = direction;
                let h = if SURFACE {
                    let (h, fields) = self.fixed_fields(place, detail + REFERENCE_DETAIL - self.k);
                    surface[k] = fields;
                    h
                } else {
                    self.render_post(place, detail)
                };
                heights_mm[k] = h;
                if (1..=CELLS + 1).contains(&i) && (1..=CELLS + 1).contains(&j) {
                    height_range_mm = [height_range_mm[0].min(h), height_range_mm[1].max(h)];
                }
            }
        }
        if SURFACE {
            self.tile_slopes(&grid, &directions, &mut surface);
        }
        let radius_mm = f64::from(self.body.radius_m) * 1000.0;
        let mid = (TILE_SIDE / 2) * (TILE_SIDE + 1);
        let axes = lattice::radial_axes(face, directions[mid]);
        let center_mm = axes[2].map(|z| z * (radius_mm + f64::from(heights_mm[mid])));
        let positions_mm = directions
            .iter()
            .zip(&heights_mm)
            .enumerate()
            .map(|(k, (d, &h))| {
                if corner(k % TILE_SIDE, k / TILE_SIDE) {
                    return [0.0; 3];
                }
                let p = std::array::from_fn(|axis| {
                    d[axis] * (radius_mm + f64::from(h)) - center_mm[axis]
                });
                axes.map(|axis| lattice::dot(p, axis) as f32)
            })
            .collect();
        let skirt_mm = self.tile_skirt(&grid, &directions, &heights_mm);
        Some(Tile {
            node,
            center_mm,
            axes,
            positions_mm,
            heights_mm,
            surface,
            height_range_mm,
            skirt_mm,
        })
    }

    fn tile_slopes(&self, grid: &Grid, dirs: &[[f64; 3]], surface: &mut [SurfaceFields]) {
        let arc = self.slope_arc();
        for j in 0..TILE_SIDE {
            for i in 0..TILE_SIDE {
                if corner(i, j) {
                    continue;
                }
                let k = j * TILE_SIDE + i;
                let mut fields = surface[k];
                self.surface_slope(grid.address(i, j), dirs[k], arc, &mut fields, |a| {
                    grid.index_of(a, self.k)
                        .map(|q| (dirs[q], surface[q].heights_mm[2], surface[q].surface))
                });
                surface[k] = fields;
            }
        }
    }

    fn fixed_fields(&self, place: [i64; 3], detail: u8) -> (i32, SurfaceFields) {
        let (h, fixed, mut fields) = self.ground.tile_post(place, detail);
        fields.heights_mm = fixed.map(|h| self.scale_height(h));
        fields.over_river_mm =
            ((u64::from(fields.over_river_mm) * u64::from(self.body.relief_q16)) >> 16) as u32;
        fields.lake_level_mm = fields
            .lake_level_mm
            .map(|h| self.scale_height(i64::from(h)));
        fields.marsh_level_mm = fields
            .marsh_level_mm
            .map(|h| self.scale_height(i64::from(h)));
        let bed = self.scale_height(h);
        let ((visible, surface), h) = self.ice.surface::<true, true>(
            place,
            self.body.radius_m,
            fields.heights_mm[2],
            self.body.sea_mm,
            bed,
            REFERENCE_DETAIL.saturating_sub(detail),
        );
        fields.heights_mm[2] = visible;
        fields.surface = surface;
        fields.ice_lead = surface != crate::Surface::Ice && bed < h && h <= self.body.sea_mm;
        fields.water = self.standing_water(visible, fields.lake_level_mm, fields.marsh_level_mm);
        (h, fields)
    }

    /// Height of the finest drawn ground, including the shallow bed drawn in ice leads.
    pub fn render_height_at(&self, direction: [f64; 3]) -> i32 {
        self.render_post(lattice::place(direction, self.body.radius_m), self.k)
    }

    fn render_post(&self, place: [i64; 3], detail: u8) -> i32 {
        let detail = detail + REFERENCE_DETAIL - self.k;
        let h = self.scale_height(self.ground.post(place, detail));
        if !crate::ice::polar(place[2], self.body.radius_m) {
            return h;
        }
        let reference = if detail == 16 {
            h
        } else {
            self.scale_height(self.ground.post(place, 16))
        };
        self.ice
            .surface::<false, true>(
                place,
                self.body.radius_m,
                reference,
                self.body.sea_mm,
                h,
                REFERENCE_DETAIL - detail,
            )
            .1
    }

    pub(super) fn slope_arc(&self) -> (f64, f64) {
        let angle = SLOPE_RUN_MM / (f64::from(self.body.radius_m) * 1000.0);
        (libm::sin(angle), libm::cos(angle))
    }

    pub(super) fn surface_at(
        &self,
        at: PostAddr,
        direction: [f64; 3],
        arc: (f64, f64),
    ) -> SurfaceFields {
        let (_, mut fields) = self.fixed_fields(lattice::place(direction, self.body.radius_m), 16);
        self.surface_slope(at, direction, arc, &mut fields, |_| None);
        fields
    }

    fn surface_slope(
        &self,
        at: PostAddr,
        center: [f64; 3],
        (sin, cos): (f64, f64),
        fields: &mut SurfaceFields,
        cached: impl Fn(PostAddr) -> Option<([f64; 3], i32, crate::Surface)>,
    ) {
        let ice = fields.surface == crate::Surface::Ice;
        let (body, face, level, a, b) = owner(at).parts();
        let [x, y] = [a << (self.k - level), b << (self.k - level)];
        let normal = usize::from(face / 2);
        let sign = if face & 1 == 0 { 1.0 } else { -1.0 };
        let n = 1 << self.k;
        let radius = f64::from(self.body.radius_m) * 1000.0;
        let target_u = slope_target(center[(normal + 1) % 3], center[normal].abs(), sin, cos, n);
        let target_v = slope_target(
            sign * center[(normal + 2) % 3],
            center[normal].abs(),
            sin,
            cos,
            n,
        );
        let height = fields.heights_mm[2];
        let [u, v] = [(target_u, y), (x, target_v)].map(|(x, y)| {
            let a = PostAddr::new(body, face, self.k, x, y);
            let (direction, h) = cached(a)
                .filter(|&(_, _, tag)| ice || tag != crate::Surface::Ice)
                .map(|(d, h, tag)| {
                    (
                        d,
                        if ice && tag != crate::Surface::Ice {
                            height
                        } else {
                            h
                        },
                    )
                })
                .unwrap_or_else(|| {
                    let d = a.direction();
                    let p = lattice::place(d, self.body.radius_m);
                    let raw = self.ground.post(p, 16);
                    let h = if ice {
                        let (h, tag) = self.frozen_surface::<false>(p, raw, 0);
                        if tag == crate::Surface::Ice {
                            h
                        } else {
                            height
                        }
                    } else {
                        self.scale_height(raw)
                    };
                    (d, h)
                });
            let offset = std::array::from_fn(|i| (direction[i] - center[i]) * radius);
            (offset, f64::from(h) - f64::from(height))
        });
        let (uu, vv, uv) = (
            lattice::dot(u.0, u.0),
            lattice::dot(v.0, v.0),
            lattice::dot(u.0, v.0),
        );
        let det = uu * vv - uv * uv;
        let r = (u.1 * vv - v.1 * uv) / det;
        let s = (v.1 * uu - u.1 * uv) / det;
        let gradient = std::array::from_fn(|i| u.0[i] * r + v.0[i] * s);
        fields.slope_q16 = libm::round(libm::sqrt((u.1 * r + v.1 * s).max(0.0)) * 65_536.0) as u32;
        let radial = 1.0 + lattice::dot(gradient, center);
        fields.normal_q15 = unit_q15(std::array::from_fn(|i| center[i] * radial - gradient[i]));
    }

    fn tile_skirt(&self, grid: &Grid, dirs: &[[f64; 3]], heights: &[i32]) -> u32 {
        let radius = f64::from(self.body.radius_m) * 1000.0;
        let d = grid.detail;
        let mut gap: f64 = 0.0;
        for side in 0..4 {
            let index = |t| {
                let (x, y) = match side {
                    0 => (1, t + 1),
                    1 => (CELLS + 1, t + 1),
                    2 => (t + 1, 1),
                    _ => (t + 1, CELLS + 1),
                };
                y * TILE_SIDE + x
            };
            let normal = usize::from(grid.face / 2);
            let along = (normal + if side < 2 { 2 } else { 1 }) % 3;
            let own = |t| {
                let k = index(t);
                (dirs[k], radius + f64::from(heights[k]))
            };
            let coord = |t, scale| {
                let [i, j] = grid.first.map(|x| (x as u32) << scale);
                let width = (CELLS as u32) << scale;
                match side {
                    0 => (i, j + t),
                    1 => (i + width, j + t),
                    2 => (i + t, j),
                    _ => (i + t, j + width),
                }
            };
            if d > TILE_SHIFT {
                let coarse = std::array::from_fn::<_, { CELLS / 2 + 1 }, _>(|t| {
                    let (i, j) = coord(2 * t as u32, 0);
                    let a = PostAddr::new(grid.body, grid.face, d, i, j);
                    let h = self.render_post(a.place(self.body.radius_m), d - 1);
                    (own(2 * t).0, radius + f64::from(h))
                });
                for t in 0..=CELLS {
                    let (ray, r) = own(t);
                    let other = if t % 2 == 0 {
                        coarse[t / 2].1
                    } else {
                        chord_radius(coarse[t / 2], coarse[t / 2 + 1], ray, normal, along)
                    };
                    gap = gap.max((r - other).abs());
                }
            }
            if d < self.k {
                for t in 0..=2 * CELLS {
                    let (i, j) = coord(t as u32, 1);
                    let a = PostAddr::new(grid.body, grid.face, d + 1, i, j);
                    let ray = a.direction();
                    let r = radius
                        + f64::from(
                            self.render_post(lattice::place(ray, self.body.radius_m), d + 1),
                        );
                    let other = if t % 2 == 0 {
                        own(t / 2).1
                    } else {
                        chord_radius(own(t / 2), own(t / 2 + 1), ray, normal, along)
                    };
                    gap = gap.max((r - other).abs());
                }
            }
        }
        // The equiangular step bounds the length of a coarse edge segment on a face.
        let step = std::f64::consts::FRAC_PI_2 / f64::from(1u32 << (d - 1));
        let sag = radius * step * step / 8.0;
        libm::ceil(gap + sag + SKIRT_MARGIN_MM) as u32
    }
}

pub(super) fn unit_q15(v: [f64; 3]) -> [i16; 3] {
    let length = libm::sqrt(lattice::dot(v, v));
    v.map(|c| libm::round(c * 32767.0 / length) as i16)
}

#[cfg(test)]
#[test]
fn polar_fields_are_independent_of_requested_detail() {
    let planet = Planet::test_body();
    let side = 1 << planet.k();
    for face in [4, 5] {
        for i in (0..=side).step_by(side as usize / 64) {
            for j in (0..=side).step_by(side as usize / 64) {
                let place = PostAddr::new(0, face, planet.k(), i, j).place(planet.body.radius_m);
                let (_, coarse) = planet.fixed_fields(place, 9);
                let (_, fine) = planet.fixed_fields(place, REFERENCE_DETAIL);
                assert_eq!((coarse.surface, coarse.water), (fine.surface, fine.water));
            }
        }
    }
}

/// Move along a face line by the requested arc, using the inward direction at
/// a positive edge, and round once to the body's finest lattice.
fn slope_target(component: f64, normal: f64, sin: f64, cos: f64, side: u32) -> u32 {
    let remaining = 1.0 - component * component;
    let turn = sin / libm::sqrt(remaining);
    let tangent = |t| (component * cos + remaining * t) / (normal * (cos - component * t));
    let positive = tangent(turn);
    let u = if positive <= 1.0 {
        positive
    } else {
        tangent(-turn)
    };
    let line = (1.0 + libm::atan(u) / std::f64::consts::FRAC_PI_4) * f64::from(side) * 0.5;
    libm::round(line).clamp(0.0, f64::from(side)) as u32
}

/// Intersect the other edge's straight segment with this post's radial ray.
fn chord_radius(
    a: ([f64; 3], f64),
    b: ([f64; 3], f64),
    ray: [f64; 3],
    normal: usize,
    along: usize,
) -> f64 {
    let p = a.0.map(|v| v * a.1);
    let delta = std::array::from_fn(|i| b.0[i] * b.1 - p[i]);
    let cross = |v: [f64; 3]| ray[normal] * v[along] - ray[along] * v[normal];
    lattice::dot(p, ray) - cross(p) * lattice::dot(delta, ray) / cross(delta)
}
