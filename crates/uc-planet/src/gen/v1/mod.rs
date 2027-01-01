//! Ground from eroded maps, fitted pieces and continuous river beds.
mod bound;
mod maps;
mod marsh;
mod parallel;
mod relief;
mod rivers;
mod root;
mod shore;
mod surface;
use crate::{
    BakeError, Body, Pieces, Progress,
    climate::RAIN_TILE,
    hash::{body_seed, mix, stream},
    lattice,
    noise::{self, Noise},
    pieces::{NODES, SHEET},
    planet::REFERENCE_DETAIL,
    progress::{check, slice_weight, tick},
};
use arrayvec::ArrayVec;
pub(crate) use parallel::parallel_try;
use rivers::{Laws, Spot};
use std::sync::Arc;

/// Finest post intervals per map texel, as a power of two.
pub(crate) const TEXEL_SHIFT: u8 = 10;
/// Texel intervals between adjacent large piece centres.
pub(crate) const PIECE_SPACING: usize = 4;
/// The small pieces are one eighth as wide and high.
const SMALL_SCALE_SHIFT: u32 = 3;
/// Width of a piece in Q16 sheet posts.
const PIECE_WIDTH: i64 = 144 << 16;
/// Half width of a piece in Q16 sheet posts.
const PIECE_HALF: i64 = PIECE_WIDTH / 2;
/// Side length cap of the piece-metric LUT (64x64 = 32 KB fits in L1 cache).
const PIECE_METRIC_MAX_SIDE: usize = 64;
const PIECE_METRIC_LEN: usize = PIECE_METRIC_MAX_SIDE * PIECE_METRIC_MAX_SIDE;
/// Fixed-point shift for piece tangent-plane metric matrices.
const PIECE_METRIC_SHIFT: u32 = 14;
/// Scale `s` in `M = G^(1/2) / s`: 1.06 keeps `72 * |M|_inf <= 78.65 < 80` sheet posts
/// everywhere on the face, staying strictly inside the sheet and `reaches()` padding.
const PIECE_METRIC_SCALE: f64 = 1.06;
/// Piece strength in Q6 at the gentle end of the map's slope law.
const GENTLE_STRENGTH_Q6: i64 = 16;
/// The high point of a piece has half its height at this many millimetres.
const CREST_HALF_MM: i64 = 600_000;
/// A small piece's high point has half its height at this many millimetres.
const SMALL_CREST_HALF_MM: i64 = 30_000;
/// Slope in Q10 at which small pieces have full strength.
const SMALL_FULL_SLOPE_Q10: i64 = 600;
/// Low and high limits in Q8 on the map amplitude used as the small-piece floor.
const SMALL_SLOPE_FLOOR_Q8: [i64; 2] = [48, 160];
/// Additional small-piece strength on steep walls, as a fraction in Q8.
const WALL_RIBS_Q8: i64 = 200;
/// Relief fades near water until the bed allows this many millimetres above it.
const SMALL_RIVER_FADE_MM: i64 = 12_000;
/// Fraction of the height over nearby lows that a hollow can use, Q8.
const HOLLOW_ROOM_Q8: i64 = 48;
/// Additional depth allowed in a hollow, in millimetres.
const HOLLOW_ROOM_MM: i64 = 10_000;
/// Amplitude of the two broad reading shifts, in thousandths of their nominal reach.
const MAP_SHIFT_PER_MILLE: i64 = 600;
/// Fine reading shift amplitude, in metres at the noise's maximum.
const CHANNEL_SHIFT_M: i64 = 120;
const CHANNEL_SHIFT: u32 = 19;
const INLET_SHIFT_M: i64 = 220;
const INLET_SHIFT: u32 = 20;
/// Flow in texels at which the surface reader builds beds.
const BED_FLOW_TEXELS: u32 = 3;
/// Flow in texels at the low end of the relief's height-above-river law.
const RIVER_FLOOR_FLOW_TEXELS: u32 = 24;
/// The minimum offset from a small brook before its floor is fully flattened, in mm.
const BROOK_HEIGHT_MM: i32 = 45_000;
/// Distance above or below sea level where relief returns to full strength, in mm.
const SHORE_FADE_MM: i64 = 30_000;
/// Each position in a four-by-four patch selects one of four ordered groups of pieces.
const CHOICE_GROUP_MASK: u64 = 3;
pub(crate) const NONE: u32 = u32::MAX;
pub(crate) const LAKE: u8 = 0x40;
pub(crate) const STARTS: usize = NODES - 6;
/// Low-amplitude roughness beneath the eroded pieces, at a wavelength of 32 m.
const ROUGHNESS_MM: i64 = 1_300;
const Q: i64 = 1 << 16;

#[derive(Clone, Copy, Default)]
#[repr(C)]
pub(crate) struct Texel {
    pub(crate) h: i32,
    /// Height over the river that the texel drains to: 0..=255 for 0 .. 60 m and more.
    pub(crate) over: u8,
    /// The law's strength, 64 = 1.
    pub(crate) amp: u8,
    /// Eighths of a power of two of the texels drained.
    pub(crate) water: u8,
    /// Bits 0..=3: river direction, 4 and 5: diagonal cuts, 6: lakebed.
    pub(crate) link: u8,
}

impl Texel {
    fn lake_level(self) -> Option<i64> {
        (self.link & LAKE != 0).then(|| {
            // A lakebed has no river room or eroded pieces of its own.
            i64::from(self.h) + i64::from(u16::from_le_bytes([self.over, self.amp]))
        })
    }

    fn river_room(self) -> u8 {
        if self.link & LAKE == 0 { self.over } else { 0 }
    }

    fn amplitude(self) -> u8 {
        if self.link & LAKE == 0 { self.amp } else { 4 }
    }
}

#[derive(Clone, Copy)]
struct LakeAt {
    level: i64,
    weight: i64,
}

#[inline]
fn lake_at(near: [Texel; 4], x: i64, y: i64) -> Option<LakeAt> {
    let (a, b) = (corner(x), corner(y));
    let weights = [(Q - a) * (Q - b), a * (Q - b), (Q - a) * b, a * b];
    let levels = near.map(Texel::lake_level);
    let (weight, level) = levels
        .into_iter()
        .enumerate()
        .filter_map(|(c, level)| {
            let level = level?;
            if levels[..c].contains(&Some(level)) {
                return None;
            }
            let (mut support, mut blocked, mut competing, mut mask) = (0, 0, 0, 0u8);
            for (i, weight) in weights.into_iter().enumerate() {
                match levels[i] {
                    Some(other) if other == level => {
                        support += weight;
                        mask |= 1 << i;
                    }
                    Some(_) => competing += weight,
                    None if i64::from(near[i].h) < level => blocked += weight,
                    None => {}
                }
            }
            // A diagonal pair has two shores even when its water stages coincide.
            let other = match mask {
                0b1001 => weights[0].min(weights[3]),
                0b0110 => weights[1].min(weights[2]),
                _ => 0,
            };
            support -= other;
            competing += other;
            Some((
                support - blocked - competing - competing.min(support) / 5,
                level,
            ))
        })
        .max()?;
    let weight = weight >> 16;
    (weight > 0).then_some(LakeAt { level, weight })
}

#[derive(Clone, Copy, Default, Debug)]
struct FaceEdge {
    face: u8,
    side: u8,
    flip: bool,
}

struct PieceCandidates {
    ids: Vec<u32>,
    kind: Vec<u8>,
    keys: Vec<i16>,
}

#[derive(Clone, Copy, Default)]
pub(super) struct PieceHit {
    li: i64,
    lj: i64,
    weight: i64,
    piece: u32,
    /// Across-edge slant in Q16 when `edge_side < 4`.
    edge_slant: i32,
    metric: u16,
    /// 0..=3 for a piece gathered across side `edge_side` of face `f`; 4 for an interior piece.
    edge_side: u8,
}

struct SheetSample {
    rows: [[i16; 4]; 4],
    weight: i64,
    fx: i32,
    fy: i32,
    edge_slant: i32,
    metric: [i16; 3],
    hop: FaceEdge,
    turn: u8,
    edge_side: u8,
}

pub(crate) struct Ground {
    seed: u64,
    /// Number of texel intervals along a face.
    texels: usize,
    /// Row width including the ghost ring.
    stride: usize,
    /// Length in metres of two face-centre texels (`pi * R / texels`) for the spherical slope law.
    slope_run_m: i64,
    finest_post_mm: i64,
    /// Side length of the symmetric piece-metric LUTs (`(texels / PIECE_SPACING).min(64)`).
    metric_side: usize,
    /// Right-shift from big-cell coordinates to piece-metric LUT index.
    big_metric_shift: u32,
    /// Orthonormal ground map `M = G^(1/2) / s` at cell centres, Q14 (`[m00, m01, m11, 0]`).
    piece_metric: Box<[[i16; 4]; PIECE_METRIC_LEN]>,
    /// Inverse map `M^-1 = s * G^(-1/2)` at cell centres, Q14 (`[im00, im01, im11, 0]`).
    piece_inv_metric: Box<[[i16; 4]; PIECE_METRIC_LEN]>,
    map: Vec<Texel>,
    rain: Vec<u8>,
    land: Vec<u8>,
    sand: Vec<u8>,
    wind_phase: relief::WindPhase,
    choice: Vec<u32>,
    /// Interior piece cells that neither a large nor a small stamp can reach.
    clear_of_pieces: Vec<bool>,
    pieces: Arc<Pieces>,
    hops: [[FaceEdge; 4]; 6],
    /// How far a face's line moves along the edge a texel beyond it, Q16, by the texel along the edge: the sine of twice the angle.
    slant: Vec<i64>,
    roughness: Noise,
    wobble: Noise,
    winds: [Noise; 2],
    field: [Noise; 2],
    /// The fall of the original ground under each start of each sheet (mm over the stamp, along x and y).
    lean: Vec<[i64; 2]>,
    /// The linear part of each of the 8 turns (where the unit steps along i and j go in the sheet).
    turns: [[i64; 4]; 8],
    /// The deepest and the highest relief under each start of each sheet, 0.1 m.
    reach: Vec<[i32; 2]>,
    /// Bounds of small pieces, which may use any start on the selected sheet.
    sheet_reach: Vec<[i32; 2]>,
    /// Two broad reading shifts, one field per axis at each scale.
    bends: [Noise; 6],
    channel_seed: u64,
    shore_noise: [Noise; 5],
    marsh_noise: [Noise; 5],
    lake_bank: Noise,
    lines: Vec<i64>,
    /// Rounded-up Q64 reciprocals of the widths between lattice lines.
    interval_reciprocals: Vec<u64>,
    guess: Vec<u16>,
    laws: Laws,
    /// The class of a river's fall at its texels (rivers::fall_of), the same on all faces that hold one.
    tilt: Vec<u8>,
}

/// The slope tapers to zero at a crest or a valley floor.
#[inline]
fn slope(a: i64, b: i64) -> i64 {
    let (ab, squares) = (a * b, a * a + b * b);
    if ab <= 0 {
        return 0;
    }
    let q = (ab << 16) / squares;
    ((a + b) * ((q * q * (3 * (Q / 2) - 2 * q)) >> 30)) >> 16
}

/// Through two texels with the falls `m1` and `m2` there; `d1` the step between them.
#[inline]
fn between(h: i64, d1: i64, m1: i64, m2: i64, t: i64) -> i64 {
    let (a, b) = (3 * d1 - 2 * m1 - m2, m1 + m2 - 2 * d1);
    h + (((((((b * t) >> 16) + a) * t) >> 16) + m1) * t >> 16)
}

/// This curve stays between the two texels adjacent to the post.
#[inline]
fn curve(h: [i64; 4], t: i64) -> i64 {
    let (d0, d1, d2) = (h[1] - h[0], h[2] - h[1], h[3] - h[2]);
    between(h[1], d1, slope(d0, d1), slope(d1, d2), t)
}

