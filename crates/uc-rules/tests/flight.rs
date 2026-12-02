//! WP-F4 PR 1: the flight-model seam and the reference model, at the rules level.
//! - §3 pilot authority and demand: epoch fences, the latch, expiry, handoff, re-creation, restore while vacant.
//! - §4 the controller: exact holds, precision mode, the cap, the capability query and the exact gravity test.
//! - §2 rotating frames: the cross term, nested chains, round trips, the offset bound, id independence.
//! - §5 data match on the synthetic section, docking creep against an exact oracle, determinism vectors, the seam.
#[path = "support/data_match.rs"]
mod data_match;

use std::sync::Arc;
use uc_pack::{Body, Bundle, Pack, Section, flight::Flight};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, Create, Fence, Incarnation, Kind, Op, Outcome, Requirements, World, encoding,
    flight::{
        ANGULAR_MAX, Demand, Environment, FlightModel, Kinematics, Linear, Mode, Quat, Reference, Substitute,
        envelope::Envelope,
        rotation,
    },
    position,
};

fn synthetic() -> Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap()
}
fn pack(frame: &str) -> Pack {
    Pack {
        frame: frame.into(),
        objects: vec![],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    }
}
fn content(flight: Flight) -> Arc<Content> {
    let bundle = Bundle {
        sections: vec![
            Section::new("ship", Body::Vehicle(pack("ship"))),
            Section::new("ship", Body::Flight(flight)),
            Section::new("ship", Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
        ],
    };
    Arc::new(Content::new(uc_rules::interior::with_inert_interiors(bundle), [5; 32], &Requirements::rules()).unwrap())
}

/// A world and its tick: each `step` applies its commands at the next tick, then advances it.
struct Sim<M: FlightModel = Reference> {
    w: World<M>,
    tick: u64,
}
impl<M: FlightModel> Sim<M> {
    fn new(flight: Flight) -> Self {
        Self {
            w: World::new(content(flight), UniverseSeed([9; 32])).unwrap(),
            tick: 0,
        }
    }
    fn step(&mut self, ops: &[Op]) -> Vec<Outcome> {
        self.tick += 1;
        let out = ops.iter().map(|op| self.w.apply(op, Tick(self.tick))).collect();
        self.w.advance(Tick(self.tick));
        out
    }
    fn run(&mut self, ticks: u64) {
        for _ in 0..ticks {
            self.step(&[]);
        }
    }
    fn e(&self, id: u64) -> &uc_rules::Entity {
        &self.w.entities()[&PersistId(id)]
    }
    fn inc(&self, id: u64) -> Incarnation {
        Incarnation {
            entity: PersistId(id),
            generation: u64::from(self.w.generation_of(PersistId(id))),
        }
    }
    fn fence(&self, id: u64) -> Fence {
        let e = self.e(id);
        Fence {
            entity: PersistId(id),
            generation: u64::from(e.generation),
            frame: e.frame,
            membership: e.membership,
        }
    }
    fn frame_of(&self, id: u64) -> u32 {
        self.e(id).ship.as_ref().unwrap().frame
    }
    fn pilot(&self, id: u64, actor: u64, epoch: u64) -> Op {
        Op::Pilot {
            ship: self.inc(id),
            actor,
            epoch,
        }
    }
    fn demand(&self, id: u64, pilot: u64, epoch: u64, demand: Demand, hold: u32) -> Op {
        Op::Demand {
            ship: self.inc(id),
            pilot,
            epoch,
            demand,
            hold,
        }
    }
    /// Re-install the world through its encoding after an edit (states the commands cannot reach directly).
    fn edit(&mut self, f: impl FnOnce(&mut encoding::Decoded)) {
        let mut d = encoding::decode(&self.w.encode()).unwrap();
        f(&mut d);
        let bytes = encoding::encode(&d.registry, d.entities.iter());
        self.w = World::restore(self.w.content().clone(), self.w.seed(), &bytes, self.tick).unwrap();
    }
}
fn create(id: u64, kind: Kind, frame: u32, pos_mm: [i64; 3], vel_mm_s: [i64; 3], orientation: [i32; 4]) -> Op {
    Op::Create(Create {
        id: Some(PersistId(id)),
        kind,
        frame,
        content: 0,
        pos_mm,
        vel_mm_s,
        orientation,
    })
}
fn ship(id: u64) -> Op {
    create(id, Kind::Ship, 0, [0; 3], [0; 3], [0; 4])
}
fn codes(out: &[Outcome]) -> Vec<Code> {
    out.iter().map(|o| o.code).collect()
}
fn full(axis: usize, mode: Mode) -> Demand {
    let mut d = Demand { mode, ..Demand::ZERO };
    d.linear[axis] = 1_000_000;
    d
}
/// An orientation from an axis and an angle, as `UC_CREATE` would carry it.
fn raw(axis: [f64; 3], deg: f64) -> [i32; 4] {
    let h = deg.to_radians() / 2.0;
    let s = (1u64 << 30) as f64;
    [axis[0] * h.sin() * s, axis[1] * h.sin() * s, axis[2] * h.sin() * s, h.cos() * s].map(|v| v.round() as i32)
}
fn envelope() -> Envelope {
    Envelope::decode(&synthetic()).unwrap()
}
fn params() -> uc_rules::flight::Params {
    uc_rules::flight::Params::decode(&synthetic()).unwrap()
}

// §3 Pilot authority and demand.

#[test]
fn pilot_transitions_apply_only_when_the_epoch_advances() {
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[ship(1)]);
    let grant = s.pilot(1, 7, 1);
    assert_eq!(codes(&s.step(&[grant, grant])), [Code::Applied, Code::Stale]);
    // A clear at the next epoch, then a delayed copy of the grant: the ship stays vacant, its epoch kept.
    assert_eq!(codes(&s.step(&[s.pilot(1, 0, 2), grant])), [Code::Applied, Code::Stale]);
    let p = s.e(1).ship.as_ref().unwrap().pilot;
    assert_eq!((p.holder, p.epoch), (0, 2));
    // The same after a restore while vacant.
    s.edit(|_| {});
    assert_eq!(codes(&s.step(&[grant])), [Code::Stale]);
    // A newer grant, then a delayed clear: the grant is kept.
    assert_eq!(codes(&s.step(&[s.pilot(1, 8, 3), s.pilot(1, 0, 2)])), [Code::Applied, Code::Stale]);
    assert_eq!(s.e(1).ship.as_ref().unwrap().pilot.holder, 8);
    // A body has no pilot.
    s.step(&[create(2, Kind::Body, 0, [0; 3], [0; 3], [0; 4])]);
    assert_eq!(codes(&s.step(&[s.pilot(2, 7, 1)])), [Code::Denied]);
}

