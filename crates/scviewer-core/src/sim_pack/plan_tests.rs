//! The contact writer's door plan on synthetic decomposed scenes (no archive), review round 1 of WP-F8 PR 1 (Terra):
//! a root fragment door whose two qualifying rigs play their own clips on their own bones bakes each rig from its own
//! outcome (finding 1); two clips of one outcome keying one channel from different source skeletons are bound to the
//! receiving rig clip by clip before the later one layers over the earlier (finding 2); and every runtime door
//! interaction is accounted for by a unit, a rig with a second door fragment refused on a vehicle and written `other`
//! and listed in an environment (finding 4).
use super::*;
use serde_json::json;

/// A one-node GLB (`box.gltf.json`, the node renamed): a box and an interaction sphere at y = 2 m.
fn glb(node: &str) -> Vec<u8> {
    let gltf = include_str!("../../tests/fixtures/box.gltf.json").replace("\"name\":\"deck\"", &format!("\"name\":\"{node}\""));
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
}
impl Scene {
    /// A 30-frame, 30 fps clip owned by `owner`, one fragment entry, keying `bones`: `(node, [(source path, end rotation)])`.
    fn clip(&mut self, name: &str, owner: &str, fragment: &str, tag: &str, guid: &str, bones: &[(&str, Variants)]) {
        let fragments = json!([{ "fragment": fragment, "frag_tags": [tag], "scopes": [fragment], "guid": guid,
            "animations": [{ "name": name }], "option_weight": 1 }]);
        let mut map = serde_json::Map::new();
        for (i, (node, variants)) in bones.iter().enumerate() {
            let v: Vec<J> = variants
                .iter()
                .map(|(source, end)| json!({ "source_node_name": node, "source_skeleton_path": source, "has_position": false,
                    "has_rotation": true, "rotation": [REST, end] }))
                .collect();
            map.insert(format!("0x{i}"), J::Array(v));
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
            "children": [],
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
