//! The exporter identity every cache key carries (PIPE-6): the vendored exporter's revision, the contents of its
//! tree when it is dirty, and the scviewer-core sources that shape cached bytes.
//!
//! Shared by `build.rs` (`include!`, which computes the identity) and the crate's tests; std and `sha2` only.

/// The scviewer-core sources whose code decides the bytes of a cached object (packages, player kits and clips, clip
/// catalogues, the browser index), relative to the crate root. An edit to one of them changes every cache key, so the
/// next prep is cold: keep the list to exactly these. The rest of the crate (the pack writer: `sim_pack`,
/// `interior_data`, `world_pack`, ...) runs after the cache and is not listed, so rebuilding the writer keeps the cache.
/// The helpers these call count too: `datacore.rs` resolves the records whose JSON `thrusters.rs` writes into a
/// package's `scene.json` (cross-review round 2). The test
/// `the_session_methods_the_listed_sources_call_are_listed_or_plumbing` holds the list closed over the `Session`
/// methods and crate modules the listed sources use. `CACHE_FORMAT_VERSION` remains for what this list cannot see (a
/// consumer-visible format change, a helper reached some other way).
pub const CACHED_BYTES_SOURCES: &[&str] = &[
    "src/package_export.rs",
    "src/package.rs",
    "src/thrusters.rs",
    "src/datacore.rs",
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
    /// Every listed source counts: an edit to any of them, `datacore.rs` included, is another digest.
    #[test]
    fn an_edit_to_any_listed_source_changes_the_digest() {
        assert!(CACHED_BYTES_SOURCES.contains(&"src/datacore.rs"));
        let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
        let copy = tempfile::tempdir().unwrap();
        for name in CACHED_BYTES_SOURCES {
            std::fs::create_dir_all(copy.path().join(name).parent().unwrap()).unwrap();
            std::fs::copy(root.join(name), copy.path().join(name)).unwrap();
        }
        let base = sources_digest(copy.path()).unwrap();
        assert_eq!(base, sources_digest(root).unwrap());
        for name in CACHED_BYTES_SOURCES {
            let path = copy.path().join(name);
            let original = std::fs::read(&path).unwrap();
            std::fs::write(&path, [original.as_slice(), b"// edited
"].concat()).unwrap();
            assert_ne!(sources_digest(copy.path()).unwrap(), base, "an edit to {name} keeps the identity");
            std::fs::write(&path, &original).unwrap();
        }
        assert_eq!(sources_digest(copy.path()).unwrap(), base);
    }
    /// The list is closed over what the listed sources call into: every `Session` method they call and every crate
    /// module they name is defined in a listed source or in the crate's plumbing, whose code chooses, reports or
    /// stores and decides no cached byte (`lib.rs`: name resolution, the archive, counters and events;
    /// `cancellation.rs`: checkpoints; `cache.rs`: keys and storage, whose changes change keys or formats by
    /// themselves). A new helper outside both fails here until it is listed or shown to be plumbing.
    #[test]
    fn the_session_methods_the_listed_sources_call_are_listed_or_plumbing() {
        const PLUMBING: &[&str] = &["src/lib.rs", "src/cancellation.rs", "src/cache.rs"];
        let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
        let covered = |file: &str| CACHED_BYTES_SOURCES.contains(&file) || PLUMBING.contains(&file);
        // Every `Session` method, by the files that define one of that name (an `impl Session` block's methods).
        let mut methods = std::collections::BTreeMap::<String, std::collections::BTreeSet<String>>::new();
        let mut modules = Vec::new();
        for entry in std::fs::read_dir(root.join("src")).unwrap() {
            let entry = entry.unwrap();
            let name = entry.file_name().to_string_lossy().into_owned();
            let Some(module) = name.strip_suffix(".rs") else { continue };
            if !entry.file_type().unwrap().is_file() || module == "tests" || module.ends_with("_tests") {
                continue;
            }
            let file = format!("src/{name}");
            modules.push((module.to_owned(), file.clone()));
            let text = std::fs::read_to_string(entry.path()).unwrap();
            let mut in_session = false;
            for line in text.lines() {
                if line.starts_with("impl Session") || line.starts_with("impl crate::Session") {
                    in_session = true;
                } else if line == "}" {
                    in_session = false;
                } else if in_session {
                    let rest = ["    pub fn ", "    pub(crate) fn ", "    fn "].iter().find_map(|p| line.strip_prefix(p));
                    if let Some(rest) = rest {
                        let method: String = rest.chars().take_while(|c| c.is_alphanumeric() || *c == '_').collect();
                        methods.entry(method).or_default().insert(file.clone());
                    }
                }
            }
        }
        assert!(methods.contains_key("datacore_record") && methods.contains_key("resolve_name"), "the scan found no methods");
        let mut outside = Vec::new();
        for listed in CACHED_BYTES_SOURCES {
            let text = std::fs::read_to_string(root.join(listed)).unwrap();
            for (method, files) in &methods {
                if !files.iter().any(|f| covered(f)) && text.contains(&format!(".{method}(")) {
                    outside.push(format!("{listed} calls Session::{method} ({files:?})"));
                }
            }
            for (module, file) in &modules {
                let named = [format!("crate::{module}::"), format!(" {module}::"), format!("{{{module}::"), format!(", {module}::")];
                if !covered(file) && named.iter().any(|n| text.contains(n.as_str())) {
                    outside.push(format!("{listed} names the module {module} ({file})"));
                }
            }
        }
        assert!(outside.is_empty(), "list these in CACHED_BYTES_SOURCES, or show they decide no cached byte: {outside:#?}");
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