#[test]
fn a_demand_needs_the_current_occupied_pilot() {
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[ship(1)]);
    let d = full(0, Mode::Scm);
    // Vacant: stale. A zero pilot: denied (admission refuses it in the session).
    assert_eq!(codes(&s.step(&[s.demand(1, 7, 0, d, 10), s.demand(1, 0, 0, d, 10)])), [Code::Stale, Code::Denied]);
    s.step(&[s.pilot(1, 7, 1)]);
    assert_eq!(
        codes(&s.step(&[s.demand(1, 8, 1, d, 10), s.demand(1, 7, 2, d, 10), s.demand(1, 7, 1, d, 0)])),
        [Code::Stale, Code::Stale, Code::Denied]
    );
    assert_eq!(codes(&s.step(&[s.demand(1, 7, 1, d, 600)])), [Code::Applied]);
    s.run(9);
    let v = s.e(1).vel[0];
    assert!(v > 0);
    // A renewal sends nothing: the demand continues.
    s.run(5);
    assert!(s.e(1).vel[0] > v);
    // A handoff stops the old demand at the tick it executes: the ship brakes in that tick's stage 3.
    let before = s.e(1).vel[0];
    s.step(&[s.pilot(1, 9, 2)]);
    assert!(s.e(1).vel[0] < before);
    // A demand from the new pilot applies; a released lease stops it.
    s.step(&[s.demand(1, 9, 2, d, 600)]);
    let v = s.e(1).vel[0];
    s.step(&[]);
    assert!(s.e(1).vel[0] > v);
    let before = s.e(1).vel[0];
    s.step(&[s.pilot(1, 0, 3)]);
    assert!(s.e(1).vel[0] < before);
    // After the clear, a demand naming the old tuple is stale, and so is a zero pilot (denied).
    assert_eq!(codes(&s.step(&[s.demand(1, 9, 2, d, 5)])), [Code::Stale]);
}

#[test]
fn a_demand_expires_without_refresh() {
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[ship(1)]);
    s.step(&[s.pilot(1, 7, 1)]);
    s.step(&[s.demand(1, 7, 1, full(0, Mode::Scm), 5)]);
    // Held for 5 ticks (the applying tick and four more), then braking to rest and an exact hold.
    let mut v = vec![s.e(1).vel[0]];
    for _ in 0..4 {
        s.step(&[]);
        v.push(s.e(1).vel[0]);
    }
    assert!(v.windows(2).all(|w| w[1] > w[0]), "{v:?}");
    s.step(&[]);
    assert!(s.e(1).vel[0] < v[4]);
    s.run(600);
    assert_eq!(s.e(1).vel, [0; 3]);
    let held = s.e(1).pos;
    s.run(100);
    assert_eq!(s.e(1).pos, held);
}

#[test]
fn a_recreated_ship_has_no_pilot() {
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[ship(1)]);
    s.step(&[s.pilot(1, 7, 4)]);
    s.step(&[s.demand(1, 7, 4, full(0, Mode::Scm), 600)]);
    s.step(&[Op::Destroy(s.fence(1))]);
    s.step(&[ship(1)]);
    let part = s.e(1).ship.as_ref().unwrap();
    assert_eq!((part.pilot.holder, part.pilot.epoch, part.demand), (0, 0, None));
    // The old incarnation's commands are stale.
    let old = Incarnation {
        entity: PersistId(1),
        generation: 1,
    };
    assert_eq!(
        codes(&s.step(&[Op::Pilot {
            ship: old,
            actor: 7,
            epoch: 5
        }])),
        [Code::Stale]
    );
}

// §4 The controller.

#[test]
fn precision_mode_reaches_and_holds_exact_targets() {
    let p = envelope();
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[ship(1)]);
    s.step(&[s.pilot(1, 7, 1)]);
    // 1 mm/s forward is exactly 60,000 v-units, reached in one tick and then held without drift.
    let dock = Demand {
        linear: [60_000, -7 * 60_000, 0],
        angular: [0; 3],
        mode: Mode::Precision,
    };
    for _ in 0..600 {
        s.step(&[s.demand(1, 7, 1, dock, 1)]);
        assert_eq!(s.e(1).vel, [60_000, -420_000, 0]);
    }
    // Both i64 endpoints clamp to the SCM limit, which exceeds any i32 (203 m/s).
    assert!(p.scm_speed > i64::from(i32::MAX));
    let far = Demand {
        linear: [i64::MAX, i64::MIN, 0],
        ..dock
    };
    assert_eq!(p.target(&far), [p.scm_speed, -p.scm_speed, 0]);
}

