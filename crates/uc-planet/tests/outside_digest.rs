//! The standalone probe stays outside the rules source digest.
use std::{fs, path::Path};

#[test]
fn outside_digest() {
    let crates = Path::new(env!("CARGO_MANIFEST_DIR")).parent().unwrap();
    let script = fs::read_to_string(crates.join("uc-rules/build.rs")).unwrap();
    assert!(script.contains(r#"for package in ["uc-pack", "uc-protocol", "uc-core", "uc-rules"]"#));
    assert!(!script.contains("uc-planet"));
    for package in ["uc-pack", "uc-protocol", "uc-core", "uc-rules"] {
        let manifest = fs::read_to_string(crates.join(package).join("Cargo.toml")).unwrap();
        assert!(!manifest.contains("uc-planet"), "{package}");
    }
}
