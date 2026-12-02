//! Versioned little-endian checkpoints (WP-F1 §3). Identity is checked, the length is bounded before decoding, and the
//! replacement host is validated completely before it is installed. Version 4 (WP-F4) carries the flight model's tag
//! after the rules version and the registry encoding version 2. Only unbound sessions checkpoint, so a checkpoint never
//! holds the host's own pilot transitions (system commands). Version 6 (WP-F6 §8.2) carries registry encoding 4 (each ship's
//! quantum state), bounds the event watermark by `UC_EVENTS_PER_TICK_MAX` a tick, and accepts a tagged quantum refusal on
//! a lane's receipt.
use crate::{
    host::{Host, Lane, admission_code, trusted_ok},
    records::*,
};
use std::collections::BTreeMap;
use uc_protocol::UniverseSeed;
use uc_rules::{FlightModel, World, encoding, limits};

const MAGIC: &[u8; 8] = b"UCN1CP06";
/// Magic, rules version, model tag, three digests/seed, tick, watermark, the registry's length prefix.
const PREFIX_BYTES: usize = 8 + 4 + 4 + 3 * 32 + 2 * 8 + 8;
/// Lane id, sequence, request, receipt flag and the receipt's code, request, tick, generation and result.
const LANE_BYTES: usize = 3 * 8 + 1 + 4 + 4 * 8;
/// Header (four u32 and eight u64) and twelve payload words.
const COMMAND_BYTES: usize = 4 * 4 + 8 * 8 + 12 * 8;
/// The published checkpoint ceiling.
pub(crate) const MAX_BYTES: usize = PREFIX_BYTES
    + encoding::MAX_BYTES
    + 4
    + limits::LANES * LANE_BYTES
    + 4
    + UC_QUEUE_CAPACITY as usize * COMMAND_BYTES;

pub(crate) fn encode<M: FlightModel>(host: &Host<M>) -> Vec<u8> {
    let registry = host.world.encode();
    let mut bytes = Vec::with_capacity(
        PREFIX_BYTES + registry.len() + host.lanes.len() * LANE_BYTES + host.pending.len() * COMMAND_BYTES + 8,
    );
    bytes.extend(MAGIC);
    bytes.extend(host.config.rules_version.to_le_bytes());
    bytes.extend(M::TAG.to_le_bytes());
    bytes.extend(host.config.rules_digest);
    bytes.extend(host.config.pack_digest);
    bytes.extend(host.config.seed);
    bytes.extend(host.tick.to_le_bytes());
    bytes.extend(host.watermark.to_le_bytes());
    bytes.extend((registry.len() as u64).to_le_bytes());
    bytes.extend(&registry);
    bytes.extend((host.lanes.len() as u32).to_le_bytes());
    for (&id, lane) in &host.lanes {
        for x in [id, lane.seq, lane.request] {
            bytes.extend(x.to_le_bytes());
        }
        let r = lane.receipt.unwrap_or_default();
        bytes.push(u8::from(lane.receipt.is_some()));
        bytes.extend(r.code.to_le_bytes());
        for x in [r.request_id, r.tick, r.generation, r.result] {
            bytes.extend(x.to_le_bytes());
        }
    }
    bytes.extend((host.pending.len() as u32).to_le_bytes());
    for c in &host.pending {
        let h = c.header;
        for x in [h.size, h.version, h.kind, h.frame] {
            bytes.extend(x.to_le_bytes());
        }
        for x in [
            h.entity,
            h.generation,
            h.frame_epoch,
            h.authority_epoch,
            h.source_seq,
            h.request_id,
            h.target_tick,
            h.sample_ns,
        ] {
            bytes.extend(x.to_le_bytes());
        }
        for w in c.payload.words() {
            bytes.extend(w.to_le_bytes());
        }
    }
    bytes
}

struct Reader<'a>(&'a [u8]);
impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Result<&'a [u8], u32> {
        let (v, rest) = self.0.split_at_checked(n).ok_or(UC_INVALID)?;
        self.0 = rest;
        Ok(v)
    }
    fn array<const N: usize>(&mut self) -> Result<[u8; N], u32> {
        Ok(self.take(N)?.try_into().unwrap())
    }
    fn u8(&mut self) -> Result<u8, u32> {
        Ok(self.array::<1>()?[0])
    }
    fn u32(&mut self) -> Result<u32, u32> {
        Ok(u32::from_le_bytes(self.array()?))
    }
    fn u64(&mut self) -> Result<u64, u32> {
        Ok(u64::from_le_bytes(self.array()?))
    }
}