#[test]
fn targets_by_mode_and_the_cap() {
    let p = envelope();
    let d = |linear, mode| Demand {
        linear,
        angular: [0; 3],
        mode,
    };
    let m = 1_000_000;
    assert_eq!(p.target(&d([m, 0, 0], Mode::Scm)), [p.scm_speed, 0, 0]);
    assert_eq!(p.target(&d([m, 0, 0], Mode::Maximum)), [p.max_speed, 0, 0]);
    assert_eq!(p.target(&d([m, 0, 0], Mode::Boost)), [p.boost_forward, 0, 0]);
    assert_eq!(p.target(&d([-m, -m, m], Mode::Boost)), [-p.boost_backward, -p.boost_speed_neg[1], p.boost_speed_pos[2]]);
    // A diagonal in SCM is capped to the limit, never above it.
    let t = p.target(&d([m, m, m], Mode::Scm));
    let n2: i128 = t.iter().map(|&c| i128::from(c) * i128::from(c)).sum();
    assert!(n2 <= i128::from(p.scm_speed) * i128::from(p.scm_speed));
    assert!(t[0] > 0 && t[0] == t[1] && t[1] == t[2]);
}

fn kin(q: Quat) -> Kinematics {
    Kinematics {
        position: [0; 3],
        orientation: q,
        matrix: q.matrix(),
        velocity: [0; 3],
        angular: [0; 3],
    }
}

#[test]
fn hold_and_hover_share_the_exact_gravity_test() {
    let params = params();
    let p = &params.envelope;
    let up = p.accel_pos[0][2];
    let env = |gz: i64| Environment {
        gravity: [0, 0, gz],
        ..Default::default()
    };
    let step = |q: Quat, g: &Environment| <Reference as FlightModel>::step(&params, &(), &kin(q), &Demand::ZERO, g);
    let caps = |q: Quat, g: &Environment, mode| <Reference as FlightModel>::capabilities(&params, &(), &kin(q), mode, g);
    // Below and at the +Z limit: a hold, reporting the compensating thrust; above it: the ship sinks at g + R dv.
    for (gz, holds) in [(-(up - 1), true), (-up, true), (-(up + 1), false)] {
        let g = env(gz);
        let s = step(Quat::IDENTITY, &g);
        assert_eq!(s.linear == Linear::Hold, holds, "g = {gz}");
        assert_eq!(caps(Quat::IDENTITY, &g, Mode::Scm).hover, holds);
        if holds {
            assert_eq!(s.actuation.applied[2], ((-i128::from(gz)) * 1_000_000 / i128::from(up)) as i32);
        } else {
            assert_eq!(s.linear, Linear::Change([0, 0, up]));
            assert_eq!(s.actuation.applied[2], 1_000_000);
        }
    }
    // Rotated: nose up (−90° about Y puts body +X on parent +Z), the main thrust bears more than +Z can.
    let pitched = Quat::from_raw(raw([0.0, 1.0, 0.0], -90.0)).unwrap();
    let heavy = env(-(up + 1));
    assert!(caps(pitched, &heavy, Mode::Scm).hover);
    assert!(caps(Quat::IDENTITY, &heavy, Mode::Scm).hover_if_turned);
    // Boost's box is larger: the effective mode selects it.
    let boost_up = p.accel_pos[1][2];
    assert!(boost_up > up);
    assert!(caps(Quat::IDENTITY, &heavy, Mode::Boost).hover);
    // A direction with no thrust: nothing compensates gravity along it, in any orientation it alone faces.
    let mut no_down = synthetic();
    no_down.thrusters.retain(|t| t.port != "down");
    let q = uc_rules::flight::Params::decode(&no_down).unwrap();
    let rising = Environment {
        gravity: [0, 0, 1],
        ..Default::default()
    };
    assert!(!<Reference as FlightModel>::capabilities(&q, &(), &kin(Quat::IDENTITY), Mode::Scm, &rising).hover);
    // hover implies hover_if_turned, over a spread of orientations and gravities.
    let mut x = 0x2545_f491_4f6c_dd1du64;
    let mut next = move || {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        x
    };
    for _ in 0..5000 {
        let q = Quat::normalise([0; 4].map(|_: i32| (next() as i64 >> 40) as f64)).unwrap_or(Quat::IDENTITY);
        let g = Environment {
            gravity: [0; 3].map(|_: i32| (next() as i64) >> 37),
            ..Default::default()
        };
        let c = caps(q, &g, Mode::Scm);
        assert!(!c.hover || c.hover_if_turned, "{q:?} {g:?}");
        assert_eq!(step(q, &g).linear == Linear::Hold, c.hover);
    }
}

#[test]
fn the_world_query_uses_the_effective_mode() {
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[ship(1)]);
    let p = envelope();
    let g = Environment {
        gravity: [0, 0, -(p.accel_pos[0][2] + 1)],
        ..Default::default()
    };
    assert!(!s.w.capabilities(PersistId(1), s.tick, &g).unwrap().hover);
    s.step(&[s.pilot(1, 7, 1)]);
    s.step(&[s.demand(1, 7, 1, Demand { mode: Mode::Boost, ..Demand::ZERO }, 3)]);
    assert!(s.w.capabilities(PersistId(1), s.tick, &g).unwrap().hover);
    // After expiry the effective mode is SCM again.
    assert!(!s.w.capabilities(PersistId(1), s.tick + 3, &g).unwrap().hover);
    assert_eq!(s.w.capabilities(PersistId(99), s.tick, &g), None);
}

