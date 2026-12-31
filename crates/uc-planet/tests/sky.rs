//! The weather is the same however it is asked for, moves evenly, and has the bytes that both systems agreed on.
use std::collections::HashMap;

use uc_planet::{
    PostAddr, climate, owner,
    sky::{
        Body, Fall, KEYFRAME_TICKS, Node, Sky, SkyNode, Storm, StormKind,
        v1::{Corners, Sample, Weather},
        witness,
    },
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
        "sky v1 nodes=caff2624a7f4f560fbd506e96e59419a storms=a4c13124634b4ceb72016e36f323ae9d \
         strikes=7c328594595db78296f4314f530fec83 samples=97f6b1ff22e64530375417a2e2dd6de4"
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

/// Every level that a body has, from the smallest body to the largest, with the most storms and up to the last keyframe:
/// up to the level whose only nodes are the corners of the faces, where a node's cell is wider than the body's radius.
#[test]
fn every_level() {
    for radius_m in [100_000, 420_000, 1_000_000, 1_300_000] {
        let body = Body {
            radius_m,
            storm_rate_q8: 1_024,
            ..BIG
        };
        let weather = Weather::new(SEED, &[body]).unwrap();
        let side = weather.nodes_a_side(body.id);
        let line = side.ilog2() as u8;
        for (level, face) in (0..=line).flat_map(|level| (0..6).map(move |face| (level, face))) {
            let keyframe = [TODAY, u32::MAX][face as usize % 2];
            let from = side - (1 << level);
            let at = |i, j| PostAddr::new(body.id, face, line, i, j);
            let nodes = batch(&weather, at(from, from), [2, 2], level, keyframe);
            let alone = [(from, from), (side, from), (from, side), (side, side)]
                .map(|(i, j)| weather.node(owner(at(i, j)), level, keyframe));
            assert_eq!(nodes, alone, "{radius_m} m, level {level}, face {face}");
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

/// How far the length of a direction is from 1.
fn off_unit(place: [i32; 3]) -> f64 {
    (unit(place).map(|c| c * c).iter().sum::<f64>().sqrt() - 1.0).abs()
}

/// A storm moves from minute to minute at the speed in its passport, also when it goes round a small body more than
/// once, and its lightning strikes within its radius and the minute, spread evenly over the storm.
#[test]
fn storms_travel() {
    let weather = weather();
    let mut strikes = vec![];
    // Flashes in the rings of equal width from the middle of their storm to its edge.
    let mut rings = [0u32; 4];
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
            assert!(off_unit(storm.place) < 1e-5, "{storm:?}");
            for flash in &strikes {
                let far = apart(body, storm.place, flash.place);
                assert!(far <= f64::from(storm.radius_m) + 1.0);
                assert!(off_unit(flash.place) < 1e-7, "{flash:?}");
                rings[((far / f64::from(storm.radius_m) * 4.0) as usize).min(3)] += 1;
                assert_eq!(flash.tick / KEYFRAME_TICKS, u64::from(TODAY));
            }
        }
    }
    // The rings hold 1, 3, 5 and 7 sixteenths of the area.
    let all = f64::from(rings.iter().sum::<u32>());
    assert!(all > 2_000.0, "{rings:?}");
    for (ring, share) in rings.iter().zip([1.0, 3.0, 5.0, 7.0]) {
        assert!(
            (f64::from(*ring) / all - share / 16.0).abs() < 0.04,
            "{rings:?}"
        );
    }
}

fn cross(p: [f64; 3], q: [f64; 3]) -> [f64; 3] {
    std::array::from_fn(|x| p[(x + 1) % 3] * q[(x + 2) % 3] - p[(x + 2) % 3] * q[(x + 1) % 3])
}

fn dot(p: [f64; 3], q: [f64; 3]) -> f64 {
    (0..3).map(|x| p[x] * q[x]).sum()
}

/// The body turns by a falling angle about +z (`uc-rules`, `spin`), so the sun rises at -y over +x.
const SPIN: [f64; 3] = [0.0, 0.0, -1.0];

/// The mean of the weather's winds over places round a parallel and over two weeks is the prevailing wind, the same
/// vector as the maps' (`climate::winds`): near the ground from the sunrise side at the equator, from the other side in
/// the middle latitudes. Storms go with it.
#[test]
fn winds_blow_as_over_the_maps() {
    let weather = weather();
    let to_i64 = |up: [f64; 3]| up.map(|c| (c * f64::from(1 << 30)) as i64);
    for (latitude, from_sunrise) in [
        (0.0, true),
        (12.0, true),
        (-12.0, true),
        (48.0, false),
        (-48.0, false),
    ] {
        let (z, level) = f64::to_radians(latitude).sin_cos();
        // Of the weather and of the maps: at 10 m and at 8 km, to the east and to the north.
        let mut sums = [[[0.0; 2]; 2]; 2];
        const PLACES: u32 = 24;
        const TIMES: u32 = 60;
        for n in 0..PLACES {
            let (y, x) = (f64::from(n) / f64::from(PLACES) * std::f64::consts::TAU).sin_cos();
            let up = [x * level, y * level, z];
            let east = cross(SPIN, [x, y, 0.0]);
            let axes = [east, cross(up, east)];
            let node = weather.spot(BIG.id, above(up, 0.0)).node;
            let mut add = |of: usize, winds: [[f64; 3]; 2]| {
                for (sums, wind) in sums[of].iter_mut().zip(winds) {
                    for (sum, axis) in sums.iter_mut().zip(axes) {
                        *sum += dot(wind, axis) / f64::from(PLACES * TIMES);
                    }
                }
            };
            for k in 0..TIMES {
                let node = weather.node(node, 0, TODAY + k * 337);
                add(0, [node.wind_low, node.wind_high].map(|w| w.map(f64::from)));
                add(1, climate::winds(to_i64(up)).map(|w| w.map(|c| c as f64)));
            }
        }
        let [weathers, maps] = sums;
        println!("{latitude}: {weathers:.0?} {maps:.0?}");
        assert_eq!(weathers[0][0] < 0.0, from_sunrise);
        for (weathers, maps) in weathers.iter().flatten().zip(maps.iter().flatten()) {
            assert!(
                (weathers - maps).abs() < 100.0,
                "{latitude}: {weathers} {maps} cm/s"
            );
        }
    }
    for storm in storms(&weather, BIG.id, TODAY).values() {
        let up = unit(storm.place);
        let east = |wind: [f64; 3]| dot(wind, cross(SPIN, up));
        let [low, high] = climate::winds(to_i64(up)).map(|w| east(w.map(|c| c as f64)));
        let steers = match storm.kind {
            StormKind::Low => high,
            StormKind::Cell => low + high,
        };
        let goes = east(storm.velocity.map(f64::from));
        // (thunder keeps the course that it was born with, 50 km away at most)
        assert!(steers.abs() < 300.0 || goes * steers > 0.0, "{storm:?}");
    }
}

/// Rising air turns with the body: the wind blows round every low in the sense in which the ground under it turns.
#[test]
fn lows_turn_with_the_body() {
    let weather = weather();
    let mut sides = [0; 2];
    for keyframe in (0..4).map(|k| TODAY + k * 3_000) {
        let all = storms(&weather, BIG.id, keyframe);
        for low in all.values().filter(|s| s.kind == StormKind::Low) {
            // Young and old ones are weaker than the wind around them.
            if low.strength < 100 {
                continue;
            }
            let up = unit(low.place);
            let first = cross(
                up,
                if up[2].abs() < 0.9 {
                    [0.0, 0.0, 1.0]
                } else {
                    [1.0, 0.0, 0.0]
                },
            );
            let far = dot(first, first).sqrt();
            let first = first.map(|c| c / far);
            let second = cross(up, first);
            let ring = 0.45 * f64::from(low.radius_m) / f64::from(BIG.radius_m);
            let mut round = 0.0;
            for k in 0..24 {
                let (s, c) = (f64::from(k) * std::f64::consts::TAU / 24.0).sin_cos();
                let place = std::array::from_fn(|x| {
                    ((up[x] + ring * (first[x] * c + second[x] * s)) * 1e12) as i64
                });
                let node = weather.node(weather.spot(BIG.id, place).node, 0, keyframe);
                let ahead = std::array::from_fn(|x| second[x] * c - first[x] * s);
                round += dot(node.wind_low.map(f64::from), ahead) / 24.0;
            }
            let ground = dot(SPIN, up);
            assert!(
                round * ground.signum() > 300.0,
                "{round} cm/s round {low:?}"
            );
            sides[usize::from(ground > 0.0)] += 1;
        }
    }
    assert!(sides.iter().all(|&n| n > 5), "{sides:?}");
}

/// The nodes show a storm where its passport says it is, at 3 km and at 12 km: the middle of the stormiest nodes round
/// it lies within one node, for a wide low within a sixteenth of its radius.
#[test]
fn passports() {
    let weather = weather();
    let mut seen = [0; 2];
    for keyframe in (0..8).map(|k| TODAY + k * 2_000) {
        passports_of(&weather, keyframe, &mut seen);
    }
    assert!(seen[0] > 1 && seen[1] > 10, "{seen:?}");
}

fn passports_of(weather: &Weather, keyframe: u32, seen: &mut [u32; 2]) {
    let now = storms(weather, BIG.id, keyframe);
    for storm in now.values().filter(|s| s.strength >= 150) {
        let place = unit(storm.place).map(|u| (u * f64::from(BIG.radius_m) * 1024.0) as i64);
        let (_, face, _, i, j) = weather.spot(BIG.id, place).node.parts();
        let clear = storm.radius_m * 3 / 2 + 30_000;
        let alone = now.values().all(|s| {
            s.id == storm.id || apart(BIG, s.place, storm.place) > f64::from(clear + s.radius_m)
        });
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
            let nodes = batch(weather, from, [side; 2], level, keyframe);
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

/// From a camera far above the body to the ground under it: the same weather, and above 8 km the wind at 8 km.
#[test]
fn from_orbit() {
    for radius_m in [100_000, 1_000_000, 1_300_000] {
        let body = Body { radius_m, ..BIG };
        let weather = Weather::new(SEED, &[body]).unwrap();
        let side = weather.nodes_a_side(body.id);
        for (face, i, j) in (0..6).flat_map(|f| [(f, side / 2, side / 2), (f, 1, 1), (f, 3, 9)]) {
            let up = PostAddr::new(body.id, face, side.ilog2() as u8, i, j).direction();
            let at = |height_km: f64| {
                let far = (f64::from(radius_m) + height_km * 1e3) * 1024.0;
                let place = up.map(|c| (c * far).round() as i64);
                let spot = weather.spot(body.id, place);
                let corners = weather.corners(spot.node, TODAY);
                let tick = u64::from(TODAY) * KEYFRAME_TICKS;
                (corners, weather.sample(&corners, &spot, place, tick))
            };
            let (_, ground) = at(0.01);
            for height_km in [8.1, 1_000.0, 3_000.0, 5_000.0, 1e6, 1e12] {
                let (corners, sample) = at(height_km);
                let wind = sample.wind;
                assert_eq!(
                    Sample {
                        wind: ground.wind,
                        ..sample
                    },
                    ground,
                    "{height_km} km"
                );
                // The place lies on a node, so its wind is that of the node, made stronger or weaker by a gust.
                let high = corners.nodes[0][0].wind_high.map(|c| f64::from(c) * 10.0);
                let gust = dot(wind.map(f64::from), high) / dot(high, high);
                assert!((0.0..2.0).contains(&gust), "{height_km} km: {gust}");
                for x in 0..3 {
                    assert!(
                        (f64::from(wind[x]) - gust * high[x]).abs() < 3.0,
                        "{height_km} km"
                    );
                }
            }
        }
    }
}

/// Steps from node to node in eight directions, 18 to 27 degrees apart.
const WAYS: [[i32; 2]; 8] = [
    [1, 0],
    [2, 1],
    [1, 1],
    [1, 2],
    [0, 1],
    [-1, 2],
    [-1, 1],
    [-2, 1],
];

/// The clouds are long bands, not clumps, and not stripes along the parallels: seen at nodes 12 km apart, much of the
/// cloud lies in filaments at most 50 km wide and at least four times as long, and they run in every direction.
#[test]
fn clouds_are_bands() {
    const LEVEL: u8 = 2;
    const NODES: i32 = (SIDE >> LEVEL) as i32 + 1;
    const RIM: i32 = 24;
    let weather = weather();
    for keyframe in [TODAY, TODAY + 500, TODAY + 5_000] {
        let (mut clouds, mut filaments, mut ways) = (0, 0, [0; 8]);
        for face in 0..6 {
            let nodes = batch(
                &weather,
                node(face, 0, 0),
                [NODES as u32; 2],
                LEVEL,
                keyframe,
            );
            let cloud = |i: i32, j: i32| {
                let there = (0..NODES).contains(&i) && (0..NODES).contains(&j);
                there && nodes[(j * NODES + i) as usize].cover_low >= 128
            };
            let inside = RIM..NODES - RIM;
            for (i, j) in inside
                .clone()
                .flat_map(|j| inside.clone().map(move |i| (i, j)))
            {
                if !cloud(i, j) {
                    continue;
                }
                // How far the cloud goes through this node, in nodes.
                let long = WAYS.map(|[a, b]| {
                    let steps = |s: i32| {
                        (1..30)
                            .take_while(|k| cloud(i + a * s * k, j + b * s * k))
                            .count()
                    };
                    f64::from(a * a + b * b).sqrt() * (1 + steps(1) + steps(-1)) as f64
                });
                let wide = long.into_iter().fold(f64::MAX, f64::min);
                let (way, long) = (0..)
                    .zip(long)
                    .max_by(|(_, p), (_, q)| p.total_cmp(q))
                    .unwrap();
                clouds += 1;
                if wide <= 4.0 && long >= 4.0 * wide {
                    filaments += 1;
                    // Round the parallels goes the first index on the faces of x, the second on those of y.
                    if face < 4 {
                        ways[if face < 2 { way } else { (way + 4) % 8 }] += 1;
                    }
                }
            }
        }
        let share = f64::from(filaments) / f64::from(clouds);
        let all = f64::from(ways.iter().sum::<i32>());
        let ways = ways.map(|n| f64::from(n) / all);
        println!("{share:.2} of the cloud in filaments, directions {ways:.2?}");
        assert!(share > 0.3, "{share}");
        assert!(ways.iter().all(|&way| way < 0.3), "{ways:?}");
    }
}

/// A band does not end from one node to the next: its cover falls over several, frayed, with veils and small clumps
/// round it. With the hard step that there was before, 12 % of the ground had thin cover and half the flanks were two
/// nodes wide. Wide regions stay clear all the same.
#[test]
fn bands_have_thin_flanks() {
    let weather = weather();
    let (mut thin, mut clear, mut all, mut flanks) = (0, 0, 0, vec![]);
    for keyframe in [TODAY, TODAY + 500, TODAY + 5_000] {
        for (face, row) in (0..6).flat_map(|f| (0..8).map(move |r| (f, 32 + 64 * r))) {
            let nodes = batch(&weather, node(face, 0, row), [SIDE, 1], 0, keyframe);
            let covers = nodes.iter().map(|n| f64::from(n.cover_low) / 255.0);
            // The last clear node before cloud that is all but closed.
            let mut open = None;
            for (i, cover) in covers.enumerate() {
                thin += i32::from(cover > 0.05 && cover < 0.6);
                clear += i32::from(cover <= 0.05);
                all += 1;
                if cover <= 0.1 {
                    open = Some(i);
                } else if cover >= 0.8 {
                    flanks.extend(open.take().map(|open| i - open));
                }
            }
        }
    }
    flanks.sort_unstable();
    let share = |n: i32| f64::from(n) / f64::from(all);
    let (thin, clear, flank) = (share(thin), share(clear), flanks[flanks.len() / 2]);
    println!("{thin:.2} thin, {clear:.2} clear, flanks of {flank} nodes");
    assert!((0.25..0.45).contains(&thin), "{thin}");
    assert!(clear > 0.2, "{clear}");
    assert!((4..=8).contains(&flank), "{flank}");
}

/// The clouds travel with the wind at their height: after two hours the cover is found again where that wind has taken it,
/// 90 km on at 50 degrees, and far less of it at the place where it was.
#[test]
fn clouds_travel_with_the_wind() {
    const MINUTES: u32 = 120;
    let weather = weather();
    let (mut carried, mut standing) = (0.0, 0.0);
    for latitude in [-54, -50, -46, 46, 50, 54] {
        let (z, level) = f64::from(latitude).to_radians().sin_cos();
        // 0.46 of the way from the wind at 10 m to that at 8 km: the profile at 1,500 m.
        let [low, high] = climate::winds([
            (level * f64::from(1 << 30)) as i64,
            0,
            (z * f64::from(1 << 30)) as i64,
        ])
        .map(|w| -w[1] as f64 / 100.0);
        let way = (low + 0.46 * (high - low)) * f64::from(MINUTES) * 60.0;
        // (to the east is against the longitude)
        let turn = -way / (f64::from(BIG.radius_m) * level);
        let cover = |longitude: f64, keyframe: u32| {
            let (y, x) = longitude.sin_cos();
            let spot = weather.spot(BIG.id, above([x * level, y * level, z], 0.0));
            f64::from(weather.node(spot.node, 0, keyframe).cover_low)
        };
        for n in 0..300 {
            let longitude = f64::from(n) * std::f64::consts::TAU / 300.0;
            let before = cover(longitude, TODAY);
            carried += (cover(longitude + turn, TODAY + MINUTES) - before).abs();
            standing += (cover(longitude, TODAY + MINUTES) - before).abs();
        }
    }
    println!("cover differs by {carried:.0} along the wind and by {standing:.0} in place");
    assert!(carried < 0.5 * standing, "{carried} {standing}");
}

/// Steps of the wind with its gusts, in mm/s: over one tick at a place, and over one metre along each axis.
const TICK_STEP: f64 = 100.0;
const METRE_STEP: f64 = 300.0;

/// The big body's wind at places and ticks; the corners of a cell and a minute are made once.
struct Winds<'a> {
    weather: &'a Weather,
    corners: HashMap<(SkyNode, u32), Corners>,
}

impl Winds<'_> {
    fn at(&mut self, place: [i64; 3], tick: u64) -> [i32; 3] {
        let spot = self.weather.spot(BIG.id, place);
        let keyframe = (tick / KEYFRAME_TICKS) as u32;
        let mut corners = |keyframe| {
            *self
                .corners
                .entry((spot.node, keyframe))
                .or_insert_with(|| self.weather.corners(spot.node, keyframe))
        };
        let now = corners(keyframe);
        let sample = self.weather.sample(&now, &spot, place, tick);
        if tick.is_multiple_of(KEYFRAME_TICKS) {
            // The end of one minute is the beginning of the next.
            let before = corners(keyframe - 1);
            assert_eq!(self.weather.sample(&before, &spot, place, tick), sample);
        }
        sample.wind
    }

    /// The largest change over one tick, from the tick before `tick` to the one after it.
    fn step(&mut self, place: [i64; 3], tick: u64) -> f64 {
        let [before, now, after] = [tick - 1, tick, tick + 1].map(|t| self.at(place, t));
        change(before, now).max(change(now, after))
    }
}

fn change(p: [i32; 3], q: [i32; 3]) -> f64 {
    let squares: f64 = (0..3).map(|x| f64::from(p[x] - q[x]).powi(2)).sum();
    squares.sqrt()
}

/// A place at a height over the big body.
fn above(up: [f64; 3], height: f64) -> [i64; 3] {
    up.map(|c| (c * (f64::from(BIG.radius_m) + height) * 1024.0) as i64)
}

#[test]
fn wind_is_smooth() {
    let weather = weather();
    let mut winds = Winds {
        weather: &weather,
        corners: HashMap::new(),
    };
    let (mut tick_most, mut metre_most) = (0f64, 0f64);
    let mut live = vec![];
    weather.storms(BIG.id, TODAY, &mut live);
    // Under storms and between them, on edges and corners of the faces, at every kind of height; a third of the places
    // on the tick of a keyframe.
    for n in 0..3_000u32 {
        let up = if n % 2 == 0 {
            unit(live[n as usize % live.len()].place)
        } else {
            let line = |x: u32| if n % 16 == 1 { 0 } else { x % SIDE };
            node((n % 6) as u8, line(n * 7919), n * 104_729 % SIDE).direction()
        };
        let place = above(
            up,
            [1.0, 12.0, 95.0, 640.0, 3_100.0, 9_000.0][n as usize % 6],
        );
        let tick = (u64::from(TODAY) + 1) * KEYFRAME_TICKS - u64::from(n % 3) * 1_201;
        let here = winds.at(place, tick);
        tick_most = tick_most.max(winds.step(place, tick));
        for x in 0..3 {
            let mut beside = place;
            beside[x] += 1024;
            metre_most = metre_most.max(change(here, winds.at(beside, tick)));
        }
    }
    println!("wind changes by up to {tick_most:.0} mm/s a tick and {metre_most:.0} mm/s a metre");
    assert!(
        tick_most < TICK_STEP && metre_most < METRE_STEP,
        "{tick_most} {metre_most}"
    );
}

/// A storm comes and goes without a jump: on the tick of its birth and of its end, on the keyframes round them, and in
/// what the nodes under it say from one keyframe to the next (where other storms pass meanwhile).
#[test]
fn births_and_ends_are_smooth() {
    let weather = weather();
    let mut winds = Winds {
        weather: &weather,
        corners: HashMap::new(),
    };
    let ticks = KEYFRAME_TICKS as i64;
    let now = i64::from(TODAY) * ticks;
    let mut events = [0; 2];
    let (mut tick_most, mut minute_most) = (0f64, 0);
    for storm in storms(&weather, BIG.id, TODAY).values() {
        let end = storm.born + i64::from(storm.life_ticks);
        // Of the thunder cells those that were born in the last minutes or end in the next ones, of the lows all.
        for (event, near) in [(storm.born, now - storm.born), (end, end - now)] {
            if storm.kind == StormKind::Cell && near > 3 * ticks {
                continue;
            }
            // The keyframes before and after the event; the storm is alive at one of them.
            let before = (event - 1).div_euclid(ticks) as u32;
            let alive = if event == end { before } else { before + 1 };
            let there = storms(&weather, BIG.id, alive)[&storm.id.0];
            events[storm.kind as usize] += 1;
            assert!(there.strength < 12, "{there:?}");
            let radius = f64::from(there.radius_m) / f64::from(BIG.radius_m);
            let up = unit(there.place);
            // The middle, and the ring where the wind of a low is strongest.
            for up in [up, [up[0], up[1], up[2] - 0.45 * radius]] {
                let place = above(up, 10.0);
                for tick in [event as u64]
                    .into_iter()
                    .chain([before, before + 1].map(|k| u64::from(k) * KEYFRAME_TICKS))
                {
                    tick_most = tick_most.max(winds.step(place, tick));
                }
                let node = weather.spot(BIG.id, place).node;
                let [p, q] = [before, before + 1].map(|k| weather.node(node, 0, k));
                minute_most = minute_most.max(p.storminess.abs_diff(q.storminess));
            }
        }
    }
    println!("{events:?}: {tick_most:.0} mm/s a tick, storminess {minute_most} a minute");
    assert!(events[0] > 10 && events[1] > 50, "{events:?}");
    assert!(
        tick_most < TICK_STEP && minute_most < 40,
        "{tick_most} {minute_most}"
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
