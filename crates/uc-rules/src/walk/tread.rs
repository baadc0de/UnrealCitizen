//! WP-F8 §4.3's step-up tread (findings r20-4, r21-6, r22-2) and the second settle's entry (F8-21).
//!
//! - **The blocking tread `T_b`**: the hit member's walkable triangles whose surface lies within 1 mm of the contact
//!   `c_h` (the seeds), and every walkable triangle joined to them through shared edges (exact integer vertex pairs)
//!   and coplanar with them (unit normals within 10⁻⁶, offsets within 1 µm), all gathered within the **tread box**, its
//!   own query: the AABB of `c_h` enlarged by 1 mm and of the second settle's probe over the advance's horizontal path.
//! - **The entry** (F8-21): footprints and path in integer s-units (the footprints' vertices carried into the walker
//!   frame by F4's integer carry), each crossing's parameter an exact `i128` fraction, the least chosen by
//!   [`cmp_frac`] (quotient and remainder, Euclid's steps; never cross-multiplication), exact ties broken by triangle
//!   key; the entry feet the path's start plus `t_e` times the advance, rounded per axis half away from zero.
use super::geom::{self, V};
use super::scene::Member;
use super::sweep::FaceKey;
use crate::broad::Key;
use crate::position::{Exact, PER_MM, PER_UM};
use std::cmp::Ordering;
use std::collections::BTreeSet;

/// Compare `n₁ ÷ d₁` with `n₂ ÷ d₂` (numerators ≥ 0, denominators > 0) exactly, without products: compare the
/// quotients; if equal, the remainders' fractions by their reciprocals, the order reversed (a zero remainder least).
pub fn cmp_frac(mut n1: i128, mut d1: i128, mut n2: i128, mut d2: i128) -> Ordering {
    debug_assert!(n1 >= 0 && n2 >= 0 && d1 > 0 && d2 > 0);
    loop {
        let (q1, q2) = (n1 / d1, n2 / d2);
        if q1 != q2 {
            return q1.cmp(&q2);
        }
        let (r1, r2) = (n1 % d1, n2 % d2);
        match (r1 == 0, r2 == 0) {
            (true, true) => return Ordering::Equal,
            (true, false) => return Ordering::Less,
            (false, true) => return Ordering::Greater,
            // r₁/d₁ against r₂/d₂ is d₂/r₂ against d₁/r₁ (the arguments swapped: the order reversed).
            (false, false) => (n1, d1, n2, d2) = (d2, r2, d1, r1),
        }
    }
}

/// An exact parameter `num ÷ den` in `[0, 1]`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Param {
    pub num: i128,
    pub den: i128,
}
impl Param {
    pub const ZERO: Param = Param { num: 0, den: 1 };
    pub fn order(&self, o: &Param) -> Ordering {
        cmp_frac(self.num, self.den, o.num, o.den)
    }
}

/// The first parameter `t ∈ [0, 1]` at which `s + t D` lies in the closed 2D triangle `tri` (integer coordinates), or
/// `None`. Each edge's inward function along the path is `a + b t` (exact `i128`).
pub fn entry(s: [i128; 2], dv: [i128; 2], tri: [[i128; 2]; 3]) -> Option<Param> {
    let area = (tri[1][0] - tri[0][0]) * (tri[2][1] - tri[0][1]) - (tri[1][1] - tri[0][1]) * (tri[2][0] - tri[0][0]);
    if area == 0 {
        return None;
    }
    let orient = area.signum();
    let mut lo = Param::ZERO;
    let mut hi = Param { num: 1, den: 1 };
    for k in 0..3 {
        let (p, q) = (tri[k], tri[(k + 1) % 3]);
        let e = [q[0] - p[0], q[1] - p[1]];
        let a = orient * (e[0] * (s[1] - p[1]) - e[1] * (s[0] - p[0]));
        let b = orient * (e[0] * dv[1] - e[1] * dv[0]);
        // a + b t ≥ 0.
        if b == 0 {
            if a < 0 {
                return None;
            }
        } else if b > 0 {
            if a < 0 {
                let t = Param { num: -a, den: b };
                if t.order(&lo) == Ordering::Greater {
                    lo = t;
                }
            }
        } else {
            // t ≤ a ÷ (−b).
            if a < 0 {
                return None;
            }
            let t = Param { num: a, den: -b };
            if t.order(&hi) == Ordering::Less {
                hi = t;
            }
        }
    }
    (lo.order(&hi) != Ordering::Greater).then_some(lo)
}

