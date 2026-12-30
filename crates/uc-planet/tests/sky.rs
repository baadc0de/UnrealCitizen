//! The weather is the same however it is asked for, moves evenly, and has the bytes that both systems agreed on.
use std::collections::HashMap;

use uc_planet::{
    PostAddr, owner,
    sky::{Body, Fall, KEYFRAME_TICKS, Node, Sky, SkyNode, Storm, StormKind, v1::Weather, witness},
};

const SEED: u64 = 0x7C3A_91E5_0000_0001;
const BIG: Body = Body {
    id: 3,
    radius_m: 1_000_000,
    fall: Fall::Water,
    storm_rate_q8: 256,
};
const MOON: Body = Body {
    id: 2,
    radius_m: 100_000,
    fall: Fall::Dust,
    storm_rate_q8: 256,
};
/// Level of the lattice on which the finest nodes of the big body lie, and nodes a side.
const LINE: u8 = 9;
const SIDE: u32 = 1 << LINE;
/// A keyframe of a session that takes its start label from the wall clock.
const TODAY: u32 = 29_900_000;

fn weather() -> Weather {
    Weather::new(SEED, &[MOON, BIG]).unwrap()
}

fn node(face: u8, i: u32, j: u32) -> SkyNode {
    PostAddr::new(BIG.id, face, LINE, i, j)
}

fn batch(
    weather: &Weather,
    first: SkyNode,
    count: [u32; 2],
    level: u8,
    keyframe: u32,
) -> Vec<Node> {
    let mut out = vec![];
    weather.nodes(first, count, level, keyframe, &mut out);
    out
}

/// Every storm of a keyframe by its id.
fn storms(weather: &Weather, body: u8, keyframe: u32) -> HashMap<u64, Storm> {
    let mut out = vec![];
    weather.storms(body, keyframe, &mut out);
    out.into_iter().map(|s| (s.id.0, s)).collect()
}

#[test]
fn pinned() {
    // Another line is another version of the weather: every stored picture and forecast is void.
    assert_eq!(
        witness(),
        "sky v1 nodes=10b9d04791c210c877df82a5375e9d05 storms=aee969a5112d02716cc498268761e4b9 \
         strikes=af28a4bf4d9103a8ebbc0ccb3fa5215f samples=a41c8a66ee19f4b8bb7cbcbcf5387ddf"
    );
}

/// A node alone and the same node of a batch, on a large and a small body, and an edge node from every face that holds it.
#[test]
fn alone_in_a_batch_and_over_an_edge() {
    let weather = weather();
    for (body, level, keyframe) in [
        (BIG, 0, TODAY),
        (BIG, 2, 77),
        (BIG, 4, 5_000),
        (MOON, 0, TODAY),
        (MOON, 1, 5_000),
    ] {
        let side = weather.nodes_a_side(body.id);
        for face in 0..6 {
            let from = side - (20 << level);
            let at = |i, j| PostAddr::new(body.id, face, side.ilog2() as u8, i, j);
            let nodes = batch(&weather, at(from, from), [21, 21], level, keyframe);
            for (n, &in_batch) in nodes.iter().enumerate() {
                let line = |n: u32| from + (n << level);
                let at = at(line(n as u32 % 21), line(n as u32 / 21));
                assert_eq!(weather.node(owner(at), level, keyframe), in_batch, "{at:?}");
            }
        }
    }
}

/// Somebody who comes late sees what those see who were there: nothing is carried from one keyframe to the next.
#[test]
fn late_join() {
    let there = weather();
    let first = node(4, 100, 200);
    for keyframe in (TODAY..TODAY + 600).step_by(20) {
        batch(&there, first, [8, 8], 0, keyframe);
    }
    let late = weather();
    let now = TODAY + 600;
    assert_eq!(
        batch(&there, first, [32, 32], 0, now),
        batch(&late, first, [32, 32], 0, now)
    );
    assert_eq!(storms(&there, BIG.id, now), storms(&late, BIG.id, now));
}

fn unit(place: [i32; 3]) -> [f64; 3] {
    place.map(|c| f64::from(c) / f64::from(1 << 30))
}

/// Metres between two places on a body.
fn apart(body: Body, p: [i32; 3], q: [i32; 3]) -> f64 {
    let (p, q) = (unit(p), unit(q));
    let squares: f64 = (0..3).map(|x| (p[x] - q[x]).powi(2)).sum();
    squares.sqrt() * f64::from(body.radius_m)
}

