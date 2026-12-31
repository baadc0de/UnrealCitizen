//! Version 1 of the weather: climate by latitude, fair weather carried by the wind, lows and thunder cells. A pure
//! function of (seed, body, place, keyframe) in whole numbers; `libm` serves only the directions, as in the lattice.
mod climate;
mod fair;
mod low;
mod sample;
mod storms;
mod witness;

pub use climate::Climate;
pub use sample::{Corners, Sample, Spot};
pub(super) use witness::witness;

use climate::Belt;
use fair::Fair;
use low::Near;
use storms::{BirthCell, Cap, CellShape, Live};

use super::{
    Body, Fall, KEYFRAME_TICKS, NODE_SHIFT, Node, Sky, SkyNode, Storm, StormId, Strike,
    fixed::{ONE, Vec3, add, dot, either, mul, sight_code, smooth, sqrt, sub},
};
use crate::{
    lattice::{coord, direction_uv, place},
    noise::Noise,
};

/// The storms are sorted for blocks of this many nodes a side.
const BLOCK: u32 = 16;

/// The weather of the bodies of one episode.
pub struct Weather {
    bodies: Vec<BodySky>,
}

/// One body with its streams of noise, made once.
struct BodySky {
    body: Body,
    k: u8,
    ball: Ball,
    fair: Fair,
    cells: Vec<BirthCell>,
    /// What `storms::flat` says of them.
    flat: i64,
    storms: u64,
    lines: u64,
    lightning: u64,
    gusts: [Noise; 2],
    gust_jumps: u64,
}

/// A radius in units of 2^-10 m, and turns against distances over it.
struct Ball {
    radius: i64,
    /// A turn at 2^32 for one unit of way, at 2^24.
    per_unit: i64,
}

impl Ball {
    fn new(radius_m: u32) -> Self {
        // 2 pi x 1,024 = 6,434.
        Self {
            radius: i64::from(radius_m) << 10,
            per_unit: (1 << 56) / (i64::from(radius_m) * 6_434),
        }
    }

    /// Units of way at a speed in cm/s.
    fn units(&self, speed: i64, ticks: i64) -> i64 {
        speed * ticks * 128 / 750
    }

    /// The angle of that way round the body, a turn at 2^32; more than one turn is not cut off.
    fn turn(&self, speed: i64, ticks: i64) -> i64 {
        (self.units(speed, ticks) * self.per_unit) >> 24
    }
}

/// The storms that one batch of nodes shares.
struct Scene {
    now: i64,
    level: u8,
    lows: Vec<Live>,
    cells: Vec<CellShape>,
}

impl Weather {
    /// Bodies of 100 to 1,300 km radius with different ids.
    pub fn new(seed: u64, bodies: &[Body]) -> Result<Self, String> {
        for (n, body) in bodies.iter().enumerate() {
            if !(100_000..=1_300_000).contains(&body.radius_m) || body.storm_rate_q8 > 1_024 {
                return Err(
                    "weather needs radius_m in 100000..=1300000 and storm_rate_q8 at most 1024"
                        .into(),
                );
            }
            if bodies[..n].iter().any(|other| other.id == body.id) {
                return Err(format!("body {} has its weather twice", body.id));
            }
        }
        let bodies = bodies
            .iter()
            .map(|&body| {
                let k = lattice_level(body.radius_m);
                let ball = Ball::new(body.radius_m);
                let cells = storms::birth_cells(k, &body);
                let [storms, lines, lightning] = storms::streams(seed, body.id);
                let (gusts, gust_jumps) = sample::gusts(seed, body.id);
                BodySky {
                    body,
                    k,
                    fair: Fair::new(seed, body.id, &ball),
                    flat: storms::flat(&ball, &cells),
                    ball,
                    cells,
                    storms,
                    lines,
                    lightning,
                    gusts,
                    gust_jumps,
                }
            })
            .collect();
        Ok(Self { bodies })
    }

    fn body(&self, id: u8) -> &BodySky {
        self.bodies
            .iter()
            .find(|sky| sky.body.id == id)
            .expect("a body without weather")
    }

