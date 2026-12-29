//! WP-F5 PR 2 at the world level (`docs/work-packages/WP-F5-gravity-atmosphere.md` §8 "PR 2"): the density law in the
//! sample; free fall and terminal speed (F0 acceptance) against the unquantised oracle; the hold in air; the cases that
//! need the integrator (the half-mm/s boundary, the rotated clamp); the capability query in air; the seam's free fall,
//! hover and damping under both models, surviving a restore at every tick. Synthetic and always on: the Golem-like
//! fixture on the Hurston-like route; the archive runs the same checks on the real ships (`scviewer-core/tests/aero_live.rs`).
#[path = "support/bodies.rs"]
mod bodies;
#[path = "support/sim.rs"]
mod sim;
#[path = "support/aero_oracle.rs"]
mod oracle;
#[path = "support/aero_acceptance.rs"]
mod aero_acceptance;

use aero_acceptance::*;
use bodies::*;
use oracle::Fixed;
use sim::*;
use std::sync::Arc;
use uc_protocol::PersistId;
use uc_rules::{
    Code, Content, Kind,
    flight::{Demand, Environment, FlightModel, Kinematics, Linear, Mode, Params, Quat, Reference, Substitute},
    position::{self, Exact},
};

const R_MM: i64 = 1_000_000_000;

/// The route with a second ship asset: the Golem-like glider (no thrusters), ordinal 1.
fn with_glider(frames: &[F]) -> Arc<Content> {
    with_ships(frames, &[flight(), glider(flight())])
}
fn with_ships(frames: &[F], flights: &[uc_pack::flight::Flight]) -> Arc<Content> {
    use uc_pack::{Body, Bundle, Pack, Section};
    let mut sections = vec![];
    for (i, f) in flights.iter().enumerate() {
        let id = format!("ship{i}");
        sections.push(Section::new(&id, Body::Vehicle(Pack { frame: id.clone(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] })));
        sections.push(Section::new(&id, Body::Flight(f.clone())));
        sections.push(Section::new(&id, Body::Quantum(quantum())));
    }
    sections.push(Section::new("route", Body::World(section(frames))));
    Arc::new(Content::new(uc_rules::landing::with_inert_sections(Bundle { sections }), [7; 32], &uc_rules::Requirements::rules()).unwrap())
}
/// A body position on Hurston's +Z axis at `h_um` above the datum, s-units.
fn pole(h_um: i64) -> Exact {
    position::from_um([0, 0, R_MM * 1_000 + h_um])
}

// ---- Density (§4.2 steps 3–5, row F5-10) ----

/// The independent oracle: `p₀ · 101,325 ÷ (287.058 · T) · ((1 − t) exp(−h ÷ H) + t p₀ (1 − h ÷ top))` in 256-bit
/// fixed point, mg/m³, for an altitude up to the top.
fn density_oracle(h_um: i64, falloff: f32) -> f64 {
    let p0 = Fixed::from_f64(f64::from(0.9f32));
    let t = Fixed::from_f64(f64::from(323.15f32));
    let rho0 = p0.mul(&Fixed::int(101_325)).div(&Fixed::ratio(287_058, 1_000).mul(&t));
    let h_scale = Fixed::int(80_000).div(&p0.div(&Fixed::ratio(1, 10_000)).ln());
    let e = Fixed::ratio(h_um.into(), 1_000_000).div(&h_scale).neg().exp();
    let lin = p0.mul(&Fixed::ratio((80_000_000_000 - h_um).into(), 80_000_000_000));
    let t = Fixed::from_f64(falloff.into());
    rho0.mul(&Fixed::int(1).sub(&t).mul(&e).add(&t.mul(&lin))).to_f64() * 1e6
}

