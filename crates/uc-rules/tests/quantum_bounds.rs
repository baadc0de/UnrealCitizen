//! WP-F6 PR 2's engage-time and counter boundaries (`docs/work-packages/WP-F6-quantum-leg.md` §6.1, §9, §12 "The
//! range", "Counters and ticks", "The longest leg past planning"): the range predicate at its boundary exactly, at Engage
//! and on restore, and beyond both limits; a departure tick `k₀` near `u64::MAX`; the progress product at 2¹²⁶ and past
//! it; and the `N = 2³² − 1` leg restored from the oracle's state across its midpoint and at `N − 1`.
//!
//! Placement follows §12 "Placement": a test that needs an s-unit position or a velocity starts from a restored state
//! (the ship Spooled and calibrated, then moved there by a restore, which validates it); the orders then run through the
//! rules.
#[path = "support/plan_oracle.rs"]
mod plan_oracle;
#[path = "support/route.rs"]
mod route;

use route::*;
use uc_protocol::{PersistId, Tick};
use uc_rules::quantum::{self, Action, Code as QC, Phase, Refusal, geometry as geo, plan::{Law, Plan}};
use uc_rules::World;

fn spawn(q: &mut Q, id: u64, content: u32, frame: u32, pos_mm: [i64; 3], orientation: [i32; 4]) {
    q.step(&[ship(id, content, frame, pos_mm, orientation), pilot(id, 1)]);
    assert!(q.outcomes.iter().all(applied), "{:?}", q.outcomes);
}
/// Spool and Target `dest`, then run until the ship is Spooled and calibrated.
fn prepare(q: &mut Q, id: u64, dest: u32, limit: u64) {
    q.step(&[q.order(id, Action::Spool, 0), q.order(id, Action::Target, dest)]);
    for _ in 0..limit {
        let s = q.q(id);
        if s.phase == Phase::Spooled && s.sample.requirement > 0 && s.calibration >= s.sample.requirement {
            return;
        }
        q.step(&[]);
    }
    panic!("ship {id} not ready: {:?}", q.q(id));
}
/// One order now, refused with the tagged code `r`, the ship (frame, epochs, pose, quantum state) unchanged.
#[track_caller]
fn refused(q: &mut Q, id: u64, action: Action, r: Refusal) {
    let before = (q.e(id).clone(), q.w.registry().frames.clone());
    let o = q.now(q.order(id, action, 0));
    assert_eq!(o.result, (21 << 32) | r as u64, "{action:?}: {o:?}");
    assert!(o.events.is_empty());
    assert_eq!((q.e(id).clone(), q.w.registry().frames.clone()), before, "a refused order changes nothing");
}
/// Move ship `id` to an exact position and velocity through a restore at the current tick.
fn place(q: &mut Q, id: u64, pos: [i128; 3], vel: [i64; 3]) {
    q.edit(|d| {
        let e = d.entities.get_mut(&PersistId(id)).unwrap();
        e.pos = pos;
        e.vel = vel;
    })
    .unwrap();
}
/// The current state re-encoded with an edit, restored at `k`; the restore's refusal as text.
fn restore_with(q: &Q, k: u64, edit: impl FnOnce(&mut uc_rules::encoding::Decoded)) -> Result<Q, String> {
    let mut d = uc_rules::encoding::decode(&q.w.encode()).unwrap();
    edit(&mut d);
    let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
    World::restore(q.w.content().clone(), q.w.seed(), &bytes, k)
        .map(|w| Q { w, tick: k, events: vec![], outcomes: vec![] })
        .map_err(|e| e.0.to_string())
}
/// A Golem whose `normal` profile is edited in both its kind-3 and kind-6 sections, with zero calibration delay.
fn golem_with(edit: impl Fn(&mut uc_pack::quantum::Profile)) -> (uc_pack::Flight, uc_pack::Quantum) {
    let (mut f, mut q) = (flight(), quantum());
    q.normal.calibration_delay_us = 0;
    edit(&mut q.normal);
    let p = &mut f.quantum.params;
    (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2) =
        (q.normal.drive_speed_mm_s, q.normal.engage_speed_mm_s, q.normal.stage_one_accel_mm_s2, q.normal.stage_two_accel_mm_s2);
    (p.spool_up_us, p.cooldown_us, p.calibration_delay_us) = (q.normal.spool_up_us, q.normal.cooldown_us, q.normal.calibration_delay_us);
    (f, q)
}
/// The station's marker in the star frame and its arrival radius, s-units.
fn station() -> (i128, i128) {
    (i128::from(STATION_X_MM) * S_PER_MM, 24_000_000_000 * 3_600)
}

