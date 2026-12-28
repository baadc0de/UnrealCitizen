//! WP-F5 §8 "Malformed input at extraction", on synthetic records (always on): flight schema 2's writer reads the
//! fixture's leaves back from record JSON built from them, and refuses a missing leaf, a non-finite source float, an
//! unknown enumeration value, a nonzero `modifiers` reference, a non-empty `gimbalInteractionStateOverrides`, a curve of
//! 64 points and an unresolved reference; the inventory walk refuses an unclassified leaf in a synthetic schema.
use super::*;
use crate::flight_inventory::{self, Class};
use serde_json::json;
use std::collections::BTreeMap;
use uc_pack::flight::ext::Leaf;

/// Capacitor records by GUID.
struct Table(BTreeMap<String, J>);
impl Records for Table {
    fn record(&self, guid: &str) -> Result<J> {
        self.0.get(guid).cloned().with_context(|| format!("no record {guid}"))
    }
}

fn set(root: &mut J, path: &str, value: J) {
    let mut cur = root;
    let keys: Vec<&str> = path.split('.').collect();
    for k in &keys[..keys.len() - 1] {
        cur = cur.as_object_mut().unwrap().entry(k.to_string()).or_insert_with(|| json!({}));
    }
    cur.as_object_mut().unwrap().insert(keys[keys.len() - 1].to_string(), value);
}
fn float(bits: u32) -> J {
    json!(f32::from_bits(bits))
}

/// Record JSON (the controller with its surfaces, each thruster, the capacitor table) holding exactly `ext`'s leaves.
fn records(ext: &FlightExt) -> (J, Vec<J>, Table) {
    let zero = "00000000-0000-0000-0000-000000000000";
    let mut ifcs = json!({ "modifiers": zero, "modifiersLegacy": zero });
    let mut surfaces = vec![json!({}); ext.surfaces.0.len()];
    let mut thrusters = vec![json!({ "gimbalInteractionStateOverrides": [] }); ext.thrusters.0.len()];
    let mut table = BTreeMap::new();
    let mut guids = BTreeMap::<String, String>::new();
    ext.visit(&mut |path, leaf| {
        let value = match leaf {
            Leaf::Scalar(_, b) => float(b),
            Leaf::Pair(_, b) => json!({ "x": float(b[0]), "y": float(b[1]) }),
            Leaf::Triple(_, b) => json!({ "x": float(b[0]), "y": float(b[1]), "z": float(b[2]) }),
            Leaf::Int(v, _) => json!(v),
            Leaf::Flag(b) => json!(b),
            Leaf::Flags(f) => json!(f.iter().map(|f| f.0).collect::<Vec<_>>()),
            Leaf::Enum(t, c) => json!(t[c as usize]),
            Leaf::Curve(c) => json!({
                "useLUT": c.use_lut.0,
                "points": c.points.0.iter().map(|p| json!({ "x": float(p[0].0), "y": float(p[1].0) })).collect::<Vec<_>>(),
            }),
            Leaf::Name(n) => json!(n),
            Leaf::Guid(g) => {
                guids.insert(path.to_owned(), g.to_owned());
                json!(g)
            }
        };
        let referenced = guids.iter().find_map(|(p, g)| path.strip_prefix(&format!("{p}.")).map(|i| (g.clone(), i.to_owned())));
        if let Some((guid, inner)) = referenced {
            let record = table.entry(guid).or_insert_with(|| json!({ "__type": "CapacitorAssignmentInputOutputDef" }));
            set(record, &inner, value);
            return;
        }
        let (head, rest) = path.split_once('.').unwrap();
        let index = |h: &str| h.split(['[', ']']).nth(1).unwrap().parse::<usize>().unwrap();
        match head {
            "IFCSParams" => set(&mut ifcs, rest, value),
            h if h.starts_with("AeroSurface") => set(&mut surfaces[index(h)], rest, value),
            h => set(&mut thrusters[index(h)], rest, value),
        }
    });
    for s in &mut surfaces {
        complete(&flight_inventory::AERO_SURFACE, s);
    }
    for t in &mut thrusters {
        complete(&flight_inventory::THRUSTER, t);
    }
    complete(&flight_inventory::IFCS, &mut ifcs);
    set(&mut ifcs, "aeroSurfaces", J::Array(surfaces));
    (ifcs, thrusters, Table(table))
}

