//! WP-F8 §10 PR 2 on the real prepared packs (ignored: they need a prep): the walker index's build time and memory, and
//! the cost per walker-tick — 1,000 walkers walking and turning, in the C2 and in the hangar around it, p99 against
//! 25 µs (Declared, §10 "Cost"). The packs are `c2_hangar`'s, written by `scviewer sim-pack CRUS_Starlifter_C2`, `sim-pack
//! <hangar_xltop_001.socpak>` and `actor-pack Player` (`UC_C2_HANGAR_PACKS`, default this checkout's `game/Content/SCPacks/c2_hangar`:
//! `vehicle-0.ucpack`, `env-0.ucpack`, `actor.ucpack`; without an actor pack the Player fixture is added).
//! Run in release: `cargo test --release -p uc-rules --test walk_real -- --ignored --nocapture`. The ship's own tick
//! (its flight and contact steps with no walker, about 9 ms) is measured first and subtracted: the target is per
//! walker-tick. Measured 2026-12-03 (Windows, release): before the cost pass 28 µs median, 33 µs p99 per walker-tick
//! (37 and 42 with the ship's tick; 52 and 55.5 at the first measurement on a busier machine); after it (one ship index
//! per pass instead of a scan per walker, the commit check skipped for a walker Phase A did not move, a box cull before
//! every narrow-phase evaluation, the step's grid containment memo) 19–21 µs median, 22.5–24.4 µs p99 over two runs —
//! within 25 µs; standing walkers 17–18 µs. After Astra r3 30–37 µs p99; after round 4's cost pass (one contact set a
//! frame, the probe sphere's point path, the broad phase's stack traversal) median 18.0–18.3, p99 20.9–22.8 µs in four
//! of five runs (one 28.7); after Astra r5 (the bound's faces, the pair classification shared by both solves) median
//! 16.9–17.3, p99 19.5–21.9 µs over five runs. Every outcome is unchanged (the corpus and the walk counts equal).
#[path = "support/sim.rs"]
mod sim;
use sim::Sim;
use std::sync::Arc;
use std::time::Instant;
use uc_pack::{Body, Bundle, Section};
use uc_protocol::PersistId;
use uc_rules::command::Walk;
use uc_rules::{Content, Create, Kind, Op, Requirements};

fn packs() -> Option<Arc<Content>> {
    let dir = std::env::var("UC_C2_HANGAR_PACKS")
        .unwrap_or_else(|_| concat!(env!("CARGO_MANIFEST_DIR"), "/../../game/Content/SCPacks/c2_hangar").into());
    let read = |name: &str| -> Option<Bundle> {
        let bytes = std::fs::read(format!("{dir}/{name}")).ok()?;
        Some(Bundle::decode(&bytes).expect("a prepared pack decodes").0)
    };
    let (env, vehicle) = (read("env-0.ucpack")?, read("vehicle-0.ucpack")?);
    let mut parts = vec![vehicle, env];
    if let Some(actor) = read("actor.ucpack") {
        parts.push(actor);
    }
    let has_actor = parts.iter().any(|b| b.sections.iter().any(|s| matches!(s.body, Body::Actor(_))));
    if !has_actor {
        let actor: uc_pack::Actor = serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap();
        parts.push(Bundle { sections: vec![Section::new("Player", Body::Actor(actor))] });
    }
    let bundle = Bundle::merge(parts).expect("the prepared packs merge");
    Some(Arc::new(Content::new(bundle, [9; 32], &Requirements::rules()).expect("the prepared packs are admitted")))
}

fn walk(facing: u32) -> Walk {
    Walk {
        pose_epoch: 1,
        move_ppm: [1_000_000, 300_000],
        facing,
        gait: 4,
        jump_seq: 0,
        crouch: 0,
        hold_ticks: 60,
        action: 0,
        action_ref: 0,
        action_end: 0,
        place_mm: [0; 3],
    }
}

