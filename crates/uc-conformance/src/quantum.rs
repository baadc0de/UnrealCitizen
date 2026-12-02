//! WP-F6 PR 2's cross-target witnesses (`docs/work-packages/WP-F6-quantum-leg.md` §11 "Witnesses"; printed by `uc-bot`
//! and compared by `scripts/check_determinism.ps1`): the plan of §6.4's legs, the arrival point's construction, the
//! cosine limits and `cos_ppm` at its angles, the requirement's witnesses, `range2_s`, the clamped abort cooldown, the
//! route drive's `k_min`, the obstruction predicate at its boundaries, and the terminal cruise Abort
//! (`quantum_abort_terminal_cruise`, a synthetic flat drive the corpus bundle cannot hold).
use uc_rules::flight::num::U256;
use uc_rules::quantum::{Action, geometry as geo, plan::{Law, Ops, Plan}};

fn hex(u: U256) -> String {
    format!("{:016x}{:016x}{:016x}{:016x}", u.0[3], u.0[2], u.0[1], u.0[0])
}

/// The plans of §6.4's legs on the synthetic profiles, with their peaks and arrival positions.
fn plans() -> Vec<String> {
    let golem = Law::new(219_200_000_000, 1_500_000, 10_246_910_000, 24_495_000_000);
    // The route drives of Appendix B (the archive's Golem, Gladius and C2 `normal` profiles; code review r2, finding 6).
    let gladius = Law::new(161_410_896_000, 1_500_000, 9_393_000_000, 22_045_500_000);
    let c2 = Law::new(532_468_704_000, 190_000_000_000, 4_259_250_000, 5_427_125_000);
    let legs: [(&str, Law, i128, i128); 10] = [
        ("golem-fixture", golem, 0, 1_287_993_655_000 * 3_600_000),
        ("golem-pivot", golem, 0, 1_287_994_655_000 * 3_600_000),
        ("gladius-pivot", gladius, 0, 1_287_994_655_000 * 3_600_000),
        ("c2-pivot", c2, 0, 1_287_994_655_000 * 3_600_000),
        ("golem-10gm", golem, 0, 10_000_000_000_000 * 3_600_000),
        ("golem-30km", golem, 0, 30_000_000 * 3_600_000),
        ("falling-500km", Law::new(83_334, 0, 600, 1), 0, 500_000_000 * 3_600_000),
        ("moving-1.5m", Law::new(60_001, 60_000, 1_000, 1_000), 3_600_000_000, 1_500 * 3_600_000),
        ("flat-r5", Law::new(1, 1, 1, 1), 0, 3_959_999),
        ("flat-from-e", Law::new(1, 1, 1, 1), 60_000, 1_080_002),
    ];
    legs.into_iter()
        .map(|(name, law, v0, l)| {
            let p = Plan::new(&law, v0, l).expect("a plan");
            let mut ops = Ops::default();
            let (mut w, mut peak, mut travelled) = (0, 0, 0);
            for n in 1..=p.n() {
                let (u, w2, _) = p.advance(0, n - 1, w, 0, &mut ops);
                w = w2;
                peak = peak.max(u);
                travelled += u;
            }
            format!(
                "quantum plan {name} n1={} n2={} h={} c={} N={} T={} peak={peak} end={travelled}",
                p.ramp.n1,
                p.ramp.n2,
                p.h,
                p.c,
                p.n(),
                p.t
            )
        })
        .collect()
}

