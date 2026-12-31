//! Fair weather: noise that the prevailing wind carries. Every field is two copies half a life apart; each is carried
//! for one life and comes back from a new hash while it cannot be seen. Their weights are a sine and a cosine of one
//! angle, so their squares sum to 1 and the spread of the field never changes.
//!
//! The clouds are long bands. Noise that is squeezed along one axis lies in thin sheets, and the ball cuts sheets into
//! bands that run side by side; the place is bent twice before the noise is read, so they bend together and hook round.
//! There are three axes, and by regions another one rules, so bands of different directions meet at angles. A band is a
//! line where the noise is zero, and such a line never ends: so the spacing changes from place to place, one flank grows
//! flat until two bands are one, and the bands stand in groups with open areas between them. Along with every band goes
//! finer noise in sheets of its own direction, which frays its flanks and its ends; the streaks of the high deck lie
//! across the bands.
use super::{Ball, climate::Belt};
use crate::{
    climate,
    hash::{mix, stream},
    noise::{self, Noise},
    sky::fixed::{ONE, Vec3, add, cos, mul, sin, smooth, sub},
};

/// Strength of the two broad octaves (524 and 262 km on the 1,000 km body) at 2^16: decks and wide clear regions.
const BROAD: [i64; 2] = [78_000, 60_000];
/// How far a place is shifted before the broad noise and the bands are read, in cells of the same two sizes, at 2^16.
const BEND: [i64; 2] = [50_000, 36_000];
/// Strength of the bands at 2^16, and the part of it that is left between their groups.
const BANDS: i64 = 110_000;
const WEAKEST: i64 = 20_000;
/// How many times a sheet of the bands' noise is longer than thick, at 2^16: 131 by 43 km on the 1,000 km body.
const SQUEEZE: i64 = 200_000;
/// By how much an axis loses against the others where it stands upright on the ball, at 2^16: there its sheets lie flat.
const UPRIGHT: i64 = 130_000;
/// Half the width of the step from one ruling axis to another, in noise at 2^16.
const BORDER: i64 = 8_000;
/// How far the sheets are pushed along their axis by the noise that changes their spacing, in cells of their length.
const PUSH: i64 = 3 * ONE;
/// The most by which one flank of a band is made flatter and the other steeper: next to 2, two bands become one.
const LOPSIDED: i64 = ONE * 7 / 4;
/// The noise at which a group of bands begins and is whole, and the mean share of the ground in a group.
const GROUP: [i64; 2] = [-10_000, 15_000];
const GROUPED: i64 = ONE * 29 / 64;
/// How much lower the noise is in the open areas between the groups.
const OPEN: i64 = 20_000;
/// Twice the mean of the noise's absolute value: what a crest `CREST - 2 |noise|` is above zero, so that its mean is 0.
const CREST: i64 = noise::ONE * 415 / 1_000;
/// Strength of the finer octaves, from an eighth of the broadest on (65 km) down to a node's spacing. The second breaks
/// the bands up into clumps, the last two are crests, which billow the edges and fray the ends.
const FINE: [i64; 4] = [8_000, 28_000, 14_600, 11_000];
const CRESTS_FROM: usize = 2;
/// Strength of the streaks of the high deck, from a sixteenth of the broadest on (33 km), and how thin they are for their
/// length, at 2^16.
const STREAKS: [i64; 3] = [26_000, 22_000, 14_000];
const STRETCH: i64 = 16_000;
/// How far a place is shifted before the streaks are read, as below: less, for with more they curl.
const BENT: i64 = 18_000;
/// The way by which a low shifts a place, in metres along the three axes together: there the frays and the streaks begin
/// to go, and there they are gone. Wound up any further they are thinner than the nodes are apart.
const WOUND: [i64; 2] = [20_000, 90_000];
/// How far a place is shifted before the finer noise is read, in cells of the shifting noise, at 2^16.
const WARP: i64 = 36_000;
/// Spread of the time of rebirth over the body, in lives, at 2^16.
const SPREAD: i64 = 50_000;
/// Life of the finer copies on the 1,000 km body, 256 minutes; the broad ones live six times as long.
const FINE_LIFE: u32 = 8;
/// The noise that winds and rebirths are read from moves through the body at about 4 m/s, in units a tick.
const DRIFT: Vec3 = [51, -37, 29];

pub(super) struct Fair {
    /// `ilog2` of the widest cell of noise.
    top: u32,
    jumps: u64,
    broad: [Noise; 2],
    bend: [Vec3Noise; 2],
    /// Where which axis rules, and the bands across it.
    rulers: Vec3Noise,
    sheets: Vec3Noise,
    frays: Vec3Noise,
    /// What makes the bands uneven: their spacing, their width, and where a group of them stands.
    uneven: Vec3Noise,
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
    /// The finer octaves of the low deck alone, and what frays its bands.
    pub clumps: i64,
    pub frays: i64,
    pub high: i64,
    pub mist: i64,
}