#[test]
fn angular_control_is_exact_and_turns_the_ship() {
    let p = envelope();
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[ship(1)]);
    s.step(&[s.pilot(1, 7, 1)]);
    let yaw = Demand {
        angular: [0, 0, 1_000_000],
        ..Demand::ZERO
    };
    s.step(&[s.demand(1, 7, 1, yaw, 600)]);
    // R7: one tick from rest changes the rate by exactly the record's angular acceleration.
    assert_eq!(s.e(1).angular, [0, 0, p.rate_accel[0][2]]);
    s.run(120);
    assert_eq!(s.e(1).angular, [0, 0, p.rate[0][2]]);
    // Releasing the demand brakes it back to an exact zero, and the orientation then never changes.
    s.step(&[s.pilot(1, 0, 2)]);
    s.run(120);
    assert_eq!(s.e(1).angular, [0; 3]);
    let q = s.e(1).orientation;
    s.run(600);
    assert_eq!(s.e(1).orientation, q);
    assert!(q.is_canonical() && q != Quat::IDENTITY);
}

// §2 Rotating frames.

/// A ship at `origin_mm` with orientation `q`, spinning at body rate `w`. No tick runs: an unpiloted ship brakes its
/// spin in its next stage 3, so these scenes apply their commands within one tick's stage 1.
fn spinning(s: &mut Sim, id: u64, frame: u32, origin_mm: [i64; 3], q: [i32; 4], w: [i64; 3]) {
    let op = create(id, Kind::Ship, frame, origin_mm, [0; 3], q);
    assert_eq!(s.w.apply(&op, Tick(s.tick)).code, Code::Applied);
    s.edit(|d| d.entities.get_mut(&PersistId(id)).unwrap().angular = w);
}
fn now(s: &mut Sim, op: Op) {
    assert_eq!(s.w.apply(&op, Tick(s.tick)).code, Code::Applied);
}

#[test]
fn leaving_a_rotating_ship_keeps_the_inertial_velocity() {
    let mut s = Sim::<Reference>::new(synthetic());
    // 1 °/s about Z; a body at rest 1 m along the ship's X.
    spinning(&mut s, 1, 0, [0; 3], [0; 4], [0, 0, 60_000_000]);
    let f = s.frame_of(1);
    s.edit(|_| {});
    let body = create(2, Kind::Body, f, [1000, 0, 0], [0; 3], [0; 4]);
    assert_eq!(s.w.apply(&body, Tick(s.tick)).code, Code::Applied);
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(2), 0), Tick(s.tick)).code, Code::Applied);
    let b = s.e(2);
    // ω × r = 0.0174533 m/s along Y; the body takes on the ship's spin.
    assert_eq!(b.vel, [0, 1_047_198, 0]);
    assert_eq!(b.angular, [0, 0, 60_000_000]);
    assert_eq!(b.pos, position::from_mm([1000, 0, 0]));
    // And back aboard: at rest again, within the round-trip bound.
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(2), f), Tick(s.tick)).code, Code::Applied);
    let b = s.e(2);
    assert!(b.vel.iter().all(|v| v.abs() <= 2), "{:?}", b.vel);
    assert_eq!(b.angular, [0; 3]);
    assert!(position::sub(b.pos, position::from_mm([1000, 0, 0])).unwrap().iter().all(|c| c.abs() <= 2));
}

#[test]
fn nested_rotating_chains_match_an_independent_calculation() {
    let mut s = Sim::<Reference>::new(synthetic());
    let qa = raw([0.0, 0.0, 1.0], 30.0);
    let qb = raw([1.0, 0.0, 0.0], 45.0);
    let qc = raw([0.0, 0.6, 0.8], 70.0);
    spinning(&mut s, 1, 0, [10_000, -2_000, 300], qa, [0, 0, 300_000_000]);
    let f1 = s.frame_of(1);
    spinning(&mut s, 2, f1, [5_000, 1_000, 0], qb, [120_000_000, 0, 0]);
    let f2 = s.frame_of(2);
    spinning(&mut s, 3, f2, [-700, 2_500, 100], qc, [0, 60_000_000, 0]);
    let inner = s.frame_of(3);
    now(&mut s, create(4, Kind::Body, inner, [400, -300, 900], [10, 20, -30], [0; 4]));
    assert!(s.e(3).angular != [0; 3] && s.e(1).angular != [0; 3]);
    // The independent calculation, in f64 with each stored quaternion's rational rotation.
    let chain: Vec<(u64, uc_rules::Entity)> = (1..=4).map(|i| (i, s.e(i).clone())).collect();
    let rot = |q: Quat| -> [[f64; 3]; 3] {
        let n = q.norm2() as f64;
        q.numerators().map(|r| r.map(|v| v as f64 / n))
    };
    let mul = |m: [[f64; 3]; 3], v: [f64; 3]| -> [f64; 3] {
        std::array::from_fn(|i| (0..3).map(|j| m[i][j] * v[j]).sum())
    };
    let mut r = chain[3].1.pos.map(|c| c as f64);
    let mut u = chain[3].1.vel.map(|c| c as f64);
    for (_, ship) in chain[..3].iter().rev() {
        let m = rot(ship.orientation);
        let rr = mul(m, r);
        let omega = mul(m, ship.angular.map(|c| c as f64)).map(|c| c * rotation::RAD_PER_W_TICK);
        let cross = [
            omega[1] * rr[2] - omega[2] * rr[1],
            omega[2] * rr[0] - omega[0] * rr[2],
            omega[0] * rr[1] - omega[1] * rr[0],
        ];
        let ru = mul(m, u);
        r = std::array::from_fn(|i| ship.pos[i] as f64 + rr[i]);
        u = std::array::from_fn(|i| ship.vel[i] as f64 + ru[i] + cross[i]);
    }
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(4), 0), Tick(s.tick)).code, Code::Applied);
    let b = s.e(4);
    for i in 0..3 {
        // Three links of rounding (a few units each) plus f64's own error at these magnitudes.
        assert!((b.pos[i] as f64 - r[i]).abs() < 8.0, "pos[{i}] {} vs {}", b.pos[i], r[i]);
        assert!((b.vel[i] as f64 - u[i]).abs() < 8.0, "vel[{i}] {} vs {}", b.vel[i], u[i]);
    }
    // Back down the chain: within the composed round-trip bound of the start.
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(4), inner), Tick(s.tick)).code, Code::Applied);
    let back = s.e(4);
    for i in 0..3 {
        assert!((back.pos[i] - chain[3].1.pos[i]).abs() < 16, "{:?} vs {:?}", back.pos, chain[3].1.pos);
        assert!((back.vel[i] - chain[3].1.vel[i]).abs() < 16, "{:?} vs {:?}", back.vel, chain[3].1.vel);
    }
}

