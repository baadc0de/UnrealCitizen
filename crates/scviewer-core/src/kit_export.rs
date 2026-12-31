//! Export a climate kit as a decomposed GLB/DDS package with an S2 manifest.
use crate::archive::Archive;
use crate::climate_library::{Kit, Library, missing, read_body};
use crate::{DecomposedOptions, Session};
use anyhow::{Context, Result, ensure};
use serde::Serialize;
use serde_json::Value;
use starbreaker_3d::{
    ExportKind, GlossFile, LooseTextures, PlacedMesh, placed_meshes_to_decomposed,
};
use starbreaker_dds::DdsFile;
use std::collections::{BTreeMap, BTreeSet};
use std::io::Write;
use std::path::{Component, Path};

pub use crate::climate_library::Key;

#[path = "kit_geometry.rs"]
mod geometry;

#[derive(Serialize)]
pub(crate) struct Mesh {
    id: String,
    glb: String,
    kind: &'static str,
    surface: String,
    min_mm: [i32; 3],
    max_mm: [i32; 3],
    stem_mm: i32,
    crown_mm: i32,
    points_mm: Vec<[i32; 3]>,
    triangles: Vec<[u32; 3]>,
}

/// The manifest bytes and the number of exported asset meshes.
pub struct WrittenKit {
    pub manifest: Vec<u8>,
    pub meshes: usize,
}

impl Session {
    /// Write a level-zero package and publish its manifest once its files are available.
    pub fn export_kit(&self, key: Key, directory: &Path) -> Result<WrittenKit> {
        self.write_kit(key, directory, false)
    }

    /// Write a kit with the body's resolved sand surface for the planet ground material.
    pub fn export_planet_kit(&self, key: Key, directory: &Path) -> Result<WrittenKit> {
        self.write_kit(key, directory, true)
    }