const COAST_FIT_LIMIT_MM: i64 = 440_000;

#[inline]
fn radial_fit(rows: &[[Texel; 4]; 4], x: i64, y: i64) -> (i64, i64, i64) {
    let distances = |t: i64| [t + Q, t, t - Q, t - 2 * Q].map(|d| d * d >> 16);
    let xs = distances(x);
    let ys = distances(y);
    let (mut weighted, mut sum, mut dry) = (0, 0, 0);
    for (row, dy) in rows.iter().zip(ys) {
        for (texel, dx) in row.iter().zip(xs) {
            let w = (4 * Q - dx - dy).max(0);
            let w = (((w * w) >> 18) * w) >> 18;
            weighted += i64::from(texel.h) * w;
            sum += w;
            dry += w * i64::from(texel.h > 0);
        }
    }
    (weighted / sum, dry, sum)
}

/// Radial cubic fit at the coast, with a fade where the face's ghosts change.
#[inline]
fn coastal_base(rows: &[[Texel; 4]; 4], x: i64, y: i64, height: i64, face_weight: i64) -> i64 {
    let shore = height.abs();
    if face_weight == 0 {
        return height;
    }
    let share = (noise::smooth16(COAST_FIT_LIMIT_MM - shore, 0, 215_000) * face_weight) >> 16;
    if share == 0 {
        return height;
    }
    let (smooth, dry, sum) = radial_fit(rows, x, y);
    let fitted = height + ((smooth - height) * share >> 16);
    // At a steep intertidal shoulder the fitted profile can leave a narrow
    // ridge at sea level. Wave cutting lowers this part of the shelf.
    let fitted = if (height - fitted) > 4000 && fitted.abs() < 18_000 {
        let cut = noise::smooth16(height - fitted, 4000, 16_000);
        let tidal = Q - noise::smooth16(fitted.abs(), 5000, 18_000);
        fitted - (((cut * tidal >> 16) * face_weight >> 16) * 12_500 >> 16)
    } else {
        fitted
    };
    // Outer control points can lift a detached sliver in a fully wet cell.
    // A soft ceiling follows the dry corners and agrees across cell edges.
    let margin = height.max(0) + height.min(0) / 4;
    if fitted <= margin - 512 {
        return fitted;
    }
    let connected = noise::smooth16(dry * Q / sum, Q / 6, Q / 2);
    let over = fitted - margin - (connected * 256_000 >> 16);
    let correction = if over >= 512 {
        over
    } else {
        let u = (over + 512).max(0);
        u * u / 2048
    };
    fitted - ((correction * share) >> 16)
}

/// 0 for no river, 1 for a brook of 24 texels drained .. 255 from 2,048 texels.
fn relief_river_size(a: u32, least: u32) -> u8 {
    if a < least {
        return 0;
    }
    let l = a.ilog2();
    let lg = 16 * l as i64 + ((u64::from(a) << 4) >> l) as i64 - 16;
    let from = {
        let l = least.ilog2();
        16 * l as i64 + ((u64::from(least) << 4) >> l) as i64 - 16
    };
    (1 + ((lg - from) * 254 / (176 - from)).clamp(0, 254)) as u8
}

/// 0 .. 65,280 (255 with 8 more places) to 0 .. 65,536, smooth at both ends; `k` times as fast.
#[inline]
fn smooth16(v: i64, k: i64) -> i64 {
    let t = (v * k).min(65_280) * 256 / 255;
    (t * t * (3 * Q - 2 * t)) >> 32
}

/// `v` between two bounds, with the corners rounded (over a quarter of the lower bound to both sides, an eighth of the upper) (a corner shows as a line on the ground).
#[inline]
fn held(v: i64, lo: i64, hi: i64) -> i64 {
    let (a, b) = (lo / 4, hi / 8);
    if v <= lo - a {
        lo
    } else if v < lo + a {
        lo + (v - lo + a) * (v - lo + a) / (4 * a)
    } else if v <= hi - b {
        v
    } else if v < hi + b {
        hi - (hi + b - v) * (hi + b - v) / (4 * b)
    } else {
        hi
    }
}

fn big_strength(amp: i64, variation: i64) -> i64 {
    (held(amp, GENTLE_STRENGTH_Q6 << 8, 64 << 8) * ((230 << 8) + variation * 78 / 256)) >> 14
}

fn fine_strength(variation: i64) -> i64 {
    ((225 << 8) + variation * 130 / 256).clamp(110 << 8, 330 << 8)
}

fn small_amp(amp: i64) -> i64 {
    amp.clamp(24 << 8, 96 << 8)
}

fn small_wall_strength(share: i64, wall: i64) -> i64 {
    share + ((wall * WALL_RIBS_Q8) >> 8)
}

fn octave_strength(amp: i64, fine_k: i64) -> i64 {
    amp.clamp(40 << 8, 140 << 8) * fine_k / Q
}

/// Weight of a stamp along one axis, Q15, `l` in 2^-18 of its cell: 1 in the middle 2 texels, smooth to 0 over 2 texels at each end.
fn fade(l: i64) -> i64 {
    let t = if l < 1 << 17 {
        l
    } else if l > 1 << 18 {
        (6 << 16) - l
    } else {
        1 << 17
    }
    .max(0);
    (t * t * ((3 << 17) - 2 * t)) >> 36
}
/// The same for a small stamp, `l` in 2^-15 of its cell, with the change over the middle texel of the two that overlap: fewer places
/// under two stamps.
fn fade_short(l: i64) -> i64 {
    let t = (if l < 1 << 14 {
        l
    } else if l > 1 << 15 {
        (6 << 13) - l
    } else {
        1 << 14
    } - (1 << 12))
        .clamp(0, 1 << 13);
    (t * t * ((3 << 13) - 2 * t)) >> 24
}
/// Catmull-Rom weights for f / 65,536, Q31.
#[inline]
fn cubic(f: i64) -> [i64; 4] {
    let (f1, f2, f3) = (f << 32, f * f << 16, f * f * f);
    [
        (-f3 + 2 * f2 - f1) >> 18,
        (3 * f3 - 5 * f2 + (2 << 48)) >> 18,
        (-3 * f3 + 4 * f2 + f1) >> 18,
        (f3 - f2) >> 18,
    ]
}

/// 0 at a cube's corner, 1 from one texel away, Q16.
fn corner(d: i64) -> i64 {
    let t = d.clamp(0, Q);
    (t * t * (3 * Q - 2 * t)) >> 32
}

fn turn(t: u32, x: i64, y: i64, e: i64) -> (i64, i64) {
    let x = if t & 4 == 0 { x } else { e - x };
    let (a, b) = if t & 1 == 0 { (x, y) } else { (y, x) };
    (
        if t & 2 == 0 { a } else { e - a },
        if (t + 1) & 2 == 0 { b } else { e - b },
    )
}

fn hops() -> [[FaceEdge; 4]; 6] {
    let point = |face: u8, side: u8, b: i64| {
        let (i, j) = match side {
            0 => (0, b),
            1 => (4, b),
            2 => (b, 0),
            _ => (b, 4),
        };
        lattice::direction(face, i, j, 4)
    };
    let same = |p: [f64; 3], q: [f64; 3]| (0..3).all(|k| (p[k] - q[k]).abs() < 1e-9);
    let mut out = [[FaceEdge::default(); 4]; 6];
    for f in 0..6u8 {
        for s in 0..4u8 {
            let p = point(f, s, 1);
            let mut found = false;
            for g in (0..6u8).filter(|&g| g != f) {
                for t in 0..4u8 {
                    for flip in [false, true] {
                        if same(p, point(g, t, if flip { 3 } else { 1 })) {
                            out[f as usize][s as usize] = FaceEdge {
                                face: g,
                                side: t,
                                flip,
                            };
                            found = true;
                        }
                    }
                }
            }
            assert!(found);
        }
    }
    out
}

/// Symmetric square root `M = G^(1/2) / s` and its inverse `M^-1 = s * G^(-1/2)` (Q14)
/// at `side x side` cell centres on a cube face, mapping slanted texel steps to orthonormal
/// ground distances on the sphere.
fn build_piece_metrics(
    side: usize,
) -> (
    Box<[[i16; 4]; PIECE_METRIC_LEN]>,
    Box<[[i16; 4]; PIECE_METRIC_LEN]>,
) {
    let q = (1u32 << PIECE_METRIC_SHIFT) as f64;
    let mut forward = Box::new([[0i16; 4]; PIECE_METRIC_LEN]);
    let mut inverse = Box::new([[0i16; 4]; PIECE_METRIC_LEN]);
    let tan_at = |k: usize| {
        let s = (2 * k + 1) as f64 / side as f64 - 1.0;
        libm::tan(std::f64::consts::FRAC_PI_4 * s)
    };
    for iy in 0..side {
        let v = tan_at(iy);
        let vv = 1.0 + v * v;
        for ix in 0..side {
            let u = tan_at(ix);
            let uu = 1.0 + u * u;
            let w = uu + vv - 1.0;
            let c = uu * vv / (w * w);
            let (a, b, d) = (c * uu, -c * u * v, c * vv);
            let sdet = libm::sqrt(a * d - b * b);
            let tau = libm::sqrt(a + d + 2.0 * sdet) * PIECE_METRIC_SCALE;
            let (m00, m01, m11) = ((a + sdet) / tau, b / tau, (d + sdet) / tau);
            let mdet = m00 * m11 - m01 * m01;
            let (im00, im01, im11) = (m11 / mdet, -m01 / mdet, m00 / mdet);
            let pack = |x: f64| libm::round(x * q) as i16;
            let idx = iy * side + ix;
            forward[idx] = [pack(m00), pack(m01), pack(m11), 0];
            inverse[idx] = [pack(im00), pack(im01), pack(im11), 0];
        }
    }
    (forward, inverse)
}

impl Ground {
    fn new(seed: u64, body: Body, texels: usize, stride: usize, pieces: Arc<Pieces>) -> Self {
        let lines = maps::tab_of(texels);
        let interval_reciprocals = lines
            .windows(2)
            .map(|pair| u64::MAX / (pair[1] - pair[0]) as u64 + 1)
            .collect();
        let seed = body_seed(seed, body.id);
        // Ground noise occupies the stream block after the map streams.
        let stream = |salt| stream(seed, 1, salt);
        // Two face-centre texels (`2 * R * pi / (2 * texels)`) so `G^-1` yields exact spherical slope.
        let slope_run_m =
            (libm::round(std::f64::consts::PI * f64::from(body.radius_m) / texels as f64) as i64)
                .max(1);
        let intervals = (texels as i64) << TEXEL_SHIFT;
        let finest_post_mm =
            (1_570_797 * i64::from(body.radius_m) + 1000 * intervals - 1) / (1000 * intervals);
        let cells = texels / PIECE_SPACING;
        let metric_side = cells.min(PIECE_METRIC_MAX_SIDE);
        let big_metric_shift = (cells / metric_side).ilog2();
        let (piece_metric, piece_inv_metric) = build_piece_metrics(metric_side);
        let guess = (0..4096i64)
            .map(|k| {
                lines
                    .partition_point(|&t| t <= (k << 19) - (1 << 30))
                    .clamp(1, texels) as u16
                    - 1
            })
            .collect();
        Self {
            seed,
            texels,
            stride,
            slope_run_m,
            finest_post_mm,
            metric_side,
            big_metric_shift,
            piece_metric,
            piece_inv_metric,
            map: Vec::new(),
            rain: Vec::new(),
            land: Vec::new(),
            sand: Vec::new(),
            wind_phase: relief::WindPhase::new(body.radius_m),
            choice: Vec::new(),
            clear_of_pieces: Vec::new(),
            pieces,
            hops: hops(),
            slant: (0..=texels as i64)
                .map(|k| {
                    let y = lattice::coord(k, texels as i64);
                    libm::round(2.0 * y / (1.0 + y * y) * Q as f64) as i64
                })
                .collect(),
            roughness: Noise::new(stream(7015), 15),
            wobble: Noise::new(stream(7200), 18),
            winds: [0, 1].map(|k| Noise::new(stream(7400 + k), 18)),
            field: [22, 20].map(|m| Noise::new(stream(7300 + m), m)),
            lean: Vec::new(),
            turns: std::array::from_fn(|t| {
                let (a, b) = (turn(t as u32, 1, 0, 0), turn(t as u32, 0, 1, 0));
                [a.0, a.1, b.0, b.1]
            }),
            reach: Vec::new(),
            sheet_reach: Vec::new(),
            bends: std::array::from_fn(|k| Noise::new(stream(800 + k as u32), [22, 24][k / 3])),
            channel_seed: stream(806),
            shore_noise: shore::noise_fields(stream(806)),
            marsh_noise: marsh::noise_fields(stream(806)),
            lake_bank: Noise::new(stream(806) ^ 0xb270, 17),
            lines,
            interval_reciprocals,
            guess,
            laws: Laws::new(),
            tilt: Vec::new(),
        }
    }

