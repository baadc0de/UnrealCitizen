//! The exporter identity the build script stamps (`build.rs`, `build_identity.rs`): which kind is chosen for which
//! tree, and that the stamped revision is the vendored checkout's.
//!
//! The identity is part of every cache key, so the choice must not depend on whether git happened to be reachable
//! from the launching shell: a git checkout that cannot be read fails the build, it is never stamped with the
//! lock-file identity.
#![allow(dead_code)]

include!("../build_identity.rs");

fn report(clean: bool, is_toplevel: bool) -> GitReport {
    GitReport { revision: "47c6cd8e95f986efd8a93f4e1a54b42b7ef89d2a".to_owned(), clean, is_toplevel }
}

#[test]
fn a_git_checkout_is_stamped_with_its_revision_and_dirty_flag() {
    let revision = report(true, true).revision;
    assert_eq!(choose_identity(true, Some(&report(true, true))), Ok(Identity::Git { revision: revision.clone(), dirty: false }));
    assert_eq!(choose_identity(true, Some(&report(false, true))), Ok(Identity::Git { revision, dirty: true }));
}

#[test]
fn a_git_checkout_git_cannot_read_fails_instead_of_falling_back() {
    let unreachable = choose_identity(true, None).unwrap_err();
    assert!(unreachable.contains("git could not be run") && unreachable.contains("GIT"), "{unreachable}");
    let foreign = choose_identity(true, Some(&report(true, false))).unwrap_err();
    assert!(foreign.contains("top level"), "{foreign}");
}

#[test]
fn a_tree_without_git_metadata_keeps_the_lock_file_identity() {
    assert_eq!(choose_identity(false, None), Ok(Identity::Lock));
    // git answering for an enclosing repository is not the vendored tree's identity.
    assert_eq!(choose_identity(false, Some(&report(true, false))), Ok(Identity::Lock));
    assert_eq!(choose_identity(false, Some(&report(true, true))), Ok(Identity::Lock));
}

/// The key format: `<revision>:dirty=<false | digest of the dirty tree>:core=<digest of the scviewer-core sources that
/// shape cached bytes>` (PIPE-6, `src/exporter_identity.rs`), on top of the choice above: the revision is the vendored
/// checkout's `HEAD` (or the lock-file digest for a tree without metadata).
#[test]
fn the_stamped_identity_is_the_vendored_revision() {
    let revision = env!("SCVIEWER_EXPORTER_REVISION");
    let dirty = env!("SCVIEWER_EXPORTER_DIRTY");
    assert!(dirty == "true" || dirty == "false", "{dirty}");
    let version = env!("SCVIEWER_EXPORTER_VERSION");
    let rest = version.strip_prefix(&format!("{revision}:dirty=")).unwrap_or_else(|| panic!("{version} does not start with the revision"));
    let (tree, core) = rest.split_once(":core=").unwrap_or_else(|| panic!("{version} has no sources digest"));
    // A clean tree says so; a dirty one is named by its contents (or, when git could not list them, by `true`).
    assert_eq!(tree == "false", dirty == "false", "{version}");
    assert!(core.len() == 16 && core.bytes().all(|b| b.is_ascii_hexdigit()), "{version}");
    let vendor = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../vendor/StarBreaker");
    if !vendor.join(".git").exists() {
        assert!(revision.starts_with("lock-sha256-"), "{revision}");
        return;
    }
    assert!(revision.len() == 40 && revision.bytes().all(|b| b.is_ascii_hexdigit()), "a git revision: {revision}");
    // Where git is reachable (it need not be, for a test run), the stamp is the checkout's HEAD.
    let program = std::env::var_os("GIT").filter(|v| !v.is_empty()).unwrap_or_else(|| "git".into());
    if let Ok(out) = std::process::Command::new(program).arg("-C").arg(&vendor).args(["rev-parse", "HEAD"]).output() {
        if out.status.success() {
            assert_eq!(String::from_utf8_lossy(&out.stdout).trim(), revision);
        }
    }
}
