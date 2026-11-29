//! Continuous two-sided local-frame sweeps. Ties retain the first package object and triangle.
use glam::DVec3 as V;
pub use uc_pack::{Layer, Pack, Point, Triangle};

#[derive(Clone, Copy, Debug)]
pub enum Shape {
    /// Directed segment; coplanar triangles cannot support along its travel axis.
    Ray,
    Box {
        half: [u32; 3],
    },
    OrientedBox {
        half: [u32; 3],
        axes_ppm: [Point; 3],
    },
    Capsule {
        radius: u32,
        half_segment: u32,
    },
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Hit {
    pub object: usize,
    pub triangle: usize,
    pub distance_mm: i64,
    pub normal_ppm: Point,
}
fn vec(p: Point) -> V {
    V::from_array(p.map(f64::from))
}
fn edges(t: [V; 3]) -> [(V, V); 3] {
    [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])]
}
fn normal(t: [V; 3]) -> V {
    (t[1] - t[0]).cross(t[2] - t[0])
}
fn unit(v: V) -> V {
    let len = libm::sqrt(v.length_squared());
    if len > 0. { v / len } else { V::ZERO }
}
fn inside(p: V, t: [V; 3], n: V) -> bool {
    edges(t)
        .iter()
        .all(|&(a, b)| (b - a).cross(p - a).dot(n) >= 0.)
}
fn projection(p: V, a: V, b: V) -> V {
    let edge = b - a;
    let den = edge.length_squared();
    if den == 0. {
        a
    } else {
        a + edge * ((p - a).dot(edge) / den).clamp(0., 1.)
    }
}
/// Closest displacement from the triangle to an upright line segment.
fn separation(p: V, half: f64, t: [V; 3], n: V) -> V {
    let a = p - V::Z * half;
    let b = p + V::Z * half;
    let mut best = a - t[0];
    let mut keep = |v: V| {
        if v.length_squared() < best.length_squared() {
            best = v;
        }
    };
    let face = n.length_squared();
    for end in [a, b] {
        let d = n * ((end - t[0]).dot(n) / face);
        if inside(end - d, t, n) {
            keep(d);
        }
        for (u, v) in edges(t) {
            keep(end - projection(end, u, v));
        }
    }
    if n.z != 0. {
        let z = (t[0] - a).dot(n) / n.z;
        if (0. ..=2. * half).contains(&z) && inside(a + V::Z * z, t, n) {
            return V::ZERO;
        }
    }
    for (u, v) in edges(t) {
        keep(projection(u, a, b) - u);
        let d = v - u;
        let den = d.x * d.x + d.y * d.y;
        if den > 0. {
            let s = (((p.x - u.x) * d.x + (p.y - u.y) * d.y) / den).clamp(0., 1.);
            let q = u + s * d;
            keep(projection(q, a, b) - q);
        }
    }
    best
}
fn capsule(start: V, travel: V, r: f64, half: f64, t: [V; 3], n: V) -> Option<(f64, V)> {
    // Squared distance between two convex sets along a line is convex. Its derivative
    // has the sign of travel dot closest displacement. Bracket minimum, then entry.
    let delta = |time: f64| separation(start + travel * time, half, t, n);
    let initial = delta(0.);
    if initial.length_squared() <= r * r + 1e-12 {
        return Some((
            0.,
            if initial.length_squared() > 1e-12 {
                initial
            } else {
                n
            },
        ));
    }
    let mut lo = 0.;
    let mut hi = 1.;
    for _ in 0..56 {
        let mid = (lo + hi) * 0.5;
        if travel.dot(delta(mid)) < 0. {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    let touching = |time| delta(time).length_squared() <= r * r + 1e-12;
    if !touching(hi) && !touching(lo) && !touching(1.) {
        return None;
    }
    if !touching(hi) {
        hi = if touching(lo) { lo } else { 1. };
    }
    lo = 0.;
    for _ in 0..56 {
        let mid = (lo + hi) * 0.5;
        if touching(mid) {
            hi = mid;
        } else {
            lo = mid;
        }
    }
    let d = delta(hi);
    Some((hi, if d.length_squared() > 1e-12 { d } else { n }))
}
fn box_cast(
    start: V,
    travel: V,
    axes: [V; 3],
    half: [u32; 3],
    t: [V; 3],
    n: V,
) -> Option<(f64, V)> {
    let mut entry = 0.;
    let mut exit = 1_f64;
    let mut contact = n;
    let normals = [
        axes[1].cross(axes[2]),
        axes[2].cross(axes[0]),
        axes[0].cross(axes[1]),
    ];
    for axis in [n].into_iter().chain(normals).chain(
        edges(t)
            .into_iter()
            .flat_map(|(a, b)| axes.map(|axis| (b - a).cross(axis))),
    ) {
        let dist = t.map(|p| (p - start).dot(axis));
        let reach = axes
            .iter()
            .zip(half)
            .map(|(basis, h)| axis.dot(*basis).abs() * f64::from(h))
            .sum::<f64>();
        let min = dist[0].min(dist[1]).min(dist[2]) - reach;
        let max = dist[0].max(dist[1]).max(dist[2]) + reach;
        let speed = travel.dot(axis);
        if speed == 0. {
            if min > 0. || max < 0. {
                return None;
            }
            continue;
        }
        let a = min / speed;
        let b = max / speed;
        if a.min(b) > entry {
            entry = a.min(b);
            contact = axis;
        }
        exit = exit.min(a.max(b));
        if entry > exit {
            return None;
        }
    }
    Some((entry, contact))
}
pub fn aperture_open(pack: &Pack, index: usize, states: &[bool]) -> Option<bool> {
    let aperture = pack.apertures.get(index)?;
    states.get(index).copied().or(aperture.initial_open)
}
/// A missing endpoint conservatively keeps its rest collision.
pub fn sweep(
    pack: &Pack,
    layer: Layer,
    shape: Shape,
    start: Point,
    end: Point,
    states: &[bool],
) -> Option<Hit> {
    filtered_sweep(pack, |l| l == layer, shape, start, end, states)
}
fn filtered_sweep(
    pack: &Pack,
    include: impl Fn(Layer) -> bool,
    shape: Shape,
    start: Point,
    end: Point,
    states: &[bool],
) -> Option<Hit> {
    let start = vec(start);
    let end = vec(end);
    let travel = end - start;
    let axes = match shape {
        Shape::OrientedBox { axes_ppm, .. } => axes_ppm.map(|p| vec(p) / 1e6),
        _ => [V::X, V::Y, V::Z],
    };
    let extent = match shape {
        Shape::Ray => V::ZERO,
        Shape::Box { half } | Shape::OrientedBox { half, .. } => axes
            .iter()
            .zip(half)
            .map(|(a, h)| a.abs() * f64::from(h))
            .sum(),
        Shape::Capsule {
            radius,
            half_segment,
        } => V::splat(f64::from(radius)) + V::Z * f64::from(half_segment),
    };
    let low = start.min(end) - extent;
    let high = start.max(end) + extent;
    let mut closest = f64::INFINITY;
    let mut hit = None;
    for (index, obj) in pack
        .objects
        .iter()
        .enumerate()
        .filter(|(_, o)| include(o.layer))
    {
        let open = obj
            .aperture
            .and_then(|i| aperture_open(pack, i as usize, states))
            == Some(true);
        let triangles = if open {
            obj.open_triangles.as_ref().unwrap_or(&obj.triangles)
        } else {
            &obj.triangles
        };
        for (triangle, points) in triangles.iter().enumerate() {
            let t = points.map(vec);
            if t[0].min(t[1]).min(t[2]).cmpgt(high).any()
                || t[0].max(t[1]).max(t[2]).cmplt(low).any()
            {
                continue;
            }
            let n = normal(t);
            if n == V::ZERO {
                continue;
            }
            let result = match shape {
                Shape::Ray => {
                    let speed = n.dot(travel);
                    if speed == 0. {
                        continue;
                    }
                    let time = n.dot(t[0] - start) / speed;
                    ((0. ..=1.).contains(&time) && inside(start + time * travel, t, n))
                        .then_some((time, n))
                }
                Shape::Box { half } | Shape::OrientedBox { half, .. } => {
                    box_cast(start, travel, axes, half, t, n)
                }
                Shape::Capsule {
                    radius,
                    half_segment,
                } => capsule(start, travel, radius.into(), half_segment.into(), t, n),
            };
            if let Some((time, mut axis)) = result
                && time < closest
            {
                closest = time;
                if axis.dot(travel) > 0. {
                    axis = -axis;
                }
                hit = Some(Hit {
                    object: index,
                    triangle,
                    distance_mm: libm::round(time * libm::sqrt(travel.length_squared())) as i64,
                    normal_ppm: (unit(axis) * 1e6).to_array().map(|v| libm::round(v) as i32),
                });
            }
        }
    }
    hit
}
/// The smallest enclosing integer-centred axis-aligned sweep box for the root colliders.
pub fn hull_box(pack: &Pack) -> Option<(Point, [u32; 3])> {
    let mut points = pack
        .objects
        .iter()
        .filter(|o| o.layer == Layer::Hull)
        .flat_map(|o| o.triangles.iter().flatten());
    let first = *points.next()?;
    let mut lo = first;
    let mut hi = first;
    for p in points {
        for i in 0..3 {
            lo[i] = lo[i].min(p[i]);
            hi[i] = hi[i].max(p[i]);
        }
    }
    let center = std::array::from_fn(|i| lo[i].midpoint(hi[i]));
    Some((
        center,
        std::array::from_fn(|i| center[i].abs_diff(lo[i]).max(center[i].abs_diff(hi[i]))),
    ))
}
/// Translate the pack-derived hull box with fixed orientation against a landing environment.
pub fn sweep_hull(
    ship: &Pack,
    station: &Pack,
    start: &uc_pack::Transform,
    end_origin: Point,
    states: &[bool],
) -> Result<Option<Hit>, &'static str> {
    let (center, half) = hull_box(ship).ok_or("vehicle has no hull collision")?;
    let end = uc_pack::Transform {
        origin: end_origin,
        axes: start.axes,
    };
    let center = center.map(i64::from);
    Ok(sweep(
        station,
        Layer::Deck,
        Shape::OrientedBox {
            half,
            axes_ppm: start.axes,
        },
        start.point(center).ok_or("start outside frame")?,
        end.point(center).ok_or("end outside frame")?,
        states,
    ))
}
/// Each grid shape is a closed volume. Project onto YZ and count crossings of a +X ray,
/// with half-open ownership of shared edges. Also admit axes crossing the volume boundary.
pub fn in_grid(pack: &Pack, center: Point, half_segment: u32) -> bool {
    let p = vec(center);
    let half = f64::from(half_segment);
    for obj in pack.objects.iter().filter(|o| o.layer == Layer::Grid) {
        let mut odd = false;
        for &points in &obj.triangles {
            let t = points.map(vec);
            let n = normal(t);
            if n == V::ZERO {
                continue;
            }
            if separation(p, half, t, n).length_squared() < 1e-12 {
                return true;
            }
            // Top-left fill convention, invariant under reversal of triangle winding.
            if n.x == 0. {
                continue;
            }
            let mut covered = true;
            for (mut a, mut b) in edges(t) {
                if n.x < 0. {
                    std::mem::swap(&mut a, &mut b);
                }
                let dy = b.y - a.y;
                let dz = b.z - a.z;
                let side = dy * (p.z - a.z) - dz * (p.y - a.y);
                if side < 0. || (side == 0. && !(dz > 0. || (dz == 0. && dy < 0.))) {
                    covered = false;
                    break;
                }
            }
            if covered && (t[0] - p).dot(n) / n.x > 0. {
                odd = !odd;
            }
        }
        if odd {
            return true;
        }
    }
    false
}
/// Pawn sweep with the vehicle grid membership from the start of this movement step.
pub fn walk(
    pack: &Pack,
    start: Point,
    end: Point,
    radius: u32,
    half_segment: u32,
    states: &[bool],
) -> Option<Hit> {
    let shape = Shape::Capsule {
        radius,
        half_segment,
    };
    let inside = in_grid(pack, start, half_segment);
    filtered_sweep(
        pack,
        |l| l == Layer::Deck || (!inside && l == Layer::Hull),
        shape,
        start,
        end,
        states,
    )
}
/// First two-sided support surface below a gear point already expressed in the surface frame.
pub fn support(pack: &Pack, point: Point, reach: u32) -> Option<Hit> {
    let end = [point[0], point[1], point[2].saturating_sub_unsigned(reach)];
    sweep(pack, Layer::Deck, Shape::Ray, point, end, &[])
}
