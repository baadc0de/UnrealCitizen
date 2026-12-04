//! WP-F5 §8 PR 1's acceptance runs, shared by the always-on synthetic tests in uc-rules and the archive-gated runs on
//! the real Golem, C2 and Gladius and Lorville's XL pad (`scviewer-core/tests/environment_live.rs`), so both assert
//! the same things: hover within the lattice, every axis-aligned orientation at the arrival radius, a ship flown
//! across a spinning body's grid edge and back, and a pad's return after one rotation. Needs `sim` at the crate root.
#![allow(dead_code)]
use crate::sim::*;
use std::sync::Arc;
use uc_protocol::{PersistId, Tick};
use uc_rules::{
    Code, Content, Create, Incarnation, Kind, Op,
    flight::{Demand, FlightModel, Mode, Quat, envelope::Envelope, num},
    position::Exact,
};

/// A ship to create at rest.
#[derive(Clone, Copy, Debug)]
pub struct Ship {
    pub id: u64,
    /// The vehicle ordinal (the ship asset).
    pub ordinal: u32,
    pub frame: u32,
    pub pos_mm: [i64; 3],
    pub q: [i32; 4],
}
pub fn create_ship(s: &Ship) -> Op {
    Op::Create(Create {
        id: Some(PersistId(s.id)),
        kind: Kind::Ship,
        frame: s.frame,
        content: s.ordinal,
        pos_mm: s.pos_mm,
        vel_mm_s: [0; 3],
        orientation: s.q,
    })
}

/// Every entity created by `ops` holds for `ticks`: frame-local pose, frame and membership bit-identical, velocity
/// exactly zero. Every ship's linear applied fractions are the hold's compensation of its sample's gravity in its body
/// frame, `−g_b ÷ limit` truncated (WP-F4 §4), the limit read from its own flight section. Returns each ship's sample.
pub fn hold<M: FlightModel>(c: Arc<Content>, ships: &[Ship], bodies: &[Op], ticks: u64) -> Vec<[i64; 3]> {
    let mut s = Sim::<M>::on(c.clone());
    let mut ops: Vec<Op> = ships.iter().map(create_ship).collect();
    ops.extend_from_slice(bodies);
    assert!(s.step(&ops).iter().all(|&code| code == Code::Applied));
    let ids: Vec<u64> = s.w.entities().keys().map(|id| id.0).collect();
    let start: Vec<_> = ids.iter().map(|&i| (s.e(i).pos, s.e(i).orientation, s.e(i).frame, s.e(i).membership)).collect();
    let mut samples = vec![];
    let mut expected = vec![];
    for ship in ships {
        let g = s.env(ship.id).gravity;
        assert_ne!(g, [0; 3], "ship {} feels gravity", ship.id);
        let gb = s.e(ship.id).orientation.matrix().rotate_t(g.map(i128::from));
        let p = Envelope::decode(c.flight(ship.ordinal).expect("a flight section")).unwrap();
        expected.push(std::array::from_fn::<i32, 3, _>(|i| num::fraction_ppm(-gb[i], p.limit(0, i, -gb[i]))));
        samples.push(g);
    }
    for _ in 0..ticks {
        s.step(&[]);
        for (k, &id) in ids.iter().enumerate() {
            let e = s.e(id);
            assert_eq!((e.pos, e.orientation, e.frame, e.membership), start[k], "entity {id} at tick {}", s.tick);
            assert_eq!(e.vel, [0; 3], "entity {id} at tick {}", s.tick);
        }
        for (ship, want) in ships.iter().zip(&expected) {
            let applied = s.e(ship.id).ship.as_ref().unwrap().actuation.applied;
            assert_eq!(applied[..3], want[..], "ship {} at tick {}", ship.id, s.tick);
        }
        for &id in &ids {
            spin_trajectory(&c, &s.w, s.e(id).frame, s.e(id).pos, s.tick);
        }
    }
    samples
}

