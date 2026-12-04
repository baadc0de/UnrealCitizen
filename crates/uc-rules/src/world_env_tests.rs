//! WP-F5 PR 1, the link algebra at unit level (§8 "Link bound", "A body-fixed entity stays fixed"): the full rotating
//! link with legal operands either side of its product threshold, the axial `position::MAX` reframe, the widest offset
//! (a predicate pass, a carry denial), a body link's round-trip and one-way velocity error, and a body-fixed point's
//! star-frame position against the exact rotation.
use super::*;
use crate::content::{ContentFrame, Requirements};
use crate::environment::{BodyRule, link_product_admitted};

const KM: i64 = 1_000_000_000;
const STAR: u32 = 1;
const HURSTON: u32 = 2;
const C_UM: [i64; 3] = [12_850_457_093_000_000, 0, 0];

fn hurston_rule() -> BodyRule {
    BodyRule {
        terrain_radius_um: 1_000 * KM,
        surface_gravity_um_s2: -9_810_000,
        decay_altitude_um: 10 * KM,
        atmosphere_height_um: 80 * KM,
        r1_um: 1_010 * KM,
        r_out_um: 1_080 * KM,
        grid_radius_um: 2_000 * KM,
        period_ms: 8_928_000,
        omega: [0, 0, -2_419_355],
        atmosphere: None,
    }
}
/// A star (content frame 1) and Hurston (2), given directly (`Content::with_frames`).
fn world() -> World {
    let r = hurston_rule();
    let frames = vec![
        ContentFrame { id: STAR, ..ContentFrame::default() },
        ContentFrame {
            id: HURSTON,
            parent: STAR,
            translation_um: C_UM,
            grid: Some(crate::content::GridRule {
                gravity_um_s2: [0; 3],
                inherit: false,
                extent: Extent::Sphere(r.grid_radius()),
                body_gravity_um_s2: Some(r.surface_gravity_um_s2),
            }),
            body: Some(r),
            ..ContentFrame::default()
        },
    ];
    let b = uc_pack::Bundle { sections: vec![] };
    let none = Requirements { ship: vec![], environment: vec![], session: vec![] };
    let c = Arc::new(Content::with_frames(b, [1; 32], &none, frames).unwrap());
    World::<Reference>::new(c, UniverseSeed([4; 32])).unwrap_or_else(|_| unreachable!())
}
fn still(pos: Exact, vel: [i128; 3]) -> Motion {
    Motion { pos, vel, q: Quat::IDENTITY, w: [0; 3] }
}
fn spinning_ship(w: [i64; 3]) -> Link {
    Link::Ship { p: [0; 3], m: Mat::IDENTITY, q: Quat::IDENTITY, v: [0; 3], w }
}

#[test]
fn the_full_link_admits_legal_operands_either_side_of_its_threshold() {
    // Ω = (0, 0, 2⁴⁰) (‖Ω‖ at its bound) with an offset of 2⁵² s-units on X: admitted; 2⁵² + 1: refused.
    let link = spinning_ship([0, 0, 1 << 40]);
    let up = link.up(still([1 << 52, 0, 0], [0; 3])).expect("the product is exactly 2⁹²");
    assert_eq!(up.vel, cross_term([0, 0, 1 << 40], [1 << 52, 0, 0]));
    assert!(up.vel[1] > 0 && bounded(&up));
    assert!(link.up(still([(1 << 52) + 1, 0, 0], [0; 3])).is_none());
    assert!(link.down(still([(1 << 52) + 1, 0, 0], [0; 3])).is_none());
    // A rate beyond 2⁴⁰ is refused before any product.
    assert!(spinning_ship([1 << 40, 1, 0]).up(still([1, 0, 0], [0; 3])).is_none());
    // Every link F4 admitted stays admitted: a diagonal Ω of norm 2⁴⁰ with ‖d‖ = 2⁵² on a diagonal.
    let c = (1i64 << 40) * 7 / 10;
    let diag = spinning_ship([c, c, 0]);
    let d = (1i128 << 52) * 57 / 100;
    assert!(diag.up(still([d, d, d], [0; 3])).is_some());
}

