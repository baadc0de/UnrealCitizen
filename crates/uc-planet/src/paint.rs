//! Ground layers and climate colours shared by tiles and the orbit maps.

#[path = "paint/fields.rs"]
mod fields;

use fields::Local;
pub use fields::{Biome, LandFields, RockKind, SoilKind};

use super::{Planet, PostAddr, TILE_SIDE, Tile, climate, lattice};
use crate::{
    BakeError, Progress,
    r#gen::v1::parallel_try,
    noise::Noise,
    progress::{NoProgress, check, tick},
};
use std::sync::LazyLock;

/// Version of the surface paint rule (`WP-W9` §5.1, stored orbit maps' key). Moves whenever painted records move.
pub const PAINT_VERSION: u32 = 6;

const SHORE_MM: i64 = 6_000;
const BANK_MM: i64 = 65_000;
const DRAIN_MM: i64 = 55_000;
const RIB_MM: i64 = 150_000;
const RANGE_MM: i64 = 410_000;
const ROCK_START: i64 = 608; // rise per 1,000, about 31 degrees on a neutral slope
const ROCK_RAMP: i64 = 490;
const BEDROCK: [i64; 8] = [14, -25, 16, -24, 10, 28, -10, -5]; // rock onset, rise per 1,000
/// The landscapes' warm rock tint, in sRGB steps of the rock's red channel; the colour rule gives green 58 % and
/// blue 26 % of it (`colour`'s weights), and a post without a landscape gets 0.
const ROCK_TINT: [i8; 8] = [4, -11, 12, -9, 8, 15, -3, 0];
const PATCH_SMALL: u32 = 17; // 128 m cells in the body frame (2^-10 m)
const PATCH_LARGE: u32 = 20; // 1024 m cells in the body frame
const PREVIEW_GRAIN: u32 = 13; // 8 m cells for the example's fine albedo variation

/// Soil, scree, rock and sand sum to 255, with at most three active at a painted post.
/// Cover and litter are shares of the whole ground within soil. Moisture runs 0 dry to 255 soaked.
/// Warmth encodes the frost response in the atlas's existing 75..120 ramp.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
#[repr(C)]
pub struct SurfaceRecord {
    pub layers: [u8; 4],
    pub cover: u8,
    pub litter: u8,
    pub moisture: u8,
    pub warmth: u8,
}

impl SurfaceRecord {
    pub fn bytes(self) -> [u8; 8] {
        let [soil, scree, rock, sand] = self.layers;
        [
            soil,
            scree,
            rock,
            sand,
            self.cover,
            self.litter,
            self.moisture,
            self.warmth,
        ]
    }
}

/// Local inputs from the body climate, sun incidence and the patch field.
#[derive(Clone, Copy, Default)]
pub struct PaintInput {
    pub sea_mm: i32,
    /// Sixteenths of a millimetre per day.
    pub rain: u8,
    pub temperature_centi: i16,
    /// Daily sun compared with level ground at the same place. Neutral is 128.
    pub sun_side: u8,
    /// Local moisture variation from the patch field.
    pub patch: i8,
}

const fn ramp(x: i64, lo: i64, hi: i64) -> i64 {
    let t = if x <= lo {
        0
    } else if x >= hi {
        255
    } else {
        (x - lo) * 255 / (hi - lo)
    };
    (t * t * (765 - 2 * t) + 32_512) / 65_025
}

/// Apply the same whole-number surface rule at any mesh or map resolution.
pub fn record(fields: &super::SurfaceFields, input: PaintInput) -> SurfaceRecord {
    paint_layers(fields, &Local::new(fields, input))
}

