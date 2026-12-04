//! The registry's canonical encoding (WP-F1 §4; `docs/04-persistent-universe.md` §3): little-endian, every part
//! prefixed by its byte length, rows in id order. The state hash is BLAKE3 over it; each part also has its own hash
//! for diagnostics, so a differing witness names the part that differs. Version 2 (WP-F4) adds each entity's
//! orientation and angular velocity and each ship's pilot, latched demand and actuation summary. Version 3 (WP-F3)
//! adds each frame row's orientation: a content frame's canonical quaternion, `Quat::IDENTITY` for the root and ship
//! frames (a ship frame's orientation is its ship's), anything else refused. Version 4 (WP-F6 §8.2) adds each ship's
//! quantum state after its model state: 56 bytes, plus 324 for a leg in Transit. Version 5 (WP-F8 §2.2, §2.4) adds the
//! walker kind (3) with its walker part after the common fields, and each ship's sparse aperture and lift rows after its
//! quantum state: each list a `u32` count, then `ordinal u32` and the row, ordinals strictly increasing, an entry exactly
//! when its row differs from the initial row (`docs/04-persistent-universe.md` §3).
use crate::flight::{Actuation, Demand, Mode, Quat};
use crate::aboard::{DoorRow, LiftRow, QueueEntry};
use crate::registry::{
    Entity, Frame, FrameKind, Holder, Input, Kind, Latched, ModelState, Pilot, Registry, ShipPart, Support, WalkerPart, limits,
};
use std::collections::BTreeMap;
use uc_core::ruleset::CodecError;
use uc_protocol::PersistId;

pub const VERSION: u32 = 5;
pub const PARTS: [&str; 4] = ["counters", "tombstones", "frames", "entities"];

/// A latched demand's encoding: pilot, epoch, linear, angular, mode, expiry.
const LATCHED: usize = 8 + 8 + 3 * 8 + 3 * 4 + 4 + 8;
/// An actuation summary's encoding: mode, demanded, applied.
const ACTUATION: usize = 4 + 6 * 4 + 6 * 4;
/// A support's encoding (§2.2): kind, owner, generation, object, endpoint, triangle, transport.
const SUPPORT: usize = 4 + 8 + 4 + 4 + 4 + 4 + 3 * 8;
/// An input latch's encoding: move, facing, gait, jump sequence, crouch, hold, frame, membership, pose epoch, tick.
const INPUT: usize = 2 * 4 + 5 * 4 + 4 + 8 + 8 + 8;
/// The walker part (§2.2): mode, stance, facing, grounded, pose epoch, jump sequence, discontinuity, transition
/// sequence, reacquire; the support and input behind their tags; Part B's four tags.
pub const WALKER_PART: usize = 4 + 4 + 4 + 4 + 8 + 4 + 8 + 8 + 4 + (1 + SUPPORT) + (1 + INPUT) + 4;
/// One sparse aperture entry: its ordinal and the row (§6.2).
pub const APERTURE_ENTRY: usize = 4 + 1 + 1 + 1 + 8 + 4 + 8 + 4 + 4 + 1 + 1;
/// One sparse lift entry at a full queue: its ordinal and the row (§6.3).
pub const LIFT_ENTRY: usize =
    4 + 4 + 4 + 8 + 4 + 8 + 8 + 4 + 1 + 1 + 1 + crate::aboard::QUEUE_MAX * (1 + 2 + 8) + 8;
/// The largest encoded entity row without its sparse lists: id, fixed fields, the larger of the ship part (with a
/// latched demand, a full model-state slot, a leg and the two list counts) and the walker part.
pub const ENTITY_ROW_MAX: usize = 8
    + (4 + 4 + 4 + 4 + 8 + 3 * 16 + 3 * 8 + 4 * 4 + 3 * 8)
    + (4 + 8 + 4 + 8 + 8 + 4 + LATCHED + ACTUATION + 4 + 4 + limits::MODEL_STATE_BYTES)
    + crate::quantum::state::STATE_BYTES
    + crate::quantum::state::LEG_BYTES
    + 2 * 4;
