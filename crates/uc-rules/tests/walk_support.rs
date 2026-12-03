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
    content_actor(ships, objects, player())
}
/// The same with another actor.
pub fn content_actor(ships: Vec<Vec<Section>>, objects: Vec<Object>, actor: Actor) -> Arc<Content> {
    let mut sections: Vec<Section> = ships.into_iter().flatten().collect();
    let hangar = Pack { frame: "hangar".into(), objects, apertures: vec![], poses: vec![], supports: vec![] };
    let mut hi = Interior::inert(Owner::Environment, 0);
    hi.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    hi.provenance = hi.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    sections.push(Section::new("hangar", Body::Environment(hangar)));
    sections.push(Section::new("hangar", Body::Interior(hi)));
    sections.push(Section::new("Player", Body::Actor(actor)));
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

fn cuboid(lo: [i32; 3], hi: [i32; 3]) -> Vec<Triangle> {
    let p = |x: usize, y: usize, z: usize| [if x == 0 { lo[0] } else { hi[0] }, if y == 0 { lo[1] } else { hi[1] }, if z == 0 { lo[2] } else { hi[2] }];
    [
        quad(p(0, 0, 0), p(0, 1, 0), p(1, 1, 0), p(1, 0, 0)),
        quad(p(0, 0, 1), p(1, 0, 1), p(1, 1, 1), p(0, 1, 1)),
        quad(p(0, 0, 0), p(1, 0, 0), p(1, 0, 1), p(0, 0, 1)),
        quad(p(0, 1, 0), p(0, 1, 1), p(1, 1, 1), p(1, 1, 0)),
        quad(p(0, 0, 0), p(0, 0, 1), p(0, 1, 1), p(0, 1, 0)),
        quad(p(1, 0, 0), p(1, 1, 0), p(1, 1, 1), p(1, 0, 1)),
    ]
    .concat()
}
/// A ship with its own grid (x, y ±5 m, z −1 … 4 m, −9.81 m/s² in its frame) over a deck of ±12 m: a walker inside the
/// box is in the ship's frame, one walking out past it relocates to the hangar's, still on the deck.
fn gridded(id: &str) -> Vec<Section> {
    let mut s = ship(
        id,
        vec![
            object("deck", level(0, [-12_000, -12_000], [12_000, 12_000])),
            Object { id: "grid".into(), layer: Layer::Grid, triangles: cuboid([-5_000, -5_000, -1_000], [5_000, 5_000, 4_000]), aperture: None, open_triangles: None },
        ],
    );
    if let Body::Interior(i) = &mut s[2].body {
        i.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
        i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    }
    s
}
fn walk(sim: &Sim<Coast>, facing: u32) -> Op {
    let w = uc_rules::command::Walk {
        pose_epoch: 1,
        move_ppm: [1_000_000, 0],
        facing,
        gait: 4,
        jump_seq: 0,
        crouch: 0,
        hold_ticks: 60,
        action: 0,
        action_ref: 0,
        action_end: 0,
        place_mm: [0; 3],
    };
    Op::Walk(sim.fence(WALKER), w)
}
fn ship_walker(sim: &mut Sim<Coast>, local_mm: [i64; 3]) {
    let frame = sim.e(40).ship.as_ref().unwrap().frame;
    let op = Op::Create(Create { id: Some(PersistId(WALKER)), kind: Kind::Walker, frame, content: 0, pos_mm: local_mm, vel_mm_s: [0; 3], orientation: [0; 4] });
    assert_eq!(sim.now(op), Code::Applied);
}

/// The frame-local walk is the frame's (finding r5-10): a walker in a ship's frame walking for 60 ticks across the deck
/// of a parent ship flying at 500 m/s and rolling at 5°/s — its ship-frame pose, velocity and walker part bit-identical
/// at every tick to the same walk on the stationary ship; and on a ship rolled 30° at rest, standing on its own deck under
/// its own grid's gravity (the sampled gravity the grid's, in the ship's frame).
#[test]
fn the_frame_local_walk_on_a_moving_rolling_ship() {
    let run = |vel: [i64; 3], angular: [i64; 3], q: [i32; 4]| -> Vec<(uc_rules::position::Exact, [i64; 3], uc_rules::registry::WalkerPart)> {
        let mut sim: Sim<Coast> = Sim::on(content(vec![gridded("ship")], vec![]));
        put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], q, vel, angular);
        ship_walker(&mut sim, [-4_000, 0, 0]);
        let mut out = Vec::new();
        for _ in 0..60 {
            let op = walk(&sim, 0);
            sim.step(&[op]);
            let e = sim.e(WALKER);
            assert!(matches!(sim.w.registry().frames[&e.frame].kind, uc_rules::registry::FrameKind::Ship { .. }), "in the ship's frame");
            out.push((e.pos, e.vel, e.walker.unwrap()));
        }
        out
    };
    let still = run([0; 3], [0; 3], [0; 4]);
    assert!(still.last().unwrap().2.grounded && still.last().unwrap().0[0] > 0, "walked across the deck: {:?}", still.last());
    // 500 m/s (3 · 10¹⁰ v-units) and 5°/s of roll (3 · 10⁸ w-units).
    assert_eq!(run([30_000_000_000, 0, 0], [300_000_000, 0, 0], [0; 4]), still, "bit-identical in the frame");
    // Rolled 30° at rest: grounded on its own deck, the frame's gravity its grid's.
    let mut sim: Sim<Coast> = Sim::on(content(vec![gridded("ship")], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], sim::raw([1.0, 0.0, 0.0], 30.0), [0; 3], [0; 3]);
    ship_walker(&mut sim, [0, 0, 0]);
    sim.run(30);
    let e = sim.e(WALKER).clone();
    assert!(e.walker.unwrap().grounded && e.walker.unwrap().support.is_some_and(|s| s.owner == 40), "standing on the rolled deck");
    assert_eq!(e.pos, [0; 3], "at rest in its frame");
    assert_eq!(sim.env(WALKER).gravity, [0, 0, -9_810_000], "the ship's grid's gravity, in its frame");
}

/// Stepping out of a ship yawing at 30°/s (§5.2): a walker walking out past the grid onto the deck relocates into the
/// hangar's frame with the deck point's velocity carried — `Ω × r` in it, `angular` zero, the support cleared, membership
/// incremented once; the next tick it is the deck's rider again.
#[test]
fn stepping_out_of_a_yawing_ship() {
    let mut sim: Sim<Coast> = Sim::on(content(vec![gridded("ship")], vec![]));
    let w = 1_800_000_000i64; // 30°/s
    put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], [0; 4], [0; 3], [0, 0, w]);
    ship_walker(&mut sim, [3_500, 0, 0]);
    sim.run(10);
    let ship_frame = sim.e(40).ship.as_ref().unwrap().frame;
    let mut crossed = None;
    for k in 0..120 {
        let before = sim.e(WALKER).clone();
        let op = walk(&sim, 0);
        sim.step(&[op]);
        let e = sim.e(WALKER).clone();
        if e.frame == HANGAR {
            crossed = Some((k, before, e));
            break;
        }
    }
    let (_, before, after) = crossed.expect("walked out of the grid");
    assert_eq!(before.frame, ship_frame);
    assert_eq!(after.membership, before.membership + 1, "one increment");
    assert_eq!(after.angular, [0; 3], "angular zero");
    let part = after.walker.unwrap();
    assert!(!part.grounded && part.support.is_none(), "support cleared");
    // Ω × r: the hangar velocity less the ship-frame velocity carried by the ship's rotation is the deck point's velocity
    // about the yaw axis, |ω| |r| along +Y-ish for a point on +X.
    let ship = sim.e(40).clone();
    let r = [(after.pos[0] - ship.pos[0]) as f64, (after.pos[1] - ship.pos[1]) as f64];
    let omega = w as f64 * std::f64::consts::PI / 180.0 / 6.0e7; // rad/s
    let spin = [-omega * r[1] / 60.0, omega * r[0] / 60.0]; // s-units per tick
    let local_v = ship.orientation.matrix().rotate(before.vel.map(i128::from)).map(|v| v as f64);
    for i in 0..2 {
        let got = after.vel[i] as f64 - local_v[i];
        assert!((got - spin[i]).abs() <= 0.02 * spin[0].hypot(spin[1]) + 70_000.0, "axis {i}: Ω × r {} against {got}", spin[i]);
    }
    assert!(spin[1].abs() > 1.0e8, "a real spin term: {spin:?}");
    sim.run(2);
    let e = sim.e(WALKER);
    assert!(e.frame == HANGAR && e.walker.unwrap().support.is_some_and(|s| s.owner == 40), "the deck's rider again: {:?}", e.walker);
}

