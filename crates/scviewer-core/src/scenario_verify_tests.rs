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
    Section { id: id.into(), body }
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
    let ship = Bundle {
        sections: vec![
            section("ship", Body::Vehicle(fixture("vehicle.json"))),
            section("ship", Body::Flight(fixture("flight.json"))),
        ],
    };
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
    let ship = Bundle {
        sections: vec![
            section("ship", Body::Vehicle(fixture("vehicle.json"))),
            section("ship", Body::Flight(fixture("flight.json"))),
        ],
    };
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
    let ship = Bundle {
        sections: vec![
            section("ship", Body::Vehicle(fixture("vehicle.json"))),
            section("ship", Body::Flight(fixture("flight.json"))),
            section("other", Body::Flight(fixture("flight.json"))),
        ],
    };
    let d = write(&c.content(), "SCPacks/a/vehicle-0.ucpack", &ship);
    c.record["vehicles"][0]["pack_digest"] = d.into();
    refused(&c, "a", "expected exactly the vehicle and flight sections");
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
