//! WP-F8 PR 2 (§10 PR 2, "Steps, ledges and falls"): the step-up's blocking tread `T_b` and its second settle (F8-21)
//! on synthetic packs — a narrow tread at speed, review r17's thin rail with a landing beyond it, a triangulated tread,
//! and the rails the body clears or meets; the opposing touching walls of a corridor (finding r12-5); seams in the
//! touching band (brief i26).
#[path = "support/sim.rs"]
mod sim;
use sim::Sim;
use std::sync::Arc;
use uc_pack::interior::{Grid, Interior, Owner};
use uc_pack::{Actor, Body, Bundle, Layer, Object, Pack, Section, Triangle};
use uc_protocol::PersistId;
use uc_rules::command::Walk;
use uc_rules::{Code, Content, Create, Kind, Op, Requirements};

const S: i128 = 3_600_000;
const HANGAR: u32 = 1;

fn player() -> Actor {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap()
}
/// Review r16's walker: the Player's 360 mm radius and 590 mm leg gap with a 62.5 mm probe; sprint at `sprint_um_s`,
/// inertia 60/s (the inertia step is the whole gap at 60 ticks a second).
fn r16(sprint_um_s: u32) -> Actor {
    let mut a = player();
    for s in &mut a.stances {
        s.ground_trace_spread_um = [125_000, 125_000];
    }
    a.speeds_um_s[0][5] = sprint_um_s;
    a.inertia_ppm = 60_000_000;
    a.inertia_accel_ppm = 60_000_000;
    a
}
fn quad(a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]) -> Vec<Triangle> {
    vec![[a, b, c], [a, c, d]]
}
fn floor(z: i32, half: i32) -> Vec<Triangle> {
    quad([-half, -half, z], [half, -half, z], [half, half, z], [-half, half, z])
}
/// A closed axis-aligned box `[lo, hi]`; its top split along `x = lo_x … hi_x` at `y = split` when given (two quads).
fn cuboid(lo: [i32; 3], hi: [i32; 3], split: Option<i32>) -> Vec<Triangle> {
    let p = |x: usize, y: usize, z: usize| [if x == 0 { lo[0] } else { hi[0] }, if y == 0 { lo[1] } else { hi[1] }, if z == 0 { lo[2] } else { hi[2] }];
    let top = match split {
        None => quad(p(0, 0, 1), p(1, 0, 1), p(1, 1, 1), p(0, 1, 1)),
        Some(ys) => {
            let (a, b) = ([lo[0], ys, hi[2]], [hi[0], ys, hi[2]]);
            [quad(p(0, 0, 1), p(1, 0, 1), b, a), quad(a, b, p(1, 1, 1), p(0, 1, 1))].concat()
        }
    };
    [
        quad(p(0, 0, 0), p(0, 1, 0), p(1, 1, 0), p(1, 0, 0)),
        top,
        quad(p(0, 0, 0), p(1, 0, 0), p(1, 0, 1), p(0, 0, 1)),
        quad(p(0, 1, 0), p(0, 1, 1), p(1, 1, 1), p(1, 1, 0)),
        quad(p(0, 0, 0), p(0, 0, 1), p(0, 1, 1), p(0, 1, 0)),
        quad(p(1, 0, 0), p(1, 1, 0), p(1, 1, 1), p(1, 0, 1)),
    ]
    .concat()
}
fn object(id: &str, layer: Layer, triangles: Vec<Triangle>) -> Object {
    Object { id: id.into(), layer, triangles, aperture: None, open_triangles: None }
}
/// A hangar (−9.81 m/s² over the whole frame) with a floor at z = 0 and `extra` objects (ordinals from 1).
fn scene(actor: Actor, extra: Vec<Object>) -> Arc<Content> {
    scene_floor(actor, floor(0, 20_000), extra)
}
/// The same over a given floor.
fn scene_floor(actor: Actor, floor_tris: Vec<Triangle>, extra: Vec<Object>) -> Arc<Content> {
    let mut objects = vec![object("floor", Layer::Deck, floor_tris)];
    objects.extend(extra);
    let pack = Pack { frame: "hangar".into(), objects, apertures: vec![], poses: vec![], supports: vec![] };
    let mut interior = Interior::inert(Owner::Environment, 0);
    interior.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    interior.provenance = interior.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    let sections = vec![
        Section::new("hangar", Body::Environment(pack)),
        Section::new("hangar", Body::Interior(interior)),
        Section::new("Player", Body::Actor(actor)),
    ];
    Arc::new(Content::new(uc_rules::landing::with_inert_landings(Bundle { sections }), [3; 32], &Requirements::rules()).unwrap())
}
fn create_walker(id: u64, pos_mm: [i64; 3]) -> Op {
    Op::Create(Create { id: Some(PersistId(id)), kind: Kind::Walker, frame: HANGAR, content: 0, pos_mm, vel_mm_s: [0; 3], orientation: [0; 4] })
}
fn walk(move_ppm: [i32; 2], facing: u32, gait: u32) -> Walk {
    Walk {
        pose_epoch: 1,
        move_ppm,
        facing,
        gait,
        jump_seq: 0,
        crouch: 0,
        hold_ticks: 60,
        action: 0,
        action_ref: 0,
        action_end: 0,
        place_mm: [0; 3],
    }
}
fn feet_mm(sim: &Sim, id: u64) -> [f64; 3] {
    sim.e(id).pos.map(|v| v as f64 / S as f64)
}
/// The walker's support object ordinal, when grounded.
fn support_object(sim: &Sim, id: u64) -> Option<u32> {
    let w = sim.e(id).walker.unwrap();
    w.grounded.then(|| w.support.unwrap().object)
}
/// A grounded walker at `x0` (feet, mm) on the floor, then `ticks` of forward (+X) input at `gait`; each tick's support
/// object and feet.
fn approach(content: Arc<Content>, x0: i64, y0: i64, gait: u32, ticks: usize) -> Vec<(Option<u32>, [f64; 3])> {
    let mut sim: Sim = Sim::on(content);
    sim.step(&[create_walker(7, [x0, y0, 0])]);
    sim.run(3);
    assert_eq!(support_object(&sim, 7), Some(0), "grounded on the floor before the approach");
    (0..ticks)
        .map(|_| {
            assert_eq!(sim.step(&[Op::Walk(sim.fence(7), walk([1_000_000, 0], 0, gait))]), vec![Code::Applied]);
            (support_object(&sim, 7), feet_mm(&sim, 7))
        })
        .collect()
}

