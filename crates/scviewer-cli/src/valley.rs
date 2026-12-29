//! Publish the valley's files beside its pack, with the manifest last.

use std::{fs, io::Write, path::Path};

use anyhow::{Context, Result, ensure};
use scviewer_core::sim_pack::destination;
use uc_valley::Valley;

pub fn write(kit: &Path, key: &Path, id: &str, out: &Path, cache: &Path) -> Result<()> {
    let read = |p: &Path| fs::read(p).with_context(|| format!("reading {}", p.display()));
    let pack_path = destination(out, cache)?;
    ensure!(
        pack_path
            .file_name()
            .is_some_and(|name| name == "env.ucpack"),
        "valley output must be named env.ucpack"
    );
    let parent = pack_path.parent().context("missing valley directory")?;
    let valley = Valley::parse(&read(key)?, &read(kit)?)?;
    let result = valley.bake(id)?;
    fs::create_dir_all(parent)?;
    let publish = |path: &Path, bytes: &[u8]| -> Result<()> {
        let mut file = tempfile::NamedTempFile::new_in(parent)?;
        file.write_all(bytes)?;
        file.persist(path)
            .with_context(|| format!("publishing {}", path.display()))?;
        Ok(())
    };
    for (&name, bytes) in &result.files {
        if name != "valley.json" {
            publish(&parent.join(name), bytes)?;
        }
    }
    publish(&pack_path, &result.pack)?;
    publish(&parent.join("valley.json"), &result.files["valley.json"])?;
    println!(
        "{} {} bytes {} sections=2 archive={}",
        pack_path.display(),
        result.pack.len(),
        result.pack_digest,
        valley.archive()
    );
    Ok(())
}
