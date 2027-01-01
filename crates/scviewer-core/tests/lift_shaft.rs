//! WP-F8 §6.3(b): shaft door bindings and rides written from the LIVE archive.

#[path = "../../uc-rules/tests/support/sim.rs"]
mod sim;

use scviewer_core::{Session, sim_pack};
use sim::Sim;
use std::sync::Arc;
use uc_pack::{Body, Bundle, Layer};
use uc_protocol::PersistId;
use uc_rules::aboard::phase;
use uc_rules::{Code, Content, Create, Incarnation, Kind, Op, Requirements};

fn lift_call(sim: &mut Sim, stop: u32, source: u32, close: bool) {
    let (lifts, _) = sim.w.interior_views(sim.tick);
    let ship = Incarnation {
        entity: lifts[0].ship,
        generation: u64::from(lifts[0].generation),
    };
    let press = Op::LiftCall {
        ship,
        actor: 1,
        lift: 0,
        stop,
        close,
        source,
    };
    assert_eq!(sim.step(&[press]), vec![Code::Applied]);
}

fn wait_at(sim: &mut Sim, stop: u32, phase: u32) {
    for _ in 0..20_000 {
        let row = &sim.w.interior_views(sim.tick).0[0].row;
        if (row.at, row.phase) == (stop, phase) {
            return;
        }
        sim.run(1);
    }
    panic!("the lift did not reach phase {phase} at stop {stop}");
}

/// A leg through the given gateway. Its opening and the departure's first tick are witnessed independently.
fn ride(sim: &mut Sim, leg: (u32, u32), source: u32, gateway: u32, already_open: Option<(u64, u64)>) -> (u64, u64) {
    let (from, to) = leg;
    assert_eq!(sim.w.interior_views(sim.tick).0[0].row.at, from);
    lift_call(sim, to, source, false);
    let call = sim.tick;
    let mut collision_open = already_open.map(|ticks| ticks.0);
    let mut open = already_open.map(|ticks| ticks.1);
    let mut left = None;
    for _ in 0..20_000 {
        let (lifts, doors) = sim.w.interior_views(sim.tick);
        let lift = &lifts[0].row;
        let door = doors.iter().find(|d| d.aperture == gateway);
        if let Some(door) = door {
            if door.collision_open {
                collision_open.get_or_insert(sim.tick);
            }
            if door.row.target_open && door.row.settled {
                open.get_or_insert(sim.tick);
            }
        }
        if lift.phase == phase::MOVING && left.is_none() {
            assert!(
                door.is_some_and(|d| d.row.target_open && d.row.settled && d.collision_open),
                "departed before the shaft door was open at {}",
                sim.tick
            );
            left = Some(lift.start);
        }
        if lift.at == to && lift.phase == phase::OPENING {
            let (open, collision_open, left) = (open.unwrap(), collision_open.unwrap(), left.unwrap());
            if already_open.is_none() {
                assert_eq!(open, left, "the shaft gateway decides when the lift can leave");
            }
            println!(
                "  {from}->{to}: call {call}, gateway {gateway} collision open {collision_open}, settled open {open}, departure {left}, arrival {}",
                sim.tick
            );
            return (collision_open, open);
        }
        sim.run(1);
    }
    panic!("the lift did not reach stop {to} from stop {from}");
}

