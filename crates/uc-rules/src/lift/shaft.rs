//! WP-F8 §6.3(b): the offsets where a lift's carriage meets each shaft door, indexed in the ship frame.

use super::{cross, diff};
use crate::aboard::LiftData;
use crate::position::PER_MM;
use uc_pack::{Layer, Object};

// SweepLiftLeg's rider space from the bottom of the carriage (RiddenHeightCm).
const RIDDEN_HEIGHT_MM: i128 = 2_200;
const PER_QUARTER_MM: i128 = PER_MM / 4;

/// A closed interval encoded on twice the motion lattice. Even endpoints are exact; an odd endpoint is inside the
/// gap between two motion units. The intervals are only queried with even endpoints.
#[derive(Clone, Copy, Debug, Eq, Ord, PartialEq, PartialOrd)]
struct Span {
    lo: i64,
    hi: i64,
}
impl Span {
    fn enters(self, from: i64, to: i64) -> bool {
        (from < self.lo && to >= self.lo) || (from > self.hi && to <= self.hi)
    }
}

#[derive(Clone, Debug)]
pub(crate) struct Door {
    aperture: u32,
    origin: Option<Span>,
    middle: Box<[Span]>,
}
impl Door {
    pub(crate) fn entering(&self, from: i64, to: i64) -> Option<u32> {
        let (from, to) = (2 * from, 2 * to);
        if self.origin.is_some_and(|s| s.enters(from, to)) {
            return Some(self.aperture);
        }
        let next = self.middle.partition_point(|s| s.hi < from);
        if self.middle.get(next).is_some_and(|s| s.lo <= from) {
            return None; // already meets the middle box where the carriage stands
        }
        let candidate = if to > from {
            self.middle.get(next)
        } else {
            next.checked_sub(1).and_then(|i| self.middle.get(i))
        };
        candidate.filter(|s| s.enters(from, to)).map(|_| self.aperture)
    }
}

/// Build one lift's index. Each eligible closed triangle is considered once, then its interval is merged with the
/// others for its aperture. There are at most as many stored spans as closed triangles, and one origin per door.
pub(crate) fn index<'a>(
    lift: &LiftData,
    doors: impl Iterator<Item = (u32, [i32; 3], impl Iterator<Item = &'a Object>)>,
) -> Vec<Door> {
    let k = lift.axis;
    // Quarter millimetres preserve the exact horizontal half-width about the centre, even for odd widths.
    let lo = lift.lo_mm.map(|v| 4 * i128::from(v));
    let hi = lift.hi_mm.map(|v| 4 * i128::from(v));
    let mut mid_lo = lo;
    let mut mid_hi = hi;
    for i in 0..2 {
        let quarter = (hi[i] - lo[i]) / 4;
        mid_lo[i] += quarter;
        mid_hi[i] -= quarter;
    }
    mid_hi[2] = hi[2].min(lo[2] + 4 * RIDDEN_HEIGHT_MM);
    let first = lift.offsets[0].into();
    let last = (*lift.offsets.last().expect("at least two stops")).into();
    let (near, far) = (i128::min(first, last), i128::max(first, last));
    let travel = [near / PER_QUARTER_MM, far / PER_QUARTER_MM];

    doors
        .filter_map(|(aperture, origin, objects)| {
            let o = origin.map(|v| 4 * i128::from(v));
            let origin = if (0..3).all(|i| i == k || (lo[i]..=hi[i]).contains(&o[i])) {
                let a = (o[k] - hi[k]).max(travel[0]);
                let b = (o[k] - lo[k]).min(travel[1]);
                (a <= b).then(|| Span {
                    lo: (2 * a * PER_QUARTER_MM) as i64,
                    hi: (2 * b * PER_QUARTER_MM) as i64,
                })
            } else {
                None
            };
            let mut middle: Vec<_> = objects
                .filter(|o| o.layer != Layer::Grid)
                .flat_map(|o| &o.triangles)
                .filter_map(|t| overlap_span(t.map(|v| v.map(|c| 4 * i128::from(c))), mid_lo, mid_hi, k, travel))
                .collect();
            merge(&mut middle);
            (origin.is_some() || !middle.is_empty()).then(|| Door {
                aperture,
                origin,
                middle: middle.into_boxed_slice(),
            })
        })
        .collect()
}

fn merge(spans: &mut Vec<Span>) {
    spans.sort_unstable();
    let mut len = 0;
    for i in 0..spans.len() {
        let span = spans[i];
        if len > 0 && span.lo <= spans[len - 1].hi {
            spans[len - 1].hi = spans[len - 1].hi.max(span.hi);
        } else {
            spans[len] = span;
            len += 1;
        }
    }
    spans.truncate(len);
}

