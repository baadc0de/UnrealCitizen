//! WP-F4 §5 data match on the real flight sections: the C2, Golem and Gladius from the installed LIVE archive, each in a
//! simulation pack loaded into a session (`uc_create_with_pack`) and flown by the reference model from rest. The
//! measurement reads the session's publications (`UcMotion`, through `ucsim/tests/support/flight_session.rs`) with
//! WP-F2 §3's procedure, against values calculated independently from the record fields
//! (`uc-rules/tests/support/data_match.rs`, shared with the synthetic CI test). Game-derived packs are not committed, so
//! this runs at prep: `cargo test -p scviewer-core --test flight_match -- --ignored --nocapture`.
//!
//! Gating rows (R1, R2 ±X, R3, R7) must pass; R4–R6 are reported.
#[path = "../../uc-rules/tests/support/data_match.rs"]
mod data_match;
#[path = "../../ucsim/tests/support/flight_session.rs"]
mod flight_session;

use scviewer_core::flight_data::flight;
use uc_pack::{Body, Bundle, Pack};

const HULLS: [&str; 3] = ["CRUS_Starlifter_C2", "DRAK_Golem", "AEGS_Gladius"];

/// The ship's encoded simulation pack: an empty vehicle frame, the real flight and quantum sections, and the inert
/// landing and interior sections a session requires of a ship.
fn pack(f: &uc_pack::flight::Flight, q: &uc_pack::Quantum) -> Vec<u8> {
    let empty = Pack {
        frame: "ship".into(),
        objects: vec![],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    };
    Bundle::merge([
        Bundle::single("ship", Body::Vehicle(empty)),
        Bundle::single("ship", Body::Flight(f.clone())),
        Bundle::single("ship", Body::Quantum(q.clone())),
    ])
    .and_then(|b| uc_rules::landing::with_inert_sections(b).encode())
    .unwrap()
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn reference_model_matches_the_records() {
    let out = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/f2");
    let session = scviewer_core::Session::open(None, Some(&out.join("cache"))).unwrap();
    let mut failed = Vec::new();
    for hull in HULLS {
        let f = flight(&session, hull).unwrap();
        let bytes = pack(&f, &scviewer_core::quantum_data::quantum(&session, hull).unwrap());
        let rows = data_match::run(&f, &mut || {
            let mut d = flight_session::Driver::new(Some(&bytes), [0; 4]);
            Box::new(move |dm: data_match::Demand| {
                let (_, m) = d.tick(dm.linear, dm.angular, dm.mode);
                data_match::Sample {
                    vel: m.vel_v,
                    ang: m.ang_w,
                }
            })
        });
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
