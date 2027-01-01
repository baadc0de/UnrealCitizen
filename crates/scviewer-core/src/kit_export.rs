//! Export a climate kit as a decomposed GLB/DDS package with an S2 manifest.
use crate::archive::Archive;
use crate::climate_library::{Kit, Library, MeshKey, asset_path, missing, read_body};
use crate::{CancelToken, DecomposedOptions, Session};
use anyhow::{Context, Result, ensure};
use serde::{Deserialize, Serialize};
use serde_json::Value;
use starbreaker_3d::planet::biome::{
    layer_textures, medium_normal_path, projection_layer_textures,
};
use starbreaker_3d::{
    DecomposedExport, ExportKind, ExportedFile, ExportedFileKind, GlossFile, LooseTextures,
    PlacedMesh, placed_meshes_to_decomposed_with_progress,
};
use starbreaker_dds::DdsFile;
use std::collections::{BTreeMap, BTreeSet};
use std::io::Write;
use std::path::{Component, Path};
use std::thread::ScopedJoinHandle;
use std::time::Duration;

fn finish_biome<T, R>(
    worker: ScopedJoinHandle<'_, Result<R>>,
    cancel_worker: &CancelToken,
    mut kit: Result<T>,
    mut waiting: impl FnMut() -> Result<()>,
) -> Result<(T, R)> {
    while kit.is_ok() && !worker.is_finished() {
        if let Err(error) = waiting() {
            kit = Err(error);
            break;
        }
        std::thread::sleep(Duration::from_millis(16));
    }
    if kit.is_err() {
        cancel_worker.cancel();
    }
    let relief = worker.join().map_err(|_| anyhow::anyhow!("biome erosion worker panicked"));
    Ok((kit?, relief??))
}

pub use crate::climate_library::Key;

#[derive(Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Biome {
    Forest,
}

#[derive(Deserialize)]
#[serde(untagged)]
pub enum BiomePatchRequest {
    Preset { biome: Biome, seed: u64 },
    Point(Key),
}

#[path = "kit_geometry.rs"]
mod geometry;

#[derive(Serialize)]
pub(crate) struct Mesh {
    id: String,
    glb: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    material: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    material_sidecar: Option<String>,
    kind: &'static str,
    surface: String,
    min_mm: [i32; 3],
    max_mm: [i32; 3],
    stem_mm: i32,
    crown_mm: i32,
    #[serde(skip)]
    pub(crate) render_triangles: usize,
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

    /// Write every biome of an archive body as one kit.
    pub fn export_body_kit(&self, body: &str, directory: &Path) -> Result<WrittenKit> {
        let (package, written) = self.build_body_kit(body, None)?;
        write_package(package, written, directory)
    }

    /// Return the whole-body kit as a decomposed tar, including its root kit.json.
    pub fn export_body_kit_mem(&self, body: &str, cancel: Option<&CancelToken>) -> Result<Vec<u8>> {
        let (mut package, written) = self.build_body_kit(body, cancel)?;
        package.files.push(ExportedFile {
            relative_path: "kit.json".into(),
            bytes: written.manifest,
            kind: ExportedFileKind::PackageManifest,
        });
        self.checkpoint(cancel, 0.96, "Building kit tar")?;
        let bytes = crate::package::to_tar(package)?;
        self.checkpoint(cancel, 1.0, "Publishing kit")?;
        Ok(bytes)
    }