const _: () = assert!(WALKER_PART < ENTITY_ROW_MAX);
pub const FRAME_ROW: usize = 4 + 4 + 4 + 8 + 8 + 3 * 16 + 4 * 4;
pub const TOMBSTONE_ROW: usize = 8 + 4;
/// The registry encoding's byte ceiling under the session limits and the global reserves (§2.4): the sparse lists hold
/// at most every reserved aperture and lift row.
pub const MAX_BYTES: usize = 4
    + 4 * 8
    + (8 + 4)
    + (4 + limits::IDENTITY_SLOTS * TOMBSTONE_ROW)
    + (4 + limits::FRAMES * FRAME_ROW)
    + (4 + limits::LIVE * ENTITY_ROW_MAX)
    + crate::aboard::APERTURES_RESERVED * APERTURE_ENTRY
    + crate::aboard::LIFTS_RESERVED * LIFT_ENTRY;

pub(crate) fn entity_fields(e: &Entity, out: &mut Vec<u8>) {
    entity_fields_of(e, out, VERSION);
}

fn put_u8<S: Sink>(out: &mut S, v: u8) {
    out.extend([v]);
}

fn walker_fields<S: Sink>(w: &WalkerPart, out: &mut S) {
    out.extend(w.mode.to_le_bytes());
    out.extend(w.stance.to_le_bytes());
    out.extend(w.facing.to_le_bytes());
    out.extend(u32::from(w.grounded).to_le_bytes());
    out.extend(w.pose_epoch.to_le_bytes());
    out.extend(w.jump_seq.to_le_bytes());
    out.extend(w.discontinuity.to_le_bytes());
    out.extend(w.transition_seq.to_le_bytes());
    out.extend(u32::from(w.reacquire).to_le_bytes());
    match &w.support {
        None => put_u8(out, 0),
        Some(s) => {
            put_u8(out, 1);
            out.extend(s.section_kind.to_le_bytes());
            out.extend(s.owner.to_le_bytes());
            out.extend(s.generation.to_le_bytes());
            out.extend(s.object.to_le_bytes());
            out.extend(s.endpoint.to_le_bytes());
            out.extend(s.triangle.to_le_bytes());
            for v in s.support_vel {
                out.extend(v.to_le_bytes());
            }
        }
    }
    match &w.input {
        None => put_u8(out, 0),
        Some(i) => {
            put_u8(out, 1);
            for v in i.move_ppm {
                out.extend(v.to_le_bytes());
            }
            for v in [i.facing, i.gait, i.jump_seq, i.crouch, i.hold_ticks, i.frame] {
                out.extend(v.to_le_bytes());
            }
            for v in [i.membership, i.pose_epoch, i.latched_at] {
                out.extend(v.to_le_bytes());
            }
        }
    }
    // Part B's ladder, remount, transition and seat tags: 0 in PR 2 (§15.2).
    out.extend([0u8; 4]);
}

fn read_walker(r: &mut Reader<'_>) -> Result<WalkerPart, CodecError> {
    let mode = r.u32()?;
    let stance = r.u32()?;
    let facing = r.u32()?;
    let grounded = r.flag32()?;
    let pose_epoch = r.u64()?;
    let jump_seq = r.u32()?;
    let discontinuity = r.u64()?;
    let transition_seq = r.u64()?;
    let reacquire = r.flag32()?;
    let support = match r.u8()? {
        0 => None,
        1 => Some(Support {
            section_kind: r.u32()?,
            owner: r.u64()?,
            generation: r.u32()?,
            object: r.u32()?,
            endpoint: r.u32()?,
            triangle: r.u32()?,
            support_vel: [r.i64()?, r.i64()?, r.i64()?],
        }),
        _ => return Err(CodecError("malformed support tag")),
    };
    let input = match r.u8()? {
        0 => None,
        1 => Some(Input {
            move_ppm: [r.i32()?, r.i32()?],
            facing: r.u32()?,
            gait: r.u32()?,
            jump_seq: r.u32()?,
            crouch: r.u32()?,
            hold_ticks: r.u32()?,
            frame: r.u32()?,
            membership: r.u64()?,
            pose_epoch: r.u64()?,
            latched_at: r.u64()?,
        }),
        _ => return Err(CodecError("malformed input tag")),
    };
    for _ in 0..4 {
        if r.u8()? != 0 {
            return Err(CodecError("a Part B walker tag is set (WP-F8 §2.2: 0 in PR 2)"));
        }
    }
    Ok(WalkerPart {
        mode,
        stance,
        facing,
        grounded,
        pose_epoch,
        jump_seq,
        discontinuity,
        transition_seq,
        reacquire,
        support,
        input,
    })
}

