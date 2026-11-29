//! Embed the producing compiler, target, profile and effective Rust flags in diagnostics.
use std::{env, process::Command};

fn main() {
    let version = Command::new(env::var_os("RUSTC").unwrap())
        .arg("-V")
        .output()
        .unwrap();
    assert!(version.status.success());
    let rustc = std::str::from_utf8(&version.stdout).unwrap().trim();
    let target = env::var("TARGET").unwrap();
    let profile = env::var("PROFILE").unwrap();
    println!("cargo:rustc-env=UC_BUILD={rustc} {target} {profile}");
    let flags = env::var("CARGO_ENCODED_RUSTFLAGS")
        .unwrap()
        .replace('\x1f', " ");
    println!("cargo:rustc-env=UC_FLAGS={flags}");
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-env-changed=CARGO_ENCODED_RUSTFLAGS");
}
