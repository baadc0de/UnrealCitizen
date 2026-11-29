//! Preflight a complete offline input log before advancing the shared tick path.
use crate::{host::Host, records::*};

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
pub(crate) fn receipt_hash(receipts: &[UcReceipt]) -> [u8; 32] {
    let mut hash = blake3::Hasher::new();
    for r in receipts {
        hash.update(&r.entity.to_le_bytes());
        hash.update(&r.request_id.to_le_bytes());
        hash.update(&r.tick.to_le_bytes());
        hash.update(&r.code.to_le_bytes());
    }
    *hash.finalize().as_bytes()
}