/// The 24 axis-aligned orientations, generated from quarter turns.
pub fn axis_aligned() -> Vec<Quat> {
    let quarter = |a: [f64; 3]| {
        let h = core::f64::consts::FRAC_PI_4;
        Quat::normalise([a[0] * h.sin(), a[1] * h.sin(), a[2] * h.sin(), h.cos()]).unwrap()
    };
    let gens = [quarter([1.0, 0.0, 0.0]), quarter([0.0, 1.0, 0.0]), quarter([0.0, 0.0, 1.0])];
    let mut out = vec![Quat::IDENTITY];
    let mut i = 0;
    while i < out.len() {
        for g in gens {
            let q = g.compose(out[i]);
            if !out.iter().any(|p| p.matrix() == q.matrix()) {
                out.push(q);
            }
        }
        i += 1;
    }
    out
}

/// Ship asset `ordinal` holds in each of the 24 axis-aligned orientations at `pos_mm` in `frame` for `ticks`, with
/// exactly zero velocity and the hold's compensation applied. Returns the sample's gravity.
pub fn every_orientation_holds<M: FlightModel>(c: Arc<Content>, ordinal: u32, frame: u32, pos_mm: [i64; 3], ticks: u64) -> [i64; 3] {
    let qs = axis_aligned();
    assert_eq!(qs.len(), 24);
    let ships: Vec<Ship> =
        qs.iter().enumerate().map(|(i, q)| Ship { id: i as u64 + 1, ordinal, frame, pos_mm, q: q.0 }).collect();
    hold::<M>(c, &ships, &[], ticks)[0]
}

/// The f64 rotation matrix a stored quaternion represents.
pub fn rot(q: Quat) -> [[f64; 3]; 3] {
    let n = q.norm2() as f64;
    q.numerators().map(|r| r.map(|v| v as f64 / n))
}
pub fn mul(a: [[f64; 3]; 3], b: [[f64; 3]; 3]) -> [[f64; 3]; 3] {
    std::array::from_fn(|i| std::array::from_fn(|j| (0..3).map(|k| a[i][k] * b[k][j]).sum()))
}
pub fn apply(m: [[f64; 3]; 3], v: [f64; 3]) -> [f64; 3] {
    std::array::from_fn(|i| (0..3).map(|j| m[i][j] * v[j]).sum())
}
fn transpose(m: [[f64; 3]; 3]) -> [[f64; 3]; 3] {
    std::array::from_fn(|i| std::array::from_fn(|j| m[j][i]))
}

/// One revolution of a body of period `period_ms`, in ticks: `D ÷ gcd(1,000, D)` with `D = 60 P` (WP-F5 §2.1).
pub fn revolution(period_ms: i64) -> u64 {
    let d = 60 * period_ms as u64;
    let (mut a, mut b) = (1_000u64, d);
    while b != 0 {
        (a, b) = (b, a % b);
    }
    d / a
}

/// The star-frame pose of a pad (an entity at `pos` with orientation `q` in `pad_frame`) carried up the frame chain
/// to `star` in the state labelled `label` (a command reframe at tick `label + 1` reads `q(label)`).
pub fn pad_in_star(c: &Arc<Content>, pad_frame: u32, star: u32, pos: Exact, q: [i32; 4], label: u64) -> (Exact, Quat) {
    let mut s = Sim::<uc_rules::Reference>::on(c.clone());
    let create = Op::Create(Create {
        id: Some(PersistId(1)),
        kind: Kind::Body,
        frame: pad_frame,
        content: 0,
        pos_mm: [0; 3],
        vel_mm_s: [0; 3],
        orientation: q,
    });
    assert_eq!(s.now(create), Code::Applied);
    s.place(1, pos, [0; 3]);
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(1), star), Tick(label + 1)).code, Code::Applied);
    (s.e(1).pos, s.e(1).orientation)
}

