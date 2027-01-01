//! River beds, valley floors and the space left for relief beside them.
use arrayvec::ArrayVec;

use super::parallel_try;
use super::root::floor_sqrt;
use super::{Ground, Q, Texel, between};
use crate::{
    BakeError, Progress,
    progress::{check, tick},
};

/// The eight ways out of a texel; bits 0..=2 of `Texel::link`, bit 3: the texel is a river and drains that way.
pub const WAYS: [(i64, i64); 8] = [
    (1, 0),
    (0, 1),
    (-1, 0),
    (0, -1),
    (1, 1),
    (-1, 1),
    (-1, -1),
    (1, -1),
];
pub const LINK: u8 = 8;
/// A river has no effect from here on, mm. Lines of the lattice are at least 542 m apart, so the 4 x 4 texels around a post
/// hold every river nearer than this.
const REACH: i64 = 520_000;
/// And its whole effect up to here.
const HELD: i64 = 250_000;
/// The bed winds in full up to the first distance from its line, not at all from the second.
const WIND: (i64, i64) = (60_000, 200_000);
/// a great river's course bends to both sides of the straight line between its texels, by at most this much; in full up to HOLDS from
/// the line, not at all from REACH.
const BEND: i64 = 250_000;
const HOLDS: i64 = 200_000;
/// Nominal texel width squared in square metres, keeping beds within a 4 by 4 texel neighbourhood.
const STEP2: i64 = 588_274;
/// Added curvature of the valley floor in millimetres per square root of flow.
const FLOOR_CURVATURE_MM: i64 = 25_000;
/// Half width in mm at which the course begins to bend between texels.
const BENDS_FROM_HALF_WIDTH_MM: i64 = 14_000;
/// Rounds the foot of the valley floor over this many millimetres.
const SOLE_MM: i64 = 12_000;
/// Greatest depth of the river's own bed, in millimetres.
pub(super) const MAX_CUT_MM: i64 = 4_000;
/// Allowance for ground over the bed, in eighths of the relief cap.
const STAND_CAP_EIGHTHS: i64 = 12;
/// Height allowance per unit of distance beside the bed, in sixty-fourths.
const STAND_DISTANCE_64THS: i64 = 12;
/// Height allowance under the bed per unit of distance, in sixty-fourths.
const UNDER_DISTANCE_64THS: i64 = 4;
/// Allowance for ground under the bed, in sixty-fourths of the remaining fall.
const UNDER_FALL_64THS: i64 = 48;
/// Share of the allowance used by diagonal beds, in sixty-fourths.
const DIAGONAL_64THS: i64 = 32;

/// A place on a face with cell fractions in Q16 and
/// tangents in Q30.
#[derive(Clone, Copy, Debug)]
pub struct Spot {
    pub f: usize,
    pub ti: i64,
    pub tj: i64,
    pub x: i64,
    pub y: i64,
    pub(super) tangents: [i64; 2],
}

/// One river near a post.
#[derive(Clone, Copy, Debug, Default)]
pub struct Line {
    /// The level of its falling line beside the post, a fiftieth of the distance added: no hollow goes under it.
    pub level: i64,
    /// The relief may stand this much over the map's ground.
    pub cap: i64,
    /// The river's hold on the ground, Q16: all of it within some 250 m, none from 520 m.
    pub hold: i64,
    /// How much the map's ground is lowered for it, mm.
    lower: i64,
    /// Its part among the rivers near the post, Q16 in all: by the hold over the squared distance. On a river's line it alone
    /// counts, and between two there is no crease (the least of what they ask for has one).
    part: i64,
    /// The distance from its bed, mm.
    r: i64,
}

/// The rivers near a post.
pub struct Beds {
    /// The home face and at most two neighbouring faces contribute up to 16 lines each.
    lines: ArrayVec<Line, 48>,
    /// The map's ground, brought to the rivers' lines beside them.
    pub base: i64,
    /// The river's own bed lies this much lower.
    pub cut: i64,
    pub(super) distance_mm: Option<u32>,
    wind: Option<[i64; 2]>,
}

impl Beds {
    pub fn none(base: i64) -> Self {
        Beds {
            lines: ArrayVec::new(),
            base,
            cut: 0,
            distance_mm: None,
            wind: None,
        }
    }

    /// What the rivers take away together.
    #[inline]
    fn all(&self, one: impl Fn(&Line) -> i64) -> i64 {
        self.lines.iter().map(|l| (one(l) * l.part) >> 16).sum()
    }

