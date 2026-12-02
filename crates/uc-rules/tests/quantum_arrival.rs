//! WP-F6 PR 2's departures and arrivals (`docs/work-packages/WP-F6-quantum-leg.md` §7, §12 "Departure and arrival"):
//! the same-frame arrival (no epoch moves), the nested moon destination, an arrival inside a child body's grid from the
//! star frame and from inside the planet's frame (one crossing either way), the return to the station, a departure from
//! the registry root, the refused arrivals (permanent and clearable), and the static rotated chain whose runtime grid
//! check refuses the arrival. Then the moving moon (its sphere covers `A` only at the arrival tick), the moving exit (an
//! arrival into the moon's grid followed by an ordinary F5 exit), the exit velocity into a spinning `G`, the arrivals at
//! the grid margin's equality, and swapped ids with a carried passenger.
#[path = "support/route.rs"]
mod route;
#[path = "support/sim.rs"]
mod sim;

use route::*;
use uc_protocol::{PersistId, Tick};
use uc_rules::flight::Quat;
use uc_rules::quantum::{Action, Code as QC, Phase, Refusal};
use uc_rules::{Code, Op};

fn spawn(q: &mut Q, id: u64, content: u32, frame: u32, pos_mm: [i64; 3], orientation: [i32; 4]) {
    q.step(&[ship(id, content, frame, pos_mm, orientation), pilot(id, 1)]);
    assert!(q.outcomes.iter().all(applied), "{:?}", q.outcomes);
}
fn prepare(q: &mut Q, id: u64, dest: u32) {
    q.step(&[q.order(id, Action::Spool, 0), q.order(id, Action::Target, dest)]);
    for _ in 0..800 {
        let s = q.q(id);
        if s.phase == Phase::Spooled && s.sample.requirement > 0 && s.calibration >= s.sample.requirement {
            return;
        }
        q.step(&[]);
    }
    panic!("not ready: {:?}", q.q(id));
}
/// Engage, then fly the leg to its end: the ship's (frame, membership) before and after, the last Transit view and the
/// end tick's events.
struct Flown {
    before: (u32, u64),
    after: (u32, u64),
    last_transit: uc_rules::world::QuantumView,
    events: Vec<QC>,
    end: u64,
}
fn fly(q: &mut Q, id: u64) -> Flown {
    let before = (q.e(id).frame, q.e(id).membership);
    q.step(&[q.order(id, Action::Engage, 0)]);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    let mut last_transit = q.w.quantum_view(q.e(id)).unwrap();
    loop {
        let events = q.step(&[]);
        if q.q(id).phase != Phase::Transit {
            return Flown {
                before,
                after: (q.e(id).frame, q.e(id).membership),
                last_transit,
                events: events.iter().map(|e| e.code).collect(),
                end: q.tick,
            };
        }
        assert!(events.is_empty());
        last_transit = q.w.quantum_view(q.e(id)).unwrap();
    }
}
/// §12's next-tick witness (code review r6, finding 3): on `k + 1` an explicit hold (a zero demand) applies, the
/// ship's frame, membership epoch and own frame's epoch equal the arrival publication's, and the tick emits no quantum
/// event.
#[track_caller]
fn held_on_the_next_tick(q: &mut Q, id: u64) {
    use uc_rules::flight::{Demand, Mode};
    let epochs = |q: &Q| {
        let e = q.e(id);
        let own = e.ship.as_ref().unwrap().frame;
        (e.frame, e.membership, q.w.registry().frames[&own].epoch)
    };
    let published = epochs(q);
    let demand = Demand { linear: [0; 3], angular: [0; 3], mode: Mode::Scm };
    let events = q.step(&[Op::Demand { ship: q.inc(id), pilot: 7, epoch: 1, demand, hold: 1 }]);
    assert!(applied(&q.outcomes[0]), "the hold on k + 1: {:?}", q.outcomes[0]);
    assert_eq!(epochs(q), published, "frame and both epochs as published at the arrival");
    assert!(events.is_empty(), "no quantum event on k + 1: {events:?}");
}
fn quat_about_y(deg: f64) -> [i32; 4] {
    let h = deg.to_radians() / 2.0;
    Quat::normalise([0.0, h.sin(), 0.0, h.cos()]).unwrap().0
}
fn radius_mm(p: [i128; 3]) -> f64 {
    p.iter().map(|c| (*c as f64 / 3_600_000.0).powi(2)).sum::<f64>().sqrt()
}

