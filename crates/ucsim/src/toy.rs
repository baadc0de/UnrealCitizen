//! The toy session's synthetic content (WP-F1 §1): the `uc-pack` fixtures' vehicle and platform frames as one bundle,
//! so corpus ships reference a real vehicle section, and the synthetic flight section the reference model requires
//! (WP-F4). Content frame 1, at the root's origin, carries the platform environment (derived from the bundle like any
//! pack's), so corpus ships in it have hull contact (WP-F4 §6). Its digest is the toy pack digest.
//!
//! The world toy (WP-F5 §8 "Corpus") is the same bundle plus the `uc-pack` body fixture's world section: a Hurston-like
//! spinning body with its grid and atmosphere, a city on its pole and a hangar. A session whose config names its digest
//! gets it, so the corpus's environment cases run through the same ABI without a pack file; every other case keeps the
//! toy. WP-F5 PR 2 adds a second ship asset to the world toy, the glider (content 1): the synthetic flight section with
//! no thrusters, so the controller can apply nothing (the free-fall and terminal-speed cases).
//!
//! WP-F6 PR 1: every ship carries the `uc-pack` quantum fixture (kind 6, the Golem's drive) beside its flight section,
//! and the world toy's world section is written at schema 3. Where kind 3 mirrors kind 6, the fixtures agree (a test
//! below, before the digests are frozen).
//!
//! WP-F8 PR 1: every vehicle and environment section carries its `interior` section
//! (`uc_rules::interior::with_inert_interiors`: every aperture a `door` with zero clip ticks, empty lists, a bound
//! environment's grid equal to its world frame's), each after the last section of its id; nothing a case can see changes.
//!
//! Review r3 (Astra, P1): the three bundles are checked in as bytes (`crates/ucsim/builtin/*.pack`) and included at
//! build time, so the bootstrap (`uc_get_api`, exempt from the floating-point mode check) and session creation only copy
//! and hash fixed data: no `f32` parse runs at call time, where a caller's mode could change the bytes and a cache would
//! keep them for the process. The generators below are test-only; a test regenerates the bytes and compares them
//! (`UCSIM_BLESS_BUILTIN=1` rewrites the files), so drift fails CI.
use std::sync::{Arc, OnceLock};
use uc_pack::Bundle;
#[cfg(test)]
use uc_pack::{Body, Pack};
use uc_rules::{Content, Requirements};

#[cfg(test)]
fn fixture(json: &str) -> Pack {
    serde_json::from_str(json).expect("the uc-pack fixtures parse")
}
#[cfg(test)]
fn flight() -> uc_pack::Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).expect("the uc-pack flight fixture parses")
}
#[cfg(test)]
/// The quantum section every ship needs (WP-F6 §3): the Golem's drive.
fn quantum() -> uc_pack::Quantum {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).expect("the uc-pack quantum fixture parses")
}
#[cfg(test)]
/// The glider: the synthetic flight section without thrusters (WP-F5 §8 "Free fall").
fn glider() -> Bundle {
    let mut f = flight();
    f.thrusters.clear();
    if let Some(ext) = f.ext.as_mut() {
        ext.thrusters.0.clear();
    }
    Bundle::merge([
        Bundle::single("glider", Body::Vehicle(fixture(include_str!("../../uc-pack/fixtures/vehicle.json")))),
        Bundle::single("glider", Body::Flight(f)),
        Bundle::single("glider", Body::Quantum(quantum())),
    ])
    .expect("the glider merges")
}

#[cfg(test)]
pub(crate) fn bundle() -> Bundle {
    Bundle::merge([
        Bundle::single("vehicle", Body::Vehicle(fixture(include_str!("../../uc-pack/fixtures/vehicle.json")))),
        Bundle::single("vehicle", Body::Flight(flight())),
        Bundle::single("vehicle", Body::Quantum(quantum())),
        Bundle::single("platform", Body::Environment(fixture(include_str!("../../uc-pack/fixtures/platform.json")))),
    ])
    .expect("the toy bundle merges")
}

