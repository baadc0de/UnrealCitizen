//! Versioned local cache: corruption recovery, atomic publication, adoption of unlisted files, a reason for every
//! miss, and LRU eviction under a cap that never removes what the current run used (its pin).
use anyhow::Result;
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::{
    collections::{BTreeMap, BTreeSet},
    fs,
    io::Read,
    path::{Component, Path, PathBuf},
    sync::atomic::{AtomicU64, Ordering},
    time::{Duration, Instant, SystemTime, UNIX_EPOCH},
};

// Generic texture PNGs record their color encoding (sRGB / gAMA chunk) and palettes.json carries the palette
// finish glossiness as a 0..1 fraction; older packages have untagged textures and a null glossiness.
// 15: scene.json interiors carry `room_volumes` (the areas `affects_this_area_only` lights are confined to).
// 16: tile-attached light groups are placed on their container item port (`interactionOffset`).
// 17: chrparams events resolve under the `#filepath` in effect at their declaration and pair only with
//     the CAF that path names, so each exported clip carries the key block of its own CAF (earlier
//     packages can hold another clip's keys); a clip merged across rigs runs as long as its longest
//     contributor (earlier packages cut it at the first contributor's length).
// 18: a clip merged across rigs lists every contributing animation in `sources` (rig, fps, frame_count,
//     start pose) and each channel names its own by `source`; the host times and anchors each track by
//     it (earlier packages give every track the clip-level length, rate and start pose).
// 19: decomposed mip-0 textures use DDS pass-through and separate DDNA smoothness refs.
// 23: packages with a LayerBlend_V2 material carry the engine's wear/dirt/frost detail map (render fixture
//     `shader_textures`, WP-U2b).
// 24: `root_entity.physics_grid` composes NMC node matrices down the parent hierarchy (WP-P3 review).
// 25: the browser index lists object containers (`environments`); environment packages (LOOK-3).
// 26: scene.json carries inventory containers (`inventory_containers[]`, `interiors[].inventory_containers[]`),
//     `children[].port_path` and the root item's footprint (`root_entity.inventory_occupancy`, …) (WP-K1).
// 28: in a trimesh collider with both, the triangles without a surface are their own `sc_physics` record, class
//     `no_surface` (WP-P4; 27 was a development step of the same change).
// 29: scene lights carry `specular_multiplier` (miscParams.specularMultiplier, class-inherited, default 1).
// 30: ui_bindings carry `source_item_type` (the UI owner's AttachDef.Type) and `source_owner_resolved` (WP-I1 review).
// 31: interiors carry lifts (`interiors[].lifts[]`), geometry-less interactive entities (`interiors[].entities[]`), and
//     placements their interaction links, parent attachment, door timing and interaction points; a root item port an
//     entity occupies is no longer placed a second time (WP-P5).
// 32: operating-panel UI renders carry their owner's values and states: `ui_bindings[]` gain
//     `ui_texture_aspect_w_over_h`, `user_variables`, `state_types` and `state_images[]`; door pads render at their
//     face's texture aspect, with the large button, style-set labels and tag switches (WP-I1 I1-5 / I1-3 / I1-2).
// 33: panel renders follow non-grow flex items beside a growing one, start-edge items with an unanchored pivot, the
//     owner's complete user-variable set (an undeclared one at its default) and no invented brand (a hangar's panels
//     render without one) (WP-I1 fix pass).
// 34: panel renders route style-set component parameters (button glyphs), apply the widget standards' own styles
//     and size bounds, scope the kit sheets to their standard, keep `aspectOverrides*` canvas units square and take a
//     custom shape's own colour (WP-I1 fix pass 2).
// 35: lifts carry `panel_style` (the door pads' palette and label style, a label mask per named stop; WP-P5 floor panel).
// 36: packages carry their audio (WP-A1): `Packages/<name>/audio.json` (triggers resolved to Wwise playable trees,
//     attenuations, buses, rooms and their reverb environments, entity sound effects) with `Audio/<media>.ogg` and
//     `Audio/ir/<media>.f32`; interiors carry `audio_spots[]` / `audio_areas[]`, room volumes their `room_class`, and
//     clip sources their `audio_events[]`.
// 37: a Wwise 2012+ media converts with the aoTuV codebooks its layout determines; a loud media that peaks above full
//     scale is no longer rejected as a wrong codebook and dropped from `audio.json` (WP-A1 playback fix).
// 38: `audio.json` bus effect slots carry a Meter's ballistics and written game parameter, the RTPC curves on the
//     effect's own parameters (`fx_param_<id>`, with their accumulation) and the state groups that bypass the slot
//     (WP-A1 A1-2 mix: limiter, side-chains, bus EQ).
// 39: doors carry their rest state and animation struct (`door.is_opened` / `is_locked` / `animation_params` / tags),
//     also on loadout children; children and placements carry `item_port_links[]`, placements `sendable_interactions[]`;
//     loadouts given by an XML file attach their items (the C2's front door panels); light groups and linked
//     chipsets are `entities[]` (`light_group` / `logic`), lights name their group (`attachment.group_entity_id` /
//     `group_links`); UI bindings carry `buttons[]`, `image_size_px`, state-type `transitions` / `linked`, and
//     combined two-state `state_images` (C2 fixes).
// 40: UI bindings carry `interaction_distance` (the owner's render-to-texture `interactionDistance`, metres): how far
//     from its screen a panel is operated (hangar waypoints: the C2's exterior door pads).
// 42: light records preserve style speed and phase, and styled packages include the archive waveform table.
// 43: UI bindings of operated panels carry `hover_images[]` (each written render with the cursor on each of its buttons:
//     the engine's hover tag on the node) and `buttons[].label` (the button's caption), styled role fills keep their
//     alpha (a large button's background), and placements carry `usable_interactions[]` (the interactions that start a
//     use of the class's usable). WP-I1-4.
// 44: `audio.json` entity classes carry `door` (the door's events: effect groups and entity-effect tags, and the
//     effect-core sounds of its groups). WP-A1 door effects.
// 45: a socpak's animated placements promoted to children keep their identity (`children[].placement`: interior index,
//     ids, links, interactions, door, container transform), carry the placement's door / links / UI, and their clips
//     the fragments of their class's Mannequin controller. WP-A1 hangar doors.
// 46: a rig whose chrparams declares its clips by a wildcard rule only (no tracks database: `#filepath` + `**/*.caf`)
//     gets every loose CAF the rule matches, named after its file (the BEHR P6-LR sniper's fire clips). WP-A1 follow-ups.
// 47: `root_entity.entrances[]`, a vehicle's ways in as the game marks them (`SEntrancesDef`). WP-P1.
// 48: lights: the colour of a temperature by the game's formula, `affects_objects`, `affects_fog`, `fov_deg`, `focused_beam`,
// `states.<name>.authored_color`. WP-L3.
// 49: `texture_slots[].role` follows from the shader, the slot and the material's tokens, not from the file's name; more
//     roles. WP-R5 texture roles.
// 50: `texture_identity` and the derived smoothness follow from a normal map's alpha mips, not from `ddna` in its name.
// 51: the player's `motion.overlays`, `states[].overlays`, `fragments[].first_layer` and `motion.rig`; `.aim` clips with
//     `directional`; the motion of a weapon asked with its class tags. WP-P2 hands on the weapon.
// 52: the player's `weapons[].motion`, `states[].overlays_aimed` and `rig.weapon_motion_joint`. WP-P2 weapon motion.
// 53: the player's `motion.breathing`. WP-P2 breathing.
// 54: a clip fragment's `scopes` are those in which the option is chosen, with its `when_tags` and `contexts`, and
//     `children[].scope_context`; `procedurals[].time`, and their sounds in `audio.json`. WP-A1-4.
// 55: `procedurals[].end`, when the next one of its layer ends it. WP-A1-4.
// 56: the placements' `usable`; a body's own clip databases (`use.dba`) are found. WP-P6-4.
// 57: StarBreaker 0.4.0: light probes, fog and light styles in its form, projector textures as EXR, UI renders and screens
//     by upstream's rules, material variants, outfits. WP-D1.
// 58: `entities[]` of `kind` `door` (a lift shaft's door without a mesh) with `door` and `item_port_links`; a door's
//     `item_port_links` carry what its traversal tree links to the vehicle's ports. WP-P5-2.
// 59: `paints.json` lists the paints that the ship's paint port accepts, those of `materialVariants` too, each with its
//     palette (`palette_source`); `palettes.json` has the materials' default palettes and the no-palette record; an
//     entity's own material; the material of each interior placement; `children[]` have `follows_root_look` and
//     `paint_looks[]`, and a part that follows has the ship's palette and material file. WP-D1.
// 60: `root_entity.surface` of an item with standard cargo units: the surface type of its colliders and the type's effect
//     group (`type`, `fx_group`). WP-K4.
// 61: placed switch traversal links use the instance's vehicle ports. WP-I1.
// 62: seat controls grant a role to the seats of detachable modules and of vehicles whose ports are in DataCore; seats without a
//     template resolve their clips and body actions, and boarding attachments their owner. WP-P6.
// 63: WP-A1 sound-only Mannequin options in `root_entity.fragments`, with their triggers in `audio.json`.
// 64: seat and dashboard `actor_iks` with `blend_time` and `align_end_effector`, `seat_joint_controls`,
//     and player `motion.rig.limbs`. WP-P6-5b.
// 65: `ladder.motion.actions` includes middle mounts, slides, look poses and jump-off animations (WP-P6).
// 66: Independent vehicle loadout rigs keep their clips and receiver port paths. WP-R3.
// 67: WP-L4 interior projector records carry material sidecars and shader defaults.
// 68: Player footstep audio and original collision material slots. WP-A1-5.
// 69: a part's clip is found in whichever tracks database stores its CAF, and is no clip of the hull beside it; the owner of an
//     interior loadout's clips is its geometry's path; `receiver_entities` of a shared clip that only parts bring. WP-D1.
// 70: `ui_bindings[].state_images[].buttons`: a state's own buttons (the light shelf of a door pad); the canvases around a
//     component's instance override the component's own look in UI renders. WP-I1.
// 71: `sc_physics` class `grid_volume` comes from the node's flag, not from its name (WP-P3).
// 72: no change of an exported file; in step with the level stamp (the camera fade of a place's lights). WP-L3.
// 73: `ladder.motion.actions` includes stepping off at a middle deck (WP-P6).
// 74: Ship engine audio bindings and media. WP-A1-6.
// 75: `interiors[].loading_platforms[]`: which platform, gates and light group belong together (WP-P5-3).
// 76: material files: `default_palette_id`, and `specular_gloss` with the game's 0 for an absent Specular and Shininess (the
//     layer snapshots too); `palettes.json` has every palette they name. WP-R5.
// 77: no change of an exported file; in step with the level stamp (a door that closes by its open clip). WP-F2.
// 78: no change of an exported file; in step with the level stamp (the engine's glow on the thrusters only). WP-R5.
// 79: in step with the level stamp (pane prints and authored screen glow textures). WP-R5.
// 80: `audio.json` `environments.*.impulse_response.layout`: speakers or ambisonic, and an impulse response with four channels. PIPE-8.
// 81: in step with the level stamp (generated valley ground and vegetation). WP-W6 J.
// 82: in step with the level stamp (the slots and limits of a vehicle's engine glow).
// 83: pack the hue lookup for layered surfaces, in step with the second blend layer's level stamp. WP-U2.
// 84: in step with the level stamp (saved valley plant rigs and wind tracks). WP-W6.
// 85: no change of an exported file; in step with the level stamp (force fields and blended surfaces that move). WP-U2.
// 86: lights carry the fog multiplier from the resolved component. WP-L4 PR 1.
// 87: in step with the level stamp for authored haze and fog lights. WP-L4 PR 3.
pub const CACHE_FORMAT_VERSION: u32 = 88;
// No bump for the holistic pipeline pass (PIPE-1..6): no cached format changed. Every key changed once all the same,
// through the exporter identity (`EXPORTER_VERSION` gained the scviewer-core sources' digest, `exporter_identity.rs`),
// and the layout moved to its own directory (`CACHE_LAYOUT_DIR`), out of an older reader's way.
pub const DEFAULT_CACHE_CAP_BYTES: u64 = 20 * GIB;
const GIB: u64 = 1024 * 1024 * 1024;
/// The subdirectory of a cache directory that holds this layout (its manifest, entries, sidecars and `pins/`):
/// `cache/v2/`. A writer of the earlier layout (`main` before the WP-H pipeline pass) reads and rebuilds a
/// `manifest.json` at the top of the cache directory and evicts by it, with no sidecars and no pins; it never looks
/// into this directory, so it can neither serve nor evict what this layout publishes, and this layout never trusts
/// what it wrote. Nothing is migrated: every key changed with the layout, so the first prep on it is cold
/// (cross-review round 3).
pub const CACHE_LAYOUT_DIR: &str = "v2";
/// The directory of this layout inside the cache directory `cache_dir` ([`CACHE_LAYOUT_DIR`]).
pub fn layout_dir(cache_dir: &Path) -> PathBuf {
    cache_dir.join(CACHE_LAYOUT_DIR)
}
/// Environment: the user's cap, in whole GiB (at least 1). It overrides every other source of the cap.
pub const CAP_OVERRIDE_ENV: &str = "SCVIEWER_CACHE_CAP_GB";
/// Environment: the cap a run states it needs, in whole GiB (prep: its scenarios' working set, from
/// `[UnrealCitizen.Prepare] CacheCapGb`; its children inherit it). A write records it in the manifest, so later
/// processes that state nothing (a test, the viewer) keep the cache at that size instead of trimming it to the default.
pub const CAP_NEED_ENV: &str = "SCVIEWER_CACHE_NEED_GB";
/// Environment: unix seconds. Entries used since then are never evicted by a write (prep: the start of its run, so a
/// run never evicts its own inputs; its children inherit it). They may exceed the cap: that is reported, not enforced.
pub const PIN_SINCE_ENV: &str = "SCVIEWER_CACHE_PIN_SINCE";

