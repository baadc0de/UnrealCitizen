//! WP-F8 §4.5: the narrow phase and its tolerance contract, and the queries of a walker's contact set.
//!
//! **The contract** (what the oracle checks), `D(t)` the exact distance between the segment at time `t` and a triangle:
//! (1) `D_min ≤ r` reports a hit; (2) `D_min > r + 2δ_h` reports none; (3) at a reported `t`, `r < D(t) ≤ r + 2δ_h`;
//! (4) `D(s) > r` for every `s ∈ [0, t]`. `δ_h = 10⁻³` mm, the evaluation error `E` below 10⁻⁵ mm (coordinates rebased
//! on the query's floor millimetre, every operand within 2²⁷ mm of it).
//!
//! **Nomination** (implementation note, WP-F8 design review "impl PR 2", i23): the hit time is nominated by the
//! minimiser of the whole segment–triangle distance over `[0, 1]` — §4.5's own second rule (bisection on the sign of
//! `d · ∇D`, 48 halvings) — with a Lipschitz cut (`D(t) ≥ D(m) − |d| · |t − m|`) that drops a triangle as soon as the
//! remaining interval cannot come within `r + 2δ_h`, and an early stop at the first verified point `P(m)`. The
//! closed-form feature list only nominated a time and never entered the contract, so the contract, the bracket and the
//! oracle are unchanged; the normal is the whole distance's closest-point direction at the reported time, which is the
//! feature's normal there.
//!
//! **The bracket** (finding r9-7): bisection on `[0, t_m]` with `P(s)`: computed `D(s) ≤ r + δ_h`, `P(0)` false and
//! `P(t_m)` verified true, for 48 halvings; the reported time is the lower end.
//!
//! **Start classes** (§4.5): within `r + 2δ_h` at the start a triangle is penetrated (`δ < r − 0.5 mm`: the overlap
//! set) or touching (its normal the closest-point direction, its allowance `max(0, δ − (r − 0.25 mm))`); a touching
//! triangle blocks at `t = 0` exactly when the contact predicate fails (`−d · n > a`). Neither class is swept. A
//! triangle lying in the plane of a touching **face contact** is covered by it ([`cover`], brief i26): neither swept nor
//! a contact of its own.
use super::geom::{self, V};
use crate::position::{Exact, PER_MM};

/// The hit tolerance `δ_h`, mm.
pub const DELTA_H: f64 = 1e-3;
/// The evaluation error bound `E`, mm.
pub const E: f64 = 1e-5;
/// Bisection halvings.
const HALVINGS: usize = 48;
/// s-units per mm as binary64.
pub const S_PER_MM: f64 = PER_MM as f64;

/// A face key (§4.5, finding r27-6): the member, the authored triangle and the face ordinal (1 the physical triangle;
/// 0 a swept prism's start cap; 2–7 its sides).
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct FaceKey {
    pub member: u32,
    pub key: crate::broad::Key,
    pub face: u8,
}

/// A triangle of a query, its vertices in the member's frame (s-units), and which layer it is.
#[derive(Clone, Copy, Debug)]
pub struct Tri {
    pub face: FaceKey,
    pub v: [Exact; 3],
    /// Whether it belongs to a carriage (the pinch rule, §4.5).
    pub carriage: bool,
}

/// A capsule query in a member's frame: the axis segment `c ± û h`, radius `r` (mm), translating by `d` (s-units).
#[derive(Clone, Copy, Debug)]
pub struct Query {
    pub c: Exact,
    pub axis: V,
    pub h_mm: f64,
    pub r_mm: f64,
    pub d: [i128; 3],
}

