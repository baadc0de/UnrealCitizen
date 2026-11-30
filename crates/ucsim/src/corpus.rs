//! Offline replay and per-tick witnesses shared by the C ABI and the headless bot (WP-F1 §5). Replay goes through the
//! live path: each command is submitted through `admit` after its `admit_after` tick is sealed, refused admissions are
//! witnesses, and every tick is stepped as the scheduler steps it.
use crate::{UcSession, checkpoint, host::Host, records::*};

/// What one tick produced, beside its `UcCorpusTick` row: the admissions submitted before it, its receipts and events,
/// the event watermark, the lanes' state (a hash of every lane's marks and latest receipt) and the world.
pub struct Witness<'a> {
    pub row: UcCorpusTick,
    pub admissions: &'a [UcAdmission],
    pub receipts: &'a [UcReceipt],
    pub events: &'a [UcEvent],
    pub watermark: u64,
    pub lanes_hash: [u8; 32],
    pub world: &'a uc_rules::World,
}

/// The seed every corpus session runs under: not zero, so a restore checks a real seed.
pub const CORPUS_SEED: [u8; 32] = [0x5a; 32];

fn lanes_hash(host: &Host) -> [u8; 32] {
    let mut hash = blake3::Hasher::new();
    for (lane, l) in &host.lanes {
        for x in [*lane, l.seq, l.request] {
            hash.update(&x.to_le_bytes());
        }
        if let Some(r) = l.receipt {
            hash.update(&[1]);
            for x in [r.request_id, r.tick, r.generation, r.result] {
                hash.update(&x.to_le_bytes());
            }
            hash.update(&r.code.to_le_bytes());
        } else {
            hash.update(&[0]);
        }
    }
    *hash.finalize().as_bytes()
}

pub(crate) fn run(
    host: &mut Host,
    log: &[UcCorpusCommand],
    ticks: u32,
    mut clock: impl FnMut(u64) -> u64,
    mut observe: impl FnMut(&Host, Witness<'_>),
) -> Result<(), u32> {
    if log.windows(2).any(|w| w[0].admit_after > w[1].admit_after) {
        return Err(UC_INVALID);
    }
    let end = host.tick.checked_add(u64::from(ticks)).ok_or(UC_INVALID)?;
    if log.iter().any(|c| c.admit_after < host.tick || c.admit_after >= end) {
        return Err(UC_INVALID);
    }
    let mut commands = log.iter().peekable();
    for _ in 0..ticks {
        let tick = host.tick + 1;
        let now = clock(tick);
        let mut admissions = Vec::new();
        while let Some(c) = commands.next_if(|c| c.admit_after == host.tick) {
            admissions.push(host.admit(c.command, now));
        }
        host.step(now)?;
        let publication = host.latest().clone();
        let row = UcCorpusTick {
            tick,
            state_hash: publication.header.state_hash,
            receipt_hash: receipt_hash(&publication.receipts),
            admission_hash: admission_hash(&admissions),
            ..Default::default()
        };
        observe(
            host,
            Witness {
                row,
                admissions: &admissions,
                receipts: &publication.receipts,
                events: &publication.events,
                watermark: publication.header.event_watermark,
                lanes_hash: lanes_hash(host),
                world: &host.world,
            },
        );
    }
    Ok(())
}

/// Run a toy offline session with the caller's absolute-tick clock. A restore boundary checkpoints after `restore_after`
/// ticks and continues in a fresh offline session.
pub fn replay_log(
    log: &[UcCorpusCommand],
    ticks: u32,
    restore_after: Option<u32>,
    mut clock: impl FnMut(u64) -> u64,
    mut observe: impl FnMut(Witness<'_>),
) -> Result<(), u32> {
    // The whole log is checked before any tick is observed, across a restore boundary too.
    if log.windows(2).any(|w| w[0].admit_after > w[1].admit_after)
        || log.last().is_some_and(|c| c.admit_after >= u64::from(ticks))
    {
        return Err(UC_INVALID);
    }
    let config = UcConfig {
        seed: CORPUS_SEED,
        ..UcConfig::toy()
    };
    let session = UcSession::new(config, crate::toy::content())?;
    let mut host = session.shared.lock()?;
    let mut witness = |_: &Host, w: Witness<'_>| observe(w);
    let Some(split) = restore_after else {
        return run(&mut host, log, ticks, clock, &mut witness);
    };
    if split == 0 || split >= ticks {
        return Err(UC_INVALID);
    }
    let at = log.partition_point(|c| c.admit_after < u64::from(split));
    run(&mut host, &log[..at], split, &mut clock, &mut witness)?;
    let bytes = checkpoint::encode(&host);
    let fresh = UcSession::new(config, crate::toy::content())?;
    let mut restored = fresh.shared.lock()?;
    *restored = checkpoint::decode(&restored, &bytes, host.latest().header.published_ns)?;
    run(&mut restored, &log[at..], ticks - split, clock, witness)
}

fn receipt_hash(receipts: &[UcReceipt]) -> [u8; 32] {
    let mut hash = blake3::Hasher::new();
    for r in receipts {
        for x in [r.lane, r.request_id, r.tick, r.generation, r.result] {
            hash.update(&x.to_le_bytes());
        }
        hash.update(&r.code.to_le_bytes());
    }
    *hash.finalize().as_bytes()
}

fn admission_hash(admissions: &[UcAdmission]) -> [u8; 32] {
    let mut hash = blake3::Hasher::new();
    for a in admissions {
        for x in [a.entity, a.request_id, a.tick] {
            hash.update(&x.to_le_bytes());
        }
        hash.update(&a.code.to_le_bytes());
    }
    *hash.finalize().as_bytes()
}
