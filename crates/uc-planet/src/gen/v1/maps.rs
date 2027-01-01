//! Plate uplift, climate and drainage on six connected faces.
mod lakes;
use crate::{
    BakeError, Progress,
    climate::{RAIN_TILE, UNIT, UNITS_PER_RAIN_STEP, winds},
    hash::{body_seed, mix, seed_stream as stream},
    noise::{Noise, ONE, smooth16 as smooth},
    paint::RockKind,
    progress::{check, slice_weight, tick},
};
use std::collections::{HashMap, HashSet};
use std::sync::atomic::{
    AtomicBool, AtomicI32, AtomicI64, AtomicU8, AtomicU32, AtomicU64, AtomicUsize, Ordering::*,
};

const HU: i64 = 64_000; // height units a metre: 2^-6 mm
const NODONE: i32 = i32::MIN;
const FLOODED: u8 = 8;
const BASIN: u8 = 64;

/// Number of erosion steps, from the coarsest grid to the finest.
pub(super) const STEP_COUNTS: [usize; 5] = [120, 60, 30, 14, 7];

/// Number of sequential progress slices used for row-parallel map stages at grid width `n`.
pub(super) fn grid_slices(n: usize) -> usize {
    if n >= 2048 {
        24
    } else if n >= 1024 {
        12
    } else if n >= 512 {
        6
    } else {
        1
    }
}
/// Erodibility times the duration of a step, Q16 by grid.
const EROSION_STEP_Q16: [i64; 5] = [32_768, 39_321, 52_428, 65_536, 65_536];
/// Percentage of crust below the initial shoreline.
const SEA_PERCENT: usize = 55;
/// A separate sea covers at least this many millionths of the sphere.
const MIN_SEA_PPM: i64 = 1000;
/// Zero-based grid at which the surface and causes first shift in place.
const WARP_LEVEL: u32 = 2;
/// Amplitude in kilometres of the shift applied to the finer grids.
const WARP_KM: i64 = 40;
/// Number of isolated volcanoes.
const VOLCANOES: u64 = 5;
/// Creep fades as the water approaches this many texels, Q8 at the finest grid.
const CREEP_WATER_Q8: u64 = 8 << 8;
/// Fraction of the height difference that creeps in a step, Q16.
const CREEP_Q16: i64 = 39_321;
/// Hillsides erode less below this many texels of flow, Q8 at the finest grid.
const HILLSIDE_WATER_Q8: u64 = 14 << 8;
/// Uplift applied in a step, as a fraction in Q16.
const UPLIFT_Q16: i64 = 36_044;
/// Sediment deposition coefficient in Q16.
const DEPOSITION_Q16: i64 = 52_428;
/// Fraction of the landscape's nominal angle-of-rest slope in Q16.
const TALUS_Q16: i64 = 36_700;
/// Maximum fraction of uplift lost to frost in Q8.
const FROST_UPLIFT_DROP_Q8: i64 = 60;
/// Sea advances over this many metres at low shores.
const DROWN_M: i64 = 15;
/// Fraction of nearby uplift applied to foothills, Q8.
const FOOTHILL_UPLIFT_Q8: i64 = 110;
/// Variation in uplift at wavelengths of 2 to 33 km, Q16.
const ROUGH_UPLIFT_Q16: i64 = 60_000;
/// Amplitude of the first surface's plains swells in metres.
const PLAINS_SWELL_M: i64 = 400;
/// Uplift of the swells during erosion, millimetres per unit step.
const UPLIFT_SWELL_MM: i64 = 14_000;
/// Minimum flow, in texels, for diagonal channels through a map cell.
const CUT_WATER_TEXELS: u64 = 4;

#[inline]
fn gnoise(stream: u64, place: [i64; 3], wavelength: u32) -> i64 {
    Noise::new(stream, wavelength).sample(place)
}
/// Sum of octaves, each half of the one before it.
fn fbm(s: u64, p: [i64; 3], hi: u32, lo: u32) -> i64 {
    (lo..=hi)
        .rev()
        .enumerate()
        .map(|(i, m)| gnoise(s.wrapping_add(m as u64 * 0x9E37_79B9), p, m) >> i)
        .sum()
}
#[derive(Clone)]
struct Pair {
    bis: [i64; 3],
    conv: [i64; 3],
    salt: u64,
}
struct Plates {
    site: Vec<[i64; 3]>,
    crust: Vec<bool>,
    pair: Vec<Vec<Pair>>,
}

fn norm30(v: [f64; 3]) -> [i64; 3] {
    let r = libm::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    [0, 1, 2].map(|k| libm::round(v[k] / r * (1i64 << 30) as f64) as i64)
}
fn cross(a: [f64; 3], b: [f64; 3]) -> [f64; 3] {
    [
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    ]
}
fn unit(s: u64, i: u64) -> [f64; 3] {
    let mut k = 0u64;
    loop {
        let v = [0, 1, 2]
            .map(|x| (mix(s ^ (i * 4096 + k * 4 + x)) >> 11) as f64 / (1u64 << 52) as f64 - 1.0);
        let r = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if r > 0.01 && r <= 1.0 {
            return norm30(v).map(|x| x as f64 / (1i64 << 30) as f64);
        }
        k += 1;
    }
}
impl Plates {
    fn new(s: u64, n: usize, land_q16: u64) -> Self {
        // Mitchell's best of twelve, so that no two centres stand close.
        let mut site: Vec<[f64; 3]> = vec![];
        for i in 0..n as u64 {
            let best = (0..12)
                .map(|c| unit(s, i * 16 + c))
                .map(|v| {
                    let d = site
                        .iter()
                        .map(|w| v[0] * w[0] + v[1] * w[1] + v[2] * w[2])
                        .fold(-2.0, f64::max);
                    (d, v)
                })
                .fold((9.0, [0.0; 3]), |a, b| if b.0 < a.0 { b } else { a });
            site.push(best.1);
        }
        let spin: Vec<[f64; 3]> = (0..n as u64)
            .map(|i| {
                let r = 0.4 + 0.6 * (mix(s ^ (0x5151 + i)) >> 48) as f64 / 65536.0;
                unit(s ^ 0xABCD, i).map(|x| x * r)
            })
            .collect();
        let crust = (0..n as u64)
            .map(|i| (mix(s ^ (0x7777 + i)) >> 48) < land_q16)
            .collect();
        let pair = (0..n)
            .map(|a| {
                (0..n)
                    .map(|b| {
                        if a == b {
                            return Pair {
                                bis: [0; 3],
                                conv: [0; 3],
                                salt: 0,
                            };
                        }
                        let d = [0, 1, 2].map(|k| site[a][k] - site[b][k]);
                        let bis = norm30(d);
                        let nab = bis.map(|x| -(x as f64) / (1i64 << 30) as f64); // from a to b
                        let w = [0, 1, 2].map(|k| spin[a][k] - spin[b][k]);
                        let c = cross(nab, w); // ((w x P) . n) = P . (n x w)
                        let (lo, hi) = (a.min(b) as u64, a.max(b) as u64);
                        Pair {
                            bis,
                            conv: c.map(|x| libm::round(x * (1i64 << 30) as f64) as i64),
                            salt: mix(s ^ (lo * 64 + hi) ^ 0x3333),
                        }
                    })
                    .collect()
            })
            .collect();
        Plates {
            site: site.iter().map(|v| norm30(*v)).collect(),
            crust,
            pair,
        }
    }
}
fn dot30(a: [i64; 3], p: [i64; 3]) -> i64 {
    (a[0] * p[0] + a[1] * p[1] + a[2] * p[2]) >> 30
}

/// The rain's share behind and before mountains, on a coarse grid (256 = unchanged).
struct Shadow {
    n: usize,
    tab: Vec<i64>,
    fac: Vec<u16>,
}
struct World {
    r_m: i64,
    seed: u64,
    young: Plates,
    old: Plates,
    hot: Vec<[i64; 3]>,
    sea: i64,
    shadow: Option<Shadow>,
    basins: Option<Basins>,
    feet: Option<Shadow>,
}
/// What a texel is made of. `f`: young belt, old belt, volcanic, rift, cold, plateau.
#[derive(Clone, Copy, Default)]
struct Cause {
    pub hu: i32,
    pub rock: u16,
    pub rain: u16,
    pub talus: u8,
    pub f: [u8; 6],
    /// Low bits: rock kind. Bits 6 and 7: topographic and crust depressions.
    geology: u8,
}

impl Cause {
    fn filled(self) -> bool {
        self.geology & 128 != 0
    }

    fn rock_kind(self) -> usize {
        usize::from(self.geology & 3)
    }

    fn lake_basin(self) -> bool {
        self.geology & (128 | BASIN) != 0
    }
}

/// The lattice lines of a face with n intervals, as tangents in Q30.
pub(super) fn tab_of(n: usize) -> Vec<i64> {
    (0..=n as i64)
        .map(|k| libm::round(crate::lattice::coord(k, n as i64) * (1i64 << 30) as f64) as i64)
        .collect()
}
/// The face, the cell and the place in it (0..=256) of a point: comparisons with the table, no arc tangent.
fn locate(tab: &[i64], x: [i64; 3]) -> (usize, usize, usize, i64, i64) {
    locate_in(tab, x, 256)
}
/// The same with the place in the cell as 0..=one.
fn locate_in(tab: &[i64], x: [i64; 3], one: i64) -> (usize, usize, usize, i64, i64) {
    let n = tab.len() - 1;
    let ax = (0..3)
        .max_by_key(|&k| (x[k].abs(), std::cmp::Reverse(k)))
        .unwrap();
    let s = if x[ax] < 0 { -1 } else { 1 };
    let den = x[ax].abs().max(1);
    let coord = |v: i64| -> (usize, i64) {
        let u = (v << 30).div_euclid(den); // below 2^61
        let k = tab.partition_point(|&t| t <= u).clamp(1, n) - 1;
        (
            k,
            ((u - tab[k]) * one / (tab[k + 1] - tab[k])).clamp(0, one),
        )
    };
    let (i, a) = coord(x[(ax + 1) % 3]);
    let (j, b) = coord(s * x[(ax + 2) % 3]);
    (2 * ax + (s < 0) as usize, i, j, a, b)
}
impl Shadow {
    fn at(&self, p: [i64; 3]) -> i64 {
        let (f, i, j, a, b) = locate(&self.tab, p);
        let w = self.n + 3;
        let id = |i: usize, j: usize| self.fac[f * w * w + (j + 1) * w + i + 1] as i64;
        ((id(i, j) * (256 - a) + id(i + 1, j) * a) * (256 - b)
            + (id(i, j + 1) * (256 - a) + id(i + 1, j + 1) * a) * b)
            >> 16
    }
}

/// Per landscape (0 alpine, 1 glacial, 2 fluvial hills, 3 old rounded, 4 arid basin and range, 5 canyon and plateau, 6 volcanic,
/// 7 plain): the slope limit in 1/128, and the erodibility in 1/256.
const TALUS: [i64; 8] = [115, 128, 58, 49, 90, 180, 77, 38];
const ROCK: [i64; 8] = [256, 256, 256, 256, 200, 150, 256, 256];
/// Eight landscape weights sum to 255. Elevation also contributes to cold when known.
fn klass(f: [u8; 6], rain: i64, hu: i64, h_m: Option<i64>) -> [u8; 8] {
    let [bel, old, arc, rif, cold, plat] = f.map(|x| x as i64);
    let cold = match h_m {
        Some(h) => (cold + (smooth(h, 2000, 4200) * 255 >> 16)).min(255),
        None => cold,
    };
    let dry = ((230 - rain) * 2).clamp(0, 255);
    let mut s = [0i64; 8];
    s[0] = bel * (255 - cold) / 255;
    s[1] = (bel + old / 2 + 40).min(255) * cold / 255;
    s[3] = old * (255 - cold / 2) / 255;
    s[4] = (rif * (128 + dry / 2) / 255 + dry * 50 / 255).min(255);
    s[5] = plat * (128 + dry / 2) / 255;
    s[6] = arc;
    let top = bel.max(old).max(arc).max(plat).max(rif);
    s[2] = (hu / 250).clamp(0, 255) * (255 - top) / 255 * (255 - dry / 2) / 255;
    let sum: i64 = s.iter().sum();
    s[7] = (255 - sum).max(0) + 8;
    let total: i64 = s.iter().sum();
    let mut w = s.map(|x| (x * 255 / total) as u8);
    let rest = 255 - w.iter().map(|&x| x as i64).sum::<i64>();
    let big = (0..8)
        .max_by_key(|&k| (w[k], std::cmp::Reverse(k)))
        .unwrap();
    w[big] += rest as u8;
    w
}

const KM: i64 = 1024 * 1000;