fn paint_layers(fields: &super::SurfaceFields, local: &Local) -> SurfaceRecord {
    if fields.surface == crate::Surface::Ice {
        return SurfaceRecord {
            layers: [255, 0, 0, 0],
            cover: 0,
            litter: 0,
            moisture: 255,
            warmth: FROST_RAMP[255],
        };
    }
    let (hollow, crest, slope) = (local.hollow, local.crest, local.slope);
    let wall = i64::from(fields.wall_q16.min(65_536)) * 255 / 65_536;
    let moisture = local.moisture();
    let temp = i64::from(local.land.temperature_centi);
    let depth = i64::from(local.land.soil_depth_mm);
    let beach = (255 - ramp(local.altitude(), 0, SHORE_MM))
        * (255 - ramp(fields.coast_m.into(), 2_500, 7_000))
        / 255
        * (255 - ramp(slope, 160, 430))
        / 255;
    let shore = fields.lake_level_mm.map_or(0, |level| {
        let rise = i64::from(fields.heights_mm[2]) - i64::from(level);
        let sand = 255 - ramp(i64::from(local.land.waterlogging), 120, 225);
        (255 - ramp(rise, 400, 4000)) * sand * i64::from(fields.lake_shore) / (255 * 255)
    });
    let dry_sand = (255 - ramp(moisture, 32, 99)) * ramp(temp, 550, 1700) / 255
        * (255 - ramp(slope, 160, 620))
        / 255;
    let dune = i64::from(fields.dune) * (210 + (255 - ramp(slope, 160, 620)) * 45 / 255) / 255;
    let sand = beach
        .max(shore)
        .max(dune.max(dry_sand * (255 - local.bank) / 255))
        * (255 - i64::from(fields.marsh) * 4 / 5)
        / 255;
    let bedrock = fields
        .landscape
        .and_then(|id| BEDROCK.get(usize::from(id)))
        .copied()
        .unwrap_or(0);
    let onset = ROCK_START + bedrock - i64::from(fields.rock_bias) + hollow * 250 / 255
        - crest * 125 / 255
        - wall * 50 / 255
        + (depth - 900) / 14;
    let bare = ramp(slope, onset, onset + ROCK_RAMP)
        .max(i64::from(fields.riser))
        .max(i64::from(fields.granite) * 3 / 4);
    let rock = (255 - sand) * bare / 255 * (255 - hollow / 3) / 255;
    let scree = (255 - sand - rock) * ramp(wall, 74, 195) / 255 * ramp(slope, 230, 460) / 255
        * (255 - ramp(slope, onset - 75, onset + 55))
        / 255
        * (255 - ramp(sand, 16, 105))
        / 255;
    let scree = scree.max((255 - sand - rock) * i64::from(fields.bench) / 340);
    let mut layers = [255 - sand - rock - scree, scree, rock, sand];
    // Both layers reach zero where they exchange the last slot.
    let mut floor = layers[0];
    let mut most = 0;
    for i in 1..layers.len() {
        floor = floor.min(layers[i]);
        if layers[i] > layers[most] {
            most = i;
        }
    }
    if floor > 0 {
        let sum = 255 - 4 * floor;
        layers = layers.map(|value| (value - floor) * 255 / sum);
        layers[most] += 255 - layers.iter().sum::<i64>();
    }
    let growth = ramp(moisture, 43, 175) * ramp(temp, -700, 460) / 255;
    let growth = growth * (120 + ramp(depth, 150, 1000) * 135 / 255) / 255;
    let cover = layers[0] * growth / 255;
    let litter = (layers[0] - cover) * ramp(moisture, 17, 114) / 255;
    SurfaceRecord {
        layers: layers.map(|value| value as u8),
        cover: cover as u8,
        litter: litter as u8,
        moisture: moisture as u8,
        warmth: FROST_RAMP[usize::from(local.land.permanent_ice)],
    }
}

// Invert the snow ramp already read by the ground material. The rock and wetness
// multipliers remain part of that material, so its vertex record needs no new slot.
const FROST_RAMP: [u8; 256] = {
    let mut table = [0; 256];
    let mut ice = 0;
    let mut code = 120;
    while ice < 256 {
        while code > 75
            && (255 - ramp(code, 75, 120)).abs_diff(ice)
                >= (255 - ramp(code - 1, 75, 120)).abs_diff(ice)
        {
            code -= 1;
        }
        table[ice as usize] = code as u8;
        ice += 1;
    }
    table
};

/// The sun's latitude and the position-stable dry and wet patches for a painting.
pub struct Painter {
    sun_lat_q22: i32,
    sun: [f64; 2],
    incidence: [i32; 257],
    patches: [Noise; 2],
    grain: Noise,
}

