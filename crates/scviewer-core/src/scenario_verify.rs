//! WP-F10 §4: the archive-free pack checks of a prepared scenario record (format 36), run by
//! `scviewer scenario-verify --scenario <id> --record <file>` for the candidate and the published record alike.
//!
//! Checked here (the C++ deep check does levels, stamps, the route file and the archive build):
//! - the record's embedded `scenario` is the requested id, and every `pack` path is the one its place determines
//!   (`SCPacks/<id>/env-<i>.ucpack`, `vehicle-<i>.ucpack`, `world.ucpack`, `bundle.ucpack`);
//! - every pack file exists, decodes, and its digest (the BLAKE3 trailer) is the recorded one;
//! - each input's exact contents: an environment pack is exactly its `environment` and `interior` sections (WP-F8
//!   §3.5) named by the route's environment id (without a world, the definition's source); a vehicle pack is exactly
//!   its `vehicle`, `flight`, `quantum` (WP-F6 §3.2), `landing` (WP-F7 §2) and `interior` (WP-F8 §3.5) sections, all
//!   under the bare class name; the actor pack (`actor.ucpack`, WP-F8 §3.5) is exactly one `actor` section; the world pack is exactly one
//!   `world` section whose id is the route's `name` (given by
//!   the caller from the route file, `--route-name`), and, from PR 2, exactly the `terrain` sections of the route's
//!   terrain bodies (`--route`, the route file's `terrain` list) when the record's definition has `terrain_mesh`, and
//!   none otherwise;
//! - from PR 2, `terrain_level` exactly when the definition has `terrain_mesh`, its `frame` the definition's;
//! - WP-W6: a definition's `valley` holds its ten values and nothing else, each within its limits, and stands in place of
//!   `environment`, `environments` and `world`; the record's one environment is `<scenario>.valley`;
//! - WP-F8 §3.5: **a bundle in every record** and a world exactly when the definition names one; the bundle's inputs
//!   are [`bundle_inputs`] (`[world] + environments + vehicles + actor`), the one Rust function that orders them;
//! - the bundle is exactly the concatenation of its inputs' sections in `inputs` order, and passes `check_bundle`;
//! - each placement against the bundle's world section and environment sections, only when there is a world (a
//!   worldless record has no placements; one with placements and no world is refused).
//! - WP-F8 §8 (note i29): `player_start` exactly when the definition names `player.start_seat`, on `vehicles[0]`, with the
//!   definition's seat and mode, the seat resolved with its exit route, and for a standing start or an exit witness the
//!   exit's feet and facing equal to those re-derived from the record's vehicle and actor packs ([`prepared_start`]).
use crate::sim_pack::uc_pack::{self, Body, Bundle, Kind, PoseKind, Section};
use anyhow::{Context, Result, bail, ensure};
use serde::Deserialize;
use std::path::{Path, PathBuf};
use uc_pack::world::{Segment, SegmentKind, path_id};

/// The record fields this check reads (the record has more; they are the C++ side's).
#[derive(Debug, Deserialize)]
pub struct Record {
    pub format: u32,
    pub scenario: String,
    #[serde(default)]
    pub environments: Vec<Environment>,
    #[serde(default)]
    pub vehicles: Vec<Vehicle>,
    #[serde(default)]
    pub world: Option<WorldEntry>,
    #[serde(default)]
    pub bundle: Option<BundleEntry>,
    /// WP-F8 §3.5: the actor pack (`SCPacks/<id>/actor.ucpack`), the bundle's last input.
    #[serde(default)]
    pub actor: Option<ActorEntry>,
    #[serde(default)]
    pub placements: Vec<Placement>,
    /// The definition as prepared (its `terrain_mesh` decides the terrain checks); empty in records without one.
    #[serde(default)]
    pub definition: String,
    /// From PR 2: the terrain level, exactly when the definition has `terrain_mesh`.
    #[serde(default)]
    pub terrain_level: Option<TerrainLevel>,
    /// WP-F8 §8: the prepared start, exactly when the definition names `player.start_seat`.
    #[serde(default)]
    pub player_start: Option<PlayerStartEntry>,
}

/// WP-F8 §8 (implementation note i29): the record's `player_start` — the primary vehicle (`vehicle_index` 0), the seat's
/// full pose id, the start's `mode` (`"seated"`: the player starts in the seat; `"standing"`: a walker at its exit end),
/// and, exactly for a standing start or a seated start with the definition's `exit_witness`, the exit end's feet in whole
/// millimetres in the ship frame and the facing in µdeg (derived on the vehicle's own deck).
#[derive(Debug, Deserialize)]
pub struct PlayerStartEntry {
    pub vehicle_index: usize,
    pub seat: String,
    pub mode: String,
    #[serde(default)]
    pub feet_mm: Option<[i64; 3]>,
    #[serde(default)]
    pub facing_udeg: Option<u32>,
}

