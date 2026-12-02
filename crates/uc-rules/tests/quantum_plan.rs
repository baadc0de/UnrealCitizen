//! WP-F6 PR 2's numerics, plan and geometry (`docs/work-packages/WP-F6-quantum-leg.md` §5.2, §6.1–§6.6, §9–§11, §12
//! "The route geometry", "The plan and the leg"), each against an independent oracle (`support/plan_oracle.rs`, big
//! integers, no code shared with `uc_rules::quantum`): `mul_div` and the 256-bit division, the plan of every leg of
//! §6.4's table, the scaled law's guarantees, the abort mirror, the counters' limits, the radius, range and
//! obstruction predicates, the arrival point and route length, and the calibration's angle and requirement.
#[path = "support/plan_oracle.rs"]
mod plan_oracle;

use num_bigint::BigInt;
use num_traits::ToPrimitive;
use plan_oracle::{Drive, GOLEM, arrival_error};
use uc_rules::flight::num::{Rounding, U256, mul_div};
use uc_rules::quantum::geometry as geo;
use uc_rules::quantum::plan::{Law, Ops, Plan, PlanError, a_max};

/// A deterministic generator.
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn below(&mut self, n: u64) -> u64 {
        self.next() % n
    }
    fn u128(&mut self) -> u128 {
        (u128::from(self.next()) << 64) | u128::from(self.next())
    }
}
fn law(d: Drive) -> Law {
    Law::new(d.d as i64, d.e as i64, d.a1 as i64, d.a2 as i64)
}

// ---- §11: the 256-bit helpers ----

#[test]
fn mul_div_matches_a_big_integer_oracle_at_its_extremes() {
    let mut r = Rng(0x1234_5678_9abc_def1);
    let check = |a: u128, b: u128, d: u128| {
        let p = BigInt::from(a) * BigInt::from(b);
        let (q, rem) = (&p / BigInt::from(d), &p % BigInt::from(d));
        if q.bits() > 127 {
            return;
        }
        let q = q.to_u128().unwrap();
        assert_eq!(mul_div(a, b, d, Rounding::Floor), q, "{a} × {b} ÷ {d}");
        let up = u128::from(rem * 2u32 >= BigInt::from(d));
        assert_eq!(mul_div(a, b, d, Rounding::HalfAway), q + up, "{a} × {b} ÷ {d}, half away");
        let (dq, dr) = U256::mul(a, b).div_rem(d);
        assert_eq!((dq, BigInt::from(dr)), (Some(q), &p % BigInt::from(d)));
    };
    for _ in 0..20_000 {
        let (a, b) = (r.u128() >> r.below(128), r.u128() >> r.below(128));
        let d = (r.u128() >> r.below(128)).max(1);
        check(a, b, d);
    }
    // The ranges the rules use: K G(j) up to 2¹³⁶ over H up to 2⁷³ (row F6-4); L Wc up to 2¹⁵³ over T (row F6-5).
    check(1 << 62, 1 << 74, (1 << 73) - 1);
    check((1 << 76) - 1, (1 << 77) - 3, (1 << 77) - 1);
    check((1 << 63) + 1, (1 << 73) + 7, 1 << 64);
    // Ties: half away rounds them up (every operand non-negative).
    assert_eq!(mul_div(3, 1, 2, Rounding::HalfAway), 2);
    assert_eq!(mul_div(5, 1 << 100, 2 << 100, Rounding::HalfAway), 3);
    assert_eq!(mul_div(5, 1 << 100, 2 << 100, Rounding::Floor), 2);
    // Divisors of one limb and of two, normalised and not.
    for d in [1u128, 3, u128::from(u64::MAX), 1 << 64, (1 << 64) + 1, u128::MAX, 1 << 127] {
        check(u128::MAX, u128::MAX >> 1, d);
    }
}

// ---- §6.4: the plan ----

/// The rules' plan against the oracle: `(n₁, n₂, h, c, N, T)`, every position, the peak.
fn agrees(d: Drive, v0: i128, l: i128) -> (Plan, plan_oracle::OraclePlan) {
    let p = Plan::new(&law(d), v0, l).expect("a plan");
    let o = d.plan(v0, l, true).expect("an oracle plan");
    assert_eq!(
        (p.ramp.n1 as i128, p.ramp.n2 as i128, i128::from(p.h), i128::from(p.c), p.n() as i128, p.t),
        (o.n1, o.n2, o.h, o.c, o.n, o.t),
        "{d:?} v0 {v0} L {l}"
    );
    let mut ops = Ops::default();
    let mut w = 0i128;
    for n in 1..=p.n() {
        let (u, w2, _) = p.advance(0, n - 1, w, 0, &mut ops);
        w = w2;
        assert_eq!(u, o.d(n as i128), "{d:?} L {l}: d({n})");
        assert_eq!(p.z(n, w, &mut ops), o.z[n as usize]);
    }
    assert_eq!(o.z[o.n as usize], l, "Z(N) = L");
    (p, o)
}

