//! UI-independent StarBreaker sessions, geometry browsing, clip catalogues, lights, DataCore records, archive
//! files, particle effects and exports.
//!
//! Decomposed mesh materials retain `<mtl stem>_<submaterial name>_<NN>`:
//! `NN` is the zero-based sidecar `submaterials[]` index and the GLB primitive's
//! material index. Sidecars are named `<mtl stem>_TEX<m>.materials.json`.
//!
//! `open` loads DataCore and indexes once on a cold start. A persisted browser
//! index defers archive/DataCore loading until the first uncached export or raw
//! geometry read. The upstream `MappedP4k` uses positional reads (not mmap).
//! Sessions are single-owner, not Sync; upstream's entity index contains RefCell.
//! Exact brief-compatible Vec APIs expose status via `cache_status()`. The
//! `_cached` methods return status alongside data for callers that need it owned.
pub mod dds;
mod cache;
mod cancellation;
pub use cancellation::{CancelToken, Error};
mod catalogue;
mod datacore;
pub use datacore::SchemaField;
pub mod flight_data;
pub mod flight_inventory;
pub mod actor_data;
pub mod interior_data;
pub mod landing_data;
pub mod landing_inventory;
pub mod quantum_data;
pub mod quantum_inventory;
mod engine_textures;
mod lights;
mod items;
mod music;
pub use music::MusicCue;
mod player;
pub use player::{PlayerClipsRequest, PlayerRequest, PlayerLoadout};
pub use items::ChildItemIdentity;
pub use catalogue::{Catalogue, ClipInfo, ClipSource, Fragment, SkeletonInfo};
pub use lights::{
    EntityLight, LightAttachment, LightCatalogue, LightInfo, LightStateInfo, VehicleLightPort,
};
mod index;
mod options;
mod package;
mod package_export;
#[cfg(test)]
pub(crate) use package_export::environment_key;
#[cfg(test)]
mod exporter_identity;
pub mod sim_pack;
pub mod scenario_verify;
pub mod terrain_mesh;
pub mod pad_floor;
pub mod pad_set;
pub mod world_pack;
mod archive;
mod climate_library;
pub mod kit_export;
pub mod particle_params;
mod particles;
mod thrusters;
mod viewer_catalog;
pub use viewer_catalog::{CatalogRow, ViewerCatalog};
pub use particles::{EffectRef, SYSTEM_DEFAULTS, split_reference};

use anyhow::{Context, Result, anyhow, ensure};
pub use cache::{
    CACHE_FORMAT_VERSION, CACHE_LAYOUT_DIR, CAP_NEED_ENV, CAP_OVERRIDE_ENV, CacheStats, CacheStatus, Cached, CapSource,
    DEFAULT_CACHE_CAP_BYTES, EXPORTER_DIRTY, EXPORTER_REVISION, EXPORTER_VERSION, MissReason, PIN_SINCE_ENV,
    cache_cap_bytes, layout_dir as cache_layout_dir,
};
/// What a stored biome patch (`Session::export_biome_patch_mem`) depends on besides its request and the archive's build.
pub fn biome_patch_version() -> String {
    format!("{CACHE_FORMAT_VERSION}:{EXPORTER_VERSION}:patch={}", env!("SCVIEWER_BIOME_PATCH_SOURCES"))
}
use index::{BrowserIndex, Loaded, normalize};
pub use index::{DirEntry, EntityHit};
use once_cell::unsync::OnceCell;
pub use options::{DecomposedOptions, GlbOptions, Materials};
use starbreaker_3d::ExportKind;
pub use starbreaker_3d::{ValidationReport, validate_decomposed_export};
use std::{
    cell::{Cell, RefCell},
    fs,
    path::{Path, PathBuf},
    sync::Arc,
    time::UNIX_EPOCH,
};

pub type ProgressCallback = Arc<dyn Fn(f32, &str) + Send + Sync>;
#[derive(Debug)]
pub struct ExportResult {
    pub files: Vec<PathBuf>,
    pub cache_status: CacheStatus,
}

