//! WP-F5 PR 2's acceptance on real data (ignored; run at prep against the installed LIVE archive):
//! `cargo test -p scviewer-core --test aero_live -- --ignored --nocapture`.
//!
//! The flight sections of the Golem, C2 and Gladius come from the writer (`flight_data::flight`, flight schema 2), the
//! route's world (Hurston) from `world_pack::export_world`; nothing game-derived is committed. The checks are uc-rules'
//! shared runs (`uc-rules/tests/support/aero_acceptance.rs` with the independent oracles of `aero_oracle.rs`), which
//! the always-on synthetic tests also use:
//! - each ship admitted by the rules (§5.3's coefficient and curve admission, the C2's and the Gladius's curves
//!   included), its U leaves in ppm equal to an independent integer conversion, each curve's segments listed with the
//!   ones that rely on `b² ≤ a c`;
//! - free fall (F0 acceptance): each ship's records with no thrusters, level and at rest 1 km above Hurston's datum on
//!   its +Z axis, falls to the datum within the predicted budget of the unquantised trajectory at every tick;
//! - terminal speed at the datum, 1 km and 9 km: one tick's change within the rounding budget;
//! - the hold in air: each ship at its SCM target, level, 1 km up, holds 600 ticks with the aerodynamic compensation as
//!   its applied fractions (all three boxes bear the lift and drag there, LIVE 4.10.201.48085).
#[path = "../../uc-rules/tests/support/sim.rs"]
mod sim;
#[path = "../../uc-rules/tests/support/aero_oracle.rs"]
mod oracle;
#[path = "../../uc-rules/tests/support/aero_acceptance.rs"]
mod aero_acceptance;

use scviewer_core::{flight_data::flight, world_pack};
use std::{path::Path, sync::Arc};
use uc_pack::world::World;
use uc_pack::{Body, Bundle, Pack, Section};
use uc_rules::{Content, Reference, Requirements, flight::aero::Aero};

const HULLS: [&str; 3] = ["DRAK_Golem", "CRUS_Starlifter_C2", "AEGS_Gladius"];
const HURSTON: &[&str] = &["OOC_Stanton", "OOC_Stanton_1_Hurston"];

fn session() -> (scviewer_core::Session, World) {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let session = scviewer_core::Session::open(None, Some(&root.join("cache"))).unwrap();
    let route =
        world_pack::Route::parse(&std::fs::read_to_string(root.join("game/Config/World/phase1-route.json")).unwrap())
            .unwrap();
    let pack = world_pack::export_world(&session, &route, false).unwrap();
    let Body::World(w) = &pack.sections[0].body else { panic!("not a world section") };
    let mut w = w.clone();
    // Contact is not under test: no environment bindings or landing areas.
    for f in &mut w.frames {
        f.environment = None;
    }
    w.landing_areas.clear();
    (session, w)
}
fn frame(w: &World, names: &[&str]) -> u32 {
    w.frames.iter().position(|f| f.path.iter().skip(1).map(|s| s.name.as_str()).eq(names.iter().copied())).unwrap() as u32 + 1
}