fn dot(a: [i128; 3], b: [i128; 3]) -> i128 {
    (0..3).map(|i| a[i] * b[i]).sum()
}

/// The offsets for which the middle box intersects one closed triangle. Each separating axis restricts the allowed
/// offset by two linear inequalities. Compute their exact intersection before encoding its endpoints.
fn overlap_span(tri: [[i128; 3]; 3], lo: [i128; 3], hi: [i128; 3], k: usize, travel: [i128; 2]) -> Option<Span> {
    // The box axes first, also a cheap rejection before trying the other separating axes.
    let mut bounds = travel;
    for i in 0..3 {
        let p = tri.map(|v| v[i]);
        let a = p[0].min(p[1]).min(p[2]) - hi[i];
        let b = p[0].max(p[1]).max(p[2]) - lo[i];
        if i == k {
            bounds = [bounds[0].max(a), bounds[1].min(b)];
            if bounds[0] > bounds[1] {
                return None;
            }
        } else if a > 0 || b < 0 {
            return None;
        }
    }

    let edges = [diff(tri[1], tri[0]), diff(tri[2], tri[1]), diff(tri[0], tri[2])];
    let normal = cross(edges[0], edges[1]);
    if normal == [0; 3] {
        return None;
    }
    // Vehicle extent ±2^18 mm makes components < 2^21 in quarter mm, edge components ≤ 2^21 and normals
    // ≤ 2^43. All products comparing offsets or converting them to motion units fit in i128.
    let (mut lower, mut upper) = ((bounds[0], 1), (bounds[1], 1));
    let mut restrict = |axis: [i128; 3]| {
        let axis = if axis[k] < 0 { axis.map(|c| -c) } else { axis };
        let p = tri.map(|v| dot(axis, v));
        let box_min = std::array::from_fn(|i| if axis[i] < 0 { hi[i] } else { lo[i] });
        let box_max = std::array::from_fn(|i| if axis[i] < 0 { lo[i] } else { hi[i] });
        let a = p[0].min(p[1]).min(p[2]) - dot(axis, box_max);
        let b = p[0].max(p[1]).max(p[2]) - dot(axis, box_min);
        let d = axis[k];
        if d == 0 {
            return a <= 0 && b >= 0;
        }
        if a * lower.1 > lower.0 * d {
            lower = (a, d);
        }
        if b * upper.1 < upper.0 * d {
            upper = (b, d);
        }
        lower.0 * upper.1 <= upper.0 * lower.1
    };
    if !restrict(normal) {
        return None;
    }
    for e in edges {
        for u in [[1, 0, 0], [0, 1, 0], [0, 0, 1]] {
            if !restrict(cross(e, u)) {
                return None;
            }
        }
    }
    let encode = |(n, d): (i128, i128)| {
        let n = n * PER_QUARTER_MM;
        (2 * n.div_euclid(d) + i128::from(n.rem_euclid(d) != 0)) as i64
    };
    Some(Span {
        lo: encode(lower),
        hi: encode(upper),
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_triangle_box_is_only_a_broad_phase() {
        let tri = [[100, 0, 50], [0, 100, 50], [100, 100, 50]];
        assert_eq!(overlap_span(tri, [-20, -20, 0], [20, 20, 10], 2, [0, 100]), None);
    }

    #[test]
    fn a_contact_between_motion_units_is_crossed_in_both_directions() {
        let tri = [[0, 0, 0], [7, 0, -1], [0, 7, -1]];
        let lo = -128_572;
        let span = overlap_span(tri, [1, 0, 0], [1, 0, 0], 2, [-1, 1]).unwrap();
        assert_eq!(
            span,
            Span {
                lo: 2 * lo + 1,
                hi: 2 * lo + 1
            }
        );
        assert!(span.enters(2 * lo, 2 * (lo + 1)));
        assert!(span.enters(2 * (lo + 1), 2 * lo));
        assert!(!span.enters(0, 2 * (lo + 1)));
    }

    #[test]
    fn starting_inside_any_panel_of_the_door_excludes_its_collision() {
        let mut middle = vec![
            Span { lo: 100, hi: 120 },
            Span { lo: -20, hi: 10 },
            Span { lo: 5, hi: 30 },
        ];
        merge(&mut middle);
        let door = Door {
            aperture: 7,
            origin: None,
            middle: middle.into_boxed_slice(),
        };
        assert_eq!(door.entering(0, 60), None);
        assert_eq!(door.entering(15, 60), None);
        assert_eq!(door.entering(16, 60), Some(7));
        assert_eq!(door.entering(16, 0), Some(7));
    }
}