#[test]
fn an_axial_offset_at_the_range_edge_completes_the_reframe() {
    // Ω = (0, 0, 1), an identity orientation and an axial offset of position::MAX: the product passes and the cross
    // term is zero, so the full carry to the parent completes.
    let link = spinning_ship([0, 0, 1]);
    let up = link.up(still([0, 0, position::MAX], [0; 3])).unwrap();
    assert_eq!(up.pos, [0, 0, position::MAX]);
    assert_eq!(up.vel, [0; 3]);
    assert!(bounded(&up));
    // The widest offset passes the predicate alone, but its full carry leaves the range: denied.
    let wide = position::MAX - position::MIN;
    assert!(link_product_admitted(1, wide as u128));
    let owner_at_min = Link::Ship { p: [position::MIN, 0, 0], m: Mat::IDENTITY, q: Quat::IDENTITY, v: [0; 3], w: [0, 0, 1] };
    let down = owner_at_min.down(still([position::MAX, 0, 0], [0; 3]));
    assert!(down.is_none_or(|m| !bounded(&m)), "the transformed position leaves the admitted range");
}

/// `Ω × d` with Hurston's exact rate 2π ÷ P (rad/s), in v-units, for an offset in s-units.
fn exact_cross(d: [f64; 3]) -> [f64; 3] {
    let omega = -2.0 * core::f64::consts::PI / 8_928.0; // rad/s about +Z
    // s-units per second × rad/s = s-units/s; one v-unit is one s-unit per tick, 60 per second.
    [-omega * d[1] / 60.0, omega * d[0] / 60.0, 0.0]
}

#[test]
fn a_body_link_round_trip_stays_within_its_velocity_bound() {
    let w = world();
    for tick in [0u64, 1, 77_777, 133_920, 400_001] {
        let spins = w.spins(tick);
        let link = w.link(HURSTON, &spins).unwrap();
        assert!(matches!(link, Link::Spin { .. }));
        // A point at the grid's edge (2,000 km), moving at 300 m/s, in the body frame.
        let r = 3_600 * 2_000 * KM as i128;
        let p = [r * 3 / 5, r * 4 / 5, 0];
        let v = [11_000_000_000i128, -7_000_000_000, 3_000_000_000];
        let up = link.up(still(p, v)).unwrap();
        // One way against the exact rotation and rate: the quantised matrix, the rounded Ω (relative 6.6 × 10⁻⁸) and
        // the cross constant (below 2⁻²⁴); at 2,000 km Ωr is 1,407.5 m/s: about 0.18 mm/s (10,800 v-units).
        let theta = -2.0 * core::f64::consts::PI * ((1_000 * tick) % 535_680_000) as f64 / 535_680_000.0;
        let (c, s) = (theta.cos(), theta.sin());
        let rot = |x: [f64; 3]| [c * x[0] - s * x[1], s * x[0] + c * x[1], x[2]];
        let d = rot(p.map(|x| x as f64));
        let cross = exact_cross(d);
        let rv = rot(v.map(|x| x as f64));
        // Euclidean norms against the bounds (code review r9), not each component on its own.
        let norm = |v: [f64; 3]| v.iter().map(|c| c * c).sum::<f64>().sqrt();
        let exact: [f64; 3] = std::array::from_fn(|i| rv[i] + cross[i]);
        let err = norm(std::array::from_fn(|i| up.vel[i] as f64 - exact[i]));
        assert!(err <= 11_000.0, "tick {tick}: |{:?} − {exact:?}| = {err}", up.vel);
        // There and back: the rotation's bound twice, and the cross term's rounding twice.
        let back = link.down(up).unwrap();
        let dv = norm(std::array::from_fn(|i| (back.vel[i] - v[i]) as f64));
        let dp = norm(std::array::from_fn(|i| (back.pos[i] - p[i]) as f64));
        assert!(dv <= 64.0, "tick {tick}: {:?} vs {v:?}: {dv}", back.vel);
        // One way 3 · 2⁻³¹ |d| + √3/2 (F3 §6), twice.
        assert!(dp <= 6.0 * 2f64.powi(-31) * norm(p.map(|c| c as f64)) + 3f64.sqrt(), "tick {tick}: {:?}: {dp}", back.pos);
    }
}

