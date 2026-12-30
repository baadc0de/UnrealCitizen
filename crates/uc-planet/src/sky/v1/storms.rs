//! Storms without memory: body and time are cut into birth cells, every cell draws its storms from the hash, and where a
//! storm is and how strong is a closed form of its age. A higher birth rate adds draws and keeps the ones that were there.
use super::{Ball, BodySky, climate::Belt};
use crate::{
    hash::{mix, stream},
    lattice::{direction, place},
    sky::{
        Body, KEYFRAME_TICKS, Storm, StormId, StormKind, Strike,
        fixed::{ONE, TURN, UNIT, Vec3, add, axes, blend, cos, cross, dot, mul, sin, smooth, sqrt, sub},
    },
};

const MINUTE: i64 = KEYFRAME_TICKS as i64;
const HOUR: i64 = 60 * MINUTE;

/// Lows: draws in one slot of 10 hours over the whole body at rate 1, and the share of them that is born.
const LOW_SLOT: i64 = 10 * HOUR;
const LOW_DRAWS: i64 = 4;
const LOW_SHARE: i64 = 49_152;
const LOW_LIFE: [i64; 2] = [20 * HOUR, 60 * HOUR];
/// Metres on a body of 1,000 km and more; a smaller body has smaller ones.
const LOW_RADIUS: [i64; 2] = [100_000, 250_000];
const LOW_SPEED: [i64; 2] = [500, 1_500];
/// Sine of the latitude of birth at 2^30: 35 to 51 degrees. The track leads up to 20 degrees towards the pole.
const LOW_BIRTH: [i64; 2] = [616_000_000, 834_000_000];
const LOW_TILT: [i64; 2] = [TURN * 4 / 360, TURN * 10 / 360];

/// Thunder: draws in one hour and birth cell of 100 x 100 km at rate 1.
const CELL_DRAWS: i64 = 7;
const CELL_LIFE: [i64; 2] = [30 * MINUTE, 90 * MINUTE];
const CELL_RADIUS: [i64; 2] = [5_000, 12_000];
const CELL_SPEED: [i64; 2] = [500, 2_000];
/// The storms of one birth cell and hour stand along a line: metres from its middle, along it and to its sides.
const CELL_LINE: [i64; 2] = [70_000, 14_000];
/// A birth cell is 2^17 lattice cells wide, 75 to 100 km.
const CELL_SHIFT: u8 = 17;
/// The high deck of a thunder cell is this many times as wide as its rain.
const ANVIL: i64 = 4;
/// The most by which torn edges push a cell's radius outwards, at 2^16.
const TORN: i64 = 90_000;

/// Slots are stored from this one on, so that the storms of a body's first hours have numbers.
const FIRST_SLOT: i64 = -16;

/// A place where thunder is born.
pub(super) struct BirthCell {
    face: u8,
    i: u32,
    j: u32,
    middle: Vec3,
    /// Units from the middle to the farthest corner.
    half: i64,
    /// Area against 100 x 100 km at 2^16.
    area: i64,
}

/// What a storm is born with.
struct Birth {
    id: StormId,
    kind: StormKind,
    born: i64,
    life: i64,
    radius_m: i64,
    peak: i64,
    speed: i64,
    /// The track is a circle on the unit ball: `middle + x cos + y sin`.
    middle: Vec3,
    x: Vec3,
    y: Vec3,
}

/// A storm at one tick.
pub(super) struct Live {
    birth: Birth,
    /// Unit vector and place.
    up: Vec3,
    pub at: Vec3,
    pub axes: [Vec3; 2],
    velocity: Vec3,
    /// Units.
    pub radius: i64,
    pub strength: i64,
}

/// The part of a body that is asked for: a cap of the ball.
#[derive(Clone, Copy)]
pub(super) struct Cap {
    pub middle: Vec3,
    pub radius: i64,
}

impl Cap {
    pub(super) fn near(&self, p: Vec3, reach: i64) -> bool {
        let d = sub(p, self.middle);
        let r = self.radius + reach;
        dot(d, d) <= r * r
    }
}