/// Where the cap in effect came from, strongest first.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CapSource {
    /// [`CAP_OVERRIDE_ENV`].
    Override,
    /// [`CAP_NEED_ENV`] of this process.
    Need,
    /// The need the last run that stated one recorded in the cache's manifest.
    Recorded,
    /// [`DEFAULT_CACHE_CAP_BYTES`].
    Default,
}
impl CapSource {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Override => "override",
            Self::Need => "need",
            Self::Recorded => "recorded",
            Self::Default => "default",
        }
    }
}
/// What a process's environment says about the cap and the pin.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub(crate) struct Policy {
    override_cap: Option<u64>,
    need: Option<u64>,
    /// Nanoseconds since the epoch.
    pin_since: Option<u128>,
}
impl Policy {
    fn from_env() -> Self {
        let var = |name| std::env::var(name).ok();
        Self::from(var(CAP_OVERRIDE_ENV).as_deref(), var(CAP_NEED_ENV).as_deref(), var(PIN_SINCE_ENV).as_deref())
    }
    fn from(override_gib: Option<&str>, need_gib: Option<&str>, pin_unix_seconds: Option<&str>) -> Self {
        fn gib(value: Option<&str>) -> Option<u64> {
            value.and_then(|v| v.trim().parse::<u64>().ok()).filter(|gb| *gb >= 1).and_then(|gb| gb.checked_mul(GIB))
        }
        Self {
            override_cap: gib(override_gib),
            need: gib(need_gib),
            pin_since: pin_unix_seconds
                .and_then(|v| v.trim().parse::<u64>().ok())
                .map(|seconds| u128::from(seconds) * 1_000_000_000),
        }
    }
    /// The cap in effect for a cache whose manifest records `recorded` as a run's stated need.
    fn cap(&self, recorded: Option<u64>) -> (u64, CapSource) {
        if let Some(cap) = self.override_cap {
            (cap, CapSource::Override)
        } else if let Some(cap) = self.need {
            (cap, CapSource::Need)
        } else if let Some(cap) = recorded.filter(|cap| *cap >= GIB) {
            (cap, CapSource::Recorded)
        } else {
            (DEFAULT_CACHE_CAP_BYTES, CapSource::Default)
        }
    }
}
/// The cap this process's environment asks for: [`CAP_OVERRIDE_ENV`], else [`CAP_NEED_ENV`], else
/// [`DEFAULT_CACHE_CAP_BYTES`]. A cache's own cap can be larger, when its manifest records a run's stated need
/// ([`CacheStats::cap_bytes`] is the one in effect). A hangar's package is up to ~4.5 GB and the rest stop's 13.3 GB;
/// one scenario's packages (`phase1_route`, in the editor's and the writer's variants) are about 45 GB, more than twice the default.
pub fn cache_cap_bytes() -> u64 {
    Policy::from_env().cap(None).0
}
pub const EXPORTER_REVISION: &str = env!("SCVIEWER_EXPORTER_REVISION");
pub const EXPORTER_DIRTY: &str = env!("SCVIEWER_EXPORTER_DIRTY");
/// The identity every key carries: the vendored exporter's revision, its tree's contents when dirty, and the
/// scviewer-core sources that shape cached bytes (`exporter_identity.rs`, computed by `build.rs`).
pub const EXPORTER_VERSION: &str = env!("SCVIEWER_EXPORTER_VERSION");

#[derive(Debug, Clone, Copy, Serialize, Deserialize, PartialEq, Eq)]
pub enum CacheStatus {
    Hit,
    Miss,
}
#[derive(Debug)]
pub struct Cached<T> {
    pub value: T,
    pub cache_status: CacheStatus,
}

/// Why a lookup did not find its entry.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum MissReason {
    /// Never written here (or evicted longer ago than the manifest remembers).
    Absent,
    /// A write removed it to keep the cache under its cap.
    Evicted { bytes: u64, seconds_ago: u64, cap_bytes: u64 },
    /// The same source is cached under another key: the named parts of the key differ.
    KeyDiffers(String),
    /// The manifest lists it and its file is gone (removed by something other than the cache).
    Removed,
    /// Its bytes are not what was published (size, checksum, structure); the file was removed.
    Corrupt(String),
    /// On disk but not in the manifest, and not vouched for by a sidecar written when it was published (none, one for
    /// another key, or one whose digest the bytes do not have): refused, never returned, and deleted.
    Unverified(String),
}
impl std::fmt::Display for MissReason {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Absent => f.write_str("absent"),
            Self::Evicted { bytes, seconds_ago, cap_bytes } => {
                write!(f, "evicted ({} MB, {seconds_ago} s ago, under a cap of {} GiB)", bytes / (1024 * 1024), cap_bytes / GIB)
            }
            Self::KeyDiffers(parts) => write!(f, "key differs: {parts}"),
            Self::Removed => f.write_str("removed (listed in the manifest, the file is gone)"),
            Self::Corrupt(what) => write!(f, "corrupt: {what}"),
            Self::Unverified(what) => write!(f, "unverified: not in the manifest, {what}"),
        }
    }
}
/// What a key was made of, kept with its entry so that a later miss on the same source can name the part that differs.
#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub(crate) struct About {
    /// The source, without anything that varies between keys of it: `package DRAK_Golem`, `player`.
    subject: String,
    parts: BTreeMap<String, String>,
}
impl About {
    /// A subject keyed by the format version, the exporter identity and the archive build, as every package is.
    pub fn new(subject: impl Into<String>, build: &str) -> Self {
        Self { subject: subject.into(), parts: BTreeMap::new() }
            .with("format", CACHE_FORMAT_VERSION)
            .with("exporter", EXPORTER_VERSION)
            .with("build", build)
    }
    pub fn with(mut self, name: &str, value: impl ToString) -> Self {
        self.parts.insert(name.into(), value.to_string());
        self
    }
    /// One part per field of a serialisable request (`options.lod`, `options.materials`, ...).
    pub fn fields(mut self, prefix: &str, value: &impl Serialize) -> Self {
        match serde_json::to_value(value) {
            Ok(serde_json::Value::Object(map)) => {
                for (name, value) in map {
                    self.parts.insert(format!("{prefix}.{name}"), value.to_string());
                }
            }
            Ok(other) => {
                self.parts.insert(prefix.into(), other.to_string());
            }
            Err(_) => {}
        }
        self
    }
    pub fn subject(&self) -> &str {
        &self.subject
    }
    /// The parts in which `self` (wanted) differs from `cached`.
    fn difference(&self, cached: &About) -> String {
        fn short(value: Option<&String>) -> String {
            match value {
                None => "none".into(),
                Some(v) if v.chars().count() > 72 => format!("{}…", v.chars().take(72).collect::<String>()),
                Some(v) => v.clone(),
            }
        }
        let names: BTreeSet<&String> = self.parts.keys().chain(cached.parts.keys()).collect();
        let differing: Vec<String> = names
            .into_iter()
            .filter(|name| self.parts.get(*name) != cached.parts.get(*name))
            .map(|name| format!("{name} (cached {}, wanted {})", short(cached.parts.get(name)), short(self.parts.get(name))))
            .collect();
        if differing.is_empty() { "the request itself (format, exporter, build and options are equal)".into() } else { differing.join(", ") }
    }
}
/// A lookup's outcome.
pub(crate) enum Lookup {
    /// `adopted`: the file was on disk and not in the manifest (a copied cache), and its sidecar vouched for it; it
    /// is listed now.
    Hit { bytes: Vec<u8>, adopted: bool },
    Miss(MissReason),
}

/// Layer-1 payload totals and the latest operation status; excludes manifest/lock bytes.
#[derive(Debug)]
pub struct CacheStats {
    pub bytes: u64,
    pub entries: u64,
    pub enabled: bool,
    /// The cap a write of this process evicts down to, and where it came from.
    pub cap_bytes: u64,
    pub cap_source: CapSource,
    /// Unix seconds since which used entries are pinned ([`PIN_SINCE_ENV`]).
    pub pin_since: Option<u64>,
    /// Bytes this session's writes evicted to stay under the cap.
    pub evicted_bytes: u64,
    /// Bytes by which pinned entries exceeded the cap after this session's last write (kept, by design).
    pub over_cap_bytes: u64,
    pub last_status: CacheStatus,
}

