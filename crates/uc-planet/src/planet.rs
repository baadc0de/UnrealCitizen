//! Body dimensions, post evaluation and the cross-platform witness.
use std::sync::Arc;

use crate::{
    BakeError, Node, PatchFrame, Pieces, PostAddr, Progress, Surface, climate,
    r#gen::v1::{CachedGround, Ground},
    hash::mix,
    ice, lattice,
    progress::NoProgress,
};

#[path = "paint.rs"]
pub mod paint;
#[path = "tile.rs"]
mod tile;
pub use tile::{SurfaceFields, TILE_SIDE, Tile};

/// Version of the ground shape (WP-W9 §5.1). Surface paint and cache layout have their own versions.
pub const GENERATOR_VERSION: u32 = 5;
pub(crate) const CORPUS_RADIUS_M: u32 = 10_000;
/// The corpus body's seed (WP-W9 §5.1 "A test door"): what `Planet::test_body()` bakes.
pub const CORPUS_SEED: u64 = 0x7C3A_91E5_0000_0001;
const FULL_RELIEF_Q16: u32 = 1 << 16;
pub(crate) const REFERENCE_DETAIL: u8 = 21;
const CHUNK_SHIFT: u8 = 4;
const CHUNK_SIDE: usize = 1 << CHUNK_SHIFT;
const PATCH_LEVEL: u8 = 9;
/// Maximum magnitude of a patch-local coordinate in millimetres.
const FRAME_LIMIT_MM: f64 = (1 << 23) as f64;
/// Millimetres omitted at each nominal detail, indexed from finest to coarsest.
/// The margins allow for fitted shores, widened strata and coarser sheet mips.
pub(crate) const LEFT_OUT_MM: [i64; 12] = [
    0, 16_000, 20_000, 32_000, 47_000, 52_000, 101_000, 115_000, 170_000, 180_000, 180_000, 180_000,
];
pub(crate) const MAP_ONLY_LEFT_OUT_MM: i64 = 2_000_000;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Body {
    pub id: u8,
    pub radius_m: u32,
    pub sea_mm: i32,
    pub relief_q16: u32,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Post {
    /// Height above the reference sphere, in millimetres.
    pub height_mm: i32,
    pub surface: Surface,
}

/// A water surface above the reference sphere, in millimetres.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum WaterLevel {
    Sea(i32),
    Lake(i32),
    Marsh(i32),
}

impl WaterLevel {
    pub fn level_mm(self) -> i32 {
        match self {
            Self::Sea(level) | Self::Lake(level) | Self::Marsh(level) => level,
        }
    }
}

/// Climate and river information at body-map resolution.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct ClimateSample {
    /// Map height above the reference sphere, in millimetres.
    pub height_mm: i32,
    /// Rain in sixteenths of a millimetre per day.
    pub rain: u8,
    /// Temperature in centidegrees Celsius.
    pub temperature: i16,
    /// Zero off river cells, otherwise the river's flow class.
    pub river: u8,
}

#[derive(Debug, Eq, PartialEq)]
pub struct Chunk {
    pub frame: PatchFrame,
    pub node: Node,
    pub triangles: Vec<[[i32; 3]; 3]>,
    pub z: (i32, i32),
}

pub struct Planet {
    seed: u64,
    body: Body,
    k: u8,
    ice: ice::Ice,
    ground: Ground,
}

impl Planet {
    /// Lattice level `k` for a body of radius `radius_m` metres.
    pub fn lattice_level(radius_m: u32) -> u8 {
        lattice_level(radius_m)
    }

    /// Total weighted progress units reported while baking a body of radius `radius_m`.
    pub fn bake_steps(radius_m: u32) -> u32 {
        Ground::bake_steps(lattice_level(radius_m))
    }

    /// Make the maps for all six faces and fit the pieces to them.
    pub fn new(seed: u64, body: Body, pieces: Arc<Pieces>, threads: usize) -> Result<Self, String> {
        match Self::new_with_progress(seed, body, pieces, threads, &NoProgress) {
            Ok(planet) => Ok(planet),
            Err(BakeError::Invalid(msg)) => Err(msg),
            Err(BakeError::Cancelled) => unreachable!("NoProgress never cancels"),
        }
    }

