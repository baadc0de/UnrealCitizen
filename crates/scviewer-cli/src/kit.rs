//! Write a point or whole-body kit and print its manifest witness.
use anyhow::{Context, Result};
use clap::Args;
use scviewer_core::{Session, kit_export::Key};
use std::path::PathBuf;

#[derive(Args)]
pub(crate) struct Options {
    #[arg(long, required_unless_present = "body")]
    key: Option<PathBuf>,
    /// Export every biome of this archive object container.
    #[arg(long, conflicts_with = "key")]
    body: Option<String>,
    /// Include a resolved sand surface for the planet ground material.
    #[arg(long, requires = "key")]
    planet_ground: bool,
    directory: PathBuf,
}

pub(crate) fn run(session: &Session, options: Options) -> Result<()> {
    let kit = if let Some(body) = &options.body {
        session.export_body_kit(body, &options.directory)?
    } else {
        let path = options.key.as_ref().context("missing kit key")?;
        let bytes = std::fs::read(path).with_context(|| format!("reading {}", path.display()))?;
        let key: Key = serde_json::from_slice(&bytes)
            .with_context(|| format!("parsing {}", path.display()))?;
        if options.planet_ground {
            session.export_planet_kit(key, &options.directory)?
        } else {
            session.export_kit(key, &options.directory)?
        }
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
