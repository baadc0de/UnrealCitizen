//! The weather at a place and a tick: four nodes and two keyframes blended, wind with height, gusts.
use std::f64::consts::FRAC_PI_4;

use super::{BodySky, Weather};
use crate::{
    PostAddr,
    hash::{mix, stream},
    noise::Noise,
    sky::{
        KEYFRAME_TICKS, NODE_SHIFT, Node, SkyNode,
        fixed::{ONE, Vec3, mul, sight_m, sin},
    },
};

/// The part of the way from the wind at 10 m to the wind at 8 km that is made at a height, metres and 2^16.
const HEIGHTS: [(i64, i64); 6] = [
    (10, 0),
    (100, 6_554),
    (500, 18_350),
    (1_500, 30_147),
    (4_000, 45_875),
    (8_000, ONE),
];
/// Gusts travel with the wind for this long before they come from a new hash.
const GUST_LIFE: i64 = 64 * 60;
/// `ilog2` of the two sizes of gusts in units: 256 and 64 m.
const GUSTS: [u32; 2] = [18, 16];

/// Where a place lies in the grid of the finest nodes.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Spot {
    /// The node with the least indexes of the four around it.
    pub node: SkyNode,
    /// Shares of the way to the next line, 2^16.
    pub share: [u32; 2],
}

/// The eight nodes round a spot: a keyframe and the next, each in the order (0,0) (1,0) (0,1) (1,1).
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Corners {
    pub keyframe: u32,
    pub nodes: [[Node; 4]; 2],
    /// Mean ground of the climate at the four nodes, metres.
    pub ground_m: [i16; 4],
}

/// What a query answers.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Sample {
    /// Wind with its gusts, body axes, mm/s.
    pub wind: [i32; 3],
    /// Shares at 2^16.
    pub cover_low: i32,
    pub cover_high: i32,
    pub storminess: i32,
    /// Low deck above the reference sphere, metres.
    pub base_m: i32,
    pub top_m: i32,
    /// 1/1,000 mm/h.
    pub rain: i32,
    pub visibility_m: i32,
    /// At sea level, 0.01 degrees Celsius.
    pub temperature: i32,
}

impl Weather {
    /// The spot under a place given in 2^-10 m from the body's centre.
    pub fn spot(&self, body: u8, place: [i64; 3]) -> Spot {
        let level = self.body(body).k - NODE_SHIFT;
        let axis = (0..3).rev().max_by_key(|&a| place[a].abs()).unwrap();
        let (u, v) = (place[(axis + 1) % 3], place[(axis + 2) % 3]);
        let (depth, sign) = (place[axis].abs(), place[axis].signum());
        let line = |c: i64| {
            let angle = libm::atan(c as f64 / depth as f64) / FRAC_PI_4;
            let x = libm::round((angle + 1.0) * (i64::from(ONE as i32) << level) as f64 * 0.5);
            let x = (x as i64).clamp(0, ONE << level);
            let node = (x >> 16).min((1 << level) - 1);
            (node as u32, (x - (node << 16)) as u32)
        };
        let ((i, s), (j, t)) = (line(u), line(sign * v));
        let face = 2 * axis as u8 + u8::from(sign < 0);
        Spot {
            node: PostAddr::new(body, face, level, i, j),
            share: [s, t],
        }
    }

    /// The nodes that a sample at `node` needs from `keyframe` to the next. They serve the whole cell for a minute.
    pub fn corners(&self, node: SkyNode, keyframe: u32) -> Corners {
        let mut nodes = [[Node::default(); 4]; 2];
        let mut row = Vec::with_capacity(4);
        for (at, k) in nodes.iter_mut().zip([keyframe, keyframe + 1]) {
            self.nodes(node, [2, 2], 0, k, &mut row);
            at.copy_from_slice(&row);
        }
        let (body, face, level, i, j) = node.parts();
        let ground_m = [(0, 0), (1, 0), (0, 1), (1, 1)].map(|(a, b)| {
            self.climate(PostAddr::new(body, face, level, i + a, j + b))
                .ground_m
        });
        Corners {
            keyframe,
            nodes,
            ground_m,
        }
    }