pub struct Session {
    path: PathBuf,
    build_id: String,
    branch: Option<String>,
    browser: BrowserIndex,
    loaded: OnceCell<Loaded>,
    music_cues: OnceCell<Vec<MusicCue>>,
    cache: Option<cache::Cache>,
    index_status: CacheStatus,
    status: Cell<CacheStatus>,
    /// Operations served from the cache and rebuilt since the session opened (index load included).
    cache_hits: Cell<u32>,
    cache_misses: Cell<u32>,
    /// What the cache did that a log's reader wants explained: every miss with its reason, every adopted file.
    cache_events: RefCell<Vec<String>>,
    progress: Option<ProgressCallback>,
}
impl Session {
    pub fn open(path: Option<&Path>, cache_dir: Option<&Path>) -> Result<Self> {
        let path = match path {
            Some(p) => p.to_owned(),
            None => starbreaker_common::discover::find_p4k()?.path,
        };
        let (build_id, branch) = build_identity(&path)?;
        // This layout lives in its own subdirectory of the cache directory, out of an older writer's reach.
        let cache = cache_dir.map(|dir| cache::Cache::new(&cache::layout_dir(dir))).transpose()?;
        let index_name = index::file_name(&build_id, EXPORTER_VERSION);
        let loaded = OnceCell::new();
        let mut events = Vec::new();
        let cached = match cache.as_ref().map(|c| c.lookup(&index_name, None)).transpose()? {
            Some(cache::Lookup::Hit { bytes, adopted }) => {
                if adopted {
                    events.push(format!("adopted index: not in the manifest ({index_name})"));
                }
                Some(bytes)
            }
            Some(cache::Lookup::Miss(reason)) => {
                events.push(format!("miss index: {reason}"));
                None
            }
            None => None,
        };
        let cached_index = cached
            .as_deref()
            .and_then(|bytes| BrowserIndex::decode(bytes, &build_id));
        let (browser, index_status) = if let Some(index) = cached_index {
            (index, CacheStatus::Hit)
        } else {
            if cached.is_some() {
                // The file name carries the format, the build and the exporter identity (`index::file_name`), so
                // these bytes are this index's own and do not decode: replaced. Another identity's index has a name of
                // its own and is left alone.
                events.push(format!("miss index: {}", MissReason::Corrupt("undecodable".into())));
                if let Some(c) = &cache {
                    c.remove(&index_name)?;
                }
            }
            let index =
                BrowserIndex::build(loaded.get_or_try_init(|| Loaded::open(&path))?, &build_id)?;
            if let Some(c) = &cache {
                c.write(&index_name, &bincode::serialize(&index)?)?;
            }
            (index, CacheStatus::Miss)
        };
        Ok(Self {
            path,
            build_id,
            branch,
            browser,
            loaded,
            music_cues: OnceCell::new(),
            cache,
            index_status,
            status: Cell::new(index_status),
            cache_hits: Cell::new(u32::from(index_status == CacheStatus::Hit)),
            cache_misses: Cell::new(u32::from(index_status == CacheStatus::Miss)),
            cache_events: RefCell::new(events),
            progress: None,
        })
    }
    pub fn p4k_path(&self) -> &Path {
        &self.path
    }
    pub fn build_branch(&self) -> Option<&str> {
        self.branch.as_deref()
    }
    pub fn build_id(&self) -> &str {
        &self.build_id
    }
    /// Status of the most recent successful operation (uncached operations are Miss).
    pub fn cache_status(&self) -> CacheStatus {
        self.status.get()
    }
    /// Cache lookups since the session opened (the index load, packages, player kits and clips, clip catalogues;
    /// operations that never use the cache are not counted): `(hits, misses)`. A command that runs
    /// several (a vehicle's package, then its player clips) can end on a hit after an expensive miss, which
    /// `cache_status` alone would hide.
    pub fn cache_counts(&self) -> (u32, u32) {
        (self.cache_hits.get(), self.cache_misses.get())
    }
    /// Bytes this session's cache writes evicted to stay under the cap ([`CacheStats::cap_bytes`]): nonzero means
    /// entries another lookup may need again were dropped. Never an entry used since the run's pin
    /// ([`PIN_SINCE_ENV`]).
    pub fn cache_evicted_bytes(&self) -> u64 {
        self.cache.as_ref().map_or(0, |c| c.evicted_bytes())
    }
    /// What the cache did since the session opened that explains its outcome, in order: `miss <subject>: <reason>`
    /// for every lookup that missed (absent, evicted, key differs, removed, corrupt, unverified; [`MissReason`]) and
    /// `adopted <subject>: ...` for every file on disk the manifest did not list.
    pub fn cache_events(&self) -> Vec<String> {
        self.cache_events.borrow().clone()
    }
    /// [`Session::cache_events`], emptying the list (a host that reports per export).
    pub fn take_cache_events(&self) -> Vec<String> {
        std::mem::take(&mut *self.cache_events.borrow_mut())
    }
    pub(crate) fn note_cache_event(&self, event: String) {
        self.cache_events.borrow_mut().push(event);
    }
    pub(crate) fn note_miss(&self, subject: &str, reason: &MissReason) {
        self.note_cache_event(format!("miss {subject}: {reason}"));
    }
    fn record_cache(&self, status: CacheStatus) {
        self.status.set(status);
        let counter = if status == CacheStatus::Hit { &self.cache_hits } else { &self.cache_misses };
        counter.set(counter.get().saturating_add(1));
    }
    pub fn set_progress_callback(&mut self, callback: Option<ProgressCallback>) {
        self.progress = callback;
    }
    pub fn search_entities(&self, query: &str, limit: usize) -> Vec<EntityHit> {
        self.search_entities_cached(query, limit).value
    }
    pub fn search_entities_cached(&self, query: &str, limit: usize) -> Cached<Vec<EntityHit>> {
        let query = query.to_lowercase();
        let value = self
            .browser
            .entities
            .iter()
            .filter(|e| {
                e.name.to_lowercase().contains(&query)
                    || e.display_name
                        .as_ref()
                        .is_some_and(|n| n.to_lowercase().contains(&query))
            })
            .take(limit)
            .cloned()
            .collect();
        self.status.set(self.index_status);
        Cached {
            value,
            cache_status: self.index_status,
        }
    }
    /// Immediate geometry files and directories containing geometry, using forward slashes.
    pub fn list_dir(&self, p4k_dir: &str) -> Vec<DirEntry> {
        let dir = normalize(p4k_dir).to_lowercase();
        self.status.set(self.index_status);
        self.browser
            .paths
            .iter()
            .filter(|e| {
                e.path
                    .rsplit_once('/')
                    .map_or("", |(p, _)| p)
                    .to_lowercase()
                    == dir
            })
            .cloned()
            .collect()
    }
    pub fn list_dir_cached(&self, p4k_dir: &str) -> Cached<Vec<DirEntry>> {
        Cached {
            value: self.list_dir(p4k_dir),
            cache_status: self.index_status,
        }
    }
    /// Case-insensitive slash-normalized glob over .cga/.cgf/.skin/.chr/.cdf files.
    pub fn search_paths(&self, glob: &str, limit: usize) -> Vec<DirEntry> {
        let glob = normalize(glob).to_lowercase();
        self.status.set(self.index_status);
        self.browser
            .paths
            .iter()
            .filter(|e| !e.is_dir && glob_match::glob_match(&glob, &e.path.to_lowercase()))
            .take(limit)
            .cloned()
            .collect()
    }
    pub fn search_paths_cached(&self, glob: &str, limit: usize) -> Cached<Vec<DirEntry>> {
        Cached {
            value: self.search_paths(glob, limit),
            cache_status: self.index_status,
        }
    }
    fn loaded(&self) -> Result<&Loaded> {
        self.loaded.get_or_try_init(|| Loaded::open(&self.path))
    }
    fn resolve_name(&self, query: &str) -> Result<&str> {
        let query = query.to_lowercase();
        self.browser
            .entities
            .iter()
            .find(|e| e.name.to_lowercase() == query)
            .map(|e| e.name.as_str())
            .ok_or_else(|| anyhow!("no entity matching {query:?}"))
    }
    fn checkpoint(&self, cancel: Option<&CancelToken>, fraction: f32, phase: &str) -> Result<()> {
        if let Some(token) = cancel {
            token.checkpoint()?;
        }
        if let Some(callback) = &self.progress {
            callback(fraction, phase);
        }
        if let Some(token) = cancel {
            token.checkpoint()?;
        }
        Ok(())
    }
    pub fn export_entity_glb(
        &self,
        name: &str,
        options: &GlbOptions,
        cancel: Option<&CancelToken>,
    ) -> Result<Vec<u8>> {
        self.checkpoint(cancel, 0.0, "Preparing export")?;
        let result = self.assemble(name, &options.upstream(ExportKind::Bundled), cancel)?;
        ensure!(
            !result.glb.is_empty(),
            "upstream returned an empty bundled GLB"
        );
        self.checkpoint(cancel, 1.0, "GLB ready")?;
        self.status.set(CacheStatus::Miss);
        Ok(result.glb)
    }
    pub fn geometry_file_glb(&self, p4k_path: &str) -> Result<Vec<u8>> {
        let p4k = &self.loaded()?.p4k;
        let mut primary = p4k_path.replace('/', "\\");
        let lower = primary.to_lowercase();
        if [".skinm", ".cgfm", ".cgam"]
            .iter()
            .any(|e| lower.ends_with(e))
        {
            primary.pop();
        }
        let metadata = p4k.read_file(&primary)?;
        let companion = format!("{primary}m");
        let streams = if p4k.entry_case_insensitive(&companion).is_some() {
            p4k.read_file(&companion)?
        } else {
            metadata.clone()
        };
        let bytes = starbreaker_3d::skin_to_glb(&streams, Some(&metadata))?;
        self.status.set(CacheStatus::Miss);
        Ok(bytes)
    }
    pub fn export_entity_glb_cached(
        &self,
        name: &str,
        options: &GlbOptions,
        cancel: Option<&CancelToken>,
    ) -> Result<Cached<Vec<u8>>> {
        Ok(Cached {
            value: self.export_entity_glb(name, options, cancel)?,
            cache_status: CacheStatus::Miss,
        })
    }
    pub fn geometry_file_glb_cached(&self, p4k_path: &str) -> Result<Cached<Vec<u8>>> {
        Ok(Cached {
            value: self.geometry_file_glb(p4k_path)?,
            cache_status: CacheStatus::Miss,
        })
    }
    /// Object containers (`.socpak`, slash-normalised) whose path contains every whitespace-separated term of
    /// `query` (case-insensitive): game environments such as hangars (`"hangar"`).
    pub fn search_environments(&self, query: &str, limit: usize) -> Vec<String> {
        filter_environments(&self.browser.environments, query, limit)
    }
    /// Evict least recently used index/package files, never one another live process has pinned; return bytes removed.
    pub fn cache_evict(&self, cap_bytes: u64) -> Result<u64> {
        self.cache
            .as_ref()
            .map_or(Ok(0), |cache| cache.evict(cap_bytes))
    }
}
fn build_identity(path: &Path) -> Result<(String, Option<String>)> {
    let metadata = fs::metadata(path).with_context(|| format!("opening {}", path.display()))?;
    let manifest = path.with_file_name("build_manifest.id");
    match fs::read(&manifest) {
        Ok(bytes) => {
            let doc: serde_json::Value =
                serde_json::from_slice(&bytes).context("parsing build_manifest.id")?;
            let id = doc["Data"]["BuildId"]
                .as_str()
                .context("build_manifest.id missing Data.BuildId")?;
            let branch = doc["Data"]["Branch"].as_str().map(str::to_owned);
            Ok((id.to_owned(), branch))
        }
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok((
            format!(
                "{}-{}",
                metadata.len(),
                metadata.modified()?.duration_since(UNIX_EPOCH)?.as_nanos()
            ),
            None,
        )),
        Err(e) => Err(e.into()),
    }
}

/// Environments whose path contains every whitespace-separated term of `query` (case-insensitive), in order.
pub(crate) fn filter_environments(all: &[String], query: &str, limit: usize) -> Vec<String> {
    let terms: Vec<String> = query.split_whitespace().map(str::to_lowercase).collect();
    all.iter().filter(|p| { let p = p.to_lowercase(); terms.iter().all(|t| p.contains(t.as_str())) }).take(limit).cloned().collect()
}

#[cfg(test)]
mod tests;

#[cfg(test)]
mod cancellation_tests;
