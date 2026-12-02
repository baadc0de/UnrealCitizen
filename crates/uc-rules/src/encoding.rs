//! The registry's canonical encoding (WP-F1 §4; `docs/04-persistent-universe.md` §3): little-endian, every part
//! prefixed by its byte length, rows in id order. The state hash is BLAKE3 over it; each part also has its own hash
//! for diagnostics, so a differing witness names the part that differs. Version 2 (WP-F4) adds each entity's
//! orientation and angular velocity and each ship's pilot, latched demand and actuation summary. Version 3 (WP-F3)
//! adds each frame row's orientation: a content frame's canonical quaternion, `Quat::IDENTITY` for the root and ship
//! frames (a ship frame's orientation is its ship's), anything else refused. Version 4 (WP-F6 §8.2) adds each ship's
//! quantum state after its model state: 56 bytes, plus 324 for a leg in Transit.
use crate::flight::{Actuation, Demand, Mode, Quat};
use crate::registry::{Entity, Frame, FrameKind, Holder, Kind, Latched, ModelState, Pilot, Registry, ShipPart, limits};
use std::collections::BTreeMap;
use uc_core::ruleset::CodecError;
use uc_protocol::PersistId;

pub const VERSION: u32 = 4;
pub const PARTS: [&str; 4] = ["counters", "tombstones", "frames", "entities"];

/// A latched demand's encoding: pilot, epoch, linear, angular, mode, expiry.
const LATCHED: usize = 8 + 8 + 3 * 8 + 3 * 4 + 4 + 8;
/// An actuation summary's encoding: mode, demanded, applied.
const ACTUATION: usize = 4 + 6 * 4 + 6 * 4;
/// The largest encoded entity row: id, fixed fields, the ship part with a latched demand and a full model-state slot.
pub const ENTITY_ROW_MAX: usize = 8
    + (4 + 4 + 4 + 4 + 8 + 3 * 16 + 3 * 8 + 4 * 4 + 3 * 8)
    + (4 + 8 + 4 + 8 + 8 + 4 + LATCHED + ACTUATION + 4 + 4 + limits::MODEL_STATE_BYTES)
    + crate::quantum::state::STATE_BYTES
    + crate::quantum::state::LEG_BYTES;
pub const FRAME_ROW: usize = 4 + 4 + 4 + 8 + 8 + 3 * 16 + 4 * 4;
pub const TOMBSTONE_ROW: usize = 8 + 4;
/// The registry encoding's byte ceiling under the session limits.
pub const MAX_BYTES: usize = 4
    + 4 * 8
    + (8 + 4)
    + (4 + limits::IDENTITY_SLOTS * TOMBSTONE_ROW)
    + (4 + limits::FRAMES * FRAME_ROW)
    + (4 + limits::LIVE * ENTITY_ROW_MAX);

pub(crate) fn entity_fields(e: &Entity, out: &mut Vec<u8>) {
    entity_fields_of(e, out, true);
}

fn entity_fields_of(e: &Entity, out: &mut Vec<u8>, quantum: bool) {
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
        Some(ShipPart {
            frame,
            seat,
            pilot,
            demand,
            actuation,
            model: ModelState { tag, bytes },
            quantum,
        })
    } else {
        None
    };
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
    })
}

fn part(out: &mut Vec<u8>, body: impl FnOnce(&mut Vec<u8>)) {
    let at = out.len();
    out.extend(0u64.to_le_bytes());
    body(out);
    let len = (out.len() - at - 8) as u64;
    out[at..at + 8].copy_from_slice(&len.to_le_bytes());
}

/// Encode the registry: its counters, tombstones and frames, and the entities in id order.
pub fn encode<'a>(
    registry: &Registry,
    entities: impl ExactSizeIterator<Item = (&'a PersistId, &'a Entity)>,
) -> Vec<u8> {
    encode_as(registry, entities, VERSION)
}

/// The encoding at `version` 3 (without the quantum state) or 4.
fn encode_as<'a>(
    registry: &Registry,
    entities: impl ExactSizeIterator<Item = (&'a PersistId, &'a Entity)>,
    version: u32,
) -> Vec<u8> {
    let mut out = Vec::new();
    out.extend(version.to_le_bytes());
    part(&mut out, |o| {
        o.extend(registry.mint.to_le_bytes());
        o.extend(registry.next_frame.to_le_bytes());
    });
    part(&mut out, |o| {
        o.extend((registry.tombstones.len() as u32).to_le_bytes());
        for (id, generation) in &registry.tombstones {
            o.extend(id.0.to_le_bytes());
            o.extend(generation.to_le_bytes());
        }
    });
    part(&mut out, |o| {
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
    part(&mut out, |o| {
        o.extend((entities.len() as u32).to_le_bytes());
        for (id, entity) in entities {
            o.extend(id.0.to_le_bytes());
            entity_fields_of(entity, o, version >= 4);
        }
    });
    out
}

/// Each part's BLAKE3, in `PARTS` order (diagnostics).
pub fn part_hashes(encoded: &[u8]) -> Result<[[u8; 32]; 4], CodecError> {
    let mut r = Reader::new(encoded);
    // Version 3 too: the re-baseline's projection (`project_v3`) hashes its parts.
    if !matches!(r.u32()?, 3 | VERSION) {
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
#[cfg(any(test, feature = "rebaseline"))]
pub fn project_v3(bytes: &[u8]) -> Result<Vec<u8>, String> {
    let d = decode(bytes).map_err(|e| format!("{e:?}"))?;
    for (id, e) in &d.entities {
        if let Some(ship) = &e.ship
            && !ship.quantum.is_created()
        {
            return Err(format!("ship {} has a quantum state that is not the created one: {:?}", id.0, ship.quantum));
        }
    }
    Ok(encode_as(&d.registry, d.entities.iter(), 3))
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
