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

/// The caller's MXCSR for one test: set on creation, the previous value restored on drop, on panic too.
#[cfg(target_arch = "x86_64")]
struct CallerMode(u32);
#[cfg(target_arch = "x86_64")]
impl CallerMode {
    fn set(value: u32) -> Self {
        let previous = ucsim::fpmode::current();
        unsafe { ucsim::fpmode::set(value) };
        Self(previous)
    }
}
#[cfg(target_arch = "x86_64")]
impl Drop for CallerMode {
    fn drop(&mut self) {
        unsafe { ucsim::fpmode::set(self.0) };
    }
}

/// One corpus case through the C ABI under a caller holding `mode` (`docs/04-persistent-universe.md` §3): create, the
/// log up to its restore boundary (or its middle) with `uc_run_corpus`, `uc_checkpoint`, a fresh session `uc_restore`d
/// from it, the rest of the log, then 30 plain `uc_step`s. After every call the caller's MXCSR is exactly `mode`.
/// Returns the corpus rows and the final (tick, state hash).
#[cfg(target_arch = "x86_64")]
fn corpus_under(case: &Case, mode: u32) -> (Vec<UcCorpusTick>, (u64, [u8; 32])) {
    use ucsim::{UcBuffers, UcCursor, UcPublication, UcSession, uc_checkpoint, uc_read, uc_restore, uc_step};
    let call = |what: &str, f: &mut dyn FnMut() -> u32| {
        let outer = CallerMode::set(mode);
        let rc = f();
        let after = ucsim::fpmode::current();
        drop(outer);
        assert_eq!(after, mode, "{} {what}: the caller's MXCSR afterwards", case.name);
        rc
    };
    let config = UcConfig { seed: ucsim::CORPUS_SEED, pack_digest: case.pack_digest().unwrap(), ..UcConfig::toy() };
    let split = case.restore_after.unwrap_or(case.ticks / 2);
    let log: Vec<_> = case.commands.iter().map(Command::to_abi).collect();
    let (head, tail): (Vec<_>, Vec<_>) = log.into_iter().partition(|c| c.admit_after < u64::from(split));
    let mut rows = vec![UcCorpusTick::default(); case.ticks as usize];
    let (mut s, mut t): (*mut UcSession, *mut UcSession) = (std::ptr::null_mut(), std::ptr::null_mut());
    let run = |session: *mut UcSession, commands: &[UcCorpusCommand], out: &mut [UcCorpusTick]| {
        let n = out.len() as u32;
        call("uc_run_corpus", &mut || unsafe {
            uc_run_corpus(session, commands.as_ptr(), commands.len() as u32, n, out.as_mut_ptr(), n)
        })
    };
    unsafe {
        assert_eq!(call("uc_create", &mut || uc_create(&config, &mut s)), UC_OK);
        let (first, rest) = rows.split_at_mut(split as usize);
        assert_eq!(run(s, &head, first), UC_OK, "{}", case.name);
        let mut len = 0;
        assert_eq!(call("uc_checkpoint", &mut || uc_checkpoint(s, std::ptr::null_mut(), 0, &mut len)), ucsim::UC_TOO_SMALL);
        let mut bytes = vec![0u8; len as usize];
        assert_eq!(call("uc_checkpoint", &mut || uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len)), UC_OK);
        assert_eq!(call("uc_create", &mut || uc_create(&config, &mut t)), UC_OK);
        assert_eq!(call("uc_restore", &mut || uc_restore(t, bytes.as_ptr(), len)), UC_OK, "{}", case.name);
        assert_eq!(run(t, &tail, rest), UC_OK, "{}", case.name);
        assert_eq!(call("uc_step", &mut || uc_step(t, 30)), UC_OK, "{}", case.name);
        let mut h = UcPublication::default();
        let rc = call("uc_read", &mut || uc_read(t, &UcCursor::default(), &UcBuffers::empty(), &mut h));
        assert!(rc == UC_OK || rc == ucsim::UC_TOO_SMALL, "{} uc_read {rc}", case.name);
        for x in [s, t] {
            assert_eq!(call("uc_destroy", &mut || uc_destroy(x)), UC_OK);
        }
        (rows, (h.tick, h.state_hash))
    }
}

/// Every corpus case (the toy's, the world toy's environment and aerodynamics cases, the route's quantum legs) through
/// create, `uc_run_corpus`, `uc_checkpoint`, `uc_restore` and `uc_step` by a caller holding FTZ and DAZ, and round
/// toward zero too: the caller's MXCSR is unchanged by every call, the rows equal the checked-in witnesses, and the final
/// state equals the default mode's.
#[cfg(target_arch = "x86_64")]
#[test]
fn a_hostile_callers_fp_mode_changes_no_corpus_witness() {
    use ucsim::fpmode::FpModeGuard;
    let ftz_daz = FpModeGuard::CANONICAL | FpModeGuard::FTZ | FpModeGuard::DAZ;
    let golden = expected();
    for case in cases() {
        let (rows, reference) = corpus_under(&case, FpModeGuard::CANONICAL);
        let digest = |rows: &[UcCorpusTick]| -> Vec<_> {
            rows.iter().map(|r| (r.tick, hex(r.state_hash), hex(r.receipt_hash), hex(r.admission_hash))).collect()
        };
        let witnesses: Vec<_> = golden[&case.name]
            .iter()
            .map(|w| (w.tick, w.state_hash.clone(), w.receipt_hash.clone(), w.admission_hash.clone()))
            .collect();
        assert_eq!(digest(&rows), witnesses, "{} in the default mode", case.name);
        for mode in [ftz_daz, ftz_daz | FpModeGuard::ROUND_TOWARD_ZERO] {
            let (rows, last) = corpus_under(&case, mode);
            assert_eq!(digest(&rows), witnesses, "{} under {mode:#x}", case.name);
            assert_eq!(last, reference, "{} after 30 steps under {mode:#x}", case.name);
        }
    }
}