/// Appendix B's rows that the fixtures can produce, recomputed by the oracle and compared with the brief's values.
#[test]
fn the_plans_of_appendix_b() {
    // The route fixture: L = 1,287,993,655 m from rest.
    let l = 1_287_993_655_000i128 * 3_600_000;
    let (p, o) = agrees(GOLEM, 0, l);
    println!("fixture: n1 {} n2 {} h {} c {} N {} T {} peak {} κ {:.6}", o.n1, o.n2, o.h, o.c, o.n, o.t, o.peak(), l as f64 / o.t as f64);
    assert_eq!((o.n1, o.n2, o.h, o.c, o.n, o.t), (1, 757, 579, 0, 1_158, 4_644_740_959_273_069_142));
    assert_eq!(o.peak(), 9_052_729_902_881_880);
    assert_eq!(o.d(579), o.d(580), "the two central moves are equal");
    assert_eq!(o.d(1), 89_845_687_386);
    // The ramp's accelerations (Appendix B).
    let mut ops = Ops::default();
    let a = |i: u64, ops: &mut Ops| p.ramp.speed(i, ops) - p.ramp.speed(i - 1, ops);
    assert_eq!(a(1, &mut ops), 90_000_000_000);
    assert_eq!(a(2, &mut ops), 10_257_956_517_346);
    assert_eq!(a(758, &mut ops), 24_489_493_945_005);
    // Green Glade's pivot: 1,287,994,655 m.
    let pivot = agrees(GOLEM, 0, 1_287_994_655_000 * 3_600_000).1;
    assert_eq!((pivot.n, pivot.t, pivot.peak()), (1_158, 4_644_740_959_273_069_142, 9_052_736_931_433_509));
    // 10 Gm: the full ramp and 2,083 cruise ticks.
    let g10 = agrees(GOLEM, 0, 10_000_000_000_000 * 3_600_000).1;
    assert_eq!((g10.n1, g10.n2, g10.h, g10.c, g10.n), (1, 757, 758, 2_083, 3_599));
    assert_eq!((g10.t, g10.peak()), (36_003_876_625_797_420_954, 13_150_583_891_867_602));
    // 30 km.
    let k30 = agrees(GOLEM, 0, 30_000_000 * 3_600_000).1;
    assert_eq!((k30.h, k30.c, k30.n, k30.t, k30.peak()), (4, 0, 8, 123_966_076_487_810, 26_937_991_719_652));
    // Review r2's falling profile, 500 km: n₂ 16,639, its first and last accelerations 599,984 and 1,018.
    let falling = Drive { d: 83_334, e: 0, a1: 600, a2: 1 };
    let f = falling.plan(0, 500_000_000 * 3_600_000, false).unwrap();
    assert_eq!((f.n1, f.n2, f.h, f.c, f.n, f.t), (0, 16_639, 16_639, 337_830, 371_108, 1_800_003_781_401_496));
    let fp = Plan::new(&law(falling), 0, 500_000_000 * 3_600_000).unwrap();
    assert_eq!((fp.h, fp.c, fp.t), (16_639, 337_830, f.t));
    assert_eq!((f.v[1] - f.v[0], f.v[16_639] - f.v[16_638]), (599_984, 1_018));
    assert!(f.v.windows(2).all(|w| w[1] >= w[0]), "never a negative acceleration");
    // Review r3's moving departure: E 60,000, D 60,001, A₁ = A₂ = 1,000 mm/s², v₀ = E, 1.5 m.
    let moving = Drive { d: 60_001, e: 60_000, a1: 1_000, a2: 1_000 };
    let m = agrees(moving, moving.ev(), 1_500 * 3_600_000).1;
    assert_eq!((m.n1, m.n2, m.h, m.c, m.n, m.t, m.peak()), (0, 1, 1, 0, 2, 7_200_120_000, 2_700_000_000));
    // Review r5's flat drive: the middle move d(63) = 60,001 the only one above D_v.
    let flat = Drive { d: 1, e: 1, a1: 1, a2: 1 };
    let fl = agrees(flat, 0, 3_959_999).1;
    assert_eq!((fl.n1, fl.n2, fl.h, fl.c, fl.n, fl.t), (60, 1, 61, 3, 125, 3_960_000));
    assert_eq!(fl.d(63), 60_001);
    assert!((1..=125).filter(|&k| k != 63).all(|k| fl.d(k) <= 60_000));
    // The flat leg from v₀ = E: h 1, c 17, N 19.
    let fe = agrees(flat, 60_000, 1_080_002).1;
    assert_eq!((fe.h, fe.c, fe.n), (1, 17, 19));
}

