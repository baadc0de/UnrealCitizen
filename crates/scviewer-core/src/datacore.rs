//! One DataCore record as JSON (`Session::datacore_record`), so hosts read game values at run time instead of
//! copying them: lookup and shape are StarBreaker's `query::record_json` (the `dcb query` value shape, `__type` on
//! objects, references as record GUIDs that resolve by another lookup).
use crate::Session;
use anyhow::{Result, anyhow, bail};
use starbreaker_datacore::query::record_json::{find_records, record_json, value_to_json};
use starbreaker_datacore::query::value::Value;

impl Session {
    /// The record `name_or_guid` names — `Type.Name`, a bare record name (exact, case-insensitive) or a GUID — as
    /// JSON with `__record_name` / `__record_id`. An error when none or several records match.
    pub fn datacore_record(&self, name_or_guid: &str) -> Result<serde_json::Value> {
        let loaded = self.loaded()?;
        loaded.index.with_dependent(|_, idx| -> Result<_> {
            let db = idx.db;
            let matches = find_records(db, name_or_guid);
            match matches.as_slice() {
                [] => bail!("no DataCore record named {name_or_guid:?}"),
                [record] => Ok(record_json(db, record)?),
                several => {
                    let names: Vec<_> = several.iter().map(|r| db.resolve_string2(r.name_offset)).collect();
                    Err(anyhow!(
                        "{name_or_guid:?} names {} DataCore records; use Type.Name or a GUID: {}",
                        names.len(),
                        names.join(", ")
                    ))
                }
            }
        })
    }

    /// The components of the types `kinds` of the entity record `name_or_guid` names, in [`Self::datacore_record`]'s shape
    /// (`Components`, `__record_name`, `__record_id`); `None` when there is no such record. For ships and their items, whose
    /// whole records often cannot be read as a tree: the states and transitions of `SInteractionStateMachineParams` point at
    /// each other, so that a door's record would become millions of values.
    pub fn datacore_components(&self, name_or_guid: &str, kinds: &[&str]) -> Result<Option<serde_json::Value>> {
        let loaded = self.loaded()?;
        loaded.index.with_dependent(|_, idx| -> Result<_> {
            let db = idx.db;
            let matches = find_records(db, name_or_guid);
            let record = match matches.as_slice() {
                [] => return Ok(None),
                [record] => record,
                several => bail!("{name_or_guid:?} names {} DataCore records", several.len()),
            };
            let mut components = Vec::new();
            for kind in kinds {
                let path = db.compile_path::<Value>(record.struct_id(), &format!("Components[{kind}]"))?;
                components.extend(db.query_no_references(&path, record)?.iter().map(value_to_json));
            }
            Ok(Some(serde_json::json!({
                "__record_name": db.resolve_string2(record.name_offset),
                "__record_id": record.id.to_string(),
                "Components": components,
            })))
        })
    }

    /// The vehicle file of `EntityClassDefinition.<entity>` as the game reads it for this record: its modification applied,
    /// skipped parts left out. `None` for a record that names no file, an error when the file cannot be read.
    pub fn vehicle_file(&self, entity: &str) -> Result<Option<starbreaker_3d::VehicleFile>> {
        let loaded = self.loaded()?;
        loaded.index.with_dependent(|_, idx| -> Result<_> {
            let name = format!("EntityClassDefinition.{entity}");
            let matches = find_records(idx.db, &name);
            let [record] = matches.as_slice() else { bail!("{} DataCore records are named {name}", matches.len()) };
            starbreaker_3d::vehicle_file(idx.db, &loaded.p4k, record).map_err(|e| anyhow!("{name}: vehicle file {e}"))
        })
    }
}

/// One property of a DataCore struct as the record schema declares it (WP-F5 §5.2: the flight inventory's archive test
/// walks these). `ty` names the declared type: a primitive (`Single`, `Boolean`, `Int32`, `String`, `Locale`, …),
/// `enum <Name>`, a struct by value `<Struct>`, a strong pointer `*<Struct>`, a weak pointer `~<Struct>`, a record
/// reference `&<Struct>`; an array wraps it in brackets (`[AeroSurface]`, `[Boolean]`).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SchemaField {
    pub name: String,
    pub ty: String,
    /// The struct a by-value, pointer or reference member declares (its own fields walk from there); `None` for a
    /// primitive or an enum.
    pub target: Option<String>,
}

impl Session {
    /// The fields of DataCore struct `name`, inherited ones first, as the record schema declares them.
    pub fn datacore_schema(&self, name: &str) -> Result<Vec<SchemaField>> {
        use starbreaker_datacore::enums::{ConversionType, DataType};
        let loaded = self.loaded()?;
        loaded.index.with_dependent(|_, idx| -> Result<_> {
            let db = idx.db;
            let index = db.struct_index_by_name(name).ok_or_else(|| anyhow!("no DataCore struct {name:?}"))?;
            db.all_properties(index)
                .into_iter()
                .map(|p| {
                    let data = DataType::try_from(p.data_type).map_err(|e| anyhow!("{name}: {e:?}"))?;
                    let conversion = ConversionType::try_from(p.conversion_type).map_err(|e| anyhow!("{name}: {e:?}"))?;
                    let struct_name = || db.resolve_string2(db.struct_def(i32::from(p.struct_index)).name_offset).to_owned();
                    let (base, target) = match data {
                        DataType::Class => (struct_name(), Some(struct_name())),
                        DataType::StrongPointer => (format!("*{}", struct_name()), Some(struct_name())),
                        DataType::WeakPointer => (format!("~{}", struct_name()), Some(struct_name())),
                        DataType::Reference => (format!("&{}", struct_name()), Some(struct_name())),
                        DataType::EnumChoice => {
                            (format!("enum {}", db.resolve_string2(db.enum_def(i32::from(p.struct_index)).name_offset)), None)
                        }
                        other => (format!("{other:?}"), None),
                    };
                    let ty = if conversion == ConversionType::Attribute { base } else { format!("[{base}]") };
                    Ok(SchemaField { name: db.resolve_string2(p.name_offset).to_owned(), ty, target })
                })
                .collect()
        })
    }

    /// Every main record whose struct is `type_name` (WP-F7 §2: the landing inventory's union of leaves), as
    /// `datacore_record` gives each, in database order.
    pub fn datacore_records_of_type(&self, type_name: &str) -> Result<Vec<serde_json::Value>> {
        let loaded = self.loaded()?;
        loaded.index.with_dependent(|_, idx| -> Result<_> {
            let db = idx.db;
            let index = db.struct_index_by_name(type_name).ok_or_else(|| anyhow!("no DataCore struct {type_name:?}"))?;
            db.records()
                .iter()
                .filter(|r| db.is_main_record(r) && r.struct_index == index)
                .map(|r| Ok(record_json(db, r)?))
                .collect()
        })
    }

    /// The values of DataCore enumeration `name`, in declaration order.
    pub fn datacore_enum(&self, name: &str) -> Result<Vec<String>> {
        let loaded = self.loaded()?;
        loaded.index.with_dependent(|_, idx| -> Result<_> {
            let db = idx.db;
            let index = (0..db.enum_defs().len() as i32)
                .find(|&i| db.resolve_string2(db.enum_def(i).name_offset) == name)
                .ok_or_else(|| anyhow!("no DataCore enumeration {name:?}"))?;
            Ok(db.enum_options(index).iter().map(|&s| db.resolve_string2(s).to_owned()).collect())
        })
    }
}
