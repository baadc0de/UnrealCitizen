//! Seal the canonical sources at build time, identically on LF and CRLF checkouts.
//! Every `.rs` file under each package's `src`, at any depth (WP-F1: the rules gain module
//! directories such as `flight/`), plus its manifest; names are `/`-separated paths below `src`.
use std::{
    env, fs,
    path::{Path, PathBuf},
};

fn sources(dir: &Path, below: &str, out: &mut Vec<(String, PathBuf)>) {
    println!("cargo:rerun-if-changed={}", dir.display());
    for entry in fs::read_dir(dir).unwrap() {
        let path = entry.unwrap().path();
        let name = path.file_name().unwrap().to_str().unwrap().to_owned();
        let relative = if below.is_empty() {
            name
        } else {
            format!("{below}/{name}")
        };
        if path.is_dir() {
            sources(&path, &relative, out);
        } else if path.extension().is_some_and(|ext| ext == "rs") {
            out.push((relative, path));
        }
    }
}

fn main() {
    let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen canonical sources v1");
    for package in ["uc-pack", "uc-protocol", "uc-core", "uc-rules"] {
        let root = PathBuf::from("..").join(package);
        let mut paths = Vec::new();
        sources(&root.join("src"), "", &mut paths);
        paths.push(("Cargo.toml".to_owned(), root.join("Cargo.toml")));
        paths.sort();
        for (name, path) in paths {
            println!("cargo:rerun-if-changed={}", path.display());
            let source = fs::read_to_string(&path).unwrap().replace("\r\n", "\n");
            for field in [package, name.as_str(), &source] {
                hash.update(&(field.len() as u64).to_le_bytes());
                hash.update(field.as_bytes());
            }
        }
    }
    let destination = PathBuf::from(env::var_os("OUT_DIR").unwrap()).join("rules.digest");
    fs::write(destination, hash.finalize().as_bytes()).unwrap();
}