/// §7.2 `G = F`: inside the planet's frame 1,500 km from its centre, the planet as the destination: no reframe, no
/// epoch moves, one `QT_ARRIVED`, at `A` = (1,050 km, 0, 0).
#[test]
fn a_same_frame_arrival_moves_no_epoch() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, PLANET, [1_500 * KM_MM, 0, 0], FACING_MINUS_X);
    prepare(&mut q, 1, D_PLANET);
    let f = fly(&mut q, 1);
    assert_eq!(f.events, [QC::Arrived]);
    assert_eq!((f.before, f.after), ((PLANET, 1), (PLANET, 1)), "zero epoch increments");
    assert_eq!(q.e(1).pos, exact_mm([1_050 * KM_MM, 0, 0]));
    assert_eq!(f.last_transit.destination, D_PLANET + 1);
    assert_eq!(f.last_transit.arrival_tick, f.end);
    // Next tick, held at rest, F5 changes nothing.
    held_on_the_next_tick(&mut q, 1);
    assert_eq!((q.e(1).frame, q.e(1).membership), (PLANET, 1));
}

/// §7.2 nested bodies: the moon's destination from inside the planet's frame, starting on the moon side: one crossing
/// into the moon's frame, one increment, one `QT_ARRIVED`, at rest, unchanged on the next tick.
#[test]
fn the_moon_from_the_planets_frame() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, PLANET, [0, 0, -1_600 * KM_MM], quat_about_y(-90.0));
    prepare(&mut q, 1, D_MOON);
    let f = fly(&mut q, 1);
    assert_eq!(f.events, [QC::Arrived]);
    assert_eq!(f.after, (MOON, f.before.1 + 1));
    let r = radius_mm(q.e(1).pos);
    println!("moon arrival: {:?} in the moon's frame, {r:.3} mm from its centre", q.e(1).pos);
    assert!((r - 150_000_000.0).abs() < 10.0, "A at the moon's arrival radius");
    assert_eq!((q.e(1).vel, q.e(1).angular), ([0; 3], [0; 3]));
    held_on_the_next_tick(&mut q, 1);
    assert_eq!(q.e(1).frame, MOON);
}

/// §7.2 "The arrival frame owns the endpoint", both forms: the planet's destination whose arrival point lies inside the
/// moon's grid, from the star frame (`F` = star, `G` = moon) and from inside the planet's frame (`F = D` = planet,
/// `G` = moon): one increment of each epoch either way, one `QT_ARRIVED`; the last Transit publication names the planet;
/// the arrival publication none.
#[test]
fn an_arrival_inside_a_child_grid_in_both_forms() {
    let theta = 6f64.to_radians();
    for (frame, dist_km, origin) in [(STAR, 5_000.0, PLANET_X_MM), (PLANET, 1_900.0, 0)] {
        let mut q: Q = Q::route();
        let s = [origin + (dist_km * theta.sin() * 1e6) as i64, 0, -(dist_km * theta.cos() * 1e6) as i64];
        spawn(&mut q, 1, ZERO_DELAY, frame, s, quat_about_y(-96.0));
        prepare(&mut q, 1, D_PLANET);
        let f = fly(&mut q, 1);
        assert_eq!(f.events, [QC::Arrived], "from frame {frame}");
        assert_eq!(f.last_transit.destination, D_PLANET + 1);
        assert_eq!(f.after.0, MOON, "committed into the moon's frame");
        assert_eq!(f.after.1, f.before.1 + 1, "one crossing");
        let own = q.e(1).ship.as_ref().unwrap().frame;
        assert_eq!(q.w.registry().frames[&own].epoch, q.e(1).membership);
        let view = q.w.quantum_view(q.e(1)).unwrap();
        assert_eq!((view.state, view.destination), (4, 0), "the arrival publication names no destination");
        let r = radius_mm(q.e(1).pos);
        println!("child-grid arrival from frame {frame}: {r:.0} mm from the moon's centre");
        assert!(r < 299_000_000.0, "at least 1 km inside the moon's grid");
        assert_eq!(q.e(1).vel, [0; 3], "v₀ = 0: zero velocity in G");
        held_on_the_next_tick(&mut q, 1);
        assert_eq!(q.e(1).frame, MOON, "F5 changes nothing on the next tick");
    }
}