    fn write_kit(&self, key: Key, directory: &Path, include_sand: bool) -> Result<WrittenKit> {
        let loaded = self.loaded()?;
        let p4k = &loaded.p4k;
        let (body, ground_tint) = read_body(p4k, &key)?;
        let mut kit = Library::from_archive(p4k)?.select(key, self.build_id(), &body)?;
        if include_sand {
            kit.add_sand(&body)?;
        }
        kit.ground_tint_srgb = ground_tint;
        let actor = crate::actor_data::actor(self, "Player")?;
        let placed: Vec<_> = kit
            .mesh_sources
            .iter()
            .map(|(id, source)| PlacedMesh {
                mesh: id.clone(),
                material: source.material.clone(),
                position: [0.; 3],
            })
            .collect();

        let options = DecomposedOptions::default()
            .geometry
            .upstream(ExportKind::Decomposed);
        let average = |paths: &BTreeSet<String>, field, missing_fields: &mut Vec<_>| {
            let mut sum = [0u64; 3];
            let mut pixels = 0u64;
            for path in paths {
                let source = Path::new(path).with_extension("dds");
                let rgba = Archive::read(p4k, &source.to_string_lossy())
                    .ok()
                    .and_then(|bytes| cover_lookup_pixels(&bytes));
                let Some(rgba) = rgba else {
                    missing(missing_fields, path, field);
                    continue;
                };
                for pixel in rgba.chunks_exact(4) {
                    for (total, &v) in sum.iter_mut().zip(pixel) {
                        *total += u64::from(v);
                    }
                    pixels += 1;
                }
            }
            (pixels > 0).then(|| sum.map(|v| ((v + pixels / 2) / pixels) as u8))
        };
        kit.cover_tint_srgb = average(&kit.cover_luts, "farLUTPath", &mut kit.missing);
        kit.litter_tint_srgb = average(&kit.litter_luts, "farLUTPathGroundCover", &mut kit.missing);
        let mut package = loaded.index.with_dependent(|_, idx| {
            placed_meshes_to_decomposed(idx.db, p4k, &placed, "kit", &options, true)
        })?;
        let files: BTreeMap<_, _> = package
            .files
            .iter()
            .map(|f| (f.relative_path.to_ascii_lowercase(), f.bytes.as_slice()))
            .collect();
        complete_meshes(&mut kit, &files, &actor.stances[uc_pack::actor::STAND])?;

        let mut textures = LooseTextures::new(p4k, &options);
        for layer in &mut kit.ground {
            let sources = starbreaker_3d::planet::biome::layer_textures(
                &layer.texture.to_ascii_lowercase(),
                None,
            )?;
            layer.color = textures.picture(&sources.diffuse);
            layer.normal = textures.normal(&sources.normal);
            layer.smoothness = match textures.gloss(&sources.normal) {
                Some(GlossFile::Smoothness(path)) => Some(path),
                Some(GlossFile::Roughness(_)) | None => None,
            };
            layer.height = textures.picture(&sources.height);
            for (field, path, source) in [
                ("color", &layer.color, &sources.diffuse),
                ("normal", &layer.normal, &sources.normal),
                ("smoothness", &layer.smoothness, &sources.normal),
                ("height", &layer.height, &sources.height),
            ] {
                if path.is_none() {
                    missing(&mut kit.missing, source, field);
                }
            }
        }
        let mut known: BTreeSet<_> = files.into_keys().collect();
        package.files.extend(
            textures
                .into_files()
                .into_iter()
                .filter(|f| known.insert(f.relative_path.to_ascii_lowercase())),
        );
        kit.missing
            .sort_by(|a, b| (&a.source, &a.field).cmp(&(&b.source, &b.field)));
        kit.missing
            .dedup_by(|a, b| a.source == b.source && a.field == b.field);
        let manifest = serde_json::to_vec_pretty(&kit)?;
        std::fs::create_dir_all(directory)?;
        for file in package.files {
            let relative = Path::new(&file.relative_path);
            ensure!(
                relative
                    .components()
                    .all(|c| matches!(c, Component::Normal(_))),
                "unsafe kit package path {}",
                file.relative_path
            );
            let path = directory.join(relative);
            std::fs::create_dir_all(path.parent().context("kit file parent")?)?;
            std::fs::write(&path, file.bytes)
                .with_context(|| format!("writing {}", path.display()))?;
        }
        let mut ready = tempfile::NamedTempFile::new_in(directory)?;
        ready.write_all(&manifest)?;
        ready.persist(directory.join("kit.json"))?;
        Ok(WrittenKit {
            manifest,
            meshes: kit.meshes.len(),
        })
    }
}

// Distant lookups include legacy uncompressed XRGB DDS files.
fn cover_lookup_pixels(bytes: &[u8]) -> Option<Vec<u8>> {
    let dds = DdsFile::from_bytes(bytes).ok()?;
    dds.decode_rgba(dds.mip_count().checked_sub(1)?).ok()
}

#[cfg(test)]
#[test]
fn kit_cover_lookup_accepts_legacy_xrgb() {
    let mut dds = [0; 132];
    dds[..4].copy_from_slice(b"DDS ");
    for (offset, value) in [
        (4, 124u32),
        (8, 0x1007),
        (12, 1),
        (16, 1),
        (28, 1),
        (76, 32),
        (80, 0x40),
        (88, 32),
        (92, 0xff0000),
        (96, 0xff00),
        (100, 0xff),
    ] {
        dds[offset..offset + 4].copy_from_slice(&value.to_le_bytes());
    }
    dds[128..].copy_from_slice(&[31, 47, 53, 0]);
    assert_eq!(cover_lookup_pixels(&dds), Some(vec![53, 47, 31, 255]));
}