impl World {
    fn new(seed: u64, r_m: i64) -> Self {
        let hot = (0..VOLCANOES)
            .map(|i| norm30(unit(stream(seed, 3), i)))
            .collect();
        World {
            r_m,
            seed,
            young: Plates::new(stream(seed, 1), 18, 30000),
            old: Plates::new(stream(seed, 2), 14, 65536),
            hot,
            sea: 0,
            shadow: None,
            basins: None,
            feet: None,
        }
    }
    /// Where a texel of the fine levels takes its causes and its first ground from: the place, shifted by up to some tens of km.
    /// Rivers that the coarse levels laid along the lattice's eight directions bend with it.
    fn warp(&self, p: [i64; 3]) -> [i64; 3] {
        let mut q = p;
        for x in 0..3 {
            q[x] += (fbm(stream(self.seed, 40 + x as u32), p, 27, 24) * (WARP_KM * KM)) >> 22;
        }
        let len = ((q[0] as i128 * q[0] as i128
            + q[1] as i128 * q[1] as i128
            + q[2] as i128 * q[2] as i128) as u128)
            .isqrt() as i128;
        let r = (self.r_m * 1024) as i128;
        [0, 1, 2].map(|k| (q[k] as i128 * r + len / 2).div_euclid(len) as i64)
    }
    /// The belts of one set of plates: "metres" of U/K, by the distance from the boundary and the speed of approach.
    fn belts(
        &self,
        pl: &Plates,
        p: [i64; 3],
        q: [i64; 3],
        along: i64,
        old: bool,
    ) -> (i64, i64, i64, i64, i64) {
        let r = self.r_m * 1024;
        let a = (0..pl.site.len())
            .max_by_key(|&k| (dot30(pl.site[k], q), std::cmp::Reverse(k)))
            .unwrap();
        let (mut hu, mut arc, mut band, mut bel, mut rif) = (0i64, 0i64, 0i64, 0i64, 0i64);
        for b in 0..pl.site.len() {
            if a == b {
                continue;
            }
            let pr = &pl.pair[a][b];
            let d = dot30(pr.bis, q);
            if d > 330 * KM {
                continue;
            }
            let c = (dot30(pr.conv, p) << 16) / r; // Q16 of the speed of approach, about -1..1
            let (ca, cb) = (pl.crust[a] || old, pl.crust[b] || old);
            let first = (pr.salt & 1 == 0) == (a < b); // which of two equals overrides
            if c > 0 {
                let s = smooth(c, 5000, 36000);
                let side = match (ca, cb) {
                    (true, false) => 65536,
                    (false, true) => 0,
                    _ => {
                        if first {
                            65536
                        } else if ca {
                            26000
                        } else {
                            0
                        }
                    }
                };
                if s == 0 || side == 0 {
                    continue;
                }
                // A belt 60 to 150 km wide, its trench or suture line, its foreland.
                let width = ((if old { 70 } else { 105 }) * KM * (65536 + (along * 45000 >> 22))
                    >> 16)
                    * (if side == 65536 { 65536 } else { 40000 })
                    >> 16;
                let off = if ca && cb { -(8 * KM) } else { 38 * KM };
                let x = ((d - off) << 16) / width;
                let prof = (smooth(x, 0, 15000) * (65536 - smooth(x, 40000, 65536))) >> 16;
                // Sheets thrust over each other: ridges along the belt, 24 to 34 km apart, that end and start anew.
                let ph = ((d << 16) / (29 * KM)) + (gnoise(pr.salt, p, 26) * 3 >> 7);
                let tri = ((ph & 0xFFFF) - 32768).abs() * 2;
                let sheet = 65536
                    - ((65536 - smooth(tri, 8000, 60000)) * (if old { 44000 } else { 30000 })
                        >> 16);
                let ph2 = ((d << 16) / (12 * KM))
                    + (gnoise(pr.salt ^ 5, p, 26) * 3 >> 7)
                    + (gnoise(pr.salt ^ 6, p, 24) >> 7);
                let fold = smooth(gnoise(pr.salt ^ 7, p, 26), -ONE / 4, ONE / 2);
                band += ((smooth(((ph2 & 0xFFFF) - 32768).abs() * 2, 8000, 58000) - 32768)
                    * (prof * s >> 16)
                    >> 16)
                    * fold
                    >> 16;
                let top = if ca || cb {
                    if old { 95 } else { 470 }
                } else {
                    260
                };
                hu += ((((prof * s >> 16) * side >> 16) * sheet >> 16) * top * 1000) >> 16;
                let fx = ((d - off - width * 7 / 8) << 16) / (90 * KM);
                if !old && fx > 0 && fx < 65536 {
                    hu -= ((smooth(fx, 0, 16000) * (65536 - smooth(fx, 20000, 65536)) >> 16)
                        * (s * side >> 16)
                        >> 16)
                        * 26_000
                        >> 16;
                }
                if !ca {
                    arc += (prof * s >> 16) * side >> 16;
                } else {
                    bel = bel.max((prof * s >> 16) * side >> 16);
                }
            } else if ca && cb && !old {
                let s = smooth(-c, 9000, 42000);
                // wider and narrower along the rift (6 to 26 km), and one shoulder high where the other is low, by turns: with even
                // ones it was a channel between twin ridges.
                let half = 15 * KM
                    + (gnoise(pr.salt ^ 8, p, 26) * (22 * KM) >> 22).clamp(-9 * KM, 11 * KM);
                let lean = gnoise(pr.salt ^ 9, p, 27) * if a < b { 1 } else { -1 };
                let high = (30_000 + (lean * 130_000 >> 22)).clamp(0, 100_000);
                hu += if d < half {
                    -(((65536 - smooth(d, half / 2, half)) * s >> 16) * 60_000 >> 16)
                } else {
                    ((65536 - smooth(d, half, 70 * KM)) * s >> 16) * (30_000 + high) >> 16
                };
                rif = rif.max((65536 - smooth(d, half, 90 * KM)) * s >> 16);
            }
        }
        (hu, arc, band, bel, rif)
    }
    /// `crust_only`: the crust field alone, the causes empty.
    fn causes(&self, p: [i64; 3], crust_only: bool) -> (Cause, i32) {
        let s = self.seed;
        let mut q = p;
        let mut q2 = p;
        for x in 0..3 {
            let w = fbm(stream(s, 10 + x as u32), p, 28, 24);
            q[x] += (w * (115 * KM)) >> 22;
            q2[x] += (fbm(stream(s, 20 + x as u32), p, 28, 25) * (150 * KM)) >> 22;
        }
        // Crust: a mean of the plates' own, over 130 km on each side of a boundary.
        let pl = &self.young;
        let dots: Vec<i64> = pl.site.iter().map(|v| dot30(*v, q)).collect();
        let top = *dots.iter().max().unwrap();
        let (mut num, mut den) = (0i64, 0i64);
        for (k, d) in dots.iter().enumerate() {
            let w = (top - d < 110 * KM)
                .then(|| (110 * KM - (top - d)) / KM)
                .unwrap_or(0);
            let w = w * w;
            den += w;
            num += if pl.crust[k] { w } else { -w };
        }
        // A volcano or two: a cone of uplift 34 km wide, an island where it stands in the sea.
        let r = self.r_m * 1024;
        let mut hot = 0i64;
        for v in &self.hot {
            let gap = r - dot30(*v, p);
            if gap < 0 || gap > KM {
                continue;
            }
            let x = 2 * gap * r / ((34 * KM) * (34 * KM) >> 16);
            hot = hot.max(65536 - smooth(x, 0, 65536));
        }
        let along = gnoise(stream(s, 31), p, 28);
        let (mut hu, arc, band, bel, rif) = self.belts(&self.young, p, q, along, false);
        let cont = num * (ONE * 42 / 100) / den
            + fbm(stream(s, 30), q2, 29, 20)
            + (arc * ONE * 55 / 100 >> 16)
            + (hot * ONE * 45 / 100 >> 16)
            + (bel * ONE * 40 / 100 >> 16);
        if crust_only {
            return (Cause::default(), cont.clamp(-(1 << 30), 1 << 30) as i32);
        }
        let (huo, _, band_o, belo, _) = self.belts(&self.old, p, q2, along, true);
        // Old ranges only well inside the land.
        let inland = smooth(cont, 0, ONE / 3);
        hu += huo * inland >> 16;
        let up = fbm(stream(s, 32), p, 28, 24) + ONE / 8;
        let swell = smooth(up, 0, ONE * 3 / 4);
        hu += 7_000 + (swell * swell >> 16) * 60_000 / 65536;
        // low swells of 30 to 130 km on the plains, for the same reason.
        hu += (fbm(stream(s, 51), q2, 27, 25) + ONE / 4).max(0) * UPLIFT_SWELL_MM >> 22;
        // Plateaus: broad uplift of hard rock, inland.
        let plat = smooth(fbm(stream(s, 36), q2, 27, 25), ONE / 6, ONE / 2) * inland >> 16;
        hu += plat * 240_000 >> 16;
        hu += hot * 520_000 >> 16;
        hu = hu * (65536 + (fbm(stream(s, 33), p, 25, 21) * ROUGH_UPLIFT_Q16 >> 22)).max(8_000)
            >> 16;
        // Foothills: within 60 km of mountains low folds along their edge, 11 km apart, in some places more than in others.
        if let Some(feet) = &self.feet {
            let near = feet.at(p) * FEET;
            if near * FOOTHILL_UPLIFT_Q8 >> 8 > hu {
                let ph = ((near << 16) / (400_000 * 11 / 60))
                    + (gnoise(stream(s, 37), p, 25) * 3 >> 7)
                    + (gnoise(stream(s, 38), p, 23) >> 7);
                let fold = 30_000
                    + (smooth(((ph & 0xFFFF) - 32768).abs() * 2, 8000, 58000) * 60_000 >> 16);
                let much = 22_000
                    + (smooth(gnoise(stream(s, 39), p, 26), -ONE / 3, ONE / 3) * 64_000 >> 16);
                hu = hu.max(((near * FOOTHILL_UPLIFT_Q8 >> 8) * fold >> 16) * much >> 16);
            }
        }
        let (rain, cold) = self.rain_at(p);
        let f = [
            bel,
            belo * inland >> 16,
            (arc + hot).min(65535),
            rif,
            cold,
            plat,
        ]
        .map(|x| (x >> 8).clamp(0, 255) as u8);
        let hu = hu.clamp(-40_000, 900_000);
        // Blend slope limits and erodibility by landscape before erosion.
        let w = klass(f, rain, hu, None);
        let blend = |t: [i64; 8]| (0..8).map(|k| w[k] as i64 * t[k]).sum::<i64>() / 255;
        let mut rock = 65536 + (fbm(stream(s, 34), q, 25, 21) * 30000 >> 22);
        rock = rock * blend(ROCK) >> 8;
        let b = (band + band_o).clamp(-32768, 32768); // the hardest band 1/2.5, the softest 2.5
        rock = if b > 0 {
            rock * (65536 + 2 * b) >> 16
        } else {
            (rock << 16) / (65536 - 2 * b)
        };
        (
            Cause {
                hu: hu as i32,
                rock: (rock.clamp(16000, 260000) >> 2) as u16,
                rain: rain as u16,
                talus: blend(TALUS).clamp(1, 255) as u8,
                f,
                geology: if arc + hot >= 18_000 || num * 2 < -den {
                    2 // volcanic arc, hotspot or oceanic crust
                } else if num * 2 < den && bel < 20_000 {
                    1 // marine shelf
                } else {
                    0 // continental crust and collision belts
                },
            },
            cont.clamp(-(1 << 30), 1 << 30) as i32,
        )
    }

    fn rain_at(&self, p: [i64; 3]) -> (i64, i64) {
        let lat = (p[2].abs() << 16) / (self.r_m * 1024);
        let cold = smooth(lat, 46_000, 62_000);
        let dry_belt = 65536 - smooth((lat - 30_000).abs(), 5_000, 17_000);
        let mut rain = 256 + (fbm(stream(self.seed, 35), p, 28, 26) * 190 >> 22);
        rain = rain * (65536 - dry_belt * 55 / 100) >> 16;
        rain = rain * (65536 - cold * 35 / 100) >> 16;
        if let Some(sh) = &self.shadow {
            rain = rain * sh.at(p) >> 8;
        }
        (rain.clamp(40, 600), cold)
    }
}

struct Grid {
    faces: usize,
    n: usize,
    w: usize,
    cell_m: i64,
    cell_mm: i64,
    cell_place: i64,
    kind: Vec<u8>,
    copies: Vec<(u32, u32)>,
    map: HashMap<u32, u32>,
    inv: [Vec<u32>; 4],
    creep_w: Vec<[u16; 8]>,
    cellw: Vec<u32>,
    r_m: i64,
}
fn face_axes(f: usize) -> ([i64; 3], [i64; 3], [i64; 3]) {
    let (a, s) = (f >> 1, if f & 1 == 0 { 1 } else { -1 });
    let e = |k: usize, v: i64| {
        let mut r = [0; 3];
        r[k % 3] = v;
        r
    };
    (e(a, s), e(a + 1, 1), e(a + 2, s))
}
fn d3(a: [i64; 3], b: [i64; 3]) -> i64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
const DI: [i32; 8] = [1, 0, 1, -1, -1, 0, -1, 1];
const DJ: [i32; 8] = [0, 1, 1, 1, 0, -1, -1, -1];

impl Grid {
    fn id(&self, f: usize, i: i64, j: i64) -> u32 {
        (f * self.w * self.w + (j + 1) as usize * self.w + (i + 1) as usize) as u32
    }
    fn dir(&self, f: usize, i: i64, j: i64) -> [f64; 3] {
        let n = self.n as i64;
        let coord = |x: i64| crate::lattice::coord(x, n);
        let (u, v) = (coord(i), coord(j));
        let r = libm::sqrt(1.0 + (u * u + v * v));
        let (nv, uv, vv) = face_axes(f);
        [0, 1, 2].map(|k| (nv[k] as f64 + uv[k] as f64 * u + vv[k] as f64 * v) / r)
    }
    fn place(&self, f: usize, i: i64, j: i64) -> [i64; 3] {
        self.dir(f, i, j)
            .map(|x| libm::round(x * (self.r_m * 1024) as f64) as i64)
    }
    fn canon(&self, q: [i64; 3]) -> u32 {
        let n = self.n as i64;
        for f in 0..6 {
            let (nv, uv, vv) = face_axes(f);
            if d3(q, nv) == n {
                return self.id(f, (d3(q, uv) + n) / 2, (d3(q, vv) + n) / 2);
            }
        }
        unreachable!()
    }
    fn new(n: usize, r_m: i64) -> Self {
        let w = n + 3;
        let faces = 6;
        let cell_m = libm::sqrt(4.0 * std::f64::consts::PI / (6 * n * n) as f64) * r_m as f64;
        let mut g = Grid {
            faces,
            n,
            w,
            cell_m: cell_m as i64,
            cell_mm: (cell_m * 1000.0) as i64,
            cell_place: (cell_m * 1024.0) as i64,
            kind: vec![0; faces * w * w],
            copies: vec![],
            map: HashMap::new(),
            inv: Default::default(),
            creep_w: vec![[0; 8]; w * w],
            cellw: vec![256; w * w],
            r_m,
        };
        let ni = n as i64;
        for f in 0..faces {
            for j in 1..ni {
                let s = g.id(f, 1, j) as usize;
                g.kind[s..s + n - 1].fill(1)
            }
            let (nv, uv, vv) = face_axes(f);
            for k in -1..=ni + 1 {
                for (i, j) in [
                    (-1, k),
                    (0, k),
                    (ni, k),
                    (ni + 1, k),
                    (k, -1),
                    (k, 0),
                    (k, ni),
                    (k, ni + 1),
                ] {
                    let me = g.id(f, i, j);
                    let (oi, oj) = (i < 0 || i > ni, j < 0 || j > ni);
                    if oi && oj {
                        continue;
                    }
                    let (ci, cj) = (i.clamp(0, ni), j.clamp(0, ni));
                    let mut q = [0, 1, 2]
                        .map(|x| ni * nv[x] + (2 * ci - ni) * uv[x] + (2 * cj - ni) * vv[x]);
                    if oi || oj {
                        q = [0, 1, 2].map(|x| q[x] - 2 * nv[x])
                    }
                    let c = g.canon(q);
                    if c == me {
                        g.kind[me as usize] = 1
                    } else if g.map.insert(me, c).is_none() {
                        g.copies.push((me, c))
                    }
                }
            }
        }
        // 65,536 times mean cell / distance, for E, S, SE, SW from each post; cotangent creep weights
        // and barycentric dual area (256 is 1) from true 3D neighbour directions including ghosts.
        let pts: Vec<[f64; 3]> = (0..w * w)
            .map(|k| {
                let (i, j) = ((k % w) as i64 - 1, (k / w) as i64 - 1);
                let (oi, oj) = (i < 0 || i > ni, j < 0 || j > ni);
                if !oi && !oj {
                    g.dir(0, i, j)
                } else if !(oi && oj) {
                    let o = g.owner_of(k);
                    let f = o / (w * w);
                    let rem = o % (w * w);
                    g.dir(f, (rem % w) as i64 - 1, (rem / w) as i64 - 1)
                } else {
                    g.dir(0, i, j)
                }
            })
            .collect();
        let r = r_m as f64;
        let sub3 = |p: [f64; 3], q: [f64; 3]| [p[0] - q[0], p[1] - q[1], p[2] - q[2]];
        let dot3 = |p: [f64; 3], q: [f64; 3]| p[0] * q[0] + p[1] * q[1] + p[2] * q[2];
        let len3 = |p: [f64; 3]| libm::sqrt(dot3(p, p));
        let di = |a: [f64; 3], b: [f64; 3]| len3(sub3(a, b)) * r;
        let cot_at = |vertex: [f64; 3], p1: [f64; 3], p2: [f64; 3]| {
            let (u, v) = (sub3(p1, vertex), sub3(p2, vertex));
            let denom = len3(cross(u, v));
            if denom > 0.0 {
                (dot3(u, v) / denom).max(0.0)
            } else {
                0.0
            }
        };
        let dir_of = |dx: i32, dy: i32| -> usize {
            match (dx, dy) {
                (1, 0) => 0,
                (0, 1) => 1,
                (1, 1) => 2,
                (-1, 1) => 3,
                (-1, 0) => 4,
                (0, -1) => 5,
                (-1, -1) => 6,
                (1, -1) => 7,
                _ => unreachable!(),
            }
        };
        for j in 0..w {
            for i in 0..w {
                let k = j * w + i;
                if i == 0 || i == w - 1 || j == 0 || j == w - 1 {
                    continue;
                }
                let p0 = pts[k];
                let mut wt = [0.0f64; 8];
                let mut dual_area = 0.0f64;
                for sx in [-1i32, 1] {
                    for sy in [-1i32, 1] {
                        let (ai, aj) = ((i as i32 + sx) as usize, (j as i32 + sy) as usize);
                        let (oi, oj) = (ai == 0 || ai == w - 1, aj == 0 || aj == w - 1);
                        if oi && oj {
                            continue;
                        }
                        let (ka, kb, kc) = (j * w + ai, aj * w + i, aj * w + ai);
                        let (pa, pb, pc) = (pts[ka], pts[kb], pts[kc]);
                        let (da, db, dc) = (dir_of(sx, 0), dir_of(0, sy), dir_of(sx, sy));
                        if len3(sub3(p0, pc)) < len3(sub3(pa, pb)) {
                            wt[dc] += 0.5 * (cot_at(pa, p0, pc) + cot_at(pb, p0, pc));
                            wt[da] += 0.5 * cot_at(pc, p0, pa);
                            wt[db] += 0.5 * cot_at(pc, p0, pb);
                            dual_area += (len3(cross(sub3(pa, p0), sub3(pc, p0)))
                                + len3(cross(sub3(pc, p0), sub3(pb, p0))))
                                / 6.0;
                        } else {
                            wt[da] += 0.5 * cot_at(pb, p0, pa);
                            wt[db] += 0.5 * cot_at(pa, p0, pb);
                            dual_area += len3(cross(sub3(pa, p0), sub3(pb, p0))) / 6.0;
                        }
                    }
                }
                // Add the null-space diagonal stencil (+eps on diagonals, -2*eps on cardinals),
                // which preserves the isotropic diffusion tensor sum(w_d * r_d r_d^T) = c * I
                // identically on any parallelogram while keeping all 8 directions active at face
                // centres (where cot(90 deg) = 0 would otherwise restrict routing to 4 axes).
                if i >= 2 && i <= w - 3 && j >= 2 && j <= w - 3 {
                    let eps = wt[0].min(wt[1]).min(wt[4]).min(wt[5]) * 0.25;
                    for d in [0, 1, 4, 5] {
                        wt[d] -= 2.0 * eps;
                    }
                    for d in [2, 3, 6, 7] {
                        wt[d] += eps;
                    }
                }
                let ar = dual_area * r * r;
                g.cellw[k] = libm::round(256.0 * ar / (cell_m * cell_m)) as u32;
                let sum: f64 = wt.iter().sum();
                if sum > 0.0 {
                    g.creep_w[k] = wt.map(|v| libm::round(v * 1024.0 / sum) as u16);
                }
            }
        }
        for (t, off) in [1, w, w + 1, w - 1].into_iter().enumerate() {
            g.inv[t] = (0..w * w)
                .map(|k| {
                    if k + off < w * w {
                        let d = di(pts[k], pts[k + off]);
                        libm::round(65536.0 * cell_m / d).min(4e6) as u32
                    } else {
                        65536
                    }
                })
                .collect();
        }
        g
    }
    fn inv_of(&self, k: usize, d: usize) -> u32 {
        if d < 4 {
            self.inv[d][k]
        } else {
            let o = [1, self.w, self.w + 1, self.w - 1][d - 4];
            if k >= o {
                self.inv[d - 4][k - o]
            } else {
                65536
            }
        }
    }
    /// The node itself, or for a ghost the node that it copies.
    fn owner_of(&self, c: usize) -> usize {
        if self.kind[c] == 0 {
            self.map.get(&(c as u32)).map_or(c, |&m| m as usize)
        } else {
            c
        }
    }
    fn target(&self, g: usize, d: usize) -> usize {
        (g as i64 + DJ[d] as i64 * self.w as i64 + DI[d] as i64) as usize
    }
}