/// The scaled law's guarantees on the fixture and on many legs (§6.4 "What the scaled law guarantees").
#[test]
fn the_scaled_law_holds_on_every_leg_tested() {
    let mut r = Rng(42);
    let mut legs = vec![(GOLEM, 0, 1_287_993_655_000i128 * 3_600_000), (GOLEM, 0, 30_000_000 * 3_600_000)];
    for _ in 0..200 {
        let d = 1 + r.below(1 << 20) as i128;
        let e = r.below(d as u64 + 1) as i128;
        let a1 = 1 + r.below(1 << 12) as i128;
        let a2 = 1 + r.below(1 << 12) as i128;
        let drive = Drive { d, e, a1, a2 };
        if drive.speeds(0).1 + drive.speeds(0).0 > 1 << 12 {
            continue;
        }
        let v0 = r.below(drive.ev() as u64 + 1) as i128;
        let l = (1 << 20) + r.below(1 << 40) as i128;
        legs.push((drive, v0, l));
    }
    let (mut interior, mut middle) = (0f64, 0f64);
    for (d, v0, l) in legs {
        let (p, o) = agrees(d, v0, l);
        // Errors in exact rationals: e(k) = (d(k) T − L W(k)) ÷ T.
        let t = BigInt::from(o.t);
        let err = |dk: i128, wk: i128| (BigInt::from(dk) * &t - BigInt::from(l) * BigInt::from(wk)).to_f64().unwrap() / o.t as f64;
        let mid = if o.n % 2 == 1 { (o.n + 1) / 2 } else { o.n / 2 + 1 };
        for k in 1..=o.n {
            let e = err(o.d(k), o.w(k));
            if k == mid {
                assert!((-1e-6..2.0).contains(&e), "middle move error {e}");
                assert!(o.d(k) <= o.w(k) + 1);
            } else {
                assert!(e > -1.0 - 1e-6 && e < 1.0 + 1e-6, "interior move error {e} at {k} of {} (mid {mid}): {d:?} v0 {v0} L {l} h {} c {} T {}", o.n, o.h, o.c, o.t);
                assert!(0 <= o.d(k) && o.d(k) <= o.w(k));
            }
            if k > 1 {
                let acc = err(o.d(k) - o.d(k - 1), o.w(k) - o.w(k - 1));
                let bound = if k == mid || k - 1 == mid { 3.0 } else { 2.0 };
                assert!(acc.abs() < bound + 1e-6, "acceleration error {acc}");
                if k == mid || k - 1 == mid { middle = middle.max(acc.abs()) } else { interior = interior.max(acc.abs()) }
            }
            // Symmetry, except the central pair when N is even and L odd.
            let mirror = o.d(o.n + 1 - k);
            if !(o.n % 2 == 0 && l % 2 == 1 && (k == o.n / 2 || k == o.n / 2 + 1)) {
                assert_eq!(o.d(k), mirror, "symmetry at {k} of {}", o.n);
            }
        }
        // a_max is defined at h = 1, mid-ramp and after the full ramp.
        assert!(a_max(&p) >= 0);
    }
    println!("acceleration error: interior max {interior:.6}, at the middle {middle:.6}");
}

/// §12 "The ramp" (r2 finding 3; code review r4, finding 8): the rules' `Ramp::speed` through the **whole** ramp of
/// 2,000 profiles that §9 admits (`Profile::admit` on the fixture's quantum section with the four law fields changed),
/// 1,000 rising (`A₂ > A₁`) and 1,000 falling (`A₂ < A₁`), each from rest and from a random `v₀ ≤ E_v`: every increment
/// non-negative, stage one's increments exactly `a₁` until its last (a clamp in `(0, a₁]`) reaching exactly `E_v` at
/// `n₁`, and the terminal speed exactly `D_v` at `n₁ + n₂`, however early a leg on that profile would turn.
#[test]
fn every_increment_of_2000_admitted_ramps() {
    let base: uc_pack::Quantum = serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap();
    let mut r = Rng(0xa11_0c47);
    let (mut rising, mut falling, mut speeds, mut longest) = (0, 0, 0u64, 0u64);
    while rising < 1_000 || falling < 1_000 {
        let accel = |r: &mut Rng| (1 + r.below(1 << 40) as i64) >> r.below(40);
        let (a1, a2) = (accel(&mut r).max(1), accel(&mut r).max(1));
        let is_rising = a2 > a1;
        if a1 == a2 || (is_rising && rising >= 1_000) || (!is_rising && falling >= 1_000) {
            continue;
        }
        let span = if r.below(25) == 0 { 60_000 } else { 3_000 };
        let n2 = 1 + r.below(span) as i128;
        let n1 = r.below(1_500) as i128;
        let e = n1 * i128::from(a1) / 60;
        let d = e + (n2 * (i128::from(a1) + i128::from(a2)) + 60) / 120;
        if d > 1 << 46 || d < 1 {
            continue;
        }
        let mut p = base.normal.clone();
        (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2) = (d as i64, e as i64, a1, a2);
        let Ok(admitted) = uc_rules::quantum::Profile::admit(&p) else { continue };
        let law = admitted.law();
        for v0 in [0, r.below(law.e_v as u64 + 1) as i128] {
            let ramp = law.ramp_from(v0);
            let mut ops = Ops::default();
            let mut prev = ramp.speed(0, &mut ops);
            assert_eq!(prev, v0);
            for i in 1..=ramp.top() {
                let v = ramp.speed(i, &mut ops);
                let step = v - prev;
                assert!(step >= 0, "{p:?} v0 {v0}: v({i}) − v({}) = {step}", i - 1);
                if i < ramp.n1 {
                    assert_eq!(step, law.a1, "stage one at {i}");
                } else if i == ramp.n1 {
                    assert!(v == law.e_v && step <= law.a1, "stage one's clamp at {i}");
                }
                prev = v;
            }
            assert_eq!(prev, law.d_v, "{p:?} v0 {v0}: the ramp ends at D_v exactly");
            speeds += ramp.top();
            longest = longest.max(ramp.top());
        }
        if is_rising { rising += 1 } else { falling += 1 }
    }
    println!("2,000 admitted ramps (1,000 rising, 1,000 falling), two starts each: {speeds} speeds, the longest {longest} ticks");
}