// ---- §6.1, §9: the range ----

/// §12 "The range" (review r3, finding 15; review r4, finding 12; review r5, finding 9): the 1,000 km twin toward the
/// station's destination (arrival 24 km): from 999 km admitted, from 1,001 km refused 21; on an axis through the marker,
/// `|d|` = 3.6 × 10¹⁵ − 1 and 3.6 × 10¹⁵ s-units admitted and 3.6 × 10¹⁵ + 1 refused, as the predicate on its own, at
/// Engage (the ±1 ships placed by a restore, the exact boundary by `UC_CREATE` at 1,000,000,000 mm) and on restore (the
/// same predicate re-run on the leg's start).
#[test]
fn the_range_boundary_exactly() {
    let range = 3_600_000_000_000_000i128;
    let range2 = geo::range2_s(1_000_000f32.to_bits());
    // The predicate on its own.
    for (d, beyond) in [(range - 1, false), (range, false), (range + 1, true)] {
        assert_eq!(geo::beyond_range(&[d, 0, 0], range2), beyond, "|d| = {d}");
        assert_eq!(geo::beyond_range(&[-d, 0, 0], range2), beyond, "|d| = {d}, negative");
    }
    let (m, _) = station();
    // A 1,000 km twin facing the marker from `x_mm` along +X, Spooled and calibrated; then moved by `offset` s-units.
    let ready = |x_mm: i64, offset: i128| {
        let mut q: Q = Q::route();
        spawn(&mut q, 1, RANGE_1000_KM, STAR, [STATION_X_MM + x_mm, 0, 0], FACING_MINUS_X);
        prepare(&mut q, 1, D_STATION, 800);
        if offset != 0 {
            let p = q.e(1).pos;
            place(&mut q, 1, [p[0] + offset, 0, 0], [0; 3]);
        }
        assert_eq!(q.e(1).pos[0] - m, i128::from(x_mm) * S_PER_MM + offset);
        q
    };
    // From 999 km and 1,001 km (whole millimetres, by UC_CREATE).
    let mut q = ready(999 * KM_MM, 0);
    assert!(applied(&q.now(q.order(1, Action::Engage, 0))), "999 km admitted");
    let mut q = ready(1_001 * KM_MM, 0);
    refused(&mut q, 1, Action::Engage, Refusal::BeyondRange);
    // At the boundary: −1 and 0 admitted, +1 refused; the departed legs restore.
    let mut departed = None;
    for (offset, admitted) in [(-1i128, true), (0, true), (1, false)] {
        let mut q = ready(1_000 * KM_MM, offset);
        if admitted {
            q.step(&[q.order(1, Action::Engage, 0)]);
            assert!(applied(&q.outcomes[0]), "offset {offset}: {:?}", q.outcomes[0]);
            q.run(2);
            restore_with(&q, q.tick, |_| {}).expect("the departed leg restores");
            if offset == -1 {
                departed = Some(q);
            }
        } else {
            refused(&mut q, 1, Action::Engage, Refusal::BeyondRange);
        }
    }
    // On restore: the −1 leg restated two s-units further out (its origin, its start and the ship, consistently) puts
    // the start at |d| = 3.6 × 10¹⁵ + 1, which the re-run range predicate refuses.
    let q = departed.unwrap();
    let err = restore_with(&q, q.tick, |d| {
        let e = d.entities.get_mut(&PersistId(1)).unwrap();
        e.pos[0] += 2;
        let leg = e.ship.as_mut().unwrap().quantum.leg.as_mut().unwrap();
        leg.origin_pos[0] += 2;
        leg.start[0] += 2;
    })
    .err()
    .expect("refused");
    assert!(err.contains("beyond the range"), "{err}");
}

