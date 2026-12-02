//! WP-F5 PR 1's acceptance on real data (ignored; run at prep against the installed LIVE archive):
//! `cargo test -p scviewer-core --test environment_live -- --ignored --nocapture`.
//!
//! The flight sections of the Golem, C2 and Gladius come from the writer (`flight_data::flight`), the route's world
//! from `world_pack::export_world`, and Lorville's XL top hangar from `sim_pack::export`; nothing game-derived is
//! committed. The checks are uc-rules' shared acceptance runs (`uc-rules/tests/support/acceptance.rs`), which the
//! always-on synthetic tests in uc-rules also use:
//! - hover within the lattice: each ship level 100 m above the extracted Lorville pivot (body +Z along the local
//!   radial; a body source with three components), on Hurston's axis at the pivot's height (along −Z), in Lorville's
//!   city frame, and in both hangars (grid sources), for 36,000 ticks under the reference and the substitute model:
//!   pose bit-identical, velocity exactly zero, every axis's applied fraction the hold's compensation;
//! - at identity in Hurston's frame above Lorville (7.38 m/s² on body −X), the outcomes pinned for LIVE
//!   4.10.201.48085: the Golem holds; the C2 and the Gladius are refused the hold and move;
//! - each ship in the 24 axis-aligned orientations at Hurston's quantum arrival radius (1,050 km);
//! - the Golem from 1,050 km out to 2,100 km and back across Hurston's grid edge, once each way;
//! - the XL pad's authored pose carried hangar → city → Hurston → star: bit-identical after one revolution, −90° about
//!   +Z at a quarter.
#[path = "../../uc-rules/tests/support/sim.rs"]
mod sim;
#[path = "../../uc-rules/tests/support/acceptance.rs"]
mod acceptance;

use acceptance::Ship;
use scviewer_core::{flight_data::flight, sim_pack, world_pack};
use std::{path::Path, sync::Arc};
use uc_pack::world::World;
use uc_pack::{Body, Bundle, Pack, PoseKind, Section};
use uc_rules::{Content, Reference, Requirements, Substitute, flight::Quat};

const HULLS: [&str; 3] = ["DRAK_Golem", "CRUS_Starlifter_C2", "AEGS_Gladius"];
/// Whether each ship, in HULLS' order, holds at identity orientation in Hurston's frame 100 m above Lorville's pivot:
/// pinned for LIVE 4.10.201.48085's records (code review r3), not derived from the model's own gravity test, so a
/// regression that made the C2 hold fails here. A new build re-verifies and re-pins them.
const HOLDS_AT_IDENTITY_ABOVE_LORVILLE: [bool; 3] = [true, false, false];

fn session() -> (scviewer_core::Session, World, std::path::PathBuf) {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let session = scviewer_core::Session::open(None, Some(&root.join("cache"))).unwrap();
    let route =
        world_pack::Route::parse(&std::fs::read_to_string(root.join("game/Config/World/phase1-route.json")).unwrap())
            .unwrap();
    let pack = world_pack::export_world(&session, &route, false).unwrap();
    let Body::World(w) = &pack.sections[0].body else { panic!("not a world section") };
    (session, w.clone(), root)
}
/// The world frame whose path below the system root has these names; its content frame is index + 1.
fn frame(w: &World, names: &[&str]) -> u32 {
    let i = w
        .frames
        .iter()
        .position(|f| f.path.iter().skip(1).map(|s| s.name.as_str()).eq(names.iter().copied()))
        .unwrap_or_else(|| panic!("no frame {names:?}"));
    i as u32 + 1
}
const STAR: &[&str] = &["OOC_Stanton"];
const HURSTON: &[&str] = &["OOC_Stanton", "OOC_Stanton_1_Hurston"];
const CITY: &[&str] = &["OOC_Stanton", "OOC_Stanton_1_Hurston", "ObjectContainer_Lorville_City"];
const XL: &[&str] = &[
    "OOC_Stanton",
    "OOC_Stanton_1_Hurston",
    "ObjectContainer_Lorville_City",
    "lorville_sp_ext",
    "4b02b14a-dfae-b58f-c25f-701fde9b74b1",
];
const GG_HANGAR: &[&str] = &["OOC_Stanton", "OOC_Stanton1_L1", "LOC_RR_S1_L1", "44f4f4af-5187-b4e5-1803-d07493c99cbe"];

