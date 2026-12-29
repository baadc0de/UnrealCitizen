//! WP-F5 PR 1 at the rules level (`docs/work-packages/WP-F5-gravity-atmosphere.md` §8 "PR 1"): the pad's return after
//! one rotation, body-fixed entities, hover within the lattice, the grid rule, spin, which tick, admission, the air in
//! carriers and the atmosphere outside its sphere. The crossings are in `crossings.rs`.
#[path = "support/bodies.rs"]
mod bodies;

use bodies::*;
use std::sync::Arc;
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, GravitySource, Kind, Op, World,
    flight::{Environment, FlightModel, Quat, Reference, Substitute, envelope::Envelope, num},
    position::{self, Exact},
};

#[path = "support/sim.rs"]
mod sim;
use sim::*;
#[path = "support/acceptance.rs"]
mod acceptance;

const R_MM: i64 = 1_000_000_000;
/// Lorville's pivot height above the reference sphere (N7: 856–866 m).
const PIVOT_MM: i64 = 866_000;
fn hurston_centre() -> Exact {
    position::from_um(HURSTON_UM)
}

// ---- The pad returns (F0 acceptance) ----
//
// Always on, synthetic: a pad off the hangar's origin and turned, carried hangar → city → Hurston → star. The real XL
// pad's pose, from the archive, runs the same check in `scviewer-core/tests/environment_live.rs` (archive-gated).

#[test]
fn the_pad_returns_after_one_rotation() {
    let c = content(&route());
    let pad = position::from_mm([12_345, -6_789, 1_234]);
    let q = raw([0.2, -0.4, 0.9], 63.0);
    let zero = acceptance::pad_returns(&c, HANGAR, HURSTON, STAR, pad, q);
    assert_ne!(zero.1, Quat::IDENTITY);
    // The hangar's origin too (the pad at the frame's own pose).
    acceptance::pad_returns(&c, HANGAR, HURSTON, STAR, [0; 3], [0; 4]);
    // A body whose epoch is turned 30° about X turns about its own +Z: that column is fixed at every tick (up to the
    // matrix's quantisation), and the pad returns for it too.
    let mut frames = route();
    let q_epoch = Quat::normalise([0.2588190451, 0.0, 0.0, 0.9659258263]).unwrap();
    frames[2].orientation = q_epoch.0;
    let turned = content(&frames);
    let w = World::<Reference>::new(turned.clone(), UniverseSeed([1; 32])).unwrap();
    let z = |q: Quat| q.matrix().0.map(|row| row[2]);
    for t in [0, 1, 60, 133_920, 300_000, 535_679] {
        let q = w.content_orientation(HURSTON, t).unwrap();
        // One norm (code review r11): q(t) is within 2⁻²⁸ rad of R_epoch R_z(−θ), whose +Z column is q_epoch's (§2.4):
        // 2⁻²⁸ · 2³⁰ = 4 units, and each matrix's quantisation √3/2 on the column.
        let d = z(q).iter().zip(z(q_epoch)).map(|(a, b)| ((a - b) as f64).powi(2)).sum::<f64>().sqrt();
        assert!(d <= 4.0 + 3f64.sqrt(), "tick {t}: {:?} vs {:?}: {d}", z(q), z(q_epoch));
    }
    assert_ne!(w.content_orientation(HURSTON, 1), Some(q_epoch));
    acceptance::pad_returns(&turned, HANGAR, HURSTON, STAR, pad, q);
}

// ---- A body-fixed entity stays fixed; hover within the lattice ----
//
// Always on, synthetic: three ships of the synthetic flight section. The real Golem, C2 and Gladius, extracted from
// the archive, run the same `acceptance` checks in `scviewer-core/tests/environment_live.rs` (archive-gated).

fn hover_for<M: FlightModel>(ticks: u64) {
    let c = content(&route());
    let above_pivot = acceptance::above(route()[3].translation_um, 100_000);
    // Above Lorville's pivot on the spin axis (a body source along −Z), the XL hangar and Green Glade's (grid sources),
    // and a body entity at rest in Hurston's frame.
    let ships = [
        acceptance::Ship { id: 1, ordinal: 0, frame: HURSTON, pos_mm: [0, 0, R_MM + PIVOT_MM], q: [0; 4] },
        acceptance::Ship { id: 2, ordinal: 0, frame: HANGAR, pos_mm: [0, 0, 10_000], q: [0; 4] },
        acceptance::Ship { id: 3, ordinal: 0, frame: GG_HANGAR, pos_mm: [1_000, -2_000, 10_000], q: [0; 4] },
        // Off the axis: 100 m above the city's pivot, identity in Hurston's frame (gravity on all three axes).
        acceptance::Ship { id: 5, ordinal: 0, frame: HURSTON, pos_mm: above_pivot, q: [0; 4] },
        // And level there (body +Z along the local radial).
        acceptance::Ship { id: 6, ordinal: 0, frame: HURSTON, pos_mm: above_pivot, q: acceptance::level(above_pivot) },
    ];
    let g = acceptance::hold::<M>(c, &ships, &[body(4, HURSTON, [123_456_789, -987_654_321, 345_678_901])], ticks);
    assert_eq!(g[..3], [[0, 0, -9_810_000]; 3]);
    acceptance::assert_radial(g[3], above_pivot, -9_810_000);
    assert_eq!(g[4], g[3]);
    assert!(acceptance::bears(&content(&route()), 0, [0; 4], g[3]));
    // The +Z fraction is g ÷ a⁺_z, truncated.
    let a = Envelope::decode(&flight()).unwrap().accel_pos[0][2];
    assert_eq!(num::fraction_ppm(9_810_000, a), (9_810_000_000_000 / i128::from(a)) as i32);
}

#[test]
fn body_fixed_entities_hold_for_ten_minutes_under_both_models() {
    hover_for::<Reference>(36_000);
    hover_for::<Substitute>(36_000);
}

#[test]
fn every_axis_aligned_orientation_holds_at_the_arrival_radius() {
    // 1,050 km: 9.81 × (30/70)² = 1.8018 m/s², along −X in Hurston's frame, rotated into each body.
    for g in [
        acceptance::every_orientation_holds::<Reference>(content(&route()), 0, HURSTON, [1_050_000_000, 0, 0], 600),
        acceptance::every_orientation_holds::<Substitute>(content(&route()), 0, HURSTON, [1_050_000_000, 0, 0], 600),
    ] {
        assert_eq!(g, [-1_801_837, 0, 0]);
    }
}

#[test]
fn the_hold_edge_is_exact() {
    // A 1 t ship whose +Z thrust gives exactly 9.81 m/s² holds above Lorville; one µm/s² less descends by exactly one
    // v-unit per tick (g − a⁺).
    for (capacity, expect) in [(9_810_000, 0i64), (9_809_999, -1)] {
        let mut f = flight();
        f.mass_g = 1_000_000;
        f.thrusters.iter_mut().find(|t| t.port == "up").unwrap().capacity_mn = capacity;
        assert_eq!(Envelope::decode(&f).unwrap().accel_pos[0][2], capacity);
        let mut s = Sim::<Reference>::on(content_with(section(&route()), f).unwrap());
        s.step(&[ship(1, HURSTON, [0, 0, R_MM + PIVOT_MM], [0; 4])]);
        let v0 = s.e(1).vel[2];
        for k in 1..=600 {
            s.step(&[]);
            assert_eq!(s.e(1).vel, [0, 0, v0 + expect * k], "capacity {capacity} tick {k}");
        }
    }
}

// ---- The grid rule (§3.1) ----