/// Runs `body(row)` over all face rows on the threads, stopping before the next chunk on cancel.
fn par<F: Fn(usize) + Sync>(
    threads: usize,
    count: usize,
    progress: &dyn Progress,
    body: F,
) -> Result<(), BakeError> {
    check(progress)?;
    let next = AtomicUsize::new(0);
    let stopped = AtomicBool::new(false);
    std::thread::scope(|s| {
        for _ in 0..threads {
            s.spawn(|| {
                loop {
                    if stopped.load(Relaxed) || progress.cancelled() {
                        stopped.store(true, Relaxed);
                        break;
                    }
                    let a = next.fetch_add(8, Relaxed);
                    if a >= count {
                        break;
                    }
                    for r in a..(a + 8).min(count) {
                        body(r)
                    }
                }
            });
        }
    });
    if stopped.load(Relaxed) || progress.cancelled() {
        Err(BakeError::Cancelled)
    } else {
        Ok(())
    }
}

/// `area`, `pin`, `rin` and `cause` are kept for land nodes only, at `ix`. For a sea node `ix` is its depth in m, by the crust field.
struct State {
    ix: Vec<u32>,
    h: Vec<AtomicI32>,
    new: Vec<AtomicI32>,
    rdir: Vec<AtomicU8>,
    area: Vec<AtomicU64>,
    pin: Vec<AtomicI64>,
    rin: Vec<AtomicI64>,
    deg: Vec<AtomicU8>,
    cause: Vec<Cause>,
}
struct Erosion {
    threads: usize,
    seed: u64,
}

fn refresh(g: &Grid, h: &[AtomicI32]) {
    for &(d, s) in &g.copies {
        h[d as usize].store(h[s as usize].load(Relaxed), Relaxed)
    }
}

/// kappa in Q16: the step, as the erodibility times the time.
#[allow(clippy::too_many_arguments)]
fn step(
    g: &Grid,
    st: &mut State,
    p: &Erosion,
    kappa: i64,
    head_shift: u32,
    step_salt: u64,
    unit: u32,
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    let w = g.w;
    let rows = g.faces * w;
    receivers(g, st, p, Some(step_salt), progress)?;
    tick(progress, unit)?;
    let st_ = &*st;
    let cell = |c: usize, inv: i64| -> (i64, i64, i64, i64, i64) {
        // F, z, q0, 1 + R, D: all Q16 but z and q0.
        let a = st_.area[st_.ix[c] as usize].load(Relaxed);
        let cs = &st_.cause[st_.ix[c] as usize];
        let root = (a << 8).isqrt() as i64; // Q8; exact below 2^53
        // Below some texels of water a slope is a hillside, not a bed: the water cuts less, the ground stands steeper.
        let thr = HILLSIDE_WATER_Q8 >> head_shift;
        let root = root * a as i64 / (a + thr) as i64;
        let hm = st_.h[c].load(Relaxed) as i64 / HU; // ice and frost: high ground wears faster and rises less
        let saw = smooth(hm, 2400, 5200);
        let f = (((kappa * (cs.rock as i64 * 4) >> 16) * (65536 + 2 * saw) >> 16) * root >> 8)
            * inv
            >> 16;
        // Hillsides creep: ground with little water moves towards the mean of its neighbours, so that not every texel cuts a gully of its own.
        let h0 = st_.h[c].load(Relaxed) as i64;
        let soft = CREEP_WATER_Q8 >> head_shift;
        let dq = CREEP_Q16 * soft as i64 / (a + soft) as i64;
        let hd = if dq > 256 {
            let (mut sum, mut wsum) = (0i64, 0i64);
            let cw = g.creep_w[c % (w * w)];
            for d in 0..8 {
                let wt = i64::from(cw[d]);
                if wt == 0 {
                    continue;
                }
                let v = st_.h[g.target(c, d)].load(Relaxed);
                if v != i32::MAX {
                    sum += i64::from(v) * wt;
                    wsum += wt;
                }
            }
            if wsum > 0 {
                h0 + ((sum / wsum - h0) * dq >> 16)
            } else {
                h0
            }
        } else {
            h0
        };
        let z = hd
            + ((((kappa * cs.hu as i64) >> 16) * UPLIFT_Q16 >> 16)
                * ((65536 - saw * FROST_UPLIFT_DROP_Q8 / 256) * (65536 - smooth(hm, 4500, 7500))
                    >> 16)
                >> 16)
                * (HU / 1000);
        let r1 = 65536 + st_.rin[st_.ix[c] as usize].load(Relaxed);
        let q0 = st_.pin[st_.ix[c] as usize].load(Relaxed)
            - ((st_.rin[st_.ix[c] as usize].load(Relaxed) as i128 * z as i128) >> 16) as i64;
        let gq = (DEPOSITION_Q16 << 24) / a as i64; // Q32: G over the area in cells
        let d = 65536 + f + ((gq as i128 * r1 as i128) >> 32) as i64;
        (f, z, q0, r1, d)
    };
    let erode = |f: i64, z: i64, q0: i64, d: i64, a: u64, hr: i64| -> i64 {
        let gq = (DEPOSITION_Q16 << 24) / a as i64;
        ((f as i128 * (z - hr) as i128 - ((gq as i128 * q0 as i128) >> 16)) / d as i128) as i64
    };
    // 2. Down the rivers: water and sediment. A post goes on when its last donor has come; sums of whole numbers have no order.
    par(p.threads, rows, progress, |r| {
        for c0 in r * w..r * w + w {
            if g.kind[c0] != 1 || st_.deg[c0].load(Relaxed) != 255 {
                continue;
            }
            let mut c = c0;
            loop {
                let t = rec_of(g, st_, c);
                if g.kind[t] != 1 {
                    break;
                }
                let a = st_.area[st_.ix[c] as usize].load(Relaxed);
                let inv = g.inv_of(c % (w * w), st_.rdir[c].load(Relaxed) as usize) as i64;
                let (f, z, q0, r1, d) = cell(c, inv);
                let e0 = erode(f, z, q0, d, a, 0);
                st_.pin[st_.ix[t] as usize]
                    .fetch_add(q0 + ((r1 as i128 * e0 as i128) >> 16) as i64, Relaxed);
                st_.rin[st_.ix[t] as usize]
                    .fetch_add((r1 as i128 * f as i128 / d as i128) as i64, Relaxed);
                st_.area[st_.ix[t] as usize].fetch_add(a, Relaxed);
                if st_.deg[t].fetch_sub(1, AcqRel) != 1 {
                    break;
                }
                c = t;
            }
        }
    })?;
    tick(progress, unit)?;
    // 3. Up the rivers: a post's new height from its receiver's. Two threads may compute one post: the same number.
    par(p.threads, rows, progress, |r| {
        let mut path: Vec<u32> = vec![];
        for c0 in r * w..r * w + w {
            let mut c = c0;
            while st_.new[c].load(Relaxed) == NODONE {
                path.push(c as u32);
                c = rec_of(g, st_, c);
            }
            let mut hr = st_.new[c].load(Relaxed) as i64;
            while let Some(c) = path.pop() {
                let c = c as usize;
                let inv = g.inv_of(c % (w * w), st_.rdir[c].load(Relaxed) as usize) as i64;
                let (f, z, q0, _, d) = cell(c, inv);
                let a = st_.area[st_.ix[c] as usize].load(Relaxed);
                let e = erode(f, z, q0, d, a, hr);
                let tq = st_.cause[st_.ix[c] as usize].talus as i64 * 512 * TALUS_Q16 >> 16;
                let most = hr + (tq * g.cell_m * HU / inv);
                // Sinking ground is kept filled: a least fall of 2.5 m a cell at a spring, shrinking with the root of the water.
                let least_eff = (least(a) * 65536 / inv).max(4);
                hr = (z - e).min(most).min(700_000_000).max(hr + least_eff);
                st_.new[c].store(hr as i32, Relaxed);
            }
        }
    })?;
    std::mem::swap(&mut st.h, &mut st.new);
    refresh(g, &st.h);
    tick(progress, unit)
}
/// Where each land node drains to, its own rain as its water, and how many nodes drain into it (255: none, a spring).
fn receivers(
    g: &Grid,
    st: &State,
    p: &Erosion,
    step_salt: Option<u64>,
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    let w = g.w;
    let rows = g.faces * w;
    {
        // 1. During erosion (`step_salt = Some`), sample a lower neighbour with probability proportional
        // to the exact Voronoi dual-face flux `w_cot[d] * drop[d] = (|e*_d| / |e_d|) * drop[d]`.
        // On any linear slope this has exact expected flow direction parallel to the true 3D gradient.
        par(p.threads, rows, progress, |r| {
            for c in r * w..r * w + w {
                st.deg[c].store(0, Relaxed);
                st.new[c].store([i32::MAX, NODONE, 0][g.kind[c] as usize], Relaxed);
                if g.kind[c] != 1 {
                    continue;
                }
                let gc = &st.cause[st.ix[c] as usize];
                st.area[st.ix[c] as usize]
                    .store(g.cellw[c % (w * w)] as u64 * gc.rain as u64 >> 8, Relaxed);
                st.pin[st.ix[c] as usize].store(0, Relaxed);
                st.rin[st.ix[c] as usize].store(0, Relaxed);
                let (h, k) = (st.h[c].load(Relaxed) as i64, c % (w * w));
                let cw = g.creep_w[k];
                let mut wts = [0i128; 8];
                let mut total = 0i128;
                let (mut bs, mut fb) = (0i64, 8usize);
                for d in 0..8 {
                    let drop = h - st.h[g.target(c, d)].load(Relaxed) as i64;
                    if drop <= 0 {
                        continue;
                    }
                    let s = drop * g.inv_of(k, d) as i64;
                    if s > bs {
                        bs = s;
                        fb = d;
                    }
                    if step_salt.is_some() {
                        let wt = i128::from(cw[d]) * i128::from(drop);
                        wts[d] = wt;
                        total += wt;
                    }
                }
                assert!(fb < 8, "a pit at {c}: h {h}");
                let bd = if let Some(salt) = step_salt {
                    if total > 0 {
                        let rough = mix(p.seed ^ c as u64 ^ salt);
                        let target = (i128::from(rough & 0xFFFF_FFFF) * total) >> 32;
                        let mut acc = 0i128;
                        let mut pick = fb;
                        for (d, &wt) in wts.iter().enumerate() {
                            if wt == 0 {
                                continue;
                            }
                            acc += wt;
                            if acc > target {
                                pick = d;
                                break;
                            }
                        }
                        pick
                    } else {
                        fb
                    }
                } else {
                    fb
                };
                st.rdir[c].store(bd as u8, Relaxed);
            }
        })?;
        par(p.threads, rows, progress, |r| {
            for c in r * w..r * w + w {
                if g.kind[c] == 1 {
                    st.deg[rec_of(g, st, c)].fetch_add(1, Relaxed);
                }
            }
        })?;
        // A leaf has no donor. Marked before the walk, which takes the counts down.
        par(p.threads, rows, progress, |r| {
            for c in r * w..r * w + w {
                if g.kind[c] == 1 && st.deg[c].load(Relaxed) == 0 {
                    st.deg[c].store(255, Relaxed)
                }
            }
        })?;
    }
    Ok(())
}
/// The least that a node stands above the one it drains to, in height units: 2.5 m at a spring, less with the root of the water.
fn least(water: u64) -> i64 {
    4 + 5 * HU / 2 * 256 / (256 + (water << 8).isqrt() as i64)
}

/// The ground at the sea, once, after the last step. The land sinks by `drown` metres, and the sea keeps what it wins where that is wider than
/// twice `NARROW` texels; the notches that it would cut along the rivers are filled by them.
/// Then the last kilometres of large rivers get a floor that widens and flattens towards the mouth.
/// Every node keeps a lower neighbour: the first part goes up the rivers and holds each node above its receiver, the second lowers a
/// node only onto a neighbour that has the lower one. At the end the water is gathered anew on the new ground.
/// Heights are above the sea afterwards.
fn mouths(
    g: &Grid,
    st: &mut State,
    p: &Erosion,
    unit: u32,
    quarter: u32,
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    let (w, rows) = (g.w, g.faces * g.w);
    let texels = |st: &State, c: usize| (st.area[st.ix[c] as usize].load(Relaxed) >> 8) as i64;
    receivers(g, st, p, None, progress)?;
    gather(g, st, p, progress)?;
    tick(progress, unit)?;
    // What is wide: water whose neighbours are water, `NARROW` times over, and then as many times back.
    let wet =
        |c: usize| g.kind[c] == 2 || g.kind[c] == 1 && st.h[c].load(Relaxed) as i64 <= DROWN_M * HU;
    let mut wide: Vec<AtomicU8> = atoms(g.kind.len(), |c| AtomicU8::new(wet(g.owner_of(c)) as u8));
    for pass in 0..2 * NARROW {
        let next: Vec<AtomicU8> = atoms(g.kind.len(), |_| AtomicU8::new(0));
        let shrink = pass < NARROW;
        par(p.threads, rows, progress, |r| {
            for c in r * w..r * w + w {
                if g.kind[c] == 0 {
                    continue;
                }
                // Four and eight neighbours by turns: a disc of eight sides.
                let around: &[usize] = if pass & 1 == 1 {
                    &[0, 1, 4, 5]
                } else {
                    &[0, 1, 2, 3, 4, 5, 6, 7]
                };
                let mut near = around.iter().map(|&d| wide[g.target(c, d)].load(Relaxed));
                let own = wide[c].load(Relaxed);
                next[c].store(
                    if shrink {
                        own & near.all(|x| x == 1) as u8
                    } else {
                        own | (wet(c) && near.any(|x| x == 1)) as u8
                    },
                    Relaxed,
                );
            }
        })?;
        for &(d, s) in &g.copies {
            next[d as usize].store(next[s as usize].load(Relaxed), Relaxed)
        }
        wide = next;
        tick(progress, quarter)?;
    }
    {
        let st = &*st;
        let deep = -(DROWN_M + 10) * HU;
        par(p.threads, rows, progress, |r| {
            let mut path: Vec<u32> = vec![];
            for c0 in r * w..r * w + w {
                let mut c = c0;
                if g.kind[c] == 2 {
                    st.new[c].store(deep as i32, Relaxed)
                }
                while g.kind[c] == 1 && st.new[c].load(Relaxed) == NODONE {
                    path.push(c as u32);
                    c = rec_of(g, st, c);
                }
                let mut below = if g.kind[c] == 2 {
                    deep
                } else {
                    st.new[c].load(Relaxed) as i64
                };
                while let Some(c) = path.pop() {
                    let c = c as usize;
                    let z = st.h[c].load(Relaxed) as i64 - DROWN_M * HU;
                    // The shore stands 1.5 m up, and what is under water 1.5 m down, so that the fine detail opens no ponds and lifts no islets.
                    let step = HU * 3 / 2;
                    let z = if z > 0 {
                        z + (step * (65536 - smooth(z, 0, 10 * HU)) >> 16)
                    } else if wide[c].load(Relaxed) == 1 {
                        z - step
                    } else {
                        step + z / 20
                    };
                    below = z.max(below + least(st.area[st.ix[c] as usize].load(Relaxed)));
                    st.new[c].store(below as i32, Relaxed);
                }
            }
        })?;
    }
    std::mem::swap(&mut st.h, &mut st.new);
    refresh(g, &st.h);
    straighten(g, st, p, progress)?;
    tick(progress, unit)?;
    // The floors: from each node of a large river near its mouth outwards, the lowest first.
    struct Bed {
        h: i64,
        half: i64,
    }
    let mut beds: Vec<Bed> = vec![];
    let mut heap = std::collections::BinaryHeap::new();
    for c0 in 0..g.kind.len() {
        if c0 & 65_535 == 0 {
            check(progress)?;
        }
        if g.kind[c0] != 1 {
            continue;
        }
        let a = texels(st, c0);
        if a < 400 {
            continue;
        }
        // Half the width at the mouth, on ground as low as the river: 22 m times the root of the water in texels, at most 9 km; the floor begins five of these and 3 km up the river.
        let half = (((a as u64) << 8).isqrt() as i64 * 22 * 1024 / 16).min(9 * KM);
        let reach = 5 * half + 3 * KM;
        let (mut c, mut s) = (c0, 0i64);
        while s < reach && g.kind[c] == 1 && st.h[c].load(Relaxed) > 0 {
            s += g.cell_place * 65536
                / g.inv_of(c % (w * w), st.rdir[c].load(Relaxed) as usize) as i64;
            c = rec_of(g, st, c);
        }
        if s >= reach || st.h[c0].load(Relaxed) <= 0 {
            continue;
        }
        beds.push(Bed {
            h: st.h[c0].load(Relaxed) as i64,
            half: half * (reach - s) / reach,
        });
        heap.push(std::cmp::Reverse((
            st.h[c0].load(Relaxed),
            c0 as u32,
            beds.len() as u32 - 1,
            0i64,
        )));
    }
    let edge = stream(p.seed, 0x77);
    let mut pops = 0u32;
    while let Some(std::cmp::Reverse((h, c, b, way))) = heap.pop() {
        if pops & 4095 == 0 {
            check(progress)?;
        }
        pops = pops.wrapping_add(1);
        let c = c as usize;
        if st.h[c].load(Relaxed) != h {
            continue;
        } // reached from a lower one in the meantime
        for d in 0..8 {
            let t = g.owner_of(g.target(c, d));
            if g.kind[t] != 1 {
                continue;
            }
            let bed = &beds[b as usize];
            // The way counts more where the ground stands high (twice at 25 m above the river): the floor fills the low ground, and a
            // steep coast keeps a narrow one. Its edge winds by a third.
            let above = (st.h[t].load(Relaxed) as i64 - bed.h).max(0) / HU;
            let len = g.cell_place * 65536 / g.inv_of(c % (w * w), d) as i64;
            let y = g.place(
                t / (w * w),
                (t % w) as i64 - 1,
                (t % (w * w) / w) as i64 - 1,
            );
            let way = way
                + (len * (25 + above) / 25) * (65536 + (gnoise(edge, y, 22) * 32768 >> 22)) / 65536;
            // On the floor the ground rises by 3 m in all, outside it more and more steeply (12 m after 1.5 km, 45 m after 3): with a
            // fortieth from the edge on, the edge was a step that followed the texels in scallops.
            let out = (way - bed.half).max(0) / 1024;
            let rise = 3 * HU * way.min(bed.half) / bed.half.max(1)
                + (out * HU / 400 + out * out / 1000 * HU / 220);
            let to = (bed.h + rise).max(h as i64 + least(0) / 16);
            if to < st.h[t].load(Relaxed) as i64 {
                st.h[t].store(to as i32, Relaxed);
                heap.push(std::cmp::Reverse((to as i32, t as u32, b, way)));
            }
        }
    }
    refresh(g, &st.h);
    receivers(g, st, p, None, progress)?;
    gather(g, st, p, progress)?;
    tick(progress, unit)
}
/// Shape the coast in the baked heights. Keep resistant outcrops and the profile
/// around strong outflows. Land share and sediment set beaches, bars and shoals.
// Coastal shaping and outlet cuts stop at the inland shoulder.
const COAST_LOW_MM: i32 = 80_000;

