//! Replay witnesses for the corpus, including the negative control.
use uc_conformance::{cases, compare, expected, perturbed, replay};

#[test]
fn every_trace_matches_the_reviewed_ticks() {
    let cases = cases();
    let golden = expected();
    assert_eq!(cases.len(), golden.len());
    for case in cases {
        let actual = replay(&case).unwrap();
        compare(&case.name, &golden[&case.name], &actual).unwrap();
    }
}

#[test]
fn perturbed_input_names_first_entity_field_and_build() {
    let case = perturbed();
    let error = compare(&case.name, &expected()[&case.name], &replay(&case).unwrap()).unwrap_err();
    for detail in ["case=thrust", "tick=2", "entity=2", "field=vel_mm_s", "build=", "flags="] {
        assert!(error.contains(detail), "{error}");
    }
}

#[test]
fn reports_receipt_only_and_truncated_traces() {
    let rows = &expected()["seat"];
    let at = rows.iter().position(|r| r.receipts.len() >= 2).unwrap();
    let mut altered = rows.clone();
    altered[at].receipts[1].code = ucsim::UC_GRANTED + 1;
    let error = compare("seat", rows, &altered).unwrap_err();
    assert!(error.contains(&format!("tick={}", rows[at].tick)), "{error}");
    assert!(error.contains("field=receipts[1].code"), "{error}");
    let error = compare("seat", rows, &rows[..1]).unwrap_err();
    assert!(error.contains("tick=2"), "{error}");
}

/// A restore at every boundary of every case continues exactly as uninterrupted play: entities, admissions, receipts,
/// events, the watermark, the lanes and every registry part (pending commands travel in the checkpoint). WP-F6's cases
/// (thousands of ticks) take §8.2's short form instead, in the test below: a full suffix from every boundary is
/// quadratic in their length.
#[test]
fn restoring_at_every_boundary_matches_uninterrupted_play() {
    for mut case in cases().into_iter().filter(|c| !uc_conformance::rebaseline::NEW_IN_F6.contains(&c.name.as_str())) {
        case.restore_after = None;
        let uninterrupted = replay(&case).unwrap();
        for boundary in 1..case.ticks {
            case.restore_after = Some(boundary);
            let restored = replay(&case).unwrap();
            compare(&format!("{} restored after {boundary}", case.name), &uninterrupted, &restored).unwrap();
        }
    }
}

#[test]
fn a_registry_difference_names_its_part() {
    let rows = &expected()["identity"];
    for (i, name) in uc_rules::encoding::PARTS.iter().enumerate() {
        let mut altered = rows.clone();
        altered[2].parts[i] = "0".repeat(64);
        let error = compare("identity", rows, &altered).unwrap_err();
        assert!(error.contains(&format!("tick=3 entity=all field=registry.{name}")), "{error}");
    }
    let mut altered = rows.clone();
    altered[2].watermark += 1;
    assert!(compare("identity", rows, &altered).unwrap_err().contains("field=watermark"));
    // Every field of an event's identity is compared.
    let at = rows.iter().position(|r| !r.events.is_empty()).unwrap();
    let edits: [fn(&mut uc_conformance::Event); 4] = [
        |e| e.tick += 1,
        |e| e.authority_epoch.0 += 1,
        |e| e.generation.0 += 1,
        |e| e.seq += 1,
    ];
    for edit in edits {
        let mut altered = rows.clone();
        edit(&mut altered[at].events[0]);
        assert!(compare("identity", rows, &altered).unwrap_err().contains("field=events[0]"));
    }
}