#[test]
fn grid_gravity_is_rotated_into_a_ship_frame_from_the_snapshot() {
    let c = content(&route());
    let mut s = Sim::<Reference>::on(c.clone());
    let q = raw([0.3, -0.5, 0.8], 40.0);
    s.step(&[ship(1, HANGAR, [1_000, 2_000, 3_000], q)]);
    let carrier = s.e(1).ship.as_ref().unwrap().frame;
    s.step(&[ship(2, carrier, [500, 0, 0], [0; 4])]);
    let want = oracle_rotate_t(s.e(1).orientation, [0, 0, -9_810_000]);
    assert_eq!(s.env(2).gravity, want);
    // The sample is in the parent frame: the carrier, in the hangar, sees the authored vector.
    assert_eq!(s.env(1).gravity, [0, 0, -9_810_000]);
    // A passenger's sample is the same whichever id steps first: a turning carrier and a passenger, ids swapped.
    let scene = |carrier_id: u64, passenger_id: u64| {
        let mut s = Sim::<Reference>::on(c.clone());
        s.step(&[ship(carrier_id, HANGAR, [0; 3], q)]);
        let f = s.e(carrier_id).ship.as_ref().unwrap().frame;
        s.step(&[ship(passenger_id, f, [7_000, 0, 0], [0; 4])]);
        s.edit(|d| d.entities.get_mut(&PersistId(carrier_id)).unwrap().angular = [300_000_000, 0, 600_000_000]);
        s.run(3);
        (s.e(carrier_id).clone(), s.e(passenger_id).clone())
    };
    let (a_carrier, a_passenger) = scene(1, 2);
    let (b_carrier, b_passenger) = scene(2, 1);
    assert_eq!((a_carrier.pos, a_carrier.vel, a_carrier.orientation), (b_carrier.pos, b_carrier.vel, b_carrier.orientation));
    assert_eq!((a_passenger.pos, a_passenger.vel), (b_passenger.pos, b_passenger.vel));
}

#[test]
fn an_out_of_range_walk_is_the_vacuum_and_skips_stage_6() {
    let mut s = Sim::<Reference>::on(content(&route()));
    s.step(&[body(1, HURSTON, [0; 3])]);
    s.place(1, [position::MAX; 3], [0; 3]);
    assert_eq!(s.w.gravity_source(HURSTON, [position::MAX; 3], s.tick), GravitySource::OutOfRange);
    assert_eq!(s.env(1), Environment::default());
    let before = s.e(1).clone();
    s.run(3);
    assert_eq!((s.e(1).frame, s.e(1).membership), (before.frame, before.membership), "no crossing is tried");
}

// ---- Which tick (§2.4) ----

#[test]
fn a_command_reframe_reads_the_previous_label() {
    let c = content(&route());
    let p = [-752_434_615_701i128 * 3_600, 1_234, 572_120_273_853 * 3_600];
    for k in [1u64, 2, 1_000, 133_921] {
        let mut s = Sim::<Reference>::on(c.clone());
        s.now(body(1, HURSTON, [0; 3]));
        s.place(1, p, [0; 3]);
        assert_eq!(s.w.apply(&Op::Reframe(s.fence(1), STAR), Tick(k)).code, Code::Applied);
        let at = |label: u64| -> Exact {
            let r = s.w.content_orientation(HURSTON, label).unwrap().matrix().rotate(p);
            std::array::from_fn(|i| hurston_centre()[i] + r[i])
        };
        assert_eq!(s.e(1).pos, at(k - 1), "tick {k} reads q({})", k - 1);
        assert_ne!(s.e(1).pos, at(k));
    }
    // A fresh session's first tick reads q(0) at stages 1–5: a body entity created in Hurston's frame and reframed in
    // tick 1 lands exactly where q(0) = q_epoch puts it.
    let mut s = Sim::<Reference>::on(c);
    s.now(body(1, HURSTON, [0; 3]));
    s.place(1, p, [0; 3]);
    // Stage 1 of tick 1 only: advancing would re-enter Hurston at stage 6, at q(1).
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(1), STAR), Tick(1)).code, Code::Applied);
    let r = s.w.content_orientation(HURSTON, 0).unwrap().matrix().rotate(p);
    assert_eq!(s.e(1).pos, std::array::from_fn(|i| hurston_centre()[i] + r[i]));
}

#[test]
fn a_crossing_composes_with_the_published_orientation() {
    // A body entity falling radially at 1 km/s from just outside the grid, in the star frame (no gravity there).
    let c = content(&route());
    let mut s = Sim::<Reference>::on(c.clone());
    let start_mm = [12_850_457_093_000 + 2_000_000_000 + 60_000, 0, 0];
    // Turned 37° about X, which does not commute with the spin about Z (code review r10): an entry that composed its
    // orientation in the wrong order would publish a different pose.
    let q0 = Quat::from_raw(raw([1.0, 0.0, 0.0], 37.0)).unwrap();
    s.step(&[create(1, Kind::Body, STAR, start_mm, [-1_000_000, 0, 0], q0.0)]);
    assert_eq!(s.e(1).orientation, q0);
    let p0 = s.e(1).pos;
    let v = s.e(1).vel;
    let mut hashes = vec![s.w.state_hash()];
    let mut encodings = vec![s.w.encode()];
    let mut k = 0;
    while s.e(1).frame == STAR {
        s.step(&[]);
        hashes.push(s.w.state_hash());
        encodings.push(s.w.encode());
        k = s.tick;
        assert!(k < 100);
    }
    assert_eq!(s.e(1).frame, HURSTON);
    assert_eq!(s.e(1).membership, 2, "one crossing");
    let probe = World::<Reference>::new(c.clone(), UniverseSeed([0; 32])).unwrap();
    // The published pose in the star frame: an entity in the star as it is; one in Hurston's frame composed with the
    // published q(label), position and orientation (`q(label) ⊗ q_entity`).
    let compose = |e: &uc_rules::Entity, label: u64| -> (Exact, Quat) {
        if e.frame == STAR {
            return (e.pos, e.orientation);
        }
        let q = probe.content_orientation(HURSTON, label).unwrap();
        let r = q.matrix().rotate(e.pos);
        (std::array::from_fn(|i| hurston_centre()[i] + r[i]), q.compose(e.orientation))
    };
    // The rotation angle between two orientations: for unit quaternions with a non-negative dot product, |a − b| is
    // 2 sin(φ/4).
    let angle = |a: Quat, b: Quat| -> f64 {
        let unit = |q: Quat| {
            let n = (q.norm2() as f64).sqrt();
            q.0.map(|w| f64::from(w) / n)
        };
        let (a, b) = (unit(a), unit(b));
        let sign = if (0..4).map(|i| a[i] * b[i]).sum::<f64>() < 0.0 { -1.0 } else { 1.0 };
        let d = (0..4).map(|i| (a[i] - sign * b[i]).powi(2)).sum::<f64>().sqrt();
        4.0 * (d / 2.0).asin()
    };
    let norm = |p: Exact, q: Exact| (0..3).map(|i| ((p[i] - q[i]) as f64).powi(2)).sum::<f64>().sqrt();
    let line = |t: u64| -> Exact { std::array::from_fn(|i| p0[i] + i128::from(v[i]) * i128::from(t - 1)) };
    // At k − 1 the entity is in the star frame: the inertial pose exactly (no gravity there, no rotation).
    let before = World::<Reference>::restore(c.clone(), s.w.seed(), &encodings[k as usize - 2], k - 1).unwrap();
    let e = &before.entities()[&PersistId(1)];
    assert_eq!(e.frame, STAR);
    assert_eq!(compose(e, k - 1), (line(k - 1), q0), "k − 1");
    // At k: the published body-frame pose with the published q(k) is the star-frame pose the integrator reached, within
    // the link bound (position, Euclidean: F3 §6's one link, 3 · 2⁻³¹ |d| + √3/2) and orientation (the entry's
    // composition and this one, each a row-8 rounding of at most 2⁻²⁹ rad: 2⁻²⁸).
    let link = 3.0 * 2f64.powi(-31) * 3_600.0 * 2.0e12 + 2.0;
    let turn = 2f64.powi(-28) + 1e-12;
    let (at_k, q_k) = compose(s.e(1), k);
    assert!(norm(at_k, line(k)) <= link, "k: {at_k:?} vs {:?}", line(k));
    assert!(angle(q_k, q0) <= turn, "k: {q_k:?} vs {q0:?}: {} rad", angle(q_k, q0));
    assert_ne!(s.e(1).orientation, q0, "the body-frame orientation is not the star one");
    // At k + 1: the carried motion omits the rotating-frame terms (declared), so the composition departs from the
    // inertial line by at most ω|u|Δt² + ω²|d|Δt²/2 per tick beyond the link bound.
    s.step(&[]);
    hashes.push(s.w.state_hash());
    encodings.push(s.w.encode());
    let u = s.e(1).vel.iter().map(|&c| (c as f64).powi(2)).sum::<f64>().sqrt() * 60.0; // s-units per second
    let omega = 2.0 * core::f64::consts::PI / 8_928.0;
    let drift = omega * u / 3_600.0 + omega * omega * 7.2e15 / 7_200.0;
    let (at_k1, q_k1) = compose(s.e(1), k + 1);
    assert!(norm(at_k1, line(k + 1)) <= 2.0 * link + drift, "k + 1: {at_k1:?}");
    // One tick in the body frame turns the entity at −Ω (the carried rate, rounded to w-units) through one more row-8
    // rounding: within 2⁻²⁸ + 2⁻²⁹ of the inertial orientation, plus the rate's rounding over the tick.
    let rate = 0.5 * 1e-6f64.to_radians() / 60.0 * 3f64.sqrt() / 60.0;
    assert!(angle(q_k1, q0) <= 3.0 * 2f64.powi(-29) + rate + 1e-12, "k + 1: {q_k1:?}: {} rad", angle(q_k1, q0));
    // The rules' own encoding at k − 1, k and k + 1 around the crossing (the label after each tick; `encodings[i]` is
    // the state after tick i + 1), restored and stepped, gives the uninterrupted run's state hashes. The host's
    // checkpoints and publications, the published q(t) included, are compared in `ucsim/tests/environment.rs`.
    for _ in 0..2 {
        s.step(&[]);
        hashes.push(s.w.state_hash());
    }
    for b in [k - 1, k, k + 1] {
        let mut r = Sim::<Reference>::on(c.clone());
        r.w = World::restore(c.clone(), r.w.seed(), &encodings[b as usize - 1], b).unwrap();
        r.tick = b;
        while r.tick < s.tick {
            r.step(&[]);
            assert_eq!(r.w.state_hash(), hashes[r.tick as usize - 1], "restored at {b}, tick {}", r.tick);
        }
    }
}