/// One of the two copies of a field.
struct Copy {
    /// Ticks since the middle of its life as it is without a shift, and the share of its life that is over here.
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
        let down = |salt: u32, from: u32, count: usize| {
            (least(0)..=from)
                .rev()
                .take(count)
                .map(|m| noise(salt + m, m))
                .collect()
        };
        Self {
            top,
            jumps: stream(seed, body, 9_000),
            broad: std::array::from_fn(|o| noise(10 + o as u32, top - o as u32)),
            bend: [three(70, top), three(20, top - 1)],
            rulers: three(80, top),
            sheets: three(90, (top - 2).max(25)),
            frays: three(150, (top - 3).max(23)),
            uneven: three(140, top - 1),
            fine: down(100, top - 3, FINE.len()),
            fine_warp: three(30, top - 3),
            streaks: down(200, (top - 4).max(23), STREAKS.len()),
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
        let bands = if self.has_bands(level) { 0 } else { BANDS };
        (squares + bands * bands).isqrt()
    }

    /// The bands are about 40 km wide on the big body: nodes 12 km apart still show them, a coarser level leaves them out.
    fn has_bands(&self, level: u8) -> bool {
        self.top.saturating_sub(4).max(23) >= least(level)
    }

    /// `ilog2` of the length of the bands' sheets.
    fn sheets_m(&self) -> u32 {
        (self.top - 2).max(25)
    }

    fn life(&self, broad: bool) -> i64 {
        let minutes = (FINE_LIFE + 2 * u32::from(broad) + self.top)
            .saturating_sub(29)
            .max(3);
        let life = 3_600 << minutes;
        if broad { life * 3 / 2 } else { life }
    }

    fn copies(&self, p: Vec3, now: i64, broad: bool) -> [Copy; 2] {
        let life = self.life(broad);
        let shift = (self.when.sample(p) * mul(life, SPREAD)) >> 22;
        [0, 1].map(|c| {
            let t = now + shift + c * life / 2;
            let (n, age) = (t.div_euclid(life), t.rem_euclid(life));
            let key = ((n as u64) << 4) | ((c as u64) << 3) | (u64::from(broad) << 2);
            Copy {
                // (without the shift: every place counts from the same moment, so that the whole copy goes with the wind)
                ticks: age - life / 2 - shift,
                over: (age << 16) / life,
                weight: sin(((age << 31) / life) as u32) >> 14,
                jump: std::array::from_fn(|x| (mix(self.jumps ^ (key + x as u64)) >> 20) as i64),
            }
        })
    }

    /// Where a copy of the broad fields is read for a place, and the place that the air comes from, aslant.
    fn bent(&self, ball: &Ball, p: Vec3, belt: &Belt, copy: &Copy) -> [Vec3; 2] {
        let aslant = askew(ball.carried_from(p, belt.cloud[0], belt.cloud[1], copy.ticks));
        let mut from = add(aslant, copy.jump);
        for (o, noise) in self.bend.iter().enumerate() {
            from = add(from, warp(noise, from, BEND[o], self.top - o as u32));
        }
        [from, aslant]
    }

    /// The broad field alone, which says where thunder is born. `p` in units; `twist` is the shift by the lows' bands.
    pub(super) fn broad(&self, ball: &Ball, p: Vec3, belt: &Belt, now: i64, twist: Vec3) -> i64 {
        self.copies(p, now, true)
            .iter()
            .map(|copy| {
                let [from, _] = self.bent(ball, add(p, twist), belt, copy);
                mul(sum(&self.broad, &BROAD, from), copy.weight)
            })
            .sum()
    }