    /// The stamps' relief over the base, held down beside the rivers.
    #[inline]
    pub fn over(&self, d: i64) -> i64 {
        d - self.all(|l| ((d - under(d, l.cap)) * l.hold) >> 16)
    }

    /// Relief under the base (`d` positive downwards), held up: beside a river the ground does not fall under its level.
    #[inline]
    pub fn below(&self, d: i64) -> i64 {
        d - self.all(|l| {
            // Room down to the river's level; where the map itself lies about that level or lower, a little: no crease on its line.
            let (over, some) = (self.base - l.level, l.cap / 8);
            let room = (over + floor_sqrt((over * over + 4 * some * some) as u64) as i64) / 2;
            ((d - under(d, room.max(0))) * l.hold) >> 16
        })
    }

    /// The share (Q16) of a relief of some metres that is left where the cap is `half` times two: 0 on the bed.
    #[inline]
    pub fn share(&self, half: i64) -> i64 {
        Q - self.all(|l| l.hold * half / (half + l.cap))
    }

    /// Stage and support on the floodplain near a slow reach.
    pub(super) fn wetland_stage(&self) -> Option<(i64, i64)> {
        let support =
            self.all(|l| (Q - crate::noise::smooth16(l.r, 30_000, 135_000)) * l.hold >> 16);
        (support > 0).then(|| (self.all(|l| l.level - l.r / 50) - 330, support))
    }
}

/// Half the bed's width and its depth (mm) by the class of the water, and the square term of the valley's floor (1/mm, Q40).
pub struct Laws {
    pub half: [i32; 256],
    pub deep: [i32; 256],
    pub bow: [i32; 256],
    /// Where the floor's curve reaches a slope of 0.65, mm.
    pub turn: [i32; 256],
    /// how much of the bends a river has, Q16: none up to 400 texels of water, all from 1,600.
    pub round: [i32; 256],
}

/// Eighths of a power of two of the water, 0 below one texel.
pub fn class_of(water: u32) -> u8 {
    if water == 0 {
        return 0;
    }
    let l = water.ilog2();
    (8 * l + (((u64::from(water) << 3) >> l) as u32 - 8)) as u8
}

/// The river's fall by its class (`class_of` of 1/256 mm a metre), 1/256 mm a metre.
#[inline]
pub fn fall_of(class: u8) -> i64 {
    if class == 0 {
        0
    } else {
        ((8 + i64::from(class & 7)) << (class >> 3)) >> 3
    }
}

impl Laws {
    /// Half width 1.4 m at 4 texels drained (2 km2), growing by the root of the water: 14 m at 400, 140 m at 40,000 and at most 150.
    /// The table is made from whole numbers: water = 2^(c/8), and its root 2^(c/16) by sixteen constants.
    pub(super) fn new() -> Self {
        // 2^(k/16), Q16.
        const ROOTS: [i64; 16] = [
            65536, 68438, 71468, 74632, 77936, 81386, 84990, 88752, 92682, 96785, 101070, 105545,
            110218, 115098, 120194, 125515,
        ];
        let root = |c: usize| (ROOTS[c % 16] << (c / 16)) as i64;
        let mut l = Laws {
            half: [0; 256],
            deep: [0; 256],
            bow: [0; 256],
            turn: [0; 256],
            round: [0; 256],
        };
        for c in 0..256 {
            let r = root(c);
            l.half[c] = ((r * 700) >> 16).min(150_000) as i32;
            l.deep[c] = (250 + ((r * 25) >> 16)).min(MAX_CUT_MM) as i32;
            // r2 / 200 m beside a brook, r2 / 500 m beside the greatest rivers.
            // r2 / 320 m from 24 texels, / 700 m from 400, / 1,500 m at most: ground across a floor stood close to the river as a breached dam.
            let width = (200_000 + ((r * FLOOR_CURVATURE_MM) >> 16)).min(1_500_000);
            l.bow[c] = ((1i64 << 40) / width) as i32;
            l.turn[c] = (width * 17 / 60) as i32;
            l.round[c] = ((i64::from(l.half[c]) - BENDS_FROM_HALF_WIDTH_MM) * Q
                / BENDS_FROM_HALF_WIDTH_MM)
                .clamp(0, Q) as i32;
        }
        l
    }
}

