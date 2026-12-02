//! WP-F8 §10 PR 1's writer fixtures for the vehicle parts, on a synthetic decomposed scene (no archive): a lift with its
//! gate, landing door, gateway closed on arrival and a call source; a free door with a proximity sensor beside the shaft;
//! and the writer's refusals of a carriage-owned sensor opening a free door (finding r22-5) and of a call source whose
//! verb reaches a door that is not one of its lift's gateways (finding r34-k3).
use super::*;
use serde_json::json;

fn glb(node: &str) -> Vec<u8> {
    let gltf = include_str!("../tests/fixtures/box.gltf.json").replace("\"name\":\"deck\"", &format!("\"name\":\"{node}\""));
    let mut json = gltf.as_bytes().to_vec();
    while json.len() % 4 != 0 {
        json.push(b' ');
    }
    let mut out = b"glTF".to_vec();
    for n in [2, 20 + json.len() as u32, json.len() as u32, 0x4e4f534a] {
        out.extend(n.to_le_bytes());
    }
    out.extend(json);
    out
}
fn placement(id: &str, cgf: &str, x: f64, door: bool) -> J {
    let mut p = json!({ "entity_id": id, "entity_name": id, "cgf_path": cgf, "mesh_asset": "box.glb",
        "transform": [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [x, 0, 0, 1]] });
    if door {
        p["door"] = json!({ "open_tag": "Open", "close_tag": "Close", "animation_speed": 1.0, "is_locked": false, "is_opened": false });
    }
    p
}
struct Fixture {
    scene: J,
    files: BTreeMap<String, Vec<u8>>,
}
/// Each door (`gate`, `land`, `hatch`, `free`) owns an `Open` and a `Close` clip keying the box's `deck` node, 30 frames
/// at 30 fps; the button entity's press requests stop 0 and tells `button_door` to open.
fn fixture(riders: &[&str], button_door: &str) -> Fixture {
    let mut animations = vec![];
    // The carriage's mesh has a node no clip keys, so no door clip binds it (shared bone names would make it a rig).
    let mut files = BTreeMap::from([("box.glb".to_owned(), glb("deck")), ("floor.glb".to_owned(), glb("floor"))]);
    for d in ["gate", "land", "hatch", "free"] {
        for tag in ["Open", "Close"] {
            let name = format!("{d}_{}", tag.to_lowercase());
            let fragments = json!([{ "fragment": "SCItemDoor", "frag_tags": [tag], "scopes": ["SCItemDoor"], "animations": [{ "name": name }], "option_weight": 1 }]);
            let side = json!({ "fps": 30, "frame_count": 30, "owner_entity": format!("{d}.cgf"), "fragments": fragments,
                "bones": { "0x1": { "source_node_name": "deck", "has_position": false, "has_rotation": true,
                    "rotation": [[1.0, 0.0, 0.0, 0.0], [0.7071, 0.0, 0.0, 0.7071]] } } });
            files.insert(format!("{name}.json"), side.to_string().into_bytes());
            animations.push(json!({ "name": name, "owner_entity": format!("{d}.cgf"), "sidecar": format!("{name}.json"), "fragments": fragments }));
        }
    }
    let mut carriage = placement("L", "carriage.cgf", 0., false);
    carriage["mesh_asset"] = J::from("floor.glb");
    let scene = json!({ "version": 2, "export_kind": "Decomposed",
        "root_entity": { "entity_name": "ship", "animations": animations },
        "children": [],
        "interiors": [{ "name": "deck0", "parent_entity_name": "ship", "container_transform": null,
            "placements": [carriage, placement("G", "gate.cgf", 0.5, true), placement("D1", "land.cgf", 3., true),
                placement("H", "hatch.cgf", 6., true), placement("F", "free.cgf", 9., true)],
            "entities": [{ "entity_id": "B", "entity_name": "button", "interaction_links": [
                { "source_slot": "Press", "target_entity_id": "L", "target_slot": "From Elevator call 0" },
                { "source_slot": "Press", "target_entity_id": button_door, "target_slot": "Open" }] },
                { "entity_id": "L", "interaction_links": [{ "source_slot": "Arrived at 1", "target_entity_id": "H", "target_slot": "Close" }] }],
            "lifts": [{ "entity_id": "L", "entity_name": "lift", "rest_node_id": "N1", "riders": riders,
                "params": { "max_speed": 3.5, "easing_distance": 5.099999904632568, "open_wait_time": 4.0, "queue_wait_time": 5.0, "idling_period": 120.0 },
                "stops": [{ "node_entity_id": "N0", "position": [0.0, 0.0, -5.0], "landing_door_ids": [] },
                          { "node_entity_id": "N1", "position": [0.0, 0.0, 0.0], "landing_door_ids": ["D1"] }] }],
            "proximity_sensors": [{ "entity_id": "S", "entity_class": "sensor", "exit_delay": 0.5, "links": ["F"],
                "transform": [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [9.0, 0, 0, 1]],
                "volume": { "kind": "box", "extent": [1.0, 1.0, 1.0], "offset": [0.0, 0.0, 0.0] } }] }] });
    Fixture { scene, files }
}
fn parts(f: &Fixture) -> Result<(Vec<Lift>, Vec<Sensor>, Vec<String>)> {
    let (pack, model) = crate::sim_pack::model_from_files(&f.scene, |p| f.files.get(p).map(Vec::as_slice).with_context(|| format!("missing {p}")), true)?;
    let mut report = vec![];
    let mut p = Parts::new(&model, &f.scene, &pack, true, &mut report)?;
    p.lifts()?;
    p.sensors()?;
    Ok((p.lifts, p.sensors, report))
}