/// §6.6: after a cut the braking moves repeat the ramp's in reverse; the drop-out distances of Appendix B.
#[test]
fn the_abort_mirrors_the_moves_made() {
    let l = 1_287_993_655_000i128 * 3_600_000;
    let p = Plan::new(&law(GOLEM), 0, l).unwrap();
    let o = GOLEM.plan(0, l, true).unwrap();
    for i in [1u64, 2, 300, 578] {
        let cut = i as u32 + 1;
        let (moves, n_eff) = o.braking(i as i128);
        assert_eq!(p.n_eff(cut), n_eff as u64);
        let (mut w, mut wb) = p.cursors(0, i);
        wb = if i <= u64::from(p.h) { w } else { wb };
        let mut ops = Ops::default();
        for (m, want) in (i..p.n_eff(cut)).zip(&moves) {
            let (u, w2, wb2) = p.advance(cut, m, w, wb, &mut ops);
            (w, wb) = (w2, wb2);
            assert_eq!(u, *want);
        }
        assert_eq!(p.travelled(cut, p.n_eff(cut), w, wb, &mut ops), o.dropped_at(i as i128));
        println!("abort at {i}: N_eff {n_eff}, u_abort {}, dropped at {} m", p.abort_speed(i), o.dropped_at(i as i128) / 3_600_000_000);
    }
    assert_eq!(p.abort_speed(1), 89_845_687_386);
    assert_eq!(p.abort_speed(2), 10_330_214_070_564);
    assert_eq!(p.abort_speed(300), 3_899_185_028_239_739);
    assert_eq!(o.dropped_at(300) / 3_600_000_000_000, 301_683, "km");
    assert_eq!(o.dropped_at(578) / 3_600_000_000_000, 1_282_964);
    // The 10 Gm cuts in the cruise (cut 1,801 and 2,841): N_eff 2,558 and 3,598.
    let p10 = Plan::new(&law(GOLEM), 0, 10_000_000_000_000 * 3_600_000).unwrap();
    let o10 = GOLEM.plan(0, 10_000_000_000_000 * 3_600_000, true).unwrap();
    assert_eq!((p10.n_eff(1_801), p10.n_eff(2_841)), (2_558, 3_598));
    assert_eq!(p10.abort_speed(1_800), 13_150_583_891_867_602);
    assert_eq!(o10.dropped_at(1_800) / 3_600_000_000, 6_197_289_491, "m");
    assert_eq!(o10.dropped_at(2_840) / 3_600_000_000, 9_996_347_060);
    assert_eq!(o10.d(758), 13_150_583_891_867_601, "the first braking move after either cut is d(h)");
}

/// §9: `N = 2³² − 1` admitted, `N = 2³²` refused, planned in closed form.
#[test]
fn the_longest_leg_and_one_past_it() {
    let flat = law(Drive { d: 1, e: 1, a1: 1, a2: 1 });
    let l = 257_698_034_160_000i128;
    let p = Plan::new(&flat, 0, l).unwrap();
    assert_eq!((p.h, p.c, p.n()), (61, 4_294_967_173, (1 << 32) - 1));
    // One more cruise tick's worth of route refuses.
    assert_eq!(Plan::new(&flat, 0, l + 60_000), Err(PlanError::TooLong));
    // Its middle move is n = 2³¹: Z on both sides of it in closed form.
    let mut ops = Ops::default();
    let n = 1u64 << 31;
    let (z0, z1) = (p.z(n - 1, p.wc(n - 1), &mut ops), p.z(n, p.wc(n), &mut ops));
    assert!(z1 - z0 >= 59_999 && z1 - z0 <= 60_001);
}

/// §5.3: the flat drive's abort cooldown clamps `u_abort` to `D_v`: 216,000 = `T_cool`, not 216,004.
#[test]
fn the_abort_cooldown_is_clamped() {
    let flat = law(Drive { d: 1, e: 1, a1: 1, a2: 1 });
    let p = Plan::new(&flat, 0, 3_959_999).unwrap();
    let u = p.abort_speed(63);
    assert_eq!(u, 60_001);
    let cooldown_us: i128 = 3_600_000_000;
    let clamped = (cooldown_us * 60 * u.min(60_000) * 2 + 1_000_000 * 60_000) / (2 * 1_000_000 * 60_000);
    let unclamped = (cooldown_us * 60 * u * 2 + 1_000_000 * 60_000) / (2 * 1_000_000 * 60_000);
    assert_eq!((clamped, unclamped), (216_000, 216_004));
}