#[test]
fn the_density_law_in_the_sample() {
    let c = content(&route());
    let mut s = Sim::<Reference>::on(c.clone());
    s.step(&[body(1, HURSTON, [0; 3])]);
    let mut at = |h_um: i64| {
        s.place(1, pole(h_um), [0; 3]);
        s.env(1)
    };
    // The datum, Lorville's 866 m, 10 km and the top: within half a mg/m³ (row F5-10) and binary64's last digits of the
    // oracle, and the brief's values (0.98307, 0.89080, 0.31500 kg/m³ and 109 mg/m³).
    // Each brief value is compared to its printed precision (half its last digit) and the integer's half mg/m³.
    for (h_um, brief, printed) in [(0, 983_070.0, 5.0), (866_000_000, 890_800.0, 5.0), (10_000_000_000, 315_000.0, 5.0), (80_000_000_000, 109.23, 0.005)] {
        let e = at(h_um);
        assert!(e.in_atmosphere);
        let want = density_oracle(h_um, 0.0);
        assert!((e.density as f64 - want).abs() <= 0.5 + want * 1e-14, "h {h_um} µm: {} vs {want}", e.density);
        assert!((e.density as f64 - brief).abs() <= printed + 0.5, "h {h_um} µm: {} vs the brief's {brief}", e.density);
    }
    // At h = 0 exactly ρ₀ rounded: exp(−0) is 1.
    let rho0 = c.body(HURSTON).unwrap().atmosphere.unwrap().surface_density();
    assert_eq!(at(0).density, libm::round(rho0 * 1e6) as i64);
    assert_eq!(at(0).density, 983_072);
    // Below the datum the altitude is clamped to 0.
    assert_eq!(at(-1_000_000_000).density, 983_072);
    assert_eq!(at(-1).density, 983_072);
    // At the top: the 10⁻⁴ atm density; one µm above: 0, outside the atmosphere.
    let top = at(80_000_000_000);
    assert!(top.in_atmosphere && top.density == 109, "{top:?}");
    let above = at(80_000_000_001);
    assert!(!above.in_atmosphere && above.density == 0 && above.wind == [0; 3], "{above:?}");
    // A tie-free check of the rounding: the density decreases with altitude, one µm at a time near the top.
    assert!(at(79_999_999_999).density >= 109);
}

/// The client's law between the exponential and the linear profile (§4.2): game 5.0's planets have `t` = 0.5.
#[test]
fn the_density_law_with_a_linear_part() {
    for t in [0.5f32, 1.0] {
        let mut w = section(&route());
        let raw = uc_pack::world::Raw::F32 { bits: t.to_bits() };
        let falloff = w.bodies[0].pressure_linear_falloff.as_mut().unwrap();
        (falloff.raw, falloff.si) = (Some(raw), raw.scaled(1_000_000).unwrap());
        let mut s = Sim::<Reference>::on(content_with(w, flight()).unwrap());
        s.step(&[body(1, HURSTON, [0; 3])]);
        let mut at = |h_um: i64| {
            s.place(1, pole(h_um), [0; 3]);
            s.env(1)
        };
        for h_um in [0, 866_000_000, 10_000_000_000, 40_000_000_000, 79_999_999_999, 80_000_000_000] {
            let (e, want) = (at(h_um), density_oracle(h_um, t));
            assert!(e.in_atmosphere && (e.density as f64 - want).abs() <= 0.5 + want * 1e-14, "t {t}, h {h_um} µm: {} vs {want}", e.density);
        }
        // At the datum p₀ (1 + (p₀ − 1) t): 0.95 and 0.9 of the exponential law's 983,072 mg/m³.
        assert_eq!(at(0).density, if t == 0.5 { 933_918 } else { 884_765 });
        assert!(!at(80_000_000_001).in_atmosphere);
    }
}

/// §4.2's admitted extreme (review r10): the datum of a 1,000 atm, 1 K body samples 352,977,447,066 mg/m³.
#[test]
fn the_density_bound_at_the_admitted_extreme() {
    let mut frames = route();
    if let Some(b) = frames[2].body.as_mut() {
        b.pressure_bits = 1_000f32.to_bits();
    }
    let mut w = section(&frames);
    let t = w.bodies[0].base_temperature.as_mut().unwrap();
    t.raw = Some(uc_pack::world::Raw::F32 { bits: 1f32.to_bits() });
    t.si = 1_000;
    let c = content_with(w, flight()).unwrap();
    let mut s = Sim::<Reference>::on(c);
    s.step(&[body(1, HURSTON, [0, 0, R_MM])]);
    assert_eq!(s.env(1).density, 352_977_447_066);
}

// ---- Free fall and terminal speed (F0 acceptance) ----