pub(crate) fn decode<M: FlightModel>(old: &Host<M>, bytes: &[u8], now: u64) -> Result<Host<M>, u32> {
    if bytes.len() > MAX_BYTES {
        return Err(UC_INVALID);
    }
    let mut r = Reader(bytes);
    if r.array::<8>()? != *MAGIC {
        return Err(UC_INCOMPATIBLE);
    }
    let config = old.config;
    if r.u32()? != config.rules_version
        || r.u32()? != M::TAG
        || r.array::<32>()? != config.rules_digest
        || r.array::<32>()? != config.pack_digest
        || r.array::<32>()? != config.seed
    {
        return Err(UC_INCOMPATIBLE);
    }
    let tick = r.u64()?;
    let watermark = r.u64()?;
    // Every source's events (WP-F6 §8.1): at most UC_EVENTS_PER_TICK_MAX a tick, in u128; any u64 watermark a completed
    // tick can leave restores (the counter exhaustion policy refuses the next step instead).
    if u128::from(watermark) > u128::from(tick) * u128::from(UC_EVENTS_PER_TICK_MAX) {
        return Err(UC_INVALID);
    }
    let registry_len = usize::try_from(r.u64()?).map_err(|_| UC_INVALID)?;
    if registry_len > encoding::MAX_BYTES {
        return Err(UC_INVALID);
    }
    let world = World::restore(
        old.world.content().clone(),
        UniverseSeed(config.seed),
        r.take(registry_len)?,
        tick,
    )
    .map_err(|_| UC_INVALID)?;

    let lane_count = r.u32()? as usize;
    if lane_count > limits::LANES {
        return Err(UC_INVALID);
    }
    let mut lanes = BTreeMap::new();
    let mut last = None;
    for _ in 0..lane_count {
        let id = r.u64()?;
        if last.is_some_and(|l| l >= id) {
            return Err(UC_INVALID);
        }
        last = Some(id);
        let (seq, request) = (r.u64()?, r.u64()?);
        let present = r.u8()?;
        let code = r.u32()?;
        let receipt = UcReceipt {
            lane: id,
            code,
            request_id: r.u64()?,
            tick: r.u64()?,
            generation: r.u64()?,
            result: r.u64()?,
            ..Default::default()
        };
        let receipt = match present {
            0 if receipt == UcReceipt { lane: id, ..Default::default() } => None,
            1 if receipt.request_id != 0
                && receipt.request_id <= request
                && receipt.tick <= tick
                && terminal(&receipt) =>
            {
                Some(receipt)
            }
            _ => return Err(UC_INVALID),
        };
        if seq == 0 || request == 0 {
            return Err(UC_INVALID);
        }
        lanes.insert(id, Lane { seq, request, receipt });
    }

    let n = r.u32()?;
    if n > UC_QUEUE_CAPACITY {
        return Err(UC_INVALID);
    }
    let mut pending = Vec::with_capacity(n as usize);
    let mut marks: BTreeMap<u64, Lane> = BTreeMap::new();
    for _ in 0..n {
        let header = UcCommandHeader {
            size: r.u32()?,
            version: r.u32()?,
            kind: r.u32()?,
            frame: r.u32()?,
            entity: r.u64()?,
            generation: r.u64()?,
            frame_epoch: r.u64()?,
            authority_epoch: r.u64()?,
            source_seq: r.u64()?,
            request_id: r.u64()?,
            target_tick: r.u64()?,
            sample_ns: r.u64()?,
        };
        let mut raw = [0u64; 12];
        for w in &mut raw {
            *w = r.u64()?;
        }
        let command = UcCommand {
            header,
            payload: UcPayload { raw },
        };
        // Admitted again in saved order against fresh marks: shape, per-lane order and timing, never entity state.
        if admission_code(&command, tick, &marks, pending.len()) != UC_ACCEPTED || !trusted_ok(&command, &config) {
            return Err(UC_INVALID);
        }
        let lane = marks.entry(header.entity).or_default();
        lane.seq = header.source_seq;
        lane.request = header.request_id;
        pending.push(command);
    }
    if !r.0.is_empty() {
        return Err(UC_INVALID);
    }
    // The pending commands' marks may not exceed the saved ones.
    for (id, mark) in &marks {
        match lanes.get(id) {
            Some(saved) if mark.seq <= saved.seq && mark.request <= saved.request => {}
            _ => return Err(UC_INVALID),
        }
    }
    // Published once, at the restored tick (WP-F5 row F5-6; code review r5).
    let mut host = Host::unpublished(config, world, old.cursor.epoch);
    host.tick = tick;
    host.watermark = watermark;
    host.lanes = lanes;
    host.pending = pending;
    host.reset_history(old.cursor, now)?;
    Ok(host)
}