/// §12 "Return to the station": from the star frame to the station's destination: committed into the station's frame
/// at the 24 km arrival radius (far outside its 500 m grid box, which is not a membership rule).
#[test]
fn return_to_the_station_and_a_departure_from_the_root() {
    for frame in [STAR, 0] {
        let mut q: Q = Q::route();
        let x = if frame == STAR { STATION_X_MM } else { STATION_X_MM } + 100 * KM_MM;
        spawn(&mut q, 1, ZERO_DELAY, frame, [x, 0, 0], FACING_MINUS_X);
        prepare(&mut q, 1, D_STATION);
        let f = fly(&mut q, 1);
        assert_eq!(f.events, [QC::Arrived]);
        assert_eq!(f.after, (STATION, f.before.1 + 1));
        assert_eq!(q.e(1).pos, exact_mm([24 * KM_MM, 0, 0]));
        if frame == 0 {
            assert_eq!(f.last_transit.route_frame, 0, "the registry root as the route frame");
        }
        q.step(&[]);
        assert_eq!(q.e(1).frame, STATION);
    }
}

/// §7.2 failure, permanent: both epochs exhausted (restored so), the arrival is refused: `QT_DROPPED`, never
/// `QT_ARRIVED`, the ship in `F` at `A`; F5's entry is refused on every later tick, unevented.
#[test]
fn a_refused_arrival_permanent() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STAR, [PLANET_X_MM - 2_500 * KM_MM, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_PLANET);
    let own = q.e(1).ship.as_ref().unwrap().frame;
    q.edit(|d| {
        d.entities.get_mut(&PersistId(1)).unwrap().membership = u64::MAX;
        d.registry.frames.get_mut(&own).unwrap().epoch = u64::MAX;
    })
    .unwrap();
    let f = fly(&mut q, 1);
    assert_eq!(f.events, [QC::Dropped]);
    assert_eq!(f.after, (STAR, u64::MAX));
    assert_eq!(q.e(1).pos, exact_mm([PLANET_X_MM - 1_050 * KM_MM, 0, 0]));
    assert_eq!(q.q(1).cooldown_end, f.end + 864, "T_cool: the leg completed its motion");
    for _ in 0..3 {
        assert!(q.step(&[]).is_empty());
        assert_eq!(q.e(1).frame, STAR);
    }
}

/// §7.2 failure, clearable: a transiting ship carrying a chain at the depth limit; `QT_DROPPED`; when the deepest
/// carried ship leaves by a command reframe, F5's entry commits on the next tick (one membership increment, no event).
#[test]
fn a_refused_arrival_clearable() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STAR, [PLANET_X_MM - 2_500 * KM_MM, 0, 0], [0; 4]);
    // Ship 1's frame is 10 (after the content frames 1–9); each passenger is created in the previous one's frame: the
    // chain under ship 1 reaches 13 levels (frames 11 … 23), so an arrival into the planet (depth 3) exceeds the limit.
    let first = q.e(1).ship.as_ref().unwrap().frame;
    let ops: Vec<Op> = (0..13u32).map(|i| ship(100 + u64::from(i), GOLEM, first + i, [0, 10_000, 0], [0; 4])).collect();
    q.step(&ops);
    assert!(q.outcomes.iter().all(applied), "{:?}", q.outcomes);
    prepare(&mut q, 1, D_PLANET);
    let f = fly(&mut q, 1);
    assert_eq!(f.events, [QC::Dropped]);
    assert_eq!(f.after.0, STAR);
    let m = q.e(1).membership;
    // The deepest passenger leaves to the root: the depth clears; F5 enters the planet on the next tick, unevented.
    let fence = q.fence(112);
    let events = q.step(&[Op::Reframe(fence, 0)]);
    assert_eq!(q.outcomes[0].code, Code::Applied);
    assert!(events.is_empty(), "the recovery crossing is unevented (still in its cooldown): {events:?}");
    assert_eq!((q.e(1).frame, q.e(1).membership), (PLANET, m + 1));
}