/// The toy bundle's encoding, generated (test only): the vehicle fixture, then the platform fixture.
#[cfg(test)]
fn generate_toy() -> Vec<u8> {
    uc_rules::interior::with_inert_interiors(bundle()).encode().expect("the toy bundle encodes")
}

/// The encoded toy bundle (`builtin/toy.pack`).
pub fn encoded() -> &'static [u8] {
    include_bytes!("../builtin/toy.pack")
}

/// The world toy's encoding, generated (test only): the toy bundle, the glider, then the body fixture's world section.
#[cfg(test)]
fn generate_world() -> Vec<u8> {
    let world = serde_json::from_str(include_str!("../../uc-pack/fixtures/body.json")).expect("the uc-pack body fixture parses");
    Bundle::merge([bundle(), glider(), Bundle::single("body-route", Body::World(world))])
        .and_then(|b| uc_rules::interior::with_inert_interiors(b).encode())
        .expect("the world toy encodes")
}

/// The encoded world toy (`builtin/world.pack`).
pub fn world_encoded() -> &'static [u8] {
    include_bytes!("../builtin/world.pack")
}

#[cfg(test)]
/// The quantum route fixture's ships (WP-F6 §12 "The route fixture"): the Golem (ordinal 0); its twin with
/// `calibration_delay_us` = 0 in both its kind-3 and kind-6 sections (1); its twin with `jumpRange` = 1,000 km, the
/// `f32` 1,000,000 (2), which kind 3 does not carry.
fn route_ships() -> Bundle {
    let ship = |id: &str, flight: uc_pack::Flight, quantum: uc_pack::Quantum| {
        Bundle::merge([
            Bundle::single(id, Body::Vehicle(fixture(include_str!("../../uc-pack/fixtures/vehicle.json")))),
            Bundle::single(id, Body::Flight(flight)),
            Bundle::single(id, Body::Quantum(quantum)),
        ])
        .expect("a route ship merges")
    };
    let (mut f1, mut q1) = (flight(), quantum());
    f1.quantum.params.calibration_delay_us = 0;
    q1.normal.calibration_delay_us = 0;
    let mut q2 = quantum();
    q2.jump_range = uc_pack::flight::ext::Signed(1_000_000f32.to_bits());
    Bundle::merge([ship("golem", flight(), quantum()), ship("golem-zero-delay", f1, q1), ship("golem-1000km", flight(), q2)])
        .expect("the route ships merge")
}

#[cfg(test)]
/// The hangar environment of `world.json`'s landing area: the platform fixture with the pad pose.
fn hangar() -> Pack {
    let mut hangar = fixture(include_str!("../../uc-pack/fixtures/platform.json"));
    hangar.poses.push(uc_pack::Pose {
        id: "interior/0:a1/pad-guid".into(),
        kind: uc_pack::PoseKind::Pad,
        initial: uc_pack::Transform {
            origin: [0; 3],
            axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]],
        },
        motion: None,
        dimensions_mm: Some([30_000, 30_000, 10_000]),
    });
    hangar
}

/// The route bundle's encoding, generated (test only, WP-F6 §12): the three route ships, `env/station.socpak` (the
/// platform fixture), `env/hangar.socpak` (with the landing area's pad), then `uc-pack/fixtures/route.json`'s world
/// section.
#[cfg(test)]
fn generate_route() -> Vec<u8> {
    let world = serde_json::from_str(include_str!("../../uc-pack/fixtures/route.json")).expect("the uc-pack route fixture parses");
    Bundle::merge([
        route_ships(),
        Bundle::single("env/station.socpak", Body::Environment(fixture(include_str!("../../uc-pack/fixtures/platform.json")))),
        Bundle::single("env/hangar.socpak", Body::Environment(hangar())),
        Bundle::single("route", Body::World(world)),
    ])
    .and_then(|b| uc_rules::interior::with_inert_interiors(b).encode())
    .expect("the route bundle encodes")
}

/// The encoded route bundle (`builtin/route.pack`).
pub fn route_encoded() -> &'static [u8] {
    include_bytes!("../builtin/route.pack")
}