/// §12 "The clamp", the oracle sweep (review r5, finding 2): on that flat leg (`N` 125, `h` 61, `c` 3, cooldown 3,600 s,
/// `T_cool` 216,000), every Abort index the predicate accepts (`0 ≤ i < h + c`) drops out at `k_end = k₀ + N_eff − 1`
/// (at `k₀` itself for `i = 0`) and cools for `T_abort(u_abort)`, `u_abort` the oracle's `d(i)` (`v₀` at 0), so that
/// `k_end + T_abort ≤ k₀ + N − 1 + T_cool`: admitting `k₀` by its full cooldown covers every Abort of the leg.
#[test]
fn every_abort_of_the_flat_leg_ends_within_the_admitted_bound() {
    let flat = Drive { d: 1, e: 1, a1: 1, a2: 1 };
    let o = flat.plan(0, 3_959_999, true).unwrap();
    let p = Plan::new(&law(flat), 0, 3_959_999).unwrap();
    assert_eq!((o.n, o.h, o.c), (125, 61, 3));
    let (cooldown_us, d_v, t_cool) = (3_600_000_000i128, flat.dv(), 216_000i128);
    // max(1, round_half_away(cooldown_us × 60 × min(u, D_v) ÷ (10⁶ D_v))), every operand non-negative.
    let t_abort = |u: i128| ((cooldown_us * 60 * u.min(d_v) * 2 + 1_000_000 * d_v) / (2 * 1_000_000 * d_v)).max(1);
    let bound = o.n - 1 + t_cool;
    let mut least = i128::MAX;
    for i in 0..o.h + o.c {
        let (end, u) = if i == 0 { (0, o.v0) } else { (o.braking(i).1 - 1, o.d(i)) };
        assert_eq!(p.abort_speed(i as u64), u, "u_abort at {i}");
        if i > 0 {
            assert_eq!(p.n_eff(i as u32 + 1) as i128, end + 1, "N_eff at {i}");
        }
        assert!(end + t_abort(u) <= bound, "Abort at {i}: {} > {bound}", end + t_abort(u));
        least = least.min(bound - end - t_abort(u));
    }
    println!("flat leg: every Abort index within k₀ + N − 1 + T_cool; least slack {least} ticks (at i = 63: {})", bound - (o.braking(63).1 - 1) - t_abort(o.d(63)));
    assert_eq!(bound - (o.braking(63).1 - 1) - t_abort(o.d(63)), 1, "the clamped Abort at 63 ends one tick before the bound");
}

// ---- §6.1: the route geometry ----

#[test]
fn the_radius_predicate_is_exact() {
    let r_um = 1_000;
    let r = 3_600 * r_um as i128;
    assert!(geo::within_radius(&[r, 0, 0], r_um));
    assert!(!geo::within_radius(&[r + 1, 0, 0], r_um));
    assert!(!geo::within_radius(&[r, 1, 0], r_um), "R² + 1");
    // A Pythagorean diagonal on the boundary: (3, 4, 0) × k with 5k = R.
    let k = r / 5;
    assert!(geo::within_radius(&[3 * k, 4 * k, 0], r_um));
    assert!(!geo::within_radius(&[3 * k, 4 * k + 1, 0], r_um));
    // r = 1 µm.
    assert!(geo::within_radius(&[3_600, 0, 0], 1) && !geo::within_radius(&[3_600, 1, 0], 1));
    // The largest separations two admitted positions can have.
    let span = uc_rules::position::MAX - uc_rules::position::MIN;
    assert!(!geo::within_radius(&[span, span, span], 1 << 50));
}

#[test]
fn the_arrival_point_is_within_epsilon_of_the_exact_one() {
    let mut cases: Vec<([i128; 3], [i128; 3], i128)> = vec![
        ([0; 3], [100_000_000_000, 0, 0], 3_600_000),
        ([5, -7, 11], [70_000_000_000, -30_000_000_000, 1], 3_600_000),
        ([0; 3], [3_601, 1, 0], 3_600),
        ([0; 3], [1 << 73, 3, -(1 << 72)], 3_600 << 40),
        // The attained extremes: three components −(2⁶³ − 1), σ = 1, each d′ = −2⁶².
        ([0; 3], [-((1 << 63) - 1); 3], 3_600 * (1 << 50)),
        // R = 3,600 and d = (3,600, 1, 0): |A − M|² = R² + 1.
        ([0; 3], [3_600, 1, 0], 3_600),
    ];
    let mut r = Rng(7);
    for _ in 0..10_000 {
        let bits = 20 + r.below(66) as u32;
        let d: [i128; 3] = std::array::from_fn(|_| ((r.next() as i64 as i128) << 22) >> (86 - bits.min(86)));
        let radius = 3_600 * (1 + r.below(1 << 30) as i128);
        let m: [i128; 3] = std::array::from_fn(|_| (r.next() as i64 as i128) << 10);
        let dd: f64 = d.iter().map(|x| (*x as f64).powi(2)).sum();
        if dd.sqrt() > radius as f64 * 1.01 {
            cases.push((m, d, radius));
        }
    }
    let mut worst = 0f64;
    for (m, d, radius) in cases {
        let a = geo::arrival_point(m, d, (radius / 3_600) as i64);
        let e = arrival_error(a, m, d, radius);
        assert!(e <= 10.0, "ε_A exceeded: {e} for d {d:?}");
        worst = worst.max(e);
    }
    let a = geo::arrival_point([0; 3], [3_600, 1, 0], 1);
    assert_eq!(a, [3_600, 1, 0], "|A − M|² = R² + 1 > R²: never assumed ≤ R");
    println!("arrival point: the largest |A − A*| {worst:.3} s-units (ε_A = 10)");
}