    /// Export the kit for one climate point together with a viewer patch, in a single tar.
    pub fn export_biome_patch_mem(&self, request: BiomePatchRequest, cancel: Option<&CancelToken>) -> Result<Vec<u8>> {
        self.checkpoint(cancel, 0.0, "Reading biome records")?;
        let p4k = &self.loaded()?.p4k;
        let library = Library::from_archive(p4k)?;
        let key = match request {
            BiomePatchRequest::Point(key) => key,
            BiomePatchRequest::Preset { biome: Biome::Forest, seed } => {
                let mut forest = None;
                // Top-level bodies in each system. Nested containers are places on a body.
                let prefix = "data/objectcontainers/pu/system/";
                for path in self.search_environments(prefix, usize::MAX) {
                    let is_body = path.to_ascii_lowercase().strip_prefix(prefix)
                        .is_some_and(|suffix| suffix.split('/').count() == 2);
                    if !is_body { continue; }
                    self.checkpoint(cancel, 0.03, "Finding a forest climate")?;
                    if let Ok((body, _)) = read_body(p4k, &path, None)
                        && let Some(key) = library.forest_key(&path, &body, seed)
                    {
                        forest = Some(key);
                        break;
                    }
                }
                forest.context("the archive has no forest climate")?
            }
        };
        let (body, ground_tint) = read_body(p4k, &key.body, Some(&key))?;
        let key_bytes = serde_json::to_vec(&key)?;
        let seed = key.seed;
        let mut kit = library.select_point(key, self.build_id(), &body, true)?;
        kit.ground_tint_srgb = ground_tint;
        let ((mut package, written), relief) = std::thread::scope(|scope| {
            let cancel_worker = CancelToken::default();
            let worker_token = cancel_worker.clone();
            let terrain = std::thread::Builder::new().spawn_scoped(scope, move || {
                uc_valley::PatchTerrain::new(uc_valley::Landscape::Fluvial, seed, || {
                    worker_token.checkpoint()?;
                    cancel.map_or(Ok(()), CancelToken::checkpoint)
                })
            })?;
            let kit = self.build_kit(kit, cancel);
            finish_biome(terrain, &cancel_worker, kit, || self.checkpoint(cancel, 0.92, "Waiting for terrain"))
        })?;
        let valley = uc_valley::Valley::parse(&key_bytes, &written.manifest)?;
        let patch = valley.bake_patch(&relief, |fraction, phase| self.checkpoint(cancel, 0.92 + 0.06 * fraction, phase))?;
        package.files.extend(
            patch.into_iter().chain([("kit.json", written.manifest)]).map(|(path, bytes)| ExportedFile {
                relative_path: path.into(),
                bytes,
                kind: ExportedFileKind::PackageManifest,
            }),
        );
        self.checkpoint(cancel, 0.98, "Building biome package")?;
        let bytes = crate::package::to_tar(package)?;
        self.checkpoint(cancel, 1.0, "Publishing biome patch")?;
        Ok(bytes)
    }

    fn build_body_kit(
        &self,
        path: &str,
        cancel: Option<&CancelToken>,
    ) -> Result<(DecomposedExport, WrittenKit)> {
        self.checkpoint(cancel, 0.0, "Reading body records")?;
        let p4k = &self.loaded()?.p4k;
        let (body, _) = read_body(p4k, path, None)?;
        let kit = Library::from_archive(p4k)?.select_body(path, self.build_id(), &body)?;
        self.build_kit(kit, cancel)
    }

    fn write_kit(&self, key: Key, directory: &Path, include_sand: bool) -> Result<WrittenKit> {
        let p4k = &self.loaded()?.p4k;
        let (body, ground_tint) = read_body(p4k, &key.body, Some(&key))?;
        let mut kit = Library::from_archive(p4k)?.select(key, self.build_id(), &body)?;
        if include_sand {
            kit.add_sand(&body)?;
        }
        kit.ground_tint_srgb = ground_tint;
        let (package, written) = self.build_kit(kit, None)?;
        write_package(package, written, directory)
    }

