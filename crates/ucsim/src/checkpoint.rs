//! Versioned little-endian checkpoints. Validate a replacement host before installing it.
use crate::{host::Host, records::*};
use uc_core::ruleset::CoreCodec;
use uc_rules::{BODIES, Body, SEAT_BODY};

const MAGIC: &[u8; 8] = b"UCN1CP01";
// Magic, rules version, three digests/seed, tick and event watermark,
// one 32-byte body and two admission counters per entity, then command count.
const PREFIX_BYTES: usize = 8 + 4 + 3 * 32 + 2 * 8 + BODIES.len() * (32 + 2 * 8) + 4;
const COMMAND_BYTES: usize = 2 * 4 + 9 * 8;
pub(crate) const MAX_BYTES: usize = PREFIX_BYTES + UC_QUEUE_CAPACITY as usize * COMMAND_BYTES;

pub(crate) fn encode(host: &Host) -> Vec<u8> {
    let mut bytes = Vec::with_capacity(PREFIX_BYTES + host.pending.len() * COMMAND_BYTES);
    bytes.extend(MAGIC);
    bytes.extend(host.config.rules_version.to_le_bytes());
    bytes.extend(host.config.rules_digest);
    bytes.extend(host.config.pack_digest);
    bytes.extend(host.config.seed);
    bytes.extend(host.tick.to_le_bytes());
    bytes.extend(host.watermark.to_le_bytes());
    for (id, high) in BODIES.into_iter().zip(host.high) {
        host.executor.states()[&id].encode(&mut bytes);
        for x in high {
            bytes.extend(x.to_le_bytes());
        }
    }
    bytes.extend((host.pending.len() as u32).to_le_bytes());
    for command in &host.pending {
        bytes.extend(command.header.kind.to_le_bytes());
        bytes.extend(command.header.frame.to_le_bytes());
        for x in [
            command.header.entity,
            command.header.generation,
            command.header.frame_epoch,
            command.header.authority_epoch,
            command.header.source_seq,
            command.header.request_id,
            command.header.target_tick,
            command.header.sample_ns,
            command.thrust.delta_vx_mm_s as u64,
        ] {
            bytes.extend(x.to_le_bytes());
        }
    }
    bytes
}

struct Reader<'a>(&'a [u8]);
impl Reader<'_> {
    fn take<const N: usize>(&mut self) -> Result<[u8; N], u32> {
        let (v, rest) = self.0.split_at_checked(N).ok_or(UC_INVALID)?;
        self.0 = rest;
        Ok(v.try_into().unwrap())
    }
    fn u32(&mut self) -> Result<u32, u32> {
        Ok(u32::from_le_bytes(self.take()?))
    }
    fn u64(&mut self) -> Result<u64, u32> {
        Ok(u64::from_le_bytes(self.take()?))
    }
}

pub(crate) fn decode(old: &Host, bytes: &[u8], now: u64) -> Result<Host, u32> {
    let mut reader = Reader(bytes);
    if &reader.take::<8>()? != MAGIC {
        return Err(UC_INCOMPATIBLE);
    }
    let config = old.config;
    if reader.u32()? != config.rules_version
        || reader.take::<32>()? != config.rules_digest
        || reader.take::<32>()? != config.pack_digest
        || reader.take::<32>()? != config.seed
    {
        return Err(UC_INCOMPATIBLE);
    }
    let mut host = Host::new(config, old.cursor.epoch);
    host.tick = reader.u64()?;
    host.watermark = reader.u64()?;
    if host.watermark > host.tick.saturating_mul(u64::from(UC_QUEUE_CAPACITY))
        || host.watermark > u64::MAX - u64::from(UC_QUEUE_CAPACITY)
    {
        return Err(UC_INVALID);
    }
    let mut saved_high = [[0; 2]; 2];
    for (id, high) in BODIES.into_iter().zip(&mut saved_high) {
        let body = Body::decode(&reader.take::<32>()?).map_err(|_| UC_INVALID)?;
        if id != SEAT_BODY && body.seat_owner != 0 {
            return Err(UC_INVALID);
        }
        host.executor.insert(id, body);
        *high = [reader.u64()?, reader.u64()?];
        if (high[0] == 0) != (high[1] == 0) {
            return Err(UC_INVALID);
        }
    }
    let n = reader.u32()?;
    if n > UC_QUEUE_CAPACITY {
        return Err(UC_INVALID);
    }
    for _ in 0..n {
        let command = UcCommand {
            header: UcCommandHeader {
                kind: reader.u32()?,
                frame: reader.u32()?,
                entity: reader.u64()?,
                generation: reader.u64()?,
                frame_epoch: reader.u64()?,
                authority_epoch: reader.u64()?,
                source_seq: reader.u64()?,
                request_id: reader.u64()?,
                target_tick: reader.u64()?,
                sample_ns: reader.u64()?,
                size: size_of::<UcCommand>() as u32,
                ..Default::default()
            },
            thrust: UcThrust {
                delta_vx_mm_s: reader.u64()? as i64,
            },
        };
        if host.admit(command, 0).code != UC_ACCEPTED {
            return Err(UC_INVALID);
        }
    }
    if !reader.0.is_empty()
        || host
            .high
            .iter()
            .zip(saved_high)
            .any(|(used, saved)| used[0] > saved[0] || used[1] > saved[1])
    {
        return Err(UC_INVALID);
    }
    host.high = saved_high;
    host.reset_history(old.cursor, now)?;
    Ok(host)
}