/// A gridded ship whose deck has two hinged plates (apertures 0 and 1, 30-tick strokes): plate 0 a horizontal ramp
/// endpoint at rest (x 6–9 m) whose open endpoint stands vertical; plate 1 a horizontal plate (x −9 … −6 m) with no open
/// geometry (its aperture's change leaves its collision).
fn hinged() -> Vec<Section> {
    use uc_pack::interior::{ApertureRow, playable, role};
    let door = |origin: [i32; 3]| ApertureRow {
        role: role::DOOR,
        open_ticks: 30,
        close_ticks: 30,
        open_play_ticks: 30,
        close_play_ticks: 30,
        playable: playable::BOTH,
        initial_locked: false,
        origin_mm: origin,
    };
    let pack = Pack {
        frame: "hinged".into(),
        objects: vec![
            object("deck", level(0, [-5_000, -5_000], [5_000, 5_000])),
            Object { id: "grid".into(), layer: Layer::Grid, triangles: cuboid([-10_000, -5_000, -1_000], [10_000, 5_000, 4_000]), aperture: None, open_triangles: None },
            Object {
                id: "ramp".into(),
                layer: Layer::Deck,
                triangles: level(0, [6_000, -2_000], [9_000, 2_000]),
                aperture: Some(0),
                open_triangles: Some(quad([6_000, -2_000, 0], [6_000, 2_000, 0], [6_000, 2_000, 3_000], [6_000, -2_000, 3_000])),
            },
            Object { id: "plate".into(), layer: Layer::Deck, triangles: level(0, [-9_000, -2_000], [-6_000, 2_000]), aperture: Some(1), open_triangles: None },
        ],
        apertures: ["ramp", "plate"]
            .iter()
            .map(|id| uc_pack::Aperture { id: (*id).into(), initial_open: Some(false), open_tag: Some("Open".into()), close_tag: Some("Close".into()) })
            .collect(),
        poses: vec![],
        supports: vec![],
    };
    let mut i = Interior::inert(Owner::Vehicle, 2);
    i.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    i.apertures = vec![door([7_500, 0, 0]), door([-7_500, 0, 0])];
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    vec![
        Section::new("hinged", Body::Vehicle(pack)),
        Section::new("hinged", Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
        Section::new("hinged", Body::Interior(i)),
    ]
}

/// Endpoints (finding r6-2): a walker on a horizontal ramp endpoint that opens into a vertical one — on the tick its
/// collision switches the support is no longer valid (the airborne law: no support, a jump latched that tick does
/// nothing), checkpointed on that tick and restored, the next tick equal; a support on an object without open triangles
/// survives its aperture's change (grounded at every tick of its open and close strokes and after).
#[test]
fn support_endpoints() {
    let open = |sim: &Sim<Coast>, a: u32, action: uc_rules::command::DoorAction| Op::DoorOrder {
        ship: uc_rules::Incarnation { entity: PersistId(40), generation: u64::from(sim.e(40).generation) },
        actor: 1,
        aperture: a,
        action,
        access: 0,
    };
    // The ramp: grounded on its rest endpoint until the collision opens, then no support, no jump.
    let mut sim: Sim<Coast> = Sim::on(content(vec![hinged()], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], [0; 4], [0; 3], [0; 3]);
    ship_walker(&mut sim, [7_500, 1_000, 0]);
    sim.run(10);
    let s = sim.e(WALKER).walker.unwrap().support.expect("on the ramp");
    assert_eq!((s.object, s.endpoint), (2, 0));
    sim.step(&[open(&sim, 0, uc_rules::command::DoorAction::Open)]);
    let t0 = sim.tick;
    // Grounded on the rest endpoint through the stroke; the collision switches at t0 + 30.
    while sim.tick + 1 < t0 + 30 {
        sim.run(1);
        let s = sim.e(WALKER).walker.unwrap().support;
        assert_eq!(s.map(|s| (s.object, s.endpoint)), Some((2, 0)), "tick {}: on the rest endpoint before the switch", sim.tick);
    }
    // The switch tick, with a fresh jump latched on it: the support invalid, no jump.
    let mut jump = walk(&sim, 0);
    if let Op::Walk(_, w) = &mut jump {
        w.move_ppm = [0, 0];
        w.jump_seq = 1;
    }
    sim.step(&[jump]);
    let e = sim.e(WALKER).clone();
    let w = e.walker.unwrap();
    assert!(!w.grounded && w.support.is_none(), "the support invalid on the switch tick: {w:?}");
    assert!(e.vel[2] <= 0, "no jump on that tick: {:?}", e.vel);
    let mut twin = restored(&sim);
    sim.run(1);
    twin.run(1);
    assert_eq!(twin.w.state_hash(), sim.w.state_hash(), "restored on the switch tick, the next tick equal");
    // The plate without open geometry: its aperture opens and closes, the walker stays grounded on it throughout.
    let mut sim: Sim<Coast> = Sim::on(content(vec![hinged()], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], [0; 4], [0; 3], [0; 3]);
    ship_walker(&mut sim, [-7_500, 1_000, 0]);
    sim.run(10);
    sim.step(&[open(&sim, 1, uc_rules::command::DoorAction::Open)]);
    for k in 0..80 {
        if k == 40 {
            sim.step(&[open(&sim, 1, uc_rules::command::DoorAction::Close)]);
        } else {
            sim.run(1);
        }
        let w = sim.e(WALKER).walker.unwrap();
        assert!(w.grounded && w.support.is_some_and(|s| s.object == 3 && s.endpoint == 0), "tick {k}: the plate survives its aperture: {w:?}");
    }
}

/// The step-up on a moving deck (findings r19-4, r20-2): review r16's walker (radius 360 mm, leg gap 590 mm, a 7.2 m/s
/// sprint reached in one tick) 100 mm short of a 590 mm box on a deck, sprinting 120 mm into it while the deck is
/// parked, rising 60 mm and descending 60 mm during that tick (here a gridless ship's deck, the walker in the hangar's
/// frame: the transport the motor applies first is the same as a carriage's): the step-up commits in all three, the
/// walker on the box's top, and the three end at the same deck-local pose (feet `(20, 0, 590)` mm on the deck), support
/// and feet height; each checkpointed on that tick and restored, the next tick equal.
#[test]
fn the_step_up_on_a_moving_deck() {
    let mut r16 = player();
    for s in &mut r16.stances {
        s.ground_trace_spread_um = [125_000, 125_000];
    }
    r16.speeds_um_s[0][5] = 7_200_000;
    r16.inertia_ppm = 60_000_000;
    r16.inertia_accel_ppm = 60_000_000;
    let deck = || {
        ship(
            "deck",
            vec![
                object("deck", level(0, [-10_000, -10_000], [10_000, 10_000])),
                Object { id: "box".into(), layer: Layer::Deck, triangles: cuboid([0, -1_000, 0], [2_000, 1_000, 590]), aperture: None, open_triangles: None },
            ],
        )
    };
    let mut ends = Vec::new();
    for vz in [0i64, 216_000_000, -216_000_000] {
        let mut sim: Sim<Coast> = Sim::on(content_actor(vec![deck()], vec![], r16.clone()));
        put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], [0; 4], [0; 3], [0; 3]);
        walker(&mut sim, [-100 * S, 0, 100_000 * S + S / 2], [0; 3]);
        sim.run(5);
        assert_eq!(sim.e(WALKER).walker.unwrap().support.map(|s| s.object), Some(0), "on the deck");
        sim.edit(|d| d.entities.get_mut(&PersistId(40)).unwrap().vel = [0, 0, vz]);
        let mut sprint = walk(&sim, 0);
        if let Op::Walk(_, w) = &mut sprint {
            w.gait = 5;
        }
        sim.step(&[sprint]);
        let w = sim.e(WALKER).walker.unwrap();
        let s = w.support.unwrap_or_else(|| panic!("deck moving {vz}: grounded"));
        assert_eq!((s.owner, s.object), (40, 1), "deck moving {vz}: on the box's top");
        let at = local(&sim, 40, sim.e(WALKER).pos);
        ends.push(at);
        let mut twin = restored(&sim);
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash(), "deck moving {vz}: restored, the next tick equal");
    }
    assert_eq!(ends[0][2], 590 * S, "on the tread");
    assert!((ends[0][0] - 20 * S).abs() <= S, "x 20 mm: {:?}", ends[0]);
    for e in &ends[1..] {
        assert!((0..3).all(|i| (e[i] - ends[0][i]).abs() <= 1), "the same deck-local end pose: {ends:?}");
    }
}