/// A terminal receipt as the host writes one: a terminal code; a generation within the canonical `u32`; a result only
/// for an applied create, then with the new incarnation's generation (at least 1) and the lane's own id unless the create
/// was minted; and lane 0 (minted creates only) applied only with the minted id. WP-F6 §8.1: a `DENIED` receipt on a
/// non-zero lane with generation 1 to `u32::MAX` may carry exactly `(21 << 32) | c`, `1 ≤ c ≤ 21` (a refused quantum
/// order on a live ship; the representation only, not the command kind, which a receipt does not record).
fn terminal(r: &UcReceipt) -> bool {
    let code = matches!(
        r.code,
        UC_APPLIED | UC_GRANTED | UC_DENIED | UC_RELEASED | UC_STALE | UC_CANCELLED
    );
    let tagged = r.code == UC_DENIED
        && r.lane != 0
        && r.generation >= 1
        && r.result >> 32 == UC_QUANTUM_REFUSAL_TAG
        && (1..=21).contains(&(r.result & 0xffff_ffff));
    let result = r.result == 0
        || (r.code == UC_APPLIED && r.generation != 0 && (r.lane == 0 || r.result == r.lane))
        || tagged;
    let minted = r.lane != 0 || r.code != UC_APPLIED || r.result != 0;
    code && r.generation <= u64::from(u32::MAX) && result && minted
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::toy;

    fn host() -> Host {
        let mut h = Host::new(UcConfig::toy(), toy::content(), 1).unwrap();
        let mut c = UcCommand::new(UC_CREATE, 7);
        c.header.source_seq = 1;
        c.header.request_id = 1;
        c.header.target_tick = 1;
        c.payload.raw = crate::host::create_words(UC_KIND_BODY, 0, 0, [0; 3], [0; 3]);
        assert_eq!(h.admit(c, 0).code, UC_ACCEPTED);
        h.step(0).unwrap();
        h
    }

    /// The world toy with a second body: the body fixture's body copied 10,000 km along −X in the star frame, edited by
    /// `edit` (its frame, then its body record); its frame id is the fixture's frame count + 1.
    fn second_body(edit: impl FnOnce(&mut serde_json::Value, &mut serde_json::Value)) -> std::sync::Arc<uc_rules::Content> {
        let mut w: serde_json::Value = serde_json::from_str(include_str!("../../uc-pack/fixtures/body.json")).unwrap();
        let mut moon = w["frames"][2].clone();
        moon["path"][2]["name"] = "moon".into();
        moon["grid"]["id"] = "moon-grid".into();
        moon["translation_um"][0] = (moon["translation_um"][0].as_i64().unwrap() - 10_000_000_000_000).into();
        let frame = w["frames"].as_array().unwrap().len();
        w["frames"].as_array_mut().unwrap().push(moon);
        let mut body = w["bodies"][0].clone();
        body["frame"] = frame.into();
        let last = w["frames"].as_array().unwrap().len() - 1;
        edit(&mut w["frames"][last], &mut body);
        w["bodies"].as_array_mut().unwrap().push(body);
        let world = uc_pack::Body::World(serde_json::from_value(w).unwrap());
        let bundle = uc_rules::interior::with_inert_interiors(
            uc_pack::Bundle::merge([toy::bundle(), uc_pack::Bundle::single("body-route", world)]).unwrap(),
        );
        toy::checked(&bundle.encode().unwrap())
    }

    /// The world toy with a second spinning body.
    fn two_bodies() -> std::sync::Arc<uc_rules::Content> {
        second_body(|_, _| {})
    }

    /// Code review r7 (WP-F5 §8 "Publication", §2.2): a zero-period body with a nonidentity `q_epoch` (30° about X, then
    /// 40° about Z) publishes exactly its stored words in `UcFrame.orientation` (the records `uc_read` copies) at creation
    /// and after every step, while the spinning body turns.
    #[test]
    fn a_static_body_publishes_its_epoch_words() {
        let (h30, h40) = (15f64.to_radians(), 20f64.to_radians());
        let q = uc_rules::flight::Quat::normalise([h30.sin() * h40.cos(), h30.sin() * h40.sin(), h30.cos() * h40.sin(), h30.cos() * h40.cos()])
            .unwrap();
        assert_ne!(q, uc_rules::flight::Quat::IDENTITY);
        let content = second_body(|frame, body| {
            frame["orientation"] = serde_json::json!(q.0);
            body["rotation_period"] = serde_json::json!({"raw": {"Decimal": {"digits": 0, "scale": 3}},
                "model": "SecondsPerRevolution", "si": 0, "provenance": "Declared", "note": 0});
        });
        assert_eq!(content.spinning().count(), 1, "the moon does not spin");
        let moon = 6;
        assert_eq!(content.frame(moon).unwrap().orientation, q);
        let mut h: Host = Host::new(UcConfig::toy(), content, 1).unwrap();
        let words = |h: &Host, f: u32| h.latest().frames.iter().find(|x| x.frame == f).unwrap().orientation;
        assert_eq!(words(&h, moon), q.0, "creation publishes q_epoch");
        let mut spun = vec![words(&h, 3)];
        for t in 1..=3 {
            h.step(0).unwrap();
            assert_eq!(h.latest().header.tick, t);
            assert_eq!(words(&h, moon), q.0, "tick {t} publishes q_epoch");
            assert!(!spun.contains(&words(&h, 3)), "the spinning body turns");
            spun.push(words(&h, 3));
        }
    }

    /// Code review r5 (WP-F5 row F5-6): a fresh host's publication, a restored host's publication and the steps after
    /// each evaluate every spinning body exactly once per label: the published label is pinned before its frames are
    /// read, the next step reuses it, and a restore publishes only at the restored tick.
    #[test]
    fn publications_evaluate_each_spinning_body_once_per_label() {
        let content = two_bodies();
        let bodies = content.spinning().count() as u64;
        assert_eq!(bodies, 2);
        let mut h: Host = Host::new(UcConfig::toy(), content.clone(), 1).unwrap();
        assert_eq!(h.world.spin_evaluations(), bodies, "creation publishes label 0");
        // A body entity in the first spinning body's frame, 1,050 km above its centre: stage 2 samples it.
        let mut c = UcCommand::new(UC_CREATE, 7);
        c.header.source_seq = 1;
        c.header.request_id = 1;
        c.header.target_tick = 1;
        c.payload.raw = crate::host::create_words(UC_KIND_BODY, 3, 0, [0, 0, 1_050_000_000], [0; 3]);
        assert_eq!(h.admit(c, 0).code, UC_ACCEPTED);
        for t in 1..=3 {
            h.step(0).unwrap();
            assert_eq!(h.world.spin_evaluations(), bodies * (t + 1), "label {t} once; label {} reused", t - 1);
        }
        assert_eq!(h.world.entities()[&uc_protocol::PersistId(7)].frame, 3);
        let fresh: Host = Host::new(UcConfig::toy(), content, 2).unwrap();
        let mut r = decode(&fresh, &encode(&h), 0).unwrap();
        assert_eq!(r.world.spin_evaluations(), bodies, "a restore publishes label 3 only");
        assert_eq!(r.latest().header.tick, 3);
        r.step(0).unwrap();
        assert_eq!(r.world.spin_evaluations(), 2 * bodies, "label 4 once; label 3 reused");
        h.step(0).unwrap();
        assert_eq!((r.latest().header.state_hash, &r.latest().frames), (h.latest().header.state_hash, &h.latest().frames));
    }

    /// A lane receipt that is not terminal, or breaks the result invariants, is refused, and nothing is installed.
    #[test]
    fn restore_refuses_a_non_terminal_or_malformed_lane_receipt() {
        let good = host();
        let fresh: Host = Host::new(UcConfig::toy(), toy::content(), 2).unwrap();
        assert!(decode(&fresh, &encode(&good), 0).is_ok());
        let receipt = good.lanes[&7].receipt.unwrap();
        assert_eq!((receipt.code, receipt.result, receipt.generation), (UC_APPLIED, 7, 1));
        for bad in [
            UcReceipt { code: UC_ACCEPTED, ..receipt },
            UcReceipt { code: UC_FULL, ..receipt },
            UcReceipt { code: 99, ..receipt },
            UcReceipt { code: UC_DENIED, ..receipt },
            UcReceipt { result: 8, ..receipt },
            UcReceipt { generation: u64::from(u32::MAX) + 1, ..receipt },
            UcReceipt { generation: 0, ..receipt },
        ] {
            let mut tampered = good.lanes.clone();
            tampered.get_mut(&7).unwrap().receipt = Some(bad);
            let mut h = host();
            h.lanes = tampered;
            assert_eq!(decode(&fresh, &encode(&h), 0).err(), Some(UC_INVALID), "{bad:?}");
        }
        // Lane 0 admits only minted creates: an applied receipt there names the minted id.
        let mut h = host();
        let lane0 = UcReceipt {
            lane: 0,
            request_id: 1,
            tick: 1,
            code: UC_APPLIED,
            generation: 1,
            result: 0,
            ..Default::default()
        };
        h.lanes.insert(
            0,
            crate::host::Lane {
                seq: 1,
                request: 1,
                receipt: Some(lane0),
            },
        );
        assert_eq!(decode(&fresh, &encode(&h), 0).err(), Some(UC_INVALID));
        h.lanes.get_mut(&0).unwrap().receipt = Some(UcReceipt { result: 3, ..lane0 });
        assert!(decode(&fresh, &encode(&h), 0).is_ok());
    }
}