#[test]
#[ignore = "needs the prepared c2_hangar packs; run in release"]
fn c2_hangar_index_and_cost() {
    let Some(content) = packs() else {
        eprintln!("no prepared c2_hangar packs: skipped");
        return;
    };
    // The index: built at session creation (`World::new` builds the forests).
    let t0 = Instant::now();
    let mut sim: Sim = Sim::on(content.clone());
    eprintln!("session creation (the walker index built): {:?}", t0.elapsed());
    let ship = PersistId(40);
    let create = Op::Create(Create { id: Some(ship), kind: Kind::Ship, frame: 1, content: 0, pos_mm: [0, 0, 20_000], vel_mm_s: [0; 3], orientation: [0; 4] });
    assert_eq!(sim.step(&[create]), vec![uc_rules::Code::Applied]);
    let ship_frame = sim.e(40).ship.as_ref().unwrap().frame;
    // The ship's own tick (its flight and contact steps, no walker), subtracted from the walkers' figures below: the target
    // is per walker-tick.
    let mut alone = Vec::new();
    for _ in 0..60 {
        let t = Instant::now();
        sim.step(&[]);
        alone.push(t.elapsed().as_secs_f64() * 1e6);
    }
    alone.sort_by(|a, b| a.total_cmp(b));
    let ship_us = alone[30];
    eprintln!("the ship alone: median {:.0} µs a tick", ship_us);
    // 1,000 walkers: half in the C2's frame over its middle, half in the hangar around it, each dropped from 2 m.
    let mut ops = Vec::new();
    let mut state = 0x1234_5678u64;
    let mut rnd = |m: i64| {
        state = state.wrapping_mul(6_364_136_223_846_793_005).wrapping_add(1_442_695_040_888_963_407);
        ((state >> 33) % (2 * m as u64 + 1)) as i64 - m
    };
    for i in 0..1_000u64 {
        let (frame, pos) = if i % 2 == 0 { (ship_frame, [rnd(6_000), rnd(2_000), 2_000]) } else { (1, [rnd(30_000), rnd(30_000), 2_000]) };
        ops.push(Op::Create(Create { id: Some(PersistId(1_000 + i)), kind: Kind::Walker, frame, content: 0, pos_mm: pos, vel_mm_s: [0; 3], orientation: [0; 4] }));
    }
    sim.step(&ops);
    sim.run(60);
    let mut per_tick = Vec::new();
    for k in 0..300u64 {
        let ops: Vec<Op> = (0..1_000u64)
            .filter(|i| (k + i) % 30 == 0)
            .map(|i| Op::Walk(sim.fence(1_000 + i), walk(((k * 3 + i * 7) % 360) as u32 * 1_000_000)))
            .collect();
        let t = Instant::now();
        sim.step(&ops);
        per_tick.push((t.elapsed().as_secs_f64() * 1e6 - ship_us) / 1_000.0);
    }
    per_tick.sort_by(|a, b| a.total_cmp(b));
    let p = |q: f64| per_tick[((per_tick.len() as f64 - 1.0) * q) as usize];
    let grounded = (0..1_000u64).filter(|i| sim.e(1_000 + i).walker.as_ref().unwrap().grounded).count();
    eprintln!(
        "µs per walker-tick (the ship's own tick subtracted) over 300 ticks of 1,000 walkers: median {:.2}, p99 {:.2}, max {:.2} (target 25); grounded {grounded}; counts {:?}",
        p(0.5),
        p(0.99),
        p(1.0),
        sim.w.walk_counts()
    );
    // A breakdown for the investigation: the same walkers standing (no input) for 120 ticks.
    sim.run(60);
    let mut idle = Vec::new();
    for _ in 0..120 {
        let t = Instant::now();
        sim.step(&[]);
        idle.push((t.elapsed().as_secs_f64() * 1e6 - ship_us) / 1_000.0);
    }
    idle.sort_by(|a, b| a.total_cmp(b));
    eprintln!("standing: median {:.2}, p99 {:.2} µs per walker-tick", idle[60], idle[118]);
}

