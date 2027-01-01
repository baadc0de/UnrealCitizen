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
/// The sidecar bucket of a receiving node (`0x%X` of its name's CRC32, `FSCClipSampling::BoneHash`), written here
/// independently of the writer's.
fn bucket(name: &str) -> String {
    let mut crc = !0u32;
    for b in name.bytes() {
        crc ^= u32::from(b);
        for _ in 0..8 {
            crc = (crc >> 1) ^ if crc & 1 == 1 { 0xedb8_8320 } else { 0 };
        }
    }
    format!("0x{:X}", !crc)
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
                "bones": { bucket("deck"): { "source_node_name": "deck", "has_position": false, "has_rotation": true,
                    "rotation": [[1.0, 0.0, 0.0, 0.0], [0.8, 0.0, 0.0, 0.6]] } } });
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
fn an_inert_authored_gate_or_landing_door_is_not_a_lift_binding() {
    let mut f = fixture(&["G"], "H");
    // Their rigs play an unrelated fragment, with no playable door interaction.
    for index in [1, 2] {
        f.scene["interiors"][0]["placements"][index]["mesh_asset"] = "floor.glb".into();
    }
    let mut incidental = Mini::new();
    incidental.clip("trim_idle", "trim.cgf", "Decoration", "Idle", 30, "floor");
    f.files.extend(incidental.files);
    f.scene["root_entity"]["animations"].as_array_mut().unwrap().extend(incidental.animations);

    let (lifts, _, report) = parts(&f).unwrap();
    let lift = &lifts[0];
    assert!(lift.gates.is_empty(), "{report:#?}");
    assert!(lift.stops[1].landing_doors.is_empty(), "{report:#?}");
    assert_eq!(lift.carriage.len(), 2, "carriage and inert gate collision still ride together");
    assert_eq!(lift.sources[0].verbs, vec![DoorVerb { aperture: lift.gateways[0].aperture, verb: 1 }]);
}

#[test]
fn a_meshless_shaft_door_routes_lift_calls_and_arrivals_to_the_hull_door() {
    let mut f = fixture(&["G"], "H");
    f.scene["interiors"][0]["entities"][0]["interaction_links"][1]["target_slot"] = "OpenTrigger".into();
    f.scene["interiors"][0]["entities"][1]["interaction_links"][0]["target_slot"] = "CloseTrigger".into();
    let mut hatch = f.scene["interiors"][0]["placements"].as_array_mut().unwrap().remove(3);
    hatch["parent_entity_name"] = "ship".into();
    hatch["port_path"] = json!(["shaft_port"]);
    f.scene["children"].as_array_mut().unwrap().push(hatch);
    f.scene["interiors"][0]["entities"].as_array_mut().unwrap().push(json!({
        "entity_id": "H", "kind": "door", "item_port_links": [
            { "source_slot": "OpenTrigger", "target_port": "SHAFT_PORT", "target_slot": "OpenTrigger" },
            { "source_slot": "CloseTrigger", "target_port": "SHAFT_PORT", "target_slot": "CloseTrigger" }
        ]
    }));
    let (pack, model) = crate::sim_pack::model_from_files(&f.scene, |p| Ok(&f.files[p]), true).unwrap();
    let mut report = vec![];
    let mut parts = Parts::new(&model, &f.scene, &pack, true, &mut report).unwrap();
    parts.lifts().unwrap();

    let lift = &parts.lifts[0];
    assert_eq!(lift.gateways.len(), 1);
    let gateway = &lift.gateways[0];
    assert_eq!(pack.apertures[gateway.aperture as usize].id, "child/0:H");
    assert_eq!(gateway.arrived, 0b10);
    assert_eq!(lift.sources[0].verbs, vec![DoorVerb { aperture: gateway.aperture, verb: 1 }]);
}

#[test]
fn a_carriage_owned_sensor_opening_a_free_door_is_refused_by_name() {
    let e = parts(&fixture(&["G", "S"], "H")).unwrap_err().to_string();
    assert!(e.contains("sensor S") && e.contains("rides lift L") && e.contains("finding r22-5"), "{e}");
}