impl Painter {
    pub fn new(sun_latitude_rad: f64) -> Self {
        const Q22: f64 = (1u32 << 22) as f64;
        let latitude = libm::atan2(
            libm::sin(sun_latitude_rad),
            libm::cos(sun_latitude_rad).abs(),
        );
        let sun_lat_q22 = libm::round(latitude * Q22) as i32;
        let latitude = f64::from(sun_lat_q22) / Q22;
        let sun = [libm::cos(latitude).abs(), libm::sin(latitude)];
        let incidence = std::array::from_fn(|i| {
            let z = i as f64 / 128.0 - 1.0;
            let a = libm::sqrt(1.0 - z * z) * sun[0];
            let b = z * sun[1];
            let mean = if b >= a {
                b
            } else if b <= -a {
                0.0
            } else {
                let t = -b / a;
                (a * libm::sqrt(1.0 - t * t) + b * libm::acos(t)) / std::f64::consts::PI
            };
            libm::round(mean * 510.0 * 256.0) as i32
        });
        Self {
            sun_lat_q22,
            sun,
            incidence,
            patches: [
                Noise::new(0x56A1, PATCH_SMALL),
                Noise::new(0xC318, PATCH_LARGE),
            ],
            grain: Noise::new(0x419A, PREVIEW_GRAIN),
        }
    }

    /// Bit representation of the star's incidence parameters, used to key cached orbit maps.
    pub(crate) fn sun_bits(&self) -> [u64; 2] {
        self.sun.map(|v| if v == 0.0 { 0 } else { v.to_bits() })
    }

    /// Star latitude quantized to the C ABI's Q22 fixed-point radians (`sun_lat_q22`), so `ground_maps`
    /// (`Painter::new(0.18)`) and `ucsim` (`sun_lat_q22`) derive the exact same orbit identity digest.
    pub(crate) fn sun_lat_q22(&self) -> i32 {
        self.sun_lat_q22
    }

    /// Fine albedo variation for the example, faded out as the pixel grows.
    pub fn preview_colour(
        &self,
        sample: PaintTexel,
        place: [i64; 3],
        footprint_m: f64,
    ) -> [f64; 3] {
        let fade = (1.0 - footprint_m / 14.0).clamp(0.0, 1.0);
        let rock = f64::from(sample.record.layers[2]) / 255.0;
        let grain = self.grain.sample_at::<PREVIEW_GRAIN>(place) as f64 / (1 << 22) as f64;
        let contrast = 1.0 + grain * fade * (0.13 + rock * 0.13);
        colour(sample, false).map(|c| c * contrast)
    }

    fn sun_side(&self, up_z: i32, normal_z: i32) -> u8 {
        let mean = |z: i32| {
            let t = (z + 32_768).clamp(0, 65_535);
            let i = (t >> 8) as usize;
            let a = self.incidence[i];
            a + (((self.incidence[i + 1] - a) * (t & 255)) >> 8)
        };
        (128 + ((mean(normal_z) - mean(up_z) + 128) >> 8)).clamp(0, 255) as u8
    }

    fn surface(
        &self,
        planet: &Planet,
        direction: [f64; 3],
        fields: &super::SurfaceFields,
    ) -> (SurfaceRecord, LandFields) {
        let place = lattice::place(direction, planet.body.radius_m);
        let sea_mm = planet.body.sea_mm;
        let latitude = place[2] * 64 / i64::from(planet.body.radius_m);
        let patch = (13 * self.patches[0].sample_at::<PATCH_SMALL>(place)
            + 42 * self.patches[1].sample_at::<PATCH_LARGE>(place))
            >> 22;
        let local = Local::new(
            fields,
            PaintInput {
                sea_mm,
                rain: fields.rain,
                temperature_centi: climate::temperature(
                    latitude,
                    i64::from(fields.heights_mm[2]) - i64::from(sea_mm),
                ),
                sun_side: self.sun_side((latitude >> 1) as i32, i32::from(fields.normal_q15[2])),
                patch: patch as i8,
            },
        );
        (paint_layers(fields, &local), local.land)
    }
}

/// A painted map texel. The normal is in body axes, with 32,767 = 1. rock_tint is the landscape's warm rock tint in
/// sRGB steps of the rock's red channel (green 58 %, blue 26 % of it in `colour`; 0 without a landscape).
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct PaintTexel {
    pub record: SurfaceRecord,
    pub normal_q15: [i16; 3],
    pub height_mm: i32,
    pub rock_tint: i8,
}

pub struct PaintMap {
    pub side: usize,
    pub texels: Vec<PaintTexel>,
}

/// Number of progress steps reported by [`Planet::map_with_progress`] for one face at `level`.
pub fn map_steps(level: u8) -> u32 {
    map_slices(level) as u32
}

fn map_slices(level: u8) -> usize {
    (1usize << level).min(16)
}

