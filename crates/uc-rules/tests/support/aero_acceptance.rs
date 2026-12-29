//! WP-F5 §8 PR 2's acceptance runs, shared by the always-on synthetic tests (`atmosphere.rs`, the Golem-like fixture)
//! and the archive-gated runs on the real Golem, C2 and Gladius (`scviewer-core/tests/aero_live.rs`), so both assert the
//! same things: the free fall against an unquantised trajectory within a budget predicted before the run, terminal
//! speed, and the hold in air. Needs `sim` and `oracle` (`aero_oracle.rs`) at the crate root.
#![allow(dead_code)]
use crate::oracle::{self, Coeffs, Fixed};
use crate::sim::*;
use std::sync::Arc;
use uc_pack::flight::{Flight, ext::List};
use uc_protocol::PersistId;
use uc_rules::{
    Content, Incarnation, Op,
    flight::{Demand, Mode, envelope::Envelope, num},
};

/// v-units per m/s.
pub const V_PER_M_S: f64 = 60_000_000.0;
/// One tick, s.
pub const DT: f64 = 1.0 / 60.0;

/// The flight with no thrusters: the controller can apply nothing (WP-F5 §8 "Free fall").
pub fn glider(mut f: Flight) -> Flight {
    f.thrusters.clear();
    if let Some(ext) = f.ext.as_mut() {
        ext.thrusters = List(vec![]);
    }
    f
}

/// The curve's value at a knot or beyond an end, exactly (ppm): the free fall evaluates its curves only there.
fn at_knot(points: &[[i64; 2]], x: i64) -> i64 {
    let knots: Vec<[i64; 2]> = points.iter().skip(1).step_by(3).copied().collect();
    if x <= knots[0][0] {
        return knots[0][1];
    }
    if x >= knots[knots.len() - 1][0] {
        return knots[knots.len() - 1][1];
    }
    knots.iter().find(|k| k[0] == x).unwrap_or_else(|| panic!("x = {x} ppm is not a knot: the oracle needs knots"))[1]
}

