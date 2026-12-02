//! WP-F5 PR 1, §2.5's grid crossings at the rules level (§8 "Crossings", "Combined boundary bound"): scripted motion
//! of body entities (radial, tangential, an oscillation, a chord, fast passes, an exact tangent end, two levels), the
//! Golem across Hurston's grid edge, every refusal path, eighteen crossings in one tick, a command reframe beyond
//! `D_b`, checkpoints at every boundary and swapped ids.
#[path = "support/bodies.rs"]
mod bodies;
#[path = "support/sim.rs"]
mod sim;
#[path = "support/acceptance.rs"]
mod acceptance;

use bodies::*;
use sim::*;
use std::sync::Arc;
use uc_protocol::{PersistId, Tick};
use uc_rules::{
    Code, Content, GravitySource, Kind, Op, World, encoding,
    environment::{BodyRule, link_product_admitted},
    flight::{ANGULAR_MAX, Demand, FlightModel, Kinematics, Linear, Mode, Reference},
    position::{self, Exact},
};

/// A static body (period zero) 5,000 km out in the star frame, its grid 2,000 km: crossings behave as a spinning
/// body's at θ = 0 (§8 "Admission"), so scripted motion is simple to read. Frames: system 1, star 2, body 3.
fn static_world() -> Arc<Content> {
    let spec = BodySpec { period_ms: 0, ..BodySpec::default() };
    content(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [5_000 * KM, 0, 0], spec)])
}
const B: u32 = 3;
/// The body's centre and radius in mm.
const B_MM: i64 = 5_000_000_000;
const R_MM: i64 = 2_000_000_000;
fn b_s() -> Exact {
    position::from_um([5_000 * KM, 0, 0])
}
const R_S: i128 = 2_000 * KM as i128 * 3_600;
const H_S: i128 = 3_600_000_000;

fn moving(id: u64, frame: u32, pos_mm: [i64; 3], vel_mm_s: [i64; 3]) -> Op {
    create(id, Kind::Body, frame, pos_mm, vel_mm_s, [0; 4])
}
fn thrust(s: &Sim, id: u64, dv: [i64; 3]) -> Op {
    Op::Thrust(s.fence(id), dv)
}

/// The scripted scenario: per tick, the commands from the current state.
fn scripted(s: &Sim, tick: u64) -> Vec<Op> {
    match tick {
        1 => vec![
            // Radial: from r + 1 m at 0.5 m per tick inward.
            moving(1, STAR, [B_MM + R_MM + 1_000, 0, 0], [-30_000, 0, 0]),
            // Tangential: x = r, from y = −3 m at 1 m per tick.
            moving(2, STAR, [B_MM + R_MM, -3_000, 0], [0, 60_000, 0]),
            // Oscillation about r: in at r, then ±0.5 m.
            moving(3, STAR, [B_MM + R_MM + 500, 0, 0], [-30_000, 0, 0]),
            // A chord through the sphere within one tick, outside at both ends.
            moving(4, STAR, [B_MM - R_MM - 1_000_000, 0, 0], [(2 * R_MM + 2_000_000) * 60, 0, 0]),
            // Fast: from 3,000 km out to 500 km in one tick, then back out in one tick.
            moving(5, STAR, [B_MM + 3_000_000_000, 0, 0], [-2_500_000_000 * 60, 0, 0]),
        ],
        2 => vec![thrust(s, 3, [60_000, 0, 0]), thrust(s, 5, [5_000_000_000 * 60, 0, 0])],
        4 => vec![thrust(s, 1, [60_000, 0, 0])],
        10 => vec![thrust(s, 1, [-60_000, 0, 0])],
        3..=20 if tick % 2 == 0 => vec![thrust(s, 3, [60_000, 0, 0])],
        3..=20 => vec![thrust(s, 3, [-60_000, 0, 0])],
        _ => vec![],
    }
}
const TICKS: u64 = 20;

/// Each entity's membership after each tick.
fn memberships(s: &mut Sim, ticks: u64) -> Vec<Vec<u64>> {
    let mut out = vec![vec![]; 6];
    for t in 1..=ticks {
        let ops = scripted(s, t);
        assert!(s.step(&ops).iter().all(|&c| c == Code::Applied), "tick {t}");
        for id in 1..=5 {
            out[id as usize].push(s.e(id).membership);
        }
    }
    out
}

