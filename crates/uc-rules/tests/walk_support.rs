//! WP-F8 §10 PR 2, "Support transport" and "Grouping": walkers in a hangar frame (under its grid's −9.81 m/s²) standing on
//! the decks of gridless ships, so the walker stays in the hangar's frame and the deck is a moving member seen from it.
//! The ships fly under a coasting model (velocity and rates held exactly, no gravity, no thrust), so their motion is the
//! fixture's: a parked, rotated ship for 3,600 ticks; a deck yawing at 30°/s for a full turn; the `V_sup` edge on
//! acquisition, in lattice units; a fast deck beside a parked one in both id orders; and three decks 0.75 µm apart under
//! the probe in each of the six ordinal assignments; the three phases of a sustained pinch under a hangar ceiling. Each
//! fixture is checkpointed and restored mid-run.
#[path = "support/sim.rs"]
mod sim;
use sim::Sim;
use std::sync::Arc;
use uc_pack::interior::{Grid, Interior, Owner};
use uc_pack::{Actor, Body, Bundle, Layer, Object, Pack, Section, Triangle};
use uc_protocol::PersistId;
use uc_rules::flight::{Capabilities, Demand, Environment, FlightModel, Kinematics, Linear, Mode, Step};
use uc_rules::walk::motor::Dims;
use uc_rules::{Code, Content, Create, Kind, Op, Requirements, World};

/// A model that keeps its velocity and rates exactly: the fixture's ships move as created.
pub struct Coast;
impl FlightModel for Coast {
    const TAG: u32 = 0x434f_4153;
    type Params = ();
    type State = ();
    fn required() -> &'static [(uc_pack::Kind, u32)] {
        &[]
    }
    fn params(_: &Content, _: u32) -> Result<(), String> {
        Ok(())
    }
    fn initial(_: &()) {}
    fn encode_state(_: &(), _: &mut Vec<u8>) {}
    fn decode_state(_: &[u8]) -> Result<(), uc_core::ruleset::CodecError> {
        Ok(())
    }
    fn step(_: &(), _: &(), _: &Kinematics, _: &Demand, _: &Environment) -> Step<()> {
        Step { linear: Linear::Hold, dw: [0; 3], state: (), actuation: Default::default() }
    }
    fn capabilities(_: &(), _: &(), _: &Kinematics, _: Mode, _: &Environment) -> Capabilities {
        Capabilities { hover: true, hover_if_turned: true, min_flying_speed: 0 }
    }
}

pub const HANGAR: u32 = 1;
pub const WALKER: u64 = 7;
pub const S: i128 = 3_600_000; // s-units per mm