// ---- Admission (§2.4, §3.1, §3.2, §4.2, §4.3) ----

fn refused(frames: &[F], why: &str) -> String {
    let e = content_with(section(frames), flight()).expect_err(why);
    println!("{why}: {e}");
    e
}
fn admitted(frames: &[F]) -> Arc<Content> {
    content_with(section(frames), flight()).unwrap()
}
/// The route with Hurston's spec changed.
fn hurston_with(f: impl FnOnce(&mut BodySpec)) -> Vec<F> {
    let mut frames = route();
    let mut spec = frames[2].body.unwrap();
    f(&mut spec);
    frames[2] = F::body(1, HURSTON_UM, spec);
    frames
}

#[test]
fn bodies_outside_the_bounds_are_refused_at_session_creation() {
    // R_out beyond the body grid; atmosphere height zero; a grid above 2⁴⁸ µm, spinning or not; a box or WholeFrame.
    assert!(refused(&hurston_with(|b| b.grid_um = 1_050 * KM), "R_out beyond the grid").contains("beyond its grid"));
    refused(&hurston_with(|b| b.height_um = 0), "atmosphere height zero");
    for period in [PERIOD_MS, 0] {
        refused(&hurston_with(|b| (b.grid_um, b.period_ms) = ((1 << 48) + 1, period)), "a grid above 2⁴⁸ µm");
    }
    // WP-F7 §3.3 (a′) amends F5's bound for a spinning body: its boundary round trip `2 · ε` through its own link must
    // stay within h ÷ 2, so a spinning 2⁴⁸ µm grid is refused there; a static one (an exact link) is admitted at 2⁴⁸.
    admitted(&hurston_with(|b| (b.grid_um, b.period_ms) = (1 << 48, 0)));
    assert!(refused(&hurston_with(|b| b.grid_um = 1 << 48), "a spinning 2⁴⁸ µm grid").contains("boundary round trip"));
    for extent in [uc_pack::world::Extent::Box { min_um: [-1; 3], max_um: [1; 3] }, uc_pack::world::Extent::WholeFrame] {
        let mut frames = route();
        frames[2].grid.as_mut().unwrap().extent = extent.clone();
        refused(&frames, "a body grid that is not a sphere");
    }
    // Out-of-range periods: a rate above 2⁴⁰ w-units (19 ms); the shortest admitted period for the grid's D_b.
    refused(&hurston_with(|b| b.period_ms = 19), "a rate above 2⁴⁰");
    let d_b = uc_rules::environment::BodyRule::exit_offset_bound(2_000 * KM);
    let rate = |p: i64| num::div_half_away(21_600_000_000_000, i128::from(p)) as u128;
    let star = (20..i64::MAX).find(|&p| uc_rules::environment::link_product_admitted(rate(p), d_b)).unwrap();
    admitted(&hurston_with(|b| b.period_ms = star));
    refused(&hurston_with(|b| b.period_ms = star - 1), "P* − 1 ms");
    // Surface gravity beyond 2³⁰ µm/s²; an authored grid component of 2³⁰ + 1 (2³⁰ is admitted below).
    refused(&hurston_with(|b| b.gravity_um_s2 = -(1 << 30) - 1), "surface gravity above 2³⁰");
    let mut frames = route();
    frames[4].grid.as_mut().unwrap().gravity_um_s2 = [0, (1 << 30) + 1, 0];
    refused(&frames, "grid gravity above 2³⁰");
    // The spin axis must be the frame's +Z; a stored phase of 1 µdeg is refused (DeclaredConstant 0 is admitted).
    let mut w = section(&route());
    w.bodies[0].spin_axis = [0, 1_000_000, 0];
    assert!(content_with(w, flight()).unwrap_err().contains("spin axis"));
    let mut w = section(&route());
    w.bodies[0].rotation_phase_at_epoch = uc_pack::world::Interpreted::new(
        uc_pack::world::Field::RotationPhase,
        uc_pack::world::Raw::parse_decimal("0.000001").unwrap(),
        uc_pack::world::Model::Degrees,
        uc_pack::world::Provenance::Sourced,
        0,
    )
    .unwrap();
    assert_eq!(w.bodies[0].rotation_phase_at_epoch.si, 1);
    assert!(content_with(w, flight()).unwrap_err().contains("phase"));
    // A PressureLinearFalloffInterpolation in [0, 1] is admitted; beyond that it is refused with the body's path.
    let falloff = |t: f32| {
        let mut w = section(&route());
        let raw = uc_pack::world::Raw::F32 { bits: t.to_bits() };
        let si = raw.scaled(1_000_000).unwrap();
        w.bodies[0].pressure_linear_falloff =
            Some(uc_pack::world::Interpreted { raw: Some(raw), si, ..w.bodies[0].pressure_linear_falloff.unwrap() });
        content_with(w, flight())
    };
    for t in [f32::from_bits(1), 0.5, 1.0] {
        assert!(falloff(t).is_ok(), "{t}");
    }
    let e = falloff(1.0000001).unwrap_err();
    assert!(e.contains("body c6:frame2@0;") && e.contains("[0, 1]"), "{e}");
}

