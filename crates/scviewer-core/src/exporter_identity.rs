//! The exporter identity every cache key carries (PIPE-6): the vendored exporter's revision, the contents of its
//! tree when it is dirty, and the scviewer-core sources that shape cached bytes.
//!
//! Shared by `build.rs` (`include!`, which computes the identity) and the crate's tests; std and `sha2` only.

/// The scviewer-core sources whose code decides the bytes of a cached object (packages, player kits and clips, clip
/// catalogues, the browser index), relative to the crate root. An edit to one of them changes every cache key, so the
/// next prep is cold: keep the list to exactly these. The rest of the crate (the pack writer: `sim_pack`,
/// `interior_data`, `world_pack`, ...) runs after the cache and is not listed, so rebuilding the writer keeps the cache.
/// The helpers these call count too: `datacore.rs` resolves the records whose JSON `thrusters.rs` writes into a
/// package's `scene.json` (cross-review round 2), and so do the files they embed: `engine_textures.rs` reads the
/// render fixture `StarEngineRender.json` (`include_str!`) for the engine textures it adds to a package (round 3).
/// Paths are relative to the crate root. The test `the_session_methods_the_listed_sources_call_are_listed_or_plumbing`
/// holds the list closed over the `Session` methods, crate modules and embedded files the listed sources use.
/// `CACHE_FORMAT_VERSION` remains for what this list cannot see (a consumer-visible format change, a helper reached
/// some other way).
pub const CACHED_BYTES_SOURCES: &[&str] = &[
    "src/package_export.rs",
    "src/package.rs",
    "src/thrusters.rs",
    "src/datacore.rs",
    "src/engine_textures.rs",
    "../../plugins/SCBridge/Resources/StarEngineRender.json",
    "src/options.rs",
    "src/player.rs",
    "src/catalogue.rs",
    "src/index.rs",
];

/// The folders whose code makes a biome patch (`Session::export_biome_patch_mem`): whole crates, because the kit reaches
/// the player's record and the pack writer's geometry. The viewer keeps the patch under `crate::biome_patch_version`, and
/// an edit that did not matter costs one more export of it; packages do not depend on these.
pub const BIOME_PATCH_FOLDERS: &[&str] = &["src", "../uc-pack/src", "../uc-valley/src", "../uc-planet/src/erode"];

/// Every file below [`BIOME_PATCH_FOLDERS`], sorted, relative to the crate root.
pub fn biome_patch_sources(crate_root: &std::path::Path) -> Result<Vec<String>, String> {
    let mut folders: Vec<String> = BIOME_PATCH_FOLDERS.iter().map(|name| (*name).to_owned()).collect();
    let mut files = Vec::new();
    files.push("../uc-planet/src/erode.rs".to_owned());
    while let Some(folder) = folders.pop() {
        for entry in std::fs::read_dir(crate_root.join(&folder)).map_err(|e| format!("{folder}: {e}"))? {
            let entry = entry.map_err(|e| format!("{folder}: {e}"))?;
            let name = format!("{folder}/{}", entry.file_name().to_string_lossy());
            let kind = entry.file_type().map_err(|e| format!("{name}: {e}"))?;
            if kind.is_dir() { folders.push(name) } else { files.push(name) }
        }
    }
    files.sort();
    Ok(files)
}

/// `<revision>:dirty=<false | digest of the dirty tree>:core=<digest of the listed sources>`.
pub fn identity(revision: &str, dirty: Option<&str>, sources: &str) -> String {
    format!("{revision}:dirty={}:core={sources}", dirty.unwrap_or("false"))
}

/// A short digest of named contents, in the order given, byte for byte (round 3: a dirty tree's binary files differ by
/// any byte, a carriage return included).
pub fn content_digest<'a>(parts: impl IntoIterator<Item = (&'a str, &'a [u8])>) -> String {
    use sha2::Digest as _;
    let mut hasher = sha2::Sha256::new();
    for (name, bytes) in parts {
        hasher.update((name.len() as u64).to_le_bytes());
        hasher.update(name.as_bytes());
        hasher.update((bytes.len() as u64).to_le_bytes());
        hasher.update(bytes);
    }
    format!("{:x}", hasher.finalize())[..16].to_owned()
}

