//! The exporter identity every cache key carries (PIPE-6): the vendored exporter's revision, the contents of its
//! tree when it is dirty, and the scviewer-core sources that shape cached bytes.
//!
//! Shared by `build.rs` (`include!`, which computes the identity) and the crate's tests; std and `sha2` only.

/// The scviewer-core sources whose code decides the bytes of a cached object (packages, player kits and clips, clip
/// catalogues, the browser index), relative to the crate root. An edit to one of them changes every cache key, so the
/// next prep is cold: keep the list to exactly these. The rest of the crate (the pack writer: `sim_pack`,
/// `interior_data`, `world_pack`, ...) runs after the cache and is not listed, so rebuilding the writer keeps the cache.
/// `CACHE_FORMAT_VERSION` remains for what this list cannot see (a consumer-visible format change, the index file
/// name, a helper outside the list such as `datacore.rs`).
pub const CACHED_BYTES_SOURCES: &[&str] = &[
    "src/package_export.rs",
    "src/package.rs",
    "src/thrusters.rs",
    "src/engine_textures.rs",
    "src/options.rs",
    "src/player.rs",
    "src/catalogue.rs",
    "src/index.rs",
];

/// `<revision>:dirty=<false | digest of the dirty tree>:core=<digest of the listed sources>`.
pub fn identity(revision: &str, dirty: Option<&str>, sources: &str) -> String {
    format!("{revision}:dirty={}:core={sources}", dirty.unwrap_or("false"))
}

/// A short digest of named contents, in the order given. Line endings are normalised, so a CRLF checkout of the same
/// commit has the same identity as an LF one.
pub fn content_digest<'a>(parts: impl IntoIterator<Item = (&'a str, &'a [u8])>) -> String {
    use sha2::Digest as _;
    let mut hasher = sha2::Sha256::new();
    for (name, bytes) in parts {
        let bytes: Vec<u8> = bytes.iter().copied().filter(|b| *b != b'\r').collect();
        hasher.update((name.len() as u64).to_le_bytes());
        hasher.update(name.as_bytes());
        hasher.update((bytes.len() as u64).to_le_bytes());
        hasher.update(&bytes);
    }
    format!("{:x}", hasher.finalize())[..16].to_owned()
}

/// [`content_digest`] of [`CACHED_BYTES_SOURCES`] under `crate_root`; `Err` names a listed file that cannot be read.
pub fn sources_digest(crate_root: &std::path::Path) -> Result<String, String> {
    let mut contents = Vec::new();
    for name in CACHED_BYTES_SOURCES {
        let bytes = std::fs::read(crate_root.join(name)).map_err(|e| format!("{name}: {e}"))?;
        contents.push((*name, bytes));
    }
    Ok(content_digest(contents.iter().map(|(name, bytes)| (*name, bytes.as_slice()))))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_clean_tree_is_its_revision_and_the_sources() {
        assert_eq!(identity("abc", None, "0123"), "abc:dirty=false:core=0123");
    }
    #[test]
    fn every_edit_of_a_dirty_tree_is_another_identity() {
        let a = content_digest([("diff", b"+one\n".as_slice())]);
        let b = content_digest([("diff", b"+two\n".as_slice())]);
        assert_ne!(a, b);
        assert_ne!(identity("abc", Some(&a), "0"), identity("abc", Some(&b), "0"));
        assert_ne!(identity("abc", Some(&a), "0"), identity("abc", None, "0"));
        // An untracked file's name and its contents both count, and are not confused with one another.
        assert_ne!(content_digest([("a", b"bc".as_slice())]), content_digest([("ab", b"c".as_slice())]));
    }
    #[test]
    fn the_sources_change_the_identity() {
        assert_ne!(identity("abc", None, "0"), identity("abc", None, "1"));
    }
    #[test]
    fn line_endings_do_not_change_a_digest() {
        assert_eq!(content_digest([("f", b"a\r\nb\r\n".as_slice())]), content_digest([("f", b"a\nb\n".as_slice())]));
    }
    /// A renamed or removed source fails here (and in `build.rs`) instead of silently leaving the identity.
    #[test]
    fn the_listed_sources_exist_and_are_the_built_identity() {
        let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
        for name in CACHED_BYTES_SOURCES {
            assert!(root.join(name).is_file(), "{name} is listed in CACHED_BYTES_SOURCES and is not a file");
        }
        // The build script watches each of them: the identity compiled in is the one of the sources as they are.
        let digest = sources_digest(root).unwrap();
        assert!(
            crate::EXPORTER_VERSION.ends_with(&format!(":core={digest}")),
            "EXPORTER_VERSION {} does not carry the sources' digest {digest}",
            crate::EXPORTER_VERSION
        );
        let dirty = crate::EXPORTER_DIRTY == "true";
        assert_eq!(crate::EXPORTER_VERSION.contains(":dirty=false:"), !dirty);
        assert!(crate::EXPORTER_VERSION.starts_with(crate::EXPORTER_REVISION));
    }
}
