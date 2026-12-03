//! The walker's queries against its contact set (WP-F8 §4.4–§4.5): locality, the trees, the aperture and carriage
//! filters, the `Hull` rule by the capsule's reach, the swept carriage prisms, and the grid predicates of §5.2.
//!
//! - **Geometry of a query** ([`Geo`]): the tick's end (static geometry, quasi-static ships at their end poses, every
//!   carriage at its end offset: the probe, the commit check, stance clearance, occupancy); Phase A's (the same, but every
//!   carriage other than the support's own as its whole swept volume for the tick, §4.5 round 26); and the transport's
//!   (Phase A's less the support's rigid part).
//! - **The `Hull` layer** (§4.4, findings r29-1 … r33-3): a ship's `Hull` is an obstacle for a query whenever (a) the
//!   query's own axis is not inside the union of the ship's `Grid` objects at its start, or (b) the capsule inflated to
//!   `r + 2δ_h`, swept along the query's displacement, comes within reach of any `Grid` triangle.
//! - **Grid containment** (§5.2): the boundary query (inside when a grid triangle is within `E` of the segment) and the
//!   exact parity ray along +X from the centre rounded to the s-unit, counted per grid object with a top-left rule on
//!   the projected edges, in `i128`.
use super::scene::{Member, Role};
use super::sweep::{self, FaceKey, Frame64, Query, Tri};
use crate::broad::{Key, Tree, triangle};
use crate::position::{Exact, PER_MM};
use std::collections::BTreeSet;
use uc_pack::Layer;

/// Which geometry a query meets.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Geo {
    /// Everything at the tick's end.
    End,
    /// Phase A's: the carriage `own` (member index, lift) at its end offset, every other carriage swept.
    PhaseA { own: Option<(u32, u32)> },
    /// The transport's: Phase A's less the support's rigid part — the member `rigid` (index) without its carriages
    /// (everything of the member moving as the support does — the same axis and signed offset, none for fixed geometry
    /// and a parked carriage;
    /// `carriage` the support's, `None` for a non-carriage support).
    Transport { rigid: u32, carriage: Option<u32> },
}

/// One member's query, carried into its frame.
pub struct Carried {
    pub member: u32,
    pub query: Query,
    pub frame: Frame64,
    pub tris: Vec<Tri>,
}

/// A query's member-frame box (mm, closed), from its start and end centres and its extent.
fn box_mm(q: &Query, extent_mm: f64) -> ([i64; 3], [i64; 3]) {
    let e = (extent_mm * PER_MM as f64) as i128 + PER_MM;
    let mut lo = [0i64; 3];
    let mut hi = [0i64; 3];
    for i in 0..3 {
        let a = q.c[i];
        let b = q.c[i] + q.d[i];
        lo[i] = ((a.min(b) - e).div_euclid(PER_MM)).clamp(i64::MIN as i128, i64::MAX as i128) as i64;
        hi[i] = ((a.max(b) + e).div_euclid(PER_MM) + 1).clamp(i64::MIN as i128, i64::MAX as i128) as i64;
    }
    (lo, hi)
}

fn mm_point(p: [i32; 3]) -> Exact {
    p.map(|v| i128::from(v) * PER_MM)
}

/// The physical triangle of a key, translated by a carriage offset along `axis`.
fn placed(m: &Member, k: Key, offset: i64, axis: usize) -> [Exact; 3] {
    let t = triangle(m.pack, k);
    t.map(|p| {
        let mut v = mm_point(p);
        v[axis] += i128::from(offset);
        v
    })
}

/// One walker step's grid containment results by member and segment: [`inside`] is a pure function of the member's
/// grid (static in its own frame) and the segment, and a step asks it again at the same pose (Phase A's start and its
/// first sweep, the commit check and the vertical adjustment), so the memo changes no outcome (§10 "Cost").
#[derive(Default)]
pub struct InsideMemo(std::cell::RefCell<Vec<(u32, Exact, Exact, bool)>>);
impl InsideMemo {
    pub fn inside(&self, m: &Member, a: Exact, b: Exact) -> bool {
        if let Some(&(.., known)) = self.0.borrow().iter().find(|(i, x, y, _)| *i == m.index && *x == a && *y == b) {
            return known;
        }
        let r = inside(m, a, b);
        self.0.borrow_mut().push((m.index, a, b, r));
        r
    }
}