#[test]
fn scripted_motion_crosses_once_per_level_by_end_position() {
    let mut s = Sim::<Reference>::on(static_world());
    let m = memberships(&mut s, TICKS);
    // Radial: entered at 2 (end exactly r), dwelt in the band at r + 0.5 and r + 1.0, left at 7 (r + 1.5), entered
    // again at 14.
    assert_eq!(m[1], [1, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4]);
    // The oscillation of ±0.5 m about r enters once and never chatters.
    assert_eq!(m[3], [2; 20]);
    // The chord commits nothing.
    assert_eq!(m[4], [1; 20]);
    assert_eq!(s.e(4).frame, STAR);
    // Fast: one crossing on each tick it happens.
    assert_eq!(&m[5][..3], [2, 3, 3]);
    // Never reframed on two consecutive ticks (radial, tangential, oscillation).
    for id in 1..=3 {
        for w in m[id].windows(3) {
            assert!(!(w[1] > w[0] && w[2] > w[1]), "entity {id}: {:?}", m[id]);
        }
    }
    // Tangential: entered at 3 (y = 0 is exactly r), stays while y² ≤ 2rh + h² (y = 2,000 m), leaves at 2,004.
    assert_eq!(m[2][..3], [1, 1, 2]);
    s.run(2_004 - TICKS - 1);
    assert_eq!((s.e(2).frame, s.e(2).membership), (B, 2));
    s.step(&[]);
    assert_eq!((s.e(2).frame, s.e(2).membership), (STAR, 3));
}

#[test]
fn a_tangent_end_on_the_sphere_enters_and_one_unit_outside_does_not() {
    let mut s = Sim::<Reference>::on(static_world());
    let c = b_s();
    for (id, extra) in [(1, 0), (2, 1)] {
        s.now(moving(id, STAR, [0; 3], [0; 3]));
        let end = [c[0] + R_S / 5 * 3, c[1] + R_S / 5 * 4 + extra, 0];
        s.place(id, [end[0], end[1] - 1_000_000_000, 0], [0, 1_000_000_000, 0]);
    }
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership), (B, 2), "closed containment");
    assert_eq!((s.e(2).frame, s.e(2).membership), (STAR, 1));
}

#[test]
fn two_levels_enter_outermost_first_and_exit_innermost_first() {
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: 200 * KM, period_ms: 0, ..BodySpec::default() };
    let c = content(&[
        F::at(0, [0; 3]),
        F::at(0, [0; 3]),
        F::body(1, [5_000 * KM, 0, 0], BodySpec { period_ms: 0, ..BodySpec::default() }),
        F::body(2, [1_000 * KM, 0, 0], moon),
    ]);
    let mut s = Sim::<Reference>::on(c);
    s.step(&[moving(1, STAR, [B_MM + 3_000_000_000, 0, 0], [-2_000_000_000 * 60, 0, 0])]);
    assert_eq!((s.e(1).frame, s.e(1).membership), (4, 3), "the planet, then the moon");
    assert_eq!(s.e(1).pos, [0; 3]);
    s.step(&[thrust(&s, 1, [4_000_000_000 * 60, 0, 0])]);
    assert_eq!((s.e(1).frame, s.e(1).membership), (STAR, 5), "the moon, then the planet");
}

// ---- A ship across Hurston's grid edge (flight-dependent, reference model) ----
//
// Always on, synthetic: the synthetic flight section from the 1,050 km arrival radius out to 2,100 km and back. The
// real Golem, extracted from the archive, flies the same `acceptance::round_trip` in
// `scviewer-core/tests/environment_live.rs` (archive-gated).

#[test]
fn a_ship_leaves_hurstons_grid_and_returns_once_each_way() {
    let (exit, entry) = acceptance::round_trip(content(&route()), 0, HURSTON, STAR, [1_050_000_000, 0, 0], 2_100 * KM);
    println!("UCRULES_F5_ROUND_TRIP synthetic exit_tick={exit} entry_tick={entry}");
    assert!(exit < entry);
}