/// §4.3 "a narrow tread at speed" (finding r18-5): from 100 mm short of a 2 mm rail 590 mm high at 12 m/s (200 mm a
/// tick) the advance ends beyond the rail's top, the second settle — over the rail's edge — puts the walker on the rail
/// on that tick; the 591 mm companion rail under the same input is never crossed.
#[test]
fn a_narrow_tread_at_speed() {
    for (height, climbed) in [(590, true), (591, false)] {
        let rail = object("rail", Layer::Deck, cuboid([0, -1_000, 0], [2, 1_000, height], None));
        let ticks = approach(scene(r16(12_000_000), vec![rail]), -460, 0, 5, 30);
        let first_on = ticks.iter().position(|(s, _)| *s == Some(1));
        if climbed {
            let i = first_on.expect("on the rail's top");
            assert!(i <= 1, "on the rail on the first moving tick: {ticks:?}");
            assert!((ticks[i].1[2] - 590.0).abs() < 0.01, "{ticks:?}");
        } else {
            assert_eq!(first_on, None, "{ticks:?}");
            for (s, f) in &ticks {
                assert_eq!(*s, Some(0));
                assert!(f[0] < 0.0 && f[2].abs() < 0.01, "never crossed: {f:?}");
            }
        }
    }
}

/// Review r17's thin rail (finding r17-2): a 591 mm rail 2 mm thick with a landing 1 mm above the floor just beyond it,
/// approached from 50 mm short at 120 mm a tick — never crossed (the settled landing is not the rail's tread); an
/// otherwise identical 590 mm rail stepped onto.
#[test]
fn review_r17_thin_rail_and_landing() {
    for (height, climbed) in [(590, true), (591, false)] {
        let rail = object("rail", Layer::Deck, cuboid([0, -1_000, 0], [2, 1_000, height], None));
        let landing = object("landing", Layer::Deck, cuboid([2, -1_000, 0], [3_000, 1_000, 1], None));
        // 7.2 m/s is 120 mm a tick.
        let ticks = approach(scene(r16(7_200_000), vec![rail, landing]), -410, 0, 5, 60);
        let on_rail = ticks.iter().any(|(s, _)| *s == Some(1));
        assert_eq!(on_rail, climbed, "{height} mm: {ticks:?}");
        if !climbed {
            assert!(ticks.iter().all(|(_, f)| f[0] < 0.0), "never crossed: {ticks:?}");
            assert!(ticks.iter().all(|(s, _)| *s == Some(0)), "the landing never the support: {ticks:?}");
        }
    }
}

/// Finding r20-4: a rail whose top is split into two triangle pairs at `y = 75` mm is one tread — approached obliquely it
/// is stepped onto exactly as the unsplit rail, the carriage-local outcome equal.
#[test]
fn a_triangulated_tread_is_one_tread() {
    let mut out = Vec::new();
    for split in [None, Some(75)] {
        let rail = object("rail", Layer::Deck, cuboid([0, -1_000, 0], [2, 1_000, 590], split));
        let ticks = approach(scene(r16(12_000_000), vec![rail]), -460, 1, 5, 4);
        assert!(ticks.iter().any(|(s, _)| *s == Some(1)), "{split:?}: {ticks:?}");
        out.push(ticks.iter().map(|(_, f)| *f).collect::<Vec<_>>());
    }
    assert_eq!(out[0], out[1]);
}