    #[inline]
    fn index(&self, face: usize, i: i64, j: i64) -> usize {
        (face * self.stride + (j + 1) as usize) * self.stride + (i + 1) as usize
    }

    /// Texel coordinates one step outside `face` over `side`, on the neighbour. `along` in 0..=n, `depth` >= 0 outside.
    fn across(
        &self,
        face: usize,
        side: usize,
        along: i64,
        depth: i64,
        n: i64,
    ) -> (usize, i64, i64) {
        let hop = self.hops[face][side];
        let a = if hop.flip { n - along } else { along };
        let p = if hop.side & 1 == 0 { depth } else { n - depth };
        if hop.side < 2 {
            (hop.face as usize, p, a)
        } else {
            (hop.face as usize, a, p)
        }
    }
    /// The real texel of a ghost, when it has one.
    fn real(&self, face: usize, ti: i64, tj: i64) -> Option<(usize, i64, i64)> {
        let n = self.texels as i64;
        let (oi, oj) = (ti < 0 || ti > n, tj < 0 || tj > n);
        match (oi, oj) {
            (false, false) => Some((face, ti, tj)),
            (true, true) => None,
            (true, false) if tj > 0 && tj < n => {
                Some(self.across(face, if ti < 0 { 0 } else { 1 }, tj, 1, n))
            }
            (false, true) if ti > 0 && ti < n => {
                Some(self.across(face, if tj < 0 { 2 } else { 3 }, ti, 1, n))
            }
            _ => None,
        }
    }
    fn load_maps(
        &mut self,
        baked: maps::Maps,
        threads: usize,
        unit: u32,
        progress: &dyn Progress,
    ) -> Result<Vec<[u8; 8]>, BakeError> {
        check(progress)?;
        let maps::Maps {
            h,
            rain,
            land,
            water,
            amp,
            cut,
            klass,
            lakes,
            ..
        } = baked;
        self.rain = rain;
        self.land = land;
        self.coast_distances(progress)?;
        self.init_sand();
        let n = self.texels as i64;
        let stride = self.stride;
        let mut map = vec![Texel::default(); 6 * stride * stride];
        for f in 0..6 {
            check(progress)?;
            for j in 0..=n {
                for i in 0..=n {
                    let k = self.index(f, i, j);
                    map[k] = Texel {
                        h: h[k],
                        over: 255,
                        amp: (amp[k] / 4).clamp(4, 255) as u8,
                        water: rivers::class_of(water[k]),
                        link: (cut[k] & 3) << 4,
                    };
                }
            }
        }
        drop((h, amp, cut));

        // Tangent-plane coordinates of each line continued across an edge.
        // Store the interpolation fraction in Q52 before reading any heights.
        const GHOST_ONE: i128 = 1 << 52;
        let outer = lattice::coord(n + 1, n);
        let ghost_sample: Vec<_> = (0..=n)
            .map(|along| {
                let t = libm::atan(lattice::coord(along, n) / outer) / std::f64::consts::FRAC_PI_4;
                let y = ((t + 1.0) * n as f64 / 2.0).clamp(0.0, n as f64);
                let k = (y as i64).min(n - 1);
                (k, ((y - k as f64) * GHOST_ONE as f64) as i128)
            })
            .collect();

        // The ghost ring: the neighbour's texel; beyond a corner along an edge, the edge's own line continued.
        for f in 0..6 {
            for b in -1..=n + 1 {
                for (ti, tj) in [(-1, b), (n + 1, b), (b, -1), (b, n + 1)] {
                    let h = match self.real(f, ti, tj) {
                        Some(_) => {
                            // The line reaches one texel into the neighbour, shifted along the edge.
                            // Average the slopes seen on both faces so they agree on the plane at the edge.
                            let along = if ti < 0 || ti > n { tj } else { ti };
                            let side = if ti < 0 {
                                0
                            } else if ti > n {
                                1
                            } else if tj < 0 {
                                2
                            } else {
                                3
                            };
                            let other = |k: i64, depth| {
                                let (g, x, y) = self.across(f, side, k, depth, n);
                                i128::from(map[self.index(g, x, y)].h)
                            };
                            let own = |k: i64| {
                                let (x, y) = match side {
                                    0 => (1, k),
                                    1 => (n - 1, k),
                                    2 => (k, 1),
                                    _ => (k, n - 1),
                                };
                                i128::from(map[self.index(f, x, y)].h)
                            };
                            let (k, part) = ghost_sample[along as usize];
                            let mix = |a, b| a * (GHOST_ONE - part) + b * part;
                            let (a, b, e) = (own(along), other(along, 1), other(along, 0));
                            let ai = mix(own(k), own(k + 1));
                            let bi = mix(other(k, 1), other(k + 1, 1));
                            let ei = mix(other(k, 0), other(k + 1, 0));
                            let twice = (a + b - 2 * e) * GHOST_ONE + bi - ai + 2 * ei;
                            ((twice + twice.signum() * GHOST_ONE) / (2 * GHOST_ONE)) as i32
                        }
                        None => {
                            let (ci, cj) = (ti.clamp(0, n), tj.clamp(0, n));
                            let (ii, jj) = (2 * ci - ti, 2 * cj - tj);
                            let (ii, jj) = (ii.clamp(0, n), jj.clamp(0, n));
                            2 * map[self.index(f, ci, cj)].h - map[self.index(f, ii, jj)].h
                        }
                    };
                    map[self.index(f, ti, tj)].h = h;
                }
            }
        }
        for lake in lakes.iter().filter(|lake| lake.level_mm != 0) {
            map[lake.index as usize].link |= LAKE;
        }
        self.map = map;
        tick(progress, unit)?;
        let half = (unit / 2).max(1);
        self.links(&water, BED_FLOW_TEXELS, threads, half, unit, progress)?;
        // Height over the river that a texel drains to, by the steepest way down (over face edges too).
        let total = 6 * stride * stride;
        let mut over = vec![-1i32; total];
        let mut stack: Vec<(usize, i32)> = Vec::new();
        let receiver = |k: usize| -> Option<(usize, i32)> {
            let f = k / (stride * stride);
            let (tj, ti) = ((k / stride % stride) as i64 - 1, (k % stride) as i64 - 1);
            let h = self.map[k].h;
            let mut best = (0i64, None);
            for (di, dj) in [
                (1, 0),
                (0, 1),
                (-1, 0),
                (0, -1),
                (1, 1),
                (-1, 1),
                (-1, -1),
                (1, -1),
            ] {
                if let Some((g, gi, gj)) = self.real(f, ti + di, tj + dj) {
                    let q = self.index(g, gi, gj);
                    let drop =
                        i64::from(h - self.map[q].h) * if di != 0 && dj != 0 { 181 } else { 256 };
                    if drop > best.0 {
                        best = (drop, Some((q, h - self.map[q].h)));
                    }
                }
            }
            best.1
        };
        for f in 0..6 {
            for tj in 0..=n {
                if tj & 63 == 0 {
                    check(progress)?;
                }
                for ti in 0..=n {
                    let mut k = self.index(f, ti, tj);
                    stack.clear();
                    let mut value = loop {
                        if over[k] >= 0 {
                            break over[k];
                        }
                        let size = relief_river_size(water[k], RIVER_FLOOR_FLOW_TEXELS);
                        if size != 0 {
                            // A brook counts as 45 m over a river: its floor is hardly flattened; a great river as 0.
                            break BROOK_HEIGHT_MM * (255 - i32::from(size)) / 254;
                        }
                        if self.map[k].h <= 0 {
                            break 1_000_000;
                        }
                        match receiver(k) {
                            Some((q, drop)) => {
                                stack.push((k, drop));
                                k = q;
                            }
                            None => break 0,
                        }
                    };
                    over[k] = value;
                    while let Some((q, drop)) = stack.pop() {
                        value = (value + drop).min(1_000_000);
                        over[q] = value;
                    }
                }
            }
            tick(progress, half)?;
        }
        for (t, o) in self.map.iter_mut().zip(over) {
            t.over = (i64::from(o.max(0)).min(60_000) * 255 / 60_000) as u8
        }
        // Edge texels: the least of what the faces that hold them found (twice, for the corners).
        for _ in 0..2 {
            for f in 0..6 {
                for s in 0..4 {
                    for b in 0..=n {
                        let (ti, tj) = match s {
                            0 => (0, b),
                            1 => (n, b),
                            2 => (b, 0),
                            _ => (b, n),
                        };
                        let (g, gi, gj) = self.across(f, s, b, 0, n);
                        let (p, q) = (self.index(f, ti, tj), self.index(g, gi, gj));
                        let (x, y) = (self.map[p], self.map[q]);
                        let (over, amp, water) =
                            (x.over.min(y.over), x.amp.min(y.amp), x.water.max(y.water));
                        self.map[p] = Texel {
                            over,
                            amp,
                            water,
                            ..x
                        };
                        self.map[q] = Texel {
                            over,
                            amp,
                            water,
                            ..y
                        };
                    }
                }
            }
        }
        for lake in lakes.into_iter().filter(|lake| lake.level_mm != 0) {
            let t = &mut self.map[lake.index as usize];
            let depth = (lake.level_mm - t.h) as u16;
            [t.over, t.amp] = depth.to_le_bytes();
        }
        Ok(klass)
    }

