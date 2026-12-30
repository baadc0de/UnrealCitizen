//! The ground between its posts: tiles of 64 x 64 cells of any lattice level, made when somebody looks at them.
//! A place is read at the level whose posts suit the asked spacing, blended with the next coarser one.
use std::{
    collections::HashMap,
    sync::{Arc, Mutex, OnceLock},
};

use crate::{
    BODY, K,
    maths::{CELL, SEA, V3, nearest, to_face, walk},
};
use uc_planet::{Planet, PostAddr};

const CELLS: usize = 64;
const SIDE: usize = CELLS + 1;
const COARSEST: u8 = 6;
const SLOTS: usize = 1024;

struct Tile {
    ground: Box<[f32]>,
}

type Slot = Arc<OnceLock<Tile>>;

pub struct Field<'a> {
    planet: &'a Planet,
    shards: Vec<Mutex<HashMap<u64, Slot>>>,
}

/// Heights in metres above the reference sphere. `top` is what one sees: the ground, or the water over it.
#[derive(Clone, Copy)]
pub struct Surface {
    pub ground: f64,
    pub top: f64,
}

impl Surface {
    pub fn wet(self) -> bool {
        self.top > self.ground
    }
}

impl<'a> Field<'a> {
    pub fn new(planet: &'a Planet) -> Self {
        Self {
            planet,
            shards: (0..256).map(|_| Mutex::default()).collect(),
        }
    }

    /// The nearest post itself, at the requested spacing.
    pub fn probe(&self, d: V3, spacing_m: f64) -> f64 {
        let level = level_of(spacing_m).round() as u8;
        f64::from(self.planet.post(nearest(d, level), level).height_mm) * 0.001
    }

    fn make(&self, key: u64) -> Tile {
        let (face, level, ti, tj) = unpack(key);
        let shift = K - level;
        let ground = (0..SIDE * SIDE)
            .map(|p| {
                let at = PostAddr::new(
                    BODY.id,
                    face,
                    K,
                    (ti * CELLS as u32 + (p % SIDE) as u32) << shift,
                    (tj * CELLS as u32 + (p / SIDE) as u32) << shift,
                );
                self.planet.post(at, level).height_mm as f32 * 0.001
            })
            .collect();
        Tile { ground }
    }
}

/// The (fractional) lattice level whose posts are `spacing_m` apart.
pub fn level_of(spacing_m: f64) -> f64 {
    (f64::from(K) - (spacing_m / CELL).log2()).clamp(f64::from(COARSEST), f64::from(K))
}

fn pack(face: u8, level: u8, ti: u32, tj: u32) -> u64 {
    u64::from(face) << 56 | u64::from(level) << 48 | u64::from(ti) << 24 | u64::from(tj)
}

fn unpack(key: u64) -> (u8, u8, u32, u32) {
    let index = |k: u64| (k & 0xFF_FFFF) as u32;
    (
        (key >> 56) as u8,
        (key >> 48) as u8,
        index(key >> 24),
        index(key),
    )
}

/// One thread's way into the field: it remembers the tiles that it used last.
pub struct Reader<'f, 'a> {
    field: &'f Field<'a>,
    slots: Vec<Option<(u64, Slot)>>,
}

struct Corners<'t> {
    tile: &'t Tile,
    first: usize,
    weights: [f64; 4],
}

impl Corners<'_> {
    const OFFSETS: [usize; 4] = [0, 1, SIDE, SIDE + 1];

    fn surface(&self) -> Surface {
        let mut ground = 0.0;
        for (offset, w) in Self::OFFSETS.into_iter().zip(self.weights) {
            ground += w * f64::from(self.tile.ground[self.first + offset]);
        }
        Surface {
            ground,
            top: ground.max(SEA),
        }
    }
}

impl<'f, 'a> Reader<'f, 'a> {
    pub fn new(field: &'f Field<'a>) -> Self {
        Self {
            field,
            slots: vec![None; SLOTS],
        }
    }

    fn corners(&mut self, face: u8, x: f64, y: f64, level: u8) -> Corners<'_> {
        let step = 1.0 / f64::from(1u32 << (K - level));
        let last = (1u32 << level) - 1;
        let (x, y) = (x * step, y * step);
        let (i, j) = ((x as u32).min(last), (y as u32).min(last));
        let (fx, fy) = (x - f64::from(i), y - f64::from(j));
        let key = pack(face, level, i / CELLS as u32, j / CELLS as u32);
        let slot = &mut self.slots[(key.wrapping_mul(0x9E37_79B9_7F4A_7C15) >> 54) as usize];
        if slot.as_ref().is_none_or(|(k, _)| *k != key) {
            let shard =
                &self.field.shards[(key.wrapping_mul(0xBF58_476D_1CE4_E5B9) >> 56) as usize];
            let entry = shard.lock().unwrap().entry(key).or_default().clone();
            entry.get_or_init(|| self.field.make(key));
            *slot = Some((key, entry));
        }
        let tile = slot.as_ref().and_then(|(_, entry)| entry.get()).unwrap();
        Corners {
            tile,
            first: (j as usize % CELLS) * SIDE + i as usize % CELLS,
            weights: [
                (1.0 - fx) * (1.0 - fy),
                fx * (1.0 - fy),
                (1.0 - fx) * fy,
                fx * fy,
            ],
        }
    }

    pub fn surface(&mut self, d: V3, spacing_m: f64) -> Surface {
        let level = level_of(spacing_m);
        let (face, x, y) = to_face(d);
        let fine = level.ceil() as u8;
        let coarse = f64::from(fine) - level;
        let a = self.corners(face, x, y, fine).surface();
        if coarse < 1e-3 {
            return a;
        }
        let b = self.corners(face, x, y, fine - 1).surface();
        Surface {
            ground: a.ground + (b.ground - a.ground) * coarse,
            top: a.top + (b.top - a.top) * coarse,
        }
    }
}

impl Reader<'_, '_> {
    /// The rise of the ground per metre along two horizontal directions.
    pub fn slopes(&mut self, up: V3, along: [V3; 2], spacing_m: f64) -> [f64; 2] {
        along.map(|a| {
            let ahead = self.surface(walk(up, a, spacing_m), spacing_m).ground;
            let behind = self.surface(walk(up, a, -spacing_m), spacing_m).ground;
            (ahead - behind) / (2.0 * spacing_m)
        })
    }
}