/// §7.2, Astra's construction on its own world: a static rotated intermediate frame (world.json's station quaternion),
/// below it a body 10¹² m out with a 1,050,001 m grid and a 1,050 km arrival radius, admitted by the margin at equality;
/// the carried arrival lies outside the grid, so the runtime check refuses it: one `QT_DROPPED`, no `QT_ARRIVED`, no
/// epoch change, the ship in `F` at `A`, and F5 does not move it on the next tick.
#[test]
fn the_static_rotated_chain_drops_out() {
    let mut w = world_section();
    // Keep the system and star; replace the rest by the intermediate frame and the body.
    w.frames.truncate(2);
    w.landing_areas.clear();
    let mut mid = w.frames[1].clone();
    mid.path.push(uc_pack::world::Segment::container("mid".to_string()));
    mid.parent = Some(1);
    mid.translation_um = [0; 3];
    mid.orientation = [132_059_478, -165_480_767, -194_951_770, 1_034_452_378];
    mid.kind = uc_pack::world::FrameKind::Station;
    mid.grid = None;
    mid.environment = None;
    let mut body = mid.clone();
    body.path.push(uc_pack::world::Segment::container("body".to_string()));
    body.parent = Some(2);
    body.translation_um = [1_000_000_000_000_000_000, 0, 0];
    body.orientation = [0, 0, 0, 1 << 30];
    body.kind = uc_pack::world::FrameKind::Body;
    let mut grid = world_section().frames[2].grid.clone().unwrap();
    grid.extent = uc_pack::world::Extent::Sphere { radius_um: 1_050_001_000_000 };
    body.grid = Some(grid);
    w.frames.push(mid);
    w.frames.push(body);
    let mut rule = world_section().bodies[0].clone();
    rule.frame = 3;
    rule.terrain_radius_um = 1_000_000_000_000;
    rule.atmosphere_height = Some(uc_pack::world::Interpreted {
        raw: Some(uc_pack::world::Raw::Decimal { digits: 50, scale: 0 }),
        si: 50_000_000_000,
        ..rule.atmosphere_height.unwrap()
    });
    rule.rotation_period.raw = Some(uc_pack::world::Raw::Decimal { digits: 0, scale: 0 });
    rule.rotation_period.si = 0;
    w.bodies = vec![rule];
    let mut d = world_section().destinations[1].clone();
    d.frame = 3;
    d.arrival_radius_um = 1_050_000_000_000;
    d.obstruction_radius_um = 0;
    w.destinations = vec![d];
    // The environment sections stay in the bundle but no frame binds them now.
    let content = content_of(route_ships(), w).expect("Content::new passes, F5's body admission included");
    let mut q: Q = Q::on(content);
    const MID: u32 = 3;
    const BODY: u32 = 4;
    let marker = q.w.carry_position(BODY, [0; 3], STAR, 0).unwrap();
    let start_mm = [(marker[0] / S_PER_MM) as i64 + 2_000 * KM_MM, (marker[1] / S_PER_MM) as i64, (marker[2] / S_PER_MM) as i64];
    spawn(&mut q, 1, ZERO_DELAY, STAR, start_mm, FACING_MINUS_X);
    prepare(&mut q, 1, 0);
    let f = fly(&mut q, 1);
    let a = q.e(1).pos;
    let carried = q.w.carry_position(STAR, a, BODY, f.end).unwrap();
    println!("static rotated chain: the carried arrival lies {:.1} m from the body's centre (grid 1,050,001 m)", radius_mm(carried) / 1_000.0);
    assert!(radius_mm(carried) > 1_050_001_000.0);
    assert_eq!(f.events, [QC::Dropped]);
    assert_eq!(f.after, f.before, "no epoch change, the ship in F");
    q.step(&[]);
    assert_eq!(q.e(1).frame, STAR);
    let _ = (MID, Tick(0));
}

