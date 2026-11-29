//! Offline log preflight, replay and per-tick witnesses shared by the C ABI and headless bot.
use crate::{UcSession, checkpoint, host::Host, records::*};
use std::collections::BTreeMap;
use uc_protocol::PersistId;
use uc_rules::Body;

pub(crate) fn run_validated(
    host: &mut Host,
    log: &[UcCommand],
    ticks: u32,
    mut clock: impl FnMut(u64) -> u64,
    mut observe: impl FnMut(&Host, UcCorpusTick),
) -> Result<(), u32> {
    let mut commands = log.iter().peekable();
    for _ in 0..ticks {
        let tick = host.tick + 1;
        let now = clock(tick);
        while let Some(command) = commands.next_if(|command| command.header.target_tick == tick) {
            let admission = host.admit(*command, now);
            if admission.code != UC_ACCEPTED {
                return Err(UC_INVALID);
            }
        }
        host.step(now)?;
        let publication = host.latest();
        observe(
            host,
            UcCorpusTick {
                tick,
                state_hash: publication.header.state_hash,
                receipt_hash: receipt_hash(&publication.receipts),
                ..Default::default()
            },
        );
    }
    Ok(())
}

/// Run a toy offline session with the caller's absolute-tick clock. Expose the
/// canonical body fields, including fractional travel absent from the ABI view.
/// A restore boundary installs the checkpoint in a fresh offline session.
pub fn replay_log(
    log: &[UcCommand],
    ticks: u32,
    restore_after: Option<u32>,
    mut clock: impl FnMut(u64) -> u64,
    mut observe: impl FnMut(UcCorpusTick, &BTreeMap<PersistId, Body>, &[UcReceipt]),
) -> Result<(), u32> {
    let session = UcSession::new(UcConfig::toy())?;
    let mut host = session.shared.lock()?;
    validate(&host, log, ticks)?;
    let mut witness =
        |host: &Host, row| observe(row, host.executor.states(), &host.latest().receipts);
    let Some(split) = restore_after else {
        return run_validated(&mut host, log, ticks, clock, witness);
    };
    if split == 0 || split >= ticks {
        return Err(UC_INVALID);
    }
    let at = log.partition_point(|c| c.header.target_tick <= u64::from(split));
    run_validated(&mut host, &log[..at], split, &mut clock, &mut witness)?;
    let bytes = checkpoint::encode(&host);
    let fresh = UcSession::new(UcConfig::toy())?;
    let mut restored = fresh.shared.lock()?;
    *restored = checkpoint::decode(&restored, &bytes, host.latest().header.published_ns)?;
    run_validated(&mut restored, &log[at..], ticks - split, clock, witness)
}

pub(crate) fn validate(host: &Host, log: &[UcCommand], ticks: u32) -> Result<(), u32> {
    if !host.pending.is_empty() {
        return Err(UC_INVALID);
    }
    let end = host.tick.checked_add(u64::from(ticks)).ok_or(UC_INVALID)?;
    let mut high = host.high;
    let mut last = host.tick;
    let mut count = 0;
    for command in log {
        let tick = command.header.target_tick;
        if tick <= host.tick || tick > end || tick < last {
            return Err(UC_INVALID);
        }
        if tick != last {
            count = 0;
            last = tick;
        }
        if Host::admission_code(command, tick - 1, &high, count) != UC_ACCEPTED {
            return Err(UC_INVALID);
        }
        high[(command.header.entity - 1) as usize] =
            [command.header.source_seq, command.header.request_id];
        count += 1;
    }
    Ok(())
}
fn receipt_hash(receipts: &[UcReceipt]) -> [u8; 32] {
    let mut hash = blake3::Hasher::new();
    for r in receipts {
        hash.update(&r.entity.to_le_bytes());
        hash.update(&r.request_id.to_le_bytes());
        hash.update(&r.tick.to_le_bytes());
        hash.update(&r.code.to_le_bytes());
    }
    *hash.finalize().as_bytes()
}