impl Planet {
    /// Paint the mesh and neighbour posts of a tile. The four unused corners stay empty.
    pub fn paint_tile(&self, tile: &Tile, painter: &Painter) -> Option<Vec<SurfaceRecord>> {
        if tile.node.parts().0 != self.body.id || tile.surface.len() != TILE_SIDE * TILE_SIDE {
            return None;
        }
        Some(
            tile.surface
                .iter()
                .enumerate()
                .map(|(index, fields)| {
                    tile.address(index)
                        .map_or_else(SurfaceRecord::default, |a| {
                            painter.surface(self, a.direction(), fields).0
                        })
                })
                .collect(),
        )
    }

    /// Sample the fixed-detail surface at one lattice address.
    pub fn paint_post(&self, at: PostAddr, painter: &Painter) -> Option<PaintTexel> {
        self.paint_post_with_land(at, painter)
            .map(|(texel, _)| texel)
    }

    /// Sample the paint and land fields (including rock and soil kind) at the same post.
    pub fn paint_post_with_land(
        &self,
        at: PostAddr,
        painter: &Painter,
    ) -> Option<(PaintTexel, LandFields)> {
        let (body, face, level, i, j) = at.parts();
        if body != self.body.id || face >= 6 || level > self.k || i > 1 << level || j > 1 << level {
            return None;
        }
        let (texel, land, _) = self.paint_at(at, painter, self.slope_arc());
        Some((texel, land))
    }

    fn paint_at(
        &self,
        at: PostAddr,
        painter: &Painter,
        arc: (f64, f64),
    ) -> (PaintTexel, LandFields, crate::Surface) {
        let direction = at.direction();
        let fields = self.surface_at(at, direction, arc);
        let (record, land) = painter.surface(self, direction, &fields);
        (
            PaintTexel {
                record,
                normal_q15: fields.normal_q15,
                height_mm: fields.heights_mm[2],
                rock_tint: rock_tint(fields.landscape),
            },
            land,
            fields.surface,
        )
    }

    /// Paint four quarter-texel points per cell of an equiangular cube face.
    pub fn map(&self, face: u8, level: u8, painter: &Painter, threads: usize) -> Option<PaintMap> {
        self.map_with_progress(face, level, painter, threads, &NoProgress)
            .ok()
    }