fn door_fields<S: Sink>(a: u32, d: &DoorRow, out: &mut S) {
    out.extend(a.to_le_bytes());
    for f in [d.locked, d.target_open, d.by_sensor] {
        put_u8(out, u8::from(f));
    }
    out.extend(d.sensor_last.to_le_bytes());
    out.extend(d.sensor_delay.to_le_bytes());
    out.extend(d.since.to_le_bytes());
    out.extend(d.credit.to_le_bytes());
    out.extend(d.ccredit.to_le_bytes());
    put_u8(out, u8::from(d.settled));
    put_u8(out, u8::from(d.deferred));
}

fn read_door(r: &mut Reader<'_>) -> Result<DoorRow, CodecError> {
    Ok(DoorRow {
        locked: r.flag8()?,
        target_open: r.flag8()?,
        by_sensor: r.flag8()?,
        sensor_last: r.u64()?,
        sensor_delay: r.u32()?,
        since: r.u64()?,
        credit: r.u32()?,
        ccredit: r.u32()?,
        settled: r.flag8()?,
        deferred: r.flag8()?,
    })
}

fn lift_fields<S: Sink>(l: u32, row: &LiftRow, out: &mut S) {
    out.extend(l.to_le_bytes());
    out.extend(row.phase.to_le_bytes());
    out.extend(row.at.to_le_bytes());
    out.extend(row.at_offset.to_le_bytes());
    out.extend(row.dest.to_le_bytes());
    out.extend(row.to_offset.to_le_bytes());
    out.extend(row.start.to_le_bytes());
    out.extend(row.n.to_le_bytes());
    put_u8(out, row.retry_stop);
    out.extend(row.dir.to_le_bytes());
    put_u8(out, row.queue.len() as u8);
    for q in &row.queue {
        put_u8(out, q.stop);
        out.extend(q.source.to_le_bytes());
        out.extend(q.since.to_le_bytes());
    }
    out.extend(row.disp.to_le_bytes());
}

fn read_lift(r: &mut Reader<'_>) -> Result<LiftRow, CodecError> {
    let phase = r.u32()?;
    let at = r.u32()?;
    let at_offset = r.i64()?;
    let dest = r.u32()?;
    let to_offset = r.i64()?;
    let start = r.u64()?;
    let n = r.u32()?;
    let retry_stop = r.u8()?;
    let dir = r.u8()? as i8;
    let count = r.u8()? as usize;
    if count > crate::aboard::QUEUE_MAX {
        return Err(CodecError("a lift queue holds more than five stops"));
    }
    let mut queue = Vec::with_capacity(count);
    for _ in 0..count {
        let stop = r.u8()?;
        let source = u16::from_le_bytes([r.u8()?, r.u8()?]);
        queue.push(QueueEntry { stop, source, since: r.u64()? });
    }
    Ok(LiftRow { phase, at, at_offset, dest, to_offset, start, n, retry_stop, dir, queue, disp: r.i64()? })
}

