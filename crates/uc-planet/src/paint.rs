//! Ground layers and climate colours shared by tiles and the orbit maps.

use super::{Planet, PostAddr, TILE_SIDE, Tile, climate, lattice};
use crate::{
    BakeError, Progress,
    r#gen::v1::parallel_try,
    noise::Noise,
    progress::{NoProgress, check, tick},
};
use std::sync::LazyLock;

/// Version of the surface paint rule (`WP-W9` §5.1, stored orbit maps' key). Moves whenever painted records move.
pub const PAINT_VERSION: u32 = 2;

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
const PATCH_SMALL: u32 = 15; // 32 m cells in the body frame (2^-10 m)
const PATCH_LARGE: u32 = 17; // 128 m cells in the body frame
const PREVIEW_GRAIN: u32 = 13; // 8 m cells for the example's fine albedo variation
const WARMTH_LOW: i64 = -1200; // centidegrees Celsius
const WARMTH_HIGH: i64 = 3200;

/// Byte shares for soil, scree, rock and sand, followed by cover, litter, moisture and warmth. The four layers sum
/// to 255. Cover and litter are shares of the whole ground on the same 0..255 scale, not fractions of the soil
/// layer: the living cover, and the dry litter standing in its place, both inside the soil share (cover + litter ≤
/// soil). Moisture runs 0 dry to 255 soaked. Warmth is the adjusted temperature — the air's, moved by the sun side
/// and by steep ground — on a byte ramp: 0 at −12 °C, 255 at 32 °C.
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

fn ramp(x: i64, lo: i64, hi: i64) -> i64 {
    let t = (x - lo).clamp(0, hi - lo) * 255 / (hi - lo);
    (t * t * (765 - 2 * t) + 32_512) / 65_025
}

/// Apply the same whole-number surface rule at any mesh or map resolution.
pub fn record(fields: &super::SurfaceFields, input: PaintInput) -> SurfaceRecord {
    let [base, middle, high] = fields.heights_mm.map(i64::from);
    let altitude = high - i64::from(input.sea_mm);
    let wet_bank = fields
        .bed_distance_mm
        .map_or(0, |d| 255 - ramp(d.into(), 0, BANK_MM));
    let low_bank = wet_bank * (255 - ramp(fields.over_river_mm.into(), 2_000, DRAIN_MM)) / 255;
    let shape = (((high - middle) * 255 / RIB_MM).clamp(-255, 255)
        + ((middle - base) * 160 / RANGE_MM).clamp(-160, 160))
    .clamp(-255, 255);
    let (hollow, crest) = ((-shape).max(0), shape.max(0));
    let wall = i64::from(fields.wall_q16.min(65_536)) * 255 / 65_536;
    let slope = i64::from(fields.slope_q16) * 1000 / 65_536;
    let sun = i64::from(input.sun_side) - 128;
    let sand = (255 - ramp(altitude, 0, SHORE_MM)).max(low_bank * 118 / 255);
    let bedrock = fields
        .landscape
        .and_then(|id| BEDROCK.get(usize::from(id)))
        .copied()
        .unwrap_or(0);
    let onset = ROCK_START + bedrock + hollow * 250 / 255 - crest * 125 / 255 - wall * 50 / 255;
    let rock =
        (255 - sand) * ramp(slope, onset, onset + ROCK_RAMP) / 255 * (255 - hollow / 3) / 255;
    let scree = (255 - sand - rock) * ramp(wall, 74, 195) / 255 * ramp(slope, 230, 460) / 255
        * (255 - ramp(slope, onset - 75, onset + 55))
        / 255;
    let soil = 255 - sand - rock - scree;
    let moisture = (57 + i64::from(input.rain) * 2 + low_bank / 3 + hollow / 5
        - crest / 6
        - sun / 2
        - slope / 28
        + i64::from(input.patch))
    .clamp(0, 255);
    let adjusted = i64::from(input.temperature_centi) + sun * 8 + (slope / 12).min(160);
    let warmth = ((adjusted - WARMTH_LOW) * 255 / (WARMTH_HIGH - WARMTH_LOW)).clamp(0, 255);
    let growth = ramp(moisture, 43, 175) * ramp(adjusted, -700, 460) / 255;
    let cover = soil * growth / 255;
    let litter = (soil - cover) * ramp(moisture, 17, 114) / 255;
    SurfaceRecord {
        layers: [soil as u8, scree as u8, rock as u8, sand as u8],
        cover: cover as u8,
        litter: litter as u8,
        moisture: moisture as u8,
        warmth: warmth as u8,
    }
}