/// A storm moves from minute to minute at the speed in its passport, also when it goes round a small body more than
/// once, and its lightning strikes within its radius and the minute.
#[test]
fn storms_travel() {
    let weather = weather();
    let mut strikes = vec![];
    for body in [MOON, BIG] {
        let now = storms(&weather, body.id, TODAY);
        let next = storms(&weather, body.id, TODAY + 1);
        assert!(now.keys().filter(|id| next.contains_key(id)).count() * 10 > now.len() * 9);
        for (id, storm) in &now {
            if let Some(later) = next.get(id) {
                let squares = storm.velocity.map(|c| f64::from(c).powi(2));
                let way = squares.iter().sum::<f64>().sqrt() * 0.6;
                let moved = apart(body, storm.place, later.place);
                assert!((moved - way).abs() < 12.0, "{moved} {way} {storm:?}");
                let kept = |s: &Storm| (s.kind, s.born, s.life_ticks);
                assert_eq!(kept(later), kept(storm));
            }
            weather.strikes(storm.id, TODAY, &mut strikes);
            assert!(storm.kind == StormKind::Cell || strikes.is_empty());
            for flash in &strikes {
                let far = apart(body, storm.place, flash.place);
                assert!(far <= f64::from(storm.radius_m) + 1.0);
                assert_eq!(flash.tick / KEYFRAME_TICKS, u64::from(TODAY));
            }
        }
    }
}

/// The nodes show a storm where its passport says it is, at 3 km and at 12 km: the middle of the stormiest nodes round
/// it lies within one node, for a wide low within a sixteenth of its radius.
#[test]
fn passports() {
    let weather = weather();
    let now = storms(&weather, BIG.id, TODAY);
    let mut seen = [0; 2];
    for storm in now.values().filter(|s| s.strength >= 150) {
        let place = unit(storm.place).map(|u| (u * f64::from(BIG.radius_m) * 1024.0) as i64);
        let (_, face, _, i, j) = weather.spot(BIG.id, place).node.parts();
        let clear = storm.radius_m + 60_000;
        let alone = now
            .values()
            .all(|s| s.id == storm.id || apart(BIG, s.place, storm.place) > f64::from(clear));
        for level in [0, 2] {
            let spacing = 3_068 << level;
            let half = storm.radius_m.div_ceil(spacing);
            // (one square of nodes holds only one face)
            let room = (half + 1) << level;
            if !alone || [i, j].iter().any(|x| !(room..SIDE - room).contains(x)) {
                continue;
            }
            seen[storm.kind as usize] += 1;
            let first = [i, j].map(|x| ((x >> level) - half) << level);
            let side = 2 * half + 1;
            let from = node(face, first[0], first[1]);
            let nodes = batch(&weather, from, [side; 2], level, TODAY);
            let most = nodes.iter().map(|n| n.storminess).max().unwrap();
            let mut middle = [0.0; 3];
            for (n, _) in (0..).zip(&nodes).filter(|(_, n)| n.storminess + 2 >= most) {
                let line = |first: u32, n: u32| first + (n << level);
                let at = node(face, line(first[0], n % side), line(first[1], n / side));
                for (sum, c) in middle.iter_mut().zip(at.direction()) {
                    *sum += c;
                }
            }
            let far = middle.iter().map(|c| c * c).sum::<f64>().sqrt();
            let middle = middle.map(|c| (c / far * f64::from(1 << 30)) as i32);
            let off = apart(BIG, middle, storm.place);
            assert!(
                off < f64::from(spacing.max(storm.radius_m / 16)),
                "{off} {level} {storm:?}"
            );
        }
    }
    assert!(seen[0] > 1 && seen[1] > 10, "{seen:?}");
}

/// Body and seed reach every draw, and a higher rate adds storms to the ones that were there.
#[test]
fn bodies_seeds_and_rates_differ() {
    let twin = Body { id: 4, ..BIG };
    let both = Weather::new(SEED, &[BIG, twin]).unwrap();
    let other = Weather::new(SEED + 1, &[BIG]).unwrap();
    let double = Weather::new(
        SEED,
        &[Body {
            storm_rate_q8: 512,
            ..BIG
        }],
    )
    .unwrap();
    let places = |s: HashMap<u64, Storm>| {
        s.into_values()
            .map(|s| (s.place, s))
            .collect::<HashMap<_, _>>()
    };
    let big = places(storms(&both, BIG.id, TODAY));
    for others in [storms(&both, twin.id, TODAY), storms(&other, BIG.id, TODAY)] {
        assert!(places(others).keys().all(|place| !big.contains_key(place)));
    }
    let more = places(storms(&double, BIG.id, TODAY));
    assert!(
        more.len() > big.len() * 3 / 2
            && big
                .iter()
                .all(|(place, storm)| more.get(place) == Some(storm))
    );
    let nodes = |weather: &Weather, body| {
        batch(
            weather,
            PostAddr::new(body, 2, LINE, 0, 0),
            [33, 33],
            4,
            TODAY,
        )
    };
    let big = nodes(&both, BIG.id);
    for others in [nodes(&both, twin.id), nodes(&other, BIG.id)] {
        let same = |get: fn(&Node) -> i32| {
            big.iter()
                .zip(&others)
                .filter(|(p, q)| get(p) == get(q))
                .count()
        };
        assert!(same(|n| n.wind_low[0].into()) < 100 && same(|n| n.temperature.into()) < 200);
        assert!(same(|n| i32::from(n.cover_low) << 8 | i32::from(n.cover_high)) < 300);
    }
}

