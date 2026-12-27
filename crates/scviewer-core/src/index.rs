//! Owned DataCore/index lifetimes and the persisted entity and geometry browser index.
use anyhow::{Context, Result};
use serde::{Deserialize, Serialize};
use starbreaker_datacore::{Database, QueryResultExt, loadout::EntityIndex, query::value::Value};
use starbreaker_p4k::MappedP4k;
use std::collections::{BTreeSet, HashMap};

self_cell::self_cell!(
    pub(crate) struct DatabaseCell {
        owner: Vec<u8>,
        #[covariant]
        dependent: Database,
    }
);
self_cell::self_cell!(
    pub(crate) struct IndexCell {
        owner: DatabaseCell,
        #[not_covariant]
        dependent: EntityIndex,
    }
);
pub(crate) struct Loaded {
    pub p4k: MappedP4k,
    pub index: IndexCell,
}
impl Loaded {
    pub fn open(path: &std::path::Path) -> Result<Self> {
        let p4k = MappedP4k::open(path)?;
        let dcb = if p4k.entry_case_insensitive(r"Data\Game2.dcb").is_some() {
            r"Data\Game2.dcb"
        } else {
            r"Data\Game.dcb"
        };
        let database = DatabaseCell::try_new(p4k.read_file(dcb)?, |b| Database::from_bytes(b))?;
        let index = IndexCell::new(database, |d| EntityIndex::new(d.borrow_dependent()));
        Ok(Self { p4k, index })
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct EntityHit {
    pub name: String,
    pub guid: String,
    pub geometry_path: Option<String>,
    pub category: String,
    pub display_name: Option<String>,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DirEntry {
    pub path: String,
    pub is_dir: bool,
    pub size: u64,
}
#[derive(Serialize, Deserialize)]
pub(crate) struct BrowserIndex {
    pub version: u32,
    pub build_id: String,
    pub exporter_version: String,
    pub entities: Vec<EntityHit>,
    pub paths: Vec<DirEntry>,
    /// Every object container (`.socpak`) in the archive, slash-normalised: game environments such as hangars.
    /// (bincode is positional: older indexes are rejected by CACHE_FORMAT_VERSION, not defaulted.)
    pub environments: Vec<String>,
}

pub(crate) fn parse_localization(data: &[u8]) -> HashMap<String, String> {
    String::from_utf8_lossy(data)
        .lines()
        .filter_map(|line| {
            let line = line.trim_start_matches('\u{feff}').trim();
            if line.starts_with([';', '#']) {
                return None;
            }
            line.split_once('=')
                .map(|(k, v)| (k.trim().to_lowercase(), v.trim().to_owned()))
        })
        .collect()
}
/// A loc key's text. The keys of `global.ini` may carry a `,P` suffix that the records leave out
/// (`parse_localization` keeps it).
pub(crate) fn localize(loc: &HashMap<String, String>, key: &str) -> Option<String> {
    let k = key.trim().trim_start_matches('@').to_lowercase();
    if k.is_empty() {
        return None;
    }
    loc.get(&k).or_else(|| loc.get(&format!("{k},p"))).cloned()
}
/// The list an entity belongs to, by its item type and sub-type (`EItemType`, `EItemSubType` in its `AttachDef`).
/// The Garage takes its fleet from "Ships" (`FSCGaragePolicy::IsFleetCandidate`): a salvageable wreck has a ship's type
/// and name too, but no crew.
fn category(item_type: &str, sub_type: &str, crewed: bool) -> &'static str {
    match (item_type, sub_type) {
        ("NOITEM_Vehicle", "Vehicle_Spaceship") if crewed => "Ships",
        ("NOITEM_Vehicle", "Vehicle_GroundVehicle") => "Ground Vehicles",
        ("WeaponGun" | "WeaponPersonal" | "WeaponMining" | "WeaponDefensive" | "WeaponAttachment", _) => "Weapons",
        ("Turret" | "TurretBase" | "Missile" | "MissileLauncher" | "GroundVehicleMissileLauncher" | "Bomb" | "BombLauncher", _) => "Weapons",
        _ => "Other",
    }
}
pub(crate) fn normalize(path: &str) -> String {
    path.replace('\\', "/").trim_matches('/').to_owned()
}
fn geometry(path: &str) -> bool {
    path.rsplit('.').next().is_some_and(|e| {
        ["cga", "cgf", "skin", "chr", "cdf"].contains(&e.to_ascii_lowercase().as_str())
    })
}
/// The browser index's file name in the cache: the cache format, the archive build and the exporter identity. The
/// identity is in the name, not only inside the file, so that two builds of different identities sharing one cache
/// each keep an index of their own instead of replacing each other's in turn (cross-review round 2). A build id
/// that is not a safe file name is named by its SHA-256.
pub(crate) fn file_name(build_id: &str, exporter: &str) -> String {
    let build = if build_id.chars().all(|c| c.is_ascii_alphanumeric() || c == '-') {
        build_id.to_owned()
    } else {
        crate::cache::digest(build_id.as_bytes())
    };
    let exporter = &crate::cache::digest(exporter.as_bytes())[..16];
    format!("entities.v{}.{build}.{exporter}.bin", crate::CACHE_FORMAT_VERSION)
}
impl BrowserIndex {
    pub fn decode(bytes: &[u8], build_id: &str) -> Option<Self> {
        use bincode::Options;
        let index: Self = bincode::DefaultOptions::new()
            .with_fixint_encoding()
            .with_limit(bytes.len() as u64)
            .reject_trailing_bytes()
            .deserialize(bytes)
            .ok()?;
        (index.version == crate::CACHE_FORMAT_VERSION
            && index.build_id == build_id
            && index.exporter_version == crate::EXPORTER_VERSION)
            .then_some(index)
    }
    pub fn build(loaded: &Loaded, build_id: &str) -> Result<Self> {
        let loc = parse_localization(
            &loaded
                .p4k
                .read_file(r"Data\Localization\english\global.ini")?,
        );
        let entities = loaded.index.with_dependent(|_, idx| -> Result<Vec<EntityHit>> {
            let db = idx.db;
            let attach = |field: &str| db.compile_rooted::<Value>(&format!("EntityClassDefinition.Components[SAttachableComponentParams].AttachDef.{field}"));
            let (name_key, item_type, sub_type) = (attach("Localization.Name")?, attach("Type")?, attach("SubType")?);
            let crew = db.compile_rooted::<Value>("EntityClassDefinition.Components[SEntityComponentCrewManifestParams]")?;
            let mut entities = Vec::new();
            for record in db.records_by_type_name("EntityClassDefinition").filter(|r|db.is_main_record(r)) {
                let full_name = db.resolve_string2(record.name_offset);
                let name = full_name.rsplit('.').next().unwrap_or(full_name).to_owned();
                let read = |query, field: &str| match db.query_single::<Value>(query, record).optional() {
                    Ok(value) => match value.flatten() {
                        Some(Value::String(s) | Value::Locale(s) | Value::Enum(s)) => s,
                        None => "",
                        Some(other) => { eprintln!("WARNING: skipping {field} for {name}: unexpected type {other:?}"); "" }
                    },
                    Err(error) => { eprintln!("WARNING: skipping {field} for {name}: {error}"); "" }
                };
                let display_name = localize(&loc, read(&name_key, "Localization.Name"));
                let crewed = match db.query_no_references(&crew, record) {
                    Ok(manifests) => !manifests.is_empty(),
                    // The component is there and does not read: a ship stays in the list.
                    Err(error) => { eprintln!("WARNING: the crew manifest of {name} does not read: {error}"); true }
                };
                let category = category(read(&item_type, "Type"), read(&sub_type, "SubType"), crewed);
                entities.push(EntityHit { geometry_path: idx.query_geometry_paths(record).0, guid: record.id.to_string(),
                    category: category.into(), display_name, name });
            }
            entities.sort_by(|a,b| (a.name.len(), &a.name).cmp(&(b.name.len(), &b.name)));
            Ok(entities)
        }).context("building entity index")?;
        let mut dirs = BTreeSet::new();
        let mut paths = Vec::new();
        for entry in loaded.p4k.entries().iter().filter(|e| geometry(&e.name)) {
            let path = normalize(&entry.name);
            let mut parent = path.as_str();
            while let Some((dir, _)) = parent.rsplit_once('/') {
                dirs.insert(dir.to_owned());
                parent = dir;
            }
            paths.push(DirEntry {
                path,
                is_dir: false,
                size: entry.uncompressed_size,
            });
        }
        paths.extend(dirs.into_iter().map(|path| DirEntry {
            path,
            is_dir: true,
            size: 0,
        }));
        paths.sort_by(|a, b| a.path.cmp(&b.path));
        let mut environments: Vec<String> = loaded.p4k.entries().iter()
            .filter(|e| e.name.to_ascii_lowercase().ends_with(".socpak"))
            .map(|e| normalize(&e.name))
            .collect();
        environments.sort();
        Ok(Self {
            version: crate::CACHE_FORMAT_VERSION,
            build_id: build_id.into(),
            exporter_version: crate::EXPORTER_VERSION.into(),
            entities,
            paths,
            environments,
        })
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn cache_header_rejects_outdated_build_version_and_exporter() {
        let mut index = BrowserIndex {
            version: crate::CACHE_FORMAT_VERSION,
            build_id: "build".into(),
            exporter_version: crate::EXPORTER_VERSION.into(),
            entities: Vec::new(),
            paths: Vec::new(),
            environments: Vec::new(),
        };
        let decode =
            |i: &BrowserIndex| BrowserIndex::decode(&bincode::serialize(i).unwrap(), "build");
        assert!(decode(&index).is_some());
        index.version += 1;
        assert!(decode(&index).is_none());
        index.version -= 1;
        index.exporter_version.push_str("-other");
        assert!(decode(&index).is_none());
        index.exporter_version = crate::EXPORTER_VERSION.into();
        index.build_id = "other".into();
        assert!(decode(&index).is_none());
        assert!(BrowserIndex::decode(&[255; 64], "build").is_none());
    }
    /// Two exporter identities sharing a cache name two index files; one identity and build, always the same one.
    #[test]
    fn the_index_file_name_carries_the_exporter_identity() {
        let name = file_name("80cee23f-e14a", crate::EXPORTER_VERSION);
        assert_eq!(name, file_name("80cee23f-e14a", crate::EXPORTER_VERSION));
        assert!(name.starts_with(&format!("entities.v{}.80cee23f-e14a.", crate::CACHE_FORMAT_VERSION)), "{name}");
        assert!(name.ends_with(".bin"), "{name}");
        assert_ne!(name, file_name("80cee23f-e14a", "abc:dirty=false:core=0123456789abcdef"));
        assert_ne!(name, file_name("another-build", crate::EXPORTER_VERSION));
        // An unsafe build id is named by its digest, never put in the name as it is.
        assert!(!file_name("../x y", crate::EXPORTER_VERSION).contains(".."));
    }
    #[test]
    fn localization_handles_bom_comments_case_and_equals() {
        let l = parse_localization("\u{feff};comment\n#comment\n ItEm = A=B \n".as_bytes());
        assert_eq!(l.len(), 1);
        assert_eq!(l["item"], "A=B");
    }
    /// The records name a key without the `,P` that `global.ini` may give it; a key of its own wins over that one.
    #[test]
    fn a_name_is_found_by_a_key_with_the_p_suffix() {
        let l = parse_localization("vehicle_NameA,P=Alpha\nvehicle_NameB=Beta\nvehicle_NameB,P=other\n".as_bytes());
        assert_eq!(localize(&l, "@vehicle_NameA").as_deref(), Some("Alpha"));
        assert_eq!(localize(&l, "@Vehicle_NameB").as_deref(), Some("Beta"));
        assert_eq!(localize(&l, "@vehicle_NameC"), None);
        assert_eq!(localize(&l, "@"), None);
    }
    /// The Garage offers "Ships": a wreck has a ship's type and is none.
    #[test]
    fn a_category_is_the_item_type_and_a_wreck_is_no_ship() {
        assert_eq!(category("NOITEM_Vehicle", "Vehicle_Spaceship", true), "Ships");
        assert_eq!(category("NOITEM_Vehicle", "Vehicle_Spaceship", false), "Other");
        assert_eq!(category("NOITEM_Vehicle", "Vehicle_GroundVehicle", false), "Ground Vehicles");
        assert_eq!(category("Missile", "Torpedo", false), "Weapons");
        assert_eq!(category("Usable", "UNDEFINED", false), "Other");
    }
}