/// The draws of one storm.
#[derive(Clone, Copy)]
struct Draw(u64);

impl Draw {
    fn new(stream: u64, id: StormId) -> Self {
        Self(mix(stream ^ id.0))
    }

    /// The n-th draw, 0 to 2^32 - 1.
    fn get(self, n: u64) -> i64 {
        (mix(self.0.wrapping_add((n + 1).wrapping_mul(0x9E37_79B9_7F4A_7C15))) >> 32) as i64
    }

    fn between(self, n: u64, [lo, hi]: [i64; 2]) -> i64 {
        lo + (((hi - lo) * self.get(n)) >> 32)
    }
}

pub(super) fn birth_cells(k: u8, body: &Body) -> Vec<BirthCell> {
    let level = k - CELL_SHIFT;
    let n = 1u32 << level;
    let mut cells = Vec::with_capacity(6 * (n * n) as usize);
    for face in 0..6 {
        for i in 0..n {
            for j in 0..n {
                let at = |a, b| {
                    let (a, b) = (i64::from(2 * i) + a, i64::from(2 * j) + b);
                    place(direction(face, a, b, 2 * i64::from(n)), body.radius_m)
                };
                let corners = [at(0, 0), at(2, 0), at(2, 2), at(0, 2)];
                let middle = at(1, 1);
                let half = corners
                    .iter()
                    .map(|&c| {
                        let d = sub(c, middle);
                        sqrt(dot(d, d)) + 1
                    })
                    .max()
                    .unwrap();
                // Half the cross product of the diagonals, in steps of 16 m.
                let side = |p, q| sub(p, q).map(|c| c >> 14);
                let (p, q) = (side(corners[2], corners[0]), side(corners[3], corners[1]));
                let normal: Vec3 = [
                    p[1] * q[2] - p[2] * q[1],
                    p[2] * q[0] - p[0] * q[2],
                    p[0] * q[1] - p[1] * q[0],
                ];
                let area = sqrt(dot(normal, normal)) / 2 * ONE / (6_250 * 6_250);
                cells.push(BirthCell { face, i, j, middle, half, area });
            }
        }
    }
    cells
}

impl StormId {
    fn pack(body: u8, kind: StormKind, slot: i64, cell: usize, draw: i64) -> Self {
        let slot = (slot - FIRST_SLOT) as u64;
        Self(
            (u64::from(body) << 56)
                | ((kind as u64) << 54)
                | (slot << 20)
                | ((cell as u64) << 8)
                | draw as u64,
        )
    }

    /// (body, kind, slot, cell, draw), or nothing for bits that no storm has.
    fn parts(self) -> Option<(u8, StormKind, i64, usize, i64)> {
        let kind = match (self.0 >> 54) & 3 {
            0 => StormKind::Low,
            1 => StormKind::Cell,
            _ => return None,
        };
        let slot = ((self.0 >> 20) & ((1 << 34) - 1)) as i64 + FIRST_SLOT;
        let cell = ((self.0 >> 8) & 0xFFF) as usize;
        Some(((self.0 >> 56) as u8, kind, slot, cell, (self.0 & 0xFF) as i64))
    }
}

/// The share of draw number `draw` that a rate lets through, at 2^16.
fn admitted(per_slot: i64, rate_q8: u16, draw: i64) -> i64 {
    ((per_slot * i64::from(rate_q8) - (draw << 8)) << 8).clamp(0, ONE)
}

fn draws(per_slot: i64, rate_q8: u16) -> i64 {
    (per_slot * i64::from(rate_q8) + 255) >> 8
}

