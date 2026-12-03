//! CI drift guard: the checked-in ABI must be exactly the pinned cbindgen output.
#[test]
fn generated_header_matches() {
    let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
    let bindings = cbindgen::Builder::new()
        .with_crate(root)
        .with_config(cbindgen::Config::from_file(root.join("cbindgen.toml")).unwrap())
        .generate()
        .unwrap();
    let mut generated = Vec::new();
    bindings.write(&mut generated);
    // LF, as examples/header.rs writes it: cbindgen copies multiline TOML strings with their checkout line endings,
    // and include/.gitattributes keeps both committed copies LF.
    let generated = String::from_utf8(generated).unwrap().replace("\r\n", "\n");
    assert_eq!(
        std::fs::read_to_string(root.join("include/scbridge.h")).unwrap(),
        generated,
        "regenerate with cargo run -p scbridge-ffi --example header"
    );
    assert_eq!(
        std::fs::read_to_string(
            root.join("../../plugins/SCBridgeImport/Source/ThirdParty/SCBridgeLib/include/scbridge.h")
        )
        .unwrap(),
        generated,
        "ThirdParty scbridge.h is stale; run scripts/build_ffi.sh"
    );
}