#[test]
fn a_body_fixed_point_follows_the_rotation_in_the_star_frame() {
    let w = world();
    let c = position::from_um(C_UM);
    // Lorville's pivot direction, 1,000.866 km out, and the hover test's body entity (1,047 km, mostly along −Y).
    for p in [
        [-752_434_615_701i128 * 3_600, -328_989_165_269 * 3_600, 572_120_273_853 * 3_600],
        position::from_mm([123_456_789, -987_654_321, 345_678_901]),
    ] {
    // Tick 30,489 publishes q = (0, 0, −190972477, 1056622457), where the one-link bound alone is exceeded (code review
    // r4); and every tick of a ten-minute hold.
    assert_eq!(w.content_orientation(HURSTON, 30_489), Some(Quat([0, 0, -190_972_477, 1_056_622_457])));
    let ticks = [0u64, 1, 60, 30_489, 36_000, 133_920, 267_840, 401_760, 535_679, 535_680].into_iter().chain(0..36_000);
    for tick in ticks {
        let star = w.carry(still(p, [0; 3]), HURSTON, STAR, &w.spins(tick)).unwrap().pos;
        let theta = -2.0 * core::f64::consts::PI * ((1_000 * tick) % 535_680_000) as f64 / 535_680_000.0;
        let (co, si) = (theta.cos(), theta.sin());
        let want = [co * p[0] as f64 - si * p[1] as f64, si * p[0] as f64 + co * p[1] as f64, p[2] as f64];
        let norm = p.iter().map(|&x| (x as f64).powi(2)).sum::<f64>().sqrt();
        // Against the analytic spin (code review r4; WP-F5 §2.4): the stored q(t) is two normalisations (row 8) from
        // R_epoch R_z(−θ), each turning the represented rotation by at most 2⁻²⁹ rad, so 2⁻²⁸ rad; then F3 §6's
        // one-link bound for the quantised matrix of the stored quaternion, 3 · 2⁻³¹ |d| + √3/2. Together
        // 11 · 2⁻³¹ |d| + √3/2, plus f64's own error at these magnitudes.
        let bound = 11.0 * 2f64.powi(-31) * norm + 3f64.sqrt() / 2.0 + 1e-15 * norm;
        // The Euclidean norm of the error, which the bound is (code review r5), not each coordinate on its own.
        let got: [f64; 3] = std::array::from_fn(|i| (star[i] - c[i]) as f64);
        let err = (0..3).map(|i| (got[i] - want[i]).powi(2)).sum::<f64>().sqrt();
        assert!(err <= bound, "tick {tick}: |{got:?} − {want:?}| = {err} > {bound}");
        if tick % 535_680 == 0 {
            assert_eq!(star, w.carry(still(p, [0; 3]), HURSTON, STAR, &w.spins(0)).unwrap().pos);
        }
    }
    }
}

#[test]
fn an_entry_commits_the_position_its_containment_test_computed() {
    // Code review r4 (WP-F5 §2.5): an entry carries the candidate its containment test computed, not a recomputed
    // position. The candidate's position is what the carried motion holds, and the carry is otherwise `Link::down`'s.
    let w = world();
    let r = 3_600 * 1_500 * KM as i128;
    let p = [r * 3 / 5, -r * 4 / 5, 7_000];
    let v = [11_000_000_000i128, -7_000_000_000, 3_000_000_000];
    for tick in [0u64, 1, 30_489, 133_920] {
        let spins = w.spins(tick);
        let link = w.link(HURSTON, &spins).unwrap();
        let c = link.down_candidate(p).unwrap();
        let m = Motion { pos: p, vel: v, q: Quat::IDENTITY, w: [5, -3, 1] };
        let from = link.down_from(m, c).unwrap();
        let down = link.down(m).unwrap();
        assert_eq!(from.pos, c.pos, "tick {tick}: the tested position is the committed one");
        assert_eq!((from.pos, from.vel, from.q, from.w), (down.pos, down.vel, down.q, down.w), "tick {tick}");
        // A different candidate is committed as given: nothing recomputes it.
        let moved = Candidate { pos: [c.pos[0] + 1, c.pos[1], c.pos[2]], ..c };
        assert_eq!(link.down_from(m, moved).unwrap().pos, moved.pos);
    }
}

#[test]
fn carry_position_refuses_an_inadmissible_input() {
    // Code review r6: the input is checked before any link. The same frame (zero links) at MAX + 1 is refused, MAX is
    // carried unchanged; down the rotated body link, an input far beyond the range (whose rotation would overflow
    // `i128`) is refused rather than computed, and MIN − 1 likewise.
    let w = world();
    assert_eq!(w.carry_position(HURSTON, [position::MAX, 0, 0], HURSTON, 7), Some([position::MAX, 0, 0]));
    assert_eq!(w.carry_position(HURSTON, [position::MAX + 1, 0, 0], HURSTON, 7), None);
    assert_eq!(w.carry_position(STAR, [0, position::MIN - 1, 0], STAR, 7), None);
    for huge in [position::MAX + 1, i128::MAX / 2, i128::MAX] {
        assert_eq!(w.carry_position(HURSTON, [huge, huge, 0], STAR, 30_489), None, "{huge}");
        assert_eq!(w.carry_position(STAR, [huge, -huge, 0], HURSTON, 30_489), None, "{huge}");
    }
    let p = [3_600 * 1_000 * KM as i128, 0, 0];
    assert!(w.carry_position(HURSTON, p, STAR, 30_489).is_some());
}