/// §12 "beyond both limits" (review r6, finding 6): `jumpRange` = 2⁴⁵ m with the marker 2⁴⁶ m away, also beyond §9's
/// 2⁶¹ µm coordinate cap, is refused 21, not 13 (21 precedes the cap); the route drives, whose ranges are unbounded in
/// practice, are never refused it (the same start gives the zero-delay twin 13).
#[test]
fn beyond_both_limits_the_range_refuses_first() {
    let mut ships = route_ships();
    let mut q45 = quantum();
    q45.normal.calibration_delay_us = 0;
    q45.jump_range = uc_pack::flight::ext::Signed(35_184_372_088_832f32.to_bits());
    assert_eq!(f32::from_bits(q45.jump_range.0), (1u64 << 45) as f32);
    ships.push((flight(), q45));
    let content = content_of(ships, world_section()).unwrap();
    let x = STATION_X_MM + (1i64 << 46) * 1_000;
    assert!(i128::from(x - STATION_X_MM) * 1_000 > 1 << 61, "the start beyond 2⁶¹ µm from the route frame's origin");
    for (ordinal, refusal) in [(3, Refusal::BeyondRange), (ZERO_DELAY, Refusal::RouteBounds)] {
        let mut q: Q = Q::on(content.clone());
        spawn(&mut q, 1, ordinal, STAR, [x, 0, 0], FACING_MINUS_X);
        prepare(&mut q, 1, D_STATION, 800);
        refused(&mut q, 1, Action::Engage, refusal);
    }
}

// ---- §6.1, §9: the shortest route at Engage ----

/// A rotation of `deg` about +Z (body +X turned toward the frame's (cos, sin, 0)).
fn yaw(deg: f64) -> [i32; 4] {
    let h = deg.to_radians() / 2.0;
    uc_rules::flight::Quat::normalise([0.0, 0.0, h.sin(), h.cos()]).unwrap().0
}

/// §12 "The route geometry" (review r2, finding 4; code review r5, finding 2): review r2's short diagonal and a diagonal
/// just above 2²⁰ s-units, each flown through Engage. The route fixture's station destination with a 1 µm arrival
/// radius and no obstruction sphere, so `M` = 0 in the station frame and `R` = 3,600 s-units. A zero-delay Golem is
/// Spooled and calibrated 1 km out, then placed at the exact s-unit start by a restore (§12 "Placement") facing the
/// marker. `S` = (1,801, 3,119, 0) gives `A` = (1,800, 3,118, 0) and `L` = 1: refused 13 (`L < 2²⁰`), state
/// unchanged. The first `S` on the line `x` = 526,090 whose `L` exceeds 2²⁰ departs (`QT_DEPARTED`), with
/// `| |Δ| ÷ L − 1 | < 2⁻²⁰`.
#[test]
fn the_short_and_long_diagonals_at_engage() {
    let mut w = world_section();
    w.destinations[D_STATION as usize].arrival_radius_um = 1;
    w.destinations[D_STATION as usize].obstruction_radius_um = 0;
    let content = content_of(route_ships(), w).unwrap();
    let ready = |s: [i128; 3]| {
        let mut q: Q = Q::on(content.clone());
        spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], FACING_MINUS_X);
        prepare(&mut q, 1, D_STATION, 400);
        // Toward the marker from S: the direction of −S.
        let facing = yaw((-s[1] as f64).atan2(-s[0] as f64).to_degrees());
        q.edit(|d| {
            let e = d.entities.get_mut(&PersistId(1)).unwrap();
            (e.pos, e.vel, e.orientation) = (s, [0; 3], uc_rules::flight::Quat(facing));
        })
        .unwrap();
        assert_eq!(q.e(1).pos, s, "the exact s-unit start");
        q
    };
    // Review r2's short diagonal: the rules' A and L, then Engage refused 13.
    let short = [1_801i128, 3_119, 0];
    let a = geo::arrival_point([0; 3], short, 1);
    assert_eq!(a, [1_800, 3_118, 0]);
    assert_eq!(geo::route_length(&[a[0] - short[0], a[1] - short[1], 0]), 1);
    let mut q = ready(short);
    refused(&mut q, 1, Action::Engage, Refusal::RouteBounds);
    // The control: the same ship one s-unit inside the radius on the axis is refused 10, not 13.
    let mut q = ready([3_600, 0, 0]);
    refused(&mut q, 1, Action::Engage, Refusal::AtDestination);
    // A diagonal just above 2²⁰: the first y on x = 526,090 (about 60° from +X) whose L exceeds 2²⁰.
    let long = (911_200i128..911_240)
        .map(|y| [526_090i128, y, 0])
        .find(|s| {
            let a = geo::arrival_point([0; 3], *s, 1);
            geo::route_length(&[a[0] - s[0], a[1] - s[1], a[2] - s[2]]) > quantum::LENGTH_MIN
        })
        .expect("a start just above 2²⁰");
    let a = geo::arrival_point([0; 3], long, 1);
    let delta = [a[0] - long[0], a[1] - long[1], a[2] - long[2]];
    let l = geo::route_length(&delta);
    assert!(l > 1 << 20 && l <= (1 << 20) + 4, "L = {l} just above 2²⁰");
    let mut q = ready(long);
    let events = q.step(&[q.order(1, Action::Engage, 0)]);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    assert!(events.iter().any(|e| e.code == QC::Departed), "{events:?}");
    let leg = q.q(1).leg.expect("in Transit");
    assert_eq!((leg.start, leg.delta, leg.length), (long, delta, l));
    let norm = (delta.iter().map(|c| (*c as f64).powi(2)).sum::<f64>()).sqrt();
    let err = (norm / l as f64 - 1.0).abs();
    assert!(err < 2f64.powi(-20), "relative length error {err:e}");
    println!("short diagonal: L = 1, refused 13; long diagonal S = {long:?}: L = {l}, |Δ| = {norm:.3}, error {err:.3e}");
}

