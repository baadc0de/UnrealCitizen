//! Stage 5 of a ship's tick: hull contact against its environment (WP-F4 §6, PR 2). Conservative advancement on lower
//! bounds:
//! - every distance used is a proven lower bound on the true distance (`gap`);
//! - each interval of the tick's motion is covered either by distance and the motion's Lipschitz bound (rule a), or by
//!   one fixed separating axis with a curvature bound (rule b);
//! - a ship intersecting a surface (confirmed, or shallowly) may only translate out of or along it; a ship whose start
//!   cannot be classified safely holds;
//! - every committed pose is re-checked exactly as the next tick will compute it, with the start pose as the fallback.
//!
//! Geometry is the environment's `Hull` and `Deck` layers (not `Grid`, which are membership volumes), with apertures in
//! their pack's initial state. All `f64` is scalar, from integer inputs rebased near the environment, with `libm` for
//! square roots and trigonometry; outputs are integers.
use crate::flight::{Mat, Quat, rotation::RAD_PER_W_TICK};
use crate::position::{self, Exact};
use uc_pack::{Layer, Pack};

/// The declared clearance (mm).
pub const C: f64 = 1.0;
/// The evaluation error bound (mm), WP-F4 §6.
pub const Q: f64 = 2.0;
/// Sample spacing (mm), the sample cap, and the curvature target (mm).
const S: f64 = 100.0;
const N_MAX: u32 = 256;
const EPS_MAX: f64 = 0.05;
/// Beyond this per-axis AABB gap (mm) a pose is far: its gap is that integer bound, with no `f64` geometry.
const FAR: i128 = 1 << 24;
/// Hull-box admission: ‖c‖ + 3‖h‖ ≤ 2²⁸ mm.
pub const HULL_MAX: f64 = (1u64 << 28) as f64;
const PER_MM: i128 = position::PER_MM;

/// A ship asset's hull box (body frame, mm): centre offset from the pivot and half extents.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct HullBox {
    pub centre: [i64; 3],
    pub half: [i64; 3],
    /// ⌈‖c‖ + ‖h‖⌉: no box point lies farther from the pivot.
    pub reach: i64,
}
impl HullBox {
    /// The vehicle section's hull box (`contact::hull_box`), or `None` without hull collision. `Err` beyond admission.
    pub fn of(pack: &Pack) -> Result<Option<Self>, String> {
        let Some((c, h)) = crate::contact::hull_box(pack) else {
            return Ok(None);
        };
        let centre = c.map(i64::from);
        let half = h.map(i64::from);
        let norm = |v: [i64; 3]| libm::sqrt(v.iter().map(|&x| (x as f64) * (x as f64)).sum());
        if norm(centre) + 3.0 * norm(half) > HULL_MAX {
            return Err("hull box beyond the contact admission bound (2^28 mm)".into());
        }
        Ok(Some(Self {
            centre,
            half,
            reach: libm::ceil(norm(centre) + norm(half)) as i64 + 1,
        }))
    }
}

/// One contact triangle: its pack order (object, triangle), integer points (mm) and exact normal.
#[derive(Clone, Debug)]
pub struct Tri {
    pub object: u32,
    pub index: u32,
    p: [[i64; 3]; 3],
    n: [i128; 3],
    lo: [i64; 3],
    hi: [i64; 3],
}

/// An environment's contact geometry, decoded once per section.
#[derive(Clone, Debug, Default)]
pub struct Env {
    lo: [i64; 3],
    hi: [i64; 3],
    /// The integer rebasing centre (mm).
    centre: [i64; 3],
    pub tris: Vec<Tri>,
}
impl Env {
    pub fn of(pack: &Pack) -> Self {
        let mut tris = Vec::new();
        for (oi, obj) in pack.objects.iter().enumerate() {
            if !matches!(obj.layer, Layer::Hull | Layer::Deck) {
                continue;
            }
            let open = obj.aperture.and_then(|i| crate::contact::aperture_open(pack, i as usize, &[])) == Some(true);
            let triangles = if open { obj.open_triangles.as_ref().unwrap_or(&obj.triangles) } else { &obj.triangles };
            for (ti, t) in triangles.iter().enumerate() {
                let p = t.map(|v| v.map(i64::from));
                let e1 = sub3(p[1], p[0]);
                let e2 = sub3(p[2], p[0]);
                let n = cross_i(e1, e2);
                if n == [0; 3] {
                    continue;
                }
                let lo = std::array::from_fn(|k| p[0][k].min(p[1][k]).min(p[2][k]));
                let hi = std::array::from_fn(|k| p[0][k].max(p[1][k]).max(p[2][k]));
                tris.push(Tri { object: oi as u32, index: ti as u32, p, n, lo, hi });
            }
        }
        let mut lo = [i64::MAX; 3];
        let mut hi = [i64::MIN; 3];
        for t in &tris {
            for k in 0..3 {
                lo[k] = lo[k].min(t.lo[k]);
                hi[k] = hi[k].max(t.hi[k]);
            }
        }
        let centre = if tris.is_empty() { [0; 3] } else { std::array::from_fn(|k| lo[k].midpoint(hi[k])) };
        Self { lo, hi, centre, tris }
    }
}

