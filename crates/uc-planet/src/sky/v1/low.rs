//! The shape of a low: a comma of cloud. One straight arm is laid along a ray and the plane is wound up around the middle,
//! more the nearer to it, so the arm becomes a spiral band that trails the turning wind; behind it the air is dry.
use super::storms::Live;
use crate::sky::fixed::{ONE, TURN, Vec3, cos, dot, mul, sin, smooth, sqrt, sub};

/// The winding between the edge and the middle at full strength.
const WOUND: i64 = TURN * 9 / 16;
/// The arm's direction at the edge: from east towards the pole, so the tail hangs towards the equator.
const TAIL: i64 = -TURN * 6 / 16;
/// How far the wind winds up the fine clouds within the life of one copy.
const STIRRED: i64 = TURN * 5 / 8;
/// The strongest mean wind at 10 m and at 8 km of the strongest low, cm/s.
const WIND: [i64; 2] = [2_200, 2_800];

/// A place in the frame of a low: along its east and pole axes, shares of the radius at 2^16.
pub(super) struct Near<'a> {
    low: &'a Live,
    x: i64,
    y: i64,
    /// Distance from the middle.
    q: i64,
    /// (1 - q^2)^2: 1 in the middle, level at the edge.
    window: i64,
}

/// What a low adds at a place, shares at 2^16.
pub(super) struct Part {
    /// Raises the low and the high deck's noise before it is cut to a cover.
    pub low: i64,
    pub high: i64,
    pub band: i64,
    /// 1 in the middle of the strongest low, level at the edge.
    pub depth: i64,
}

impl<'a> Near<'a> {
    pub(super) fn new(low: &'a Live, p: Vec3) -> Option<Self> {
        let d = sub(p, low.at);
        if dot(d, d) >= low.radius * low.radius {
            return None;
        }
        let [x, y] = low
            .axes
            .map(|axis| ((dot(d, axis) >> 30) << 16) / low.radius);
        let q2 = (x * x + y * y) >> 16;
        let rest = (ONE - q2).max(0);
        Some(Self {
            low,
            x,
            y,
            q: sqrt(q2 << 16),
            window: mul(rest, rest),
        })
    }

    fn turned(&self, turn: i64) -> [i64; 2] {
        let (s, c) = (sin(turn as u32), cos(turn as u32));
        [
            (self.x * c + self.y * s) >> 30,
            (self.y * c - self.x * s) >> 30,
        ]
    }

    fn wound(&self) -> i64 {
        let rest = (ONE - self.q).max(0);
        mul(mul(WOUND, mul(rest, rest)), self.low.strength)
    }

    /// The shift, in units, to where the noise under this place is read when a share `over` of a copy's life has passed.
    pub(super) fn twist(&self, over: i64) -> Vec3 {
        let stirred = mul(mul(mul(STIRRED, self.window), self.low.strength), over);
        let [x, y] = self.turned(self.wound() + stirred);
        let (dx, dy) = (
            mul(x - self.x, self.low.radius),
            mul(y - self.y, self.low.radius),
        );
        let [east, pole] = self.low.axes;
        std::array::from_fn(|k| (east[k] * dx + pole[k] * dy) >> 30)
    }

    pub(super) fn part(&self) -> Part {
        let [x, y] = self.turned(self.wound() + TAIL);
        let along = smooth(x, -ONE / 12, ONE / 4);
        // Behind the band (y < 0) it ends sharply, before it the cloud thins out.
        let before = smooth(-y, -ONE / 6 - self.q / 2, 0);
        let behind = smooth(y, -ONE / 16 - self.q / 8, 0);
        let band = mul(along, if y >= 0 { before } else { behind });
        let head = smooth(-self.q, -ONE * 3 / 8, -ONE / 16);
        let dry = mul(smooth(-y, 0, ONE / 6), smooth(self.q, ONE / 16, ONE / 4));
        let power = mul(self.low.strength, smooth(self.window, 0, ONE / 10));
        let share = |s: i64| mul(s, power);
        Part {
            low: share(band.max(head) * 7 / 8 - dry * 5 / 8),
            high: share(band.max(head) * 3 / 4 + smooth(y, -ONE / 8, ONE / 2) / 4 - dry / 2),
            band: share(band.max(head * 3 / 4)),
            depth: mul(self.window, self.low.strength),
        }
    }

    /// Wind round the middle, strongest at 0.45 of the radius, and near the ground a quarter of it inwards; cm/s.
    pub(super) fn wind(&self) -> [Vec3; 2] {
        let [east, pole] = self.low.axes;
        [(WIND[0], ONE / 4), (WIND[1], -ONE / 8)].map(|(most, inwards)| {
            // 3.5 q (1 - q^2)^2 peaks at 1.
            let v = mul(mul(most * 7 / 2, self.window), self.low.strength);
            let (x, y) = (
                -self.y - mul(self.x, inwards),
                self.x - mul(self.y, inwards),
            );
            let (x, y) = (mul(v, x), mul(v, y));
            std::array::from_fn(|k| (east[k] * x + pole[k] * y) >> 30)
        })
    }
}