/// Gives a synthetic record what a DataCore record always has: each container's `__type` (the layout its row expands)
/// and every row the extension does not store (S1 and X), as null.
fn complete(t: &flight_inventory::RecordType, record: &mut J) {
    for e in t.entries {
        let mut cur = &mut *record;
        let keys: Vec<&str> = e.path.split('.').collect();
        for k in &keys[..keys.len() - 1] {
            cur = cur.as_object_mut().unwrap().entry(k.to_string()).or_insert_with(|| json!({}));
        }
        let slot = cur.as_object_mut().unwrap().entry(keys[keys.len() - 1].to_string()).or_insert(J::Null);
        if e.class == Class::Container {
            if slot.is_null() {
                *slot = json!({});
            }
            slot.as_object_mut().unwrap().insert("__type".into(), json!(e.ty));
        }
    }
}

#[test]
fn thruster_fuel_micro_units_are_converted_to_standard_units() {
    let mut expected = fixture();
    let (ifcs, mut thrusters, table) = records(&expected);
    thrusters[0]["fuelBurnRatePer10KNewtonRN"] = json!({
        "__type": "SMicroResourceUnit", "microResourceUnits": 7,
    });
    expected.thrusters.0[0].fuel_burn_rate_per_10k_newton_rn = uc_pack::flight::ext::NonNeg(0.000007f32.to_bits());
    assert_eq!(extract(&ifcs, &thrusters, &table).unwrap(), expected);

    for malformed in [J::Null, json!(-1), json!(2_147_483_648i64)] {
        thrusters[0]["fuelBurnRatePer10KNewtonRN"]["microResourceUnits"] = malformed;
        let err = extract(&ifcs, &thrusters, &table).unwrap_err();
        assert!(format!("{err:#}").contains("thruster 0: fuelBurnRatePer10KNewtonRN.microResourceUnits"), "{err:#}");
    }
}

#[test]
fn a_polymorphic_member_of_another_type_is_refused_at_extraction() {
    let (ifcs, mut thrusters, table) = records(&fixture());
    thrusters[2]["fuelBurnRatePer10KNewtonRN"]["__type"] = json!("SPowerResourceUnit");
    let e = format!("{:#}", extract(&ifcs, &thrusters, &table).unwrap_err());
    assert!(
        e.contains("synthetic: thruster 2: SCItemThrusterParams: fuelBurnRatePer10KNewtonRN holds a SPowerResourceUnit"),
        "{e}"
    );
    let mut other = ifcs.clone();
    other["fuelUsageParams"]["idleCost"]["__type"] = json!("SPowerResourceUnit");
    let e = format!("{:#}", extract(&other, &records(&fixture()).1, &table).unwrap_err());
    assert!(e.contains("IFCSParams: fuelUsageParams.idleCost holds a SPowerResourceUnit"), "{e}");
}

fn fixture() -> FlightExt {
    let f: Flight = serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap();
    let mut ext = f.ext.unwrap();
    ext.surfaces.0.push(SurfaceExt {
        detach_parent_part_name: uc_pack::flight::ext::Name("Wing_Left".into()),
        flat_plate_surface: uc_pack::flight::ext::Flag(true),
        flat_plate_multiplier: uc_pack::flight::ext::NonNeg(0.5f32.to_bits()),
        min_lift: uc_pack::flight::ext::NonNeg(0.6f32.to_bits()),
        lift_level_flight: uc_pack::flight::ext::NonNeg(0),
        negative_aoa_multiplier: uc_pack::flight::ext::NonNeg(1f32.to_bits()),
        torque_multiplier: [uc_pack::flight::ext::NonNeg(1f32.to_bits()); 3],
    });
    ext
}

fn extract(ifcs: &J, thrusters: &[J], table: &Table) -> Result<FlightExt> {
    extension(table, ifcs, thrusters, "synthetic")
}

#[test]
fn the_writer_reads_every_leaf_back() {
    let ext = fixture();
    let (ifcs, thrusters, table) = records(&ext);
    assert_eq!(extract(&ifcs, &thrusters, &table).unwrap(), ext);
}

