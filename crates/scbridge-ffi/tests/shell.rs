//! Fault-inject the C runner without an archive, compiler or nested Cargo build.
//!
//! The runner is a Bash script driven by Python. Both are launched by full path when `scripts/test.ps1` resolved
//! them (`SCBRIDGE_CTEST_PYTHON`, and for the Python side `SCBRIDGE_CTEST_BASH` and `SCBRIDGE_CTEST_PATH`): by name,
//! Windows finds a Store stub for `python3` and the WSL launcher for `bash` from some shells (AGENTS.md "Building").
#[test]
fn shell_runner_propagates_failures_and_cleans_outputs() {
    let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let python = std::env::var_os("SCBRIDGE_CTEST_PYTHON").filter(|v| !v.is_empty()).unwrap_or_else(|| "python3".into());
    let result = std::process::Command::new(&python)
        .args(["-I", "crates/scbridge-ffi/ctest/test_run.py"])
        .current_dir(root)
        .status()
        .unwrap_or_else(|e| panic!("run shell fault injection with {python:?}: {e} (scripts/test.ps1 resolves the tools)"));
    assert!(result.success(), "{python:?} crates/scbridge-ffi/ctest/test_run.py failed (run through scripts/test.ps1, which resolves python3, bash and rg)");
}