#[test]
fn a_rotating_link_bounds_its_offset() {
    // WP-F5 §2.4 re-registers F4's bound: `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²` in place of `‖d‖ ≤ 2⁵²`.
    let mut s = Sim::<Reference>::new(synthetic());
    spinning(&mut s, 1, 0, [0; 3], [0; 4], [0, 0, 60_000_000]);
    let f = s.frame_of(1);
    // 1,300 km out at 1 °/s: 6 × 10⁷ × 4.68 × 10¹⁵ ≈ 2.8 × 10²³, below 2⁹², so the body now leaves (F4 denied it).
    now(&mut s, create(2, Kind::Body, f, [1_300_000_000, 0, 0], [0; 3], [0; 4]));
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(2), 0), Tick(s.tick)).code, Code::Applied);
    // A denial above the new threshold: the same offset at ANGULAR_MAX (2⁴⁰ w-units; product ≈ 5.15 × 10²⁷ > 2⁹²).
    spinning(&mut s, 6, 0, [0; 3], [0; 4], [0, 0, ANGULAR_MAX]);
    let fast = s.frame_of(6);
    now(&mut s, create(7, Kind::Body, fast, [1_300_000_000, 0, 0], [0; 3], [0; 4]));
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(7), 0), Tick(s.tick)).code, Code::Denied);
    // 1,200 km at that rate: 2⁴⁰ × 4.32 × 10¹⁵ ≈ 4.75 × 10²⁷, below 2⁹²: it leaves.
    now(&mut s, create(5, Kind::Body, fast, [1_200_000_000, 0, 0], [0; 3], [0; 4]));
    let leave = Op::Reframe(s.fence(5), 0);
    now(&mut s, leave);
    // In a frame that does not rotate, the larger offset is fine.
    now(&mut s, create(3, Kind::Ship, 0, [0; 3], [0; 3], [0; 4]));
    let g = s.frame_of(3);
    now(&mut s, create(4, Kind::Body, g, [1_300_000_000, 0, 0], [0; 3], [0; 4]));
    assert_eq!(s.w.apply(&Op::Reframe(s.fence(4), 0), Tick(s.tick)).code, Code::Applied);
}

#[test]
fn results_do_not_depend_on_entity_ids() {
    // The same scene with the ids swapped: the same motion, entity for entity.
    let scene = |ship_id: u64, body_id: u64| {
        let mut s = Sim::<Reference>::new(synthetic());
        s.step(&[create(ship_id, Kind::Ship, 0, [100, 200, 300], [5, 0, 0], raw([0.0, 0.0, 1.0], 20.0))]);
        let f = s.frame_of(ship_id);
        s.step(&[create(body_id, Kind::Body, f, [1_000, 0, 0], [0; 3], [0; 4])]);
        s.step(&[s.pilot(ship_id, 7, 1)]);
        let d = Demand {
            linear: [500_000, 0, 100_000],
            angular: [0, 0, 400_000],
            mode: Mode::Scm,
        };
        for _ in 0..200 {
            s.step(&[s.demand(ship_id, 7, 1, d, 1)]);
        }
        s.step(&[Op::Reframe(s.fence(body_id), 0)]);
        s.run(50);
        (s.e(ship_id).clone(), s.e(body_id).clone())
    };
    let (a_ship, a_body) = scene(1, 2);
    let (b_ship, b_body) = scene(2, 1);
    assert_eq!(a_ship.pos, b_ship.pos);
    assert_eq!(a_ship.orientation, b_ship.orientation);
    assert_eq!((a_body.pos, a_body.vel, a_body.angular), (b_body.pos, b_body.vel, b_body.angular));
}

// §5 Data match, creep, determinism, the seam.