fn witness(ship: &str, pack: Bundle, to: u32, interaction: &str, stop_one: Option<&str>) {
    let contact = pack
        .sections
        .iter()
        .find_map(|s| match &s.body {
            Body::Vehicle(p) => Some(p),
            _ => None,
        })
        .unwrap();
    let interior = pack
        .sections
        .iter()
        .find_map(|s| match &s.body {
            Body::Interior(i) => Some(i),
            _ => None,
        })
        .unwrap();
    assert_eq!(interior.lifts.len(), 1, "{ship}");
    let lift = &interior.lifts[0];
    let source_for = |stop, interaction| {
        lift.sources
            .iter()
            .position(|s| s.stop == stop && s.interaction == interaction)
            .unwrap_or_else(|| panic!("{ship}: no {interaction} for stop {stop}")) as u32
            + 1
    };
    let source = source_for(to, interaction);
    let stop_one = stop_one.map(|interaction| source_for(1, interaction));
    let rest = lift.rest;
    let gateway = lift.sources[source as usize - 1]
        .verbs
        .iter()
        .find(|v| v.verb == 1 && lift.gateways.iter().any(|g| g.aperture == v.aperture))
        .map(|v| v.aperture)
        .unwrap_or_else(|| panic!("{ship}: {interaction} to stop {to} must open the shaft gateway"));
    let mut closed_lo = [i32::MAX; 3];
    let mut closed_hi = [i32::MIN; 3];
    for point in contact
        .objects
        .iter()
        .filter(|o| o.layer != Layer::Grid && o.aperture == Some(gateway))
        .flat_map(|o| o.triangles.iter().flatten())
    {
        for i in 0..3 {
            closed_lo[i] = closed_lo[i].min(point[i]);
            closed_hi[i] = closed_hi[i].max(point[i]);
        }
    }
    println!(
        "{ship}: carriage {:?}..{:?}, stops {:?}",
        lift.carriage_lo_mm,
        lift.carriage_hi_mm,
        lift.stops.iter().map(|s| s.position_mm).collect::<Vec<_>>()
    );
    println!(
        "  gateway {gateway}: origin {:?}; closed bounds {closed_lo:?}..{closed_hi:?}; open {} ticks; press {}",
        interior.apertures[gateway as usize].origin_mm,
        interior.apertures[gateway as usize].open_play_ticks,
        lift.sources[source as usize - 1].interaction
    );
    let content = Arc::new(Content::new(pack, [0; 32], &Requirements::rules()).unwrap());
    let mut sim: Sim = Sim::on(content);
    let create = Op::Create(Create {
        id: Some(PersistId(40)),
        kind: Kind::Ship,
        frame: uc_rules::registry::ROOT,
        content: 0,
        pos_mm: [0; 3],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    assert_eq!(sim.step(&[create]), vec![Code::Applied]);
    if rest != 1 {
        lift_call(&mut sim, 1, stop_one.expect("a setup call to stop 1"), false);
        wait_at(&mut sim, 1, phase::OPEN);
        // Close the carriage and landing doors before measuring the shaft gateway's wait.
        lift_call(&mut sim, 1, 0, true);
        wait_at(&mut sim, 1, phase::IDLE);
    }
    let open = ride(&mut sim, (1, to), source, gateway, None);
    if let Some(source) = stop_one {
        ride(&mut sim, (to, 1), source, gateway, Some(open));
    }
}

#[test]
#[ignore = "writes vehicle packs from the LIVE P4k"]
fn live_shaft_gateways_wait_before_departure() {
    let session = Session::open(None, None).unwrap();
    for (ship, to, interaction, stop_one) in [
        ("MISC_Starlancer_Max", 0, "Destination_C", Some("Destination_B")),
        ("DRAK_Corsair", 2, "RequestFloor2", None),
    ] {
        let pack = sim_pack::export_pack(&session, ship).unwrap_or_else(|e| panic!("{ship}: {e:#}"));
        witness(ship, pack, to, interaction, stop_one);
    }
}

#[test]
#[ignore = "writes vehicle packs from the LIVE P4k"]
fn live_corsair_and_reclaimer_bind_shaft_doors_to_the_hull() {
    let session = Session::open(None, None).unwrap();
    for (ship, expected) in [("DRAK_Corsair", 2), ("AEGS_Reclaimer", 1)] {
        let bundle = sim_pack::export_pack(&session, ship).unwrap_or_else(|e| panic!("{ship}: {e:#}"));
        let (contact, interior) = bundle.sections.iter().fold((None, None), |(pack, interior), section| {
            match &section.body {
                Body::Vehicle(body) => (Some(body), interior),
                Body::Interior(body) => (pack, Some(body)),
                _ => (pack, interior),
            }
        });
        let (contact, interior) = (contact.unwrap(), interior.unwrap());
        let lifts = &interior.lifts;
        assert_eq!(lifts.len(), 1, "{ship}");
        let lift = &lifts[0];
        assert_eq!(lift.gateways.len(), expected, "{ship}");
        for gate in &lift.gateways {
            let id = &contact.apertures[gate.aperture as usize].id;
            assert!(id.starts_with("child/"), "{ship}: {id} should name a hull part");
            assert!(lift.sources.iter().flat_map(|s| &s.verbs).any(|v| v.aperture == gate.aperture && v.verb == 1),
                "{ship}: no call opens {id}");
            assert!(contact.objects.iter().any(|o| o.aperture == Some(gate.aperture)
                && o.open_triangles.as_ref().is_some_and(|open| *open != o.triangles)),
                "{ship}: no moving collision for {id}");
        }
        println!("{ship}: {expected} shaft gateways with linked, moving hull collision");
    }
}