/// WP-F8 §8: the definition's start — `player.start_seat`, `player.start_mode` (`"seated"`, the default, or
/// `"standing"`) and `player.exit_witness` (a seated start whose exit is derived on the vehicle's own deck as a witness).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct DefinitionStart {
    pub seat: String,
    pub standing: bool,
    pub exit_witness: bool,
}
impl DefinitionStart {
    /// The record's `mode`.
    pub fn mode(&self) -> &'static str {
        if self.standing { "standing" } else { "seated" }
    }
    /// Whether the record carries the exit end's feet and facing (a standing start, or a seated start's exit witness).
    pub fn derives_exit(&self) -> bool {
        self.standing || self.exit_witness
    }
}

/// WP-F8 §8: the definition's start, if it names `player.start_seat`.
pub fn definition_start(definition: &str) -> Result<Option<DefinitionStart>> {
    if definition.trim().is_empty() {
        return Ok(None);
    }
    let v: serde_json::Value = serde_json::from_str(definition).context("the record's definition is not JSON")?;
    // As `FUCScenario::Parse` reads them (UCScenario.cpp), typed as written and checked in combination (Astra r3 of PR #107,
    // finding 16): a definition the game refuses is refused here too.
    let Some(player) = v.get("player") else { return Ok(None) };
    let player = player.as_object().context("\"player\" is no object")?;
    let text = |field: &str| -> Result<Option<&str>> {
        match player.get(field) {
            None => Ok(None),
            Some(s) => s.as_str().map(Some).with_context(|| format!("\"player.{field}\" is no string")),
        }
    };
    let seat = text("start_seat")?.unwrap_or_default();
    let mode = text("start_mode")?;
    let exit_witness = match player.get("exit_witness") {
        None => false,
        Some(b) => b.as_bool().context("\"player.exit_witness\" is no true or false")?,
    };
    if (mode.is_some() || exit_witness) && seat.is_empty() {
        bail!("\"player.start_mode\" and \"player.exit_witness\" need \"player.start_seat\"");
    }
    let standing = match mode {
        None | Some("seated") => false,
        Some("standing") => true,
        Some(other) => bail!("player.start_mode {other:?} is neither seated nor standing"),
    };
    if exit_witness && standing {
        bail!("\"player.exit_witness\" belongs to a seated start (a standing start derives its exit)");
    }
    if seat.is_empty() {
        return Ok(None);
    }
    Ok(Some(DefinitionStart { seat: seat.to_string(), standing, exit_witness }))
}

/// WP-F8 §8: the definition's `player.start_seat`, if it names one.
pub fn definition_start_seat(definition: &str) -> Result<Option<String>> {
    Ok(definition_start(definition)?.map(|s| s.seat))
}

/// The vehicle pack's `vehicle` and `interior` sections and the actor pack's `actor` section.
fn start_inputs<'b>(vehicle: &'b Bundle, actor: &'b Bundle) -> Result<(&'b uc_pack::Pack, &'b uc_pack::interior::Interior, &'b uc_pack::Actor)> {
    // The two inputs merged as a session merges them, then the shared cross-section admission on every section, before
    // anything is extracted: a section duplicated across the inputs (Astra r6 of PR #107, finding 4) or an owner id shared
    // by two contact sections (r5, finding 6) is refused here, not dropped.
    let all = Bundle::merge([vehicle.clone(), actor.clone()]).map_err(|e| anyhow::anyhow!("the vehicle and actor packs do not merge: {e:#}"))?;
    uc_rules::interior::admit(&all).map_err(anyhow::Error::msg)?;
    let contact = vehicle.sections.iter().find(|s| matches!(s.body, uc_pack::Body::Vehicle(_)));
    // The interior section of the contact section's own id (WP-F8 §3.5), and the actor section.
    let interior = contact.and_then(|c| vehicle.sections.iter().find(|s| s.id == c.id && matches!(s.body, uc_pack::Body::Interior(_))));
    let actor = actor.sections.iter().find(|s| matches!(s.body, uc_pack::Body::Actor(_)));
    let (Some(contact), Some(interior), Some(actor)) = (contact, interior, actor) else {
        anyhow::bail!("the vehicle pack needs a vehicle and an interior section of its id and the actor pack an actor section");
    };
    let (uc_pack::Body::Vehicle(p), uc_pack::Body::Interior(i), uc_pack::Body::Actor(a)) = (&contact.body, &interior.body, &actor.body) else { unreachable!() };
    Ok((p, i, a))
}