/// §8 on the real C2 (the `c2_hangar` and `phase1_clearance` start): the pilot seat's full pose id resolves, the initial
/// support query grounds it on the C2's own section (the exit witness), the first tick lands on that support, and the bone name alone is
/// refused naming the candidates. (The Golem's pilot seat is a valid seated start, but its exit end has no floor of its own section —
/// notes i28, i29 — so its exit is decided at runtime on what the ship rests on; asserted on `UC_GOLEM_PACK`, default the
/// prepared `phase1_route`'s Golem.) Without its packs the test fails.
#[test]
#[ignore = "needs the prepared c2_hangar packs"]
fn c2_prepared_start() {
    let dir = std::env::var("UC_C2_HANGAR_PACKS")
        .unwrap_or_else(|_| concat!(env!("CARGO_MANIFEST_DIR"), "/../../game/Content/SCPacks/c2_hangar").into());
    let read = |path: &str| -> Option<Bundle> { Some(Bundle::decode(&std::fs::read(path).ok()?).expect("a pack decodes").0) };
    let (Some(vehicle), Some(actor)) = (read(&format!("{dir}/vehicle-0.ucpack")), read(&format!("{dir}/actor.ucpack"))) else {
        panic!("no prepared c2_hangar packs in {dir}");
    };
    let sections = |b: &Bundle| -> (Option<uc_pack::Pack>, Option<uc_pack::interior::Interior>, Option<uc_pack::Actor>) {
        let mut out = (None, None, None);
        for s in &b.sections {
            match &s.body {
                Body::Vehicle(p) => out.0 = Some(p.clone()),
                Body::Interior(i) => out.1 = Some(i.clone()),
                Body::Actor(a) => out.2 = Some(a.clone()),
                _ => {}
            }
        }
        out
    };
    let (Some(pack), Some(interior), _) = sections(&vehicle) else { panic!("the C2 pack has its vehicle and interior") };
    let (_, _, Some(actor)) = sections(&actor) else { panic!("the actor pack has its actor") };
    let seat = "child/25:CRUS_Starlifter_SCItem_Seat_Pilot/pilot_sit_pos";
    let s = uc_rules::walk::start::prepared_start(&pack, &interior, &actor, seat).unwrap_or_else(|e| panic!("{e}"));
    eprintln!("C2 player_start: {s:?}");
    // Note i29: the runtime exit of the same seat (the C2 at rest in its hangar, its deck the floor in its own frame)
    // lands where the prepared exit witness says: the same feet and facing.
    {
        let mut sim: Sim = Sim::on(packs().expect("the prepared c2_hangar packs"));
        // At rest on the hangar's pad (`placement::resting` on its first `Pad` pose), so no hangar geometry pierces it.
        let env = sim.w.content().environments()[0].clone();
        let pad = env.poses.iter().find(|p| p.kind == uc_pack::PoseKind::Pad).expect("a pad in the hangar").id.clone();
        let (rest, _) = uc_rules::placement::resting(&pack, &env, &pad).unwrap_or_else(|e| panic!("{e}"));
        let create = Op::Create(Create { id: Some(PersistId(40)), kind: Kind::Ship, frame: 1, content: 0, pos_mm: rest.t_um.map(|v| v / 1000), vel_mm_s: [0; 3], orientation: rest.q.0 });
        assert_eq!(sim.step(&[create]), vec![uc_rules::Code::Applied]);
        let pose = pack.poses.iter().position(|p| p.id == seat).unwrap() as u32;
        let exit = sim.w.seat_exit(PersistId(40), pose, 0, sim.tick + 1).unwrap_or_else(|e| panic!("{e:?}"));
        eprintln!("C2 runtime exit: {exit:?}");
        assert_eq!(exit.frame, sim.e(40).ship.as_ref().unwrap().frame, "on its own deck, in its own frame");
        assert_eq!((exit.feet_mm, exit.facing_udeg), (s.feet_mm, s.facing_udeg), "the runtime exit equals the prepared witness");
        assert_eq!(exit.floor.map(|f| f.key()), Some(s.support));
    }
    let e = uc_rules::walk::start::prepared_start(&pack, &interior, &actor, "pilot_sit_pos").unwrap_err();
    assert!(e.contains(seat), "{e}");
    let golem = std::env::var("UC_GOLEM_PACK")
        .unwrap_or_else(|_| concat!(env!("CARGO_MANIFEST_DIR"), "/../../game/Content/SCPacks/phase1_route/vehicle-0.ucpack").into());
    {
        let golem = read(&golem).unwrap_or_else(|| panic!("no prepared Golem: {golem}"));
        // Note i29: the Golem's pilot seat is a valid seated start (resolved, its exit route present), while its exit end
        // has no floor of the Golem's own section (it lands on whatever the ship rests on, decided at runtime).
        let (Some(pack), Some(interior), _) = sections(&golem) else { panic!("the Golem pack has its vehicle and interior") };
        let golem_seat = "child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot";
        uc_rules::walk::start::seated_start(&pack, &interior, golem_seat).unwrap_or_else(|e| panic!("{e}"));
        let e = uc_rules::walk::start::prepared_start(&pack, &interior, &actor, golem_seat).unwrap_err();
        assert!(e.contains("no floor"), "{e}");
    }
}