// ---- Refusal paths ----

#[test]
fn an_exit_beyond_the_link_limit_is_retried_and_keeps_the_parents_source() {
    // Hurston's link limit: 2⁹² ÷ 2,419,355 ≈ 2.05 × 10²¹ s-units.
    let mut s = Sim::<Reference>::on(content(&route()));
    s.now(moving(1, HURSTON, [0; 3], [0; 3]));
    let p = [3_000_000_000_000_000_000_000, 0, 0];
    s.place(1, p, [0; 3]);
    assert_eq!(s.w.gravity_source(HURSTON, p, s.tick), GravitySource::Zero, "the parent's source");
    for _ in 0..3 {
        s.step(&[]);
        assert_eq!((s.e(1).frame, s.e(1).membership), (HURSTON, 1));
    }
    // A body turning at ‖Ω‖ = 1 w-unit about +Z (P = 2.16 × 10¹³ ms) with an entity on the spin axis at D_b + 1: the
    // link check passes, the cross velocity is zero, and the exit commits.
    let slow = BodySpec { period_ms: 21_600_000_000_000, ..BodySpec::default() };
    let c = content(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [0; 3], slow)]);
    assert_eq!(c.body(3).unwrap().omega, [0, 0, -1]);
    let d_b = BodyRule::exit_offset_bound(2_000 * KM) as i128;
    let mut s = Sim::<Reference>::on(c);
    s.now(moving(1, 3, [0; 3], [0; 3]));
    s.place(1, [0, 0, d_b + 1], [0; 3]);
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership, s.e(1).pos, s.e(1).vel), (2, 2, [0, 0, d_b + 1], [0; 3]));
}

#[test]
fn an_exit_at_the_band_edge_plus_the_largest_tick_commits_for_the_shortest_period() {
    let d_b = BodyRule::exit_offset_bound(2_000 * KM);
    let rate = |p: i64| uc_rules::flight::num::div_half_away(21_600_000_000_000, i128::from(p)) as u128;
    let star = (20..i64::MAX).find(|&p| link_product_admitted(rate(p), d_b)).unwrap();
    let spec = BodySpec { period_ms: star, ..BodySpec::default() };
    let mut s = Sim::<Reference>::on(content(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [0; 3], spec)]));
    s.now(moving(1, 3, [0; 3], [0; 3]));
    s.place(1, [R_S + H_S, 0, 0], [i64::MAX, 0, 0]);
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership), (2, 2), "P* = {star} ms");
}

/// Two levels whose second exit's velocity leaves `i64`: the spinning planet's `Ω × d` pushes an `i64::MAX` velocity
/// over. The first step commits; the second is retried.
#[test]
fn a_two_level_exit_whose_second_step_is_refused_keeps_the_first() {
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: 200 * KM, period_ms: 0, ..BodySpec::default() };
    let c = content(&[
        F::at(0, [0; 3]),
        F::at(0, [0; 3]),
        F::body(1, [0; 3], BodySpec::default()),
        F::body(2, [1_000 * KM, 0, 0], moon),
    ]);
    let mut s = Sim::<Reference>::on(c);
    s.now(moving(1, 4, [0; 3], [0; 3]));
    s.place(1, [0, 3_600 * 2_500 * i128::from(KM), 0], [i64::MAX, 0, 0]);
    for _ in 0..3 {
        s.step(&[]);
        assert_eq!((s.e(1).frame, s.e(1).membership), (3, 2), "left the moon, not the planet");
        assert_eq!(s.e(1).vel[0], i64::MAX);
    }
}

#[test]
fn a_spinning_moon_refuses_an_exit_beyond_its_link_limit() {
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: 200 * KM, period_ms: 19_836_001, ..BodySpec::default() };
    let c = content(&[
        F::at(0, [0; 3]),
        F::at(0, [0; 3]),
        F::body(1, [0; 3], BodySpec { period_ms: 0, ..BodySpec::default() }),
        F::body(2, [1_000 * KM, 0, 0], moon),
    ]);
    let mut s = Sim::<Reference>::on(c);
    s.now(moving(1, 4, [0; 3], [0; 3]));
    s.place(1, [5_000_000_000_000_000_000_000, 0, 0], [0; 3]);
    for _ in 0..3 {
        s.step(&[]);
        assert_eq!((s.e(1).frame, s.e(1).membership), (4, 1));
    }
}