#[test]
fn a_lift_press_can_request_the_same_stop_through_two_endpoints() {
    let mut f = fixture(&["G"], "H");
    let links = f.scene.pointer_mut("/interiors/0/entities/0/interaction_links").unwrap().as_array_mut().unwrap();
    links.push(json!({ "source_slot": "Press", "target_entity_id": "N0", "target_slot": "AscentRequest" }));

    let (lifts, _, _) = parts(&f).unwrap();
    assert_eq!(lifts[0].sources.len(), 1);
    assert_eq!(lifts[0].sources[0].stop, 0);
    assert_eq!(lifts[0].sources[0].verbs, vec![DoorVerb { aperture: lifts[0].gateways[0].aperture, verb: 1 }]);

    f.scene["interiors"][0]["entities"][0]["interaction_links"][2]["target_entity_id"] = "N1".into();
    let err = format!("{:#}", parts(&f).unwrap_err());
    assert!(err.contains("requests stops") && err.contains("a call source requests one"), "{err}");
}

#[test]
fn a_call_source_verb_to_a_door_that_is_no_gateway_is_refused() {
    // The press also opens the landing door D1 (a landing door, not a gateway).
    let e = parts(&fixture(&["G"], "D1")).unwrap_err().to_string();
    assert!(e.contains("not one of the lift's gateways"), "{e}");
}

// ---- Review round 3 (Astra) ----

/// A GLB of the given glTF nodes (roots: the nodes no other lists as a child).
fn gltf(nodes: J) -> Vec<u8> {
    let n = nodes.as_array().unwrap().len();
    let children: BTreeSet<u64> = nodes.as_array().unwrap().iter().flat_map(|x| arr(&x["children"]).iter().filter_map(J::as_u64)).collect();
    let roots: Vec<u64> = (0..n as u64).filter(|i| !children.contains(i)).collect();
    let doc = json!({ "asset": { "version": "2.0" }, "scene": 0, "scenes": [{ "nodes": roots }], "nodes": nodes });
    let mut json = doc.to_string().into_bytes();
    while !json.len().is_multiple_of(4) {
        json.push(b' ');
    }
    let mut out = b"glTF".to_vec();
    for n in [2, 20 + json.len() as u32, json.len() as u32, 0x4e4f534a] {
        out.extend(n.to_le_bytes());
    }
    out.extend(json);
    out
}
fn boxed() -> J {
    json!({ "sc_physics": [{ "part": 0, "kind": "box", "center": [0, 0, 0], "half_size": [1, 0.25, 1], "axes": [[1, 0, 0], [0, 1, 0], [0, 0, 1]] }] })
}
/// A scene with one container, children and placements; `box.glb` (node `deck`, 2 m off its origin) included.
struct Mini {
    animations: Vec<J>,
    files: BTreeMap<String, Vec<u8>>,
    placements: Vec<J>,
    children: Vec<J>,
}
impl Mini {
    fn new() -> Self {
        Mini { animations: vec![], files: BTreeMap::from([("box.glb".to_owned(), glb("deck"))]), placements: vec![], children: vec![] }
    }
    /// A clip of `frames` frames at 30 fps, one fragment entry (scope: the fragment), turning `node` from rest to `end`.
    fn clip(&mut self, name: &str, owner: &str, fragment: &str, tag: &str, frames: u32, node: &str) {
        let fragments = json!([{ "fragment": fragment, "frag_tags": [tag], "scopes": [fragment], "guid": name, "animations": [{ "name": name }], "option_weight": 1 }]);
        let side = json!({ "fps": 30, "frame_count": frames, "owner_entity": owner, "fragments": fragments,
            "bones": { bucket(node): { "source_node_name": node, "has_position": false, "has_rotation": true, "rotation": [[1.0, 0.0, 0.0, 0.0], [0.8, 0.0, 0.0, 0.6]] } } });
        self.files.insert(format!("{name}.json"), side.to_string().into_bytes());
        self.animations.push(json!({ "name": name, "owner_entity": owner, "sidecar": format!("{name}.json"), "fragments": fragments }));
    }
    /// An `Open` and a `Close` clip of `fragment` owned by `owner`, turning `node`.
    fn door_clips(&mut self, owner: &str, fragment: &str, node: &str) {
        self.clip(&format!("{owner}_{fragment}_open"), owner, fragment, "Open", 30, node);
        self.clip(&format!("{owner}_{fragment}_close"), owner, fragment, "Close", 30, node);
    }
    fn scene(&self) -> J {
        json!({ "version": 2, "export_kind": "Decomposed",
            "root_entity": { "entity_name": "ship", "animations": self.animations },
            "children": self.children,
            "interiors": [{ "name": "deck0", "parent_entity_name": "ship", "container_transform": null, "placements": self.placements }] })
    }
    /// The writer's parts after `f`, with its report.
    fn parts<T>(&self, f: impl FnOnce(&mut Parts) -> Result<T>) -> Result<(T, Vec<String>)> {
        let scene = self.scene();
        let (pack, model) = crate::sim_pack::model_from_files(&scene, |p| self.files.get(p).map(Vec::as_slice).with_context(|| format!("missing {p}")), true)?;
        let mut report = vec![];
        let mut p = Parts::new(&model, &scene, &pack, true, &mut report)?;
        let t = f(&mut p)?;
        drop(p);
        Ok((t, report))
    }
}
fn door_record() -> J {
    json!({ "open_tag": "Open", "close_tag": "Close", "animation_speed": 1.0, "is_locked": false, "is_opened": false })
}