/// WP-F8 §8 (`scviewer scenario-start`, a standing start or an exit witness): the start of `seat`'s exit end on a vehicle
/// pack (its `vehicle` and `interior` sections) for the actor pack's one `actor` section, on the vehicle's own deck, by
/// the canonical motor (`uc_rules::walk::start`).
pub fn prepared_start(vehicle: &Bundle, actor: &Bundle, seat: &str) -> Result<uc_rules::walk::start::PlayerStart> {
    let (pack, interior, actor) = start_inputs(vehicle, actor)?;
    uc_rules::walk::start::prepared_start(pack, interior, actor, seat).map_err(anyhow::Error::msg)
}

/// WP-F8 §8 (`scviewer scenario-start`, a seated start, note i29): the seat resolved by its full pose id on the vehicle
/// pack, its exit route (the `interior` seat row) present; no floor is required (the exit's floor is decided at runtime).
/// Returns the `Seat` pose ordinal.
pub fn seated_start(vehicle: &Bundle, actor: &Bundle, seat: &str) -> Result<u32> {
    let (pack, interior, _) = start_inputs(vehicle, actor)?;
    uc_rules::walk::start::seated_start(pack, interior, seat).map_err(anyhow::Error::msg)
}

/// WP-F8 §8 (finding r10-13): a definition whose effective camera is first (`player.camera` `"first"` or absent) names
/// a nonempty `player.start_seat` — a string check only. Empty definitions (records without one) pass.
pub fn first_person_failure(definition: &str) -> Result<Option<String>> {
    if definition.trim().is_empty() {
        return Ok(None);
    }
    let v: serde_json::Value = serde_json::from_str(definition).context("the record's definition is not JSON")?;
    let player = v.get("player");
    // As `FUCScenario::Parse` reads it (Astra r4 of PR #107, finding 12): a camera that is no string is refused, an absent or
    // empty one is first person, a name any case.
    let camera = match player.and_then(|p| p.get("camera")) {
        None => "first".to_string(),
        Some(c) => c.as_str().context("\"player.camera\" is no string")?.to_ascii_lowercase(),
    };
    let camera = if camera.is_empty() { "first".to_string() } else { camera };
    let seat = player.and_then(|p| p.get("start_seat")).and_then(|s| s.as_str()).unwrap_or_default();
    Ok((camera == "first" && seat.is_empty()).then(|| "a first-person definition names no player.start_seat (WP-F8 §8)".to_string()))
}