/// Whether the member's `Hull` takes part in a query (§4.4).
pub fn hull_active(m: &Member, q: &Query) -> bool {
    hull_active_in(m, q, &InsideMemo::default())
}

/// [`hull_active`] with a step's containment memo.
pub fn hull_active_in(m: &Member, q: &Query, memo: &InsideMemo) -> bool {
    if m.section_kind == 2 {
        return true;
    }
    if m.forest.grid.is_empty() {
        return true;
    }
    let f = Frame64::of(q);
    // (a) the query's own axis inside the union at its start.
    let half = q.axis.map(|c| c * q.h_mm * sweep::S_PER_MM);
    let a = std::array::from_fn(|i| q.c[i] - half[i] as i128);
    let b = std::array::from_fn(|i| q.c[i] + half[i] as i128);
    if !memo.inside(m, a, b) {
        return true;
    }
    // (b) the inflated sweep's reach to any grid triangle.
    let reach = q.r_mm + 2.0 * sweep::DELTA_H;
    let (lo, hi) = box_mm(q, q.h_mm + reach);
    let mut keys = Vec::new();
    m.forest.grid.query(m.pack, lo, hi, &mut keys);
    let inflated = Frame64 { r: reach, ..f };
    keys.iter().any(|&k| {
        let t = Tri { face: FaceKey { member: m.index, key: k, face: 1 }, v: placed(m, k, 0, 0), carriage: false };
        let v = inflated.tri(&t);
        // Out of reach over the whole sweep: neither a start contact nor a hit (a cull only).
        !inflated.far(&v, reach + 2.0 * sweep::DELTA_H, true)
            && (inflated.closest(0.0, &v).0 <= reach || sweep::sweep(&inflated, &v).is_some())
    })
}

/// The member's triangles for a query (member frame), filtered by layer, collision, the overlap set and the geometry.
pub fn gather(m: &Member, q: &Query, geo: Geo, overlap: &BTreeSet<FaceKey>, hull: bool) -> Vec<Tri> {
    let mut out = Vec::new();
    let (lo, hi) = box_mm(q, q.h_mm + q.r_mm + 2.0 * sweep::DELTA_H);
    // The transport leaves out the support's rigid part: everything of the supporting member whose displacement this
    // tick — axis and signed offset; none for fixed geometry and a parked carriage — is the support's (review of PR #107,
    // Kimi finding 2; Astra r3, finding 7: fixed geometry moves with a parked carriage, as one rigid part).
    let moved = |axis: usize, d: i64| (d != 0).then_some((axis, d));
    let support_moved = match geo {
        Geo::Transport { rigid, carriage: Some(c) } if rigid == m.index => {
            let i = m.interior.map(|i| i.lifts[c as usize].axis).unwrap_or(0);
            moved(i, m.carriage_end[c as usize] - m.carriage_start[c as usize])
        }
        _ => None,
    };
    let excluded_static = matches!(geo, Geo::Transport { rigid, .. } if rigid == m.index) && support_moved.is_none();
    if !excluded_static {
        let mut keys = Vec::new();
        m.forest.section.query(m.pack, lo, hi, &mut keys);
        keys.sort();
        for k in keys {
            let o = &m.pack.objects[k.object as usize];
            if o.layer == Layer::Hull && !hull {
                continue;
            }
            if !m.eligible(k) {
                continue;
            }
            let face = FaceKey { member: m.index, key: k, face: 1 };
            if overlap.contains(&face) {
                continue;
            }
            out.push(Tri { face, v: placed(m, k, 0, 0), carriage: false });
        }
    }
    let Some(interior) = m.interior else { return out };
    for (l, tree) in m.forest.carriages.iter().enumerate() {
        let l = l as u32;
        let axis = interior.lifts[l as usize].axis;
        let (w0, w1) = (m.carriage_start[l as usize], m.carriage_end[l as usize]);
        let swept = match geo {
            Geo::End => false,
            Geo::PhaseA { own } => own != Some((m.index, l)),
            Geo::Transport { rigid, .. } => {
                // Moving with the support: the same displacement as the support's (above).
                let same = rigid == m.index && moved(axis, w1 - w0) == support_moved;
                if same {
                    continue;
                }
                true
            }
        };
        carriage_tris(m, tree, l, axis, if swept { w0 } else { w1 }, w1, q, hull, overlap, &mut out);
    }
    out.sort_by_key(|t| t.face);
    out
}