#[test]
fn gravity_from_the_shallowest_frame_reaches_the_deepest_frame_link_by_link() {
    // Code review r5: the source is the shallowest content frame (the system, depth 1, a grid of exactly 2³⁰ on every
    // axis); three rotated content frames (depths 2–4) and twelve rotated ships (their frames at depths 5–16) lie below;
    // a body entity in the deepest legal frame (depth 16) is sampled. Its gravity is the authored vector rotated down all
    // fifteen links: bit-identical to the oracle applied link by link (a quantised matrix re-derived from each
    // quaternion's words), and within the chain bound of the exact rotations.
    let g = [1i64 << 30, -(1 << 30), 1 << 30];
    let q = |c: [f64; 4]| Quat::normalise(c).unwrap().0;
    let frames = vec![
        F::hangar(0, [0; 3], g),
        F::at(0, [1_000, -2_000, 3_000]).turned(q([0.43397915, -0.17366207, -0.61993325, 0.63022727])),
        F::at(1, [-5_000, 7_000, 0]).turned(q([0.15411597, -0.12298997, 0.18156298, 0.96340883])),
        F::at(2, [0, 0, -11_000]).turned(q([0.0, 0.0, -0.38268477, 0.92387897])),
    ];
    let c = admitted(&frames);
    let mut s = Sim::<Reference>::on(c.clone());
    let mut frame = 4;
    let mut links: Vec<Quat> = (2..=4).map(|f| c.frame(f).unwrap().orientation).collect();
    for id in 1..=12u64 {
        let axis = [1.0 + id as f64, 2.0 - id as f64, 3.0];
        assert_eq!(s.now(ship(id, frame, [0; 3], raw(axis, 29.0 * id as f64))), Code::Applied, "{id}");
        links.push(s.e(id).orientation);
        frame = s.e(id).ship.as_ref().unwrap().frame;
    }
    assert_eq!(s.now(ship(13, frame, [0; 3], [0; 4])), Code::Denied, "depth 16: no ship frame below");
    assert_eq!(s.now(body(14, frame, [0; 3])), Code::Applied, "a body entity in the deepest frame");
    assert_eq!(links.len(), 15);
    assert_eq!(s.w.gravity_source(frame, s.e(14).pos, s.tick), GravitySource::Grid { frame: 1, gravity_um_s2: g });
    let got = s.env(14).gravity;
    // The oracle, link by link from the source down.
    let oracle = links.iter().fold(g, |v, &q| oracle_rotate_t(q, v));
    assert_eq!(got, oracle);
    // The exact rotations in binary64, and the chain bound: each link's quantised matrix (spectral norm at most
    // 1 + 3 · 2⁻³¹) adds at most 3 · 2⁻³¹ |g| + √3/2.
    let mut want = g.map(|v| v as f64);
    let mut bound = 0.0;
    for &q in &links {
        let r = acceptance::rot(q);
        want = std::array::from_fn(|j| (0..3).map(|i| r[i][j] * want[i]).sum());
        let norm = want.iter().map(|v| v * v).sum::<f64>().sqrt();
        bound = bound * (1.0 + 3.0 * 2f64.powi(-31)) + 3.0 * 2f64.powi(-31) * norm + 3f64.sqrt() / 2.0;
    }
    let err = (0..3).map(|i| (got[i] as f64 - want[i]).powi(2)).sum::<f64>().sqrt();
    assert!(err <= bound + 1e-6, "{got:?} vs {want:?}: {err} > {bound}");
    assert!(got.iter().all(|c| c.unsigned_abs() < 1 << 31));
}

#[test]
fn the_grid_gravity_bound_fits_sixteen_rotated_links() {
    // The brief's arithmetic bound (WP-F5 §3.1, "Authored grid gravity is bounded"): a vector of components up to 2³⁰ in
    // magnitude, rotated down sixteen quantised matrices, stays within (1 + 3 · 2⁻³¹)¹⁶ √3 · 2³⁰ + 16 · √3/2 in norm,
    // so below 2³¹ per component. Every sign pattern of the corner vector, through sixteen-link chains of varied
    // rotations (row 6's `rotate_t`, as the walk applies it).
    let limit = 3f64.sqrt() * (1u64 << 30) as f64 * (1.0 + 3.0 * 2f64.powi(-31)).powi(16) + 16.0 * 3f64.sqrt() / 2.0;
    let mut seed = 0x9E37_79B9_7F4A_7C15u64;
    let mut next = || {
        seed = seed.wrapping_mul(6_364_136_223_846_793_005).wrapping_add(1_442_695_040_888_963_407);
        (seed >> 11) as f64 / (1u64 << 53) as f64 * 2.0 - 1.0
    };
    for chain in 0..64 {
        let links: Vec<Quat> =
            (0..16).map(|_| Quat::from_raw(raw([next(), next(), next() + 1e-3], 360.0 * next())).unwrap()).collect();
        for signs in 0..8 {
            let g: [i64; 3] = std::array::from_fn(|i| if signs >> i & 1 == 1 { -(1 << 30) } else { 1 << 30 });
            let v = links.iter().fold(g.map(i128::from), |v, q| q.matrix().rotate_t(v));
            let norm = v.iter().map(|&c| (c as f64).powi(2)).sum::<f64>().sqrt();
            assert!(norm <= limit, "chain {chain}, signs {signs}: {v:?}");
            assert!(v.iter().all(|c| c.unsigned_abs() < 1 << 31), "chain {chain}: {v:?}");
        }
    }
}

#[test]
fn siblings_and_nested_bodies_are_laid_out_exactly() {
    let h = 1_000_000i64;
    let small = BodySpec { terrain_um: 100 * KM, grid_um: 500 * KM, period_ms: 0, ..BodySpec::default() };
    // Two siblings in the star: |c₁ − c₂| must exceed r₁ + r₂ + 2h.
    let pair = |gap: i64| {
        vec![
            F::at(0, [0; 3]),
            F::at(0, [0; 3]),
            F::body(1, [0; 3], small),
            F::body(1, [1_000 * KM + 2 * h + gap, 0, 0], small),
        ]
    };
    refused(&pair(0), "sibling exit bands that touch");
    let frames_of = |f: &[F]| uc_rules::content::bundle_frames(&uc_pack::Bundle::single("route", uc_pack::Body::World(section(f))));
    assert!(frames_of(&pair(0)).unwrap_err().contains("overlapping exit bands"), "bundle_frames refuses it too");
    assert!(frames_of(&pair(1)).is_ok());
    admitted(&pair(1));
    // A moon whose grid and band reach one µm beyond its planet's grid is refused; at r_P exactly it is admitted.
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: 200 * KM, period_ms: 0, ..BodySpec::default() };
    let nested = |c: i64| {
        vec![
            F::at(0, [0; 3]),
            F::at(0, [0; 3]),
            F::body(1, [0; 3], BodySpec::default()),
            F::body(2, [c, 0, 0], moon),
        ]
    };
    admitted(&nested(2_000 * KM - 200 * KM - h));
    refused(&nested(2_000 * KM - 200 * KM - h + 1), "a moon one µm beyond its planet's grid");
    assert!(frames_of(&nested(2_000 * KM - 200 * KM - h + 1)).unwrap_err().contains("leave its parent body"));
    assert!(frames_of(&nested(2_000 * KM - 200 * KM - h)).is_ok());
    // A zero-period body is static: its orientation is q_epoch at every tick, and it carries no Ω term.
    let c = admitted(&hurston_with(|b| b.period_ms = 0));
    let w = World::<Reference>::new(c.clone(), UniverseSeed([0; 32])).unwrap();
    assert_eq!(w.content().body(HURSTON).unwrap().omega, [0; 3]);
    for t in [0, 1, 133_920] {
        assert_eq!(w.content_orientation(HURSTON, t), Some(Quat::IDENTITY));
    }
    let mut s = Sim::<Reference>::on(c);
    s.now(body(1, HURSTON, [R_MM, 0, 0]));
    // Code review r8: its gravity and atmosphere are a spinning body's at θ = 0. Entities inside R_out (the one above
    // on the terrain's X axis, and one off every axis 1,032 km out) sample, at tick 0, exactly what the same body
    // spinning samples: nonzero radial gravity, in the atmosphere, no wind. The same with a nonidentity q_epoch.
    let (h30, h40) = (15f64.to_radians(), 20f64.to_radians());
    let turned = Quat::normalise([h30.sin() * h40.cos(), h30.sin() * h40.sin(), h30.cos() * h40.sin(), h30.cos() * h40.cos()]).unwrap();
    for epoch in [Quat::IDENTITY, turned] {
        let sample = |period: Option<i64>| {
            let mut frames = match period {
                Some(p) => hurston_with(|b| b.period_ms = p),
                None => route(),
            };
            frames[2] = frames[2].clone().turned(epoch.0);
            let mut s = Sim::<Reference>::on(admitted(&frames));
            s.now(body(1, HURSTON, [R_MM, 0, 0]));
            s.now(body(2, HURSTON, [600_000_000, 800_000_000, 255_000_000]));
            [1, 2].map(|id| (s.e(id).pos, s.env(id)))
        };
        let (fixed, spinning) = (sample(Some(0)), sample(None));
        assert_eq!(fixed, spinning, "epoch {epoch:?}");
        for (pos, env) in fixed {
            assert!(env.in_atmosphere && env.wind == [0; 3], "{env:?}");
            let (g, p) = (env.gravity.map(|c| c as f64), pos.map(|c| c as f64));
            let gn = g.iter().map(|c| c * c).sum::<f64>().sqrt();
            let pn = p.iter().map(|c| c * c).sum::<f64>().sqrt();
            assert!(gn > 1_000_000.0, "nonzero (full or in the falloff): {g:?}");
            let cos = (0..3).map(|i| g[i] * p[i]).sum::<f64>() / (gn * pn);
            assert!(cos < -1.0 + 1e-12, "radial, toward the centre: {g:?} at {p:?}");
        }
    }
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(1), STAR), Tick(1)).code, Code::Applied);
    assert_eq!(s.e(1).vel, [0; 3], "no ω × r from a static body");
    // Code review r7: the same with a nonidentity q_epoch (30° about X, then 40° about Z): the orientation a host
    // publishes is exactly the stored words, at creation and after stepping, and a body-fixed point carried to the star
    // is turned by q_epoch alone at every tick.
    let (h30, h40) = (15f64.to_radians(), 20f64.to_radians());
    let q = Quat::normalise([h30.sin() * h40.cos(), h30.sin() * h40.sin(), h30.cos() * h40.sin(), h30.cos() * h40.cos()]).unwrap();
    assert_ne!(q, Quat::IDENTITY);
    let mut frames = hurston_with(|b| b.period_ms = 0);
    frames[2] = frames[2].clone().turned(q.0);
    let c = admitted(&frames);
    assert_eq!(c.frame(HURSTON).unwrap().orientation, q);
    let mut s = Sim::<Reference>::on(c);
    assert_eq!(s.w.content_orientation(HURSTON, s.tick), Some(q), "at creation");
    s.now(body(1, HURSTON, [R_MM, 0, 0]));
    let star = s.w.carry_position(HURSTON, s.e(1).pos, STAR, s.tick).unwrap();
    for _ in 0..5 {
        s.step(&[]);
        assert_eq!(s.w.content_orientation(HURSTON, s.tick), Some(q), "tick {}", s.tick);
        assert_eq!(s.w.carry_position(HURSTON, s.e(1).pos, STAR, s.tick), Some(star), "tick {}", s.tick);
    }
    assert_eq!(s.w.content_orientation(HURSTON, 133_920), Some(q));
    assert_eq!(s.w.spin_evaluations(), 0, "a static body is never evaluated as a spin");
}