fn coast(
    g: &Grid,
    h: &mut [i32],
    water: &mut [u32],
    rocks: &[u8],
    erosion: &Erosion,
    unit: u32,
    quarter: u32,
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    let (w, rows) = (g.w, g.faces * g.w);
    let threads = erosion.threads;
    let near = |c: usize| (0..8).map(move |d| g.owner_of(g.target(c, d)));
    let node = |c: usize| (c / (w * w), c % w - 1, c / w % w - 1);
    let rock_at = |(face, i, j): (usize, usize, usize)| {
        let stride = g.n / RAIN_TILE;
        rocks[(face * stride + (j / RAIN_TILE).min(stride - 1)) * stride
            + (i / RAIN_TILE).min(stride - 1)]
    };
    // The eight neighbours in turn around the node.
    const ROUND: [usize; 8] = [0, 2, 1, 3, 4, 6, 5, 7];
    let list = |f: &(dyn Fn(usize) -> Option<i32> + Sync)| -> Result<Vec<(usize, i32)>, BakeError> {
        super::parallel_try(
            rows,
            threads,
            &|| progress.cancelled(),
            || (),
            |(), r| {
                (r * w..r * w + w)
                    .filter(|&c| g.kind[c] != 0)
                    .filter_map(|c| f(c).map(|v| (c, v)))
                    .collect::<Vec<_>>()
            },
        )
        .map(|rows| rows.concat())
        .ok_or(BakeError::Cancelled)
    };
    let mut stacks = HashSet::new();
    for pass in 0..5 {
        let old = &*h;
        let sunk = list(&|c| {
            let z = old[c];
            if z <= 0
                || z >= COAST_LOW_MM
                || near(c).filter(|&t| old[t] > 0).count() > 3
                || stacks.contains(&c)
            {
                return None;
            }
            let (face, i, j) = node(c);
            if z >= 24_000 && rock_at((face, i, j)) != RockKind::Limestone as u8 {
                let mut headland = false;
                let mut flow = water[c];
                for t in near(c).flat_map(near) {
                    flow = flow.max(water[t]);
                    headland |= old[t] >= 100_000;
                }
                if headland && flow < 18 {
                    let position = g.place(face, i as i64, j as i64);
                    let exposed = gnoise(stream(erosion.seed, 94), position, 23);
                    if exposed > -ONE / 5 {
                        return Some(z);
                    }
                }
            }
            Some(-4_000)
        })?;
        for (c, z) in sunk {
            h[c] = z;
            if z > 0 {
                stacks.insert(c);
            } else {
                water[c] = 0;
            }
        }
        let old = &*h;
        let notches = list(&|c| {
            if old[c] > 0 {
                return None;
            }
            let wet: Vec<usize> = (0..8)
                .filter(|&k| old[g.owner_of(g.target(c, ROUND[k]))] <= 0)
                .collect();
            // Lower than all land beside it.
            let z = near(c)
                .map(|t| old[t])
                .filter(|&x| x > 0)
                .min()
                .map_or(0, |x| (x - 1).min(600 - 80 * pass));
            (z > 0
                && (wet.len() == 1
                    || wet.len() == 2 && (wet[1] - wet[0] == 1 || wet[1] - wet[0] == 7)))
                .then_some(z)
        })?;
        let mut done = HashSet::new();
        for (c, z) in notches {
            if near(c).any(|t| done.contains(&t)) {
                continue;
            }
            done.insert(c);
            h[c] = z;
            water[c] = near(c).map(|t| water[t]).max().unwrap();
        }
        tick(progress, quarter)?;
    }
    // The share of land around each node, over 5 x 5 with weights 1 4 6 4 1 (twice 1 2 1), Q12.
    let mut share: Vec<u16> = (0..h.len())
        .map(|c| if g.kind[c] != 0 && h[c] > 0 { 4096 } else { 0 })
        .collect();
    for _ in 0..2 {
        for &(d, s) in &g.copies {
            share[d as usize] = share[s as usize]
        }
        let old = &share;
        share = super::parallel_try(
            rows,
            threads,
            &|| progress.cancelled(),
            || (),
            |(), r| {
                (r * w..r * w + w)
                    .map(|c| {
                        if g.kind[c] == 0 {
                            return 0;
                        }
                        let v = |d: usize| u32::from(old[g.owner_of(g.target(c, d))]);
                        ((4 * u32::from(old[c])
                            + 2 * (v(0) + v(1) + v(4) + v(5))
                            + v(2)
                            + v(3)
                            + v(6)
                            + v(7))
                            / 16) as u16
                    })
                    .collect::<Vec<_>>()
            },
        )
        .ok_or(BakeError::Cancelled)?
        .concat();
    }
    // 1,024 on the land side of a straight shore, -1,024 on the other.
    let side = |c: usize| (i64::from(share[c]) - 2048) * 1024 / 768;
    let shoals: HashSet<_> = stacks.iter().copied().flat_map(near).collect();
    let old = &*h;
    let new = list(&|c| {
        let z = i64::from(old[c]);
        if share[c] == 0
            || z > 0 && (z >= i64::from(COAST_LOW_MM) || near(c).all(|t| old[t] > 0))
        {
            return None;
        }
        if z > 0 && stacks.contains(&c) {
            return None;
        }
        let cell = node(c);
        let rock = rock_at(cell);
        let (face, i, j) = cell;
        let mut flow = water[c];
        let (mut land, mut total, mut high) = (0, 0, z);
        for t in near(c) {
            flow = flow.max(water[t]);
            let h = i64::from(old[t]);
            high = high.max(h);
            if h > 0 {
                land += 1;
                total += h;
            }
        }
        let outflow = near(c)
            .filter(|&t| g.kind[t] != 0)
            .flat_map(near)
            .map(|t| water[t])
            .max()
            .unwrap_or(0);
        let keep = smooth(i64::from(flow.max(outflow / 2)), 3, 32);
        let base = if z > 0 {
            z.min((z * side(c).clamp(150, 1024) / 1024).max(700.min(z)))
        } else if land != 0 {
            -((total / land).clamp(3_000, 200_000) * (-side(c)).clamp(150, 1536) / 1024).max(1_500)
        } else {
            z
        };
        if keep == 65536 {
            return Some(base as i32);
        }
        let grade = (high - z).max(0) * 1000 / g.cell_mm;
        let sediment = (195 + [0, 20, -35][usize::from(rock)] + i64::from(flow.min(63))
            - grade / 3)
            .clamp(0, 255);
        let resistance = 65536 - sediment * 192;
        let position = g.place(face, i as i64, j as i64);
        let headland = gnoise(stream(erosion.seed, 91), position, 24);
        let bay = gnoise(stream(erosion.seed, 92), position, 23);
        let cove = gnoise(stream(erosion.seed, 93), position, 21);
        let shelf = if z <= 0 {
            let shallow = 5_000 + (resistance * 8000 >> 16);
            // The broad offshore grade varies independently of the small coves.
            let grade = shallow + (headland * 4000 + bay * 2400 >> 22);
            let depth = shallow + (2048 - i64::from(share[c])).max(0) * grade / 1024;
            let blend = smooth(i64::from(share[c]), 0, 960);
            let floor = z + ((-depth - z) * blend >> 16);
            if shoals.contains(&c) {
                floor.max(-14_000 - (bay * 4000 >> 22))
            } else {
                floor
            }
        } else {
            base
        };
        let exposed = smooth(headland + bay / 2, -ONE / 2, ONE / 3);
        let broken = (((cove * 15_000 >> 22) * resistance >> 16) * exposed) >> 16;
        let bar = if z <= 0 && land != 0 {
            let shallow = smooth(shelf, -24_000, -10_000) * (65536 - smooth(shelf, -8000, 0)) >> 16;
            let shelter = smooth(-bay, ONE / 8, ONE / 2);
            (((shallow * shelter >> 16) * sediment) * 16_000 >> 16) / 255
        } else {
            0
        };
        let shore = smooth(i64::from(share[c]), 0, 720);
        let fade = (65536 - smooth(shelf.abs(), 18_000, 55_000)) * shore >> 16;
        let cove_fade = (65536 - smooth(shelf.abs(), 9000, 20_000)) * shore >> 16;
        let shaped = shelf
            + ((((headland * 23_000 + bay * 17_000) >> 22) + bar) * fade >> 16)
            + (broken * cove_fade >> 16);
        Some((base + ((shaped - base) * (65536 - keep) >> 16)) as i32)
    })?;
    for (c, z) in new {
        h[c] = z;
        if z <= 0 {
            water[c] = 0;
        }
    }
    tick(progress, unit)
}

// The diagonal cut byte also holds the receiver and lake membership during the bake.
const RECEIVER_SHIFT: u8 = 2;
const RETAINED_BASIN: u8 = 1 << 5;

// Find a real sea outlet through the low coastal band before cutting any ground.
fn coastal_outlet(g: &Grid, h: &[i32], start: usize) -> Option<Vec<usize>> {
    let mut previous = HashMap::from([(start, start)]);
    let mut queue = vec![start];
    let mut i = 0;
    while let Some(&c) = queue.get(i) {
        i += 1;
        for way in 0..8 {
            let t = g.owner_of(g.target(c, way));
            if g.kind[t] == 0 || h[t] >= COAST_LOW_MM || previous.contains_key(&t) {
                continue;
            }
            if h[t] <= 0 {
                let mut path = vec![];
                let mut c = c;
                while c != start {
                    path.push(c);
                    c = previous[&c];
                }
                path.reverse();
                return Some(path);
            }
            previous.insert(t, c);
            queue.push(t);
        }
    }
    None
}

/// Restore flow on lower receivers and reopen low sea cells raised by the coastal pass.
fn restore_outfalls(
    g: &Grid,
    h: &mut [i32],
    water: &mut [u32],
    routes: &[u8],
    lakes: &[lakes::LakeNode],
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    let adjacent = |c, way| g.owner_of(g.target(c, way));
    #[cfg(test)]
    let before = (g.n >= 2048).then(|| h.to_vec());
    for (start, &kind) in g.kind.iter().enumerate() {
        if start & 65_535 == 0 {
            check(progress)?;
        }
        if kind == 0 || routes[start] & RETAINED_BASIN != 0 {
            continue;
        }
        let mut c = start;
        while h[c] > 0 {
            let flow = water[c];
            let lake = |t: usize| {
                (routes[t] & RETAINED_BASIN != 0).then(|| {
                    let at = lakes
                        .binary_search_by_key(&(t as u32), |node| node.index)
                        .unwrap();
                    lakes[at].level_mm
                })
            };
            let lower = |t: usize| {
                g.kind[t] != 0 && h[t] < h[c] && lake(t).is_none_or(|level| level < h[c])
            };
            let falls = |t: usize| {
                lower(t)
                    && (flow < 3
                        || h[t] <= 0
                        || routes[t] & RETAINED_BASIN != 0
                        || water[t] >= flow)
            };
            if (0..8).any(|way| falls(adjacent(c, way))) {
                break;
            }
            if lakes.is_empty() && g.kind[c] == 2 && h[c] < COAST_LOW_MM {
                // Reopen a shallow sea cell at still water level.
                h[c] = 0;
                water[c] = 0;
                break;
            }
            let t = adjacent(c, usize::from((routes[c] >> RECEIVER_SHIFT) & 7));
            let Some(t) = (0..8)
                .map(|way| adjacent(c, way))
                .filter(|&t| lower(t))
                .min_by_key(|&next| (t != next, h[next], next))
            else {
                // After lake retention the sill is a terminal if it has no
                // lower exit. The coastal pass can reopen a path to the sea.
                if lakes.is_empty()
                    && h[c] < COAST_LOW_MM
                    && let Some(path) = coastal_outlet(g, h, c)
                {
                    let mut ceiling = h[c] - 1;
                    for t in path {
                        h[t] = h[t].min(ceiling);
                        if h[t] == 0 {
                            water[t] = 0;
                            break;
                        }
                        water[t] = water[t].max(flow);
                        ceiling = h[t] - 1;
                    }
                }
                break;
            };
            // Every continuation strictly descends through the existing bed.
            water[t] = water[t].max(flow);
            c = t;
        }
    }
    #[cfg(test)]
    if let Some(before) = before {
        let deepest_cut = before
            .into_iter()
            .zip(h)
            .map(|(old, now)| old - *now)
            .max()
            .unwrap_or(0);
        assert!(deepest_cut < COAST_LOW_MM);
        eprintln!("outfall walk maximum cut {deepest_cut} mm");
    }
    Ok(())
}