/// The law of a vertical fall in exact constants (WP-F5 §3.2, §4.2, §5.3): with `u = (0, 0, −v)`, α = π/2 and β = 0, so
/// `C_L = P(1) · maxPitchLift + Y(0) · maxYawLift` and the drag coefficient `(baseDrag + (C_L · liftMultiplier)² ÷ k² +
/// P_d(1) · maxPitchDrag + Y_d(0) · maxYawDrag) · dragMultiplier` (the bracket is non-negative here); each per unit `q`.
pub struct Fall {
    /// m/s², signed (negative inward).
    pub g: Fixed,
    pub rho0: Fixed,
    /// m.
    pub h_scale: Fixed,
    /// The linear part of the pressure law (WP-F5 §4.2): `t`, `t · p₀`, and the top, m.
    pub t: Fixed,
    pub t_p0: Fixed,
    pub top: Fixed,
    /// The lift coefficient times the lift multiplier ÷ mass, per Pa (m/s² per Pa).
    pub lift_per_q: Fixed,
    /// The drag coefficient ÷ mass, per Pa.
    pub drag_per_q: Fixed,
}
fn ppm(v: i64) -> Fixed {
    Fixed::ratio(v.into(), 1_000_000)
}
impl Fall {
    pub fn of(c: &Content, body: u32, f: &Flight) -> Fall {
        let k = Coeffs::of(f);
        let rule = c.body(body).expect("a body");
        let air = rule.atmosphere.expect("an atmosphere");
        let p0 = Fixed::from_f64(f64::from(f32::from_bits(air.p0_bits)));
        let t = Fixed::from_f64(f64::from(f32::from_bits(air.t_base_bits)));
        let falloff = Fixed::from_f64(f64::from(f32::from_bits(air.falloff_bits)));
        let rho0 = p0.mul(&Fixed::int(101_325)).div(&Fixed::ratio(287_058, 1_000).mul(&t));
        let top = Fixed::ratio(rule.atmosphere_height_um.into(), 1_000_000);
        let h_scale = top.div(&p0.div(&Fixed::ratio(1, 10_000)).ln());
        let mass = Fixed::ratio(k.mass_g.into(), 1_000);
        let cl = ppm(at_knot(&k.pitch_lift, 1_000_000)).mul(&ppm(k.max_pitch_lift)).add(&ppm(at_knot(&k.yaw_lift, 0)).mul(&ppm(k.max_yaw_lift)));
        let clm = cl.mul(&ppm(k.lift_mult));
        let kk = ppm(k.k);
        let bracket = ppm(k.base_drag)
            .add(&clm.mul(&clm).div(&kk.mul(&kk)))
            .add(&ppm(at_knot(&k.pitch_drag, 1_000_000)).mul(&ppm(k.max_pitch_drag)))
            .add(&ppm(at_knot(&k.yaw_drag, 0)).mul(&ppm(k.max_yaw_drag)));
        assert!(bracket.0 >= Fixed::int(0).0, "a positive drag bracket");
        Fall {
            g: Fixed::ratio(rule.surface_gravity_um_s2.into(), 1_000_000),
            rho0,
            h_scale,
            t_p0: falloff.mul(&p0),
            t: falloff,
            top,
            lift_per_q: clm.div(&mass),
            drag_per_q: bracket.mul(&ppm(k.drag_mult)).div(&mass),
        }
    }
    pub fn rho(&self, h: &Fixed) -> Fixed {
        let e = h.div(&self.h_scale).neg().exp();
        let lin = Fixed::int(1).sub(&h.div(&self.top));
        self.rho0.mul(&Fixed::int(1).sub(&self.t).mul(&e).add(&self.t_p0.mul(&lin)))
    }
    /// The vertical acceleration at altitude `h` and vertical velocity `v` (negative falling), m/s².
    pub fn accel(&self, h: &Fixed, v: &Fixed) -> Fixed {
        let q = Fixed::ratio(1, 2).mul(&self.rho(h)).mul(&v.mul(v));
        // Drag opposes the airflow (up while falling); lift is along body +Z.
        let drag = self.drag_per_q.mul(&q);
        let drag = if v.0 < Fixed::int(0).0 { drag } else { drag.neg() };
        self.g.add(&drag).add(&self.lift_per_q.mul(&q))
    }
    /// The terminal speed at `h` (m/s): `√(−2 g ÷ ((C_D + C_L) ρ(h)))` per mass, for a fall whose lift adds to drag.
    pub fn terminal(&self, h: &Fixed) -> Fixed {
        let per_q = self.drag_per_q.add(&self.lift_per_q);
        Fixed::int(2).mul(&self.g.neg()).div(&per_q.mul(&self.rho(h))).sqrt()
    }
    /// The run's rounding per tick at speed `s` (m/s) and altitude `h` (§8's budget: rows F5-1, F5-2, F5-7, F5-8,
    /// F5-10), in v-units: the airspeed's half mm/s (squared into q), half a mg/m³ of density, the altitude's half µm,
    /// half a v-unit per rounded term, and 10⁻¹² of the terms for binary64.
    pub fn delta(&self, h: f64, s: f64) -> f64 {
        let rho = self.rho(&Fixed::from_f64(h.max(0.0))).to_f64();
        let k = (self.drag_per_q.to_f64() + self.lift_per_q.to_f64().abs()) * 0.5; // m/s² per (ρ · (m/s)²)
        let e = 0.000_5;
        let a = k * rho * s * s;
        let f57 = k * rho * ((s + e).powi(2) - s * s);
        let f510 = k * 0.5e-6 * (s + e).powi(2);
        let alt = a * (0.5003e-6 / self.h_scale.to_f64());
        (f57 + f510 + alt + 1e-12 * a) * 1e6 + 1.0 + 1e-6
    }
}

/// The free fall's result.
#[derive(Debug)]
pub struct FreeFallReport {
    pub ticks: u64,
    pub final_speed_m_s: f64,
    pub max_error_v: f64,
    pub budget_v: f64,
}