#[test]
fn malformed_records_are_refused_at_extraction() {
    let ext = fixture();
    let (ifcs, thrusters, table) = records(&ext);
    let refused = |ifcs: &J, thrusters: &[J], table: &Table, why: &str| {
        let e = format!("{:#}", extract(ifcs, thrusters, table).unwrap_err());
        assert!(e.contains(why), "expected {why:?} in {e}");
    };
    // A missing leaf names its path.
    let mut missing = ifcs.clone();
    missing["jerkProfile"].as_object_mut().unwrap().remove("angJerkTime");
    refused(&missing, &thrusters, &table, "synthetic: missing jerkProfile.angJerkTime");
    let mut missing = thrusters.clone();
    missing[3]["gimbal"]["yawAxis"].as_object_mut().unwrap().remove("accel");
    refused(&ifcs, &missing, &table, "synthetic: thruster 3: missing gimbal.yawAxis.accel");
    // A non-finite source float: beyond f32 it is refused; DataCore's JSON writes NaN and infinity as null, which reads
    // as missing.
    let mut big = ifcs.clone();
    big["linearAccelDecay"] = json!(1e39);
    refused(&big, &thrusters, &table, "linearAccelDecay = 1000000000000000000000000000000000000000 is not a finite f32");
    let mut null = ifcs.clone();
    null["angularAccelDecay"] = J::Null;
    refused(&null, &thrusters, &table, "missing angularAccelDecay");
    // A value an f32 cannot hold exactly is not the record's own bits.
    let mut wide = ifcs.clone();
    wide["scmMaxDragMultiplier"] = json!(0.1f64);
    refused(&wide, &thrusters, &table, "scmMaxDragMultiplier = 0.1 is not a finite f32");
    // An unknown enumeration value.
    let mut unknown = ifcs.clone();
    unknown["speedProfile"]["angularVelocityLimiter"] = json!("Spherical");
    refused(&unknown, &thrusters, &table, "unknown EMotionProcessorLimiterType value \"Spherical\"");
    // A nonzero `modifiers` reference, and `modifiersLegacy`.
    for field in ["modifiers", "modifiersLegacy"] {
        let mut z = ifcs.clone();
        z[field] = json!("f381647d-1e21-4dd2-b63b-567f012deeda");
        refused(&z, &thrusters, &table, &format!("{field} is f381647d-1e21-4dd2-b63b-567f012deeda, not the zero reference"));
    }
    // A non-empty gimbalInteractionStateOverrides.
    let mut overrides = thrusters.clone();
    overrides[1]["gimbalInteractionStateOverrides"] = json!([{ "__type": "ThrusterGimbalState" }]);
    refused(&ifcs, &overrides, &table, "thruster 1: gimbalInteractionStateOverrides holds 1 elements");
    // A curve of 64 points (63 are admitted).
    let mut long = ifcs.clone();
    let point = |i: usize| json!({ "x": i as f32, "y": 0.0f32 });
    long["precisionAccelCurve"]["points"] = J::Array((0..63).map(point).collect());
    assert!(extract(&long, &thrusters, &table).is_ok());
    long["precisionAccelCurve"]["points"] = J::Array((0..64).map(point).collect());
    refused(&long, &thrusters, &table, "precisionAccelCurve: 64 points, more than 63");
    // An unresolved reference, and the zero reference where a record is required.
    let mut dangling = ifcs.clone();
    let guid = "01234567-89ab-cdef-0123-456789abcdef";
    dangling["afterburner"]["capacitorAssignmentInputOutputUsage"] = json!(guid);
    refused(&dangling, &thrusters, &table, &format!("afterburner.capacitorAssignmentInputOutputUsage {guid} does not resolve"));
    dangling["afterburner"]["capacitorAssignmentInputOutputUsage"] = json!("00000000-0000-0000-0000-000000000000");
    refused(&dangling, &thrusters, &table, "capacitorAssignmentInputOutputUsage is the zero reference");
}

/// A synthetic record schema built from the inventory's own rows, so the walk agrees; then one field added beside a
/// terminal row, one inside a container, one row's declared type changed and one row removed.
#[test]
fn the_walk_refuses_an_unclassified_leaf_in_a_synthetic_schema() {
    use crate::SchemaField;
    let t = flight_inventory::THRUSTER;
    let schema = |extra: Option<(&str, &str)>, changed: Option<&str>, removed: Option<&str>| {
        let mut by_layout = BTreeMap::<String, Vec<SchemaField>>::new();
        for e in t.entries.iter().filter(|e| removed != Some(e.path)) {
            let (parent, name) = e.path.rsplit_once('.').unwrap_or(("", e.path));
            let layout = if parent.is_empty() {
                t.root.to_owned()
            } else {
                t.entries.iter().find(|p| p.path == parent).unwrap().ty.to_owned()
            };
            let ty = if changed == Some(e.path) { "Double".to_owned() } else { e.source.to_owned() };
            let target = (e.class == Class::Container).then(|| e.ty.to_owned());
            let fields = by_layout.entry(layout).or_default();
            // The two gimbal axes share one layout.
            if !fields.iter().any(|f| f.name == name) {
                fields.push(SchemaField { name: name.to_owned(), ty, target });
            }
        }
        if let Some((layout, name)) = extra {
            by_layout.get_mut(layout).unwrap().push(SchemaField { name: name.into(), ty: "Single".into(), target: None });
        }
        by_layout
    };
    let run = |s: BTreeMap<String, Vec<SchemaField>>| {
        flight_inventory::compare_schema(&t, &mut |name| Ok(s.get(name).cloned().unwrap_or_default())).unwrap()
    };
    assert_eq!(run(schema(None, None, None)), Vec::<String>::new());
    assert_eq!(
        run(schema(Some(("SCItemThrusterParams", "thrusterBackwashMaxTemperature")), None, None)),
        ["SCItemThrusterParams: thrusterBackwashMaxTemperature (Single) has no inventory row"]
    );
    assert_eq!(
        run(schema(Some(("ThrusterGimbalAxis", "deadZone")), None, None)),
        [
            "SCItemThrusterParams: gimbal.pitchAxis.deadZone (Single) has no inventory row",
            "SCItemThrusterParams: gimbal.yawAxis.deadZone (Single) has no inventory row",
        ]
    );
    assert_eq!(
        run(schema(None, Some("thrusterStrengthSmoothing"), None)),
        ["SCItemThrusterParams: thrusterStrengthSmoothing is declared Double, the inventory says Single"]
    );
    assert_eq!(
        run(schema(None, None, Some("onlyActiveInVTOL"))),
        ["SCItemThrusterParams: the row onlyActiveInVTOL is not in the record schema"]
    );
}