/// §10 PR 2 "the three rails" (finding r21-7): at 200 mm a tick the 589 mm rail, which the body clears, is crossed at
/// the floor's height (the floor the support at every tick: the declared skip between probes).
#[test]
fn the_589_rail_is_skipped_at_speed() {
    let rail = object("rail", Layer::Deck, cuboid([0, -1_000, 0], [2, 1_000, 589], None));
    let ticks = approach(scene(r16(12_000_000), vec![rail]), -500, 0, 5, 6);
    assert!(ticks.iter().all(|(s, f)| *s == Some(0) && f[2].abs() < 0.01), "{ticks:?}");
    assert!(ticks.last().unwrap().1[0] > 2.0, "crossed: {ticks:?}");
}

/// A wall in the plane `y = y0`, from `x = −20 m` to `20 m` and 6 m high, triangulated as real hangar walls are: quads
/// of `pitch` mm in X, each split along a diagonal (vertical and diagonal seams), the diagonals alternating.
fn seamed_wall(id: &str, y: i32, pitch: i32) -> Object {
    let mut tris = Vec::new();
    let mut x = -20_000;
    let mut flip = false;
    while x < 20_000 {
        let (a, b, c, d) = ([x, y, 0], [x + pitch, y, 0], [x + pitch, y, 6_000], [x, y, 6_000]);
        if flip { tris.extend([[a, b, d], [b, c, d]]) } else { tris.extend(quad(a, b, c, d)) }
        flip = !flip;
        x += pitch;
    }
    object(id, Layer::Deck, tris)
}

/// Opposing touching walls (finding r12-5; brief i26): review r12's 360.4 mm capsule centred between walls 720 mm apart
/// (each at `δ = r − 0.4` mm: the lower touching band, zero allowance), the walls triangulated with seams every 250 mm
/// as real hangar walls are, walking along the corridor with a slight sideways demand toward each wall in turn, in both
/// wall ordinal orders — the travel along the corridor kept in full (never slowed at a seam), the nearer wall never
/// approached, the farther by at most `ε` = 3 s-units.
#[test]
fn opposing_touching_walls() {
    for swap in [false, true] {
        for side in [5_000, -5_000] {
            let (lo, hi) = (seamed_wall("lo", -360, 250), seamed_wall("hi", 360, 250));
            let walls = if swap { vec![hi, lo] } else { vec![lo, hi] };
            let mut actor = player();
            actor.stances[0].size_um[0] = 360_400;
            let mut sim: Sim = Sim::on(scene(actor, walls));
            sim.step(&[create_walker(7, [-3_000, 0, 0])]);
            sim.run(3);
            let (x0, y0) = (sim.e(7).pos[0], sim.e(7).pos[1]);
            let mut advance = Vec::new();
            for _ in 0..60 {
                let before = sim.e(7).pos[0];
                sim.step(&[Op::Walk(sim.fence(7), walk([1_000_000, side], 0, 4))]);
                let y = sim.e(7).pos[1];
                assert!((y - y0).abs() <= 3, "swap {swap}, side {side}: moved {} s-units across", y - y0);
                advance.push(sim.e(7).pos[0] - before);
            }
            let travelled = (sim.e(7).pos[0] - x0) as f64 / S as f64;
            assert!(travelled > 3_000.0, "swap {swap}, side {side}: travelled along the corridor: {travelled} mm");
            // Never slowed at a seam: the advance never falls once the walker accelerates.
            assert!(advance.windows(2).all(|w| w[1] >= w[0]), "swap {swap}, side {side}: slowed: {advance:?}");
        }
    }
}