// ---- §9: k₀ near u64::MAX ----

/// The route fixture's Golem, Spooled and calibrated at 390 (Spool and Target at tick 1).
fn fixture_ready() -> Q {
    let mut q: Q = Q::route();
    q.tick = 1;
    for op in [ship(1, GOLEM, STATION, [1_000_000, 0, 0], [0; 4]), pilot(1, 1)] {
        q.w.apply(&op, Tick(1));
    }
    for op in [q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)] {
        assert!(applied(&q.w.apply(&op, Tick(1))));
    }
    q.w.advance(Tick(1));
    q.run(389);
    assert_eq!((q.tick, q.q(1).phase), (390, Phase::Spooled));
    q
}

/// §9, §12 "Counters and ticks" (finding 2): on the fixture's leg (`N` = 1,158, `T_cool` = 864) a departure at `k₀` with
/// `k₀ + N − 1 + T_cool = 2⁶⁴ − 1` is admitted and one tick later (`2⁶⁴`) refused 13, the ship untouched. The admitted
/// leg arrives at `k₀ + 1,157` with `cooldown_end = 2⁶⁴ − 1`, which checkpoints and restores, and its `QT_READY` comes at
/// the last tick, `u64::MAX`.
#[test]
fn a_departure_tick_near_the_end_of_time() {
    let ready = fixture_ready();
    let k0 = u64::MAX - 1_157 - 864;
    // Refused one tick later: k₀ + 1 + N − 1 + T_cool = 2⁶⁴.
    let mut late = restore_with(&ready, k0, |_| {}).expect("the calibrated state restores at k₀");
    refused(&mut late, 1, Action::Engage, Refusal::RouteBounds);
    // Admitted at k₀.
    let mut q = restore_with(&ready, k0 - 1, |_| {}).expect("the calibrated state restores at k₀ − 1");
    q.step(&[q.order(1, Action::Engage, 0)]);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    let leg = q.q(1).leg.unwrap();
    assert_eq!((leg.departure_tick, 2 * u64::from(leg.h) + u64::from(leg.c)), (k0, 1_158));
    let arrival = q.until(QC::Arrived, 1_200);
    assert_eq!(arrival, k0 + 1_157);
    assert_eq!((q.e(1).frame, q.q(1).phase, q.q(1).cooldown_end), (PLANET, Phase::Cooldown, u64::MAX));
    let r = q.round_trip();
    assert_eq!(r.w.state_hash(), q.w.state_hash(), "cooldown_end = 2⁶⁴ − 1 restores");
    let ready_at = q.until(QC::Ready, 900);
    assert_eq!(ready_at, u64::MAX);
    assert_eq!(q.q(1).phase, Phase::Idle);
}

// ---- §9: the progress product ----