    fn init_piece_tables(
        &mut self,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<(), BakeError> {
        self.reaches(threads, progress)?;
        let count = self.pieces.landscapes.len();
        let nodes = &self.pieces.nodes;
        // The fall of the ground that a start was cut from, from its 7 x 7 nodes.
        self.lean = (0..count * STARTS * STARTS)
            .map(|k| {
                let (s, sy, sx) = (k / (STARTS * STARTS), k / STARTS % STARTS, k % STARTS);
                let at =
                    |x: usize, y: usize| i64::from(nodes[(s * NODES + sy + y) * NODES + sx + x]);
                let (mut gx, mut gy) = (0i64, 0i64);
                for a in 0..7 {
                    gx += (at(6, a) - at(0, a)) / 7;
                    gy += (at(a, 6) - at(a, 0)) / 7;
                }
                [gx, gy]
            })
            .collect();
        Ok(())
    }

    /// One piece for each cell: the least (misfit + 25 m2) / weight of its landscape, among the 64th of the library
    /// that the cell may use (so no stamp lies twice within 4 cells).
    fn choose(
        &mut self,
        klass: &[[u8; 8]],
        threads: usize,
        unit: u32,
        progress: &dyn Progress,
    ) -> Result<(), BakeError> {
        self.init_piece_tables(threads, progress)?;
        let kinds = &self.pieces.landscapes;
        let count = kinds.len();
        let nodes = &self.pieces.nodes;
        let order = order();
        let cells = self.texels / PIECE_SPACING;
        let mut groups: Vec<PieceCandidates> = (0..64)
            .map(|_| PieceCandidates {
                ids: Vec::new(),
                kind: Vec::new(),
                keys: Vec::new(),
            })
            .collect();
        for s in 0..count {
            check(progress)?;
            for sy in 0..STARTS {
                for sx in 0..STARTS {
                    let g = (mix(self.seed
                        ^ 0x5EED
                        ^ ((s as u64) << 16 | (sy as u64 / 4) << 8 | sx as u64 / 4))
                        & (60 | CHOICE_GROUP_MASK)) as usize;
                    for t in 0..8u32 {
                        let mut key = [0i64; 49];
                        for b in 0..7 {
                            for a in 0..7 {
                                let (x, y) = turn(t, a as i64, b as i64, 6);
                                key[b * 7 + a] = i64::from(
                                    nodes[(s * NODES + sy + y as usize) * NODES + sx + x as usize],
                                );
                            }
                        }
                        let mean = key.iter().sum::<i64>() / 49;
                        groups[g]
                            .ids
                            .push((s as u32) << 16 | (sy as u32) << 10 | (sx as u32) << 4 | t);
                        groups[g].kind.push(kinds[s]);
                        groups[g].keys.extend(
                            order
                                .iter()
                                .map(|&k| ((key[k] - mean) / 100).clamp(-32767, 32767) as i16),
                        );
                    }
                }
            }
        }
        tick(progress, unit)?;
        let total_rows = 6 * cells;
        let slices = choose_slices(self.texels);
        let match_weight = 12 * unit;
        let mut choice = Vec::with_capacity(total_rows * cells);
        for chunk in 0..slices {
            let start = chunk * total_rows / slices;
            let end = (chunk + 1) * total_rows / slices;
            let rows = parallel_try(
                end - start,
                threads,
                &|| progress.cancelled(),
                || (),
                |(), offset| {
                    let row = start + offset;
                    let (f, cy) = (row / cells, (row % cells) as i64);
                    (0..cells as i64)
                        .map(|cx| {
                            let [im00, im01, im11, _] =
                                self.piece_inv_metric[self.metric_index::<false>(cx, cy)];
                            let (ic, jc) = (
                                (4 * cx + 2) << PIECE_METRIC_SHIFT,
                                (4 * cy + 2) << PIECE_METRIC_SHIFT,
                            );
                            let lo = -(1i64 << PIECE_METRIC_SHIFT);
                            let hi = (self.texels as i64 + 1) << PIECE_METRIC_SHIFT;
                            let one = 1i64 << PIECE_METRIC_SHIFT;
                            let max_cell = self.texels as i64;
                            let mut key = [0i64; 49];
                            for b in 0..7 {
                                let dy = b as i64 - 3;
                                for a in 0..7 {
                                    let dx = a as i64 - 3;
                                    let x = (ic + i64::from(im00) * dx + i64::from(im01) * dy)
                                        .clamp(lo, hi);
                                    let y = (jc + i64::from(im01) * dx + i64::from(im11) * dy)
                                        .clamp(lo, hi);
                                    let (xi, yi) = (
                                        (x >> PIECE_METRIC_SHIFT).min(max_cell),
                                        (y >> PIECE_METRIC_SHIFT).min(max_cell),
                                    );
                                    let (fx, fy) = (
                                        x - (xi << PIECE_METRIC_SHIFT),
                                        y - (yi << PIECE_METRIC_SHIFT),
                                    );
                                    let h = |ox, oy| {
                                        i64::from(self.map[self.index(f, xi + ox, yi + oy)].h)
                                    };
                                    let h0 =
                                        (h(0, 0) * (one - fx) + h(1, 0) * fx) >> PIECE_METRIC_SHIFT;
                                    let h1 =
                                        (h(0, 1) * (one - fx) + h(1, 1) * fx) >> PIECE_METRIC_SHIFT;
                                    key[b * 7 + a] =
                                        (h0 * (one - fy) + h1 * fy) >> PIECE_METRIC_SHIFT;
                                }
                            }
                            let hi = *key.iter().max().unwrap();
                            if hi < -20_000 {
                                return NONE;
                            }
                            let mean = key.iter().sum::<i64>() / 49;
                            let q: [i32; 49] = std::array::from_fn(|k| {
                                ((key[order[k]] - mean) / 100).clamp(-32767, 32767) as i32
                            });
                            let weights = klass[self.index(f, 4 * cx + 2, 4 * cy + 2)];
                            let inv: [i64; 8] =
                                std::array::from_fn(|c| 65_280 / i64::from(weights[c]).max(1));
                            let pattern = (cx & 3) as u64 | ((cy & 3) as u64) << 2;
                            let block = mix(self.seed
                                ^ 0xB10C
                                ^ ((f as u64) << 40 | ((cy >> 2) as u64) << 20 | (cx >> 2) as u64))
                                & CHOICE_GROUP_MASK;
                            let group = &groups[(pattern * 4 + block) as usize];
                            let (mut best, mut pick) = (i64::MAX, NONE);
                            for (c, k) in group.keys.chunks_exact(49).enumerate() {
                                let w = inv[group.kind[c] as usize];
                                let mut d = 2500i64;
                                for x in 0..9 {
                                    let e = i64::from(q[x] - i32::from(k[x]));
                                    d += e * e;
                                }
                                if d * w >= best {
                                    continue;
                                }
                                let mut rest = 0i64;
                                for x in 9..49 {
                                    let e = q[x] - i32::from(k[x]);
                                    rest += i64::from(e) * i64::from(e);
                                }
                                let cost = (d + rest) * w;
                                if cost < best {
                                    (best, pick) = (cost, group.ids[c]);
                                }
                            }
                            pick
                        })
                        .collect::<Vec<_>>()
                },
            )
            .ok_or(BakeError::Cancelled)?;
            for row in rows {
                choice.extend(row);
            }
            tick(progress, slice_weight(match_weight, slices, chunk))?;
        }
        self.choice = choice;
        self.mark_clear_cells();
        Ok(())
    }

    fn mark_clear_cells(&mut self) {
        let side = self.texels / PIECE_SPACING;
        self.clear_of_pieces = vec![false; self.choice.len()];
        for face in 0..6 {
            for y in 1..side - 1 {
                for x in 1..side - 1 {
                    let cell = (face * side + y) * side + x;
                    if self.choice[cell] != NONE {
                        continue;
                    }
                    // Even with a small stamp's offset, its large source cell
                    // is at most one cell away in either direction.
                    self.clear_of_pieces[cell] = [cell - side, cell, cell + side]
                        .into_iter()
                        .all(|mid| self.choice[mid - 1..=mid + 1].iter().all(|&c| c == NONE));
                }
            }
        }
    }

    /// Bound each piece at every mip from the full-resolution samples that feed it.
    fn reaches(&mut self, threads: usize, progress: &dyn Progress) -> Result<(), BakeError> {
        self.reach = parallel_try(
            self.pieces.landscapes.len(),
            threads,
            &|| progress.cancelled(),
            || (),
            |(), s| {
                let side = NODES - 1;
                // Include the sheet margins in the end blocks.
                let limits = |k| {
                    let start = if k == 0 { 0 } else { 8 + 24 * k };
                    let end = if k + 1 == side {
                        SHEET
                    } else {
                        8 + 24 * (k + 1)
                    };
                    start..end
                };
                let blocks: Vec<[i16; 2]> = (0..side * side)
                    .map(|k| {
                        let (mut lo, mut hi) = (i16::MAX, i16::MIN);
                        for y in limits(k / side) {
                            for x in limits(k % side) {
                                let v = self.pieces.full_resolution(s, x, y);
                                (lo, hi) = (lo.min(v), hi.max(v))
                            }
                        }
                        [lo, hi]
                    })
                    .collect();
                let mut out = Vec::with_capacity(STARTS * STARTS);
                for sy in 0..STARTS {
                    for sx in 0..STARTS {
                        let (mut lo, mut hi) = (i32::MAX, i32::MIN);
                        // A block of padding covers the coarsest filter and all four taps.
                        for y in sy.saturating_sub(1)..(sy + 7).min(side) {
                            for x in sx.saturating_sub(1)..(sx + 7).min(side) {
                                let b = blocks[y * side + x];
                                (lo, hi) = (lo.min(b[0].into()), hi.max(b[1].into()))
                            }
                        }
                        // Each axis has at most 1/8 negative weight. In two axes
                        // the negative weight is at most ((5/4)^2 - 1)/2.
                        let more = (hi - lo) * 9 / 32 + 2;
                        out.push([(lo - more).min(0), (hi + more).max(0)]);
                    }
                }
                out
            },
        )
        .ok_or(BakeError::Cancelled)?
        .concat();
        self.sheet_reach = self
            .reach
            .chunks_exact(STARTS * STARTS)
            .map(|starts| {
                starts
                    .iter()
                    .fold([0i32; 2], |[lo, hi], &[a, b]| [lo.min(a), hi.max(b)])
            })
            .collect();
        Ok(())
    }

    #[inline]
    fn metric_index<const SMALL: bool>(&self, cx: i64, cy: i64) -> usize {
        let shift = if SMALL {
            self.big_metric_shift + SMALL_SCALE_SHIFT
        } else {
            self.big_metric_shift
        };
        (((cy >> shift) as usize) * self.metric_side + ((cx >> shift) as usize))
            & (PIECE_METRIC_LEN - 1)
    }

    #[inline]
    fn read_piece<const SLOPE: bool>(
        &self,
        f: usize,
        hit: &PieceHit,
        m: u32,
        k: i64,
    ) -> SheetSample {
        let c = hit.piece;
        let (s, sy, sx, t) = (
            (c >> 16) as usize,
            i64::from((c >> 10) & 63),
            i64::from((c >> 4) & 63),
            c & 7,
        );
        let [m00, m01, m11, _] =
            self.piece_metric[usize::from(hit.metric) & (PIECE_METRIC_LEN - 1)];
        let (px, py) = (hit.li * k - PIECE_HALF, hit.lj * k - PIECE_HALF);
        let ox = ((i64::from(m00) * px + i64::from(m01) * py) >> PIECE_METRIC_SHIFT) + PIECE_HALF;
        let oy = ((i64::from(m01) * px + i64::from(m11) * py) >> PIECE_METRIC_SHIFT) + PIECE_HALF;
        let (x, y) = turn(t, ox, oy, PIECE_WIDTH);
        let (x, y) = (
            (((sx * 24 + 8) << 16) + x) >> m,
            (((sy * 24 + 8) << 16) + y) >> m,
        );
        let (xi, yi) = ((x >> 16) as usize, (y >> 16) as usize);
        let hop = if SLOPE && hit.edge_side < 4 {
            self.hops[f][hit.edge_side as usize]
        } else {
            FaceEdge::default()
        };
        SheetSample {
            rows: self.pieces.stencil(m as usize, s, xi, yi),
            weight: hit.weight,
            fx: (x & 65_535) as i32,
            fy: (y & 65_535) as i32,
            edge_slant: if SLOPE { hit.edge_slant } else { 0 },
            metric: if SLOPE { [m00, m01, m11] } else { [0; 3] },
            hop,
            turn: t as u8,
            edge_side: if SLOPE { hit.edge_side } else { 4 },
        }
    }

    /// Interpolated height in mm and, when needed, the slope along the two face axes.
    #[inline]
    fn stamp<const SLOPE: bool>(&self, sample: &SheetSample) -> [i64; 3] {
        let (fx, fy) = (i64::from(sample.fx), i64::from(sample.fy));
        let (wx, wy) = (cubic(fx), cubic(fy));
        let (fx, fy) = (fx >> 6, fy >> 6);
        let v = sample.rows.map(|row| row.map(i64::from));
        let mut sum = 0i64;
        for b in 0..4 {
            let r = wx[0] * v[b][0] + wx[1] * v[b][1] + wx[2] * v[b][2] + wx[3] * v[b][3];
            sum += wy[b] * (r >> 17);
        }
        let height = ((sum >> 20) * 100) >> 25;
        if !SLOPE {
            return [height, 0, 0];
        }
        let between = |p: i64, q: i64, r: i64, s: i64| {
            ((p * (1024 - fx) + q * fx) * (1024 - fy) + (r * (1024 - fx) + s * fx) * fy) >> 12
        };
        let gx = between(
            v[1][2] - v[1][0],
            v[1][3] - v[1][1],
            v[2][2] - v[2][0],
            v[2][3] - v[2][1],
        );
        let gy = between(
            v[2][1] - v[0][1],
            v[2][2] - v[0][2],
            v[3][1] - v[1][1],
            v[3][2] - v[1][2],
        );
        let [a0, a1, b0, b1] = self.turns[usize::from(sample.turn)];
        let (ox, oy) = (a0 * gx + a1 * gy, b0 * gx + b1 * gy);
        let [m00, m01, m11] = sample.metric;
        let (ga, gb) = (
            (i64::from(m00) * ox + i64::from(m01) * oy) >> PIECE_METRIC_SHIFT,
            (i64::from(m01) * ox + i64::from(m11) * oy) >> PIECE_METRIC_SHIFT,
        );
        if sample.edge_side >= 4 {
            return [height, ga, gb];
        }
        let hop = sample.hop;
        let (g_pl, g_al) = if hop.side < 2 { (ga, gb) } else { (gb, ga) };
        let g_moved = if hop.flip { -g_al } else { g_al };
        let g_depth = if hop.side & 1 == 0 { -g_pl } else { g_pl }
            + ((g_moved * i64::from(sample.edge_slant)) >> 16);
        let (gi, gj) = match sample.edge_side {
            0 => (g_depth, g_moved),
            1 => (-g_depth, g_moved),
            2 => (g_moved, g_depth),
            _ => (g_moved, -g_depth),
        };
        [height, gi, gj]
    }

    /// Blend overlapping pieces without smoothing away their relief.
    #[inline]
    fn blend_pieces<const SLOPE: bool>(&self, list: &[SheetSample]) -> [i64; 3] {
        if let [piece] = list {
            // The root of one squared weight cancels the normalisation.
            return self
                .stamp::<SLOPE>(piece)
                .map(|value| (value * piece.weight) >> 30);
        }
        let (mut sum, mut total, mut squares) = ([0i64; 3], 0i64, 0i64);
        for piece in list {
            let v = self.stamp::<SLOPE>(piece);
            let weight = piece.weight;
            for (sum, v) in sum.iter_mut().zip(v) {
                *sum += v * weight;
            }
            total += weight;
            squares += weight * weight;
        }
        let root = root::floor_sqrt(squares as u64) as i64;
        if root == 0 {
            [0; 3]
        } else {
            sum.map(|v| (v >> 30) * total / root)
        }
    }
    /// The small stamp of a cell: the same sheets an eighth as large (posts of 4 m), one for each 1/8 cell by the hash; the
    /// caller divides the height by 8 as well.
    fn small(&self, g: usize, gx: i64, gy: i64) -> u32 {
        let cells = self.texels / PIECE_SPACING;
        let r = mix(self.seed ^ 0x3141 ^ ((g as u64) << 48 | (gy as u64) << 24 | gx as u64));
        // The sheet is that of a great cell nearby (up to half a cell away), so that sheets do not change on a line.
        let e = SMALL_SCALE_SHIFT;
        let last = ((cells as i64) << e) - 1;
        let (x, y) = (
            gx + ((r >> 40) & ((1 << e) - 1)) as i64 - (1 << e >> 1),
            gy + ((r >> 44) & ((1 << e) - 1)) as i64 - (1 << e >> 1),
        );
        let (ox, oy) = (x < 0 || x > last, y < 0 || y > last);
        let (bg, bx, by) = if ox != oy {
            // Over an edge: the neighbour's cell there.
            let (side, along) = if ox {
                (if x < 0 { 0 } else { 1 }, y >> e)
            } else {
                (if y < 0 { 2 } else { 3 }, x >> e)
            };
            self.across(g, side, along, 0, cells as i64 - 1)
        } else {
            (g, x.clamp(0, last) >> e, y.clamp(0, last) >> e)
        };
        let big = self.choice[(bg * cells + by as usize) * cells + bx as usize];
        if big == NONE {
            return NONE;
        }
        let sheet = big >> 16;
        let first = sheet << 16
            | (((r >> 8) % STARTS as u64) as u32) << 10
            | (((r >> 20) % STARTS as u64) as u32) << 4
            | ((r >> 32) & 7) as u32;
        // On sloping ground the start and the turn are those, of two starts by the hash in four turns, whose own ground fell
        // most along the fall of the map under this cell: the gullies then run down the slope.
        let (ti, tj) = (
            (gx << 2 >> e).min(self.texels as i64 - 1),
            (gy << 2 >> e).min(self.texels as i64 - 1),
        );
        let h = |a: i64, b: i64| i64::from(self.map[self.index(g, ti + a, tj + b)].h);
        let (h00, h10, h01, h11) = (h(0, 0), h(1, 0), h(0, 1), h(1, 1));
        let (ex, ey) = (h10 - h00 + h11 - h01, h01 - h00 + h11 - h10);
        if ex.abs().max(ey.abs()) < 20_000 {
            return first;
        }
        let [im00, im01, im11, _] = self.piece_inv_metric[self.metric_index::<true>(gx, gy)];
        let (ex, ey) = (
            (i64::from(im00) * ex + i64::from(im01) * ey) >> PIECE_METRIC_SHIFT,
            (i64::from(im01) * ex + i64::from(im11) * ey) >> PIECE_METRIC_SHIFT,
        );
        if ex * ex + ey * ey < 50_000 * 50_000 {
            return first;
        }
        let mut best = (i64::MIN, first);
        for k in 0..2u64 {
            let q = if k == 0 { r } else { mix(r ^ k) };
            let (sy, sx, flip) = (
                (q >> 8) % STARTS as u64,
                (q >> 20) % STARTS as u64,
                ((q >> 32) & 4) as u32,
            );
            let [lx, ly] =
                self.lean[(sheet as usize * STARTS + sy as usize) * STARTS + sx as usize];
            // Two turns more turn the fall round: the same product with the other sign.
            let dots = [0, 1].map(|t| {
                let [a0, a1, b0, b1] = self.turns[flip as usize | t];
                (a0 * lx + a1 * ly) * ex + (b0 * lx + b1 * ly) * ey
            });
            for (t, dot) in [(0u32, dots[0]), (1, dots[1]), (2, -dots[0]), (3, -dots[1])] {
                if dot > best.0 {
                    best = (
                        dot,
                        sheet << 16 | (sy as u32) << 10 | (sx as u32) << 4 | flip | t,
                    )
                }
            }
        }
        best.1
    }
    /// The stamps over a post, whose place on the face is (i, j) in 2^-16 texel.
    fn gather<const SMALL: bool>(
        &self,
        f: usize,
        i: i64,
        j: i64,
        list: &mut [PieceHit; 4],
    ) -> usize {
        // A stamp's cell is 4 texels, a small one's half a texel; 1,024 << u is a quarter of it.
        let e = SMALL_SCALE_SHIFT;
        let u = if SMALL { 6 - e } else { 6 };
        let n = (self.texels as i64) << 16;
        let cells = self.texels / PIECE_SPACING;
        let cell_count = if SMALL {
            (cells as i64) << e
        } else {
            cells as i64
        };
        let (ti, tj) = (i + (1024 << u), j + (1024 << u));
        let mask = (4096i64 << u) - 1;
        let (ci, ri, cj, rj) = (ti >> (12 + u), ti & mask, tj >> (12 + u), tj & mask);
        let xs = [(ci, ri), (ci - 1, ri + (4096 << u))];
        let ys = [(cj, rj), (cj - 1, rj + (4096 << u))];
        let (di, dj) = if SMALL {
            (i.min(n - i) << e, j.min(n - j) << e)
        } else {
            (i.min(n - i), j.min(n - j))
        };
        let edge = 1024i64 << u;
        let interior = di.min(dj) >= Q;
        let edge_weights = if interior {
            [Q, Q]
        } else {
            [corner(di), corner(dj)]
        };
        let near = Q - (((Q - edge_weights[0]) * (Q - edge_weights[1])) >> 16);
        let last = cell_count - 1;
        let mut count = 0;
        for &(cy, lj) in &ys[..if rj < (2048 << u) { 2 } else { 1 }] {
            for &(cx, li) in &xs[..if ri < (2048 << u) { 2 } else { 1 }] {
                let w = if SMALL {
                    fade_short(li >> (3 - e)) * fade_short(lj >> (3 - e))
                } else {
                    fade(li) * fade(lj)
                };
                // the neighbours' cells are gathered below, at their own places.
                if w == 0 || cx < 0 || cx > last || cy < 0 || cy > last {
                    continue;
                }
                let (c, a, b, extra) = (
                    if SMALL {
                        self.small(f, cx, cy)
                    } else {
                        self.choice[(f * cells + cy as usize) * cells + cx as usize]
                    },
                    li,
                    lj,
                    near,
                );
                if c != NONE && extra != 0 {
                    list[count] = PieceHit {
                        piece: c,
                        li: a,
                        lj: b,
                        weight: (w * extra) >> 16,
                        metric: self.metric_index::<SMALL>(cx, cy) as u16,
                        edge_side: 4,
                        edge_slant: 0,
                    };
                    count += 1;
                }
            }
        }
        // Cells beyond an edge: the place as the neighbour's own lines have it, which turn on the edge by up to 90 degrees less the corner's
        // angle. Read along this face's lines the pieces had a crease there.
        if interior {
            return count;
        }
        for (side, depth, along, extra) in [
            (0, i, j, edge_weights[1]),
            (1, n - i, j, edge_weights[1]),
            (2, j, i, edge_weights[0]),
            (3, n - j, i, edge_weights[0]),
        ] {
            if depth >= edge || extra == 0 {
                continue;
            }
            let k = (along >> 16).clamp(0, self.texels as i64 - 1) as usize;
            let turn = self.slant[k]
                + (((self.slant[k + 1] - self.slant[k]) * (along - ((k as i64) << 16))) >> 16);
            let moved = along + ((depth * turn) >> 16);
            let t = moved + edge;
            let (c0, r0) = (t >> (12 + u), t & mask);
            for (cell, l) in [(c0, r0), (c0 - 1, r0 + (4096 << u))] {
                if l >= 6144 << u || cell < 0 || cell > last || count == list.len() {
                    continue;
                }
                let hop = self.hops[f][side];
                let (ac, al) = if hop.flip {
                    (last - cell, (6144 << u) - l)
                } else {
                    (cell, l)
                };
                let (pc, pl) = if hop.side & 1 == 0 {
                    (0, edge - depth)
                } else {
                    (last, (5120 << u) + depth)
                };
                let (gx, gy, a, b) = if hop.side < 2 {
                    (pc, ac, pl, al)
                } else {
                    (ac, pc, al, pl)
                };
                let g = hop.face as usize;
                let w = if SMALL {
                    fade_short(a >> (3 - e)) * fade_short(b >> (3 - e))
                } else {
                    fade(a) * fade(b)
                };
                if w == 0 {
                    continue;
                }
                let c = if SMALL {
                    self.small(g, gx, gy)
                } else {
                    self.choice[(g * cells + gy as usize) * cells + gx as usize]
                };
                if c != NONE {
                    list[count] = PieceHit {
                        piece: c,
                        li: a,
                        lj: b,
                        weight: (w * extra) >> 16,
                        metric: self.metric_index::<SMALL>(gx, gy) as u16,
                        edge_side: side as u8,
                        edge_slant: turn as i32,
                    };
                    count += 1;
                }
            }
        }
        count
    }
    /// Rotate the displacement lattice away from the face and body axes.
    fn warp_axes([x, y, z]: [i64; 3]) -> [i64; 3] {
        [
            (x + 2 * y + 2 * z) / 3,
            (2 * x + y - 2 * z) / 3,
            (-2 * x + 2 * y - z) / 3,
        ]
    }

    /// Coast, river, sediment and rock all use the same displaced map position.
    #[inline]
    fn map_place(&self, p: [i64; 3]) -> ([i64; 3], Spot, i64) {
        let mut q = p;
        let warp = Self::warp_axes(p);
        let channel = noise::vector::<CHANNEL_SHIFT>(self.channel_seed, warp);
        for x in 0..3 {
            q[x] += (self.bends[x].sample_at::<22>(p) * MAP_SHIFT_PER_MILLE * 1229) >> 22;
            q[x] += (self.bends[3 + x].sample_at::<24>(p) * MAP_SHIFT_PER_MILLE * 3072) >> 22;
            q[x] += (channel[x] * CHANNEL_SHIFT_M) >> 5;
        }
        let at = self.on_face(q, Self::home(q));
        if self.land.is_empty() {
            return (q, at, 0);
        }
        let i = self.index(at.f, at.ti, at.tj);
        let h = |i: usize| i64::from(self.map[i].h);
        let mix = |a, b, t| a + ((b - a) * t >> 16);
        let j = i + self.stride;
        let [a, b, c, d] = [h(i), h(i + 1), h(j), h(j + 1)];
        if a.min(b).min(c).min(d) >= 245_000 || a.max(b).max(c).max(d) <= -620_000 {
            return (q, at, 0);
        }
        let x = noise::smooth16(at.x, 0, Q);
        let y = noise::smooth16(at.y, 0, Q);
        let height = mix(mix(a, b, x), mix(c, d, x), y);
        let coast = noise::smooth16(height, -620_000, -210_000)
            * (Q - noise::smooth16(height, 65_000, 245_000))
            >> 16;
        if coast == 0 {
            return (q, at, 0);
        }
        let coast = coast * self.coast_envelope(&at) >> 16;
        if coast == 0 {
            return (q, at, 0);
        }
        // Ease the short inland bends out across the shore. Inlets use a
        // longer, irregular displacement shared by the land and river maps.
        let w = |i: usize| {
            let t = self.map[i];
            (i64::from(t.water) + i64::from((255 - t.river_room()) >> 2)) * Q
        };
        let flow = mix(mix(w(i), w(i + 1), x), mix(w(j), w(j + 1), x), y);
        let floodplain = Q - noise::smooth16(flow, 10 * Q, 55 * Q) * 2 / 3;
        let shore = Q / 2 + noise::smooth16(height.abs(), 18_000, 78_000) / 2;
        let inlet = noise::vector::<INLET_SHIFT>(self.channel_seed.rotate_left(31), warp);
        let shift = (coast * floodplain >> 16) * shore >> 16;
        for i in 0..3 {
            q[i] += (inlet[i] * INLET_SHIFT_M * shift - channel[i] * CHANNEL_SHIFT_M * coast) >> 21;
        }
        (q, self.on_face(q, Self::home(q)), shift)
    }

    pub(crate) fn post(&self, p: [i64; 3], detail: u8) -> i64 {
        let (q, at, coast) = self.map_place(p);
        self.height::<false, false>(
            &at,
            q,
            p,
            detail,
            coast,
            &self.rows(&at),
            &mut crate::SurfaceFields::default(),
        )
    }

    pub(crate) fn water_post(&self, p: [i64; 3], detail: u8) -> (i64, Option<i32>, Option<i32>) {
        let (q, at, coast) = self.map_place(p);
        let mut fields = crate::SurfaceFields::default();
        let height =
            self.height::<true, false>(&at, q, p, detail, coast, &self.rows(&at), &mut fields);
        (height, fields.lake_level_mm, fields.marsh_level_mm)
    }

    pub(crate) fn tile_post(
        &self,
        p: [i64; 3],
        detail: u8,
    ) -> (i64, [i64; 3], crate::SurfaceFields) {
        let (q, at, coast) = self.map_place(p);
        let rows = self.rows(&at);
        let mut fields = crate::SurfaceFields::default();
        self.sample_land(&at, &mut fields);
        let fine = self.height::<true, true>(&at, q, p, 16, coast, &rows, &mut fields);
        let middle = self.height::<false, true>(&at, q, p, 13, coast, &rows, &mut fields);
        let coarse = self.height::<false, true>(&at, q, p, 9, coast, &rows, &mut fields);
        let height = match detail {
            0..=9 => coarse,
            13 => middle,
            16 => fine,
            _ => self.height::<false, true>(&at, q, p, detail, coast, &rows, &mut fields),
        };
        (height, [coarse, middle, fine], fields)
    }

    #[inline]
    fn rows(&self, at: &Spot) -> [[Texel; 4]; 4] {
        let first = self.index(at.f, at.ti - 1, at.tj - 1);
        std::array::from_fn(|b| {
            let row = first + b * self.stride;
            self.map[row..row + 4].try_into().unwrap()
        })
    }

    fn face_fit_weight(&self, at: &Spot) -> i64 {
        let last = self.texels as i64 - 1;
        let edge = |i, t| {
            if i == 0 {
                corner(t)
            } else if i == last {
                corner(Q - t)
            } else {
                Q
            }
        };
        edge(at.ti, at.x) * edge(at.tj, at.y) >> 16
    }

    /// The map between the texels: the maps' curve and cut.
    #[inline]
    fn base(&self, at: &Spot, rows: &[[Texel; 4]; 4], beds: bool) -> i64 {
        let (qi, qj) = (at.x, at.y);
        let mut h = curve(
            std::array::from_fn(|b| curve(rows[b].map(|t| i64::from(t.h)), qi)),
            qj,
        );
        if h.abs() < COAST_FIT_LIMIT_MM {
            h = coastal_base(rows, qi, qj, h, self.face_fit_weight(at));
        }
        // The map-only levels retain drainage cuts. Detailed posts get their
        // channels from the connected river courses.
        let cuts = if beds { 0 } else { (rows[1][1].link >> 4) & 3 };
        if cuts != 0 {
            let t = |b: usize, a: usize| i64::from(rows[b][a].h);
            for (bit, x, from, to) in [(1, qi, t(1, 1), t(2, 2)), (2, Q - qi, t(1, 2), t(2, 1))] {
                let (sum, off) = (x + qj, (x - qj).abs());
                if cuts & bit == 0 {
                    continue;
                }
                // The channel's half width: 0 at the two texels, five eighths of the greatest that has room in the middle, no crease.
                let p = (sum * (2 * Q - sum)) >> 18;
                let room = (2 * p * (Q + p)) >> 16;
                if off < room {
                    let line = from + (((to - from) * sum) >> 17);
                    let u = off * Q / room;
                    let share = Q - ((u * u) >> 16);
                    let over = (h - line).max(0);
                    h -= ((over * over / (over + 1_000)) * ((share * share) >> 16)) >> 16;
                }
            }
        }
        h
    }
    /// Ground slope in Q18 from the map and its large pieces.
    #[inline]
    fn terrain_slope(&self, at: &Spot, rows: &[[Texel; 4]; 4], ex: i64, ey: i64) -> i64 {
        let (qi, qj) = (at.x, at.y);
        let h = |b: usize, a: usize| i64::from(rows[b][a].h);
        let between = |p: i64, q: i64, r: i64, s: i64| {
            ((p * (Q - qi) + q * qi) / Q * (Q - qj) + (r * (Q - qi) + s * qi) / Q * qj) / Q
        };
        // Convert the map and piece slopes to 1/1,024 with 8 more
        // bits so the small-piece strength does not change in visible steps.
        let mx = between(
            h(1, 2) - h(1, 0),
            h(1, 3) - h(1, 1),
            h(2, 2) - h(2, 0),
            h(2, 3) - h(2, 1),
        ) * 256
            / self.slope_run_m
            + ex * 8 / 5;
        let my = between(
            h(2, 1) - h(0, 1),
            h(2, 2) - h(0, 2),
            h(3, 1) - h(1, 1),
            h(3, 2) - h(1, 2),
        ) * 256
            / self.slope_run_m
            + ey * 8 / 5;
        // True spherical slope magnitude ||∇h|| in Q18 via G^-1 at `at.tangents`.
        let (u, v) = (at.tangents[0] >> 15, at.tangents[1] >> 15);
        let one = 1i64 << 15;
        let (uu, vv) = (one + ((u * u) >> 15), one + ((v * v) >> 15));
        let uv = (u * v) >> 15;
        let w = uu + vv - one;
        let (cx, cy) = (
            (mx >> 4).clamp(-(64 << 14), 64 << 14),
            (my >> 4).clamp(-(64 << 14), 64 << 14),
        );
        let quad = ((vv * cx * cx + 2 * uv * cx * cy + uu * cy * cy) >> 15).max(0);
        (root::floor_sqrt((quad * w / ((uu * vv) >> 15)) as u64) as i64) << 4
    }

    fn clear_seabed(&self, at: &Spot, rows: &[[Texel; 4]; 4]) -> bool {
        let side = self.texels / PIECE_SPACING;
        let cell =
            (at.f * side + at.tj as usize / PIECE_SPACING) * side + at.ti as usize / PIECE_SPACING;
        self.clear_of_pieces.get(cell).copied().unwrap_or(false)
            && rows
                .iter()
                .flatten()
                .all(|t| t.link & (LAKE | rivers::LINK) == 0)
    }

    fn fine_roughness(&self, p: [i64; 3], amp: i64, fine_k: i64, down: i64) -> i64 {
        let strength = octave_strength(amp, fine_k);
        let roughness = self.roughness.sample_at::<15>(p) * ROUGHNESS_MM >> 22;
        ((roughness * strength / (64 << 8)) * down) >> 16
    }

    /// The ground in millimetres at a shifted place on a face.
    fn height<const FIELDS: bool, const LAND: bool>(
        &self,
        at: &Spot,
        p: [i64; 3],
        body_place: [i64; 3],
        detail: u8,
        coast: i64,
        rows: &[[Texel; 4]; 4],
        fields: &mut crate::SurfaceFields,
    ) -> i64 {
        let (f, ti, tj, qi, qj) = (at.f, at.ti, at.tj, at.x, at.y);
        // The two nearest coarser levels retain the large pieces and beds.
        let detail = if detail == 10 || detail == 11 {
            12
        } else {
            detail
        };
        let base = self.base(at, rows, detail >= 12);
        if detail < 12 || base <= -900_000 {
            return base;
        }
        let [si, sj] = [qi, qj].map(|t| (t * t * (3 * Q - 2 * t)) >> 32);
        let mix_corner = |near: [Texel; 4], get: fn(&Texel) -> u8| {
            let v = near.map(|t| i64::from(get(&t)));
            ((v[0] * (Q - si) + v[1] * si) * (Q - sj) + (v[2] * (Q - si) + v[3] * si) * sj) >> 24
        };
        let near = [rows[1][1], rows[1][2], rows[2][1], rows[2][2]];
        if !FIELDS
            && base < -(shore::COAST_WINDOW_MM + 4 * ROUGHNESS_MM)
            && self.clear_seabed(at, rows)
        {
            // This deep, only the fine roughness can change a bare seabed.
            if detail < 18 {
                return base;
            }
            let down = smooth16(mix_corner(near, |t| t.over), 3);
            if down == 0 {
                return base;
            }
            let far = self.field[0].sample_at::<22>(p);
            let mid = self.field[1].sample_at::<20>(p);
            let fine_k = fine_strength(((2 * mid - far) >> 5).clamp(-Q, Q));
            let roughness = self.fine_roughness(p, mix_corner(near, |t| t.amp), fine_k, down);
            let share = noise::smooth16(base, -900_000, -620_000);
            return base + (roughness * share >> 16);
        }
        let mid = self.field[1].sample_at::<20>(p);
        let (mut big_choices, mut small) = ([PieceHit::default(); 4], [PieceHit::default(); 4]);
        // Keep the broad part of the small sheets at mid-distance. The narrow
        // ribs need the finer tiles, whose spacing is below the sheet spacing.
        let small_mip = match detail {
            REFERENCE_DETAIL.. => 0,
            19..=20 => 1,
            18 => 2,
            _ => 3,
        };
        let mb = u32::from(15u8.saturating_sub(detail));
        let nb = self.gather::<false>(f, (ti << 16) + qi, (tj << 16) + qj, &mut big_choices);
        let ns = if u32::from(detail) >= 12 + SMALL_SCALE_SHIFT {
            self.gather::<true>(f, (ti << 16) + qi, (tj << 16) + qj, &mut small)
        } else {
            0
        };
        // Read all selected sheet windows before computing the river and relief laws.
        let big: ArrayVec<SheetSample, 4> = big_choices[..nb]
            .iter()
            .map(|hit| self.read_piece::<true>(f, hit, mb, 24))
            .collect();
        let small: ArrayVec<SheetSample, 4> = small[..ns]
            .iter()
            .map(|hit| self.read_piece::<false>(f, hit, small_mip, 24 << SMALL_SCALE_SHIFT))
            .collect();
        // Slow fields vary the strength of the large and small pieces across kilometres.
        let far = self.field[0].sample_at::<22>(p);
        let v = ((2 * far + mid) >> 5).clamp(-Q, Q);
        let w = ((2 * mid - far) >> 5).clamp(-Q, Q);
        let fine_k = fine_strength(w);
        let beds = self.rivers::<FIELDS>(at, p, rows, base, Q + v / 4, Q - coast);
        let base = beds.base;
        let links = near[0].link | near[1].link | near[2].link | near[3].link;
        let (near, lake) = if links & LAKE != 0 {
            let lake = lake_at(near, qi, qj);
            let relief = near.map(|t| Texel {
                over: t.river_room(),
                amp: t.amplitude(),
                ..t
            });
            (relief, lake)
        } else {
            (near, None)
        };
        // Smooth from texel to texel: these scale tens of metres of relief, and a straight mix bends on every line of the lattice.
        let mix = |get: fn(&Texel) -> u8| {
            // With 8 more places than the bytes have: whole steps of amp (1/64 of the relief) drew lines along its contours.
            mix_corner(near, get)
        };
        let over = mix(|t| t.over);
        // Relief above the base comes back up to 60 m over the river, relief below it up to 20 m.
        let (up, down) = (smooth16(over, 1), smooth16(over, 3));
        let amp = mix(|t| t.amp);
        // On gentle ground the relief of the stamps is lowered with the map's slope (down to a quarter): fewer pits. And 0.6 to
        // 1.2 times over kilometres.
        let strength = big_strength(amp, v);
        let [d, ex, ey] = self
            .blend_pieces::<true>(&big)
            .map(|x| (x * strength) >> 16);
        // What stands above the base is bent over (half at 600 m): crests lose their needles, gullies keep their depth.
        let d = if d > 0 {
            d * CREST_HALF_MM / (CREST_HALF_MM + d)
        } else {
            d
        };
        let mut d = if d > 0 {
            beds.over((d * up) >> 16)
        } else {
            (d * down) >> 16
        };
        // no hollow far below what the ground here can drain to, the lowest of the texels around: a piece whose valleys lie where the
        // map has none dug pits up to 320 m deep. The four lows (each of 3 x 3 texels) are mixed as `amp` is, so this has no step.
        let depth = || {
            let h = |b: usize, a: usize| i64::from(rows[b][a].h);
            let triple: [[i64; 2]; 4] = std::array::from_fn(|b| {
                let m = h(b, 1).min(h(b, 2));
                [m.min(h(b, 0)), m.min(h(b, 3))]
            });
            let low = |b: usize, a: usize| triple[b][a].min(triple[b + 1][a]).min(triple[b + 2][a]);
            let low = ((low(0, 0) * (Q - si) + low(0, 1) * si) / Q * (Q - sj)
                + (low(1, 0) * (Q - si) + low(1, 1) * si) / Q * sj)
                / Q;
            (base - low).max(0) * HOLLOW_ROOM_Q8 / 256 + HOLLOW_ROOM_MM
        };
        let mut depth_mm = None;
        let mut limited = |d: i64| {
            if d >= 0 {
                return d;
            }
            // Not on a face's edge: the two faces see other texels around it, and the ground then had a step of up to 30 m there.
            let n = self.texels as i64;
            let inside = ((ti << 16) + qi)
                .min((n - ti << 16) - qi)
                .min((tj << 16) + qj)
                .min((n - tj << 16) - qj)
                .clamp(0, Q);
            let inside = (inside * inside * (3 * Q - 2 * inside)) >> 32;
            if inside == 0 {
                return d;
            }
            d + (((-rivers::under(-d, *depth_mm.get_or_insert_with(depth)) - d) * inside) >> 16)
        };
        // The great and the small pieces each by itself: together, a great one held at its limit took the small one's ribs with it, and the
        // walls of the valleys were smooth.
        d = limited(d);
        if d < 0 {
            d = -beds.below(-d)
        }
        // Dry relief also uses this slope where the small piece is absent.
        let slope = if ns > 0 || detail >= 16 {
            self.terrain_slope(at, rows, ex, ey)
        } else {
            0
        };
        // Steep walls get stronger small ribs and gullies.
        let steep_here = noise::smooth16(slope, 358 << 8, (358 + 460) << 8);
        if ns > 0 {
            // A small piece uses the same sheets at one eighth of their height.
            let mut tiny = (self.blend_pieces::<false>(&small)[0] * small_amp(amp))
                >> (14 + SMALL_SCALE_SHIFT);
            tiny = (tiny * fine_k) >> 16;
            let share = (slope * 256 / SMALL_FULL_SLOPE_Q10).clamp(
                amp.clamp(SMALL_SLOPE_FLOOR_Q8[0] << 8, SMALL_SLOPE_FLOOR_Q8[1] << 8),
                Q,
            );
            tiny = (tiny * small_wall_strength(share, steep_here)) >> 16;
            if tiny > 0 {
                tiny = tiny * SMALL_CREST_HALF_MM / (SMALL_CREST_HALF_MM + tiny)
            }
            // Beside a river they come back where the great stamps may stand some 30 m high.
            tiny = (tiny * if tiny > 0 { up } else { down }) >> 16;
            tiny = (tiny * beds.share(SMALL_RIVER_FADE_MM)) >> 16;
            d += limited(tiny);
        }
        if FIELDS {
            fields.flow = (mix(|t| t.water) >> 8) as u8;
            fields.meso = ((far + mid) >> 17) as i8;
            fields.over_river_mm = (over * 60_000 / (255 << 8)) as u32;
            if let Some(lake) = lake {
                fields.lake_level_mm = Some(lake.level as i32);
                fields.lake_shore = (noise::smooth16(lake.weight, 0, Q / 3) * 255 >> 16) as u8;
            }
            fields.bed_distance_mm = beds.distance_mm;
            fields.wall_q16 = steep_here as u32;
            fields.relief_q16 = strength as u32;
            fields.landscape = big_choices[..nb]
                .iter()
                .max_by_key(|pick| pick.weight)
                .map(|pick| self.pieces.landscapes[(pick.piece >> 16) as usize]);
        }
        let mut fine = 0;
        if detail >= 18 && down > 0 {
            fine = self.fine_roughness(p, amp, fine_k, down);
        }
        // Fine roughness returns within four metres of the bank.
        fine = (fine * beds.share(4_000)) >> 16;
        if detail >= 16 {
            let spacing = self.finest_post_mm << REFERENCE_DETAIL.saturating_sub(detail);
            let dry = self.dry_relief::<FIELDS>(
                at,
                body_place,
                &beds,
                base + d,
                slope,
                [far, mid],
                spacing,
            );
            fine += dry.height_mm;
            if FIELDS {
                fields.dune = dry.dune;
                fields.riser = dry.riser;
                fields.bench = dry.bench;
                fields.granite = dry.granite;
            }
        }
        // Keep fine relief from crossing the waterline on low shores.
        let share = if base < -620_000 {
            noise::smooth16(base, -900_000, -620_000)
        } else if base.abs() >= SHORE_FADE_MM {
            Q
        } else {
            noise::smooth16(base.abs(), 0, SHORE_FADE_MM)
        };
        let mut shore = 0;
        let share = lake.map_or(share, |lake| {
            let near_water = Q - noise::smooth16((base - lake.level).abs(), 0, SHORE_FADE_MM);
            let bank = noise::smooth16(lake.weight, 0, Q / 3) * near_water >> 16;
            let bank_noise = self.lake_bank.sample_at::<17>(body_place);
            let fitted = radial_fit(rows, qi, qj).0;
            let ledge = (fitted - base).clamp(-7500, 7500) * self.face_fit_weight(at) >> 17;
            let shelves = ((bank_noise * 2100 + mid * 1450) >> 22) + ledge;
            shore = (shelves * bank >> 16) * beds.share(10_000) >> 16;
            share.min(Q - bank)
        });
        let stack = if detail >= 15 {
            self.sea_stacks(at, rows, body_place, base, coast, [far, mid])
        } else {
            0
        };
        let height = base + ((d + fine) * share >> 16) + shore + stack - beds.cut;
        let height = height
            + self.shore_detail(
                at,
                rows,
                body_place,
                height,
                lake.map_or(0, |lake| lake.weight),
                &beds,
                detail,
            );
        if FIELDS && stack > 0 {
            let exposed = (noise::smooth16(height, 1000, 9000) * 255) >> 16;
            fields.granite = fields.granite.max(exposed as u8);
        }
        if detail >= 16
            && slope < marsh::MAX_GRADE
            && (over < 11_000 || base.abs() < 7800 || lake.is_some())
            && !self.land.is_empty()
        {
            let (h, wet, creek) = self.floodplain(
                at,
                body_place,
                [base, height],
                slope,
                lake,
                &beds,
                over,
                LAND.then_some(&*fields),
            );
            if FIELDS {
                fields.marsh = wet;
                fields.marsh_level_mm = creek;
            }
            h
        } else {
            height
        }
    }
}

/// The nine nodes compared first (a lower bound of the whole misfit), then the rest.
fn order() -> [usize; 49] {
    let first = [0, 3, 6, 21, 24, 27, 42, 45, 48];
    let mut out = [0; 49];
    let mut n = 0;
    for k in first
        .into_iter()
        .chain((0..49).filter(|k| !first.contains(k)))
    {
        out[n] = k;
        n += 1;
    }
    out
}
fn choose_slices(n_top: usize) -> usize {
    if n_top >= 2048 {
        24
    } else if n_top >= 1024 {
        12
    } else {
        6
    }
}

pub(crate) struct CachedGround {
    pub(crate) map: Vec<Texel>,
    pub(crate) tilt: Vec<u8>,
    pub(crate) rain: Vec<u8>,
    pub(crate) land: Vec<u8>,
    pub(crate) choice: Vec<u32>,
}

impl Ground {
    /// Total weighted progress units reported by [`Ground::build_with_progress`] for lattice level `k`.
    pub(crate) fn bake_steps(k: u8) -> u32 {
        let n_top = 1usize << (k - TEXEL_SHIFT);
        let levels = (maps::STEP_COUNTS.len() as u32 - 1).min(n_top.ilog2() - 2);
        let mut total = 0u32;
        for l in 0..=levels {
            let u = 1u32 << (2 * l);
            total += 6 * u; // causes_of
            if l == 0 {
                total += 4 * (maps::grid_slices(n_top / 4) as u32 + 1); // Basins
            }
            total += 2 * u; // shores + flood/refine
            total += 3 * maps::STEP_COUNTS[l as usize] as u32 * u; // erosion steps
        }
        let u_top = 1u32 << (2 * levels);
        let q_top = (u_top / 4).max(1);
        let h_top = (u_top / 2).max(1);
        total += 3 * u_top + 6 * q_top; // mouths
        total += u_top; // cut + h + water
        total += u_top + 5 * q_top; // coast
        total += u_top; // kl + amp + ends
        total += 2 * u_top + 12 * h_top; // load_maps (map+ghost, links, over)
        total += 13 * u_top; // choose (tables+groups, piece matching)
        total
    }