impl Birth {
    fn at(self, ball: &Ball, now: i64) -> Live {
        let age = now - self.born;
        let share = (age << 16) / self.life;
        let grown = match self.kind {
            StormKind::Low => mul(smooth(share, 0, ONE / 3), smooth(ONE - share, 0, ONE * 2 / 5)),
            StormKind::Cell => mul(smooth(share, 0, ONE / 3), smooth(ONE - share, 0, ONE / 2)),
        };
        let across = sqrt(dot(self.x, self.x));
        let turn = ((i64::from(ball.turn(self.speed, age)) << 30) / across) as u32;
        let up = add(self.middle, blend(self.x, cos(turn), self.y, sin(turn)));
        let ahead = blend(self.x, -sin(turn), self.y, cos(turn));
        Live {
            up,
            at: up.map(|c| (c * ball.radius) >> 30),
            axes: axes(up),
            velocity: ahead.map(|c| c * self.speed / across),
            radius: mul(self.radius_m * 1024, ONE * 3 / 4 + grown / 4),
            strength: mul(self.peak, grown),
            birth: self,
        }
    }
}

impl Live {
    pub(super) fn passport(&self) -> Storm {
        Storm {
            id: self.birth.id,
            kind: self.birth.kind,
            born: self.birth.born,
            life_ticks: self.birth.life as u32,
            place: self.up.map(|c| c as i32),
            velocity: self.velocity.map(|c| c as i16),
            radius_m: (self.radius >> 10) as u32,
            strength: mul(self.strength, 255) as u8,
        }
    }
}

impl BodySky {
    fn low(&self, slot: i64, draw: i64) -> Option<Birth> {
        let id = StormId::pack(self.body.id, StormKind::Low, slot, 0, draw);
        let d = Draw::new(self.storms, id);
        if d.get(0) >> 16 >= mul(admitted(LOW_DRAWS, self.body.storm_rate_q8, draw), LOW_SHARE) {
            return None;
        }
        let side = if d.get(1) >> 31 == 0 { 1 } else { -1 };
        let z = d.between(2, LOW_BIRTH);
        let lon = d.get(3) as u32;
        let out = [cos(lon), sin(lon), 0];
        let level = sqrt((1 << 60) - z * z);
        let birth = [(out[0] * level) >> 30, (out[1] * level) >> 30, side * z];
        // Round an axis that leans to the place of birth, the track starts at its end nearest to the equator.
        let tilt = d.between(4, LOW_TILT) as u32;
        let axis = blend(out, side * sin(tilt), [0, 0, UNIT], cos(tilt));
        let along = dot(axis, birth) >> 30;
        let middle = axis.map(|c| (c * along) >> 30);
        let small = i64::from(self.body.radius_m).min(1_000_000);
        Some(Birth {
            id,
            kind: StormKind::Low,
            born: slot * LOW_SLOT + d.between(5, [0, LOW_SLOT]),
            life: d.between(6, LOW_LIFE),
            radius_m: d.between(7, LOW_RADIUS) * small / 1_000_000,
            peak: d.between(8, [ONE * 5 / 8, ONE]),
            speed: d.between(9, LOW_SPEED),
            middle,
            x: sub(birth, middle),
            y: cross(axis, birth),
        })
    }