/// One order now, refused with the tagged code `r`, the ship unchanged.
#[track_caller]
fn refused(q: &mut Q, id: u64, action: Action, destination: u32, r: Refusal) {
    let before = q.e(id).clone();
    let o = q.now(q.order(id, action, destination));
    assert_eq!(o.result, (21 << 32) | r as u64, "{action:?}: {o:?}");
    assert!(o.events.is_empty());
    assert_eq!(q.e(id), &before, "a refused order changes nothing");
}
fn codes(events: &[uc_rules::quantum::Event]) -> Vec<QC> {
    events.iter().map(|e| e.code).collect()
}
/// The distance from `c` to the segment `[s, a]`, mm (binary64; a test-only measurement).
fn segment_distance_mm(s: [i128; 3], a: [i128; 3], c: [i128; 3]) -> f64 {
    let f = |p: [i128; 3]| p.map(|v| v as f64 / 3_600_000.0);
    let (s, a, c) = (f(s), f(a), f(c));
    let d: [f64; 3] = std::array::from_fn(|i| a[i] - s[i]);
    let t = ((0..3).map(|i| (c[i] - s[i]) * d[i]).sum::<f64>() / (0..3).map(|i| d[i] * d[i]).sum::<f64>()).clamp(0.0, 1.0);
    (0..3).map(|i| (s[i] + t * d[i] - c[i]).powi(2)).sum::<f64>().sqrt()
}
/// The exit velocity `round_half_away(v₀ Δᵢ ÷ L)` (row F6-8), computed here from the leg's stored fields.
fn exit_of(leg: &uc_rules::quantum::Leg) -> [i64; 3] {
    leg.delta.map(|d| uc_rules::flight::num::div_half_away(i128::from(leg.v0) * d, leg.length) as i64)
}
/// The leg's endpoint `A` in the route frame: `start + Δ` (`Z(N) = L`, so the last remainder is 0).
fn endpoint(leg: &uc_rules::quantum::Leg) -> [i128; 3] {
    std::array::from_fn(|i| leg.start[i] + leg.delta[i])
}

/// §12 "the moving moon" (review r9, finding 6; review r10, finding 5): a test-only variant whose moon lies off the
/// planet's spin axis, placed so that its 50 km obstruction sphere is clear of the route at `q(k₀ − 1)` and, carried by
/// the planet's spin, covers `A` at the arrival tick `k`: Engage is admitted, the leg arrives with one `QT_ARRIVED`
/// into the moon's frame (`A` inside its grid), at `A` inside the moon's sphere at `q(k)`, no `QT_DROPPED`. While it stays
/// there: an immediate Engage is refused 4; after the cooldown, Spool and Target leave calibration at 0 (an obstructed
/// sample: published bit 4, `calibration_ppm` 0), and once Spooled its Engage is refused 3 (which precedes 7).
#[test]
fn a_moving_moon_covers_the_arrival_point_only_at_arrival() {
    let start = [PLANET_X_MM - 2_500 * KM_MM, 0, 0];
    let run = |content: std::sync::Arc<uc_rules::Content>| {
        let mut q: Q = Q::on(content);
        spawn(&mut q, 1, ZERO_DELAY, STAR, start, [0; 4]);
        prepare(&mut q, 1, D_PLANET);
        q
    };
    // The fixture's timeline gives k₀ and k (its moon, on the spin axis, is nowhere near this route).
    let mut base = run(route_content());
    let k0 = base.tick + 1;
    let k = fly(&mut base, 1).end;
    let (s, a) = (exact_mm(start), exact_mm([PLANET_X_MM - 1_050 * KM_MM, 0, 0]));
    // The moon's centre at q(k): 49.9 km from A across the route; its planet-frame translation; where that is at
    // q(k₀ − 1). Of the two sides, the one the spin carries toward A.
    let off = 49_900_000 * S_PER_MM;
    let (centre, before) = [1i128, -1]
        .into_iter()
        .map(|side| {
            let t = base.w.carry_position(STAR, [a[0], side * off, 0], PLANET, k).unwrap();
            (t, base.w.carry_position(PLANET, t, STAR, k0 - 1).unwrap())
        })
        .max_by(|x, y| segment_distance_mm(s, a, x.1).total_cmp(&segment_distance_mm(s, a, y.1)))
        .unwrap();
    let clear = segment_distance_mm(s, a, before);
    println!("moving moon: centre {centre:?} in the planet; {clear:.0} mm from the route at q(k0 - 1), k0 {k0}, k {k}");
    assert!(clear > 50_000_000.0, "the sphere is clear of the route at the departure");
    let mut w = world_section();
    w.frames[7].translation_um = centre.map(|c| (c / 3_600) as i64);
    let mut q = run(content_of(route_ships(), w).expect("the moving-moon variant is admitted"));
    assert_eq!(q.tick + 1, k0);
    let f = fly(&mut q, 1);
    assert_eq!((f.end, f.events.clone()), (k, vec![QC::Arrived]));
    assert_eq!(f.after, (MOON, f.before.1 + 1), "into the frame that contains A");
    assert!(!q.events.iter().any(|(_, e)| e.code == QC::Dropped));
    let r = radius_mm(q.e(1).pos);
    println!("moving moon: the arrival {r:.0} mm from the moon's centre (sphere 50 km, terrain 40 km)");
    assert!(r < 50_000_000.0 && r > 49_000_000.0, "A inside the moon's obstruction sphere at q(k)");
    // The receipts it can get there.
    refused(&mut q, 1, Action::Engage, 0, Refusal::InCooldown);
    q.until(QC::Ready, 900);
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)]);
    assert!(q.outcomes.iter().all(applied));
    for _ in 0..330 {
        let s = q.q(1);
        assert_eq!((s.calibration, s.sample.flags & 2), (0, 2), "obstructed: no progress");
        let v = q.w.quantum_view(q.e(1)).unwrap();
        assert_eq!((v.flags & (1 << 4), v.calibration_ppm), (1 << 4, 0));
        q.step(&[]);
    }
    assert_eq!(q.q(1).phase, Phase::Spooled);
    assert!(radius_mm(q.e(1).pos) < 50_000_000.0, "it stayed inside the sphere");
    refused(&mut q, 1, Action::Engage, 0, Refusal::NotCalibrated);
}