/// The `player_start` checks (WP-F8 §8, note i29): present exactly when the definition names `start_seat`, on
/// `vehicles[0]`, its seat and mode the definition's, the seat resolved on the record's own vehicle pack with its exit
/// route, and the exit's feet and facing present exactly for a standing start or an exit witness, equal to those
/// re-derived from the record's own vehicle and actor packs.
fn player_start_failures(r: &Record, content: &Path, failures: &mut Vec<String>) -> Result<()> {
    if let Some(f) = first_person_failure(&r.definition)? {
        failures.push(f);
    }
    let start = definition_start(&r.definition)?;
    match (&start, &r.player_start) {
        (None, None) => {}
        (Some(s), None) => failures.push(format!("the definition names start_seat {:?}, but the record has no player_start", s.seat)),
        (None, Some(_)) => failures.push("the record has a player_start, but its definition names no start_seat".into()),
        (Some(d), Some(p)) => {
            let s = &d.seat;
            if p.vehicle_index != 0 {
                failures.push(format!("player_start.vehicle_index is {}, not 0 (the primary vehicle)", p.vehicle_index));
            }
            if &p.seat != s {
                failures.push(format!("player_start.seat {:?} is not the definition's start_seat {s:?}", p.seat));
            }
            if p.mode != d.mode() {
                failures.push(format!("player_start.mode {:?} is not the definition's start mode {:?}", p.mode, d.mode()));
            }
            let recorded = match (p.feet_mm, p.facing_udeg) {
                (Some(f), Some(a)) => Some((f, a)),
                (None, None) => None,
                _ => {
                    failures.push("player_start has feet_mm without facing_udeg or the reverse".into());
                    None
                }
            };
            if recorded.is_some() != d.derives_exit() {
                failures.push(if d.derives_exit() {
                    format!("player_start has no exit feet and facing, though its {} start derives them", d.mode())
                } else {
                    "player_start has exit feet and facing, though a seated start without exit_witness derives none".into()
                });
            }
            let (Some(v), Some(a)) = (r.vehicles.first(), &r.actor) else { return Ok(()) };
            let vehicle = load(content, &v.pack, &v.pack_digest, "vehicles[0]")?;
            let actor = load(content, &a.pack, &a.pack_digest, "actor")?;
            if let Err(e) = seated_start(&vehicle.bundle, &actor.bundle, s) {
                failures.push(format!("player_start: {e:#}"));
                return Ok(());
            }
            if !d.derives_exit() {
                return Ok(());
            }
            match prepared_start(&vehicle.bundle, &actor.bundle, s) {
                Err(e) => failures.push(format!("player_start: {e:#}")),
                Ok(x) if recorded != Some((x.feet_mm, x.facing_udeg)) => failures.push(format!(
                    "player_start (feet and facing {recorded:?}) is not the exit re-derived from the packs (feet {:?} mm, facing {} µdeg)",
                    x.feet_mm, x.facing_udeg
                )),
                Ok(_) => {}
            }
        }
    }
    Ok(())
}
#[derive(Debug, Deserialize)]
pub struct TerrainLevel {
    pub level: String,
    pub frame: Vec<Segment>,
    pub mesh_digest: String,
}
/// A definition's `terrain_mesh` (WP-F10 §2): unknown keys refused.
#[derive(Clone, Debug, PartialEq, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct TerrainMesh {
    pub frame: Vec<FrameSegment>,
    pub texels: u32,
}
#[derive(Clone, Debug, PartialEq, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FrameSegment {
    pub kind: SegmentKind,
    pub name: String,
    pub occurrence: u32,
}
impl TerrainMesh {
    pub fn path(&self) -> Vec<Segment> {
        self.frame.iter().map(|s| Segment { kind: s.kind, name: s.name.clone(), occurrence: s.occurrence }).collect()
    }
}
/// The `terrain_mesh` of a definition's text (`None` without one, or for an empty definition).
pub fn definition_terrain_mesh(definition: &str) -> Result<Option<TerrainMesh>> {
    if definition.trim().is_empty() {
        return Ok(None);
    }
    let v: serde_json::Value = serde_json::from_str(definition).context("the record's definition is not JSON")?;
    match v.get("terrain_mesh") {
        None => Ok(None),
        Some(t) => Ok(Some(serde_json::from_value(t.clone()).context("the definition's terrain_mesh does not read")?)),
    }
}
/// A definition's `valley` (WP-W6): what the generator is asked for. Unknown keys refused, every value named.
#[derive(Clone, Debug, PartialEq, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Valley {
    pub seed: i32,
    pub body: String,
    pub geology: i32,
    pub soil: i32,
    pub region: i32,
    pub height_mm: i32,
    pub temperature_mc: i32,
    pub rain_mm: i32,
    pub soil_mm: i32,
    pub season_ppm: i32,
}
/// The `valley` of a definition's text, within the limits of `FUCScenario::Parse` (UCScenario.cpp), and with nothing else
/// in the definition that names a place.
pub fn definition_valley(definition: &str) -> Result<Option<Valley>> {
    if definition.trim().is_empty() {
        return Ok(None);
    }
    let v: serde_json::Value = serde_json::from_str(definition).context("the record's definition is not JSON")?;
    let Some(valley) = v.get("valley") else { return Ok(None) };
    for other in ["environment", "environments", "world"] {
        ensure!(v.get(other).is_none(), "the definition has \"valley\" and {other:?} together");
    }
    let valley: Valley = serde_json::from_value(valley.clone()).context("the definition's valley does not read")?;
    ensure!(valley.body.trim().to_ascii_lowercase().ends_with(".socpak"), "valley.body {:?} is no object container path", valley.body);
    // Soils and regions are bits of a species' 64-bit masks.
    for (key, value, max) in [
        ("seed", valley.seed, i32::MAX),
        ("geology", valley.geology, i32::MAX),
        ("soil", valley.soil, 63),
        ("region", valley.region, 63),
        ("rain_mm", valley.rain_mm, i32::MAX),
        ("soil_mm", valley.soil_mm, i32::MAX),
        ("season_ppm", valley.season_ppm, 1_000_000),
    ] {
        ensure!((0..=max).contains(&value), "valley.{key} is {value}, not from 0 to {max}");
    }
    Ok(Some(valley))
}
#[derive(Debug, Deserialize)]
pub struct Environment {
    pub source: String,
    pub pack: String,
    pub pack_digest: String,
}
#[derive(Debug, Deserialize)]
pub struct Vehicle {
    pub record: String,
    pub pack: String,
    pub pack_digest: String,
}
#[derive(Debug, Deserialize)]
pub struct WorldEntry {
    pub pack: String,
    pub pack_digest: String,
}
#[derive(Debug, Deserialize)]
pub struct ActorEntry {
    pub pack: String,
    pub pack_digest: String,
}
#[derive(Debug, Deserialize)]
pub struct BundleEntry {
    pub pack: String,
    pub digest: String,
    pub inputs: Vec<String>,
}
#[derive(Debug, Deserialize)]
pub struct Placement {
    pub id: u32,
    pub vehicle: String,
    pub vehicle_index: usize,
    pub landing_area: String,
    pub environment_index: usize,
    pub pad: String,
    #[serde(default)]
    pub pilot: bool,
}