#[test]
fn a_multi_rig_doors_origin_is_its_least_rigs() {
    // Astra finding 4: the root door F qualifies on rigs A and B, both at the origin, whose leaves sit 2 m off it; the
    // runtime's shaft test reads each rig's location (r23-4), so the row stores the rigs' origin, not the centre of the
    // closed collision.
    let mut m = Mini::new();
    m.door_clips("ship", "F", "deck");
    m.placements.push(placement("A", "a.cgf", 0., false));
    m.placements.push(placement("B", "b.cgf", 0., false));
    let ((origin, centre), report) = m
        .parts(|p| {
            let a = p.pack.apertures.iter().position(|a| a.id == "ship/F").unwrap();
            let (lo, hi) = p.closed_aabb(a as u32).unwrap();
            Ok((p.apertures[a].origin_mm, std::array::from_fn::<i32, 3, _>(|k| (lo[k] + hi[k]) / 2)))
        })
        .unwrap();
    assert_ne!(centre, [0; 3], "{report:#?}");
    assert_eq!(origin, [0; 3], "{report:#?}");
}

#[test]
fn a_sensor_opens_a_door_without_a_record() {
    // Astra finding 5: the runtime binds a sensor to any linked rig and finds its door interaction (`DoorForRig`); the
    // free door F is a door by its own Open/Close clips without `SCItemDoorParams`.
    let mut f = fixture(&["G"], "H");
    f.scene["interiors"][0]["placements"][4].as_object_mut().unwrap().remove("door");
    let (_, sensors, report) = parts(&f).unwrap();
    assert_eq!(sensors.len(), 1, "{report:#?}");
    assert_eq!(sensors[0].apertures.len(), 1);
}

#[test]
fn an_equivalent_reversible_door_fragment_uses_the_same_aperture() {
    for frames in [30, 31] {
        let mut m = Mini::new();
        m.clip("item_open", "rack", "Item", "Open", 30, "deck");
        m.clip("hull_open", "ship", "Panel", "Open", frames, "deck");
        m.clip("hull_close", "ship", "Panel", "Close", 30, "deck");
        m.children.push(json!({ "entity_name": "rack", "parent_entity_name": "ship", "port_path": ["rack"], "mesh_asset": "box.glb",
            "door": { "transition_tag": "Open", "animation_speed": 1.0, "is_opened": false, "is_locked": false } }));
        let built = m.parts(|p| {
            let item = p.model.interactions.iter().find(|i| i.fragment == "Item").unwrap();
            let panel = p.model.interactions.iter().find(|i| i.fragment == "Panel").unwrap();
            assert!(p.model.door_unit(item).is_some());
            assert_eq!(p.model.door_unit(item), p.model.door_unit(panel));
            Ok(())
        });
        if frames == 30 {
            built.unwrap();
        } else {
            assert!(format!("{:#}", built.unwrap_err()).contains("has no aperture row"));
        }
    }
}

/// A source door `src` whose item-port links name `targets`, a door `hatch` at the nested port `bay/hatch`, and (with
/// `rack`) a rig at port `rack` that two root doors qualify on.
fn links_scene(targets: &[(&str, &str, &str)], rack: bool) -> Mini {
    let mut m = Mini::new();
    m.door_clips("hatch.cgf", "SCItemDoor", "deck");
    m.door_clips("src.cgf", "SCItemDoor", "deck");
    let links: Vec<J> = targets.iter().map(|(s, port, t)| json!({ "source_slot": s, "target_port": port, "target_slot": t })).collect();
    m.children.push(json!({ "entity_name": "bay", "parent_entity_name": "ship", "port_path": ["bay"] }));
    m.children.push(json!({ "entity_name": "hatch", "parent_entity_name": "ship", "port_path": ["bay", "hatch"], "cgf_path": "hatch.cgf", "mesh_asset": "box.glb", "door": door_record() }));
    m.children.push(json!({ "entity_name": "src", "parent_entity_name": "ship", "port_path": ["src"], "cgf_path": "src.cgf", "mesh_asset": "box.glb", "door": door_record(), "item_port_links": links }));
    if rack {
        m.door_clips("ship", "F1", "leaf_a");
        m.door_clips("ship", "F2", "leaf_b");
        m.files.insert("rack.glb".into(), gltf(json!([{ "name": "leaf_a", "extras": boxed() }, { "name": "leaf_b", "translation": [3, 0, 0], "extras": boxed() }])));
        m.children.push(json!({ "entity_name": "rack", "parent_entity_name": "ship", "port_path": ["rack"], "cgf_path": "rack.cgf", "mesh_asset": "rack.glb" }));
    }
    m
}