pub(crate) fn complete_meshes(
    kit: &mut Kit,
    files: &BTreeMap<String, &[u8]>,
    standing: &uc_pack::actor::Stance,
) -> Result<()> {
    let leg_gap_um = standing
        .leg_gap_um()
        .context("standing Player stance has no leg gap")?;
    let limits: Vec<_> = (0..kit.mesh_sources.len())
        .map(|i| {
            kit.proxy_scale_ppm(i)
                .map(|scale_ppm| geometry::ProxyLimits {
                    scale_ppm,
                    leg_gap_um,
                })
        })
        .collect();
    let mut scenes = files.iter().filter(|(path, _)| {
        Path::new(path)
            .file_name()
            .is_some_and(|name| name == "scene.json")
    });
    let (_, scene) = scenes.next().context("kit package has no scene.json")?;
    ensure!(
        scenes.next().is_none(),
        "kit package has more than one scene.json"
    );
    let scene: Value = serde_json::from_slice(scene)?;
    let mut placements = BTreeMap::new();
    for container in scene["interiors"]
        .as_array()
        .context("kit package has no interiors")?
    {
        for p in container["placements"]
            .as_array()
            .context("kit interior has no placements")?
        {
            let id = string(p, "cgf_path")?
                .replace('\\', "/")
                .to_ascii_lowercase();
            ensure!(
                placements.insert(id.clone(), p).is_none(),
                "{id} has multiple kit placements"
            );
        }
    }
    let mut contacts = Vec::new();
    let mut conforming = Vec::new();
    for ((id, source), proxy) in kit.mesh_sources.iter().zip(limits.iter().copied()) {
        let placement = placements
            .get(id)
            .with_context(|| format!("{id} did not export"))?;
        let glb = string(placement, "mesh_asset")?;
        let bytes = files
            .get(&glb.to_ascii_lowercase())
            .with_context(|| format!("{glb} is missing"))?;
        let sidecar = placement["material_sidecar"]
            .as_str()
            .map(|path| -> Result<Value> {
                let bytes = files
                    .get(&path.to_ascii_lowercase())
                    .with_context(|| format!("{path} is missing"))?;
                Ok(serde_json::from_slice(bytes)?)
            })
            .transpose()?;
        if sidecar.as_ref().is_some_and(conforms_to_terrain) {
            conforming.push(contacts.len());
        }
        let (mesh, contact) = geometry::read(
            id,
            glb,
            source.kind,
            bytes,
            sidecar.as_ref().unwrap_or(&Value::Null),
            proxy,
        )
        .with_context(|| format!("reading kit geometry {id}"))?;
        if mesh.surface.is_empty() {
            missing(&mut kit.missing, id, "surface");
        }
        contacts.push(contact);
        kit.meshes.push(mesh);
    }
    for mesh in conforming {
        kit.lay_on_slope(mesh);
    }
    // Card meshes may paint the stem onto their leaf geometry. Match a
    // non-cover variant of the same species with an authored stem collider.
    let height = |m: &Mesh| m.max_mm[2].abs_diff(m.min_mm[2]);
    for (i, (contact, proxy)) in contacts.iter().copied().zip(limits).enumerate() {
        let mesh = &kit.meshes[i];
        let estimated = if contact == geometry::Contact::Unknown
            && let Some(limits) = proxy
        {
            let stem = kit
                .stem_peers(i)
                .filter(|&j| contacts[j] == geometry::Contact::Authored)
                .min_by_key(|&j| height(mesh).abs_diff(height(&kit.meshes[j])))
                .and_then(|j| geometry::peer_stem(mesh, &kit.meshes[j]));
            stem.is_some_and(|stem| geometry::install_stem(&mut kit.meshes[i], stem, limits))
        } else {
            contact == geometry::Contact::Estimated
        };
        if estimated {
            missing(&mut kit.missing, &kit.meshes[i].id, "collision");
        }
    }
    Ok(())
}

/// Whether every material of the mesh asks the shader to bend it to the terrain.
fn conforms_to_terrain(sidecar: &Value) -> bool {
    sidecar["submaterials"].as_array().is_some_and(|subs| {
        !subs.is_empty()
            && subs.iter().all(|sub| {
                sub["decoded_feature_flags"]["tokens"]
                    .as_array()
                    .is_some_and(|tokens| tokens.iter().any(|t| t == "CONFORM_TO_TERRAIN"))
            })
    })
}

fn string<'a>(value: &'a Value, field: &str) -> Result<&'a str> {
    value[field]
        .as_str()
        .with_context(|| format!("kit placement has no {field}"))
}
