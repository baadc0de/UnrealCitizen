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
use std::sync::{Arc, OnceLock};
use uc_pack::{Body, Bundle, Pack};
use uc_rules::{Content, Requirements};

fn fixture(json: &str) -> Pack {
    serde_json::from_str(json).expect("the uc-pack fixtures parse")
}
fn flight() -> uc_pack::Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).expect("the uc-pack flight fixture parses")
}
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
    ])
    .expect("the glider merges")
}

pub(crate) fn bundle() -> Bundle {
    Bundle::merge([
        Bundle::single("vehicle", Body::Vehicle(fixture(include_str!("../../uc-pack/fixtures/vehicle.json")))),
        Bundle::single("vehicle", Body::Flight(flight())),
        Bundle::single("platform", Body::Environment(fixture(include_str!("../../uc-pack/fixtures/platform.json")))),
    ])
    .expect("the toy bundle merges")
}

/// The encoded toy bundle: the vehicle fixture, then the platform fixture.
pub fn encoded() -> &'static [u8] {
    static BYTES: OnceLock<Vec<u8>> = OnceLock::new();
    BYTES.get_or_init(|| bundle().encode().expect("the toy bundle encodes"))
}

/// The encoded world toy: the toy bundle, the glider, then the body fixture's world section.
pub fn world_encoded() -> &'static [u8] {
    static BYTES: OnceLock<Vec<u8>> = OnceLock::new();
    BYTES.get_or_init(|| {
        let world = serde_json::from_str(include_str!("../../uc-pack/fixtures/body.json"))
            .expect("the uc-pack body fixture parses");
        Bundle::merge([bundle(), glider(), Bundle::single("body-route", Body::World(world))])
            .and_then(|b| b.encode())
            .expect("the world toy encodes")
    })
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

/// The built-in content a pack digest names: the toy's or the world toy's.
pub fn built_in(pack_digest: &[u8; 32]) -> Option<Arc<Content>> {
    if *pack_digest == digest() {
        Some(content())
    } else if *pack_digest == world_digest() {
        Some(world_content())
    } else {
        None
    }
}