    /// `place`: 2^-10 m from the body's centre. `tick` lies in the minute of the corners.
    ///
    /// A sample must work for a camera 3,000 km above the largest body, 4,300 km from its centre. The sums hold for up
    /// to 2^60 on each axis, a million million km; farther out they overflow. From 8 km above the climate's ground on
    /// the wind is that at 8 km, however thin the air is; the other fields do not depend on the height.
    pub fn sample(&self, corners: &Corners, spot: &Spot, place: [i64; 3], tick: u64) -> Sample {
        let sky = self.body(spot.node.parts().0);
        let into = tick - u64::from(corners.keyframe) * KEYFRAME_TICKS;
        assert!(into <= KEYFRAME_TICKS);
        // The eight weights, exact: they sum to 2^46.
        let [s, t] = spot.share.map(i64::from);
        let later = ((into as i64) << 14) / KEYFRAME_TICKS as i64;
        let flat = [(ONE - s) * (ONE - t), s * (ONE - t), (ONE - s) * t, s * t];
        let weights = [(1 << 14) - later, later].map(|w| flat.map(|f| f * w));
        // The value of a field at 2^16.
        let field = |get: fn(&Node) -> i64| -> i64 {
            let sum = |k: usize| {
                (0..4)
                    .map(|n| get(&corners.nodes[k][n]) * weights[k][n])
                    .sum::<i64>()
            };
            (sum(0) + sum(1)) >> 30
        };
        let ground = corners
            .ground_m
            .iter()
            .zip(flat)
            .map(|(&g, w)| i64::from(g) * w)
            .sum::<i64>()
            >> 16;
        let share = |get: fn(&Node) -> i64| (field(get) / 255) as i32;
        let low = [
            field(|n| n.wind_low[0].into()),
            field(|n| n.wind_low[1].into()),
            field(|n| n.wind_low[2].into()),
        ];
        let high = [
            field(|n| n.wind_high[0].into()),
            field(|n| n.wind_high[1].into()),
            field(|n| n.wind_high[2].into()),
        ];
        let storminess = share(|n| i64::from(n.storminess));
        // Height above the climate's ground, metres at 2^16.
        let up = aloft(((distance(place) - sky.ball.radius) << 6) - ground);
        let mean: Vec3 = std::array::from_fn(|x| low[x] + mul(high[x] - low[x], up));
        // The higher, the smaller the gusts' share of the wind: half of it at 8 km.
        let rough = mul(ONE * 3 / 10 + i64::from(storminess) * 3 / 4, ONE - up / 2);
        let gust = ONE + mul(sky.gust(place, mean, tick), rough);
        Sample {
            wind: mean.map(|c| mul((c * 10) >> 16, gust) as i32),
            cover_low: share(|n| i64::from(n.cover_low)),
            cover_high: share(|n| i64::from(n.cover_high)),
            storminess,
            base_m: (field(|n| i64::from(n.base_m())) >> 16) as i32,
            top_m: (field(|n| i64::from(n.top_m())) >> 16) as i32,
            rain: mul(field(|n| i64::from(n.rain)), 250) as i32,
            visibility_m: sight_m(field(|n| i64::from(n.visibility))) as i32,
            temperature: (field(|n| i64::from(n.temperature)) >> 16) as i32,
        }
    }
}

/// Units from the centre, exact as far as every axis is below 2^31 (2,097 km). Beyond it an axis counts as 2^31, which is
/// still far above the weather of the largest body, 1,300 km; so the squares fit whatever the place.
fn distance(place: Vec3) -> i64 {
    let squares = place.map(|c| c.unsigned_abs().min(1 << 31).pow(2));
    squares.iter().sum::<u64>().isqrt() as i64
}

/// The share of the wind at 8 km at a height in metres at 2^16.
pub(super) fn aloft(height: i64) -> i64 {
    for pair in HEIGHTS.windows(2) {
        let [(from, low), (to, high)] = [pair[0], pair[1]];
        if height < to << 16 {
            return low + (height - (from << 16)).max(0) * (high - low) / ((to - from) << 16);
        }
    }
    ONE
}

impl BodySky {
    /// Travelling noise of two sizes, about +-1 at 2^16: gusts of a quarter the size are 0.63 times as strong (the
    /// third root, Kolmogorov). `wind` in cm/s at 2^16.
    fn gust(&self, place: Vec3, wind: Vec3, tick: u64) -> i64 {
        [0, 1]
            .map(|c| {
                let t = tick as i64 + c * GUST_LIFE / 2;
                let (n, age) = (t / GUST_LIFE, t % GUST_LIFE);
                // 1 cm/s is 128/750 units a tick.
                let key = self.gust_jumps ^ ((n as u64) << 3 | (c as u64) << 2);
                let from: Vec3 = std::array::from_fn(|x| {
                    place[x] - ((wind[x] * age / 750) >> 9) + (mix(key + x as u64) >> 20) as i64
                });
                let weight = sin(((age << 31) / GUST_LIFE) as u32) >> 14;
                let [wide, small] = [0, 1].map(|o| self.gusts[o].sample(from) >> (6 + o));
                mul(wide + small * 5 / 8, weight)
            })
            .iter()
            .sum()
    }
}

/// The two sizes of gusts and the stream of their rebirths.
pub(super) fn gusts(seed: u64, body: u8) -> ([Noise; 2], u64) {
    let noise = |o: usize| Noise::new(stream(seed, body, 9_910 + o as u32), GUSTS[o]);
    ([noise(0), noise(1)], stream(seed, body, 9_902))
}