const NARROW: usize = 3;
/// Rivers from this many texels of water get a smooth course.
const STEMS: i64 = 48;
/// the great rivers' courses, smoothed over some texels where the valley has room. The erosion lays them from texel to texel by the
/// steepest of eight ways, with a chance in it, and on flat floors that makes zigzags with hairpins. The new course is cut 1 m under the old
/// one: ground is only lowered, each node of it stands above the next, so no pit arises. Needs `receivers` and `gather`.
fn straighten(
    g: &Grid,
    st: &mut State,
    p: &Erosion,
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    check(progress)?;
    let w2 = g.w * g.w;
    let tab = tab_of(g.n);
    let water = |c: usize| (st.area[st.ix[c] as usize].load(Relaxed) >> 8) as i64;
    let h = |c: usize| st.h[c].load(Relaxed) as i64;
    let land = |c: usize| g.kind[c] == 1 && h(c) > 0;
    let rivers: Vec<usize> = (0..g.kind.len())
        .filter(|&c| land(c) && water(c) >= STEMS)
        .collect();
    // The greatest that comes into each, and the stems: from each head or lesser branch down to the sea or into a greater river.
    let mut main: HashMap<usize, (i64, usize)> = HashMap::new();
    for &c in &rivers {
        let t = rec_of(g, st, c);
        let e = main.entry(t).or_insert((0, 0));
        *e = (*e).max((water(c), c));
    }
    // A stem by its lowest node: one that drains into the sea or is not the greatest that comes in.
    let mut ends: Vec<(i64, usize)> = rivers
        .iter()
        .filter(|&&c| {
            let t = rec_of(g, st, c);
            !land(t) || main[&t].1 != c
        })
        .map(|&c| (water(c), c))
        .collect();
    ends.sort_unstable_by(|a, b| b.cmp(a));
    let place = |c: usize| g.place(c / w2, (c % g.w) as i64 - 1, (c % w2 / g.w) as i64 - 1);
    let node = |q: [i64; 3]| {
        let (f, i, j, a, b) = locate(&tab, q);
        g.owner_of(g.id(
            f,
            (i + (a >= 128) as usize) as i64,
            (j + (b >= 128) as usize) as i64,
        ) as usize)
    };
    let beside = |a: usize, b: usize| (0..8).any(|d| g.owner_of(g.target(a, d)) == b);
    let mut course: HashMap<usize, bool> = HashMap::new();
    for (stem_idx, (_, end)) in ends.into_iter().enumerate() {
        if stem_idx & 63 == 0 {
            check(progress)?;
        }
        let mut old = vec![end];
        while let Some(&(_, c)) = main.get(old.last().unwrap()) {
            old.push(c)
        }
        old.reverse();
        // On, by the old way, to the sea or to a course that lies already.
        loop {
            let t = rec_of(g, st, *old.last().unwrap());
            old.push(t);
            if !land(t) || course.contains_key(&t) {
                break;
            }
        }
        let n = old.len();
        let at: Vec<[i64; 3]> = old.iter().map(|&c| place(c)).collect();
        let level: Vec<i64> = old
            .iter()
            .map(|&c| if land(c) { h(c) } else { 0 })
            .collect();
        let mut q = at.clone();
        for _ in 0..3 {
            let from = q.clone();
            for k in 1..n - 1 {
                let r = 4.min(k).min(n - 1 - k);
                let (mut sum, mut all) = ([0i64; 3], 0);
                for m in k - r..=k + r {
                    let v = (r + 1 - m.abs_diff(k)) as i64;
                    all += v;
                    for x in 0..3 {
                        sum[x] += from[m][x] * v
                    }
                }
                q[k] = sum.map(|s| s / all);
            }
        }
        // As far towards the smooth course as the ground there lies less than 15 m over the river, in quarters; no more than the nodes beside.
        let share: Vec<i64> = (0..n)
            .map(|k| {
                (0..=4)
                    .rev()
                    .find(|&v| {
                        let t = node([0, 1, 2].map(|x| at[k][x] + (q[k][x] - at[k][x]) * v / 4));
                        v == 0 || !land(t) || h(t) <= level[k] + 15 * HU
                    })
                    .unwrap()
            })
            .collect();
        let share: Vec<i64> = (0..n)
            .map(|k| {
                share[k.saturating_sub(2)..(k + 3).min(n)]
                    .iter()
                    .sum::<i64>()
                    * 4
                    / (k + 3).min(n).abs_diff(k.saturating_sub(2)) as i64
            })
            .map(|v| v.min(16))
            .collect();
        let q: Vec<[i64; 3]> = (0..n)
            .map(|k| [0, 1, 2].map(|x| at[k][x] + (q[k][x] - at[k][x]) * share[k] / 16))
            .collect();
        // The nodes along it, without loops, without corners that a slanting step cuts; to the first that is sea or another course.
        let mut new: Vec<(usize, i64)> = vec![(old[0], level[0])];
        'walk: for k in 0..n - 1 {
            for m in 1..=4i64 {
                let c = if k == n - 2 && m == 4 {
                    old[n - 1]
                } else {
                    node([0, 1, 2].map(|x| q[k][x] + (q[k + 1][x] - q[k][x]) * m / 4))
                };
                if c == new.last().unwrap().0 {
                    continue;
                }
                if let Some(back) = new.iter().rposition(|x| x.0 == c) {
                    new.truncate(back + 1);
                    continue;
                }
                while new.len() > 1 && beside(new[new.len() - 2].0, c) {
                    new.pop();
                }
                new.push((c, level[k] + (level[k + 1] - level[k]) * m / 4));
                if !land(c) || course.contains_key(&c) {
                    break 'walk;
                }
            }
        }
        let (last, count) = (new.last().unwrap().0, new.len() as i64);
        let foot = if land(last) { h(last) } else { HU / 4 };
        let tiny = 100i64; // the baked heights are whole millimetres, 64 of these
        let fits = count > 1
            && new.windows(2).all(|x| beside(x[0].0, x[1].0))
            && new
                .iter()
                .enumerate()
                .all(|(k, x)| k as i64 == count - 1 || h(x.0) > foot + (count - k as i64) * tiny);
        if !fits {
            for &c in &old {
                if land(c) {
                    course.insert(c, false);
                }
            }
            continue;
        }
        let mut above = i64::MAX;
        for (k, &(c, level)) in new.iter().enumerate() {
            if k as i64 == count - 1 {
                break;
            }
            let left = count - k as i64;
            let x = h(c)
                .min(level - if k == 0 { 0 } else { HU })
                .min(above - 4 * tiny)
                .max(foot + left * tiny)
                .min(above - tiny);
            st.h[c].store(x as i32, Relaxed);
            above = x;
            course.insert(c, true);
        }
    }
    refresh(g, &st.h);
    receivers(g, st, p, None, progress)?;
    gather(g, st, p, progress)
}
/// The water down the rivers, after `receivers`.
fn gather(g: &Grid, st: &State, p: &Erosion, progress: &dyn Progress) -> Result<(), BakeError> {
    let w = g.w;
    par(p.threads, g.faces * w, progress, |r| {
        for c0 in r * w..r * w + w {
            if g.kind[c0] != 1 || st.deg[c0].load(Relaxed) != 255 {
                continue;
            }
            let mut c = c0;
            loop {
                let t = rec_of(g, st, c);
                if g.kind[t] != 1 {
                    break;
                }
                st.area[st.ix[t] as usize]
                    .fetch_add(st.area[st.ix[c] as usize].load(Relaxed), Relaxed);
                if st.deg[t].fetch_sub(1, AcqRel) != 1 {
                    break;
                }
                c = t;
            }
        }
    })
}
fn causes_of(
    g: &Grid,
    wo: &World,
    threads: usize,
    warped: bool,
    total_weight: u32,
    progress: &dyn Progress,
) -> Result<(Vec<Cause>, Vec<i32>), BakeError> {
    check(progress)?;
    let w = g.w;
    let total_rows = g.faces * w;
    let slices = grid_slices(g.n);
    let mut out = vec![Cause::default(); g.kind.len()];
    let mut cont = vec![0i32; g.kind.len()];
    for chunk in 0..slices {
        check(progress)?;
        let start = chunk * total_rows / slices;
        let end = (chunk + 1) * total_rows / slices;
        let rows: Vec<std::sync::Mutex<(&mut [Cause], &mut [i32])>> = out[start * w..end * w]
            .chunks_mut(w)
            .zip(cont[start * w..end * w].chunks_mut(w))
            .map(std::sync::Mutex::new)
            .collect();
        let next = AtomicUsize::new(0);
        let stopped = AtomicBool::new(false);
        std::thread::scope(|s| {
            for _ in 0..threads {
                s.spawn(|| {
                    loop {
                        if stopped.load(Relaxed) || progress.cancelled() {
                            stopped.store(true, Relaxed);
                            break;
                        }
                        let offset = next.fetch_add(1, Relaxed);
                        if offset >= rows.len() {
                            break;
                        }
                        let r = start + offset;
                        let mut row = rows[offset].lock().unwrap();
                        let (f, j) = (r / w, (r % w) as i64 - 1);
                        for i in 0..w {
                            if g.kind[r * w + i] != 0 {
                                let p = g.place(f, i as i64 - 1, j);
                                (row.0[i], row.1[i]) =
                                    wo.causes(if warped { wo.warp(p) } else { p }, false);
                            }
                        }
                    }
                });
            }
        });
        drop(rows);
        if stopped.load(Relaxed) || progress.cancelled() {
            return Err(BakeError::Cancelled);
        }
        tick(progress, slice_weight(total_weight, slices, chunk))?;
    }
    for &(d, s) in &g.copies {
        out[d as usize] = out[s as usize];
        cont[d as usize] = cont[s as usize]
    }
    Ok((out, cont))
}
/// Which ground below the crust's sea level is sea: the ocean and every body of water of at least `share` of the sphere. The others are
/// basins that become land. Decided once, on a grid of its own (cells of 2.8 km: a narrower strait does not count), for all levels.
struct Basins {
    n: usize,
    share_ppm: i64,
    tab: Vec<i64>,
    mark: Vec<u8>,
}
const SEA: u8 = 1;
const FILL: u8 = 2;
impl Basins {
    fn new(
        wo: &World,
        n: usize,
        share_ppm: i64,
        threads: usize,
        progress: &dyn Progress,
    ) -> Result<Self, BakeError> {
        check(progress)?;
        let g = Grid::new(n, wo.r_m);
        let w = g.w;
        let total_rows = g.faces * w;
        let slices = grid_slices(n);
        let mut mark = Vec::with_capacity(g.kind.len());
        for chunk in 0..slices {
            let start = chunk * total_rows / slices;
            let end = (chunk + 1) * total_rows / slices;
            let rows: Vec<Vec<u8>> = super::parallel_try(
                end - start,
                threads,
                &|| progress.cancelled(),
                || (),
                |(), offset| {
                    let r = start + offset;
                    (0..w)
                        .map(|i| {
                            if g.kind[r * w + i] == 0 {
                                return 0;
                            }
                            u8::from(
                                wo.causes(g.place(r / w, i as i64 - 1, (r % w) as i64 - 1), true)
                                    .1 as i64
                                    <= wo.sea,
                            ) * FILL
                        })
                        .collect()
                },
            )
            .ok_or(BakeError::Cancelled)?;
            for row in rows {
                mark.extend(row);
            }
            tick(progress, 4)?;
        }
        let least = (6 * n * n) as i64 * 256 / 1_000_000 * share_ppm;
        let mut done = vec![false; mark.len()];
        for c0 in 0..mark.len() {
            if c0 & 65_535 == 0 {
                check(progress)?;
            }
            if mark[c0] == 0 || done[c0] {
                continue;
            }
            let (mut body, mut k, mut area) = (vec![c0], 0, 0i64);
            done[c0] = true;
            while k < body.len() {
                if k & 16_383 == 0 {
                    check(progress)?;
                }
                let c = body[k];
                k += 1;
                area += g.cellw[c % (w * w)] as i64;
                for d in 0..8 {
                    let t = g.owner_of(g.target(c, d));
                    if mark[t] != 0 && !done[t] {
                        done[t] = true;
                        body.push(t)
                    }
                }
            }
            if area >= least {
                for c in body {
                    mark[c] = SEA
                }
            }
        }
        for &(d, s) in &g.copies {
            mark[d as usize] = mark[s as usize]
        }
        tick(progress, 4)?;
        Ok(Basins {
            n,
            share_ppm,
            tab: tab_of(n),
            mark,
        })
    }
    /// The marks of the four nodes around a place, together.
    fn at(&self, p: [i64; 3]) -> u8 {
        let (f, i, j, _, _) = locate(&self.tab, p);
        let w = self.n + 3;
        let c = f * w * w + (j + 1) * w + i + 1;
        self.mark[c] | self.mark[c + 1] | self.mark[c + w] | self.mark[c + w + 1]
    }
}
/// Divides the nodes into land (1) and sea (2). `cont` is the crust field. A node that the coarser level holds keeps what it is there; one
/// between them follows the coarse nodes around it. What neither these nor `Basins` know is sea where it hangs together with the sea.
#[allow(clippy::too_many_arguments)]
fn shores(
    g: &mut Grid,
    wo: &World,
    cause: &mut [Cause],
    cont: &[i32],
    prev: Option<(&Grid, &State)>,
    warped: bool,
    threads: usize,
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    let (w, basins) = (g.w, wo.basins.as_ref().unwrap());
    const OPEN: u8 = 4;
    let rows: Vec<Vec<u8>> = super::parallel_try(
        g.faces * w,
        threads,
        &|| progress.cancelled(),
        || (),
        |(), r| {
            (0..w)
                .map(|x| {
                    let c = r * w + x;
                    if g.kind[c] != 1 {
                        return 0;
                    }
                    let (f, i, j, low) = (
                        r / w,
                        x as i64 - 1,
                        (r % w) as i64 - 1,
                        cont[c] as i64 <= wo.sea,
                    );
                    let around = match prev {
                        Some((pg, ps)) => {
                            let of = |i: i64, j: i64| {
                                let t = pg.owner_of(pg.id(f, i, j) as usize);
                                if pg.kind[t] == 2 {
                                    SEA
                                } else {
                                    let old = ps.cause[ps.ix[t] as usize];
                                    u8::from(old.filled()) * FILL
                                        | u8::from(old.geology & BASIN != 0) * FLOODED
                                }
                            };
                            let (a, b, x, y) = (i >> 1, j >> 1, i & 1, j & 1);
                            if x + y == 0 {
                                let old = of(a, b);
                                let shore = old & (SEA | FILL);
                                return (if shore == 0 { 1 } else { shore << 4 }) | (old & FLOODED);
                            }
                            of(a, b) | of(a + x, b + y) | of(a + x, b) | of(a, b + y)
                        }
                        None => {
                            if low {
                                let p = g.place(f, i, j);
                                basins.at(if warped { wo.warp(p) } else { p })
                            } else {
                                0
                            }
                        }
                    };
                    let shore = if !low {
                        1
                    } else if around & SEA != 0 {
                        SEA << 4
                    } else if around & FILL != 0 {
                        FILL << 4
                    } else {
                        OPEN << 4
                    };
                    shore | (around & FLOODED)
                })
                .collect()
        },
    )
    .ok_or(BakeError::Cancelled)?;
    let mut mark = rows.concat();
    // The open ones: from the sea, neighbour by neighbour. What is reached does not depend on the order.
    let mut reached: Vec<u32> = vec![];
    for c in 0..mark.len() {
        if mark[c] >> 4 == OPEN && (0..8).any(|d| mark[g.owner_of(g.target(c, d))] >> 4 == SEA) {
            reached.push(c as u32)
        }
    }
    let mut pops = 0u32;
    while let Some(c) = reached.pop() {
        if pops & 16_383 == 0 {
            check(progress)?;
        }
        pops = pops.wrapping_add(1);
        if mark[c as usize] >> 4 != OPEN {
            continue;
        }
        mark[c as usize] = SEA << 4;
        for d in 0..8 {
            let t = g.owner_of(g.target(c as usize, d));
            if mark[t] >> 4 == OPEN {
                reached.push(t as u32)
            }
        }
    }
    for c in 0..mark.len() {
        if mark[c] >> 4 == SEA {
            g.kind[c] = 2
        } else {
            if mark[c] >> 4 != 0 {
                cause[c].geology |= 128;
            }
            if mark[c] & FLOODED != 0 {
                cause[c].geology |= BASIN;
            }
        }
    }
    if warped {
        join_seas(
            g,
            cause,
            cont,
            wo.sea,
            prev.is_some(),
            wo.basins.as_ref().unwrap().share_ppm,
            threads,
            progress,
        )?;
    }
    Ok(())
}
/// A strait that `Basins` saw can close between two nodes of this level, and ponds arise at a coast. A pond (under 100 km2, and not in the
/// coarser level) becomes land; any other piece of the sea gets its strait back, by the shortest way over low crust.
#[allow(clippy::too_many_arguments)]
fn join_seas(
    g: &mut Grid,
    cause: &mut [Cause],
    cont: &[i32],
    sea: i64,
    finer: bool,
    share_ppm: i64,
    threads: usize,
    progress: &dyn Progress,
) -> Result<(), BakeError> {
    fn find(up: &mut [u32], mut x: u32) -> u32 {
        while up[x as usize] != x {
            up[x as usize] = up[up[x as usize] as usize];
            x = up[x as usize];
        }
        x
    }
    fn join(up: &mut [u32], a: u32, b: u32) {
        let (a, b) = (find(up, a), find(up, b));
        up[a.max(b) as usize] = a.min(b);
    }
    let w = g.w;
    // Each row's pieces of sea, first and last column, ghosts among them; then pieces that touch, in the next row or as a ghost and its owner.
    let rows: Vec<Vec<(u32, u32)>> = super::parallel_try(
        g.faces * w,
        threads,
        &|| progress.cancelled(),
        || (),
        |(), r| {
            let mut out: Vec<(u32, u32)> = vec![];
            for x in 0..w {
                if g.kind[g.owner_of(r * w + x)] == 2 {
                    match out.last_mut() {
                        Some(l) if l.1 + 1 == x as u32 => l.1 += 1,
                        _ => out.push((x as u32, x as u32)),
                    }
                }
            }
            out
        },
    )
    .ok_or(BakeError::Cancelled)?;
    let first: Vec<u32> = rows
        .iter()
        .scan(0u32, |n, r| {
            let a = *n;
            *n += r.len() as u32;
            Some(a)
        })
        .collect();
    let run_of = |c: usize| -> u32 {
        let r = c / w;
        first[r] + rows[r].partition_point(|l| l.1 < (c % w) as u32) as u32
    };
    let mut up: Vec<u32> = (0..first[rows.len() - 1] + rows[rows.len() - 1].len() as u32).collect();
    for r in 0..rows.len() {
        if (r + 1) % w == 0 {
            continue;
        }
        let mut k = 0;
        for (a, l) in rows[r].iter().enumerate() {
            while k < rows[r + 1].len() && rows[r + 1][k].1 + 1 < l.0 {
                k += 1
            }
            let mut b = k;
            while b < rows[r + 1].len() && rows[r + 1][b].0 <= l.1 + 1 {
                join(&mut up, first[r] + a as u32, first[r + 1] + b as u32);
                b += 1
            }
        }
    }
    for &(d, s) in &g.copies {
        if g.kind[s as usize] == 2 {
            join(&mut up, run_of(d as usize), run_of(s as usize))
        }
    }
    let mut size = vec![0u32; up.len()];
    for r in 0..rows.len() {
        for (a, l) in rows[r].iter().enumerate() {
            let k = find(&mut up, first[r] + a as u32);
            size[k as usize] += (l.0..=l.1)
                .filter(|&x| g.kind[r * w + x as usize] == 2)
                .count() as u32;
        }
    }
    let all = (g.faces * g.n * g.n) as u64;
    let least = (all * share_ppm as u64 / 1_000_000) as u32;
    let pond = (all * 100 / 12_566_371) as u32;
    let mut parts: std::collections::BTreeMap<u32, Vec<u32>> = Default::default();
    for r in 0..rows.len() {
        for (a, l) in rows[r].iter().enumerate() {
            let k = find(&mut up, first[r] + a as u32);
            // A share of the least size is spared for the lattice's uneven cells: such a sea is one that `Basins` kept.
            if size[k as usize] < least / 2 {
                parts.entry(k).or_default().extend(
                    (l.0..=l.1)
                        .map(|x| (r * w) as u32 + x)
                        .filter(|&c| g.kind[c as usize] == 2),
                )
            }
        }
    }
    let mut dug: HashMap<usize, u32> = HashMap::new();
    for (k, nodes) in parts {
        check(progress)?;
        let coarse = |c: usize| finer && (c % w) & 1 == 1 && (c / w % w) & 1 == 1; // (i, j) = (column - 1, row - 1), both even
        if (nodes.len() as u32) < pond.max(1) && !nodes.iter().any(|&c| coarse(c as usize)) {
            for &c in &nodes {
                g.kind[c as usize] = 1;
                cause[c as usize].geology |= 128
            }
            continue;
        }
        let mine = find(&mut up, k);
        let mut from: HashMap<usize, usize> =
            nodes.iter().map(|&c| (c as usize, usize::MAX)).collect();
        let mut heap: std::collections::BinaryHeap<_> = nodes
            .iter()
            .map(|&c| std::cmp::Reverse((0i64, c as usize)))
            .collect();
        let mut pops = 0u32;
        'way: while let Some(std::cmp::Reverse((far, c))) = heap.pop() {
            if pops & 4095 == 0 {
                check(progress)?;
            }
            pops = pops.wrapping_add(1);
            for d in 0..8 {
                let t = g.owner_of(g.target(c, d));
                if g.kind[t] == 0 || from.contains_key(&t) {
                    continue;
                }
                if g.kind[t] == 2 {
                    let other = match dug.get(&t) {
                        Some(&o) => o,
                        None => run_of(t),
                    };
                    if find(&mut up, other) == mine {
                        continue;
                    }
                    let mut x = c;
                    while from[&x] != usize::MAX {
                        g.kind[x] = 2;
                        dug.insert(x, k);
                        x = from[&x];
                    }
                    join(&mut up, k, other);
                    break 'way;
                }
                from.insert(t, c);
                heap.push(std::cmp::Reverse((
                    far + 30 + ((cont[t] as i64 - sea) * 1000 / ONE).max(0),
                    t,
                )));
            }
        }
    }
    Ok(())
}
fn atoms<T, F: Fn(usize) -> T>(n: usize, f: F) -> Vec<T> {
    (0..n).map(f).collect()
}
fn state(g: &Grid, mut cause: Vec<Cause>, depth: Vec<u32>) -> State {
    let n = g.kind.len();
    // The causes of the land nodes move to the front of their own array, which is then cut: no second array beside it.
    let mut ix = depth;
    let mut m = 1;
    assert!(g.kind[0] != 1);
    for c in 0..n {
        if g.kind[c] == 1 {
            cause[m] = cause[c];
            ix[c] = m as u32;
            m += 1
        }
    }
    cause.truncate(m);
    cause.shrink_to_fit();
    State {
        ix,
        h: atoms(n, |_| AtomicI32::new(i32::MAX)),
        new: atoms(n, |_| AtomicI32::new(0)),
        rdir: atoms(n, |_| AtomicU8::new(0)),
        area: atoms(m, |_| AtomicU64::new(0)),
        pin: atoms(m, |_| AtomicI64::new(0)),
        rin: atoms(m, |_| AtomicI64::new(0)),
        deg: atoms(n, |_| AtomicU8::new(0)),
        cause,
    }
}
/// The node that a land node drains to: its neighbour in the chosen direction, or the owner of that ghost.
fn rec_of(g: &Grid, st: &State, c: usize) -> usize {
    let t = g.target(c, st.rdir[c].load(Relaxed) as usize);
    if g.kind[t] == 0 {
        g.map.get(&(t as u32)).map_or(t, |&m| m as usize)
    } else {
        t
    }
}