/// The instance checks: a polymorphic member of another type fails, a null pointer passes, a Z row's constraint holds.
#[test]
fn instances_hold_the_layouts_and_constraints_their_rows_name() {
    let t = flight_inventory::THRUSTER;
    let (_, thrusters, _) = records(&fixture());
    let mut record = thrusters[0].clone();
    record["fuelBurnRatePer10KNewtonRN"]["__type"] = json!("SStandardResourceUnit");
    record["gimbal"]["__type"] = json!("ThrusterGimbal");
    for axis in ["pitchAxis", "yawAxis"] {
        record["gimbal"][axis]["__type"] = json!("ThrusterGimbalAxis");
        record["gimbal"][axis]["jointName"] = json!("nojoint");
        record["gimbal"][axis]["animation"] = json!("");
    }
    for (k, v) in [
        ("thrustCapacity", json!(1.0)),
        ("thrustCapacityNew", json!(0.0)),
        ("thrusterType", json!("Main")),
        ("thrusterAnimDriver", json!("Thrust")),
        ("nozzleAnimation", json!("")),
        ("automateBackwashSize", json!(false)),
        ("toggleThrusterBackwash", json!(false)),
        ("thrusterBackwashAfterburnerMultiplier", json!(1.0)),
        ("thrusterBackwashMaxDensity", json!(1.0)),
        ("thrusterBackwashMaxResistance", json!(1.0)),
        ("thrusterBackwashMaxSpeed", json!(1.0)),
        ("thrusterBackwashSize", json!({ "__type": "Vec3", "x": 1.0, "y": 1.0, "z": 1.0 })),
        ("signatureEmitterParams", J::Null),
    ] {
        record[k] = v;
    }
    // The null pointer's own rows are absent too: only its container row is checked on the instance.
    let problems: Vec<String> = flight_inventory::check_instance(&t, &record)
        .into_iter()
        .filter(|p| !p.contains("signatureEmitterParams."))
        .collect();
    assert_eq!(problems, Vec::<String>::new());
    let mut other = record.clone();
    other["fuelBurnRatePer10KNewtonRN"]["__type"] = json!("SPowerResourceUnit");
    assert!(flight_inventory::check_instance(&t, &other).contains(
        &"SCItemThrusterParams: fuelBurnRatePer10KNewtonRN holds a SPowerResourceUnit, not the SStandardResourceUnit its row expands".to_owned()
    ));
    let mut full = record;
    full["gimbalInteractionStateOverrides"] = json!([{}, {}]);
    assert!(flight_inventory::check_instance(&t, &full)
        .contains(&"SCItemThrusterParams: gimbalInteractionStateOverrides holds 2 elements, not none".to_owned()));
}

#[test]
fn the_root_parts_mass_is_the_number_its_text_begins_with() {
    let part = |attributes: Vec<(String, String)>| Element { tag: "Part".into(), attributes, ..Default::default() };
    let file = |text: &str| Element {
        tag: "Vehicle".into(),
        children: vec![Element {
            tag: "Parts".into(),
            children: vec![part(vec![("mass".into(), text.into())]), part(vec![("mass".into(), "7".into())])],
            ..Default::default()
        }],
        ..Default::default()
    };
    assert_eq!(root_mass(&file("48552.06")).unwrap(), 48552.06);
    assert_eq!(root_mass(&file(" 51501.51\u{202c}")).unwrap(), 51501.51);
    assert!(root_mass(&file("heavy")).is_err());
    assert!(root_mass(&Element { children: vec![Element { tag: "Parts".into(), children: vec![part(vec![])], ..Default::default() }], ..Default::default() }).is_err());
}