/// Every witness line.
pub fn witness() -> Vec<String> {
    let mut out = plans();
    // The arrival point's construction: an axis, a diagonal, a 1 µm radius, a shifted (σ > 0) case. `d = S − M`, so the
    // route length is `|A − S|` with `S = M + d` (code review r5, finding 4).
    let m = [5i128, -7, 11];
    for (name, d, r_um) in [
        ("axis", [-4_640_557_158_000_000_000i128, 0, 0], 1_050_000_000_000i64),
        ("diagonal", [70_000_000_000, -30_000_000_000, 1], 1_000),
        ("radius-1um", [3_601, 1, 0], 1),
        ("shifted", [1 << 73, 3, -(1 << 72)], 1 << 40),
    ] {
        let a = geo::arrival_point(m, d, r_um);
        let delta: [i128; 3] = std::array::from_fn(|i| a[i] - (m[i] + d[i]));
        let l = geo::route_length(&delta);
        if name == "radius-1um" {
            assert_eq!(l, 1, "the 1 µm witness arrives one s-unit from its start");
        }
        out.push(format!("quantum arrival {name} A={a:?} L={l}"));
    }
    // The cosine limits and cos_ppm at its angles.
    let (p, w) = (uc_rules::quantum::cos_ppm_of_degrees(5f32.to_bits()), uc_rules::quantum::cos_ppm_of_degrees(8f32.to_bits()));
    out.push(format!("quantum cos-limits process={p} warning={w}"));
    let one = 1i64 << 30;
    let at = |deg: f64| {
        let (s, c) = deg.to_radians().sin_cos();
        geo::aim([one, 0, 0], &[(c * 1e18) as i128, (s * 1e18) as i128, 0]).cos_ppm
    };
    out.push(format!(
        "quantum cos 0={} 5={} 8={} 90={} 180={} off-axis-2^85={}",
        at(0.0),
        at(5.0),
        at(8.0),
        at(90.0),
        at(180.0),
        geo::aim([one, 0, 0], &[1 << 85, 1, 0]).cos_ppm
    ));
    // The requirement: review r12's integer sum; the Golem's bits, f32::MAX, 1 m and a distance equal to it.
    let aim_m = |m: i128| geo::aim([one, 0, 0], &[m, 0, 0]);
    out.push(format!(
        "quantum requirement r12={} golem-bits={} f32-max={} one-metre-at-1m={}",
        geo::requirement(&aim_m(1_764_000_000), 64_000_000f32.to_bits(), 1_000_000_000_000_000, 1_000_000_064_000_000),
        geo::requirement(&aim_m(1_289_044_655 * 3_600_000_000), 0x7f7f_fffd, 5_000_000_000, 10_000_000_000),
        geo::requirement(&aim_m(1_289_044_655 * 3_600_000_000), f32::MAX.to_bits(), 5_000_000_000, 10_000_000_000),
        geo::requirement(&aim_m(3_600_000_000), 1f32.to_bits(), 5_000_000_000, 10_000_000_000),
    ));
    // range2_s.
    let r = |bits: u32| geo::range2_s(bits).map_or("unbounded".to_string(), hex);
    out.push(format!(
        "quantum range2 golem={} f32-max={} 1000km={} subnormal={}",
        r(0x7f7f_fffd),
        r(f32::MAX.to_bits()),
        r(1_000_000f32.to_bits()),
        r(1)
    ));
    // The obstruction predicate at its boundaries (µm points).
    let km = 1_000_000_000i128;
    out.push(format!(
        "quantum obstruction graze-in={} graze-out={} start-inside={} endpoint={}",
        geo::obstructs(&[-2_000 * km, 0, 0], &[2_000 * km, 0, 0], &[0, 1_000 * km - 1, 0], 1_000 * km),
        geo::obstructs(&[-2_000 * km, 0, 0], &[2_000 * km, 0, 0], &[0, 1_000 * km, 0], 1_000 * km),
        geo::obstructs(&[0; 3], &[2_000 * km, 0, 0], &[0; 3], 1_000 * km),
        geo::obstructs(&[-85 * km, 0, 0], &[-80 * km, 0, 0], &[0; 3], 90 * km),
    ));
    // The clamped abort cooldown (review r5's flat drive, 3,600 s) and the route drive's k_min.
    let flat = Plan::new(&Law::new(1, 1, 1, 1), 0, 3_959_999).unwrap();
    let u = flat.abort_speed(63);
    let t_abort = (3_600_000_000i128 * 60 * u.min(60_000) * 2 + 60_000_000_000) / 120_000_000_000;
    out.push(format!("quantum abort-cooldown flat u_abort={u} T_abort={t_abort}"));
    let content = ucsim::toy::route_content();
    for ordinal in 0..3 {
        let t = content.quantum(ordinal).unwrap().normal.ticks;
        out.push(format!(
            "quantum ticks ship={ordinal} spool={} delay={} cool={} step_max={} n_cal={} k_min={} n_min={} top_e={}",
            t.spool, t.delay, t.cool, t.step_max, t.n_cal, t.k_min, t.n_min, t.top_e
        ));
    }
    // §11's admission-time timing for the three named route drives (code review r3, finding 5): the archive's six F2
    // fields of each `normal` profile (spool, cooldown and delay in µs; speeds and accelerations) on the route
    // fixture's calibration values (all three drives share them in the archive), admitted by the rules: the cosine
    // limits, the tick counts and `k_min`.
    let golem_pack = content
        .bundle()
        .sections
        .iter()
        .find_map(|s| match &s.body {
            uc_pack::Body::Quantum(q) => Some(q.normal.clone()),
            _ => None,
        })
        .expect("the route bundle's Golem");
    for (name, d, e, a1, a2, spool, cool, delay) in [
        ("golem", 219_200_000_000, 1_500_000, 10_246_910_000, 24_495_000_000, 5_300_000, 14_400_000, 1_500_000),
        ("gladius", 161_410_896_000, 1_500_000, 9_393_000_000, 22_045_500_000, 4_400_000, 11_900_000, 1_500_000),
        ("c2", 532_468_704_000, 190_000_000_000, 4_259_250_000, 5_427_125_000, 9_300_000, 24_000_000, 1_500_000),
    ] {
        let mut p = golem_pack.clone();
        (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2) = (d, e, a1, a2);
        (p.spool_up_us, p.cooldown_us, p.calibration_delay_us) = (spool, cool, delay);
        let a = uc_rules::quantum::Profile::admit(&p).expect("an admitted route drive");
        let t = a.ticks;
        out.push(format!(
            "quantum drive {name} c_process={} c_warning={} spool={} delay={} cool={} step_max={} n_cal={} k_min={} n_min={} top_e={}",
            a.c_process, a.c_warning, t.spool, t.delay, t.cool, t.step_max, t.n_cal, t.k_min, t.n_min, t.top_e
        ));
    }
    out.extend(terminal_cruise());
    out.extend(margins());
    out
}