#[test]
fn a_depth_limited_carrier_enters_when_its_chain_shrinks() {
    let mut s = Sim::<Reference>::on(content(&route()));
    // A chain of fourteen ships under one in the star frame, 1,500 km from Hurston's centre (inside its sphere):
    // the deepest ship's frame is at depth 16.
    let at = [12_850_457_093_000 + 1_500_000_000, 0, 0];
    let mut frame = STAR;
    for id in 1..=14u64 {
        assert_eq!(s.now(ship(id, frame, if id == 1 { at } else { [0; 3] }, [0; 4])), Code::Applied, "{id}");
        frame = s.e(id).ship.as_ref().unwrap().frame;
    }
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership), (STAR, 1), "denied by the depth limit");
    assert_eq!(s.env(1).gravity, [0; 3], "no body gravity in the star frame");
    s.step(&[]);
    assert_eq!(s.e(1).frame, STAR, "retried, still denied");
    let destroy = Op::Destroy(s.fence(14));
    assert_eq!(s.step(&[destroy]), [Code::Applied]);
    assert_eq!((s.e(1).frame, s.e(1).membership), (HURSTON, 2), "enters on the first tick after the chain shrinks");
}

#[test]
fn an_exhausted_epoch_refuses_entry() {
    let mut s = Sim::<Reference>::on(content(&route()));
    let at = [12_850_457_093_000 + 1_500_000_000, 0, 0];
    s.now(moving(1, STAR, at, [0; 3]));
    s.now(ship(2, STAR, at, [0; 4]));
    let own = s.e(2).ship.as_ref().unwrap().frame;
    s.edit(|d| {
        d.entities.get_mut(&PersistId(1)).unwrap().membership = u64::MAX;
        // WP-F6 §15: a ship's membership and own-frame epochs are equal on restore, so both are exhausted.
        d.entities.get_mut(&PersistId(2)).unwrap().membership = u64::MAX;
        d.registry.frames.get_mut(&own).unwrap().epoch = u64::MAX;
    });
    for _ in 0..2 {
        s.step(&[]);
        assert_eq!((s.e(1).frame, s.e(1).membership), (STAR, u64::MAX));
        assert_eq!((s.e(2).frame, s.e(2).membership), (STAR, u64::MAX));
        assert_eq!(s.w.registry().frames[&own].epoch, u64::MAX);
    }
}

/// A model that keeps its velocity and rates: the angular-rate refusal is decided by the carry alone.
struct Coast;
impl FlightModel for Coast {
    const TAG: u32 = 0x434f_4153;
    type Params = ();
    type State = ();
    fn required() -> &'static [(uc_pack::Kind, u32)] {
        &[]
    }
    fn params(_: &Content, _: u32) -> Result<(), String> {
        Ok(())
    }
    fn initial(_: &()) {}
    fn encode_state(_: &(), _: &mut Vec<u8>) {}
    fn decode_state(_: &[u8]) -> Result<(), uc_core::ruleset::CodecError> {
        Ok(())
    }
    fn step(_: &(), _: &(), _: &Kinematics, _: &Demand, _: &uc_rules::flight::Environment) -> uc_rules::flight::Step<()> {
        uc_rules::flight::Step { linear: Linear::Hold, dw: [0; 3], state: (), actuation: Default::default() }
    }
    fn capabilities(_: &(), _: &(), _: &Kinematics, _: Mode, _: &uc_rules::flight::Environment) -> uc_rules::flight::Capabilities {
        uc_rules::flight::Capabilities { hover: true, hover_if_turned: true, min_flying_speed: 0 }
    }
}