/// The entry point `s + t D`, each final coordinate rounded to the nearest s-unit, half away from zero (F8-21; Astra r4 of
/// PR #107, finding 13: the coordinate, not the displacement). Quotient and remainder of `t D` (`num · D < 2¹¹⁹`), so
/// `s · den` is never formed.
pub fn entry_point(s: [i128; 2], dv: [i128; 2], t: Param) -> [i128; 2] {
    debug_assert!(t.den > 0);
    std::array::from_fn(|i| {
        let p = t.num * dv[i];
        // s + t D = f + r ÷ den, 0 ≤ r < den.
        let (f, r) = (s[i] + p.div_euclid(t.den), p.rem_euclid(t.den));
        match r.cmp(&(t.den - r)) {
            Ordering::Less => f,
            Ordering::Greater => f + 1,
            // f + ½: away from zero.
            Ordering::Equal => if f >= 0 { f + 1 } else { f },
        }
    })
}

/// One triangle of the tread: its key, its vertices in the member frame at the end pose (s-units) and in the walker's
/// frame (s-units, F4's carry).
#[derive(Clone, Debug)]
pub struct TreadTri {
    pub face: FaceKey,
    pub member: [Exact; 3],
    pub walker: [Exact; 3],
}

/// Gather `T_b` (§4.3): `bx` the tread box in the walker frame (s-units, closed), `c_h` the contact (walker frame),
/// `vertices` a key's member-frame end-pose vertices, `walkable` the walkability test.
pub fn gather(
    m: &Member,
    bx: ([i128; 3], [i128; 3]),
    c_h: Exact,
    vertices: impl Fn(Key) -> [Exact; 3],
    walkable: impl Fn(Key) -> bool,
) -> Vec<TreadTri> {
    // The box carried into the member's frame (its eight corners), in whole millimetres, outward.
    let (mut lo, mut hi) = ([i128::MAX; 3], [i128::MIN; 3]);
    for corner in 0..8 {
        let p: Exact = std::array::from_fn(|i| if corner >> i & 1 == 1 { bx.1[i] } else { bx.0[i] });
        let Some(q) = m.end.point(p) else { return vec![] };
        for i in 0..3 {
            lo[i] = lo[i].min(q[i]);
            hi[i] = hi[i].max(q[i]);
        }
    }
    let lo_mm = lo.map(|v| (v.div_euclid(PER_MM) - 1) as i64);
    let hi_mm = hi.map(|v| (v.div_euclid(PER_MM) + 1) as i64);
    let mut keys = Vec::new();
    m.forest.section.query(m.pack, lo_mm, hi_mm, &mut keys);
    if let Some(interior) = m.interior {
        for (l, tree) in m.forest.carriages.iter().enumerate() {
            let axis = interior.lifts[l].axis;
            let w = i128::from(m.carriage_end[l]);
            let (mut a, mut b) = (lo_mm, hi_mm);
            a[axis] -= (w.div_euclid(PER_MM) + 1) as i64;
            b[axis] -= (w.div_euclid(PER_MM) - 1) as i64;
            tree.query(m.pack, a, b, &mut keys);
        }
    }
    keys.sort();
    keys.dedup();
    let up = m.end.up();
    let back = m.end.inverse();
    let mut tris: Vec<(TreadTri, V)> = Vec::new();
    for k in keys {
        let o = &m.pack.objects[k.object as usize];
        if o.layer == uc_pack::Layer::Grid || !m.eligible(k) || !walkable(k) {
            continue;
        }
        let v = vertices(k);
        // The triangle's own AABB against the member-frame box.
        let meets = (0..3).all(|i| {
            let (a, b) = (v.iter().map(|p| p[i]).min().unwrap(), v.iter().map(|p| p[i]).max().unwrap());
            a <= hi[i] && lo[i] <= b
        });
        if !meets {
            continue;
        }
        let Some(n) = geom::triangle_normal_toward(crate::broad::triangle(m.pack, k), up) else { continue };
        let (Some(a), Some(b), Some(c)) = (back.point(v[0]), back.point(v[1]), back.point(v[2])) else { continue };
        tris.push((TreadTri { face: FaceKey { member: m.index, key: k, face: 1 }, member: v, walker: [a, b, c] }, n));
    }
    let Some(ch) = m.end.point(c_h) else { return vec![] };
    let seeds: Vec<usize> = (0..tris.len())
        .filter(|&i| {
            // Millimetres rebased on `c_h` (review r2 of PR #107, finding 1).
            let f: [V; 3] = tris[i].0.member.map(|p| std::array::from_fn(|k| (p[k] - ch[k]) as f64 / PER_MM as f64));
            let q = geom::point_triangle([0.0; 3], &f);
            geom::len(q) <= 1.0
        })
        .collect();
    // Connected through shared edges and coplanar, from the seeds.
    let mut inn: BTreeSet<usize> = BTreeSet::new();
    let mut stack: Vec<(usize, usize)> = seeds.iter().map(|&s| (s, s)).collect();
    while let Some((i, root)) = stack.pop() {
        if !inn.insert(i) {
            continue;
        }
        let (ri, rn) = (&tris[root].0.member, tris[root].1);
        for j in 0..tris.len() {
            if inn.contains(&j) {
                continue;
            }
            let shared = tris[i].0.member.iter().filter(|p| tris[j].0.member.contains(p)).count() >= 2;
            if !shared {
                continue;
            }
            let nj = tris[j].1;
            let off = geom::dot(geom::sub(tris[j].0.member[0].map(|c| c as f64), ri[0].map(|c| c as f64)), rn).abs();
            if geom::len(geom::sub(nj, rn)) <= 1e-6 && off <= PER_UM as f64 {
                stack.push((j, root));
            }
        }
    }
    inn.into_iter().map(|i| tris[i].0.clone()).collect()
}

