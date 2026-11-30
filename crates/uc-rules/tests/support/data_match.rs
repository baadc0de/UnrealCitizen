//! The WP-F2 §3 data-match procedure on WP-F4's lattice (WP-F4 §5 "Data match"), shared by `uc-rules` (the synthetic
//! section, in CI) and `scviewer-core` (the real C2, Golem and Gladius sections, at prep). Test support only: never
//! canonical code.
//!
//! The expected values are calculated here, independently of the rules' envelope, from the record fields with WP-F2
//! §3's port rules, in `f64`. The measurement drives a ship from rest through a caller-supplied tick function, with
//! the ship's orientation the identity so body axes are parent axes.
#![allow(dead_code)]
use uc_pack::flight::{Direction, Flight};

/// One tick's demand: linear ppm, angular ppm, mode (SCM 0, boost 1, maximum 2).
#[derive(Clone, Copy, Debug)]
pub struct Demand {
    pub linear: [i64; 3],
    pub angular: [i32; 3],
    pub mode: u32,
}

/// What a tick returns: the exact parent-frame velocity (v-units) and body angular velocity (w-units).
#[derive(Clone, Copy, Debug)]
pub struct Sample {
    pub vel: [i64; 3],
    pub ang: [i64; 3],
}

#[derive(Clone, Debug, PartialEq)]
pub enum Verdict {
    Pass,
    Fail(String),
    NotMeasurable(String),
}

#[derive(Clone, Debug)]
pub struct Row {
    pub name: String,
    pub gating: bool,
    pub expected: f64,
    pub measured: f64,
    pub tolerance: f64,
    pub ticks: u64,
    pub verdict: Verdict,
}
impl std::fmt::Display for Row {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(
            f,
            "{:<14} {:<11} expected={:<16.4} measured={:<16.4} tol={:<10.4} ticks={:<5} {:?}",
            self.name,
            if self.gating { "gating" } else { "reported" },
            self.expected,
            self.measured,
            self.tolerance,
            self.ticks,
            self.verdict
        )
    }
}

const V: f64 = 60_000.0; // v-units per mm/s
const HOLD: u64 = 600;
const STALL: u64 = 3_600;

/// The record-derived references, in lattice units (v-units, w-units, µm/s², µdeg/s²).
pub struct Expected {
    pub scm: f64,
    pub boost_forward: f64,
    pub boost_backward: f64,
    pub max: f64,
    pub rate: [f64; 3],
    pub accel_pos: [f64; 3],
    pub accel_neg: [f64; 3],
    pub boost_accel_pos: [f64; 3],
    pub boost_accel_neg: [f64; 3],
    pub boost_speed_pos: [f64; 3],
    pub boost_speed_neg: [f64; 3],
    pub rot_accel: [f64; 3],
}

pub fn expected(f: &Flight) -> Expected {
    let i = &f.ifcs;
    let ab = &i.afterburner;
    let mut thrust = [[0f64; 3]; 2];
    for t in &f.thrusters {
        // WP-F2 §3 port assignment: retro → −X only; main rear → +X; otherwise each axis flag.
        let dirs: Vec<Direction> = if t.retro {
            vec![Direction::NegX]
        } else if t.main_rear {
            vec![Direction::PosX]
        } else {
            t.axes.clone()
        };
        for d in dirs {
            let (axis, neg) = match d {
                Direction::PosX => (0, 0),
                Direction::NegX => (0, 1),
                Direction::PosY => (1, 0),
                Direction::NegY => (1, 1),
                Direction::PosZ => (2, 0),
                Direction::NegZ => (2, 1),
            };
            thrust[neg][axis] += t.capacity_mn as f64;
        }
    }
    let cap = i.linear_max_accel_mm_s2 as f64 * 1000.0;
    let accel = |mn: f64| (mn * 1e6 / f.mass_g as f64).min(cap);
    let ppm = |x: i64| x as f64 / 1e6;
    let scm = i.scm_speed_mm_s as f64 * V;
    Expected {
        scm,
        boost_forward: i.boost_forward_mm_s as f64 * V,
        boost_backward: i.boost_backward_mm_s as f64 * V,
        max: i.max_speed_mm_s as f64 * V,
        rate: i.max_angular_udeg_s.map(|r| r as f64 * 60.0),
        accel_pos: thrust[0].map(accel),
        accel_neg: thrust[1].map(accel),
        boost_accel_pos: std::array::from_fn(|a| accel(thrust[0][a]) * ppm(ab.accel_positive_ppm[a])),
        boost_accel_neg: std::array::from_fn(|a| accel(thrust[1][a]) * ppm(ab.accel_negative_ppm[a])),
        boost_speed_pos: std::array::from_fn(|a| scm * ppm(ab.speed_positive_ppm[a])),
        boost_speed_neg: std::array::from_fn(|a| scm * ppm(ab.speed_negative_ppm[a])),
        rot_accel: i.rotation_max_accel_udeg_s2.map(|a| a as f64),
    }
}

