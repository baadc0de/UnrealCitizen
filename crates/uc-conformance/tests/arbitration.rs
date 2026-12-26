//! Every shared-registrar case checks its receipts and matches its reviewed witnesses.
#[test]
fn authority_gate_covers_the_contested_resources_retry_and_handoff() {
    let reports = uc_conformance::arbitration::verify().unwrap();
    let names: Vec<_> = reports.iter().map(|(name, _)| name.as_str()).collect();
    assert_eq!(
        names,
        [
            "race-seat",
            "race-pad",
            "race-garage",
            "dropped-ack",
            "stale-handoff"
        ]
    );
    assert!(reports.iter().all(|(_, ticks)| !ticks.is_empty()));
}

/// WP-F9 §9: the incarnation cases on the privately stepped strict fixture check their handles, codes and terminals
/// and match their reviewed witnesses; the arbitration corpus above is unchanged.
#[test]
fn incarnation_cases_run_on_the_strict_fixture() {
    let reports = uc_conformance::incarnation::verify().unwrap();
    let names: Vec<_> = reports.iter().map(|(name, _)| name.as_str()).collect();
    assert_eq!(
        names,
        [
            "incarnation-same-ship-two-attachments",
            "incarnation-retired-delayed",
            "incarnation-held-seat-retired",
            "incarnation-detach-with-seats-held"
        ]
    );
    assert!(reports.iter().all(|(_, ticks)| !ticks.is_empty()));
}