/// F0's acceptance: the pad returns to its star-frame pose, bit-identical in s-units and orientation, after one
/// revolution of `body`; at a quarter revolution its pose is turned by −90° about the body's own +Z (in the star frame,
/// `R_epoch R_z(−90°) R_epochᵀ`), its position within the chain's bound and its orientation within 10⁻⁷ per matrix
/// entry. Returns the pose at label 0.
pub fn pad_returns(c: &Arc<Content>, pad_frame: u32, body: u32, star: u32, pos: Exact, q: [i32; 4]) -> (Exact, Quat) {
    let b = c.frame(body).expect("the body frame");
    let rule = b.body.expect("a body");
    let p = revolution(rule.period_ms);
    let zero = pad_in_star(c, pad_frame, star, pos, q, 0);
    assert_eq!(pad_in_star(c, pad_frame, star, pos, q, p), zero, "bit-identical after one revolution");
    assert_eq!(pad_in_star(c, pad_frame, star, pos, q, 2 * p), zero);
    assert_eq!(p % 4, 0, "a whole-tick quarter revolution");
    let quarter = pad_in_star(c, pad_frame, star, pos, q, p / 4);
    let e = rot(b.orientation);
    let rz = [[0.0, 1.0, 0.0], [-1.0, 0.0, 0.0], [0.0, 0.0, 1.0]]; // −90° about +Z
    let turn = mul(mul(e, rz), transpose(e));
    let centre = b.translation();
    let (d0, d1): (Exact, Exact) =
        (std::array::from_fn(|i| zero.0[i] - centre[i]), std::array::from_fn(|i| quarter.0[i] - centre[i]));
    if b.orientation == Quat::IDENTITY {
        // Code review r11: with an identity epoch the quarter turn's quaternion has equal z and w words, so its
        // quantised matrix is the exact signed permutation and the centre-relative offset turns exactly: (y, −x, z).
        assert_eq!(d1, [d0[1], -d0[0], d0[2]], "an exact quarter turn");
    } else {
        // A tilted epoch: the Euclidean error against the analytic quarter turn of the tick-0 offset. Both positions
        // carry the same body-frame offset d through the body link: at tick 0 through q_epoch's quantised matrix (F3 §6,
        // 3 · 2⁻³¹ |d| + √3/2), at the quarter through q(P/4)'s (the same, plus its 2⁻²⁸ rad from the analytic spin,
        // §2.4): 14 · 2⁻³¹ |d| + √3, and binary64's own error.
        let want = apply(turn, d0.map(|v| v as f64));
        let norm = d0.iter().map(|&v| (v as f64).powi(2)).sum::<f64>().sqrt();
        let err = (0..3).map(|i| (d1[i] as f64 - want[i]).powi(2)).sum::<f64>().sqrt();
        let bound = 14.0 * 2f64.powi(-31) * norm + 3f64.sqrt() + 1e-15 * norm;
        assert!(err <= bound, "position: |{d1:?} − {want:?}| = {err} > {bound}");
    }
    let (m0, mq) = (rot(zero.1), rot(quarter.1));
    let m_want = mul(turn, m0);
    // The rotation angle between the two (code review r11: one angle, not each matrix entry): from the Frobenius norm,
    // ‖Ra − Rb‖_F = 2√2 sin(φ/2). The poses differ by the last link's composition at each label (row 8, 2⁻²⁹ rad each)
    // and q(P/4)'s 2⁻²⁸ rad from the analytic quarter turn (§2.4): 2⁻²⁷ rad.
    let f = (0..3).flat_map(|i| (0..3).map(move |j| (i, j))).map(|(i, j)| (mq[i][j] - m_want[i][j]).powi(2)).sum::<f64>().sqrt();
    let angle = 2.0 * (f / (2.0 * 2f64.sqrt())).asin();
    assert!(angle <= 2f64.powi(-27) + 1e-12, "orientation: {angle} rad");
    zero
}

fn demand(id: u64, x: i64) -> Op {
    Op::Demand {
        ship: Incarnation { entity: PersistId(id), generation: 1 },
        pilot: 7,
        epoch: 1,
        demand: Demand { linear: [x, 0, 0], angular: [0; 3], mode: Mode::Maximum },
        hold: 1,
    }
}