/// The three ships (ordinals 0–2) and their gliders (3–5), with the route's world.
fn content(session: &scviewer_core::Session, w: &World) -> (Arc<Content>, Vec<uc_pack::flight::Flight>) {
    let empty = |id: &str| Pack { frame: id.into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
    let flights: Vec<_> = HULLS.iter().map(|h| flight(session, h).unwrap()).collect();
    let mut sections = vec![];
    let drives: Vec<_> = HULLS.iter().map(|h| scviewer_core::quantum_data::quantum(session, h).unwrap()).collect();
    for ((hull, f), q) in HULLS.iter().zip(&flights).zip(&drives) {
        sections.push(Section::new(*hull, Body::Vehicle(empty(hull))));
        sections.push(Section::new(*hull, Body::Flight(f.clone())));
        sections.push(Section::new(*hull, Body::Quantum(q.clone())));
    }
    for ((hull, f), q) in HULLS.iter().zip(&flights).zip(&drives) {
        let id = format!("{hull}_glider");
        sections.push(Section::new(&id, Body::Vehicle(empty(&id))));
        sections.push(Section::new(&id, Body::Flight(aero_acceptance::glider(f.clone()))));
        sections.push(Section::new(&id, Body::Quantum(q.clone())));
    }
    sections.push(Section::new("phase1", Body::World(w.clone())));
    let (bundle, digest) = Bundle::decode(&Bundle { sections }.encode().unwrap()).unwrap();
    let c = Arc::new(Content::new(uc_rules::interior::with_inert_interiors(bundle), *digest.as_bytes(), &Requirements::rules()).unwrap());
    (c, flights)
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_ships_are_admitted_with_their_curves() {
    let (session, w) = session();
    let (c, flights) = content(&session, &w);
    uc_rules::Rules::<Reference>::new(&c).expect("the three ships and their gliders are admitted");
    for (hull, f) in HULLS.iter().zip(&flights) {
        let a = Aero::admit(f).unwrap();
        let k = oracle::Coeffs::of(f);
        assert_eq!(
            (a.max_pitch_lift, a.max_yaw_lift, a.max_pitch_drag, a.max_yaw_drag, a.induced_factor),
            (k.max_pitch_lift, k.max_yaw_lift, k.max_pitch_drag, k.max_yaw_drag, k.k),
            "{hull}: row F5-9 against an integer conversion"
        );
        println!(
            "{hull}: base lift {} drag {} ppm; max pitch/yaw lift {}/{}, drag {}/{}; k {}; multipliers {}/{}; gear {}; mass {} g",
            a.base_lift, a.base_drag, a.max_pitch_lift, a.max_yaw_lift, a.max_pitch_drag, a.max_yaw_drag, a.induced_factor,
            a.lift_multiplier, a.drag_multiplier, a.landing_gear_drag, a.mass_g
        );
        for (name, curve, want) in [
            ("pitchLift", &a.pitch_lift, &k.pitch_lift),
            ("invertedPitchLift", &a.inverted_pitch_lift, &k.inverted_pitch_lift),
            ("yawLift", &a.yaw_lift, &k.yaw_lift),
            ("pitchDrag", &a.pitch_drag, &k.pitch_drag),
            ("yawDrag", &a.yaw_drag, &k.yaw_drag),
        ] {
            assert_eq!(&curve.points, want, "{hull} {name}");
            let crossed: Vec<usize> = (0..curve.knots() - 1)
                .filter(|&s| {
                    let p = curve.segment_x(s);
                    p[2] < p[1]
                })
                .collect();
            let knots: Vec<[i64; 2]> = curve.points.iter().skip(1).step_by(3).copied().collect();
            println!("{hull} {name}: {} points, knots {knots:?}; segments relying on b² ≤ ac: {crossed:?}", curve.points.len());
        }
    }
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_free_fall_terminal_speed_and_the_hold_in_air() {
    let (session, w) = session();
    let (c, _) = content(&session, &w);
    let hurston = frame(&w, HURSTON);
    for (i, hull) in HULLS.iter().enumerate() {
        let r = aero_acceptance::free_fall(c.clone(), 3 + i as u32, hurston, 1_000_000);
        println!(
            "{hull}: free fall from 1 km: {} ticks to the datum, final speed {:.4} m/s, largest error {:.0} v-units (budget at the end {:.0})",
            r.ticks, r.final_speed_m_s, r.max_error_v, r.budget_v
        );
        for h_mm in [0, 1_000_000, 9_000_000] {
            let (vt, change) = aero_acceptance::terminal_tick(c.clone(), 3 + i as u32, hurston, h_mm);
            println!("{hull}: terminal speed at {} m {vt:.4} m/s; one tick changed it by {change} v-units", h_mm / 1_000);
        }
    }
    for (i, hull) in HULLS.iter().enumerate() {
        aero_acceptance::hold_in_air(c.clone(), i as u32, hurston, 1_000_000, 600);
        println!("{hull}: holds 600 ticks at its SCM target, level, 1 km up, the aerodynamic compensation applied");
    }
}