/// A surface without pits: a flood from the sea (a heap keyed by height, then index); a land node gets its own height, or one unit
/// more than the node the flood came from.
fn flood<F: Fn(usize) -> (i64, bool)>(
    g: &Grid,
    st: &mut State,
    minimum_fill: i64,
    progress: &dyn Progress,
    own: F,
) -> Result<(), BakeError> {
    check(progress)?;
    let mut heap = std::collections::BinaryHeap::new();
    for c in 0..g.kind.len() {
        if g.kind[c] == 2 {
            heap.push(std::cmp::Reverse((0i64, c)))
        }
    }
    if heap.is_empty() {
        panic!("no sea")
    }
    let mut pops = 0u32;
    while let Some(std::cmp::Reverse((h, c))) = heap.pop() {
        if pops & 4095 == 0 {
            check(progress)?;
        }
        pops = pops.wrapping_add(1);
        for d in 0..8 {
            // The heap holds owners; an owner's ghosts lead on.
            let mut t = g.target(c, d);
            if g.kind[t] == 0 {
                match g.map.get(&(t as u32)) {
                    Some(&m) => t = m as usize,
                    None => continue,
                }
            }
            if g.kind[t] != 1 || st.h[t].load(Relaxed) != i32::MAX {
                continue;
            }
            let (original, inherited) = own(t);
            let nh = (h + 1).max(original);
            if inherited || nh - original >= minimum_fill {
                st.cause[st.ix[t] as usize].geology |= BASIN;
            }
            st.h[t].store(nh as i32, Relaxed);
            heap.push(std::cmp::Reverse((nh, t)));
        }
    }
    Ok(())
}

/// `feet_of` keeps the uplift in steps of this.
const FEET: i64 = 8;
/// The strong uplift nearby, from a coarse level's causes: a node's own (at most 400 units, volcanoes aside), or a neighbour's less what
/// takes it to nothing in 60 km. It falls evenly away from the mountains, so its contour lines run along their edge.
fn feet_of(g: &Grid, cause: &[Cause]) -> Shadow {
    let w = g.w;
    let mut fac: Vec<u16> = cause
        .iter()
        .map(|c| (c.hu.clamp(0, 400_000) as i64 * (255 - c.f[2] as i64) / 255 / FEET) as u16)
        .collect();
    for _ in 0..16 {
        let old = fac.clone();
        for c in 0..fac.len() {
            if g.kind[c] != 0 {
                for d in 0..8 {
                    let drop = 400_000 / FEET * g.cell_m / 60_000 * 65536
                        / g.inv_of(c % (w * w), d) as i64;
                    fac[c] = fac[c].max((old[g.target(c, d)] as i64 - drop).max(0) as u16);
                }
            }
        }
        for &(d, s) in &g.copies {
            fac[d as usize] = fac[s as usize]
        }
    }
    Shadow {
        n: g.n,
        tab: tab_of(g.n),
        fac,
    }
}
/// Rain behind and before mountains, from a coarse level's ground and 24 samples
/// 12 km apart against the prevailing low wind.
fn shadow_of(
    g: &Grid,
    st: &State,
    threads: usize,
    progress: &dyn Progress,
) -> Result<Shadow, BakeError> {
    let tab = tab_of(g.n);
    let w = g.w;
    let fac: Vec<AtomicU32> = atoms(g.kind.len(), |_| AtomicU32::new(256));
    let r = g.r_m * 1024;
    par(threads, g.faces * w, progress, |row| {
        for c in row * w..row * w + w {
            if g.kind[c] == 0 {
                continue;
            }
            let (f, i, j) = (row / w, (c % w) as i64 - 1, (row % w) as i64 - 1);
            let x = g.place(f, i, j);
            let rxy = ((x[0] as i128 * x[0] as i128 + x[1] as i128 * x[1] as i128) as u128).isqrt()
                as i64;
            if rxy < r / 50 {
                continue;
            }
            let [wind, _] = winds(x.map(|v| v * UNIT / r));
            let speed = wind.iter().map(|v| v * v).sum::<i64>().isqrt();
            if speed == 0 {
                continue;
            }
            let h0 = wind_height(st.h[c].load(Relaxed));
            let (mut bar, mut land, mut h2) = (0i64, 0i64, 0i64);
            for k in 1..=24i64 {
                let s = 12 * KM * k;
                let y = std::array::from_fn(|axis| x[axis] - wind[axis] * s / speed);
                let (cf, ci, cj, a, b) = locate(&tab, y);
                let t = g.id(
                    cf,
                    (ci + (a >= 128) as usize) as i64,
                    (cj + (b >= 128) as usize) as i64,
                ) as usize;
                let hk = wind_height(st.h[t].load(Relaxed));
                if hk > 0 {
                    land += 1
                }
                if k == 2 {
                    h2 = hk
                }
                bar = bar.max((hk - h0) * (25 - k) / 24);
            }
            let mut v = 256 * 1400 / (1400 + bar);
            v = v * (256 - 90 * land / 24) >> 8;
            v += (h0 - h2).clamp(0, 1000) * 120 / 1000;
            fac[c].store(v.clamp(50, 400) as u32, Relaxed);
        }
    })?;
    let mut out: Vec<u16> = fac.iter().map(|x| x.load(Relaxed) as u16).collect();
    for &(d, s) in &g.copies {
        out[d as usize] = out[s as usize]
    }
    Ok(Shadow {
        n: g.n,
        tab,
        fac: out,
    })
}

fn wind_height(height: i32) -> i64 {
    // Wind sees the surface of an ocean, not its floor.
    i64::from(height.max(0)) / HU
}

/// The ghosts that no other face holds, once the others are copied.
fn ends(g: &Grid, h: &mut [i32], water: &mut [u32], kl: &mut [[u8; 8]], amp: &mut [u16]) {
    // The four ghosts past a face's corners do not exist: the corner's own values. The ghost past the end of an edge's row is the
    // row's straight continuation, so both faces of the edge see the same four heights along it.
    let n = g.n as i64;
    for f in 0..g.faces {
        for (ci, cj) in [(0, 0), (n, 0), (0, n), (n, n)] {
            let (c, gi, gj) = (
                g.id(f, ci, cj) as usize,
                if ci == 0 { -1 } else { n + 1 },
                if cj == 0 { -1 } else { n + 1 },
            );
            let (inner_i, inner_j) = (
                g.id(f, if ci == 0 { 1 } else { n - 1 }, cj) as usize,
                g.id(f, ci, if cj == 0 { 1 } else { n - 1 }) as usize,
            );
            let (corner, along_i, along_j) = (
                g.id(f, gi, gj) as usize,
                g.id(f, gi, cj) as usize,
                g.id(f, ci, gj) as usize,
            );
            h[corner] = h[c];
            water[corner] = water[c];
            kl[corner] = kl[c];
            amp[corner] = amp[c];
            h[along_i] = 2 * h[c] - h[inner_i];
            h[along_j] = 2 * h[c] - h[inner_j];
        }
    }
}
/// The baked maps, each face with the ring of one ghost texel: index `face * w * w + (j + 1) * w + (i + 1)`, `w = n + 3`.
pub(super) struct Maps {
    pub n: usize,
    pub w: usize,
    pub h: Vec<i32>,
    pub water: Vec<u32>,
    pub rain: Vec<u8>,
    pub land: Vec<u8>,
    pub klass: Vec<[u8; 8]>,
    pub amp: Vec<u16>,
    /// Per cell, at its corner (i, j): bit 0, a river runs through it from corner to corner along i = j; bit 1, along the other diagonal.
    pub cut: Vec<u8>,
    pub lakes: Vec<lakes::LakeNode>,
}

/// The strength of the fine detail per landscape: the mean slope (Q16), the greatest factor (Q8), the strength (Q8).
const S0: [i64; 8] = [16384, 16384, 6554, 6554, 7864, 6554, 7864, 1311];
const FOCUS: [i64; 8] = [448, 448, 576, 448, 512, 512, 512, 448];
const STRENGTH: [i64; 8] = [256, 230, 115, 102, 154, 180, 154, 30];

#[cfg(test)]
pub(super) fn build(seed: u64, id: u8, radius_m: u32, n_top: usize, workers: usize) -> Maps {
    build_with_progress(
        seed,
        id,
        radius_m,
        n_top,
        workers,
        &crate::progress::NoProgress,
    )
    .expect("uncancellable maps build")
}