fn sub3(a: [i64; 3], b: [i64; 3]) -> [i128; 3] {
    std::array::from_fn(|k| i128::from(a[k]) - i128::from(b[k]))
}
fn cross_i(a: [i128; 3], b: [i128; 3]) -> [i128; 3] {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}
fn dot(a: [f64; 3], b: [f64; 3]) -> f64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
fn cross(a: [f64; 3], b: [f64; 3]) -> [f64; 3] {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}
fn len2(a: [f64; 3]) -> f64 {
    dot(a, a)
}

/// A pose: the pivot in s-units and the orientation.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Pose {
    pub pos: Exact,
    pub q: Quat,
}

/// The box at a pose, rebased on the environment's centre (mm, `f64`).
struct BoxF {
    c: [f64; 3],
    a: [[f64; 3]; 3],
    h: [f64; 3],
    /// The pivot's integer AABB corner bounds (mm), for the exact far test.
    lo: [i128; 3],
    hi: [i128; 3],
}
fn box_at(env: &Env, hull: &HullBox, pose: &Pose) -> BoxF {
    let m: Mat = pose.q.matrix();
    let one = (1u64 << 30) as f64;
    let a: [[f64; 3]; 3] = std::array::from_fn(|k| std::array::from_fn(|r| m.0[r][k] as f64 / one));
    let rel: [i128; 3] = std::array::from_fn(|k| pose.pos[k] - i128::from(env.centre[k]) * PER_MM);
    let pivot: [f64; 3] = rel.map(|v| v as f64 / PER_MM as f64);
    let hc = hull.centre.map(|v| v as f64);
    let c = std::array::from_fn(|r| pivot[r] + a[0][r] * hc[0] + a[1][r] * hc[1] + a[2][r] * hc[2]);
    let floor = |v: i128| v.div_euclid(PER_MM);
    let reach = i128::from(hull.reach);
    BoxF {
        c,
        a,
        h: hull.half.map(|v| v as f64),
        lo: std::array::from_fn(|k| floor(pose.pos[k]) - reach),
        hi: std::array::from_fn(|k| floor(pose.pos[k]) + 1 + reach),
    }
}

/// The largest per-axis gap between two integer AABBs (exact, a lower bound on the distance).
fn aabb_gap(alo: [i128; 3], ahi: [i128; 3], blo: [i128; 3], bhi: [i128; 3]) -> i128 {
    (0..3).map(|k| (blo[k] - ahi[k]).max(alo[k] - bhi[k]).max(0)).max().unwrap()
}

/// One candidate axis's separation of the (possibly inflated) box from a triangle, oriented: positive when separating.
/// `u` is unnormalised; the result is in mm. The orientation chosen is the one with the larger separation; it is
/// returned (as ±1) so a certificate can hold it fixed.
fn separation(u: [f64; 3], b: &BoxF, t: &[[f64; 3]; 3], grow: f64, sign: Option<f64>) -> (f64, f64) {
    let len = libm::sqrt(len2(u));
    let tp = [dot(u, t[0]), dot(u, t[1]), dot(u, t[2])];
    let (tmin, tmax) = (tp[0].min(tp[1]).min(tp[2]), tp[0].max(tp[1]).max(tp[2]));
    let r: f64 = (0..3).map(|k| (b.h[k] + grow) * libm::fabs(dot(u, b.a[k]))).sum();
    let c = dot(u, b.c);
    let plus = (tmin - (c + r)) / len; // box below the triangle along +u
    let minus = ((c - r) - tmax) / len; // box above it
    match sign {
        Some(s) if s > 0.0 => (plus, s),
        Some(s) => (minus, s),
        None if plus >= minus => (plus, 1.0),
        None => (minus, -1.0),
    }
}

/// The 13 candidate axes (triangle normal, three box faces, nine edge crosses). An exactly zero cross (parallel edges)
/// is no candidate: the face normals cover that pair. A nonzero near-parallel cross is skipped, and reported, because
/// its direction is ill-conditioned. Returns the axes and whether any was skipped.
fn axes(b: &BoxF, t: &[[f64; 3]; 3], n: [f64; 3]) -> (Vec<[f64; 3]>, bool) {
    let mut out = vec![n, b.a[0], b.a[1], b.a[2]];
    let mut skipped = false;
    let e = [
        [t[1][0] - t[0][0], t[1][1] - t[0][1], t[1][2] - t[0][2]],
        [t[2][0] - t[1][0], t[2][1] - t[1][1], t[2][2] - t[1][2]],
        [t[0][0] - t[2][0], t[0][1] - t[2][1], t[0][2] - t[2][2]],
    ];
    for ek in e {
        for ak in b.a {
            let u = cross(ek, ak);
            if u == [0.0; 3] {
                continue;
            }
            if len2(u) <= len2(ek) * len2(ak) * (2f64).powi(-40) {
                skipped = true;
            } else {
                out.push(u);
            }
        }
    }
    (out, skipped)
}

fn tri_f(env: &Env, t: &Tri) -> ([[f64; 3]; 3], [f64; 3]) {
    let p = t.p.map(|v| std::array::from_fn(|k| (v[k] - env.centre[k]) as f64));
    (p, t.n.map(|v| v as f64))
}