/// Note i29 on the real Golem (`phase1_route`'s recorded bundle, `UC_ROUTE_PACKS`, default this checkout's
/// `game/Content/SCPacks/phase1_route`): the Golem created at its placement's resting transform on Green Glade's exterior
/// pad (`placement::resting`, the pad named by `UC_GOLEM_PAD` or the environment pack's first `Pad` pose), its pilot
/// seat's exit decided against the full contact set: outside the Golem's grid, in the environment's frame — grounded on
/// the environment where that frame has gravity, else airborne and drifting (Declared, §12); never refused. The exit
/// route's closed door (the entry door, found by the blocking faces) is opened first, as Part B's exit opens its gateways.
/// Measured on the recorded bundle (2026-12-03): Green Glade's exterior frame has no gravity (F5's walk finds none,
/// §5.3), so the walker is created airborne beside the Golem at rest and drifts.
#[test]
#[ignore = "needs the prepared phase1_route packs"]
fn golem_seat_exit_on_its_pad() {
    let dir = std::env::var("UC_ROUTE_PACKS")
        .unwrap_or_else(|_| concat!(env!("CARGO_MANIFEST_DIR"), "/../../game/Content/SCPacks/phase1_route").into());
    let read = |name: &str| -> Option<Bundle> { Some(Bundle::decode(&std::fs::read(format!("{dir}/{name}")).ok()?).expect("a pack decodes").0) };
    // The recorded bundle (world, environments, vehicles, actor in `bundle_inputs` order): environment 0 is Green Glade's
    // exterior, vehicle 0 the Golem; the content frame bound to environment 0 carries the world's (Hurston's) gravity.
    let bundle = read("bundle.ucpack").unwrap_or_else(|| panic!("no prepared phase1_route bundle in {dir}"));
    let contacts = |kind: uc_pack::Kind| -> Vec<uc_pack::Pack> {
        bundle.sections.iter().filter(|s| s.body.kind() == kind).filter_map(|s| s.body.contact().cloned()).collect()
    };
    let (gp, ep) = (contacts(uc_pack::Kind::Vehicle).remove(0), contacts(uc_pack::Kind::Environment).remove(0));
    let pad = std::env::var("UC_GOLEM_PAD").ok().unwrap_or_else(|| {
        ep.poses.iter().find(|p| p.kind == uc_pack::PoseKind::Pad && p.id.contains("46d590e9")).or_else(|| ep.poses.iter().find(|p| p.kind == uc_pack::PoseKind::Pad)).expect("a pad").id.clone()
    });
    let (rest, clearance) = uc_rules::placement::resting(&gp, &ep, &pad).unwrap_or_else(|e| panic!("{e}"));
    eprintln!("Golem resting on {pad}: {rest:?}, gear clearance {clearance:?} µm");
    let frame = uc_rules::content::bundle_frames(&bundle).expect("frames").iter().find(|f| f.environment == Some(0)).expect("environment 0's frame").id;
    let content = Arc::new(Content::new(bundle, [9; 32], &Requirements::rules()).expect("admitted"));
    let mut sim: Sim = Sim::on(content);
    let create = Op::Create(Create {
        id: Some(PersistId(40)),
        kind: Kind::Ship,
        frame,
        content: 0,
        pos_mm: rest.t_um.map(|v| v / 1000),
        vel_mm_s: [0; 3],
        orientation: rest.q.0,
    });
    assert_eq!(sim.step(&[create]), vec![uc_rules::Code::Applied]);
    let seat = sim.w.content().vehicle(0).unwrap().poses.iter().position(|p| p.kind == uc_pack::PoseKind::Seat).expect("the Golem's seat") as u32;
    // The exit route's doors: a closed door that blocks the exit end (the Golem's entry door, found by the blocking
    // faces' apertures, never by name) is opened first, as Part B's exit opens its gateways (B1), then the exit decided.
    let first = sim.w.seat_exit(PersistId(40), seat, 0, sim.tick + 1);
    if let Err(uc_rules::world::SeatExitRefused::Exit(uc_rules::walk::start::ExitRefusal::Blocked(faces))) = &first {
        let content = sim.w.content().clone();
        let v = content.vehicle(0).unwrap();
        let mut doors: Vec<u32> = faces.iter().filter(|(m, _)| *m == 1).filter_map(|(_, k)| v.objects[k.object as usize].aperture).collect();
        doors.sort();
        doors.dedup();
        assert!(!doors.is_empty(), "blocked by fixed geometry: {faces:?}");
        let generation = u64::from(sim.e(40).generation);
        for a in &doors {
            eprintln!("opening aperture {a} ({}) on the exit route", v.apertures[*a as usize].id);
            let op = Op::DoorOrder { ship: uc_rules::Incarnation { entity: PersistId(40), generation }, actor: 1, aperture: *a, action: uc_rules::command::DoorAction::Open, access: 0 };
            assert_eq!(sim.step(&[op]), vec![uc_rules::Code::Applied]);
        }
        sim.run(600);
    }
    let exit = sim.w.seat_exit(PersistId(40), seat, 0, sim.tick + 1).unwrap_or_else(|e| panic!("never refused for floor or gravity: {e:?}"));
    let g = sim.w.environment(PersistId(40), sim.tick).unwrap().gravity;
    eprintln!("Golem pilot exit: {exit:?}; the pad frame's gravity {g:?} µm/s²");
    assert_eq!(exit.frame, frame, "outside the Golem's grid: the environment's frame");
    if g[2] < 0 {
        let floor = exit.floor.expect("a floor under the exit on the pad");
        assert_eq!(floor.section_kind, 2, "the environment, not the Golem, is the floor");
    } else {
        assert_eq!(exit.floor, None, "no gravity: airborne, drifting (Declared, §12)");
    }
}
