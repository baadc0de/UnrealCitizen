//! The contact writer's door plan on synthetic decomposed scenes (no archive), review round 1 of WP-F8 PR 1 (Terra):
//! a root fragment door whose two qualifying rigs play their own clips on their own bones bakes each rig from its own
//! outcome (finding 1); two clips of one outcome keying one channel from different source skeletons are bound to the
//! receiving rig clip by clip before the later one layers over the earlier (finding 2); and every runtime door
//! interaction is accounted for by a unit, a rig with a second door fragment refused on a vehicle and written `other`
//! and listed in an environment (finding 4). Round 2 (Terra, Kimi): an object two doors move, an alias node, a cyclic
//! clip's translation, an endpoint keying collision the other leaves, environment doors conflicting on a shared rig, and
//! the seat's binary32 option weight.
use super::*;
use serde_json::json;

/// A one-node GLB (`box.gltf.json`, the node renamed): a box and an interaction sphere at y = 2 m.
fn glb(node: &str) -> Vec<u8> {
    let gltf = include_str!("../../tests/fixtures/box.gltf.json").replace("\"name\":\"deck\"", &format!("\"name\":\"{node}\""));
    let mut json = gltf.as_bytes().to_vec();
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
/// Rotations (sidecar `[w, x, y, z]`): rest, and three distinct turns.
const REST: [f64; 4] = [1., 0., 0., 0.];
const R0: [f64; 4] = [0., 0., 0., 1.];
const R1: [f64; 4] = [0.8, 0., 0., 0.6];
const R2: [f64; 4] = [0.6, 0., 0., 0.8];

/// A clip's keyed node and its variants: `(source path, end rotation)`.
type Variants<'a> = &'a [(&'a str, [f64; 4])];

#[derive(Default)]
struct Scene {
    animations: Vec<J>,
    files: BTreeMap<String, Vec<u8>>,
    placements: Vec<J>,
    children: Vec<J>,
}
/// The sidecar bucket of a receiving node: `0x%X` of the CRC32 of its case-sensitive name (`FSCClipSampling::BoneHash`),
/// written here independently of the writer's.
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
impl Scene {
    /// A 30-frame, 30 fps clip owned by `owner`, one fragment entry, keying `bones`: `(node, [(source path, end rotation)])`.
    fn clip(&mut self, name: &str, owner: &str, fragment: &str, tag: &str, guid: &str, bones: &[(&str, Variants)]) {
        let fragments = json!([{ "fragment": fragment, "frag_tags": [tag], "scopes": [fragment], "guid": guid,
            "animations": [{ "name": name }], "option_weight": 1 }]);
        let mut map = serde_json::Map::new();
        for (node, variants) in bones {
            let v: Vec<J> = variants
                .iter()
                .map(|(source, end)| json!({ "source_node_name": node, "source_skeleton_path": source, "has_position": false,
                    "has_rotation": true, "rotation": [REST, end] }))
                .collect();
            map.insert(bucket(node), J::Array(v));
        }
        let side = json!({ "fps": 30, "frame_count": 30, "owner_entity": owner, "fragments": fragments, "bones": map });
        self.files.insert(format!("{name}.json"), side.to_string().into_bytes());
        self.animations.push(json!({ "name": name, "owner_entity": owner, "sidecar": format!("{name}.json"), "fragments": fragments }));
    }
    /// A placement of `mesh` (one node `node`) at x metres, with a door record when `door`.
    fn place(&mut self, id: &str, cgf: &str, mesh: &str, node: &str, x: f64, door: bool) {
        self.files.insert(mesh.to_owned(), glb(node));
        let mut p = json!({ "entity_id": id, "entity_name": id, "cgf_path": cgf, "mesh_asset": mesh,
            "transform": [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [x, 0, 0, 1]] });
        if door {
            p["door"] = json!({ "open_tag": "Open", "close_tag": "Close", "animation_speed": 1.0, "is_locked": false, "is_opened": false });
        }
        self.placements.push(p);
    }
    fn json(&self) -> J {
        json!({ "version": 2, "export_kind": "Decomposed",
            "root_entity": { "entity_name": "ship", "animations": self.animations },
            "children": self.children,
            "interiors": [{ "name": "deck0", "parent_entity_name": "ship", "container_transform": null, "placements": self.placements }] })
    }
    fn model(&self, vehicle: bool) -> Result<(Pack, Model)> {
        model_from_files(&self.json(), |p| self.files.get(p).map(Vec::as_slice).with_context(|| format!("missing {p}")), vehicle)
    }
}
/// The objects an instance placed, by its id prefix.
fn objects<'p>(pack: &'p Pack, instance: &str) -> Vec<&'p Object> {
    let prefix = format!("{instance}/");
    let found: Vec<&Object> = pack.objects.iter().filter(|o| o.id.starts_with(&prefix)).collect();
    assert!(!found.is_empty(), "no object of {instance}");
    found
}

#[test]
fn each_qualifying_rig_of_a_root_door_bakes_its_own_outcome() {
    // Two rigs without clips of their own, A (node leaf_a) and B (node leaf_b), both qualify for the root's fragment F:
    // the root's clips open_a/close_a key leaf_a, open_b/close_b key leaf_b, so each rig's door calls play only its own
    // pair, with equal ticks (60). Both rigs' objects ride the aperture `ship/F` to their own open endpoints.
    let mut s = Scene::default();
    for (rig, leaf) in [("a", "leaf_a"), ("b", "leaf_b")] {
        s.clip(&format!("open_{rig}"), "ship", "F", "Open", &format!("o{rig}"), &[(leaf, &[("door.cga", R1)])]);
        s.clip(&format!("close_{rig}"), "ship", "F", "Close", &format!("c{rig}"), &[(leaf, &[("door.cga", REST)])]);
    }
    s.place("A", "a.cgf", "a.glb", "leaf_a", 0., false);
    s.place("B", "b.cgf", "b.glb", "leaf_b", 5., false);
    let (pack, model) = s.model(true).unwrap();
    let aperture = pack.apertures.iter().position(|a| a.id == "ship/F").expect("the root door") as u32;
    let u = model.aperture_unit[aperture as usize].unwrap();
    assert_eq!(model.doors[u].as_ref().unwrap().qualifying.len(), 2);
    for instance in ["interior/0:deck0/0:A", "interior/0:deck0/1:B"] {
        for o in objects(&pack, instance) {
            assert_eq!(o.aperture, Some(aperture), "{}", o.id);
            let open = o.open_triangles.as_ref().unwrap_or_else(|| panic!("{} has no open endpoint", o.id));
            assert_ne!(open, &o.triangles, "{} does not move", o.id);
        }
    }
}

/// The open endpoint of the door D (mesh `door_left.glb`, node `leaf`) whose one open option plays `opens` in catalog
/// order: `(clip, [(source path, end rotation)])`.
fn open_endpoint(opens: &[(&str, Variants)]) -> Vec<Triangle> {
    let mut s = Scene::default();
    for (name, variants) in opens {
        s.clip(name, "door_left.cgf", "F", "Open", "o", &[("leaf", variants)]);
    }
    s.clip("shut", "door_left.cgf", "F", "Close", "c", &[("leaf", &[("door_left.cga", REST)])]);
    s.place("D", "door_left.cgf", "door_left.glb", "leaf", 0., true);
    let (pack, _) = s.model(true).unwrap();
    let o = objects(&pack, "interior/0:deck0/0:D")[0];
    o.open_triangles.clone().expect("an open endpoint")
}

#[test]
fn each_clip_binds_its_own_variant_before_layering() {
    // open1 keys leaf from two source skeletons: door_left.cga (R1, the better score for door_left.glb) and other.cga
    // (R0); open2, later in the same option, keys it from other.cga alone (R2). The runtime binds each clip to the rig
    // on its own (open1 → R1, open2 → R2) and layers open2 over open1: the endpoint is R2's.
    let two = open_endpoint(&[("open1", &[("door_left.cga", R1), ("other.cga", R0)]), ("open2", &[("other.cga", R2)])]);
    let r2 = open_endpoint(&[("open2", &[("other.cga", R2)])]);
    let r1 = open_endpoint(&[("open1", &[("door_left.cga", R1), ("other.cga", R0)])]);
    assert_ne!(r1, r2);
    assert_eq!(two, r2);
}

/// A rig R (node `leaf`, no door record) with clips of its own for fragments F1 and F2, each with an Open and a Close clip
/// keying `leaf`.
fn two_fragments() -> Scene {
    let mut s = Scene::default();
    for f in ["F1", "F2"] {
        s.clip(&format!("{f}_open"), "r.cgf", f, "Open", &format!("{f}o"), &[("leaf", &[("r.cga", R1)])]);
        s.clip(&format!("{f}_close"), "r.cgf", f, "Close", &format!("{f}c"), &[("leaf", &[("r.cga", REST)])]);
    }
    s.place("R", "r.cgf", "r.glb", "leaf", 0., false);
    s
}

#[test]
fn every_runtime_door_interaction_is_accounted_for() {
    let s = two_fragments();
    // The runtime makes two doors of R: (R, F1) and (R, F2). One aperture row holds one of them.
    let e = format!("{:#}", s.model(true).err().expect("refused on a vehicle"));
    assert!(e.contains("interior/0:deck0/0:R") && e.contains("F2") && e.contains("interior/0:deck0/0:R (fragment F1)"), "{e}");
    // In an environment (implementation note i15) the rig's door is written `other` and both interactions are listed.
    let (_, model) = s.model(false).unwrap();
    assert_eq!(model.interactions.len(), 2);
    let u = model.instance_unit["interior/0:deck0/0:R"];
    assert!(model.doors[u].is_none(), "written other");
    assert!(model.unrepresentable.iter().any(|l| l.contains("interior/0:deck0/0:R") && l.contains("F2")), "{:?}", model.unrepresentable);
}

// ---- Review round 2 (Terra, Kimi) ----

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
/// The fixture box (`box.gltf.json`'s part 0) as a node's physics.
fn boxed() -> J {
    json!({ "sc_physics": [{ "part": 0, "kind": "box", "center": [0, 0, 0], "half_size": [1, 0.25, 1], "axes": [[1, 0, 0], [0, 1, 0], [0, 0, 1]] }] })
}
/// A rotation channel of `node` from rest to `end`.
fn rot(node: &str, end: [f64; 4]) -> J {
    json!({ "source_node_name": node, "source_skeleton_path": "door.cga", "has_position": false, "has_rotation": true, "rotation": [REST, end] })
}
/// A position channel of `node` through `keys` (sidecar axes).
fn pos(node: &str, keys: &[[f64; 3]]) -> J {
    json!({ "source_node_name": node, "source_skeleton_path": "door.cga", "has_position": true, "has_rotation": false, "position": keys })
}
impl Scene {
    /// A 30-frame clip with one fragment entry in `scope`, keying `channels`.
    fn raw(&mut self, name: &str, owner: &str, fragment: &str, tag: &str, scope: &str, channels: &[J]) {
        self.raw_frames(name, owner, fragment, tag, scope, 30, channels);
    }
    /// As [`Scene::raw`], `frames` long. Each channel sits in its receiving node's bucket: `bucket_of` when given (a
    /// channel named otherwise, Kimi finding 2), else its `source_node_name`.
    #[allow(clippy::too_many_arguments)] // a fixture's fields, each named at its call
    fn raw_frames(&mut self, name: &str, owner: &str, fragment: &str, tag: &str, scope: &str, frames: u32, channels: &[J]) {
        let fragments = json!([{ "fragment": fragment, "frag_tags": [tag], "scopes": [scope], "guid": name,
            "animations": [{ "name": name }], "option_weight": 1 }]);
        let mut bones = serde_json::Map::new();
        for c in channels {
            let node = c["bucket_of"].as_str().or(c["source_node_name"].as_str()).unwrap();
            bones.insert(bucket(node), c.clone());
        }
        let side = json!({ "fps": 30, "frame_count": frames, "owner_entity": owner, "fragments": fragments, "bones": bones });
        self.files.insert(format!("{name}.json"), side.to_string().into_bytes());
        self.animations.push(json!({ "name": name, "owner_entity": owner, "sidecar": format!("{name}.json"), "fragments": fragments }));
    }
    /// Changes the last clip, its scene entry and its sidecar alike.
    fn edit_clip(&mut self, edit: impl Fn(&mut J)) {
        let entry = self.animations.last_mut().unwrap();
        let side = self.files.get_mut(entry["sidecar"].as_str().unwrap()).unwrap();
        let mut json: J = serde_json::from_slice(side).unwrap();
        edit(entry);
        edit(&mut json);
        *side = json.to_string().into_bytes();
    }
    /// Makes the last clip one that only the parts `items` bring: no owner, those parts named (`receiver_entities`).
    fn brought_by(&mut self, items: &[&str]) {
        self.edit_clip(|clip| {
            clip.as_object_mut().unwrap().remove("owner_entity");
            clip["receiver_entities"] = json!(items);
        });
    }
    /// Makes the last clip one whose layer's time the game sets itself.
    fn timed_by_the_game(&mut self) {
        self.edit_clip(|clip| {
            clip["fragments"][0]["procedurals"] = json!([{ "type": "LayerManualUpdate", "params": { "ParamName": "time", "Invert": "false" } }]);
        });
    }
    /// A placement of the given GLB.
    fn place_glb(&mut self, id: &str, cgf: &str, mesh: &str, glb: Vec<u8>, door: bool) {
        self.place(id, cgf, mesh, "unused", 0., door);
        self.files.insert(mesh.to_owned(), glb);
    }
}
fn error(s: &Scene, vehicle: bool) -> String {
    format!("{:#}", s.model(vehicle).err().expect("refused"))
}
/// Whether each `ship/<fragment>` aperture is a door, in an environment, and the listed unrepresentable doors.
fn environment_doors(s: &Scene, fragments: &[&str]) -> (Vec<bool>, Vec<String>) {
    let (pack, model) = s.model(false).unwrap();
    let doors = fragments
        .iter()
        .map(|f| {
            let a = pack.apertures.iter().position(|a| a.id == format!("ship/{f}")).unwrap();
            model.doors[model.aperture_unit[a].unwrap()].is_some()
        })
        .collect();
    (doors, model.unrepresentable)
}

#[test]
fn an_object_two_doors_move_is_refused() {
    // Terra finding 1: two root doors of one rig pass the shared-rig rules (scopes F1 and F2, different channels), but
    // one rotates `leaf` and the other translates it: the object's pose depends on both doors, which one aperture
    // cannot carry. Refused by name on a vehicle; in an environment both doors are `other` and listed.
    let mut s = Scene::default();
    s.raw("open_r", "ship", "F1", "Open", "F1", &[rot("leaf", R1)]);
    s.raw("close_r", "ship", "F1", "Close", "F1", &[rot("leaf", REST)]);
    s.raw("open_t", "ship", "F2", "Open", "F2", &[pos("leaf", &[[0., 0., 2.], [0., 0., 3.]])]);
    s.raw("close_t", "ship", "F2", "Close", "F2", &[pos("leaf", &[[0., 0., 3.], [0., 0., 2.]])]);
    s.place("A", "a.cgf", "a.glb", "leaf", 0., false);
    let e = error(&s, true);
    assert!(e.contains("interior/0:deck0/0:A/0:leaf#0") && e.contains("ship/F1") && e.contains("ship/F2"), "{e}");
    let (doors, listed) = environment_doors(&s, &["F1", "F2"]);
    assert_eq!(doors, [false, false], "{listed:?}");
    assert!(listed.iter().any(|l| l.contains("interior/0:deck0/0:A/0:leaf#0")), "{listed:?}");
    // An ancestor one door turns and a descendant the other turns: likewise.
    let mut s = Scene::default();
    s.raw("open_arm", "ship", "F1", "Open", "F1", &[rot("arm", R1)]);
    s.raw("close_arm", "ship", "F1", "Close", "F1", &[rot("arm", REST)]);
    s.raw("open_leaf", "ship", "F2", "Open", "F2", &[rot("leaf", R2)]);
    s.raw("close_leaf", "ship", "F2", "Close", "F2", &[rot("leaf", REST)]);
    let mesh = gltf(json!([{ "name": "arm", "translation": [0, 1, 0], "children": [1] }, { "name": "leaf", "translation": [0, 1, 0], "extras": boxed() }]));
    s.place_glb("A", "a.cgf", "a.glb", mesh, false);
    let e = error(&s, true);
    assert!(e.contains("1:leaf#0") && e.contains("ship/F1") && e.contains("ship/F2"), "{e}");
}

/// The closed and open triangles of the door D (record, own clips) on `mesh`, whose open and close clips key `open` and
/// `close`.
fn door_endpoints(mesh: Vec<u8>, open: &[J], close: &[J]) -> Result<(Vec<Triangle>, Vec<Triangle>)> {
    let mut s = Scene::default();
    s.raw("open", "d.cgf", "F", "Open", "F", open);
    s.raw("shut", "d.cgf", "F", "Close", "F", close);
    s.place_glb("D", "d.cgf", "d.glb", mesh, true);
    let (pack, _) = s.model(true)?;
    let o = objects(&pack, "interior/0:deck0/0:D")[0];
    Ok((o.triangles.clone(), o.open_triangles.clone().expect("an open endpoint")))
}

#[test]
fn an_alias_node_is_not_animated_twice() {
    // Terra finding 2: the shape hangs under an identity alias of the keyed node (`SCMeshImporter.cpp:164`: only the owner
    // receives channels); its open endpoint is the plain node's, turned once.
    let alias = gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "children": [1] }, { "name": "leaf", "extras": boxed() }]));
    let plain = gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }]));
    let (_, aliased) = door_endpoints(alias, &[rot("leaf", R1)], &[rot("leaf", REST)]).unwrap();
    let (_, once) = door_endpoints(plain, &[rot("leaf", R1)], &[rot("leaf", REST)]).unwrap();
    assert_eq!(aliased, once);
}