/// The record format this check reads.
pub const FORMAT: u32 = 36;

/// The path a pack must have, relative to `Content/`.
pub fn pack_path(scenario: &str, file: &str) -> String {
    format!("SCPacks/{scenario}/{file}")
}

/// WP-F8 §3.5 (finding r10-12): a record's bundle inputs in order — the world's pack digest when there is a world, each
/// environment's, each vehicle's, then the actor's — lower case. The one function that orders them: `scenario-verify`
/// checks a record's `bundle.inputs` against it, and every Rust test that re-merges a record's bundle uses it.
pub fn bundle_inputs(record: &Record) -> Vec<String> {
    let mut out = Vec::new();
    if let Some(w) = &record.world {
        out.push(w.pack_digest.to_ascii_lowercase());
    }
    out.extend(record.environments.iter().map(|e| e.pack_digest.to_ascii_lowercase()));
    out.extend(record.vehicles.iter().map(|v| v.pack_digest.to_ascii_lowercase()));
    if let Some(a) = &record.actor {
        out.push(a.pack_digest.to_ascii_lowercase());
    }
    out
}
/// Whether a record's definition names a world (`None` for an empty definition, which the caller cannot judge).
fn definition_has_world(definition: &str) -> Result<Option<bool>> {
    if definition.trim().is_empty() {
        return Ok(None);
    }
    let v: serde_json::Value = serde_json::from_str(definition).context("the record's definition is not JSON")?;
    Ok(Some(v.get("world").is_some_and(|w| !w.is_null())))
}

/// One decoded pack with its digest.
struct Loaded {
    bundle: Bundle,
}
fn load(content: &Path, rel: &str, recorded: &str, what: &str) -> Result<Loaded> {
    let path: PathBuf = content.join(rel);
    let bytes = std::fs::read(&path).with_context(|| format!("{what}: {} is missing", path.display()))?;
    let (bundle, digest) = Bundle::decode(&bytes).with_context(|| format!("{what}: {} does not decode", path.display()))?;
    ensure!(
        digest.to_hex().as_str().eq_ignore_ascii_case(recorded),
        "{what}: {rel} has digest {digest}, the record says {recorded}"
    );
    Ok(Loaded { bundle })
}

/// The configured actor class (`[UnrealCitizen.Prepare] ActorClass`, `--actor-class`) against the record's actor pack:
/// its one actor section's id is that class, so a record prepared for another class is stale (review round 3, Astra
/// finding 12). One line per failure; an empty list is a pass.
pub fn actor_class_failures(record: &Record, content: &Path, class: &str) -> Vec<String> {
    let Some(a) = &record.actor else { return vec!["the record has no actor pack, so no actor class".into()] };
    match load(content, &a.pack, &a.pack_digest, "actor") {
        Err(e) => vec![format!("{e:#}")],
        Ok(l) => match l.bundle.sections.as_slice() {
            [s] if s.body.kind() == Kind::Actor && s.id == class => vec![],
            other => vec![format!(
                "actor ({}): its {} is not the configured ActorClass {class} (DefaultGame.ini [UnrealCitizen.Prepare]); prepare the scenario again",
                a.pack,
                other.iter().map(|s| format!("{} section {}", s.body.kind().name(), s.id)).collect::<Vec<_>>().join(", ")
            )],
        },
    }
}
/// Run every check; one line per failure, in a stable order. An empty list is a pass. `route_name` is the `name` of the
/// route file the definition's `world` names, as the caller read it (`--route-name`): required exactly when the record
/// has a world, whose section id must equal it.
pub fn verify(scenario: &str, route_name: Option<&str>, record: &Record, content: &Path) -> Vec<String> {
    verify_with_terrain(scenario, route_name, None, record, content)
}
/// As [`verify`], with the route file's `terrain` list (body paths below the system root, `--route`): required when the
/// record's definition has `terrain_mesh`, whose world pack must hold exactly those bodies' terrain sections.
pub fn verify_with_terrain(
    scenario: &str,
    route_name: Option<&str>,
    route_terrain: Option<&[Vec<Segment>]>,
    record: &Record,
    content: &Path,
) -> Vec<String> {
    let mut failures = Vec::new();
    if let Err(e) = verify_inner(scenario, route_name, route_terrain, record, content, &mut failures) {
        failures.push(format!("{e:#}"));
    }
    failures
}