/// The world without environment bindings or landing areas, except `keep`'s (contact is not under test here).
fn unbound(w: &World, keep: Option<u32>) -> World {
    let mut w = w.clone();
    for (i, f) in w.frames.iter_mut().enumerate() {
        if keep != Some(i as u32 + 1) {
            f.environment = None;
        }
    }
    w.landing_areas.retain(|l| keep == Some(l.frame + 1));
    w
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_ships_hover_hold_turned_and_the_golem_crosses() {
    let (session, w, _) = session();
    let empty = Pack { frame: "ship".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
    let mut sections = vec![];
    for hull in HULLS {
        sections.push(Section::new(hull, Body::Vehicle(empty.clone())));
        sections.push(Section::new(hull, Body::Flight(flight(&session, hull).unwrap())));
        sections.push(Section::new(hull, Body::Quantum(scviewer_core::quantum_data::quantum(&session, hull).unwrap())));
    }
    sections.push(Section::new("phase1", Body::World(unbound(&w, None))));
    let (bundle, digest) = Bundle::decode(&Bundle { sections }.encode().unwrap()).unwrap();
    let c = Arc::new(Content::new(uc_rules::interior::with_inert_interiors(bundle), *digest.as_bytes(), &Requirements::rules()).unwrap());
    let (hurston, city, xl, gg) = (frame(&w, HURSTON), frame(&w, CITY), frame(&w, XL), frame(&w, GG_HANGAR));
    let r_mm = c.body(hurston).unwrap().terrain_radius_um / 1_000;
    // Above Lorville: the extracted city pivot's position in Hurston's frame (the city frame's translation), pushed
    // 100 m radially outward. Off the spin axis, so the sample has three components.
    let pivot_um = c.frame(city).unwrap().translation_um;
    let above_lorville = acceptance::above(pivot_um, 100_000);
    println!("Lorville pivot in Hurston's frame {pivot_um:?} um; the hover point 100 m above it {above_lorville:?} mm");
    // Two orientations there: level (body +Z along the local radial, WP-F5 §3.3's sense of identity: the +Z limit
    // bears g), and identity in Hurston's frame, which leans ~35° (Lorville's latitude) and puts 7.38 m/s² on the
    // body's −X. A ship whose −X limit is smaller (the C2's 5.73 m/s², §3.2) cannot bear that: the exact gravity test
    // refuses the hold, and it is checked to move instead.
    let level = acceptance::level(above_lorville);
    for (ordinal, hull) in HULLS.iter().enumerate() {
        let o = ordinal as u32;
        let mut ships = vec![
            Ship { id: 1, ordinal: o, frame: hurston, pos_mm: [0, 0, r_mm + 866_000], q: [0; 4] },
            Ship { id: 2, ordinal: o, frame: city, pos_mm: [0, 0, 100_000], q: [0; 4] },
            Ship { id: 3, ordinal: o, frame: xl, pos_mm: [0, 0, 10_000], q: [0; 4] },
            Ship { id: 4, ordinal: o, frame: gg, pos_mm: [0, 0, 10_000], q: [0; 4] },
            Ship { id: 5, ordinal: o, frame: hurston, pos_mm: above_lorville, q: level },
        ];
        let tilted = Ship { id: 6, ordinal: o, frame: hurston, pos_mm: above_lorville, q: [0; 4] };
        let g_above = {
            let probe = acceptance::hold::<Reference>(c.clone(), &ships[4..5], &[], 1);
            probe[0]
        };
        acceptance::assert_radial(g_above, above_lorville, -9_810_000);
        let identity_holds = HOLDS_AT_IDENTITY_ABOVE_LORVILLE[ordinal];
        // The model's exact gravity test agrees with the pin (a consistency check, not the expectation).
        assert_eq!(acceptance::bears(&c, o, [0; 4], g_above), identity_holds, "{hull}");
        if identity_holds {
            ships.push(tilted);
        } else {
            let v = acceptance::does_not_hold::<Reference>(c.clone(), &tilted, 60);
            println!("{hull}: at identity in Hurston's frame above Lorville it cannot bear g; after 60 ticks it moves at {v:?} v-units");
        }
        let g = acceptance::hold::<Reference>(c.clone(), &ships, &[], 36_000);
        assert_eq!((g[0], g[2], g[3]), ([0, 0, -9_810_000], [0, 0, -9_810_000], [0, 0, -9_810_000]));
        assert_eq!(g[4], g_above);
        acceptance::hold::<Substitute>(c.clone(), &ships, &[], 36_000);
        println!(
            "{hull}: holds 36,000 ticks, all axes' fractions checked: 100 m above Lorville's pivot level{} (sample {:?}), on Hurston's axis, in the city frame (sample {:?}) and both hangars",
            if identity_holds { " and at identity" } else { "" },
            g[4],
            g[1]
        );
        let g = acceptance::every_orientation_holds::<Reference>(c.clone(), o, hurston, [1_050_000_000, 0, 0], 600);
        assert_eq!(g, [-1_801_837, 0, 0]);
        println!("{hull}: holds in all 24 axis-aligned orientations at 1,050 km ({g:?} µm/s²)");
    }
    let star = frame(&w, STAR);
    let (exit, entry) = acceptance::round_trip(c, 0, hurston, star, [1_050_000_000, 0, 0], 2_100_000_000_000);
    println!("DRAK_Golem: 1,050 km -> 2,100 km and back: exit at tick {exit}, entry at tick {entry}");
}

/// The rotation matrix's quaternion `(x, y, z, w)` at 2³⁰, as `UC_CREATE` carries it (columns in ppm, unit scale).
fn quaternion(axes: [[i32; 3]; 3]) -> [i32; 4] {
    let m: [[f64; 3]; 3] = std::array::from_fn(|r| std::array::from_fn(|c| f64::from(axes[c][r]) / 1e6));
    let t = m[0][0] + m[1][1] + m[2][2];
    let q = if t > 0.0 {
        let s = (t + 1.0).sqrt() * 2.0;
        [(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25 * s]
    } else if m[0][0] > m[1][1] && m[0][0] > m[2][2] {
        let s = (1.0 + m[0][0] - m[1][1] - m[2][2]).sqrt() * 2.0;
        [0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s]
    } else if m[1][1] > m[2][2] {
        let s = (1.0 + m[1][1] - m[0][0] - m[2][2]).sqrt() * 2.0;
        [(m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s]
    } else {
        let s = (1.0 + m[2][2] - m[0][0] - m[1][1]).sqrt() * 2.0;
        [(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[1][0] - m[0][1]) / s]
    };
    Quat::normalise(q).unwrap().0
}

#[test]
#[ignore = "reads the installed LIVE archive"]
fn live_the_xl_pad_returns_after_one_rotation() {
    let (session, w, _) = session();
    let xl = frame(&w, XL);
    let l = w.landing_areas.iter().find(|l| l.frame + 1 == xl).expect("the XL landing area").clone();
    let env = sim_pack::export(&session, &l.environment).unwrap();
    let Body::Environment(pack) = &env.body else { panic!("not an environment section") };
    let pad = pack.poses.iter().find(|p| p.id == l.pad).expect("the XL pad pose").clone();
    assert_eq!(pad.kind, PoseKind::Pad);
    let q = quaternion(pad.initial.axes);
    println!("XL pad {}: origin {:?} mm, axes {:?} ppm, quaternion {q:?}", pad.id, pad.initial.origin, pad.initial.axes);
    let bundle = Bundle { sections: vec![env, Section::new("phase1", Body::World(unbound(&w, Some(xl))))] };
    let (bundle, digest) = Bundle::decode(&bundle.encode().unwrap()).unwrap();
    let none = Requirements { ship: vec![], environment: vec![], session: vec![] };
    let c = Arc::new(Content::new(bundle, *digest.as_bytes(), &none).unwrap());
    let pos = uc_rules::position::from_mm(pad.initial.origin.map(i64::from));
    let (star_pos, star_q) = acceptance::pad_returns(&c, xl, frame(&w, HURSTON), frame(&w, STAR), pos, q);
    println!("XL pad in the star frame at q(0): {star_pos:?} s-units, {star_q:?}; returns bit-identically at 535,680");
}