/// A listed source as it counts: a text file (`.rs`, `.json`) with its CRLF line endings as LF, so that a CRLF checkout
/// of a commit has the LF checkout's identity; any other file byte for byte.
pub fn normalised(name: &str, bytes: Vec<u8>) -> Vec<u8> {
    if !(name.ends_with(".rs") || name.ends_with(".json")) {
        return bytes;
    }
    let mut out = Vec::with_capacity(bytes.len());
    for (i, b) in bytes.iter().enumerate() {
        if !(*b == b'\r' && bytes.get(i + 1) == Some(&b'\n')) {
            out.push(*b);
        }
    }
    out
}

/// [`content_digest`] of [`CACHED_BYTES_SOURCES`] under `crate_root`, each [`normalised`]; `Err` names a listed file
/// that cannot be read.
pub fn sources_digest(crate_root: &std::path::Path) -> Result<String, String> {
    sources_digest_of(crate_root, CACHED_BYTES_SOURCES)
}

/// [`sources_digest`] of any list: each file read as bytes (an embedded asset need not be text).
pub fn sources_digest_of(crate_root: &std::path::Path, list: &[&str]) -> Result<String, String> {
    let mut contents = Vec::new();
    for name in list {
        let bytes = std::fs::read(crate_root.join(name)).map_err(|e| format!("{name}: {e}"))?;
        contents.push((*name, normalised(name, bytes)));
    }
    Ok(content_digest(contents.iter().map(|(name, bytes)| (*name, bytes.as_slice()))))
}