/// A drive whose ramp peaks at `w` exactly on a route of `l` s-units from a forward speed `v₀ < a₁`: stage one only,
/// `D = E` with `E_v > w`, `h` ramp ticks and no cruise, so `W_max = v(h) = v₀ + h a₁ = w`. Returns the profile's
/// `(E, A₁)` in mm/s and mm/s², and `v₀`.
fn peak_drive(w: i128, l: i128) -> (i64, i64, i128) {
    let e = (w + 1 + 59_999) / 60_000;
    for h in (l / w - 2).max(1)..=l / w + 2 {
        let a1_mm = w / (1_000 * h);
        let v0 = w - h * 1_000 * a1_mm;
        let law = Law::new(e as i64, e as i64, a1_mm as i64, a1_mm as i64);
        if let Ok(p) = Plan::new(&law, v0, l)
            && i128::from(p.h) == h
            && p.c == 0
            && p.w_max() == w
        {
            return (e as i64, a1_mm as i64, v0);
        }
    }
    panic!("no stage-one peak of {w} on {l}");
}

/// §9 and §12 "the progress product" (review r3, finding 3): `max |Δᵢ| · (W_max + 1) ≤ 2¹²⁶`, decided at Engage on an
/// axial route toward the station (from −X, so no sphere is relevant), each ship placed by a restore at its exact start
/// with its exact forward speed:
/// - `W_max + 1 = 2⁵⁸`, `L = 2⁶⁸`: the product is 2¹²⁶ exactly, admitted;
/// - the same drive one s-unit further: 2¹²⁶ + 2⁵⁸, refused 13 (the least product above 2¹²⁶ that drive can reach);
/// - `W_max + 1 = 37,932,248,192,010,965`, a divisor of 2¹²⁶ + 1 (= 5 · 13 · 29 · 37 · 109 · 113 · 1,429 · 14,449 ·
///   40,388,473,189 · 118,750,098,349), and `L` its cofactor: the product is 2¹²⁶ + 1 exactly, refused 13;
/// - `D = E` = 2⁴⁶ mm/s, `A₁ = A₂` = 2⁴⁰ mm/s² from rest, `L` = 2⁷⁰: the exact product exceeds 2¹²⁸, so the checked
///   multiplication overflows: refused 13.
///
/// Every refusal leaves the ship untouched (frame, epochs, pose, quantum state).
#[test]
fn the_progress_product_at_its_bound() {
    let two126 = 1u128 << 126;
    let d_odd: i128 = 37_932_248_192_010_965;
    let l_odd: i128 = ((two126 + 1) / d_odd as u128) as i128;
    assert_eq!(l_odd as u128 * d_odd as u128, two126 + 1, "a divisor pair of 2¹²⁶ + 1");
    let (e58, a58, v58) = peak_drive((1 << 58) - 1, 1 << 68);
    let (e_odd, a_odd, v_odd) = peak_drive(d_odd - 1, l_odd);
    let big = 1i64 << 46;
    let drives = [(e58, a58), (e_odd, a_odd), (big, 1 << 40)];
    let ships: Vec<_> = drives
        .iter()
        .map(|&(e, a)| {
            golem_with(|p| {
                (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2) = (e, e, a, a);
            })
        })
        .collect();
    let content = content_of(ships, world_section()).expect("the three drives are admitted");
    let (m, r) = station();
    // (ship ordinal, route length, forward speed, product, admitted).
    let cases = [
        (0u32, 1i128 << 68, v58, Some(two126), true),
        (0, (1 << 68) + 1, v58, Some(two126 + (1 << 58)), false),
        (1, l_odd, v_odd, Some(two126 + 1), false),
        (2, 1 << 70, 0, None, false),
    ];
    for (ordinal, l, v0, product, admitted) in cases {
        let drive = content.quantum(ordinal).unwrap().normal;
        let plan = Plan::new(&drive.law(), v0, l).expect("a plan: N below 2³²");
        let exact = (l as u128).checked_mul((plan.w_max() + 1) as u128);
        assert_eq!(exact, product, "ship {ordinal}: max |Δ| · (W_max + 1)");
        assert!(l <= uc_rules::quantum::COORD_MAX_UM * 3_600 && l >= uc_rules::quantum::LENGTH_MIN);
        let mut q: Q = Q::on(content.clone());
        spawn(&mut q, 1, ordinal, STAR, [STATION_X_MM - 100 * KM_MM, 0, 0], [0; 4]);
        prepare(&mut q, 1, D_STATION, 400);
        place(&mut q, 1, [m - r - l, 0, 0], [v0 as i64, 0, 0]);
        if admitted {
            let o = q.now(q.order(1, Action::Engage, 0));
            assert!(applied(&o), "ship {ordinal}: {o:?}");
            let leg = q.q(1).leg.unwrap();
            assert_eq!((leg.delta, leg.length, i128::from(leg.v0)), ([l, 0, 0], l, v0));
            assert_eq!((u64::from(leg.h), leg.c), (u64::from(plan.h), 0));
        } else {
            refused(&mut q, 1, Action::Engage, Refusal::RouteBounds);
        }
    }
}

