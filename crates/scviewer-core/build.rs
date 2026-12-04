//! Stamp cache identity with the vendored exporter revision and dirty state.
use sha2::{Digest, Sha256};
use std::{fs, path::Path, process::Command};

include!("build_identity.rs");

/// git, from `GIT` when set (a full path for a shell whose `PATH` lacks it), else by name.
fn git(vendor: &Path, args: &[&str]) -> Option<String> {
    let program = std::env::var_os("GIT").filter(|v| !v.is_empty()).unwrap_or_else(|| "git".into());
    let output = Command::new(program).arg("-C").arg(vendor).args(args).output().ok()?;
    output
        .status
        .success()
        .then(|| String::from_utf8_lossy(&output.stdout).trim().to_owned())
}
fn main() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let vendor = root
        .join("vendor/StarBreaker")
        .canonicalize()
        .expect("vendored StarBreaker");
    // Watch sources/untracked files for clean/dirty transitions as well as git's
    // actual metadata directory (the submodule's .git is usually a pointer file).
    println!("cargo:rerun-if-changed={}", vendor.display());
    println!("cargo:rerun-if-changed=build_identity.rs");
    if let Some(git_dir) = git(&vendor, &["rev-parse", "--absolute-git-dir"]) {
        for name in ["HEAD", "index", "packed-refs", "refs"] {
            let path = Path::new(&git_dir).join(name);
            if path.exists() {
                println!("cargo:rerun-if-changed={}", path.display());
            }
        }
    }
    // Not `PATH`: the Bash and PowerShell tools have different ones, and following it re-ran this script (and
    // rebuilt everything linked from scviewer-core) on every change of shell. Whether git is reachable no longer
    // changes the result either: see `choose_identity`.
    println!("cargo:rerun-if-env-changed=GIT");
    let report = git(&vendor, &["rev-parse", "HEAD"])
        .zip(git(&vendor, &["status", "--porcelain"]))
        .map(|(revision, status)| GitReport {
            revision,
            clean: status.is_empty(),
            // Compare canonical paths: on Windows `canonicalize` yields a verbatim `\\?\C:\...` path and git prints
            // `C:/...`, so a string comparison never matched there and every build fell back to the Cargo.lock hash
            // (exporter commits then did not invalidate cached packages).
            is_toplevel: git(&vendor, &["rev-parse", "--show-toplevel"])
                .and_then(|top| Path::new(&top).canonicalize().ok())
                .is_some_and(|top| top == vendor),
        });
    let (revision, dirty) = match choose_identity(vendor.join(".git").exists(), report.as_ref()) {
        Ok(Identity::Git { revision, dirty }) => (revision, dirty),
        Ok(Identity::Lock) => {
            let lock = fs::read(vendor.join("Cargo.lock")).expect("vendored Cargo.lock fallback");
            println!("cargo:warning=vendor/StarBreaker has no git metadata: the exporter identity is its Cargo.lock digest");
            (format!("lock-sha256-{:x}", Sha256::digest(lock)), false)
        }
        Err(why) => {
            // Loud, and never another identity: a silent fallback here turned every warm cache entry into a miss.
            eprintln!("error: {why}");
            std::process::exit(1);
        }
    };
    println!("cargo:rustc-env=SCVIEWER_EXPORTER_REVISION={revision}");
    println!("cargo:rustc-env=SCVIEWER_EXPORTER_DIRTY={dirty}");
    println!("cargo:rustc-env=SCVIEWER_EXPORTER_VERSION={revision}:dirty={dirty}");
}