    /// Lines between two edges of a face on which the finest nodes lie.
    pub fn nodes_a_side(&self, body: u8) -> u32 {
        1 << (self.body(body).k - NODE_SHIFT)
    }

    /// The fixed part of a node's weather.
    pub fn climate(&self, n: SkyNode) -> Climate {
        let sky = self.body(n.parts().0);
        Belt::at(sky.up(n.place(sky.body.radius_m))[2]).climate()
    }

    /// `count` nodes of a level from `first` on along both indexes, row by row; replaces the content of `out`. The same
    /// nodes as asked for one by one, but the storms are found once.
    pub fn nodes(
        &self,
        first: SkyNode,
        count: [u32; 2],
        level: u8,
        keyframe: u32,
        out: &mut Vec<Node>,
    ) {
        let (body, face, line, i0, j0) = first.parts();
        let sky = self.body(body);
        assert!(
            line == sky.k - NODE_SHIFT && level <= line,
            "not a node of this body"
        );
        let n = 1u32 << line;
        let lines = |from: u32, count: u32| -> Vec<f64> {
            assert!(
                count > 0 && from + ((count - 1) << level) <= n,
                "nodes beyond the face"
            );
            (0..count)
                .map(|a| coord(i64::from(from + (a << level)), i64::from(n)))
                .collect()
        };
        let (us, vs) = (lines(i0, count[0]), lines(j0, count[1]));
        let at = |u: f64, v: f64| place(direction_uv(face, u, v), sky.body.radius_m);
        // Lines of the lattice are great circles, so the cap through the farthest corner holds the whole rectangle.
        let cap = |us: &[f64], vs: &[f64]| {
            let middle = at(us[us.len() / 2], vs[vs.len() / 2]);
            let radius = [
                (0, 0),
                (us.len() - 1, 0),
                (0, vs.len() - 1),
                (us.len() - 1, vs.len() - 1),
            ]
            .map(|(a, b)| {
                let d = sub(at(us[a], vs[b]), middle);
                sqrt(dot(d, d)) + 1
            })
            .into_iter()
            .max()
            .unwrap();
            Cap { middle, radius }
        };
        let scene = sky.scene(keyframe, level, cap(&us, &vs));
        out.clear();
        out.resize(us.len() * vs.len(), Node::default());
        let (mut lows, mut cells) = (Vec::new(), Vec::new());
        for (row, vs) in vs.chunks(BLOCK as usize).enumerate() {
            for (column, block) in us.chunks(BLOCK as usize).enumerate() {
                let cap = cap(block, vs);
                lows.clear();
                lows.extend(scene.lows.iter().filter(|s| cap.near(s.at, s.radius)));
                cells.clear();
                cells.extend(scene.cells.iter().filter(|s| cap.near(s.at, s.reach)));
                for (b, &v) in vs.iter().enumerate() {
                    let start = (row * BLOCK as usize + b) * us.len() + column * BLOCK as usize;
                    for (to, &u) in out[start..].iter_mut().zip(block) {
                        *to = sky.node(at(u, v), &scene, &lows, &cells);
                    }
                }
            }
        }
    }
}

impl Sky for Weather {
    fn node(&self, n: SkyNode, level: u8, keyframe: u32) -> Node {
        let mut out = Vec::with_capacity(1);
        self.nodes(n, [1, 1], level, keyframe, &mut out);
        out[0]
    }

    fn storms(&self, body: u8, keyframe: u32, out: &mut Vec<Storm>) {
        out.clear();
        let live = self.body(body).live(ticks(keyframe), None);
        out.extend(live.iter().flatten().map(Live::passport));
    }

    fn strikes(&self, storm: StormId, minute: u32, out: &mut Vec<Strike>) {
        out.clear();
        if let Some(sky) = self
            .bodies
            .iter()
            .find(|sky| sky.body.id == (storm.0 >> 56) as u8)
        {
            sky.strikes(storm, minute, out);
        }
    }
}