#[test]
fn a_lift_with_its_doors_and_call_source_and_a_free_doors_sensor() {
    let (lifts, sensors, report) = parts(&fixture(&["G"], "H")).unwrap();
    let l = &lifts[0];
    assert_eq!((l.max_speed_um_s, l.easing_distance_um, l.open_wait_ticks, l.queue_wait_ticks, l.idling_ticks), (3_500_000, 5_100_000, 240, 300, 7_200));
    assert_eq!((l.stops.len(), l.rest, l.gates.len(), l.stops[1].landing_doors.len()), (2, 1, 1, 1), "{report:#?}");
    assert_eq!(l.gateways.len(), 1, "{report:#?}");
    assert_eq!(l.gateways[0].arrived, 0b10, "closed on arrival at 1");
    assert_eq!(l.sources.len(), 1);
    assert_eq!((l.sources[0].entity.as_str(), l.sources[0].interaction.as_str(), l.sources[0].stop), ("B", "Press", 0));
    assert_eq!(l.sources[0].verbs, vec![DoorVerb { aperture: l.gateways[0].aperture, verb: 1 }]);
    // The stops: container-local CryEngine metres into the pack's (y, x, z) millimetres.
    assert_eq!(l.stops[0].position_mm, [0, 0, -5_000]);
    // The sensor beside the shaft opens the free door; its box the enclosing AABB of its trigger (offset ± extent).
    assert_eq!(sensors.len(), 1);
    assert_eq!((sensors[0].lo_mm, sensors[0].hi_mm, sensors[0].exit_delay_ticks), ([-1_000, 8_000, -1_000], [1_000, 10_000, 1_000], 30), "{report:#?}");
}

#[test]
fn a_carriage_owned_sensor_opening_a_free_door_is_refused_by_name() {
    let e = parts(&fixture(&["G", "S"], "H")).unwrap_err().to_string();
    assert!(e.contains("sensor S") && e.contains("rides lift L") && e.contains("finding r22-5"), "{e}");
}

#[test]
fn a_call_source_verb_to_a_door_that_is_no_gateway_is_refused() {
    // The press also opens the landing door D1 (a landing door, not a gateway).
    let e = parts(&fixture(&["G"], "D1")).unwrap_err().to_string();
    assert!(e.contains("not one of the lift's gateways"), "{e}");
}