#[test]
fn a_cyclic_clips_translation_is_a_delta_about_the_bind() {
    // Terra finding 4: an open clip whose moving channel returns to its first key is cyclic (`SCAnimImporter.cpp:121`);
    // its position is `bind + p − p₀` (`:321`). The node's bind (0, 2, 0) m differs from the first key (0, 0, 0): both
    // endpoints stay at the bind (the close clip, not moving, is absolute at it).
    let mesh = gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }]));
    let (closed, open) =
        door_endpoints(mesh, &[pos("leaf", &[[0., 0., 0.], [0., 0., 1.], [0., 0., 0.]])], &[pos("leaf", &[[0., 0., 2.], [0., 0., 2.]])]).unwrap();
    assert_eq!(open, closed);
}

#[test]
fn a_door_replacing_its_scope_leaves_missing_channels_at_bind() {
    let mesh = || gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }]));
    let rotations = [rot("leaf", R1)];
    let mut open = rotations.clone();
    open[0]["has_position"] = json!(true);
    open[0]["position"] = json!([[0., 0., 2.], [0., 0., 3.]]);
    let closed = [rot("leaf", REST)];
    let with_sparse_position = door_endpoints(mesh(), &open, &closed).unwrap();
    let rotations_only = door_endpoints(mesh(), &rotations, &closed).unwrap();
    assert_eq!(with_sparse_position.0, rotations_only.0);
    assert_ne!(with_sparse_position.1, rotations_only.1);
}

