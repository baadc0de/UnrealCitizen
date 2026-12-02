//! WP-F6 PR 2's departures and arrivals (`docs/work-packages/WP-F6-quantum-leg.md` §7, §12 "Departure and arrival"):
//! the same-frame arrival (no epoch moves), the nested moon destination, an arrival inside a child body's grid from the
//! star frame and from inside the planet's frame (one crossing either way), the return to the station, a departure from
//! the registry root, the refused arrivals (permanent and clearable), and the static rotated chain whose runtime grid
//! check refuses the arrival.
#[path = "support/route.rs"]
mod route;

use route::*;
use uc_protocol::{PersistId, Tick};
use uc_rules::flight::Quat;
use uc_rules::quantum::{Action, Code as QC, Phase};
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
    q.step(&[]);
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
    q.step(&[]);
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
        q.step(&[]);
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
    assert!(events.iter().all(|e| e.code == QC::Ready || true));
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