    #[cfg(test)]
    pub(crate) fn build(seed: u64, body: Body, k: u8, pieces: Arc<Pieces>, threads: usize) -> Self {
        Self::build_with_progress(seed, body, k, pieces, threads, &crate::progress::NoProgress)
            .expect("uncancellable ground build")
    }

    pub(crate) fn build_with_progress(
        seed: u64,
        body: Body,
        k: u8,
        pieces: Arc<Pieces>,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<Self, BakeError> {
        let n_top = 1usize << (k - TEXEL_SHIFT);
        let levels = (maps::STEP_COUNTS.len() as u32 - 1).min(n_top.ilog2() - 2);
        let u_top = 1u32 << (2 * levels);
        let baked =
            maps::build_with_progress(seed, body.id, body.radius_m, n_top, threads, progress)?;
        let mut ground = Self::new(seed, body, baked.n, baked.w, pieces);
        let landscapes = ground.load_maps(baked, threads, u_top, progress)?;
        ground.choose(&landscapes, threads, u_top, progress)?;
        Ok(ground)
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
        let texels = 1usize << (k - TEXEL_SHIFT);
        let stride = texels + 3;
        let mut ground = Self::new(seed, body, texels, stride, pieces);
        ground.map = cached.map;
        ground.tilt = cached.tilt;
        ground.rain = cached.rain;
        ground.land = cached.land;
        ground.init_sand();
        ground.choice = cached.choice;
        ground.mark_clear_cells();
        ground.init_piece_tables(threads, progress)?;
        Ok(ground)
    }

    pub(crate) fn pieces(&self) -> &Arc<Pieces> {
        &self.pieces
    }

    pub(crate) fn land_map(&self) -> &[u8] {
        &self.land
    }

    pub(crate) fn cached_arrays(&self) -> (&[Texel], &[u8], &[u8], &[u32]) {
        (&self.map, &self.tilt, &self.rain, &self.choice)
    }

    pub(crate) fn map_amplitude(&self, place: [i64; 3]) -> u8 {
        let (_, at, _) = self.map_place(place);
        self.map[self.index(at.f, at.ti, at.tj)].amplitude()
    }

    pub(crate) fn climate_texel(&self, place: [i64; 3]) -> (i32, u8, u8) {
        let (_, at, _) = self.map_place(place);
        let i = at.ti + i64::from(at.x >= Q / 2);
        let j = at.tj + i64::from(at.y >= Q / 2);
        let side = self.texels / RAIN_TILE;
        // The last rain tile covers the positive edge texel too.
        let [x, y] = [i, j].map(|t| (t as usize / RAIN_TILE).min(side - 1));
        let rain = self.rain[(at.f * side + y) * side + x];
        let texel = self.map[self.index(at.f, i, j)];
        let river = if texel.link & rivers::LINK == 0 {
            0
        } else {
            texel.water
        };
        (texel.h, rain, river)
    }

    pub(crate) fn map_digest(&self) -> [u8; 32] {
        let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen planet map v1");
        hash.update(&(self.texels as u32).to_le_bytes());
        // Pack each row including its ghost texels in face order.
        let mut row = vec![0; self.stride * 9];
        for (texels, tilts) in self
            .map
            .chunks_exact(self.stride)
            .zip(self.tilt.chunks_exact(self.stride))
        {
            for ((bytes, texel), tilt) in row.chunks_exact_mut(9).zip(texels).zip(tilts) {
                bytes[..4].copy_from_slice(&texel.h.to_le_bytes());
                bytes[4..].copy_from_slice(&[
                    texel.over,
                    texel.amp,
                    texel.water,
                    texel.link,
                    *tilt,
                ]);
            }
            hash.update(&row);
        }
        hash.update(&self.rain);
        *hash.finalize().as_bytes()
    }
}

#[cfg(test)]
mod regression;

#[cfg(test)]
mod pin {
    //! Fixed-point spline vectors for the four-texel reader.
    use super::{Body, Ground, Pieces, Q, RAIN_TILE, Spot, Texel, curve, rivers};
    use crate::{
        PostAddr,
        planet::{CORPUS_RADIUS_M, CORPUS_SEED},
    };
    use std::sync::Arc;