#[test]
fn an_endpoint_keying_collision_the_other_leaves_is_refused() {
    // Independent scopes can still hold their pose under the opposite action.
    let mesh = || gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }, { "name": "light" }]));
    let mut s = Scene::default();
    s.raw("open", "d.cgf", "F", "Open", "OpenScope", &[rot("light", R1)]);
    s.raw("shut", "d.cgf", "F", "Close", "CloseScope", &[rot("leaf", R1)]);
    s.place_glb("D", "d.cgf", "d.glb", mesh(), true);
    let e = error(&s, true);
    assert!(e.contains("interior/0:deck0/0:D") && e.contains("leaf"), "{e}");
    let mut s = Scene::default();
    s.raw("open", "ship", "F", "Open", "F", &[rot("light", R1)]);
    s.raw("shut", "ship", "F", "Close", "F", &[rot("leaf", R1)]);
    s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
    let e = error(&s, true);
    assert!(e.contains("ship/F") && e.contains("leaf"), "{e}");
    let (doors, _) = environment_doors(&s, &["F"]);
    assert_eq!(doors, [false]);
}

#[test]
fn environment_doors_conflicting_on_a_shared_rig_are_other() {
    // Terra finding 6, Kimi finding 2: two root doors of one rig in one scope interrupt each other (finding r40-a5); in an
    // environment both are written `other` and listed (implementation note i15), not left `door`.
    let mut s = Scene::default();
    for (f, leaf) in [("F1", "leaf_a"), ("F2", "leaf_b")] {
        s.raw(&format!("open_{f}"), "ship", f, "Open", "S", &[rot(leaf, R1)]);
        s.raw(&format!("close_{f}"), "ship", f, "Close", "S", &[rot(leaf, REST)]);
    }
    let mesh = gltf(json!([{ "name": "leaf_a", "extras": boxed() }, { "name": "leaf_b", "translation": [3, 0, 0], "extras": boxed() }]));
    s.place_glb("A", "a.cgf", "a.glb", mesh, false);
    assert!(error(&s, true).contains("conflicting scopes"));
    let (doors, listed) = environment_doors(&s, &["F1", "F2"]);
    assert_eq!(doors, [false, false], "{listed:?}");
    assert!(listed.iter().any(|l| l.contains("conflicting scopes")), "{listed:?}");
}

#[test]
fn a_seat_option_weight_is_the_runtimes_binary32() {
    // Kimi finding 4 on the seat rest pose: a weight of 1e-50 is 0 as the runtime's float, so no option plays.
    let clips = [json!({ "name": "d", "owner_entity": "seat", "sidecar": "d.json",
        "fragments": [{ "fragment": "SeatState", "frag_tags": ["Deploy"], "option_weight": 1e-50, "animations": [{ "name": "d" }] }] })];
    assert!(motion::fragment_play(&clips, "seat", "SeatState", "Deploy", |_| true).is_empty());
}

#[test]
fn a_seat_rests_by_its_own_clips_else_the_vehicles_and_never_another_items() {
    let clip = |name: &str, owner: J| {
        json!({ "name": name, "owner_entity": owner, "fragments": [{ "fragment": "SeatState", "frag_tags": ["deploy"], "guid": name, "animations": [{ "name": name }] }] })
    };
    let clips = [clip("other", "bench".into()), clip("own", "seat".into()), clip("ship", J::Null)];
    let rest = |clips: &[J], owner: &str, port: J| -> Vec<String> {
        let binds = |c: &J| motion::is_for(c, "vehicle", owner, &port);
        motion::fragment_play(clips, owner, "SeatState", "Deploy", binds).iter().map(|(c, _)| c["name"].as_str().unwrap().to_owned()).collect()
    };
    assert_eq!(rest(&clips, "seat", J::Null), ["own"]);
    assert_eq!(rest(&clips, "stool", J::Null), ["ship"]);
    assert!(rest(&clips[..2], "stool", J::Null).is_empty());
    // A mount's clip is for its ports only, whatever its owner's name.
    let mut mounted = clip("mounted", "seat".into());
    mounted["receiver_port_paths"] = json!([["left"]]);
    assert_eq!(rest(std::slice::from_ref(&mounted), "seat", json!(["left"])), ["mounted"]);
    assert!(rest(&[mounted], "seat", json!(["right"])).is_empty());
}