/// §12 "the grid-edge arrival" and "Two margin cases", on both targets: the route bundle with the planet's destination
/// at 1,999,999 m in its 2,000 km grid (from the star frame: a spinning link only) and, separately, the moon's at
/// 299,999 m in its 300 km grid (from the planet's frame), each admitted at equality of §9's margin; the zero-delay twin
/// flies to it at rest and the line records the arrival's frame, membership, exact position and whether it lies inside
/// the grid (decided exactly).
pub fn margins() -> Vec<String> {
    use uc_protocol::{PersistId, Tick, UniverseSeed};
    use uc_rules::quantum::Phase;
    use uc_rules::{Content, Create, Incarnation, Kind, Op, Requirements, World};
    let cases: [(&str, usize, i64, u32, [i64; 3], [i32; 4], u32, i128); 2] = [
        ("planet", 1, 1_999_999_000_000, 2, [12_850_457_093_000 - 3_000_000_000, 0, 0], [0, 0, 0, 1 << 30], 1, 2_000_000_000_000),
        ("moon", 2, 299_999_000_000, 3, [0, 0, -1_700_000_000], [0, -759_250_125, 0, 759_250_125], 2, 300_000_000_000),
    ];
    let mut lines = vec![];
    for (name, ordinal, arrival_um, frame, pos_mm, orientation, destination, grid_um) in cases {
        let mut bundle = ucsim::toy::route_content().bundle().clone();
        for s in &mut bundle.sections {
            if let uc_pack::Body::World(w) = &mut s.body {
                w.destinations[ordinal].arrival_radius_um = arrival_um;
            }
        }
        let content = std::sync::Arc::new(Content::new(uc_rules::interior::with_inert_interiors(bundle), [0x4d; 32], &Requirements::rules()).expect("admitted at equality"));
        let mut w: World = World::new(content, UniverseSeed([5; 32])).unwrap();
        let ship = Incarnation { entity: PersistId(1), generation: 1 };
        let order = |action, destination| Op::Quantum { ship, pilot: 7, epoch: 1, action, destination };
        let create = Op::Create(Create { id: Some(PersistId(1)), kind: Kind::Ship, frame, content: 1, pos_mm, vel_mm_s: [0; 3], orientation });
        let mut tick = 1u64;
        for op in [create, Op::Pilot { ship, actor: 7, epoch: 1 }, order(Action::Spool, 0), order(Action::Target, destination)] {
            w.apply(&op, Tick(tick));
        }
        w.advance(Tick(tick));
        let q = |w: &World| w.entities()[&PersistId(1)].ship.as_ref().unwrap().quantum;
        while q(&w).phase != Phase::Spooled || q(&w).calibration < q(&w).sample.requirement.max(1) {
            tick += 1;
            w.advance(Tick(tick));
        }
        tick += 1;
        let engaged = w.apply(&order(Action::Engage, 0), Tick(tick)).code;
        w.advance(Tick(tick));
        while q(&w).phase == Phase::Transit {
            tick += 1;
            w.advance(Tick(tick));
        }
        let e = &w.entities()[&PersistId(1)];
        let r = grid_um * 3_600;
        let inside = e.pos.iter().all(|c| c.abs() <= r) && e.pos.iter().map(|c| c * c).sum::<i128>() <= r * r;
        lines.push(format!(
            "quantum margin {name} engage={engaged:?} arrival-tick={tick} frame={} membership={} pos={:?} inside-grid={inside}",
            e.frame, e.membership, e.pos
        ));
    }
    lines
}