    #[test]
    fn coastal_slope_changes_smoothly_at_a_map_line() {
        let body = Body {
            id: 0,
            radius_m: 1_000_000,
            sea_mm: 0,
            relief_q16: 65_536,
        };
        let ground = Ground::new(1, body, 16, 19, Arc::new(Pieces::sample()));
        // A shallow shore backed by a much steeper inland slope.
        let row = [-82_000, -18_000, 3_000, 9_000, 150_000].map(|h| Texel {
            h,
            ..Texel::default()
        });
        let left = [row[..4].try_into().unwrap(); 4];
        let right = [row[1..].try_into().unwrap(); 4];
        let t = Q / 32;
        let base = |rows, ti, x| {
            let at = Spot {
                f: 0,
                ti,
                tj: 5,
                x,
                y: Q / 2,
                tangents: [0; 2],
            };
            ground.base(&at, rows, false)
        };
        let [a, b, c] = [Q - 2 * t, Q - t, Q].map(|x| base(&left, 5, x));
        let [d, e] = [t, 2 * t].map(|x| base(&right, 6, x));
        assert_eq!(c, base(&right, 6, 0));
        let (before, after) = (a - 2 * b + c, c - 2 * d + e);
        assert!(before.abs_diff(after) <= 24, "{before} vs {after} mm");
    }