#[test]
fn a_seat_plays_one_option_of_each_scope_and_none_without_a_scope() {
    let clip = |name: &str, scopes: J, weight: f64| {
        json!({ "name": name, "owner_entity": "seat", "fragments": [{ "fragment": "SeatState", "frag_tags": ["Deploy"], "guid": name,
            "option_weight": weight, "scopes": scopes, "animations": [{ "name": name }] }] })
    };
    let played = |clips: &[J]| -> Vec<String> {
        motion::fragment_play(clips, "seat", "SeatState", "Deploy", |_| true).iter().map(|(c, _)| c["name"].as_str().unwrap().to_owned()).collect()
    };
    let clips = [clip("ai", json!([]), 9.), clip("a", json!(["Seat"]), 1.), clip("b", json!(["seat"]), 2.), clip("dash", json!(["Dash"]), 1.)];
    assert_eq!(played(&clips), ["b", "dash"]);
    assert_eq!(played(&clips[1..2]), ["a"]);
    // One that waits for a state of the running game does not play.
    let mut waiting = clips.clone();
    waiting[2]["fragments"][0]["when_tags"] = json!(["AI"]);
    assert_eq!(played(&waiting), ["a", "dash"]);
    // Equal weights: the smaller key, the order the runtime sorts them in.
    assert_eq!(played(&[clip("d", json!(["Seat"]), 1.), clip("c", json!(["Seat"]), 1.)]), ["c"]);
}

// ---- Review round 3 (Astra, Kimi) ----

/// The door of the aperture `id`.
fn door_of<'m>(pack: &Pack, model: &'m Model, id: &str) -> &'m Door {
    let a = pack.apertures.iter().position(|a| a.id == id).unwrap_or_else(|| panic!("no aperture {id}"));
    model.doors[model.aperture_unit[a].unwrap()].as_ref().unwrap_or_else(|| panic!("{id} is no door"))
}
/// A mesh with a collision leaf and a light without collision.
fn leaf_and_light() -> Vec<u8> {
    gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }, { "name": "light" }]))
}