/// A sparse list's ordinals: strictly increasing (§2.4); the range and the initial-row omission need the content and
/// are `World::restore`'s.
fn read_sparse<T>(
    r: &mut Reader<'_>,
    max: usize,
    row: impl Fn(&mut Reader<'_>) -> Result<T, CodecError>,
) -> Result<BTreeMap<u32, T>, CodecError> {
    let n = r.count(max)?;
    let mut out = BTreeMap::new();
    let mut last: Option<u32> = None;
    for _ in 0..n {
        let k = r.u32()?;
        if last.is_some_and(|l| l >= k) {
            return Err(CodecError("sparse row ordinals are not strictly increasing"));
        }
        last = Some(k);
        out.insert(k, row(r)?);
    }
    Ok(out)
}

fn entity_fields_of<S: Sink>(e: &Entity, out: &mut S, version: u32) {
    let quantum = version >= 4;
    out.extend(e.generation.to_le_bytes());
    out.extend(e.kind.code().to_le_bytes());
    out.extend(e.content.to_le_bytes());
    out.extend(e.frame.to_le_bytes());
    out.extend(e.membership.to_le_bytes());
    for v in e.pos {
        out.extend(v.to_le_bytes());
    }
    for v in e.vel {
        out.extend(v.to_le_bytes());
    }
    for v in e.orientation.0 {
        out.extend(v.to_le_bytes());
    }
    for v in e.angular {
        out.extend(v.to_le_bytes());
    }
    if let Some(ship) = &e.ship {
        out.extend(ship.frame.to_le_bytes());
        out.extend(ship.seat.id.0.to_le_bytes());
        out.extend(ship.seat.generation.to_le_bytes());
        out.extend(ship.pilot.holder.to_le_bytes());
        out.extend(ship.pilot.epoch.to_le_bytes());
        match &ship.demand {
            None => out.extend(0u32.to_le_bytes()),
            Some(l) => {
                out.extend(1u32.to_le_bytes());
                out.extend(l.pilot.to_le_bytes());
                out.extend(l.epoch.to_le_bytes());
                for v in l.demand.linear {
                    out.extend(v.to_le_bytes());
                }
                for v in l.demand.angular {
                    out.extend(v.to_le_bytes());
                }
                out.extend(l.demand.mode.code().to_le_bytes());
                out.extend(l.expires.to_le_bytes());
            }
        }
        out.extend(ship.actuation.mode.to_le_bytes());
        for v in ship.actuation.demanded.iter().chain(&ship.actuation.applied) {
            out.extend(v.to_le_bytes());
        }
        out.extend(ship.model.tag.to_le_bytes());
        out.extend((ship.model.bytes.len() as u32).to_le_bytes());
        out.extend(&ship.model.bytes);
        if quantum {
            crate::quantum::state::encode(&ship.quantum, out);
        }
        if version >= 5 {
            out.extend((ship.apertures.len() as u32).to_le_bytes());
            for (&a, d) in &ship.apertures {
                door_fields(a, d, out);
            }
            out.extend((ship.lifts.len() as u32).to_le_bytes());
            for (&l, row) in &ship.lifts {
                lift_fields(l, row, out);
            }
        }
    }
    if let Some(w) = &e.walker {
        walker_fields(w, out);
    }
}

pub(crate) fn read_entity_fields(r: &mut Reader<'_>) -> Result<Entity, CodecError> {
    let generation = r.u32()?;
    let kind = Kind::from_code(r.u32()?).ok_or(CodecError("unknown entity kind"))?;
    let content = r.u32()?;
    let frame = r.u32()?;
    let membership = r.u64()?;
    let pos = [r.i128()?, r.i128()?, r.i128()?];
    let vel = [r.i64()?, r.i64()?, r.i64()?];
    let orientation = Quat([r.i32()?, r.i32()?, r.i32()?, r.i32()?]);
    let angular = [r.i64()?, r.i64()?, r.i64()?];
    let ship = if kind == Kind::Ship {
        let frame = r.u32()?;
        let seat = Holder {
            id: PersistId(r.u64()?),
            generation: r.u32()?,
        };
        let pilot = Pilot {
            holder: r.u64()?,
            epoch: r.u64()?,
        };
        let demand = match r.u32()? {
            0 => None,
            1 => Some(Latched {
                pilot: r.u64()?,
                epoch: r.u64()?,
                demand: Demand {
                    linear: [r.i64()?, r.i64()?, r.i64()?],
                    angular: [r.i32()?, r.i32()?, r.i32()?],
                    mode: Mode::from_code(r.u32()?).ok_or(CodecError("unknown flight mode"))?,
                },
                expires: r.u64()?,
            }),
            _ => return Err(CodecError("malformed latched demand")),
        };
        let mut actuation = Actuation {
            mode: r.u32()?,
            ..Default::default()
        };
        for v in actuation.demanded.iter_mut().chain(actuation.applied.iter_mut()) {
            *v = r.i32()?;
        }
        let tag = r.u32()?;
        let len = r.u32()? as usize;
        if len > limits::MODEL_STATE_BYTES {
            return Err(CodecError("model state too large"));
        }
        let bytes = r.take(len)?.to_vec();
        let quantum = crate::quantum::state::decode(r)?;
        let apertures = read_sparse(r, uc_pack::interior::bounds::VEHICLE_APERTURES, read_door)?;
        let lifts = read_sparse(r, uc_pack::interior::bounds::LIFTS, read_lift)?;
        Some(ShipPart {
            frame,
            seat,
            pilot,
            demand,
            actuation,
            model: ModelState { tag, bytes },
            quantum,
            apertures,
            lifts,
        })
    } else {
        None
    };
    let walker = if kind == Kind::Walker { Some(read_walker(r)?) } else { None };
    Ok(Entity {
        generation,
        kind,
        content,
        frame,
        membership,
        pos,
        vel,
        orientation,
        angular,
        ship,
        walker,
    })
}

/// Where the encoding is written, in order: a buffer ([`encode`]), a byte count, or the state hash's hasher
/// ([`hash`]), so one writer gives the bytes and the hash of the same encoding (holistic review CORE-6).
pub trait Sink {
    /// Append `bytes`.
    fn extend<B: AsRef<[u8]>>(&mut self, bytes: B);
    /// One part: its byte length as a `u64`, then what `body` writes. A sink that cannot go back to fill the length
    /// in runs `body` twice, first to count, so `body` writes the same bytes every time it is called.
    fn part(&mut self, body: impl Fn(&mut Self));
}
impl Sink for Vec<u8> {
    fn extend<B: AsRef<[u8]>>(&mut self, bytes: B) {
        self.extend_from_slice(bytes.as_ref());
    }
    fn part(&mut self, body: impl Fn(&mut Self)) {
        let at = self.len();
        self.extend_from_slice(&0u64.to_le_bytes());
        body(self);
        let len = (self.len() - at - 8) as u64;
        self[at..at + 8].copy_from_slice(&len.to_le_bytes());
    }
}
/// The encoding's length, nothing written.
struct Count(usize);
impl Sink for Count {
    fn extend<B: AsRef<[u8]>>(&mut self, bytes: B) {
        self.0 += bytes.as_ref().len();
    }
    fn part(&mut self, body: impl Fn(&mut Self)) {
        self.0 += 8;
        body(self);
    }
}
/// The encoding fed to BLAKE3 as it is written, through a fixed buffer: no allocation, whatever the registry's size.
struct Hashing {
    hasher: blake3::Hasher,
    buffer: [u8; Hashing::BUFFER],
    filled: usize,
    /// Inside a part's first pass: the bytes counted so far, nothing hashed.
    counting: Option<u64>,
}
impl Hashing {
    const BUFFER: usize = 16 * 1024;
    fn new() -> Self {
        Self { hasher: blake3::Hasher::new(), buffer: [0; Self::BUFFER], filled: 0, counting: None }
    }
    fn finish(mut self) -> [u8; 32] {
        self.hasher.update(&self.buffer[..self.filled]);
        *self.hasher.finalize().as_bytes()
    }
}
impl Sink for Hashing {
    fn extend<B: AsRef<[u8]>>(&mut self, bytes: B) {
        let bytes = bytes.as_ref();
        if let Some(n) = &mut self.counting {
            *n += bytes.len() as u64;
            return;
        }
        if bytes.len() > Self::BUFFER - self.filled {
            self.hasher.update(&self.buffer[..self.filled]);
            self.filled = 0;
            if bytes.len() > Self::BUFFER {
                self.hasher.update(bytes);
                return;
            }
        }
        self.buffer[self.filled..self.filled + bytes.len()].copy_from_slice(bytes);
        self.filled += bytes.len();
    }
    fn part(&mut self, body: impl Fn(&mut Self)) {
        assert!(self.counting.is_none(), "parts do not nest");
        self.counting = Some(0);
        body(self);
        let len = self.counting.take().expect("this part's count");
        self.extend(len.to_le_bytes());
        body(self);
    }
}

/// Encode the registry: its counters, tombstones and frames, and the entities in id order.
pub fn encode<'a>(
    registry: &Registry,
    entities: impl ExactSizeIterator<Item = (&'a PersistId, &'a Entity)> + Clone,
) -> Vec<u8> {
    encode_as(registry, entities, VERSION)
}

