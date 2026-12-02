//! `scenario-verify` on synthetic packs (WP-F10 §8): a valid record passes; every substitution the brief names fails.
use super::*;
use uc_pack::{Pack, Pose, Transform};

fn fixture<T: serde::de::DeserializeOwned>(name: &str) -> T {
    let path = Path::new(env!("CARGO_MANIFEST_DIR")).join("../uc-pack/fixtures").join(name);
    serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap()
}
fn hangar() -> Pack {
    let mut p: Pack = fixture("platform.json");
    p.poses.push(Pose {
        id: "interior/0:a1/pad-guid".into(),
        kind: PoseKind::Pad,
        initial: Transform { origin: [0; 3], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] },
        motion: None,
        dimensions_mm: Some([30_000, 30_000, 10_000]),
    });
    p
}
fn section(id: &str, body: Body) -> Section {
    Section::new(id, body)
}
/// A ship's pack as the writer publishes it (WP-F6 §3.2): its vehicle, flight and quantum sections under one id.
fn ship() -> Bundle {
    Bundle {
        sections: vec![
            section("ship", Body::Vehicle(fixture("vehicle.json"))),
            section("ship", Body::Flight(fixture("flight.json"))),
            section("ship", Body::Quantum(fixture("quantum.json"))),
        ],
    }
}
/// Write a pack under `Content/` and return its digest.
fn write(content: &Path, rel: &str, b: &Bundle) -> String {
    let path = content.join(rel);
    std::fs::create_dir_all(path.parent().unwrap()).unwrap();
    let bytes = b.encode().unwrap();
    std::fs::write(&path, &bytes).unwrap();
    Bundle::decode(&bytes).unwrap().1.to_hex().to_string()
}

struct Case {
    dir: PathBuf,
    record: serde_json::Value,
}
impl Case {
    fn content(&self) -> PathBuf {
        self.dir.join("Content")
    }
    fn verify(&self, scenario: &str) -> Vec<String> {
        self.verify_route(scenario, Some("route"))
    }
    /// With the expected route name as the caller reads it from the route file (`--route-name`).
    fn verify_route(&self, scenario: &str, route_name: Option<&str>) -> Vec<String> {
        let record: Record = serde_json::from_value(self.record.clone()).unwrap();
        verify(scenario, route_name, &record, &self.content())
    }
}
impl Drop for Case {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.dir);
    }
}