fn digest_of(bytes: &[u8]) -> [u8; 32] {
    *blake3::hash(&bytes[..bytes.len() - 32]).as_bytes()
}

pub fn digest() -> [u8; 32] {
    digest_of(encoded())
}

/// The world toy's pack digest.
pub fn world_digest() -> [u8; 32] {
    digest_of(world_encoded())
}

/// The route bundle's pack digest.
pub fn route_digest() -> [u8; 32] {
    digest_of(route_encoded())
}

pub(crate) fn checked(bytes: &[u8]) -> Arc<Content> {
    let (bundle, digest) = Bundle::decode(bytes).expect("a built-in bundle decodes");
    Arc::new(
        Content::new(bundle, *digest.as_bytes(), &Requirements::rules())
            .expect("a built-in content meets the requirements"),
    )
}

/// The toy content, checked against this build's requirements like any pack.
pub fn content() -> Arc<Content> {
    static CONTENT: OnceLock<Arc<Content>> = OnceLock::new();
    CONTENT.get_or_init(|| checked(encoded())).clone()
}

/// The world toy's content.
pub fn world_content() -> Arc<Content> {
    static CONTENT: OnceLock<Arc<Content>> = OnceLock::new();
    CONTENT.get_or_init(|| checked(world_encoded())).clone()
}

/// The route bundle's content.
pub fn route_content() -> Arc<Content> {
    static CONTENT: OnceLock<Arc<Content>> = OnceLock::new();
    CONTENT.get_or_init(|| checked(route_encoded())).clone()
}