/// WP-F6 §8.2's short form of restore-equal, at every boundary of every quantum case, through the C ABI: one
/// uninterrupted run, one tick at a time; at each boundary `K` its checkpoint is restored into a fresh session (another
/// epoch), whose state hash equals the run's at `K` and whose next tick's row (state, receipts, admissions) equals the
/// run's at `K + 1`. Linear in the number of checkpoints.
#[test]
fn quantum_cases_restore_at_every_boundary_in_the_short_form() {
    use std::ptr;
    use ucsim::*;
    let checkpoint = |s: *mut UcSession| {
        let mut len = 0;
        assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
        let mut bytes = vec![0; len as usize];
        assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
        bytes
    };
    let state = |s: *mut UcSession| {
        let mut h = UcPublication::default();
        let probe = UcBuffers::empty();
        let rc = unsafe { uc_read(s, &UcCursor::default(), &probe, &mut h) };
        assert!(matches!(rc, UC_OK | UC_TOO_SMALL));
        (h.tick, h.state_hash)
    };
    let mut boundaries = 0;
    for case in cases().into_iter().filter(|c| uc_conformance::rebaseline::NEW_IN_F6.contains(&c.name.as_str())) {
        let commands: Vec<_> = case.commands.iter().map(uc_conformance::Command::to_abi).collect();
        let config = UcConfig { seed: CORPUS_SEED, pack_digest: case.pack_digest().unwrap(), ..UcConfig::toy() };
        let (mut a, mut b) = (ptr::null_mut(), ptr::null_mut());
        assert_eq!(unsafe { uc_create(&config, &mut a) }, UC_OK);
        let mut next = 0;
        let mut row = UcCorpusTick::default();
        for k in 0..u64::from(case.ticks) {
            let due: Vec<_> = commands[next..].iter().take_while(|c| c.admit_after == k).copied().collect();
            if k > 0 {
                // Restore the checkpoint at K into a fresh session: equal at K, then the next tick's row equal.
                let bytes = checkpoint(a);
                assert_eq!(unsafe { uc_create(&config, &mut b) }, UC_OK);
                assert_eq!(unsafe { uc_restore(b, bytes.as_ptr(), bytes.len() as u32) }, UC_OK, "{} at {k}", case.name);
                assert_eq!(state(b), state(a), "{} restore-equal at {k}", case.name);
                let mut other = UcCorpusTick::default();
                assert_eq!(unsafe { uc_run_corpus(b, due.as_ptr(), due.len() as u32, 1, &mut other, 1) }, UC_OK);
                assert_eq!(unsafe { uc_run_corpus(a, due.as_ptr(), due.len() as u32, 1, &mut row, 1) }, UC_OK);
                assert_eq!(other, row, "{} at {}", case.name, k + 1);
                unsafe { uc_destroy(b) };
                boundaries += 1;
            } else {
                assert_eq!(unsafe { uc_run_corpus(a, due.as_ptr(), due.len() as u32, 1, &mut row, 1) }, UC_OK);
            }
            next += due.len();
        }
        unsafe { uc_destroy(a) };
    }
    println!("short-form restore-equal at {boundaries} boundaries");
}