/// BLAKE3 of [`encode`]'s bytes — the state hash — without building them: the same writer feeds the hasher.
pub fn hash<'a>(
    registry: &Registry,
    entities: impl ExactSizeIterator<Item = (&'a PersistId, &'a Entity)> + Clone,
) -> [u8; 32] {
    let mut out = Hashing::new();
    write(&mut out, registry, entities, VERSION);
    out.finish()
}

/// The encoding at `version` 3 (without the quantum state), 4 (without F8's rows) or 5, in a buffer of exactly its
/// length.
fn encode_as<'a>(
    registry: &Registry,
    entities: impl ExactSizeIterator<Item = (&'a PersistId, &'a Entity)> + Clone,
    version: u32,
) -> Vec<u8> {
    let mut len = Count(0);
    write(&mut len, registry, entities.clone(), version);
    let mut out = Vec::with_capacity(len.0);
    write(&mut out, registry, entities, version);
    debug_assert_eq!(out.len(), len.0);
    out
}

/// The one writer of the registry encoding, for every sink.
fn write<'a, S: Sink>(
    out: &mut S,
    registry: &Registry,
    entities: impl ExactSizeIterator<Item = (&'a PersistId, &'a Entity)> + Clone,
    version: u32,
) {
    out.extend(version.to_le_bytes());
    out.part(|o| {
        o.extend(registry.mint.to_le_bytes());
        o.extend(registry.next_frame.to_le_bytes());
    });
    out.part(|o| {
        o.extend((registry.tombstones.len() as u32).to_le_bytes());
        for (id, generation) in &registry.tombstones {
            o.extend(id.0.to_le_bytes());
            o.extend(generation.to_le_bytes());
        }
    });
    out.part(|o| {
        o.extend((registry.frames.len() as u32).to_le_bytes());
        for (id, frame) in &registry.frames {
            let (owner, translation, orientation) = match frame.kind {
                FrameKind::Root => (0, [0; 3], Quat::IDENTITY),
                // A content frame's owner field carries its environment, ordinal + 1 (zero: none).
                FrameKind::Content { translation, orientation, environment } => {
                    (environment.map_or(0, |e| u64::from(e) + 1), translation, orientation)
                }
                FrameKind::Ship { owner } => (owner.0, [0; 3], Quat::IDENTITY),
            };
            o.extend(id.to_le_bytes());
            o.extend(frame.parent.to_le_bytes());
            o.extend(frame.kind.code().to_le_bytes());
            o.extend(owner.to_le_bytes());
            o.extend(frame.epoch.to_le_bytes());
            for v in translation {
                o.extend(v.to_le_bytes());
            }
            for v in orientation.0 {
                o.extend(v.to_le_bytes());
            }
        }
    });
    out.part(|o| {
        o.extend((entities.len() as u32).to_le_bytes());
        for (id, entity) in entities.clone() {
            o.extend(id.0.to_le_bytes());
            entity_fields_of(entity, o, version);
        }
    });
}