#[test]
fn only_the_final_angular_rate_refuses_an_entry() {
    // Entering Hurston adds Q⁻¹ R⁻¹ Ω = +2,419,355 w-units about Z: a ship within one w-unit of ANGULAR_MAX there is
    // refused by the rate alone; one w-unit less enters.
    let at = [12_850_457_093_000 + 1_500_000_000, 0, 0];
    for (rate, enters) in [(ANGULAR_MAX - 2_419_355 + 1, false), (ANGULAR_MAX - 2_419_355, true)] {
        let mut s = Sim::<Coast>::on(content(&route()));
        s.now(ship(1, STAR, at, [0; 4]));
        let own = s.e(1).ship.as_ref().unwrap().frame;
        s.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().angular = [0, 0, rate]);
        for _ in 0..3 {
            s.step(&[]);
            if enters {
                break;
            }
            assert_eq!((s.e(1).frame, s.e(1).membership, s.w.registry().frames[&own].epoch), (STAR, 1, 1));
        }
        if enters {
            assert_eq!((s.e(1).frame, s.e(1).membership, s.e(1).angular[2]), (HURSTON, 2, ANGULAR_MAX));
        }
    }
}

#[test]
fn eighteen_crossings_in_one_tick() {
    // Two sibling branches of nine nested static bodies under one star, 1,200 km apart: an entity at the innermost
    // centre of one branch whose end position is the other's makes 9 exits and 9 entries in one tick.
    let spec = |grid: i64| BodySpec { terrain_um: 100 * KM, grid_um: grid, period_ms: 0, ..BodySpec::default() };
    let mut frames = vec![F::at(0, [0; 3]), F::at(0, [0; 3])];
    for side in [-1i64, 1] {
        frames.push(F::body(1, [side * 600 * KM, 0, 0], spec(500 * KM)));
        for k in 1..9 {
            let parent = frames.len() as u32 - 1;
            frames.push(F::body(parent, [0; 3], spec((500 - k) * KM)));
        }
    }
    let c = content(&frames);
    let (inner_a, inner_b) = (11u32, 20u32);
    assert!(c.body(inner_a).is_some() && c.body(inner_b).is_some());
    let mut s = Sim::<Reference>::on(c);
    s.now(moving(1, inner_a, [0; 3], [0; 3]));
    s.place(1, [0; 3], [1_200 * KM * 3_600, 0, 0]);
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership, s.e(1).pos), (inner_b, 19, [0; 3]));
}

#[test]
fn a_command_reframe_beyond_d_b_then_a_refused_exit() {
    // A slowly turning body (ω = 4,950,000 w-units): its link limit L = ⌊2⁹² ÷ ω⌋ ≈ 10²¹ s-units, far beyond D_b. A
    // command reframe places an entity just inside L; moving outward, its automatic exit fails the link check.
    let spec = BodySpec { grid_um: 500 * KM, terrain_um: 100 * KM, period_ms: 4_363_636, ..BodySpec::default() };
    let c = content(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [5_000 * KM, 0, 0], spec)]);
    let omega = c.body(3).unwrap().omega[2].unsigned_abs() as i128;
    assert_eq!(omega, 4_950_000);
    let limit = (1i128 << 92) / omega;
    assert!(limit > BodyRule::exit_offset_bound(500 * KM) as i128);
    let mut s = Sim::<Reference>::on(c);
    s.now(moving(1, STAR, [0; 3], [0; 3]));
    let at = [b_s()[0] + limit - 100_000_000_000_000, 0, 0];
    s.place(1, at, [1_000_000_000_000_000, 0, 0]);
    let out = s.step(&[Op::Reframe(s.fence(1), 3)]);
    assert_eq!(out, [Code::Applied], "the command reframe passes the link check");
    for _ in 0..3 {
        assert_eq!((s.e(1).frame, s.e(1).membership), (3, 2), "the exit is not committed");
        s.step(&[]);
    }
}

// ---- Checkpoints at every boundary, swapped ids ----

