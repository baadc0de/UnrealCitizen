//! Exercise the same pass/fail exit codes consumed by the platform gate.
use std::process::Command;

#[test]
fn negative_control_exits_unsuccessfully_with_a_localized_difference() {
    let output = Command::new(env!("CARGO_BIN_EXE_uc-bot"))
        .arg("--perturbed")
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(1));
    let message = String::from_utf8(output.stderr).unwrap();
    assert!(
        message.contains("case=thrust tick=2 entity=2 field=vx_mm_s"),
        "{message}"
    );
}