pub fn quad(a: [i32; 3], b: [i32; 3], c: [i32; 3], d: [i32; 3]) -> Vec<Triangle> {
    vec![[a, b, c], [a, c, d]]
}
pub fn level(z: i32, lo: [i32; 2], hi: [i32; 2]) -> Vec<Triangle> {
    quad([lo[0], lo[1], z], [hi[0], lo[1], z], [hi[0], hi[1], z], [lo[0], hi[1], z])
}
pub fn object(id: &str, triangles: Vec<Triangle>) -> Object {
    Object { id: id.into(), layer: Layer::Deck, triangles, aperture: None, open_triangles: None }
}
pub fn player() -> Actor {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap()
}
pub fn stand() -> Dims {
    Dims::of(&player().stances[uc_pack::actor::STAND])
}
/// A gridless ship: its objects only (a deck, walls, a ceiling), no `Grid`, so walkers never enter its frame.
pub fn ship(id: &str, objects: Vec<Object>) -> Vec<Section> {
    let pack = Pack { frame: id.into(), objects, apertures: vec![], poses: vec![], supports: vec![] };
    let mut i = Interior::inert(Owner::Vehicle, 0);
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    vec![
        Section::new(id, Body::Vehicle(pack)),
        Section::new(id, Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
        Section::new(id, Body::Interior(i)),
    ]
}
/// The bundle: the ships, a hangar of `objects` under −9.81 m/s² over its whole frame, the Player.
pub fn content(ships: Vec<Vec<Section>>, objects: Vec<Object>) -> Arc<Content> {
    let mut sections: Vec<Section> = ships.into_iter().flatten().collect();
    let hangar = Pack { frame: "hangar".into(), objects, apertures: vec![], poses: vec![], supports: vec![] };
    let mut hi = Interior::inert(Owner::Environment, 0);
    hi.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    hi.provenance = hi.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    sections.push(Section::new("hangar", Body::Environment(hangar)));
    sections.push(Section::new("hangar", Body::Interior(hi)));
    sections.push(Section::new("Player", Body::Actor(player())));
    Arc::new(Content::new(Bundle { sections }, [6; 32], &Requirements::of::<Coast>()).unwrap())
}
/// A ship of vehicle ordinal `content` at `pos` (s-units, exact) with `vel` (v-units) and `angular` (w-units), at
/// orientation `q` (F4's raw words), created then put exactly in place.
pub fn put_ship(sim: &mut Sim<Coast>, id: u64, content: u32, pos: [i128; 3], q: [i32; 4], vel: [i64; 3], angular: [i64; 3]) {
    let op = Op::Create(Create { id: Some(PersistId(id)), kind: Kind::Ship, frame: HANGAR, content, pos_mm: [0; 3], vel_mm_s: [0; 3], orientation: q });
    assert_eq!(sim.now(op), Code::Applied);
    sim.edit(|d| {
        let e = d.entities.get_mut(&PersistId(id)).unwrap();
        e.pos = pos;
        e.vel = vel;
        e.angular = angular;
    });
}
pub fn walker(sim: &mut Sim<Coast>, pos: [i128; 3], vel: [i64; 3]) {
    let op = Op::Create(Create { id: Some(PersistId(WALKER)), kind: Kind::Walker, frame: HANGAR, content: 0, pos_mm: [0; 3], vel_mm_s: [0; 3], orientation: [0; 4] });
    assert_eq!(sim.now(op), Code::Applied);
    sim.place(WALKER, pos, vel);
}
pub fn restored(sim: &Sim<Coast>) -> Sim<Coast> {
    let mut twin: Sim<Coast> = Sim::on(sim.w.content().clone());
    twin.w = World::restore(sim.w.content().clone(), sim.w.seed(), &sim.w.encode(), sim.tick).expect("the state restores");
    twin.tick = sim.tick;
    twin
}
/// The deck-local point of a hangar point on ship `id` (s-units): `Rᵀ (p − t)` with the ship's quantised matrix.
fn local(sim: &Sim<Coast>, id: u64, p: [i128; 3]) -> [i128; 3] {
    let e = sim.e(id);
    e.orientation.matrix().rotate_t(std::array::from_fn(|i| p[i] - e.pos[i]))
}

/// Finding r17-7: a zero-input walker on the deck of a ship parked at yaw 60° (and at an oblique yaw, pitch and roll,
/// within the walkable angle), seen from the ship's parent frame — the support transport, the stored `support_vel` and
/// the drift exactly zero at every tick for 3,600 ticks; checkpointed and restored mid-run, equal to uninterrupted.
#[test]
fn a_still_rider_on_a_parked_rotated_ship() {
    let raw = |axis: [f64; 3], deg: f64| sim::raw(axis, deg);
    for q in [raw([0.0, 0.0, 1.0], 60.0), raw([0.3, -0.2, 1.0], 37.0)] {
        let mut sim: Sim<Coast> = Sim::on(content(vec![ship("deck", vec![object("deck", level(0, [-20_000, -20_000], [20_000, 20_000]))])], vec![]));
        let at = [1_234 * S + 5, -987 * S + 3, 10_000 * S];
        put_ship(&mut sim, 40, 0, at, q, [0; 3], [0; 3]);
        // The walker 1 m above the deck point (3, 2) m, landing on it.
        let e = sim.e(40).clone();
        let deck_point = e.orientation.matrix().rotate([3_000 * S, 2_000 * S, 0]);
        let feet = std::array::from_fn(|i| e.pos[i] + deck_point[i] + if i == 2 { 1_000 * S } else { 0 });
        walker(&mut sim, feet, [0; 3]);
        sim.run(60);
        let w = sim.e(WALKER).walker.unwrap();
        assert!(w.grounded && w.support.is_some_and(|s| s.owner == 40), "on the deck: {w:?}");
        let pos0 = sim.e(WALKER).pos;
        let mut twin = None;
        for k in 0..3_600 {
            sim.run(1);
            let e = sim.e(WALKER);
            let s = e.walker.unwrap().support.expect("grounded at every tick");
            assert_eq!((s.owner, s.support_vel), (40, [0; 3]), "tick {k}: no transport");
            assert_eq!(e.pos, pos0, "tick {k}: no drift");
            assert_eq!(e.vel, [0; 3]);
            if k == 1_800 {
                twin = Some(restored(&sim));
            }
            if let Some(t) = twin.as_mut().filter(|_| k > 1_800) {
                t.run(1);
                assert_eq!(t.w.state_hash(), sim.w.state_hash(), "restored, equal at {k}");
            }
        }
    }
}

/// Findings r7-5, r7-10: a full rotation of a deck yawing at 30°/s (1.8 · 10⁹ w-units) with the walker's point 10 m
/// from the pivot (5.24 m/s, inside `V_sup`), zero input: grounded on the deck at every tick, its stored transport the
/// deck point's step (within `V_sup`), and after the 720 ticks of a turn its feet back at the fixed deck-local point
/// within 0.1 mm; checkpointed mid-turn and restored, equal to uninterrupted.
#[test]
fn a_full_rotation_of_a_rotating_deck() {
    let mut sim: Sim<Coast> = Sim::on(content(vec![ship("deck", vec![object("deck", level(0, [-15_000, -15_000], [15_000, 15_000]))])], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [0; 3], [0, 0, 1_800_000_000]);
    walker(&mut sim, [10_000 * S, 0, 10_001 * S], [0; 3]);
    sim.run(30);
    let w = sim.e(WALKER).walker.unwrap();
    assert!(w.grounded && w.support.is_some_and(|s| s.owner == 40), "on the deck: {w:?}");
    let start = local(&sim, 40, sim.e(WALKER).pos);
    let mut twin = None;
    for k in 1..=720 {
        sim.run(1);
        let s = sim.e(WALKER).walker.unwrap().support.unwrap_or_else(|| panic!("tick {k}: grounded on the deck"));
        assert_eq!(s.owner, 40);
        assert!(s.support_vel.iter().all(|v| v.unsigned_abs() <= 600_000_000), "within V_sup: {:?}", s.support_vel);
        let speed = (s.support_vel[0] as f64).hypot(s.support_vel[1] as f64) / S as f64 * 60.0 / 1000.0;
        assert!((speed - 5.236).abs() < 0.01, "tick {k}: the deck point's 5.24 m/s, not {speed}");
        if k == 360 {
            twin = Some(restored(&sim));
        }
        if let Some(t) = twin.as_mut().filter(|_| k > 360) {
            t.run(1);
            assert_eq!(t.w.state_hash(), sim.w.state_hash(), "restored, equal at {k}");
        }
    }
    let end = local(&sim, 40, sim.e(WALKER).pos);
    let off: f64 = (0..3).map(|i| ((end[i] - start[i]) as f64 / S as f64).powi(2)).sum::<f64>().sqrt();
    assert!(off <= 0.1, "the feet {off} mm from the deck-local point after a full turn");
}

/// The landing tick's outcome and the restored twin's next tick: `(grounded, support owner, support_vel)`.
fn land_and_restore(sim: &mut Sim<Coast>) -> (bool, Option<u64>, [i64; 3]) {
    sim.run(1);
    let w = sim.e(WALKER).walker.unwrap();
    let out = (w.grounded, w.support.map(|s| s.owner), w.support.map_or([0; 3], |s| s.support_vel));
    let mut twin = restored(sim);
    sim.run(1);
    twin.run(1);
    assert_eq!(twin.w.state_hash(), sim.w.state_hash(), "restored on the landing tick, the next tick equal");
    out
}

/// The support limit in lattice units on acquisition (findings r11-6, r29-k2): an airborne walker landing on a deck whose
/// transport of the committed feet is exactly 600,000,000 s-units on one axis — recorded, grounded — and 600,000,001 —
/// not recorded, `grounded = 0`, no support; each checkpointed on the landing tick and restored (the second accepted by
/// restore), the next tick equal to uninterrupted execution. And 10 m/s + one µm/s per axis (600,000,060) is not one.
#[test]
fn the_support_limit_on_acquisition() {
    for (v, supports) in [(600_000_000i64, true), (600_000_001, false), (-600_000_000, true), (-600_000_001, false)] {
        for axis in [0usize, 1] {
            let mut sim: Sim<Coast> = Sim::on(content(vec![ship("deck", vec![object("deck", level(0, [-30_000, -30_000], [30_000, 30_000]))])], vec![]));
            let mut vel = [0; 3];
            vel[axis] = v;
            put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], vel, [0; 3]);
            walker(&mut sim, [0, 0, 10_000 * S + S / 2], [0; 3]);
            let (grounded, owner, sv) = land_and_restore(&mut sim);
            if supports {
                let mut want = [0; 3];
                want[axis] = v;
                assert_eq!((grounded, owner, sv), (true, Some(40), want), "v = {v} on axis {axis}: a support");
            } else {
                assert_eq!((grounded, owner), (false, None), "v = {v} on axis {axis}: not a support");
            }
        }
    }
    let mut sim: Sim<Coast> = Sim::on(content(vec![ship("deck", vec![object("deck", level(0, [-30_000, -30_000], [30_000, 30_000]))])], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [600_000_060, 600_000_060, 0], [0; 3]);
    walker(&mut sim, [0, 0, 10_000 * S + S / 2], [0; 3]);
    assert_eq!(land_and_restore(&mut sim).1, None, "10 m/s + 1 µm/s per axis is not a support");
}

/// A fast deck never masks a valid one (finding r31-4): two sibling ships' level decks at the same height under an
/// airborne walker, one moving horizontally at 11 m/s and one parked, in both persistent-id orders — the parked deck
/// recorded, grounded; checkpointed on the landing tick and restored, the next tick equal.
#[test]
fn a_fast_deck_never_masks_a_parked_one() {
    for (fast, parked) in [(40u64, 41u64), (41, 40)] {
        let decks = vec![
            ship("deck_a", vec![object("deck", level(0, [-30_000, -30_000], [30_000, 30_000]))]),
            ship("deck_b", vec![object("deck", level(0, [-30_000, -30_000], [30_000, 30_000]))]),
        ];
        let mut sim: Sim<Coast> = Sim::on(content(decks, vec![]));
        put_ship(&mut sim, fast, 0, [0, 0, 10_000 * S], [0; 4], [660_000_000, 0, 0], [0; 3]);
        put_ship(&mut sim, parked, 1, [0, 0, 10_000 * S], [0; 4], [0; 3], [0; 3]);
        walker(&mut sim, [0, 0, 10_000 * S + S / 2], [0; 3]);
        assert_eq!(land_and_restore(&mut sim), (true, Some(parked), [0; 3]), "fast {fast}, parked {parked}");
    }
}

/// Grouping (findings r12-8, r13-7): three flat decks of three ships under the probe, for each of the six assignments of
/// the ships' persistent ids (the members' ordinals) to the heights. The anchored groups join contacts within 10⁻⁶ in
/// time **and** 1 µm in contact of the group's first: the decks stand at `z₀`, `z₀ + 1.2 µm` and `z₀ + 1.5 µm`, so the
/// top two (0.3 µm apart: under 10⁻⁶ of the Player's airborne probe span of about 0.34 m) form the first group and the
/// bottom one (1.5 µm below the top) its own, and the winner — the least passing key of the first group — is the
/// lower-ordinal ship of the top two, computed here from the geometry and the assignment; the motor lands on it, its feet
/// on its plane; checkpointed on the landing tick and restored, the next tick equal (the winner, and its height by
/// 0.3 µm, differ between assignments by design). Implementation note i31: the brief's 0.75 µm spacing would join two
/// decks only under a probe span above 0.75 m (the time tolerance is a fraction of the span); at the Player's span decks
/// 0.75 µm apart are separate groups and the top one wins, asserted alongside.
#[test]
fn the_six_grouping_assignments() {
    let um = S / 1000;
    let z0 = 10_000 * S;
    let ids = [40u64, 41, 42];
    let perms = [[0, 1, 2], [0, 2, 1], [1, 0, 2], [1, 2, 0], [2, 0, 1], [2, 1, 0]];
    let land = |heights: [i128; 3], p: [usize; 3]| -> (u64, i128) {
        let decks = (0..3).map(|k| ship(&format!("deck_{k}"), vec![object("deck", level(0, [-5_000, -5_000], [5_000, 5_000]))])).collect();
        let mut sim: Sim<Coast> = Sim::on(content(decks, vec![]));
        for k in 0..3 {
            put_ship(&mut sim, ids[k], k as u32, [0, 0, heights[p[k]]], [0; 4], [0; 3], [0; 3]);
        }
        walker(&mut sim, [0, 0, z0 + S / 2], [0; 3]);
        let (grounded, owner, _) = land_and_restore(&mut sim);
        assert!(grounded, "{p:?}: grounded");
        (owner.unwrap(), sim.e(WALKER).pos[2])
    };
    let mut winners = std::collections::BTreeSet::new();
    for p in perms {
        // Ship ids[k] stands at heights[p[k]]; the top two are those at heights 1 and 2.
        let heights = [z0, z0 + 6 * um / 5, z0 + 3 * um / 2];
        let top = (0..3).find(|&k| p[k] == 2).unwrap();
        let middle = (0..3).find(|&k| p[k] == 1).unwrap();
        let winner = top.min(middle);
        let (owner, feet) = land(heights, p);
        assert_eq!(owner, ids[winner], "assignment {p:?}: the lower ordinal of the top two");
        assert!((feet - heights[p[winner]]).abs() <= 1, "assignment {p:?}: the feet {feet} on the winner's plane {}", heights[p[winner]]);
        winners.insert(ids[winner]);
        // 0.75 µm apart: separate groups, the top deck wins whatever the ordinals.
        let spaced = [z0, z0 + 3 * um / 4, z0 + 3 * um / 2];
        assert_eq!(land(spaced, p).0, ids[top], "assignment {p:?} at 0.75 µm: the top deck alone");
    }
    assert!(winners.len() > 1, "the winner differs between assignments: {winners:?}");
}

/// WP-F8 §10 PR 2, "the three phases of a sustained pinch" (findings r24-3, r25-5, r28-5): the Player on a gridless deck
/// rising exactly 210,000,000 s-units (58⅓ mm, the C2's 3.5 m/s cruise) every tick under a fixed hangar ceiling 40 mm
/// above its head. The transport stops at the ceiling's skin on the first tick, so the feet are held at `ĥ` above their
/// start, inside the cast contract's interval `[39 mm − 2δ_h − 1 s-unit, 39 mm)`; the deck then rises past them. The
/// transition ticks are computed here from `ĥ`, the deck's step and the Player's dimensions: transport lag
/// (`walk_blocked` alone) while the deck is below the touching band, no tick ending inside the band, the first tick above
/// it the first penetrated one (`walk_overlaps`' first increment), the last supported tick while the deck is within the
/// probe's start (`γ ≤ g + 1 mm + 2 r_g`), then `grounded = 0` with no support, and airborne after. Checkpointed on the
/// tick before the first penetrated tick and on the tick before support loss, each restored, every later tick equal.
#[test]
fn the_three_phases_of_a_sustained_pinch() {
    let d = stand();
    let step: i128 = 210_000_000;
    let deck0 = 10_000 * S;
    let top = deck0 + d.hc + (((d.h_mm + d.r_mm) * S as f64) as i128); // the capsule's top on the deck
    let ceiling = ((top + 40 * S) / S) as i32; // 40 mm above the head, on the millimetre
    let ceil = object("ceiling", level(ceiling, [-5_000, -5_000], [5_000, 5_000]));
    let mut sim: Sim<Coast> = Sim::on(content(vec![ship("deck", vec![object("deck", level(0, [-5_000, -5_000], [5_000, 5_000]))])], vec![ceil]));
    put_ship(&mut sim, 40, 0, [0, 0, deck0], [0; 4], [0; 3], [0; 3]);
    walker(&mut sim, [0, 0, deck0 + S / 2], [0; 3]);
    sim.run(5);
    assert!(sim.e(WALKER).walker.unwrap().grounded);
    let feet0 = sim.e(WALKER).pos[2];
    assert_eq!(feet0, deck0, "standing on the parked deck");
    // The deck starts rising.
    sim.edit(|x| x.entities.get_mut(&uc_protocol::PersistId(40)).unwrap().vel = [0, 0, step as i64]);
    let gap_ceiling_mm = (i128::from(ceiling) * S - top) as f64 / S as f64;
    let dh = uc_rules::walk::sweep::DELTA_H;
    let (g, r_g) = (d.g as f64 / S as f64, d.r_g_mm);
    let mut held = None;
    let mut first_penetrated = None;
    let mut last_supported = None;
    let mut first_unsupported = None;
    let mut wants: Option<(i128, i128)> = None;
    let mut twins: Vec<(Sim<Coast>, i128)> = Vec::new();
    let mut log = Vec::new();
    for k in 1..=24i128 {
        let counts = sim.w.walk_counts();
        sim.run(1);
        let after = sim.w.walk_counts();
        let e = sim.e(WALKER).clone();
        let w = e.walker.unwrap();
        let deck = sim.e(40).pos[2];
        assert_eq!(deck, deck0 + k * step, "the deck's exact step");
        let feet = e.pos[2];
        if k == 1 {
            let h = (feet - feet0) as f64 / S as f64;
            assert!(h >= gap_ceiling_mm - 1.0 - 2.0 * dh - 1.0 / S as f64 && h < gap_ceiling_mm - 1.0, "ĥ = {h} mm (the ceiling {gap_ceiling_mm} mm above the head)");
            held = Some(feet);
            let gm = |k: i128| (k * step) as f64 / S as f64 - h;
            wants = Some(((1..=24).find(|&k| gm(k) > g + 0.5).unwrap(), (1..=24).filter(|&k| gm(k) <= g + 1.0 + 2.0 * r_g).max().unwrap()));
        }
        let gamma = (deck - feet) as f64 / S as f64;
        let (dov, dbl) = (after.overlaps - counts.overlaps, after.blocked - counts.blocked);
        log.push((k, gamma, w.grounded, w.support.map(|s| s.owner), dov, dbl));
        if w.grounded {
            assert_eq!(e.pos[2], held.unwrap(), "tick {k}: the feet held below the ceiling");
            last_supported = Some(k);
        } else if first_unsupported.is_none() {
            first_unsupported = Some(k);
        }
        if dov == 1 && first_penetrated.is_none() {
            first_penetrated = Some(k);
        }
        assert!(dov <= 1 && dbl <= 1, "at most one per walker-tick");
        // No tick ends inside the touching band.
        assert!(!(gamma >= g - 2.0 * dh && gamma <= g + 0.5) || !w.grounded || dov == 0, "tick {k} in the touching band: {gamma}");
        // Restored twins from the tick before the first penetrated tick and from the last supported one: every later
        // tick equal, the counters' increments included.
        for (t, from) in twins.iter_mut() {
            let c0 = t.w.walk_counts();
            t.run(1);
            let c1 = t.w.walk_counts();
            assert_eq!(t.w.state_hash(), sim.w.state_hash(), "restored at {from}, equal at {k}");
            assert_eq!((c1.overlaps - c0.overlaps, c1.blocked - c0.blocked), (dov, dbl), "restored at {from}: the increments at {k}");
        }
        if let Some((pen, last)) = wants && (k == pen - 1 || k == last) {
            twins.push((restored(&sim), k));
        }
    }
    eprintln!("{log:?}");
    let h = (held.unwrap() - feet0) as f64 / S as f64;
    let gamma = |k: i128| (k * step) as f64 / S as f64 - h;
    // Independently: the first tick whose γ exceeds g + 0.5 mm is the first penetrated one; the last whose γ is within
    // the probe's start (g + 1 mm + 2 r_g) the last supported.
    let want_pen = (1..=24).find(|&k| gamma(k) > g + 0.5).unwrap();
    let want_last = (1..=24).filter(|&k| gamma(k) <= g + 1.0 + 2.0 * r_g).max().unwrap();
    assert_eq!(first_penetrated, Some(want_pen), "the first penetrated tick: {log:?}");
    assert_eq!(last_supported, Some(want_last), "the last supported tick: {log:?}");
    assert_eq!(first_unsupported, Some(want_last + 1), "the first tick without a candidate: {log:?}");
    for (k, gm, grounded, owner, dov, dbl) in &log {
        if *k < want_pen {
            assert_eq!((*dov, *dbl), (0, 1), "tick {k} (γ {gm}): transport lag, walk_blocked alone");
        }
        if *k <= want_last {
            assert!(*grounded && *owner == Some(40), "tick {k}: supported by the deck");
        } else {
            assert!(!*grounded && owner.is_none(), "tick {k}: no support");
        }
    }
}