/// A query rebased on its start's floor millimetre: binary64 millimetres.
#[derive(Clone, Copy, Debug)]
pub struct Frame64 {
    pub origin: Exact,
    pub a: V,
    pub b: V,
    pub d: V,
    pub r: f64,
}
impl Frame64 {
    pub fn of(q: &Query) -> Frame64 {
        let origin = q.c.map(|v| v.div_euclid(PER_MM) * PER_MM);
        let c: V = std::array::from_fn(|i| (q.c[i] - origin[i]) as f64 / S_PER_MM);
        let half = geom::scale(q.axis, q.h_mm);
        Frame64 {
            origin,
            a: geom::sub(c, half),
            b: geom::add(c, half),
            d: q.d.map(|v| v as f64 / S_PER_MM),
            r: q.r_mm,
        }
    }
    pub fn tri(&self, t: &Tri) -> [V; 3] {
        t.v.map(|p| std::array::from_fn(|i| (p[i] - self.origin[i]) as f64 / S_PER_MM))
    }
    /// The segment at time `t`.
    pub fn at(&self, t: f64) -> (V, V) {
        let off = geom::scale(self.d, t);
        (geom::add(self.a, off), geom::add(self.b, off))
    }
    /// The distance and closest points `(segment, triangle)` at time `t`.
    pub fn closest(&self, t: f64, tri: &[V; 3]) -> (f64, V, V) {
        if self.a == self.b {
            // A sphere (the probe's): `segment_triangle`'s own path for a point, without the second end (the cost pass).
            let a = geom::add(self.a, geom::scale(self.d, t));
            let q = geom::point_triangle(a, tri);
            return (geom::len(geom::sub(a, q)), a, q);
        }
        let (a, b) = self.at(t);
        let (p, q) = geom::segment_triangle(a, b, tri);
        (geom::len(geom::sub(p, q)), p, q)
    }
}

/// A triangle's class at a sweep's start.
#[derive(Clone, Copy, Debug)]
pub enum Start {
    Penetrated,
    /// Touching: the unit normal from the triangle toward the segment (member frame) and the allowance (mm).
    Touching { n: V, allowance: f64, delta: f64 },
    Clear,
}

/// The face-contact tolerance: a touching contact is a **face contact** when its normal is within this sine of its
/// triangle's face normal (its closest-point direction perpendicular to the plane).
pub const FACE_SINE: f64 = 1e-6;
/// The plane tolerance, mm: a triangle lies in a face contact's plane when each of its vertices is within 1 µm of it.
pub const PLANE_MM: f64 = 1e-3;

/// The unit face normal of a triangle (binary64), if it is not degenerate.
fn face_normal(v: &[V; 3]) -> Option<V> {
    geom::normalise(geom::cross(geom::sub(v[1], v[0]), geom::sub(v[2], v[0])))
}

/// **The plane cover** (§4.5, brief i26 resolved in impl PR 2): a touching triangle whose contact is a face contact
/// (its normal within [`FACE_SINE`] of the face normal) constrains the segment's distance to its whole plane, so every
/// other triangle of the query lying in that plane (each vertex within [`PLANE_MM`] of it) — a triangulated wall's other
/// triangles across their seams — is **covered**: neither swept nor a contact of its own, unless it is penetrated or is
/// itself a face contact. Its distance to the segment is at least the plane's less 1 µm, which the face contact's
/// predicate keeps at or above `min(δ, r − 0.25 mm)`, so a covered triangle is never entered (the commit check still
/// runs); without the cover, a walker in the lower touching band met each seam's edge as a swept hit (or a touching edge
/// contact) whose normal opposed its travel, and was slowed at every seam and stopped between two such walls `2r`
/// apart. The rule depends only on the set of face contacts, not on the triangles' order.
fn cover(verts: &[[V; 3]], classes: &[Start]) -> Vec<bool> {
    let planes: Vec<(V, V)> = verts
        .iter()
        .zip(classes.iter())
        .filter_map(|(v, c)| match c {
            Start::Touching { n, .. } => {
                let nf = face_normal(v)?;
                (geom::len(geom::cross(*n, nf)) <= FACE_SINE).then_some((nf, v[0]))
            }
            _ => None,
        })
        .collect();
    let mut covered = vec![false; verts.len()];
    if planes.is_empty() {
        return covered;
    }
    for ((v, c), out) in verts.iter().zip(classes).zip(covered.iter_mut()) {
        let face_contact = match c {
            Start::Penetrated => continue,
            Start::Touching { n, .. } => face_normal(v).is_some_and(|nf| geom::len(geom::cross(*n, nf)) <= FACE_SINE),
            Start::Clear => false,
        };
        if face_contact {
            continue;
        }
        let in_plane = |(nf, p): &(V, V)| v.iter().all(|x| geom::dot(geom::sub(*x, *p), *nf).abs() <= PLANE_MM);
        *out = planes.iter().any(in_plane);
    }
    covered
}

