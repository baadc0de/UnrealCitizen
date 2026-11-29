//! Seal the canonical sources at build time, identically on LF and CRLF checkouts.
use std::{env, fs, path::PathBuf};

fn main() {
    let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen canonical sources v1");
    for package in ["uc-pack", "uc-protocol", "uc-core", "uc-rules"] {
        let root = PathBuf::from("..").join(package);
        let src = root.join("src");
        println!("cargo:rerun-if-changed={}", src.display());
        let mut paths: Vec<_> = fs::read_dir(&src)
            .unwrap()
            .map(|entry| entry.unwrap().path())
            .collect();
        paths.retain(|path| path.extension().is_some_and(|ext| ext == "rs"));
        paths.push(root.join("Cargo.toml"));
        paths.sort();
        for path in paths {
            println!("cargo:rerun-if-changed={}", path.display());
            let name = path.file_name().unwrap().to_str().unwrap();
            let source = fs::read_to_string(&path).unwrap().replace("\r\n", "\n");
            for field in [package, name, &source] {
                hash.update(&(field.len() as u64).to_le_bytes());
                hash.update(field.as_bytes());
            }
        }
    }
    let destination = PathBuf::from(env::var_os("OUT_DIR").unwrap()).join("rules.digest");
    fs::write(destination, hash.finalize().as_bytes()).unwrap();
}