#[test]
fn free_fall_from_one_km_tracks_the_unquantised_law() {
    let c = with_glider(&route());
    let r = free_fall(c.clone(), 1, HURSTON, 1_000_000);
    // Reported beside the continuous law's constant-density closed form at the datum (not gating).
    let fall = Fall::of(&c, HURSTON, &glider(flight()));
    let vt0 = fall.terminal(&Fixed::int(0)).to_f64();
    let t = r.ticks as f64 / 60.0;
    println!(
        "free fall: {} ticks ({t:.2} s) to the datum, final speed {:.4} m/s; terminal at the datum {vt0:.4} m/s, \
         v_t tanh(g t / v_t) = {:.4} m/s; largest error {:.0} v-units, final budget {:.0}",
        r.ticks,
        r.final_speed_m_s,
        vt0 * (9.81 * t / vt0).tanh(),
        r.max_error_v,
        r.budget_v
    );
    assert!((r.final_speed_m_s - 34.6).abs() < 1.0, "close to terminal speed at the datum");
}

#[test]
fn terminal_speed_changes_by_no_more_than_the_rounding() {
    let c = with_glider(&route());
    for h_mm in [0, 100_000, 1_000_000, 9_000_000] {
        let (vt, change) = terminal_tick(c.clone(), 1, HURSTON, h_mm);
        println!("terminal speed at {} m: {vt:.4} m/s; one tick changed it by {change} v-units", h_mm / 1_000);
        if h_mm == 0 {
            assert!((vt - 34.6).abs() < 0.05, "§5.3's 34.6 m/s at the datum: {vt}");
        }
        if h_mm == 1_000_000 {
            assert!((vt - 36.6).abs() < 0.05, "§5.3's 36.6 m/s at 1 km: {vt}");
        }
    }
}

/// §8: a long fall through a synthetic constant-density atmosphere converges to `v_t` and stays within the budget for
/// 600 ticks. The budget: the airspeed's 1 mm/s bins put the discrete fixed point within half a bin of a bin edge that
/// lies within half a bin of `v_t`, and each tick moves the velocity by at most the drag's change across one bin
/// (`2 g ÷ v_t` per m/s) and the rounding: `60,000 + ⌈2 g · 1 mm/s ÷ v_t⌉ + 2` v-units.
#[test]
fn a_long_fall_at_constant_density_converges_to_terminal_speed() {
    let p = Params::decode(&glider(flight())).unwrap();
    let env = Environment { gravity: [0, 0, -9_810_000], in_atmosphere: true, density: 983_072, wind: [0; 3] };
    let c = with_glider(&route());
    let fall = Fall::of(&c, HURSTON, &glider(flight()));
    let vt = fall.terminal(&Fixed::int(0)).to_f64() * V_PER_M_S;
    let budget = 60_000.0 + (2.0 * 9.81 * 1e-3 / (vt / V_PER_M_S) * 1e6).ceil() + 2.0;
    let mut v = [0i64; 3];
    let step = |v: [i64; 3]| {
        let k = Kinematics { position: [0; 3], orientation: Quat::IDENTITY, matrix: Quat::IDENTITY.matrix(), velocity: v, angular: [0; 3] };
        match <Reference as FlightModel>::step(&p, &(), &k, &Demand::ZERO, &env).linear {
            Linear::Change(dv) => std::array::from_fn(|i| v[i] + dv[i] + env.gravity[i]),
            Linear::Hold => v,
        }
    };
    for _ in 0..6_000 {
        v = step(v);
    }
    for t in 0..600 {
        v = step(v);
        assert_eq!((v[0], v[1]), (0, 0));
        assert!((-(v[2] as f64) - vt).abs() <= budget, "tick {t}: {} vs {vt}", -v[2]);
    }
}

// ---- The hold in air ----

#[test]
fn the_golem_like_ship_holds_at_its_scm_target_in_air_and_slows_by_the_excess_of_drag() {
    let c = with_glider(&route());
    hold_in_air(c, 0, HURSTON, 1_000_000, 600);
    // A main thruster too weak for the drag at SCM speed: 1 m/s² against about 5.9 m/s² of drag.
    let mut weak = flight();
    for t in &mut weak.thrusters {
        if t.port == "main" {
            t.capacity_mn = 69_217_000;
        }
    }
    let c = with_ships(&route(), &[weak]);
    let lost = slows_by_the_excess(c, 0, HURSTON, 1_000_000, 120);
    assert!(lost > 0);
}