#[allow(clippy::too_many_arguments)]
fn carriage_tris(
    m: &Member,
    tree: &Tree,
    l: u32,
    axis: usize,
    w0: i64,
    w1: i64,
    q: &Query,
    hull: bool,
    overlap: &BTreeSet<FaceKey>,
    out: &mut Vec<Tri>,
) {
    let (mut lo, mut hi) = box_mm(q, q.h_mm + q.r_mm + 2.0 * sweep::DELTA_H);
    // The query translated by minus the carriage's displacement, extended along its axis by the step.
    let (a, b) = (w0.min(w1), w0.max(w1));
    lo[axis] -= (i128::from(b).div_euclid(PER_MM) + 1) as i64;
    hi[axis] -= (i128::from(a).div_euclid(PER_MM) - 1) as i64;
    let mut keys = Vec::new();
    tree.query(m.pack, lo, hi, &mut keys);
    keys.sort();
    let mut e = [0i128; 3];
    e[axis] = i128::from(w1) - i128::from(w0);
    for k in keys {
        let o = &m.pack.objects[k.object as usize];
        if (o.layer == Layer::Hull && !hull) || !m.eligible(k) {
            continue;
        }
        let _ = l;
        let base = placed(m, k, w0, axis);
        let end = placed(m, k, w1, axis);
        let mut push = |face: u8, v: [Exact; 3]| {
            let fk = FaceKey { member: m.index, key: k, face };
            if !overlap.contains(&fk) {
                out.push(Tri { face: fk, v, carriage: true });
            }
        };
        if w0 == w1 {
            push(1, end);
            continue;
        }
        push(0, base);
        push(1, end);
        let add = |p: Exact| [p[0] + e[0], p[1] + e[1], p[2] + e[2]];
        for j in 0..3 {
            let (vk, vn) = (base[j], base[(j + 1) % 3]);
            // A side parallel to the axis is degenerate and dropped.
            let edge = [vn[0] - vk[0], vn[1] - vk[1], vn[2] - vk[2]];
            let cross = [edge[1] * e[2] - edge[2] * e[1], edge[2] * e[0] - edge[0] * e[2], edge[0] * e[1] - edge[1] * e[0]];
            if cross == [0; 3] {
                continue;
            }
            push(2 + 2 * j as u8, [vk, vn, add(vn)]);
            push(3 + 2 * j as u8, [vk, add(vn), add(vk)]);
        }
    }
}

/// Whether segment `a b` (member frame, s-units) meets the closed volume of the member's `Grid` objects (§5.2).
pub fn inside(m: &Member, a: Exact, b: Exact) -> bool {
    if m.forest.grid.is_empty() {
        return false;
    }
    let c: Exact = std::array::from_fn(|i| crate::flight::num::div_half_away(a[i] + b[i], 2));
    // (1) the boundary: any grid triangle within E of the segment.
    let q = Query {
        c,
        axis: {
            let d = [b[0] - a[0], b[1] - a[1], b[2] - a[2]].map(|v| v as f64);
            super::geom::normalise(d).unwrap_or([0.0, 0.0, 1.0])
        },
        h_mm: super::geom::len([b[0] - a[0], b[1] - a[1], b[2] - a[2]].map(|v| v as f64)) / sweep::S_PER_MM / 2.0,
        r_mm: 0.0,
        d: [0; 3],
    };
    let (lo, hi) = box_mm(&q, q.h_mm + 1.0);
    let mut keys = Vec::new();
    m.forest.grid.query(m.pack, lo, hi, &mut keys);
    let f = Frame64::of(&q);
    for &k in &keys {
        let t = Tri { face: FaceKey { member: m.index, key: k, face: 1 }, v: placed(m, k, 0, 0), carriage: false };
        if f.closest(0.0, &f.tri(&t)).0 <= sweep::E {
            return true;
        }
    }
    parity(m, c)
}

