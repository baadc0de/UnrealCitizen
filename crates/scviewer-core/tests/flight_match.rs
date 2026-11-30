//! WP-F4 §5 data match on the real flight sections: the C2, Golem and Gladius from the installed LIVE archive, flown
//! by the rules' reference model from rest, measured with WP-F2 §3's procedure against values calculated independently
//! from the record fields (`uc-rules/tests/support/data_match.rs`, shared with the synthetic CI test). Game-derived
//! packs are not committed, so this runs at prep:
//! `cargo test -p scviewer-core --test flight_match -- --ignored --nocapture`.
//!
//! Gating rows (R1, R2 ±X, R3, R7) must pass; R4–R6 are reported.
#[path = "../../uc-rules/tests/support/data_match.rs"]
mod data_match;

use scviewer_core::flight_data::flight;
use std::sync::Arc;
use uc_pack::{Body, Bundle, Pack, Section, flight::Flight};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Content, Create, Incarnation, Kind, Op, Requirements, World,
    flight::{Demand, Mode},
};

const HULLS: [&str; 3] = ["CRUS_Starlifter_C2", "DRAK_Golem", "AEGS_Gladius"];

fn world(f: Flight) -> World {
    let empty = Pack {
        frame: "ship".into(),
        objects: vec![],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    };
    let bundle = Bundle {
        sections: vec![
            Section {
                id: "ship".into(),
                body: Body::Vehicle(empty),
            },
            Section {
                id: "ship".into(),
                body: Body::Flight(f),
            },
        ],
    };
    let content = Arc::new(Content::new(bundle, [0; 32], &Requirements::rules(), vec![]).unwrap());
    World::new(content, UniverseSeed([1; 32])).expect("the section is within the parameter bounds")
}

/// A fresh ship at rest, piloted; each call applies one tick of the demand and samples the exact motion.
fn fresh(f: &Flight) -> Box<dyn FnMut(data_match::Demand) -> data_match::Sample> {
    let mut w = world(f.clone());
    let ship = Incarnation {
        entity: PersistId(1),
        generation: 1,
    };
    let create = Op::Create(Create {
        id: Some(PersistId(1)),
        kind: Kind::Ship,
        frame: 0,
        content: 0,
        pos_mm: [0; 3],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    });
    w.apply(&create, Tick(1));
    w.apply(&Op::Pilot { ship, actor: 7, epoch: 1 }, Tick(1));
    w.advance(Tick(1));
    let mut tick = 1;
    Box::new(move |d| {
        tick += 1;
        let demand = Demand {
            linear: d.linear,
            angular: d.angular,
            mode: Mode::from_code(d.mode).unwrap(),
        };
        let op = Op::Demand {
            ship,
            pilot: 7,
            epoch: 1,
            demand,
            hold: 1,
        };
        w.apply(&op, Tick(tick));
        w.advance(Tick(tick));
        let e = &w.entities()[&PersistId(1)];
        data_match::Sample {
            vel: e.vel,
            ang: e.angular,
        }
    })
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn reference_model_matches_the_records() {
    let out = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/f2");
    let session = scviewer_core::Session::open(None, Some(&out.join("cache"))).unwrap();
    let mut failed = Vec::new();
    for hull in HULLS {
        let f = flight(&session, hull).unwrap();
        let rows = data_match::run(&f, &mut || fresh(&f));
        println!("== {hull}");
        for r in &rows {
            println!("{r}");
            if r.gating && r.verdict != data_match::Verdict::Pass {
                failed.push(format!("{hull} {}", r.name));
            }
        }
    }
    assert!(failed.is_empty(), "gating rows failed: {failed:?}");
}