/// The metric at (u, v), both Q30 tangents.
pub fn metric(u: i64, v: i64) -> [i64; 3] {
    let (u, v) = (u >> 10, v >> 10);
    let one = 1i64 << 20;
    let (uu, vv) = (one + ((u * u) >> 20), one + ((v * v) >> 20));
    let w = uu + vv - one;
    let c = (STEP2 << 4) * ((uu * vv) >> 20) / ((w * w) >> 20);
    [
        (c * uu) >> 20,
        -((c * ((u * v) >> 20)) >> 20),
        (c * vv) >> 20,
    ]
}

/// Two positive values as one below both: d where it is small beside the cap, near the cap where it is much more. It has no
/// crease and never stops rising, so that a relief held down keeps its forms.
#[inline]
pub fn under(d: i64, cap: i64) -> i64 {
    if d <= 0 { d } else { d * cap / (d + cap) }
}

/// Exact truncating division by a positive cell width using its Q64 reciprocal.
#[inline]
pub(super) fn fraction(numerator: i64, width: u64, reciprocal: u64) -> i64 {
    let magnitude = numerator.unsigned_abs();
    let guess = ((u128::from(magnitude) * u128::from(reciprocal)) >> 64) as u64;
    let quotient = guess - u64::from(guess * width > magnitude);
    if numerator < 0 {
        -(quotient as i64)
    } else {
        quotient as i64
    }
}

impl Ground {
    /// A place (2^-10 m) on face `f`, which need not be the one that holds it: near an edge both faces' rivers count, each
    /// measured on its own face, so that the ground is the same from both.
    #[inline]
    pub fn on_face(&self, q: [i64; 3], f: usize) -> Spot {
        let (ax, s) = (f / 2, if f & 1 == 1 { -1 } else { 1 });
        let den = (s * q[ax]).max(1);
        // Both tangents use the same divisor. The correction preserves floor
        // division on the negative half of the face.
        let reciprocal = (u64::MAX / den as u64).wrapping_add(1);
        let n = self.texels;
        let coord = |v: i64| -> (i64, i64, i64) {
            let numerator = v << 30;
            let u = if den == 1 {
                numerator
            } else {
                let truncated = fraction(numerator, den as u64, reciprocal);
                truncated - i64::from(truncated * den > numerator)
            };
            // The lines of the lattice are near to evenly spaced in the angle: a guess by a table of 4,096 steps, then a step or two.
            let mut k = self.guess[((u + (1 << 30)) >> 19).clamp(0, 4095) as usize] as usize;
            while k + 1 < n && self.lines[k + 1] <= u {
                k += 1
            }
            let origin = self.lines[k];
            let width = (self.lines[k + 1] - origin) as u64;
            (
                k as i64,
                fraction((u - origin) * Q, width, self.interval_reciprocals[k]),
                u,
            )
        };
        let (ti, x, u) = coord(q[(ax + 1) % 3]);
        let (tj, y, v) = coord(s * q[(ax + 2) % 3]);
        Spot {
            f,
            ti,
            tj,
            x,
            y,
            tangents: [u, v],
        }
    }

    pub fn home(q: [i64; 3]) -> usize {
        let [x, y, z] = q.map(i64::abs);
        let ax = if x >= y && x >= z {
            0
        } else if y >= z {
            1
        } else {
            2
        };
        2 * ax + (q[ax] < 0) as usize
    }

    /// the way by which the greatest river comes into a texel. Not on a face's edge, where it may come from the face beyond.
    fn main_into(&self, f: usize, i: i64, j: i64) -> Option<usize> {
        let n = self.texels as i64;
        if i <= 0 || j <= 0 || i >= n || j >= n {
            return None;
        }
        (0..8)
            .filter_map(|way| {
                let k = self.index(f, i - WAYS[way].0, j - WAYS[way].1);
                (self.map[k].link & 15 == LINK | way as u8)
                    .then(|| (self.map[k].water, self.tilt[k], way))
            })
            .max()
            .map(|m| m.2)
    }