/// The least distance from segment `a b` to the member's `Grid` triangles whose AABBs meet the segment's box expanded by
/// `r + 2E` (§5.2's `dist(S)`); `None` when no triangle is that near.
pub fn grid_distance(m: &Member, a: Exact, b: Exact, r_mm: f64) -> Option<f64> {
    let c: Exact = std::array::from_fn(|i| crate::flight::num::div_half_away(a[i] + b[i], 2));
    let span = [b[0] - a[0], b[1] - a[1], b[2] - a[2]].map(|v| v as f64);
    let q = Query {
        c,
        axis: super::geom::normalise(span).unwrap_or([0.0, 0.0, 1.0]),
        h_mm: super::geom::len(span) / sweep::S_PER_MM / 2.0,
        r_mm: 0.0,
        d: [0; 3],
    };
    let (lo, hi) = box_mm(&q, q.h_mm + r_mm + 2.0 * sweep::E);
    let mut keys = Vec::new();
    m.forest.grid.query(m.pack, lo, hi, &mut keys);
    let f = Frame64::of(&q);
    keys.iter()
        .map(|&k| {
            let t = Tri { face: FaceKey { member: m.index, key: k, face: 1 }, v: placed(m, k, 0, 0), carriage: false };
            f.closest(0.0, &f.tri(&t)).0
        })
        .fold(None, |best: Option<f64>, d| Some(best.map_or(d, |b| b.min(d))))
}

/// The exact parity of the ray from `p` along +X through each grid object (§5.2, finding r17-1): inside when any
/// object's count is odd.
pub fn parity(m: &Member, p: Exact) -> bool {
    let Some(root) = m.forest.grid.root() else { return false };
    // A ray from outside the grid's box in Y or Z, or beyond it in X, crosses nothing; otherwise every bound lies within the
    // box's `i32` range, so the endpoint arithmetic cannot overflow at any coordinate (Astra r3 of PR #107, finding 4).
    let mm = p.map(|v| v.div_euclid(PER_MM));
    if mm[0] > i128::from(root.hi[0]) || (1..3).any(|i| mm[i] < i128::from(root.lo[i]) || mm[i] > i128::from(root.hi[i])) {
        return false;
    }
    let lo = [mm[0].max(i128::from(root.lo[0]) - 1) as i64, mm[1] as i64, mm[2] as i64];
    let hi = [i64::from(root.hi[0]) + 1, lo[1] + 1, lo[2] + 1];
    let mut keys = Vec::new();
    m.forest.grid.query(m.pack, lo, hi, &mut keys);
    keys.sort();
    let mut counts: std::collections::BTreeMap<u32, u32> = Default::default();
    for k in keys {
        let t = triangle(m.pack, k).map(mm_point).map(|v| [v[0] - p[0], v[1] - p[1], v[2] - p[2]]);
        if crosses(&t) {
            *counts.entry(k.object).or_default() += 1;
        }
    }
    counts.values().any(|c| c % 2 == 1)
}