/// Scenario `a`: the world, the station and hangar environments (definition spellings differ in case from the
/// route's), one ship; the ship placed on the hangar's pad as the pilot.
fn case(tag: &str) -> Case {
    let dir = std::env::temp_dir().join(format!("scenario-verify-{tag}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let content = dir.join("Content");
    let world = Bundle::single("route", Body::World(fixture("world.json")));
    let station = Bundle::single("env/station.socpak", Body::Environment(fixture("platform.json")));
    let hangar = Bundle::single("env/hangar.socpak", Body::Environment(hangar()));
    let ship = ship();
    let dw = write(&content, "SCPacks/a/world.ucpack", &world);
    let ds = write(&content, "SCPacks/a/env-0.ucpack", &station);
    let dh = write(&content, "SCPacks/a/env-1.ucpack", &hangar);
    let dv = write(&content, "SCPacks/a/vehicle-0.ucpack", &ship);
    let bundle = Bundle::merge([world, station, hangar, ship]).unwrap();
    let db = write(&content, "SCPacks/a/bundle.ucpack", &bundle);
    let record = serde_json::json!({
        "format": 35,
        "scenario": "a",
        "environments": [
            { "source": "Env/Station.socpak", "pack": "SCPacks/a/env-0.ucpack", "pack_digest": ds },
            { "source": "env/hangar.socpak", "pack": "SCPacks/a/env-1.ucpack", "pack_digest": dh }
        ],
        "vehicles": [ { "record": "ship", "pack": "SCPacks/a/vehicle-0.ucpack", "pack_digest": dv } ],
        "world": { "pack": "SCPacks/a/world.ucpack", "pack_digest": dw },
        "bundle": { "pack": "SCPacks/a/bundle.ucpack", "digest": db, "inputs": [dw, ds, dh, dv] },
        "placements": [ { "id": 0, "vehicle": "SHIP", "vehicle_index": 0, "landing_area": "pad-guid",
            "environment_index": 1, "pad": "interior/0:a1/pad-guid", "pilot": true } ]
    });
    Case { dir, record }
}
fn refused(c: &Case, scenario: &str, needle: &str) {
    let f = c.verify(scenario);
    assert!(f.iter().any(|l| l.contains(needle)), "expected {needle:?} in {f:#?}");
}

#[test]
fn a_valid_record_passes() {
    let c = case("valid");
    assert_eq!(c.verify("a"), Vec::<String>::new());
}

#[test]
fn identity_and_paths_are_bound_to_the_requested_scenario() {
    let c = case("id");
    refused(&c, "b", "not the requested");
    let mut c = case("path");
    c.record["vehicles"][0]["pack"] = "SCPacks/b/vehicle-0.ucpack".into();
    refused(&c, "a", "vehicles[0].pack");
    let mut c = case("bundle-world");
    c.record["world"] = serde_json::Value::Null;
    refused(&c, "a", "exactly when it has a world");
}

#[test]
fn the_world_section_is_the_routes_by_name() {
    // A world pack whose section was renamed, rebuilt with the bundle and every digest recorded consistently: only the
    // name binding can refuse it (WP-F10 §4: the world section's id is the route's `name`).
    let mut c = case("renamed");
    let world = Bundle::single("renamed", Body::World(fixture("world.json")));
    let dw = write(&c.content(), "SCPacks/a/world.ucpack", &world);
    let station = Bundle::single("env/station.socpak", Body::Environment(fixture("platform.json")));
    let hangar = Bundle::single("env/hangar.socpak", Body::Environment(hangar()));
    let ship = ship();
    let db = write(&c.content(), "SCPacks/a/bundle.ucpack", &Bundle::merge([world, station, hangar, ship]).unwrap());
    c.record["world"]["pack_digest"] = dw.clone().into();
    c.record["bundle"]["digest"] = db.into();
    c.record["bundle"]["inputs"][0] = dw.into();
    refused(&c, "a", "the world section is \"renamed\", the route's name is \"route\"");
    // The same pack passes only against a route of that name (the comparison is exact).
    assert_eq!(c.verify_route("a", Some("renamed")), Vec::<String>::new());
    let c = case("route-case");
    let f = c.verify_route("a", Some("Route"));
    assert!(f.iter().any(|l| l.contains("the route's name is \"Route\"")), "{f:#?}");
    // A record with a world needs the route's name; one without a world takes none.
    let c = case("no-name");
    let f = c.verify_route("a", None);
    assert!(f.iter().any(|l| l.contains("no route name was given")), "{f:#?}");
    let mut c = case("no-world");
    c.record["world"] = serde_json::Value::Null;
    c.record["bundle"] = serde_json::Value::Null;
    c.record["placements"] = serde_json::json!([]);
    let f = c.verify_route("a", Some("route"));
    assert!(f.iter().any(|l| l.contains("has no world")), "{f:#?}");
}

#[test]
fn packs_must_exist_decode_and_match_their_digests() {
    let c = case("missing");
    std::fs::remove_file(c.content().join("SCPacks/a/env-0.ucpack")).unwrap();
    refused(&c, "a", "is missing");
    let c = case("corrupt");
    let p = c.content().join("SCPacks/a/env-0.ucpack");
    let mut bytes = std::fs::read(&p).unwrap();
    let n = bytes.len();
    bytes[n - 1] ^= 1;
    std::fs::write(&p, bytes).unwrap();
    refused(&c, "a", "does not decode");
    // A valid pack substituted for another: the hangar's pack in the station's place.
    let c = case("substituted");
    std::fs::copy(c.content().join("SCPacks/a/env-1.ucpack"), c.content().join("SCPacks/a/env-0.ucpack")).unwrap();
    refused(&c, "a", "environments[0]: SCPacks/a/env-0.ucpack has digest");
}

#[test]
fn each_input_has_exactly_its_sections() {
    // The ship pack with an extra section, its digest recorded consistently, so only the content check can refuse it.
    let mut c = case("extra");
    let mut extra = ship();
    extra.sections.push(section("other", Body::Flight(fixture("flight.json"))));
    let d = write(&c.content(), "SCPacks/a/vehicle-0.ucpack", &extra);
    c.record["vehicles"][0]["pack_digest"] = d.into();
    refused(&c, "a", "expected exactly the vehicle, flight and quantum sections");
    // WP-F6 §3.2 (review r5, finding 3): a vehicle pack without its quantum section (the pre-WP-F6 two-section pack),
    // with its quantum section under another id, and with two quantum sections are each refused, the message naming
    // the pack and the sections found.
    let mut without = ship();
    without.sections.pop();
    let mut elsewhere = ship();
    elsewhere.sections[2].id = "other".into();
    let mut twice = ship();
    twice.sections.push(section("other", Body::Quantum(fixture("quantum.json"))));
    for (tag, pack, found) in [
        ("no-quantum", without, r#"found ["vehicle ship", "flight ship"]"#),
        ("other-quantum", elsewhere, r#"found ["vehicle ship", "flight ship", "quantum other"]"#),
        ("two-quantum", twice, r#"found ["vehicle ship", "flight ship", "quantum other", "quantum ship"]"#),
    ] {
        let mut c = case(tag);
        let d = write(&c.content(), "SCPacks/a/vehicle-0.ucpack", &pack);
        c.record["vehicles"][0]["pack_digest"] = d.into();
        let f = c.verify("a");
        let line = f.iter().find(|l| l.starts_with("vehicles[0] (SCPacks/a/vehicle-0.ucpack): expected exactly the vehicle, flight and quantum sections \"ship\""));
        let line = line.unwrap_or_else(|| panic!("{tag}: {f:#?}"));
        assert!(line.contains(found), "{tag}: {line}");
        println!("{tag}: {line}");
    }
    // An environment pack named by the definition's spelling instead of the route's.
    let mut c = case("misnamed");
    let station = Bundle::single("Env/Station.socpak", Body::Environment(fixture("platform.json")));
    let d = write(&c.content(), "SCPacks/a/env-0.ucpack", &station);
    c.record["environments"][0]["pack_digest"] = d.into();
    refused(&c, "a", "expected one environment section \"env/station.socpak\"");
}

#[test]
fn the_bundle_is_its_inputs_in_order() {
    // Inputs reordered in the record.
    let mut c = case("reordered");
    let inputs = c.record["bundle"]["inputs"].as_array().unwrap().clone();
    c.record["bundle"]["inputs"] = serde_json::json!([inputs[0], inputs[2], inputs[1], inputs[3]]);
    refused(&c, "a", "bundle.inputs are");
    // A bundle with one input dropped, its digest recorded consistently.
    let mut c = case("dropped");
    let world = Bundle::single("route", Body::World(fixture("world.json")));
    let station = Bundle::single("env/station.socpak", Body::Environment(fixture("platform.json")));
    let hangar = Bundle::single("env/hangar.socpak", Body::Environment(hangar()));
    let short = Bundle::merge([world, station, hangar]).unwrap();
    let d = write(&c.content(), "SCPacks/a/bundle.ucpack", &short);
    c.record["bundle"]["digest"] = d.into();
    refused(&c, "a", "not the concatenation");
}

#[test]
fn placements_are_checked_against_the_world() {
    // A coordinated move to another environment: index and the definition-consistent fields changed together.
    let mut c = case("moved");
    c.record["placements"][0]["environment_index"] = 0.into();
    refused(&c, "a", "the landing area is in env/hangar.socpak, not environments[0]");
    let mut c = case("pad");
    c.record["placements"][0]["pad"] = "interior/1:a1/pad-guid".into();
    refused(&c, "a", "is not the world's");
    let mut c = case("guid");
    c.record["placements"][0]["landing_area"] = "other-guid".into();
    refused(&c, "a", "names 0 world landing areas");
    let mut c = case("pilots");
    c.record["placements"][0]["pilot"] = false.into();
    refused(&c, "a", "0 pilot placements");
}

// ---- PR 2: the terrain sections and the terrain level ----

/// A 2 × 1 terrain on the fixture world's planet (`system/star/planet`).
fn planet_terrain() -> Section {
    use uc_pack::world::{Field, Interpreted, Model, Provenance, Raw};
    let raw = |s: &str| Raw::parse_decimal(s).unwrap();
    let body = vec![Segment::container("system"), Segment::container("star"), Segment::container("planet")];
    let t = uc_pack::Terrain {
        body: body.clone(),
        width: 2,
        height: 1,
        samples: vec![16_384, 65_535],
        negative_offset: Interpreted::new(Field::TerrainOffset, raw("0.25"), Model::Fraction, Provenance::Declared, 0).unwrap(),
        scale_h: Interpreted::new(Field::TerrainScale, raw("4096"), Model::Metres, Provenance::Declared, 0).unwrap(),
        projection: uc_pack::terrain::Projection::N7ContainingTexel,
        projection_provenance: Provenance::Declared,
        projection_note: 0,
        notes: vec!["test".into()],
    };
    section(&path_id(&body), Body::Terrain(t))
}
const TERRAIN_DEFINITION: &str =
    r#"{ "terrain_mesh": { "frame": [ { "kind": "Container", "name": "star", "occurrence": 0 }, { "kind": "Container", "name": "planet", "occurrence": 0 } ], "texels": 2 } }"#;
/// Scenario `a` with its world pack carrying the planet's terrain (or not), the bundle and digests consistent, and the
/// definition with or without `terrain_mesh`.
fn terrain_case(tag: &str, terrain_section: bool, mesh: bool) -> Case {
    let mut c = case(tag);
    let mut world = Bundle::single("route", Body::World(fixture("world.json")));
    if terrain_section {
        world.sections.push(planet_terrain());
    }
    let dw = write(&c.content(), "SCPacks/a/world.ucpack", &world);
    let station = Bundle::single("env/station.socpak", Body::Environment(fixture("platform.json")));
    let hangar = Bundle::single("env/hangar.socpak", Body::Environment(hangar()));
    let ship = ship();
    let db = write(&c.content(), "SCPacks/a/bundle.ucpack", &Bundle::merge([world, station, hangar, ship]).unwrap());
    c.record["world"]["pack_digest"] = dw.clone().into();
    c.record["bundle"]["digest"] = db.into();
    c.record["bundle"]["inputs"][0] = dw.into();
    if mesh {
        c.record["definition"] = TERRAIN_DEFINITION.into();
        c.record["terrain_level"] = serde_json::json!({
            "level": "/Game/SC/Terrain/Maps/planet",
            "frame": [ { "kind": "Container", "name": "star", "occurrence": 0 }, { "kind": "Container", "name": "planet", "occurrence": 0 } ],
            "mesh_digest": "ab".repeat(32)
        });
    } else {
        c.record["definition"] = "{}".into();
    }
    c
}
fn route_terrain() -> Vec<Vec<Segment>> {
    vec![vec![Segment::container("star"), Segment::container("planet")]]
}
impl Case {
    fn verify_terrain(&self, terrain: Option<&[Vec<Segment>]>) -> Vec<String> {
        let record: Record = serde_json::from_value(self.record.clone()).unwrap();
        verify_with_terrain("a", Some("route"), terrain, &record, &self.content())
    }
}

#[test]
fn the_world_pack_holds_the_routes_terrain_exactly_when_the_definition_has_a_terrain_mesh() {
    let bodies = route_terrain();
    // With terrain_mesh: the route's one terrain body, in the world pack and the bundle.
    let c = terrain_case("terrain-with", true, true);
    assert_eq!(c.verify_terrain(Some(&bodies)), Vec::<String>::new());
    // Without terrain_mesh (the same route, its terrain list non-empty): no terrain section.
    let c = terrain_case("terrain-without", false, false);
    assert_eq!(c.verify_terrain(Some(&bodies)), Vec::<String>::new());
    assert_eq!(c.verify("a"), Vec::<String>::new());
    // A terrain section the definition did not ask for.
    let c = terrain_case("terrain-extra", true, false);
    let f = c.verify_terrain(Some(&bodies));
    assert!(f.iter().any(|l| l.contains("1 terrain sections, but the definition has no terrain_mesh")), "{f:#?}");
    // terrain_mesh, but the world pack has no terrain (a PR 1 world pack).
    let c = terrain_case("terrain-missing", false, true);
    let f = c.verify_terrain(Some(&bodies));
    assert!(f.iter().any(|l| l.contains("terrain sections [], the route's terrain bodies are")), "{f:#?}");
    // Another body's terrain than the route lists.
    let c = terrain_case("terrain-other", true, true);
    let other = vec![vec![Segment::container("star"), Segment::container("l1")]];
    let f = c.verify_terrain(Some(&other));
    assert!(f.iter().any(|l| l.contains("the route's terrain bodies are")), "{f:#?}");
    // terrain_mesh without the route's terrain list.
    let c = terrain_case("terrain-no-route", true, true);
    let f = c.verify_terrain(None);
    assert!(f.iter().any(|l| l.contains("no route terrain list was given")), "{f:#?}");
}

#[test]
fn the_terrain_level_is_bound_to_the_definition() {
    let bodies = route_terrain();
    // A substituted frame.
    let mut c = terrain_case("terrain-frame", true, true);
    c.record["terrain_level"]["frame"] = serde_json::json!([ { "kind": "Container", "name": "star", "occurrence": 0 } ]);
    let f = c.verify_terrain(Some(&bodies));
    assert!(f.iter().any(|l| l.contains("is not the definition's terrain_mesh.frame")), "{f:#?}");
    // No terrain level with a terrain mesh, and one without.
    let mut c = terrain_case("terrain-no-level", true, true);
    c.record["terrain_level"] = serde_json::Value::Null;
    let f = c.verify_terrain(Some(&bodies));
    assert!(f.iter().any(|l| l.contains("has no terrain_level")), "{f:#?}");
    let mut c = terrain_case("terrain-stray-level", false, false);
    c.record["terrain_level"] = serde_json::json!({ "level": "x", "frame": [], "mesh_digest": "ab".repeat(32) });
    let f = c.verify_terrain(Some(&bodies));
    assert!(f.iter().any(|l| l.contains("its definition has no terrain_mesh")), "{f:#?}");
    // A malformed digest; an unknown key inside terrain_mesh.
    let mut c = terrain_case("terrain-digest", true, true);
    c.record["terrain_level"]["mesh_digest"] = "AB".repeat(32).into();
    let f = c.verify_terrain(Some(&bodies));
    assert!(f.iter().any(|l| l.contains("is not a BLAKE3 digest")), "{f:#?}");
    let mut c = terrain_case("terrain-key", true, true);
    c.record["definition"] = TERRAIN_DEFINITION.replace("\"texels\"", "\"extra\": 1, \"texels\"").into();
    let f = c.verify_terrain(Some(&bodies));
    assert!(f.iter().any(|l| l.contains("terrain_mesh does not read")), "{f:#?}");
}