    /// how far the course of the river from texel (i, j) lies beside the straight line, `t` (Q20) of the way down it; texels, Q16. At
    /// a texel it runs halfway between the directions of the greatest river that comes in and the one that leaves, on both sides of it, so
    /// that the course has no corner there (a sharp turn keeps some). `e` and `den` are the line's metric (lines_near).
    pub fn course(
        &self,
        f: usize,
        i: i64,
        j: i64,
        way: usize,
        e: [i64; 2],
        den: i64,
        t: i64,
    ) -> [i64; 2] {
        let d = WAYS[way];
        let long = |w: usize| if w < 4 { 256i64 } else { 181 };
        // The sideways slope of the course at a texel where the ways `a` and `b` meet.
        let aside = |a: usize, b: usize| {
            let (x, y) = (
                WAYS[a].0 * long(a) + WAYS[b].0 * long(b),
                WAYS[a].1 * long(a) + WAYS[b].1 * long(b),
            );
            let along = x * e[0] + y * e[1];
            let least = (den * long(way)) >> 1;
            [(x, d.0), (y, d.1)]
                .map(|(x, d)| ((x * den - along * d) << 8) / (along.max(least) >> 8))
        };
        let (i2, j2) = (i + d.0, j + d.1);
        let first = self
            .main_into(f, i, j)
            .map_or([0; 2], |from| aside(from, way));
        let next = self.map[self.index(f, i2, j2)].link;
        // a lesser river that comes in bends the same way: it goes over into the greater one downstream, and several do not meet as a star.
        let last = if next & LINK != 0
            && i2 > 0
            && j2 > 0
            && i2 < self.texels as i64
            && j2 < self.texels as i64
        {
            aside(way, (next & 7) as usize)
        } else {
            [0; 2]
        };
        let u = t >> 4;
        let both = (u * (Q - u)) >> 16;
        let off = [0, 1]
            .map(|k| (first[k] * ((both * (Q - u)) >> 16) - last[k] * ((both * u) >> 16)) >> 16);
        // No further than BEND: 767 m a texel.
        let far = off[0].abs().max(off[1].abs()) * 767_000 >> 16;
        off.map(|x| x * BEND / (BEND + far))
    }

    /// The rivers near a post. `rows` are the texels around it; `wide` (Q16) makes the valleys' floors wider and narrower.
    #[inline]
    pub(super) fn rivers<const FIELDS: bool>(
        &self,
        at: &Spot,
        q: [i64; 3],
        rows: &[[Texel; 4]; 4],
        base: i64,
        wide: i64,
        wind: i64,
    ) -> Beds {
        let mut found = Beds::none(base);
        self.lines_near::<FIELDS>(at, q, rows, base, wide, wind, &mut found);
        // Within a texel of the face's edge the rivers of the face beyond count too.
        let last = self.texels as i64 - 1;
        if at.ti == 0 || at.tj == 0 || at.ti == last || at.tj == last {
            for (side, near) in [
                (0, at.ti == 0),
                (1, at.ti == last),
                (2, at.tj == 0),
                (3, at.tj == last),
            ] {
                if near {
                    let there = self.on_face(q, self.hops[at.f][side].face as usize);
                    self.lines_near::<FIELDS>(
                        &there,
                        q,
                        &self.rows(&there),
                        base,
                        wide,
                        wind,
                        &mut found,
                    );
                }
            }
        }
        // a line that hangs over the floor of another river (a brook that falls into a great river ends in the middle of its bed, and
        // its line comes down over it) counts less and less there: it stood as a dam across the floor.
        if found.lines.len() > 1 {
            let lines = found.lines.clone();
            for (k, l) in found.lines.iter_mut().enumerate() {
                let over: i64 = lines
                    .iter()
                    .enumerate()
                    .filter(|x| x.0 != k)
                    .map(|(_, m)| {
                        // Only up to 80 m beside the other's bed, and less and less towards there: no step where it begins.
                        let near = (80_000 - m.r).max(0) * Q / 80_000;
                        ((((l.level - m.level - m.cap - m.r - 1_000).clamp(0, 1_000_000) * m.hold)
                            >> 16)
                            * ((near * near) >> 16))
                            >> 16
                    })
                    .sum();
                if over > 0 {
                    l.part = (l.part << 10) / (1024 + over * over / 16_000)
                }
            }
        }
        if let [line] = found.lines.as_mut_slice() {
            if line.part > 0 {
                line.part = Q;
                found.base -= line.lower;
            }
        } else if !found.lines.is_empty() {
            let total = found.lines.iter().map(|l| l.part).sum::<i64>().max(1);
            for l in &mut found.lines {
                l.part = (l.part << 16) / total;
            }
            found.base -= found.all(|l| l.lower);
        }
        found
    }