    /// The thunder cell of a draw, when it is alive at `now` and can touch `cap`.
    fn cell(&self, hour: i64, cell: usize, draw: i64, now: i64, cap: Option<(Cap, i64)>) -> Option<Birth> {
        let id = StormId::pack(self.body.id, StormKind::Cell, hour, cell, draw);
        let d = Draw::new(self.storms, id);
        let born = hour * HOUR + d.between(5, [0, HOUR]);
        let life = d.between(6, CELL_LIFE);
        let from = &self.cells[cell];
        let share = mul(admitted(CELL_DRAWS, self.body.storm_rate_q8, draw), from.area);
        let lot = d.get(0) >> 16;
        if now < born || now >= born + life || lot >= share {
            return None;
        }
        // The line of the cell and hour, then the place along it.
        let line = Draw::new(self.lines, StormId(id.0 & !0xFF));
        let shift = CELL_SHIFT;
        let across = |cell: u32, n| (i64::from(cell) << shift) + (line.get(n) >> (32 - shift));
        let side = direction(from.face, across(from.i, 0), across(from.j, 1), 1 << self.k);
        let middle = place(side, self.body.radius_m);
        let [east, pole] = axes(middle.map(|c| (c << 30) / self.ball.radius));
        let turn = line.get(2) as u32;
        let [along, aside] = [0, 1].map(|x| {
            // Two draws added: denser in the middle.
            let most = CELL_LINE[x] * 512;
            let n = 3 + 8 * x as u64;
            d.between(n, [-most, most]) + d.between(n + 1, [-most, most])
        });
        let step = add(
            blend(east, cos(turn), pole, sin(turn)).map(|c| (c * along) >> 30),
            blend(pole, cos(turn), east, -sin(turn)).map(|c| (c * aside) >> 30),
        );
        let birth = add(middle, step);
        let speed = d.between(9, CELL_SPEED);
        if let Some((cap, reach)) = cap
            && !cap.near(birth, reach + self.ball.units(speed, now - born))
        {
            return None;
        }
        let far = sqrt(dot(birth, birth));
        let up = birth.map(|c| (c << 30) / far);
        let belt = Belt::at(up[2]);
        let share = mul(share, thunder(&belt));
        if lot >= share {
            return None;
        }
        // Clusters: only under the thick part of the broad cloud of the hour's middle.
        let broad = self.fair.broad(&self.ball, birth, &belt, hour * HOUR + HOUR / 2, [0; 3]);
        if lot >= mul(share, smooth(broad, CLUSTER[0], CLUSTER[1])) {
            return None;
        }
        // With the wind between the decks, 40 degrees to either side.
        let [east, pole] = axes(up);
        let back = if belt.east[0] + belt.east[1] < 0 { 1 << 31 } else { 0u32 };
        let course = back.wrapping_add(d.between(10, [-TURN / 9, TURN / 9]) as u32);
        Some(Birth {
            id,
            kind: StormKind::Cell,
            born,
            life,
            // Most are small.
            radius_m: CELL_RADIUS[0] + ((d.between(7, [0, CELL_RADIUS[1] - CELL_RADIUS[0]]) * d.get(13)) >> 32),
            peak: d.between(8, [ONE / 2, ONE]),
            speed,
            middle: [0; 3],
            x: up,
            y: blend(east, cos(course), pole, sin(course)),
        })
    }

    /// The storms alive at `now`, those that can touch the cap `at` when it is given: lows, then cells, each by id.
    pub(super) fn live(&self, now: i64, at: Option<(Cap, i64)>) -> [Vec<Live>; 2] {
        let mut lows = Vec::new();
        let rate = self.body.storm_rate_q8;
        for slot in (now - LOW_LIFE[1]).div_euclid(LOW_SLOT)..=now.div_euclid(LOW_SLOT) {
            for draw in 0..draws(LOW_DRAWS, rate) {
                if let Some(birth) = self.low(slot, draw)
                    && (birth.born..birth.born + birth.life).contains(&now)
                {
                    let low = birth.at(&self.ball, now);
                    if at.is_none_or(|(cap, _)| cap.near(low.at, low.radius)) {
                        lows.push(low);
                    }
                }
            }
        }
        let mut cells = Vec::new();
        let travel = self.ball.units(CELL_SPEED[1], CELL_LIFE[1]);
        let line = (CELL_LINE[0] + CELL_LINE[1]) * 1024;
        let near: Vec<usize> = (0..self.cells.len())
            .filter(|&c| {
                let cell = &self.cells[c];
                at.is_none_or(|(cap, reach)| cap.near(cell.middle, cell.half + line + travel + reach))
            })
            .collect();
        for hour in (now - CELL_LIFE[1]).div_euclid(HOUR)..=now.div_euclid(HOUR) {
            for &cell in &near {
                for draw in 0..draws(CELL_DRAWS, rate) {
                    if let Some(birth) = self.cell(hour, cell, draw, now, at) {
                        cells.push(birth.at(&self.ball, now));
                    }
                }
            }
        }
        [lows, cells]
    }

