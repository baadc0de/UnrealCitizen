//! Binary64 geometry for the walker's narrow phase (WP-F8 §4.5, §9.3): millimetres rebased on the query's start, so
//! every operand lies within 2²⁷ mm of the origin (§4.4's locality bound) and every distance is evaluated within
//! `E = 10⁻⁵` mm. Each distance is a linear form or a projection (no `|w|² − (w·e)²/(e·e)` cancellation); no FMA is
//! used (Rust never fuses on its own, and the canonical build forbids `mul_add`).
//!
//! - [`point_triangle`]: the closest point of a triangle to a point (Ericson's region walk), certified, with an exact
//!   fallback (review r1 of PR #107, finding 1).
//! - [`segment_segment`]: the closest points of two segments, either possibly degenerate.
//! - [`segment_triangle`]: the closest points of a segment (the capsule's axis, or a point) and a triangle; a segment
//!   that crosses the triangle has distance zero.

use crate::lift::I384;

pub type V = [f64; 3];

pub fn add(a: V, b: V) -> V {
    [a[0] + b[0], a[1] + b[1], a[2] + b[2]]
}
pub fn sub(a: V, b: V) -> V {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
pub fn scale(a: V, s: f64) -> V {
    [a[0] * s, a[1] * s, a[2] * s]
}
pub fn dot(a: V, b: V) -> f64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
pub fn cross(a: V, b: V) -> V {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}
pub fn len(a: V) -> f64 {
    libm::sqrt(dot(a, a))
}
pub fn lerp(a: V, b: V, t: f64) -> V {
    add(a, scale(sub(b, a), t))
}
pub fn normalise(a: V) -> Option<V> {
    let l = len(a);
    (l > 0.0 && l.is_finite()).then(|| scale(a, 1.0 / l))
}

/// A pack triangle's unit normal (its winding's), from the exact integer cross product of its millimetre edges (`i128`,
/// at most 2⁶⁷), normalised once in binary64: no cancellation, whatever the triangle's size or position (Astra r3 of PR
/// #107, finding 3: a cross product of binary64 lattice-unit edges can tilt a 54.74° sliver to 46°). The one normal of
/// walkability, the tread and restore; a carriage's offset translates a triangle and leaves it unchanged. `None` when
/// degenerate.
pub fn triangle_normal(t: &uc_pack::Triangle) -> Option<V> {
    let d = |k: usize, i: usize| i128::from(t[k][i]) - i128::from(t[0][i]);
    let (u, v) = ([d(1, 0), d(1, 1), d(1, 2)], [d(2, 0), d(2, 1), d(2, 2)]);
    let c = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
    normalise(c.map(|x| x as f64))
}
/// [`triangle_normal`] oriented toward `up` (a non-negative dot product).
pub fn triangle_normal_toward(t: &uc_pack::Triangle, up: V) -> Option<V> {
    let n = triangle_normal(t)?;
    Some(if dot(n, up) < 0.0 { scale(n, -1.0) } else { n })
}

/// The machine epsilon the certificates below scale by.
const EPS: f64 = f64::EPSILON;
/// The error a closest point may carry before the exact fallback takes over: well inside §4.5's `E = 10⁻⁵` mm.
const CLOSE: f64 = 1e-6;
/// The exact fallbacks' grids: the point-triangle walk's inputs rounded to 2⁻³⁰ mm (its dots fit `i128` and its products
/// [`I384`] within 2²⁸ mm), the crossing's to 2⁻²⁰ mm (its scaled edge tests fit [`I384`]).
const GRID: f64 = 1_073_741_824.0;
const GRID_CROSSING: f64 = 1_048_576.0;

/// The grid for vectors `vs`: `cap` (a power of two) or coarser, so that every coordinate rounds within `2^bits`; the
/// scale a power of two read from the largest magnitude's exponent, so the grid is the same on every target.
fn scaled_grid(vs: &[V], cap: f64, bits: i32) -> impl Fn(V) -> [i128; 3] + use<> {
    let m = vs.iter().fold(0.0f64, |s, v| s.max(inf(*v)));
    let scale = if m > 0.0 && m.is_finite() {
        // m < 2^(e + 1); a scale of 2^(bits − 1 − e) keeps m · scale below 2^bits.
        let e = ((m.to_bits() >> 52) & 0x7ff) as i32 - 1023;
        let k = (bits - 1 - e).clamp(-1000, 1000);
        cap.min(f64::from_bits(((1023 + k) as u64) << 52))
    } else {
        cap
    };
    move |v: V| grid_at(v, scale)
}
#[allow(dead_code)]
fn grid(v: V) -> [i128; 3] {
    grid_at(v, GRID)
}
fn grid_at(v: V, g: f64) -> [i128; 3] {
    v.map(|x| libm::round(x * g) as i128)
}
fn isub(a: [i128; 3], b: [i128; 3]) -> [i128; 3] {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
fn idot(a: [i128; 3], b: [i128; 3]) -> i128 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
fn icross(a: [i128; 3], b: [i128; 3]) -> [i128; 3] {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}
fn wide(v: i128) -> I384 {
    I384::from_i128(v)
}
/// The largest coordinate magnitude of a vector (its ∞-norm).
fn inf(a: V) -> f64 {
    a[0].abs().max(a[1].abs()).max(a[2].abs())
}

/// The point of triangle `t` closest to `p` (Ericson's region walk), **certified** (review r1 of PR #107, finding 1):
/// binary64 region tests subtract products of nearly equal size, which cancel catastrophically on long, thin triangles
/// (an admitted 67,108 km needle two millimetres wide put the closest point millions of millimetres off). Each binary64
/// decision is taken only when its value exceeds a bound on its rounding error, and the result only when its own error
/// bound is below [`CLOSE`]; otherwise the same walk runs exactly on the inputs rounded to 2⁻³⁰ mm (`i128` dots,
/// [`I384`] products), its ratios evaluated once in binary64. Both paths are deterministic on every target.
pub fn point_triangle(p: V, t: &[V; 3]) -> V {
    point_triangle_fast(p, t).unwrap_or_else(|| point_triangle_exact(p, t))
}

/// The binary64 walk, or `None` when a decision or the result is not certified.
fn point_triangle_fast(p: V, t: &[V; 3]) -> Option<V> {
    let (a, b, c) = (t[0], t[1], t[2]);
    let ab = sub(b, a);
    let ac = sub(c, a);
    let ap = sub(p, a);
    let bp = sub(p, b);
    let cp = sub(p, c);
    // Every vector's length is at most √3 times its largest coordinate; a dot of two is then within 3 m², rounded with
    // an absolute error under 8 ε m² (the operands' own differences included), and a difference of two products of dots
    // under 32 ε m⁴.
    let m = 1.8 * [ab, ac, ap, bp, cp].iter().fold(0.0f64, |s, v| s.max(inf(*v)));
    let dd = 8.0 * EPS * m * m;
    let dv = 32.0 * EPS * m * m * m * m;
    // `Some(x ≤ 0)` when certain.
    let le0 = |x: f64, bound: f64| (x.abs() > bound).then_some(x <= 0.0);
    let d1 = dot(ab, ap);
    let d2 = dot(ac, ap);
    if le0(d1, dd)? && le0(d2, dd)? {
        return Some(a);
    }
    let d3 = dot(ab, bp);
    let d4 = dot(ac, bp);
    if !le0(d3, dd)? && le0(d4 - d3, 2.0 * dd)? {
        return Some(b);
    }
    let vc = d1 * d4 - d3 * d2;
    if le0(vc, dv)? && !le0(d1, dd)? && le0(d3, dd)? {
        let den = d1 - d3;
        (3.0 * dd / libm::sqrt(den.max(f64::MIN_POSITIVE)) <= CLOSE).then_some(())?;
        return Some(add(a, scale(ab, d1 / den)));
    }
    let d5 = dot(ab, cp);
    let d6 = dot(ac, cp);
    if !le0(d6, dd)? && le0(d5 - d6, 2.0 * dd)? {
        return Some(c);
    }
    let vb = d5 * d2 - d1 * d6;
    if le0(vb, dv)? && !le0(d2, dd)? && le0(d6, dd)? {
        let den = d2 - d6;
        (3.0 * dd / libm::sqrt(den.max(f64::MIN_POSITIVE)) <= CLOSE).then_some(())?;
        return Some(add(a, scale(ac, d2 / den)));
    }
    let va = d3 * d6 - d5 * d4;
    if le0(va, dv)? && !le0(d4 - d3, 2.0 * dd)? && !le0(d5 - d6, 2.0 * dd)? {
        let den = (d4 - d3) + (d5 - d6);
        (6.0 * dd / libm::sqrt(den.max(f64::MIN_POSITIVE)) <= CLOSE).then_some(())?;
        return Some(add(b, scale(sub(c, b), (d4 - d3) / den)));
    }
    let den = va + vb + vc;
    (den > 3.0 * dv && (inf(ab) + inf(ac)) * 6.0 * dv / den <= CLOSE).then_some(())?;
    let denom = 1.0 / den;
    Some(add(add(a, scale(ab, vb * denom)), scale(ac, vc * denom)))
}

/// The same walk, exact on the 2⁻³⁰ mm grid: the region decided by exact signs, the point from the original vertices and
/// the exact ratios.
fn point_triangle_exact(p: V, t: &[V; 3]) -> V {
    // Rebased on the first vertex, on a grid no finer than 2⁻³⁰ of the inputs' unit and coarse enough that every
    // coordinate stays within 2⁵⁸ (review r2 of PR #107, finding 1: lattice-unit callers overflowed a fixed grid).
    let g = scaled_grid(&[sub(t[1], t[0]), sub(t[2], t[0]), sub(p, t[0])], GRID, 58);
    let (a, b, c, q) = ([0; 3], g(sub(t[1], t[0])), g(sub(t[2], t[0])), g(sub(p, t[0])));
    let (ab, ac) = (isub(b, a), isub(c, a));
    let (ap, bp, cp) = (isub(q, a), isub(q, b), isub(q, c));
    let (d1, d2) = (idot(ab, ap), idot(ac, ap));
    if d1 <= 0 && d2 <= 0 {
        return t[0];
    }
    let (d3, d4) = (idot(ab, bp), idot(ac, bp));
    if d3 >= 0 && d4 <= d3 {
        return t[1];
    }
    let x = |u: i128, v: i128, s: i128, w: i128| wide(u).mul(wide(v)).sub(wide(s).mul(wide(w)));
    let vc = x(d1, d4, d3, d2);
    if vc.signum() <= 0 && d1 >= 0 && d3 <= 0 {
        return add(t[0], scale(sub(t[1], t[0]), d1 as f64 / (d1 - d3) as f64));
    }
    let (d5, d6) = (idot(ab, cp), idot(ac, cp));
    if d6 >= 0 && d5 <= d6 {
        return t[2];
    }
    let vb = x(d5, d2, d1, d6);
    if vb.signum() <= 0 && d2 >= 0 && d6 <= 0 {
        return add(t[0], scale(sub(t[2], t[0]), d2 as f64 / (d2 - d6) as f64));
    }
    let va = x(d3, d6, d5, d4);
    if va.signum() <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0 {
        let w = (d4 - d3) as f64 / ((d4 - d3) + (d5 - d6)) as f64;
        return add(t[1], scale(sub(t[2], t[1]), w));
    }
    let den = va.add(vb).add(vc).to_f64();
    add(add(t[0], scale(sub(t[1], t[0]), vb.to_f64() / den)), scale(sub(t[2], t[0]), vc.to_f64() / den))
}

fn clamp01(x: f64) -> f64 {
    x.clamp(0.0, 1.0)
}

/// The closest points of segments `p1 q1` and `p2 q2` (Ericson 5.1.9): `(c1, c2)`.
pub fn segment_segment(p1: V, q1: V, p2: V, q2: V) -> (V, V) {
    let d1 = sub(q1, p1);
    let d2 = sub(q2, p2);
    let r = sub(p1, p2);
    let a = dot(d1, d1);
    let e = dot(d2, d2);
    let f = dot(d2, r);
    let (s, t);
    if a <= 0.0 && e <= 0.0 {
        return (p1, p2);
    }
    if a <= 0.0 {
        s = 0.0;
        t = clamp01(f / e);
    } else {
        let c = dot(d1, r);
        if e <= 0.0 {
            t = 0.0;
            s = clamp01(-c / a);
        } else {
            let b = dot(d1, d2);
            let denom = a * e - b * b;
            let mut s0 = if denom > 0.0 { clamp01((b * f - c * e) / denom) } else { 0.0 };
            let mut t0 = (b * s0 + f) / e;
            if t0 < 0.0 {
                t0 = 0.0;
                s0 = clamp01(-c / a);
            } else if t0 > 1.0 {
                t0 = 1.0;
                s0 = clamp01((b - c) / a);
            }
            s = s0;
            t = t0;
        }
    }
    (add(p1, scale(d1, s)), add(p2, scale(d2, t)))
}

/// Where segment `p q` crosses triangle `t`'s closed interior, if it does: certified as [`point_triangle`] is — the
/// binary64 plane and edge tests taken only beyond their rounding bounds, else decided exactly on the 2⁻²⁰ mm grid.
fn crossing(p: V, q: V, t: &[V; 3]) -> Option<V> {
    crossing_fast(p, q, t).unwrap_or_else(|| crossing_exact(p, q, t))
}

/// `None` when a decision is not certified.
fn crossing_fast(p: V, q: V, t: &[V; 3]) -> Option<Option<V>> {
    let m = 1.8 * [sub(t[1], t[0]), sub(t[2], t[0]), sub(p, t[0]), sub(q, t[0]), sub(q, p)].iter().fold(0.0f64, |s, v| s.max(inf(*v)));
    let n = cross(sub(t[1], t[0]), sub(t[2], t[0]));
    let dn = 8.0 * EPS * m * m;
    let dd = 40.0 * EPS * m * m * m;
    let dp = dot(n, sub(p, t[0]));
    let dq = dot(n, sub(q, t[0]));
    // Both ends certainly on one side: no crossing (a segment parallel to the plane included); on opposite sides
    // |dp − dq| = |dp| + |dq| exceeds both bounds.
    if dp.abs() <= dd || dq.abs() <= dd {
        return None;
    }
    if (dp > 0.0 && dq > 0.0) || (dp < 0.0 && dq < 0.0) {
        return Some(None);
    }
    let s = dp / (dp - dq);
    let x = lerp(p, q, s);
    let dx = inf(sub(q, p)) * 1.8 * 4.0 * dd / (dp - dq).abs() + 4.0 * EPS * m;
    let ln = len(n);
    // Inside when on the same side of each edge as the normal.
    for k in 0..3 {
        let e = sub(t[(k + 1) % 3], t[k]);
        let v = dot(cross(e, sub(x, t[k])), n);
        let le = len(e);
        let bound = ln * le * (dx + 16.0 * EPS * m) + le * m * dn * 2.0;
        if v.abs() <= bound {
            return None;
        }
        if v < 0.0 {
            return Some(None);
        }
    }
    Some(Some(x))
}

/// The crossing decided exactly on the 2⁻²⁰ mm grid: the plane's signs at both ends, then each edge's side of the
/// crossing point `x = p + s (q − p)`, `s = dp ÷ (dp − dq)`, scaled by `dp − dq` so it stays integral.
fn crossing_exact(p: V, q: V, t: &[V; 3]) -> Option<V> {
    let g = scaled_grid(&[sub(t[1], t[0]), sub(t[2], t[0]), sub(p, t[0]), sub(q, t[0])], GRID_CROSSING, 48);
    let (a, b, c, pp, qq) = ([0; 3], g(sub(t[1], t[0])), g(sub(t[2], t[0])), g(sub(p, t[0])), g(sub(q, t[0])));
    let n = icross(isub(b, a), isub(c, a));
    let wdot = |u: [I384; 3], v: [i128; 3]| (0..3).fold(I384::ZERO, |s, k| s.add(u[k].mul(wide(v[k]))));
    let dp = wdot(n.map(wide), isub(pp, a));
    let dq = wdot(n.map(wide), isub(qq, a));
    let (sp, sq) = (dp.signum(), dq.signum());
    if (sp > 0 && sq > 0) || (sp < 0 && sq < 0) || dp == dq {
        return None;
    }
    let den = dp.sub(dq);
    let sign = den.signum();
    let qp = isub(qq, pp);
    let verts = [a, b, c];
    for k in 0..3 {
        let e = isub(verts[(k + 1) % 3], verts[k]);
        let r = isub(pp, verts[k]);
        // (x − t_k)(dp − dq) = (p − t_k)(dp − dq) + (q − p) dp.
        let w: [I384; 3] = std::array::from_fn(|i| wide(r[i]).mul(den).add(wide(qp[i]).mul(dp)));
        let cr = [
            wide(e[1]).mul(w[2]).sub(wide(e[2]).mul(w[1])),
            wide(e[2]).mul(w[0]).sub(wide(e[0]).mul(w[2])),
            wide(e[0]).mul(w[1]).sub(wide(e[1]).mul(w[0])),
        ];
        if wdot(cr, n).signum() * sign < 0 {
            return None;
        }
    }
    Some(lerp(p, q, dp.to_f64() / den.to_f64()))
}

/// The closest points of segment `p q` (a point when `p = q`) and triangle `t`: `(on the segment, on the triangle)`.
pub fn segment_triangle(p: V, q: V, t: &[V; 3]) -> (V, V) {
    if p != q
        && let Some(x) = crossing(p, q, t)
    {
        return (x, x);
    }
    let mut best = (p, point_triangle(p, t));
    let mut d = dot(sub(best.0, best.1), sub(best.0, best.1));
    let mut consider = |a: V, b: V| {
        let dd = dot(sub(a, b), sub(a, b));
        if dd < d {
            d = dd;
            best = (a, b);
        }
    };
    if p != q {
        consider(q, point_triangle(q, t));
        for k in 0..3 {
            let (a, b) = segment_segment(p, q, t[k], t[(k + 1) % 3]);
            consider(a, b);
        }
    }
    best
}

/// The distance between segment `p q` and triangle `t`.
pub fn distance(p: V, q: V, t: &[V; 3]) -> f64 {
    let (a, b) = segment_triangle(p, q, t);
    len(sub(a, b))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn segment_triangle_distances() {
        let t = [[0.0, 0.0, 0.0], [510.0, 0.0, 0.0], [0.0, 100.0, 0.0]];
        // A vertical segment above the face.
        assert_eq!(distance([10.0, 10.0, 5.0], [10.0, 10.0, 50.0], &t), 5.0);
        // One that pierces it.
        assert_eq!(distance([10.0, 10.0, -5.0], [10.0, 10.0, 50.0], &t), 0.0);
        // Beside an edge.
        assert!((distance([100.0, -20.0, -10.0], [100.0, -20.0, 10.0], &t) - 20.0).abs() < 1e-12);
        // A point beyond a vertex.
        assert!((distance([-3.0, -4.0, 0.0], [-3.0, -4.0, 0.0], &t) - 5.0).abs() < 1e-12);
    }

    /// Review r1 of PR #107, finding 1: the admitted needle `(−N, −N, 0)`, `(N, N, 0)`, `(N, N − 2, 0)`, `N = 2²⁵` mm, under
    /// `(0, −0.2, 100)`: the distance is 100 mm (the binary64 walk alone put the closest point millions of millimetres
    /// off); a vertical segment through it pierces it (distance 0), one beside it (`y = 0.5`, outside) does not.
    #[test]
    fn a_long_thin_triangle() {
        let n = (1u64 << 25) as f64;
        let t = [[-n, -n, 0.0], [n, n, 0.0], [n, n - 2.0, 0.0]];
        assert!((distance([0.0, -0.2, 100.0], [0.0, -0.2, 100.0], &t) - 100.0).abs() < 1e-6);
        assert_eq!(distance([0.0, -0.2, -50.0], [0.0, -0.2, 50.0], &t), 0.0);
        assert!((distance([0.0, 0.5, -50.0], [0.0, 0.5, 50.0], &t) - 0.5 / 2f64.sqrt()).abs() < 1e-6);
    }

    /// The certified binary64 walk and the exact one agree within 10⁻⁶ mm wherever the binary64 one is certified, on random
    /// triangles from millimetres to the admitted extents, needles included.
    #[test]
    fn the_fast_and_exact_walks_agree() {
        let mut s = 0x9e37_79b9_7f4a_7c15u64;
        let mut next = || {
            s ^= s << 13;
            s ^= s >> 7;
            s ^= s << 17;
            (s >> 11) as f64 / (1u64 << 53) as f64 - 0.5
        };
        let (mut fast, mut exact) = (0, 0);
        for i in 0..20_000 {
            let scale = [10.0, 1e3, 1e5, 1e7, 6e7][i % 5];
            let a = [next() * scale, next() * scale, next() * scale];
            let b = [next() * scale, next() * scale, next() * scale];
            let mut c = [next() * scale, next() * scale, next() * scale];
            if i % 3 == 0 {
                // A needle: c a millimetre off the line a b.
                c = [a[0] + (b[0] - a[0]) * 0.7 + 1.0, a[1] + (b[1] - a[1]) * 0.7, a[2] + (b[2] - a[2]) * 0.7];
            }
            let t = [a, b, c];
            let p = [next() * 2_000.0, next() * 2_000.0, next() * 2_000.0];
            let e = point_triangle_exact(p, &t);
            match point_triangle_fast(p, &t) {
                Some(f) => {
                    fast += 1;
                    assert!(len(sub(f, e)) <= 1e-5, "{t:?} {p:?}: {f:?} against {e:?}");
                }
                None => exact += 1,
            }
        }
        assert!(fast > exact, "the binary64 walk certifies most cases: {fast} against {exact}");
    }

    /// Review r2 of PR #107, finding 1: inputs in lattice units (s-units, 3.6 · 10⁶ per mm) — a 40 m floor triangle far from
    /// the origin, the point on its diagonal, next to it, beyond a vertex — give the right closest point through both
    /// walks: the exact one's grid scales with the inputs instead of overflowing `i128`.
    #[test]
    fn lattice_scale_inputs() {
        let s = 3_600_000.0;
        let o = [1.0e15, -2.0e15, 3.0e14];
        let at = |x: f64, y: f64| [o[0] + x * s, o[1] + y * s, o[2]];
        let t = [at(-20_000.0, -20_000.0), at(20_000.0, 20_000.0), at(20_000.0, -20_000.0)];
        let cases = [
            (at(0.0, 0.0), at(0.0, 0.0)),                 // on the diagonal edge
            (at(-1.0, 1.0), at(0.0, 0.0)),                // just off it, outside: the edge's nearest point
            (at(5.0, -3.0), at(5.0, -3.0)),               // inside
            (at(-20_010.0, -20_000.0), at(-20_000.0, -20_000.0)), // beyond a vertex
        ];
        for (p, want) in cases {
            for (what, got) in [("exact", point_triangle_exact(p, &t)), ("certified", point_triangle(p, &t))] {
                let err = len(sub(got, want)) / s;
                assert!(err < 1e-3, "{what} at {p:?}: {got:?}, {err} mm from {want:?}");
            }
        }
        // A segment crossing it, in lattice units.
        let (a, b) = (at(3.0, -7.0), at(3.0, -7.0));
        let (a, b) = ([a[0], a[1], o[2] - 1.0e9], [b[0], b[1], o[2] + 1.0e9]);
        assert!(crossing_exact(a, b, &t).is_some() && crossing(a, b, &t).is_some(), "the crossing found");
    }
}