#[test]
fn a_root_doors_completion_counts_only_clips_that_pose_its_collision() {
    // Astra finding 1: a root door's open outcome plays a 30-frame clip on the collision leaf and a 45-frame clip on a
    // light without collision: completion 60, playback 90 (§3.2's relevant clips).
    let mut s = Scene::default();
    s.raw_frames("open_leaf", "ship", "F", "Open", "A", 30, &[rot("leaf", R1)]);
    s.raw_frames("open_light", "ship", "F", "Open", "B", 45, &[rot("light", R1)]);
    s.raw_frames("close_leaf", "ship", "F", "Close", "A", 30, &[rot("leaf", REST)]);
    s.raw_frames("close_light", "ship", "F", "Close", "B", 45, &[rot("light", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", leaf_and_light(), false);
    let (pack, model) = s.model(true).unwrap();
    let d = door_of(&pack, &model, "ship/F");
    assert_eq!((d.open_ticks, d.open_play_ticks, d.close_ticks, d.close_play_ticks), (60, 90, 60, 90));
    // A root door that poses no collision at all (the Golem's personal storage door): completion 0, playback 66.
    let mut s = Scene::default();
    s.raw_frames("open", "ship", "F", "Open", "F", 33, &[rot("light", R1)]);
    s.raw_frames("shut", "ship", "F", "Close", "F", 33, &[rot("light", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", gltf(json!([{ "name": "light" }])), false);
    let (pack, model) = s.model(true).unwrap();
    let d = door_of(&pack, &model, "ship/F");
    assert_eq!((d.open_ticks, d.open_play_ticks, d.close_ticks, d.close_play_ticks), (0, 66, 0, 66));
}

#[test]
fn a_root_rigs_bones_come_from_the_clips_its_calls_select() {
    // Kimi finding 1: rig A has no aperture of its own but owns an Open clip of the root's fragment F keying its collision
    // leaf; the root's own Open and Close clips key only its light. The runtime's open call on A prefers A's clip (the
    // leaf opens), its close call plays the root's (the leaf stays open): the endpoints key different collision channels
    // (implementation note i18), refused.
    let mut s = Scene::default();
    s.raw("a_open", "a.cgf", "F", "Open", "F", &[rot("leaf", R1)]);
    s.raw("open", "ship", "F", "Open", "F", &[rot("light", R1)]);
    s.raw("shut", "ship", "F", "Close", "F", &[rot("light", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", leaf_and_light(), false);
    let e = error(&s, true);
    assert!(e.contains("ship/F") && e.contains("leaf rotation"), "{e}");
}

#[test]
fn a_door_attached_to_another_doors_moving_helper_is_refused() {
    // Astra finding 2: child C (a door of its own) hangs on the helper `mount` under P's leaf, which P's door turns; C's
    // collision follows both doors (implementation note i18), across the instances' boundary.
    let mut s = Scene::default();
    s.raw("p_open", "p.cgf", "P", "Open", "P", &[rot("leaf", R1)]);
    s.raw("p_shut", "p.cgf", "P", "Close", "P", &[rot("leaf", REST)]);
    s.raw("c_open", "c.cgf", "C", "Open", "C", &[rot("flap", R2)]);
    s.raw("c_shut", "c.cgf", "C", "Close", "C", &[rot("flap", REST)]);
    let door = json!({ "open_tag": "Open", "close_tag": "Close", "animation_speed": 1.0, "is_locked": false, "is_opened": false });
    s.files.insert("p.glb".into(), gltf(json!([{ "name": "leaf", "translation": [0, 1, 0], "extras": boxed(), "children": [1] }, { "name": "mount", "translation": [0, 1, 0] }])));
    s.files.insert("c.glb".into(), gltf(json!([{ "name": "flap", "extras": boxed() }])));
    s.children.push(json!({ "entity_name": "P", "parent_entity_name": "ship", "cgf_path": "p.cgf", "mesh_asset": "p.glb", "door": door }));
    s.children.push(json!({ "entity_name": "C", "parent_entity_name": "P", "parent_node_name": "mount", "cgf_path": "c.cgf", "mesh_asset": "c.glb", "door": door }));
    let e = error(&s, true);
    assert!(e.contains("child/1:C/0:flap#0") && e.contains("child/0:P") && e.contains("child/1:C"), "{e}");
}

#[test]
fn a_door_clip_binds_by_the_receivers_hash_bucket() {
    // Kimi finding 2: the door's clip keys `leaf` through `leaf`'s bucket under the channel name `leaf_LOD0`: the runtime
    // binds it, so the door opens.
    let mut lod = rot("leaf", R1);
    lod["source_node_name"] = "leaf_LOD0".into();
    lod["bucket_of"] = "leaf".into();
    let mut shut = rot("leaf", REST);
    shut["source_node_name"] = "leaf_LOD0".into();
    shut["bucket_of"] = "leaf".into();
    let (closed, open) = door_endpoints(gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }])), &[lod], &[shut]).unwrap();
    assert_ne!(open, closed);
}

#[test]
fn root_fragments_are_one_identity_whatever_their_case() {
    // Kimi finding 3: the runtime's fragment identity is an FName, case-insensitive. Open entries under `F` and `f` are
    // one door (one interaction per rig and fragment), not two doors interrupting each other.
    let mut s = Scene::default();
    s.raw("open_up", "ship", "F", "Open", "A", &[rot("leaf", R1)]);
    s.raw("open_low", "ship", "f", "Open", "B", &[rot("light", R1)]);
    s.raw("shut", "ship", "F", "Close", "A", &[rot("leaf", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", leaf_and_light(), false);
    let (pack, model) = s.model(true).unwrap();
    let roots: Vec<&str> = pack.apertures.iter().map(|a| a.id.as_str()).filter(|a| a.to_ascii_lowercase().starts_with("ship/f")).collect();
    assert_eq!(roots, ["ship/F"]);
    assert!(door_of(&pack, &model, "ship/F").close_ticks > 0);
    // An Open under `F` and its Close under `f`: one door that closes.
    let mut s = Scene::default();
    s.raw("open", "ship", "F", "Open", "A", &[rot("leaf", R1)]);
    s.raw("shut", "ship", "f", "Close", "A", &[rot("leaf", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", leaf_and_light(), false);
    let (pack, model) = s.model(true).unwrap();
    let a = pack.apertures.iter().find(|a| a.id == "ship/F").unwrap();
    assert_eq!(a.close_tag.as_deref(), Some("Close"));
    assert_eq!(door_of(&pack, &model, "ship/F").close_ticks, 60);
}

// ---- Review round 4 (Astra, Kimi) ----

/// A door record, initially closed.
fn record() -> J {
    json!({ "open_tag": "Open", "close_tag": "Close", "animation_speed": 1.0, "is_locked": false, "is_opened": false })
}
/// Door P (child 0, a record, its own Open and Close clips turning `keyed`) on `p_mesh`, and child C on P's helper `mount`
/// with C's mesh `flap` (collision), a door of its own when `c_door`.
fn attached(p_mesh: J, keyed: &str, c_door: bool) -> Scene {
    let mut s = Scene::default();
    s.raw("p_open", "p.cgf", "P", "Open", "P", &[rot(keyed, R1)]);
    s.raw("p_shut", "p.cgf", "P", "Close", "P", &[rot(keyed, REST)]);
    if c_door {
        s.raw("c_open", "c.cgf", "C", "Open", "C", &[rot("flap", R2)]);
        s.raw("c_shut", "c.cgf", "C", "Close", "C", &[rot("flap", REST)]);
    }
    s.files.insert("p.glb".into(), gltf(p_mesh));
    s.files.insert("c.glb".into(), gltf(json!([{ "name": "flap", "extras": boxed() }])));
    s.children.push(json!({ "entity_name": "P", "parent_entity_name": "ship", "cgf_path": "p.cgf", "mesh_asset": "p.glb", "door": record() }));
    let mut c = json!({ "entity_name": "C", "parent_entity_name": "P", "parent_node_name": "mount", "cgf_path": "c.cgf", "mesh_asset": "c.glb" });
    if c_door {
        c["door"] = record();
    }
    s.children.push(c);
    s
}

#[test]
fn a_collider_attached_to_a_bare_helper_a_door_moves_counts_toward_its_completion() {
    // Astra finding 1: P's 30-frame clips turn only the bare helper `mount` (P's own collision, `frame`, stays), and child C
    // hanging on it supplies the collision that moves. The runtime's collision moves with that clip, so P's completion
    // counts it: 60 ticks, as its playback (before: 0).
    let bare = json!([{ "name": "frame", "extras": boxed(), "children": [1] }, { "name": "mount", "translation": [0, 1, 0] }]);
    let (pack, model) = attached(bare, "mount", false).model(true).unwrap();
    let d = door_of(&pack, &model, "child/0:P");
    assert_eq!((d.open_ticks, d.open_play_ticks, d.close_ticks, d.close_play_ticks), (60, 60, 60, 60));
    let p = pack.apertures.iter().position(|a| a.id == "child/0:P").map(|a| a as u32);
    let c = objects(&pack, "child/1:C")[0];
    assert_eq!(c.aperture, p);
    assert_ne!(c.open_triangles.as_ref(), Some(&c.triangles));
    // The helper under a collision leaf P's clips turn: counted by P's own collision already.
    let under_leaf = json!([{ "name": "leaf", "extras": boxed(), "children": [1] }, { "name": "mount", "translation": [0, 1, 0] }]);
    let (pack, model) = attached(under_leaf, "leaf", false).model(true).unwrap();
    let d = door_of(&pack, &model, "child/0:P");
    assert_eq!((d.open_ticks, d.open_play_ticks), (60, 60));
    // A root door whose clip turns a rig's bare helper, with a collider placed on it through a container attachment.
    let mut s = Scene::default();
    s.raw("open", "ship", "F", "Open", "F", &[rot("slider", R1)]);
    s.raw("shut", "ship", "F", "Close", "F", &[rot("slider", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", gltf(json!([{ "name": "base", "extras": boxed(), "children": [1] }, { "name": "slider", "translation": [0, 1, 0] }])), false);
    s.place_glb("B", "b.cgf", "b.glb", gltf(json!([{ "name": "flap", "extras": boxed() }])), false);
    s.placements[1]["parent_attachment"] = json!({ "parent_entity_id": "A", "attachment_target": "slider",
        "offset_rotation": [1, 0, 0, 0], "offset_scale": [1, 1, 1], "offset_position": [0, 0, 0] });
    let (pack, model) = s.model(true).unwrap();
    let d = door_of(&pack, &model, "ship/F");
    assert_eq!((d.open_ticks, d.open_play_ticks), (60, 60));
    assert_eq!(objects(&pack, "interior/0:deck0/1:B")[0].aperture, pack.apertures.iter().position(|a| a.id == "ship/F").map(|a| a as u32));
}

#[test]
fn a_door_on_another_doors_fixed_bracket_is_its_own() {
    // Astra finding 2: P's leaf and a fixed bracket are siblings; P's door turns the leaf only. Door C on the bracket moves
    // with its own door alone (accepted), while a door on P's moving leaf stays refused (round 3).
    let mesh = json!([{ "name": "base", "children": [1, 2] }, { "name": "leaf", "translation": [0, 1, 0], "extras": boxed() },
        { "name": "mount", "translation": [2, 0, 0] }]);
    let (pack, _) = attached(mesh, "leaf", true).model(true).unwrap();
    let c = pack.apertures.iter().position(|a| a.id == "child/1:C").unwrap() as u32;
    assert!(objects(&pack, "child/1:C").iter().all(|o| o.aperture == Some(c)));
    let moving = json!([{ "name": "base", "children": [1] }, { "name": "leaf", "translation": [0, 1, 0], "extras": boxed(), "children": [2] },
        { "name": "mount", "translation": [0, 1, 0] }]);
    let e = error(&attached(moving, "leaf", true), true);
    assert!(e.contains("child/1:C/0:flap#0") && e.contains("child/0:P"), "{e}");
}

#[test]
fn a_fixed_other_aperture_never_takes_a_doors_collision() {
    // Astra finding 3: the root's Open-only fragment F1 (no runtime door: `other`) and the root door F2 both key `leaf`.
    // The leaf rides F2, the aperture that moves it, with F2's endpoints, whichever fragment comes first.
    let door_only = || {
        let mut s = Scene::default();
        s.raw("open", "ship", "F2", "Open", "F2", &[rot("leaf", R1)]);
        s.raw("shut", "ship", "F2", "Close", "F2", &[rot("leaf", REST)]);
        s
    };
    let mesh = || gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }]));
    let mut reference = door_only();
    reference.place_glb("A", "a.cgf", "a.glb", mesh(), false);
    let (pack, _) = reference.model(true).unwrap();
    let want = objects(&pack, "interior/0:deck0/0:A")[0].clone();
    for other_first in [true, false] {
        let mut s = if other_first { Scene::default() } else { door_only() };
        s.raw("lone", "ship", "F1", "Open", "F1", &[rot("leaf", R2)]);
        if other_first {
            s.raw("open", "ship", "F2", "Open", "F2", &[rot("leaf", R1)]);
            s.raw("shut", "ship", "F2", "Close", "F2", &[rot("leaf", REST)]);
        }
        s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
        let (pack, model) = s.model(true).unwrap();
        let f2 = pack.apertures.iter().position(|a| a.id == "ship/F2").unwrap();
        let f1 = pack.apertures.iter().position(|a| a.id == "ship/F1").unwrap();
        assert!(model.doors[model.aperture_unit[f1].unwrap()].is_none(), "F1 is other");
        assert!(door_of(&pack, &model, "ship/F2").open_ticks > 0);
        let o = objects(&pack, "interior/0:deck0/0:A")[0];
        assert_eq!(o.aperture, Some(f2 as u32), "other first: {other_first}");
        assert_eq!((&o.triangles, &o.open_triangles), (&want.triangles, &want.open_triangles), "other first: {other_first}");
    }
}

#[test]
fn an_instance_door_the_landing_gear_also_moves_is_refused() {
    // Astra finding 4, Kimi finding 1: the untargeted landing gear clip poses every rig it binds (`AppliesTo`,
    // `SCVehicle.cpp:95`; `RestOnLandingGear`, `:930`), an instance door included: the gear turns the door's `arm` and the
    // door its `leaf` below it, so the leaf's pose depends on both (implementation note i18). Refused on a vehicle; `other`
    // and listed in an environment.
    let mut s = Scene::default();
    s.raw("d_open", "d.cgf", "F", "Open", "F", &[rot("leaf", R1)]);
    s.raw("d_shut", "d.cgf", "F", "Close", "F", &[rot("leaf", REST)]);
    s.raw("gear", "ship", "Landing_Gear", "Compress", "G", &[rot("arm", R2)]);
    let mesh = gltf(json!([{ "name": "arm", "translation": [0, 1, 0], "children": [1] }, { "name": "leaf", "translation": [0, 1, 0], "extras": boxed() }]));
    s.place_glb("D", "d.cgf", "d.glb", mesh, true);
    let e = error(&s, true);
    assert!(e.contains("interior/0:deck0/0:D/1:leaf#0") && e.contains("ship/Landing_Gear and interior/0:deck0/0:D;"), "{e}");
    let (pack, model) = s.model(false).unwrap();
    let a = pack.apertures.iter().position(|a| a.id == "interior/0:deck0/0:D").unwrap();
    assert!(model.doors[model.aperture_unit[a].unwrap()].is_none(), "written other");
}

#[test]
fn a_fragment_speed_matches_its_clip_name_whatever_the_case() {
    // Astra finding 6: the importer compares the fragment's animation names with the clip's as `FString`s (case-insensitive)
    // and takes every matching finite speed in order (`SCAnimImporter.cpp:108`). Clip `Hatch` opens at +1 and its Close
    // entry names `hatch` at −1: a reversible shared clip that closes, not an inert one.
    for close_animations in [json!([{ "name": "hatch", "speed": -1.0 }]), json!([{ "name": "Hatch", "speed": 1.0 }, { "name": "HATCH", "speed": -1.0 }])] {
        let mut s = Scene::default();
        let fragments = json!([{ "fragment": "F", "frag_tags": ["Open"], "scopes": ["F"], "guid": "o", "animations": [{ "name": "Hatch", "speed": 1.0 }] },
            { "fragment": "F", "frag_tags": ["Close"], "scopes": ["F"], "guid": "c", "animations": close_animations }]);
        let side = json!({ "fps": 30, "frame_count": 30, "owner_entity": "d.cgf", "fragments": fragments,
            "bones": { bucket("leaf"): rot("leaf", R1) } });
        s.files.insert("Hatch.json".into(), side.to_string().into_bytes());
        s.animations.push(json!({ "name": "Hatch", "owner_entity": "d.cgf", "sidecar": "Hatch.json", "fragments": fragments }));
        s.place_glb("D", "d.cgf", "d.glb", gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }])), true);
        let (pack, model) = s.model(true).unwrap();
        let d = door_of(&pack, &model, "interior/0:deck0/0:D");
        assert_eq!((d.close_mode, d.playable, d.close_ticks), (CloseMode::ReversibleShared, uc_pack::interior::playable::BOTH, 60));
    }
}

#[test]
fn a_root_door_rig_is_the_rig_the_runtime_makes_its_door() {
    // Kimi finding 2: free rig A owns only an Open clip of the root's fragment F; the root's own Open and Close clips of F
    // bind no rig. `CollectDoors` makes (A, F) a door (an Open on A, a Close on F), and `PlayFragmentAt` opens A with its own
    // clip and finds no Close for it: one row holds this door with no playable close.
    let mut s = Scene::default();
    s.raw("a_open", "a.cgf", "F", "Open", "F", &[rot("leaf", R1)]);
    s.raw("open", "ship", "F", "Open", "F", &[rot("elsewhere", R1)]);
    s.raw("shut", "ship", "F", "Close", "F", &[rot("elsewhere", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }])), false);
    let (pack, model) = s.model(true).unwrap();
    let d = door_of(&pack, &model, "ship/F");
    assert_eq!((d.close_mode, d.playable, d.open_ticks), (CloseMode::None, uc_pack::interior::playable::OPEN, 60));
    let f = pack.apertures.iter().position(|a| a.id == "ship/F").unwrap() as u32;
    let o = objects(&pack, "interior/0:deck0/0:A")[0];
    assert_eq!(o.aperture, Some(f));
    assert_ne!(o.open_triangles.as_ref(), Some(&o.triangles));
}

#[test]
fn a_record_door_without_a_close_option_rests_at_its_bind_pose() {
    // Kimi finding 4: a record-backed door, initially closed, whose Close entry has weight 0: `ApplyDoorRestPoses` finds no
    // option for the close call and leaves the rig at its bind pose (`SCExploration.cpp:215`), which is its closed
    // endpoint, not the open clip's first key (R1 here). A record-less door keeps the declared closed endpoint (r38-a3).
    let mesh = || gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }]));
    let scene = |door: bool, clips: bool| {
        let mut s = Scene::default();
        if clips {
            s.raw("open", "d.cgf", "F", "Open", "F", &[json!({ "source_node_name": "leaf", "source_skeleton_path": "door.cga",
                "has_position": false, "has_rotation": true, "rotation": [R1, R2] })]);
            s.raw("shut", "d.cgf", "F", "Close", "F", &[rot("leaf", REST)]);
            s.animations[1]["fragments"][0]["option_weight"] = 0.into();
            let mut side: J = serde_json::from_slice(&s.files["shut.json"]).unwrap();
            side["fragments"][0]["option_weight"] = 0.into();
            s.files.insert("shut.json".into(), side.to_string().into_bytes());
        }
        s.place_glb("D", "d.cgf", "d.glb", mesh(), door);
        s
    };
    let (pack, _) = scene(false, false).model(true).unwrap();
    let bind = objects(&pack, "interior/0:deck0/0:D")[0].triangles.clone();
    let (pack, model) = scene(true, true).model(true).unwrap();
    let d = door_of(&pack, &model, "interior/0:deck0/0:D");
    assert_eq!((d.close_mode, d.has_record), (CloseMode::None, true));
    let o = objects(&pack, "interior/0:deck0/0:D")[0];
    assert_eq!(o.triangles, bind);
    assert_ne!(o.open_triangles.as_ref(), Some(&bind));
    let (pack, _) = scene(false, true).model(true).unwrap();
    assert_ne!(objects(&pack, "interior/0:deck0/0:D")[0].triangles, bind, "record-less: the open clip's start");
}