/// A gridless ship of `objects` with one pilot `Seat` pose whose exit end is `exit_mm` (its frame), facing +X.
fn seated(id: &str, objects: Vec<Object>, exit_mm: [i32; 3]) -> Vec<Section> {
    let pose = uc_pack::Pose {
        id: format!("child/1:{id}_Seat_Pilot/pos"),
        kind: uc_pack::PoseKind::Seat,
        initial: uc_pack::Transform { origin: [0, 0, 500], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] },
        motion: None,
        dimensions_mm: None,
    };
    let pack = Pack { frame: id.into(), objects, apertures: vec![], poses: vec![pose], supports: vec![] };
    let mut i = Interior::inert(Owner::Vehicle, 0);
    i.seats = vec![uc_pack::interior::Seat {
        pose: 0,
        enter_ticks: 1,
        retract_ticks: 0,
        select_ticks: 1,
        deselect_ticks: 1,
        deploy_ticks: 0,
        exit_ticks: 1,
        exit_position_um: exit_mm.map(|v| v * 1000),
        exit_rotation: [0, 0, 0, 1 << 30],
    }];
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    vec![
        Section::new(id, Body::Vehicle(pack)),
        Section::new(id, Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
        Section::new(id, Body::Interior(i)),
    ]
}

/// Review r2 of PR #107, finding 2: the exit's floor is chosen with the motor's transport test — under the exit end a
/// deck 5 mm up that moved `v` along X over the last tick, above a parked deck at the exit end's height, in both orders of
/// their ids: at `v` = 600,000,000 s-units (`V_sup`) the moving deck is the floor, at 600,000,001 it is skipped and the
/// parked deck below is (never left airborne).
#[test]
fn the_exit_skips_a_floor_moving_beyond_v_sup() {
    let plate = |id: &str| ship(id, vec![object("deck", level(0, [-40_000, -40_000], [40_000, 40_000]))]);
    for (fast, parked) in [(41u64, 42u64), (42, 41)] {
        for (v, fast_wins) in [(600_000_000i64, true), (600_000_001, false)] {
            let seat = seated("seat", vec![object("stub", level(0, [50_000, 50_000], [51_000, 51_000]))], [0, 0, 0]);
            let mut sim: Sim<Coast> = Sim::on(content(vec![seat, plate("a"), plate("b")], vec![]));
            put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [0; 3], [0; 3]);
            put_ship(&mut sim, fast, 1, [0, 0, 10_005 * S], [0; 4], [v, 0, 0], [0; 3]);
            put_ship(&mut sim, parked, 2, [0, 0, 10_000 * S], [0; 4], [0; 3], [0; 3]);
            sim.run(1); // a tick of motion the session holds
            let exit = sim.w.seat_exit(PersistId(40), 0, 0, sim.tick + 1).expect("the exit");
            let s = exit.support.unwrap_or_else(|| panic!("v {v}, fast {fast}: grounded on a floor"));
            let want = if fast_wins { fast } else { parked };
            assert_eq!(s.owner, want, "v {v}, fast {fast}, parked {parked}");
            assert_eq!(s.support_vel, if fast_wins { [v, 0, 0] } else { [0; 3] });
        }
    }
}

