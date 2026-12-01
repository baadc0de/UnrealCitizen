//! WP-F10 §4: the archive-free pack checks of a prepared scenario record (format 35), run by
//! `scviewer scenario-verify --scenario <id> --record <file>` for the candidate and the published record alike.
//!
//! Checked here (the C++ deep check does levels, stamps, the route file and the archive build):
//! - the record's embedded `scenario` is the requested id, and every `pack` path is the one its place determines
//!   (`SCPacks/<id>/env-<i>.ucpack`, `vehicle-<i>.ucpack`, `world.ucpack`, `bundle.ucpack`);
//! - every pack file exists, decodes, and its digest (the BLAKE3 trailer) is the recorded one;
//! - each input's exact contents: an environment pack is one `environment` section named by the route's environment
//!   id (without a world, the definition's source); a vehicle pack is exactly its `vehicle` and `flight` sections
//!   under the bare class name; the world pack is exactly one `world` section whose id is the route's `name` (given by
//!   the caller from the route file, `--route-name`), and, from PR 2, the selected terrain;
//! - the bundle is exactly the concatenation of its inputs' sections in `inputs` order, and passes `check_bundle`;
//! - each placement against the bundle's world section and environment sections.
use crate::sim_pack::uc_pack::{self, Body, Bundle, Kind, PoseKind, Section};
use anyhow::{Context, Result, bail, ensure};
use serde::Deserialize;
use std::path::{Path, PathBuf};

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
    #[serde(default)]
    pub placements: Vec<Placement>,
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
pub const FORMAT: u32 = 35;

/// The path a pack must have, relative to `Content/`.
pub fn pack_path(scenario: &str, file: &str) -> String {
    format!("SCPacks/{scenario}/{file}")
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

/// Run every check; one line per failure, in a stable order. An empty list is a pass. `route_name` is the `name` of the
/// route file the definition's `world` names, as the caller read it (`--route-name`): required exactly when the record
/// has a world, whose section id must equal it.
pub fn verify(scenario: &str, route_name: Option<&str>, record: &Record, content: &Path) -> Vec<String> {
    let mut failures = Vec::new();
    if let Err(e) = verify_inner(scenario, route_name, record, content, &mut failures) {
        failures.push(format!("{e:#}"));
    }
    failures
}

fn verify_inner(scenario: &str, route_name: Option<&str>, r: &Record, content: &Path, failures: &mut Vec<String>) -> Result<()> {
    ensure!(r.format == FORMAT, "record format {} is not {FORMAT}", r.format);
    ensure!(r.scenario == scenario, "the record is scenario {:?}, not the requested {scenario:?}", r.scenario);
    match (&r.world, route_name) {
        (Some(_), None) => failures.push("the record has a world, but no route name was given (--route-name)".into()),
        (None, Some(name)) => failures.push(format!("a route name ({name:?}) was given, but the record has no world")),
        _ => {}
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
    if r.world.is_some() != r.bundle.is_some() {
        failures.push("a record has a bundle exactly when it has a world".into());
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
            // PR 1 records carry no terrain mesh, so their world pack carries no terrain section.
            ensure!(terrains == 0, "world pack: {terrains} terrain sections, but the record has no terrain mesh");
            // The route's world section, identified by the route's `name` (§4), compared exactly.
            let name = route_name.unwrap_or_default();
            if worlds[0].id != name {
                failures.push(format!("world pack: the world section is {:?}, the route's name is {name:?}", worlds[0].id));
            }
            match &worlds[0].body {
                Body::World(w) => Some(w.clone()),
                _ => unreachable!(),
            }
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
            [s] if s.body.kind() == Kind::Environment && s.id == want => {}
            other => failures.push(format!(
                "environments[{i}]: expected one environment section {want:?}, found {:?}",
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
        if kinds != [(Kind::Vehicle, v.record.as_str()), (Kind::Flight, v.record.as_str())] {
            failures.push(format!(
                "vehicles[{i}]: expected exactly the vehicle and flight sections {:?}, found {:?}",
                v.record,
                kinds.iter().map(|(k, id)| format!("{} {id}", k.name())).collect::<Vec<_>>()
            ));
        }
        inputs.push((v.pack_digest.to_ascii_lowercase(), l.bundle));
    }

    // ---- The bundle: exactly the concatenation of its inputs, in order ----
    let Some(b) = &r.bundle else { return Ok(()) };
    let want_inputs: Vec<&str> = inputs.iter().map(|(d, _)| d.as_str()).collect();
    let got_inputs: Vec<String> = b.inputs.iter().map(|d| d.to_ascii_lowercase()).collect();
    if got_inputs != want_inputs {
        failures.push(format!("bundle.inputs are {got_inputs:?}, expected the world, environment and vehicle packs in order {want_inputs:?}"));
    }
    let bundle = load(content, &b.pack, &b.digest, "bundle")?.bundle;
    let concat: Vec<Section> = inputs.into_iter().flat_map(|(_, b)| b.sections).collect();
    if bundle.sections != concat {
        failures.push("bundle: its sections are not the concatenation of its inputs' sections, in order".into());
    }
    if let Err(e) = crate::world_pack::check_bundle(&bundle) {
        failures.push(format!("bundle: {e:#}"));
    }

    // ---- Placements against the bundle ----
    let w = world_section.as_ref().expect("a bundle has a world");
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
