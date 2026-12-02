//! Always-on checks of the flight inventory (WP-F5 §5.2): its rows are unique and well formed, and its C and U rows are
//! exactly flight schema 2's own leaves, path and type, both ways (the archive test then ties the rows to the record
//! schema and to the records).
use super::*;
use std::collections::{BTreeMap, BTreeSet};
use uc_pack::flight::ext::{Leaf, Sign, SurfaceExt};

/// A leaf's pack type, spelled as the inventory spells it.
pub(crate) fn leaf_type(leaf: &Leaf<'_>) -> &'static str {
    match leaf {
        Leaf::Scalar(Sign::NonNeg, _) => "Scalar(NonNeg)",
        Leaf::Scalar(Sign::Signed, _) => "Scalar(Signed)",
        Leaf::Pair(Sign::NonNeg, _) => "Pair(NonNeg)",
        Leaf::Pair(Sign::Signed, _) => "Pair(Signed)",
        Leaf::Triple(Sign::NonNeg, _) => "Triple(NonNeg)",
        Leaf::Triple(Sign::Signed, _) => "Triple(Signed)",
        Leaf::Int(..) => "Int(0..=2^31-1)",
        Leaf::Flag(_) => "Flag",
        Leaf::Flags(_) => "List(Flag)",
        Leaf::Enum(..) => "Enum(EMotionProcessorLimiterType)",
        Leaf::Curve(_) => "Curve",
        Leaf::Name(_) => "Name",
        Leaf::Guid(_) => "Ref(CapacitorAssignmentInputOutputDef)",
    }
}

/// `(record type root, path below it)` of a `FlightExt::visit` path: `AeroSurface[i].p` and `SCItemThrusterParams[i].p`
/// lose their index, and a capacitor reference's own leaves belong to `CapacitorAssignmentInputOutputDef`.
pub(crate) fn split(visit_path: &str) -> (&'static str, String) {
    let (head, rest) = visit_path.split_once('.').expect("a rooted path");
    let root = head.split('[').next().unwrap();
    for field in ["capacitorAssignmentInputOutputRegenNavMode", "capacitorAssignmentInputOutputRegen", "capacitorAssignmentInputOutputUsage"] {
        if let Some((_, inner)) = rest.split_once(&format!("{field}.")) {
            return ("CapacitorAssignmentInputOutputDef", inner.to_owned());
        }
    }
    (visit_prefix(root), rest.to_owned())
}

#[test]
fn rows_are_unique_and_well_formed() {
    for t in RECORD_TYPES {
        let mut seen = BTreeSet::new();
        for e in t.entries {
            assert!(seen.insert(e.path), "{}: {} twice", t.root, e.path);
            assert!(!e.source.is_empty() && !e.note.is_empty(), "{}: {}", t.root, e.path);
            match e.class {
                Class::X | Class::Z => assert_eq!(e.ty, "—", "{}", e.path),
                Class::Container => assert!(!e.ty.contains('('), "{}: a container names a layout", e.path),
                Class::S1 => assert_eq!(e.ty, "schema 1 (WP-F2)", "{}", e.path),
                Class::U | Class::C => assert!(e.ty != "—", "{}", e.path),
            }
            // Every nested row sits below a container row of its own record type.
            if let Some((parent, _)) = e.path.rsplit_once('.') {
                let p = t.entries.iter().find(|p| p.path == parent);
                assert!(p.is_some_and(|p| p.class == Class::Container), "{}: {} has no container {parent}", t.root, e.path);
            }
        }
    }
}

#[test]
fn carried_and_used_rows_are_schema_2s_leaves_both_ways() {
    let mut f: uc_pack::Flight =
        serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).expect("the flight fixture");
    let ext = f.ext.as_mut().expect("the fixture is schema 2");
    ext.surfaces.0.push(SurfaceExt {
        detach_parent_part_name: uc_pack::flight::ext::Name(String::new()),
        flat_plate_surface: uc_pack::flight::ext::Flag(false),
        flat_plate_multiplier: uc_pack::flight::ext::NonNeg(0),
        min_lift: uc_pack::flight::ext::NonNeg(0),
        lift_level_flight: uc_pack::flight::ext::NonNeg(0),
        negative_aoa_multiplier: uc_pack::flight::ext::NonNeg(0),
        torque_multiplier: [uc_pack::flight::ext::NonNeg(0); 3],
    });
    let mut leaves = BTreeMap::<(&str, String), &str>::new();
    ext.visit(&mut |path, leaf| {
        let key = split(path);
        let ty = leaf_type(&leaf);
        if let Some(old) = leaves.insert(key.clone(), ty) {
            assert_eq!(old, ty, "{key:?} visited with two types");
        }
    });
    let mut rows = BTreeMap::<(&str, String), &str>::new();
    for t in RECORD_TYPES {
        for e in t.entries.iter().filter(|e| matches!(e.class, Class::C | Class::U)) {
            // The surfaces are schema 2's per-surface list, not a leaf.
            if e.ty != "List(AeroSurface)" {
                rows.insert((t.root, e.path.to_owned()), e.ty);
            }
        }
    }
    let missing: Vec<_> = rows.keys().filter(|k| !leaves.contains_key(*k)).collect();
    let extra: Vec<_> = leaves.keys().filter(|k| !rows.contains_key(*k)).collect();
    assert!(missing.is_empty() && extra.is_empty(), "rows without a leaf {missing:?}; leaves without a row {extra:?}");
    assert_eq!(rows, leaves, "every row's type is its leaf's");
    // The U rows are the reference model's inputs (WP-F5 §5.3): six coefficients and five curves.
    let used: Vec<_> = IFCS.entries.iter().filter(|e| e.class == Class::U).map(|e| e.path).collect();
    assert_eq!(used.len(), 11, "{used:?}");
}