#[test]
fn worlds_of_schemas_1_and_2_are_refused_and_named() {
    let mut w = section(&[F::at(0, [0; 3]), F::at(0, [0; 3])]);
    w.bodies.clear();
    let bundle = |schema: u32, w: uc_pack::world::World| uc_pack::Bundle {
        sections: vec![uc_pack::Section { id: "route".into(), schema, body: uc_pack::Body::World(w) }],
    };
    let none = uc_rules::Requirements { ship: vec![], environment: vec![], session: vec![] };
    let (decoded, digest) = uc_pack::Bundle::decode(&bundle(1, w.clone()).encode().unwrap()).unwrap();
    assert_eq!(decoded.sections[0].schema, 1);
    let e = Content::new(decoded, *digest.as_bytes(), &none).unwrap_err();
    assert!(e.contains("world section route") && e.contains("schema 1"), "{e}");
    // WP-F6 §3.1: schema 2 is refused as well; the rules require schema 3.
    let (decoded, digest) = uc_pack::Bundle::decode(&bundle(2, w.clone()).encode().unwrap()).unwrap();
    let e = Content::new(decoded, *digest.as_bytes(), &none).unwrap_err();
    assert!(e.contains("world section route") && e.contains("schema 2"), "{e}");
    let (decoded, digest) = uc_pack::Bundle::decode(&bundle(3, w).encode().unwrap()).unwrap();
    assert!(Content::new(decoded, *digest.as_bytes(), &none).is_ok());
}

#[test]
fn atmosphere_admission_follows_its_table() {
    let with = |f: &dyn Fn(&mut uc_pack::world::Body)| {
        let mut w = section(&route());
        f(&mut w.bodies[0]);
        content_with(w, flight())
    };
    let f32raw = |bits: u32| uc_pack::world::Raw::F32 { bits };
    let set_p = |b: &mut uc_pack::world::Body, bits: u32| {
        b.surface_pressure.raw = Some(f32raw(bits));
        b.surface_pressure.si = f32raw(bits).scaled(101_325).unwrap();
    };
    // The pressure floor: no f32 is exactly 10⁻⁴ atm; just below is refused, just above admitted.
    assert!(with(&|b| set_p(b, 0x38D1_B717)).is_err());
    assert!(with(&|b| set_p(b, 0x38D1_B718)).is_ok());
    // Zero pressure with a positive height is an airless body: admitted.
    let airless = with(&|b| set_p(b, 0)).unwrap();
    assert!(airless.body(HURSTON).unwrap().atmosphere.is_none());
    // Code review r5: sampled, off-centre inside the atmosphere height (1,032 km from the centre, in the body frame),
    // and riding in a ship that moves at 100 m/s there (where air would be wind). The airless body gives the vacuum:
    // no atmosphere, density and wind 0, with its gravity; the same points with air are in the atmosphere, the rider
    // in wind.
    let at = |c: Arc<Content>| {
        let mut s = Sim::<Reference>::on(c);
        let p = [600_000_000, 800_000_000, 255_000_000];
        assert_eq!(s.now(body(1, HURSTON, p)), Code::Applied);
        assert_eq!(s.now(create(2, Kind::Ship, HURSTON, p, [0, 100_000, 0], [0, 0, 0, 1 << 30])), Code::Applied);
        let cabin = s.e(2).ship.as_ref().unwrap().frame;
        assert_eq!(s.now(body(3, cabin, [0; 3])), Code::Applied);
        assert!(matches!(s.w.gravity_source(HURSTON, s.e(1).pos, s.tick), GravitySource::Body { frame: HURSTON, .. }));
        (s.env(1), s.env(3))
    };
    for e in <[Environment; 2]>::from(at(airless.clone())) {
        assert!(!e.in_atmosphere, "{e:?}");
        assert_eq!((e.density, e.wind), (0, [0; 3]));
        assert_ne!(e.gravity, [0; 3]);
    }
    let (air, rider) = at(admitted(&route()));
    assert!(air.in_atmosphere && rider.in_atmosphere);
    assert_ne!(rider.wind, [0; 3], "the same ride with air is in wind");
    assert_eq!(air.gravity, at(airless.clone()).0.gravity);
    // T_base at 1 K admitted, the float just below refused.
    let set_t = |b: &mut uc_pack::world::Body, v: f32| {
        let t = b.base_temperature.as_mut().unwrap();
        t.raw = Some(f32raw(v.to_bits()));
        t.si = f32raw(v.to_bits()).scaled(1_000).unwrap();
    };
    assert!(with(&|b| set_t(b, 1.0)).is_ok());
    assert!(with(&|b| set_t(b, f32::from_bits(1.0f32.to_bits() - 1))).is_err());
    // Bar and Pascals are refused for a body with air.
    for (model, factor) in [(uc_pack::world::Model::Bar, 100_000), (uc_pack::world::Model::Pascals, 1)] {
        assert!(
            with(&|b| {
                b.surface_pressure.model = model;
                b.surface_pressure.si = b.surface_pressure.raw.unwrap().scaled(factor).unwrap();
            })
            .is_err()
        );
    }
    // The density bound is reached, and admitted, at 1,000 atm and 1 K: ρ₀ = 352,977.447… kg/m³.
    let c = with(&|b| {
        set_p(b, 1_000f32.to_bits());
        set_t(b, 1.0);
    })
    .unwrap();
    let rho = c.body(HURSTON).unwrap().atmosphere.unwrap().surface_density();
    assert_eq!(libm::round(rho * 1_000_000.0) as i64, 352_977_447_066);
    // With t > 0 the client's law multiplies the datum's density by up to p₀: that is refused beyond 2⁴⁰ mg/m³.
    let dense = with(&|b| {
        set_p(b, 1_000f32.to_bits());
        set_t(b, 1.0);
        let t = b.pressure_linear_falloff.as_mut().unwrap();
        t.raw = Some(f32raw(0.5f32.to_bits()));
        t.si = 500_000;
    });
    assert!(dense.unwrap_err().contains("2⁴⁰"));
    // Hurston: ρ₀ = 0.98307 kg/m³ and H = 8,786.40 m.
    let hurston = admitted(&route()).body(HURSTON).unwrap().atmosphere.unwrap();
    assert_eq!(libm::round(hurston.surface_density() * 1_000_000.0) as i64, 983_072);
    assert!((hurston.scale_height_m() - 8_786.40).abs() < 0.01);
}

// ---- The air in carriers (§4.4) and the atmosphere outside its sphere (§4.2 step 1) ----