/// The capability query in air (WP-F4 §1; §5.4): at zero airspeed the law gives no force, so `hover` (the VTOL
/// question) is the exact gravity test, the same in air as in vacuum, and `min_flying_speed` is zero.
#[test]
fn the_capability_query_in_air_is_the_gravity_test() {
    let c = with_glider(&route());
    let mut s = Sim::<Reference>::on(c);
    s.step(&[create(1, Kind::Ship, HURSTON, [0, 0, R_MM + 500_000], [0; 3], [0; 4]), {
        let mut op = create(2, Kind::Ship, HURSTON, [0, 0, R_MM + 500_000], [0; 3], [0; 4]);
        if let uc_rules::Op::Create(c) = &mut op {
            c.content = 1;
        }
        op
    }]);
    for (id, hovers) in [(1, true), (2, false)] {
        let env = s.env(id);
        assert!(env.in_atmosphere && env.density > 0);
        let caps = s.w.capabilities(PersistId(id), s.tick, &env).unwrap();
        assert_eq!(caps.hover, hovers, "ship {id}");
        assert_eq!(caps.min_flying_speed, 0);
        let vacuum = Environment { in_atmosphere: false, density: 0, ..env };
        assert_eq!(s.w.capabilities(PersistId(id), s.tick, &vacuum).unwrap(), caps, "the air changes nothing at rest");
    }
}

// ---- The integrator's cases: a light ship in still air with no gravity ----

/// A route whose body has no gravity (its atmosphere unchanged), and a light synthetic glider: 1 g, base drag 10⁴, no
/// lift, no thrust.
fn still_air() -> Arc<Content> {
    let mut frames = route();
    frames[2].body.as_mut().unwrap().gravity_um_s2 = 0;
    let mut light = glider(flight());
    light.mass_g = 1;
    light.aero.base_lift_ppm = 0;
    light.aero.base_drag_ppm = 10_000_000_000;
    with_ships(&frames, &[light])
}

/// Review r5: at airspeeds of 29,999, 30,000 and 30,001 v-units along X, the first rounds to 0 mm/s and gets no drag; the
/// other two round to 1 mm/s, their drag is clamped to the lattice airflow, and each ends at exactly 0, never −29,999.
#[test]
fn the_half_mm_s_boundary_after_integration() {
    let c = still_air();
    for (u, after) in [(29_999, 29_999), (30_000, 0), (30_001, 0), (-30_000, 0), (-29_999, -29_999)] {
        let mut s = Sim::<Reference>::on(c.clone());
        s.step(&[create(1, Kind::Ship, HURSTON, [0, 0, R_MM + 1_000], [0; 3], [0; 4])]);
        let pos = s.e(1).pos;
        s.place(1, pos, [u, 0, 0]);
        assert_eq!(s.env(1).gravity, [0; 3]);
        s.step(&[]);
        assert_eq!(s.e(1).vel, [after, 0, 0], "airspeed {u}");
    }
}

/// Review r6: at 30° yaw, a parent airflow of (41,962, 47,321, 0) v-units is (60,001, 20,000, 0) in body axes and
/// (1, 0, 0) mm/s for the force; drag strong enough to stop body X leaves body Y untouched, and the parent velocity
/// ends at about (−10,000, 17,321, 0): the body-axis guarantee holds, the parent's is not claimed.
#[test]
fn the_rotated_clamp_reverses_the_parent_airflow_as_stated() {
    let c = still_air();
    let mut s = Sim::<Reference>::on(c);
    s.step(&[create(1, Kind::Ship, HURSTON, [0, 0, R_MM + 1_000], [0; 3], raw([0.0, 0.0, 1.0], 30.0))]);
    let pos = s.e(1).pos;
    s.place(1, pos, [41_962, 47_321, 0]);
    let m = s.e(1).orientation.matrix();
    let u = m.rotate_t([41_962, 47_321, 0]);
    assert_eq!(u, [60_001, 20_000, 0]);
    s.step(&[]);
    let r = m.rotate([-60_001, 0, 0]);
    let want = [41_962 + r[0], 47_321 + r[1], 0].map(|v| v as i64);
    assert_eq!(s.e(1).vel, want, "drag −60,001 on body X, nothing on body Y");
    assert!((want[0] + 10_000).abs() <= 2 && (want[1] - 17_321).abs() <= 2, "{want:?}");
}

