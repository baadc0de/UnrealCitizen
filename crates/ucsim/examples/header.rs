//! Generate or diff-check the public C header using the pinned cbindgen version.
fn main() {
    let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR"));
    let config = cbindgen::Config::from_file(root.join("cbindgen.toml")).unwrap();
    let bindings = cbindgen::Builder::new()
        .with_crate(root)
        .with_config(config)
        .generate()
        .expect("generate ucsim.h");
    let mut bytes = Vec::new();
    bindings.write(&mut bytes);
    // cbindgen copies multiline TOML strings with their checkout line endings.
    // include/.gitattributes requires LF for the generated header.
    let header = String::from_utf8(bytes).unwrap().replace("\r\n", "\n");
    let path = root.join("include/ucsim.h");
    if std::env::args().any(|arg| arg == "--check") {
        assert_eq!(
            std::fs::read_to_string(path).unwrap(),
            header,
            "ucsim.h is stale"
        );
        println!("ucsim.h matches cbindgen output");
    } else {
        std::fs::create_dir_all(path.parent().unwrap()).unwrap();
        std::fs::write(path, header).unwrap();
    }
}