/// Ship asset `ordinal`, at rest at `start_mm` in the spinning body frame `body` with identity orientation, flies out
/// along its +X at full maximum-mode demand until it is `out_um` from the body's centre in `star` (the body's parent),
/// then back along −X until it enters again. Exactly one exit and one entry; each crossing's velocity, carried at q(k),
/// is within §2.4's bound (about 0.18 mm/s, 11,000 v-units) of the exact rotation and rate applied to the motion of
/// the tick before, which holds its speed. Returns the exit and entry ticks.
pub fn round_trip(c: Arc<Content>, ordinal: u32, body: u32, star: u32, start_mm: [i64; 3], out_um: i64) -> (u64, u64) {
    let b = c.frame(body).expect("the body frame");
    let rule = b.body.expect("a body");
    assert_eq!(b.orientation, Quat::IDENTITY, "the oracle below assumes an identity epoch");
    let centre = b.translation();
    let d = 60.0 * rule.period_ms as f64;
    let omega = 2.0 * core::f64::consts::PI / (rule.period_ms as f64 / 1_000.0); // rad/s, about −Z
    let theta = |t: u64| -2.0 * core::f64::consts::PI * ((1_000 * t) as f64 % d) / d;
    let turn = |t: u64, v: [f64; 3], sign: f64| {
        let (c, s) = (theta(t).cos(), sign * theta(t).sin());
        [c * v[0] - s * v[1], s * v[0] + c * v[1], v[2]]
    };
    let cross = |d: [f64; 3]| [omega * d[1] / 60.0, -omega * d[0] / 60.0, 0.0];
    let bound = 11_000.0;
    let mut s = Sim::<uc_rules::Reference>::on(c);
    s.step(&[create_ship(&Ship { id: 1, ordinal, frame: body, pos_mm: start_mm, q: [0; 4] })]);
    s.step(&[Op::Pilot { ship: Incarnation { entity: PersistId(1), generation: 1 }, actor: 7, epoch: 1 }]);
    let mut crossings = vec![];
    let (mut prev, mut before) = (s.e(1).clone(), s.e(1).clone());
    loop {
        s.step(&[demand(1, 1_000_000)]);
        let e = s.e(1).clone();
        if e.membership != prev.membership {
            crossings.push(s.tick);
            assert_eq!((e.frame, e.membership), (star, 2), "an exit to the parent");
            assert_eq!(prev.vel, before.vel, "holding its speed");
            let p: [f64; 3] = std::array::from_fn(|i| (prev.pos[i] + i128::from(prev.vel[i])) as f64);
            let (u, x) = (turn(s.tick, prev.vel.map(|v| v as f64), 1.0), cross(turn(s.tick, p, 1.0)));
            // The Euclidean norm of the error against §2.4's bound (code review r9), not each component on its own.
            let want: [f64; 3] = std::array::from_fn(|i| u[i] + x[i]);
            let err = (0..3).map(|i| (e.vel[i] as f64 - want[i]).powi(2)).sum::<f64>().sqrt();
            assert!(err <= bound, "exit: |{:?} − {want:?}| = {err}", e.vel);
        }
        if e.frame == star {
            let r: f64 = (0..3).map(|i| ((e.pos[i] - centre[i]) as f64).powi(2)).sum::<f64>().sqrt();
            if r > 3_600.0 * out_um as f64 {
                break;
            }
        }
        (before, prev) = (prev, e);
        assert!(s.tick < 400_000, "never left");
    }
    let (mut prev, mut before) = (s.e(1).clone(), s.e(1).clone());
    loop {
        s.step(&[demand(1, -1_000_000)]);
        let e = s.e(1).clone();
        if e.membership != prev.membership {
            crossings.push(s.tick);
            assert_eq!((e.frame, e.membership), (body, 3), "an entry");
            assert_eq!(prev.vel, before.vel, "holding its speed");
            let d: [f64; 3] = std::array::from_fn(|i| (prev.pos[i] + i128::from(prev.vel[i]) - centre[i]) as f64);
            let x = cross(d);
            let rel: [f64; 3] = std::array::from_fn(|i| prev.vel[i] as f64 - x[i]);
            let u = turn(s.tick, rel, -1.0);
            let err = (0..3).map(|i| (e.vel[i] as f64 - u[i]).powi(2)).sum::<f64>().sqrt();
            assert!(err <= bound, "entry: |{:?} − {u:?}| = {err}", e.vel);
            break;
        }
        (before, prev) = (prev, e);
        assert!(s.tick < 800_000, "never returned");
    }
    assert_eq!(crossings.len(), 2);
    (crossings[0], crossings[1])
}