/// The separation margin of [`Frame64::far`], mm: far above `E` and the rounding of the box arithmetic.
const FAR_MARGIN: f64 = 1e-3;

impl Frame64 {
    /// Whether triangle `tri` is farther than `reach` from the segment at every time of the sweep (over `[0, 1]` when
    /// `swept`, else at its start), by the per-axis gap between their boxes exceeding `reach` plus a margin. A cull only:
    /// when it holds, every computed distance exceeds `reach` (the true distance is at least the gap and the computed one
    /// within `E` of it), so the start class is `Clear` and the swept test reports nothing — the outcome is the same
    /// with or without it (the cost measurement, §10 "Cost").
    pub fn far(&self, tri: &[V; 3], reach: f64, swept: bool) -> bool {
        let limit = reach + FAR_MARGIN;
        (0..3).any(|i| {
            let (mut lo, mut hi) = (self.a[i].min(self.b[i]), self.a[i].max(self.b[i]));
            if swept {
                let (a1, b1) = (self.a[i] + self.d[i], self.b[i] + self.d[i]);
                lo = lo.min(a1.min(b1));
                hi = hi.max(a1.max(b1));
            }
            let t_lo = tri[0][i].min(tri[1][i]).min(tri[2][i]);
            let t_hi = tri[0][i].max(tri[1][i]).max(tri[2][i]);
            t_lo - hi > limit || lo - t_hi > limit
        })
    }
}

/// The start class of one triangle (§4.5).
pub fn start_class(f: &Frame64, tri: &[V; 3]) -> Start {
    if f.far(tri, f.r + 2.0 * DELTA_H, false) {
        return Start::Clear;
    }
    let (delta, p, q) = f.closest(0.0, tri);
    if delta < f.r - 0.5 {
        return Start::Penetrated;
    }
    if delta <= f.r + 2.0 * DELTA_H {
        let n = geom::normalise(geom::sub(p, q)).unwrap_or([0.0, 0.0, 1.0]);
        let allowance = (delta - (f.r - 0.25)).max(0.0);
        return Start::Touching { n, allowance, delta };
    }
    Start::Clear
}

/// The contact predicate (§4.5, finding r21-1): `−dot(y, n) ≤ a`.
pub fn admitted(y: V, n: V, a: f64) -> bool {
    -geom::dot(y, n) <= a
}

/// A swept hit: its time, its unit normal (member frame, from the triangle toward the segment) and the triangle's
/// closest point at that time (member frame, mm relative to the rebase origin).
#[derive(Clone, Copy, Debug)]
pub struct Hit {
    pub t: f64,
    pub n: V,
    pub contact: V,
}

