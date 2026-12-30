//! Fair weather: noise that the prevailing wind carries. Every field is two copies half a life apart; each is carried
//! for one life and comes back from a new hash while it cannot be seen. Their weights are a sine and a cosine of one
//! angle, so their squares sum to 1 and the spread of the field never changes.
use super::{Ball, climate::Belt};
use crate::{
    hash::{mix, stream},
    noise::Noise,
    sky::fixed::{ONE, Vec3, add, cos, mul, sin, sub},
};

/// Strength of the three broad octaves (524 to 131 km on the 1,000 km body) at 2^16.
const BROAD: [i64; 3] = [62_000, 43_000, 30_000];
/// Strength of the finer octaves, from an eighth of the broadest on (65 km) down to a node's spacing.
const FINE: [i64; 4] = [23_000, 18_000, 14_000, 11_000];
/// The same for the streaks of the high deck.
const STREAKS: [i64; 4] = [26_000, 18_000, 12_000, 8_000];
/// The streaks are this much longer along the parallels, at 2^16.
const STRETCH: i64 = 20_000;
/// How far a place is shifted before the noise is read, in cells of the shifting noise, at 2^16.
const WARP: i64 = 36_000;
/// Spread of the time of rebirth over the body, in lives, at 2^16.
const SPREAD: i64 = 50_000;
/// Life of the finer copies on the 1,000 km body, 256 minutes; the broad ones live four times as long.
const FINE_LIFE: u32 = 8;
/// The noise that winds and rebirths are read from moves through the body at about 4 m/s, in units a tick.
const DRIFT: Vec3 = [51, -37, 29];

pub(super) struct Fair {
    /// `ilog2` of the widest cell of noise.
    top: u32,
    jumps: u64,
    broad: [Noise; 3],
    broad_warp: Vec3Noise,
    fine: Vec<Noise>,
    fine_warp: Vec3Noise,
    streaks: Vec<Noise>,
    mist: [Noise; 2],
    when: Noise,
    eddies: Vec3Noise,
}

type Vec3Noise = [Noise; 3];

/// The noise of both decks at a place, 2^16 = the amplitude of one octave of strength 1.
pub(super) struct Fields {
    pub broad: i64,
    pub low: i64,
    pub high: i64,
    pub mist: i64,
}

/// One of the two copies of a field.
struct Copy {
    /// Ticks since the middle of its life, and the share of its life that is over.
    ticks: i64,
    over: i64,
    weight: i64,
    jump: Vec3,
}

/// The least cell of noise that a level keeps: 8 km at level 0. Cells of 4 km, hardly wider than the 3 km between two
/// nodes, showed the grid of the nodes.
fn least(level: u8) -> u32 {
    23 + u32::from(level)
}

impl Fair {
    pub(super) fn new(seed: u64, body: u8, ball: &Ball) -> Self {
        let top = ball.radius.ilog2();
        let noise = |salt: u32, m: u32| Noise::new(stream(seed, body, 9_000 + salt), m);
        let three = |salt: u32, m: u32| std::array::from_fn(|x| noise(salt + x as u32, m));
        let down = |salt: u32, count: usize| {
            (least(0)..=top - 3)
                .rev()
                .take(count)
                .map(|m| noise(salt + m, m))
                .collect()
        };
        Self {
            top,
            jumps: stream(seed, body, 9_000),
            broad: std::array::from_fn(|o| noise(10 + o as u32, top - o as u32)),
            broad_warp: three(20, top - 1),
            fine: down(100, FINE.len()),
            fine_warp: three(30, top - 3),
            streaks: down(200, STREAKS.len()),
            mist: [noise(40, (top - 4).max(23)), noise(41, (top - 5).max(23))],
            when: noise(50, top),
            eddies: three(60, top - 1),
        }
    }

    /// How much wider the edge of a cloud gets at a level, because the noise that it leaves out is not there to tear it:
    /// the root of the sum of the squares that are left out, at 2^16.
    pub(super) fn left_out(&self, level: u8) -> i64 {
        let squares: i64 = (least(0)..=self.top - 3)
            .rev()
            .zip(FINE)
            .filter(|&(m, _)| m < least(level))
            .map(|(_, gain)| gain * gain)
            .sum();
        squares.isqrt()
    }

    fn life(&self, broad: bool) -> i64 {
        let minutes = (FINE_LIFE + 2 * u32::from(broad) + self.top)
            .saturating_sub(29)
            .max(3);
        3600 << minutes
    }

