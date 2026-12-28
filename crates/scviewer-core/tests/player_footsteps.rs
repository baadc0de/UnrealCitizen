//! The player package carries its equipped step definition and the payloads it references.

use scviewer_core::{PlayerRequest, Session};
use serde_json::Value;
use std::collections::BTreeMap;

#[test]
#[ignore = "requires the installed archive and exports the player kit"]
fn player_footstep_package() {
    let session = Session::open(None, None).unwrap();
    let armour = check_kit(&session, None, true);
    let undersuit = check_kit(&session, Some("Data/Scripts/Loadouts/Player/DefaultLoadouts/ArenaCommander_Default.xml"), true);
    let barefoot = check_kit(&session, Some("Data/Scripts/Loadouts/Player/DefaultLoadouts/undersuit_default.xml"), false);
    assert_ne!(armour, undersuit, "changing the kit changes its equipped footstep definition");
    assert_ne!(undersuit, barefoot, "an equipped undersuit is distinct from the player's base definition");
}

fn check_kit(session: &Session, loadout: Option<&str>, equipped: bool) -> String {
    let bytes = session
        .export_player(&PlayerRequest { loadout: loadout.map(str::to_owned), weapons: Some(vec![]), ..Default::default() }, None)
        .unwrap();
    let mut package = tar::Archive::new(bytes.as_slice());
    let mut scene = Value::Null;
    let mut audio = Value::Null;
    let mut payloads = BTreeMap::new();
    for entry in package.entries().unwrap() {
        let entry = entry.unwrap();
        let path = entry.path().unwrap().into_owned();
        let path = path.to_str().unwrap();
        if path.starts_with("Audio/") {
            payloads.insert(path.to_owned(), entry.size());
        }
        if path.ends_with("/scene.json") && path.matches('/').count() == 2 {
            scene = serde_json::from_reader(entry).unwrap();
        } else if path.ends_with("/audio.json") && path.matches('/').count() == 2 {
            audio = serde_json::from_reader(entry).unwrap();
        }
    }

    let steps = &scene["player"]["footsteps"];
    assert!(steps["definition"].as_str().is_some_and(|s| !s.is_empty()), "{steps}");
    assert_eq!(steps["item"].as_str().is_some(), equipped, "{}", steps["definition"]);
    assert!(steps["footMovementThreshold"].as_f64().unwrap() > 0.0);
    assert!(steps["footRotationThreshold"].as_f64().unwrap() > 0.0);
    assert!(steps["heightThreshold"].as_f64().unwrap() > 0.0);
    assert_eq!(steps["footBones"].as_array().unwrap().len(), 2);
    assert_eq!(steps["velocityRTPCName"], "Footstep_Speed");
    assert_eq!(steps["playerViewRotationRTPCName"], "Character_Rotation_Z");
    let surfaces = steps["surfaceMap"]["audioSurfaces"].as_array().unwrap();
    assert!(surfaces.len() >= 36, "{surfaces:?}");
    let carpet = surfaces.iter().find(|r| r["surfaceType"] == "carpet").unwrap();
    for field in ["heelLandAudioTrigger", "footLiftAudioTrigger"] {
        let trigger = carpet[field].as_str().unwrap();
        assert_eq!(audio["triggers"][trigger]["status"], "playable", "{trigger}");
    }
    for row in std::iter::once(steps).chain(surfaces) {
        for field in ["heelLandAudioTrigger", "toeLandAudioTrigger", "footLiftAudioTrigger", "turnPlayAudioTrigger", "turnStopAudioTrigger"] {
            if let Some(trigger) = row[field].as_str().filter(|s| !s.is_empty()) {
                assert!(audio["triggers"][trigger]["status"].is_string(), "no manifest result for {trigger}");
            }
        }
    }
    for row in audio["media"].as_object().unwrap().values() {
        if let Some(path) = row["file"].as_str() {
            assert!(payloads[path] > 0, "{path}");
        } else {
            assert!(row["error"].is_string(), "a missing payload has a reason");
        }
    }
    let fallback = &steps["default_surface"];
    assert_eq!(fallback, "metal_dense");
    let fallback_row = surfaces.iter().find(|row| row["surfaceType"] == *fallback).unwrap();
    let fallback_heel = fallback_row["heelLandAudioTrigger"].as_str().unwrap();
    assert_eq!(audio["triggers"][fallback_heel]["status"], "playable");
    let landing = steps["jump_landings"].as_array().unwrap().iter().find(|row| row["min_speed"] == 0.0).unwrap();
    for source in [landing, &steps["jump_takeoff"]] {
        for view in ["first_person", "third_person"] {
            let trigger = source[view]["trigger"].as_str().unwrap();
            assert_eq!(audio["triggers"][trigger]["status"], "playable", "{trigger}");
        }
    }
    steps["definition"].as_str().unwrap().to_owned()
}