/// The limit procedure (WP-F2 §3, R1–R4): from rest under full demand, the first of overshoot (fail), 600 ticks in
/// the band after entering it (pass), or 3,600 ticks without rising by one quantum before it (fail). `read` gives the
/// signed rate along the row's direction.
fn limit(
    name: &str,
    gating: bool,
    limit: f64,
    quantum: f64,
    tick: &mut dyn FnMut(Demand) -> Sample,
    demand: Demand,
    read: &dyn Fn(&Sample) -> f64,
) -> Row {
    let tolerance = quantum + limit * 2f64.powi(-23);
    let (lo, hi) = (limit - tolerance, limit + tolerance);
    let mut row = Row {
        name: name.into(),
        gating,
        expected: limit,
        measured: 0.0,
        tolerance,
        ticks: 0,
        verdict: Verdict::Pass,
    };
    if limit <= 0.0 {
        row.verdict = Verdict::NotMeasurable("no reference limit".into());
        return row;
    }
    let (mut risen, mut risen_at) = (0.0, 0u64);
    let mut entered = None;
    for t in 1.. {
        let v = read(&tick(demand));
        row.measured = v;
        row.ticks = t;
        if v > hi {
            row.verdict = Verdict::Fail(format!("overshoot at tick {t}"));
            return row;
        }
        match entered {
            Some(at) if v < lo => {
                row.verdict = Verdict::Fail(format!("left the band at tick {t} (entered {at})"));
                return row;
            }
            Some(at) if t - at >= HOLD => return row,
            Some(_) => {}
            None if v >= lo => entered = Some(t),
            None => {
                if v >= risen + quantum {
                    (risen, risen_at) = (v, t);
                } else if t - risen_at >= STALL {
                    row.verdict = Verdict::NotMeasurable(format!("stalled below the band at tick {t}"));
                    return row;
                }
            }
        }
    }
    unreachable!()
}

/// R5/R6: Δv ÷ Δt from rest to the first tick at or above half the axis's top speed, in µm/s².
fn acceleration(
    name: &str,
    reference: f64,
    top: f64,
    tick: &mut dyn FnMut(Demand) -> Sample,
    demand: Demand,
    read: &dyn Fn(&Sample) -> f64,
) -> Row {
    let mut row = Row {
        name: name.into(),
        gating: false,
        expected: reference,
        measured: 0.0,
        tolerance: 0.0,
        ticks: 0,
        verdict: Verdict::Pass,
    };
    if reference <= 0.0 {
        row.verdict = Verdict::NotMeasurable("no port reaches this direction".into());
        return row;
    }
    for t in 1..=STALL {
        let v = read(&tick(demand));
        if v >= top / 2.0 {
            // v-units over t ticks: (v ÷ 60 µm/s) ÷ (t ÷ 60 s).
            row.measured = v / t as f64;
            row.ticks = t;
            row.tolerance = 2.0 / t as f64 + reference * 1e-6;
            if (row.measured - reference).abs() > row.tolerance {
                row.verdict = Verdict::Fail("outside tolerance".into());
            }
            return row;
        }
    }
    row.verdict = Verdict::NotMeasurable("half speed not reached".into());
    row
}

/// Runs every row. `fresh` returns a tick function for a new ship at rest.
pub fn run(f: &Flight, fresh: &mut dyn FnMut() -> Box<dyn FnMut(Demand) -> Sample>) -> Vec<Row> {
    let e = expected(f);
    let d = |linear: [i64; 3], angular: [i32; 3], mode: u32| Demand { linear, angular, mode };
    let axis = |a: usize, s: i64| -> [i64; 3] { std::array::from_fn(|i| if i == a { s * 1_000_000 } else { 0 }) };
    let ang = |a: usize| -> [i32; 3] { std::array::from_fn(|i| if i == a { 1_000_000 } else { 0 }) };
    let mut rows = Vec::new();
    let linear_rows: [(&str, f64, u32, i64); 4] = [
        ("R1 SCM +X", e.scm, 0, 1),
        ("R2 boost +X", e.boost_forward, 1, 1),
        ("R2 boost -X", e.boost_backward, 1, -1),
        ("R3 max +X", e.max, 2, 1),
    ];
    for (name, lim, mode, sign) in linear_rows {
        rows.push(limit(name, true, lim, 1.0, &mut fresh(), d(axis(0, sign), [0; 3], mode), &|s| {
            sign as f64 * s.vel[0] as f64
        }));
    }
    for a in 0..3 {
        let name = format!("R4 SCM rate {}", ["X", "Y", "Z"][a]);
        rows.push(limit(&name, false, e.rate[a], 1.0, &mut fresh(), d([0; 3], ang(a), 0), &|s| s.ang[a] as f64));
    }
    for (boost, label) in [(false, "R5"), (true, "R6")] {
        for a in 0..3 {
            for sign in [1i64, -1] {
                let (reference, top) = match (boost, sign > 0) {
                    (false, true) => (e.accel_pos[a], e.scm),
                    (false, false) => (e.accel_neg[a], e.scm),
                    (true, true) => (e.boost_accel_pos[a], if a == 0 { e.boost_forward } else { e.boost_speed_pos[a] }),
                    (true, false) => (e.boost_accel_neg[a], if a == 0 { e.boost_backward } else { e.boost_speed_neg[a] }),
                };
                let name = format!("{label} {}{}", if sign > 0 { "+" } else { "-" }, ["X", "Y", "Z"][a]);
                rows.push(acceleration(&name, reference, top, &mut fresh(), d(axis(a, sign), [0; 3], u32::from(boost)), &|s| {
                    sign as f64 * s.vel[a] as f64
                }));
            }
        }
    }
    for a in 0..3 {
        // R7: Δω ÷ Δt over the first tick of full demand from rest; w-units per tick are µdeg/s².
        let mut tick = fresh();
        let s = tick(d([0; 3], ang(a), 0));
        let reference = e.rot_accel[a];
        let measured = s.ang[a] as f64;
        let tolerance = 2.0 + reference * 1e-6;
        rows.push(Row {
            name: format!("R7 SCM {}", ["X", "Y", "Z"][a]),
            gating: true,
            expected: reference,
            measured,
            tolerance,
            ticks: 1,
            verdict: if reference <= 0.0 {
                Verdict::NotMeasurable("no reference".into())
            } else if (measured - reference).abs() <= tolerance {
                Verdict::Pass
            } else {
                Verdict::Fail("outside tolerance".into())
            },
        });
    }
    rows
}
