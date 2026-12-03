//! Fault-inject the C runner without an archive, compiler or nested Cargo build.
#[test]
// The runner it fault-injects (ctest/run.sh, driven by ctest/test_run.py) is the POSIX C smoke script of
// scripts/build_ffi.sh: it needs python3, a POSIX shell and ripgrep on PATH (a Linux host; on this Windows machine
// python3 is there through uv, rg is not).
#[cfg_attr(windows, ignore = "the C smoke runner is POSIX (scripts/build_ffi.sh: python3, sh, rg); run on Linux")]
fn shell_runner_propagates_failures_and_cleans_outputs() {
    let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let result = std::process::Command::new("python3")
        .args(["-I", "crates/scbridge-ffi/ctest/test_run.py"])
        .current_dir(root)
        .status()
        .expect("run shell fault injection");
    assert!(result.success());
}
