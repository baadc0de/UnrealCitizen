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
/// events, the watermark, the lanes and every registry part (pending commands travel in the checkpoint).
#[test]
fn restoring_at_every_boundary_matches_uninterrupted_play() {
    for mut case in cases() {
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