/// The second settle's entry (F8-21): the least parameter at which the advance's horizontal path (from `s`, by `dv`)
/// enters any of `tread`'s walker-frame footprints, ties to the least key; `None` when it never enters.
pub fn first_entry(s: [i128; 2], dv: [i128; 2], tread: &[TreadTri]) -> Option<(Param, FaceKey)> {
    let mut best: Option<(Param, FaceKey)> = None;
    for t in tread {
        let fp = t.walker.map(|p| [p[0], p[1]]);
        let Some(p) = entry(s, dv, fp) else { continue };
        let better = best.as_ref().is_none_or(|(b, k)| match p.order(b) {
            Ordering::Less => true,
            Ordering::Equal => t.face < *k,
            Ordering::Greater => false,
        });
        if better {
            best = Some((p, t.face));
        }
    }
    best
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Review r21's approach: from `(−100, 0)` mm by `(201, 96)` mm into a rail at `x = 0…2` mm: `y = 3,200 ÷ 67` mm,
    /// rounded to `(0, 171,940,299)` s-units.
    #[test]
    fn review_r21_entry() {
        let mm = |v: i128| v * PER_MM;
        let s = [mm(-100), 0];
        let dv = [mm(201), mm(96)];
        let tri = [[mm(0), mm(-1000)], [mm(2), mm(-1000)], [mm(0), mm(1000)]];
        let t = entry(s, dv, tri).expect("enters");
        assert_eq!(cmp_frac(t.num, t.den, 100, 201), Ordering::Equal);
        assert_eq!(entry_point(s, dv, t), [0, 171_940_299]);
    }

    /// Astra r4 of PR #107, finding 13: F8-21 rounds the final coordinate, not the displacement — `−1 + ½ = −½` goes away from
    /// zero to `−1`, `+½` to `1`; ties are exact on operands near the bounds (`num · Δ` beside `2¹¹⁹`).
    #[test]
    fn the_entry_rounds_the_final_coordinate() {
        let half = Param { num: 1, den: 2 };
        assert_eq!(entry_point([-1, 1], [1, -1], half), [-1, 1]);
        assert_eq!(entry_point([-3, 3], [5, -5], half), [-1, 1]);
        assert_eq!(entry_point([-1, 0], [3, 3], half), [1, 2]);
        assert_eq!(entry_point([0, 0], [1, -1], half), [1, -1]);
        let big = Param { num: 1 << 100, den: 1 << 101 };
        let dv = (1 << 18) + 1;
        assert_eq!(entry_point([-(1 << 17) - 1, (1 << 17) + 1], [dv, -dv], big), [-1, 1]);
    }

    #[test]
    fn starts_inside_is_zero() {
        let tri = [[-10, -10], [10, -10], [0, 10]];
        assert_eq!(entry([0, 0], [100, 0], tri), Some(Param::ZERO));
        assert_eq!(entry([-100, 50], [0, 1], tri), None);
    }

    /// §10 PR 2 "the entry ordering": the comparison against big-integer cross-multiplication on 10⁵ random pairs at
    /// the bounds (operands below 2⁸⁵), a third of them exact ties and a third adjacent fractions.
    #[test]
    fn cmp_frac_against_big_integers() {
        use num_bigint::BigInt;
        let mut state = 0x243f_6a88_85a3_08d3u64;
        let mut next = move || {
            state = state.wrapping_add(0x9e37_79b9_7f4a_7c15);
            let mut z = state;
            z = (z ^ (z >> 30)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
            z = (z ^ (z >> 27)).wrapping_mul(0x94d0_49bb_1331_11eb);
            z ^ (z >> 31)
        };
        let mut wide = move |bits: u32| -> i128 {
            (i128::from(next()) << 64 | i128::from(next())) & ((1i128 << bits) - 1)
        };
        for i in 0..100_000 {
            let bits = 1 + (i % 85) as u32;
            let (n1, d1) = (wide(85), wide(bits).max(1));
            let (n2, d2) = match i % 3 {
                0 => (wide(85), wide(85).max(1)),
                1 => {
                    // An exact tie: both scaled by a small factor when it fits.
                    let k = 1 + wide(4);
                    if n1 < (1 << 120) / k && d1 < (1 << 120) / k { (n1 * k, d1 * k) } else { (n1, d1) }
                }
                _ => (n1 + 1, d1),
            };
            let want = (BigInt::from(n1) * BigInt::from(d2)).cmp(&(BigInt::from(n2) * BigInt::from(d1)));
            assert_eq!(cmp_frac(n1, d1, n2, d2), want, "{n1}/{d1} against {n2}/{d2}");
        }
    }

    #[test]
    fn cmp_frac_basics() {
        assert_eq!(cmp_frac(1, 3, 2, 6), Ordering::Equal);
        assert_eq!(cmp_frac(1, 3, 1, 2), Ordering::Less);
        assert_eq!(cmp_frac(7, 5, 4, 3), Ordering::Greater);
        assert_eq!(cmp_frac(0, 5, 0, 9), Ordering::Equal);
        assert_eq!(cmp_frac(3, 7, 3, 8), Ordering::Greater);
    }
}