/// The canonical gap lower bound of the box at a pose to a triangle (mm), and whether an axis was skipped. Above
/// `C + Q` the exact AABB bound alone is used; below it, the SAT bound. The same function at the same pose gives the
/// same value, which carries floors across ticks.
fn gap(env: &Env, t: &Tri, b: &BoxF) -> (f64, bool) {
    let tlo = t.lo.map(i128::from);
    let thi = t.hi.map(i128::from);
    let g = aabb_gap(b.lo, b.hi, tlo.map(|v| v), thi.map(|v| v)) as f64;
    // The AABB bound is relative to the absolute pivot; rebase is irrelevant for a difference.
    if g > C + Q {
        return (g, false);
    }
    sat(env, t, b, 0.0).map_or((g, true), |(s, skipped)| (s.max(g), skipped))
}

/// The SAT lower bound (mm) with the box grown by `grow`, and whether a cross was skipped.
fn sat(env: &Env, t: &Tri, b: &BoxF, grow: f64) -> Option<(f64, bool)> {
    let (tp, n) = tri_f(env, t);
    let (ax, skipped) = axes(b, &tp, n);
    let best = ax.iter().map(|&u| separation(u, b, &tp, grow, None).0).fold(f64::NEG_INFINITY, f64::max);
    Some((best, skipped))
}

/// The certified side of a triangle at a pose: +1, −1, or 0 (uncertain or out of range).
fn side(t: &Tri, hull: &HullBox, pose: &Pose) -> i32 {
    // The centre within 0.5 s-unit per component: the pivot plus round(M(q) c ÷ q·q), in s-units.
    let m = pose.q.numerators();
    let n2 = pose.q.norm2();
    let cs = hull.centre.map(|v| i128::from(v) * PER_MM);
    let mut centre = [0i128; 3];
    for r in 0..3 {
        let Some(num) = (0..3).try_fold(0i128, |acc, k| acc.checked_add(m[r][k].checked_mul(cs[k])?)) else {
            return 0;
        };
        let Some(c) = pose.pos[r].checked_add(crate::flight::num::div_half_away(num, n2)) else {
            return 0;
        };
        centre[r] = c;
    }
    let mut s = 0i128;
    for k in 0..3 {
        let Some(d) = centre[k].checked_sub(i128::from(t.p[0][k]) * PER_MM) else { return 0 };
        let Some(term) = t.n[k].checked_mul(d) else { return 0 };
        let Some(next) = s.checked_add(term) else { return 0 };
        s = next;
    }
    let err: i128 = t.n.iter().map(|v| v.unsigned_abs() as i128).sum::<i128>() / 2 + 1;
    if s > err {
        1
    } else if s < -err {
        -1
    } else {
        0
    }
}

/// The box's computed separation from a triangle's plane along `σ n` (mm).
fn plane_sep(env: &Env, t: &Tri, b: &BoxF, sigma: f64) -> f64 {
    let (tp, n) = tri_f(env, t);
    let u = n.map(|v| v * sigma);
    let len = libm::sqrt(len2(u));
    let r: f64 = (0..3).map(|k| b.h[k] * libm::fabs(dot(u, b.a[k]))).sum();
    (dot(u, b.c) - r - dot(u, tp[0])) / len
}

/// The response normal at a stop pose (ppm): the candidate axis with the largest separation of the box from the
/// triangle there, oriented from the triangle toward the box. On a face that is its plane normal; at an edge or a vertex
/// it is the direction of the contact. `None` when nothing separates (the pose then has no clear direction).
fn contact_normal(env: &Env, t: &Tri, b: &BoxF) -> Option<[i64; 3]> {
    let (tp, n) = tri_f(env, t);
    let (ax, _) = axes(b, &tp, n);
    let mut best: Option<(f64, [f64; 3])> = None;
    for u in ax {
        let (s, sign) = separation(u, b, &tp, 0.0, None);
        if s > 0.0 && best.is_none_or(|(bs, _)| s > bs) {
            best = Some((s, u.map(|x| -x * sign)));
        }
    }
    let (_, u) = best?;
    let len = libm::sqrt(len2(u));
    Some(u.map(|v| libm::round(v / len * 1e6) as i64))
}

/// A unit normal quantized to ppm (i64), oriented by `sigma`.
fn ppm(n: [i128; 3], sigma: i32) -> [i64; 3] {
    let f = n.map(|v| v as f64);
    let len = libm::sqrt(len2(f));
    f.map(|v| libm::round(v / len * 1e6) as i64 * i64::from(sigma))
}

/// Project `v` against each normal in order (corrections rounded away from zero in the normal's direction), then check
/// all; `None` when a constraint still fails or a component leaves `i64`.
fn project(v: [i128; 3], normals: &[[i64; 3]]) -> Option<[i128; 3]> {
    let mut v = v;
    for n in normals {
        let n128 = n.map(i128::from);
        let vn: i128 = (0..3).map(|k| v[k] * n128[k]).sum();
        if vn >= 0 {
            continue;
        }
        let nn: i128 = n128.iter().map(|x| x * x).sum();
        for k in 0..3 {
            // correction_k = −n_k (v·n) ÷ (n·n), rounded away from zero toward sign(n_k).
            let num = -n128[k] * vn;
            let q = num / nn;
            let r = num % nn;
            v[k] += if r != 0 && (num > 0) { q + 1 } else if r != 0 { q - 1 } else { q };
        }
    }
    let ok = normals.iter().all(|n| (0..3).map(|k| v[k] * i128::from(n[k])).sum::<i128>() >= 0);
    let fits = v.iter().all(|&x| i64::try_from(x).is_ok());
    (ok && fits).then_some(v)
}