// ---- The seam: both models, restored at every tick ----

/// Run `ticks` ticks from `first` under model `M`, restoring from the world's own encoding before every tick, and
/// compare each tick's state hash with the uninterrupted run's.
fn survives_restore_at_every_tick<M: FlightModel>(c: Arc<Content>, first: Vec<uc_rules::Op>, ticks: u64) -> Vec<[u8; 32]> {
    let mut a = Sim::<M>::on(c.clone());
    a.step(&first);
    let mut hashes = vec![a.w.state_hash()];
    for _ in 1..ticks {
        let mut b = Sim::<M> { w: uc_rules::World::restore(c.clone(), a.w.seed(), &a.w.encode(), a.tick).unwrap(), tick: a.tick };
        a.step(&[]);
        b.step(&[]);
        assert_eq!(b.w.state_hash(), a.w.state_hash(), "restored before tick {}", a.tick);
        hashes.push(a.w.state_hash());
    }
    hashes
}

#[test]
fn free_fall_hover_and_damping_cross_the_seam_and_survive_restore() {
    let c = with_glider(&route());
    let glider_at = |id: u64, h_mm: i64| {
        let mut op = create(id, Kind::Ship, HURSTON, [0, 0, R_MM + h_mm], [0; 3], [0; 4]);
        if let uc_rules::Op::Create(c) = &mut op {
            c.content = 1;
        }
        op
    };
    // A glider falling, a ship hovering in still air, a ship moving through air.
    let first = || vec![glider_at(1, 1_000_000), create(2, Kind::Ship, HURSTON, [0, 0, R_MM + 500_000], [0; 3], [0; 4]), create(3, Kind::Ship, HURSTON, [5_000_000, 0, R_MM + 300_000], [40_000, 0, 0], [0; 4])];
    let r = survives_restore_at_every_tick::<Reference>(c.clone(), first(), 240);
    let s = survives_restore_at_every_tick::<Substitute>(c.clone(), first(), 240);
    assert_ne!(r.last(), s.last(), "the two models differ in air");
    // The substitute's glider falls slower than free fall and its hover holds exactly in still air.
    let mut sub = Sim::<Substitute>::on(c);
    sub.step(&first());
    let hover = sub.e(2).clone();
    sub.run(239);
    assert!(sub.e(1).vel[2] < 0, "it falls");
    assert_eq!((sub.e(2).pos, sub.e(2).vel), (hover.pos, [0; 3]), "still-air hover holds");
    assert!(sub.e(3).vel[0] < 40_000 * 60_000, "the air damps the moving ship");
}

#[test]
fn a_ship_at_rest_in_still_air_holds_under_both_models() {
    let c = with_glider(&route());
    let mut a = Sim::<Reference>::on(c.clone());
    let mut b = Sim::<Substitute>::on(c);
    let op = create(1, Kind::Ship, HURSTON, [0, 0, R_MM + 100_000], [0; 3], [0; 4]);
    assert_eq!(a.step(&[op.clone()]), vec![Code::Applied]);
    assert_eq!(b.step(&[op]), vec![Code::Applied]);
    let start = a.e(1).pos;
    for _ in 0..600 {
        a.step(&[]);
        b.step(&[]);
        assert!(a.env(1).density > 0);
        for s in [&a.e(1), &b.e(1)] {
            assert_eq!((s.pos, s.vel), (start, [0; 3]));
        }
    }
    let _ = Mode::Scm;
}