#[test]
fn item_port_links_resolve_nested_ports_and_drop_what_the_runtime_skips() {
    // Astra finding 6: the runtime keys a child by its slash-joined port path (`SCCargoRecords::PortKey`) and looks the
    // link's target port up as written: `bay/hatch` reaches the hatch. With §10's fixtures: a toggle source is skipped,
    // a port with no item dropped.
    let m = links_scene(&[("Open", "bay/hatch", "Open"), ("Toggle", "bay/hatch", "Open"), ("Open", "nowhere", "Close")], false);
    let (links, report) = m.parts(|p| p.links().map(|_| p.links.clone())).unwrap();
    assert_eq!(links.len(), 1, "{report:#?}");
    assert_eq!((links[0].on, links[0].verb), (1, 1));
    assert!(report.iter().any(|l| l.contains("dropped (a toggle")), "{report:#?}");
    assert!(report.iter().any(|l| l.contains("nowhere") && l.contains("dropped (no item on that port)")), "{report:#?}");
    // A target rig two door apertures qualify on: refused by name (finding r33-5).
    let m = links_scene(&[("Open", "rack", "Open")], true);
    let e = format!("{:#}", m.parts(|p| p.links()).unwrap_err());
    assert!(e.contains("qualifies for door apertures"), "{e}");
}

/// §10's synthetic seat: a seat rig (`seat.glb`: `base` with collision, the attachment helper `att` 0.4 mm along x) whose
/// own SeatState clip plays Retract in 30 frames and whose Deploy only the vehicle's clip plays (45 frames); the
/// player's Enter 1 s, Select 0.25 s, Deselect 0.5 s and Exit 0.75 s, each without root motion; `states` the seat's
/// actions.
fn seat_scene(states: &[&str], vehicle_deploy: bool) -> (Mini, PlayerClips) {
    let mut m = Mini::new();
    m.files.insert("seat.glb".into(), gltf(json!([{ "name": "base", "extras": boxed() }, { "name": "att", "translation": [0.0004, 0, 0] }])));
    let mut fragments = vec![];
    for s in states {
        let query: Vec<&str> = if matches!(*s, "Enter" | "Exit") { vec!["a", "b"] } else { vec![] };
        fragments.push(json!({ "state": s, "query_frag_tags": query, "layers": [{ "layer": 0, "animation": s.to_lowercase(), "speed": 1.0 }] }));
    }
    m.children.push(json!({ "entity_name": "seat", "parent_entity_name": "ship", "port_path": ["seat"], "mesh_asset": "seat.glb",
        "seat": { "can_drive": true, "attachment": { "bone": "att" }, "user_fragments": fragments } }));
    // The access: a mesh whose `deck` node is the helper of a positive-radius point offering `Enter`, as
    // `FSCSeatRuntime::Setup` registers a route only from such a point (`SCSeatRuntime.cpp:157`), and the seat a driver
    // (`can_drive`: a known role, `:133`; confirmation round, Astra finding 5).
    m.children.push(json!({ "entity_name": "access", "parent_entity_name": "ship", "port_path": ["access"], "mesh_asset": "box.glb",
        "interaction_points": [{ "helper_name": "deck", "radius": 0.5,
            "helper_transform": [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]], "interactions": [{ "name": "Enter" }] }],
        "seat_access": { "entrances": [{ "name": "front", "seat_port_path": ["seat"], "conditions": {},
            "enter": { "fragment_tags": "", "interaction": "Enter" }, "exit": { "fragment_tags": "", "interaction": "Exit" } }] } }));
    m.clip("seat_retract", "seat", "SeatState", "Retract", 30, "base");
    if vehicle_deploy {
        m.clip("ship_deploy", "ship", "SeatState", "Deploy", 45, "base");
    }
    let still = (V::ZERO, Q::IDENTITY);
    let clip = |d: f32| PlayerClip { duration: d, start: still, end: still };
    let player = PlayerClips {
        clips: BTreeMap::from([("enter".into(), clip(1.)), ("select".into(), clip(0.25)), ("deselect".into(), clip(0.5)), ("exit".into(), clip(0.75))]),
        missing: BTreeMap::new(),
    };
    (m, player)
}
const SEVEN: [&str; 7] = ["Enter", "Retract", "Select", "Idle", "Deselect", "Deploy", "Exit"];