/// Whether the ray from the origin along +X crosses the triangle (vertices relative to the origin), exactly: the origin's
/// projection inside the projected YZ triangle under a top-left rule, and the crossing ahead of the origin.
fn crosses(t: &[Exact; 3]) -> bool {
    let n = {
        let u = [t[1][0] - t[0][0], t[1][1] - t[0][1], t[1][2] - t[0][2]];
        let v = [t[2][0] - t[0][0], t[2][1] - t[0][1], t[2][2] - t[0][2]];
        // In millimetres (the vertices are whole mm relative to a lattice point): divide out the scale first.
        let u = u.map(|c| c / PER_MM);
        let v = v.map(|c| c / PER_MM);
        [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
    };
    if n[0] == 0 {
        return false;
    }
    // The projected edge functions at the origin, in YZ, each `dy (0 − a_z) − dz (0 − a_y)`.
    let orient = n[0].signum();
    for k in 0..3 {
        let a = t[k];
        let b = t[(k + 1) % 3];
        let (dy, dz) = (b[1] - a[1], b[2] - a[2]);
        let e = (dy * (-a[2]) - dz * (-a[1])) * orient;
        if e < 0 {
            return false;
        }
        if e == 0 {
            // Top-left: an edge owns the boundary only when it runs "up" in Z, or along Y toward −Y, at this orientation.
            let (dy, dz) = (dy * orient, dz * orient);
            if !(dz > 0 || (dz == 0 && dy < 0)) {
                return false;
            }
        }
    }
    // Ahead: (t0 − p) · n has the sign of n_x (or is zero, the origin on the plane).
    let dot = t[0][0] * n[0] + t[0][1] * n[1] + t[0][2] * n[2];
    dot == 0 || dot.signum() == n[0].signum()
}

/// The locality test of a ship member (§4.4, findings r3-5, r5-9, r10-8), before any carry into the ship's frame: the
/// query's own swept box (from `centre_w` over `d_w`, `extent_mm` around its path) against the ship's pivot, per axis
/// in exact `i128`, in the frame where the ship is a member (the walker's frame carried up any `Up` link first; the
/// last `Down` link's translation the pivot). `reach` is `ρ_c` (or `ρ_s` for the sensors). False rejects the member:
/// it contributes nothing to the query. Environments always pass (their own geometry, member 1 or 2).
pub fn near(carrier: &super::scene::Carrier, reach: i128, centre_w: Exact, d_w: [i128; 3], extent_mm: f64) -> bool {
    use super::scene::{Carrier, Step};
    let e = (extent_mm * sweep::S_PER_MM) as i128 + PER_MM;
    let centre: Exact = std::array::from_fn(|i| centre_w[i] + d_w[i] / 2);
    let mut half: [i128; 3] = std::array::from_fn(|i| d_w[i].abs() / 2 + 1 + e);
    let (pre, pivot) = match carrier.steps.split_last() {
        Some((Step::Down(l), rest)) => (rest.to_vec(), l.t),
        _ => (carrier.steps.clone(), [0; 3]),
    };
    if !pre.is_empty() {
        // A rotated box's half extent is at most √3 (< 2) times its largest.
        let m = half.iter().copied().max().unwrap_or(0) * 2;
        half = [m; 3];
    }
    let Some(c) = (Carrier { steps: pre }).point(centre) else { return true };
    (0..3).all(|i| (c[i] - pivot[i]).abs() <= reach + half[i])
}

/// Whether member `m` takes part in a query from `centre_w` over `d_w` (§4.4's locality, `ρ_c`).
pub fn local(m: &Member, centre_w: Exact, d_w: [i128; 3], extent_mm: f64) -> bool {
    match m.interior {
        Some(si) if m.section_kind == 1 => near(&m.end, si.contact_reach, centre_w, d_w, extent_mm),
        _ => true,
    }
}

/// One member's swept query, carried in.
pub fn carry(m: &Member, centre_w: Exact, d_w: [i128; 3], h_mm: f64, r_mm: f64) -> Option<Query> {
    let c = m.end.point(centre_w)?;
    let d = m.end.vector(d_w);
    Some(Query { c, axis: m.end.axis(), h_mm, r_mm, d })
}

/// Whether a member is a ship (members 1 of a ship frame, 2 of a ship parent, and 3).
pub fn is_ship(m: &Member) -> bool {
    m.section_kind == 1 && matches!(m.role, Role::Own | Role::Parent | Role::Ship)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::broad::{Aabb, Forest};
    use crate::walk::scene::{Carrier, Role};
    use uc_pack::{Aperture, Object, Pack, Triangle};

    /// The complete contact query against brute force (§10 "Broad phase and contact query"): a section of random
    /// triangles in `Deck` and `Hull` objects and an aperture with both endpoints, at every combination of the `Hull`
    /// rule and the aperture's collision, 300 random swept queries — `gather` returns exactly the eligible triangles of the
    /// right layer whose boxes meet the query's swept box, in key order, none of them twice.
    #[test]
    fn gather_equals_brute_force() {
        let mut seed = 0x0bad_5eed_1234_5678u64;
        let mut next = |m: i64| {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            (seed % (2 * m as u64 + 1)) as i64 - m
        };
        let tri = |next: &mut dyn FnMut(i64) -> i64| -> Triangle {
            let a = [next(8_000) as i32, next(8_000) as i32, next(3_000) as i32];
            [a, [a[0] + next(900) as i32, a[1] + next(900) as i32, a[2]], [a[0], a[1] + next(900) as i32, a[2] + 300 + next(200) as i32]]
        };
        let deck: Vec<Triangle> = (0..300).map(|_| tri(&mut next)).collect();
        let hull: Vec<Triangle> = (0..200).map(|_| tri(&mut next)).collect();
        let door: Vec<Triangle> = (0..40).map(|_| tri(&mut next)).collect();
        let open: Vec<Triangle> = (0..40).map(|_| tri(&mut next)).collect();
        let pack = Pack {
            frame: "f".into(),
            objects: vec![
                Object { id: "deck".into(), layer: Layer::Deck, triangles: deck, aperture: None, open_triangles: None },
                Object { id: "hull".into(), layer: Layer::Hull, triangles: hull, aperture: None, open_triangles: None },
                Object { id: "door".into(), layer: Layer::Deck, triangles: door, aperture: Some(0), open_triangles: Some(open) },
            ],
            apertures: vec![Aperture { id: "door".into(), initial_open: Some(false), open_tag: None, close_tag: None }],
            poses: vec![],
            supports: vec![],
        };
        let forest = Forest::build(&pack, &[], 0);
        for (use_hull, door_open) in [(false, false), (true, false), (false, true), (true, true)] {
            let m = Member {
                index: 0,
                role: Role::Own,
                section_kind: 2,
                owner: 1,
                generation: 0,
                frame: 1,
                pack: &pack,
                forest: &forest,
                interior: None,
                end: Carrier::identity(),
                start: Carrier::identity(),
                open: vec![door_open],
                carriage_end: vec![],
                carriage_start: vec![],
            };
            for _ in 0..300 {
                let c = [next(9_000), next(9_000), next(4_000)].map(|v| i128::from(v) * PER_MM + i128::from(next(1_000_000)));
                let d = [next(1_600), next(1_600), next(1_600)].map(|v| i128::from(v) * PER_MM);
                let q = Query { c, axis: [0.0, 0.0, 1.0], h_mm: 540.0, r_mm: 300.0, d };
                let got: Vec<FaceKey> = gather(&m, &q, Geo::End, &BTreeSet::new(), use_hull).iter().map(|t| t.face).collect();
                let (lo, hi) = box_mm(&q, q.h_mm + q.r_mm + 2.0 * sweep::DELTA_H);
                let mut want = Vec::new();
                for (oi, o) in pack.objects.iter().enumerate() {
                    let ends = std::iter::once((0u8, &o.triangles)).chain(o.open_triangles.iter().map(|t| (1u8, t)));
                    for (endpoint, tris) in ends {
                        for (ti, t) in tris.iter().enumerate() {
                            let k = Key { object: oi as u32, endpoint, triangle: ti as u32 };
                            if crate::broad::degenerate(t) || (o.layer == Layer::Hull && !use_hull) || !m.eligible(k) || !Aabb::of(t).meets(lo, hi) {
                                continue;
                            }
                            want.push(FaceKey { member: 0, key: k, face: 1 });
                        }
                    }
                }
                want.sort();
                assert_eq!(got, want, "hull {use_hull}, door open {door_open}, query {c:?} + {d:?}");
            }
        }
    }

    /// Review of PR #107 (Kimi, finding 2): the transport's geometry leaves out only the carriages moving with the
    /// support — the same axis and the same signed offset (§4.3: everything outside the support's rigid part). Two
    /// carriage plates crossing at the query, lift 0 the support's: lift 1 moving the same 50 mm on another axis is swept,
    /// as is one moving 50 mm back on the same axis; one moving the same 50 mm on the same axis, and a parked one beside a
    /// parked support, move with it and are left out.
    #[test]
    fn the_transport_leaves_out_only_carriages_moving_with_the_support() {
        use crate::aboard::{LiftData, ShipInterior};
        use uc_pack::interior::{Interior, Owner};
        let plate = |z: i32| -> Vec<Triangle> {
            vec![[[-1_000, -1_000, z], [1_000, -1_000, z], [1_000, 1_000, z]], [[-1_000, -1_000, z], [1_000, 1_000, z], [-1_000, 1_000, z]]]
        };
        let pack = Pack {
            frame: "f".into(),
            objects: vec![
                Object { id: "a".into(), layer: Layer::Deck, triangles: plate(0), aperture: None, open_triangles: None },
                Object { id: "b".into(), layer: Layer::Deck, triangles: plate(200), aperture: None, open_triangles: None },
                Object { id: "fixed".into(), layer: Layer::Deck, triangles: plate(400), aperture: None, open_triangles: None },
            ],
            apertures: vec![],
            poses: vec![],
            supports: vec![],
        };
        let carriage_of = vec![Some(0), Some(1), None];
        let forest = Forest::build(&pack, &carriage_of, 2);
        let d = 50 * PER_MM as i64;
        for (axis_b, offset_b, swept) in [(2, d, true), (0, -d, true), (0, d, false), (1, 0, true)] {
            for support_offset in [d, 0] {
                let lift = |axis: usize| LiftData { axis, offsets: vec![0, d], lo_mm: [-1_000; 3], hi_mm: [1_000; 3] };
                let si = ShipInterior {
                    interior: Interior::inert(Owner::Vehicle, 0),
                    initial_open: vec![],
                    lift_of: vec![],
                    sensors_of: vec![],
                    carriage_of: carriage_of.clone(),
                    objects_of: vec![],
                    carried_by: vec![],
                    lifts: vec![lift(0), lift(axis_b)],
                    contact_reach: 0,
                    sensor_reach: 0,
                };
                let m = Member {
                    index: 0,
                    role: Role::Own,
                    section_kind: 1,
                    owner: 40,
                    generation: 0,
                    frame: 2,
                    pack: &pack,
                    forest: &forest,
                    interior: Some(&si),
                    end: Carrier::identity(),
                    start: Carrier::identity(),
                    open: vec![],
                    carriage_end: vec![support_offset, offset_b],
                    carriage_start: vec![0, 0],
                };
                let q = Query { c: [0, 0, 600 * PER_MM], axis: [0.0, 0.0, 1.0], h_mm: 300.0, r_mm: 300.0, d: [0, 0, 0] };
                let got = gather(&m, &q, Geo::Transport { rigid: 0, carriage: Some(0) }, &BTreeSet::new(), false);
                let has = |o: u32| got.iter().any(|t| t.face.key.object == o);
                assert!(!has(0), "the support's own carriage is never in the transport's geometry");
                // A parked lift 1 beside a parked support moves with it; beside a moving one it does not.
                let want = if offset_b == 0 { support_offset != 0 } else { swept || support_offset != d };
                assert_eq!(has(1), want, "lift 1 on axis {axis_b} by {offset_b}, the support's offset {support_offset}");
                // Astra r3, finding 7: the fixed geometry moves with a parked support carriage, not with a moving one.
                assert_eq!(has(2), support_offset != 0, "the fixed plate beside a support moved by {support_offset}");
            }
        }
    }
}