#[test]
fn the_air_is_carried_down_into_moving_frames() {
    let c = content(&route());
    let mut s = Sim::<Reference>::on(c.clone());
    // A C2 flying at 100 m/s, yawed 30 degrees, 5 km up; a Golem at rest in its frame.
    let up = R_MM + 5_000_000;
    s.now(create(1, Kind::Ship, HURSTON, [0, 0, up], [100_000, 0, 0], raw([0.0, 0.0, 1.0], 30.0)));
    let f = s.e(1).ship.as_ref().unwrap().frame;
    s.now(ship(2, f, [3_000, 0, 0], [0; 4]));
    let env = s.env(2);
    assert!(env.in_atmosphere);
    let v = s.e(1).vel;
    assert_eq!(env.wind, oracle_rotate_t(s.e(1).orientation, v.map(|c| -c)), "the carrier velocity negated, rotated in");
    // In Hurston's, the city's and the hangar's frames the air is exactly at rest.
    s.now(ship(3, HURSTON, [0, 0, up], [0; 4]));
    s.now(ship(4, CITY, [0, 0, 1_000], [0; 4]));
    s.now(ship(5, HANGAR, [0, 0, 1_000], [0; 4]));
    for id in 3..=5 {
        assert_eq!((s.env(id).in_atmosphere, s.env(id).wind), (true, [0; 3]), "{id}");
    }
    // Green Glade has no body ancestor: vacuum.
    s.now(ship(6, GG_HANGAR, [0, 0, 1_000], [0; 4]));
    assert_eq!((s.env(6).in_atmosphere, s.env(6).gravity), (false, [0, 0, -9_810_000]));
    // A carrier yawing at 10 deg/s with the Golem 20 m off its axis: the wind includes Ω × r.
    s.now(ship(7, HURSTON, [0, 0, up], [0; 4]));
    s.edit(|d| d.entities.get_mut(&PersistId(7)).unwrap().angular = [0, 0, 600_000_000]);
    let g = s.e(7).ship.as_ref().unwrap().frame;
    s.now(ship(8, g, [20_000, 0, 0], [0; 4]));
    // −(ω × r) in the carrier's axes: ω = 10 deg/s about Z, r = 20 m along X: (0, −3.4907 m/s, 0).
    let wind = s.env(8).wind;
    let want = -(10f64.to_radians() * 20.0 * 1e6 * 60.0);
    // One norm (code review r11): the carried Ω × r's rounding.
    let err = ((wind[0] as f64).powi(2) + (wind[1] as f64 - want).powi(2) + (wind[2] as f64).powi(2)).sqrt();
    assert!(err <= 4.0, "{wind:?} vs (0, {want}, 0): {err}");
    // The same motion on either side of a frame change: the air-relative velocity agrees within the carry bound.
    let before = s.env(2).wind.map(|w| -w); // the Golem at rest in the C2: u_air = 0 − wind, in the C2's axes
    let q = s.e(1).orientation;
    s.now(Op::Reframe(s.fence(2), HURSTON));
    let after = s.e(2).vel; // in Hurston's frame, where the air is at rest: u_air = vel
    let rotated = q.matrix().rotate(before.map(i128::from));
    // One norm (code review r11): two rotations' rounding (√3/2 each) and the carry's.
    let err = (0..3).map(|i| ((rotated[i] - i128::from(after[i])) as f64).powi(2)).sum::<f64>().sqrt();
    assert!(err <= 3.0, "{rotated:?} vs {after:?}: {err}");
    assert_eq!(s.env(2).wind, [0; 3]);
}

#[test]
fn a_refused_carry_or_an_unrepresentable_wind_is_the_atmospheric_vacuum() {
    let c = content(&route());
    let mut s = Sim::<Reference>::on(c);
    // A carrier 500 km from Hurston's centre turning at 2⁴⁰ w-units, identity orientation; a Golem at an offset of
    // exactly 2⁵² s-units (the product 2⁹²: admitted) and one s-unit more (refused).
    s.now(ship(1, HURSTON, [-500_000_000, 0, 0], [0; 4]));
    s.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().angular = [0, 0, 1 << 40]);
    let f = s.e(1).ship.as_ref().unwrap().frame;
    s.now(ship(2, f, [0; 3], [0; 4]));
    s.now(ship(3, f, [0; 3], [0; 4]));
    s.place(2, [1 << 52, 0, 0], [0; 3]);
    s.place(3, [(1 << 52) + 1, 0, 0], [0; 3]);
    let at = s.env(2);
    assert!(at.in_atmosphere && at.wind[1] != 0, "{at:?}");
    let beyond = s.env(3);
    assert_eq!((beyond.in_atmosphere, beyond.wind, beyond.density), (false, [0; 3], 0));
    assert_ne!(beyond.gravity, [0; 3], "gravity is kept");
    // A carrier at an extreme velocity: the wind does not fit i64.
    s.now(ship(4, HURSTON, [0, 0, R_MM], [0; 4]));
    s.edit(|d| d.entities.get_mut(&PersistId(4)).unwrap().vel = [i64::MIN, 0, 0]);
    let g = s.e(4).ship.as_ref().unwrap().frame;
    s.now(ship(5, g, [0; 3], [0; 4]));
    let e = s.env(5);
    assert_eq!((e.in_atmosphere, e.wind), (false, [0; 3]));
    assert_eq!(e.gravity, [0, 0, -9_810_000]);
}

#[test]
fn positions_outside_the_atmosphere_sphere_are_the_vacuum() {
    let c = content(&route());
    let mut s = Sim::<Reference>::on(c);
    let r_out = 3_600 * 1_080 * i128::from(KM);
    let cases: [Exact; 4] = [[1 << 80, 0, 0], [0, r_out + 1, 0], [r_out, 3_600, 0], [r_out, 0, 0]];
    for (i, p) in cases.iter().enumerate() {
        let id = i as u64 + 1;
        s.now(body(id, HURSTON, [0; 3]));
        s.place(id, *p, [0; 3]);
    }
    let vacuum = |e: Environment| !e.in_atmosphere && e.wind == [0; 3] && e.density == 0;
    assert!(vacuum(s.env(1)), "restored at 2⁸⁰ s-units");
    assert!(vacuum(s.env(2)), "one s-unit beyond on one axis");
    assert!(vacuum(s.env(3)), "(R_out, 1, 0) µm: the per-axis test passes, the squares do not");
    assert!(s.env(4).in_atmosphere, "R_out on the axis is inside");
    // A Golem in the frame of a C2 10⁵ km from Hurston, still below it in the frame tree.
    s.now(ship(5, HURSTON, [100_000_000_000, 0, 0], [0; 4]));
    let f = s.e(5).ship.as_ref().unwrap().frame;
    s.now(ship(6, f, [0; 3], [0; 4]));
    assert!(vacuum(s.env(6)));
    assert_eq!(s.env(6).gravity, [0; 3]);
}

/// WP-F5 §8 "Cost": stages 2–6 for 1,000 ships hovering in Hurston's frame, with gravity, µs per entity-tick, mean
/// and p99. Run in release on each target:
/// `cargo test --release -p uc-rules --test environment -- --ignored --nocapture step_cost`.
#[test]
#[ignore]
fn step_cost_with_1000_ships_in_hurstons_frame() {
    let mut s = Sim::<Reference>::on(content(&route()));
    let ops: Vec<Op> = (0..1000u64)
        .map(|i| ship(i + 1, HURSTON, [i as i64 * 100_000, 0, R_MM + PIVOT_MM], raw([0.0, 0.0, 1.0], i as f64)))
        .collect();
    s.step(&ops);
    let mut samples = Vec::with_capacity(2_000);
    for _ in 0..2_000 {
        s.tick += 1;
        let start = std::time::Instant::now();
        s.w.advance(Tick(s.tick));
        samples.push(start.elapsed().as_secs_f64() * 1e6 / 1000.0);
    }
    assert!((1..=1000).all(|i| s.e(i).vel == [0; 3]), "every ship holds under gravity");
    let mean = samples.iter().sum::<f64>() / samples.len() as f64;
    samples.sort_by(f64::total_cmp);
    let p99 = samples[samples.len() * 99 / 100];
    println!("UCRULES_F5_STEP_COST ships=1000 ticks=2000 us_per_entity_tick mean={mean:.4} p99={p99:.4}");
}