/// A point `height_mm` radially outward from `centre_um` (a body-frame position, µm), in whole mm: above a pivot.
pub fn above(centre_um: [i64; 3], height_mm: i64) -> [i64; 3] {
    let c = centre_um.map(|v| v as f64 / 1_000.0);
    let r = c.iter().map(|v| v * v).sum::<f64>().sqrt();
    c.map(|v| (v * (1.0 + height_mm as f64 / r)).round() as i64)
}

/// The sample at a point above an off-axis pivot is the full body gravity pointing at the centre: every component
/// nonzero, the magnitude `|g₀|` within the direction's rounding (√3 µm/s² in norm), anti-parallel to `pos_mm`.
pub fn assert_radial(g: [i64; 3], pos_mm: [i64; 3], g0: i64) {
    assert!(g.iter().all(|&c| c != 0), "three components: {g:?}");
    let n = g.iter().map(|&c| (c as f64).powi(2)).sum::<f64>().sqrt();
    assert!((n - g0.unsigned_abs() as f64).abs() <= 2.0, "|g| {n} vs {g0}");
    let p = pos_mm.map(|v| v as f64);
    let pn = p.iter().map(|v| v * v).sum::<f64>().sqrt();
    // The Euclidean distance from the anti-parallel vector of the same length (code review r11: one norm, not each
    // component): the direction's rounding, at most |g| ÷ ρ + ½ per component (§3.2), so below √3 here.
    let err = (0..3).map(|i| (g[i] as f64 + n * p[i] / pn).powi(2)).sum::<f64>().sqrt();
    assert!(err <= 3f64.sqrt(), "radial: {g:?} at {pos_mm:?}: {err}");
}

/// The level orientation at a body-frame point: the shortest rotation of body +Z onto the local radial (up), as
/// `UC_CREATE` words. WP-F5 §3.3's hover "at identity orientation" is level in this sense (its +Z limits bear g).
pub fn level(pos_mm: [i64; 3]) -> [i32; 4] {
    let p = pos_mm.map(|v| v as f64);
    let n = p.iter().map(|v| v * v).sum::<f64>().sqrt();
    let up = p.map(|v| v / n);
    let axis = [-up[1], up[0], 0.0]; // +Z × up
    let s = (axis[0] * axis[0] + axis[1] * axis[1]).sqrt();
    let half = up[2].clamp(-1.0, 1.0).acos() / 2.0;
    let k = if s > 0.0 { half.sin() / s } else { 0.0 };
    Quat::normalise([axis[0] * k, axis[1] * k, 0.0, half.cos()]).unwrap().0
}

/// Whether ship asset `ordinal` can bear gravity `g` (parent frame) in orientation `q`: WP-F4 §4's exact test on its
/// SCM box, the same the hold and the capability query use.
pub fn bears(c: &Content, ordinal: u32, q: [i32; 4], g: [i64; 3]) -> bool {
    let p = Envelope::decode(c.flight(ordinal).expect("a flight section")).unwrap();
    let q = Quat::from_raw(q).unwrap();
    uc_rules::flight::rotation::compensation_in_box(q, g, p.accel_pos[0], p.accel_neg[0])
}

/// A lone ship at rest that cannot bear its gravity does not hold: after `ticks` its velocity is not zero.
pub fn does_not_hold<M: FlightModel>(c: Arc<Content>, ship: &Ship, ticks: u64) -> [i64; 3] {
    let mut s = Sim::<M>::on(c);
    assert_eq!(s.step(&[create_ship(ship)]), [Code::Applied]);
    s.run(ticks);
    let v = s.e(ship.id).vel;
    assert_ne!(v, [0; 3], "ship {} cannot bear its gravity, so it moves", ship.id);
    v
}

