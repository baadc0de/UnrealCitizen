//! End-to-end nested archive inspection with synthetic ZIPs, independent of an installed game.
use std::{
    io::{Cursor, Write},
    process::Command,
};
use zip::{CompressionMethod, ZipWriter, write::SimpleFileOptions};

fn archive(name: &str, bytes: &[u8]) -> Vec<u8> {
    let mut writer = ZipWriter::new(Cursor::new(Vec::new()));
    writer
        .start_file(
            name,
            SimpleFileOptions::default().compression_method(CompressionMethod::Deflated),
        )
        .unwrap();
    writer.write_all(bytes).unwrap();
    writer.finish().unwrap().into_inner()
}

#[test]
fn lists_and_reads_a_compressed_zip_inside_a_compressed_p4k_entry() {
    let inner = archive(r"Folder\Sub/Test.json", br#"{"example":true}"#);
    let dir = tempfile::tempdir().unwrap();
    let p4k = dir.path().join("fixture.p4k");
    std::fs::write(&p4k, archive(r"Data\Example.zip", &inner)).unwrap();
    let run = |arg| {
        Command::new(env!("CARGO_BIN_EXE_scviewer"))
            .arg("--p4k")
            .arg(&p4k)
            .args(["p4k-member", "data/example.zip", arg])
            .output()
            .unwrap()
    };
    let list = run("--list");
    assert!(
        list.status.success(),
        "{}",
        String::from_utf8_lossy(&list.stderr)
    );
    assert_eq!(
        String::from_utf8(list.stdout).unwrap().trim(),
        "Folder/Sub/Test.json\t16"
    );
    let read = run("FOLDER/Sub/test.JSON");
    assert!(
        read.status.success(),
        "{}",
        String::from_utf8_lossy(&read.stderr)
    );
    assert_eq!(
        serde_json::from_slice::<serde_json::Value>(&read.stdout).unwrap()["example"],
        true
    );
    let missing = run("bad");
    assert!(!missing.status.success());
    assert!(String::from_utf8_lossy(&missing.stderr).contains("no member bad"));
}