/// The arrival point `A` (1,050 km from the planet's centre) `inside_m` inside the fixture moon's 300 km grid on the
/// side facing the planet, and a start 1,900 km out on that line in the planet's frame: `(θ off −Z, S in mm, facing)`.
fn moon_edge(inside_m: f64) -> (f64, [i64; 3], [i32; 4]) {
    let (r_a, c_z, g) = (1_050_000.0f64, 1_250_000.0f64, 300_000.0 - inside_m);
    let theta = ((r_a * r_a + c_z * c_z - g * g) / (2.0 * r_a * c_z)).acos();
    let d = 1_900_000_000.0;
    let s = [(d * theta.sin()).round() as i64, 0, -(d * theta.cos()).round() as i64];
    (theta, s, quat_about_y(-(90.0 + theta.to_degrees())))
}

/// §12 "A moving exit" (review r7, finding 2): the planet's destination with `A` just inside the moon's grid (0.5 m) on
/// the side facing the planet, and `v₀` = 300 m/s, so the exit velocity (toward the planet's centre) carries the ship more
/// than `h` (1 m) beyond the moon's grid in one tick: one `QT_ARRIVED` at `k` into the moon's frame (one increment of each
/// epoch), its position `A` carried into the moon at `q(k)` and its velocity the exit velocity rotated down without the
/// rate term; then at `k + 1` an ordinary F5 exit into the planet's frame (one membership increment, no event), at the
/// position the one-tick drift predicts within the tick's own acceleration; and nothing more at `k + 2`.
#[test]
fn a_moving_exit_arrives_then_leaves_by_f5() {
    let (theta, s, facing) = moon_edge(0.5);
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, PLANET, s, facing);
    prepare(&mut q, 1, D_PLANET);
    let own = q.e(1).ship.as_ref().unwrap().frame;
    let (m0, e0) = (q.e(1).membership, q.w.registry().frames[&own].epoch);
    let dv = [-theta.sin(), 0.0, theta.cos()].map(|c| (c * 300_000.0).round() as i64);
    q.step(&[Op::Thrust(q.fence(1), dv), q.order(1, Action::Engage, 0)]);
    assert!(q.outcomes.iter().all(applied), "{:?}", q.outcomes);
    let leg = q.q(1).leg.unwrap();
    assert!(leg.v0 > 17_000_000_000, "v0 about 300 m/s: {}", leg.v0);
    let (a, exit) = (endpoint(&leg), exit_of(&leg));
    let events = loop {
        let events = q.step(&[]);
        if q.q(1).phase != Phase::Transit {
            break events;
        }
        assert!(events.is_empty());
    };
    let k = q.tick;
    assert_eq!(codes(&events), [QC::Arrived]);
    let e = q.e(1).clone();
    assert_eq!((e.frame, e.membership, q.w.registry().frames[&own].epoch), (MOON, m0 + 1, e0 + 1));
    assert_eq!(e.pos, q.w.carry_position(PLANET, a, MOON, k).unwrap(), "A carried into the moon at q(k)");
    assert_eq!(e.vel, sim::oracle_rotate_t(q.w.content_orientation(MOON, k).unwrap(), exit), "the exit velocity, rotated down");
    let r = radius_mm(e.pos);
    let drift: [i128; 3] = std::array::from_fn(|i| e.pos[i] + i128::from(e.vel[i]));
    println!("moving exit: arrival {r:.1} mm from the moon's centre, one tick's drift to {:.1} mm", radius_mm(drift));
    assert!(r < 300_000_000.0 && r > 299_999_000.0, "just inside the grid");
    assert!(radius_mm(drift) > 300_001_000.0, "one tick carries it more than h beyond the grid");
    // k + 1: F5's ordinary exit into the planet's frame, unevented.
    assert!(q.step(&[]).is_empty());
    let e1 = q.e(1).clone();
    assert_eq!((e1.frame, e1.membership), (PLANET, m0 + 2));
    let predicted = q.w.carry_position(MOON, drift, PLANET, k + 1).unwrap();
    let err = radius_mm(std::array::from_fn(|i| e1.pos[i] - predicted[i]));
    println!("moving exit: k + 1 at {err:.3} mm from the drift's prediction");
    assert!(err < 100.0, "the one-tick drift, within the tick's own acceleration");
    // And nothing more.
    assert!(q.step(&[]).is_empty());
    assert_eq!((q.e(1).frame, q.e(1).membership), (PLANET, m0 + 2));
}