#[test]
fn review_r3_admission_edges_are_admitted() {
    // Astra r3: the exact ⌈ε⌉ admits a 2,385,094,050 µm grid at 80,000 ms with a turned epoch, 231,564,669 below 2⁹².
    let spec = BodySpec {
        terrain_um: 1_000_000_000,
        decay_um: 100_000_000,
        height_um: 1_000_000_000,
        grid_um: 2_385_094_050,
        period_ms: 80_000,
        ..BodySpec::default()
    };
    let frames = [F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [0; 3], spec).turned([0, 57_798_189, 0, 1_072_185_093])];
    let c = admitted(&frames);
    assert_eq!(c.body(3).unwrap().omega.map(|w| w.unsigned_abs()).into_iter().max(), Some(268_435_331));
    // An atmosphere height spelled 10¹⁸ × 10⁻²⁷ km is 1 µm, and admitted (Raw::scaled's numerator bound).
    let mut w = section(&route());
    let h = w.bodies[0].atmosphere_height.as_mut().unwrap();
    (h.raw, h.si) = (Some(uc_pack::world::Raw::Decimal { digits: 1_000_000_000_000_000_000, scale: 27 }), 1);
    let c = content_with(w, flight()).unwrap();
    let b = c.body(HURSTON).unwrap();
    assert_eq!((b.atmosphere_height_um, b.r_out_um), (1, b.terrain_radius_um + 1));
}

#[test]
fn nested_spinning_carriers_at_one_origin_keep_the_air() {
    // Astra r3: five nested, identity-oriented, stationary carriers at one origin 5 km up, each turning about +Z at
    // ANGULAR_MAX, and a Golem at their common origin. Every cross term and the wind are exactly zero and every link
    // passes; carrying an angular rate with the air would accumulate −5 × ANGULAR_MAX and refuse the carry.
    let mut s = Sim::<Reference>::on(content(&route()));
    let mut frame = HURSTON;
    for id in 1..=5u64 {
        let at = if id == 1 { [0, 0, R_MM + 5_000_000] } else { [0; 3] };
        assert_eq!(s.now(ship(id, frame, at, [0; 4])), Code::Applied);
        frame = s.e(id).ship.as_ref().unwrap().frame;
    }
    s.edit(|d| {
        for id in 1..=5 {
            d.entities.get_mut(&PersistId(id)).unwrap().angular = [0, 0, uc_rules::flight::ANGULAR_MAX];
        }
    });
    assert_eq!(s.now(ship(6, frame, [0; 3], [0; 4])), Code::Applied);
    let e = s.env(6);
    assert_eq!((e.in_atmosphere, e.wind), (true, [0; 3]), "{e:?}");
    assert_eq!(e.gravity, [0, 0, -9_810_000]);
}

#[test]
fn each_spinning_body_is_evaluated_once_per_state_label() {
    // F5-6 (code review r3): the spin is evaluated once per body per tick, shared by stage 1's commands, stage 2's
    // samples, stage 6's crossings and the publication. Two spinning bodies; each tick, five reframe commands (one denied),
    // the samples, the crossings and a publication's orientations: exactly two new evaluations per tick.
    let mut frames = route();
    frames.push(F::body(1, [-HURSTON_UM[0], 0, 0], BodySpec::default()));
    let c = content(&frames);
    let mut s = Sim::<Reference>::on(c);
    let ops: Vec<Op> = (1..=5).map(|id| body(id, HANGAR, [id as i64 * 1_000, 0, 0])).collect();
    s.step(&ops);
    let publish = |s: &Sim| {
        for f in [HURSTON, 9, CITY] {
            s.w.content_orientation(f, s.tick).unwrap();
        }
    };
    publish(&s);
    let mut last = s.w.spin_evaluations();
    assert_eq!(last, 4, "labels 0 and 1, two bodies each");
    for _ in 0..10 {
        let mut ops: Vec<Op> = (1..=4).map(|id| Op::Reframe(s.fence(id), if s.e(id).frame == STAR { HANGAR } else { STAR })).collect();
        ops.push(Op::Reframe(s.fence(5), s.e(5).frame));
        let codes = s.step(&ops);
        assert_eq!(codes[4], Code::Denied);
        for id in 1..=5 {
            s.env(id);
        }
        publish(&s);
        let now = s.w.spin_evaluations();
        assert_eq!(now - last, 2, "tick {}", s.tick);
        last = now;
    }
    // Code review r4: queries for other labels evaluate (uncached), but never evict the simulation's labels: two
    // future labels, each query uncached (two queries × two labels × two bodies), then a tick still costs exactly one per body.
    for future in [s.tick + 5, s.tick + 9] {
        s.w.content_orientation(HURSTON, future).unwrap();
        s.w.environment(PersistId(1), future).unwrap();
    }
    assert_eq!(s.w.spin_evaluations() - last, 8, "an off-tick query evaluates uncached");
    let last = s.w.spin_evaluations();
    let ops = vec![Op::Reframe(s.fence(1), if s.e(1).frame == STAR { HANGAR } else { STAR })];
    s.step(&ops);
    for id in 1..=5 {
        s.env(id);
    }
    publish(&s);
    assert_eq!(s.w.spin_evaluations() - last, 2, "the active labels were not evicted");
}

#[test]
fn an_out_of_range_walk_skips_stage_6_that_tick_only() {
    // Code review r4: a static body translated +1 µm (3,600 s-units) on X; an entity at local position::MAX on X
    // moving inward 3,600 s-units this tick. Stage 2's walk carries MAX + 3,600 up: out of range, so stage 6 skips the
    // entity this tick, although its end position (MAX − 3,600, beyond the band) could exit. The next tick's walk is in
    // range, and the exit commits then.
    let spec = BodySpec { period_ms: 0, ..BodySpec::default() };
    let mut s = Sim::<Reference>::on(content(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [1, 0, 0], spec)]));
    s.now(body(1, 3, [0; 3]));
    s.place(1, [position::MAX, 0, 0], [-3_600, 0, 0]);
    assert_eq!(s.env(1), Environment::default(), "the vacuum: the walk leaves the range");
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership, s.e(1).pos), (3, 1, [position::MAX - 3_600, 0, 0]), "skipped");
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership), (2, 2), "exits on the next tick");
    assert_eq!(s.e(1).pos, [position::MAX - 3_600 + 3_600 - 3_600, 0, 0]);
}

/// A model that holds its velocity and rates and records the `Environment` the seam hands it, as its state.
struct Recorder;
impl FlightModel for Recorder {
    const TAG: u32 = 0x5245_4344;
    type Params = ();
    type State = Environment;
    fn required() -> &'static [(uc_pack::Kind, u32)] {
        &[]
    }
    fn params(_: &Content, _: u32) -> Result<(), String> {
        Ok(())
    }
    fn initial(_: &()) -> Environment {
        Environment::default()
    }
    fn encode_state(s: &Environment, out: &mut Vec<u8>) {
        uc_core::ruleset::CoreCodec::encode(s, out);
    }
    fn decode_state(b: &[u8]) -> Result<Environment, uc_core::ruleset::CodecError> {
        <Environment as uc_core::ruleset::CoreCodec>::decode(b)
    }
    fn step(_: &(), _: &Environment, _: &uc_rules::flight::Kinematics, _: &uc_rules::flight::Demand, env: &Environment) -> uc_rules::flight::Step<Environment> {
        uc_rules::flight::Step { linear: uc_rules::flight::Linear::Hold, dw: [0; 3], state: *env, actuation: Default::default() }
    }
    fn capabilities(_: &(), _: &Environment, _: &uc_rules::flight::Kinematics, _: uc_rules::flight::Mode, _: &Environment) -> uc_rules::flight::Capabilities {
        uc_rules::flight::Capabilities { hover: true, hover_if_turned: true, min_flying_speed: 0 }
    }
}