    #[inline]
    fn lines_near<const FIELDS: bool>(
        &self,
        at: &Spot,
        q: [i64; 3],
        rows: &[[Texel; 4]; 4],
        base: i64,
        wide: i64,
        wind: i64,
        out: &mut Beds,
    ) {
        let mut links = 0u16;
        for row in rows.iter().rev() {
            for texel in row.iter().rev() {
                links = (links << 1) | u16::from(texel.link & LINK != 0);
            }
        }
        if links == 0 {
            return;
        }
        let [u, v] = at.tangents;
        let [gi, gm, gj] = metric(u, v);
        while links != 0 {
            let index = links.trailing_zeros() as i64;
            links &= links - 1;
            let (a, b) = (index & 3, index >> 2);
            let from = &rows[b as usize][a as usize];
            let (di, dj) = WAYS[(from.link & 7) as usize];
            let (a2, b2) = (a + di, b + dj);
            // A line that leaves the 16 texels is out of reach.
            if (a2 | b2) & !3 != 0 {
                continue;
            }
            let (mut px, mut py) = (at.x - ((a - 1) << 16), at.y - ((b - 1) << 16));
            let (ei, ej) = (gi * di + gm * dj, gm * di + gj * dj);
            let den = ei * di + ej * dj;
            // How far down the line a place is, Q20 (before its beginning less than 0, behind its end more than 1), and its
            // distance from it squared, m2 with 36 more places.
            let seen = |px: i64, py: i64| {
                let free = ((px * ei + py * ej) << 4) / den;
                let t = free.clamp(0, 1 << 20);
                let (ox, oy) = (px - ((di * t) >> 4), py - ((dj * t) >> 4));
                (
                    free,
                    t,
                    (gi * ox * ox + 2 * gm * ox * oy + gj * oy * oy).max(0),
                )
            };
            let far = |d2: i64| ((floor_sqrt(d2 as u64) as i64) * 1000) >> 18;
            let (mut free, mut t, d2) = seen(px, py);
            const FULL: i64 = (REACH / 1000) * (REACH / 1000) << 36;
            if d2 >= FULL {
                continue;
            }
            let mut away = far(d2);
            let round = i64::from(self.laws.round[from.water as usize]);
            if round > 0 {
                let near = ((REACH - away) * Q / (REACH - HOLDS)).min(Q) * round >> 16;
                let aside = self
                    .course(
                        at.f,
                        at.ti - 1 + a,
                        at.tj - 1 + b,
                        (from.link & 7) as usize,
                        [ei, ej],
                        den,
                        t,
                    )
                    .map(|x| x * near >> 16);
                if aside != [0; 2] {
                    (px, py) = (px - aside[0], py - aside[1]);
                    let d2;
                    (free, t, d2) = seen(px, py);
                    away = far(d2);
                }
            }
            if away < WIND.1 && wind != 0 {
                // This local meander fades at face edges and where the shared
                // coastline warp already bends the bed.
                let [mx, my] = *out
                    .wind
                    .get_or_insert_with(|| [0, 1].map(|k| self.winds[k].sample_at::<18>(q)));
                let n = self.texels as i64;
                let inside = ((at.ti << 16) + at.x)
                    .min((n - at.ti << 16) - at.x)
                    .min((at.tj << 16) + at.y)
                    .min((n - at.tj << 16) - at.y);
                let near = ((WIND.1 - away) * Q / (WIND.1 - WIND.0)).min(Q)
                    * (inside * 4).clamp(0, Q)
                    >> 16;
                // Metres at the noise's greatest value, then texels (767 m, Q16) times the noise (Q22).
                let size = 45 + (i64::from(self.laws.half[from.water as usize]) / 500).min(40);
                let part = |m: i64| ((m * size >> 16) * (near * wind >> 16)) / 49_088;
                let d2;
                (free, t, d2) = seen(px + part(mx), py + part(my));
                away = far(d2);
            }
            let to = &rows[b2 as usize][a2 as usize];
            let (wa, wb) = (
                i64::from(self.laws.half[from.water as usize]),
                i64::from(self.laws.half[to.water as usize]),
            );
            // Down the line the bed takes the width of the next texel, but a brook does not open like a funnel into a great river.
            let half = wa + ((((wb.min(wa + (wa >> 2) + 1000) - wa).max(0)) * t) >> 20);
            // The falling line: through the texels, at each as steep as the river's mean fall there, so that no crease lies
            // across the valley. Before the head it goes on rising, less and less; behind the end it falls a little.
            let fall = i64::from(to.h - from.h);
            let long = floor_sqrt((den as u64) << 16) as i64;
            let steep = |a: i64, b: i64| {
                -(fall_of(self.tilt[self.index(at.f, at.ti - 1 + a, at.tj - 1 + b)]) * long >> 16)
                    .min(-3 * fall)
            };
            let (s0, s1) = (steep(a, b), steep(a2, b2));
            let beyond = free - t;
            let level = between(i64::from(from.h), fall, s0, s1, t >> 4)
                + if beyond < 0 {
                    (s0 * ((beyond << 20) / ((1 << 20) - beyond))) >> 20
                } else {
                    (s1 * ((beyond << 20) / ((1 << 20) + 8 * beyond))) >> 20
                };
            let r = (away - half).max(0);
            if FIELDS {
                let distance = r as u32;
                out.distance_mm = Some(out.distance_mm.unwrap_or(distance).min(distance));
            }
            // round at the bottom, not a crease.
            let true_r = r;
            let r = r * r / (r + SOLE_MM).max(1);
            // The floor rises by a twelfth, then more, and from a slope of 0.65 on evenly.
            let bow = i64::from(self.laws.bow[from.water as usize]);
            let (near, more) = {
                let turn = i64::from(self.laws.turn[from.water as usize]);
                (r.min(turn), (r - turn).max(0))
            };
            let cap =
                ((near / 12 + ((((near * near) >> 10) * bow) >> 30) + more * 13 / 20) * wide) >> 16;
            let hold = {
                let u = ((REACH - away) * Q / (REACH - HELD)).min(Q);
                (u * u * (3 * Q - 2 * u)) >> 32
            };
            if away < half {
                let deep = i64::from(self.laws.deep[from.water as usize]);
                out.cut = out
                    .cut
                    .max(deep - deep * ((away * away) >> 8) / ((half * half) >> 8).max(1));
            }
            // The map's own ground is brought to the line on it, and may stand so much over it and lie so much under it beside it: the
            // map falls in steps from texel to texel, and stands across the way in cells that the river crosses from corner to corner.
            let off = base - level;
            let free = if off > 0 {
                (STAND_CAP_EIGHTHS * cap / 8 + STAND_DISTANCE_64THS * r / 64)
                    * if di * dj != 0 { DIAGONAL_64THS } else { 64 }
                    / 64
            } else {
                // ground under the line that still lies over the river's next texel is not lifted to it (or only a little): a brook
                // down an open slope ran on a dam, and where two of them met the dams made a star.
                UNDER_DISTANCE_64THS * r / 64
                    + (level - i64::from(to.h).max(0)).max(0) * UNDER_FALL_64THS / 64
            };
            let lower = off.signum() * (((off.abs() - under(off.abs(), free)) * hold) >> 16);
            out.lines.push(Line {
                level: level + r / 50,
                cap,
                hold,
                lower,
                part: (hold << 40) / (true_r * true_r + 1_000_000),
                r,
            });
        }
    }