/// The sun's latitude and the position-stable dry and wet patches for a painting.
pub struct Painter {
    sun: [f64; 2],
    patches: [Noise; 2],
    grain: Noise,
}

impl Painter {
    pub fn new(sun_latitude_rad: f64) -> Self {
        Self {
            sun: [
                libm::cos(sun_latitude_rad).abs(),
                libm::sin(sun_latitude_rad),
            ],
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
        libm::round(libm::atan2(self.sun[1], self.sun[0]) * (1u32 << 22) as f64) as i32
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

    fn sun_side(&self, up_z: f64, normal_z: f64) -> u8 {
        let mean = |z: f64| {
            let a = libm::sqrt((1.0 - z * z).max(0.0)) * self.sun[0];
            let b = z * self.sun[1];
            if b >= a {
                b
            } else if b <= -a {
                0.0
            } else {
                let t = -b / a;
                (a * libm::sqrt(1.0 - t * t) + b * libm::acos(t)) / std::f64::consts::PI
            }
        };
        (128.0 + 510.0 * (mean(normal_z) - mean(up_z)))
            .round()
            .clamp(0.0, 255.0) as u8
    }

    fn surface(
        &self,
        planet: &Planet,
        direction: [f64; 3],
        fields: &super::SurfaceFields,
    ) -> SurfaceRecord {
        let place = lattice::place(direction, planet.body.radius_m);
        let sea_mm = planet.body.sea_mm;
        let z = f64::from(fields.normal_q15[2]) / 32767.0;
        let patch = (19 * self.patches[0].sample_at::<PATCH_SMALL>(place)
            + 42 * self.patches[1].sample_at::<PATCH_LARGE>(place))
            >> 22;
        record(
            fields,
            PaintInput {
                sea_mm,
                rain: planet.rain(place),
                temperature_centi: climate::temperature(
                    climate::latitude(place),
                    i64::from(fields.heights_mm[2]) - i64::from(sea_mm),
                ),
                sun_side: self.sun_side(direction[2], z),
                patch: patch as i8,
            },
        )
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
                            painter.surface(self, a.direction(), fields)
                        })
                })
                .collect(),
        )
    }

    /// Sample the fixed-detail surface at one lattice address.
    pub fn paint_post(&self, at: PostAddr, painter: &Painter) -> Option<PaintTexel> {
        let (body, face, level, i, j) = at.parts();
        if body != self.body.id || face >= 6 || level > self.k || i > 1 << level || j > 1 << level {
            return None;
        }
        Some(self.paint_at(at, painter, self.slope_arc()))
    }

    fn paint_at(&self, at: PostAddr, painter: &Painter, arc: (f64, f64)) -> PaintTexel {
        let direction = at.direction();
        let fields = self.surface_at(at, direction, arc);
        PaintTexel {
            record: painter.surface(self, direction, &fields),
            normal_q15: fields.normal_q15,
            height_mm: fields.heights_mm[2],
            rock_tint: rock_tint(fields.landscape),
        }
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
                                self.paint_at(at, painter, arc)
                            });
                            average(samples)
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
    let [_, scree, rock, sand, cover, litter, moisture, warmth] =
        std::array::from_fn(|i| (bytes.iter().map(|p| u16::from(p[i])).sum::<u16>() / 4) as u8);
    let soil = 255 - scree - rock - sand;
    let normal = std::array::from_fn(|i| {
        samples
            .iter()
            .map(|p| f64::from(p.normal_q15[i]))
            .sum::<f64>()
    });
    PaintTexel {
        record: SurfaceRecord {
            layers: [soil, scree, rock, sand],
            cover,
            litter,
            moisture,
            warmth,
        },
        normal_q15: super::tile::unit_q15(normal),
        height_mm: (samples.iter().map(|p| i64::from(p.height_mm)).sum::<i64>() / 4) as i32,
        rock_tint: (samples.iter().map(|p| i16::from(p.rock_tint)).sum::<i16>() / 4) as i8,
    }
}

const PALETTE_JSON: &str = include_str!("../../../viewer/scripts/planet_palette.json");

/// BLAKE3 digest of the shared planet colour table (`viewer/scripts/planet_palette.json`).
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
        let orbit = base * 0.33
            + (palette.orbit_dry[i] + (palette.orbit_wet[i] - palette.orbit_dry[i]) * wet) * 0.67;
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