/// No hour is cloudier than the others: the copies of the noise do not pulse. Measured over these 48 h: within 9 %.
#[test]
fn cover_stays_level() {
    let weather = weather();
    let hours: Vec<f64> = (0..=48)
        .map(|hour| {
            let faces = (0..6)
                .flat_map(|face| batch(&weather, node(face, 0, 0), [32, 32], 4, TODAY + 60 * hour));
            faces
                .map(|n| f64::from(n.cover_low) + f64::from(n.cover_high))
                .sum()
        })
        .collect();
    let mean = hours.iter().sum::<f64>() / hours.len() as f64;
    for (hour, cover) in hours.iter().enumerate() {
        assert!(
            (cover / mean - 1.0).abs() < 0.15,
            "hour {hour}: {cover} of {mean}"
        );
    }
    for pair in hours.windows(2) {
        assert!((pair[1] - pair[0]).abs() < 0.05 * mean, "{pair:?}");
    }
}

/// Steps of the wind with its gusts, in mm/s: over one tick at a place, and over one metre along each axis.
const TICK_STEP: f64 = 100.0;
const METRE_STEP: f64 = 300.0;

#[test]
fn wind_is_smooth() {
    let weather = weather();
    let (mut tick_most, mut metre_most) = (0f64, 0f64);
    let at = |place: [i64; 3], tick: u64| {
        let spot = weather.spot(BIG.id, place);
        let corners = weather.corners(spot.node, (tick / KEYFRAME_TICKS) as u32);
        weather.sample(&corners, &spot, place, tick).wind
    };
    let step = |p: [i32; 3], q: [i32; 3]| {
        (0..3)
            .map(|x| f64::from(p[x] - q[x]).powi(2))
            .sum::<f64>()
            .sqrt()
    };
    let mut live = vec![];
    weather.storms(BIG.id, TODAY, &mut live);
    // Under storms and between them, on edges and corners of the faces, at every kind of height and across keyframes.
    for n in 0..3_000u32 {
        let up = if n % 2 == 0 {
            live[n as usize % live.len()]
                .place
                .map(|c| f64::from(c) / f64::from(1 << 30))
        } else {
            let line = |x: u32| if n % 16 == 1 { 0 } else { x % SIDE };
            node((n % 6) as u8, line(n * 7919), n * 104_729 % SIDE).direction()
        };
        let height = [1.0, 12.0, 95.0, 640.0, 3_100.0, 9_000.0][n as usize % 6];
        let place = up.map(|c| (c * (f64::from(BIG.radius_m) + height) * 1024.0) as i64);
        let tick = (u64::from(TODAY) + 1) * KEYFRAME_TICKS - u64::from(n % 3) * 1_201;
        let here = at(place, tick);
        tick_most = tick_most.max(step(here, at(place, tick - 1)));
        for x in 0..3 {
            let mut beside = place;
            beside[x] += 1024;
            metre_most = metre_most.max(step(here, at(beside, tick)));
        }
    }
    println!("wind changes by up to {tick_most:.0} mm/s a tick and {metre_most:.0} mm/s a metre");
    assert!(
        tick_most < TICK_STEP && metre_most < METRE_STEP,
        "{tick_most} {metre_most}"
    );
}

/// The rain of 2,000 hours against the climate, belt by belt.
#[test]
#[ignore = "2,000 hours of the whole big body: one to two minutes"]
fn mean_rain_follows_the_climate() {
    let weather = weather();
    const ROWS: usize = 12;
    let mut rows = [[0f64; 3]; ROWS];
    for face in 0..6 {
        for hour in 0..2_000 {
            let nodes = batch(&weather, node(face, 0, 0), [65, 65], 3, TODAY + 60 * hour);
            for (n, now) in nodes.iter().enumerate() {
                let at = node(face, (n as u32 % 65) << 3, (n as u32 / 65) << 3);
                let row = ((at.direction()[2] + 1.0) * 0.5 * ROWS as f64) as usize;
                let row = &mut rows[row.min(ROWS - 1)];
                row[0] += 1.0;
                row[1] += f64::from(now.rain) * 0.25 * 24.0;
                row[2] += f64::from(weather.climate(at).rain) / 16.0;
            }
        }
    }
    for (row, [count, rain, climate]) in rows.iter().enumerate() {
        println!(
            "belt {row}: {:.2} mm a day, climate {:.2}",
            rain / count,
            climate / count
        );
    }
    for (row, [_, rain, climate]) in rows.iter().enumerate() {
        assert!((0.4..1.5).contains(&(rain / climate)), "belt {row}");
    }
}