/// §12 "The exit velocity's frame" (review r16, finding 2) with `v₀ > 0`: a planet destination whose arrival point lies
/// inside the spinning moon's grid, off its spin axis (from the planet's frame, 6° off −Z): the published velocity in `G`
/// (the moon) is the exit velocity rotated down to `G` by the moon link's `q(k)` (an independent quantised rotation),
/// with no rate term; non-zero.
#[test]
fn the_exit_velocity_into_a_spinning_frame_with_a_forward_speed() {
    let theta = 6f64.to_radians();
    let mut q: Q = Q::route();
    let s = [(1_900_000_000.0 * theta.sin()) as i64, 0, -(1_900_000_000.0 * theta.cos()) as i64];
    spawn(&mut q, 1, ZERO_DELAY, PLANET, s, quat_about_y(-96.0));
    prepare(&mut q, 1, D_PLANET);
    let dv = [-theta.sin(), 0.0, theta.cos()].map(|c| (c * 300_000.0).round() as i64);
    q.step(&[Op::Thrust(q.fence(1), dv), q.order(1, Action::Engage, 0)]);
    assert!(q.outcomes.iter().all(applied), "{:?}", q.outcomes);
    let leg = q.q(1).leg.unwrap();
    assert!(leg.v0 > 0);
    let exit = exit_of(&leg);
    while q.q(1).phase == Phase::Transit {
        q.step(&[]);
    }
    let k = q.tick;
    let e = q.e(1);
    assert_eq!(e.frame, MOON);
    let want = sim::oracle_rotate_t(q.w.content_orientation(MOON, k).unwrap(), exit);
    println!("exit velocity {exit:?} in the planet, {:?} in the moon at q({k})", e.vel);
    assert_eq!(e.vel, want);
    assert_ne!(e.vel, [0; 3]);
    assert_eq!(e.angular, [0; 3]);
}

