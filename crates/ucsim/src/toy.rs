//! The toy session's synthetic content (WP-F1 §1): the `uc-pack` fixtures' vehicle and platform frames as one bundle,
//! so corpus ships reference a real vehicle section, and the synthetic flight section the reference model requires
//! (WP-F4). Content frame 1, at the root's origin, carries the platform environment, so corpus ships in it have hull
//! contact (WP-F4 §6). Its digest is the toy pack digest.
use std::sync::{Arc, OnceLock};
use uc_pack::{Body, Bundle, Pack};
use uc_rules::{Content, ContentFrame, Requirements};

fn fixture(json: &str) -> Pack {
    serde_json::from_str(json).expect("the uc-pack fixtures parse")
}

/// The encoded toy bundle: the vehicle fixture, then the platform fixture.
pub fn encoded() -> &'static [u8] {
    static BYTES: OnceLock<Vec<u8>> = OnceLock::new();
    BYTES.get_or_init(|| {
        Bundle::merge([
            Bundle::single(
                "vehicle",
                Body::Vehicle(fixture(include_str!("../../uc-pack/fixtures/vehicle.json"))),
            ),
            Bundle::single(
                "vehicle",
                Body::Flight(
                    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json"))
                        .expect("the uc-pack flight fixture parses"),
                ),
            ),
            Bundle::single(
                "platform",
                Body::Environment(fixture(include_str!("../../uc-pack/fixtures/platform.json"))),
            ),
        ])
        .and_then(|b| b.encode())
        .expect("the toy bundle encodes")
    })
}

pub fn digest() -> [u8; 32] {
    *blake3::hash(&encoded()[..encoded().len() - 32]).as_bytes()
}

/// The toy content, checked against this build's requirements like any pack.
pub fn content() -> Arc<Content> {
    static CONTENT: OnceLock<Arc<Content>> = OnceLock::new();
    CONTENT
        .get_or_init(|| {
            let (bundle, digest) = Bundle::decode(encoded()).expect("the toy bundle decodes");
            Arc::new(
                Content::new(
                    bundle,
                    *digest.as_bytes(),
                    &Requirements::rules(),
                    vec![ContentFrame {
                        id: 1,
                        parent: 0,
                        translation_mm: [0; 3],
                        environment: Some(0),
                    }],
                )
                .expect("the toy content meets the requirements"),
            )
        })
        .clone()
}