impl crate::Session {
    /// Locked cache snapshot. Missing cache/manifest reports zero; malformed
    /// manifests use the same recovery as reads and eviction. Status is unchanged.
    pub fn cache_stats(&self) -> Result<CacheStats> {
        let policy = Policy::from_env();
        let (cap_bytes, cap_source) = policy.cap(None);
        let mut stats = CacheStats {
            bytes: 0,
            entries: 0,
            enabled: self.cache.is_some(),
            cap_bytes,
            cap_source,
            pin_since: policy.pin_since.map(|ns| (ns / 1_000_000_000) as u64),
            evicted_bytes: self.cache.as_ref().map_or(0, Cache::evicted_bytes),
            over_cap_bytes: self.cache.as_ref().map_or(0, Cache::over_cap_bytes),
            last_status: self.cache_status(),
        };
        if let Some(cache) = &self.cache {
            let _lock = match cache.lock() {
                Ok(lock) => lock,
                Err(error)
                    if error
                        .downcast_ref::<std::io::Error>()
                        .is_some_and(|e| e.kind() == std::io::ErrorKind::NotFound) =>
                {
                    return Ok(stats);
                }
                Err(error) => return Err(error),
            };
            match fs::metadata(cache.root.join("manifest.json")) {
                Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(stats),
                Err(e) => return Err(e.into()),
                Ok(_) => {}
            }
            let manifest = cache.manifest()?;
            stats.entries = manifest.entries.len() as u64;
            stats.bytes = manifest.entries.values().map(|entry| entry.size).sum();
            (stats.cap_bytes, stats.cap_source) = policy.cap(manifest.needed_cap_bytes);
        }
        Ok(stats)
    }
}
#[derive(Default, Serialize, Deserialize)]
struct Manifest {
    entries: BTreeMap<String, Entry>,
    /// The cap the last run that stated one needs ([`CAP_NEED_ENV`]): the cap of processes that state nothing.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    needed_cap_bytes: Option<u64>,
    /// The most recent evictions by name ([`EVICTED_LOG`] at most): the reason of a later miss.
    #[serde(default, skip_serializing_if = "BTreeMap::is_empty")]
    evicted: BTreeMap<String, Evicted>,
    /// The cache's clock: the latest use it has handed out. A use is never earlier than the one before it
    /// ([`Manifest::tick`]), so a wall clock set back neither lowers an entry's last use nor puts a use after a pin
    /// below that pin's cutoff (cross-review round 3).
    #[serde(default)]
    clock: u128,
}
impl Manifest {
    /// The time of a use now: the wall clock, or just after the latest use handed out when the wall clock is behind
    /// it, and never before `floor`, the latest cutoff of the pins that hold (round 4: a clock set back before a run's
    /// first use would otherwise stamp that use below the run's own cutoff).
    fn tick(&mut self, floor: Option<u128>) -> Result<u128> {
        self.clock = now()?.max(self.clock.saturating_add(1)).max(floor.unwrap_or(0));
        Ok(self.clock)
    }
}
/// Where the pins of the runs in progress are kept, one file per process that has one ([`PIN_SINCE_ENV`]),
/// `<pid>-<started>.json`: every writer and every explicit eviction, whichever process it is, evicts nothing used
/// since the earliest pin of another live process. A file of their own, not a field of the manifest, so that losing
/// or rebuilding the manifest loses no pin (cross-review round 2). A pin whose process is gone is removed.
const PINS_DIR: &str = "pins";
/// One process's pin. The process is named by its id and its start time together: a reused id is another process.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
struct Pin {
    pid: u32,
    started: u64,
    /// Nanoseconds since the epoch: entries used since are kept.
    since: u128,
}
/// What vouches for a file that is on disk and not in the manifest (a package copied from another cache): written
/// atomically beside the package once the package is complete, it binds the key (the file name) to the content.
#[derive(Serialize, Deserialize)]
struct Sidecar {
    key: String,
    size: u64,
    sha256: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    about: Option<About>,
}
fn sidecar_name(name: &str) -> String {
    format!("{name}.meta")
}
/// What a query says about a process.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Process {
    /// Running, started at `started` (a unit that is the same for every reader on this machine).
    Running { started: u64 },
    /// Confirmed not running: no such process, or it has exited (a Linux zombie included).
    Gone,
    /// The query failed (access denied, an unreadable record): it may be running (cross-review round 3).
    Unknown,
}
#[cfg(test)]
thread_local! {
    /// Tests only: answers in place of the operating system for the process ids it knows (`Some`).
    static PROCESS_PROBE: std::cell::Cell<Option<fn(u32) -> Option<Process>>> = const { std::cell::Cell::new(None) };
}
fn process_state(pid: u32) -> Process {
    #[cfg(test)]
    if let Some(answer) = PROCESS_PROBE.with(|probe| probe.get()).and_then(|probe| probe(pid)) {
        return answer;
    }
    #[cfg(windows)]
    {
        use std::ffi::c_void;
        #[repr(C)]
        struct FileTime {
            low: u32,
            high: u32,
        }
        #[link(name = "kernel32")]
        unsafe extern "system" {
            fn OpenProcess(access: u32, inherit: i32, pid: u32) -> *mut c_void;
            fn GetLastError() -> u32;
            fn GetProcessTimes(process: *mut c_void, creation: *mut FileTime, exit: *mut FileTime, kernel: *mut FileTime, user: *mut FileTime) -> i32;
            fn GetExitCodeProcess(process: *mut c_void, code: *mut u32) -> i32;
            fn CloseHandle(handle: *mut c_void) -> i32;
        }
        const PROCESS_QUERY_LIMITED_INFORMATION: u32 = 0x1000;
        const STILL_ACTIVE: u32 = 259;
        // OpenProcess's answer for an id that names no process.
        const ERROR_INVALID_PARAMETER: u32 = 87;
        // SAFETY: plain Win32 calls on a handle opened and closed here, with out-pointers to locals.
        unsafe {
            let process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid);
            if process.is_null() {
                return if GetLastError() == ERROR_INVALID_PARAMETER { Process::Gone } else { Process::Unknown };
            }
            let zero = || FileTime { low: 0, high: 0 };
            let (mut creation, mut exit, mut kernel, mut user) = (zero(), zero(), zero(), zero());
            let mut code = 0u32;
            let state = if GetExitCodeProcess(process, &mut code) == 0 {
                Process::Unknown
            } else if code != STILL_ACTIVE {
                Process::Gone
            } else if GetProcessTimes(process, &mut creation, &mut exit, &mut kernel, &mut user) == 0 {
                Process::Unknown
            } else {
                Process::Running { started: (u64::from(creation.high) << 32) | u64::from(creation.low) }
            };
            CloseHandle(process);
            state
        }
    }
    #[cfg(not(windows))]
    {
        match fs::read_to_string(format!("/proc/{pid}/stat")) {
            Ok(stat) => process_from_stat(&stat),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Process::Gone,
            Err(_) => Process::Unknown,
        }
    }
}
/// A process as Linux's `/proc/<pid>/stat` describes it: field 3 its state (`Z` zombie and `X` dead are gone, round 3:
/// an exited process keeps its start time until its parent reaps it), field 22 its start time; the fields are counted
/// after the parenthesised command, which may hold spaces and parentheses.
#[cfg_attr(windows, allow(dead_code))]
fn process_from_stat(stat: &str) -> Process {
    let Some((_, rest)) = stat.rsplit_once(')') else { return Process::Unknown };
    let mut fields = rest.split_whitespace();
    match fields.next() {
        Some("Z" | "X") => Process::Gone,
        Some(_) => match fields.nth(18).and_then(|started| started.parse().ok()) {
            Some(started) => Process::Running { started },
            None => Process::Unknown,
        },
        None => Process::Unknown,
    }
}
/// This process's pin for `since`, when its start time can be read.
fn own_pin(since: u128) -> Option<Pin> {
    let pid = std::process::id();
    match process_state(pid) {
        Process::Running { started } => Some(Pin { pid, started, since }),
        _ => None,
    }
}
/// Whether a pin's process holds it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Holds {
    Yes,
    /// The query failed: kept, as if running.
    Unknown,
    /// Confirmed gone, or its id now names another process (another start time).
    No,
}
impl Pin {
    fn file_name(&self) -> String {
        format!("{}-{}.json", self.pid, self.started)
    }
    /// A pin record's process from its file name, `<pid>-<started>.json`.
    fn named(file_name: &str) -> Option<(u32, u64)> {
        let (pid, started) = file_name.strip_suffix(".json")?.split_once('-')?;
        Some((pid.parse().ok()?, started.parse().ok()?))
    }
    fn holds(pid: u32, started: u64) -> Holds {
        match process_state(pid) {
            Process::Running { started: now } if now == started => Holds::Yes,
            Process::Running { .. } | Process::Gone => Holds::No,
            Process::Unknown => Holds::Unknown,
        }
    }
}
#[derive(Serialize, Deserialize)]
struct Entry {
    size: u64,
    last_use: u128,
    checksum: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    about: Option<About>,
}
#[derive(Serialize, Deserialize)]
struct Evicted {
    size: u64,
    at: u128,
    cap: u64,
}
const EVICTED_LOG: usize = 256;

pub(crate) fn digest(bytes: &[u8]) -> String {
    format!("{:x}", Sha256::digest(bytes))
}
fn now() -> Result<u128> {
    Ok(SystemTime::now().duration_since(UNIX_EPOCH)?.as_nanos())
}
pub(crate) fn package_key(
    build: &str,
    entity: &str,
    options: &crate::DecomposedOptions,
) -> Result<String> {
    package_key_for_exporter(
        build,
        entity,
        options,
        EXPORTER_VERSION,
        CACHE_FORMAT_VERSION,
    )
}
fn package_key_for_exporter(
    build: &str,
    entity: &str,
    options: &crate::DecomposedOptions,
    exporter: &str,
    version: u32,
) -> Result<String> {
    Ok(digest(&serde_json::to_vec(&(
        version, exporter, build, entity, options,
    ))?))
}
fn entry_name(name: &str) -> bool {
    matches!(
        Path::new(name).components().next(),
        Some(Component::Normal(_))
    ) && Path::new(name).components().count() == 1
        && !name.starts_with('.')
        && (name.ends_with(".tar") || name.ends_with(".bin"))
}
fn remove_if_present(path: &Path) -> Result<()> {
    match fs::remove_file(path) {
        Ok(()) => Ok(()),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(()),
        Err(e) => Err(e.into()),
    }
}