/// The level of the lattice whose cells are at most 1 m wide.
fn lattice_level(radius_m: u32) -> u8 {
    (12..)
        .find(|&k| 1_570_797 * i64::from(radius_m) <= 1_000_000i64 << k)
        .unwrap()
}

fn ticks(keyframe: u32) -> i64 {
    i64::from(keyframe) * KEYFRAME_TICKS as i64
}

impl BodySky {
    fn up(&self, p: Vec3) -> Vec3 {
        p.map(|c| (c << 30) / self.ball.radius)
    }

    fn scene(&self, keyframe: u32, level: u8, cap: Cap) -> Scene {
        // A node's cell is at most (pi / 2) R / n wide.
        let spacing = (self.ball.radius * 1_571 / 1_000) >> (self.k - NODE_SHIFT - level);
        let now = ticks(keyframe);
        let [lows, cells] = self.live(now, Some((cap, CellShape::farthest(spacing))));
        let cells = cells
            .iter()
            .map(|storm| CellShape::new(storm, spacing))
            .collect();
        Scene {
            now,
            level,
            lows,
            cells,
        }
    }

    fn node(&self, p: Vec3, scene: &Scene, lows: &[&Live], cells: &[&CellShape]) -> Node {
        let up = self.up(p);
        let belt = Belt::at(up[2]);
        let near: Vec<Near> = lows.iter().filter_map(|low| Near::new(low, p)).collect();
        let twist = |over: i64| {
            near.iter()
                .fold([0; 3], |sum, low| add(sum, low.twist(over)))
        };
        let fields = self
            .fair
            .fields(&self.ball, p, &belt, scene.now, scene.level, twist);

        // Wind: the prevailing one, slow eddies in it, the lows.
        let mut winds = crate::climate::winds(up);
        let eddy = self.fair.eddies(p, scene.now);
        let radial = dot(eddy, up) >> 30;
        let eddy: Vec3 = std::array::from_fn(|x| eddy[x] - ((up[x] * radial) >> 30));
        for (wind, most) in winds.iter_mut().zip(EDDIES) {
            *wind = add(*wind, eddy.map(|c| mul(c, most)));
        }

        // Cloud: the wetter the climate, the lower the noise that makes one.
        let cold = smooth(-belt.temperature, -500, 1_500);
        let (mut low, mut high, mut band, mut storm) = (0, 0, 0, 0);
        for near in &near {
            let part = near.part();
            low += part.low;
            high += part.high;
            band = either(band, part.band);
            storm = either(storm, part.depth * 5 / 8);
            for (wind, more) in winds.iter_mut().zip(near.wind()) {
                *wind = add(*wind, more);
            }
        }
        let band_low = fields.low + low + DRY[0] + mul(belt.moist, WET[0]) + mul(cold, COLD[0]);
        let low = band_low + fields.clumps;
        // Along its edges a band is torn: the clumps count twice there, and the frays tell.
        let flank = ONE - smooth(band_low.abs(), FLANK[0], FLANK[1]);
        let frayed = low + mul(fields.clumps + fields.frays, flank);
        let high = fields.broad * 5 / 8
            + fields.high
            + high
            + DRY[1]
            + mul(belt.moist, WET[1])
            + mul(cold, COLD[1]);
        // What a level leaves out still covers and rains: the steps are as much wider.
        let blur = self.fair.left_out(scene.level);
        let step = |noise: i64, [from, to]: [i64; 2]| {
            let (middle, half) = ((from + to) / 2, (to - from) / 2);
            let half = sqrt(half * half + blur * blur / 4);
            smooth(noise, middle - half, middle + half)
        };
        let mut cover_low = either(mul(step(frayed, THIN), THINNED), step(frayed, THICK));
        let mut cover_high = smooth(high, -EDGE, EDGE);

        // Rain, 1/256 mm/h: showers under thick cloud, the band of a low, thunder.
        let (thick, half) = (low - SHOWER, (blur / 2).max(1));
        let thick = if thick < half {
            (thick + half).max(0).pow(2) / (4 * half)
        } else {
            thick
        };
        let mut rain =
            mul(thick, mul((ONE + 4 * belt.moist) / 8, ONE + cold * 5 / 8)) * (256 * 19 / 4) / ONE;
        rain += mul(mul(band, smooth(low, 0, ONE * 3 / 4)), 256 * 10);
        let mut tall = mul(smooth(low, 0, ONE * 5 / 4), ONE * 2 / 5).max(mul(band, ONE * 11 / 16));
        let torn = (fields.clumps * 5).clamp(-ONE * 7 / 16, ONE);
        for cell in cells {
            let Some([core, deck]) = cell.shares(p, torn) else {
                continue;
            };
            rain += mul(core, 256 * 7) + mul(mul(deck, deck), 256);
            cover_low = either(cover_low, smooth(core, 0, ONE / 4));
            cover_high = either(cover_high, smooth(deck, 0, ONE * 5 / 8) * 7 / 8);
            tall = tall.max(smooth(core, 0, ONE / 2));
            storm = either(storm, core);
        }

        // The base falls with moisture and rain, the top rises with the cloud's strength.
        let wet = smooth(rain, 0, 256 * 8);
        let base = 1_900 - mul(belt.moist, 900) - mul(wet, 500);
        let top = base + 350 + mul(tall, 11_500);

        // Sight: what dims the air adds up, in 1/1,000,000 a metre; 3.9 of it end the sight.
        let fall = match self.body.fall {
            Fall::Water => 1,
            Fall::Dust | Fall::Ash => 12,
        };
        let calm = ONE - smooth(sqrt(dot(winds[0], winds[0])), 200, 900);
        let mist = mul(
            mul(smooth(fields.mist, MIST[0], MIST[1]), calm),
            smooth(belt.moist, ONE / 5, ONE * 5 / 8),
        );
        let dim = 55
            + mul(belt.moist, 90)
            + mul(cover_low, 25)
            + rain * fall * 75 / 256
            + mul(mul(mist, mist), 26_000);
        let sight = sight_code(3_900_000 / dim);

        let temperature =
            belt.temperature + mul(fields.broad, 300) - mul(band, 400) - mul(storm, 300);
        let byte = |share: i64| ((share * 255 + ONE / 2) >> 16) as u8;
        let height = |metres: i64| ((metres + 2_048 + 32) >> 6).clamp(0, 255) as u8;
        let speed = |wind: Vec3| wind.map(|c| c.clamp(-32_767, 32_767) as i16);
        Node {
            wind_low: speed(winds[0]),
            wind_high: speed(winds[1]),
            cover_low: byte(cover_low),
            cover_high: byte(cover_high),
            base: height(base),
            top: height(top),
            rain: ((rain + 32) >> 6).min(255) as u8,
            fall: self.body.fall as u8,
            visibility: ((sight + ONE / 2) >> 16) as u8,
            storminess: byte(storm),
            temperature: temperature as i16,
            reserved: [0; 2],
        }
    }
}

/// Strength of the slow eddies in the wind at 10 m and at 8 km, cm/s.
const EDDIES: [i64; 2] = [700, 1_100];
/// What is added to the noise of the low and the high deck: always, for a wet climate, for a cold one; 2^16.
const DRY: [i64; 2] = [-39_500, -40_000];
const WET: [i64; 2] = [41_000, 46_000];
const COLD: [i64; 2] = [4_000, 8_000];
/// How far from the edge of a band, in noise at 2^16, the frays begin to go, and where they are gone.
const FLANK: [i64; 2] = [8_000, 42_000];
/// The low deck begins as a veil that covers no more than this, and closes later; the noise from which on it does so and
/// where it has done so, 2^16.
const THIN: [i64; 2] = [-50_000, 8_000];
const THINNED: i64 = 26_000;
const THICK: [i64; 2] = [-18_000, 50_000];
/// Half the width of the step from clear to covered in the high deck, 2^16.
const EDGE: i64 = 26_000;
/// The noise from which on fair cloud rains.
const SHOWER: i64 = 37_000;
/// The noise between which mist forms.
const MIST: [i64; 2] = [17_000, 42_000];