    fn build_kit(
        &self,
        mut kit: Kit,
        cancel: Option<&CancelToken>,
    ) -> Result<(DecomposedExport, WrittenKit)> {
        self.checkpoint(cancel, 0.1, "Preparing kit meshes")?;
        let loaded = self.loaded()?;
        let p4k = &loaded.p4k;
        let actor = crate::actor_data::actor(self, "Player")?;
        let placed: Vec<_> = kit
            .mesh_sources
            .keys()
            .map(|source| PlacedMesh {
                mesh: source.path.clone(),
                material: source.material.clone(),
                position: [0.; 3],
            })
            .collect();

        let patch = kit.version == 2 && kit.body.is_none();
        let mut geometry = DecomposedOptions::default().geometry;
        if patch {
            // A whole place has a tighter build and texture budget than an inspected asset.
            geometry.lod = 2;
            geometry.mip = 1;
        }
        let options = geometry.upstream(ExportKind::Decomposed);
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
        let callback = &self.progress;
        let observer = |fraction, phase: &str| {
            if cancel.is_some_and(CancelToken::is_cancelled) {
                return false;
            }
            if let Some(callback) = callback {
                callback(fraction, phase);
            }
            !cancel.is_some_and(CancelToken::is_cancelled)
        };
        let progress = starbreaker_common::Progress::with_callback(&observer);
        let mesh_progress = progress.sub(0.1, 0.8);
        let result = loaded.index.with_dependent(|_, idx| {
            placed_meshes_to_decomposed_with_progress(
                idx.db,
                p4k,
                &placed,
                "kit",
                &options,
                !patch,
                (cancel.is_some() || callback.is_some()).then_some(&mesh_progress),
            )
        });
        self.checkpoint(cancel, 0.8, "Reading kit mesh geometry")?;
        let mut package = result?;
        let files: BTreeMap<_, _> = package
            .files
            .iter()
            .map(|f| (f.relative_path.to_ascii_lowercase(), f.bytes.as_slice()))
            .collect();
        let standing = &actor.stances[uc_pack::actor::STAND];
        complete_meshes(&mut kit, &files, standing)?;
        if patch {
            kit.standing_height_mm = Some(
                (standing.height_collider_um + standing.radius_um() + standing.half_segment_um()).div_ceil(1000),
            );
            kit.omit_billboard_plants();
        }

        let mut textures = LooseTextures::new(p4k, &options);
        let projection = kit.body.iter_mut().flat_map(|body| &mut body.projection);
        for layer in kit.ground.iter_mut().chain(projection) {
            self.checkpoint(cancel, 0.85, "Exporting kit ground textures")?;
            let diffuse = layer.texture.to_ascii_lowercase();
            let sources = if layer.usage == "biplanar" {
                projection_layer_textures(&diffuse)?
            } else {
                layer_textures(&diffuse, None)?
            };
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
        for normal in kit.body.iter_mut().flat_map(|body| &mut body.medium) {
            self.checkpoint(cancel, 0.91, "Exporting kit medium normals")?;
            let source = medium_normal_path(&normal.texture);
            normal.normal = textures.normal(&source);
            if normal.normal.is_none() {
                missing(&mut kit.missing, &source, "medium_normal");
            }
        }
        let mut known: BTreeSet<_> = files.into_keys().collect();
        package.files.extend(
            textures
                .into_files()
                .into_iter()
                .filter(|f| known.insert(f.relative_path.to_ascii_lowercase())),
        );
        if patch {
            let mut detailed = options.clone();
            detailed.texture_mip = 0;
            restore_cover_masks(&mut package, &kit, LooseTextures::new(p4k, &detailed))?;
        }
        kit.missing
            .sort_by(|a, b| (&a.source, &a.field).cmp(&(&b.source, &b.field)));
        kit.missing
            .dedup_by(|a, b| a.source == b.source && a.field == b.field);
        let written = WrittenKit {
            manifest: serde_json::to_vec_pretty(&kit)?,
            meshes: kit.meshes.len(),
        };
        Ok((package, written))
    }
}

fn restore_cover_masks(package: &mut DecomposedExport, kit: &Kit, mut textures: LooseTextures<'_>) -> Result<()> {
    let materials: BTreeSet<_> = kit.cover_meshes()
        .filter_map(|mesh| kit.meshes[mesh].material_sidecar.as_deref())
        .collect();
    let mut replacements = BTreeMap::new();
    for file in &package.files {
        if !materials.contains(file.relative_path.as_str()) {
            continue;
        }
        let json: Value = serde_json::from_slice(&file.bytes)?;
        for material in json["submaterials"].as_array().into_iter().flatten() {
            if material["shader_family"] != "Vegetation" || !material["alpha_config"]["alpha_test"].as_f64().is_some_and(|v| v > 0.) {
                continue;
            }
            for slot in material["texture_slots"].as_array().into_iter().flatten() {
                if slot["slot"] == "TexSlot3"
                    && let (Some(source), Some(path)) = (slot["source_path"].as_str(), slot["export_path"].as_str())
                    && let Some(full) = textures.picture(source)
                {
                    replacements.insert(path.to_owned(), full);
                }
            }
        }
    }
    let full: BTreeMap<_, _> = textures.into_files().into_iter().map(|file| (file.relative_path, file.bytes)).collect();
    for file in &mut package.files {
        if let Some(bytes) = replacements.get(&file.relative_path).and_then(|path| full.get(path))
            && bytes.len() > file.bytes.len()
        {
            file.bytes.clone_from(bytes);
        }
    }
    Ok(())
}

fn write_package(
    package: DecomposedExport,
    written: WrittenKit,
    directory: &Path,
) -> Result<WrittenKit> {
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
        std::fs::write(&path, file.bytes).with_context(|| format!("writing {}", path.display()))?;
    }
    let mut ready = tempfile::NamedTempFile::new_in(directory)?;
    ready.write_all(&written.manifest)?;
    ready.persist(directory.join("kit.json"))?;
    Ok(written)
}

