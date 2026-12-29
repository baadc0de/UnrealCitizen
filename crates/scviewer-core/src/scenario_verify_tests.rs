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
/// A ship's pack as the writer publishes it (WP-F6 §3.2, WP-F7 §2, WP-F8 §3.5): its vehicle, flight, quantum, landing and
/// interior sections under one id.
fn ship() -> Bundle {
    uc_rules::landing::with_inert_sections(Bundle {
        sections: vec![
            section("ship", Body::Vehicle(fixture("vehicle.json"))),
            section("ship", Body::Flight(fixture("flight.json"))),
            section("ship", Body::Quantum(fixture("quantum.json"))),
        ],
    })
}
/// An environment's pack as the writer publishes it (WP-F8 §3.5): its environment and interior sections, the interior's
/// grid its world frame's (the fixture world's).
fn env_pack(id: &str, pack: Pack) -> Bundle {
    let with_world = uc_rules::landing::with_inert_sections(Bundle {
        sections: vec![section(id, Body::Environment(pack)), section("route", Body::World(fixture("world.json")))],
    });
    Bundle { sections: with_world.sections.into_iter().filter(|s| s.id == id).collect() }
}
fn station() -> Bundle {
    env_pack("env/station.socpak", fixture("platform.json"))
}
fn hangar_env() -> Bundle {
    env_pack("env/hangar.socpak", hangar())
}
/// The actor pack (WP-F8 §3.5): the Player's `actor` section.
fn actor_pack() -> Bundle {
    Bundle::single("Player", Body::Actor(fixture("actor.json")))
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
    let station = station();
    let hangar = hangar_env();
    let ship = ship();
    let actor = actor_pack();
    let dw = write(&content, "SCPacks/a/world.ucpack", &world);
    let ds = write(&content, "SCPacks/a/env-0.ucpack", &station);
    let dh = write(&content, "SCPacks/a/env-1.ucpack", &hangar);
    let dv = write(&content, "SCPacks/a/vehicle-0.ucpack", &ship);
    let da = write(&content, "SCPacks/a/actor.ucpack", &actor);
    let bundle = Bundle::merge([world, station, hangar, ship, actor]).unwrap();
    let db = write(&content, "SCPacks/a/bundle.ucpack", &bundle);
    let record = serde_json::json!({
        "format": 36,
        "scenario": "a",
        "environments": [
            { "source": "Env/Station.socpak", "pack": "SCPacks/a/env-0.ucpack", "pack_digest": ds },
            { "source": "env/hangar.socpak", "pack": "SCPacks/a/env-1.ucpack", "pack_digest": dh }
        ],
        "vehicles": [ { "record": "ship", "pack": "SCPacks/a/vehicle-0.ucpack", "pack_digest": dv } ],
        "world": { "pack": "SCPacks/a/world.ucpack", "pack_digest": dw },
        "actor": { "pack": "SCPacks/a/actor.ucpack", "pack_digest": da },
        "bundle": { "pack": "SCPacks/a/bundle.ucpack", "digest": db, "inputs": [dw, ds, dh, dv, da] },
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
    // WP-F8 §3.5: a bundle in every record; the actor pack at its place.
    let mut c = case("no-bundle");
    c.record["bundle"] = serde_json::Value::Null;
    refused(&c, "a", "the record has no bundle");
    let mut c = case("no-actor");
    c.record["actor"] = serde_json::Value::Null;
    refused(&c, "a", "the record has no actor pack");
    let mut c = case("actor-path");
    c.record["actor"]["pack"] = "SCPacks/b/actor.ucpack".into();
    refused(&c, "a", "actor.pack is");
    // A world exactly when the definition names one.
    let mut c = case("definition-world");
    c.record["definition"] = "{}".into();
    refused(&c, "a", "the definition names no world, but the record has one");
}

#[test]
fn the_world_section_is_the_routes_by_name() {
    // A world pack whose section was renamed, rebuilt with the bundle and every digest recorded consistently: only the
    // name binding can refuse it (WP-F10 §4: the world section's id is the route's `name`).
    let mut c = case("renamed");
    let world = Bundle::single("renamed", Body::World(fixture("world.json")));
    let dw = write(&c.content(), "SCPacks/a/world.ucpack", &world);
    let db = write(&c.content(), "SCPacks/a/bundle.ucpack", &Bundle::merge([world, station(), hangar_env(), ship(), actor_pack()]).unwrap());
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
    c.record["placements"] = serde_json::json!([]);
    let f = c.verify_route("a", Some("route"));
    assert!(f.iter().any(|l| l.contains("has no world")), "{f:#?}");
}

/// WP-F8 §3.5 (finding r6-1, §10 PR 1 "every reader"): a worldless record with a bundle of its environments, vehicles
/// and actor, in that order, and no placements passes (no world-section dereference); with placements it is refused;
/// its bundle inputs come from `bundle_inputs`.
#[test]
fn a_worldless_record_has_a_bundle_and_no_placements() {
    let dir = std::env::temp_dir().join(format!("scenario-verify-worldless-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let content = dir.join("Content");
    let hangar = env_pack("Env/Hangar.socpak", hangar());
    let (ship, actor) = (ship(), actor_pack());
    let dh = write(&content, "SCPacks/w/env-0.ucpack", &hangar);
    let dv = write(&content, "SCPacks/w/vehicle-0.ucpack", &ship);
    let da = write(&content, "SCPacks/w/actor.ucpack", &actor);
    let db = write(&content, "SCPacks/w/bundle.ucpack", &Bundle::merge([hangar, ship, actor]).unwrap());
    let mut c = Case {
        dir,
        record: serde_json::json!({
            "format": 36,
            "scenario": "w",
            "definition": "{ \"environment\": \"Env/Hangar.socpak\", \"vehicle\": \"ship\", \"player\": { \"camera\": \"orbit\" } }",
            "environments": [ { "source": "Env/Hangar.socpak", "pack": "SCPacks/w/env-0.ucpack", "pack_digest": dh } ],
            "vehicles": [ { "record": "ship", "pack": "SCPacks/w/vehicle-0.ucpack", "pack_digest": dv } ],
            "actor": { "pack": "SCPacks/w/actor.ucpack", "pack_digest": da },
            "bundle": { "pack": "SCPacks/w/bundle.ucpack", "digest": db, "inputs": [dh, dv, da] }
        }),
    };
    let record: Record = serde_json::from_value(c.record.clone()).unwrap();
    assert_eq!(bundle_inputs(&record), [dh.clone(), dv.clone(), da.clone()]);
    assert_eq!(c.verify_route("w", None), Vec::<String>::new());
    // The actor digest missing from the inputs, or the inputs out of order.
    c.record["bundle"]["inputs"] = serde_json::json!([dh, dv]);
    let f = c.verify_route("w", None);
    assert!(f.iter().any(|l| l.contains("bundle.inputs are")), "{f:#?}");
    c.record["bundle"]["inputs"] = serde_json::json!([dv, dh, da]);
    let f = c.verify_route("w", None);
    assert!(f.iter().any(|l| l.contains("bundle.inputs are")), "{f:#?}");
    c.record["bundle"]["inputs"] = serde_json::json!([dh, dv, da]);
    // Placements without a world.
    c.record["placements"] = serde_json::json!([ { "id": 0, "vehicle": "ship", "vehicle_index": 0, "landing_area": "x",
        "environment_index": 0, "pad": "p", "pilot": true } ]);
    let f = c.verify_route("w", None);
    assert!(f.iter().any(|l| l.contains("1 placements without a world")), "{f:#?}");
}

/// WP-W6: a valley stands in place of every other place, its values are typed and limited, and the record's one
/// environment is the scenario's own valley.
#[test]
fn a_valley_is_the_scenarios_one_environment() {
    let dir = std::env::temp_dir().join(format!("scenario-verify-valley-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let content = dir.join("Content");
    let (place, ship, actor) = (env_pack("w.valley", hangar()), ship(), actor_pack());
    let de = write(&content, "SCPacks/w/env-0.ucpack", &place);
    let dv = write(&content, "SCPacks/w/vehicle-0.ucpack", &ship);
    let da = write(&content, "SCPacks/w/actor.ucpack", &actor);
    let db = write(&content, "SCPacks/w/bundle.ucpack", &Bundle::merge([place, ship, actor]).unwrap());
    let definition = serde_json::json!({ "vehicle": "ship", "player": { "camera": "orbit" }, "valley": {
        "seed": 1, "body": "Data/a/body.socpak", "geology": 2, "soil": 3, "region": 1, "height_mm": 1_899_000,
        "temperature_mc": -10_400, "rain_mm": 1_187, "soil_mm": 2_000, "season_ppm": 500_000 } });
    let mut c = Case {
        dir,
        record: serde_json::json!({
            "format": 36, "scenario": "w", "definition": definition.to_string(),
            "environments": [ { "source": "w.valley", "pack": "SCPacks/w/env-0.ucpack", "pack_digest": de } ],
            "vehicles": [ { "record": "ship", "pack": "SCPacks/w/vehicle-0.ucpack", "pack_digest": dv } ],
            "actor": { "pack": "SCPacks/w/actor.ucpack", "pack_digest": da },
            "bundle": { "pack": "SCPacks/w/bundle.ucpack", "digest": db, "inputs": [de, dv, da] }
        }),
    };
    assert_eq!(c.verify_route("w", None), Vec::<String>::new());

    let mut other = definition.clone();
    other["environment"] = "w.valley".into();
    let mut unknown = definition.clone();
    unknown["valley"]["wind"] = 1.into();
    let mut missing = definition.clone();
    missing["valley"].as_object_mut().unwrap().remove("soil_mm");
    for changed in [other, unknown, missing] {
        assert!(definition_valley(&changed.to_string()).is_err(), "{changed}");
    }
    for (key, value) in [("seed", -1), ("soil", 64), ("region", 64), ("rain_mm", -1), ("season_ppm", 1_000_001)] {
        let mut changed = definition.clone();
        changed["valley"][key] = value.into();
        assert!(definition_valley(&changed.to_string()).is_err(), "{key} {value}");
    }
    c.record["environments"][0]["source"] = "x.valley".into();
    let f = c.verify_route("w", None);
    assert!(f.iter().any(|l| l.contains("not w.valley")), "{f:#?}");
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
    refused(&c, "a", "expected exactly the vehicle, flight, quantum, landing and interior sections");
    // WP-F6 §3.2 (review r5, finding 3): a vehicle pack without its quantum section (the pre-WP-F6 two-section pack),
    // with its quantum section under another id, and with two quantum sections are each refused, the message naming
    // the pack and the sections found.
    let mut without = ship();
    without.sections.retain(|s| s.body.kind() != Kind::Quantum);
    let mut elsewhere = ship();
    elsewhere.sections[2].id = "other".into();
    let mut twice = ship();
    twice.sections.push(section("other", Body::Quantum(fixture("quantum.json"))));
    // WP-F7 §17 PR 1: a vehicle pack without its landing section, with two, or with it under another id.
    let mut no_landing = ship();
    no_landing.sections.retain(|s| s.body.kind() != Kind::Landing);
    let landing = ship().sections.into_iter().find(|s| s.body.kind() == Kind::Landing).unwrap();
    let mut other_landing = ship();
    other_landing.sections.iter_mut().filter(|s| s.body.kind() == Kind::Landing).for_each(|s| s.id = "other".into());
    let mut two_landing = ship();
    two_landing.sections.push(Section { id: "other".into(), ..landing });
    for (tag, pack, found) in [
        ("no-quantum", without, r#"found ["vehicle ship", "flight ship", "interior ship", "landing ship"]"#),
        ("other-quantum", elsewhere, r#"found ["vehicle ship", "flight ship", "quantum other", "interior ship", "landing ship"]"#),
        ("two-quantum", twice, r#"found ["vehicle ship", "flight ship", "quantum other", "quantum ship", "interior ship", "landing ship"]"#),
        ("no-interior", ship_without_interior(), r#"found ["vehicle ship", "flight ship", "quantum ship", "landing ship"]"#),
        ("no-landing", no_landing, r#"found ["vehicle ship", "flight ship", "quantum ship", "interior ship"]"#),
        ("other-landing", other_landing, r#"found ["vehicle ship", "flight ship", "quantum ship", "interior ship", "landing other"]"#),
        ("two-landing", two_landing, r#"found ["vehicle ship", "flight ship", "quantum ship", "interior ship", "landing other", "landing ship"]"#),
    ] {
        let mut c = case(tag);
        let d = write(&c.content(), "SCPacks/a/vehicle-0.ucpack", &pack);
        c.record["vehicles"][0]["pack_digest"] = d.into();
        let f = c.verify("a");
        let line = f.iter().find(|l| l.starts_with("vehicles[0] (SCPacks/a/vehicle-0.ucpack): expected exactly the vehicle, flight, quantum, landing and interior sections \"ship\""));
        let line = line.unwrap_or_else(|| panic!("{tag}: {f:#?}"));
        assert!(line.contains(found), "{tag}: {line}");
        println!("{tag}: {line}");
    }
    // An environment pack named by the definition's spelling instead of the route's.
    let mut c = case("misnamed");
    let station = env_pack("Env/Station.socpak", fixture("platform.json"));
    let d = write(&c.content(), "SCPacks/a/env-0.ucpack", &station);
    c.record["environments"][0]["pack_digest"] = d.into();
    refused(&c, "a", "expected exactly the environment and interior sections \"env/station.socpak\"");
    // WP-F8 §3.5: an environment input with its interior missing, or with an extra section, is refused.
    for (tag, sections) in [
        ("env-no-interior", station_sections(|s| s.retain(|x| x.body.kind() != Kind::Interior))),
        ("env-extra", station_sections(|s| s.push(section("env/station.socpak", Body::Actor(fixture("actor.json")))))),
    ] {
        let mut c = case(tag);
        let d = write(&c.content(), "SCPacks/a/env-0.ucpack", &Bundle { sections });
        c.record["environments"][0]["pack_digest"] = d.into();
        refused(&c, "a", "environments[0]: expected exactly the environment and interior sections");
    }
    // The actor pack with two actor sections.
    let mut c = case("two-actors");
    let mut two = actor_pack();
    two.sections.push(section("Other", Body::Actor(fixture("actor.json"))));
    let d = write(&c.content(), "SCPacks/a/actor.ucpack", &two);
    c.record["actor"]["pack_digest"] = d.into();
    refused(&c, "a", "actor (SCPacks/a/actor.ucpack): expected exactly one actor section");
}
fn station_sections(f: impl FnOnce(&mut Vec<Section>)) -> Vec<Section> {
    let mut s = station().sections;
    f(&mut s);
    s
}
fn ship_without_interior() -> Bundle {
    let mut b = ship();
    b.sections.retain(|s| s.body.kind() != Kind::Interior);
    b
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
    let short = Bundle::merge([world, station(), hangar_env(), ship()]).unwrap();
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
    r#"{ "world": "World/route.json", "terrain_mesh": { "frame": [ { "kind": "Container", "name": "star", "occurrence": 0 }, { "kind": "Container", "name": "planet", "occurrence": 0 } ], "texels": 2 }, "player": { "camera": "orbit" } }"#;
/// Scenario `a` with its world pack carrying the planet's terrain (or not), the bundle and digests consistent, and the
/// definition with or without `terrain_mesh`.
fn terrain_case(tag: &str, terrain_section: bool, mesh: bool) -> Case {
    let mut c = case(tag);
    let mut world = Bundle::single("route", Body::World(fixture("world.json")));
    if terrain_section {
        world.sections.push(planet_terrain());
    }
    let dw = write(&c.content(), "SCPacks/a/world.ucpack", &world);
    let db = write(&c.content(), "SCPacks/a/bundle.ucpack", &Bundle::merge([world, station(), hangar_env(), ship(), actor_pack()]).unwrap());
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
        c.record["definition"] = r#"{ "world": "World/route.json", "player": { "camera": "orbit" } }"#.into();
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

/// Review round 3 (Astra), finding 12: the configured actor class (`[UnrealCitizen.Prepare] ActorClass`, passed as
/// `--actor-class`) is the actor section's id; a record prepared for another class is stale.
#[test]
fn the_actor_section_is_the_configured_class() {
    let c = case("actor-class");
    let record: Record = serde_json::from_value(c.record.clone()).unwrap();
    assert_eq!(actor_class_failures(&record, &c.content(), "Player"), Vec::<String>::new());
    let f = actor_class_failures(&record, &c.content(), "Pilot");
    assert!(f.iter().any(|l| l.contains("actor section Player") && l.contains("Pilot")), "{f:#?}");
}

/// WP-F8 §8 (note i29): `player_start` exactly when the definition names `player.start_seat`, on `vehicles[0]`, with the
/// definition's seat and mode, the exit's feet and facing exactly for a standing start or an exit witness, and the seat
/// re-resolved on the record's own packs (the fixture ship has no `Seat` pose, so that refuses, naming the seat).
#[test]
fn the_prepared_start_is_checked() {
    let seat = "child/1:SHIP_Seat_Pilot/pos";
    let seated = serde_json::json!({ "vehicle_index": 0, "seat": seat, "mode": "seated" });
    let definition = serde_json::json!({ "player": { "camera": "first", "start_seat": seat } }).to_string();
    let mut c = case("start-missing");
    c.record["definition"] = definition.clone().into();
    refused(&c, "a", "names start_seat");
    let mut c = case("start-extra");
    c.record["player_start"] = seated.clone();
    refused(&c, "a", "its definition names no start_seat");
    let mut c = case("start-seat");
    c.record["definition"] = definition.clone().into();
    c.record["player_start"] = serde_json::json!({ "vehicle_index": 1, "seat": "another", "mode": "standing" });
    refused(&c, "a", "player_start.vehicle_index is 1");
    refused(&c, "a", "is not the definition's start_seat");
    refused(&c, "a", "player_start.mode \"standing\" is not the definition's start mode \"seated\"");
    // A seated start records no exit unless its definition asks for the witness; a standing start always does.
    let mut c = case("start-seated-exit");
    c.record["definition"] = definition.clone().into();
    c.record["player_start"] = serde_json::json!({ "vehicle_index": 0, "seat": seat, "mode": "seated", "feet_mm": [0, 0, 0], "facing_udeg": 0 });
    refused(&c, "a", "a seated start without exit_witness derives none");
    let mut c = case("start-standing-no-exit");
    c.record["definition"] = serde_json::json!({ "player": { "start_seat": seat, "start_mode": "standing" } }).to_string().into();
    c.record["player_start"] = serde_json::json!({ "vehicle_index": 0, "seat": seat, "mode": "standing" });
    refused(&c, "a", "though its standing start derives them");
    let mut c = case("start-witness-no-exit");
    c.record["definition"] = serde_json::json!({ "player": { "start_seat": seat, "exit_witness": true } }).to_string().into();
    c.record["player_start"] = seated.clone();
    refused(&c, "a", "though its seated start derives them");
    let mut c = case("start-derived");
    c.record["definition"] = definition.into();
    c.record["player_start"] = seated;
    refused(&c, "a", "names no Seat pose of the primary vehicle");
    assert!(definition_start_seat("{\"player\": {\"camera\": \"orbit\"}}").unwrap().is_none());
    let d = definition_start(&serde_json::json!({ "player": { "start_seat": seat } }).to_string()).unwrap().unwrap();
    assert_eq!((d.mode(), d.derives_exit()), ("seated", false));
    assert!(definition_start(&serde_json::json!({ "player": { "start_seat": seat, "start_mode": "lying" } }).to_string()).is_err());
}

/// WP-F8 §8 (finding r10-13): a definition whose effective camera is first names a start seat — refused without one.
#[test]
fn a_first_person_definition_names_a_start_seat() {
    assert!(first_person_failure(r#"{ "vehicle": "v" }"#).unwrap().is_some(), "first person by default");
    assert!(first_person_failure(r#"{ "player": { "camera": "First" } }"#).unwrap().is_some());
    assert!(first_person_failure(r#"{ "player": { "camera": "first", "start_seat": "" } }"#).unwrap().is_some());
    assert!(first_person_failure(r#"{ "player": { "camera": "first", "start_seat": "child/1:S/p" } }"#).unwrap().is_none());
    assert!(first_person_failure(r#"{ "player": { "camera": "orbit" } }"#).unwrap().is_none());
    assert!(first_person_failure("").unwrap().is_none(), "a record without its definition");
}

/// Astra r3 of PR #107, finding 16: the definition's start read as `FUCScenario::Parse` reads it — the same malformed
/// definitions refused here as in `SCBridge.Scenario.PreparedStart` (UCScenarioTests.cpp): a start mode that is neither
/// seated nor standing or no string, an exit witness that is no boolean or on a standing start, a start mode or exit
/// witness without a start seat, a start seat that is no string, a player that is no object; the well-formed ones read.
#[test]
fn a_definition_start_is_typed_and_combined_as_the_game_reads_it() {
    let seat = "child/25:CRUS_Starlifter_SCItem_Seat_Pilot/pilot_sit_pos";
    let read = |player: serde_json::Value| definition_start(&serde_json::json!({ "player": player }).to_string());
    for bad in [
        serde_json::json!({ "start_seat": seat, "start_mode": "lying" }),
        serde_json::json!({ "start_seat": seat, "start_mode": 42 }),
        serde_json::json!({ "start_seat": seat, "start_mode": "standing", "exit_witness": true }),
        serde_json::json!({ "start_seat": seat, "exit_witness": "yes" }),
        serde_json::json!({ "camera": "orbit", "start_mode": "seated" }),
        serde_json::json!({ "camera": "orbit", "exit_witness": true }),
        serde_json::json!({ "camera": "orbit", "start_seat": 7 }),
        serde_json::json!([]),
    ] {
        assert!(read(bad.clone()).is_err(), "refused: {bad}");
    }
    let ok = |player: serde_json::Value| read(player).unwrap().unwrap();
    assert_eq!((ok(serde_json::json!({ "start_seat": seat })).mode(), ok(serde_json::json!({ "start_seat": seat, "start_mode": "standing" })).mode()), ("seated", "standing"));
    assert!(ok(serde_json::json!({ "start_seat": seat, "exit_witness": true })).derives_exit());
    assert!(read(serde_json::json!({ "camera": "orbit", "exit_witness": false })).unwrap().is_none());
}

/// Astra r4 of PR #107, finding 8: the prepared start runs the shared cross-section admission on the vehicle's contact and
/// `interior` sections (by its id) and the actor before the motor. A vehicle with a seat, its exit route and a grid, whose
/// contact section gained an aperture its `interior` section has no row for, is refused with admission's message — no
/// panic on the missing row.
#[test]
fn a_start_runs_cross_section_admission_first() {
    let seat = "child/1:SHIP_Seat_Pilot/pos";
    let mut v = ship();
    for s in &mut v.sections {
        match &mut s.body {
            Body::Vehicle(p) => {
                p.poses.push(Pose { id: seat.into(), kind: uc_pack::PoseKind::Seat, initial: Transform { origin: [0, 0, 500], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] }, motion: None, dimensions_mm: None });
                p.apertures.push(uc_pack::Aperture { id: "door".into(), initial_open: Some(false), open_tag: None, close_tag: None });
            }
            Body::Interior(i) => {
                i.grid = Some(uc_pack::interior::Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
                i.seats.push(uc_pack::interior::Seat {
                    pose: 0,
                    enter_ticks: 1,
                    retract_ticks: 0,
                    select_ticks: 1,
                    deselect_ticks: 1,
                    deploy_ticks: 0,
                    exit_ticks: 1,
                    exit_position_um: [1_000_000, 0, 0],
                    exit_rotation: [0, 0, 0, 1 << 30],
                });
            }
            _ => {}
        }
    }
    let r = std::panic::catch_unwind(|| prepared_start(&v, &actor_pack(), seat));
    let e = r.expect("refused, not a panic").expect_err("admission refuses it");
    assert!(e.to_string().contains("interior section ship"), "{e}");
}

/// Astra r4 of PR #107, finding 12: the camera defaults as `FUCScenario::Parse` defaults it — absent or an empty string is
/// first person (so a definition with neither a camera nor a seat is refused, as the game refuses it), the name is read
/// case-insensitively, and a camera that is no string is an error.
#[test]
fn the_camera_defaults_as_the_game_reads_it() {
    let failure = |player: serde_json::Value| first_person_failure(&serde_json::json!({ "vehicle": "v", "player": player }).to_string());
    assert!(failure(serde_json::json!({ "camera": "" })).unwrap().is_some(), "an empty camera is first person");
    assert!(failure(serde_json::json!({})).unwrap().is_some(), "no camera is first person");
    assert!(failure(serde_json::json!({ "camera": "Orbit" })).unwrap().is_none(), "Orbit, any case");
    assert!(failure(serde_json::json!({ "camera": 7 })).is_err(), "a camera that is no string");
}

/// Astra r5 of PR #107, finding 6: the prepared start admits the original input sections, all of them, before extracting
/// the vehicle, its `interior` and the actor — as session admission will. A vehicle pack that also holds an environment
/// section with the vehicle's id (the codec checks uniqueness by kind and id, so it is checksummed) is refused with
/// admission's message, in the standing start and the seated one (before, the environment was dropped and the start
/// emitted).
#[test]
fn a_start_admits_every_input_section() {
    let seat = "child/1:SHIP_Seat_Pilot/pos";
    let mut v = ship();
    let env = v
        .sections
        .iter()
        .find_map(|s| match &s.body {
            Body::Vehicle(p) => Some(Section::new(s.id.clone(), Body::Environment(p.clone()))),
            _ => None,
        })
        .expect("a vehicle section");
    v.sections.push(env);
    for r in [prepared_start(&v, &actor_pack(), seat).map(|_| ()), seated_start(&v, &actor_pack(), seat).map(|_| ())] {
        let e = r.expect_err("admission refuses the shared id");
        assert!(e.to_string().contains("share the id"), "{e}");
    }
}

/// Astra r6 of PR #107, finding 4: the two inputs are merged as a session merges them (`Bundle::merge`) before admission,
/// so a copy of the vehicle's `interior` section in the actor pack — each file valid alone — is refused as a duplicate,
/// in the standing start and the seated one (before, both interiors were admitted against the same vehicle and a start
/// emitted).
#[test]
fn a_start_refuses_an_interior_duplicated_across_its_inputs() {
    let seat = "child/1:SHIP_Seat_Pilot/pos";
    let v = ship();
    let mut a = actor_pack();
    a.sections.extend(v.sections.iter().filter(|s| matches!(s.body, Body::Interior(_))).cloned());
    a.check_sections().expect("the actor pack alone is valid");
    for r in [prepared_start(&v, &a, seat).map(|_| ()), seated_start(&v, &a, seat).map(|_| ())] {
        let e = r.expect_err("the duplicate interior refused");
        assert!(e.to_string().contains("duplicate"), "{e}");
    }
}