#[test]
fn every_boundary_restores_equally_and_ids_do_not_matter() {
    let c = static_world();
    let mut s = Sim::<Reference>::on(c.clone());
    let mut encodings = vec![s.w.encode()];
    let mut hashes = vec![];
    for t in 1..=TICKS {
        let ops = scripted(&s, t);
        s.step(&ops);
        encodings.push(s.w.encode());
        hashes.push(s.w.state_hash());
    }
    for b in 1..TICKS {
        let mut r = Sim::<Reference>::on(c.clone());
        r.w = World::restore(c.clone(), r.w.seed(), &encodings[b as usize], b).unwrap();
        r.tick = b;
        for t in b + 1..=TICKS {
            let ops = scripted(&r, t);
            r.step(&ops);
            assert_eq!(r.w.state_hash(), hashes[t as usize - 1], "restored at {b}, tick {t}");
        }
    }
    // The same scene under reversed ids (6 − id): every entity's motion is the same.
    let mut swapped = Sim::<Reference>::on(c);
    for t in 1..=TICKS {
        let ops: Vec<Op> = scripted(&s, t)
            .into_iter()
            .map(|op| match op {
                Op::Create(mut cr) => {
                    cr.id = cr.id.map(|i| PersistId(6 - i.0));
                    Op::Create(cr)
                }
                Op::Thrust(f, dv) => Op::Thrust(swapped.fence(6 - f.entity.0), dv),
                other => other,
            })
            .collect();
        swapped.step(&ops);
    }
    for id in 1..=5u64 {
        let (a, b) = (s.e(id), swapped.e(6 - id));
        assert_eq!((a.frame, a.membership, a.pos, a.vel), (b.frame, b.membership, b.pos, b.vel), "entity {id}");
    }
    let _ = encoding::decode(&s.w.encode()).unwrap();
    let _: Option<Tick> = None;
}

#[test]
fn an_exit_from_the_range_edge_is_decided_per_axis() {
    // End to end through a restored entity at (MAX, MAX, MAX) in a static body at the star's origin: the walk stays in
    // range, the exit band is decided by the per-axis step (no squaring), and the exit commits.
    let spec = BodySpec { period_ms: 0, ..BodySpec::default() };
    let mut s = Sim::<Reference>::on(content(&[F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [0; 3], spec)]));
    s.now(moving(1, 3, [0; 3], [0; 3]));
    s.place(1, [position::MAX; 3], [0; 3]);
    s.step(&[]);
    assert_eq!((s.e(1).frame, s.e(1).membership, s.e(1).pos), (2, 2, [position::MAX; 3]));
}

/// Run `setup` then `ticks` empty ticks; restored at every boundary, the rest replays to the same state hashes.
fn restores_everywhere(c: Arc<Content>, setup: impl Fn(&mut Sim), ticks: u64) {
    let mut s = Sim::<Reference>::on(c.clone());
    setup(&mut s);
    let mut encodings = vec![s.w.encode()];
    let mut hashes = vec![];
    for _ in 0..ticks {
        s.step(&[]);
        encodings.push(s.w.encode());
        hashes.push(s.w.state_hash());
    }
    for b in 0..ticks {
        let mut r = Sim::<Reference>::on(c.clone());
        r.w = World::restore(c.clone(), r.w.seed(), &encodings[b as usize], b).unwrap();
        r.tick = b;
        while r.tick < ticks {
            r.step(&[]);
            assert_eq!(r.w.state_hash(), hashes[r.tick as usize - 1], "restored at {b}");
        }
    }
}

#[test]
fn refused_steps_replay_equally_from_every_boundary() {
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: 200 * KM, period_ms: 0, ..BodySpec::default() };
    // The second exit refused by its velocity: the first committed, the second retried.
    let c = content(&[
        F::at(0, [0; 3]),
        F::at(0, [0; 3]),
        F::body(1, [0; 3], BodySpec::default()),
        F::body(2, [1_000 * KM, 0, 0], moon),
    ]);
    restores_everywhere(
        c,
        |s| {
            s.now(moving(1, 4, [0; 3], [0; 3]));
            s.place(1, [0, 3_600 * 2_500 * i128::from(KM), 0], [i64::MAX, 0, 0]);
        },
        4,
    );
    // An exit beyond Hurston's link limit, retried each tick, and an entity at the exhausted epoch.
    restores_everywhere(
        content(&route()),
        |s| {
            s.now(moving(1, HURSTON, [0; 3], [0; 3]));
            s.place(1, [3_000_000_000_000_000_000_000, 0, 0], [0; 3]);
            s.now(moving(2, STAR, [12_850_457_093_000 + 1_500_000_000, 0, 0], [0; 3]));
            s.edit(|d| d.entities.get_mut(&PersistId(2)).unwrap().membership = u64::MAX);
        },
        4,
    );
}

