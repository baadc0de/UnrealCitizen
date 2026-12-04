//! A ship's canonical quantum state (WP-F6 §4.1, §8.2): the drive's state, spool, target, calibration, cooldown, the
//! stage-3q sample and, in Transit, the leg with its departure inputs. Encoded after the model state in registry
//! encoding 4: 56 bytes always, plus 324 for a leg.
use crate::encoding::Reader;
use crate::flight::Quat;
use crate::position::Exact;
use uc_core::ruleset::CodecError;

/// The drive's states (§4.1).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, PartialOrd, Ord)]
pub enum Phase {
    #[default]
    Idle = 0,
    Spooling = 1,
    Spooled = 2,
    Transit = 3,
    Cooldown = 4,
}
impl Phase {
    pub fn code(self) -> u32 {
        self as u32
    }
    pub fn from_code(c: u32) -> Option<Phase> {
        Some(match c {
            0 => Phase::Idle,
            1 => Phase::Spooling,
            2 => Phase::Spooled,
            3 => Phase::Transit,
            4 => Phase::Cooldown,
            _ => return None,
        })
    }
}

/// The sample's flag bits (§4.1): the delay elapsed, inside an obstruction sphere, unavailable.
pub const SAMPLE_DELAY: u32 = 1;
pub const SAMPLE_OBSTRUCTED: u32 = 2;
pub const SAMPLE_UNAVAILABLE: u32 = 4;

/// The last stage-3q calibration sample, recorded for publication (§4.1).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Sample {
    pub requirement: u64,
    pub cos_ppm: i32,
    pub flags: u32,
}

/// A leg in Transit (§6, §8.2): the route, its plan, its cut and progress, and the departure's inputs.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Leg {
    pub route_frame: u32,
    pub destination: u32,
    pub departure_tick: u64,
    pub start: Exact,
    pub delta: Exact,
    pub length: i128,
    pub v0: i64,
    pub n1: u32,
    pub n2: u32,
    pub h: u32,
    pub c: u32,
    /// The law's total `T`.
    pub t: i128,
    pub cut: u32,
    pub index: u32,
    pub w: i128,
    pub wb: i128,
    pub rem: [i128; 3],
    pub origin_frame: u32,
    pub origin_pos: Exact,
    pub origin_q: Quat,
}

/// A ship's quantum state (§4.1). The created state is `Default`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct QuantumState {
    pub phase: Phase,
    pub spool: u32,
    /// The destination's ordinal + 1, 0 for none.
    pub target: u32,
    pub target_tick: u64,
    pub calibration: u64,
    pub cooldown_end: u64,
    pub sample: Sample,
    pub leg: Option<Leg>,
}
impl QuantumState {
    pub fn is_created(&self) -> bool {
        *self == QuantumState::default()
    }
    pub fn in_transit(&self) -> bool {
        self.phase == Phase::Transit
    }
}

/// The encoded sizes (§8.2).
pub const STATE_BYTES: usize = 56;
pub const LEG_BYTES: usize = 324;

pub fn encode<S: crate::encoding::Sink>(q: &QuantumState, out: &mut S) {
    out.extend(q.phase.code().to_le_bytes());
    out.extend(q.spool.to_le_bytes());
    out.extend(q.target.to_le_bytes());
    out.extend(q.target_tick.to_le_bytes());
    out.extend(q.calibration.to_le_bytes());
    out.extend(q.cooldown_end.to_le_bytes());
    out.extend(q.sample.requirement.to_le_bytes());
    out.extend(q.sample.cos_ppm.to_le_bytes());
    out.extend(q.sample.flags.to_le_bytes());
    match &q.leg {
        None => out.extend(0u32.to_le_bytes()),
        Some(l) => {
            out.extend(1u32.to_le_bytes());
            out.extend(l.route_frame.to_le_bytes());
            out.extend(l.destination.to_le_bytes());
            out.extend(l.departure_tick.to_le_bytes());
            for v in l.start.iter().chain(&l.delta) {
                out.extend(v.to_le_bytes());
            }
            out.extend(l.length.to_le_bytes());
            out.extend(l.v0.to_le_bytes());
            for v in [l.n1, l.n2, l.h, l.c] {
                out.extend(v.to_le_bytes());
            }
            out.extend(l.t.to_le_bytes());
            out.extend(l.cut.to_le_bytes());
            out.extend(l.index.to_le_bytes());
            out.extend(l.w.to_le_bytes());
            out.extend(l.wb.to_le_bytes());
            for v in l.rem {
                out.extend(v.to_le_bytes());
            }
            out.extend(l.origin_frame.to_le_bytes());
            for v in l.origin_pos {
                out.extend(v.to_le_bytes());
            }
            for v in l.origin_q.0 {
                out.extend(v.to_le_bytes());
            }
        }
    }
}

/// Decode the structure only; `World::restore` validates every field (§8.2).
pub fn decode(r: &mut Reader<'_>) -> Result<QuantumState, CodecError> {
    let phase = Phase::from_code(r.u32()?).ok_or(CodecError("unknown quantum state"))?;
    let spool = r.u32()?;
    let target = r.u32()?;
    let target_tick = r.u64()?;
    let calibration = r.u64()?;
    let cooldown_end = r.u64()?;
    let sample = Sample { requirement: r.u64()?, cos_ppm: r.i32()?, flags: r.u32()? };
    let leg = match r.u32()? {
        0 => None,
        1 => {
            let route_frame = r.u32()?;
            let destination = r.u32()?;
            let departure_tick = r.u64()?;
            let start = [r.i128()?, r.i128()?, r.i128()?];
            let delta = [r.i128()?, r.i128()?, r.i128()?];
            let length = r.i128()?;
            let v0 = r.i64()?;
            let (n1, n2, h, c) = (r.u32()?, r.u32()?, r.u32()?, r.u32()?);
            let t = r.i128()?;
            let cut = r.u32()?;
            let index = r.u32()?;
            let w = r.i128()?;
            let wb = r.i128()?;
            let rem = [r.i128()?, r.i128()?, r.i128()?];
            let origin_frame = r.u32()?;
            let origin_pos = [r.i128()?, r.i128()?, r.i128()?];
            let origin_q = Quat([r.i32()?, r.i32()?, r.i32()?, r.i32()?]);
            Some(Leg {
                route_frame,
                destination,
                departure_tick,
                start,
                delta,
                length,
                v0,
                n1,
                n2,
                h,
                c,
                t,
                cut,
                index,
                w,
                wb,
                rem,
                origin_frame,
                origin_pos,
                origin_q,
            })
        }
        _ => return Err(CodecError("malformed leg flag")),
    };
    Ok(QuantumState { phase, spool, target, target_tick, calibration, cooldown_end, sample, leg })
}