/// WP-F6 §8.1 and §12 "Refusal receipts across a checkpoint" (review r1, finding 5; r2, finding 6; r3, finding 13), for
/// every refusal the quantum corpus produces by execution: after each tick whose publication holds a `DENIED` or `STALE`
/// receipt, that tick's checkpoint is restored into a fresh session through the C ABI, a reader holding the writer's
/// cursor is told to resync, and each such lane's receipt recovered by `uc_lane_receipt` equals the one published (the
/// lane's last that tick). The tagged codes recovered are 1, 3–13, 15–19 and 21; the generic `DENIED` (an id never created) and
/// `STALE` (a stale pilot) carry result 0. Codes 14 and 20 need forged or extreme states, and code 2 is never a lane's last
/// receipt of its tick in the corpus: `ucsim`'s
/// `refusals_two_fourteen_and_twenty_recover_through_a_checkpoint`. That only `UC_QUANTUM` writes the tag is checked at
/// execution: every tagged receipt answers a `UC_QUANTUM`, every other kind's `DENIED` has result 0.
#[test]
fn quantum_refusal_receipts_recover_through_a_checkpoint() {
    use std::collections::{BTreeMap, BTreeSet};
    use std::ptr;
    use ucsim::*;
    unsafe fn read(s: *mut UcSession, since: &UcCursor) -> (u32, UcPublication, Vec<UcReceipt>) {
        let mut h = UcPublication::default();
        assert_eq!(unsafe { uc_read(s, since, &UcBuffers::empty(), &mut h) }, UC_TOO_SMALL);
        let mut frames = vec![UcFrame::default(); h.frame_count as usize];
        let mut entities = vec![UcEntityView::default(); h.entity_count as usize];
        let mut receipts = vec![UcReceipt::default(); h.receipt_count as usize];
        let mut events = vec![UcEvent::default(); h.event_count as usize];
        let mut tombstones = vec![UcTombstone::default(); h.tombstone_count as usize];
        let mut motions = vec![UcMotion::default(); h.motion_count as usize];
        let mut actuations = vec![UcActuation::default(); h.actuation_count as usize];
        let mut quantums = vec![UcQuantum::default(); h.quantum_count as usize];
        let mut b = UcBuffers::empty();
        (b.frames, b.frame_capacity) = (frames.as_mut_ptr(), frames.len() as u32);
        (b.entities, b.entity_capacity) = (entities.as_mut_ptr(), entities.len() as u32);
        (b.receipts, b.receipt_capacity) = (receipts.as_mut_ptr(), receipts.len() as u32);
        (b.events, b.event_capacity) = (events.as_mut_ptr(), events.len() as u32);
        (b.tombstones, b.tombstone_capacity) = (tombstones.as_mut_ptr(), tombstones.len() as u32);
        (b.motions, b.motion_capacity) = (motions.as_mut_ptr(), motions.len() as u32);
        (b.actuations, b.actuation_capacity) = (actuations.as_mut_ptr(), actuations.len() as u32);
        (b.quantums, b.quantum_capacity) = (quantums.as_mut_ptr(), quantums.len() as u32);
        let mut out = UcPublication::default();
        let rc = unsafe { uc_read(s, since, &b, &mut out) };
        receipts.truncate(out.receipt_count as usize);
        (rc, out, receipts)
    }
    let checkpoint = |s: *mut UcSession| {
        let mut len = 0;
        assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
        let mut bytes = vec![0; len as usize];
        assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
        bytes
    };
    let (mut tagged, mut generic, mut stale, mut recovered) = (BTreeSet::new(), 0, 0, 0);
    for case in cases().into_iter().filter(|c| uc_conformance::rebaseline::NEW_IN_F6.contains(&c.name.as_str())) {
        let commands: Vec<_> = case.commands.iter().map(uc_conformance::Command::to_abi).collect();
        let kinds: BTreeMap<(u64, u64), u32> =
            commands.iter().map(|c| ((c.command.header.entity, c.command.header.request_id), c.command.header.kind)).collect();
        let config = UcConfig { seed: CORPUS_SEED, pack_digest: case.pack_digest().unwrap(), ..UcConfig::toy() };
        let (mut a, mut b) = (ptr::null_mut(), ptr::null_mut());
        assert_eq!(unsafe { uc_create(&config, &mut a) }, UC_OK);
        let mut next = 0;
        for k in 0..u64::from(case.ticks) {
            let due: Vec<_> = commands[next..].iter().take_while(|c| c.admit_after == k).copied().collect();
            next += due.len();
            let mut row = UcCorpusTick::default();
            assert_eq!(unsafe { uc_run_corpus(a, due.as_ptr(), due.len() as u32, 1, &mut row, 1) }, UC_OK);
            let (rc, header, receipts) = unsafe { read(a, &UcCursor::default()) };
            assert_eq!(rc, UC_OK);
            // The lanes whose last receipt this tick is DENIED or STALE.
            let mut last: BTreeMap<u64, UcReceipt> = BTreeMap::new();
            for r in &receipts {
                let kind = kinds[&(r.lane, r.request_id)];
                if r.code == UC_DENIED && r.result >> 32 == 21 {
                    assert_eq!(kind, UC_QUANTUM, "{} tick {}: only UC_QUANTUM writes the tag", case.name, header.tick);
                } else if r.code == UC_DENIED {
                    assert_eq!(r.result, 0, "{} tick {}: an untagged DENIED has result 0", case.name, header.tick);
                }
                last.insert(r.lane, *r);
            }
            last.retain(|_, r| matches!(r.code, UC_DENIED | UC_STALE));
            if last.is_empty() {
                continue;
            }
            let bytes = checkpoint(a);
            assert_eq!(unsafe { uc_create(&config, &mut b) }, UC_OK);
            assert_eq!(unsafe { uc_restore(b, bytes.as_ptr(), bytes.len() as u32) }, UC_OK);
            let (rc, _, none) = unsafe { read(b, &header.cursor) };
            assert_eq!((rc, none.len()), (UC_RESYNC, 0), "{} tick {}: a reader of the writer's history resyncs", case.name, header.tick);
            for (lane, r) in last {
                let mut got = UcReceipt::default();
                assert_eq!(unsafe { uc_lane_receipt(b, lane, &mut got) }, UC_OK);
                assert_eq!(got, r, "{} tick {} lane {lane}", case.name, header.tick);
                recovered += 1;
                match (r.code, r.result) {
                    (UC_DENIED, 0) => generic += 1,
                    (UC_DENIED, x) => {
                        tagged.insert(x & 0xffff_ffff);
                    }
                    _ => {
                        assert_eq!(r.result, 0, "a STALE receipt carries no tag");
                        stale += 1;
                    }
                }
            }
            unsafe { uc_destroy(b) };
        }
        unsafe { uc_destroy(a) };
    }
    println!("recovered {recovered} receipts: tagged codes {tagged:?}, {generic} generic DENIED, {stale} STALE");
    // Code 2 is published (quantum-states, tick 321) but its lane's Target and Engage (3) follow it in that tick, so it is
    // never the lane's latest receipt here: ucsim recovers it, beside 14 and 20.
    let expected: BTreeSet<u64> = [1].into_iter().chain(3..=13).chain(15..=19).chain([21]).collect();
    assert_eq!(tagged, expected, "every code the corpus produces");
    assert!(generic > 0 && stale > 0);
}