/// The built-in content a pack digest names: the toy's, the world toy's or the route bundle's.
pub fn built_in(pack_digest: &[u8; 32]) -> Option<Arc<Content>> {
    if *pack_digest == digest() {
        Some(content())
    } else if *pack_digest == world_digest() {
        Some(world_content())
    } else if *pack_digest == route_digest() {
        Some(route_content())
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The checked-in bytes are the fixtures encoded now (review r3): a fixture or encoder change that moves them fails
    /// here. `UCSIM_BLESS_BUILTIN=1`, exactly, rewrites the files instead (then rebuild, since they are included at build
    /// time); any other value, or none, checks them (review r4).
    #[test]
    fn the_built_in_bundles_are_the_fixtures_encoded() {
        let dir = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("builtin");
        let bless = std::env::var("UCSIM_BLESS_BUILTIN").as_deref() == Ok("1");
        for (name, checked_in, generated) in [
            ("toy.pack", encoded(), generate_toy()),
            ("world.pack", world_encoded(), generate_world()),
            ("route.pack", route_encoded(), generate_route()),
        ] {
            if bless {
                std::fs::write(dir.join(name), &generated).unwrap();
            } else {
                assert!(checked_in == generated.as_slice(), "builtin/{name} differs from the fixtures; regenerate with UCSIM_BLESS_BUILTIN=1");
            }
        }
        assert!(!bless, "blessed: rebuild and run again without UCSIM_BLESS_BUILTIN=1");
    }

    /// WP-F8 §10 PR 1 ("Fixtures and digests migrate with admission"): each built-in bundle is the bundle before F8
    /// (`builtin/pre-f8/`, the bytes WP-F6 PR 2 checked in) plus one `interior` section per vehicle and environment
    /// section, and nothing else: removing the interiors gives the old sections exactly. Every interior is inert (every
    /// aperture a `door` with zero clip ticks, no playable end, empty lists, no seat), a vehicle's has no grid, and a
    /// bound environment's grid equals its world frame's.
    #[test]
    fn each_built_in_bundle_is_the_old_one_plus_its_interiors() {
        use uc_pack::interior::{ApertureRow, Owner, role};
        for (name, now, before) in [
            ("toy", encoded(), &include_bytes!("../builtin/pre-f8/toy.pack")[..]),
            ("world", world_encoded(), &include_bytes!("../builtin/pre-f8/world.pack")[..]),
            ("route", route_encoded(), &include_bytes!("../builtin/pre-f8/route.pack")[..]),
        ] {
            let (now, _) = Bundle::decode(now).unwrap();
            let (before, _) = Bundle::decode(before).unwrap();
            let kept: Vec<_> = now.sections.iter().filter(|s| s.body.kind() != uc_pack::Kind::Interior).cloned().collect();
            assert_eq!(kept, before.sections, "{name}: the old sections, in order");
            let world = now.sections.iter().find_map(|s| match &s.body {
                Body::World(w) => Some(w),
                _ => None,
            });
            let mut owners = 0;
            for s in &now.sections {
                let (owner, pack) = match &s.body {
                    Body::Vehicle(p) => (Owner::Vehicle, p),
                    Body::Environment(p) => (Owner::Environment, p),
                    _ => continue,
                };
                owners += 1;
                let interior = uc_rules::interior::interior_of(&now, &s.id).unwrap_or_else(|| panic!("{name}: {} has its interior", s.id));
                assert_eq!(interior.owner(), Some(owner));
                assert_eq!(interior.apertures, vec![ApertureRow::fixed(role::DOOR); pack.apertures.len()], "{name}: {}", s.id);
                assert!(interior.lifts.is_empty() && interior.sensors.is_empty() && interior.links.is_empty());
                assert!(interior.ladders.is_empty() && interior.seats.is_empty());
                let frame_grid = world
                    .and_then(|w| w.frames.iter().find(|f| f.environment.as_deref() == Some(s.id.as_str())))
                    .and_then(|f| f.grid.as_ref());
                assert!(uc_rules::interior::same_grid(frame_grid, interior.grid.as_ref()), "{name}: {}", s.id);
                if owner == Owner::Vehicle {
                    assert!(interior.grid.is_none());
                }
            }
            assert_eq!(now.sections.len(), before.sections.len() + owners, "{name}: one interior per owner");
        }
    }

    /// WP-F6 §3 (review r18, finding 1): in every built-in bundle, every ship's kind-3 quantum block equals its kind-6
    /// section where kind 3 mirrors it: the drive and tank, both profiles' F2 fields, the disconnect range and the tank.
    #[test]
    fn every_built_in_ship_has_agreeing_kind_3_and_kind_6_sections() {
        let mut ships = 0;
        for bytes in [encoded(), world_encoded(), route_encoded()] {
            let (bundle, _) = Bundle::decode(bytes).unwrap();
            for s in bundle.sections.iter().filter(|s| s.body.kind() == uc_pack::Kind::Vehicle) {
                let find = |kind| bundle.sections.iter().find(|x| x.id == s.id && x.body.kind() == kind).map(|x| &x.body);
                let (Some(Body::Flight(f)), Some(Body::Quantum(q))) =
                    (find(uc_pack::Kind::Flight), find(uc_pack::Kind::Quantum))
                else {
                    panic!("ship {} lacks a section", s.id)
                };
                let k3 = &f.quantum;
                assert_eq!((&k3.drive, &k3.tank), (&q.drive, &q.tank), "{}", s.id);
                for (a, b, which) in [(&k3.params, &q.normal, "normal"), (&k3.spline, &q.spline, "spline")] {
                    assert_eq!(
                        [a.drive_speed_mm_s, a.engage_speed_mm_s, a.stage_one_accel_mm_s2, a.stage_two_accel_mm_s2, a.spool_up_us, a.cooldown_us, a.calibration_delay_us],
                        [b.drive_speed_mm_s, b.engage_speed_mm_s, b.stage_one_accel_mm_s2, b.stage_two_accel_mm_s2, b.spool_up_us, b.cooldown_us, b.calibration_delay_us],
                        "{} {which}",
                        s.id
                    );
                }
                assert_eq!((k3.disconnect_range_mm, k3.tank_capacity_uscu), (q.disconnect_range_mm, q.tank_capacity_uscu));
                assert_eq!(k3.spline.drive_speed_mm_s, 500_000_000, "the Golem's spline speed in both");
                assert_eq!(k3.params.calibration_delay_us, q.normal.calibration_delay_us, "the zero-delay twin in both");
                ships += 1;
            }
        }
        assert_eq!(ships, 6, "the toy's ship, the world toy's ship and glider, the three route ships");
    }
}