    /// The bands, what frays them, and the share of each axis in ruling them.
    fn bands(&self, ball: &Ball, [from, aslant]: [Vec3; 2]) -> (i64, i64, Vec3) {
        let ruler: Vec3 = std::array::from_fn(|axis| self.rulers[axis].sample(from) >> 6);
        let [spacing, width, group] = std::array::from_fn(|k| self.uneven[k].sample(from) >> 6);
        let group = smooth(group, GROUP[0], GROUP[1]);
        // The spacing changes where the sheets are pushed along their axis, unevenly from place to place.
        let push = (spacing * PUSH) >> (32 - self.sheets_m());
        let lopsided = mul(width, 6 * ONE).clamp(-LOPSIDED, LOPSIDED);
        let score: Vec3 = std::array::from_fn(|axis| {
            let upright = (aslant[axis] << 16) / ball.radius;
            ruler[axis] - mul(mul(upright, upright), UPRIGHT)
        });
        let (mut value, mut squares, mut frays, mut rule) = (0, 0, 0, [0; 3]);
        for axis in 0..3 {
            let (next, last) = ((axis + 1) % 3, (axis + 2) % 3);
            let lead = score[axis] - score[next].max(score[last]);
            let weight = smooth(lead, -BORDER, BORDER);
            if weight == 0 {
                continue;
            }
            let mut at = from;
            at[axis] = mul(at[axis], SQUEEZE) + push;
            let sheet = self.sheets[axis].sample(at);
            let crest = CREST - 2 * sheet.abs() + mul(lopsided, sheet);
            let gain = mul(BANDS, WEAKEST + mul(ONE - WEAKEST, group));
            value += mul((crest * gain) >> 22, weight);
            squares += weight * weight;
            frays += mul(self.frays[axis].sample(at) >> 6, weight);
            rule[axis] = weight;
        }
        // (where two axes meet, the spread stays)
        let value = (value << 16) / squares.isqrt() + mul(group - GROUPED, OPEN);
        (value, frays, rule)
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
        let (mut broad, mut bands, mut frays, mut rules) = (0, 0, 0, [0; 3]);
        let shift = twist(0);
        let wound = add(p, shift);
        let still = shift.iter().map(|c| c.abs()).sum::<i64>() >> 10;
        let still = ONE - smooth(still, WOUND[0], WOUND[1]);
        for copy in self.copies(p, now, true) {
            let read = self.bent(ball, wound, belt, &copy);
            broad += mul(sum(&self.broad, &BROAD, read[0]), copy.weight);
            if self.has_bands(level) {
                let (value, torn, rule) = self.bands(ball, read);
                bands += mul(value, copy.weight);
                frays += mul(torn, copy.weight);
                let square = mul(copy.weight, copy.weight);
                rules = add(rules, rule.map(|weight| mul(weight, square)));
            }
        }
        // (the finest octave of both is the one that level 0 needs)
        let kept = |octaves: &[Noise], from: u32| {
            let finest = from + 1 - octaves.len() as u32;
            octaves.len() - (least(level).saturating_sub(finest) as usize).min(octaves.len())
        };
        let fine = &self.fine[..kept(&self.fine, self.top - 3)];
        let streaks = &self.streaks[..kept(&self.streaks, (self.top - 4).max(23))];
        let mut fields = Fields {
            broad,
            low: broad + bands,
            clumps: 0,
            frays: mul(frays, still),
            high: 0,
            mist: 0,
        };
        for copy in self.copies(p, now, false) {
            let q = add(p, twist(copy.over));
            let ground = ball.carried_from(q, belt.east[0], belt.north, copy.ticks);
            let ground = add(askew(ground), copy.jump);
            fields.mist += mul(sum(&self.mist, &[ONE, ONE / 2], ground), copy.weight);
            let low = ball.carried_from(q, belt.cloud[0], belt.cloud[1], copy.ticks);
            let low = add(askew(low), copy.jump);
            let low = add(low, warp(&self.fine_warp, low, WARP, self.top - 3));
            let split = fine.len().min(CRESTS_FROM);
            let mut clumps = sum(&fine[..split], &FINE, low);
            for (noise, gain) in fine.iter().zip(FINE).skip(split) {
                clumps += ((CREST - 2 * noise.sample(low).abs()) * gain) >> 22;
            }
            fields.clumps += mul(clumps, copy.weight);
            let high = ball.carried_from(q, belt.east[1], 0, copy.ticks);
            let high = add(askew(high), copy.jump);
            let high = add(high, warp(&self.fine_warp, high, BENT, self.top - 3));
            for axis in (0..3).filter(|&axis| rules[axis] > 0) {
                let mut at = high;
                at[axis] = mul(at[axis], STRETCH);
                let share = mul(mul(rules[axis], still), copy.weight);
                fields.high += mul(sum(streaks, &STREAKS, at), share);
            }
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

/// The shift of a place by up to `most` (2^16) cells of 2^m units.
fn warp(noise: &Vec3Noise, p: Vec3, most: i64, m: u32) -> Vec3 {
    std::array::from_fn(|x| (noise[x].sample(p) * (most << (m - 16))) >> 22)
}

impl Ball {
    /// Where the air at `p` was `ticks` ago, under winds over the cosine of the latitude in cm/s.
    fn carried_from(&self, p: Vec3, east: i64, north: i64, ticks: i64) -> Vec3 {
        let turn = self.turn(east, ticks) as u32;
        let (s, c) = (sin(turn), cos(turn));
        let [x, y, z] = p;
        let [to_x, to_y, _] = climate::east(p);
        // The wind to the north points to (-xz, -yz, 1 - z^2) on the unit ball.
        let way = self.units(north, ticks);
        let q = [(x * c - to_x * s) >> 30, (y * c - to_y * s) >> 30, z];
        let lift = (z << 16) / self.radius;
        let rise = [
            -mul(q[0], lift),
            -mul(q[1], lift),
            self.radius - mul(z, lift),
        ];
        sub(q, rise.map(|r| ((r << 16) / self.radius * way) >> 16))
    }
}