    /// The way of every river texel: down the steepest of its lower neighbours that carry at least its water.
    pub fn links(
        &mut self,
        water: &[u32],
        least: u32,
        threads: usize,
        face_weight: u32,
        tail_weight: u32,
        progress: &dyn Progress,
    ) -> Result<(), BakeError> {
        let n = self.texels as i64;
        let side = self.texels + 1;
        let raw = |f, i, j| water[self.index(f, i, j)];
        let mut rows = Vec::new();
        for f in 0..6 {
            let face_rows = parallel_try(
                side,
                threads,
                &|| progress.cancelled(),
                || (),
                |(), row| {
                    let tj = row as i64;
                    let mut found = Vec::new();
                    for ti in 0..=n {
                        let texel = self.map[self.index(f, ti, tj)];
                        let (w, h) = (raw(f, ti, tj), texel.h);
                        if w < least || h <= 0 || texel.link & super::LAKE != 0 {
                            continue;
                        }
                        let held = self.holders(f, ti, tj);
                        if held.iter().any(|x| x.0 < f) {
                            continue;
                        }
                        let mut best: [Option<(i128, usize, i64, i64, usize, i64)>; 2] =
                            [None, None];
                        for &(g, i, j) in &held {
                            let m = metric(self.lines[i as usize], self.lines[j as usize]);
                            for (way, &(di, dj)) in WAYS.iter().enumerate() {
                                let (a, b) = (i + di, j + dj);
                                if a < 0 || b < 0 || a > n || b > n {
                                    continue;
                                }
                                let to = self.map[self.index(g, a, b)];
                                let drop = i128::from(h - to.h);
                                if drop <= 0
                                    || to.lake_level().is_some_and(|level| level >= i64::from(h))
                                {
                                    continue;
                                }
                                let len = i128::from(
                                    m[0] * di * di + 2 * m[1] * di * dj + m[2] * dj * dj,
                                );
                                let steep = (drop * drop << 24) / len;
                                // Millimetres over metres, 1/256. Into the sea it falls to the sea's level only: a coast may drop 4 km in one texel, and a
                                // line so steep at a source would lift the land above it by a kilometre.
                                let tilt = ((drop.min(h.into()) * 256)
                                    / (len as u128).isqrt().max(1) as i128)
                                    as i64;
                                let carries =
                                    raw(g, a, b) >= w || to.h <= 0 || to.link & super::LAKE != 0;
                                for (k, slot) in best.iter_mut().enumerate() {
                                    if (k == 1 || carries) && slot.is_none_or(|s| steep > s.0) {
                                        *slot = Some((steep, g, i, j, way, tilt))
                                    }
                                }
                            }
                        }
                        if let Some((_, g, i, j, way, tilt)) = best[0].or(best[1]) {
                            found.push((g, i, j, way, tilt, w))
                        }
                    }
                    found
                },
            )
            .ok_or(BakeError::Cancelled)?;
            for found in face_rows {
                rows.extend(found);
            }
            tick(progress, face_weight)?;
        }
        // The fall at a texel: the harmonic mean of the river's fall to it (of the greatest that comes in) and from it.
        let first = |g: usize, i: i64, j: i64| {
            if i > 0 && j > 0 && i < n && j < n {
                self.index(g, i, j)
            } else {
                self.holders(g, i, j)
                    .iter()
                    .map(|&(g, i, j)| self.index(g, i, j))
                    .min()
                    .unwrap()
            }
        };
        let mut comes = vec![(0u32, 0u32); self.map.len()];
        let incoming = |rows: &[(usize, i64, i64, usize, i64, u32)], comes: &mut [(u32, u32)]| {
            for (idx, &(g, i, j, way, tilt, w)) in rows.iter().enumerate() {
                if idx & 65_535 == 0 {
                    check(progress)?;
                }
                let slot = &mut comes[first(g, i + WAYS[way].0, j + WAYS[way].1)];
                *slot = (*slot).max((w, tilt as u32));
            }
            Ok::<_, BakeError>(())
        };
        incoming(&rows, &mut comes)?;
        rows.retain(|&(g, i, j, way, _, w)| {
            if w >= least * 8 || comes[first(g, i, j)].0 != 0 {
                return true;
            }
            let (a, b) = (i + WAYS[way].0, j + WAYS[way].1);
            let to = self.map[self.index(g, a, b)];
            let supply = raw(g, a, b);
            // A small isolated stroke into a much larger river reads as a
            // ditch. Keep outlets and small streams with their own reach.
            to.h <= 0
                || to.link & super::LAKE != 0
                || (least..4 * w).contains(&supply)
                || WAYS.iter().any(|&(dx, dy)| {
                    let (x, y) = (i + dx, j + dy);
                    (0..=n).contains(&x)
                        && (0..=n).contains(&y)
                        && self.map[self.index(g, x, y)].link & super::LAKE != 0
                })
        });
        comes.fill((0, 0));
        incoming(&rows, &mut comes)?;
        let mut tilts = vec![0u8; self.map.len()];
        for (idx, &(g, i, j, _, tilt, _)) in rows.iter().enumerate() {
            if idx & 65_535 == 0 {
                check(progress)?;
            }
            let slot = &mut comes[first(g, i, j)];
            let mean = if slot.0 == 0 {
                tilt
            } else {
                2 * tilt * i64::from(slot.1) / (tilt + i64::from(slot.1)).max(1)
            };
            slot.0 = 0;
            for (g, i, j) in self.holders(g, i, j) {
                tilts[self.index(g, i, j)] = class_of(mean as u32)
            }
        }
        // Where a river ends in the sea it falls as before.
        for &(g, i, j, way, ..) in &rows {
            let (i, j) = (i + WAYS[way].0, j + WAYS[way].1);
            let slot = comes[first(g, i, j)];
            if slot.0 != 0 {
                for (g, i, j) in self.holders(g, i, j) {
                    tilts[self.index(g, i, j)] = class_of(slot.1)
                }
            }
        }
        self.tilt = tilts;
        for (g, i, j, way, ..) in rows {
            let index = self.index(g, i, j);
            self.map[index].link |= LINK | way as u8;
        }
        tick(progress, tail_weight)
    }