pub(crate) struct Cache {
    root: PathBuf,
    /// Bytes the writes of this handle evicted to stay under the cap.
    evicted: AtomicU64,
    /// Bytes by which pinned entries exceeded the cap after this handle's last write.
    over_cap: AtomicU64,
}
impl Cache {
    /// The exclusive cache lock. A wait of more than ten seconds is said on stderr (PIPE-11): another process holds it
    /// for a whole lookup or write, which for a large package is long, and a hung one would otherwise look like work.
    fn lock(&self) -> Result<fs::File> {
        let file = fs::OpenOptions::new()
            .read(true)
            .write(true)
            .create(true)
            .truncate(false)
            .open(self.root.join(".lock"))?;
        let started = Instant::now();
        loop {
            match file.try_lock() {
                Ok(()) => return Ok(file),
                Err(fs::TryLockError::WouldBlock) if started.elapsed() < LOCK_PATIENCE => {
                    std::thread::sleep(Duration::from_millis(25));
                }
                Err(fs::TryLockError::WouldBlock) => break,
                Err(fs::TryLockError::Error(e)) => return Err(e.into()),
            }
        }
        eprintln!(
            "cache: waiting for the cache lock at {} (another process is reading or writing the cache)",
            self.root.join(".lock").display()
        );
        file.lock()?;
        eprintln!("cache: got the cache lock after {:.0} s", started.elapsed().as_secs_f64());
        Ok(file)
    }
    pub fn new(root: &Path) -> Result<Self> {
        fs::create_dir_all(root)?;
        let cache = Self {
            root: root.to_owned(),
            evicted: AtomicU64::new(0),
            over_cap: AtomicU64::new(0),
        };
        let _lock = cache.lock()?;
        cache.remove_orphans()?;
        Ok(cache)
    }
    fn remove_orphans(&self) -> Result<u64> {
        let mut removed = 0;
        for entry in fs::read_dir(&self.root)? {
            let entry = entry?;
            if entry.file_name().to_string_lossy().starts_with(".tmp")
                && entry.file_type()?.is_file()
            {
                removed += entry.metadata()?.len();
                fs::remove_file(entry.path())?;
            }
        }
        Ok(removed)
    }
    /// The sidecar published with `name`: `None` when there is none or it does not parse, an error when it cannot be
    /// read (round 4: a file another process holds; nothing is deleted on that account, the operation fails instead).
    fn sidecar(&self, name: &str) -> Result<Option<Sidecar>> {
        match fs::read(self.root.join(sidecar_name(name))) {
            Ok(bytes) => Ok(serde_json::from_slice(&bytes).ok()),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(None),
            Err(e) => Err(anyhow::Error::from(e).context(format!("reading the sidecar of {name}"))),
        }
    }
    /// Removes an entry's file and its sidecar.
    fn remove_files(&self, name: &str) -> Result<()> {
        remove_if_present(&self.root.join(name))?;
        remove_if_present(&self.root.join(sidecar_name(name)))
    }
    fn manifest(&self) -> Result<Manifest> {
        match fs::read(self.root.join("manifest.json")) {
            Ok(bytes) => {
                if let Ok(manifest) = serde_json::from_slice::<Manifest>(&bytes) {
                    if manifest.entries.keys().all(|n| entry_name(n))
                        && manifest
                            .entries
                            .values()
                            .try_fold(0u64, |sum, e| sum.checked_add(e.size))
                            .is_some()
                    {
                        return Ok(manifest);
                    }
                }
            }
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {}
            Err(e) => return Err(e.into()),
        }
        // Recover only cache-owned regular files that their sidecar vouches for (its key is the file's name, its
        // size and digest are the file's): a broken manifest is never trusted, and neither is a file's mere presence.
        // Approximate last use comes from the file. A file without such a sidecar is deleted (round 3): unverifiable,
        // such as a package whose publication stopped before its sidecar.
        //
        // The pins are not in the manifest and survive it (`PINS_DIR`). But a file's modification time is when it was
        // written, not when a run in progress last read it: while any pin holds, a recovered entry counts as used now
        // and no earlier than any holding pin's cutoff, so nothing such a run may have used becomes evictable
        // (cross-review rounds 2 and 3). Afterwards it ages as any entry does.
        let held = self.holding_pins(false, None)?.into_iter().map(|(_, pin)| pin.since).max();
        let recovered_at = match held {
            Some(since) => Some(now()?.max(since)),
            None => None,
        };
        let mut manifest = Manifest::default();
        for entry in fs::read_dir(&self.root)? {
            let entry = entry?;
            let name = entry.file_name().to_string_lossy().into_owned();
            if !entry_name(&name) || !entry.file_type()?.is_file() {
                continue;
            }
            let Some(sidecar) = self.sidecar(&name)? else {
                self.discard(&name);
                continue;
            };
            let metadata = entry.metadata()?;
            if sidecar.key != name || sidecar.size != metadata.len() {
                self.discard(&name);
                continue;
            }
            let mut file = fs::File::open(entry.path())?;
            let mut hasher = Sha256::new();
            let mut chunk = [0; 64 * 1024];
            loop {
                let n = file.read(&mut chunk)?;
                if n == 0 {
                    break;
                }
                hasher.update(&chunk[..n]);
            }
            let checksum = format!("{hasher:x}", hasher = hasher.finalize());
            if checksum != sidecar.sha256 {
                drop(file);
                self.discard(&name);
                continue;
            }
            manifest.entries.insert(
                name,
                Entry {
                    size: metadata.len(),
                    last_use: recovered_at
                        .unwrap_or(0)
                        .max(metadata.modified()?.duration_since(UNIX_EPOCH)?.as_nanos()),
                    checksum,
                    about: sidecar.about,
                },
            );
        }
        manifest.clock = manifest.entries.values().map(|entry| entry.last_use).max().unwrap_or(0);
        self.save_manifest(&manifest)?;
        Ok(manifest)
    }
    /// Best effort, under the lock: deletes a file the cache cannot vouch for and its sidecar. A file still being
    /// copied in may refuse (Windows); the next lookup, write or eviction tries again.
    fn discard(&self, name: &str) {
        let _ = fs::remove_file(self.root.join(name));
        let _ = fs::remove_file(self.root.join(sidecar_name(name)));
    }
    /// Under the lock, before an eviction: every entry file on disk is listed or goes (round 3). An unlisted file whose
    /// sidecar names it and records its size is listed with the sidecar's digest, which its next lookup checks (a
    /// publication that stopped after its sidecar, or a copy with its sidecar); any other is unverifiable and deleted
    /// (a publication that stopped between the package and its sidecar), so an eviction can always reclaim the space.
    /// A sidecar whose file is gone goes too.
    fn reconcile_unlisted(&self, manifest: &mut Manifest) -> Result<()> {
        for entry in fs::read_dir(&self.root)? {
            let entry = entry?;
            let name = entry.file_name().to_string_lossy().into_owned();
            if !entry.file_type()?.is_file() {
                continue;
            }
            if let Some(file) = name.strip_suffix(".meta") {
                if entry_name(file) && !self.root.join(file).exists() {
                    remove_if_present(&entry.path())?;
                }
                continue;
            }
            if !entry_name(&name) || manifest.entries.contains_key(&name) {
                continue;
            }
            let size = entry.metadata()?.len();
            match self.sidecar(&name)? {
                Some(sidecar) if sidecar.key == name && sidecar.size == size => {
                    let last_use = entry.metadata()?.modified()?.duration_since(UNIX_EPOCH)?.as_nanos().min(manifest.clock);
                    manifest.entries.insert(name, Entry { size, last_use, checksum: sidecar.sha256, about: sidecar.about });
                }
                _ => self.discard(&name),
            }
        }
        Ok(())
    }
    fn save_manifest(&self, manifest: &Manifest) -> Result<()> {
        atomic_write(
            &self.root.join("manifest.json"),
            &serde_json::to_vec_pretty(manifest)?,
        )
    }
    pub fn remove(&self, name: &str) -> Result<()> {
        let _lock = self.lock()?;
        let mut manifest = self.manifest()?;
        self.remove_files(name)?;
        manifest.entries.remove(name);
        self.save_manifest(&manifest)
    }
    /// The pin records: each file's path, the process its name gives (`None`: not a pin record's name, such as a
    /// temporary file a crash left) and the pin it holds (`None`: unreadable or malformed).
    fn pin_files(&self) -> Result<Vec<(PathBuf, Option<(u32, u64)>, Option<Pin>)>> {
        let entries = match fs::read_dir(self.root.join(PINS_DIR)) {
            Ok(entries) => entries,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(Vec::new()),
            Err(e) => return Err(e.into()),
        };
        let mut pins = Vec::new();
        for entry in entries {
            let entry = entry?;
            if entry.file_type()?.is_file() {
                let named = Pin::named(&entry.file_name().to_string_lossy());
                let pin = fs::read(entry.path())
                    .ok()
                    .and_then(|bytes| serde_json::from_slice::<Pin>(&bytes).ok())
                    .filter(|pin| Some((pin.pid, pin.started)) == named);
                pins.push((entry.path(), named, pin));
            }
        }
        Ok(pins)
    }
    /// The pins that hold: those whose process runs, and those whose process cannot be queried (round 3: only a
    /// confirmed exit or a reused id drops a pin). A record that cannot be read holds everything (cutoff 0) while
    /// its process may run, its cutoff being unknown. With `prune`, the records that do not hold are removed (under
    /// the lock), and so are files that are not pin records at all. `own` is left out: the caller handles it.
    fn holding_pins(&self, prune: bool, own: Option<u32>) -> Result<Vec<(PathBuf, Pin)>> {
        let mut holding = Vec::new();
        for (path, named, pin) in self.pin_files()? {
            let Some((pid, started)) = named else {
                if prune {
                    remove_if_present(&path)?;
                }
                continue;
            };
            if Some(pid) == own {
                holding.push((path, pin.unwrap_or(Pin { pid, started, since: 0 })));
                continue;
            }
            match Pin::holds(pid, started) {
                Holds::Yes | Holds::Unknown => holding.push((path, pin.unwrap_or(Pin { pid, started, since: 0 }))),
                Holds::No if prune => remove_if_present(&path)?,
                Holds::No => {}
            }
        }
        Ok(holding)
    }
    /// Under the lock: removes the pins that no longer hold, puts this process's pin on record when it has one (and
    /// takes it off when it has none), and returns the pins that hold, this process's included.
    ///
    /// Pinning disabled (no `SCVIEWER_CACHE_PIN_SINCE`) and a start time that cannot be read are kept apart (round 4):
    /// with a pin and an unreadable start time, this process's records stay as they are and hold; with no record to
    /// keep, the operation fails rather than run unprotected.
    fn sync_pins(&self, policy: &Policy) -> Result<Vec<Pin>> {
        let own_pid = std::process::id();
        // `None`: pinning disabled; `Some(None)`: pinned, its start time unknown.
        let own = policy.pin_since.map(own_pin);
        let mut holding = Vec::new();
        let mut own_on_record = false;
        for (path, pin) in self.holding_pins(true, Some(own_pid))? {
            if pin.pid != own_pid {
                holding.push(pin);
                continue;
            }
            match own {
                // This process's record is what its environment says now: its one pin, or none.
                Some(Some(own)) if pin == own => own_on_record = true,
                // Its start time cannot be read: a record of this process is kept as it is, and holds.
                Some(None) => {
                    own_on_record = true;
                    holding.push(pin);
                }
                _ => remove_if_present(&path)?,
            }
        }
        match own {
            Some(Some(own)) => {
                if !own_on_record {
                    atomic_write(&self.root.join(PINS_DIR).join(own.file_name()), &serde_json::to_vec(&own)?)?;
                }
                holding.push(own);
            }
            Some(None) if !own_on_record => {
                anyhow::bail!("cache: this process has a pin ({PIN_SINCE_ENV}) and its start time cannot be read, so the pin cannot be put on record")
            }
            _ => {}
        }
        Ok(holding)
    }
    /// The entry's bytes, or `None` on a miss ([`Cache::lookup`] says why).
    #[cfg(test)]
    pub fn read(&self, name: &str) -> Result<Option<Vec<u8>>> {
        Ok(match self.lookup(name, None)? {
            Lookup::Hit { bytes, .. } => Some(bytes),
            Lookup::Miss(_) => None,
        })
    }
    /// The entry's bytes when they are what was published, else why not. `about` describes the key wanted: a miss on
    /// a source cached under another key names the parts that differ.
    ///
    /// A file that is on disk but not in the manifest (a package copied from another cache; PIPE-3) is adopted only
    /// when the sidecar published with it vouches for it: the sidecar names this key, and the file has the size and
    /// the SHA-256 the sidecar recorded when the package was complete. A file's structure is no evidence (a copy that
    /// has its length and not yet its payload, or a whole package under another key's name, both look like packages),
    /// so anything else is refused, reported ([`MissReason::Unverified`]) and deleted (round 3: it was unverifiable).
    pub fn lookup(&self, name: &str, about: Option<&About>) -> Result<Lookup> {
        self.lookup_with(name, about, &Policy::from_env())
    }
    fn lookup_with(&self, name: &str, about: Option<&About>, policy: &Policy) -> Result<Lookup> {
        let _lock = self.lock()?;
        // This process's pin is on record from its first lookup: what it reads from here on is kept by every writer.
        // Before the manifest is read, so that a manifest rebuilt here already knows of it.
        let floor = self.sync_pins(policy)?.iter().map(|pin| pin.since).max();
        let mut manifest = self.manifest()?;
        let path = self.root.join(name);
        let bytes = match fs::read(&path) {
            Ok(bytes) => bytes,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
                let listed = manifest.entries.remove(name).is_some();
                if listed {
                    self.save_manifest(&manifest)?;
                }
                return Ok(Lookup::Miss(Self::reason_without_file(&manifest, name, about, listed)?));
            }
            Err(e) => return Err(e.into()),
        };
        let size = bytes.len() as u64;
        let miss = match manifest.entries.get_mut(name) {
            Some(entry) if entry.size != size => {
                MissReason::Corrupt(format!("{size} bytes on disk, {} in the manifest", entry.size))
            }
            Some(entry) if entry.checksum != digest(&bytes) => MissReason::Corrupt("the checksum differs from the manifest's".to_owned()),
            Some(_) => {
                let at = manifest.tick(floor)?;
                let entry = manifest.entries.get_mut(name).expect("listed");
                entry.last_use = entry.last_use.max(at);
                self.save_manifest(&manifest)?;
                return Ok(Lookup::Hit { bytes, adopted: false });
            }
            None => match self.sidecar(name)? {
                None => MissReason::Unverified("and no sidecar vouches for it".to_owned()),
                Some(sidecar) if sidecar.key != name => MissReason::Unverified("and its sidecar is another key's".to_owned()),
                Some(sidecar) if sidecar.size != size => {
                    MissReason::Unverified(format!("and it has {size} bytes of the {} its sidecar records", sidecar.size))
                }
                Some(sidecar) if sidecar.sha256 != digest(&bytes) => {
                    MissReason::Unverified("and its content is not what its sidecar records".to_owned())
                }
                Some(sidecar) => {
                    let last_use = manifest.tick(floor)?;
                    manifest.entries.insert(
                        name.into(),
                        Entry { size, last_use, checksum: sidecar.sha256, about: sidecar.about.or_else(|| about.cloned()) },
                    );
                    manifest.evicted.remove(name);
                    self.save_manifest(&manifest)?;
                    return Ok(Lookup::Hit { bytes, adopted: true });
                }
            },
        };
        // A listed entry that is not what was published goes, and so does an unlisted file no sidecar vouches for.
        drop(bytes);
        if manifest.entries.remove(name).is_some() {
            self.remove_files(name)?;
            self.save_manifest(&manifest)?;
        } else {
            self.discard(name);
        }
        Ok(Lookup::Miss(miss))
    }
    /// Why `name` has no file: evicted, removed behind the cache's back, cached under another key, or never here.
    fn reason_without_file(manifest: &Manifest, name: &str, about: Option<&About>, listed: bool) -> Result<MissReason> {
        if let Some(evicted) = manifest.evicted.get(name) {
            return Ok(MissReason::Evicted {
                bytes: evicted.size,
                seconds_ago: (now()?.saturating_sub(evicted.at) / 1_000_000_000) as u64,
                cap_bytes: evicted.cap,
            });
        }
        if listed {
            return Ok(MissReason::Removed);
        }
        let other = about.and_then(|wanted| {
            manifest
                .entries
                .values()
                .filter(|entry| entry.about.as_ref().is_some_and(|a| a.subject == wanted.subject))
                .max_by_key(|entry| entry.last_use)
                .and_then(|entry| entry.about.as_ref())
                .map(|cached| wanted.difference(cached))
        });
        Ok(other.map_or(MissReason::Absent, MissReason::KeyDiffers))
    }
    pub fn write(&self, name: &str, bytes: &[u8]) -> Result<()> {
        self.write_about(name, bytes, None)
    }
    /// Publishes the entry (with what its key was made of) and evicts down to the cap in effect.
    pub fn write_about(&self, name: &str, bytes: &[u8], about: Option<&About>) -> Result<()> {
        self.write_with(name, bytes, about, &Policy::from_env())
    }
    /// Bytes this handle's writes have evicted.
    pub fn evicted_bytes(&self) -> u64 {
        self.evicted.load(Ordering::Relaxed)
    }
    /// Bytes by which pinned entries exceeded the cap after this handle's last write.
    pub fn over_cap_bytes(&self) -> u64 {
        self.over_cap.load(Ordering::Relaxed)
    }
    fn write_with(&self, name: &str, bytes: &[u8], about: Option<&About>, policy: &Policy) -> Result<()> {
        let _lock = self.lock()?;
        let pins = self.sync_pins(policy)?;
        let mut manifest = self.manifest()?;
        let checksum = digest(bytes);
        // The package first, whole, under its final name (temporary file, then rename); only then its sidecar, the
        // same way. A sidecar therefore never exists beside a package that is not complete, here or in a copy that
        // keeps this order; a copy in any other order is refused until both files are whole.
        remove_if_present(&self.root.join(sidecar_name(name)))?;
        atomic_write(&self.root.join(name), bytes)?;
        let sidecar = Sidecar { key: name.into(), size: bytes.len() as u64, sha256: checksum.clone(), about: about.cloned() };
        atomic_write(&self.root.join(sidecar_name(name)), &serde_json::to_vec_pretty(&sidecar)?)?;
        let last_use = manifest.tick(pins.iter().map(|pin| pin.since).max())?;
        manifest.entries.insert(name.into(), Entry { size: bytes.len() as u64, last_use, checksum, about: about.cloned() });
        manifest.evicted.remove(name);
        // A run that states its need leaves it for the processes after it (a test, the viewer), whose default
        // would otherwise trim what the run just prepared.
        if policy.need.is_some() {
            manifest.needed_cap_bytes = policy.need;
        }
        self.reconcile_unlisted(&mut manifest)?;
        self.save_manifest(&manifest)?;
        // Only entries the cap pushed out count: orphaned temporary files of another process are not evictions.
        self.remove_orphans()?;
        let (cap, _) = policy.cap(manifest.needed_cap_bytes);
        // Every live run's pin holds against this write, whichever process this is; this process's own holds even
        // when it could not be put on record.
        let pin = pins.iter().map(|pin| pin.since).chain(policy.pin_since).min();
        let (evicted, over_cap) = self.evict_entries_locked(&mut manifest, cap, pin)?;
        self.evicted.fetch_add(evicted, Ordering::Relaxed);
        self.over_cap.store(over_cap, Ordering::Relaxed);
        Ok(())
    }
    #[cfg(test)]
    fn write_capped(&self, name: &str, bytes: &[u8], cap: u64) -> Result<()> {
        self.write_with(name, bytes, None, &Policy { override_cap: Some(cap), ..Policy::default() })
    }
    /// The caller's own eviction (`sc_cache_evict`) down to `cap`: the pins of other live processes hold against it
    /// as against any write (a running prep keeps what it has used, whatever the cap asked for); this process's own
    /// pin does not, the request being its own. There is no eviction that ignores another run's pin.
    pub fn evict(&self, cap: u64) -> Result<u64> {
        self.evict_with(cap, &Policy::from_env())
    }
    fn evict_with(&self, cap: u64, policy: &Policy) -> Result<u64> {
        let _lock = self.lock()?;
        let own_pid = std::process::id();
        let pin = self.sync_pins(policy)?.iter().filter(|pin| pin.pid != own_pid).map(|pin| pin.since).min();
        let mut manifest = self.manifest()?;
        self.reconcile_unlisted(&mut manifest)?;
        Ok(self.remove_orphans()? + self.evict_entries_locked(&mut manifest, cap, pin)?.0)
    }
    /// Removes least recently used entries, never one used since `pin_since`, until the manifest's total is within
    /// `cap`; returns the bytes removed and the bytes still over the cap (pinned entries only).
    fn evict_entries_locked(&self, manifest: &mut Manifest, cap: u64, pin_since: Option<u128>) -> Result<(u64, u64)> {
        let mut removed = 0;
        let mut entries: Vec<_> = manifest
            .entries
            .iter()
            .map(|(k, v)| (k.clone(), v.last_use, v.size))
            .collect();
        entries.sort_by_key(|e| e.1);
        let mut total: u64 = entries.iter().map(|e| e.2).sum();
        let at = now()?;
        for (name, last_use, size) in entries {
            if total <= cap {
                break;
            }
            if pin_since.is_some_and(|pin| last_use >= pin) {
                continue;
            }
            self.remove_files(&name)?;
            total -= size;
            removed += size;
            manifest.entries.remove(&name);
            manifest.evicted.insert(name, Evicted { size, at, cap });
        }
        while manifest.evicted.len() > EVICTED_LOG {
            let oldest = manifest.evicted.iter().min_by_key(|(_, e)| e.at).map(|(name, _)| name.clone());
            match oldest {
                Some(name) => manifest.evicted.remove(&name),
                None => break,
            };
        }
        self.save_manifest(manifest)?;
        Ok((removed, total.saturating_sub(cap)))
    }
}
const LOCK_PATIENCE: Duration = Duration::from_secs(10);
pub(crate) fn atomic_write(path: &Path, bytes: &[u8]) -> Result<()> {
    use std::io::Write;
    let parent = path
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    fs::create_dir_all(parent)?;
    let mut file = tempfile::NamedTempFile::new_in(parent)?;
    file.write_all(bytes)?;
    file.as_file().sync_all()?;
    file.persist(path)?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    fn package(payload: &[u8]) -> Vec<u8> {
        use starbreaker_3d::{DecomposedExport, ExportedFile, ExportedFileKind};
        crate::package::to_tar(DecomposedExport {
            files: vec![
                ExportedFile { relative_path: "Packages/a/scene.json".into(), bytes: b"{}".to_vec(), kind: ExportedFileKind::PackageManifest },
                ExportedFile { relative_path: "Data/a.glb".into(), bytes: payload.to_vec(), kind: ExportedFileKind::MeshAsset },
            ],
            ..Default::default()
        })
        .unwrap()
    }
    /// Sets an entry's last use (clock ticks are too coarse to order two writes of one test).
    fn used_at(cache: &Cache, name: &str, at: u128) {
        let mut manifest = cache.manifest().unwrap();
        manifest.entries.get_mut(name).unwrap().last_use = at;
        cache.save_manifest(&manifest).unwrap();
    }
    fn miss(cache: &Cache, name: &str, about: Option<&About>) -> MissReason {
        match cache.lookup(name, about).unwrap() {
            Lookup::Miss(reason) => reason,
            Lookup::Hit { .. } => panic!("{name} is a hit"),
        }
    }
    #[test]
    fn format_version_changes_package_key() {
        let options = crate::DecomposedOptions::default();
        let key = |version| {
            package_key_for_exporter("build", "entity", &options, EXPORTER_VERSION, version)
                .unwrap()
        };
        assert_eq!(
            package_key("build", "entity", &options).unwrap(),
            key(CACHE_FORMAT_VERSION)
        );
        assert_ne!(key(CACHE_FORMAT_VERSION), key(CACHE_FORMAT_VERSION + 1));
        assert_ne!(key(CACHE_FORMAT_VERSION), key(CACHE_FORMAT_VERSION - 1));
    }
    #[test]
    fn cache_keys_separate_builds_options_entities_and_version() {
        let o = crate::DecomposedOptions::default();
        let a = package_key("build-a", "entity", &o).unwrap();
        assert_ne!(a, package_key("build-b", "entity", &o).unwrap());
        assert_ne!(a, package_key("build-a", "other", &o).unwrap());
        let mut b = o.clone();
        b.geometry.lod += 1;
        assert_ne!(a, package_key("build-a", "entity", &b).unwrap());
        let mut b = o.clone();
        b.geometry.include_animations = false;
        assert_ne!(a, package_key("build-a", "entity", &b).unwrap());
        let mut b = o.clone();
        b.geometry.default_animation_tags = vec!["synthetic_tag".into()];
        assert_ne!(a, package_key("build-a", "entity", &b).unwrap());
    }
    #[test]
    fn exporter_revision_and_dirty_flag_change_package_keys() {
        let options = crate::DecomposedOptions::default();
        let key = |identity: &str| {
            package_key_for_exporter("build", "entity", &options, identity, CACHE_FORMAT_VERSION)
                .unwrap()
        };
        assert_ne!(key("revision-a:dirty=false"), key("revision-b:dirty=false"));
        assert_ne!(key("revision-a:dirty=false"), key("revision-a:dirty=true"));
        // PIPE-6: two states of a dirty tree, and two states of the scviewer-core sources, are different keys.
        use crate::exporter_identity::identity;
        assert_ne!(key(&identity("r", Some("0001"), "c")), key(&identity("r", Some("0002"), "c")));
        assert_ne!(key(&identity("r", None, "c1")), key(&identity("r", None, "c2")));
    }
    /// The prep package's key is the key of the export the prep commandlet asks for. The pack writer's own option set
    /// (no materials, no lights) is another key: two cache entries per source for as long as PIPE-1 is held back.
    #[test]
    fn the_prep_package_has_the_editor_exports_key() {
        let prep = crate::DecomposedOptions::prep();
        let editor = crate::DecomposedOptions::default(); // `sc_default_options`; the commandlet sets LOD 0 and mip 0
        assert_eq!(package_key("build", "entity", &prep).unwrap(), package_key("build", "entity", &editor).unwrap());
        assert_eq!(
            crate::environment_key("build", "Data/a.socpak", &prep).unwrap(),
            crate::environment_key("build", "data\\A.socpak", &editor).unwrap()
        );
        let mut writer = crate::DecomposedOptions::default();
        writer.geometry.materials = crate::Materials::None;
        writer.geometry.lights = false;
        assert_ne!(package_key("build", "entity", &writer).unwrap(), package_key("build", "entity", &prep).unwrap());
    }
    #[test]
    fn same_length_corruption_is_a_miss() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("package.tar", b"good").unwrap();
        fs::write(dir.path().join("package.tar"), b"evil").unwrap();
        assert!(matches!(miss(&c, "package.tar", None), MissReason::Corrupt(why) if why.contains("checksum")));
        assert!(!dir.path().join("package.tar").exists());
        assert_eq!(miss(&c, "package.tar", None), MissReason::Absent);
    }
    #[test]
    fn truncated_entry_is_removed_and_reported_as_a_miss() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("package.tar", b"complete package").unwrap();
        fs::write(dir.path().join("package.tar"), b"truncated").unwrap();
        assert!(matches!(miss(&c, "package.tar", None), MissReason::Corrupt(why) if why.contains("9 bytes on disk, 16 in the manifest")));
        assert!(!dir.path().join("package.tar").exists());
        assert!(c.read("package.tar").unwrap().is_none());
    }
    /// A package as another cache published it: the file and its sidecar, to copy from.
    fn published(name: &str, bytes: &[u8]) -> (tempfile::TempDir, PathBuf, PathBuf) {
        let source = tempfile::tempdir().unwrap();
        let about = About::new("package Ship", "build-1");
        Cache::new(source.path()).unwrap().write_about(name, bytes, Some(&about)).unwrap();
        let (package, sidecar) = (source.path().join(name), source.path().join(sidecar_name(name)));
        assert!(package.is_file() && sidecar.is_file());
        (source, package, sidecar)
    }
    /// PIPE-3 (cross-review round 1): a package copied into a cache whose manifest does not list it is adopted only
    /// when the sidecar published with it vouches for it: this key, this size, this digest.
    #[test]
    fn an_unlisted_package_is_adopted_only_with_its_sidecar() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("other.tar", b"something else").unwrap(); // a valid manifest that lists none of the copies
        let tar = package(&[7; 3000]);
        let (_source, package_file, sidecar_file) = published("key-a.tar", &tar);
        let copy = |from: &Path, to: &str| fs::copy(from, dir.path().join(to)).unwrap();
        let unverified = |name: &str, why: &str| {
            let reason = miss(&c, name, None);
            assert!(matches!(&reason, MissReason::Unverified(text) if text.contains(why)), "{name}: {reason}");
            assert!(!c.manifest().unwrap().entries.contains_key(name), "{name} is listed");
            // Refused, reported and deleted with its sidecar (round 3: unverifiable, it could only take space).
            assert!(!dir.path().join(name).exists() && !dir.path().join(sidecar_name(name)).exists(), "{name} kept");
        };

        // 1. A well-formed package with no sidecar: its structure proves nothing about its content or its key.
        copy(&package_file, "bare.tar");
        unverified("bare.tar", "no sidecar");

        // 2. A copy that has its full length and its headers and not yet all of its payload, with the sidecar
        //    already there: still a well-formed tar, and not the bytes that were published.
        let mut partial = tar.clone();
        let payload = partial.len() - 1024 - 3072 + 1500; // inside the second entry's 3 000 bytes
        partial[payload..payload + 1000].fill(0);
        crate::package::validate_tar(&partial).unwrap();
        fs::write(dir.path().join("key-a.tar"), &partial).unwrap();
        copy(&sidecar_file, &sidecar_name("key-a.tar"));
        unverified("key-a.tar", "not what its sidecar records");
        // Shorter than published.
        fs::write(dir.path().join("key-a.tar"), &tar[..tar.len() - 512]).unwrap();
        copy(&sidecar_file, &sidecar_name("key-a.tar"));
        unverified("key-a.tar", "bytes of the");

        // 3. A whole, valid package under another key's file name, with its own sidecar renamed along.
        copy(&package_file, "key-b.tar");
        copy(&sidecar_file, &sidecar_name("key-b.tar"));
        unverified("key-b.tar", "another key's");

        // 4. The valid copy with its sidecar: adopted, with the digest and the key description that were published.
        copy(&package_file, "key-a.tar");
        copy(&sidecar_file, &sidecar_name("key-a.tar"));
        match c.lookup("key-a.tar", None).unwrap() {
            Lookup::Hit { bytes, adopted } => {
                assert_eq!(bytes, tar);
                assert!(adopted);
            }
            Lookup::Miss(reason) => panic!("{reason}"),
        }
        let manifest = c.manifest().unwrap();
        let entry = &manifest.entries["key-a.tar"];
        assert_eq!((entry.size, entry.checksum.as_str()), (tar.len() as u64, digest(&tar).as_str()));
        assert_eq!(entry.about.as_ref().map(About::subject), Some("package Ship"));
        // Listed now: an ordinary hit, and it counts towards the cap like any entry; eviction takes its sidecar too.
        assert!(matches!(c.lookup("key-a.tar", None).unwrap(), Lookup::Hit { adopted: false, .. }));
        assert_eq!(c.evict(0).unwrap(), tar.len() as u64 + 14);
        assert!(!dir.path().join("key-a.tar").exists() && !dir.path().join(sidecar_name("key-a.tar")).exists());
        // The same rule for an index or a catalogue.
        fs::write(dir.path().join("clips.x.bin"), b"anything").unwrap();
        unverified("clips.x.bin", "no sidecar");
    }
    /// A lost manifest is rebuilt from the files their sidecars vouch for, and from no others.
    #[test]
    fn manifest_recovery_lists_only_what_a_sidecar_vouches_for() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("good.tar", b"published here").unwrap();
        c.write("changed.tar", b"published here too").unwrap();
        fs::write(dir.path().join("changed.tar"), b"then changed on disk").unwrap();
        fs::write(dir.path().join("bare.tar"), b"never published").unwrap();
        fs::remove_file(dir.path().join("manifest.json")).unwrap();
        assert_eq!(c.manifest().unwrap().entries.keys().collect::<Vec<_>>(), ["good.tar"]);
        assert_eq!(c.read("good.tar").unwrap().unwrap(), b"published here");
        // What no sidecar vouches for is deleted by the rebuild (round 3).
        assert!(!dir.path().join("changed.tar").exists() && !dir.path().join("bare.tar").exists());
    }
    /// Cross-review round 3, finding 4: a publication that stopped between the package's rename into place and its
    /// sidecar leaves a final-name file nothing vouches for. The next write or eviction deletes it (so the space can
    /// always be reclaimed, even when its key is never asked for again), and so do a lookup and a rebuild; one that
    /// stopped after its sidecar is listed and served after its check.
    #[test]
    fn an_interrupted_publication_never_strands_its_file() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("a.tar", b"published").unwrap();
        // Stopped before the sidecar: the package is whole under its final name, and nothing else happened.
        let stranded = |name: &str| atomic_write(&dir.path().join(name), b"payload, renamed into place").unwrap();
        stranded("b.tar");
        c.write("c.tar", b"another").unwrap();
        assert!(!dir.path().join("b.tar").exists(), "a write reclaims it");
        stranded("d.tar");
        assert_eq!(c.evict(u64::MAX).unwrap(), 0, "an eviction reclaims it (no listed entry evicted)");
        assert!(!dir.path().join("d.tar").exists());
        stranded("e.tar");
        assert!(matches!(miss(&c, "e.tar", None), MissReason::Unverified(_)));
        assert!(!dir.path().join("e.tar").exists(), "a lookup deletes it");
        stranded("f.tar");
        fs::remove_file(dir.path().join("manifest.json")).unwrap();
        assert_eq!(names(&c), ["a.tar", "c.tar"]);
        assert!(!dir.path().join("f.tar").exists(), "a rebuild deletes it");
        // Stopped after the sidecar, before the manifest: listed at the next write, served after its check.
        let (_source, package_file, sidecar_file) = published("g.tar", b"whole");
        fs::copy(&package_file, dir.path().join("g.tar")).unwrap();
        fs::copy(&sidecar_file, dir.path().join(sidecar_name("g.tar"))).unwrap();
        // A sidecar whose file is gone goes too.
        fs::write(dir.path().join(sidecar_name("h.tar")), b"{}").unwrap();
        c.write("i.tar", b"third").unwrap();
        assert_eq!(names(&c), ["a.tar", "c.tar", "g.tar", "i.tar"]);
        assert!(!dir.path().join(sidecar_name("h.tar")).exists());
        assert!(matches!(c.lookup("g.tar", None).unwrap(), Lookup::Hit { adopted: false, .. }));
    }
    /// Another process standing in for a run in progress: one process, no shell around it and none of this test's
    /// handles, so killing it leaves nothing behind.
    fn stand_in() -> std::process::Child {
        use std::process::{Command, Stdio};
        #[cfg(windows)]
        let mut run = Command::new("ping");
        #[cfg(windows)]
        run.args(["-n", "120", "127.0.0.1"]);
        #[cfg(not(windows))]
        let mut run = Command::new("sleep");
        #[cfg(not(windows))]
        run.arg("120");
        run.stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).spawn().unwrap()
    }
    /// Puts `child`'s pin for `since` on record, as that process would; returns it.
    fn pin_of(c: &Cache, child: &std::process::Child, since: u128) -> Pin {
        let Process::Running { started } = process_state(child.id()) else { panic!("the child is not running") };
        let pin = Pin { pid: child.id(), started, since };
        put_pin(c, pin);
        pin
    }
    fn put_pin(c: &Cache, pin: Pin) {
        atomic_write(&c.root.join(PINS_DIR).join(pin.file_name()), &serde_json::to_vec(&pin).unwrap()).unwrap();
    }
    /// The pins on record, in a stable order.
    fn pins(c: &Cache) -> Vec<Pin> {
        let mut pins: Vec<Pin> = c.pin_files().unwrap().into_iter().filter_map(|(_, _, pin)| pin).collect();
        pins.sort_by_key(|pin| (pin.pid, pin.started, pin.since));
        pins
    }
    fn names(c: &Cache) -> Vec<String> {
        c.manifest().unwrap().entries.keys().cloned().collect()
    }
    fn kill(mut child: std::process::Child) {
        child.kill().unwrap();
        child.wait().unwrap();
    }
    /// Cross-review round 1, finding 3: a run's pin is on record in the cache, so a write by any other process keeps
    /// what the run used; the pin goes when its process does, and a reused process id is not that process.
    #[test]
    fn a_live_runs_pin_holds_against_another_process_and_goes_when_it_dies() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        for name in ["before.tar", "used-by-a.tar"] {
            c.write(name, b"1234").unwrap();
        }
        used_at(&c, "before.tar", 10);
        used_at(&c, "used-by-a.tar", 30);
        // Run A: another process, alive, that began at 25 and has used the second entry.
        let a = stand_in();
        let pin = pin_of(&c, &a, 25);
        // A stale pin under a live process id: the id of a process that is running, with another start time.
        put_pin(&c, Pin { started: pin.started.wrapping_add(1), since: 0, ..pin });

        // Process B (this one) has no pin of its own and writes over the cap: only what A did not use goes.
        let b = Policy { override_cap: Some(5), ..Policy::default() };
        c.write_with("b1.tar", b"5678", None, &b).unwrap();
        assert_eq!(names(&c), ["b1.tar", "used-by-a.tar"], "A's entry survives, the stale pin protects nothing");
        assert_eq!(pins(&c), [pin], "the reused id's pin is dropped");
        assert_eq!((c.evicted_bytes(), c.over_cap_bytes()), (4, 3));

        // A dies: its pin is cleared at the next operation, and its entries are ordinary again.
        kill(a);
        c.write_with("b2.tar", b"9abc", None, &b).unwrap();
        assert!(pins(&c).is_empty());
        assert_eq!(names(&c), ["b2.tar"]);
    }
    /// A process with a pin puts it on record at its first lookup, under its own identity.
    #[test]
    fn a_process_records_its_own_pin_at_its_first_lookup() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        let run = Policy { pin_since: Some(7), ..Policy::default() };
        assert!(matches!(c.lookup_with("absent.tar", None, &run).unwrap(), Lookup::Miss(MissReason::Absent)));
        let own = own_pin(7).unwrap();
        assert_eq!(pins(&c), [own]);
        assert_eq!(process_state(own.pid), Process::Running { started: own.started });
        // Once, however often it looks, and what its environment says now; a process without a pin records none.
        c.lookup_with("absent.tar", None, &Policy { pin_since: Some(9), ..Policy::default() }).unwrap();
        assert_eq!(pins(&c), [Pin { since: 9, ..own }]);
        c.lookup_with("absent.tar", None, &Policy::default()).unwrap();
        assert!(pins(&c).is_empty());
        assert_eq!(process_state(u32::MAX - 7), Process::Gone);
    }
    /// Cross-review round 3, finding 3: only a confirmed exit or a reused id drops a pin. A process that cannot be
    /// queried (access denied) keeps its pin, and a record that cannot be read holds everything while its process may
    /// run (its cutoff is unknown); a file that is not a pin record at all goes.
    #[test]
    fn a_pin_whose_process_cannot_be_queried_is_kept() {
        const DENIED: u32 = 4_000_000_001;
        PROCESS_PROBE.with(|probe| probe.set(Some(|pid| (pid == DENIED).then_some(Process::Unknown))));
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        for name in ["old.tar", "used.tar"] {
            c.write(name, b"1234").unwrap();
        }
        used_at(&c, "old.tar", 10);
        used_at(&c, "used.tar", 30);
        let denied = Pin { pid: DENIED, started: 99, since: 25 };
        put_pin(&c, denied);
        fs::write(c.root.join(PINS_DIR).join(".tmpXYZ"), b"left by a crash").unwrap();
        let b = Policy { override_cap: Some(5), ..Policy::default() };
        c.write_with("new.tar", b"5678", None, &b).unwrap();
        assert_eq!(names(&c), ["new.tar", "used.tar"], "the denied process's pin holds");
        assert_eq!(pins(&c), [denied], "kept; the stray file went");
        assert_eq!(c.evict_with(0, &Policy::default()).unwrap(), 0, "an explicit eviction keeps them too");

        // An unreadable record of a live process: everything is held while it runs.
        let a = stand_in();
        let Process::Running { started } = process_state(a.id()) else { panic!("the child is not running") };
        fs::write(c.root.join(PINS_DIR).join(format!("{}-{started}.json", a.id())), b"{\"pid\": 1").unwrap();
        used_at(&c, "used.tar", 1);
        fs::remove_file(c.root.join(PINS_DIR).join(denied.file_name())).unwrap();
        assert_eq!(c.evict_with(0, &Policy::default()).unwrap(), 0, "its cutoff is unknown: nothing goes");
        kill(a);
        assert_eq!(c.evict_with(0, &Policy::default()).unwrap(), 8, "its process gone, the record goes");
        assert!(pins(&c).is_empty() && c.pin_files().unwrap().is_empty());
        PROCESS_PROBE.with(|probe| probe.set(None));
    }
    /// Cross-review round 4, finding 2: a process whose own start time cannot be read any more keeps the record it
    /// put on record (so other writers still honour it); one that has no record fails its pinned operation instead of
    /// running unprotected; one without a pin takes its records off.
    #[test]
    fn a_process_that_cannot_read_its_own_start_time_keeps_its_pin() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        let run = Policy { pin_since: Some(7), ..Policy::default() };
        c.lookup_with("absent.tar", None, &run).unwrap();
        let own = own_pin(7).unwrap();
        assert_eq!(pins(&c), [own]);
        PROCESS_PROBE.with(|probe| probe.set(Some(|pid| (pid == std::process::id()).then_some(Process::Unknown))));
        assert!(matches!(c.lookup_with("absent.tar", None, &run).unwrap(), Lookup::Miss(_)));
        c.write_with("w.tar", b"1234", None, &run).unwrap();
        assert_eq!(pins(&c), [own], "kept as it is: other writers still honour it");
        // A fresh cache, no record to keep: the pinned operation fails, and puts nothing on record.
        let fresh = tempfile::tempdir().unwrap();
        let f = Cache::new(fresh.path()).unwrap();
        assert!(f.lookup_with("absent.tar", None, &run).is_err());
        assert!(f.write_with("w.tar", b"1234", None, &run).is_err());
        assert!(pins(&f).is_empty());
        // Pinning disabled is another matter: the records go.
        c.lookup_with("absent.tar", None, &Policy::default()).unwrap();
        assert!(pins(&c).is_empty());
        PROCESS_PROBE.with(|probe| probe.set(None));
    }
    /// Cross-review round 4, finding 1: the wall clock set back before a run's first use, with the cache's clock
    /// behind the run's pin: the use is stamped at the pin's cutoff at least, and another process's eviction keeps it.
    #[test]
    fn a_use_is_never_stamped_before_a_holding_cutoff() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("a.tar", b"1234").unwrap();
        // The cache's clock now (behind the pin); run A's pin an hour ahead of the wall clock, as if it had been set
        // back after A began.
        let ahead = now().unwrap() + 3_600_000_000_000;
        assert!(c.manifest().unwrap().clock < ahead);
        let a = stand_in();
        pin_of(&c, &a, ahead);
        assert!(matches!(c.lookup("a.tar", None).unwrap(), Lookup::Hit { .. }));
        assert!(c.manifest().unwrap().entries["a.tar"].last_use >= ahead);
        c.write("b.tar", b"5678").unwrap();
        assert!(c.manifest().unwrap().entries["b.tar"].last_use >= ahead);
        assert_eq!(c.evict_with(0, &Policy::default()).unwrap(), 0, "A's pin keeps both");
        kill(a);
    }
    /// Cross-review round 4, finding 3: a valid sidecar that cannot be read for a moment (another process holds it)
    /// fails the rebuild and deletes nothing; once it can be read, the rebuild lists the package.
    #[test]
    fn a_sidecar_that_cannot_be_read_deletes_nothing() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("a.tar", b"published").unwrap();
        fs::remove_file(dir.path().join("manifest.json")).unwrap();
        let sidecar = dir.path().join(sidecar_name("a.tar"));
        {
            #[cfg(windows)]
            let _held = {
                use std::os::windows::fs::OpenOptionsExt;
                fs::OpenOptions::new().read(true).share_mode(0).open(&sidecar).unwrap()
            };
            #[cfg(not(windows))]
            {
                use std::os::unix::fs::PermissionsExt;
                fs::set_permissions(&sidecar, fs::Permissions::from_mode(0o000)).unwrap();
                if fs::read(&sidecar).is_ok() {
                    // Run as root: permissions do not stop the read, so this case cannot be made here.
                    return;
                }
            }
            assert!(c.manifest().is_err(), "the rebuild fails while the sidecar cannot be read");
            assert!(dir.path().join("a.tar").exists() && sidecar.exists(), "and deletes nothing");
            #[cfg(not(windows))]
            {
                use std::os::unix::fs::PermissionsExt;
                fs::set_permissions(&sidecar, fs::Permissions::from_mode(0o644)).unwrap();
            }
        }
        assert_eq!(names(&c), ["a.tar"]);
        assert_eq!(c.read("a.tar").unwrap().unwrap(), b"published");
    }
    /// Cross-review round 3, finding 8: a process that has exited is gone before anything waits for it (on Linux a
    /// zombie keeps its start time in `/proc/<pid>/stat` until it is reaped).
    #[test]
    fn an_exited_process_is_gone_before_it_is_reaped() {
        let mut a = stand_in();
        assert!(matches!(process_state(a.id()), Process::Running { .. }));
        a.kill().unwrap();
        let deadline = Instant::now() + Duration::from_secs(10);
        while process_state(a.id()) != Process::Gone {
            assert!(Instant::now() < deadline, "still {:?} after the kill", process_state(a.id()));
            std::thread::sleep(Duration::from_millis(20));
        }
        a.wait().unwrap();
        // The Linux record, whichever platform runs this: state Z or X is gone, whatever the start time says.
        let stat = |state: &str| format!("4242 (a (b) c) {state} 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 777 19 20");
        assert_eq!(process_from_stat(&stat("S")), Process::Running { started: 777 });
        assert_eq!(process_from_stat(&stat("Z")), Process::Gone);
        assert_eq!(process_from_stat(&stat("X")), Process::Gone);
        assert_eq!(process_from_stat("4242 (cut"), Process::Unknown);
    }
    /// Cross-review round 3, finding 5: a use is never earlier than the last one, so a wall clock set back after a
    /// run's pin neither lowers an entry's last use nor makes what the run reads evictable.
    #[test]
    fn a_clock_set_back_makes_nothing_evictable() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("read-after.tar", b"1234").unwrap();
        c.write("used-before.tar", b"5678").unwrap();
        // The cache's clock and run A's pin are an hour ahead of the wall clock now, as if it had been set back.
        let ahead = now().unwrap() + 3_600_000_000_000;
        let mut manifest = c.manifest().unwrap();
        manifest.clock = ahead;
        manifest.entries.get_mut("read-after.tar").unwrap().last_use = 10;
        manifest.entries.get_mut("used-before.tar").unwrap().last_use = ahead;
        c.save_manifest(&manifest).unwrap();
        let a = stand_in();
        pin_of(&c, &a, ahead - 1);
        // Read now, after the setback: its last use is after the pin, and the other's did not go back.
        assert!(matches!(c.lookup("read-after.tar", None).unwrap(), Lookup::Hit { .. }));
        assert!(matches!(c.lookup("used-before.tar", None).unwrap(), Lookup::Hit { .. }));
        let manifest = c.manifest().unwrap();
        assert!(manifest.entries["read-after.tar"].last_use > ahead);
        assert!(manifest.entries["used-before.tar"].last_use > ahead);
        assert_eq!(c.evict_with(0, &Policy::default()).unwrap(), 0, "A's pin keeps both");
        kill(a);
    }
    /// Cross-review round 2, finding 2: an explicit eviction (`sc_cache_evict`, even to zero) keeps what another live
    /// run has used; this process's own pin does not hold against its own request.
    #[test]
    fn an_explicit_eviction_keeps_what_another_live_run_pinned() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        for name in ["old.tar", "used-by-a.tar"] {
            c.write(name, b"1234").unwrap();
        }
        used_at(&c, "old.tar", 10);
        used_at(&c, "used-by-a.tar", 30);
        let a = stand_in();
        let pin = pin_of(&c, &a, 25);
        // This process has a pin of its own since 5, which would hold both: its own eviction is not held back by it.
        let me = Policy { pin_since: Some(5), ..Policy::default() };
        assert_eq!(c.evict_with(0, &me).unwrap(), 4, "only the entry A did not use");
        assert_eq!(names(&c), ["used-by-a.tar"], "A's entry is kept, whatever the cap");
        let mut on_record = vec![pin, own_pin(5).unwrap()];
        on_record.sort_by_key(|pin| (pin.pid, pin.started, pin.since));
        assert_eq!(pins(&c), on_record, "the eviction put this process's pin on record and kept A's");
        kill(a);
        assert_eq!(c.evict_with(0, &Policy::default()).unwrap(), 4, "A is gone: its entry goes too");
        assert!(names(&c).is_empty() && pins(&c).is_empty());
    }
    /// Cross-review round 2, finding 3: a manifest that is lost or broken while a run is live loses neither the run's
    /// pin (it is not in the manifest) nor what the run has used: the recovered entries count as used now, while a
    /// run is live, and a writer without a pin evicts none of them.
    #[test]
    fn recovering_the_manifest_keeps_live_pins_and_what_they_hold() {
        for damage in ["lost", "broken"] {
            let dir = tempfile::tempdir().unwrap();
            let c = Cache::new(dir.path()).unwrap();
            c.write("a.tar", b"1234").unwrap();
            c.write("b.tar", b"5678").unwrap();
            // Run A began after both files were written and has read them since: their modification times are older
            // than its pin, the last use it gave them is not.
            let a = stand_in();
            let since = now().unwrap();
            let pin = pin_of(&c, &a, since);
            c.lookup("a.tar", None).unwrap();
            c.lookup("b.tar", None).unwrap();
            match damage {
                "lost" => fs::remove_file(dir.path().join("manifest.json")).unwrap(),
                _ => fs::write(dir.path().join("manifest.json"), b"{\"entries\": 7").unwrap(),
            }
            // A writer without a pin, over the cap: the recovered entries are kept and reported as over the cap.
            let b = Policy { override_cap: Some(5), ..Policy::default() };
            c.write_with("c.tar", b"9abc", None, &b).unwrap();
            assert_eq!(names(&c), ["a.tar", "b.tar", "c.tar"], "{damage}");
            assert_eq!((c.evicted_bytes(), c.over_cap_bytes()), (0, 7), "{damage}");
            assert_eq!(pins(&c), [pin], "{damage}: the pin survives the manifest");
            // A gone, the recovered entries age as any: the next write over the cap evicts them.
            kill(a);
            c.write_with("d.tar", b"def0", None, &b).unwrap();
            assert_eq!(names(&c), ["d.tar"], "{damage}");
        }
    }
    #[test]
    fn a_miss_says_why() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        let options = crate::DecomposedOptions::default();
        let wanted = About::new("package Ship", "build-1").fields("options", &options.geometry);
        assert_eq!(miss(&c, "k1.tar", Some(&wanted)), MissReason::Absent);
        // The same source under another key: another build, another option.
        let mut other = options.clone();
        other.geometry.lights = false;
        let cached = About::new("package Ship", "build-0").fields("options", &other.geometry);
        c.write_about("k0.tar", b"0000", Some(&cached)).unwrap();
        // Another source does not explain anything.
        c.write_about("k9.tar", b"9999", Some(&About::new("package Other", "build-7"))).unwrap();
        let reason = miss(&c, "k1.tar", Some(&wanted)).to_string();
        assert_eq!(
            reason,
            "key differs: build (cached build-0, wanted build-1), options.lights (cached false, wanted true)"
        );
        // Evicted: by name, with its size and the cap.
        used_at(&c, "k0.tar", 1);
        used_at(&c, "k9.tar", 2);
        c.write_capped("k2.tar", b"22222", 5).unwrap();
        assert!(matches!(miss(&c, "k0.tar", Some(&cached)), MissReason::Evicted { bytes: 4, cap_bytes: 5, .. }));
        assert!(miss(&c, "k0.tar", None).to_string().starts_with("evicted (0 MB, 0 s ago"));
        // Written again: no longer remembered as evicted.
        c.write("k0.tar", b"0000").unwrap();
        fs::remove_file(dir.path().join("k0.tar")).unwrap();
        assert_eq!(miss(&c, "k0.tar", None), MissReason::Removed);
        assert_eq!(miss(&c, "k0.tar", None), MissReason::Absent);
    }
    #[test]
    fn the_eviction_log_is_bounded() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        for i in 0..EVICTED_LOG + 5 {
            c.write_capped(&format!("{i:04}.tar"), b"x", 0).unwrap();
        }
        assert_eq!(c.manifest().unwrap().evicted.len(), EVICTED_LOG);
    }
    #[test]
    fn broken_manifest_recovers_entries_and_evicts_orphan_tempfiles() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("package.tar", b"package").unwrap();
        fs::write(dir.path().join("manifest.json"), b"broken JSON").unwrap();
        fs::write(dir.path().join(".tmp-orphan"), b"incomplete").unwrap();
        assert_eq!(c.read("package.tar").unwrap().unwrap(), b"package");
        c.evict(1024).unwrap();
        assert!(!dir.path().join(".tmp-orphan").exists());
        assert_eq!(c.manifest().unwrap().entries["package.tar"].size, 7);
    }
    #[test]
    fn a_manifest_of_the_previous_layout_is_read_and_kept() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        fs::write(dir.path().join("a.tar"), b"aaaa").unwrap();
        let old = format!(r#"{{"entries":{{"a.tar":{{"size":4,"last_use":5,"checksum":"{}"}}}}}}"#, digest(b"aaaa"));
        fs::write(dir.path().join("manifest.json"), &old).unwrap();
        assert_eq!(c.read("a.tar").unwrap().unwrap(), b"aaaa");
        // Its entries are kept as they were; the only field added is the cache's clock (round 3). No older reader
        // reads this manifest: the layout has a directory of its own (`CACHE_LAYOUT_DIR`).
        let written: serde_json::Value = serde_json::from_slice(&fs::read(dir.path().join("manifest.json")).unwrap()).unwrap();
        assert_eq!(written.as_object().unwrap().keys().collect::<Vec<_>>(), ["clock", "entries"]);
        assert_eq!(written["entries"]["a.tar"].as_object().unwrap().len(), 3);
    }
    #[test]
    fn the_cap_override_is_whole_gib_and_falls_back_to_the_default() {
        let cap = |gib| Policy::from(gib, None, None).cap(None);
        assert_eq!(cap(None), (DEFAULT_CACHE_CAP_BYTES, CapSource::Default));
        assert_eq!(cap(Some("40")), (40 << 30, CapSource::Override));
        assert_eq!(cap(Some(" 1 ")), (1 << 30, CapSource::Override));
        for bad in ["0", "-3", "2.5", "", "lots", "99999999999999999999"] {
            assert_eq!(cap(Some(bad)), (DEFAULT_CACHE_CAP_BYTES, CapSource::Default), "{bad:?}");
        }
        // Past u64 bytes: refused, not wrapped.
        assert_eq!(cap(Some((u64::MAX / 1024).to_string().as_str())).0, DEFAULT_CACHE_CAP_BYTES);
    }
    /// PIPE-2: the user's override, then the run's stated need, then the need the cache remembers, then the default.
    #[test]
    fn the_cap_is_the_override_then_the_need_then_the_recorded_need() {
        let policy = |over, need| Policy::from(over, need, None);
        assert_eq!(policy(Some("60"), Some("40")).cap(Some(30 << 30)), (60 << 30, CapSource::Override));
        assert_eq!(policy(Some("8"), Some("40")).cap(None), (8 << 30, CapSource::Override));
        assert_eq!(policy(None, Some("40")).cap(Some(30 << 30)), (40 << 30, CapSource::Need));
        assert_eq!(policy(None, None).cap(Some(30 << 30)), (30 << 30, CapSource::Recorded));
        assert_eq!(policy(None, None).cap(Some(5)), (DEFAULT_CACHE_CAP_BYTES, CapSource::Default));
        assert_eq!(policy(None, Some("0")).cap(None), (DEFAULT_CACHE_CAP_BYTES, CapSource::Default));
        assert_eq!(Policy::from(None, None, Some("1700000000")).pin_since, Some(1_700_000_000_000_000_000));
        assert_eq!(Policy::from(None, None, Some("soon")).pin_since, None);
    }
    #[test]
    fn a_stated_need_is_recorded_for_the_processes_after_it() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        // Prep: needs 2 GiB. Its write records that.
        c.write_with("a.tar", b"aaaa", None, &Policy::from(None, Some("2"), None)).unwrap();
        assert_eq!(c.manifest().unwrap().needed_cap_bytes, Some(2 << 30));
        // A later process that states nothing keeps it (and does not trim to its own default)...
        c.write_with("b.tar", b"bbbb", None, &Policy::default()).unwrap();
        assert_eq!(c.manifest().unwrap().needed_cap_bytes, Some(2 << 30));
        assert_eq!(Policy::default().cap(c.manifest().unwrap().needed_cap_bytes), (2 << 30, CapSource::Recorded));
        // ...and the next run's need replaces it, smaller or larger.
        c.write_with("c.tar", b"cccc", None, &Policy::from(None, Some("1"), None)).unwrap();
        assert_eq!(c.manifest().unwrap().needed_cap_bytes, Some(1 << 30));
    }
    /// PIPE-2: a run never evicts what it used; what it pins beyond the cap is kept and reported.
    #[test]
    fn a_write_over_the_cap_removes_only_entries_last_used_before_the_pin() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        for name in ["old.tar", "older.tar", "used.tar"] {
            c.write(name, b"1234").unwrap();
        }
        used_at(&c, "older.tar", 10);
        used_at(&c, "old.tar", 20);
        used_at(&c, "used.tar", 30); // the run began at 25 and read this one
        let pinned = Policy { override_cap: Some(9), need: None, pin_since: Some(25) };
        // 12 + 4 > 9: the two entries from before the run go, oldest first, until the rest fits.
        c.write_with("new.tar", b"5678", None, &pinned).unwrap();
        assert_eq!(c.evicted_bytes(), 8);
        assert_eq!(c.over_cap_bytes(), 0);
        let names = |c: &Cache| c.manifest().unwrap().entries.keys().cloned().collect::<Vec<_>>();
        assert_eq!(names(&c), ["new.tar", "used.tar"]);
        // Nothing unpinned is left: the next write overshoots, keeps everything and says by how much.
        c.write_with("more.tar", b"9abc", None, &pinned).unwrap();
        assert_eq!(c.evicted_bytes(), 8);
        assert_eq!(c.over_cap_bytes(), 3);
        assert_eq!(names(&c), ["more.tar", "new.tar", "used.tar"]);
        // Without a pin the same write evicts by age alone, as before.
        c.write_with("last.tar", b"defg", None, &Policy { pin_since: None, ..pinned }).unwrap();
        assert_eq!(c.evicted_bytes(), 16);
        assert_eq!(c.over_cap_bytes(), 0);
        assert!(!names(&c).contains(&"used.tar".to_owned()));
    }
    #[test]
    fn orphaned_temporary_files_are_not_counted_as_evictions() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        // Another process's interrupted write, left after this handle opened.
        fs::write(dir.path().join(".tmp-orphan"), b"incomplete").unwrap();
        c.write_capped("a.tar", b"aaaa", 100).unwrap();
        assert!(!dir.path().join(".tmp-orphan").exists());
        assert_eq!(c.evicted_bytes(), 0);
    }
    #[test]
    fn writes_count_the_bytes_their_cap_evicts() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write_capped("a.tar", b"aaaa", 6).unwrap();
        assert_eq!(c.evicted_bytes(), 0);
        used_at(&c, "a.tar", 1);
        // 4 + 3 > 6: the least recently used entry goes, and the handle counts it.
        c.write_capped("b.tar", b"bbb", 6).unwrap();
        assert_eq!(c.evicted_bytes(), 4);
        assert!(c.read("a.tar").unwrap().is_none());
        assert_eq!(c.read("b.tar").unwrap().unwrap(), b"bbb");
        // An explicit evict is the caller's, not a write's: not counted.
        c.evict(0).unwrap();
        assert_eq!(c.evicted_bytes(), 4);
    }
    #[test]
    fn eviction_respects_recent_reads_and_tracks_sizes() {
        let dir = tempfile::tempdir().unwrap();
        let c = Cache::new(dir.path()).unwrap();
        c.write("a.tar", b"aa").unwrap();
        c.write("b.tar", b"bbb").unwrap();
        used_at(&c, "b.tar", 1);
        assert_eq!(c.read("a.tar").unwrap().unwrap(), b"aa");
        assert_eq!(c.evict(2).unwrap(), 3);
        assert!(c.read("b.tar").unwrap().is_none());
        assert_eq!(c.manifest().unwrap().entries["a.tar"].size, 2);
        c.evict(0).unwrap();
        assert!(c.read("a.tar").unwrap().is_none());
    }
}