/// Whether `| |Δ| − L | < 2^τ (1 + √3)` (§6.1), decided in big integers with 64 fractional bits (code review r4,
/// finding 3: binary64 cannot tell 2⁷³ from 2⁷³ + 16,384). `|Δ|` and `√3 · 2^τ` are taken as floors of their fixed-point
/// values, so each is within one unit below the truth; the strict comparison keeps two units of margin against both.
fn within_route_bound(delta: &[i128; 3], l: i128) -> bool {
    let tau = delta.iter().map(|c| 128 - c.unsigned_abs().leading_zeros()).max().unwrap().saturating_sub(62);
    let f = 64u32;
    let squares: BigInt = delta.iter().map(|c| BigInt::from(*c).pow(2)).sum();
    let root = (squares << (2 * f)).sqrt();
    let l = BigInt::from(l) << f;
    let diff = if root >= l { root - l } else { l - root };
    let bound = (BigInt::from(1) << (tau + f)) + (BigInt::from(3) << (2 * (tau + f))).sqrt();
    diff + 2 < bound
}

#[test]
fn the_route_length_bound() {
    let mut r = Rng(11);
    for _ in 0..10_000 {
        let bits = 1 + r.below(75) as u32;
        let delta: [i128; 3] = std::array::from_fn(|_| (r.next() as i64 as i128) >> (63 - bits.min(63)) << (bits.saturating_sub(63)));
        assert!(within_route_bound(&delta, geo::route_length(&delta)), "{delta:?}");
    }
    // Code review r4's witness: an axial Δ = 2⁷³ (τ = 12, the bound 2¹² (1 + √3) ≈ 11,190 s-units). The rules' L is
    // within it; an L 16,384 s-units long is not, which a binary64 comparison would have passed.
    let axial = [1i128 << 73, 0, 0];
    assert_eq!(geo::route_length(&axial), 1 << 73);
    assert!(within_route_bound(&axial, 1 << 73));
    assert!(!within_route_bound(&axial, (1 << 73) + 16_384), "2⁷³ + 16,384 is outside the bound");
    assert_eq!(((1i128 << 73) as f64), ((1i128 << 73) + 16_384) as f64, "binary64 cannot tell them apart");
    assert!(within_route_bound(&axial, (1 << 73) + 11_189) && !within_route_bound(&axial, (1 << 73) + 11_191));
    // Review r2's short diagonal: M = 0, R = 3,600, S = (1,801, 3,119, 0): A = (1,800, 3,118, 0), L = 1. Engage on it
    // (refused 13) and on a diagonal just above 2²⁰ (departs): `quantum_bounds.rs`, the_short_and_long_diagonals_at_engage.
    let a = geo::arrival_point([0; 3], [1_801, 3_119, 0], 1);
    assert_eq!(a, [1_800, 3_118, 0]);
    assert_eq!(geo::route_length(&[a[0] - 1_801, a[1] - 3_119, 0]), 1);
    // The extreme components through L's shift.
    assert_eq!(geo::route_length(&[-((1 << 63) - 1); 3]), ((3u128 << 124).isqrt() as i128) << 1);
}

#[test]
fn the_range_in_s_units_is_exact() {
    // 1,000 km: the f32 1,000,000 = 16,000,000 · 2⁻⁴, so range2_s = (3.6 × 10¹⁵)².
    let r = geo::range2_s(1_000_000f32.to_bits()).unwrap();
    assert_eq!(r, U256::square(3_600_000_000_000_000));
    let axis = |s: i128| [s, 0, 0];
    assert!(!geo::beyond_range(&axis(3_600_000_000_000_000 - 1), Some(r)));
    assert!(!geo::beyond_range(&axis(3_600_000_000_000_000), Some(r)));
    assert!(geo::beyond_range(&axis(3_600_000_000_000_000 + 1), Some(r)));
    // The route drives' bits and f32::MAX: unbounded. The smallest subnormal: 0.
    assert_eq!(geo::range2_s(0x7f7f_fffd), None);
    assert_eq!(geo::range2_s(f32::MAX.to_bits()), None);
    assert_eq!(geo::range2_s(1), Some(U256::ZERO));
    // 2⁴⁵ m is bounded (below 2⁸⁷ s-units), and a marker 2⁴⁶ m away is beyond it.
    let r45 = geo::range2_s(((1u64 << 45) as f32).to_bits()).expect("bounded");
    assert!(geo::beyond_range(&axis((1i128 << 46) * 3_600_000_000), Some(r45)));
    println!("range2_s: 1,000 km {:?}; 0x7f7ffffd unbounded; 2⁴⁵ m {:?}", r.0, r45.0);
}