/// The swept test of one triangle that starts clear (`D(0) > r + 2δ_h`).
pub fn sweep(f: &Frame64, tri: &[V; 3]) -> Option<Hit> {
    if f.far(tri, f.r + 2.0 * DELTA_H, true) {
        return None;
    }
    let r_h = f.r + DELTA_H;
    let speed = geom::len(f.d);
    if speed == 0.0 {
        return None;
    }
    let p = |t: f64| f.closest(t, tri).0 <= r_h;
    let slope = |t: f64| {
        let (dist, a, b) = f.closest(t, tri);
        if dist == 0.0 {
            return (dist, -1.0);
        }
        (dist, geom::dot(f.d, geom::sub(a, b)) / dist)
    };
    // The minimiser, with an early stop at a verified point and the Lipschitz cut.
    let (d1, s1) = slope(1.0);
    let mut t_m = None;
    if d1 <= r_h {
        t_m = Some(1.0);
    } else if s1 < 0.0 {
        // Still decreasing at the end: the minimum is at t = 1, beyond r_h.
        return None;
    }
    if t_m.is_none() {
        let (mut lo, mut hi) = (0.0f64, 1.0f64);
        for _ in 0..HALVINGS {
            let mid = 0.5 * (lo + hi);
            let (dm, sm) = slope(mid);
            if dm <= r_h {
                t_m = Some(mid);
                break;
            }
            if dm - speed * (hi - lo) > f.r + 2.0 * DELTA_H {
                return None;
            }
            if sm > 0.0 { hi = mid } else { lo = mid }
        }
        if t_m.is_none() {
            let mid = 0.5 * (lo + hi);
            if p(mid) {
                t_m = Some(mid);
            }
        }
    }
    let t_m = t_m?;
    let (mut lo, mut hi) = (0.0f64, t_m);
    for _ in 0..HALVINGS {
        let mid = 0.5 * (lo + hi);
        if p(mid) { hi = mid } else { lo = mid }
    }
    let (_, a, b) = f.closest(lo, tri);
    let n = geom::normalise(geom::sub(a, b))?;
    Some(Hit { t: lo, n, contact: b })
}

/// The first hit of a set of triangles (`Some(t = 0)` for a touching triangle that blocks), with every start class.
#[derive(Clone, Debug, Default)]
pub struct Sweep {
    /// The earliest hit: time, normal (member frame), face, contact (member frame, mm from the rebase origin).
    pub hit: Option<(f64, V, FaceKey, V)>,
    /// Faces penetrated at the start (they join the overlap set).
    pub penetrated: Vec<FaceKey>,
    /// Touching faces at the start: face, member-frame normal, allowance, computed distance.
    pub touching: Vec<(FaceKey, V, f64, f64)>,
}

/// One member's start classification of a query (§4.5): each triangle's vertices relative to the rebase, its start class,
/// and whether the plane cover covers it.
pub struct Classified {
    verts: Vec<[V; 3]>,
    classes: Vec<Start>,
    covered: Vec<bool>,
}
impl Classified {
    pub fn of(f: &Frame64, tris: &[Tri]) -> Classified {
        let verts: Vec<[V; 3]> = tris.iter().map(|t| f.tri(t)).collect();
        let classes: Vec<Start> = verts.iter().map(|v| start_class(f, v)).collect();
        let covered = cover(&verts, &classes);
        Classified { verts, classes, covered }
    }
    /// The touching faces the opposing-pair rule sees: face, member-frame normal, computed distance.
    pub fn touching<'a>(&'a self, tris: &'a [Tri]) -> impl Iterator<Item = (FaceKey, V, f64)> + 'a {
        tris.iter().zip(&self.classes).zip(&self.covered).filter(|(_, c)| !**c).filter_map(|((t, c), _)| match c {
            Start::Touching { n, delta, .. } => Some((t.face, *n, *delta)),
            _ => None,
        })
    }
}

/// Sweep a query against triangles (already filtered by the overlap set), in face-key order: start classes first, then
/// the swept triangles; the earliest hit wins, ties to the lower face key. The opposing-pair rule (§4.5 clause (i),
/// finding r12-5), as `F` applies it, within this one member's triangles: of two touching faces with antiparallel
/// normals, the farther (larger `δ`, ties to the higher key) admits `ε` = 3 s-units more. The motor classifies its full
/// contact set first and pairs across members ([`sweep_classified`]).
pub fn sweep_all(f: &Frame64, tris: &[Tri]) -> Sweep {
    let c = Classified::of(f, tris);
    let touching: Vec<(FaceKey, V, f64)> = c.touching(tris).collect();
    let farther = |face: FaceKey, n: V, delta: f64| touching.iter().any(|&(k, m, d)| geom::len(geom::add(n, m)) < 1e-6 && (delta, face) > (d, k));
    sweep_classified(f, tris, &c, &farther)
}