// ---- §9, §8.2: the longest leg past planning ----

/// §12 "The longest leg past planning" (review r4, finding 5; review r5, finding 11): the `N = 2³² − 1` leg (`D = E` =
/// 1 mm/s, `A₁ = A₂` = 1 mm/s², `v₀ = 0`, `h` 61, `c` 4,294,967,173, `L` = 257,698,034,160,000 s-units), departing
/// toward the station from −X. Checkpoints are built from the oracle's closed-form state at a chosen `index` (the
/// departure tick the real one, at or after `k_min`) and restored, validated as any checkpoint:
/// - across the midpoint: restored at `index` = 2³¹ − 8 and stepped 16 ticks, through the middle move `n` = 2³¹ and the
///   first ticks where `Z` takes its mirrored branch: each tick's position, remainder, velocity and `UcQuantum` view
///   equal the oracle's; a checkpoint taken inside the window restores and continues equally;
/// - at `N − 1`: restored at `index` = 2³² − 2 (its view predicts `arrival_tick = k₀ + N − 1`) and stepped once: the
///   arrival at that tick, at `A` exactly in the station's frame, one crossing, one `QT_ARRIVED`, its view's
///   `arrival_tick` 0.
#[test]
fn the_longest_leg_restored_past_planning() {
    let flat = golem_with(|p| {
        (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2) = (1, 1, 1, 1);
    });
    let content = content_of(vec![flat], world_section()).unwrap();
    let l: i128 = 257_698_034_160_000;
    let oracle = plan_oracle::Drive { d: 1, e: 1, a1: 1, a2: 1 }.plan(0, l, false).unwrap();
    let n_legs = (1i128 << 32) - 1;
    assert_eq!((oracle.h, oracle.c, oracle.n), (61, 4_294_967_173, n_legs));
    // The oracle's closed forms: P(h), Wc(n), Z(n), d(n).
    let p = |k: i128| oracle.v[1..=k as usize].iter().sum::<i128>();
    let wc = |n: i128| {
        if n <= oracle.h {
            p(n)
        } else if n <= oracle.h + oracle.c {
            p(oracle.h) + (n - oracle.h) * 60_000
        } else {
            oracle.t - p(oracle.n - n)
        }
    };
    let z = |n: i128| oracle.z_of(n, wc(n));
    // The real departure.
    let (m, r) = station();
    let s = m - r - l;
    let mut q: Q = Q::on(content.clone());
    spawn(&mut q, 1, 0, STAR, [STATION_X_MM - 200 * KM_MM, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_STATION, 400);
    place(&mut q, 1, [s, 0, 0], [0; 3]);
    q.step(&[q.order(1, Action::Engage, 0)]);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    let k0 = q.tick;
    let leg = q.q(1).leg.unwrap();
    assert!(k0 >= content.quantum(0).unwrap().normal.ticks.k_min);
    assert_eq!((leg.delta, leg.length, leg.h, leg.c), ([l, 0, 0], l, 61, 4_294_967_173));
    assert_eq!(q.e(1).pos, [s + z(1), 0, 0], "the first move, the oracle's");
    let cool = content.quantum(0).unwrap().normal.ticks.cool;
    // The state at `index` n, from the oracle: K = k₀ + n − 1, w = Wc(n), the position S + Z(n) with remainder 0 (an
    // axial Δ = (L, 0, 0)), the velocity d(n).
    let at = |n: i128| {
        restore_with(&q, k0 + n as u64 - 1, |d| {
            let e = d.entities.get_mut(&PersistId(1)).unwrap();
            e.pos = [s + z(n), 0, 0];
            e.vel = [(z(n) - z(n - 1)) as i64, 0, 0];
            let leg = e.ship.as_mut().unwrap().quantum.leg.as_mut().unwrap();
            leg.index = n as u32;
            leg.w = wc(n);
        })
        .unwrap_or_else(|e| panic!("index {n}: {e}"))
    };
    // The view the oracle predicts at index n (phase: cruise 3, braking 4).
    let view = |n: i128| uc_rules::world::QuantumView {
        state: Phase::Transit.code(),
        phase: if n <= oracle.h + oracle.c { 3 } else { 4 },
        destination: D_STATION + 1,
        flags: 0,
        spool: 0,
        spool_ticks: 318,
        calibration_ppm: 0,
        route_frame: STAR,
        departure_tick: k0,
        arrival_tick: k0 + n_legs as u64 - 1,
        cooldown_end: 0,
        travelled_mm: z(n).div_euclid(S_PER_MM) as i64,
        length_mm: l.div_euclid(S_PER_MM) as i64,
        speed_mm_s: uc_rules::flight::num::div_half_away(z(n) - z(n - 1), 60_000) as i64,
    };
    let check = |w: &Q, n: i128| {
        let e = w.e(1);
        let leg = w.q(1).leg.unwrap();
        assert_eq!(i128::from(leg.index), n);
        assert_eq!((e.pos, leg.rem, e.vel), ([s + z(n), 0, 0], [0; 3], [(z(n) - z(n - 1)) as i64, 0, 0]), "index {n}");
        assert_eq!(w.w.quantum_view(e).unwrap(), view(n), "index {n}");
    };
    // Across the midpoint.
    let mid = 1i128 << 31;
    assert!(2 * (mid - 1) <= n_legs && 2 * mid > n_legs, "the mirrored branch starts at 2³¹");
    let mut w = at(mid - 8);
    check(&w, mid - 8);
    let mut inside = None;
    for n in mid - 7..=mid + 8 {
        assert!(w.step(&[]).is_empty());
        check(&w, n);
        if n == mid {
            inside = Some((w.round_trip(), w.tick));
        }
    }
    println!("midpoint moves: d(2³¹ − 1) {} d(2³¹) {} d(2³¹ + 1) {}", z(mid - 1) - z(mid - 2), z(mid) - z(mid - 1), z(mid + 1) - z(mid));
    // The checkpoint inside the window continues equally.
    let (mut c, k) = inside.unwrap();
    let mut again = at(mid);
    assert_eq!((c.tick, c.w.state_hash()), (k, again.w.state_hash()));
    for n in mid + 1..=mid + 8 {
        c.step(&[]);
        again.step(&[]);
        check(&c, n);
        assert_eq!(c.w.state_hash(), again.w.state_hash());
    }
    assert_eq!(c.w.state_hash(), w.w.state_hash(), "equal to the uninterrupted window");
    // At N − 1: the arrival.
    let mut last = at(n_legs - 1);
    check(&last, n_legs - 1);
    assert_eq!(last.w.quantum_view(last.e(1)).unwrap().arrival_tick, last.tick + 1);
    let membership = last.e(1).membership;
    let events = last.step(&[]);
    assert_eq!(last.tick, k0 + n_legs as u64 - 1);
    assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Arrived]);
    let e = last.e(1);
    assert_eq!((e.frame, e.membership, e.pos, e.vel), (STATION, membership + 1, [-r, 0, 0], [0; 3]), "A, carried into the station");
    assert_eq!((last.q(1).phase, last.q(1).cooldown_end), (Phase::Cooldown, last.tick + cool));
    assert_eq!(last.w.quantum_view(e).unwrap().arrival_tick, 0, "the leg has cleared");
}