/// The subject's frame, membership epoch, own-frame epoch (a ship's) and the world's state hash after each tick.
type Mark = (u32, u64, u64, [u8; 32]);
fn mark<M: FlightModel>(s: &Sim<M>, id: u64) -> Mark {
    let e = s.e(id);
    let own = e.ship.as_ref().map_or(0, |p| s.w.registry().frames[&p.frame].epoch);
    (e.frame, e.membership, own, s.w.state_hash())
}
/// Run `setup`, then `ticks` ticks of `script`; restored at every boundary, the rest gives the same marks for `subject`.
fn replays_across<M: FlightModel>(
    c: Arc<Content>,
    setup: impl Fn(&mut Sim<M>),
    script: impl Fn(&Sim<M>, u64) -> Vec<Op>,
    ticks: u64,
    subject: u64,
) -> Vec<Mark> {
    let mut s = Sim::<M>::on(c.clone());
    setup(&mut s);
    let (mut encodings, mut marks) = (vec![s.w.encode()], vec![]);
    for t in 1..=ticks {
        let ops = script(&s, t);
        s.step(&ops);
        encodings.push(s.w.encode());
        marks.push(mark(&s, subject));
    }
    for b in 0..ticks {
        let mut r = Sim::<M>::on(c.clone());
        r.w = World::restore(c.clone(), r.w.seed(), &encodings[b as usize], b).unwrap();
        r.tick = b;
        for t in b + 1..=ticks {
            let ops = script(&r, t);
            r.step(&ops);
            assert_eq!(mark(&r, subject), marks[t as usize - 1], "restored at {b}, tick {t}");
        }
    }
    marks
}

#[test]
fn refusals_by_depth_epoch_and_rate_replay_from_every_boundary() {
    let at = [12_850_457_093_000 + 1_500_000_000, 0, 0];
    // The depth limit: denied at ticks 1 and 2, entered at 3 after the chain shrinks.
    let marks = replays_across::<Reference>(
        content(&route()),
        |s| {
            let mut frame = STAR;
            for id in 1..=14u64 {
                s.now(ship(id, frame, if id == 1 { at } else { [0; 3] }, [0; 4]));
                frame = s.e(id).ship.as_ref().unwrap().frame;
            }
        },
        |s, t| if t == 3 { vec![Op::Destroy(s.fence(14))] } else { vec![] },
        4,
        1,
    );
    assert_eq!(marks.iter().map(|m| (m.0, m.1, m.2)).collect::<Vec<_>>(), [(STAR, 1, 1), (STAR, 1, 1), (HURSTON, 2, 2), (HURSTON, 2, 2)]);
    // An exhausted own-frame epoch: refused every tick, neither epoch moves. WP-F6 §15 requires a ship's two epochs equal on
    // restore, so the forged state exhausts both.
    let marks = replays_across::<Reference>(
        content(&route()),
        |s| {
            s.now(ship(1, STAR, at, [0; 4]));
            let own = s.e(1).ship.as_ref().unwrap().frame;
            s.edit(|d| {
                d.registry.frames.get_mut(&own).unwrap().epoch = u64::MAX;
                d.entities.get_mut(&PersistId(1)).unwrap().membership = u64::MAX;
            });
        },
        |_, _| vec![],
        3,
        1,
    );
    assert!(marks.iter().all(|m| (m.0, m.1, m.2) == (STAR, u64::MAX, u64::MAX)));
    // The final angular rate alone: refused every tick under a rate-keeping model.
    let marks = replays_across::<Coast>(
        content(&route()),
        |s| {
            s.now(ship(1, STAR, at, [0; 4]));
            s.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().angular = [0, 0, ANGULAR_MAX - 2_419_355 + 1]);
        },
        |_, _| vec![],
        3,
        1,
    );
    assert!(marks.iter().all(|m| (m.0, m.1, m.2) == (STAR, 1, 1)));
}