/// `quantum_abort_terminal_cruise` (§12): §6.4's flat drive (`D = E` = 1 mm/s, `A₁ = A₂` = 1 mm/s²) departing at
/// `v₀ = E` on a route of 1,080,002 s-units (`h` 1, `c` 17, `N` 19): an Abort at `i` = 3 has `N_eff` = 4 = `i + 1`, so
/// its own tick's publication shows Cooldown; an Abort on the next tick is refused 15.
pub fn terminal_cruise() -> Vec<String> {
    use uc_protocol::{PersistId, Tick, UniverseSeed};
    use uc_rules::{Content, Create, Incarnation, Kind, Op, Requirements, World};
    let route = ucsim::toy::route_content();
    let mut bundle = route.bundle().clone();
    for s in &mut bundle.sections {
        if let uc_pack::Body::Quantum(q) = &mut s.body {
            q.normal.drive_speed_mm_s = 1;
            q.normal.engage_speed_mm_s = 1;
            q.normal.stage_one_accel_mm_s2 = 1;
            q.normal.stage_two_accel_mm_s2 = 1;
            q.normal.calibration_delay_us = 0;
        }
    }
    let content = std::sync::Arc::new(Content::new(uc_rules::interior::with_inert_interiors(bundle), [0x46; 32], &Requirements::rules()).expect("the flat drive"));
    let mut w: World = World::new(content.clone(), UniverseSeed([5; 32])).unwrap();
    let ship = Incarnation { entity: PersistId(1), generation: 1 };
    let order = |action, destination| Op::Quantum { ship, pilot: 7, epoch: 1, action, destination };
    let mut tick = 1u64;
    let mut lines = vec![];
    let create = Op::Create(Create {
        id: Some(PersistId(1)),
        kind: Kind::Ship,
        frame: 3,
        content: 0,
        pos_mm: [-1_050_000_000, 0, 0],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    for op in [create, Op::Pilot { ship, actor: 7, epoch: 1 }, order(Action::Spool, 0), order(Action::Target, 1)] {
        w.apply(&op, Tick(tick));
    }
    w.advance(Tick(tick));
    // The exact start: 1,080,002 s-units beyond the arrival radius, at rest, placed through a restore.
    let mut d = uc_rules::encoding::decode(&w.encode()).unwrap();
    d.entities.get_mut(&PersistId(1)).unwrap().pos = [-1_050_000_000 * 3_600_000 - 1_080_002, 0, 0];
    let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
    w = World::restore(content, w.seed(), &bytes, tick).unwrap();
    while w.entities()[&PersistId(1)].ship.as_ref().unwrap().quantum.phase != uc_rules::quantum::Phase::Spooled
        || w.entities()[&PersistId(1)].ship.as_ref().unwrap().quantum.calibration < 5_000_000_000
    {
        tick += 1;
        w.advance(Tick(tick));
    }
    // Thrust (forward 1 mm/s: v₀ = E_v) then Engage, in one batch.
    tick += 1;
    let e = &w.entities()[&PersistId(1)];
    let fence = uc_rules::Fence { entity: PersistId(1), generation: 1, frame: e.frame, membership: e.membership };
    w.apply(&Op::Thrust(fence, [1, 0, 0]), Tick(tick));
    let o = w.apply(&order(Action::Engage, 0), Tick(tick));
    let leg = w.entities()[&PersistId(1)].ship.as_ref().unwrap().quantum.leg.expect("departed");
    lines.push(format!(
        "quantum terminal-cruise engage={:?} v0={} h={} c={} N={}",
        o.code,
        leg.v0,
        leg.h,
        leg.c,
        2 * leg.h + leg.c
    ));
    w.advance(Tick(tick));
    for _ in 0..2 {
        tick += 1;
        w.advance(Tick(tick));
    }
    tick += 1;
    let abort = w.apply(&order(Action::Abort, 0), Tick(tick));
    let events = w.advance(Tick(tick));
    let q = w.entities()[&PersistId(1)].ship.as_ref().unwrap().quantum;
    lines.push(format!(
        "quantum terminal-cruise abort-tick={tick} code={:?} events={:?} then={:?} state={:?} cooldown_end={} pos={:?}",
        abort.code,
        abort.events.iter().map(|e| e.code).collect::<Vec<_>>(),
        events.iter().map(|e| e.code).collect::<Vec<_>>(),
        q.phase,
        q.cooldown_end,
        w.entities()[&PersistId(1)].pos
    ));
    tick += 1;
    let again = w.apply(&order(Action::Abort, 0), Tick(tick));
    lines.push(format!("quantum terminal-cruise second-abort result={:#x}", again.result));
    lines
}

// ---- The real route (§12 "The real route"): `uc-bot --quantum-route RECORD [BUNDLE [PLACEMENT]]` ----

/// §6.4's law, from rest, computed here apart from `uc_rules::quantum::plan` (the real route's arrival-tick oracle): the
/// ramp's speeds (stage one `i a₁` to `E_v`, stage two `E_v + round_half_away(K G(j) ÷ H)`), the shortest `h` with
/// `2 P(h) ≥ L` or the full ramp and `c = ⌈(L − 2 P(top)) ÷ D_v⌉` cruise ticks. Returns `(n₁, n₂, h, c, N)`. Every product,
/// sum and quotient is a big integer (no `i128` bound to leave; code review r3, finding 1), and half-away rounding of
/// the non-negative quotients is decided from the quotient and the remainder, never by doubling the numerator. `None`
/// only for a profile §9 does not admit (a zero acceleration sum).
pub fn plan_ticks(d: i64, e: i64, a1: i64, a2: i64, l: i128) -> Option<(u64, u64, u64, u64, u64)> {
    use num_bigint::BigInt;
    use num_traits::{ToPrimitive, Zero};
    let big = |v: i128| BigInt::from(v);
    let (d, e, a1, a2, l) = (big(d.into()), big(e.into()), big(a1.into()), big(a2.into()), big(l));
    if (&a1 + &a2).is_zero() || a1.is_zero() {
        return None;
    }
    // round_half_away(n ÷ q) for n ≥ 0, q > 0: the quotient, plus one when twice the remainder reaches q.
    let half = |n: &BigInt, q: &BigInt| {
        let (quot, rem) = (n / q, n % q);
        if &rem * 2 >= *q { quot + 1 } else { quot }
    };
    let (dv, ev, a1v): (BigInt, BigInt, BigInt) = (&d * 60_000, &e * 60_000, &a1 * 1_000);
    let n1 = (&ev + &a1v - 1) / &a1v;
    let n2 = half(&((&d - &e) * 120), &(&a1 + &a2)).max(BigInt::from(1));
    let (k, hden) = (&dv - &ev, &n2 * &n2 * (&a1 + &a2));
    let top = &n1 + &n2;
    let (mut p, mut i) = (BigInt::zero(), BigInt::from(1));
    while i <= top {
        let v = if i < n1 {
            &i * &a1v
        } else if i == n1 {
            ev.clone()
        } else {
            let j = &i - &n1;
            let g = &a1 * 2 * &n2 * &j + (&a2 - &a1) * &j * &j;
            &ev + half(&(&k * g), &hden)
        };
        p += v;
        if &p * 2 >= l {
            let (n1, n2, h) = (n1.to_u64()?, n2.to_u64()?, i.to_u64()?);
            return Some((n1, n2, h, 0, 2 * h));
        }
        i += 1;
    }
    let c: BigInt = (&l - &p * 2 + &dv - 1) / &dv;
    let (n1, n2, top, c) = (n1.to_u64()?, n2.to_u64()?, top.to_u64()?, c.to_u64()?);
    Some((n1, n2, top, c, 2 * top + c))
}

/// The spawn's orientation (`UC_CREATE`'s words, scale 2³⁰) turning body +X onto the unit direction `u`: the shortest
/// arc from +X (binary64). The antiparallel direction has no shortest arc (its half-way quaternion is zero, which
/// `UC_CREATE` would read as the identity: code review r3, finding 6); it takes the canonical 180° turn about +Z.
pub fn facing(u: [f64; 3]) -> [i32; 4] {
    let arc = [0.0, -u[2], u[1], 1.0 + u[0]];
    let an = arc.iter().map(|c| c * c).sum::<f64>().sqrt();
    if an < 1e-12 {
        return [0, 0, 1 << 30, 0];
    }
    arc.map(|c| (c / an * f64::from(1u32 << 30)).round() as i32)
}

/// A quaternion `(x, y, z, w)` in binary64 (independent of the rules' quantised matrices).
#[derive(Clone, Copy, Debug)]
struct Q64([f64; 4]);
impl Q64 {
    fn of(q: [i32; 4]) -> Q64 {
        let v = q.map(f64::from);
        let n = (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]).sqrt();
        Q64(v.map(|c| c / n))
    }
    fn mul(self, o: Q64) -> Q64 {
        let ([ax, ay, az, aw], [bx, by, bz, bw]) = (self.0, o.0);
        Q64([
            aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz,
        ])
    }
    fn conj(self) -> Q64 {
        let [x, y, z, w] = self.0;
        Q64([-x, -y, -z, w])
    }
    fn rotate(self, v: [f64; 3]) -> [f64; 3] {
        let p = self.mul(Q64([v[0], v[1], v[2], 0.0])).mul(self.conj());
        [p.0[0], p.0[1], p.0[2]]
    }
}
/// A world frame's pose in the system's root coordinates at `tick` (binary64): translation (mm) and orientation, a
/// spinning body's orientation `q_epoch ⊗ spin(+Z, −θ(tick))`.
fn pose_of(w: &uc_pack::World, k: usize, tick: u64) -> ([f64; 3], Q64) {
    let f = &w.frames[k];
    let mut q = Q64::of(f.orientation);
    if let Some(b) = w.bodies.iter().find(|b| b.frame as usize == k)
        && b.rotation_period.si != 0
    {
        let d = 60 * u128::try_from(b.rotation_period.si).unwrap();
        let n = (1_000 * u128::from(tick)) % d;
        let h = std::f64::consts::PI * n as f64 / d as f64;
        q = q.mul(Q64([0.0, 0.0, -h.sin(), h.cos()]));
    }
    let t = f.translation_um.map(|v| v as f64 / 1_000.0);
    match f.parent {
        None => (t, q),
        Some(p) => {
            let (pt, pq) = pose_of(w, p as usize, tick);
            let r = pq.rotate(t);
            ([pt[0] + r[0], pt[1] + r[1], pt[2] + r[2]], pq.mul(q))
        }
    }
}

/// One publication's arrays.
struct View {
    header: ucsim::UcPublication,
    frames: Vec<ucsim::UcFrame>,
    entities: Vec<ucsim::UcEntityView>,
    events: Vec<ucsim::UcEvent>,
    motions: Vec<ucsim::UcMotion>,
    quantums: Vec<ucsim::UcQuantum>,
}
fn read_view(s: *mut ucsim::UcSession) -> View {
    use ucsim::*;
    let mut h = UcPublication::default();
    let probe = UcBuffers::empty();
    // SAFETY: a live session, records owned here.
    unsafe { uc_read(s, &UcCursor::default(), &probe, &mut h) };
    let mut v = View {
        header: h,
        frames: vec![UcFrame::default(); h.frame_count as usize],
        entities: vec![UcEntityView::default(); h.entity_count as usize],
        events: vec![UcEvent::default(); h.event_count as usize],
        motions: vec![UcMotion::default(); h.motion_count as usize],
        quantums: vec![UcQuantum::default(); h.quantum_count as usize],
    };
    let mut receipts = vec![UcReceipt::default(); h.receipt_count as usize];
    let mut tombstones = vec![UcTombstone::default(); h.tombstone_count as usize];
    let mut actuations = vec![UcActuation::default(); h.actuation_count as usize];
    let mut b = UcBuffers::empty();
    b.frames = v.frames.as_mut_ptr();
    b.frame_capacity = v.frames.len() as u32;
    b.entities = v.entities.as_mut_ptr();
    b.entity_capacity = v.entities.len() as u32;
    b.events = v.events.as_mut_ptr();
    b.event_capacity = v.events.len() as u32;
    b.receipts = receipts.as_mut_ptr();
    b.receipt_capacity = receipts.len() as u32;
    b.tombstones = tombstones.as_mut_ptr();
    b.tombstone_capacity = tombstones.len() as u32;
    b.motions = v.motions.as_mut_ptr();
    b.motion_capacity = v.motions.len() as u32;
    b.actuations = actuations.as_mut_ptr();
    b.actuation_capacity = actuations.len() as u32;
    b.quantums = v.quantums.as_mut_ptr();
    b.quantum_capacity = v.quantums.len() as u32;
    let mut h = UcPublication::default();
    // SAFETY: as above; every array sized from the probe.
    assert_eq!(unsafe { uc_read(s, &UcCursor::default(), &b, &mut h) }, UC_OK);
    v.header = h;
    v
}

/// The real route's witness (WP-F6 §12): the ship of the scenario record's placement (default its last: the Golem on
/// Green Glade's pad in `phase1_route`) 100 m above its landing area's pad, aligned with Hurston's marker, at rest;
/// Spool and Target (Hurston's destination, resolved from the bundle by its record) at tick 1; Engage when the published
/// flags say calibrated and aligned; each event, the leg, the arrival and its four assertions. Returns the lines and
/// whether every assertion passed.
pub fn route(path: &str, bundle: Option<&str>, placement: Option<usize>) -> Result<(String, bool), String> {
    use std::ptr;
    use ucsim::*;
    if !path.ends_with(".json") {
        return Err("give the prepared scenario record (its placement names the ship and the pad)".into());
    }
    let text = std::fs::read_to_string(path).map_err(|e| format!("{path}: {e}"))?;
    let record: serde_json::Value = serde_json::from_str(&text).map_err(|e| format!("{path}: {e}"))?;
    let definition: serde_json::Value =
        serde_json::from_str(record["definition"].as_str().ok_or("the record has no definition")?).map_err(|e| e.to_string())?;
    let placements = definition["placements"].as_array().ok_or("the definition has no placements")?;
    // An explicit placement by its index, the default the last (code review r2, finding 8): never an unchecked index.
    let p = match placement {
        Some(i) => placements
            .get(i)
            .ok_or_else(|| format!("placement {i} is out of range: the record has {} placements", placements.len()))?,
        None => placements.last().ok_or("the record has no placements (0 placements)")?,
    };
    // The record resolved to an absolute path first, so a bare file name works too (code review r7, finding 1).
    let record_path = std::fs::canonicalize(path).map_err(|e| format!("{path}: {e}"))?;
    let scenario = record["scenario"].as_str().ok_or("the record names no scenario")?;
    // The bundle the record names (`bundle.pack`, relative to the content root), unless given (a copy on Linux); either
    // way its digest must be the one recorded at preparation (code review r2, finding 7).
    let recorded = record["bundle"]["digest"].as_str().ok_or("the record has no bundle digest")?;
    let bundle_path = match bundle {
        Some(b) => std::path::PathBuf::from(b),
        None => {
            let root = record_path.parent().and_then(|p| p.parent()).ok_or("the record's content root")?;
            root.join(record["bundle"]["pack"].as_str().ok_or("the record names no bundle pack")?)
        }
    };
    let (vehicle, area) = (p["vehicle"].as_str().unwrap_or_default(), p["landing_area"].as_str().unwrap_or_default());
    let bytes = std::fs::read(&bundle_path).map_err(|e| format!("{}: {e}", bundle_path.display()))?;
    let (bundle, digest) = uc_pack::Bundle::decode(&bytes).map_err(|e| format!("{e:#}"))?;
    if digest.to_hex().as_str() != recorded {
        return Err(format!(
            "{}: bundle digest {digest} is not the one the record {path} names ({recorded})",
            bundle_path.display()
        ));
    }
    let mut lines = vec![format!("quantum-route bundle={scenario} digest={digest} ship={vehicle} landing_area={area}")];
    let world = bundle
        .sections
        .iter()
        .find_map(|s| match &s.body {
            uc_pack::Body::World(w) => Some(w.clone()),
            _ => None,
        })
        .ok_or("no world section")?;
    let vehicles: Vec<&str> =
        bundle.sections.iter().filter(|s| s.body.kind() == uc_pack::Kind::Vehicle).map(|s| s.id.as_str()).collect();
    let content = vehicles.iter().position(|v| *v == vehicle).ok_or("the placement's vehicle is not in the bundle")? as u32;
    let drive = bundle
        .sections
        .iter()
        .find_map(|s| match &s.body {
            uc_pack::Body::Quantum(q) if s.id == vehicle => Some(q.normal.clone()),
            _ => None,
        })
        .ok_or("the placement's vehicle has no quantum section")?;
    let la = world.landing_areas.iter().find(|l| l.guid == area).ok_or("no such landing area")?;
    let env = bundle
        .sections
        .iter()
        .find_map(|s| match &s.body {
            uc_pack::Body::Environment(p) if s.id == la.environment => Some(p),
            _ => None,
        })
        .ok_or("the landing area's environment")?;
    let pad = env.poses.iter().find(|p| p.id == la.pad).ok_or("the landing area's pad")?;
    let (dest_ordinal, dest) = world
        .destinations
        .iter()
        .enumerate()
        .find(|(_, d)| d.record == "StarMapObject.Stanton1")
        .ok_or("no Hurston destination")?;
    let (frame, hurston) = (la.frame + 1, dest.frame + 1);
    // The spawn: 100 m above the pad in its frame, aligned with Hurston's marker (binary64, the shortest arc from +X).
    let pos_mm = [i64::from(pad.initial.origin[0]), i64::from(pad.initial.origin[1]), i64::from(pad.initial.origin[2]) + 100_000];
    let (ft, fq) = pose_of(&world, la.frame as usize, 0);
    let (ht, hq) = pose_of(&world, dest.frame as usize, 0);
    let r = fq.rotate(pos_mm.map(|v| v as f64));
    let s_root = [ft[0] + r[0], ft[1] + r[1], ft[2] + r[2]];
    let r = hq.rotate(dest.marker_um.map(|v| v as f64 / 1_000.0));
    let marker = [ht[0] + r[0], ht[1] + r[1], ht[2] + r[2]];
    let d = fq.conj().rotate(std::array::from_fn(|i| marker[i] - s_root[i]));
    let n = (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]).sqrt();
    let u = d.map(|c| c / n);
    let orientation = facing(u);
    lines.push(format!("quantum-route spawn frame={frame} pos_mm={pos_mm:?} orientation={orientation:?} destination={dest_ordinal}"));

    // The session, through the C ABI.
    let mut cfg = UcConfig::toy();
    cfg.pack_digest = *digest.as_bytes();
    let mut s = ptr::null_mut();
    // SAFETY: the config and the bytes outlive the call.
    let rc = unsafe { uc_create_with_pack(&cfg, bytes.as_ptr(), bytes.len() as u32, &mut s) };
    if rc != UC_OK {
        return Err(format!("uc_create_with_pack returned {rc}"));
    }
    struct Guard(*mut UcSession);
    impl Drop for Guard {
        fn drop(&mut self) {
            // SAFETY: the session this guard owns, destroyed once.
            unsafe { uc_destroy(self.0) };
        }
    }
    let session = Guard(s);
    let mut seq = 0u64;
    let mut submit = |kind: u32, words: [u64; 12], generation: u64, target: u64| {
        seq += 1;
        let mut c = UcCommand::new(kind, 1);
        c.header.generation = generation;
        c.header.source_seq = seq;
        c.header.request_id = seq;
        c.header.target_tick = target;
        c.payload = UcPayload { raw: words };
        let mut a = UcAdmission::default();
        // SAFETY: one command and one admission, owned here.
        let rc = unsafe { uc_submit(session.0, &c, 1, &mut a) };
        assert!(rc == UC_OK && a.code == UC_ACCEPTED, "admission {rc} {}", a.code);
    };
    let mut create = create_words(UC_KIND_SHIP, frame, content, pos_mm, [0; 3]);
    let word = |a: i32, b: i32| u64::from(a as u32) | (u64::from(b as u32) << 32);
    create[8] = word(orientation[0], orientation[1]);
    create[9] = word(orientation[2], orientation[3]);
    let order = |action: u32, destination: u32| {
        let mut w = [0u64; 12];
        w[0] = 7;
        w[1] = 1;
        w[2] = u64::from(action) | (u64::from(destination) << 32);
        w
    };
    submit(UC_CREATE, create, 0, 1);
    let mut pilot = [0u64; 12];
    pilot[0] = 7;
    pilot[1] = 1;
    submit(UC_PILOT, pilot, 1, 1);
    submit(UC_QUANTUM, order(UC_QT_SPOOL, 0), 1, 1);
    submit(UC_QUANTUM, order(UC_QT_TARGET, dest_ordinal as u32), 1, 1);

    let mut engaged = false;
    let mut pass = true;
    let mut last_transit: Option<(UcQuantum, u64, u64)> = None;
    let (mut arrived, mut dropped) = (0, 0);
    for _ in 0..4_000 {
        // SAFETY: the live session.
        assert_eq!(unsafe { uc_step(session.0, 1) }, UC_OK);
        let v = read_view(session.0);
        let tick = v.header.tick;
        let e = *v.entities.iter().find(|e| e.entity == 1).ok_or("the ship")?;
        let own = *v.frames.iter().find(|f| f.kind == UC_FRAME_SHIP && f.owner == 1).ok_or("the ship's frame")?;
        let q = *v.quantums.iter().find(|q| q.entity == 1).ok_or("the ship's quantum view")?;
        for ev in v.events.iter().filter(|ev| ev.code >= 64) {
            lines.push(format!("quantum-route event tick={tick} code={} entity={}", ev.code, ev.entity));
            arrived += usize::from(ev.code == UC_QT_ARRIVED);
            dropped += usize::from(ev.code == UC_QT_DROPPED);
        }
        if q.state == 3 {
            if last_transit.is_none() {
                lines.push(format!(
                    "quantum-route departure tick={} route_frame={} length_mm={} arrival_tick={}",
                    q.departure_tick, q.route_frame, q.length_mm, q.arrival_tick
                ));
            }
            last_transit = Some((q, e.membership_epoch, own.epoch));
        } else if let Some((lt, membership, epoch)) = last_transit.filter(|_| arrived + dropped > 0) {
            let mut check = |ok: bool, what: String| {
                lines.push(format!("quantum-route check {} {what}", if ok { "PASS" } else { "FAIL" }));
                pass &= ok;
            };
            check(e.frame == hurston, format!("(i) frame={} hurston={hurston}", e.frame));
            check(
                e.membership_epoch == membership + 1 && own.epoch == epoch + 1,
                format!("(ii) membership {membership}->{} frame epoch {epoch}->{}", e.membership_epoch, own.epoch),
            );
            // (iii) The oracle, apart from the rules: A from S, the marker and the arrival radius in binary64, carried
            // into Hurston's frame at q(k) from the bundle's spin and epoch.
            let dm: [f64; 3] = std::array::from_fn(|i| s_root[i] - marker[i]);
            let dn = (dm[0] * dm[0] + dm[1] * dm[1] + dm[2] * dm[2]).sqrt();
            let radius = dest.arrival_radius_um as f64 / 1_000.0;
            let a: [f64; 3] = std::array::from_fn(|i| marker[i] + radius * dm[i] / dn);
            let (ht, hq) = pose_of(&world, dest.frame as usize, tick);
            let local = hq.conj().rotate([a[0] - ht[0], a[1] - ht[1], a[2] - ht[2]]);
            let m = v.motions.iter().find(|m| m.entity == 1).ok_or("the ship's motion")?;
            let exact: [i128; 3] = std::array::from_fn(|i| i128::from(e.pos_mm[i]) * 3_600_000 + i128::from(m.s_um3600[i]));
            let err = (0..3).map(|i| (exact[i] as f64 / 3_600_000.0 - local[i]).powi(2)).sum::<f64>().sqrt();
            // The bound (code review r4, finding 2), from the carried offset `|d|` (the arrival point in Hurston's frame):
            // F5 §2.4's link bound for a body-fixed point, `11 · 2⁻³¹ |d| + √3/2` s-units (q(t) within 2⁻²⁸ rad of the
            // analytic spin, and the reframe's quantised matrix), plus `ε_A` = 10 s-units, plus this oracle's own
            // binary64 rounding (8 ulps of the largest coordinate it forms, about 0.02 mm at Hurston).
            let d_mm = local.iter().map(|c| c * c).sum::<f64>().sqrt();
            let scale = s_root.iter().chain(&marker).chain(&ht).fold(0f64, |m, c| m.max(c.abs()));
            let tolerance = 11.0 * 2f64.powi(-31) * d_mm + (3f64.sqrt() / 2.0 + 10.0) / 3_600_000.0 + 8.0 * f64::EPSILON * scale;
            check(
                err <= tolerance,
                format!("(iii) position s-units={exact:?} oracle_mm={local:.3?} error_mm={err:.4} bound_mm={tolerance:.4}"),
            );
            check(
                lt.destination == dest_ordinal as u32 + 1 && arrived == 1 && dropped == 0 && lt.arrival_tick == tick,
                format!(
                    "(iv) last transit destination={} arrival_tick={} header_tick={tick} arrived={arrived} dropped={dropped}",
                    lt.destination, lt.arrival_tick
                ),
            );
            // (v) The arrival tick, apart from the rules' plan (code review r2, finding 4): `N` of §6.4's law from the
            // prepared drive (from rest) and the route length from the spawn, Hurston's marker and arrival radius in
            // binary64, decided robustly (the same `N` 1 mm either side); the prediction and the arrival publication
            // are both `k₀ + N − 1`.
            let length_mm = dn - radius;
            let n_of = |mm: f64| {
                plan_ticks(drive.drive_speed_mm_s, drive.engage_speed_mm_s, drive.stage_one_accel_mm_s2, drive.stage_two_accel_mm_s2, (mm * 3_600_000.0).round() as i128)
            };
            let oracle = n_of(length_mm);
            let robust = oracle.is_some() && n_of(length_mm - 1.0) == oracle && n_of(length_mm + 1.0) == oracle;
            let (n1, n2, h, c, n) = oracle.unwrap_or_default();
            let expected = lt.departure_tick + n - 1;
            check(
                robust && lt.arrival_tick == expected && tick == expected,
                format!(
                    "(v) oracle length_mm={length_mm:.3} n1={n1} n2={n2} h={h} c={c} N={n} k0={} expected={expected} predicted={} header_tick={tick} robust={robust}",
                    lt.departure_tick, lt.arrival_tick
                ),
            );
            lines.push(format!("quantum-route arrival tick={tick} state_hash={}", crate::hex(v.header.state_hash)));
            return Ok((lines.join("\n"), pass));
        } else if q.state == 2 && q.flags & 3 == 3 && !engaged {
            submit(UC_QUANTUM, order(UC_QT_ENGAGE, 0), e.generation, tick + 1);
            engaged = true;
            lines.push(format!("quantum-route engage tick={} (calibrated and aligned at {tick})", tick + 1));
        }
    }
    lines.push("quantum-route FAIL no arrival within 4,000 ticks".into());
    Ok((lines.join("\n"), false))
}