/// Astra r3 of PR #107, finding 1 (replacing review r2's previous-tick transport, which only the tick's pose cache held):
/// the exit's `support_vel` is the floor point's velocity from checkpointed state, so an exit queried and committed on a
/// world restored **just before** it equals the uninterrupted one — the exit, the checkpoint after it and every later
/// tick. On a deck yawing at 30°/s the exit at 5 m from the pivot records the deck point's velocity, which is the exit
/// velocity within the feet's rounding (the walker starts at rest relative to the deck), not zero; grounded on the deck after.
#[test]
fn the_exit_survives_a_restore_just_before_it() {
    let deck = seated(
        "spin",
        vec![object("deck", level(0, [-10_000, -10_000], [10_000, 10_000]))],
        [5_000, 0, 0],
    );
    let mut sim: Sim<Coast> = Sim::on(content(vec![deck], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [0; 3], [0, 0, 1_800_000_000]);
    sim.run(4);
    let mut twin = restored(&sim);
    let exit = sim.w.seat_exit(PersistId(40), 0, 0, sim.tick + 1).expect("the exit");
    assert_eq!(
        twin.w.seat_exit(PersistId(40), 0, 0, twin.tick + 1),
        Ok(exit),
        "restored just before the exit"
    );
    let s = exit.support.expect("on the spinning deck");
    assert_eq!((exit.frame, s.owner), (HANGAR, 40));
    // The deck point under the rounded feet, within the rounding (under 0.87 mm) of the exit end: ω × Δ ≤ 30,000 s-units.
    assert!(
        (0..3).all(|i| (s.support_vel[i] - exit.vel[i]).abs() <= 30_000),
        "the deck point's velocity: {:?} against {:?}",
        s.support_vel,
        exit.vel
    );
    assert!(exit.vel.iter().any(|v| v.abs() > 1_000_000), "a moving deck point: {:?}", exit.vel);
    for w in [&mut sim, &mut twin] {
        w.tick += 1;
        let (code, applied) = w.w.exit_seat(PersistId(WALKER), PersistId(40), 0, 0, w.tick);
        assert_eq!((code, applied), (Code::Applied, Ok(exit)));
        w.w.advance(uc_protocol::Tick(w.tick));
    }
    assert_eq!(twin.w.encode(), sim.w.encode(), "the checkpoint after the exit");
    for _ in 0..30 {
        sim.run(1);
        twin.run(1);
        let w = sim.e(WALKER).walker.unwrap();
        assert!(w.grounded && w.support.is_some_and(|x| x.owner == 40), "on the deck: {w:?}");
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Review of PR #107 (Kimi, finding 3): a reacquisition after a relocation (`reacquire` set, the support cleared) probes
/// the grounded span, down to `f₁_z − g` (§4.6), not the airborne one: a walker held 20 mm above the hangar floor with
/// the flag set — the state a relocation of a grounded walker leaves, put there through a restore — reacquires the floor
/// below its feet on the next tick, its feet on it, the flag consumed; without the flag it is airborne and falls. The
/// state after the reacquisition checkpointed and restored, the next ticks equal.
#[test]
fn a_reacquisition_reaches_a_floor_below_the_feet() {
    let floor = object("floor", level(0, [-10_000, -10_000], [10_000, 10_000]));
    let start = |reacquire: bool| -> Sim<Coast> {
        let mut sim: Sim<Coast> = Sim::on(content(vec![], vec![floor.clone()]));
        walker(&mut sim, [0, 0, 20 * S], [0; 3]);
        sim.edit(|d| d.entities.get_mut(&PersistId(WALKER)).unwrap().walker.as_mut().unwrap().reacquire = reacquire);
        sim.run(1);
        sim
    };
    let mut sim = start(true);
    let e = sim.e(WALKER).clone();
    let w = e.walker.unwrap();
    assert!(w.grounded && w.support.is_some_and(|s| s.owner == u64::from(HANGAR)), "reacquired: {w:?}");
    assert_eq!(e.pos[2], 0, "the feet on the floor");
    assert!(!w.reacquire, "the flag consumed");
    let fallen = start(false);
    let f = fallen.e(WALKER);
    assert!(!f.walker.unwrap().grounded && f.pos[2] > 0 && f.pos[2] < 20 * S, "without the flag it falls: {:?}", f.pos);
    let mut twin = restored(&sim);
    for _ in 0..30 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
        assert!(sim.e(WALKER).walker.unwrap().grounded);
    }
}

/// Review of PR #107 (Kimi, finding 5): an obstruction met going down under the airborne law is crossed by the feet at
/// the reported hit pose, not at the start. A walker held 10 mm above the plane of a 45° slope (walkable) with
/// `reacquire` set reacquires the floor 500 mm below (the probe, 125 mm across, never reaches the slope, which begins
/// 150 mm off its axis); the adjustment down is stopped by the slope's face against the capsule's lower sphere, the feet
/// then about 441 mm below the slope's plane — crossed (`h₀ = 10` mm, `h₁ ≈ −441` mm) — so the slope is the support at
/// the backed-off feet, `walk_blocked` not counted. Before, `h₁` was taken at the starting feet and the walker was held
/// on the floor. Restored on that tick, the next ticks equal.
#[test]
fn an_obstruction_crossed_at_the_hit_pose_is_the_support() {
    let d = stand();
    let (r, g) = (d.r_mm, d.g as f64 / S as f64);
    let quad_z = |x0: i32, x1: i32| quad([x0, -1_000, x0 - 10], [x1, -1_000, x1 - 10], [x1, 1_000, x1 - 10], [x0, 1_000, x0 - 10]);
    let objects = vec![object("floor", level(-500, [-10_000, -10_000], [10_000, 10_000])), object("slope", quad_z(150, 900))];
    assert!(d.r_g_mm < 150.0 && r * std::f64::consts::FRAC_1_SQRT_2 > 150.0, "the probe misses the slope, the capsule meets its face");
    let mut sim: Sim<Coast> = Sim::on(content(vec![], objects));
    walker(&mut sim, [0, 0, 0], [0; 3]);
    sim.edit(|d| d.entities.get_mut(&PersistId(WALKER)).unwrap().walker.as_mut().unwrap().reacquire = true);
    let blocked = sim.w.walk_counts().blocked;
    sim.run(1);
    let e = sim.e(WALKER).clone();
    let w = e.walker.unwrap();
    assert!(w.grounded && w.support.is_some_and(|s| s.owner == u64::from(HANGAR) && s.object == 1), "on the slope: {w:?}");
    let hit = -10.0 + r * std::f64::consts::SQRT_2 - g - r; // the feet when the lower sphere meets the plane
    let z = e.pos[2] as f64 / S as f64;
    assert!(z > hit && z < hit + 2.0, "the backed-off feet {z} mm above the hit {hit} mm");
    assert_eq!(sim.w.walk_counts().blocked, blocked, "not held");
    let mut twin = restored(&sim);
    for _ in 0..10 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// A gridless ship with a ledge (z = 0, x ≤ 0, y −500 … 100 mm; the walker starts 200 mm from its end), a lower deck (z = −400 mm) and a lift whose carriage is a
/// plate at z = 400 mm (x −15 … 1 m, its near edge at y = 200 mm), moving 14 m along `axis` (0: along its own edge; 1:
/// away from the walker).
fn carriage_ship(axis: usize) -> Vec<Section> {
    use uc_pack::interior::{Lift, Stop};
    let mut s = ship(
        "lifted",
        vec![
            object("ledge", level(0, [-3_000, -500], [0, 100])),
            object("lower", level(-400, [-3_000, -3_000], [3_000, 3_000])),
            object("plate", level(400, [-15_000, 200], [1_000, 1_200])),
        ],
    );
    let mut far = [0; 3];
    far[axis] = 14_000;
    if let Body::Interior(i) = &mut s[2].body {
        i.lifts = vec![Lift {
            entity: "lift".into(),
            max_speed_um_s: 3_500_000,
            easing_distance_um: 5_100_000,
            open_wait_ticks: 240,
            queue_wait_ticks: 120,
            idling_ticks: 600,
            carriage: vec![2],
            carriage_lo_mm: [-15_000, 200, 400],
            carriage_hi_mm: [1_000, 1_200, 400],
            gates: vec![],
            stops: vec![Stop { position_mm: [0; 3], landing_doors: vec![] }, Stop { position_mm: far, landing_doors: vec![] }],
            gateways: vec![],
            rest: 0,
            sources: vec![],
        }];
        i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    }
    s
}

/// WP-F8 §10 "a transient face is never a support" (findings r28-2, r29-3, r30-3; review of PR #107, Kimi finding 4):
/// the Player stepping off a ledge toward a deck 400 mm below, its probe selecting the deck, the adjustment down stopped
/// by a moving carriage plate in its leg gap whose near edge is 200 mm off its axis (the feet about 251 mm below the
/// ledge). **Translating along its own edge**, the plate's start and end caps stop the descent at the same point and
/// time: the support is chosen among the physical triangles within `r + 2δ_h` at the reported hit pose, so the plate (its
/// end cap) is recorded, `walk_blocked` not counted. **Receding** from the walker, only the start cap stops it: the walker
/// is held there, the deck recorded, `walk_blocked` counted. Each restored on that tick, the next ticks equal.
#[test]
fn a_carriage_plate_stopping_a_step_down() {
    for (axis, plate_wins) in [(0, true), (1, false)] {
        let mut sim: Sim<Coast> = Sim::on(content(vec![carriage_ship(axis)], vec![]));
        put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [0; 3], [0; 3]);
        let generation = u64::from(sim.e(40).generation);
        let call = Op::LiftCall { ship: uc_rules::Incarnation { entity: PersistId(40), generation }, actor: 1, lift: 0, stop: 1, close: false, source: 0 };
        assert_eq!(sim.step(&[call]), vec![Code::Applied]);
        let offset = |sim: &Sim<Coast>| sim.w.interior_views(sim.tick).0.first().map_or(0, |v| v.offset);
        for _ in 0..600 {
            if offset(&sim) != 0 {
                break;
            }
            sim.run(1);
        }
        assert!(offset(&sim) != 0, "the carriage moving");
        walker(&mut sim, [-200 * S, 0, 10_000 * S], [0; 3]);
        sim.run(2);
        assert!(sim.e(WALKER).walker.unwrap().support.is_some_and(|s| s.object == 0), "on the ledge: {:?}", sim.e(WALKER).walker);
        let mut stepped = false;
        for _ in 0..10 {
            let blocked = sim.w.walk_counts().blocked;
            let op = walk(&sim, 0);
            sim.step(&[op]);
            let e = sim.e(WALKER).clone();
            if e.pos[2] == 10_000 * S {
                continue;
            }
            stepped = true;
            let w = e.walker.unwrap();
            let z = (e.pos[2] - 10_000 * S) as f64 / S as f64;
            // About −251 mm with the edge 200 mm off the axis; a receding edge a little farther when met.
            assert!((-260.0..-249.0).contains(&z), "axis {axis}: the feet {z} mm, stopped by the plate's edge");
            let s = w.support.expect("grounded");
            assert_eq!(s.object, if plate_wins { 2 } else { 1 }, "axis {axis}: the support");
            assert_eq!(sim.w.walk_counts().blocked > blocked, !plate_wins, "axis {axis}: held only by a transient face");
            let mut twin = restored(&sim);
            for _ in 0..5 {
                sim.run(1);
                twin.run(1);
                assert_eq!(twin.w.state_hash(), sim.w.state_hash());
            }
            break;
        }
        assert!(stepped, "axis {axis}: stepped off the ledge");
    }
}

/// Astra r3 of PR #107, finding 5: the exit's floor is tested at the feet it gives, the point its support is recorded at.
/// A ship moving along +Y and yawing at 30°/s with a deck sloping 30° up toward its pivot: the deck point under the exit's
/// feet (4 m out) moves 30 mm × ω faster than `V_sup`, while the probe touches the slope 62.5 mm uphill, where it moves
/// slower: the deck is no support at the feet, and the stationary hangar floor 100 mm below is the floor (grounded,
/// `support_vel` zero). Before, the deck passed at the contact and failed at the feet, leaving the walker airborne at the
/// deck's height. 100 mm inside the radius instead, the deck is the floor. Restored just before the query, the same exit.
#[test]
fn the_exit_tests_its_floor_at_the_feet() {
    let w = 1_800_000_000i64; // 30°/s
    let omega = 30f64.to_radians() / 60.0; // rad a tick
    let x = 4_000i32;
    for (margin, on_deck) in [(30.0, false), (-100.0, true)] {
        let v = (6.0e8 + omega * (margin - f64::from(x)) * S as f64).round() as i64; // v + ω x = V_sup + ω · margin
        let t = 30f64.to_radians().tan();
        let z = |xx: i32| (-(f64::from(xx - x)) * t).round() as i32;
        let slope = quad(
            [x - 2_000, -2_000, z(x - 2_000)],
            [x + 2_000, -2_000, z(x + 2_000)],
            [x + 2_000, 2_000, z(x + 2_000)],
            [x - 2_000, 2_000, z(x - 2_000)],
        );
        let deck = seated("spin", vec![object("slope", slope)], [x, 0, 0]);
        let floor = object("floor", level(9_900, [-30_000, -30_000], [30_000, 30_000]));
        let mut sim: Sim<Coast> = Sim::on(content(vec![deck], vec![floor]));
        put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [0, v, 0], [0, 0, w]);
        let exit = sim.w.seat_exit(PersistId(40), 0, 0, sim.tick + 1).expect("the exit");
        let s = exit.support.unwrap_or_else(|| panic!("grounded: {exit:?}"));
        if on_deck {
            assert_eq!(s.owner, 40, "slower than V_sup at the feet: the deck");
            assert!(s.support_vel.iter().all(|c| c.abs() <= 600_000_000));
        } else {
            assert_eq!(
                (s.section_kind, s.owner, s.support_vel),
                (2, u64::from(HANGAR), [0; 3]),
                "the hangar floor"
            );
            assert_eq!(exit.feet_mm[2], 9_900);
        }
        assert_eq!(restored(&sim).w.seat_exit(PersistId(40), 0, 0, sim.tick + 1), Ok(exit));
    }
}

/// Astra r3 of PR #107, finding 2 (§4.5 step 4, finding r28-1's regression): Phase A's velocity starts as `vel − v_sup`
/// and leaves as `u + v_T`, `v_T` the transport achieved. A walker riding a deck at 60 mm a tick toward a hangar wall
/// (its lower edge above the deck, so the deck passes under it) jumps on the tick the wall stops the carry after about
/// 39 mm: its horizontal velocity is the 39 mm achieved — exactly its displacement that tick — not the deck's 60 mm.
/// Restored after the tick, the next ticks equal.
#[test]
fn a_takeoff_beside_a_wall_keeps_the_achieved_transport() {
    let v = 60 * S as i64; // 60 mm a tick along +X
    let r = stand().r_mm as i128;
    let deck = ship("deck", vec![object("deck", level(0, [-30_000, -2_000], [30_000, 2_000]))]);
    // Where the walker's feet stand at the start of the jump tick, from a run without the wall.
    let run = |objects: Vec<Object>| -> Sim<Coast> {
        let mut sim: Sim<Coast> = Sim::on(content(vec![deck.clone()], objects));
        put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [v, 0, 0], [0; 3]);
        walker(&mut sim, [0, 0, 10_000 * S], [v, 0, 0]);
        sim.run(10);
        sim
    };
    let x0 = run(vec![]).e(WALKER).pos[0];
    let wall_x = ((x0 / S + r + 39) as i32, 0);
    let wall = object("wall", quad([wall_x.0, -3_000, 10_050], [wall_x.0, 3_000, 10_050], [wall_x.0, 3_000, 12_500], [wall_x.0, -3_000, 12_500]));
    let mut sim = run(vec![wall]);
    assert_eq!(sim.e(WALKER).pos[0], x0, "the wall not yet met");
    assert!(sim.e(WALKER).walker.unwrap().grounded, "riding the deck");
    let mut w = match walk(&sim, 0) {
        Op::Walk(f, w) => (f, w),
        _ => unreachable!(),
    };
    w.1.move_ppm = [0, 0];
    w.1.jump_seq = 1;
    let before = sim.e(WALKER).pos;
    sim.step(&[Op::Walk(w.0, w.1)]);
    let e = sim.e(WALKER).clone();
    let moved = e.pos[0] - before[0];
    assert!(!e.walker.unwrap().grounded && e.vel[2] > 0, "took off: {e:?}");
    assert!(moved > 37 * S && moved < 40 * S, "the carry stopped after about 39 mm: {} mm", moved as f64 / S as f64);
    assert_eq!(i128::from(e.vel[0]), moved, "the achieved transport, not the deck's {v}");
    let mut twin = restored(&sim);
    for _ in 0..20 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r3 of PR #107, finding 3: one exact normal for walkability, the tread and restore. A sliver whose edges are
/// `(N, N − 1, 1)` and `(N + 1, N, 1)` mm, `N = 67,108,861` (within ±2²⁵ mm once centred), has the exact normal
/// `(−1, 1, 1)`, 54.74° from vertical, beyond the Player's 50°; a binary64 cross product of its lattice-unit edges tilts it
/// to about 46°. A walker falling onto it is never grounded on it (it slides off and lands on the floor below), and every tick's
/// checkpoint restores — before, the motor stood it on the sliver and restore refused that support.
#[test]
fn a_sliver_steeper_than_the_climb_angle_is_never_a_support() {
    let n = 67_108_861i32;
    let t0 = [-n / 2, -n / 2, 0];
    let sliver = vec![[t0, [t0[0] + n, t0[1] + n - 1, 1], [t0[0] + n + 1, t0[1] + n, 1]]];
    let nn = uc_rules::walk::geom::triangle_normal(&sliver[0]).expect("a normal");
    let k = 1.0 / 3f64.sqrt();
    assert!(nn.iter().zip([-k, k, k]).all(|(a, b)| (a.abs() - b.abs()).abs() < 1e-12), "{nn:?}");
    // The binary64 lattice-unit cross product this replaces.
    let e = |a: [i32; 3], b: [i32; 3]| std::array::from_fn::<f64, 3, _>(|i| (f64::from(b[i]) - f64::from(a[i])) * S as f64);
    let c = uc_rules::walk::geom::cross(e(sliver[0][0], sliver[0][1]), e(sliver[0][0], sliver[0][2]));
    let tilt = (c[2].abs() / uc_rules::walk::geom::len(c)).acos().to_degrees();
    assert!(tilt < 50.0, "the lattice-unit cross product's {tilt}° would pass");
    let objects = vec![object("sliver", sliver), object("floor", level(-1_000, [-5_000, -5_000], [5_000, 5_000]))];
    let mut sim: Sim<Coast> = Sim::on(content(vec![], objects));
    walker(&mut sim, [0, 0, 100 * S], [0; 3]);
    for t in 0..300 {
        sim.run(1);
        let w = sim.e(WALKER).walker.unwrap();
        assert!(w.support.is_none_or(|s| s.object == 1), "tick {t}: never on the sliver: {w:?}");
        restored(&sim);
    }
    assert!(sim.e(WALKER).walker.unwrap().support.is_some_and(|s| s.object == 1), "slid off it onto the floor: {:?}", sim.e(WALKER).walker);
}

/// A gridded ship like [`gridded`], its deck ±`deck` m and its grid ±`grid` m in X and Y (z −1 … 4 m).
fn gridded_sized(id: &str, deck: i32, grid: i32, extra: Vec<Object>) -> Vec<Section> {
    let mut objects = vec![
        object("deck", level(0, [-deck, -deck], [deck, deck])),
        Object { id: "grid".into(), layer: Layer::Grid, triangles: cuboid([-grid, -grid, -1_000], [grid, grid, 4_000]), aperture: None, open_triangles: None },
    ];
    objects.extend(extra);
    let mut s = ship(id, objects);
    if let Body::Interior(i) = &mut s[2].body {
        i.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
        i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    }
    s
}
fn ship_in(sim: &mut Sim<Coast>, id: u64, content: u32, frame: u32, pos_mm: [i64; 3]) {
    let op = Op::Create(Create { id: Some(PersistId(id)), kind: Kind::Ship, frame, content, pos_mm, vel_mm_s: [0; 3], orientation: [0; 4] });
    assert_eq!(sim.now(op), Code::Applied);
}

/// Astra r3 of PR #107, finding 8 (§5.2): entry is checked for a walker already in a ship's frame when no exit is due —
/// one walking across a carrier's deck into the grid of a shuttle parked in the carrier's frame enters the shuttle's frame
/// (before, a walker in a ship frame never entered one). And entry takes the first containing ship only: of two
/// overlapping ships in the hangar, the first (by id) refusing the relocation for clearance (a wall through the walker
/// in its frame) leaves the walker in the hangar, to retry next tick — never handed to the second.
#[test]
fn entry_from_a_ship_frame_and_the_first_containing_ship() {
    let mut sim: Sim<Coast> = Sim::on(content(vec![gridded_sized("carrier", 30_000, 20_000, vec![]), gridded_sized("shuttle", 6_000, 5_000, vec![])], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], [0; 4], [0; 3], [0; 3]);
    let carrier = sim.e(40).ship.as_ref().unwrap().frame;
    ship_in(&mut sim, 41, 1, carrier, [12_000, 0, 0]);
    let shuttle = sim.e(41).ship.as_ref().unwrap().frame;
    let op = Op::Create(Create { id: Some(PersistId(WALKER)), kind: Kind::Walker, frame: carrier, content: 0, pos_mm: [3_000, 0, 0], vel_mm_s: [0; 3], orientation: [0; 4] });
    assert_eq!(sim.now(op), Code::Applied);
    sim.run(5);
    let mut entered = None;
    for k in 0..240 {
        let op = walk(&sim, 0);
        sim.step(&[op]);
        if sim.e(WALKER).frame == shuttle {
            entered = Some(k);
            break;
        }
        assert_eq!(sim.e(WALKER).frame, carrier, "tick {k}");
    }
    assert!(entered.is_some(), "walked into the shuttle's frame");
    let mut twin = restored(&sim);
    for _ in 0..10 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }

    // Two overlapping ships, both containing the walker standing in the hangar; the first's frame has a wall through it.
    let wall = Object { id: "wall".into(), layer: Layer::Deck, triangles: quad([0, -2_000, 0], [0, 2_000, 0], [0, 2_000, 3_000], [0, -2_000, 3_000]), aperture: None, open_triangles: None };
    let floor = object("floor", level(0, [-30_000, -30_000], [30_000, 30_000]));
    let mut sim: Sim<Coast> = Sim::on(content(vec![gridded_sized("walled", 6_000, 5_000, vec![wall]), gridded_sized("clear", 6_000, 5_000, vec![])], vec![floor]));
    walker(&mut sim, [0, 0, 0], [0; 3]);
    sim.run(3);
    put_ship(&mut sim, 41, 0, [0, 0, 0], [0; 4], [0; 3], [0; 3]);
    put_ship(&mut sim, 42, 1, [0, 0, 0], [0; 4], [0; 3], [0; 3]);
    for k in 0..5 {
        sim.run(1);
        assert_eq!(sim.e(WALKER).frame, HANGAR, "tick {k}: the first containing ship refused; never the second");
    }
}