/// A point `pos` of content frame `frame` at label `tick`, carried by the rules ([`uc_rules::World::carry_position`])
/// through every content frame up to the parent of the outermost spinning body on its chain (for a hangar: city, then
/// the body, into the star frame), against an independent analytic composition in binary64: each spinning link's
/// `R_epoch R_z(−θ)` and each other link's exact rotation of its stored quaternion, with the translations between.
/// Compared relative to that body's centre, the Euclidean error is within the chain bound (code review r5):
/// - a spinning link, `11 · 2⁻³¹ |d| + √3/2` (WP-F5 §2.4: the stored q(t) within 2⁻²⁸ rad of the analytic rotation, then
///   F3 §6's one-link bound for its quantised matrix);
/// - a rotated static link, F3 §6's `3 · 2⁻³¹ |d| + √3/2`; an unrotated one, exact;
/// - an error already made grows by at most the quantised matrix's norm, `1 + 3 · 2⁻³¹`, through each later link;
///
/// with `d` the vector the link rotates, plus binary64's own error (`10⁻¹⁵ |d|` per link). A chain without a spinning
/// body is skipped.
pub fn spin_trajectory<M: FlightModel>(c: &Content, w: &uc_rules::World<M>, frame: u32, pos: Exact, tick: u64) {
    let mut chain = vec![];
    let mut outer = None;
    let mut f = frame;
    while let Some(cf) = c.frame(f) {
        if chain.contains(&f) {
            break;
        }
        chain.push(f);
        if cf.body.is_some_and(|r| r.period_ms != 0) {
            outer = Some(chain.len());
        }
        f = cf.parent;
    }
    let Some(n) = outer else { return };
    let body = c.frame(chain[n - 1]).unwrap();
    let carried = w.carry_position(frame, pos, body.parent, tick).expect("the chain carries the point");
    let centre = body.translation();
    let got: [f64; 3] = std::array::from_fn(|i| (carried[i] - centre[i]) as f64);
    let norm = |v: [f64; 3]| v.iter().map(|x| x * x).sum::<f64>().sqrt();
    let mut want = pos.map(|v| v as f64);
    let (mut bound, mut slack) = (0.0, 0.0);
    for (k, &f) in chain[..n].iter().enumerate() {
        let cf = c.frame(f).unwrap();
        let d = norm(want);
        let r = match cf.body.filter(|r| r.period_ms != 0) {
            Some(rule) => {
                let p = 60 * u128::from(rule.period_ms as u64);
                let theta = -2.0 * core::f64::consts::PI * ((1_000 * u128::from(tick)) % p) as f64 / p as f64;
                let rz = [[theta.cos(), -theta.sin(), 0.0], [theta.sin(), theta.cos(), 0.0], [0.0, 0.0, 1.0]];
                bound = bound * (1.0 + 3.0 * 2f64.powi(-31)) + 11.0 * 2f64.powi(-31) * d + 3f64.sqrt() / 2.0;
                mul(rot(cf.orientation), rz)
            }
            None if cf.orientation == Quat::IDENTITY => rot(cf.orientation),
            None => {
                bound = bound * (1.0 + 3.0 * 2f64.powi(-31)) + 3.0 * 2f64.powi(-31) * d + 3f64.sqrt() / 2.0;
                rot(cf.orientation)
            }
        };
        slack += 1e-15 * d;
        let turned = apply(r, want);
        // The outermost body's own translation is the centre the comparison is relative to.
        let t = if k + 1 == n { [0; 3] } else { cf.translation() };
        want = std::array::from_fn(|i| t[i] as f64 + turned[i]);
    }
    let err = norm(std::array::from_fn(|i| got[i] - want[i]));
    assert!(err <= bound + slack, "frame {frame} tick {tick}: |{got:?} − {want:?}| = {err} > {bound} + {slack}");
}