/// WP-F5 §8 "Free fall" (F0 acceptance): ship asset `ordinal` (with no thrusters) starts level and at rest on `body`'s
/// +Z axis, `height_mm` above its datum, and falls to the datum. The oracle integrates the laws tick by tick in the
/// integrator's order (velocity, then position by the new velocity) in 256-bit fixed point, with no lattice and no F5-8;
/// the budget is predicted from the oracle's own trajectory before the run; the run's vertical velocity is within it
/// at every tick, and its horizontal velocity stays exactly zero.
pub fn free_fall(c: Arc<Content>, ordinal: u32, body: u32, height_mm: i64) -> FreeFallReport {
    let flight = c.flight(ordinal).expect("a flight section").clone();
    assert!(flight.thrusters.is_empty(), "the free fall's ship has no thrusters");
    let fall = Fall::of(&c, body, &flight);
    let r_um = c.body(body).unwrap().terrain_radius_um;
    // The oracle's trajectory and the budget, before the run.
    let (mut h, mut v) = (Fixed::ratio(height_mm.into(), 1_000), Fixed::int(0));
    let (mut e_v, mut e_h) = (0.0f64, 0.0f64);
    let mut track = vec![];
    let dt = Fixed::ratio(1, 60);
    while h.0 > Fixed::int(0).0 {
        let (hf, vf) = (h.to_f64(), v.to_f64());
        let a = fall.accel(&h, &v);
        let delta = fall.delta(hf, vf.abs());
        // Coupling through the density's slope (the drag's contraction in v keeps a velocity error from growing).
        let drag = (fall.drag_per_q.to_f64() + fall.lift_per_q.to_f64().abs()) * 0.5 * fall.rho(&h).to_f64() * vf * vf;
        e_v += delta + drag / fall.h_scale.to_f64() * e_h * DT * V_PER_M_S;
        v = v.add(&a.mul(&dt));
        h = h.add(&v.mul(&dt));
        e_h += e_v / V_PER_M_S * DT + 1e-6;
        track.push((v.to_f64() * V_PER_M_S, e_v));
        assert!(track.len() < 1_000_000, "never landed");
    }
    // The run.
    let mut s = Sim::<uc_rules::Reference>::on(c);
    let ship = Op::Create(uc_rules::Create {
        id: Some(PersistId(1)),
        kind: uc_rules::Kind::Ship,
        frame: body,
        content: ordinal,
        pos_mm: [0, 0, r_um / 1_000 + height_mm],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    s.step(&[ship]);
    let mut max_error = 0.0f64;
    let mut ticks = 0;
    for (k, &(want, budget)) in track.iter().enumerate() {
        if k > 0 {
            s.step(&[]);
        }
        let e = s.e(1);
        assert_eq!(e.frame, body);
        assert_eq!((e.vel[0], e.vel[1]), (0, 0), "a vertical fall at tick {}", s.tick);
        let err = (e.vel[2] as f64 - want).abs();
        assert!(err <= budget, "tick {}: velocity {} v-units, the oracle {want:.1}, error {err:.1} > budget {budget:.1}", s.tick, e.vel[2]);
        max_error = max_error.max(err);
        ticks = s.tick;
    }
    let final_speed = -(s.e(1).vel[2] as f64) / V_PER_M_S;
    FreeFallReport { ticks, final_speed_m_s: final_speed, max_error_v: max_error, budget_v: track.last().unwrap().1 }
}

/// WP-F5 §8 "Terminal speed" (F0 acceptance): the same ship started at the law's terminal speed `v_t(h)`, `height_mm`
/// above the datum, changes velocity in one tick by no more than the rounding budget (that tick's `delta` and the
/// start's rounding to a whole v-unit). Returns `(v_t m/s, the change in v-units)`.
pub fn terminal_tick(c: Arc<Content>, ordinal: u32, body: u32, height_mm: i64) -> (f64, i64) {
    let flight = c.flight(ordinal).expect("a flight section").clone();
    let fall = Fall::of(&c, body, &flight);
    let h = Fixed::ratio(height_mm.into(), 1_000);
    let vt = fall.terminal(&h).to_f64();
    let r_um = c.body(body).unwrap().terrain_radius_um;
    let mut s = Sim::<uc_rules::Reference>::on(c);
    s.step(&[Op::Create(uc_rules::Create {
        id: Some(PersistId(1)),
        kind: uc_rules::Kind::Ship,
        frame: body,
        content: ordinal,
        pos_mm: [0, 0, r_um / 1_000 + height_mm],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    })]);
    let start = -(vt * V_PER_M_S).round() as i64;
    let pos = s.e(1).pos;
    s.place(1, pos, [0, 0, start]);
    s.step(&[]);
    let change = s.e(1).vel[2] - start;
    // One tick's budget, plus the start's half v-unit carried through the drag's slope (2 g ÷ v_t per m/s).
    let budget = fall.delta(height_mm as f64 / 1_000.0, vt) + 0.5 * (2.0 * 9.81 / vt) * DT + 1.0;
    assert!((change as f64).abs() <= budget, "terminal speed {vt} m/s: a change of {change} v-units > {budget}");
    (vt, change)
}

/// WP-F5 §8 "The hold in air": ship asset `ordinal` at its SCM target, level, along +X on `body`'s pole `height_mm` above
/// the datum, demanding full SCM forward: it holds exactly for `ticks` ticks (velocity unchanged, `Linear::Hold`), and each
/// tick its applied linear fractions are the compensation of the sample's gravity and the aerodynamics (computed by the
/// oracle), `(−g_b − a_b) ÷ limit`, truncated.
pub fn hold_in_air(c: Arc<Content>, ordinal: u32, body: u32, height_mm: i64, ticks: u64) {
    let flight = c.flight(ordinal).expect("a flight section").clone();
    let coeffs = Coeffs::of(&flight);
    let p = Envelope::decode(&flight).unwrap();
    let r_um = c.body(body).unwrap().terrain_radius_um;
    let mut s = Sim::<uc_rules::Reference>::on(c);
    let scm_mm = p.scm_speed / 60_000;
    assert_eq!(scm_mm * 60_000, p.scm_speed, "an SCM speed in whole mm/s");
    let inc = Incarnation { entity: PersistId(1), generation: 1 };
    let demand = Op::Demand { ship: inc, pilot: 7, epoch: 1, demand: Demand { linear: [1_000_000, 0, 0], angular: [0; 3], mode: Mode::Scm }, hold: 1 };
    s.step(&[
        Op::Create(uc_rules::Create {
            id: Some(PersistId(1)),
            kind: uc_rules::Kind::Ship,
            frame: body,
            content: ordinal,
            pos_mm: [0, 0, r_um / 1_000 + height_mm],
            vel_mm_s: [scm_mm, 0, 0],
            orientation: [0; 4],
        }),
        Op::Pilot { ship: inc, actor: 7, epoch: 1 },
        demand.clone(),
    ]);
    let v0 = s.e(1).vel;
    assert_eq!(v0, [p.scm_speed, 0, 0]);
    for _ in 0..ticks {
        let env = s.env(1);
        assert!(env.in_atmosphere && env.density > 0, "in air: {env:?}");
        let ab = oracle::accel(&coeffs, v0.map(i128::from), env.density);
        assert!(ab != [0; 3], "the air pushes");
        s.step(&[demand.clone()]);
        let e = s.e(1);
        assert_eq!(e.vel, v0, "a hold at tick {}", s.tick);
        let want: [i32; 3] = std::array::from_fn(|i| {
            let c = -i128::from(env.gravity[i]) - i128::from(ab[i]);
            num::fraction_ppm(c, p.limit(0, i, c))
        });
        assert_eq!(e.ship.as_ref().unwrap().actuation.applied[..3], want, "tick {}", s.tick);
    }
}

/// WP-F5 §8: with drag above its +X thrust, the ship slows by exactly the excess each tick: `Δv_x = a⁺ + a_b,x + g_x` (the
/// oracle's aerodynamics, the sample's gravity), the vertical compensation held. Returns the speed lost over `ticks`.
pub fn slows_by_the_excess(c: Arc<Content>, ordinal: u32, body: u32, height_mm: i64, ticks: u64) -> i64 {
    let flight = c.flight(ordinal).expect("a flight section").clone();
    let coeffs = Coeffs::of(&flight);
    let p = Envelope::decode(&flight).unwrap();
    let r_um = c.body(body).unwrap().terrain_radius_um;
    let mut s = Sim::<uc_rules::Reference>::on(c);
    let inc = Incarnation { entity: PersistId(1), generation: 1 };
    let demand = Op::Demand { ship: inc, pilot: 7, epoch: 1, demand: Demand { linear: [1_000_000, 0, 0], angular: [0; 3], mode: Mode::Scm }, hold: 1 };
    s.step(&[
        Op::Create(uc_rules::Create {
            id: Some(PersistId(1)),
            kind: uc_rules::Kind::Ship,
            frame: body,
            content: ordinal,
            pos_mm: [0, 0, r_um / 1_000 + height_mm],
            vel_mm_s: [p.scm_speed / 60_000, 0, 0],
            orientation: [0; 4],
        }),
        Op::Pilot { ship: inc, actor: 7, epoch: 1 },
        demand.clone(),
    ]);
    let start = s.e(1).vel[0];
    for _ in 0..ticks {
        let (v, env) = (s.e(1).vel, s.env(1));
        let ab = oracle::accel(&coeffs, v.map(i128::from), env.density);
        assert!(-ab[0] > p.accel_pos[0][0], "drag above the thrust");
        s.step(&[demand.clone()]);
        let e = s.e(1);
        // Identity orientation: Δv = dv + g, with the thrust clamped at a⁺ and the sample's gravity (its small X part
        // off the pole) added by the integrator.
        assert_eq!(e.vel[0] - v[0], p.accel_pos[0][0] + ab[0] + env.gravity[0], "slows by exactly the excess at tick {}", s.tick);
        assert_eq!(e.vel[2], v[2], "the vertical compensation holds");
    }
    start - s.e(1).vel[0]
}
