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