    /// Like [`Planet::map`], reporting progress and stopping within a slice when cancelled.
    pub fn map_with_progress(
        &self,
        face: u8,
        level: u8,
        painter: &Painter,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<PaintMap, BakeError> {
        if face >= 6 || level > 11 || level + 2 > self.k || threads == 0 {
            return Err(BakeError::Invalid(
                "orbit map needs face < 6, level <= 11, level + 2 <= k, and threads > 0".into(),
            ));
        }
        check(progress)?;
        let side = 1usize << level;
        let slices = map_slices(level);
        let arc = self.slope_arc();
        let mut texels = Vec::with_capacity(side * side);
        for chunk in 0..slices {
            let start = chunk * side / slices;
            let end = (chunk + 1) * side / slices;
            let rows = parallel_try(
                end - start,
                threads,
                &|| progress.cancelled(),
                || (),
                |(), offset| {
                    let j = start + offset;
                    (0..side)
                        .map(|i| {
                            let samples = [(1, 1), (3, 1), (1, 3), (3, 3)].map(|(x, y)| {
                                let at = PostAddr::new(
                                    self.body.id,
                                    face,
                                    level + 2,
                                    4 * i as u32 + x,
                                    4 * j as u32 + y,
                                );
                                let (paint, _, surface) = self.paint_at(at, painter, arc);
                                (paint, surface)
                            });
                            average_orbit(samples, self.body.sea_mm)
                        })
                        .collect::<Vec<_>>()
                },
            )
            .ok_or(BakeError::Cancelled)?;
            for row in rows {
                texels.extend(row);
            }
            tick(progress, 1)?;
        }
        Ok(PaintMap { side, texels })
    }
}

/// The landscape's warm rock tint in sRGB steps of the rock's red channel (ROCK_TINT; green 58 %, blue 26 % of it
/// in `colour`), 0 without a landscape or an unknown one.
pub fn rock_tint(landscape: Option<u8>) -> i8 {
    landscape
        .and_then(|id| ROCK_TINT.get(usize::from(id)))
        .copied()
        .unwrap_or(0)
}

fn average(samples: [PaintTexel; 4]) -> PaintTexel {
    let bytes = samples.map(|p| p.record.bytes());
    let sums: [u16; 8] = std::array::from_fn(|i| bytes.iter().map(|p| u16::from(p[i])).sum());
    let [_, _, _, _, cover, litter, moisture, warmth] = sums.map(|v| ((v + 2) / 4) as u8);
    let mut layers = std::array::from_fn(|i| (sums[i] / 4) as u8);
    let mut order = [0, 1, 2, 3];
    // Give the residual units to the largest remainders so the shares sum to 255.
    order.sort_unstable_by_key(|&i| (std::cmp::Reverse(sums[i] % 4), i));
    let residual = 255 - layers.iter().sum::<u8>();
    for i in order.into_iter().take(usize::from(residual)) {
        layers[i] += 1;
    }
    let cover = cover.min(layers[0]);
    let litter = litter.min(layers[0] - cover);
    let rounded = |sum: i64| (sum + 2 - i64::from(sum < 0)).div_euclid(4);
    let normal = std::array::from_fn(|i| {
        samples
            .iter()
            .map(|p| f64::from(p.normal_q15[i]))
            .sum::<f64>()
    });
    PaintTexel {
        record: SurfaceRecord {
            layers,
            cover,
            litter,
            moisture,
            warmth,
        },
        normal_q15: super::tile::unit_q15(normal),
        height_mm: rounded(samples.iter().map(|p| i64::from(p.height_mm)).sum()) as i32,
        rock_tint: rounded(samples.iter().map(|p| i64::from(p.rock_tint)).sum()) as i8,
    }
}

fn average_orbit(samples: [(PaintTexel, crate::Surface); 4], sea_mm: i32) -> PaintTexel {
    let ice = |(_, tag): &&(PaintTexel, crate::Surface)| *tag == crate::Surface::Ice;
    let mut frozen = samples.iter().filter(ice);
    let Some(&(sheet, _)) = frozen.next() else {
        return average(samples.map(|(p, _)| p));
    };
    let wet = samples.iter().filter(|(p, _)| p.height_mm < sea_mm).count();
    let cover = 1 + frozen.count() >= wet;
    average(samples.map(|(mut p, _)| {
        // A lead in an ice-covered texel contributes its visible water plane.
        // Its seabed must not pull the entire texel under the sea.
        if cover && p.height_mm < sea_mm {
            p.height_mm = sea_mm;
            p.normal_q15 = sheet.normal_q15;
        }
        p
    }))
}

const PALETTE_JSON: &str = include_str!("../planet_palette.json");

#[cfg(test)]
mod rounding_tests {
    //! The orbit key and the painted texels use the same rounded inputs.
    use super::*;

    #[test]
    fn an_open_lead_does_not_sink_an_orbit_texel_covered_by_ice() {
        let planet = Planet::test_body();
        let painter = Painter::new(0.18);
        let arc = planet.slope_arc();
        let level = 6;
        let side = 1 << level;
        for face in [4, 5] {
            let map = planet.map(face, level, &painter, 1).unwrap();
            for j in 0..side {
                for i in 0..side {
                    let mut frozen = 0;
                    let mut open = 0;
                    for (x, y) in [(1, 1), (3, 1), (1, 3), (3, 3)] {
                        let at = PostAddr::new(0, face, level + 2, 4 * i + x, 4 * j + y);
                        let fields = planet.surface_at(at, at.direction(), arc);
                        let ice = fields.surface == crate::Surface::Ice;
                        frozen += usize::from(ice);
                        open += usize::from(!ice && fields.heights_mm[2] < -1000);
                    }
                    if frozen >= 2 && frozen + open == 4 && open > 0 {
                        assert!(map.texels[(j * side + i) as usize].height_mm >= 0);
                        return;
                    }
                }
            }
        }
        panic!("no mixed ice and lead texel");
    }

    #[test]
    fn orbit_average_rounds_four_samples() {
        let sample = PaintTexel {
            record: SurfaceRecord {
                layers: [254, 1, 0, 0],
                moisture: 3,
                ..SurfaceRecord::default()
            },
            normal_q15: [0, 0, 32767],
            height_mm: -3,
            rock_tint: -3,
        };
        let single = PaintTexel {
            record: SurfaceRecord {
                layers: [251, 4, 0, 0],
                moisture: 6,
                ..sample.record
            },
            height_mm: -6,
            rock_tint: -6,
            ..sample
        };
        let averaged = average([sample, sample, sample, single]);
        assert_eq!(averaged.record.layers, [253, 2, 0, 0]);
        assert_eq!(averaged.record.moisture, 4);
        assert_eq!(averaged.height_mm, -4);
        assert_eq!(averaged.rock_tint, -4);

        let a = PaintTexel {
            record: SurfaceRecord {
                layers: [0, 127, 127, 1],
                ..sample.record
            },
            ..sample
        };
        let b = PaintTexel {
            record: SurfaceRecord {
                layers: [0, 128, 128, 0],
                ..sample.record
            },
            ..sample
        };
        assert_eq!(average([a, a, b, b]).record.layers, [0, 128, 127, 0]);
    }