// ---- §9: the coordinate cap, exactly ----

/// A Transit leg at `index` 1 restated with its start (and origin, the route frame being the origin frame) moved by
/// `shift` s-units, every derived field recomputed from the rules' own geometry and plan: `Δ = A − S` (`A` the same on
/// an axis through the marker), `L`, the plan, the cursor, the position by the exact invariant and the velocity of the
/// tick just moved. A shift of zero reproduces the real leg.
fn restated(d: &mut uc_rules::encoding::Decoded, id: u64, shift: [i128; 3], law: &Law) {
    use uc_rules::flight::num::div_half_away;
    use uc_rules::quantum::plan::Ops;
    let e = d.entities.get_mut(&PersistId(id)).unwrap();
    let leg = e.ship.as_mut().unwrap().quantum.leg.as_mut().unwrap();
    assert_eq!(leg.index, 1);
    let a: [i128; 3] = std::array::from_fn(|i| leg.start[i] + leg.delta[i]);
    let start: [i128; 3] = std::array::from_fn(|i| leg.start[i] + shift[i]);
    let delta: [i128; 3] = std::array::from_fn(|i| a[i] - start[i]);
    let length = geo::route_length(&delta);
    let plan = Plan::new(law, i128::from(leg.v0), length).unwrap();
    let w = plan.cursors(0, 1).0;
    let mut ops = Ops::default();
    let (travelled, u) = (plan.travelled(0, 1, w, 0, &mut ops), plan.last(0, 1, w, 0, &mut ops));
    (leg.start, leg.delta, leg.length, leg.w) = (start, delta, length, w);
    (leg.n1, leg.n2, leg.h, leg.c, leg.t) = (plan.ramp.n1 as u32, plan.ramp.n2 as u32, plan.h, plan.c, plan.t);
    leg.origin_pos = std::array::from_fn(|i| leg.origin_pos[i] + shift[i]);
    for i in 0..3 {
        let t = delta[i] * travelled;
        e.pos[i] = start[i] + t.div_euclid(length);
        leg.rem[i] = t.rem_euclid(length);
        e.vel[i] = div_half_away(delta[i] * u, length) as i64;
    }
}