#[test]
fn a_template_free_seat_uses_the_hosts_attachment_and_plays_its_rig() {
    let (mut m, player) = seat_scene(&["Enter", "Idle", "Exit"], true);
    let seat = &mut m.children[0]["seat"];
    seat["animation_based_transition"] = json!(true);
    seat["attachment"]["type"] = json!("Host");
    for action in [0, 2] {
        seat["user_fragments"][action]["query_frag_tags"] = json!(["path", "state"]);
    }
    let entrance = &mut m.children[1]["seat_access"]["entrances"][0];
    entrance["seat_port_path"] = json!(["module", "seat"]);
    for step in ["enter", "exit"] {
        entrance[step]["fragment_tags"] = json!("path");
        entrance[step]["attachment"] = json!({ "type": "Host", "bone": "ATT" });
    }
    m.children[0]["port_path"] = json!(["module", "seat"]);
    m.files.insert("host.glb".into(), gltf(json!([{ "name": "att", "translation": [0.002, 0, 0] }])));
    m.children.insert(0, json!({ "entity_name": "module", "port_path": ["module"], "mesh_asset": "host.glb" }));

    let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.clone())).unwrap();
    assert_eq!(seats.len(), 1, "{report:?}");
    let seat = &seats[0];
    assert_eq!((seat.retract_ticks, seat.select_ticks, seat.deselect_ticks, seat.deploy_ticks), (60, 1, 1, 90));
    assert!(seat.exit_position_um.iter().any(|v| v.abs() == 2000), "{:?}", seat.exit_position_um);

    m.children[2]["seat_access"]["entrances"][0]["exit"]["attachment"]["type"] = json!("Seat");
    assert_eq!(m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap().0, 0);
    m.children[2]["seat_access"]["entrances"][0]["exit"]["attachment"]["type"] = json!("Host");
    m.children[0]["mesh_asset"] = json!("box.glb");
    assert_eq!(m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap().0, 0);
}

#[test]
fn the_synthetic_seat() {
    // §10: Deselect 30, Deploy 90, Exit 45 ticks. Astra finding 9: the seat rig owns a SeatState clip, so it animates
    // (`HasSeatAnimation`), and its Deploy plays the only clip that binds it, the vehicle's (`PlayFragmentAt`'s own-clip
    // preference falls back): 90 ticks. Astra finding 7: the attachment is 0.4 mm off the seat's origin and the exit
    // clip has no root motion: the exit end keeps the 400 µm.
    let (m, player) = seat_scene(&SEVEN, true);
    let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.clone())).unwrap();
    let s = &seats[0];
    assert_eq!((s.enter_ticks, s.retract_ticks, s.select_ticks, s.deselect_ticks, s.deploy_ticks, s.exit_ticks), (60, 60, 15, 30, 90, 45), "{report:#?}");
    assert!(s.exit_position_um.iter().any(|v| v.abs() == 400), "{:?}", s.exit_position_um);
    // Astra finding 8: The runtime drops a route without Idle, Retract or Deploy.
    for missing in ["Idle", "Retract", "Deploy"] {
        let states: Vec<&str> = SEVEN.iter().copied().filter(|s| *s != missing).collect();
        let (m, player) = seat_scene(&states, true);
        let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
        assert_eq!(seats, 0);
        assert!(report.iter().any(|line| line.contains(&format!("no {missing} action"))), "{report:?}");
    }
}

#[test]
fn an_animated_seat_without_a_rig_option_is_omitted() {
    for (authored, missing) in [("Retract", "Deploy"), ("Deploy", "Retract")] {
        let (mut m, player) = seat_scene(&SEVEN, false);
        m.animations.clear();
        m.clip("seat_state", "seat", "SeatState", authored, 30, "base");
        m.clip("other_state", "x.cgf", "SeatState", missing, 45, "base"); // another item's: never the seat's

        let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
        assert_eq!(seats, 0);
        assert!(report.iter().any(|line| line.contains(&format!("no SeatState option plays {missing}"))), "{report:?}");
    }
}