/// Each part's BLAKE3, in `PARTS` order (diagnostics).
pub fn part_hashes(encoded: &[u8]) -> Result<[[u8; 32]; 4], CodecError> {
    let mut r = Reader::new(encoded);
    // Versions 3 and 4 too: the re-baselines' projections (`project_v3`, `project_v4`) hash their parts.
    if !matches!(r.u32()?, 3 | 4 | VERSION) {
        return Err(CodecError("unknown registry encoding"));
    }
    let mut hashes = [[0; 32]; 4];
    for hash in &mut hashes {
        let len = usize::try_from(r.u64()?).map_err(|_| CodecError("part length"))?;
        *hash = *blake3::hash(r.take(len)?).as_bytes();
    }
    r.finish()?;
    Ok(hashes)
}

/// **Test-only** (WP-F6 §12 "The frozen baselines"): an encoding-4 registry projected to encoding 3, for comparison with
/// the runs frozen before PR 2. Every ship's quantum state must be the created one (Idle, every field 0, no leg); it is
/// then dropped and the encoding-3 layout written. `Err` names the first ship whose quantum state is not the created one.
/// Since WP-F8 PR 2 the input is an encoding-5 registry, projected through [`project_v4`]'s assertion first (WP-F8 §10:
/// `project_v4` composes with `project_v3`).
#[cfg(any(test, feature = "rebaseline"))]
pub fn project_v3(bytes: &[u8]) -> Result<Vec<u8>, String> {
    let d = decode(bytes).map_err(|e| format!("{e:?}"))?;
    f8_created(&d)?;
    for (id, e) in &d.entities {
        if let Some(ship) = &e.ship
            && !ship.quantum.is_created()
        {
            return Err(format!("ship {} has a quantum state that is not the created one: {:?}", id.0, ship.quantum));
        }
    }
    Ok(encode_as(&d.registry, d.entities.iter(), 3))
}