/// The tick's state around contact.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Motion {
    pub start: Pose,
    pub end: Pose,
    pub vel: [i64; 3],
    /// Body rates, w-units.
    pub ang: [i64; 3],
}

/// What stage 5 decided.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Outcome {
    /// The integrated end stands.
    Free,
    /// A changed end: pose, velocity and angular velocity.
    Changed { pose: Pose, vel: [i64; 3], ang: [i64; 3] },
}

enum Class {
    Clear { floor: f64 },
    /// Intersecting (confirmed or shallow) with its certified side.
    Intersect { sigma: i32 },
    Hold,
}

/// Further passes after a block (collide and slide).
const SLIDES: usize = 2;

/// Stage 5 for one ship (WP-F4 §6): a pass of conservative advancement and, after a block, up to two further passes
/// from the committed stop pose with the rest of the displacement projected along the blocking plane (no turn). Each
/// pass has its own classes and commit check, so each starts from a pose that met the previous pass's floors.
pub fn contact(env: &Env, hull: &HullBox, m: Motion) -> Outcome {
    if env.tris.is_empty() {
        return Outcome::Free;
    }
    let (mut out, mut slide) = pass(env, hull, m);
    for _ in 0..SLIDES {
        let (Outcome::Changed { pose, vel, .. }, Some((remaining, normals))) = (out, slide) else {
            break;
        };
        let Some(rest) = project(remaining, &normals) else { break };
        if rest == [0; 3] {
            break;
        }
        let Some(end) = (0..3).try_fold([0i128; 3], |mut acc, k| {
            acc[k] = pose.pos[k].checked_add(rest[k])?;
            Some(acc)
        }) else {
            break;
        };
        if !position::in_range(end) {
            break;
        }
        let next = Motion {
            start: pose,
            end: Pose { pos: end, q: pose.q },
            vel,
            ang: [0; 3],
        };
        let (o, s) = pass(env, hull, next);
        out = match o {
            Outcome::Free => Outcome::Changed { pose: next.end, vel, ang: [0; 3] },
            changed => changed,
        };
        slide = s;
    }
    out
}

/// What a block leaves for a slide: the displacement not yet travelled, and the normals to project it against.
type Slide = Option<([i128; 3], Vec<[i64; 3]>)>;