#[test]
fn omitting_a_seat_preserves_other_poses_and_renumbers_seat_rows() {
    let (mut m, player) = seat_scene(&SEVEN, true);
    let mut second = m.children[0].clone();
    second["entity_name"] = "second".into();
    second["port_path"] = json!(["second"]);
    m.children.push(second);

    let mut entrance = m.children[1]["seat_access"]["entrances"][0].clone();
    entrance["seat_port_path"] = json!(["second"]);
    m.children[1]["seat_access"]["entrances"].as_array_mut().unwrap().push(entrance);
    m.children[0]["seat"]["user_fragments"].as_array_mut().unwrap().retain(|f| f["state"] != "Idle");

    let scene = m.scene();
    let (mut pack, model) = crate::sim_pack::model_from_files(&scene, |p| Ok(&m.files[p]), true).unwrap();
    let mut report = vec![];
    let mut parts = Parts::new(&model, &scene, &pack, true, &mut report).unwrap();
    let omitted = parts.seats(&player).unwrap();
    assert_eq!(omitted, ["seat child/0:seat/att: omitted (no Idle action with a positive speed)"]);
    let mut rows = parts.seats;
    assert_eq!(rows.len(), 1);
    let before = rows[0].pose as usize;
    assert_eq!(pack.poses[before].id, "child/2:second/att");
    assert_eq!(pack.poses[before - 1].id, "child/0:seat/att");
    let mut kept = pack.poses.clone();
    kept.remove(before - 1);
    retain_usable_seat_poses(&mut pack, &mut rows);
    assert_eq!(pack.poses, kept);
    assert_eq!(rows[0].pose as usize, before - 1);
}

#[test]
fn a_seat_action_that_plays_nothing_takes_one_tick() {
    // The Gladius's Select is an authored fragment with an empty layer. The runtime goes on with the next tick; so does
    // the pack.
    let edit = |state: &str, layers: J| {
        let (mut m, player) = seat_scene(&SEVEN, true);
        for f in m.children[0]["seat"]["user_fragments"].as_array_mut().unwrap() {
            if f["state"] == state {
                f["layers"] = layers.clone();
            }
        }
        m.parts(|p| p.seats(&player).map(|_| p.seats.first().cloned()))
    };
    for nothing in [json!([]), json!([{ "layer": 0, "animation": "", "speed": 1.0 }]), json!([{ "layer": 1, "animation": "exit", "speed": 1.0 }])] {
        let s = edit("Select", nothing.clone()).unwrap().0.unwrap();
        assert_eq!((s.enter_ticks, s.retract_ticks, s.select_ticks, s.deselect_ticks, s.deploy_ticks, s.exit_ticks), (60, 60, 1, 30, 90, 45), "{nothing}");
        assert_eq!(edit("Deselect", nothing.clone()).unwrap().0.unwrap().deselect_ticks, 1, "{nothing}");
        // The others carry the body or hold its pose.
        for state in ["Enter", "Retract", "Idle", "Deploy", "Exit"] {
            let (seat, report) = edit(state, nothing.clone()).unwrap();
            assert!(seat.is_none());
            assert!(report.iter().any(|line| line.contains(&format!("no {state} action"))), "{nothing}: {report:?}");
        }
    }
    // A clip that does not run is not an action that plays nothing, and no fragment at all is no action.
    let (seat, report) = edit("Select", json!([{ "layer": 0, "animation": "select", "speed": 0.0 }])).unwrap();
    assert!(seat.is_none());
    assert!(report.iter().any(|line| line.contains("no Select action")), "{report:?}");
    let states: Vec<&str> = SEVEN.iter().copied().filter(|s| *s != "Select").collect();
    let (m, player) = seat_scene(&states, true);
    let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
    assert_eq!(seats, 0);
    assert!(report.iter().any(|line| line.contains("no Select action")), "{report:?}");
}

#[test]
fn skip_both_keeps_the_body_route_without_rig_actions_or_clips() {
    let (mut m, player) = seat_scene(&["Enter", "Select", "Idle", "Deselect", "Exit"], false);
    let entrance = &mut m.children[1]["seat_access"]["entrances"][0];
    entrance["enter"]["skip_state"] = "SkipBoth".into();
    entrance["exit"]["skip_state"] = "skipboth".into();
    let (rows, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.clone())).unwrap();
    let s = &rows[0];
    assert_eq!((s.enter_ticks, s.retract_ticks, s.select_ticks, s.deselect_ticks, s.deploy_ticks, s.exit_ticks), (60, 0, 15, 30, 0, 45), "{report:#?}");
}