#[test]
fn the_passenger_receives_the_stage_1_sample_whichever_id_steps_first() {
    // Code review r4: a carrier 5 km up flying at 100 m/s and turning at 10 °/s moves and turns during the tick; its
    // passenger, 20 m off its axis, must receive gravity and wind from the carrier's stage-1 pose and motion, whichever
    // of the two steps first.
    let c = content(&route());
    let delivered = |carrier: u64, passenger: u64| {
        let mut s = Sim::<Recorder>::on(c.clone());
        s.now(create(carrier, Kind::Ship, HURSTON, [0, 0, R_MM + 5_000_000], [100_000, 0, 0], raw([0.0, 0.0, 1.0], 30.0)));
        s.edit(|d| d.entities.get_mut(&PersistId(carrier)).unwrap().angular = [0, 0, 600_000_000]);
        let f = s.e(carrier).ship.as_ref().unwrap().frame;
        s.now(ship(passenger, f, [20_000, 0, 0], [0; 4]));
        let before = s.env(passenger);
        s.step(&[]);
        let got = Recorder::decode_state(&s.e(passenger).ship.as_ref().unwrap().model.bytes).unwrap();
        let after = s.env(passenger);
        (before, got, after)
    };
    for (carrier, passenger) in [(1, 2), (2, 1)] {
        let (before, got, after) = delivered(carrier, passenger);
        assert!(got.in_atmosphere && got.wind != [0; 3], "{got:?}");
        assert_eq!(got, before, "the stage-1 sample, carrier {carrier}, passenger {passenger}");
        assert_ne!((after.gravity, after.wind), (before.gravity, before.wind), "the carrier moved and turned during the tick");
    }
    assert_eq!(delivered(1, 2).1, delivered(2, 1).1);
}

#[test]
fn a_bundle_with_two_world_sections_is_refused_in_either_order() {
    // Code review r6: the wire decoder refuses a second world section; a bundle built in memory meets the same rule at
    // the shared admission entry point, whichever world comes first (schema 2 then 1, and 1 then 2).
    let mut w = section(&[F::at(0, [0; 3]), F::at(0, [0; 3])]);
    w.bodies.clear();
    let world = |id: &str, schema: u32| uc_pack::Section { id: id.into(), schema, body: uc_pack::Body::World(w.clone()) };
    let none = uc_rules::Requirements { ship: vec![], environment: vec![], session: vec![] };
    for (a, b) in [(world("a", 2), world("b", 1)), (world("a", 1), world("b", 2)), (world("a", 2), world("b", 2))] {
        let bundle = uc_pack::Bundle { sections: vec![a, b] };
        let e = uc_rules::content::bundle_frames(&bundle).unwrap_err();
        assert!(e.contains("at most one world section"), "{e}");
        let e = Content::new(bundle, [0; 32], &none).unwrap_err();
        assert!(e.contains("at most one world section"), "{e}");
    }
    let one = uc_pack::Bundle { sections: vec![world("a", 3)] };
    assert!(Content::new(one, [0; 32], &none).is_ok());
}

#[test]
fn an_in_memory_bundle_meets_the_codecs_section_checks() {
    // Code review r7: a bundle built in memory meets the wire codec's section checks at admission, before requirements
    // are resolved, for every kind: one section per (kind, id) and a schema this build knows. Two flight sections of the
    // ship, with different parameters, schema 2 then 1 and 1 then 2 (and both schema 2), are refused rather than one
    // being checked and the other run. (WP-F5 PR 2: flight schema 2 is the one the rules require, and 3 is unknown.)
    let mut heavy = flight();
    heavy.mass_g *= 2;
    let world = section(&route());
    let vehicle = || uc_pack::Section::new("ship", uc_pack::Body::Vehicle(uc_pack::Pack {
        frame: "ship".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![],
    }));
    let flight_at = |f: &uc_pack::flight::Flight, schema: u32| uc_pack::Section { id: "ship".into(), schema, body: uc_pack::Body::Flight(f.clone()) };
    let admit = |sections: Vec<uc_pack::Section>| {
        let mut all = vec![vehicle(), uc_pack::Section::new("ship", uc_pack::Body::Quantum(quantum()))];
        all.extend(sections);
        all.push(uc_pack::Section::new("route", uc_pack::Body::World(world.clone())));
        let bundle = uc_pack::Bundle { sections: all };
        let frames = uc_rules::content::bundle_frames(&bundle).err();
        (Content::new(uc_rules::landing::with_inert_sections(bundle), [3; 32], &uc_rules::Requirements::rules()).err(), frames)
    };
    let schema1 = uc_pack::flight::Flight { ext: None, ..flight() };
    for pair in [
        vec![flight_at(&heavy, 2), flight_at(&schema1, 1)],
        vec![flight_at(&schema1, 1), flight_at(&heavy, 2)],
        vec![flight_at(&flight(), 2), flight_at(&heavy, 2)],
        vec![flight_at(&heavy, 2), flight_at(&flight(), 2)],
    ] {
        let (content, frames) = admit(pair);
        for e in [content.expect("refused"), frames.expect("bundle_frames refuses it too")] {
            assert!(e.contains("duplicate flight section ship"), "{e}");
        }
    }
    // A lone flight section at an unknown schema is refused by name; a lone schema-1 section is refused by the
    // requirement (WP-F5 §5.2: a schema-1 pack is refused before play); at schema 2 the bundle is admitted, and the
    // heavy parameters are the ones the content runs.
    let (e, _) = admit(vec![flight_at(&heavy, 3)]);
    assert!(e.unwrap().contains("flight section ship: schema 3 is not one this build knows"));
    let (e, _) = admit(vec![flight_at(&schema1, 1)]);
    assert!(e.unwrap().contains("ship asset ship lacks its flight section (schema 2)"));
    let mut all = vec![
        vehicle(),
        flight_at(&heavy, 2),
        uc_pack::Section::new("ship", uc_pack::Body::Quantum(quantum())),
        uc_pack::Section::new("route", uc_pack::Body::World(world.clone())),
    ];
    let c = Content::new(uc_rules::landing::with_inert_sections(uc_pack::Bundle { sections: std::mem::take(&mut all) }), [3; 32], &uc_rules::Requirements::rules()).unwrap();
    assert_eq!(c.flight(0).unwrap().mass_g, heavy.mass_g);
    // Code review r8: the codec's payload rules too, per kind (`Section::validate`, shared with encode and decode).
    // Each bundle below is one the encoder refuses; admission refuses it with the same section-named reason.
    let refused = |sections: Vec<uc_pack::Section>, why: &str| {
        let bundle = uc_pack::Bundle { sections };
        let wire = bundle.encode().unwrap_err();
        assert!(format!("{wire:#}").contains(why), "encode: {wire:#}");
        let e = Content::new(uc_rules::landing::with_inert_sections(bundle), [3; 32], &uc_rules::Requirements::rules()).unwrap_err();
        assert!(e.contains(why), "admission: {e}");
    };
    let route = || uc_pack::Section::new("route", uc_pack::Body::World(world.clone()));
    // A flight section with its `up` thruster twice (the reference model would sum both).
    let mut doubled = flight();
    let up = doubled.thrusters.iter().find(|t| t.port == "up").unwrap().clone();
    doubled.thrusters.push(up);
    let ext = doubled.ext.as_mut().unwrap();
    ext.thrusters.0.push(ext.thrusters.0[0].clone());
    refused(vec![vehicle(), flight_at(&doubled, 2), route()], "flight section ship: thruster port empty or repeated: up");
    // A vehicle contact frame without its frame name.
    let mut nameless = vehicle();
    if let uc_pack::Body::Vehicle(p) = &mut nameless.body {
        p.frame.clear();
    }
    refused(vec![nameless, flight_at(&flight(), 2), route()], "vehicle section ship: missing frame");
    // A world whose frame link cites a note the world does not have.
    let mut w = world.clone();
    w.frames[1].link.note = u16::MAX;
    refused(
        vec![vehicle(), flight_at(&flight(), 2), uc_pack::Section::new("route", uc_pack::Body::World(w))],
        "world section route",
    );
}

#[test]
fn the_shell_between_r_out_and_the_grid_edge_changed_source() {
    // Code review r7 (the WP-F3 amendment): inside Hurston's 2,000 km grid but past its 1,080 km R_out, F3's walk gave
    // Body; F5's gives the parent's source, which on the route (the star has none) is Zero. Within R_out it is Body.
    let s = Sim::<Reference>::on(content(&route()));
    let at = |km: i64| s.w.gravity_source(HURSTON, position::from_um([km * 1_000_000_000, 0, 0]), 0);
    assert!(matches!(at(1_050), GravitySource::Body { frame: HURSTON, .. }));
    for km in [1_081, 1_500, 1_999] {
        assert_eq!(at(km), GravitySource::Zero, "{km} km");
    }
}