#[test]
fn the_calibration_angle_and_requirement() {
    let one = 1i64 << 30;
    let w = |deg: f64| -> [i128; 3] {
        let (s, c) = deg.to_radians().sin_cos();
        [(c * 1e18) as i128, (s * 1e18) as i128, 0]
    };
    let cos = |deg: f64| geo::aim([one, 0, 0], &w(deg)).cos_ppm;
    println!("cos_ppm at 0° {}, 5° {}, 8° {}, 90° {}, 180° {}", cos(0.0), cos(5.0), cos(8.0), cos(90.0), cos(180.0));
    assert_eq!(cos(0.0), 1_000_000);
    assert!((cos(5.0) - 996_195).abs() <= 1 && (cos(8.0) - 990_268).abs() <= 1);
    assert_eq!(cos(90.0).abs(), 0);
    assert_eq!(cos(180.0), -1_000_000);
    // One s-unit off-axis at 2⁸⁵: σ_w shifts it out; cos 10⁶.
    assert_eq!(geo::aim([one, 0, 0], &[1 << 85, 1, 0]).cos_ppm, 1_000_000);
    // The requirement: the Golem's bits and f32::MAX give min_ppm; a 1,000 km range: the midpoint at 500 km, max_ppm at
    // and beyond 1,000 km; one metre is one metre (the single division by 3,600,000,000.0).
    let (min, max) = (5_000_000_000i64, 10_000_000_000i64);
    let at = |m: i128| geo::aim([one, 0, 0], &[m * 3_600_000_000, 0, 0]);
    for bits in [0x7f7f_fffd, f32::MAX.to_bits()] {
        assert_eq!(geo::requirement(&at(1_289_044_655), bits, min, max), min as u64);
    }
    let km1000 = 1_000_000f32.to_bits();
    assert_eq!(geo::requirement(&at(500_000), km1000, min, max), 7_500_000_000);
    assert_eq!(geo::requirement(&at(1_000_000), km1000, min, max), max as u64);
    assert_eq!(geo::requirement(&at(2_000_000), km1000, min, max), max as u64);
    assert_eq!(geo::requirement(&at(1), 1f32.to_bits(), min, max), max as u64, "1 m at a 1 m range");
    // Review r12's witness: min 10⁹ units, max 10⁹ + 64, range 64,000,000 m, 0.49 m: 10¹⁵ ppm, the integer sum.
    let w12 = geo::aim([one, 0, 0], &[1_764_000_000, 0, 0]);
    let req = geo::requirement(&w12, 64_000_000f32.to_bits(), 1_000_000_000_000_000, 1_000_000_064_000_000);
    assert_eq!(req, 1_000_000_000_000_000, "not 10¹⁵ + 1");
}

#[test]
fn the_obstruction_predicate_and_relevance() {
    let km = 1_000_000_000i128;
    let s = [-2_000 * km, 0, 0];
    let a = [2_000 * km, 0, 0];
    let r = 1_000 * km;
    // Grazing one µm inside and one µm outside the sphere about (0, 1,000 km ∓ 1 µm, 0).
    assert!(geo::obstructs(&s, &a, &[0, r - 1, 0], r));
    assert!(!geo::obstructs(&s, &a, &[0, r, 0], r));
    // A start inside a sphere skips the segment test; its endpoint outside every sphere passes.
    assert!(!geo::obstructs(&[0; 3], &a, &[0; 3], r));
    // The endpoint test is never skipped: review r8's offset marker (A at −80 km inside a 90 km sphere about 0).
    assert!(geo::obstructs(&[-85 * km, 0, 0], &[-80 * km, 0, 0], &[0; 3], 90 * km));
    // Relevance: the axial remote destination beyond the segment's box, and the diagonal one 1,131.37 m from it.
    let big = 1i128 << 61;
    assert!(!geo::relevant(&[11_561_413_438_000_000, 0, 0], &[12_849_407_093_000_000, 0, 0], &[big + 1, 0, 0], 1_000_000_000));
    let seg = ([big, 0, 0], [big, 0, 10 * km]);
    assert!(!geo::relevant(&seg.0, &seg.1, &[big + 800_000_000, 800_000_000, 5 * km], 1_000_000_000));
    assert!(geo::relevant(&seg.0, &seg.1, &[big + 700_000_000, 700_000_000, 5 * km], 1_000_000_000));
}

// ---- §6.4 against the client's continuous law (archive-derived drives) ----