#[test]
fn the_two_transitions_skip_their_rig_phases_independently() {
    let states = ["Enter", "Select", "Idle", "Deselect", "Exit"];
    for (enter, exit, expected) in [("SkipBoth", "SkipDeploy", (60, 0)), ("SkipRetract", "SkipBoth", (0, 90))] {
        let (mut m, player) = seat_scene(&states, true);
        let entrance = &mut m.children[1]["seat_access"]["entrances"][0];
        entrance["enter"]["skip_state"] = enter.into();
        entrance["exit"]["skip_state"] = exit.into();
        let (rows, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.clone())).unwrap();
        assert_eq!(rows.len(), 1, "{report:#?}");
        assert_eq!((rows[0].retract_ticks, rows[0].deploy_ticks), expected, "{enter}/{exit}");
    }
}

#[test]
fn a_turret_station_can_supply_a_crew_seat() {
    let (mut m, player) = seat_scene(&SEVEN, true);
    m.children[0]["seat"].as_object_mut().unwrap().remove("can_drive");
    for kind in ["TurretBase", "UtilityTurret", "Unknown"] {
        m.children[0]["item_type"] = kind.into();
        let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
        assert_eq!(seats, usize::from(kind != "Unknown"), "{kind}: {report:?}");
    }
}

#[test]
fn an_unplayable_entrance_does_not_hide_the_next_route() {
    let (mut m, player) = seat_scene(&SEVEN, true);
    let access = &mut m.children[1]["seat_access"];
    let mut broken = access["entrances"][0].clone();
    broken["enter"]["fragment_tags"] = "other_side".into();
    access["entrances"].as_array_mut().unwrap().insert(0, broken);
    let (rows, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
    assert_eq!(rows, 1, "{report:#?}");
    assert!(report.iter().any(|line| line.contains("entrance front enter")), "{report:#?}");
}

#[test]
fn a_look_only_idle_needs_a_playable_select_to_hold() {
    let (mut m, player) = seat_scene(&SEVEN, true);
    let fragments = m.children[0]["seat"]["user_fragments"].as_array_mut().unwrap();
    fragments.iter_mut().find(|f| f["state"] == "Idle").unwrap()["look_layer"] = true.into();
    let (rows, _) = m.parts(|p| p.seats(&player).map(|_| p.seats.clone())).unwrap();
    assert_eq!(rows[0].select_ticks, 15);

    let fragments = m.children[0]["seat"]["user_fragments"].as_array_mut().unwrap();
    fragments.iter_mut().find(|f| f["state"] == "Select").unwrap()["layers"] = json!([]);
    let (rows, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
    assert_eq!(rows, 0);
    assert!(report.iter().any(|line| line.contains("Idle")), "{report:?}");
}

#[test]
fn an_opening_dependency_keeps_the_gateway_route() {
    for dependency in ["Never", "Enter", "Exit", "Always", "Unknown"] {
        let (mut m, player) = seat_scene(&SEVEN, true);
        m.clip("canopy_open", "ship", "Canopy", "Open", 15, "deck");
        m.clip("canopy_close", "ship", "Canopy", "Close", 30, "deck");
        let access = &mut m.children[1]["seat_access"];
        access["gateways"] = json!([{ "name": "Canopy", "open": { "fragment_tags": "Open" },
            "close": { "fragment_tags": "Close" } }]);
        access["entrances"][0]["linked_gateways"] = json!([{ "gateway": "canopy",
            "open": { "dependency": dependency, "enter_delay": 0.25 }, "close": { "dependency": "Never" } }]);
        let (rows, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
        assert_eq!(rows, usize::from(dependency != "Unknown"), "{dependency}: {report:?}");
    }
    let (mut m, player) = seat_scene(&SEVEN, true);
    let access = &mut m.children[1]["seat_access"];
    access["gateways"] = json!([{ "name": "Canopy", "open": { "fragment_tags": "Open" },
        "close": { "fragment_tags": "Close" } }]);
    access["entrances"][0]["linked_gateways"] = json!([{ "gateway": "Canopy",
        "open": { "dependency": "Never" }, "close": { "dependency": "Never" } }]);
    let (rows, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
    assert_eq!(rows, 0, "a definition without a door cannot open: {report:?}");
}

// ---- Review round 4 (Astra) ----

#[test]
fn a_seat_route_needs_an_entrance_and_actions_the_runtime_keeps() {
    // Astra finding 7: `FSCSeatRuntime::Setup` (`SCSeatRuntime.cpp:63`) skips an entrance without an exit interaction (or
    // an enter one, an unsupported gateway sequence, a skip state it cannot play, an attachment other than the seat's), and
    // `RouteActions` a seat whose Enter, Retract, Idle, Deploy or Exit plays nothing. The positive fixture is a usable
    // route; each incomplete route is omitted and reported by name.
    let (m, player) = seat_scene(&SEVEN, true);
    assert_eq!(m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap().0, 1);
    // The data writes no skip state as `None`, the `FName` none (the Golem's pilot entrance): still a route.
    let (mut m, player) = seat_scene(&SEVEN, true);
    for k in ["enter", "exit"] {
        m.children[1]["seat_access"]["entrances"][0][k]["skip_state"] = "None".into();
    }
    assert_eq!(m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap().0, 1);
    type Edit = fn(&mut Mini);
    let edits: [(Edit, &str); 5] = [
        (|m| drop(m.children[1]["seat_access"]["entrances"][0]["exit"].as_object_mut().unwrap().remove("interaction")), "no seat access entrance"),
        (|m| m.children[1]["seat_access"]["entrances"][0]["enter"]["interaction"] = "".into(), "no seat access entrance"),
        (|m| m.children[1]["seat_access"]["entrances"][0]["exit"]["skip_state"] = "Unknown".into(), "no seat access entrance"),
        (|m| m.children[1]["seat_access"]["entrances"][0]["enter"]["attachment"] = json!({ "bone": "elsewhere" }), "no seat access entrance"),
        (
            |m| {
                for f in m.children[0]["seat"]["user_fragments"].as_array_mut().unwrap() {
                    if f["state"] == "Idle" {
                        f["layers"][0]["animation"] = "".into();
                    }
                }
            },
            "no Idle action",
        ),
    ];
    for (edit, want) in edits {
        let (mut m, player) = seat_scene(&SEVEN, true);
        edit(&mut m);
        let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
        assert_eq!(seats, 0);
        assert!(report.iter().any(|line| line.contains(want)), "{want}: {report:?}");
    }
    // An unsupported gateway sequence: a linked gateway the access does not define.
    let (mut m, player) = seat_scene(&SEVEN, true);
    m.children[1]["seat_access"]["entrances"][0]["linked_gateways"] = json!([{ "gateway": "missing" }]);
    let (seats, report) = m.parts(|p| p.seats(&player).map(|_| p.seats.len())).unwrap();
    assert_eq!(seats, 0);
    assert!(report.iter().any(|line| line.contains("no seat access entrance")), "{report:?}");
}

#[test]
fn a_door_without_a_record_sends_no_item_port_links() {
    // Astra finding 8: `CollectDoors` copies a rig's item-port links into its door interaction only from a valid door
    // record (`SCExploration.cpp:177`). A generic Open/Close door without one sends nothing; a door without a record is
    // still a target.
    let mut m = links_scene(&[("Open", "bay/hatch", "Open")], false);
    m.children[2].as_object_mut().unwrap().remove("door");
    let (links, report) = m.parts(|p| p.links().map(|_| p.links.clone())).unwrap();
    assert!(links.is_empty(), "{report:#?}");
    assert!(report.iter().any(|l| l.contains("dropped (its door has no door record")), "{report:#?}");
    let mut m = links_scene(&[("Open", "bay/hatch", "Open")], false);
    m.children[1].as_object_mut().unwrap().remove("door");
    let (links, report) = m.parts(|p| p.links().map(|_| p.links.clone())).unwrap();
    assert_eq!(links.len(), 1, "{report:#?}");
}

#[test]
fn a_sensor_is_a_carriage_rider_only_in_its_own_interior() {
    // Astra finding 9: entity ids are unique within one container (`SCVehicleLifts.cpp:50`): the lift's rider `S` in
    // container 0 is not the stationary sensor `S` of container 1, which opens its own container's free door.
    let mut f = fixture(&["G", "S"], "H");
    let interiors = f.scene["interiors"].as_array_mut().unwrap();
    let sensor = interiors[0].as_object_mut().unwrap().remove("proximity_sensors").unwrap();
    let free = interiors[0]["placements"].as_array_mut().unwrap().remove(4);
    interiors.push(json!({ "name": "deck1", "parent_entity_name": "ship", "container_transform": null, "placements": [free],
        "proximity_sensors": sensor }));
    let (_, sensors, report) = parts(&f).unwrap();
    assert_eq!(sensors.len(), 1, "{report:#?}");
    // In its own container it is still refused.
    let e = parts(&fixture(&["G", "S"], "H")).unwrap_err().to_string();
    assert!(e.contains("rides lift L"), "{e}");
}