    #[test]
    fn painters_with_the_same_orbit_key_use_the_same_sun() {
        let painter = Painter::new(0.18);
        let rounded = Painter::new(f64::from(painter.sun_lat_q22()) / f64::from(1u32 << 22));
        assert_eq!(painter.sun_lat_q22(), rounded.sun_lat_q22());
        assert_eq!(painter.sun_bits(), rounded.sun_bits());
        assert_eq!(painter.incidence, rounded.incidence);
    }
}

/// BLAKE3 digest of the shared planet colour table (`crates/uc-planet/planet_palette.json`).
pub fn palette_digest() -> [u8; 32] {
    *blake3::hash(PALETTE_JSON.as_bytes()).as_bytes()
}

struct Palette {
    layers: [[f64; 3]; 4],
    dry_cover: [f64; 3],
    wet_cover: [f64; 3],
    litter: [f64; 3],
    snow: [f64; 3],
    orbit_dry: [f64; 3],
    orbit_wet: [f64; 3],
    sea_deep: [f64; 3],
    sea_shallow: [f64; 3],
}

static PALETTE: LazyLock<Palette> = LazyLock::new(|| {
    let entries: std::collections::BTreeMap<String, [u8; 3]> =
        serde_json::from_str(PALETTE_JSON).expect("the shared planet palette is JSON RGB bytes");
    let colour = |name: &str| entries[name].map(f64::from);
    Palette {
        layers: ["soil", "scree", "rock", "sand"].map(colour),
        dry_cover: colour("dry_cover"),
        wet_cover: colour("wet_cover"),
        litter: colour("litter"),
        snow: colour("snow"),
        orbit_dry: colour("orbit_dry"),
        orbit_wet: colour("orbit_wet"),
        sea_deep: colour("sea_deep"),
        sea_shallow: colour("sea_shallow"),
    }
});

/// The example's dry ground colour, in sRGB steps from 0 to 255.
pub fn colour(sample: PaintTexel, from_orbit: bool) -> [f64; 3] {
    let palette = &*PALETTE;
    let record = sample.record;
    let wet = f64::from(record.moisture) / 255.0;
    let cover = f64::from(record.cover) / 255.0;
    let litter = f64::from(record.litter) / 255.0;
    let snow = (1.0 - ramp(record.warmth.into(), 75, 120) as f64 / 255.0)
        * (1.0 - f64::from(record.layers[2]) / 320.0)
        * (0.65 + 0.35 * wet)
        * if from_orbit { 0.46 } else { 1.0 };
    std::array::from_fn(|i| {
        let rock = f64::from(record.layers[2]) / 255.0;
        let tint = [1.0, 0.58, 0.26][i] * f64::from(sample.rock_tint) * rock;
        let base = palette
            .layers
            .iter()
            .zip(record.layers)
            .map(|(c, w)| c[i] * f64::from(w) / 255.0)
            .sum::<f64>()
            + tint;
        let near = base
            + (palette.dry_cover[i] + (palette.wet_cover[i] - palette.dry_cover[i]) * wet
                - palette.layers[0][i])
                * cover
            + (palette.litter[i] - palette.layers[0][i]) * litter;
        let orbit = near * 0.7
            + (palette.orbit_dry[i] + (palette.orbit_wet[i] - palette.orbit_dry[i]) * wet) * 0.3;
        let ground = if from_orbit { orbit } else { near };
        ground + (palette.snow[i] - ground) * snow
    })
}

/// Water colour by depth in metres, in sRGB steps.
pub fn water(depth_m: f64) -> [f64; 3] {
    let deep = PALETTE.sea_deep;
    let shallow = PALETTE.sea_shallow;
    let clear = (1.0 - depth_m / 210.0).clamp(0.0, 1.0).powi(2);
    std::array::from_fn(|i| deep[i] + (shallow[i] - deep[i]) * clear)
}