/// The client's envelope (§2.2) in binary64: the trip time (s) and the peak speed (mm/s) for a route of `l` mm from
/// `v0` mm/s, all three branches, `D = E` as a zero-duration stage two.
fn client(d: f64, e: f64, a1: f64, a2: f64, v0: f64, l: f64) -> (f64, f64) {
    let t1 = (e - v0).abs() / a1;
    let d1 = 0.5 * a1 * t1 * t1 + v0 * t1;
    let t2 = 2.0 * (d - e) / (a1 + a2);
    let j = if t2 > 0.0 { (a2 - a1) / t2 } else { 0.0 };
    let d2 = 0.5 * a1 * t2 * t2 + e * t2 + j * t2 * t2 * t2 / 6.0;
    if 2.0 * d1 > l {
        // ½ a₁ t² + v₀ t = L ÷ 2, the smallest positive root.
        let t = (-v0 + (v0 * v0 + a1 * l).sqrt()) / a1;
        return (2.0 * t, v0 + a1 * t);
    }
    if 2.0 * (d1 + d2) > l {
        let rem = (l - 2.0 * d1) / 2.0;
        let f = |t: f64| 0.5 * a1 * t * t + e * t + j * t * t * t / 6.0 - rem;
        let (mut lo, mut hi) = (0.0, t2);
        for _ in 0..200 {
            let mid = 0.5 * (lo + hi);
            if f(mid) < 0.0 { lo = mid } else { hi = mid }
        }
        let t = 0.5 * (lo + hi);
        return (2.0 * (t1 + t), e + a1 * t + 0.5 * j * t * t);
    }
    let t3 = (l - 2.0 * d1 - 2.0 * d2) / d;
    (2.0 * t1 + 2.0 * t2 + t3, d)
}

/// §6.4 "The bounds, measured, gated and scoped": over 3,000 routes log-uniform from 1 km to 40 Gm, the three route
/// drives (the archive test's extracted sections, `out/f6/quantum-<hull>.pack`), `v₀` from 0 to min(E, 300 m/s): the
/// plan's duration minus the client's within [−2, +4] ticks and its peak within 3 `a_max` of the client's; the extremes
/// printed. Run: `cargo test -p uc-rules --test quantum_plan -- --ignored --nocapture client_law`.
#[test]
#[ignore = "needs the archive-derived drives in out/f6"]
fn client_law_comparison() {
    let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/f6");
    let mut r = Rng(0x5eed);
    let (mut dmin, mut dmax, mut pmax) = (f64::MAX, f64::MIN, 0f64);
    for hull in ["DRAK_Golem", "AEGS_Gladius", "CRUS_Starlifter_C2"] {
        let bytes = std::fs::read(root.join(format!("quantum-{hull}.pack"))).expect("run the quantum_data archive test first");
        let (bundle, _) = uc_pack::Bundle::decode(&bytes).unwrap();
        let q = bundle.sections.iter().find_map(|s| match &s.body {
            uc_pack::Body::Quantum(q) => Some(q.clone()),
            _ => None,
        });
        let p = uc_rules::quantum::Profile::admit(&q.unwrap().normal).unwrap();
        let law = p.law();
        println!("{hull}: D {} mm/s, E {} mm/s, A₁ {}, A₂ {} mm/s², k_min {}", p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2, p.ticks.k_min);
        let (mut hd_min, mut hd_max, mut hp_max) = (f64::MAX, f64::MIN, 0f64);
        for _ in 0..1_000 {
            let km = 10f64.powf(r.below(1_000_000) as f64 / 1_000_000.0 * (40e6f64).log10());
            let l_mm = (km * 1e6).round() as i128;
            let v0_mm = r.below(p.engage_speed_mm_s.min(300_000) as u64 + 1) as i128;
            let plan = Plan::new(&law, v0_mm * 60_000, l_mm * 3_600_000).unwrap();
            let (t, peak) = client(
                p.drive_speed_mm_s as f64,
                p.engage_speed_mm_s as f64,
                p.stage_one_accel_mm_s2 as f64,
                p.stage_two_accel_mm_s2 as f64,
                v0_mm as f64,
                l_mm as f64,
            );
            let dt = plan.n() as f64 - t * 60.0;
            // The emitted peak: the turn's moves (ramp) or the cruise's and the middle move.
            let n = plan.n();
            let h = u64::from(plan.h);
            let candidates = [h.saturating_sub(1), h, h + 1, h + 2, n / 2, n / 2 + 1, (n + 1) / 2];
            let ours = candidates.iter().filter(|&&k| k >= 1 && k <= n).map(|&k| plan.d(k)).max().unwrap() as f64 / 60_000.0;
            let am = a_max(&plan) as f64 / 60_000.0;
            let dp = (ours - peak).abs() / am;
            assert!((-2.0..=4.0).contains(&dt), "{hull} {km} km v0 {v0_mm}: {dt} ticks");
            assert!(dp <= 3.0, "{hull} {km} km: peak {ours} against {peak} ({dp} a_max)");
            (hd_min, hd_max, hp_max) = (hd_min.min(dt), hd_max.max(dt), hp_max.max(dp));
        }
        println!("  duration − client ∈ [{hd_min:.2}, {hd_max:.2}] ticks; |peak − client| ≤ {hp_max:.2} a_max");
        (dmin, dmax, pmax) = (dmin.min(hd_min), dmax.max(hd_max), pmax.max(hp_max));
    }
    println!("3,000 routes: duration − client ∈ [{dmin:.2}, {dmax:.2}] ticks (gate [−2, +4]); peak within {pmax:.2} a_max (gate 3)");
}