/// [`sweep_all`] over a classification made beforehand, `farther(face, normal, δ)` deciding whether a touching face is
/// the farther of an opposing pair — over the walker's whole contact set, as the solver pairs them (Astra r3 of PR #107,
/// finding 10: a ship's wall and a hangar wall are one corridor).
pub fn sweep_classified(f: &Frame64, tris: &[Tri], c: &Classified, farther: &dyn Fn(FaceKey, V, f64) -> bool) -> Sweep {
    let mut out = Sweep::default();
    for (i, t) in tris.iter().enumerate() {
        if c.covered[i] {
            continue;
        }
        match c.classes[i] {
            Start::Penetrated => out.penetrated.push(t.face),
            Start::Touching { n, allowance, delta } => {
                out.touching.push((t.face, n, allowance, delta));
                let a = allowance + if farther(t.face, n, delta) { 3.0 / S_PER_MM } else { 0.0 };
                if !admitted(f.d, n, a) && out.hit.as_ref().is_none_or(|h| h.0 > 0.0 || t.face < h.2) {
                    let (_, _, q) = f.closest(0.0, &c.verts[i]);
                    out.hit = Some((0.0, n, t.face, q));
                }
            }
            Start::Clear => {
                if let Some(h) = sweep(f, &c.verts[i])
                    && out.hit.as_ref().is_none_or(|x| h.t < x.0 || (h.t == x.0 && t.face < x.2))
                {
                    out.hit = Some((h.t, h.n, t.face, h.contact));
                }
            }
        }
    }
    out
}