    #[test]
    fn body_id_keys_maps_and_posts() {
        let pieces = Arc::new(Pieces::sample());
        let ground = |id| {
            let body = Body {
                id,
                radius_m: CORPUS_RADIUS_M,
                sea_mm: 0,
                relief_q16: 65_536,
            };
            Ground::build(CORPUS_SEED, body, 14, Arc::clone(&pieces), 1)
        };
        let sample = |ground: &Ground| {
            let at = PostAddr::new(0, 0, 8, 77, 134);
            (
                ground.map[ground.index(0, 5, 8)].h,
                ground.post(at.place(CORPUS_RADIUS_M), 21),
            )
        };
        let a = sample(&ground(0));
        let b = sample(&ground(1));
        assert_eq!(a, (777_696, 907_548));
        assert_ne!(a.0, b.0);
        assert_ne!(a.1, b.1);
    }

    #[test]
    fn climate_reads_the_posts_texels() {
        let body = Body {
            id: 0,
            radius_m: CORPUS_RADIUS_M,
            sea_mm: 0,
            relief_q16: 65_536,
        };
        let ground = Ground::build(CORPUS_SEED, body, 14, Arc::new(Pieces::sample()), 1);
        let n = ground.texels as i64;
        let rain_side = ground.texels / RAIN_TILE;
        let height = |f, i, j| ground.map[ground.index(f, i, j)].h;
        let classify = |post: PostAddr| {
            let place = post.place(body.radius_m);
            let (shifted, _, _) = ground.map_place(place);
            let at = ground.on_face(shifted, Ground::home(shifted));
            let [a, b] = [at.x, at.y].map(|fraction| usize::from(fraction >= Q / 2));
            let texel = ground.rows(&at)[1 + b][1 + a];
            let (i, j) = (at.ti + a as i64, at.tj + b as i64);
            (at, texel, i, j)
        };
        let ridge = (0..=256)
            .step_by(4)
            .flat_map(|y| {
                [
                    PostAddr::new(0, 0, 8, 256, y),
                    PostAddr::new(0, 0, 8, y, 256),
                ]
            })
            .find(|&post| {
                let (at, texel, i, j) = classify(post);
                (i == n || j == n)
                    && texel.link & rivers::LINK == 0
                    && [(1, 0), (0, 1)].into_iter().any(|(di, dj)| {
                        texel.h > height(at.f, i - di, j - dj)
                            && texel.h > height(at.f, i + di, j + dj)
                    })
            })
            .expect("an edge ridge post");
        let river = (0..=256)
            .step_by(4)
            .flat_map(|y| {
                (0..=256)
                    .step_by(4)
                    .map(move |x| PostAddr::new(0, 0, 8, x, y))
            })
            .find(|&post| {
                let (_, texel, _, _) = classify(post);
                texel.link & rivers::LINK != 0 && texel.water != 0
            })
            .expect("a river post");
        let expected = [ridge, river].map(|post| {
            let (at, texel, i, j) = classify(post);
            let tile = |x: i64| x.min(n - 1) as usize / RAIN_TILE;
            let rain = ground.rain[(at.f * rain_side + tile(j)) * rain_side + tile(i)];
            let flow = if post == ridge {
                assert!(i == n || j == n);
                assert!([(1, 0), (0, 1)].into_iter().any(|(di, dj)| {
                    texel.h > height(at.f, i - di, j - dj) && texel.h > height(at.f, i + di, j + dj)
                }));
                assert_eq!(texel.link & rivers::LINK, 0);
                0
            } else {
                assert_ne!(texel.link & rivers::LINK, 0);
                assert_ne!(texel.water, 0);
                texel.water
            };
            (texel.h, rain, flow)
        });
        let actual = [ridge, river].map(|post| ground.climate_texel(post.place(body.radius_m)));
        assert_eq!(actual, expected);
    }

