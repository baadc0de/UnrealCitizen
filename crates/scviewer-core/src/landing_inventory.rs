//! The landing section's inventory (WP-F7 §2's leaf table, which is this file's text): every path of
//! `VehicleLandingGearSystem`, the record a ship's `VehicleComponentParams.landingSystem` names, classified once.
//! - **U** (used): the three spring lengths, read by F7's rules after the client's sanitation (mm, F2's rounding);
//! - **C** (carried): stored as the record's native type (`f32` bits, a `bool`, a string), unread;
//! - **X** (excluded): not stored, with its reason;
//! - **Container**: a struct (or, for `gears`, the array's element struct) the walk expands by the layout named in `ty`.
//!
//! Each row gives its path below `VehicleLandingGearSystem`, its class, the kind-9 field that holds it (`—` for X), the
//! type the DataCore record schema declares (as [`crate::SchemaField::ty`] spells it) and its unit or reason. The
//! archive test (`tests/landing_data.rs`) walks the record schema from its root with
//! [`crate::flight_inventory::compare_schema`] and checks the walk against these rows both ways, and checks the union
//! of every exported record's leaves against them; an always-on test checks the rows against the section's fields.
//! `gears[].spring` holds only `VehicleLandingGearSpring` (Z: no other type, checked at extraction) and is null on 6 of
//! LIVE 4.10.2's 520 gears; a `gears` slot can be null (`ORIG_300i_LandingSystem`), skipped and counted.
use crate::flight_inventory::{Class, Entry, RecordType};
use Class::*;

const fn e(path: &'static str, class: Class, ty: &'static str, source: &'static str, note: &'static str) -> Entry {
    Entry { path, class, ty, source, note }
}

const ALL: [Entry; 26] = [
    e("fragment", X, "—", "String", "an animation fragment (presentation, F9)"),
    e("fragmentDeploy", X, "—", "String", "an animation fragment (presentation, F9)"),
    e("fragmentRetract", X, "—", "String", "an animation fragment (presentation, F9)"),
    e("fragmentCompress", X, "—", "String", "an animation fragment (presentation, F9)"),
    e("altitudeToExtraGears", C, "altitude_to_extra_gears", "Single", "m"),
    e("gears", Container, "VehicleLandingGear", "[*VehicleLandingGear]", "record order, null slots skipped and counted (null_slots)"),
    e("gears.scopeContext", X, "—", "String", "a presentation scope name"),
    e("gears.vehicleScopeContext", X, "—", "String", "a presentation scope name"),
    e("gears.bone", C, "gears[].bone", "String", "the join's evidence"),
    e("gears.mass", C, "gears[].mass", "Single", "kg (D22), springless gears included"),
    e("gears.alwaysVisible", X, "—", "Boolean", "presentation"),
    e("gears.geometry", X, "—", "GlobalResourceGeometry", "the gear's geometry (the vehicle section's landing-gear aperture carries it)"),
    e("gears.spring", Container, "VehicleLandingGearSpring", "*VehicleLandingGearSpring", "nullable (a springless gear); no other type (Z)"),
    e("gears.spring.lengthTarget", U, "gears[].spring.raw_lengths[1], lengths_mm[1]", "Single", "m; sanitised, mm (F2's rounding)"),
    e("gears.spring.lengthMin", U, "gears[].spring.raw_lengths[0], lengths_mm[0]", "Single", "m; sanitised, mm (F2's rounding)"),
    e("gears.spring.lengthMax", U, "gears[].spring.raw_lengths[2], lengths_mm[2]", "Single", "m; sanitised, mm (F2's rounding)"),
    e("gears.spring.stiffness", C, "gears[].spring.stiffness", "Single", "as authored (D22)"),
    e("gears.spring.damping", C, "gears[].spring.damping", "Single", "as authored (D22)"),
    e("gears.spring.springBone", C, "gears[].spring.spring_bone", "String", "the join's evidence"),
    e("gears.spring.offset", C, "gears[].spring.offset", "Vec3", "m, record (x, y, z); the support point's derivation"),
    e("gears.spring.rotationalOffset", C, "gears[].spring.rotational_offset", "Vec3", "degrees, record (x, y, z); the support point's derivation"),
    e("gears.spring.followBoneAnimation", C, "gears[].spring.follow_bone_animation", "Boolean", "—"),
    e("allowReverseDockingRequest", C, "allow_reverse_docking_request", "Boolean", "docking (Phase 2)"),
    e("commandModuleParams", X, "command_module (presence)", "*VehicleCommandModuleParams", "docking of command modules, not landing; only its presence is carried (null on the route)"),
    // The record's own identity, carried beside the leaves.
    e("__record_name", C, "system", "—", "the record's name"),
    e("__record_id", C, "system_guid", "—", "the record's GUID, 16 bytes in record order"),
];
/// The schema rows (the record's own identity rows are not schema members).
const SCHEMA: [Entry; 24] = {
    let mut out = [ALL[0]; 24];
    let mut i = 0;
    while i < 24 {
        out[i] = ALL[i];
        i += 1;
    }
    out
};
/// `VehicleLandingGearSystem`'s inventory: the schema's rows (the walk compares these both ways).
pub const SYSTEM: RecordType = RecordType { root: "VehicleLandingGearSystem", entries: &SCHEMA };
/// Every row, the record identity included (what the section holds).
pub const ROWS: &[Entry] = &ALL;

#[cfg(test)]
mod tests {
    use super::*;

    /// Every U and C row names a field the section holds, each once; X rows give a reason; paths are unique.
    #[test]
    fn the_rows_name_the_sections_fields_once() {
        let stored: Vec<&str> = ROWS.iter().filter(|e| matches!(e.class, U | C)).map(|e| e.ty).collect();
        let unique: std::collections::BTreeSet<&str> = stored.iter().copied().collect();
        assert_eq!(unique.len(), stored.len(), "each field once");
        // The section's fields (WP-F7 §2's wire layout), each named by a row.
        for field in [
            "system",
            "system_guid",
            "altitude_to_extra_gears",
            "allow_reverse_docking_request",
            "gears[].bone",
            "gears[].mass",
            "gears[].spring.stiffness",
            "gears[].spring.damping",
            "gears[].spring.offset",
            "gears[].spring.rotational_offset",
            "gears[].spring.spring_bone",
            "gears[].spring.follow_bone_animation",
        ] {
            assert!(stored.contains(&field), "{field}");
        }
        assert_eq!(ROWS.iter().filter(|e| e.class == U).count(), 3, "the three lengths are the used leaves");
        assert!(ROWS.iter().any(|e| e.path == "commandModuleParams" && e.ty.contains("command_module")));
        let paths: std::collections::BTreeSet<&str> = ROWS.iter().map(|e| e.path).collect();
        assert_eq!(paths.len(), ROWS.len());
        assert!(ROWS.iter().filter(|e| e.class == X).all(|e| !e.note.is_empty()));
        assert_eq!(SYSTEM.entries.len() + 2, ROWS.len());
    }
}