/// The least distance from the query's segment (at its start) to any triangle, if any.
pub fn least_distance(f: &Frame64, tris: &[Tri]) -> Option<(f64, FaceKey)> {
    tris.iter()
        .map(|t| (f.closest(0.0, &f.tri(t)).0, t.face))
        .fold(None, |best: Option<(f64, FaceKey)>, x| match best {
            Some(b) if b.0 <= x.0 => Some(b),
            _ => Some(x),
        })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::broad::Key;

    fn tri(v: [[f64; 3]; 3]) -> Tri {
        Tri {
            face: FaceKey { member: 0, key: Key { object: 0, endpoint: 0, triangle: 0 }, face: 1 },
            v: v.map(|p| p.map(|c| (c * S_PER_MM) as i128)),
            carriage: false,
        }
    }

    /// Review r10's finite edge: the standing capsule's lower axis end from `(0, −385, 0)` by `(1000, 50, 0)` mm reaches
    /// the 510 mm edge at `t = 0.5`; the hit honours clauses 3 and 4.
    #[test]
    fn review_r10_finite_edge() {
        let t = tri([[0.0, 0.0, 0.0], [510.0, 0.0, 0.0], [0.0, 100.0, 0.0]]);
        let q = Query {
            c: [0, (-385.0 * S_PER_MM) as i128, (150.0 * S_PER_MM) as i128],
            axis: [0.0, 0.0, 1.0],
            h_mm: 150.0,
            r_mm: 360.0,
            d: [(1000.0 * S_PER_MM) as i128, (50.0 * S_PER_MM) as i128, 0],
        };
        let f = Frame64::of(&q);
        let s = sweep_all(&f, &[t]);
        let (time, ..) = s.hit.expect("a hit");
        assert!(time <= 0.51 && time > 0.0, "t = {time}");
        let v = f.tri(&t);
        let d = f.closest(time, &v).0;
        assert!(d > 360.0 && d <= 360.0 + 2.0 * DELTA_H, "D(t) = {d}");
        // Its companion moving (1000, 25, 0) misses (the exact minimum about 372.13 mm).
        let q2 = Query { d: [(1000.0 * S_PER_MM) as i128, (25.0 * S_PER_MM) as i128, 0], ..q };
        assert!(sweep_all(&Frame64::of(&q2), &[t]).hit.is_none());
    }

    /// Review r9's tangent wall: 1,000 mm along it with 0.6 mm inward blocks at `t = 0`; along it alone does not.
    #[test]
    fn the_touching_rule() {
        let wall = tri([[400.0, -5000.0, -5000.0], [400.0, 5000.0, -5000.0], [400.0, 0.0, 5000.0]]);
        let q = Query {
            c: [(40.0 * S_PER_MM) as i128, 0, 0],
            axis: [0.0, 0.0, 1.0],
            h_mm: 150.0,
            r_mm: 360.0,
            d: [(0.6 * S_PER_MM) as i128, (1000.0 * S_PER_MM) as i128, 0],
        };
        let s = sweep_all(&Frame64::of(&q), &[wall]);
        assert_eq!(s.hit.map(|h| h.0), Some(0.0));
        let q = Query { d: [0, (1000.0 * S_PER_MM) as i128, 0], ..q };
        assert!(sweep_all(&Frame64::of(&q), &[wall]).hit.is_none());
    }

    /// Brief i26: a capsule in the lower touching band of a wall split at a seam (`δ = r − 0.4` mm, zero allowance)
    /// moves 1,000 mm along it across the seam unhit — the neighbour covered by the face contact — while a neighbour bent
    /// 1 mm out of the plane is still swept and hit, and an edge contact (the capsule beyond the wall's end) covers nothing.
    #[test]
    fn the_plane_cover() {
        let wall = |x0: f64, x1: f64, bend: f64| {
            [
                tri([[x0, 360.0, -5000.0], [x1, 360.0 - bend, -5000.0], [x1, 360.0 - bend, 5000.0]]),
                tri([[x0, 360.0, -5000.0], [x1, 360.0 - bend, 5000.0], [x0, 360.0, 5000.0]]),
            ]
        };
        let q = Query { c: [0, 0, 0], axis: [0.0, 0.0, 1.0], h_mm: 150.0, r_mm: 360.4, d: [(1000.0 * S_PER_MM) as i128, 0, 0] };
        let f = Frame64::of(&q);
        let mut tris: Vec<Tri> = [wall(-1000.0, 50.0, 0.0), wall(50.0, 3000.0, 0.0)].concat();
        for (i, t) in tris.iter_mut().enumerate() {
            t.face.key.triangle = i as u32;
        }
        let s = sweep_all(&f, &tris);
        assert!(s.hit.is_none(), "{:?}", s.hit);
        assert_eq!(s.touching.len(), 1, "one face contact: {:?}", s.touching);
        let mut bent: Vec<Tri> = [wall(-1000.0, 50.0, 0.0), wall(50.0, 3000.0, 1.0)].concat();
        for (i, t) in bent.iter_mut().enumerate() {
            t.face.key.triangle = i as u32;
        }
        assert!(sweep_all(&f, &bent).hit.is_some_and(|h| h.0 > 0.0), "the bent neighbour is swept and hit");
        // The capsule beyond the wall's end at x = −1,000 mm, 10 mm along: its contact is the end edge's, not a face's.
        let q = Query { c: [(-1010.0 * S_PER_MM) as i128, 0, 0], d: [(-500.0 * S_PER_MM) as i128, 0, 0], ..q };
        let f = Frame64::of(&q);
        let s = sweep_all(&f, &tris);
        assert!(s.touching.iter().all(|t| geom::len(geom::cross(t.1, [0.0, 1.0, 0.0])) > FACE_SINE));
        let verts: Vec<[V; 3]> = tris.iter().map(|t| f.tri(t)).collect();
        let classes: Vec<Start> = verts.iter().map(|v| start_class(&f, v)).collect();
        assert_eq!(cover(&verts, &classes), vec![false; 4]);
    }
}