    /// Like [`Planet::new`], reporting progress and stopping within a step when cancelled.
    pub fn new_with_progress(
        seed: u64,
        body: Body,
        pieces: Arc<Pieces>,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<Self, BakeError> {
        if !(100_000..=1_300_000).contains(&body.radius_m) || body.relief_q16 > FULL_RELIEF_Q16 {
            return Err(BakeError::Invalid(
                "planet needs radius_m in 100000..=1300000 and relief_q16 at most 65536".into(),
            ));
        }
        if threads == 0 {
            return Err(BakeError::Invalid(
                "planet needs at least one thread".into(),
            ));
        }
        Self::build(seed, body, pieces, threads, progress)
    }

    fn build(
        seed: u64,
        body: Body,
        pieces: Arc<Pieces>,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<Self, BakeError> {
        let k = lattice_level(body.radius_m);
        Ok(Self {
            seed,
            body,
            k,
            ice: ice::Ice::new(seed, body.radius_m, k),
            ground: Ground::build_with_progress(seed, body, k, pieces, threads, progress)?,
        })
    }

    pub(crate) fn from_cached(
        seed: u64,
        body: Body,
        k: u8,
        pieces: Arc<Pieces>,
        cached: CachedGround,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<Self, BakeError> {
        Ok(Self {
            seed,
            body,
            k,
            ice: ice::Ice::new(seed, body.radius_m, k),
            ground: Ground::from_cached(seed, body, k, pieces, cached, threads, progress)?,
        })
    }

    pub fn seed(&self) -> u64 {
        self.seed
    }

    pub fn body(&self) -> Body {
        self.body
    }

    pub fn k(&self) -> u8 {
        self.k
    }

    pub(crate) fn pieces(&self) -> &Arc<Pieces> {
        self.ground.pieces()
    }

    pub(crate) fn ground(&self) -> &Ground {
        &self.ground
    }

    /// Digest of the height, strength and river texels, their ghosts, and the rain grid.
    pub fn map_digest(&self) -> [u8; 32] {
        self.ground.map_digest()
    }

    /// Digest of the stored rock, sediment and coast distance cells, in face order.
    pub fn land_map_digest(&self) -> [u8; 32] {
        *blake3::hash(self.ground.land_map()).as_bytes()
    }

    /// Strength of the map texel at the shifted post position, in Q6.
    pub fn map_amplitude(&self, a: PostAddr) -> u8 {
        assert_eq!(a.parts().0, self.body.id);
        self.ground.map_amplitude(a.place(self.body.radius_m))
    }

    /// Mean rain in sixteenths of a millimetre per day at a body-frame place.
    pub fn rain(&self, place: [i64; 3]) -> u8 {
        self.ground.climate_texel(place).1
    }

    /// Temperature in centidegrees Celsius at a body-frame place.
    pub fn temperature(&self, place: [i64; 3]) -> i16 {
        self.climate_sample(place).temperature
    }

    /// Sample the body maps at a position in units of 2^-10 metres.
    pub fn climate_sample(&self, place: [i64; 3]) -> ClimateSample {
        let (h, rain, river) = self.ground.climate_texel(place);
        let height_mm = self.scale_height(h.into());
        let temperature = climate::temperature(
            climate::latitude(place),
            i64::from(height_mm) - i64::from(self.body.sea_mm),
        );
        ClimateSample {
            height_mm,
            rain,
            temperature,
            river,
        }
    }

    /// Height above the reference sphere at a body-frame direction, at the body's finest detail — the same bits as
    /// `post` at detail k (WP-W9 §5.2: `planet_height`, the camera's floor and the 1 cm gate).
    pub fn height_at(&self, direction: [f64; 3]) -> i32 {
        let place = lattice::place(direction, self.body.radius_m);
        self.height(place, self.k)
    }

    /// Water above the ground at a body-frame direction.
    pub fn water_at(&self, direction: [f64; 3]) -> Option<WaterLevel> {
        self.height_and_water_at(direction).1
    }

    /// Sample the ground and its water surface at the finest detail.
    pub fn height_and_water_at(&self, direction: [f64; 3]) -> (i32, Option<WaterLevel>) {
        let place = lattice::place(direction, self.body.radius_m);
        let (height, lake, marsh) = self.ground.water_post(place, REFERENCE_DETAIL);
        let [lake, marsh] =
            [lake, marsh].map(|level| level.map(|h| self.scale_height(i64::from(h))));
        let height = self.frozen_surface::<false>(place, height, 0).0;
        (height, self.standing_water(height, lake, marsh))
    }

    fn standing_water(
        &self,
        height: i32,
        lake: Option<i32>,
        marsh: Option<i32>,
    ) -> Option<WaterLevel> {
        if let Some(level) = lake.filter(|&level| height < level) {
            Some(WaterLevel::Lake(level))
        } else if height < self.body.sea_mm {
            Some(WaterLevel::Sea(self.body.sea_mm))
        } else {
            marsh.filter(|&level| height < level).map(WaterLevel::Marsh)
        }
    }

    /// Shift the post's sphere position and evaluate on the face that contains it.
    pub fn post(&self, a: PostAddr, detail: u8) -> Post {
        let (body, face, level, i, j) = a.parts();
        assert!(body == self.body.id && face < 6 && level <= self.k && detail <= self.k);
        assert!(i <= 1 << level && j <= 1 << level);
        let (height_mm, surface) = self.post_at::<true>(a.place(self.body.radius_m), detail);
        Post { height_mm, surface }
    }

    fn height(&self, place: [i64; 3], detail: u8) -> i32 {
        self.post_at::<false>(place, detail).0
    }

    fn post_at<const SNOW: bool>(&self, place: [i64; 3], detail: u8) -> (i32, Surface) {
        // Piece and map levels are relative to the texel grid.
        let h = self.ground.post(place, detail + REFERENCE_DETAIL - self.k);
        self.frozen_surface::<SNOW>(place, h, self.k - detail)
    }

    fn frozen_surface<const SNOW: bool>(
        &self,
        place: [i64; 3],
        h: i64,
        coarser_by: u8,
    ) -> (i32, Surface) {
        let height = self.scale_height(h);
        self.ice
            .surface::<SNOW, false>(
                place,
                self.body.radius_m,
                height,
                self.body.sea_mm,
                height,
                coarser_by,
            )
            .0
    }

    fn scale_height(&self, h: i64) -> i32 {
        if self.body.relief_q16 == FULL_RELIEF_Q16 && self.body.sea_mm == 0 {
            h as i32
        } else {
            (i64::from(self.body.sea_mm) + ((h * i64::from(self.body.relief_q16)) >> 16))
                .clamp(i64::from(i32::MIN), i64::from(i32::MAX)) as i32
        }
    }

    /// Sample a 16 by 16 cell patch in the supplied frame.
    pub fn chunk(&self, frame: PatchFrame, node: Node) -> Option<Chunk> {
        self.chunk_with_limit(frame, node, FRAME_LIMIT_MM)
    }

    fn chunk_with_limit(&self, frame: PatchFrame, node: Node, limit: f64) -> Option<Chunk> {
        let (body, face, level, ci, cj) = node.parts();
        let frame_body = ((frame.0 >> 23) & 255) as u8;
        let frame_face = (frame.0 >> 20) & 7;
        if body != self.body.id
            || frame_body != body
            || frame.0 >> 31 == 0
            || frame_face >= 6
            || face >= 6
            || level != self.k - CHUNK_SHIFT
            || ci >= 1 << level
            || cj >= 1 << level
        {
            return None;
        }
        let [x, y, z, origin] = frame.axes(self.body.radius_m);
        let lines = |cell| {
            let first = i64::from(cell) << CHUNK_SHIFT;
            std::array::from_fn::<_, { CHUNK_SIDE + 1 }, _>(|a| {
                lattice::coord(first + a as i64, 1 << self.k)
            })
        };
        let (u, v) = (lines(ci), lines(cj));
        let mut points = [[[0; 3]; CHUNK_SIDE + 1]; CHUNK_SIDE + 1];
        let mut height = (i32::MAX, i32::MIN);
        for (row, t) in points.iter_mut().zip(v) {
            for (p, s) in row.iter_mut().zip(u) {
                let d = lattice::direction_uv(face, s, t);
                let radius = i64::from(self.body.radius_m) * 1000
                    + i64::from(self.height(lattice::place(d, self.body.radius_m), self.k));
                let offset = std::array::from_fn(|axis| d[axis] * radius as f64 - origin[axis]);
                let local = [x, y, z].map(|axis| libm::round(lattice::dot(offset, axis)));
                if local.iter().any(|value| value.abs() > limit) {
                    return None;
                }
                *p = local.map(|value| value as i32);
                height = (height.0.min(p[2]), height.1.max(p[2]));
            }
        }
        let mut triangles = Vec::with_capacity(CHUNK_SIDE * CHUNK_SIDE * 2);
        for j in 0..CHUNK_SIDE {
            for i in 0..CHUNK_SIDE {
                let (a, b) = (points[j][i], points[j][i + 1]);
                let (c, d) = (points[j + 1][i + 1], points[j + 1][i]);
                triangles.extend([[a, b, c], [a, c, d]]);
            }
        }
        Some(Chunk {
            frame,
            node,
            triangles,
            z: height,
        })
    }

    pub fn left_out_mm(&self, detail: u8) -> i32 {
        assert!(detail <= self.k);
        let unscaled = LEFT_OUT_MM
            .get(usize::from(self.k - detail))
            .copied()
            .unwrap_or(MAP_ONLY_LEFT_OUT_MM);
        let ordinary = ((unscaled * i64::from(self.body.relief_q16) + 65_535) >> 16) as i32;
        ordinary
            + if detail == self.k || self.body.relief_q16 == 0 {
                0
            } else {
                ice::MAX_ICE_MM
            }
    }

    /// Enclose the heights at all details throughout the cell.
    pub fn bound(&self, node: Node) -> (i32, i32) {
        let (body, face, level, i, j) = node.parts();
        assert!(body == self.body.id && face < 6 && level <= self.k);
        assert!(i < 1 << level && j < 1 << level);
        let (lo, hi, polar) = self.ground.bound(node, self.body.radius_m);
        let scale = |h: i64| {
            if self.body.relief_q16 == FULL_RELIEF_Q16 && self.body.sea_mm == 0 {
                h.clamp(i64::from(i32::MIN), i64::from(i32::MAX)) as i32
            } else {
                self.scale_height(h)
            }
        };
        let (lo, mut hi) = (scale(lo), scale(hi));
        if polar && lo < self.body.sea_mm {
            hi = hi.max(self.body.sea_mm.saturating_add(ice::MAX_ICE_MM));
        }
        (lo, hi)
    }

    /// The small corpus body with its two embedded pieces, for integration tests.
    pub fn test_body() -> Self {
        Self::corpus(CORPUS_SEED)
    }

    /// The corpus door (WP-W9 §5.1 "A test door"): a body baked with the embedded sample pieces, free of `new`'s
    /// production bounds — the 10 km corpus body, or another small one a test names (a second, to cancel between
    /// bodies through the C interface).
    pub fn corpus_body(seed: u64, body: Body, threads: usize) -> Self {
        Self::corpus_body_with_progress(seed, body, threads, &NoProgress)
            .expect("uncancellable corpus body")
    }

    /// Like [`Planet::corpus_body`], reporting progress and stopping within a step when cancelled.
    pub fn corpus_body_with_progress(
        seed: u64,
        body: Body,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<Self, BakeError> {
        if threads == 0 {
            return Err(BakeError::Invalid(
                "planet needs at least one thread".into(),
            ));
        }
        Self::build(seed, body, Arc::new(Pieces::sample()), threads, progress)
    }

    fn corpus(seed: u64) -> Self {
        Self::corpus_body(
            seed,
            Body {
                id: 0,
                radius_m: CORPUS_RADIUS_M,
                sea_mm: 0,
                relief_q16: FULL_RELIEF_Q16,
            },
            1,
        )
    }

    fn probe_header(&self, label: u8) -> blake3::Hasher {
        let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen planet probe v1");
        let body = self.body;
        hash.update(&self.seed.to_le_bytes());
        hash.update(&[label]);
        hash.update(&body.radius_m.to_le_bytes());
        hash.update(&body.sea_mm.to_le_bytes());
        hash.update(&body.relief_q16.to_le_bytes());
        hash.update(&[self.k]);
        hash
    }

    fn hash_posts(&self, hash: &mut blake3::Hasher) {
        let n = 1 << self.k;
        let mut post = |face, i, j| {
            let a = PostAddr::new(self.body.id, face, self.k, i, j);
            for detail in [self.k, self.k - 6] {
                let post = self.post(a, detail);
                hash.update(&post.height_mm.to_le_bytes());
                hash.update(&[post.surface as u8]);
            }
        };
        for face in 0..6 {
            for q in 0..1024 {
                let z = mix(((u64::from(face) << 32) | q) + 1);
                let (mut i, mut j) = indexes(z, n + 1);
                match q % 16 {
                    0 => i = 0,
                    4 => i = n,
                    8 => j = 0,
                    12 => j = n,
                    _ => {}
                }
                post(face, i, j);
            }
        }
        for face in 0..2 {
            for (i, j) in [(0, 0), (n, 0), (0, n), (n, n)] {
                post(face, i, j);
            }
        }
    }

    /// Hash the body, witness posts and chunks in their specified order.
    pub fn probe_hash(&self) -> [u8; 32] {
        let mut hash = self.probe_header(self.body.id);
        self.hash_posts(&mut hash);
        let level = self.k - CHUNK_SHIFT;
        let side = 1 << level;
        for face in 0..6 {
            for q in 0..4 {
                let z = mix(((1 << 41) | (u64::from(face) << 32) | q) + 1);
                let (i, j) = indexes(z, side);
                let node = Node::new(self.body.id, face, level, i, j);
                let frame = PatchFrame::new(
                    self.body.id,
                    face,
                    1,
                    i >> (level - PATCH_LEVEL),
                    j >> (level - PATCH_LEVEL),
                );
                let chunk = self
                    .chunk_with_limit(frame, node, f64::INFINITY)
                    .expect("probe addresses use their own body and patch");
                for value in chunk.triangles.into_iter().flatten().flatten() {
                    hash.update(&value.to_le_bytes());
                }
            }
        }
        *hash.finalize().as_bytes()
    }
}

#[cfg(test)]
mod pin {
    //! Large-body witness made with the crate's piece library.
    use super::*;

    #[test]
    #[ignore = "builds a 1,000 km body and requires UC_PLANET_PIECES"]
    fn library_posts() {
        let folder = std::env::var_os("UC_PLANET_PIECES")
            .expect("set UC_PLANET_PIECES to the library folder");
        let pieces = Pieces::open(std::path::Path::new(&folder)).expect("open the pinned library");
        let planet = Planet::new(
            1,
            Body {
                id: 0,
                radius_m: 1_000_000,
                sea_mm: 0,
                relief_q16: FULL_RELIEF_Q16,
            },
            Arc::new(pieces),
            8,
        )
        .unwrap();
        // The post-only fixture uses its original label.
        let mut hash = planet.probe_header(1);
        planet.hash_posts(&mut hash);
        let posts = hash.finalize();
        assert_eq!(
            posts.to_hex().as_str(),
            "c50629e166c5d7e75dc460f33ebf844a3ba1827420477fe5f5aff4990dff828b"
        );
    }
}

fn lattice_level(radius_m: u32) -> u8 {
    (12..)
        .find(|&k| 1_570_797 * i64::from(radius_m) <= 1_000_000i64 << k)
        .unwrap()
}

fn indexes(z: u64, side: u32) -> (u32, u32) {
    let side = u64::from(side);
    ((z % side) as u32, ((z >> 32) % side) as u32)
}

fn lattice_hash() -> blake3::Hash {
    let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen planet lattice v1");
    let radius_m = 1_000_000;
    let k = lattice_level(radius_m);
    let n = 1 << k;
    for q in 0..1_000_000 {
        let z = mix(q + 1);
        let (mut i, j) = indexes(z, n + 1);
        if q % 8 == 0 {
            i = (z >> 63) as u32 * n;
        }
        let d = PostAddr::new(3, (q % 6) as u8, k, i, j).direction();
        for value in d {
            hash.update(&value.to_bits().to_le_bytes());
        }
        for p in lattice::place(d, radius_m) {
            hash.update(&p.to_le_bytes());
        }
    }
    for q in 0..1000 {
        let z = mix(((1 << 42) | q) + 1);
        let (i, j) = indexes(z, 512);
        let frame = PatchFrame::new(3, (q % 6) as u8, (z >> 62) as u8, i, j);
        for value in frame.axes(radius_m).into_iter().flatten() {
            hash.update(&value.to_bits().to_le_bytes());
        }
    }
    hash.finalize()
}

pub fn witness() -> String {
    let planet = Planet::corpus(CORPUS_SEED);
    format!(
        "planet lattice={} probe={}",
        lattice_hash(),
        blake3::Hash::from_bytes(planet.probe_hash())
    )
}

#[cfg(test)]
#[path = "ground_tests.rs"]
mod ground;
