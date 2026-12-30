//! One line over nodes, storm lists, strikes and samples, equal on every system.
use super::Weather;
use crate::{
    PostAddr,
    hash::mix,
    sky::{Body, Fall, KEYFRAME_TICKS, Sky, StormKind},
};

/// The start of a session at tick 0, an hour later, and a session that takes its start label from the wall clock.
const KEYFRAMES: [u32; 3] = [0, 61, 29_900_000];
/// Nodes a side of the squares, one a face, level and keyframe.
const SQUARE: u32 = 12;

pub(in crate::sky) fn witness() -> String {
    let bodies = [
        Body {
            id: 2,
            radius_m: 100_000,
            fall: Fall::Dust,
            storm_rate_q8: 256,
        },
        Body {
            id: 3,
            radius_m: 1_000_000,
            fall: Fall::Water,
            storm_rate_q8: 384,
        },
    ];
    let weather = Weather::new(0x7C3A_91E5_0000_0001, &bodies).unwrap();
    let hasher =
        |part: &str| blake3::Hasher::new_derive_key(&format!("UnrealCitizen sky v1 {part}"));
    let [mut nodes, mut storms, mut strikes, mut samples] =
        ["nodes", "storms", "strikes", "samples"].map(hasher);
    let (mut square, mut live, mut flashes) = (vec![], vec![], vec![]);
    for body in bodies {
        let side = weather.nodes_a_side(body.id);
        let line = side.ilog2() as u8;
        for keyframe in KEYFRAMES {
            for (face, level) in (0..6).flat_map(|face| [(face, 0), (face, 2)]) {
                let z = mix(u64::from(keyframe) << 8 | u64::from(face) << 4 | u64::from(level));
                let room = u64::from(side - ((SQUARE - 1) << level)) + 1;
                // Every other square lies on an edge.
                let i = if face % 2 == 0 { 0 } else { z % room };
                let first = PostAddr::new(body.id, face, line, i as u32, ((z >> 32) % room) as u32);
                weather.nodes(first, [SQUARE; 2], level, keyframe, &mut square);
                for node in &square {
                    nodes.update(&node.to_bytes());
                }
            }
            weather.storms(body.id, keyframe, &mut live);
            for storm in &live {
                storms.update(&storm.id.0.to_le_bytes());
                storms.update(&storm.born.to_le_bytes());
                storms.update(&storm.life_ticks.to_le_bytes());
                storm.place.iter().for_each(|c| {
                    storms.update(&c.to_le_bytes());
                });
                storm.velocity.iter().for_each(|c| {
                    storms.update(&c.to_le_bytes());
                });
                storms.update(&storm.radius_m.to_le_bytes());
                storms.update(&[storm.kind as u8, storm.strength]);
                weather.strikes(storm.id, keyframe, &mut flashes);
                for flash in &flashes {
                    strikes.update(&flash.tick.to_le_bytes());
                    flash.place.iter().for_each(|c| {
                        strikes.update(&c.to_le_bytes());
                    });
                    strikes.update(&[flash.strength]);
                }
            }
            // Samples under the first cells, 100 to 1,600 m above the reference sphere.
            for (n, storm) in live
                .iter()
                .filter(|s| s.kind == StormKind::Cell)
                .take(16)
                .enumerate()
            {
                let far = (i64::from(body.radius_m) + 100 + 100 * n as i64) << 10;
                let place = storm.place.map(|c| (i64::from(c) * far) >> 30);
                let spot = weather.spot(body.id, place);
                let corners = weather.corners(spot.node, keyframe);
                let tick = u64::from(keyframe) * KEYFRAME_TICKS + 211 * n as u64;
                let s = weather.sample(&corners, &spot, place, tick);
                let [x, y, z] = s.wind;
                for value in [
                    x,
                    y,
                    z,
                    s.cover_low,
                    s.cover_high,
                    s.storminess,
                    s.base_m,
                    s.top_m,
                    s.rain,
                    s.visibility_m,
                    s.temperature,
                ] {
                    samples.update(&value.to_le_bytes());
                }
            }
        }
    }
    let short = |hash: blake3::Hasher| hash.finalize().to_hex()[..32].to_string();
    format!(
        "sky v1 nodes={} storms={} strikes={} samples={}",
        short(nodes),
        short(storms),
        short(strikes),
        short(samples)
    )
}