/// WP-F8 §10 "The frozen corpus across encoding 5": the F8 rows are the created ones — no walker entity, every ship's
/// sparse aperture and lift lists empty (every row initial).
#[cfg(any(test, feature = "rebaseline"))]
fn f8_created(d: &Decoded) -> Result<(), String> {
    for (id, e) in &d.entities {
        if e.walker.is_some() {
            return Err(format!("entity {} is a walker", id.0));
        }
        if let Some(ship) = &e.ship
            && (!ship.apertures.is_empty() || !ship.lifts.is_empty())
        {
            return Err(format!(
                "ship {} has {} aperture and {} lift rows that are not initial",
                id.0,
                ship.apertures.len(),
                ship.lifts.len()
            ));
        }
    }
    Ok(())
}

/// **Test-only** (WP-F8 §10): an encoding-5 registry projected to encoding 4, for comparison with WP-F8 PR 1's merged
/// run. The F8 rows must be the created ones ([`f8_created`]); they are then dropped and the encoding-4 layout written.
#[cfg(any(test, feature = "rebaseline"))]
pub fn project_v4(bytes: &[u8]) -> Result<Vec<u8>, String> {
    let d = decode(bytes).map_err(|e| format!("{e:?}"))?;
    f8_created(&d)?;
    Ok(encode_as(&d.registry, d.entities.iter(), 4))
}

/// The registry as decoded: structure only. `World::restore` validates it against the content and the limits.
pub struct Decoded {
    pub registry: Registry,
    pub entities: BTreeMap<PersistId, Entity>,
}