/// Brief i26, the seam fixture: a walker in the lower touching band of one triangulated wall (`δ` = `r` − 0.05, 0.2,
/// 0.3, 0.45 and 0.499 mm, set by the capsule's radius; and `r` + 0.001 mm, the upper band) walks along it through
/// vertical and diagonal seams (pitches 1,000 and 250 mm), with no sideways input and pressing into it: grounded, never
/// nearer the wall than its start, and walking as along a wall of one quad, tick by tick.
#[test]
fn seams_in_the_touching_band() {
    for (r_um, side) in [(360_050, 0), (360_200, 0), (360_300, 0), (360_450, 0), (360_499, 0), (359_999, 0), (360_300, 3_000)] {
        let mut runs = Vec::new();
        for pitch in [40_000, 1_000, 250] {
            let mut actor = player();
            actor.stances[0].size_um[0] = r_um;
            let mut sim: Sim = Sim::on(scene(actor, vec![seamed_wall("wall", 360, pitch)]));
            sim.step(&[create_walker(7, [-3_000, 0, 0])]);
            sim.run(3);
            let y0 = sim.e(7).pos[1];
            let mut path = Vec::new();
            for _ in 0..90 {
                sim.step(&[Op::Walk(sim.fence(7), walk([1_000_000, side], 0, 4))]);
                let p = sim.e(7).pos;
                assert!(p[1] <= y0, "r {r_um} µm, pitch {pitch}: nearer the wall by {} s-units", p[1] - y0);
                assert!(sim.e(7).walker.unwrap().grounded, "r {r_um} µm, pitch {pitch}: grounded");
                path.push(p);
            }
            let travelled = (path.last().unwrap()[0] - path[0][0]) as f64 / S as f64;
            assert!(travelled > 2_500.0, "r {r_um} µm, pitch {pitch}: travelled {travelled} mm");
            runs.push(path);
        }
        // The same walk as along the wall of one quad (a single diagonal): along the wall equal, across
        // it within 1 µm (the contacts' computed normals differ by triangle, so the slide's s-unit residue may).
        for (pitch, run) in [(1_000, &runs[1]), (250, &runs[2])] {
            for (a, b) in runs[0].iter().zip(run) {
                assert_eq!(a[0], b[0], "r {r_um} µm, pitch {pitch}: the seams changed the walk along the wall");
                assert!((a[1] - b[1]).abs() <= 3_600, "r {r_um} µm, pitch {pitch}: {a:?} against {b:?}");
            }
        }
    }
}


/// The slab (findings r17-3, r18-3, r19-6): an overhead slab at 1,800 mm over the approach, ending at `x = −345` mm (the
/// 590 mm box's face at `x = 0`), the walker from `x = −100` mm moving 120 mm (the 7.2 m/s sprint in one tick): the rise
/// stopped by the slab, the settle rising onto the tread — the walker on the box, its feet at 590 mm, its axis 365 mm
/// from the slab's edge. With the slab ending at `x = −245` mm the settle's upward sweep is obstructed by the slab's edge
/// before the feet reach the tread (the capsule there would come within 265 mm of it): the step-up rolled back, the walker
/// left on the floor, short of the box.
#[test]
fn the_slab_over_a_step() {
    let r = 360.0;
    for (edge, climbs) in [(-345, true), (-245, false)] {
        let slab = object("slab", Layer::Deck, cuboid([-4_000, -1_000, 1_800], [edge, 1_000, 1_900], None));
        let boxed = object("box", Layer::Deck, cuboid([0, -1_000, 0], [2_000, 1_000, 590], None));
        let ticks = approach(scene(r16(7_200_000), vec![boxed, slab]), -100, 0, 5, 3);
        let (s, f) = ticks[0];
        if climbs {
            assert_eq!(s, Some(1), "on the box on the first tick: {ticks:?}");
            assert!((f[2] - 590.0).abs() < 0.01 && (f[0] - 20.0).abs() < 1.0, "on the tread at x 20: {f:?}");
            assert!(f[0] - f64::from(edge) >= r, "the standing capsule clear of the slab: {} mm", f[0] - f64::from(edge));
        } else {
            for (s, f) in &ticks {
                assert_eq!(*s, Some(0), "rolled back to the floor: {ticks:?}");
                assert!(f[2].abs() < 0.01 && f[0] < 0.0, "short of the box: {f:?}");
            }
        }
    }
}

/// Review r2 of PR #107, finding 1: the support's footprint test (`z_S`) and the tread's seeds on a 40 m floor whose two
/// triangles meet on a diagonal through the contact — the step-up onto the 590 mm box at the diagonal's crossing (`y = 0`)
/// and 1 mm beside it, the floor split along either diagonal (lattice-unit callers of the certified geometry, rebased
/// to millimetres): on the box at 590 mm, the same outcome on both splits.
#[test]
fn a_step_up_over_a_large_floors_diagonal() {
    let other = |z: i32, h: i32| quad([h, -h, z], [h, h, z], [-h, h, z], [-h, -h, z]); // split along the other diagonal
    for y in [0i64, 1] {
        let mut ends = Vec::new();
        for split in [floor(0, 20_000), other(0, 20_000)] {
            let boxed = object("box", Layer::Deck, cuboid([0, -1_000, 0], [2_000, 1_000, 590], None));
            let ticks = approach(scene_floor(r16(7_200_000), split, vec![boxed]), -460, y, 5, 6);
            ends.push(ticks.last().copied().unwrap());
        }
        for (s, f) in &ends {
            assert_eq!(*s, Some(1), "y {y}: on the box: {ends:?}");
            assert!((f[2] - 590.0).abs() < 0.01, "y {y}: {f:?}");
        }
        assert_eq!(ends[0], ends[1], "y {y}: the same outcome on either split");
    }
}