    pub(super) fn strikes(&self, id: StormId, minute: u32, out: &mut Vec<Strike>) {
        let now = i64::from(minute) * MINUTE;
        let Some((_, StormKind::Cell, hour, cell, draw)) = id.parts() else {
            return;
        };
        if cell >= self.cells.len() || draw >= draws(CELL_DRAWS, self.body.storm_rate_q8) {
            return;
        }
        let Some(birth) = self.cell(hour, cell, draw, now, None) else {
            return;
        };
        let storm = birth.at(&self.ball, now);
        let d = Draw(mix(self.lightning ^ id.0) ^ u64::from(minute));
        let count = (storm.strength * STRIKES + (d.get(0) >> 16)) >> 16;
        for n in 0..count as u64 {
            let [when, way, far, strength] = [1, 2, 3, 4].map(|x| d.get(4 * n + x));
            let out_by = sqrt(far << 32) >> 16;
            let step = blend(storm.axes[0], cos(way as u32), storm.axes[1], sin(way as u32));
            let step = step.map(|c| (c * mul(storm.radius, out_by)) >> 30);
            let place = add(storm.at, step).map(|c| ((c << 30) / self.ball.radius) as i32);
            out.push(Strike {
                tick: (now + ((when * MINUTE) >> 32)) as u64,
                place,
                strength: (64 + ((strength * 191) >> 32)) as u8,
            });
        }
        out.sort_by_key(|s| (s.tick, s.place));
    }
}

/// Flashes a minute of the strongest cell.
const STRIKES: i64 = 12;

/// The broad cloud from which on thunder is born, and from which on every draw is, at 2^16.
const CLUSTER: [i64; 2] = [-6_000, 16_000];

/// How readily a climate makes thunder, at 2^16: warm and wet.
fn thunder(belt: &Belt) -> i64 {
    mul(smooth(belt.temperature, 0, 2_300), smooth(belt.moist, ONE / 4, ONE * 3 / 4))
}

/// A thunder cell as the nodes of one level see it.
pub(super) struct CellShape {
    pub at: Vec3,
    /// Square of the radius of the rain, spread over at least a node's cell.
    pub core: i64,
    /// Strength of the middle after spreading, at 2^16.
    pub strength: i64,
    /// Units beyond which the cell does nothing.
    pub reach: i64,
}

impl CellShape {
    /// `spacing`: units between two nodes of the level. A storm smaller than a node's cell counts by its share of it, so
    /// the sum over the nodes is the same at every level.
    pub(super) fn new(storm: &Live, spacing: i64) -> Self {
        let own = storm.radius * storm.radius;
        let core = own + spacing * spacing * 5 / 8;
        Self {
            at: storm.at,
            core,
            strength: storm.strength * (own >> 16) / (core >> 16),
            reach: mul(sqrt(core) * ANVIL, TORN),
        }
    }

    /// The farthest that any cell reaches at a spacing.
    pub(super) fn farthest(spacing: i64) -> i64 {
        let own = CELL_RADIUS[1] * 1024;
        mul((sqrt(own * own + spacing * spacing * 5 / 8) + 1) * ANVIL, TORN)
    }

    /// Shares of the core and of the high deck at a place; `torn` pushes the edges in and out.
    pub(super) fn shares(&self, p: Vec3, torn: i64) -> Option<[i64; 2]> {
        let d = sub(p, self.at);
        let d2 = dot(d, d);
        if d2 >= self.reach * self.reach {
            return None;
        }
        let q = (d2 >> 8) / (self.core >> 24);
        let q = q + mul(q, torn);
        let bump = |q: i64| {
            let rest = (ONE - q).max(0);
            mul(rest, rest)
        };
        Some([mul(bump(q), self.strength), mul(bump(q / (ANVIL * ANVIL)), self.strength)])
    }
}

/// The streams of a body's storms, of the lines that thunder stands along, and of lightning.
pub(super) fn streams(seed: u64, body: u8) -> [u64; 3] {
    [9_900, 9_903, 9_901].map(|salt| stream(seed, body, salt))
}