// Distant lookups include legacy uncompressed XRGB DDS files.
fn cover_lookup_pixels(bytes: &[u8]) -> Option<Vec<u8>> {
    let dds = DdsFile::from_bytes(bytes).ok()?;
    dds.decode_rgba(dds.mip_count().checked_sub(1)?).ok()
}

#[cfg(test)]
#[test]
fn terrain_only_wait_reports_cancellation_and_kit_errors_stop_the_worker() {
    for kit_fails in [false, true] {
        let cancel = CancelToken::default();
        let outcome = std::thread::scope(|scope| {
            let worker = scope.spawn(|| {
                for _ in 0..50 {
                    cancel.checkpoint()?;
                    std::thread::sleep(Duration::from_millis(1));
                }
                anyhow::bail!("terrain kept running")
            });
            let kit = if kit_fails { Err(anyhow::anyhow!("kit failed")) } else { Ok(()) };
            finish_biome::<_, ()>(worker, &cancel, kit, || Err(crate::cancellation::Error::Cancelled.into()))
        });
        assert!(cancel.is_cancelled());
        let error = outcome.unwrap_err();
        if kit_fails {
            assert_eq!(error.to_string(), "kit failed");
        } else {
            assert!(error.is::<crate::cancellation::Error>());
        }
    }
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
    if kit.mesh_sources.is_empty() {
        return Ok(());
    }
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
            let id = MeshKey {
                path: asset_path(string(p, "cgf_path")?),
                material: p["material_path"]
                    .as_str()
                    .filter(|s| !s.is_empty())
                    .map(asset_path),
            };
            ensure!(
                placements.insert(id.clone(), p).is_none(),
                "{} has duplicate placements with material {:?}",
                id.path,
                id.material
            );
        }
    }
    let mut contacts = Vec::new();
    let mut conforming = Vec::new();
    for ((source, &kind), proxy) in kit.mesh_sources.iter().zip(limits.iter().copied()) {
        let id = &source.path;
        let placement = placements
            .get(source)
            .with_context(|| format!("{id} with material {:?} did not export", source.material))?;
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
        let (mut mesh, contact) = geometry::read(
            id,
            glb,
            kind,
            bytes,
            sidecar.as_ref().unwrap_or(&Value::Null),
            proxy,
        )
        .with_context(|| format!("reading kit geometry {id}"))?;
        if kit.version == 2 {
            mesh.material.clone_from(&source.material);
            mesh.material_sidecar = placement["material_sidecar"].as_str().map(str::to_owned);
        }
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