/// A dirty tree's untracked files as they count: each listed name (NUL-separated, as `git ls-files -z` prints them)
/// with its bytes, sorted. `Err` names a file that cannot be read (round 4: never hashed as empty, so the build fails
/// rather than give a file the identity of an empty one).
pub fn untracked_contents(root: &std::path::Path, listing: &[u8]) -> Result<Vec<(String, Vec<u8>)>, String> {
    let mut files = Vec::new();
    for name in listing.split(|b| *b == 0).filter(|name| !name.is_empty()) {
        let name = String::from_utf8_lossy(name).into_owned();
        let path = root.join(&name);
        let bytes = std::fs::read(&path).map_err(|e| format!("{}: {e}", path.display()))?;
        files.push((name, bytes));
    }
    files.sort();
    Ok(files)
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
    fn line_endings_of_a_text_source_do_not_count_and_every_other_byte_does() {
        assert_eq!(normalised("src/a.rs", b"a\r\nb\r\n".to_vec()), b"a\nb\n");
        assert_eq!(normalised("x.json", b"{}\r\n".to_vec()), b"{}\n");
        // A lone carriage return is content, and a binary file is hashed as it is (round 3).
        assert_eq!(normalised("src/a.rs", b"a\rb".to_vec()), b"a\rb");
        assert_eq!(normalised("asset.bin", b"a\r\nb".to_vec()), b"a\r\nb");
        assert_ne!(content_digest([("f", b"a\r\nb".as_slice())]), content_digest([("f", b"a\nb".as_slice())]));
    }
    /// Every listed source counts: an edit to any of them, `datacore.rs` and the render fixture included, is another
    /// digest. The fixture's edit is one value of a field the engine textures read (round 3).
    #[test]
    fn an_edit_to_any_listed_source_changes_the_digest() {
        const FIXTURE: &str = "../../plugins/SCBridge/Resources/StarEngineRender.json";
        assert!(CACHED_BYTES_SOURCES.contains(&"src/datacore.rs") && CACHED_BYTES_SOURCES.contains(&FIXTURE));
        let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
        let read = || -> Vec<(&str, Vec<u8>)> {
            CACHED_BYTES_SOURCES.iter().map(|name| (*name, normalised(name, std::fs::read(root.join(name)).unwrap()))).collect()
        };
        let digest = |contents: &[(&str, Vec<u8>)]| content_digest(contents.iter().map(|(n, b)| (*n, b.as_slice())));
        let base = digest(&read());
        assert_eq!(base, sources_digest(root).unwrap());
        for name in CACHED_BYTES_SOURCES {
            let mut contents = read();
            let edited = contents.iter_mut().find(|(n, _)| n == name).unwrap();
            if *name == FIXTURE {
                // Only the WearDirtFrostDetailMap texture path, as a regenerated fixture would change it.
                let text = String::from_utf8(edited.1.clone()).unwrap();
                let at = text.find("WearDirtFrostDetailMap").expect("the fixture names the texture");
                let value = at + text[at..].find(".dds").expect("a texture path after it");
                edited.1 = format!("{}x{}", &text[..value], &text[value..]).into_bytes();
            } else {
                edited.1.extend_from_slice(b"// edited\n");
            }
            assert_ne!(digest(&contents), base, "an edit to {name} keeps the identity");
        }
    }
    /// The paths `include_str!` and `include_bytes!` invocations in Rust source embed, read as tokens: whitespace and
    /// line breaks anywhere between the name, `!`, the delimiter and the literal, any of `(`, `[`, `{`, and plain or
    /// raw string literals (round 4).
    fn embedded_paths(source: &str) -> Vec<String> {
        let bytes = source.as_bytes();
        let ident = |b: u8| b.is_ascii_alphanumeric() || b == b'_';
        let skip = |mut i: usize| {
            while i < bytes.len() && bytes[i].is_ascii_whitespace() {
                i += 1;
            }
            i
        };
        let mut found = Vec::new();
        for name in ["include_str", "include_bytes"] {
            for (at, _) in source.match_indices(name) {
                let end = at + name.len();
                if (at > 0 && ident(bytes[at - 1])) || (end < bytes.len() && ident(bytes[end])) {
                    continue;
                }
                let mut i = skip(end);
                if bytes.get(i) != Some(&b'!') {
                    continue;
                }
                i = skip(i + 1);
                if !matches!(bytes.get(i), Some(b'(' | b'[' | b'{')) {
                    continue;
                }
                i = skip(i + 1);
                // `"…"`, or `r"…"` / `r#"…"#` with any number of hashes.
                let (hashes, raw) = if bytes.get(i) == Some(&b'r') {
                    let mut h = 0;
                    while bytes.get(i + 1 + h) == Some(&b'#') {
                        h += 1;
                    }
                    (h, true)
                } else {
                    (0, false)
                };
                let open = if raw { i + 1 + hashes } else { i };
                if bytes.get(open) != Some(&b'"') {
                    continue;
                }
                let close = format!("\"{}", "#".repeat(hashes));
                if let Some(len) = source[open + 1..].find(&close) {
                    found.push(source[open + 1..open + 1 + len].to_owned());
                }
            }
        }
        found
    }
    #[test]
    fn includes_are_found_as_tokens() {
        let source = "const A: &[u8] = include_bytes!(\n    \"../tests/fixtures/drop.json\"\n);\n\
                      const B: &str = include_str! ( r#\"../b.txt\"# );\n\
                      const C: &str = include_str![\"c.txt\"];\n\
                      fn my_include_str() {}\n";
        assert_eq!(embedded_paths(source), ["../b.txt", "c.txt", "../tests/fixtures/drop.json"]);
    }
    /// The closure check on a synthetic crate: a multiline `include_bytes!` of a listed non-UTF-8 asset passes and
    /// counts byte for byte; the same include of an unlisted asset is reported (round 4).
    #[test]
    fn a_listed_binary_asset_counts_and_an_unlisted_one_is_reported() {
        let dir = tempfile::tempdir().unwrap();
        std::fs::create_dir_all(dir.path().join("src")).unwrap();
        std::fs::create_dir_all(dir.path().join("assets")).unwrap();
        std::fs::write(dir.path().join("src/a.rs"), "const BLOB: &[u8] = include_bytes!(\n    \"../assets/blob.bin\"\n);\n").unwrap();
        std::fs::write(dir.path().join("assets/blob.bin"), [0xff, 0xfe, 0x0d, 0x0a, 0x00, 0x80]).unwrap();
        assert!(outside_the_list(dir.path(), &["src/a.rs", "assets/blob.bin"]).is_empty());
        assert_eq!(outside_the_list(dir.path(), &["src/a.rs"]), ["src/a.rs embeds assets/blob.bin"]);
        let before = sources_digest_of(dir.path(), &["src/a.rs", "assets/blob.bin"]).unwrap();
        std::fs::write(dir.path().join("assets/blob.bin"), [0xff, 0xfe, 0x0a, 0x00, 0x80]).unwrap();
        assert_ne!(sources_digest_of(dir.path(), &["src/a.rs", "assets/blob.bin"]).unwrap(), before, "a binary's CR counts");
    }
    /// Round 4, finding 4: a listed untracked file that cannot be read fails, naming it; none is hashed as empty.
    #[test]
    fn an_unreadable_dirty_input_fails_with_its_path() {
        let dir = tempfile::tempdir().unwrap();
        std::fs::write(dir.path().join("a.txt"), b"one").unwrap();
        std::fs::create_dir_all(dir.path().join("dir.bin")).unwrap();
        assert_eq!(untracked_contents(dir.path(), b"a.txt\0").unwrap(), [("a.txt".to_owned(), b"one".to_vec())]);
        for name in ["gone.bin", "dir.bin"] {
            let error = untracked_contents(dir.path(), format!("a.txt\0{name}\0").as_bytes()).unwrap_err();
            assert!(error.contains(name), "{error}");
        }
    }
    /// What the listed sources under `root` reach outside `list` and the crate's plumbing: `Session` methods, crate
    /// modules and embedded files. Rust sources are read as text, other listed files never.
    fn outside_the_list(root: &std::path::Path, list: &[&str]) -> Vec<String> {
        const PLUMBING: &[&str] = &["src/lib.rs", "src/cancellation.rs", "src/cache.rs"];
        let covered = |file: &str| list.contains(&file) || PLUMBING.contains(&file);
        let read = |path: &std::path::Path| String::from_utf8_lossy(&std::fs::read(path).unwrap()).into_owned();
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
            let text = read(&entry.path());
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
        let mut outside = Vec::new();
        for listed in list.iter().filter(|name| name.ends_with(".rs")) {
            let text = read(&root.join(listed));
            for (method, files) in &methods {
                if !files.iter().any(|f| covered(f)) && text.contains(&format!(".{method}(")) {
                    outside.push(format!("{listed} calls Session::{method} ({files:?})"));
                }
            }
            for relative in embedded_paths(&text) {
                let dir = std::path::Path::new(listed).parent().unwrap();
                let embedded = normalise_path(&dir.join(relative));
                if !list.contains(&embedded.as_str()) {
                    outside.push(format!("{listed} embeds {embedded}"));
                }
            }
            for (module, file) in &modules {
                let named = [format!("crate::{module}::"), format!(" {module}::"), format!("{{{module}::"), format!(", {module}::")];
                if !covered(file) && named.iter().any(|n| text.contains(n.as_str())) {
                    outside.push(format!("{listed} names the module {module} ({file})"));
                }
            }
        }
        outside
    }
    /// The list is closed over what the listed sources call into: every `Session` method they call and every crate
    /// module they name is defined in a listed source or in the crate's plumbing, whose code chooses, reports or
    /// stores and decides no cached byte (`lib.rs`: name resolution, the archive, counters and events;
    /// `cancellation.rs`: checkpoints; `cache.rs`: keys and storage, whose changes change keys or formats by
    /// themselves). A new helper outside both fails here until it is listed or shown to be plumbing.
    #[test]
    fn the_session_methods_the_listed_sources_call_are_listed_or_plumbing() {
        let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
        let outside = outside_the_list(root, CACHED_BYTES_SOURCES);
        assert!(outside.is_empty(), "list these in CACHED_BYTES_SOURCES, or show they decide no cached byte: {outside:#?}");
        // The scan sees what it must: with thrusters' helper off the list, the call is reported.
        let without: Vec<&str> = CACHED_BYTES_SOURCES.iter().copied().filter(|name| *name != "src/datacore.rs").collect();
        assert!(outside_the_list(root, &without).iter().any(|line| line.contains("Session::datacore_record")));
    }
    /// `a/b/../c` as `a/c`, with `/`; a leading `..` is kept.
    fn normalise_path(path: &std::path::Path) -> String {
        let mut parts: Vec<String> = Vec::new();
        for part in path.components() {
            match part {
                std::path::Component::ParentDir if parts.last().is_some_and(|p| p != "..") => {
                    parts.pop();
                }
                std::path::Component::CurDir => {}
                other => parts.push(other.as_os_str().to_string_lossy().into_owned()),
            }
        }
        parts.join("/")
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
    #[test]
    fn a_stored_biome_patch_depends_on_the_format_the_exporter_and_the_generator() {
        let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
        let sources = biome_patch_sources(root).unwrap();
        // The generator, the kit, what the kit asks of the player's record, and a file in a folder below.
        for name in [
            "../uc-pack/src/actor.rs",
            "../uc-planet/src/erode.rs",
            "../uc-planet/src/erode/step.rs",
            "../uc-valley/src/terrain.rs",
            "src/actor_data.rs",
            "src/kit_collision.rs",
            "src/kit_export.rs",
            "src/sim_pack/geometry.rs",
        ] {
            assert!(sources.iter().any(|source| source == name), "{name}");
        }
        let names: Vec<&str> = sources.iter().map(String::as_str).collect();
        let digest = sources_digest_of(root, &names).unwrap();
        assert_eq!(
            crate::biome_patch_version(),
            format!("{}:{}:patch={digest}", crate::CACHE_FORMAT_VERSION, crate::EXPORTER_VERSION)
        );
    }
}