pub(super) fn build_with_progress(
    seed: u64,
    id: u8,
    radius_m: u32,
    n_top: usize,
    workers: usize,
    progress: &dyn Progress,
) -> Result<Maps, BakeError> {
    check(progress)?;
    let seed = body_seed(seed, id);
    // The cubed-sphere ghost ring needs at least four intervals on the first grid.
    let levels = (STEP_COUNTS.len() as u32 - 1).min(n_top.ilog2() - 2);
    let mut erosion = Erosion {
        threads: workers,
        seed: stream(seed, 90),
    };
    let mut world = World::new(seed, i64::from(radius_m));
    let mut prev: Option<(Grid, State)> = None;
    let (mut rain, mut rocks) = (Vec::new(), Vec::new());
    for l in 0..=levels {
        check(progress)?;
        let n = n_top >> (levels - l);
        let u = 1u32 << (2 * l);
        // Small levels on one thread: starting threads costs more than their work. The result does not depend on the count.
        let threads = if n <= 128 && n != n_top { 1 } else { workers };
        erosion.threads = threads;
        let mut g = Grid::new(n, world.r_m);
        let warped = l >= WARP_LEVEL;
        let (mut cause, cont) = causes_of(&g, &world, threads, warped, 6 * u, progress)?;
        if l == 0 {
            // Sea level: the quantile of the crust field that gives the wanted share of land.
            let mut v: Vec<i64> = (0..g.kind.len())
                .filter(|&c| g.kind[c] == 1)
                .map(|c| cont[c] as i64)
                .collect();
            v.sort_unstable();
            world.sea = v[(v.len() - 1) * SEA_PERCENT / 100];
            world.basins = Some(Basins::new(
                &world,
                n_top / 4,
                MIN_SEA_PPM,
                workers,
                progress,
            )?);
        }
        let from = if warped && l == WARP_LEVEL {
            None
        } else {
            prev.as_ref().map(|(g, st)| (g, st))
        };
        shores(
            &mut g, &world, &mut cause, &cont, from, warped, threads, progress,
        )?;
        tick(progress, u)?;
        if l == levels {
            // The state compacts causes to land cells. Keep the final grid's
            // rain here, while it still covers the sea.
            (rain, rocks) = climate_tiles(&g, &cause, threads, progress)?;
        }
        let feet = (l == 1).then(|| feet_of(&g, &cause));
        // The sea's depth by the crust field, in m; the rest of the field is not kept.
        let depth: Vec<u32> = (0..g.kind.len())
            .map(|c| {
                if g.kind[c] == 2 {
                    ((world.sea - cont[c] as i64) * 1000 / ONE).clamp(0, 32767) as u32
                } else {
                    0
                }
            })
            .collect();
        drop(cont);
        let mut st = state(&g, cause, depth);
        for c in 0..g.kind.len() {
            if g.kind[c] == 2 {
                st.h[c].store(0, Relaxed)
            }
        }
        match &prev {
            // The first surface: a flood from the sea over random heights.
            // and over broad swells, which send the first rivers of the plains round about; over random heights alone they ran in
            // straight lines along the lattice, side by side.
            None => flood(&g, &mut st, 12 * HU, progress, |t| {
                let y = g.place(
                    t / (g.w * g.w),
                    (t % g.w) as i64 - 1,
                    (t % (g.w * g.w) / g.w) as i64 - 1,
                );
                let z = (((fbm(stream(seed, 50), y, 28, 25) + ONE) * PLAINS_SWELL_M) >> 22).max(0)
                    * HU
                    + (mix(erosion.seed ^ 77 ^ t as u64) >> 44) as i64 * 40;
                (z, false)
            })?,
            Some((pg, ps)) if warped && l == WARP_LEVEL => {
                // The coarse ground read at shifted places, then flooded: the shift bends what the lattice made straight.
                let tab = tab_of(pg.n);
                let own: Vec<AtomicI32> = atoms(g.kind.len(), |_| AtomicI32::new(0));
                par(threads, g.faces * g.w, progress, |r| {
                    for c in r * g.w..(r + 1) * g.w {
                        if g.kind[c] != 1 {
                            continue;
                        }
                        let (f, i, j) = (r / g.w, (c % g.w) as i64 - 1, (r % g.w) as i64 - 1);
                        let (cf, ci, cj, a, b) = locate(&tab, world.warp(g.place(f, i, j)));
                        let at = |i: usize, j: usize| {
                            ps.h[pg.id(cf, i as i64, j as i64) as usize].load(Relaxed) as i64
                        };
                        let v = ((at(ci, cj) * (256 - a) + at(ci + 1, cj) * a) * (256 - b)
                            + (at(ci, cj + 1) * (256 - a) + at(ci + 1, cj + 1) * a) * b)
                            >> 16;
                        let ran = (mix(erosion.seed ^ 99 ^ c as u64) >> 46) as i64;
                        let old = pg.owner_of(pg.id(
                            cf,
                            ci as i64 + i64::from(a >= 128),
                            cj as i64 + i64::from(b >= 128),
                        ) as usize);
                        let inherited =
                            pg.kind[old] == 1 && ps.cause[ps.ix[old] as usize].geology & BASIN != 0;
                        let raw = (v + ran).clamp(1, 700_000_000) as i32;
                        own[c].store(raw | if inherited { i32::MIN } else { 0 }, Relaxed);
                    }
                })?;
                flood(&g, &mut st, 3 * HU, progress, |t| {
                    let raw = own[t].load(Relaxed);
                    (i64::from(raw & i32::MAX), raw < 0)
                })?;
            }
            Some((pg, ps)) => {
                // Twice as fine. A post between others stands above the lowest of them: so no pit arises, and nothing has to be filled.
                let at = |f: usize, i: i64, j: i64| -> i64 {
                    let c = pg.id(f, i, j);
                    let h = ps.h[c as usize].load(Relaxed);
                    h as i64
                };
                // 1. Every river link of the coarse grid gets a way through the fine grid: straight or bent, by the hash of its upper end.
                //    A post on a way takes the lowest of its ways' heights; so it stands below its source and above the next post.
                let via: Vec<AtomicI32> = atoms(g.kind.len(), |_| AtomicI32::new(i32::MAX));
                let own_fine = |c: u32| -> usize {
                    if g.kind[c as usize] != 0 {
                        c as usize
                    } else {
                        g.map.get(&c).copied().unwrap_or(c) as usize
                    }
                };
                let pw = pg.w;
                par(threads, pg.faces * pw, progress, |r| {
                    for c in r * pw..r * pw + pw {
                        if pg.kind[c] != 1 {
                            continue;
                        }
                        let (f, i, j) = (r / pw, (c % pw) as i64 - 1, (r % pw) as i64 - 1);
                        let d = ps.rdir[c].load(Relaxed) as usize;
                        let (hs, hr) = (
                            ps.h[c].load(Relaxed) as i64,
                            ps.h[rec_of(pg, ps, c)].load(Relaxed) as i64,
                        );
                        let (x, y) = (DI[d] as i64, DJ[d] as i64);
                        let ran = mix(erosion.seed ^ 0x99 ^ ((l as u64) << 40) ^ c as u64);
                        let pick = ran & 7;
                        let (ii, jj) = (2 * i, 2 * j);
                        // Links at a cube's corner stay straight, and slanting ones over a face's edge: no way leaves the ghost ring.
                        let pn = pg.n as i64;
                        let corner = (i == 0 || i == pn) && (j == 0 || j == pn);
                        let free = !corner
                            && (x == 0
                                || y == 0
                                || (i + x >= 0 && i + x <= pn && j + y >= 0 && j + y <= pn));
                        let set = |a: i64, b: i64, num: i64, den: i64| {
                            let c = own_fine(g.id(f, a, b));
                            if g.kind[c] != 1 {
                                return;
                            }
                            via[c].fetch_min(
                                (hr + (hs - hr) * num / den).clamp(hr + 1, (hs - 1).max(hr + 1))
                                    as i32,
                                Relaxed,
                            );
                        };
                        if x == 0 || y == 0 {
                            let side = if !free || pick < 2 {
                                0
                            } else if pick < 5 {
                                1
                            } else {
                                -1
                            };
                            set(ii + x + side * y, jj + y + side * x, 1, 2);
                        } else if !free || pick < 3 {
                            set(ii + x, jj + y, 1, 2)
                        } else if pick < 5 {
                            set(ii + x, jj, 2, 3);
                            set(ii + 2 * x, jj + y, 1, 3)
                        } else {
                            set(ii, jj + y, 2, 3);
                            set(ii + x, jj + 2 * y, 1, 3)
                        }
                    }
                })?;
                // 2. The others stand between their neighbours, above the lowest of them: no pit arises, nothing has to be filled.
                for pass in 0..2 {
                    par(threads, g.faces * g.w, progress, |r| {
                        let (f, j) = (r / g.w, (r % g.w) as i64 - 1);
                        if j < 0 || j > n as i64 {
                            return;
                        }
                        for i in 0..=n as i64 {
                            let c = g.id(f, i, j) as usize;
                            let odd = (i & 1) + (j & 1);
                            if g.kind[c] != 1 || (odd == 2) != (pass == 1) {
                                continue;
                            }
                            let (a, b) = (i >> 1, j >> 1);
                            if odd == 0 {
                                st.h[c].store(at(f, a, b).max(1) as i32, Relaxed);
                                continue;
                            }
                            let on = via[c].load(Relaxed);
                            if on != i32::MAX {
                                st.h[c].store(on, Relaxed);
                                continue;
                            }
                            let (lo, hi, mean) = if odd == 1 {
                                let (u, v) = (at(f, a, b), at(f, a + (i & 1), b + (j & 1)));
                                (u.min(v), u.max(v), (u + v) / 2)
                            } else {
                                let cw = g.creep_w[c % (g.w * g.w)];
                                let (mut lo, mut hi, mut sum, mut wsum) =
                                    (i64::MAX, i64::MIN, 0i64, 0i64);
                                for d in 0..8 {
                                    let h = st.h[g.target(c, d)].load(Relaxed);
                                    if h == i32::MAX {
                                        continue;
                                    }
                                    let h = i64::from(h);
                                    lo = lo.min(h);
                                    hi = hi.max(h);
                                    let wt = i64::from(cw[d]);
                                    if wt > 0 {
                                        sum += h * wt;
                                        wsum += wt;
                                    }
                                }
                                (lo, hi, if wsum > 0 { sum / wsum } else { (lo + hi) / 2 })
                            };
                            let ran = (mix(erosion.seed ^ 99 ^ c as u64) >> 48) as i64 - 32768;
                            st.h[c].store(
                                (mean + (hi - lo) * (ran + 9000) / 80000 + (ran + 32768) * 3)
                                    .max(lo + 1) as i32,
                                Relaxed,
                            );
                        }
                    })?;
                    refresh(&g, &st.h);
                }
            }
        }
        drop(prev.take());
        refresh(&g, &st.h);
        tick(progress, u)?;
        for step_idx in 0..STEP_COUNTS[l as usize] {
            let salt = (step_idx as u64).wrapping_mul(0x9E37_79B9_7F4A_7C15);
            step(
                &g,
                &mut st,
                &erosion,
                EROSION_STEP_Q16[l as usize],
                2 * (levels - l),
                salt,
                u,
                progress,
            )?;
        }
        if feet.is_some() {
            world.feet = feet
        }
        if l == 1 {
            world.shadow = Some(shadow_of(&g, &st, threads, progress)?)
        }
        if l < levels {
            // Refinement reuses the coarse heights, receivers and shores.
            st.new = Vec::new();
            st.area = Vec::new();
            st.pin = Vec::new();
            st.rin = Vec::new();
            st.deg = Vec::new();
            g.inv = Default::default();
            g.creep_w = Vec::new();
            g.cellw = Vec::new();
        }
        prev = Some((g, st));
    }
    let (g, mut st) = prev.unwrap();
    let threads = workers;
    erosion.threads = threads;
    let u_top = 1u32 << (2 * levels);
    let q_top = (u_top / 4).max(1);
    mouths(&g, &mut st, &erosion, u_top, q_top, progress)?;
    // Rivers that cross a cell slantwise, for the reader, which cuts them through the saddle that its curves leave there.
    let (len, w) = (g.kind.len(), g.w);
    let mut cut = vec![0u8; len];
    {
        let own = |c: usize| {
            if g.kind[c] == 0 {
                g.map.get(&(c as u32)).map_or(c, |&m| m as usize)
            } else {
                c
            }
        };
        let link = |a: usize, b: usize| {
            let (a, b) = (own(a), own(b));
            g.kind[a] == 1 && rec_of(&g, &st, a) == b && st.h[a].load(Relaxed) > st.h[b].load(Relaxed)
            // Not the gullies of single texels: their cuts crease rough high ground, and their pits are shallow.
            && st.area[st.ix[a] as usize].load(Relaxed) >= CUT_WATER_TEXELS << 8
        };
        let rows: Vec<Vec<u8>> = super::parallel_try(
            g.faces * w,
            threads,
            &|| progress.cancelled(),
            || (),
            |(), r| {
                (0..w)
                    .map(|x| {
                        let (i, j) = (x as i64 - 1, (r % w) as i64 - 1);
                        let c = r * w + x;
                        let receiver = st.rdir[c].load(Relaxed) << RECEIVER_SHIFT;
                        if i < 0 || j < 0 || i >= g.n as i64 || j >= g.n as i64 {
                            return receiver;
                        }
                        // Only where the river's two texels lie below both others: on an even slope the curves leave no dam, and a cut would
                        // crease it.
                        let hh = |x: usize| st.h[x].load(Relaxed);
                        let (a, b, d, e) = (hh(c), hh(c + w + 1), hh(c + 1), hh(c + w));
                        receiver
                            | u8::from(
                                (link(c, c + w + 1) || link(c + w + 1, c)) && d.min(e) > a.max(b),
                            )
                            | u8::from(
                                (link(c + 1, c + w) || link(c + w, c + 1)) && a.min(b) > d.max(e),
                            ) << 1
                    })
                    .collect()
            },
        )
        .ok_or(BakeError::Cancelled)?;
        for (r, row) in rows.into_iter().enumerate() {
            cut[r * w..r * w + w].copy_from_slice(&row)
        }
    }
    st.new = vec![];
    st.pin = vec![];
    st.rin = vec![];
    st.deg = vec![];
    st.rdir = vec![];
    // The bake. Height in mm (sea: minus a depth by the crust field), water in texels, the landscapes' weights, the detail's strength.
    let mut h = vec![0i32; len];
    for c in 0..len {
        match g.kind[c] {
            2 => {
                let d = st.ix[c] as i64;
                h[c] = -((DROWN_M + 10 + (smooth(d, 0, 260) * 3300 >> 16) + d * 2) as i32) * 1000
            }
            1 => h[c] = st.h[c].load(Relaxed) / 64,
            _ => {}
        }
    }
    st.h = vec![];
    // Before a low shore the first texel of the sea is as shallow as the land is low, so the shore runs between the texels and not from
    // one land texel to the next.
    {
        let rows: Vec<Vec<(usize, i32)>> = super::parallel_try(
            g.faces * w,
            threads,
            &|| progress.cancelled(),
            || (),
            |(), r| {
                (r * w..r * w + w)
                    .filter(|&c| g.kind[c] == 2)
                    .filter_map(|c| {
                        let low = (0..8)
                            .map(|d| h[g.owner_of(g.target(c, d))])
                            .filter(|&x| x > 0)
                            .min()?;
                        (low < 12_000 && h[c] < -3000 - low).then_some((c, -3000 - low))
                    })
                    .collect()
            },
        )
        .ok_or(BakeError::Cancelled)?;
        for (c, z) in rows.into_iter().flatten() {
            h[c] = z
        }
    }
    let mut water = vec![0u32; len];
    for c in 0..len {
        if g.kind[c] == 1 {
            water[c] = (st.area[st.ix[c] as usize].load(Relaxed) >> 8).min(u32::MAX as u64) as u32
        }
    }
    st.area = vec![];
    tick(progress, u_top)?;
    coast(
        &g, &mut h, &mut water, &rocks, &erosion, u_top, q_top, progress,
    )?;
    restore_outfalls(&g, &mut h, &mut water, &cut, &[], progress)?;
    let lakes = lakes::retain(&g, &st, &mut h, &mut water, progress)?;
    if !lakes.is_empty() {
        for lake in &lakes {
            cut[lake.index as usize] |= RETAINED_BASIN;
        }
        restore_outfalls(&g, &mut h, &mut water, &cut, &lakes, progress)?;
    }
    cut.iter_mut().for_each(|bits| *bits &= 3);
    let land = land_tiles(&g, &st, &h, &water, &rocks, threads, progress)?;
    let mut kl = vec![[0u8, 0, 0, 0, 0, 0, 0, 255]; len];
    for c in 0..len {
        if g.kind[c] == 1 && h[c] > 0 {
            let cs = &st.cause[st.ix[c] as usize];
            kl[c] = klass(cs.f, cs.rain as i64, cs.hu as i64, Some(h[c] as i64 / 1000));
        }
    }
    drop(st);
    for &(d, s) in &g.copies {
        h[d as usize] = h[s as usize];
        water[d as usize] = water[s as usize];
        kl[d as usize] = kl[s as usize]
    }
    let mut amp = vec![20u16; len];
    let cell_mm = g.cell_mm;
    let rows: Vec<Vec<u16>> = super::parallel_try(
        g.faces * w,
        threads,
        &|| progress.cancelled(),
        || (),
        |(), r| {
            (r * w..r * w + w)
                .map(|c| {
                    // The octaves reach 60 m times the strength: never more than the ground's distance from the sea's level, so that they open no
                    // ponds on a shore and lift no islets before it; within 30 m of that level down to a fifth of it, because stamps reach further
                    // than octaves; and beside a low river bed little more than there.
                    let bed = if g.kind[c] == 1 {
                        (0..8)
                            .map(|d| h[g.owner_of(g.target(c, d))])
                            .filter(|&x| x > 0)
                            .min()
                            .unwrap_or(0) as i64
                    } else {
                        i64::MAX / 8
                    };
                    let off = (h[c].abs() as i64).min(4 * bed);
                    let most = off * 256 / 60_000 * (off / 300).clamp(20, 100) / 100 + 1;
                    if g.kind[c] != 1 || h[c] <= 0 {
                        return most.min(20) as u16;
                    }
                    let k = c % (w * w);
                    let hh = |x: usize| h[x].max(0) as i64; // a shore is no cliff because the sea is deep
                    // from the steps to both sides, not from the one across: that is 0 in a narrow valley, and the feet of its walls were as smooth
                    // as a plain. The post sampler suppresses relief beside river beds.
                    let side = |a: usize, b: usize, inv: i64| {
                        let (x, y) = (
                            (hh(a) - hh(c)) * inv / cell_mm,
                            (hh(b) - hh(c)) * inv / cell_mm,
                        );
                        (x * x + y * y) / 2
                    };
                    let slope = ((side(c + 1, c - 1, g.inv[0][k] as i64)
                        + side(c + w, c - w, g.inv[1][k] as i64))
                        as u64)
                        .isqrt() as i64; // Q16; exact below 2^50
                    let cw = g.creep_w[k];
                    let (mut csum, mut cwsum) = (0i64, 0i64);
                    for (d, &w_d) in cw.iter().enumerate() {
                        let wt = i64::from(w_d);
                        if wt > 0 {
                            csum += hh(g.target(c, d)) * wt;
                            cwsum += wt;
                        }
                    }
                    let crest = if cwsum > 0 { hh(c) - csum / cwsum } else { 0 };
                    let wk = kl[c];
                    let blend =
                        |t: [i64; 8]| (0..8).map(|k| wk[k] as i64 * t[k]).sum::<i64>() / 255;
                    let s0 = blend(S0).max(1);
                    let l0 = (s0 * cell_mm >> 17).max(1);
                    let t1 = (slope * 256 / s0).clamp(51, blend(FOCUS));
                    let t2 = (256 + 128 * crest / l0).clamp(160, 448);
                    let wat = water[c] as i64;
                    let fade = if wat <= 48 {
                        256
                    } else {
                        (256 * 48 / wat).max(140)
                    };
                    ((((blend(STRENGTH) * t1 >> 8) * t2 >> 8) * fade >> 8).clamp(1, 4000)).min(most)
                        as u16
                })
                .collect()
        },
    )
    .ok_or(BakeError::Cancelled)?;
    for (r, row) in rows.into_iter().enumerate() {
        amp[r * w..r * w + w].copy_from_slice(&row)
    }
    for &(d, s) in &g.copies {
        amp[d as usize] = amp[s as usize]
    }
    ends(&g, &mut h, &mut water, &mut kl, &mut amp);
    tick(progress, u_top)?;
    Ok(Maps {
        n: g.n,
        w: g.w,
        h,
        water,
        rain,
        land,
        klass: kl,
        amp,
        cut,
        lakes,
    })
}

