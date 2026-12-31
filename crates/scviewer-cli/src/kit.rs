//! Write the decomposed package and print the manifest witness for prep.
use anyhow::{Context, Result};
use clap::Args;
use scviewer_core::{Session, kit_export::Key};
use std::path::PathBuf;

#[derive(Args)]
pub(crate) struct Options {
    #[arg(long)]
    key: PathBuf,
    /// Include a resolved sand surface for the planet ground material.
    #[arg(long)]
    planet_ground: bool,
    directory: PathBuf,
}

pub(crate) fn run(session: &Session, options: Options) -> Result<()> {
    let bytes = std::fs::read(&options.key)
        .with_context(|| format!("reading {}", options.key.display()))?;
    let key: Key = serde_json::from_slice(&bytes)
        .with_context(|| format!("parsing {}", options.key.display()))?;
    let kit = if options.planet_ground {
        session.export_planet_kit(key, &options.directory)?
    } else {
        session.export_kit(key, &options.directory)?
    };
    println!(
        "{} {} bytes {} meshes={} archive={}",
        options.directory.join("kit.json").display(),
        kit.manifest.len(),
        blake3::hash(&kit.manifest),
        kit.meshes,
        session.build_id()
    );
    Ok(())
}