/// A fresh ship at rest under the reference model, driven one tick per demand; samples read from the world.
fn fresh_tick(f: Flight) -> Box<dyn FnMut(data_match::Demand) -> data_match::Sample> {
    let mut s = Sim::<Reference>::new(f);
    s.step(&[ship(1)]);
    s.step(&[s.pilot(1, 7, 1)]);
    Box::new(move |d| {
        let demand = Demand {
            linear: d.linear,
            angular: d.angular,
            mode: Mode::from_code(d.mode).unwrap(),
        };
        s.step(&[s.demand(1, 7, 1, demand, 1)]);
        let e = s.e(1);
        data_match::Sample {
            vel: e.vel,
            ang: e.angular,
        }
    })
}

#[test]
fn data_match_on_the_synthetic_section() {
    let f = synthetic();
    let rows = data_match::run(&f, &mut || fresh_tick(synthetic()));
    for r in &rows {
        println!("{r}");
    }
    for r in &rows {
        // The synthetic section reaches every row; the reported rows pass on it too.
        assert_eq!(r.verdict, data_match::Verdict::Pass, "{r}");
    }
    assert_eq!(rows.iter().filter(|r| r.gating).count(), 7);
}

/// Docking creep (WP-F4 §5): precision demands of 1, 7 and 30 mm/s on the body axes, yawed 30° and rolled 45°,
/// reversing every 20 s for 10 minutes. The oracle is the defined rational recurrence `v' = v + R clamp(t − Rᵀv)`,
/// `p' = p + v'` with `R` the stored quaternion's rational rotation. Writing `v = R b`, it is exact integer arithmetic
/// in body coordinates: `b' = b + clamp(t − b)` and `p = R B` with `B = Σ b`.
#[test]
fn docking_creep_stays_within_the_predicted_budget() {
    let p = envelope();
    let yaw = Quat::from_raw(raw([0.0, 0.0, 1.0], 30.0)).unwrap();
    let roll = Quat::from_raw(raw([1.0, 0.0, 0.0], 45.0)).unwrap();
    let q = yaw.compose(roll);
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[create(1, Kind::Ship, 0, [0; 3], [0; 3], q.0)]);
    s.step(&[s.pilot(1, 7, 1)]);
    let start = s.e(1).pos;
    let speeds = [1i64, 7, 30].map(|mm| mm * 60_000);
    let (ticks, reverse) = (36_000u64, 1_200u64);
    let (mut b, mut big_b) = ([0i128; 3], [0i128; 3]);
    let mut worst = 0f64;
    let eps = 3.0 * 2f64.powi(-31);
    let mut budget = 0f64;
    let vmax = (speeds.iter().map(|v| (v * v) as f64).sum::<f64>()).sqrt();
    let a_max = p.accel_pos[0].iter().chain(&p.accel_neg[0]).copied().max().unwrap() as f64;
    let m = q.numerators();
    let n = q.norm2();
    for k in 0..ticks {
        let sign = if (k / reverse) % 2 == 0 { 1 } else { -1 };
        let t = speeds.map(|v| sign * v);
        let d = Demand {
            linear: t,
            angular: [0; 3],
            mode: Mode::Precision,
        };
        s.step(&[s.demand(1, 7, 1, d, 1)]);
        // The oracle.
        for i in 0..3 {
            let c = (i128::from(t[i]) - b[i]).clamp(-i128::from(p.accel_neg[0][i]), i128::from(p.accel_pos[0][i]));
            b[i] += c;
            big_b[i] += b[i];
        }
        // The budget: the hold tolerance on every tick, plus each reversal's transient and one tick's delay.
        budget += 3f64.sqrt() * (1.5 + eps * vmax);
        if k % reverse == 0 {
            budget += 4.0 * (3f64.sqrt() / 2.0 + eps * a_max) + 2.0 * 3f64.sqrt();
        }
        // The error, exactly: (p·n − M·B) ÷ n.
        let pos = position::sub(s.e(1).pos, start).unwrap();
        let err: f64 = (0..3)
            .map(|i| {
                let mb: i128 = (0..3).map(|j| m[i][j] * big_b[j]).sum();
                let e = (pos[i] * n - mb) as f64 / n as f64;
                e * e
            })
            .sum::<f64>()
            .sqrt();
        worst = worst.max(err);
        assert!(err <= budget, "tick {k}: error {err} s-units over the budget {budget}");
    }
    // The published millimetre is within one millimetre of the oracle's.
    let oracle: [f64; 3] = std::array::from_fn(|i| (0..3).map(|j| m[i][j] as f64 * big_b[j] as f64).sum::<f64>() / n as f64);
    let published = position::mm(s.e(1).pos);
    for i in 0..3 {
        let o = ((start[i] as f64 + oracle[i]) / 3_600_000.0).floor() as i64;
        assert!((published[i] - o).abs() <= 1, "axis {i}: published {} vs oracle {o}", published[i]);
    }
    println!("UCRULES_CREEP worst_s_units={worst:.1} budget_s_units={budget:.1} worst_mm={:.5}", worst / 3.6e6);
}

#[test]
fn a_stationary_ship_is_bit_identical_for_ten_minutes() {
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[create(1, Kind::Ship, 0, [-12_345, 678, -9], [0; 3], raw([0.3, -0.5, 0.8], 123.0))]);
    let before = s.e(1).clone();
    s.run(36_000);
    let after = s.e(1);
    assert_eq!((after.pos, after.vel, after.orientation, after.angular), (before.pos, before.vel, before.orientation, before.angular));
}

