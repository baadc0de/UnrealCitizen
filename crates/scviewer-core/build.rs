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

// PIPE-6: the identity's form, the listed scviewer-core sources and the digests (shared with the crate's tests).
#[path = "src/exporter_identity.rs"]
mod exporter_identity;
/// PIPE-6: what a dirty vendored tree holds: its diff against `HEAD` and its untracked files (names and contents).
/// `None` when git cannot say, which fails the build (`main`): a dirty tree is never named by a bare `dirty=true`.
fn dirty_digest(vendor: &Path) -> Option<String> {
    let run = |args: &[&str]| {
        // The same git as `git()` above (`GIT`, else by name).
        let program = std::env::var_os("GIT").filter(|v| !v.is_empty()).unwrap_or_else(|| "git".into());
        let output = Command::new(program).arg("-C").arg(vendor).args(args).output().ok()?;
        output.status.success().then_some(output.stdout)
    };
    let diff = run(&["diff", "HEAD", "--binary", "--no-ext-diff", "--no-color"])?;
    let untracked = run(&["ls-files", "--others", "--exclude-standard", "-z"])?;
    let mut files: Vec<(String, Vec<u8>)> = untracked
        .split(|b| *b == 0)
        .filter(|name| !name.is_empty())
        .map(|name| {
            let name = String::from_utf8_lossy(name).into_owned();
            // A file that went away between the listing and the read counts by its name alone.
            let bytes = fs::read(vendor.join(&name)).unwrap_or_default();
            (name, bytes)
        })
        .collect();
    files.sort();
    let parts = std::iter::once(("git diff HEAD", diff.as_slice()))
        .chain(files.iter().map(|(name, bytes)| (name.as_str(), bytes.as_slice())));
    Some(exporter_identity::content_digest(parts))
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
    // PIPE-6: the identity follows the code. A dirty tree counts by its contents (each further edit is another
    // identity), and the scviewer-core sources that shape cached bytes count too (each is watched).
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-changed=src/exporter_identity.rs");
    for name in exporter_identity::CACHED_BYTES_SOURCES {
        println!("cargo:rerun-if-changed={name}");
    }
    let sources = exporter_identity::sources_digest(Path::new(env!("CARGO_MANIFEST_DIR")))
        .unwrap_or_else(|e| panic!("a source listed in CACHED_BYTES_SOURCES cannot be read: {e}"));
    // A dirty tree is named by its contents or not at all: a bare `dirty=true` would give every dirty state of this
    // revision one identity (cross-review round 3), so a failing git is as loud here as in `choose_identity`.
    let dirty_tree = dirty.then(|| {
        dirty_digest(&vendor).unwrap_or_else(|| {
            eprintln!("error: vendor/StarBreaker is dirty and git could not list its changes (diff or untracked files)");
            std::process::exit(1);
        })
    });
    let version = exporter_identity::identity(&revision, dirty_tree.as_deref(), &sources);
    println!("cargo:rustc-env=SCVIEWER_EXPORTER_VERSION={version}");
}
