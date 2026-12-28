//! Live CLI witness for pack output when the only pilot seat has no usable route.
use scviewer_core::sim_pack::uc_pack::{Body, Bundle, PoseKind};
use std::process::Command;

#[test]
#[ignore = "exports a ship from the installed LIVE archive"]
fn hornet_pack_names_its_omitted_pilot_seat() {
    let dir = tempfile::tempdir().unwrap();
    let pack_path = dir.path().join("out/hornet.ucpack");
    let run = Command::new(env!("CARGO_BIN_EXE_scviewer"))
        .current_dir(dir.path())
        .args(["sim-pack", "ANVL_Hornet_F7C"])
        .arg(&pack_path)
        .arg("--no-cache")
        .output()
        .unwrap();
    assert!(run.status.success(), "{}", String::from_utf8_lossy(&run.stderr));

    let (bundle, digest) = Bundle::decode(&std::fs::read(&pack_path).unwrap()).unwrap();
    let vehicle = bundle.sections.iter().find_map(|section| match &section.body {
        Body::Vehicle(vehicle) => Some(vehicle),
        _ => None,
    }).expect("vehicle section");
    assert!(vehicle.poses.iter().all(|pose| pose.kind != PoseKind::Seat));

    let stdout = String::from_utf8(run.stdout).unwrap();
    assert!(
        stdout.lines().any(|line| line.starts_with("seat child/")
            && line.ends_with(": omitted (no Idle action with a positive speed)")),
        "{stdout}"
    );
    assert!(
        stdout.lines().any(|line| line == "ANVL_Hornet_F7C: no usable seats in simulation pack"),
        "{stdout}"
    );
    let last = stdout.lines().last().unwrap();
    assert!(last.contains(&format!(" bytes {digest} sections=5 archive=")), "{last}");
}