/// Astra r3 of PR #107, finding 4 (§5.2): a ship far beyond any walker's reach — a gridded ship at `−i64::MAX` mm on X —
/// is passed over by entry in the walker's frame before its link is used; the parity ray's bounds stay in range whatever
/// the coordinate. The walker stays in the hangar, its states restorable.
#[test]
fn entry_passes_over_a_ship_out_of_reach() {
    let floor = object("floor", level(0, [-30_000, -30_000], [30_000, 30_000]));
    let mut sim: Sim<Coast> = Sim::on(content(vec![gridded("far")], vec![floor]));
    walker(&mut sim, [0, 0, 0], [0; 3]);
    put_ship(&mut sim, 40, 0, [-(i128::from(i64::MAX)) * S, 0, 0], [0; 4], [0; 3], [0; 3]);
    for _ in 0..5 {
        sim.run(1);
        assert_eq!(sim.e(WALKER).frame, HANGAR);
    }
    restored(&sim);
}

/// Astra r3 of PR #107, finding 9 (§4.3): the grounded inertia law takes the full relative velocity. A walker grounded
/// on a deck moving at −10 m/s with its own velocity +100 m/s (its relative velocity +110 m/s, beyond the ±100 m/s an
/// absolute velocity holds) and zero input brakes at the actor's rate from +110 m/s: at 50/s it publishes +8.33 m/s
/// (`110 − 110 · 50/60 − 10`), not the +6.67 m/s a relative velocity clipped to 100 m/s gave. Restored after, equal.
#[test]
fn the_inertia_law_takes_the_full_relative_velocity() {
    let deck = ship("deck", vec![object("deck", level(0, [-200_000, -2_000], [200_000, 2_000]))]);
    let mut sim: Sim<Coast> = Sim::on(content(vec![deck], vec![]));
    put_ship(&mut sim, 40, 0, [0, 0, 10_000 * S], [0; 4], [-600_000_000, 0, 0], [0; 3]);
    walker(&mut sim, [0, 0, 10_000 * S], [-600_000_000, 0, 0]);
    sim.run(3);
    let w = sim.e(WALKER).walker.unwrap();
    assert!(w.grounded && w.support.is_some_and(|s| s.support_vel == [-600_000_000, 0, 0]), "riding the deck: {w:?}");
    sim.edit(|d| d.entities.get_mut(&PersistId(WALKER)).unwrap().vel = [6_000_000_000, 0, 0]);
    sim.run(1);
    let k = i128::from(player().inertia_ppm);
    let u = 6_600_000_000i128;
    let step = -((u * k + 30_000_000) / 60_000_000); // half away from zero, toward zero input
    let want = (u + step - 600_000_000) as i64;
    let e = sim.e(WALKER).clone();
    assert!(e.walker.unwrap().grounded, "still on the deck");
    assert_eq!(e.vel[0], want, "braked from the full +110 m/s");
    let mut twin = restored(&sim);
    for _ in 0..10 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r3 of PR #107, finding 10 (§4.5 clause (i)): the opposing-pair rule pairs touching faces across the whole
/// contact set, in the sweep as in the solver. Review r12's corridor (a 360.4 mm capsule between walls 720 mm apart, each
/// in the lower touching band) with one wall a parked gridless ship's and the other the hangar's, in both assignments,
/// walking along it with a slight sideways demand each way: the travel along the corridor kept in full, the walker never
/// carried across by more than `ε` = 3 s-units. Restored mid-walk, equal.
#[test]
fn a_corridor_of_a_ship_wall_and_a_hangar_wall() {
    let wall = |id: &str, y: i32| object(id, quad([-20_000, y, 0], [20_000, y, 0], [20_000, y, 6_000], [-20_000, y, 6_000]));
    for ship_side in [-360, 360] {
        for side in [5_000, -5_000] {
            let mut actor = player();
            actor.stances[0].size_um[0] = 360_400;
            let floor = object("floor", level(0, [-30_000, -30_000], [30_000, 30_000]));
            let ships = vec![ship("wall", vec![wall("ship", ship_side)])];
            let mut sim: Sim<Coast> = Sim::on(content_actor(ships, vec![floor, wall("hangar", -ship_side)], actor));
            put_ship(&mut sim, 40, 0, [0; 3], [0; 4], [0; 3], [0; 3]);
            walker(&mut sim, [-3_000 * S, 0, 0], [0; 3]);
            sim.run(3);
            let (x0, y0) = (sim.e(WALKER).pos[0], sim.e(WALKER).pos[1]);
            let mut twin = None;
            for k in 0..60 {
                let mut op = walk(&sim, 0);
                if let Op::Walk(_, w) = &mut op {
                    w.move_ppm = [1_000_000, side];
                }
                sim.step(&[op]);
                if let Some(t) = twin.as_mut() {
                    let t: &mut Sim<Coast> = t;
                    t.step(&[op]);
                    assert_eq!(t.w.state_hash(), sim.w.state_hash());
                }
                if k == 30 {
                    twin = Some(restored(&sim));
                }
                let y = sim.e(WALKER).pos[1];
                assert!((y - y0).abs() <= 3, "ship wall at {ship_side}, side {side}: moved {} s-units across", y - y0);
            }
            let travelled = (sim.e(WALKER).pos[0] - x0) as f64 / S as f64;
            assert!(travelled > 3_000.0, "ship wall at {ship_side}, side {side}: travelled {travelled} mm along the corridor");
        }
    }
}

/// A gridless ship whose deck (z = 0) carries a lift moving 14 m along −X, its carriage review r16's 590 mm box (x 0 … 2 m,
/// y ±1 m).
fn box_carriage_ship() -> Vec<Section> {
    use uc_pack::interior::{Lift, Stop};
    let objects = vec![
        object("deck", level(0, [-20_000, -20_000], [20_000, 20_000])),
        Object { id: "box".into(), layer: Layer::Deck, triangles: cuboid([0, -1_000, 0], [2_000, 1_000, 590]), aperture: None, open_triangles: None },
    ];
    let mut s = ship("lifted", objects);
    if let Body::Interior(i) = &mut s[2].body {
        i.lifts = vec![Lift {
            entity: "lift".into(),
            max_speed_um_s: 3_500_000,
            easing_distance_um: 5_100_000,
            open_wait_ticks: 240,
            queue_wait_ticks: 120,
            idling_ticks: 600,
            carriage: vec![1],
            carriage_lo_mm: [0, -1_000, 0],
            carriage_hi_mm: [2_000, 1_000, 590],
            gates: vec![],
            stops: vec![Stop { position_mm: [0; 3], landing_doors: vec![] }, Stop { position_mm: [-14_000, 0, 0], landing_doors: vec![] }],
            gateways: vec![],
            rest: 0,
            sources: vec![],
        }];
        i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
    }
    s
}

/// Astra r3 of PR #107, finding 12 (§4.3 "When"): the step-up is tried only at a hit on a member at rest relative to the
/// support. Review r16's walker 100 mm short of a 590 mm box, sprinting 120 mm into it (as in the moving-deck fixture),
/// the box a lift's carriage on the deck the walker stands on: parked, the step-up commits (on the box's top, 20 mm past
/// its face); on the lift's first rising tick (its end cap, met first, a fraction of a millimetre higher and moving
/// relative to the deck) no step-up runs — the walker
/// stops at the edge, short of the face (the ground step may then take the top it reaches). x relative to the face at the
/// tick's end. Each restored after, the next tick equal.
#[test]
fn a_step_up_only_onto_a_tread_at_rest_relative_to_the_support() {
    let mut r16 = player();
    for s in &mut r16.stances {
        s.ground_trace_spread_um = [125_000, 125_000];
    }
    r16.speeds_um_s[0][5] = 7_200_000;
    r16.inertia_ppm = 60_000_000;
    r16.inertia_accel_ppm = 60_000_000;
    for moving in [false, true] {
        let mut sim: Sim<Coast> = Sim::on(content_actor(vec![box_carriage_ship()], vec![], r16.clone()));
        put_ship(&mut sim, 40, 0, [0, 0, 100_000 * S], [0; 4], [0; 3], [0; 3]);
        // The lift departs first (a walker in its path would hold it); the walker then stands 100 mm short of the face.
        if moving {
            let generation = u64::from(sim.e(40).generation);
            let call = Op::LiftCall { ship: uc_rules::Incarnation { entity: PersistId(40), generation }, actor: 1, lift: 0, stop: 1, close: false, source: 0 };
            assert_eq!(sim.step(&[call]), vec![Code::Applied]);
            for _ in 0..600 {
                if sim.w.interior_views(sim.tick).0.first().map_or(0, |v| v.offset) != 0 {
                    break;
                }
                sim.run(1);
            }
        }
        let w0 = sim.w.interior_views(sim.tick).0.first().map_or(0, |v| v.offset) as i128;
        assert_eq!(w0 != 0, moving, "the box moving or parked");
        walker(&mut sim, [w0 - 100 * S, 0, 100_000 * S + S / 2], [0; 3]);
        sim.run(5);
        assert_eq!(sim.e(WALKER).walker.unwrap().support.map(|s| s.object), Some(0), "on the deck");
        let mut sprint = walk(&sim, 0);
        if let Op::Walk(_, w) = &mut sprint {
            w.gait = 5;
        }
        sim.step(&[sprint]);
        let face = sim.w.interior_views(sim.tick).0.first().map_or(0, |v| v.offset) as i128;
        let x = (local(&sim, 40, sim.e(WALKER).pos)[0] - face) as f64 / S as f64;
        if moving {
            assert!(x < 0.0, "a moving box: no step-up, short of its face: x {x} mm");
        } else {
            let s = sim.e(WALKER).walker.unwrap().support.expect("grounded");
            assert_eq!(s.object, 1, "a parked box: stepped up onto its top");
            assert!((x - 20.0).abs() <= 1.0, "x {x} mm");
        }
        let mut twin = restored(&sim);
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r3 of PR #107, finding 13 (§9.2): the bound stops a move before the commit check and the ground step, so what is
/// recorded belongs to the published feet. The hangar floor ends at `x = 2²²` mm and a deck 100 mm higher begins 130 mm
/// beyond it (out of the probe's 125 mm reach from the bound); a walker running along +X is held at the bound's face (F8-9's
/// 1 mm backoff short of it, note i37) standing on the floor, never recorded on the deck its unbounded move would have
/// reached. Restored there, equal.
#[test]
fn the_position_bound_cuts_the_move_before_the_ground_step() {
    let b = 1i32 << 22;
    let floor = object("floor", level(0, [b - 5_000, -5_000], [b, 5_000]));
    let deck = object("deck", level(100, [b + 130, -5_000], [b + 3_000, 5_000]));
    let mut sim: Sim<Coast> = Sim::on(content(vec![], vec![floor, deck]));
    walker(&mut sim, [i128::from(b - 1_000) * S, 0, 0], [0; 3]);
    sim.run(3);
    let mut held = 0;
    for _ in 0..40 {
        let op = walk(&sim, 0);
        sim.step(&[op]);
        let e = sim.e(WALKER).clone();
        assert!(e.pos[0] <= i128::from(b) * S);
        if e.pos[0] >= i128::from(b) * S - 2 * S {
            held += 1;
            let w = e.walker.unwrap();
            assert!(w.support.is_some_and(|s| s.object == 0) && e.pos[2] == 0, "on the floor at the bound: {:?} {w:?}", e.pos);
        }
    }
    assert!(held > 10, "held at the bound");
    let mut twin = restored(&sim);
    for _ in 0..5 {
        let op = walk(&sim, 0);
        sim.step(&[op]);
        twin.step(&[op]);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r4 of PR #107, finding 2 (§9.2): a move that would leave ±2²² mm meets the bound's face and slides along it,
/// swept like any wall (note i37) — never clamped after the sweep. A walker 10 mm inside the X bound moving
/// (1,500, 1,500) mm in a tick, a short wall across `y = 900` mm reaching the bound: the diagonal clears it and so would
/// the clamped endpoint, but the path along the boundary meets it, so the walker stops short of it (before, it ended at
/// `y = 1,500` mm, through the wall). Restored after, equal.
#[test]
fn a_move_cut_at_the_bound_slides_along_it_into_a_wall() {
    let b = 1i32 << 22;
    let wall = object("wall", quad([b - 300, 900, -5_000], [b + 300, 900, -5_000], [b + 300, 900, 5_000], [b - 300, 900, 5_000]));
    let mut sim: Sim<Coast> = Sim::on(content(vec![], vec![wall]));
    let v = 1_500 * 60 * 60_000; // 1,500 mm a tick in v-units
    walker(&mut sim, [i128::from(b - 10) * S, 0, 0], [v, v, 0]);
    sim.run(1);
    let e = sim.e(WALKER).clone();
    assert!(e.pos[0] <= i128::from(b) * S, "within the bound");
    let y = e.pos[1] as f64 / S as f64;
    assert!(y < 900.0 - 300.0, "stopped short of the wall along the boundary: y {y} mm");
    let mut twin = restored(&sim);
    for _ in 0..5 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r4 of PR #107, finding 3: a step-up's advance is bounded before its settle, so the support recorded belongs to the
/// feet published. Review r16's walker 100 mm short of a 590 mm box whose face stands 5 mm inside the X bound sprints
/// 120 mm into it: it steps up onto the box, its feet at the bound's face on the top (1 mm short of 2²² mm, z = 590 mm), the box its
/// support (before, the step-up's pose 15 mm past the bound was cut after the motor, which cleared the support and left
/// the walker airborne at the tread's height). Restored after, equal.
#[test]
fn a_step_up_at_the_bound_is_bounded_before_its_settle() {
    let b = 1i32 << 22;
    let mut r16 = player();
    for s in &mut r16.stances {
        s.ground_trace_spread_um = [125_000, 125_000];
    }
    r16.speeds_um_s[0][5] = 7_200_000;
    r16.inertia_ppm = 60_000_000;
    r16.inertia_accel_ppm = 60_000_000;
    let floor = object("floor", level(0, [b - 3_000, -2_000], [b + 3_000, 2_000]));
    let box_ = Object { id: "box".into(), layer: Layer::Deck, triangles: cuboid([b - 5, -1_000, 0], [b + 2_000, 1_000, 590]), aperture: None, open_triangles: None };
    let mut sim: Sim<Coast> = Sim::on(content_actor(vec![], vec![floor, box_], r16));
    walker(&mut sim, [i128::from(b - 105) * S, 0, S / 2], [0; 3]);
    sim.run(5);
    assert_eq!(sim.e(WALKER).walker.unwrap().support.map(|s| s.object), Some(0), "on the floor");
    let mut sprint = walk(&sim, 0);
    if let Op::Walk(_, w) = &mut sprint {
        w.gait = 5;
    }
    sim.step(&[sprint]);
    let e = sim.e(WALKER).clone();
    let w = e.walker.unwrap();
    assert!(w.grounded && w.support.is_some_and(|s| s.object == 1), "stepped onto the box: {w:?}");
    // At the bound's face (F8-9's 1 mm backoff short of it, note i37), on the top.
    assert!(e.pos[0] <= i128::from(b) * S && e.pos[0] >= i128::from(b) * S - 2 * S && e.pos[2] == 590 * S, "at the bound, on the top: {:?}", e.pos);
    let mut twin = restored(&sim);
    for _ in 0..5 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r4 of PR #107, finding 5 (§4.7): a stance change keeps the support its new probe finds among its passing
/// candidates, not only the winner. A crouched walker (a 62.5 mm crouching probe) on the floor 100 mm short of a 100 mm
/// tread stands up (its 125 mm standing probe reaches the tread, which wins the re-probe): the floor still passes, so it
/// stays grounded on the floor (before, it was made airborne). Restored after, equal.
#[test]
fn a_stance_change_keeps_a_support_among_the_passing_candidates() {
    let mut actor = player();
    actor.stances[uc_pack::actor::CROUCH].ground_trace_spread_um = [125_000, 125_000];
    let floor = object("floor", level(0, [-5_000, -5_000], [5_000, 5_000]));
    let tread = object("tread", level(100, [100, -2_000], [2_000, 2_000]));
    let mut sim: Sim<Coast> = Sim::on(content_actor(vec![], vec![floor, tread], actor));
    walker(&mut sim, [0; 3], [0; 3]);
    let input = |sim: &Sim<Coast>, crouch: u32| {
        let mut op = walk(sim, 0);
        if let Op::Walk(_, w) = &mut op {
            w.move_ppm = [0, 0];
            w.crouch = crouch;
        }
        op
    };
    for _ in 0..3 {
        let op = input(&sim, 1);
        sim.step(&[op]);
    }
    let w = sim.e(WALKER).walker.unwrap();
    assert_eq!((w.stance, w.support.map(|s| s.object)), (1, Some(0)), "crouched on the floor");
    let op = input(&sim, 0);
    sim.step(&[op]);
    let e = sim.e(WALKER).clone();
    let w = e.walker.unwrap();
    assert_eq!(w.stance, 0, "standing");
    assert!(w.grounded && w.support.is_some_and(|s| s.object == 0) && e.pos[2] == 0, "still on the floor: {w:?}");
    let mut twin = restored(&sim);
    for _ in 0..5 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r4 of PR #107, finding 9: `World::apply`'s `Walk` payload passes the same shape check as the ABI's admission
/// (`Walk::shape_ok`) before it touches the walker: `hold_ticks` 61, a gait of 6, a move beyond ±10⁶ ppm, a facing of
/// 360°, crouch 2, pose epoch 0 and an action's stray fields are each `Denied`, the walker's latch untouched, and the
/// state restores; `hold_ticks` 60 applies.
#[test]
fn the_in_memory_walk_passes_the_shape_check() {
    let floor = object("floor", level(0, [-5_000, -5_000], [5_000, 5_000]));
    let mut sim: Sim<Coast> = Sim::on(content(vec![], vec![floor]));
    walker(&mut sim, [0; 3], [0; 3]);
    sim.run(2);
    let base = match walk(&sim, 0) {
        Op::Walk(_, w) => w,
        _ => unreachable!(),
    };
    let bad: [fn(&mut uc_rules::command::Walk); 8] = [
        |w| w.hold_ticks = 61,
        |w| w.hold_ticks = 0,
        |w| w.gait = 6,
        |w| w.move_ppm = [1_000_001, 0],
        |w| w.facing = 360_000_000,
        |w| w.crouch = 2,
        |w| w.pose_epoch = 0,
        |w| w.place_mm = [1, 0, 0],
    ];
    for (i, edit) in bad.iter().enumerate() {
        let mut w = base;
        edit(&mut w);
        let before = sim.e(WALKER).walker.unwrap().input;
        assert_eq!(sim.now(Op::Walk(sim.fence(WALKER), w)), Code::Denied, "case {i}");
        assert_eq!(sim.e(WALKER).walker.unwrap().input, before, "case {i}: the latch untouched");
        restored(&sim);
    }
    let mut w = base;
    w.hold_ticks = 60;
    let op = Op::Walk(sim.fence(WALKER), w);
    assert_eq!(sim.step(&[op]), vec![Code::Applied]);
    restored(&sim);
}

/// Astra r5 of PR #107, finding 1 (§9.2, note i37): the support's transport stops at the position bound's face like at a
/// wall. A walker standing on a deck that carries it along +X at 20 mm a tick toward `x = 2²²` mm, walking slowly back
/// along −X, stays within the bound and never moves more than the tick's travel (before, a transport across the bound
/// followed by a small move inward was cut at `−2²²` mm and swept 8.4 km). Restored there, equal.
#[test]
fn a_transport_toward_the_bound_stops_at_its_face() {
    let b = 1i128 << 22;
    let deck = ship("deck", vec![object("deck", level(0, [-10_000, -10_000], [10_000, 10_000]))]);
    let mut sim: Sim<Coast> = Sim::on(content(vec![deck], vec![]));
    put_ship(&mut sim, 40, 0, [(b - 5_000) * S, 0, 100_000 * S], [0; 4], [0; 3], [0; 3]);
    walker(&mut sim, [(b - 200) * S, 0, 100_000 * S + S / 2], [0; 3]);
    sim.run(5);
    assert_eq!(sim.e(WALKER).walker.unwrap().support.map(|s| s.owner), Some(40), "on the deck");
    sim.edit(|d| d.entities.get_mut(&PersistId(40)).unwrap().vel = [20 * S as i64, 0, 0]);
    let refusals = sim.w.walk_counts().carry_refusals;
    // Carried to the bound's face (ten ticks), then held there while walking slowly back along −X against the carry.
    let mut reached = false;
    for k in 0..30 {
        let before = sim.e(WALKER).pos;
        if k < 15 {
            sim.run(1);
        } else {
            let mut back = walk(&sim, 180_000_000);
            if let Op::Walk(_, w) = &mut back {
                w.gait = 1;
            }
            sim.step(&[back]);
        }
        let p = sim.e(WALKER).pos;
        assert!(p[0] <= b * S, "tick {k}: within the bound: {p:?}");
        assert!((0..3).all(|i| (p[i] - before[i]).abs() < 200 * S), "tick {k}: no jump: {before:?} -> {p:?}");
        reached |= p[0] >= (b - 2) * S;
    }
    assert!(reached, "carried to the bound's face");
    assert!(sim.w.walk_counts().carry_refusals > refusals, "the bound counted with the carry refusals");
    let mut twin = restored(&sim);
    for _ in 0..3 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r5 of PR #107, finding 2 (note i37): a wall met before the bound keeps its whole slide. A walker 1,000 mm inside
/// the X bound touching a wall whose normal is `(−1, 1, 0) ÷ √2`, demanding 1,500 mm along +X in a tick, slides
/// `(750, 750)` mm along it, the slide wholly inside the bound (before, the bound cut 500 mm of the demand first and the
/// slide was `(500, 500)` mm).
#[test]
fn a_wall_before_the_bound_keeps_its_whole_slide() {
    let b = 1i32 << 22;
    let x0 = b - 491;
    let wall = object("wall", quad([x0 - 3_000, -3_000, -5_000], [x0 + 3_000, 3_000, -5_000], [x0 + 3_000, 3_000, 5_000], [x0 - 3_000, -3_000, 5_000]));
    let mut sim: Sim<Coast> = Sim::on(content(vec![], vec![wall]));
    // The capsule's axis at distance r from the wall's plane `x − y = x0`.
    let r = stand().r_mm;
    let qx = i128::from(x0) * S - (r * std::f64::consts::SQRT_2 * S as f64).round() as i128;
    let v = 1_500 * 60 * 60_000;
    walker(&mut sim, [qx, 0, 0], [v, 0, 0]);
    sim.run(1);
    let p = sim.e(WALKER).pos;
    let (dx, dy) = ((p[0] - qx) as f64 / S as f64, p[1] as f64 / S as f64);
    assert!((dx - 750.0).abs() < 5.0 && (dy - 750.0).abs() < 5.0, "slid (750, 750) mm along the wall: ({dx}, {dy})");
    assert!(p[0] < i128::from(b) * S);
}

/// Astra r5 of PR #107, finding 3 (note i37): a step-up whose rise the bound stops is rejected like any obstructed step,
/// and the ordinary slide resumes from the backed-off hit pose. Review r16's walker before the 590 mm box, the floor at
/// `z = 2²² − 500` mm so the tread (`2²² + 90` mm) lies beyond the bound: the rise is stopped at the top face below the
/// edge's height, so the walker stays on the floor before the box, its support the floor (before, the step's advance was
/// kept and the walker left over the box at the clamped height).
#[test]
fn a_step_up_the_bound_stops_is_rejected() {
    let b = 1i32 << 22;
    let z = b - 500;
    let mut r16 = player();
    for s in &mut r16.stances {
        s.ground_trace_spread_um = [125_000, 125_000];
    }
    r16.speeds_um_s[0][5] = 7_200_000;
    r16.inertia_ppm = 60_000_000;
    r16.inertia_accel_ppm = 60_000_000;
    let floor = object("floor", level(z, [-3_000, -2_000], [3_000, 2_000]));
    let box_ = Object { id: "box".into(), layer: Layer::Deck, triangles: cuboid([0, -1_000, z], [2_000, 1_000, z + 590]), aperture: None, open_triangles: None };
    let mut sim: Sim<Coast> = Sim::on(content_actor(vec![], vec![floor, box_], r16));
    walker(&mut sim, [-105 * S, 0, i128::from(z) * S + S / 2], [0; 3]);
    sim.run(5);
    assert_eq!(sim.e(WALKER).walker.unwrap().support.map(|s| s.object), Some(0), "on the floor");
    let mut sprint = walk(&sim, 0);
    if let Op::Walk(_, w) = &mut sprint {
        w.gait = 5;
    }
    sim.step(&[sprint]);
    let e = sim.e(WALKER).clone();
    let w = e.walker.unwrap();
    assert_eq!(e.pos[2], i128::from(z) * S, "on the floor: {:?}", e.pos);
    assert!(e.pos[0] < 0, "before the box: {:?}", e.pos);
    assert!(w.grounded && w.support.is_some_and(|s| s.object == 0), "the floor its support: {w:?}");
    let mut twin = restored(&sim);
    for _ in 0..3 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}

/// Astra r6 of PR #107, finding 1 (note i37): the sweep and the solver classify opposing pairs over the same contact set,
/// the touching bound faces included (`δ = 0`). A 360.4 mm capsule with its feet exactly at `x = +2²²` mm touches a wall
/// 360 mm to its −X side; demanding one s-unit toward the wall and a metre along it, it slides the metre (before, the sweep
/// left the bound out of the pair and blocked at `t = 0` while the solver, with the bound, returned the demand, so all
/// four iterations repeated at the same feet). Restored after, equal.
#[test]
fn a_walker_at_the_bound_against_a_wall_keeps_its_slide() {
    let b = 1i32 << 22;
    let mut actor = player();
    actor.stances[uc_pack::actor::STAND].size_um[0] = 360_400;
    actor.stances[uc_pack::actor::STAND].size_um[1] = 360_400;
    let wall = object("wall", quad([b - 360, -5_000, -5_000], [b - 360, 5_000, -5_000], [b - 360, 5_000, 5_000], [b - 360, -5_000, 5_000]));
    let mut sim: Sim<Coast> = Sim::on(content_actor(vec![], vec![wall], actor));
    walker(&mut sim, [i128::from(b) * S, 0, 0], [-1, 1_000 * S as i64, 0]);
    sim.run(1);
    let p = sim.e(WALKER).pos;
    let y = p[1] as f64 / S as f64;
    assert!(y >= 999.0, "slid the metre along the wall: y {y} mm");
    assert!(p[0] <= i128::from(b) * S && p[0] >= i128::from(b - 1) * S, "at the bound: {p:?}");
    let mut twin = restored(&sim);
    for _ in 0..3 {
        sim.run(1);
        twin.run(1);
        assert_eq!(twin.w.state_hash(), sim.w.state_hash());
    }
}
