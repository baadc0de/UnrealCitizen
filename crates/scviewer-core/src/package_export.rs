//! Decomposed packages of entities and environments: the exporter call, what scviewer-core adds to its files, the tar
//! and the cache lookup and publication around them.
//!
//! This file is one of the sources whose digest every cache key carries (`exporter_identity::CACHED_BYTES_SOURCES`):
//! an edit here makes the next export of every package cold. Code that does not decide a cached byte belongs
//! elsewhere.
use crate::{
    CacheStatus, Cached, CancelToken, DecomposedOptions, ExportResult, Session, cache, engine_textures, index::normalize,
    package, thrusters,
};
use anyhow::{Context, Result, anyhow};
use starbreaker_3d::{ExportKind, ExportOptions};
use starbreaker_datacore::loadout::resolve_loadout_indexed;
use std::path::Path;

impl Session {
    pub(crate) fn assemble(
        &self,
        name: &str,
        options: &ExportOptions,
        cancel: Option<&CancelToken>,
    ) -> Result<starbreaker_3d::ExportResult> {
        if let Some(token) = cancel {
            token.checkpoint()?;
        }
        let loaded = self.loaded()?;
        let name = self.resolve_name(name)?;
        // Borrow only thread-safe callback/token state, never the !Sync Session.
        let callback = &self.progress;
        let observer = |fraction: f32, phase: &str| {
            if cancel.is_some_and(CancelToken::is_cancelled) {
                return false;
            }
            if let Some(callback) = callback {
                callback(fraction, phase);
            }
            !cancel.is_some_and(CancelToken::is_cancelled)
        };
        let progress = starbreaker_common::Progress::with_callback(&observer);
        let result = loaded.index.with_dependent(|_, idx| -> Result<_> {
            let record = idx
                .find_record(name)
                .ok_or_else(|| anyhow!("entity disappeared from DataCore: {name}"))?;
            let tree = resolve_loadout_indexed(idx, record);
            if let Some(token) = cancel {
                token.checkpoint()?;
            }
            Ok(starbreaker_3d::assemble_glb_with_loadout_with_progress(
                idx.db,
                &loaded.p4k,
                record,
                &tree,
                options,
                Some(&progress),
                None,
                None,
                None,
            )?)
        });
        // Convert upstream's checked-progress stop to our stable discriminator.
        if let Some(token) = cancel {
            token.checkpoint()?;
        }
        result
    }
    pub fn export_entity_decomposed_mem(
        &self,
        name: &str,
        options: &DecomposedOptions,
        cancel: Option<&CancelToken>,
    ) -> Result<Vec<u8>> {
        Ok(self
            .export_entity_decomposed_mem_cached(name, options, cancel)?
            .value)
    }
    pub fn export_entity_decomposed_mem_cached(
        &self,
        name: &str,
        options: &DecomposedOptions,
        cancel: Option<&CancelToken>,
    ) -> Result<Cached<Vec<u8>>> {
        self.checkpoint(cancel, 0.0, "Preparing export")?;
        let name = self.resolve_name(name)?;
        let filename = format!("{}.tar", cache::package_key(&self.build_id, name, options)?);
        let about = cache::About::new(format!("package {name}"), &self.build_id).fields("options", &options.geometry);
        if let Some(bytes) = self.cached_package(&filename, &about)? {
            self.checkpoint(cancel, 1.0, "Package cache hit")?;
            self.record_cache(CacheStatus::Hit);
            return Ok(Cached {
                value: bytes,
                cache_status: CacheStatus::Hit,
            });
        }
        let result = self.assemble(
            name,
            &options.geometry.upstream(ExportKind::Decomposed),
            cancel,
        )?;
        let mut package = result
            .decomposed
            .context("upstream returned no decomposed files")?;
        thrusters::add_to_package(self, &mut package)?;
        engine_textures::add_to_package(&mut package, &self.loaded()?.p4k, options.geometry.mip)?;
        self.checkpoint(cancel, 0.94, "Building tar")?;
        let bytes = package::to_tar(package)?;
        self.checkpoint(cancel, 1.0, "Publishing package")?;
        // Commit point: no further cancellable callback after cache publication.
        if let Some(cache) = &self.cache {
            cache.write_about(&filename, &bytes, Some(&about))?;
        }
        self.record_cache(CacheStatus::Miss);
        Ok(Cached {
            value: bytes,
            cache_status: CacheStatus::Miss,
        })
    }
    /// A game environment (object container) as a decomposed package tar: GLB mesh assets, DDS textures, the
    /// container's lights, interiors and animated children; cached like entity packages (key prefix `socpak:`).
    pub fn export_environment_decomposed_mem_cached(
        &self,
        socpak: &str,
        options: &DecomposedOptions,
        cancel: Option<&CancelToken>,
    ) -> Result<Cached<Vec<u8>>> {
        self.checkpoint(cancel, 0.0, "Preparing environment")?;
        let filename = format!("{}.tar", environment_key(&self.build_id, socpak, options)?);
        let wanted = normalize(socpak).to_ascii_lowercase();
        let about = cache::About::new(format!("package socpak:{wanted}"), &self.build_id).fields("options", &options.geometry);
        if let Some(bytes) = self.cached_package(&filename, &about)? {
            self.checkpoint(cancel, 1.0, "Package cache hit")?;
            self.record_cache(CacheStatus::Hit);
            return Ok(Cached { value: bytes, cache_status: CacheStatus::Hit });
        }
        let loaded = self.loaded()?;
        let entry = loaded.p4k.entries().iter()
            .find(|e| normalize(&e.name).to_ascii_lowercase() == wanted)
            .ok_or_else(|| anyhow!("object container not in the archive: {socpak}"))?;
        let name = std::path::Path::new(&wanted).file_stem().and_then(|s| s.to_str()).unwrap_or("environment").to_owned();
        let upstream = options.geometry.upstream(ExportKind::Decomposed);
        self.checkpoint(cancel, 0.05, "Exporting environment")?;
        // Parallel export jobs can report out of order. Serialize delivery to the caller.
        let last = std::sync::Mutex::new(0.05_f32);
        let callback = &self.progress;
        let observer = |fraction: f32, phase: &str| {
            let mut last = last.lock().unwrap();
            if cancel.is_some_and(CancelToken::is_cancelled) {
                return false;
            }
            if let Some(callback) = callback {
                *last = (*last).max(fraction.min(0.94));
                callback(*last, phase);
            }
            !cancel.is_some_and(CancelToken::is_cancelled)
        };
        let progress = starbreaker_common::Progress::with_callback(&observer);
        let export = progress.sub(0.05, 0.94);
        let result = loaded.index.with_dependent(|_, idx| {
            starbreaker_3d::socpaks_to_decomposed_blend_checked(
                idx.db, &loaded.p4k, std::slice::from_ref(&entry.name), &name, &upstream, &export,
            )
        });
        if let Some(token) = cancel {
            token.checkpoint()?;
        }
        let mut package = result?;
        engine_textures::add_to_package(&mut package, &loaded.p4k, options.geometry.mip)?;
        self.checkpoint(cancel, 0.94, "Building tar")?;
        let bytes = package::to_tar(package)?;
        self.checkpoint(cancel, 1.0, "Publishing package")?;
        if let Some(cache) = &self.cache {
            cache.write_about(&filename, &bytes, Some(&about))?;
        }
        self.record_cache(CacheStatus::Miss);
        Ok(Cached { value: bytes, cache_status: CacheStatus::Miss })
    }
    pub fn export_entity_decomposed(
        &self,
        name: &str,
        out_root: &Path,
        options: &DecomposedOptions,
        cancel: Option<&CancelToken>,
    ) -> Result<ExportResult> {
        let result = self.export_entity_decomposed_mem_cached(name, options, cancel)?;
        // No cancellation after the memory export's publication checkpoint:
        // unpack completes, so Cancelled can never leave a partially unpacked tree.
        Ok(ExportResult {
            files: package::unpack(&result.value, out_root)?,
            cache_status: result.cache_status,
        })
    }
    /// A cached package tar (entity, environment, player kit, player clips) when it is there and well formed;
    /// otherwise `None`, with the reason of the miss noted for the session's report (`Session::cache_events`).
    pub(crate) fn cached_package(&self, filename: &str, about: &cache::About) -> Result<Option<Vec<u8>>> {
        let Some(cache) = &self.cache else { return Ok(None) };
        match cache.lookup(filename, Some(about))? {
            cache::Lookup::Hit { bytes, adopted } => {
                if let Err(error) = package::validate_tar(&bytes) {
                    cache.remove(filename)?;
                    self.note_miss(about.subject(), &cache::MissReason::Corrupt(format!("not a package ({error})")));
                    return Ok(None);
                }
                if adopted {
                    self.note_cache_event(format!(
                        "adopted {}: {} MB on disk, not in the manifest ({filename})",
                        about.subject(),
                        bytes.len() / (1024 * 1024)
                    ));
                }
                Ok(Some(bytes))
            }
            cache::Lookup::Miss(reason) => {
                self.note_miss(about.subject(), &reason);
                Ok(None)
            }
        }
    }
}

/// Cache key of an environment package: separate from entity packages (`socpak:` + slash-normalised lower-case path).
pub(crate) fn environment_key(build: &str, socpak: &str, options: &DecomposedOptions) -> Result<String> {
    cache::package_key(build, &format!("socpak:{}", normalize(socpak).to_ascii_lowercase()), options)
}