#[test]
fn a_part_that_only_opens_closes_by_that_clip_in_reverse() {
    // Part R brings an Open of F, no Close and no record, and the game sets the time of the clip's layer itself. It is the
    // door that the same clip as a transition makes: closed at the clip's first frame (R1, not the bind pose), whether or
    // not part O closes in F.
    let scene = |timed: bool, other: bool| {
        let mesh = || gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }]));
        let mut s = Scene::default();
        s.raw("open", "r.cgf", "F", "Open", "F", &[json!({ "source_node_name": "leaf", "source_skeleton_path": "door.cga",
            "has_position": false, "has_rotation": true, "rotation": [R1, R2] })]);
        if timed {
            s.timed_by_the_game();
        }
        s.place_glb("R", "r.cgf", "r.glb", mesh(), false);
        if other {
            s.raw("o_open", "o.cgf", "F", "Open", "F", &[rot("leaf", R1)]);
            s.raw("o_shut", "o.cgf", "F", "Close", "F", &[rot("leaf", REST)]);
            s.place_glb("O", "o.cgf", "o.glb", mesh(), false);
        }
        s
    };
    let r = "interior/0:deck0/0:R";
    let mut transition = scene(false, false);
    transition.placements[0]["door"] = json!({ "transition_tag": "Open", "animation_speed": 1.0, "is_locked": false, "is_opened": false });
    let (pack, _) = transition.model(true).unwrap();
    let want = objects(&pack, r)[0].clone();
    assert_ne!(want.open_triangles.as_ref(), Some(&want.triangles));
    for other in [false, true] {
        let (pack, model) = scene(true, other).model(true).unwrap_or_else(|e| panic!("another part closes: {other}: {e:#}"));
        let d = door_of(&pack, &model, r);
        assert_eq!((d.close_mode, d.playable), (CloseMode::Reversed, uc_pack::interior::playable::BOTH), "{other}");
        assert_eq!((d.open_ticks, d.close_ticks), (60, 60), "{other}");
        let o = objects(&pack, r)[0];
        assert_eq!((&o.triangles, &o.open_triangles), (&want.triangles, &want.open_triangles), "{other}");
        assert!(!model.bind_deviation.contains_key(&o.aperture.unwrap()), "the runtime rests it at the first frame too");
        // An Open that the game does not time is no door, whatever O has.
        let (pack, model) = scene(false, other).model(true).unwrap();
        assert!(model.interactions.iter().all(|i| model.rigs[i.rig].id != r), "{other}");
        assert!(pack.apertures.iter().all(|a| a.id != r), "{other}");
    }
    // The vehicle's Close is for R too: it closes by that.
    let mut s = scene(true, false);
    s.raw("shut", "ship", "F", "Close", "F", &[rot("leaf", REST)]);
    let (pack, model) = s.model(true).unwrap();
    assert_eq!(door_of(&pack, &model, r).close_mode, CloseMode::Forward);
}