/// One pass of conservative advancement (WP-F4 §6).
fn pass(env: &Env, hull: &HullBox, m: Motion) -> (Outcome, Slide) {
    let hold = || (Outcome::Changed { pose: m.start, vel: [0; 3], ang: [0; 3] }, None);
    let elo = env.lo.map(i128::from);
    let ehi = env.hi.map(i128::from);
    let b0 = box_at(env, hull, &m.start);
    let far0 = aabb_gap(b0.lo, b0.hi, elo, ehi);
    // Classes at the tick's start.
    let mut classes: Vec<Class> = Vec::with_capacity(env.tris.len());
    let mut intersect = Vec::new();
    for t in &env.tris {
        if far0 > FAR {
            classes.push(Class::Clear { floor: C + Q });
            continue;
        }
        let (g, skipped) = gap(env, t, &b0);
        let class = if g > 0.0 {
            Class::Clear { floor: (C + Q).min(g) }
        } else {
            let sigma = side(t, hull, &m.start);
            let (tp, n) = tri_f(env, t);
            let confirmed = !skipped && {
                let (ax, _) = axes(&b0, &tp, n);
                ax.iter().all(|&u| separation(u, &b0, &tp, 0.0, None).0 < -Q)
            };
            let shallow = sigma != 0 && plane_sep(env, t, &b0, f64::from(sigma)) >= -Q;
            if sigma != 0 && (confirmed || shallow) { Class::Intersect { sigma } } else { Class::Hold }
        };
        if matches!(class, Class::Hold) {
            return hold();
        }
        if let Class::Intersect { sigma } = class {
            intersect.push((t, sigma));
        }
        classes.push(class);
    }

    // The motion: a pure, projected translation when intersecting; otherwise the tick's own.
    let mut end = m.end;
    let mut ang = m.ang;
    let mut vel = m.vel.map(i128::from);
    let o_normals: Vec<[i64; 3]> = intersect.iter().map(|(t, s)| ppm(t.n, *s)).collect();
    if !intersect.is_empty() {
        ang = [0; 3];
        end.q = m.start.q;
        let d: [i128; 3] = std::array::from_fn(|k| end.pos[k] - m.start.pos[k]);
        let Some(dp) = project(d, &o_normals) else { return hold() };
        end.pos = std::array::from_fn(|k| m.start.pos[k] + dp[k]);
        match project(vel, &o_normals) {
            Some(v) => vel = v,
            None => vel = [0; 3],
        }
    }
    let d: [i128; 3] = std::array::from_fn(|k| end.pos[k] - m.start.pos[k]);

    // Samples.
    let r = hull.reach as f64;
    let w = ang.map(|v| v as f64);
    let wmag = libm::sqrt(len2(w));
    let theta = wmag * RAD_PER_W_TICK;
    let dmm = libm::sqrt(d.iter().map(|&v| (v as f64) * (v as f64)).sum::<f64>()) / PER_MM as f64;
    let mm = libm::ceil(dmm) + libm::ceil(r * theta) + 1.0;
    let n_pos = libm::ceil(mm / S);
    let n_rot = libm::ceil(theta * libm::sqrt(r / (8.0 * EPS_MAX)));
    let n = n_pos.max(n_rot).clamp(1.0, f64::from(N_MAX)) as u32;
    let step = libm::ceil(mm / f64::from(n));
    // The world turn axis k = R(q₀) ω̂.
    let k_axis: [f64; 3] = if wmag > 0.0 {
        let a0 = b0.a;
        std::array::from_fn(|i| (a0[0][i] * w[0] + a0[1][i] * w[1] + a0[2][i] * w[2]) / wmag)
    } else {
        [0.0; 3]
    };
    let curv = r * theta * theta / (8.0 * f64::from(n) * f64::from(n));
    let pose_at = |i: u32| -> Pose {
        if i == 0 {
            return m.start;
        }
        if i == n {
            return end;
        }
        let pos = std::array::from_fn(|k| m.start.pos[k] + d[k] * i128::from(i) / i128::from(n));
        let q = if ang == [0; 3] { m.start.q } else { m.start.q.integrate_fraction(ang, f64::from(i) / f64::from(n)) };
        Pose { pos, q }
    };

    // Intervals.
    let mut prev = b0;
    let mut blocked: Option<(u32, usize)> = None;
    'intervals: for i in 1..=n {
        let pose = pose_at(i);
        let cur = box_at(env, hull, &pose);
        let far_prev = aabb_gap(prev.lo, prev.hi, elo, ehi);
        let far_cur = aabb_gap(cur.lo, cur.hi, elo, ehi);
        for (ti, t) in env.tris.iter().enumerate() {
            let Class::Clear { floor } = classes[ti] else { continue };
            // (a) from the interval's start: a lower bound minus the interval's motion.
            let start_gap = if far_prev > FAR { far_prev as f64 } else { lower(env, t, &prev, step + floor) };
            if start_gap - step >= floor {
                continue;
            }
            // (b) a fixed oriented axis from the interval's start, both ends near.
            if far_prev <= FAR && far_cur <= FAR && certified(env, t, &prev, &cur, floor, k_axis, curv) {
                continue;
            }
            blocked = Some((i, ti));
            break 'intervals;
        }
        prev = cur;
    }

    let mut slide: Slide = None;
    let (pose, mut vel_out, ang_out) = match blocked {
        None => (end, vel, ang),
        Some((i, ti)) => {
            let pose = pose_at(i - 1);
            let mut normals = o_normals.clone();
            if let Some(n) = contact_normal(env, &env.tris[ti], &box_at(env, hull, &pose)) {
                normals.insert(0, n);
                let remaining = std::array::from_fn(|k| end.pos[k] - pose.pos[k]);
                slide = Some((remaining, normals.clone()));
            }
            let v = project(vel, &normals).unwrap_or([0; 3]);
            (pose, v, [0; 3])
        }
    };

    // The commit check: recompute every clear triangle's gap at the committed pose, and the exact displacement against
    // each intersected plane.
    let bc = box_at(env, hull, &pose);
    let far_c = aabb_gap(bc.lo, bc.hi, elo, ehi);
    let committed: [i128; 3] = std::array::from_fn(|k| pose.pos[k] - m.start.pos[k]);
    let mut ok = true;
    for (ti, t) in env.tris.iter().enumerate() {
        match classes[ti] {
            Class::Clear { floor } => {
                let g = if far_c > FAR { far_c as f64 } else { gap(env, t, &bc).0 };
                if g < floor {
                    ok = false;
                    break;
                }
            }
            Class::Intersect { sigma } => {
                let s = (0..3).try_fold(0i128, |acc, k| {
                    acc.checked_add(committed[k].checked_mul(t.n[k].checked_mul(i128::from(sigma))?)?)
                });
                if s.is_none_or(|s| s < 0) {
                    ok = false;
                    break;
                }
            }
            Class::Hold => unreachable!(),
        }
    }
    if !ok {
        return hold();
    }
    if blocked.is_none() && intersect.is_empty() {
        return (Outcome::Free, None);
    }
    for v in &mut vel_out {
        if i64::try_from(*v).is_err() {
            vel_out = [0; 3];
            break;
        }
    }
    (
        Outcome::Changed {
            pose,
            vel: vel_out.map(|v| v as i64),
            ang: ang_out,
        },
        slide,
    )
}

/// A lower bound on the distance (mm) from the box to a triangle for rule (a): the exact AABB bound, refined by SAT
/// when the AABB bound alone does not reach `need`.
fn lower(env: &Env, t: &Tri, b: &BoxF, need: f64) -> f64 {
    let g = aabb_gap(b.lo, b.hi, t.lo.map(i128::from), t.hi.map(i128::from)) as f64;
    if g >= need {
        return g;
    }
    sat(env, t, b, 0.0).map_or(g, |(s, _)| s.max(g))
}