fn climate_tiles(
    g: &Grid,
    cause: &[Cause],
    threads: usize,
    progress: &dyn Progress,
) -> Result<(Vec<u8>, Vec<u8>), BakeError> {
    let side = g.n / RAIN_TILE;
    let tile = RAIN_TILE as i64;
    let divisor = (RAIN_TILE * RAIN_TILE) as u32 * UNITS_PER_RAIN_STEP;
    super::parallel_try(
        g.faces * side,
        threads,
        &|| progress.cancelled(),
        || (),
        |(), row| {
            let (face, y) = (row / side, (row % side) as i64 * tile);
            (0..g.n as i64)
                .step_by(RAIN_TILE)
                .map(|x| {
                    let mut sum = 0u32;
                    let mut rocks = [0; 3];
                    for j in y..y + tile {
                        for i in x..x + tile {
                            let c = cause[g.id(face, i, j) as usize];
                            sum += u32::from(c.rain);
                            rocks[c.rock_kind()] += 1;
                        }
                    }
                    let rain = ((sum + divisor / 2) / divisor).min(u8::MAX.into()) as u8;
                    let rock = (0..3)
                        .max_by_key(|&i| (rocks[i], std::cmp::Reverse(i)))
                        .unwrap();
                    (rain, rock as u8)
                })
                .collect::<Vec<_>>()
        },
    )
    .map(|rows| rows.into_iter().flatten().unzip())
    .ok_or(BakeError::Cancelled)
}

/// Retained sediment potential: weatherable rock in gentle eroded terrain, plus
/// deposition in filled basins and low river valleys.
fn land_tiles(
    g: &Grid,
    st: &State,
    h: &[i32],
    water: &[u32],
    rocks: &[u8],
    threads: usize,
    progress: &dyn Progress,
) -> Result<Vec<u8>, BakeError> {
    let side = g.n / RAIN_TILE;
    let tile = RAIN_TILE as i64;
    let run = g.cell_mm * tile;
    super::parallel_try(
        g.faces * side,
        threads,
        &|| progress.cancelled(),
        || (),
        |(), row| {
            let (face, y) = (row / side, (row % side) as i64 * tile);
            let mut cells = Vec::with_capacity(side * 3);
            for (col, x) in (0..g.n as i64).step_by(RAIN_TILE).enumerate() {
                let (mut low, mut high, mut alluvium) = (i32::MAX, i32::MIN, 0);
                for j in y..y + tile {
                    for i in x..x + tile {
                        let c = g.id(face, i, j) as usize;
                        let owner = if i == 0 || j == 0 { g.owner_of(c) } else { c };
                        low = low.min(h[owner]);
                        high = high.max(h[owner]);
                        if g.kind[owner] == 1 {
                            let filled = st.cause[st.ix[owner] as usize].filled();
                            alluvium += if filled {
                                48
                            } else {
                                water[owner].min(63) as i64
                            };
                        }
                    }
                }
                let slope = (i64::from(high) - i64::from(low)) * 1000 / run;
                let rock = rocks[row * side + col];
                let sediment =
                    (195 + [0, 20, -35][rock as usize] + alluvium / 16 - slope / 3).clamp(0, 255);
                cells.extend([rock, sediment as u8, if low <= 0 { 0 } else { 255 }]);
            }
            cells
        },
    )
    .map(|rows| rows.concat())
    .ok_or(BakeError::Cancelled)
}

#[cfg(test)]
mod tests {
    //! Map invariants on the same small body as the witness.
    use super::*;
    use crate::planet::{CORPUS_RADIUS_M, CORPUS_SEED};

    const TEXELS: usize = 16;

    #[test]
    fn bathymetry_does_not_obstruct_wind() {
        assert_eq!(wind_height(-2000 * HU as i32), wind_height(0));
        assert_eq!(wind_height(500 * HU as i32), 500);
    }

    #[test]
    fn a_lake_without_a_lower_outlet_keeps_its_rim() {
        let mut grid = Grid::new(TEXELS, 10_000);
        let [bank, outlet, uphill] = [7, 8, 9].map(|i| grid.id(0, i, 8) as usize);
        let len = grid.kind.len();
        grid.kind.fill(0);
        let heights = [(bank, 899_000), (outlet, 900_000), (uphill, 905_000)];
        let mut h = vec![0; len];
        for (c, height) in heights {
            grid.kind[c] = 1;
            h[c] = height;
        }
        let mut water = vec![0; len];
        water[outlet] = 60;
        let mut routes = vec![0; len];
        routes[bank] = RETAINED_BASIN;
        routes[outlet] = 4 << RECEIVER_SHIFT;
        routes[uphill] = 4 << RECEIVER_SHIFT;
        let lake = lakes::LakeNode {
            index: bank as u32,
            level_mm: 900_000,
        };
        restore_outfalls(
            &grid,
            &mut h,
            &mut water,
            &routes,
            &[lake],
            &crate::progress::NoProgress,
        )
        .unwrap();
        for (c, height) in heights {
            assert_eq!(h[c], height, "texel {c}");
        }
        assert_eq!(water[outlet], 60);
    }

    #[test]
    fn a_low_coastal_saddle_reopens_to_the_sea() {
        let mut grid = Grid::new(TEXELS, 10_000);
        let [pool, saddle, sea] = [8, 9, 10].map(|i| grid.id(0, i, 8) as usize);
        let len = grid.kind.len();
        grid.kind.fill(0);
        grid.kind[pool] = 1;
        grid.kind[saddle] = 1;
        grid.kind[sea] = 2;
        let (mut h, mut water) = (vec![0; len], vec![0; len]);
        h[pool] = 1443;
        h[saddle] = 1693;
        h[sea] = -1500;
        water[pool] = 24;
        restore_outfalls(
            &grid,
            &mut h,
            &mut water,
            &vec![0; len],
            &[],
            &crate::progress::NoProgress,
        )
        .unwrap();
        assert_eq!((h[saddle], water[saddle]), (1442, 24));
        assert_eq!(h[sea], -1500);
    }

    #[test]
    fn shoreline_varies_along_flat_land_and_holds_drainage() {
        let n = 64;
        let grid = Grid::new(n, 39_000);
        let shore = n as i64 / 2;
        let build = |seed| {
            let mut height: Vec<i32> = (0..grid.kind.len())
                .map(|c| {
                    if (c % grid.w) as i64 <= shore {
                        -35_000
                    } else {
                        15_000
                    }
                })
                .collect();
            let mut water = vec![0; height.len()];
            for i in shore..n as i64 {
                water[grid.id(0, i, shore) as usize] = 100;
            }
            let rocks = vec![1; grid.faces * (n / RAIN_TILE).pow(2)];
            let erosion = Erosion { seed, threads: 1 };
            coast(
                &grid,
                &mut height,
                &mut water,
                &rocks,
                &erosion,
                1,
                1,
                &crate::progress::NoProgress,
            )
            .unwrap();
            height
        };
        let a = build(1);
        let b = build(2);
        let sample = |u, v| grid.id(0, u, v) as usize;
        assert_eq!(a[sample(shore, shore)], b[sample(shore, shore)]);
        assert_eq!(a[sample(shore + 4, shore + 8)], 15_000);
        let line = (8..24).map(|j| a[sample(shore, j)]);
        assert!(line.clone().max().unwrap() - line.min().unwrap() > 2000);
    }

    #[test]
    fn rocky_heads_keep_outcrops_beside_shoals() {
        let n = 64;
        let grid = Grid::new(n, 39_000);
        let cell = |i, j| grid.id(0, i, j) as usize;
        let stacks = [cell(30, 27), cell(30, 31)];
        let mut height: Vec<i32> = (0..grid.kind.len())
            .map(|c| if c % grid.w > 32 { 130_000 } else { -49_000 })
            .collect();
        let mut water = vec![0; height.len()];
        for at in stacks {
            height[at] = 62_000;
        }
        let rocks = vec![RockKind::Granite as u8; grid.faces * (n / RAIN_TILE).pow(2)];
        coast(
            &grid,
            &mut height,
            &mut water,
            &rocks,
            &Erosion {
                seed: 1,
                threads: 1,
            },
            1,
            1,
            &crate::progress::NoProgress,
        )
        .unwrap();
        assert!(
            stacks.iter().all(|&at| height[at] == 62_000),
            "{:?}",
            stacks.map(|at| height[at])
        );
        let shoal = height[cell(29, 27)];
        assert!((-20_000..0).contains(&shoal), "shoal {shoal} mm");
    }

    #[test]
    fn rain_tiles_include_the_sea_before_causes_are_compacted() {
        let mut grid = Grid::new(RAIN_TILE, i64::from(CORPUS_RADIUS_M));
        let mut causes = vec![
            Cause {
                rain: 256,
                ..Cause::default()
            };
            grid.kind.len()
        ];
        let sea = grid.id(0, 1, 1) as usize;
        grid.kind[sea] = 2;
        causes[sea].rain = 512;
        let (rain, _) = climate_tiles(&grid, &causes, 1, &crate::progress::NoProgress).unwrap();
        assert_eq!(rain, [68, 64, 64, 64, 64, 64]);
    }

    #[test]
    fn one_and_three_threads() {
        let a = build(CORPUS_SEED, 0, CORPUS_RADIUS_M, TEXELS, 1);
        let b = build(CORPUS_SEED, 0, CORPUS_RADIUS_M, TEXELS, 3);
        assert!(
            a.h == b.h
                && a.water == b.water
                && a.rain == b.rain
                && a.land == b.land
                && a.klass == b.klass
                && a.amp == b.amp
                && a.cut == b.cut
                && a.lakes == b.lakes
        );
    }

    #[test]
    fn edges_agree() {
        let maps = build(CORPUS_SEED, 0, CORPUS_RADIUS_M, TEXELS, 1);
        let grid = Grid::new(TEXELS, i64::from(CORPUS_RADIUS_M));
        for &(copy, owner) in &grid.copies {
            let (a, b) = (copy as usize, owner as usize);
            let (i, j) = (a % grid.w, a / grid.w % grid.w);
            if !(1..=TEXELS + 1).contains(&i) || !(1..=TEXELS + 1).contains(&j) {
                continue;
            }
            assert_eq!(maps.h[a], maps.h[b]);
            assert_eq!(maps.water[a], maps.water[b]);
            assert_eq!(maps.klass[a], maps.klass[b]);
            assert_eq!(maps.amp[a], maps.amp[b]);
        }
    }

    #[test]
    fn water_runs_down() {
        check_drainage(CORPUS_SEED, CORPUS_RADIUS_M, TEXELS, 1);
    }

    #[test]
    #[ignore = "walks the drainage on three production grids"]
    fn full_bodies_drain_after_shaping_the_coast() {
        let radius = 1_000_000;
        let n = 1 << (crate::Planet::lattice_level(radius) - super::super::TEXEL_SHIFT);
        for seed in [CORPUS_SEED, CORPUS_SEED ^ 1, CORPUS_SEED ^ 0x1020_3040] {
            check_drainage(seed, radius, n, 8);
        }
    }

    fn check_drainage(seed: u64, radius: u32, n: usize, threads: usize) {
        let maps = build(seed, 0, radius, n, threads);
        let grid = Grid::new(n, i64::from(radius));
        let sinks: std::collections::BTreeMap<_, _> = maps
            .lakes
            .iter()
            .map(|lake| (lake.index as usize, lake.level_mm))
            .collect();
        let mut rivers = 0;
        for (c, &h) in maps.h.iter().enumerate() {
            if grid.kind[c] == 0 || h <= 0 {
                continue;
            }
            let water = maps.water[c];
            if let Some(&level) = sinks.get(&c) {
                assert!(if level == 0 { water == 0 } else { h < level });
                continue;
            }
            let mut lower = (0..8)
                .map(|d| grid.owner_of(grid.target(c, d)))
                .filter(|&t| {
                    grid.kind[t] != 0
                        && maps.h[t] < h
                        && sinks.get(&t).is_none_or(|&level| level < h)
                });
            let has_lower = lower.clone().next().is_some();
            assert!(
                !has_lower || lower.any(|t| {
                    water < 3 || maps.h[t] <= 0 || maps.water[t] >= water || sinks.contains_key(&t)
                }),
                "seed {seed:x}, texel {c}, {h} mm, flow {water}; neighbours {:?}",
                std::array::from_fn::<_, 8, _>(|d| {
                    let t = grid.owner_of(grid.target(c, d));
                    (maps.h[t], maps.water[t], sinks.get(&t))
                })
            );
            rivers += usize::from(water >= 3);
        }
        assert!(rivers > 0);
    }

    #[test]
    fn cotangent_creep_is_isotropic_and_non_negative() {
        let n = 64usize;
        let g = Grid::new(n, i64::from(CORPUS_RADIUS_M));
        let w = g.w;
        for j in 1..w - 1 {
            for i in 1..w - 1 {
                let k = j * w + i;
                let sum: u32 = g.creep_w[k].iter().map(|&v| u32::from(v)).sum();
                assert!((1020..=1028).contains(&sum), "({i},{j}) sum {sum}");
            }
        }
        // Face centre keeps all 8 directions active (no 4-way Manhattan lock-in).
        let mid = (w / 2) * w + (w / 2);
        assert!(
            g.creep_w[mid].iter().all(|&v| v > 0),
            "{:?}",
            g.creep_w[mid]
        );
        // Diffusion tensor sum(w_d * r_d r_d^T) is isotropic at face centre and sheared interior.
        let dot3 = |a: [f64; 3], b: [f64; 3]| a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        for (i, j) in [(w / 2, w / 2), (w - 3, w * 3 / 4), (w - 3, w - 3)] {
            let k = j * w + i;
            let p0 = g.dir(0, i as i64 - 1, j as i64 - 1);
            let raw = [0, 1, 2].map(|a| g.dir(0, i as i64, j as i64 - 1)[a] - p0[a]);
            let d0 = dot3(raw, p0);
            let t1 = [0, 1, 2].map(|a| raw[a] - d0 * p0[a]);
            let l1 = libm::sqrt(dot3(t1, t1));
            let e1 = t1.map(|x| x / l1);
            let e2 = cross(p0, e1);
            let (mut dxx, mut dxy, mut dyy) = (0.0, 0.0, 0.0);
            for d in 0..8 {
                let wt = f64::from(g.creep_w[k][d]);
                let q = g.dir(
                    0,
                    i as i64 - 1 + i64::from(DI[d]),
                    j as i64 - 1 + i64::from(DJ[d]),
                );
                let dv = [0, 1, 2].map(|a| q[a] - p0[a]);
                let (x, y) = (dot3(dv, e1), dot3(dv, e2));
                dxx += wt * x * x;
                dxy += wt * x * y;
                dyy += wt * y * y;
            }
            let aniso = libm::hypot(dxx - dyy, 2.0 * dxy) / (dxx + dyy);
            assert!(aniso < 0.01, "({i},{j}) tensor anisotropy {aniso}");
        }
        // Corner (0, 0) has equal weight on all three incident cube edges (the third is split across d=4 and d=5).
        let c0 = g.creep_w[w + 1];
        assert_eq!(c0[0], c0[1]);
        assert!((i32::from(c0[0]) - i32::from(c0[4] + c0[5])).abs() <= 2);
        assert_eq!(c0[6], 0);
    }
}