#[test]
fn a_part_without_a_record_is_the_door_that_its_interactions_make() {
    let mesh = || gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }]));
    let turn = || json!({ "source_node_name": "leaf", "source_skeleton_path": "door.cga", "has_position": false, "has_rotation": true, "rotation": [R1, R2] });
    // Each part is a door by an aperture of its own, for `fragment`, and closes by `mode`.
    let check = |s: &Scene, parts: &[&str], fragment: &str, mode: CloseMode| {
        let (pack, model) = s.model(true).unwrap_or_else(|e| panic!("{parts:?}: {e:#}"));
        for part in parts {
            assert_eq!(door_of(&pack, &model, part).close_mode, mode, "{part}");
            assert_eq!(model.units[model.instance_unit[*part]].fragment, fragment, "{part}");
            let a = pack.apertures.iter().position(|a| a.id == *part).unwrap();
            assert_eq!(pack.apertures[a].open_tag.as_deref(), Some("Open"), "{part}");
            assert_eq!(pack.apertures[a].close_tag.as_deref(), (mode == CloseMode::Forward).then_some("Close"), "{part}");
            let o = objects(&pack, part)[0];
            assert_eq!(o.aperture, Some(a as u32), "{part}");
            assert_ne!(o.open_triangles.as_ref(), Some(&o.triangles), "{part}");
        }
    };
    let (a, b) = ("interior/0:deck0/0:A", "interior/0:deck0/1:B");
    // Two parts share an Open that the game times itself; it has no owner.
    let mut s = Scene::default();
    s.raw("open", "a.cgf", "F", "Open", "F", &[turn()]);
    s.timed_by_the_game();
    s.brought_by(&["a.cgf", "b.cgf"]);
    s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
    s.place_glb("B", "b.cgf", "b.glb", mesh(), false);
    check(&s, &[a, b], "F", CloseMode::Reversed);
    // A mount's, by the ports of both: its owner is the first part's name.
    let mut s = Scene::default();
    s.raw("open", "part_a", "F", "Open", "F", &[turn()]);
    s.timed_by_the_game();
    s.edit_clip(|clip| clip["receiver_port_paths"] = json!([["port_a"], ["port_b"]]));
    s.files.insert("part.glb".into(), mesh());
    for side in ["a", "b"] {
        s.children.push(json!({ "entity_name": format!("part_{side}"), "parent_entity_name": "ship", "port_path": [format!("port_{side}")], "mesh_asset": "part.glb" }));
    }
    check(&s, &["child/0:part_a", "child/1:part_b"], "F", CloseMode::Reversed);
    // The part's own Open, not timed by the game, and only the vehicle's Close.
    let mut s = Scene::default();
    s.raw("open", "a.cgf", "F", "Open", "F", &[turn()]);
    s.raw("shut", "ship", "F", "Close", "F", &[rot("leaf", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
    check(&s, &[a], "F", CloseMode::Forward);
    // A clip whose first Open is another fragment's, which the game does not time or never chooses.
    for first in [json!({}), json!({ "scopes": [] }), json!({ "when_tags": ["AI"] })] {
        let mut s = Scene::default();
        s.raw("open", "a.cgf", "F", "Open", "F", &[turn()]);
        s.timed_by_the_game();
        s.edit_clip(|clip| {
            let mut other = json!({ "fragment": "Other", "frag_tags": ["Open"], "scopes": ["Other"], "guid": "other", "animations": [{ "name": "open" }], "option_weight": 1 });
            other.as_object_mut().unwrap().extend(first.as_object().unwrap().clone());
            clip["fragments"].as_array_mut().unwrap().insert(0, other);
        });
        s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
        check(&s, &[a], "F", CloseMode::Reversed);
    }
    // A fragment that the root's own door holds: the part is a rig of that door, whoever's clips it plays.
    let mut s = Scene::default();
    for owner in ["ship", "a.cgf"] {
        s.raw(&format!("{owner}_open"), owner, "F", "Open", "F", &[turn()]);
        s.raw(&format!("{owner}_shut"), owner, "F", "Close", "F", &[rot("leaf", REST)]);
    }
    s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
    let (pack, model) = s.model(true).unwrap();
    assert_eq!(pack.apertures.iter().map(|a| a.id.as_str()).collect::<Vec<_>>(), ["ship/F"]);
    assert_eq!(door_of(&pack, &model, "ship/F").bakes.keys().collect::<Vec<_>>(), [a]);
}

// ---- Confirmation round (Astra) ----

/// Door D (a record, its clips turning `leaf`) on a mesh whose `base` holds two sibling branches, `leaf` and `bracket`
/// (each with collision when `boxed`), and the landing gear turning `bracket`.
fn door_and_geared_bracket(bracket_collision: bool) -> Scene {
    let mut s = Scene::default();
    s.raw("d_open", "d.cgf", "F", "Open", "F", &[rot("leaf", R1)]);
    s.raw("d_shut", "d.cgf", "F", "Close", "F", &[rot("leaf", REST)]);
    s.raw("gear", "ship", "Landing_Gear", "Compress", "G", &[rot("bracket", R2)]);
    let mut bracket = json!({ "name": "bracket", "translation": [3, 0, 0] });
    if bracket_collision {
        bracket["extras"] = boxed();
    }
    let mesh = json!([{ "name": "base", "children": [1, 2] }, { "name": "leaf", "translation": [0, 1, 0], "extras": boxed() }, bracket]);
    s.files.insert("d.glb".into(), gltf(mesh));
    s.children.push(json!({ "entity_name": "D", "parent_entity_name": "ship", "cgf_path": "d.cgf", "mesh_asset": "d.glb", "door": record() }));
    s
}

#[test]
fn the_door_and_the_gear_on_sibling_branches_move_their_own_objects() {
    // Astra finding 1 (a): the door turns the leaf, the gear the bracket beside it. Each object is moved by one aperture
    // and rides it: accepted, the bracket on the gear (as the runtime poses it, `AppliesTo`).
    let (pack, _) = door_and_geared_bracket(true).model(true).unwrap();
    let id = |a: &str| pack.apertures.iter().position(|x| x.id == a).map(|a| a as u32);
    let objects = objects(&pack, "child/0:D");
    let on = |node: &str| objects.iter().find(|o| o.id.contains(node)).unwrap();
    assert_eq!(on(":leaf#").aperture, id("child/0:D"));
    assert_eq!(on(":bracket#").aperture, id("ship/Landing_Gear"));
    assert_ne!(on(":bracket#").open_triangles.as_ref(), Some(&on(":bracket#").triangles));
}

#[test]
fn a_door_hung_on_a_geared_bracket_moves_with_the_gear() {
    // Astra finding 1 (b): the bracket is bare and the gear turns it; door C hangs on it, so C's collision moves with the
    // gear and its own door: refused by name (implementation note i18).
    let mut s = door_and_geared_bracket(false);
    s.raw("c_open", "c.cgf", "C", "Open", "C", &[rot("flap", R2)]);
    s.raw("c_shut", "c.cgf", "C", "Close", "C", &[rot("flap", REST)]);
    s.files.insert("c.glb".into(), gltf(json!([{ "name": "flap", "extras": boxed() }])));
    s.children.push(json!({ "entity_name": "C", "parent_entity_name": "D", "parent_node_name": "bracket", "cgf_path": "c.cgf", "mesh_asset": "c.glb", "door": record() }));
    let e = error(&s, true);
    assert!(e.contains("child/1:C/0:flap#0") && e.contains("ship/Landing_Gear") && e.contains("child/1:C"), "{e}");
}

#[test]
fn a_gear_track_the_importer_discards_moves_nothing() {
    // Astra finding 2: the gear clip has a bucket for the door's leaf whose only variant has both channels disabled: the
    // importer keeps no track there (`SCAnimImporter.cpp:217`), so the gear does not move the leaf and prep accepts the
    // door, whose leaf only the door moves.
    let mut s = Scene::default();
    s.raw("d_open", "d.cgf", "F", "Open", "F", &[rot("leaf", R1)]);
    s.raw("d_shut", "d.cgf", "F", "Close", "F", &[rot("leaf", REST)]);
    let mut disabled = rot("leaf", R2);
    disabled["has_rotation"] = false.into();
    s.raw("gear", "ship", "Landing_Gear", "Compress", "G", &[disabled]);
    let mesh = gltf(json!([{ "name": "leaf", "translation": [0, 1, 0], "extras": boxed() }]));
    s.place_glb("D", "d.cgf", "d.glb", mesh, true);
    let (pack, _) = s.model(true).unwrap();
    let d = pack.apertures.iter().position(|a| a.id == "interior/0:deck0/0:D").map(|a| a as u32);
    assert_eq!(objects(&pack, "interior/0:deck0/0:D")[0].aperture, d);
}

#[test]
fn a_parts_gear_clip_moves_that_part_only() {
    // The vehicle's gear clip turns `leg` on every part; a wing brings one of its own for the same node, by its owner or
    // as a clip that only parts bring. The wing takes both, the other part the vehicle's alone (`AppliesTo`).
    let scene = |wing: Option<bool>| {
        let mut s = Scene::default();
        s.raw("gear", "ship", "Landing_Gear", "Compress", "G", &[rot("leg", R1)]);
        if let Some(shared) = wing {
            s.raw("wing", "wing.cgf", "Landing_Gear", "Compress", "W", &[rot("leg", R2)]);
            if shared {
                s.brought_by(&["wing.cgf"]);
            }
        }
        let mesh = || gltf(json!([{ "name": "leg", "translation": [0, 1, 0], "extras": boxed() }]));
        s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
        s.place_glb("W", "wing.cgf", "wing.glb", mesh(), false);
        let (pack, _) = s.model(true).unwrap();
        ["interior/0:deck0/0:A", "interior/0:deck0/1:W"].map(|id| objects(&pack, id)[0].open_triangles.clone().unwrap())
    };
    let [other, wing] = scene(None);
    for shared in [false, true] {
        let [other_now, wing_now] = scene(Some(shared));
        assert_eq!(other_now, other);
        assert_ne!(wing_now, wing);
    }
}

#[test]
fn a_clip_that_only_parts_bring_is_no_door_clip_of_the_root() {
    // The root's own clip opens F; a dashboard brings a Close of F for itself. The root's aperture has no Close by it.
    let mut s = Scene::default();
    s.raw("open", "ship", "F", "Open", "F", &[rot("leaf", R1)]);
    s.raw("dash", "dash.cgf", "F", "Close", "F", &[rot("leaf", R2)]);
    s.brought_by(&["dash.cgf"]);
    s.place_glb("A", "a.cgf", "a.glb", leaf_and_light(), false);
    let (pack, _) = s.model(true).unwrap();
    let door = pack.apertures.iter().position(|a| a.id == "ship/F").unwrap();
    assert_eq!(pack.apertures[door].close_tag, None);
    let leaf = objects(&pack, "interior/0:deck0/0:A")[0];
    assert_eq!(leaf.aperture, Some(door as u32));
    let mut rest = Scene::default();
    rest.place_glb("A", "a.cgf", "a.glb", leaf_and_light(), false);
    let (bare, _) = rest.model(true).unwrap();
    assert_eq!(leaf.triangles, objects(&bare, "interior/0:deck0/0:A")[0].triangles);
}

#[test]
fn a_root_door_whose_rigs_pose_their_own_and_attached_collision_agrees() {
    // Astra finding 3: root door F qualifies on rig A, whose 30-frame clip turns its collision leaf, and rig B, whose
    // 30-frame clip turns a bare slider carrying placement C's collision. Both complete in 60 ticks once the attachment is
    // resolved before the rigs' agreement is checked (before: 60 against 0, refused).
    let mut s = Scene::default();
    s.raw("open_a", "ship", "F", "Open", "F", &[rot("leaf_a", R1), rot("slider", R1)]);
    s.raw("shut_a", "ship", "F", "Close", "F", &[rot("leaf_a", REST), rot("slider", REST)]);
    s.place_glb("A", "a.cgf", "a.glb", gltf(json!([{ "name": "leaf_a", "translation": [0, 1, 0], "extras": boxed() }])), false);
    s.place_glb("B", "b.cgf", "b.glb", gltf(json!([{ "name": "frame", "children": [1] }, { "name": "slider", "translation": [0, 1, 0] }])), false);
    s.place_glb("C", "c.cgf", "c.glb", gltf(json!([{ "name": "flap", "extras": boxed() }])), false);
    s.placements[2]["parent_attachment"] = json!({ "parent_entity_id": "B", "attachment_target": "slider",
        "offset_rotation": [1, 0, 0, 0], "offset_scale": [1, 1, 1], "offset_position": [0, 0, 0] });
    let (pack, model) = s.model(true).unwrap();
    let d = door_of(&pack, &model, "ship/F");
    assert_eq!(d.qualifying.len(), 2);
    assert_eq!((d.open_ticks, d.open_play_ticks, d.close_ticks, d.close_play_ticks), (60, 60, 60, 60));
}

#[test]
fn a_fixed_other_aperture_never_takes_a_moving_doors_descendant() {
    // Astra finding 4: the root door F2 turns `arm`; the Open-only fragment F1 (`other`) keys only `leaf` below it. The
    // leaf keeps F2, its moving owner, with F1 held at its initial transform: the object rides F2 with F2's endpoints.
    let mesh = || gltf(json!([{ "name": "arm", "translation": [0, 1, 0], "children": [1] }, { "name": "leaf", "translation": [0, 1, 0], "extras": boxed() }]));
    let door = |s: &mut Scene| {
        s.raw("open", "ship", "F2", "Open", "F2", &[rot("arm", R1)]);
        s.raw("shut", "ship", "F2", "Close", "F2", &[rot("arm", REST)]);
    };
    let mut reference = Scene::default();
    door(&mut reference);
    reference.place_glb("A", "a.cgf", "a.glb", mesh(), false);
    let (pack, _) = reference.model(true).unwrap();
    let want = objects(&pack, "interior/0:deck0/0:A")[0].clone();
    for other_first in [true, false] {
        let mut s = Scene::default();
        if !other_first {
            door(&mut s);
        }
        s.raw("lone", "ship", "F1", "Open", "F1", &[rot("leaf", R2)]);
        if other_first {
            door(&mut s);
        }
        s.place_glb("A", "a.cgf", "a.glb", mesh(), false);
        let (pack, _) = s.model(true).unwrap();
        let f2 = pack.apertures.iter().position(|a| a.id == "ship/F2").unwrap() as u32;
        let o = objects(&pack, "interior/0:deck0/0:A")[0];
        assert_eq!(o.aperture, Some(f2), "other first: {other_first}");
        assert_eq!((&o.triangles, &o.open_triangles), (&want.triangles, &want.open_triangles), "other first: {other_first}");
    }
}
