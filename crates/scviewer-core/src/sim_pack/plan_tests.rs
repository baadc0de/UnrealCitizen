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

/// A rig R (node `leaf`, no door record, no clips of its own) that plays clips of `x.cgf` for fragments F1 and F2, each
/// with an Open and a Close clip keying `leaf`.
fn two_fragments() -> Scene {
    let mut s = Scene::default();
    for f in ["F1", "F2"] {
        s.clip(&format!("{f}_open"), "x.cgf", f, "Open", &format!("{f}o"), &[("leaf", &[("x.cga", R1)])]);
        s.clip(&format!("{f}_close"), "x.cgf", f, "Close", &format!("{f}c"), &[("leaf", &[("x.cga", REST)])]);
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
fn an_endpoint_keying_collision_the_other_leaves_is_refused() {
    // Terra finding 5: a two-clip door whose open clip keys only `light` (no collision) and whose close clip keys `leaf`:
    // the runtime holds finished playbacks (`EvaluateClips`), so `leaf`'s pose after a close and an open depends on
    // history; one aperture's two endpoints cannot carry it. Refused for an instance door and a root door.
    let mesh = || gltf(json!([{ "name": "leaf", "translation": [0, 2, 0], "extras": boxed() }, { "name": "light" }]));
    let e = format!("{:#}", door_endpoints(mesh(), &[rot("light", R1)], &[rot("leaf", R1)]).unwrap_err());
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