/// §9's coordinate cap, `2⁶¹` µm per axis of the route frame, on exact s-unit coordinates (code review r4, finding 1:
/// a start of `2⁶¹ × 3,600 + 1` s-units rounds back to `2⁶¹` µm). Two destinations on the star frame's ±Y axis, 1,100 km
/// inside the cap (their arrival radius 24 km); a calibrated ship facing each placed by a restore at the cap exactly and
/// one s-unit beyond, on both signs. At the cap Engage departs and the leg restores; one s-unit beyond, Engage is
/// refused 13 (the ship untouched), and the departed leg restated one s-unit further out (every derived field
/// recomputed, so only the cap can refuse it) is refused on restore by the same predicate.
#[test]
fn the_coordinate_cap_is_exact() {
    let cap = (1i128 << 61) * 3_600;
    let inside_um = (1i64 << 61) - 1_100_000_000_000;
    let mut w = world_section();
    for (sign, name) in [(1i64, "cap-plus"), (-1, "cap-minus")] {
        let mut f = w.frames[1].clone();
        f.path.push(uc_pack::world::Segment::container(name.to_string()));
        (f.parent, f.translation_um, f.orientation) = (Some(1), [0, sign * inside_um, 0], [0, 0, 0, 1 << 30]);
        (f.kind, f.grid, f.environment) = (uc_pack::world::FrameKind::Station, None, None);
        w.frames.push(f);
        let mut d = w.destinations[0].clone();
        (d.frame, d.obstruction_radius_um, d.record_guid) = (w.frames.len() as u32 - 1, 0, format!("{name}-guid"));
        w.destinations.push(d);
    }
    let content = content_of(route_ships(), w).expect("the cap destinations are admitted");
    let law = content.quantum(ZERO_DELAY).unwrap().normal.law();
    // (sign, destination, facing toward the marker).
    for (sign, dest, facing) in [(1i128, 5u32, [0, 0, -759_250_125, 759_250_125]), (-1, 6, [0, 0, 759_250_125, 759_250_125])] {
        for beyond in [0i128, 1] {
            let mut q: Q = Q::on(content.clone());
            spawn(&mut q, 1, ZERO_DELAY, STAR, [0, (sign * ((1i128 << 61) - 500_000_000_000) / 1_000) as i64, 0], facing);
            prepare(&mut q, 1, dest, 400);
            place(&mut q, 1, [0, sign * (cap + beyond), 0], [0; 3]);
            if beyond == 1 {
                refused(&mut q, 1, Action::Engage, Refusal::RouteBounds);
                continue;
            }
            q.step(&[q.order(1, Action::Engage, 0)]);
            assert!(applied(&q.outcomes[0]), "sign {sign} at the cap: {:?}", q.outcomes[0]);
            assert_eq!(q.q(1).leg.unwrap().start, [0, sign * cap, 0]);
            restore_with(&q, q.tick, |_| {}).expect("the leg at the cap restores");
            restore_with(&q, q.tick, |d| restated(d, 1, [0; 3], &law)).expect("restated in place: the same leg");
            let err = restore_with(&q, q.tick, |d| restated(d, 1, [0, sign, 0], &law)).err().expect("one s-unit beyond");
            assert!(err.contains("route bounds or obstruction"), "sign {sign}: {err}");
        }
    }
}
