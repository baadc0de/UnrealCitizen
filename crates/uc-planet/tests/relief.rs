//! The eroded ground follows the body's dimensions and relief scale.
use std::sync::Arc;
use uc_planet::{Body, Pieces, Planet, PostAddr};

#[test]
fn zero_relief_stands_at_sea_level() {
    let body = Body {
        id: 2,
        radius_m: 100_000,
        sea_mm: 12_345,
        relief_q16: 0,
    };
    let planet = Planet::new(1, body, Arc::new(Pieces::sample()), 1).unwrap();
    assert_eq!(planet.k(), 18);
    let at = PostAddr::new(body.id, 0, planet.k(), 1, 2);
    assert_eq!(planet.post(at, planet.k()).height_mm, body.sea_mm);
}