pub fn decode(bytes: &[u8]) -> Result<Decoded, CodecError> {
    if bytes.len() > MAX_BYTES {
        return Err(CodecError("registry encoding exceeds its ceiling"));
    }
    let mut r = Reader::new(bytes);
    if r.u32()? != VERSION {
        return Err(CodecError("unknown registry encoding"));
    }
    let mut parts = [&[][..]; 4];
    for p in &mut parts {
        let len = usize::try_from(r.u64()?).map_err(|_| CodecError("part length"))?;
        *p = r.take(len)?;
    }
    r.finish()?;

    let mut c = Reader::new(parts[0]);
    let mint = c.u64()?;
    let next_frame = c.u32()?;
    c.finish()?;

    let mut t = Reader::new(parts[1]);
    let n = t.count(limits::IDENTITY_SLOTS)?;
    let mut tombstones = BTreeMap::new();
    let mut last = None;
    for _ in 0..n {
        let id = PersistId(t.u64()?);
        if last.is_some_and(|l| l >= id) {
            return Err(CodecError("tombstones out of order"));
        }
        last = Some(id);
        tombstones.insert(id, t.u32()?);
    }
    t.finish()?;

    let mut f = Reader::new(parts[2]);
    let n = f.count(limits::FRAMES)?;
    let mut frames = BTreeMap::new();
    let mut last = None;
    for _ in 0..n {
        let id = f.u32()?;
        if last.is_some_and(|l| l >= id) {
            return Err(CodecError("frames out of order"));
        }
        last = Some(id);
        let parent = f.u32()?;
        let code = f.u32()?;
        let owner = f.u64()?;
        let epoch = f.u64()?;
        let translation = [f.i128()?, f.i128()?, f.i128()?];
        let orientation = Quat([f.i32()?, f.i32()?, f.i32()?, f.i32()?]);
        let kind = match (code, owner, translation) {
            (0, 0, [0, 0, 0]) if orientation == Quat::IDENTITY => FrameKind::Root,
            (1, owner, translation) if owner <= u64::from(u32::MAX) + 1 && orientation.is_canonical() => {
                FrameKind::Content {
                    translation,
                    orientation,
                    environment: owner.checked_sub(1).map(|e| e as u32),
                }
            }
            (2, owner, [0, 0, 0]) if owner != 0 && orientation == Quat::IDENTITY => FrameKind::Ship {
                owner: PersistId(owner),
            },
            _ => return Err(CodecError("malformed frame")),
        };
        frames.insert(id, Frame { parent, epoch, kind });
    }
    f.finish()?;

    let mut e = Reader::new(parts[3]);
    let n = e.count(limits::LIVE)?;
    let mut entities = BTreeMap::new();
    let mut last = None;
    for _ in 0..n {
        let id = PersistId(e.u64()?);
        if id.0 == 0 || last.is_some_and(|l| l >= id) {
            return Err(CodecError("entities out of order"));
        }
        last = Some(id);
        entities.insert(id, read_entity_fields(&mut e)?);
    }
    e.finish()?;
    Ok(Decoded {
        registry: Registry {
            mint,
            next_frame,
            tombstones,
            frames,
        },
        entities,
    })
}

/// A bounds-checked little-endian reader.
pub struct Reader<'a>(&'a [u8]);
impl<'a> Reader<'a> {
    pub fn new(bytes: &'a [u8]) -> Self {
        Self(bytes)
    }
    pub fn take(&mut self, n: usize) -> Result<&'a [u8], CodecError> {
        let (v, rest) = self
            .0
            .split_at_checked(n)
            .ok_or(CodecError("truncated encoding"))?;
        self.0 = rest;
        Ok(v)
    }
    fn array<const N: usize>(&mut self) -> Result<[u8; N], CodecError> {
        Ok(self.take(N)?.try_into().unwrap())
    }
    pub fn u8(&mut self) -> Result<u8, CodecError> {
        Ok(self.array::<1>()?[0])
    }
    /// A `u8` flag: 0 or 1, any other value refused.
    pub fn flag8(&mut self) -> Result<bool, CodecError> {
        match self.u8()? {
            0 => Ok(false),
            1 => Ok(true),
            _ => Err(CodecError("a flag byte is neither 0 nor 1")),
        }
    }
    /// A `u32` flag: 0 or 1, any other value refused.
    pub fn flag32(&mut self) -> Result<bool, CodecError> {
        match self.u32()? {
            0 => Ok(false),
            1 => Ok(true),
            _ => Err(CodecError("a flag word is neither 0 nor 1")),
        }
    }
    pub fn u32(&mut self) -> Result<u32, CodecError> {
        Ok(u32::from_le_bytes(self.array()?))
    }
    pub fn u64(&mut self) -> Result<u64, CodecError> {
        Ok(u64::from_le_bytes(self.array()?))
    }
    pub fn i32(&mut self) -> Result<i32, CodecError> {
        Ok(i32::from_le_bytes(self.array()?))
    }
    pub fn i64(&mut self) -> Result<i64, CodecError> {
        Ok(i64::from_le_bytes(self.array()?))
    }
    pub fn i128(&mut self) -> Result<i128, CodecError> {
        Ok(i128::from_le_bytes(self.array()?))
    }
    /// A `u32` row count, refused above `max`.
    pub fn count(&mut self, max: usize) -> Result<usize, CodecError> {
        let n = self.u32()? as usize;
        if n > max {
            return Err(CodecError("row count exceeds its limit"));
        }
        Ok(n)
    }
    pub fn finish(&self) -> Result<(), CodecError> {
        if self.0.is_empty() {
            Ok(())
        } else {
            Err(CodecError("trailing bytes"))
        }
    }
}