/// Rule (b): some candidate axis at the interval's start, held fixed and oriented, separates at both ends by at least
/// the floor plus the curvature charge `ε = R θ² |u × k| ÷ (8 n²)` (rounded up to 10⁻³ mm).
fn certified(env: &Env, t: &Tri, a: &BoxF, b: &BoxF, floor: f64, k: [f64; 3], curv: f64) -> bool {
    let (tp, n) = tri_f(env, t);
    let (ax, _) = axes(a, &tp, n);
    ax.iter().any(|&u| {
        let (s0, sign) = separation(u, a, &tp, 0.0, None);
        if s0 <= 0.0 {
            return false;
        }
        let (s1, _) = separation(u, b, &tp, 0.0, Some(sign));
        let ul = libm::sqrt(len2(u));
        let uk = libm::sqrt(len2(cross(u, k))) / ul;
        let eps = libm::ceil(curv * uk * 1000.0) / 1000.0;
        s0.min(s1) - eps >= floor
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_projection_that_leaves_i64_falls_back() {
        // Review r5: normal (0.8, 0.6, 0), velocity near (−i64::MAX, i64::MAX, 0).
        let n = [800_000i64, 600_000, 0];
        let v = [-i128::from(i64::MAX), i128::from(i64::MAX), 0];
        assert_eq!(project(v, &[n]), None);
        // A representable oblique projection ends with v·n ≥ 0 and moves each component by at most one unit extra.
        let v = [-7i128, 3, -11];
        let n = [577_350i64, -577_350, 577_350];
        let p = project(v, &[n]).unwrap();
        let dot: i128 = (0..3).map(|k| p[k] * i128::from(n[k])).sum();
        assert!(dot >= 0, "{p:?}");
        let exact: [f64; 3] = {
            let vn: f64 = (0..3).map(|k| v[k] as f64 * n[k] as f64).sum();
            let nn: f64 = n.iter().map(|&x| (x as f64) * (x as f64)).sum();
            std::array::from_fn(|k| v[k] as f64 - n[k] as f64 * vn / nn)
        };
        for k in 0..3 {
            assert!((p[k] as f64 - exact[k]).abs() < 1.0 + 1e-9, "{p:?} vs {exact:?}");
        }
    }

    #[test]
    fn parallel_crosses_are_dropped_and_near_parallel_ones_reported() {
        let hull = HullBox { centre: [0; 3], half: [10, 10, 10], reach: 18 };
        let env = Env::default();
        let b = box_at(&env, &hull, &Pose { pos: [0; 3], q: Quat::IDENTITY });
        // An axis-aligned triangle: its edge crosses with the box axes are exactly zero or regular.
        let t = [[0.0, 0.0, 0.0], [100.0, 0.0, 0.0], [0.0, 100.0, 0.0]];
        let (_, skipped) = axes(&b, &t, [0.0, 0.0, 1.0]);
        assert!(!skipped);
        // A sliver edge nearly parallel to the box's X axis.
        let t = [[0.0, 0.0, 0.0], [1e9, 1e-3, 0.0], [0.0, 100.0, 1.0]];
        let (_, skipped) = axes(&b, &t, [0.0, 0.0, 1.0]);
        assert!(skipped);
    }

    #[test]
    fn the_side_of_a_far_triangle_does_not_overflow() {
        let hull = HullBox { centre: [0; 3], half: [10, 10, 10], reach: 18 };
        let l = (1i64 << 32) - 1;
        let p = [[i64::from(i32::MIN) + l, i64::from(i32::MIN), i64::from(i32::MIN)], [i64::from(i32::MIN), i64::from(i32::MIN) + l - 1, i64::from(i32::MIN)], [i64::from(i32::MIN), i64::from(i32::MIN), i64::from(i32::MIN) + l - 2]];
        let n = cross_i(sub3(p[1], p[0]), sub3(p[2], p[0]));
        let t = Tri { object: 0, index: 0, p, n, lo: [i64::from(i32::MIN); 3], hi: [i64::from(i32::MAX); 3] };
        let pose = Pose { pos: [(1i128 << 62) * PER_MM, 0, 0], q: Quat::IDENTITY };
        assert_eq!(side(&t, &hull, &pose), 0);
    }
}

/// Review witnesses through `contact` directly (WP-F4 §6, reviews r4–r6 and the PR 2 code review).
#[cfg(test)]
mod witnesses {
    use super::*;
    use uc_pack::Object;

    fn tri_pack(tris: Vec<[[i32; 3]; 3]>) -> Pack {
        Pack {
            frame: "e".into(),
            objects: vec![Object { id: "t".into(), layer: Layer::Deck, triangles: tris, aperture: None, open_triangles: None }],
            apertures: vec![],
            poses: vec![],
            supports: vec![],
        }
    }
    fn hull(half: [i64; 3]) -> HullBox {
        let n = libm::sqrt(half.iter().map(|&h| (h * h) as f64).sum());
        HullBox { centre: [0; 3], half, reach: libm::ceil(n) as i64 + 1 }
    }
    const MM: i128 = PER_MM;
    fn mm(v: f64) -> i128 {
        (v * MM as f64) as i128
    }

    /// Review r5's corrected yaw fixture: rule (b) passes on the start's X axis, but the fresh gap at the end falls
    /// below the 3 mm floor, so the ship keeps its start pose with zero velocities.
    #[test]
    fn the_commit_check_falls_back_when_the_fresh_gap_falls_below_the_floor() {
        let env = Env::of(&tri_pack(vec![[[4, 2, 0], [16, 14, 0], [40, -10, 0]]]));
        let h = hull([1, 1, 1]);
        let ang = [0, 0, -(0.1f64.to_degrees() * 1e6 * 3600.0) as i64];
        let start = Pose { pos: [mm(-0.1), 0, 0], q: Quat::IDENTITY };
        let end = Pose { pos: [mm(-0.2), 0, 0], q: Quat::IDENTITY.integrate(ang) };
        let out = contact(&env, &h, Motion { start, end, vel: [-6_000, 0, 0], ang });
        assert_eq!(out, Outcome::Changed { pose: start, vel: [0; 3], ang: [0; 3] });
    }

    /// Review r5's exit: a box confirmed in a large plane leaves it through shallow to clear, never holding.
    #[test]
    fn an_exit_passes_through_shallow_to_clear_without_holding() {
        let env = Env::of(&tri_pack(vec![[[0, -100_000, -100_000], [0, 100_000, -100_000], [0, 0, 100_000]]]));
        let h = hull([10, 10, 10]);
        for (from, to) in [(1.0, 10.0), (10.0, 11.0), (11.0, 12.0)] {
            let start = Pose { pos: [mm(from), 0, 0], q: Quat::IDENTITY };
            let end = Pose { pos: [mm(to), 0, 0], q: Quat::IDENTITY };
            let out = contact(&env, &h, Motion { start, end, vel: [60_000, 0, 0], ang: [0; 3] });
            let pos = match out {
                Outcome::Free => end.pos,
                Outcome::Changed { pose, .. } => pose.pos,
            };
            assert_eq!(pos, end.pos, "{from} → {to}: {out:?}");
        }
    }

    /// A crossing in one tick from a gap beyond 2⁴¹ mm travels nearly all the way (the exact far bound) and stops
    /// short of the wall (the narrow phase).
    #[test]
    fn a_crossing_from_far_away_is_stopped() {
        let env = Env::of(&tri_pack(vec![[[1000, -100_000, -100_000], [1000, 100_000, -100_000], [1000, 0, 100_000]]]));
        let h = hull([10, 10, 10]);
        // The box's near face starts 2⁴¹ + 1,000 mm beyond the wall.
        let from = (1i128 << 41) + 2_010;
        let start = Pose { pos: [from * MM, 0, 0], q: Quat::IDENTITY };
        let end = Pose { pos: [0, 0, 0], q: Quat::IDENTITY };
        let out = contact(&env, &h, Motion { start, end, vel: [i64::MIN / 2, 0, 0], ang: [0; 3] });
        let Outcome::Changed { pose, vel, .. } = out else { panic!("{out:?}") };
        let left = pose.pos[0] as f64 / MM as f64 - 10.0;
        assert!(left >= 1000.0 + C, "the box reached x {left}");
        // Samples are 1/256 of the way apart: it stops within a few of them of the wall.
        assert!(left <= 1000.0 + from as f64 / 64.0, "it stopped at x {left}, too early");
        assert!(vel[0] >= 0);
    }

    /// Review r6's witness: the box's exact lowest X is one s-unit through the plane x = 0 while its computed gap is
    /// positive, so the triangle is clear with a floor f_T within Q. The committed pose keeps the signed bound f_T − Q.
    #[test]
    fn a_start_within_q_keeps_its_signed_bound() {
        let env = Env::of(&tri_pack(vec![[[0, -8192, 0], [0, 8192, 0], [0, 0, 8192]]]));
        let h = hull([1, 13_005, 1]);
        let q = Quat([0, 0, 2 * 297_802_400, 3 * 297_802_400]);
        let start = Pose { pos: [mm(12_005.0) - 1, 0, mm(-1.0) - 1], q };
        // The exact lowest X, in s-units × q·q: the X half-width is (5 × 1 + 12 × 13,005) ÷ 13 = 12,005 mm.
        let m = q.numerators();
        let n2 = q.norm2() as i128;
        let half: i128 = (0..3).map(|k| (m[0][k] as i128).abs() * i128::from(h.half[k])).sum::<i128>() * MM;
        let low = |p: &Pose| p.pos[0] * n2 - half;
        assert_eq!(low(&start), -n2, "one s-unit through the plane");
        let f_t = (C + Q).min(gap(&env, &env.tris[0], &box_at(&env, &h, &start)).0);
        assert!(f_t > 0.0 && f_t <= Q, "a clear start within Q (f_T = {f_t})");
        // Along the plane (Z, into the triangle's span): the whole motion commits, keeping the one-s-unit overlap.
        let end = Pose { pos: [start.pos[0], 0, 0], q };
        assert_eq!(contact(&env, &h, Motion { start, end, vel: [0, 0, 60_000], ang: [0; 3] }), Outcome::Free);
        let low_mm = low(&end) as f64 / n2 as f64 / MM as f64;
        assert!(low_mm >= f_t - Q, "overlap {} mm beyond f_T − Q", -low_mm);
        // Into the plane by 5 mm: stopped, the committed pose within the same bound.
        let into = Pose { pos: [start.pos[0] - mm(5.0), 0, 0], q };
        let out = contact(&env, &h, Motion { start, end: into, vel: [-300_000, 0, 0], ang: [0; 3] });
        let Outcome::Changed { pose, .. } = out else { panic!("{out:?}") };
        let low_mm = low(&pose) as f64 / n2 as f64 / MM as f64;
        assert!(low_mm >= f_t - Q, "overlap {} mm beyond f_T − Q", -low_mm);
        assert!(pose.pos[0] > into.pos[0], "the motion into the plane is stopped");
    }

    /// A confirmed corner: a box in a floor and a sloped ceiling whose oriented normals make an obtuse angle. Moving into
    /// the wedge, the ceiling's projection restores a downward component the floor's removed, so the ordered
    /// projection fails its check and the ship keeps its start pose with zero velocities. Along the crease it moves.
    #[test]
    fn an_ordered_projection_that_restores_an_inward_component_falls_back() {
        let floor = [[-100_000, -100_000, -5], [100_000, -100_000, -5], [0, 100_000, -5]];
        // The plane x + z = 5.
        let ceiling = [[-100_000, -100_000, 100_005], [-100_000, 100_000, 100_005], [100_005, 0, -100_000]];
        let env = Env::of(&tri_pack(vec![floor, ceiling]));
        let h = hull([10, 10, 10]);
        let start = Pose { pos: [0; 3], q: Quat::IDENTITY };
        let along = Pose { pos: [0, mm(50.0), 0], q: Quat::IDENTITY };
        let out = contact(&env, &h, Motion { start, end: along, vel: [0, 3_000_000, 0], ang: [0; 3] });
        assert!(matches!(out, Outcome::Changed { pose, .. } if pose == along), "{out:?}");
        let into = Pose { pos: [mm(50.0), 0, 0], q: Quat::IDENTITY };
        let out = contact(&env, &h, Motion { start, end: into, vel: [3_000_000, 0, 0], ang: [0; 3] });
        assert_eq!(out, Outcome::Changed { pose: start, vel: [0; 3], ang: [0; 3] });
    }

    /// Review r4's partial-commit witness: a box confirmed in the plane 3x + 2y = −13 moves exactly along it,
    /// d = k (2, −3, 0), toward a clear wall that blocks it at its second interval of eleven. The stop pose p₀ + d ÷ 11
    /// truncates each component toward p₀: for k ≡ 0 (mod 11) that is exact and commits; for k ≡ 10 (mod 11) it turns
    /// the tangent displacement inward, and the commit check falls back to the start pose.
    #[test]
    fn a_partial_commit_truncated_inward_falls_back() {
        let plane = [[-20_003, 29_998, -50_000], [19_997, -30_002, -50_000], [-3, -2, 50_000]];
        // The plane 2x − 3y = 555, about 154 mm ahead.
        let wall = [[-8_721, -5_999, -20_000], [9_279, 6_001, -20_000], [279, 1, 20_000]];
        let env = Env::of(&tri_pack(vec![plane, wall]));
        let h = hull([10, 10, 10]);
        let start = Pose { pos: [0; 3], q: Quat::IDENTITY };
        let run = |k: i128| {
            let end = Pose { pos: [2 * k, -3 * k, 0], q: Quat::IDENTITY };
            pass(&env, &h, Motion { start, end, vel: [0; 3], ang: [0; 3] }).0
        };
        // About 1,000 mm: eleven samples.
        let base = 90_769_000 * 11;
        let Outcome::Changed { pose, .. } = run(base) else { panic!("the wall blocks") };
        assert_eq!(pose.pos, [2 * base / 11, -3 * base / 11, 0], "the aligned block commits its first sample");
        assert_eq!(run(base + 10), Outcome::Changed { pose: start, vel: [0; 3], ang: [0; 3] });
    }

    /// The response normal at an edge (PR 2's implementation change): a box straddling a wall's plane drops onto its top
    /// edge. The vertical separates there, so the velocity into the edge is removed; the wall's plane normal (±X) would
    /// keep it.
    #[test]
    fn an_edge_contact_responds_along_the_contact_direction() {
        let env = Env::of(&tri_pack(vec![[[0, -1_000, 0], [0, 1_000, 0], [0, 0, -2_000]]]));
        let h = hull([10, 10, 10]);
        let start = Pose { pos: [mm(3.0), 0, mm(510.0)], q: Quat::IDENTITY };
        let end = Pose { pos: [mm(3.0), 0, mm(-490.0)], q: Quat::IDENTITY };
        let out = contact(&env, &h, Motion { start, end, vel: [0, 0, -3_600_000_000], ang: [0; 3] });
        let Outcome::Changed { pose, vel, ang } = out else { panic!("{out:?}") };
        assert_eq!((vel, ang), ([0; 3], [0; 3]));
        assert!(pose.pos[2] as f64 / MM as f64 - 10.0 >= C);
        assert!(pose.pos[2] < start.pos[2], "it descends to the edge");
    }
}
