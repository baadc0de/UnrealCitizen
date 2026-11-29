//! Replay witnesses for the toy corpus, including the negative control.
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
fn perturbed_input_names_first_body_field_and_build() {
    let case = perturbed();
    let error = compare(&case.name, &expected()[&case.name], &replay(&case).unwrap()).unwrap_err();
    for detail in ["tick=2", "entity=2", "field=vx_mm_s", "build=", "flags="] {
        assert!(error.contains(detail), "{error}");
    }
}

#[test]
fn reports_receipt_only_and_truncated_traces() {
    let rows = &expected()["seat-restore"];
    let mut altered = rows.clone();
    altered[0].receipts[1].code = ucsim::UC_GRANTED;
    let error = compare("seat-restore", rows, &altered).unwrap_err();
    assert!(
        error.contains("tick=1 entity=1 field=receipts[1].code"),
        "{error}"
    );
    let error = compare("seat-restore", rows, &rows[..1]).unwrap_err();
    assert!(error.contains("tick=2"), "{error}");
}

#[test]
fn restoring_and_continuing_matches_uninterrupted_play() {
    let mut case = cases()
        .into_iter()
        .find(|case| case.restore_after.is_some())
        .unwrap();
    let restored = replay(&case).unwrap();
    case.restore_after = None;
    let uninterrupted = replay(&case).unwrap();
    compare(&case.name, &uninterrupted, &restored).unwrap();
}
