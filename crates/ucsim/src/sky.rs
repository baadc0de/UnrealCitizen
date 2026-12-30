//! The clock of a body (`docs/07-sky-and-weather.md` §5, UC_CAP_SKY): where the sun stands at a tick, and the local hour,
//! the next sunrise and the next sunset at a place. Pure functions of their arguments: no session, no state. The turn is
//! the rules' own `spin`, and everything after it is integers, so the answers are bit-equal on Windows and Linux.
use crate::records::*;
use uc_rules::{environment::spin, flight::Quat};

/// The local hour's dial: one turn of the body is 24 h, in milliseconds.
const DIAL_MS: u128 = 86_400_000;

/// A checked `UcSkyBody`.
pub(crate) struct Body {
    period_ms: i64,
    orientation: Quat,
    star: [i32; 3],
}

/// `v` as a unit vector at 2^30: its length right to a millionth (a caller's rounding, never another scale).
fn unit(v: [i32; 3]) -> Result<[i32; 3], u32> {
    let sq: i128 = v.iter().map(|&c| i128::from(c) * i128::from(c)).sum();
    if (sq - (1 << 60)).abs() <= 1 << 40 { Ok(v) } else { Err(UC_INVALID) }
}

/// The first tick in `(lo, hi]` where `new` holds, for one that does not hold at `lo`, holds from some tick on, and at `hi`.
fn first(mut lo: u64, mut hi: u64, new: impl Fn(u64) -> bool) -> u64 {
    while hi - lo > 1 {
        let mid = lo + (hi - lo) / 2;
        if new(mid) { hi = mid } else { lo = mid }
    }
    hi
}

impl Body {
    /// `UC_INVALID` for a star that is not a unit vector, a period outside 0 (it does not turn) or 1 s to 2^53 ms (the
    /// rules' bound), or a reserved word in use.
    pub fn new(b: &UcSkyBody) -> Result<Self, u32> {
        if b.reserved != 0 || !(b.period_ms == 0 || (1_000..=1 << 53).contains(&b.period_ms)) {
            return Err(UC_INVALID);
        }
        // The words a frame publishes are taken as they are: normalising them again could move the last bit.
        let raw = Quat(b.orientation);
        let orientation = if raw.is_canonical() { raw } else { Quat::from_raw(b.orientation).ok_or(UC_INVALID)? };
        Ok(Self { period_ms: b.period_ms, orientation, star: unit(b.star)? })
    }

    /// The direction to the star in the body frame for the state labelled `tick`, scaled by 2^30: the frame's orientation
    /// as `BodyRule::orientation` has it, its quantised matrix transposed, applied to the constant direction.
    pub fn sun(&self, tick: u64) -> [i32; 3] {
        let q = if self.period_ms == 0 { self.orientation } else { self.orientation.compose(spin(self.period_ms, tick)) };
        q.matrix().rotate_t(self.star.map(i128::from)).map(|c| c as i32)
    }

    /// The hour, sunrise and sunset at the place whose vertical is `up` (a unit vector in the body frame, scaled by 2^30).
    /// The sun is up when `sun · up ≥ 0`: the middle of its disc, no refraction, no mountains. Sunrise and sunset are
    /// found on that same function, so they are exact to the tick. `UC_INVALID` in the last two days of the tick counter.
    pub fn local(&self, up: [i32; 3], tick: u64) -> Result<UcLocalSun, u32> {
        let up = unit(up)?;
        let [ux, uy, _] = up.map(i64::from);
        // sin(height) × 2^60: below 2^61, as both are unit vectors.
        let height = |t: u64| -> i64 { self.sun(t).iter().zip(up).map(|(&s, u)| i64::from(s) * i64::from(u)).sum() };
        let is_up = |t: u64| height(t) >= 0;
        // The shift rounds down, so the height's sign says the same as `is_up`.
        let mut out = UcLocalSun { sin_height: (height(tick) >> 30) as i32, hour_ms: UC_NO_HOUR, ..Default::default() };
        let axis = self.sun(0);
        if self.period_ms == 0 || (ux, uy) == (0, 0) || axis[..2] == [0, 0] {
            // A body that does not turn, a pole, or a star over a pole: the sun's height never changes.
            out.day = if is_up(tick) { UC_SUN_NEVER_SETS } else { UC_SUN_NEVER_RISES };
            return Ok(out);
        }

        // Phases: 1,000 a tick, `turn` a revolution (what `spin` reduces the tick by).
        let turn = 60 * self.period_ms as u128;
        tick.checked_add((turn / 500) as u64 + 4).ok_or(UC_INVALID)?;
        let phase = |t: u64| 1_000 * u128::from(t) % turn;
        // The first tick after `t` at or past phase `p`.
        let next = |t: u64, p: u128| t + (turn - (phase(t) + turn - p) % turn).div_ceil(1_000) as u64;

        // The sun turns by +θ about +Z in the body frame: after noon it stands on that side of the place's meridian. So
        // the side changes at noon and at midnight, once in every half turn.
        let afternoon = |t: u64| {
            let [sx, sy, _] = self.sun(t).map(i64::from);
            ux * sy - uy * sx >= 0
        };
        let change = |t: u64| {
            let side = afternoon(t);
            first(t, t + (turn / 2_000) as u64 + 1, |x| afternoon(x) != side)
        };
        let noon = phase(if afternoon(0) { change(change(0)) } else { change(0) });
        let midnight = (noon + turn / 2) % turn;
        out.hour_ms = ((phase(tick) + turn - midnight) % turn * DIAL_MS / turn) as u32;

        if !is_up(next(tick, noon)) {
            out.day = UC_SUN_NEVER_RISES;
        } else if is_up(next(tick, midnight)) {
            out.day = UC_SUN_NEVER_SETS;
        } else {
            // From here to the next midnight (or noon) the sun changes sides of the horizon once, then back by the noon
            // (midnight) after it.
            let now = is_up(tick);
            let (p, q) = if now { (midnight, noon) } else { (noon, midnight) };
            let near = next(tick, p);
            let change = first(tick, near, |t| is_up(t) != now);
            let back = first(near, next(near, q), |t| is_up(t) == now);
            (out.sunrise_tick, out.sunset_tick) = if now { (back, change) } else { (change, back) };
        }
        Ok(out)
    }
}