    /// A texel's addresses on all faces that hold it: one, two on an edge, three at a corner.
    pub fn holders(&self, f: usize, ti: i64, tj: i64) -> Vec<(usize, i64, i64)> {
        let n = self.texels as i64;
        let mut out = vec![(f, ti, tj)];
        let mut k = 0;
        while k < out.len() {
            let (g, i, j) = out[k];
            for (side, on, along) in [
                (0, i == 0, j),
                (1, i == n, j),
                (2, j == 0, i),
                (3, j == n, i),
            ] {
                if on {
                    let next = self.across(g, side, along, 0, n);
                    if !out.contains(&next) {
                        out.push(next)
                    }
                }
            }
            k += 1;
        }
        out
    }
}

#[cfg(test)]
mod tests {
    //! The falling line used by the river law.
    use super::*;

    #[test]
    fn a_short_unsupported_feeder_does_not_cut_into_the_trunk() {
        use crate::{Body, Pieces, progress::NoProgress};
        let body = Body {
            id: 0,
            radius_m: 10_000,
            sea_mm: 0,
            relief_q16: 65_536,
        };
        let mut ground = Ground::new(1, body, 16, 19, std::sync::Arc::new(Pieces::sample()));
        ground.map = vec![
            super::super::Texel {
                h: 90_000,
                ..Default::default()
            };
            6 * 19 * 19
        ];
        let mut water = vec![0; ground.map.len()];
        for (i, h, area) in [
            (3, 60_000, 3),
            (4, 45_000, 30),
            (5, 10_000, 50),
            (6, -1000, 0),
        ] {
            let index = ground.index(0, i, 8);
            ground.map[index].h = h;
            water[index] = area;
        }
        ground.links(&water, 3, 1, 1, 1, &NoProgress).unwrap();
        assert_eq!(ground.map[ground.index(0, 3, 8)].link & LINK, 0);
        assert_ne!(ground.map[ground.index(0, 4, 8)].link & LINK, 0);
    }