fn verify_inner(
    scenario: &str,
    route_name: Option<&str>,
    route_terrain: Option<&[Vec<Segment>]>,
    r: &Record,
    content: &Path,
    failures: &mut Vec<String>,
) -> Result<()> {
    ensure!(r.format == FORMAT, "record format {} is not {FORMAT}", r.format);
    ensure!(r.scenario == scenario, "the record is scenario {:?}, not the requested {scenario:?}", r.scenario);
    // WP-F8 §8: the prepared start.
    if let Err(e) = player_start_failures(r, content, failures) {
        failures.push(format!("{e:#}"));
    }
    match (&r.world, route_name) {
        (Some(_), None) => failures.push("the record has a world, but no route name was given (--route-name)".into()),
        (None, Some(name)) => failures.push(format!("a route name ({name:?}) was given, but the record has no world")),
        _ => {}
    }
    // PR 2: the terrain level exactly when the definition has a terrain mesh, for the definition's frame.
    let terrain_mesh = definition_terrain_mesh(&r.definition)?;
    match (&terrain_mesh, &r.terrain_level) {
        (Some(_), None) => failures.push("the definition has terrain_mesh, but the record has no terrain_level".into()),
        (None, Some(_)) => failures.push("the record has a terrain_level, but its definition has no terrain_mesh".into()),
        (Some(m), Some(t)) => {
            if t.frame != m.path() {
                failures.push(format!(
                    "terrain_level.frame {} is not the definition's terrain_mesh.frame {}",
                    path_id(&t.frame),
                    path_id(&m.path())
                ));
            }
            if t.mesh_digest.len() != 64 || !t.mesh_digest.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b)) {
                failures.push(format!("terrain_level.mesh_digest {:?} is not a BLAKE3 digest", t.mesh_digest));
            }
            if r.world.is_none() {
                failures.push("terrain_mesh without a world".into());
            }
        }
        (None, None) => {}
    }
    if terrain_mesh.is_some() && route_terrain.is_none() && r.world.is_some() {
        failures.push("the definition has terrain_mesh, but no route terrain list was given (--route)".into());
    }

    // WP-W6: a valley is the scenario's one environment.
    if definition_valley(&r.definition)?.is_some() {
        let sources: Vec<&str> = r.environments.iter().map(|e| e.source.as_str()).collect();
        if sources != [format!("{scenario}.valley")] {
            failures.push(format!("the definition has a valley, but the record's environments are {sources:?}, not {scenario}.valley"));
        }
    }

    // ---- Paths fixed by place ----
    for (i, e) in r.environments.iter().enumerate() {
        let want = pack_path(scenario, &format!("env-{i}.ucpack"));
        if e.pack != want {
            failures.push(format!("environments[{i}].pack is {:?}, expected {want:?}", e.pack));
        }
    }
    for (i, v) in r.vehicles.iter().enumerate() {
        let want = pack_path(scenario, &format!("vehicle-{i}.ucpack"));
        if v.pack != want {
            failures.push(format!("vehicles[{i}].pack is {:?}, expected {want:?}", v.pack));
        }
    }
    if let Some(w) = &r.world {
        let want = pack_path(scenario, "world.ucpack");
        if w.pack != want {
            failures.push(format!("world.pack is {:?}, expected {want:?}", w.pack));
        }
    }
    if let Some(b) = &r.bundle {
        let want = pack_path(scenario, "bundle.ucpack");
        if b.pack != want {
            failures.push(format!("bundle.pack is {:?}, expected {want:?}", b.pack));
        }
    }
    // WP-F8 §3.5: a bundle in every record (worldless ones included), and the actor pack.
    if r.bundle.is_none() {
        failures.push("the record has no bundle; every record has one (WP-F8 §3.5)".into());
    }
    match &r.actor {
        None => failures.push("the record has no actor pack (WP-F8 §3.5)".into()),
        Some(a) => {
            let want = pack_path(scenario, "actor.ucpack");
            if a.pack != want {
                failures.push(format!("actor.pack is {:?}, expected {want:?}", a.pack));
            }
        }
    }
    // A world exactly when the definition names one.
    if let Some(has) = definition_has_world(&r.definition)?
        && has != r.world.is_some()
    {
        failures.push(format!(
            "the definition names {} world, but the record {}",
            if has { "a" } else { "no" },
            if r.world.is_some() { "has one" } else { "has none" }
        ));
    }
    if !r.placements.is_empty() && r.world.is_none() {
        failures.push(format!("{} placements without a world (a worldless record has none)", r.placements.len()));
    }
    if !failures.is_empty() {
        return Ok(());
    }

    // ---- Each input, decoded, digest-checked and its contents exact ----
    let world = match &r.world {
        Some(w) => Some(load(content, &w.pack, &w.pack_digest, "world")?),
        None => None,
    };
    let world_section = match &world {
        Some(l) => {
            let worlds: Vec<&Section> = l.bundle.sections.iter().filter(|s| s.body.kind() == Kind::World).collect();
            let terrains = l.bundle.sections.iter().filter(|s| s.body.kind() == Kind::Terrain).count();
            ensure!(
                worlds.len() == 1 && l.bundle.sections.len() == 1 + terrains,
                "world pack: expected exactly one world section (and terrain sections), found {} sections",
                l.bundle.sections.len()
            );
            // The route's world section, identified by the route's `name` (§4), compared exactly.
            let name = route_name.unwrap_or_default();
            if worlds[0].id != name {
                failures.push(format!("world pack: the world section is {:?}, the route's name is {name:?}", worlds[0].id));
            }
            let world = match &worlds[0].body {
                Body::World(w) => w.clone(),
                _ => unreachable!(),
            };
            // The terrain sections (PR 2): exactly the route's terrain bodies, in the route's order, when the definition
            // has a terrain mesh; none otherwise (a PR 1 record, or a definition without one).
            let got: Vec<&str> = l.bundle.sections.iter().filter(|s| s.body.kind() == Kind::Terrain).map(|s| s.id.as_str()).collect();
            match (&terrain_mesh, route_terrain) {
                (None, _) => {
                    if terrains != 0 {
                        failures.push(format!("world pack: {terrains} terrain sections, but the definition has no terrain_mesh"));
                    }
                }
                (Some(_), Some(bodies)) => {
                    let root = world.frames.first().map(|f| f.path.clone()).unwrap_or_default();
                    let want: Vec<String> = bodies
                        .iter()
                        .map(|b| {
                            let mut p = root.clone();
                            p.extend(b.iter().cloned());
                            path_id(&p)
                        })
                        .collect();
                    if got != want {
                        failures.push(format!("world pack: terrain sections {got:?}, the route's terrain bodies are {want:?}"));
                    }
                }
                (Some(_), None) => {}
            }
            Some(world)
        }
        None => None,
    };
    let mut env_ids = Vec::new();
    let mut inputs: Vec<(String, Bundle)> = Vec::new();
    if let Some(l) = world {
        inputs.push((r.world.as_ref().unwrap().pack_digest.to_ascii_lowercase(), l.bundle));
    }
    for (i, e) in r.environments.iter().enumerate() {
        let l = load(content, &e.pack, &e.pack_digest, &format!("environments[{i}]"))?;
        // The section id: the route's environment id the source names, or the source itself without a world.
        let want = match &world_section {
            Some(w) => {
                let ids: Vec<&str> = w
                    .frames
                    .iter()
                    .filter_map(|f| f.environment.as_deref())
                    .filter(|id| crate::world_pack::same_container(id, &e.source))
                    .collect();
                match ids.as_slice() {
                    [id] => (*id).to_owned(),
                    _ => bail!("environments[{i}]: the world binds {} environments matching {:?}", ids.len(), e.source),
                }
            }
            None => e.source.clone(),
        };
        match l.bundle.sections.as_slice() {
            [s, t] if s.body.kind() == Kind::Environment && s.id == want && t.body.kind() == Kind::Interior && t.id == want => {}
            other => failures.push(format!(
                "environments[{i}]: expected exactly the environment and interior sections {want:?}, found {:?}",
                other.iter().map(|s| format!("{} {}", s.body.kind().name(), s.id)).collect::<Vec<_>>()
            )),
        }
        env_ids.push(want);
        inputs.push((e.pack_digest.to_ascii_lowercase(), l.bundle));
    }
    for (i, v) in r.vehicles.iter().enumerate() {
        let l = load(content, &v.pack, &v.pack_digest, &format!("vehicles[{i}]"))?;
        let mut kinds: Vec<(Kind, &str)> = l.bundle.sections.iter().map(|s| (s.body.kind(), s.id.as_str())).collect();
        kinds.sort();
        let r = v.record.as_str();
        if kinds != [(Kind::Vehicle, r), (Kind::Flight, r), (Kind::Quantum, r), (Kind::Interior, r), (Kind::Landing, r)] {
            failures.push(format!(
                "vehicles[{i}] ({}): expected exactly the vehicle, flight, quantum, landing and interior sections {:?}, found {:?}",
                v.pack,
                v.record,
                kinds.iter().map(|(k, id)| format!("{} {id}", k.name())).collect::<Vec<_>>()
            ));
        }
        inputs.push((v.pack_digest.to_ascii_lowercase(), l.bundle));
    }
    if let Some(a) = &r.actor {
        let l = load(content, &a.pack, &a.pack_digest, "actor")?;
        match l.bundle.sections.as_slice() {
            [s] if s.body.kind() == Kind::Actor => {}
            other => failures.push(format!(
                "actor ({}): expected exactly one actor section, found {:?}",
                a.pack,
                other.iter().map(|s| format!("{} {}", s.body.kind().name(), s.id)).collect::<Vec<_>>()
            )),
        }
        inputs.push((a.pack_digest.to_ascii_lowercase(), l.bundle));
    }

    // ---- The bundle: exactly the concatenation of its inputs, in order ----
    let Some(b) = &r.bundle else { return Ok(()) };
    let want_inputs = bundle_inputs(r);
    debug_assert_eq!(want_inputs, inputs.iter().map(|(d, _)| d.clone()).collect::<Vec<_>>());
    let got_inputs: Vec<String> = b.inputs.iter().map(|d| d.to_ascii_lowercase()).collect();
    if got_inputs != want_inputs {
        failures.push(format!(
            "bundle.inputs are {got_inputs:?}, expected the world, environment, vehicle and actor packs in order {want_inputs:?}"
        ));
    }
    let bundle = load(content, &b.pack, &b.digest, "bundle")?.bundle;
    let concat: Vec<Section> = inputs.into_iter().flat_map(|(_, b)| b.sections).collect();
    if bundle.sections != concat {
        failures.push("bundle: its sections are not the concatenation of its inputs' sections, in order".into());
    }
    if let Err(e) = crate::world_pack::check_bundle(&bundle) {
        failures.push(format!("bundle: {e:#}"));
    }

    // ---- Placements against the bundle, only with a world (placements without one are refused above) ----
    let Some(w) = world_section.as_ref() else { return Ok(()) };
    for p in &r.placements {
        let what = format!("placements[{}]", p.id);
        let Some(v) = r.vehicles.get(p.vehicle_index) else {
            failures.push(format!("{what}: vehicle_index {} out of range", p.vehicle_index));
            continue;
        };
        if !v.record.eq_ignore_ascii_case(&p.vehicle) {
            failures.push(format!("{what}: vehicle {:?} is not vehicles[{}] {:?}", p.vehicle, p.vehicle_index, v.record));
        }
        let areas: Vec<&uc_pack::world::LandingArea> =
            w.landing_areas.iter().filter(|l| l.guid.eq_ignore_ascii_case(&p.landing_area)).collect();
        let [area] = areas.as_slice() else {
            failures.push(format!("{what}: landing area {} names {} world landing areas", p.landing_area, areas.len()));
            continue;
        };
        let Some(env_id) = env_ids.get(p.environment_index) else {
            failures.push(format!("{what}: environment_index {} out of range", p.environment_index));
            continue;
        };
        if area.environment != *env_id {
            failures.push(format!("{what}: the landing area is in {}, not environments[{}] {env_id}", area.environment, p.environment_index));
        }
        if area.pad != p.pad {
            failures.push(format!("{what}: pad {:?} is not the world's {:?}", p.pad, area.pad));
        }
        let pads = bundle
            .sections
            .iter()
            .filter(|s| s.body.kind() == Kind::Environment && s.id == area.environment)
            .filter_map(|s| s.body.contact())
            .flat_map(|pack| &pack.poses)
            .filter(|pose| pose.id == area.pad && pose.kind == PoseKind::Pad)
            .count();
        if pads != 1 {
            failures.push(format!("{what}: {} Pad poses {} in {}", pads, area.pad, area.environment));
        }
    }
    let pilots = r.placements.iter().filter(|p| p.pilot).count();
    if !r.placements.is_empty() && pilots != 1 {
        failures.push(format!("{pilots} pilot placements, expected exactly one"));
    }
    Ok(())
}

#[cfg(test)]
#[path = "scenario_verify_tests.rs"]
mod tests;