    fn copies(&self, p: Vec3, now: i64, broad: bool) -> [Copy; 2] {
        let life = self.life(broad);
        let shift = (self.when.sample(p) * mul(life, SPREAD)) >> 22;
        [0, 1].map(|c| {
            let t = now + shift + c * life / 2;
            let (n, age) = (t.div_euclid(life), t.rem_euclid(life));
            let key = ((n as u64) << 4) | ((c as u64) << 3) | (u64::from(broad) << 2);
            Copy {
                ticks: age - life / 2,
                over: (age << 16) / life,
                weight: sin(((age << 31) / life) as u32) >> 14,
                jump: std::array::from_fn(|x| (mix(self.jumps ^ (key + x as u64)) >> 20) as i64),
            }
        })
    }

    /// The broad field alone, which says where thunder is born. `p` in units; `twist` is the shift by the lows' bands.
    pub(super) fn broad(&self, ball: &Ball, p: Vec3, belt: &Belt, now: i64, twist: Vec3) -> i64 {
        let q = add(p, twist);
        self.copies(p, now, true)
            .iter()
            .map(|copy| {
                let from = ball.carried_from(q, belt.east[0], belt.north, copy.ticks);
                let from = add(askew(from), copy.jump);
                let from = add(from, warp(&self.broad_warp, from, self.top - 1));
                mul(sum(&self.broad, &BROAD, from), copy.weight)
            })
            .sum()
    }

    /// All fields at a place. `twist(over)` is the shift by the lows when a share `over` of a copy's life has passed.
    pub(super) fn fields(
        &self,
        ball: &Ball,
        p: Vec3,
        belt: &Belt,
        now: i64,
        level: u8,
        twist: impl Fn(i64) -> Vec3,
    ) -> Fields {
        let broad = self.broad(ball, p, belt, now, twist(0));
        let kept = |octaves: &[Noise]| {
            let finest = self.top - 2 - octaves.len() as u32;
            octaves.len() - (least(level).saturating_sub(finest) as usize).min(octaves.len())
        };
        let (fine, streaks) = (
            &self.fine[..kept(&self.fine)],
            &self.streaks[..kept(&self.streaks)],
        );
        let mut fields = Fields {
            broad,
            low: broad,
            high: 0,
            mist: 0,
        };
        for copy in self.copies(p, now, false) {
            let q = add(p, twist(copy.over));
            let low = ball.carried_from(q, belt.east[0], belt.north, copy.ticks);
            let low = add(askew(low), copy.jump);
            let low = add(low, warp(&self.fine_warp, low, self.top - 3));
            fields.low += mul(sum(fine, &FINE, low), copy.weight);
            fields.mist += mul(sum(&self.mist, &[ONE, ONE / 2], low), copy.weight);
            let [x, y, z] = ball.carried_from(q, belt.east[1], 0, copy.ticks);
            let high = add(askew([mul(x, STRETCH), mul(y, STRETCH), z]), copy.jump);
            let high = add(high, warp(&self.fine_warp, high, self.top - 3));
            fields.high += mul(sum(streaks, &STREAKS, high), copy.weight);
        }
        fields
    }

    /// Slow eddies in the prevailing wind, about +-1 at 2^16 an axis.
    pub(super) fn eddies(&self, p: Vec3, now: i64) -> Vec3 {
        let at = add(p, DRIFT.map(|d| d * now));
        std::array::from_fn(|x| self.eddies[x].sample(at) >> 6)
    }
}

/// A rotation that lays the lattice of the noise aslant to the body's axes: straight edges along the parallels and the
/// meridians showed near the middles of the faces without it.
fn askew([x, y, z]: Vec3) -> Vec3 {
    [
        (2 * x - y + 2 * z) / 3,
        (2 * x + 2 * y - z) / 3,
        (2 * y + 2 * z - x) / 3,
    ]
}

fn sum(octaves: &[Noise], gains: &[i64], p: Vec3) -> i64 {
    octaves
        .iter()
        .zip(gains)
        .map(|(noise, gain)| (noise.sample(p) * gain) >> 22)
        .sum()
}

fn warp(noise: &Vec3Noise, p: Vec3, m: u32) -> Vec3 {
    std::array::from_fn(|x| (noise[x].sample(p) * (WARP << (m - 16))) >> 22)
}

impl Ball {
    /// Where the air at `p` was `ticks` ago, under winds over the cosine of the latitude in cm/s.
    fn carried_from(&self, p: Vec3, east: i64, north: i64, ticks: i64) -> Vec3 {
        let turn = self.turn(east, ticks) as u32;
        let (s, c) = (sin(turn), cos(turn));
        let [x, y, z] = p;
        // The wind to the north points to (-xz, -yz, 1 - z^2) on the unit ball.
        let way = self.units(north, ticks);
        let q = [((x * c + y * s) >> 30), ((y * c - x * s) >> 30), z];
        let lift = (z << 16) / self.radius;
        let rise = [
            -mul(q[0], lift),
            -mul(q[1], lift),
            self.radius - mul(z, lift),
        ];
        sub(q, rise.map(|r| ((r << 16) / self.radius * way) >> 16))
    }
}