/// WP-F5 §8 "Cost" with aerodynamics: stages 2–6 for 1,000 ships flying through Hurston's air 1 km up (piloted at half
/// SCM forward in 1,000 headings, so every tick evaluates the law with its curves), µs per entity-tick, mean and p99.
/// Run in release on each target:
/// `cargo test --release -p uc-rules --test atmosphere -- --ignored --nocapture step_cost`.
#[test]
#[ignore]
fn step_cost_with_1000_ships_flying_in_air() {
    use uc_rules::{Incarnation, Op};
    let c = with_glider(&route());
    let mut s = Sim::<Reference>::on(c);
    let ops: Vec<Op> = (0..1000u64)
        .map(|i| create(i + 1, Kind::Ship, HURSTON, [i as i64 * 100_000, 0, R_MM + 1_000_000], [100_000, 0, 0], raw([0.0, 0.0, 1.0], i as f64 * 0.36)))
        .collect();
    s.step(&ops);
    let inc = |i: u64| Incarnation { entity: PersistId(i), generation: 1 };
    for i in 1..=1000 {
        assert_eq!(s.now(Op::Pilot { ship: inc(i), actor: 7, epoch: 1 }), Code::Applied);
    }
    let demand = |i: u64| Op::Demand {
        ship: inc(i),
        pilot: 7,
        epoch: 1,
        demand: Demand { linear: [500_000, 0, 0], angular: [0; 3], mode: Mode::Scm },
        hold: 600,
    };
    let mut samples = Vec::with_capacity(2_000);
    for t in 0..2_000 {
        s.tick += 1;
        if t % 500 == 0 {
            for i in 1..=1000 {
                s.w.apply(&demand(i), uc_protocol::Tick(s.tick));
            }
        }
        let start = std::time::Instant::now();
        s.w.advance(uc_protocol::Tick(s.tick));
        samples.push(start.elapsed().as_secs_f64() * 1e6 / 1000.0);
    }
    assert!((1..=1000).all(|i| s.env(i).density > 0 && s.e(i).vel != [0; 3]), "every ship flies in air");
    let mean = samples.iter().sum::<f64>() / samples.len() as f64;
    samples.sort_by(f64::total_cmp);
    let p99 = samples[samples.len() * 99 / 100];
    println!("UCRULES_F5_AERO_STEP_COST ships=1000 ticks=2000 us_per_entity_tick mean={mean:.4} p99={p99:.4}");
}

/// WP-F5 §8 "Unused fields": changing carried (C) leaves changes the section's digest but no rules outcome. The
/// Golem-like ship and glider fly the same ticks (a fall, a cruise at SCM, a hover) with `stallSpeedModifier`, a jerk
/// time, a capacitor curve and a thruster's gimbal changed, and every tick's state hash is the same.
#[test]
fn a_carried_leaf_changes_no_outcome() {
    use uc_pack::flight::ext::{NonNeg, Signed};
    let changed = |mut f: uc_pack::flight::Flight| {
        let ext = f.ext.as_mut().unwrap();
        ext.ifcs.atmospheric_flight.aerodynamics.stall_speed_modifier = NonNeg(2.5f32.to_bits());
        ext.ifcs.jerk_profile.lin_jerk_time = [NonNeg(0.25f32.to_bits()); 3];
        ext.ifcs.afterburner.capacitor_usage.input_output_mapping.points.0[1][1] = Signed(0.75f32.to_bits());
        if let Some(t) = ext.thrusters.0.first_mut() {
            t.gimbal.yaw_axis.angle_max = Signed(45f32.to_bits());
        }
        f
    };
    let a = with_ships(&route(), &[flight(), glider(flight())]);
    let b = with_ships(&route(), &[changed(flight()), changed(glider(flight()))]);
    let digest = |c: &Content, i: u32| {
        let s = c.bundle().sections.iter().filter(|s| s.body.kind() == uc_pack::Kind::Flight).nth(i as usize).unwrap();
        s.digest().unwrap()
    };
    assert_ne!(digest(&a, 0), digest(&b, 0));
    let ops = || {
        let glider_op = {
            let mut op = create(1, Kind::Ship, HURSTON, [0, 0, R_MM + 1_000_000], [0; 3], [0; 4]);
            if let uc_rules::Op::Create(c) = &mut op {
                c.content = 1;
            }
            op
        };
        vec![
            glider_op,
            create(2, Kind::Ship, HURSTON, [3_000_000, 0, R_MM + 1_000_000], [203_000, 0, 0], [0; 4]),
            create(3, Kind::Ship, HURSTON, [-3_000_000, 0, R_MM + 500_000], [0; 3], [0; 4]),
        ]
    };
    let (mut x, mut y) = (Sim::<Reference>::on(a), Sim::<Reference>::on(b));
    x.step(&ops());
    y.step(&ops());
    for _ in 0..240 {
        assert_eq!(x.w.state_hash(), y.w.state_hash(), "tick {}", x.tick);
        x.step(&[]);
        y.step(&[]);
    }
}
