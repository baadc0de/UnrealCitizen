// The exporter identity choice, shared by build.rs and tests/build_identity.rs (both `include!` this file; it is
// not a module of the crate, so it carries no `//!` header).
//
// The identity is part of every cache key (SCVIEWER_EXPORTER_VERSION): choosing another kind of identity for the
// same tree turns every warm cache entry into a miss. It therefore never depends on whether a tool happened to be
// reachable: a git checkout whose revision cannot be read fails the build instead of quietly stamping the lock-file
// identity.

/// What git reported about the vendored tree, when it could be run at all.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct GitReport {
    /// `git rev-parse HEAD`.
    pub revision: String,
    /// `git status --porcelain` printed nothing.
    pub clean: bool,
    /// `git rev-parse --show-toplevel` is the vendored tree itself (not an enclosing repository).
    pub is_toplevel: bool,
}

/// The stamped identity.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Identity {
    /// The vendored checkout's revision and dirty flag.
    Git { revision: String, dirty: bool },
    /// No git metadata in the vendored tree (a source archive): the caller stamps `lock-sha256-<Cargo.lock>`.
    Lock,
}

/// `has_metadata`: the vendored tree has a `.git` entry (a directory, or a submodule's pointer file).
/// `git`: what git reported, `None` when it could not be run or failed.
pub fn choose_identity(has_metadata: bool, git: Option<&GitReport>) -> Result<Identity, String> {
    match (has_metadata, git) {
        (true, Some(g)) if g.is_toplevel => Ok(Identity::Git { revision: g.revision.clone(), dirty: !g.clean }),
        (true, Some(_)) => Err("vendor/StarBreaker has git metadata, but git reports another repository as its top level \
             (a broken submodule pointer?): run `git submodule update --init vendor/StarBreaker`"
            .to_owned()),
        (true, None) => Err("vendor/StarBreaker is a git checkout, but git could not be run on it: the exporter revision is part of \
             the cache identity and is not replaced by a fallback. Put git on PATH or set GIT to its executable \
             (Git for Windows: C:\\Program Files\\Git\\cmd\\git.exe)"
            .to_owned()),
        // A tree without metadata inside an enclosing repository reports that repository: not its own identity.
        (false, _) => Ok(Identity::Lock),
    }
}
