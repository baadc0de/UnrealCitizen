//! Compare the unmodified C consumer's full-log entry point to the checked-in witnesses.
use super::*;
use ucsim::{UC_OK, UcCorpusTick, uc_create, uc_destroy, uc_run_corpus};

#[test]
fn a_bad_restore_suffix_is_rejected_before_observing_any_tick() {
    let case = cases()
        .into_iter()
        .find(|case| case.restore_after.is_some())
        .unwrap();
    let mut log: Vec<_> = case.commands.iter().map(Command::to_abi).collect();
    // A decreasing admit_after after the restore boundary.
    log.last_mut().unwrap().admit_after = 0;
    let mut observed = Vec::new();
    let result = ucsim::replay_log(&log, case.ticks, case.restore_after, |_| 0, |w| {
        observed.push(w.row.tick)
    });
    assert_eq!(result, Err(ucsim::UC_INVALID));
    assert!(observed.is_empty(), "published partial log {observed:?}");
}

#[test]
fn abi_corpus_returns_every_golden_digest() {
    let golden = expected();
    for case in cases() {
        let mut session = std::ptr::null_mut();
        let commands: Vec<_> = case.commands.iter().map(Command::to_abi).collect();
        let mut trace = vec![UcCorpusTick::default(); case.ticks as usize];
        // The handle has one owner, and both arrays live across the complete call. The ABI runs without restore,
        // so its rows equal the witnesses only because restoring never changes them.
        unsafe {
            let config = UcConfig {
                seed: ucsim::CORPUS_SEED,
                pack_digest: case.pack_digest().unwrap(),
                ..UcConfig::toy()
            };
            assert_eq!(uc_create(&config, &mut session), UC_OK);
            let status = uc_run_corpus(
                session,
                commands.as_ptr(),
                commands.len() as u32,
                case.ticks,
                trace.as_mut_ptr(),
                case.ticks,
            );
            assert_eq!(uc_destroy(session), UC_OK);
            assert_eq!(status, UC_OK);
        }
        let rows = &golden[&case.name];
        assert_eq!(rows.len(), trace.len());
        for (row, witness) in trace.iter().zip(rows) {
            assert_eq!(
                (row.tick, hex(row.state_hash), hex(row.receipt_hash), hex(row.admission_hash)),
                (
                    witness.tick,
                    witness.state_hash.clone(),
                    witness.receipt_hash.clone(),
                    witness.admission_hash.clone()
                ),
                "{} tick {}",
                case.name,
                row.tick
            );
        }
    }
}