    #[test]
    fn piece_metric_table_is_symmetric_and_bounded() {
        let side = super::PIECE_METRIC_MAX_SIDE;
        let (fwd, inv) = super::build_piece_metrics(side);
        let q = (1u32 << super::PIECE_METRIC_SHIFT) as f64;
        for iy in 0..side {
            for ix in 0..side {
                let m = fwd[iy * side + ix];
                let mx = fwd[iy * side + (side - 1 - ix)];
                let my = fwd[(side - 1 - iy) * side + ix];
                let mt = fwd[ix * side + iy];
                assert_eq!(mx, [m[0], -m[1], m[2], 0]);
                assert_eq!(my, [m[0], -m[1], m[2], 0]);
                assert_eq!(mt, [m[2], m[1], m[0], 0]);
                let row0 = (i32::from(m[0]).abs() + i32::from(m[1]).abs()) as f64 / q;
                let row1 = (i32::from(m[1]).abs() + i32::from(m[2]).abs()) as f64 / q;
                assert!(
                    row0.max(row1) * 72.0 < 79.0,
                    "sheet overflow risk at ({ix},{iy})"
                );
                let im = inv[iy * side + ix];
                let p00 = (i64::from(m[0]) * i64::from(im[0]) + i64::from(m[1]) * i64::from(im[1]))
                    as f64
                    / (q * q);
                let p01 = (i64::from(m[0]) * i64::from(im[1]) + i64::from(m[1]) * i64::from(im[2]))
                    as f64
                    / (q * q);
                let p11 = (i64::from(m[1]) * i64::from(im[1]) + i64::from(m[2]) * i64::from(im[2]))
                    as f64
                    / (q * q);
                assert!((p00 - 1.0).abs() < 1e-3 && p01.abs() < 1e-3 && (p11 - 1.0).abs() < 1e-3);
            }
        }
    }

    #[test]
    fn vectors() {
        assert_eq!(
            [0, Q / 4, Q / 2, Q].map(|t| curve([0, 1000, 2000, 3000], t)),
            [1000, 1250, 1500, 2000]
        );
        assert_eq!(
            [0, Q / 4, Q / 2, Q].map(|t| curve([2000, 0, 1000, -1000], t)),
            [0, 156, 500, 1000]
        );
    }
}