#[test]
fn checkpoint_mid_flight_replays_equally() {
    let flight = |s: &mut Sim, from: u64, to: u64| {
        for k in from..to {
            let d = Demand {
                linear: [((k * 7919) % 2_000_001) as i64 - 1_000_000, 300_000, -200_000],
                angular: [100_000, -((k % 1000) as i32) * 1000, 500_000],
                mode: Mode::from_code((k / 300 % 3) as u32).unwrap(),
            };
            s.step(&[s.demand(1, 7, 1, d, 1)]);
        }
    };
    let mut a = Sim::<Reference>::new(synthetic());
    a.step(&[create(1, Kind::Ship, 0, [1 << 40, -(1 << 41), 5], [0; 3], raw([1.0, 1.0, 0.0], 77.0))]);
    a.step(&[a.pilot(1, 7, 1)]);
    flight(&mut a, 0, 3_000);
    let mut b = Sim::<Reference> {
        w: World::restore(a.w.content().clone(), a.w.seed(), &a.w.encode(), a.tick).unwrap(),
        tick: a.tick,
    };
    flight(&mut a, 3_000, 6_000);
    flight(&mut b, 3_000, 6_000);
    assert_eq!(a.w.encode(), b.w.encode());
    println!("UCRULES_FLIGHT_HASH {}", blake3::hash(&a.w.encode()).to_hex());
}

#[test]
fn large_coordinates_and_negative_values_integrate_exactly() {
    let mut s = Sim::<Reference>::new(synthetic());
    // 2⁷⁰ s-units is about 328,000 km.
    let far = ((1i128 << 70) / 3_600_000) as i64;
    s.step(&[create(1, Kind::Ship, 0, [-far, far, -1], [-3, 2, -1], [0; 4])]);
    let e = s.e(1);
    assert_eq!(position::mm(e.pos), [-far, far, -1].map(|v| v));
    let _ = e;
    s.step(&[s.pilot(1, 7, 1)]);
    let d = Demand {
        linear: [-60_000, 60_000, -1],
        angular: [0; 3],
        mode: Mode::Precision,
    };
    for _ in 0..60 {
        s.step(&[s.demand(1, 7, 1, d, 1)]);
    }
    assert_eq!(s.e(1).vel, [-60_000, 60_000, -1]);
}

#[test]
fn the_substitute_model_runs_the_same_world_and_is_refused_by_the_other() {
    let mut s = Sim::<Substitute>::new(synthetic());
    s.step(&[ship(1)]);
    s.step(&[s.pilot(1, 7, 1)]);
    for _ in 0..300 {
        s.step(&[s.demand(1, 7, 1, full(0, Mode::Scm), 1)]);
    }
    let e = s.e(1);
    assert!(e.vel[0] > 0);
    let state = <Substitute as FlightModel>::decode_state(&e.ship.as_ref().unwrap().model.bytes).unwrap();
    assert!(state.steps >= 300);
    // Restore at a boundary and continue equally.
    let bytes = s.w.encode();
    let again: World<Substitute> = World::restore(s.w.content().clone(), s.w.seed(), &bytes, s.tick).unwrap();
    assert_eq!(again.encode(), bytes);
    // Checkpoints are refused across models, both ways.
    assert!(World::<Reference>::restore(s.w.content().clone(), s.w.seed(), &bytes, s.tick).is_err());
    let mut r = Sim::<Reference>::new(synthetic());
    r.step(&[ship(1)]);
    assert!(World::<Substitute>::restore(r.w.content().clone(), r.w.seed(), &r.w.encode(), r.tick).is_err());
    // The identities differ; content without the flight section is refused by both.
    assert_ne!(uc_rules::rules_id_of::<Reference>(), uc_rules::rules_id_of::<Substitute>());
    let bare = Bundle {
        sections: vec![Section::new("ship", Body::Vehicle(pack("ship")))],
    };
    let none = Requirements {
        ship: vec![],
        environment: vec![],
        session: vec![],
    };
    let c = Arc::new(Content::new(bare, [1; 32], &none).unwrap());
    assert!(World::<Reference>::new(c.clone(), UniverseSeed([0; 32])).is_err());
    assert!(World::<Substitute>::new(c, UniverseSeed([0; 32])).is_err());
}

#[test]
fn extreme_inputs_neither_overflow_nor_wrap() {
    // Review r1: i64::MIN angular velocity is out of range on restore, for a ship and for a body.
    for kind in [Kind::Ship, Kind::Body] {
        let mut s = Sim::<Reference>::new(synthetic());
        s.step(&[create(1, kind, 0, [0; 3], [0; 3], [0; 4])]);
        let mut d = encoding::decode(&s.w.encode()).unwrap();
        d.entities.get_mut(&PersistId(1)).unwrap().angular = [i64::MIN, 0, 0];
        let bytes = encoding::encode(&d.registry, d.entities.iter());
        assert!(World::<Reference>::restore(s.w.content().clone(), s.w.seed(), &bytes, s.tick).is_err(), "{kind:?}");
    }
    // Thrust converts and adds exactly, then clamps once.
    let mut s = Sim::<Reference>::new(synthetic());
    s.step(&[create(1, Kind::Body, 0, [0; 3], [0; 3], [0; 4])]);
    s.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().vel = [i64::MIN, i64::MAX, 0]);
    let big = i64::MAX / 60_000 + 7;
    assert_eq!(s.w.apply(&Op::Thrust(s.fence(1), [big, -big, 1]), Tick(s.tick)).code, Code::Applied);
    let expect = (i128::from(i64::MIN) + i128::from(big) * 60_000).clamp(i64::MIN.into(), i64::MAX.into()) as i64;
    let down = (i128::from(i64::MAX) - i128::from(big) * 60_000) as i64;
    assert_eq!(s.e(1).vel, [expect, down, 60_000]);
    // Gravity at the i64 extremes: the corner test neither overflows nor wraps.
    let p = params();
    let g = Environment {
        gravity: [i64::MIN; 3],
        ..Default::default()
    };
    let c = <Reference as FlightModel>::capabilities(&p, &(), &kin(Quat::IDENTITY), Mode::Scm, &g);
    assert!(!c.hover && !c.hover_if_turned);
    let r = <Reference as FlightModel>::step(&p, &(), &kin(Quat::IDENTITY), &Demand::ZERO, &g);
    assert!(matches!(r.linear, Linear::Change(_)));
}