/// §12 "the grid-edge arrival" and "Two margin cases" (review r6, finding 5), each destination admitted at equality of
/// §9's margin (`|marker| + arrival + 1 m = r`): the planet's destination at 1,999,999 m in its 2,000 km grid, directly
/// below the star frame (a spinning link only), arrives inside the planet's grid; the moon's at 299,999 m in its 300 km
/// grid, from the planet's frame, arrives inside the moon's grid, its position also inside the planet's with at least
/// `h` to spare. Each at rest; F5 changes nothing on the next tick.
#[test]
fn arrivals_at_the_grid_margins_equality() {
    // The planet.
    let mut w = world_section();
    w.destinations[1].arrival_radius_um = 1_999_999_000_000;
    let mut q: Q = Q::on(content_of(route_ships(), w).expect("the planet's destination at the margin's equality"));
    spawn(&mut q, 1, ZERO_DELAY, STAR, [PLANET_X_MM - 3_000 * KM_MM, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_PLANET);
    let f = fly(&mut q, 1);
    assert_eq!(f.events, [QC::Arrived]);
    assert_eq!(f.after, (PLANET, f.before.1 + 1));
    let r = radius_mm(q.e(1).pos);
    println!("grid edge: the planet arrival {r:.3} mm from its centre (grid 2,000,000,000 mm)");
    assert!(r <= 2_000_000_000.0 && (r - 1_999_999_000.0).abs() < 10.0, "inside the grid, at A within the link bound");
    q.step(&[]);
    assert_eq!((q.e(1).frame, q.e(1).membership), (PLANET, f.after.1));
    // The moon.
    let mut w = world_section();
    w.destinations[2].arrival_radius_um = 299_999_000_000;
    let mut q: Q = Q::on(content_of(route_ships(), w).expect("the moon's destination at the margin's equality"));
    spawn(&mut q, 1, ZERO_DELAY, PLANET, [0, 0, -1_700 * KM_MM], quat_about_y(-90.0));
    prepare(&mut q, 1, D_MOON);
    q.step(&[q.order(1, Action::Engage, 0)]);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    let a = endpoint(&q.q(1).leg.unwrap());
    assert_eq!(a, exact_mm([0, 0, -1_549_999_000]));
    assert!(radius_mm(a) + 1_000.0 <= 2_000_000_000.0, "A inside the planet's grid with h to spare");
    let m = q.e(1).membership;
    while q.q(1).phase == Phase::Transit {
        q.step(&[]);
    }
    assert_eq!((q.e(1).frame, q.e(1).membership), (MOON, m + 1));
    assert_eq!(q.e(1).pos, exact_mm([0, 0, -299_999_000]), "A on the moon's spin axis, inside its grid");
    q.step(&[]);
    assert_eq!((q.e(1).frame, q.e(1).membership), (MOON, m + 1));
}

/// §12 "Swapped ids give the same outcomes; a passenger carried in a transiting ship stays carried": the fixture's leg
/// with the Golem as id 1 and a passenger (id 2) in its ship frame, and again with the ids swapped (same creation
/// order): the same events by role, the same arrival (tick, frame, position, velocity, membership), and on every tick
/// the passenger in the Golem's frame at its local position.
#[test]
fn swapped_ids_give_the_same_outcomes() {
    let run = |golem: u64, passenger: u64| {
        let mut q: Q = Q::route();
        q.tick = 1;
        for op in [ship(golem, GOLEM, STATION, [1_000_000, 0, 0], [0; 4]), pilot(golem, 1)] {
            assert!(applied(&q.w.apply(&op, Tick(1))));
        }
        let own = q.e(golem).ship.as_ref().unwrap().frame;
        assert!(applied(&q.w.apply(&ship(passenger, ZERO_DELAY, own, [0, 10_000, 0], [0; 4]), Tick(1))));
        for op in [q.order(golem, Action::Spool, 0), q.order(golem, Action::Target, D_PLANET)] {
            assert!(applied(&q.w.apply(&op, Tick(1))));
        }
        q.w.advance(Tick(1));
        let local = q.e(passenger).pos;
        q.run(389);
        q.step(&[q.order(golem, Action::Engage, 0)]);
        assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
        while q.q(golem).phase == Phase::Transit {
            q.step(&[]);
            assert_eq!((q.e(passenger).frame, q.e(passenger).pos), (own, local), "carried, tick {}", q.tick);
        }
        let events: Vec<_> = q.events.iter().map(|(t, e)| (*t, e.entity == PersistId(golem), e.code)).collect();
        let g = q.e(golem);
        (events, (g.frame, g.pos, g.vel, g.membership), (q.e(passenger).frame, q.e(passenger).pos), q.tick)
    };
    let a = run(1, 2);
    let b = run(2, 1);
    assert_eq!(a.3, 1_548);
    assert_eq!(a.1 .0, PLANET);
    assert_eq!(a, b, "swapped ids, the same outcomes");
}