    #[test]
    fn a_sill_does_not_send_its_flow_into_its_own_lake() {
        use crate::{Body, Pieces, progress::NoProgress};
        let body = Body {
            id: 0,
            radius_m: 10_000,
            sea_mm: 0,
            relief_q16: 65_536,
        };
        let mut ground = Ground::new(1, body, 16, 19, std::sync::Arc::new(Pieces::sample()));
        ground.map = vec![
            Texel {
                h: 90_000,
                ..Texel::default()
            };
            6 * 19 * 19
        ];
        let mut flow = vec![0; ground.map.len()];
        let sill = ground.index(0, 8, 8);
        let outside = ground.index(0, 9, 8);
        let lake = ground.index(0, 7, 8);
        ground.map[sill].h = 9_000;
        ground.map[outside].h = 5_000;
        let [over, amp] = 8_000u16.to_le_bytes();
        ground.map[lake] = Texel {
            h: 1_000,
            over,
            amp,
            link: super::super::LAKE,
            ..Texel::default()
        };
        flow[sill] = 60;
        flow[outside] = 60;
        ground.links(&flow, 3, 1, 1, 1, &NoProgress).unwrap();
        assert_eq!(ground.map[sill].link & 15, LINK);
    }

    #[test]
    fn beds_never_rise() {
        for fall in [-1, -130, -50_000, -300_000] {
            for first in [0, fall, 3 * fall] {
                for last in [0, fall, 3 * fall] {
                    let start = 1_000_000;
                    let mut lowest = start;
                    let mut height = start;
                    for t in (0..=Q).step_by(256) {
                        height = between(start, fall, first, last, t);
                        // Horner's two intermediate fixed-point roundings can
                        // move a sample by up to two millimetres.
                        assert!(height <= lowest + 2 && height >= start + fall - 2);
                        lowest = lowest.min(height);
                    }
                    assert_eq!(height, start + fall);
                }
            }
        }
    }
}