/// A model that records what the seam hands it: the exact position among the kinematics (review r1).
struct Probe;
impl FlightModel for Probe {
    const TAG: u32 = 0x5052_4f42;
    type Params = ();
    type State = [i128; 3];
    fn required() -> &'static [(uc_pack::Kind, u32)] {
        &[]
    }
    fn params(_: &Content, _: u32) -> Result<(), String> {
        Ok(())
    }
    fn initial(_: &()) -> [i128; 3] {
        [0; 3]
    }
    fn encode_state(s: &[i128; 3], out: &mut Vec<u8>) {
        for v in s {
            out.extend(v.to_le_bytes());
        }
    }
    fn decode_state(b: &[u8]) -> Result<[i128; 3], uc_core::ruleset::CodecError> {
        if b.len() != 48 {
            return Err(uc_core::ruleset::CodecError("probe state"));
        }
        Ok([0, 1, 2].map(|i| i128::from_le_bytes(b[i * 16..i * 16 + 16].try_into().unwrap())))
    }
    fn step(_: &(), _: &[i128; 3], k: &Kinematics, _: &Demand, _: &Environment) -> uc_rules::flight::Step<[i128; 3]> {
        uc_rules::flight::Step {
            linear: Linear::Hold,
            dw: [0; 3],
            state: k.position,
            actuation: Default::default(),
        }
    }
    fn capabilities(_: &(), _: &[i128; 3], _: &Kinematics, _: Mode, _: &Environment) -> uc_rules::flight::Capabilities {
        uc_rules::flight::Capabilities {
            hover: true,
            hover_if_turned: true,
            min_flying_speed: 0,
        }
    }
}

#[test]
fn a_model_sees_the_exact_position() {
    let mut s = Sim::<Probe>::new(synthetic());
    s.step(&[create(1, Kind::Ship, 0, [-5, 7, 1 << 40], [0; 3], [0; 4])]);
    let e = s.e(1);
    let seen = Probe::decode_state(&e.ship.as_ref().unwrap().model.bytes).unwrap();
    assert_eq!(seen, e.pos);
}

#[test]
fn content_outside_the_parameter_bounds_is_refused() {
    let mut f = synthetic();
    f.thrusters[0].capacity_mn = 1 << 41;
    assert!(Envelope::decode(&f).is_err());
    let mut f = synthetic();
    f.ifcs.max_speed_mm_s = (1 << 40) / 60_000 + 1;
    assert!(Envelope::decode(&f).is_err());
    let mut f = synthetic();
    f.ifcs.afterburner.angular_velocity_ppm[0] = i64::MAX;
    assert!(Envelope::decode(&f).is_err());
}

/// WP-F4 §5 cost: stages 2–6 for 1,000 flying, turning ships, µs per entity-tick, mean and p99 over ticks. The demand is
/// refreshed every tick (stage 1, not timed), so every measured tick flies. Run in release:
/// `cargo test --release -p uc-rules --test flight -- --ignored --nocapture step_cost`.
#[test]
#[ignore]
fn step_cost_with_1000_flying_ships() {
    let mut s = Sim::<Reference>::new(synthetic());
    for i in 0..1000u64 {
        s.step(&[create(i + 1, Kind::Ship, 0, [i as i64 * 100_000, 0, 0], [0; 3], raw([0.0, 0.0, 1.0], i as f64))]);
    }
    let pilots: Vec<Op> = (1..=1000).map(|i| s.pilot(i, 7, 1)).collect();
    s.step(&pilots);
    let d = Demand {
        linear: [800_000, 200_000, -100_000],
        angular: [300_000, -200_000, 500_000],
        mode: Mode::Scm,
    };
    let ticks = 2_000u64;
    let mut samples = Vec::with_capacity(ticks as usize);
    for k in 0..ticks {
        // Reversing every 300 ticks keeps the controller working (no steady hold).
        let sign = if (k / 300) % 2 == 0 { 1 } else { -1 };
        let dk = Demand {
            linear: d.linear.map(|v| v * sign),
            angular: d.angular.map(|v| v * sign as i32),
            ..d
        };
        s.tick += 1;
        let tick = Tick(s.tick);
        for i in 1..=1000 {
            let op = s.demand(i, 7, 1, dk, 1);
            s.w.apply(&op, tick);
        }
        let start = std::time::Instant::now();
        s.w.advance(tick);
        samples.push(start.elapsed().as_secs_f64() * 1e6 / 1000.0);
    }
    let moving = (1..=1000).filter(|&i| s.e(i).vel != [0; 3] && s.e(i).angular != [0; 3]).count();
    assert_eq!(moving, 1000, "every ship still flying and turning");
    let mean = samples.iter().sum::<f64>() / samples.len() as f64;
    samples.sort_by(f64::total_cmp);
    let p99 = samples[samples.len() * 99 / 100];
    println!("UCRULES_FLIGHT_STEP_COST ships=1000 ticks={ticks} us_per_entity_tick mean={mean:.4} p99={p99:.4}");
}
