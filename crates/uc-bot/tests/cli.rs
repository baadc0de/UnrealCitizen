//! Exercise the same pass/fail exit codes consumed by the platform gate.
use std::process::Command;

#[test]
fn default_run_includes_shared_registrar_traces() {
    let run = Command::new(env!("CARGO_BIN_EXE_uc-bot")).output().unwrap();
    assert!(
        run.status.success(),
        "{}",
        String::from_utf8_lossy(&run.stderr)
    );
    let report = String::from_utf8(run.stdout).unwrap();
    // WP-F5 §2.6: the published spin orientation, which turns between consecutive ticks.
    let spin = report
        .lines()
        .find(|l| l.starts_with("published frame=3 "))
        .expect("a published spin line");
    let words: Vec<&str> = spin.split(' ').skip(3).collect();
    assert!(
        words.len() == 4 && words.windows(2).all(|w| w[0][6..] != w[1][6..]),
        "{spin}"
    );
    for name in [
        "race-seat",
        "race-pad",
        "race-garage",
        "dropped-ack",
        "stale-handoff",
    ] {
        assert!(
            report
                .lines()
                .any(|line| line.starts_with(&format!("{name} 1 "))),
            "{name}"
        );
    }
}

#[test]
fn negative_control_exits_unsuccessfully_with_a_localized_difference() {
    let output = Command::new(env!("CARGO_BIN_EXE_uc-bot"))
        .arg("--perturbed")
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(1));
    let message = String::from_utf8(output.stderr).unwrap();
    assert!(
        message.contains("case=thrust tick=2 entity=2 field=vel_mm_s"),
        "{message}"
    );
}
