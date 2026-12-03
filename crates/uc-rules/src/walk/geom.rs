//! Binary64 geometry for the walker's narrow phase (WP-F8 §4.5, §9.3): millimetres rebased on the query's start, so
//! every operand lies within 2²⁷ mm of the origin (§4.4's locality bound) and every distance is evaluated within
//! `E = 10⁻⁵` mm. Each distance is a linear form or a projection (no `|w|² − (w·e)²/(e·e)` cancellation); no FMA is
//! used (Rust never fuses on its own, and the canonical build forbids `mul_add`).
//!
//! - [`point_triangle`]: the closest point of a triangle to a point (Ericson's region walk).
//! - [`segment_segment`]: the closest points of two segments, either possibly degenerate.
//! - [`segment_triangle`]: the closest points of a segment (the capsule's axis, or a point) and a triangle; a segment
//!   that crosses the triangle has distance zero.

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

/// The point of triangle `t` closest to `p`.
pub fn point_triangle(p: V, t: &[V; 3]) -> V {
    let (a, b, c) = (t[0], t[1], t[2]);
    let ab = sub(b, a);
    let ac = sub(c, a);
    let ap = sub(p, a);
    let d1 = dot(ab, ap);
    let d2 = dot(ac, ap);
    if d1 <= 0.0 && d2 <= 0.0 {
        return a;
    }
    let bp = sub(p, b);
    let d3 = dot(ab, bp);
    let d4 = dot(ac, bp);
    if d3 >= 0.0 && d4 <= d3 {
        return b;
    }
    let vc = d1 * d4 - d3 * d2;
    if vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0 {
        let v = d1 / (d1 - d3);
        return add(a, scale(ab, v));
    }
    let cp = sub(p, c);
    let d5 = dot(ab, cp);
    let d6 = dot(ac, cp);
    if d6 >= 0.0 && d5 <= d6 {
        return c;
    }
    let vb = d5 * d2 - d1 * d6;
    if vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0 {
        let w = d2 / (d2 - d6);
        return add(a, scale(ac, w));
    }
    let va = d3 * d6 - d5 * d4;
    if va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0 {
        let w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return add(b, scale(sub(c, b), w));
    }
    let denom = 1.0 / (va + vb + vc);
    let v = vb * denom;
    let w = vc * denom;
    add(add(a, scale(ab, v)), scale(ac, w))
}

fn clamp01(x: f64) -> f64 {
    if x < 0.0 {
        0.0
    } else if x > 1.0 {
        1.0
    } else {
        x
    }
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

/// Where segment `p q` crosses triangle `t`'s closed interior, if it does.
fn crossing(p: V, q: V, t: &[V; 3]) -> Option<V> {
    let n = cross(sub(t[1], t[0]), sub(t[2], t[0]));
    let dp = dot(n, sub(p, t[0]));
    let dq = dot(n, sub(q, t[0]));
    if (dp > 0.0 && dq > 0.0) || (dp < 0.0 && dq < 0.0) || dp == dq {
        return None;
    }
    let x = lerp(p, q, dp / (dp - dq));
    // Inside when on the same side of each edge as the normal.
    for k in 0..3 {
        let e = sub(t[(k + 1) % 3], t[k]);
        if dot(cross(e, sub(x, t[k])), n) < 0.0 {
            return None;
        }
    }
    Some(x)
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
}
