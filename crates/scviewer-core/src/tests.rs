//! Session regression tests, with live archive checks gated on discovery.

use super::*;
#[test]
fn live_package_cache_round_trip_and_progress() {
    use std::sync::atomic::{AtomicUsize, Ordering};
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    let dir = tempfile::tempdir().unwrap();
    let mut session = Session::open(Some(&found.path), Some(dir.path())).unwrap();
    let reports = Arc::new(AtomicUsize::new(0));
    let counter = reports.clone();
    session.set_progress_callback(Some(Arc::new(move |fraction, _| {
        assert!((0.0..=1.0).contains(&fraction));
        counter.fetch_add(1, Ordering::Relaxed);
    })));
    let options = DecomposedOptions::default();
    let cold = session
        .export_entity_decomposed_mem_cached("AEGS_Gladius", &options, None)
        .unwrap();
    assert_eq!(cold.cache_status, CacheStatus::Miss);
    // A fresh cache directory: the index load and the package both missed.
    assert_eq!(session.cache_counts(), (0, 2));
    assert!(reports.load(Ordering::Relaxed) > 1);
    let mut scene_archive = tar::Archive::new(cold.value.as_slice());
    let mut entries = scene_archive.entries().unwrap();
    let scene: serde_json::Value = serde_json::from_reader(entries.next().unwrap().unwrap()).unwrap();
    let children = scene["children"].as_array().unwrap();
    assert!(children.iter().all(|c| c.get("item_type").is_some()));
    assert!(children.iter().any(|c| c["item_type"] == "Seat"));
    for child in children {
        let _: ChildItemIdentity = serde_json::from_value(child.clone()).unwrap();
    }
    // The ship authors an item occupancy too, but no standard cargo units: no surface (WP-K4).
    assert!(scene["root_entity"].get("surface").is_none());
    let names = package::tests::minimal_ustar_paths(&cold.value);
    let mut archive = tar::Archive::new(cold.value.as_slice());
    let standard: Vec<_> = archive
        .entries()
        .unwrap()
        .map(|e| e.unwrap().path().unwrap().to_string_lossy().into_owned())
        .collect();
    assert_eq!(names, standard);
    drop(session);
    let session = Session::open(Some(&found.path), Some(dir.path())).unwrap();
    let warm = session
        .export_entity_decomposed_mem_cached("AEGS_Gladius", &options, None)
        .unwrap();
    assert_eq!(warm.cache_status, CacheStatus::Hit);
    // A reopened session: the index and the package both hit, so the counts show no miss.
    assert_eq!(session.cache_counts(), (2, 0));
    assert_eq!(cold.value, warm.value);
    assert!(
        session.loaded.get().is_none(),
        "package hit must avoid archive processing"
    );
    // A mixed sequence: a clip catalogue this cache has never held misses, then the package hits again. The last
    // status reads Hit; the counts keep the miss (prep reports it).
    assert_eq!(session.clip_catalogue_cached("AEGS_Gladius").unwrap().cache_status, CacheStatus::Miss);
    let again = session.export_entity_decomposed_mem_cached("AEGS_Gladius", &options, None).unwrap();
    assert_eq!(again.cache_status, CacheStatus::Hit);
    assert_eq!(session.cache_status(), CacheStatus::Hit);
    assert_eq!(session.cache_counts(), (3, 1));
    assert!(session.cache_evict(0).unwrap() >= cold.value.len() as u64);
}
/// WP-K4: a cargo box's package names the surface of its colliders, which a `NoDraw` submaterial has that no sidecar
/// lists; a decomposed export resolves the root's material in every material mode, the pack writer's (none) too.
#[test]
fn live_a_cargo_box_names_the_surface_of_its_colliders() {
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    let dir = tempfile::tempdir().unwrap();
    let session = Session::open(Some(&found.path), Some(dir.path())).unwrap();
    let surface = |materials: Materials| {
        let mut options = DecomposedOptions::default();
        options.geometry.materials = materials;
        let package =
            session.export_entity_decomposed_mem("Carryable_TBO_FL_8SCU_Commodity_Organic", &options, None).unwrap();
        let mut archive = tar::Archive::new(package.as_slice());
        let scene = archive.entries().unwrap().next().unwrap().unwrap();
        let scene: serde_json::Value = serde_json::from_reader(scene).unwrap();
        scene["root_entity"].get("surface").cloned()
    };
    let metal = serde_json::json!({ "type": "metal_dense", "fx_group": "metal" });
    for materials in [Materials::Colors, Materials::None] {
        assert_eq!(surface(materials).as_ref(), Some(&metal), "{materials:?}");
    }
}
#[test]
fn live_corrupt_index_is_rebuilt_as_a_miss() {
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        return;
    };
    let dir = tempfile::tempdir().unwrap();
    drop(Session::open(Some(&found.path), Some(dir.path())).unwrap());
    let layout = cache::layout_dir(dir.path());
    let filename = fs::read_dir(&layout)
        .unwrap()
        .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
        .find(|n| n.starts_with("entities.") && n.ends_with(".bin"))
        .unwrap();
    assert!(filename.starts_with(&format!("entities.v{CACHE_FORMAT_VERSION}.")));
    cache::Cache::new(&layout)
        .unwrap()
        .write(&filename, b"invalid bincode")
        .unwrap();
    let session = Session::open(Some(&found.path), Some(dir.path())).unwrap();
    assert_eq!(session.cache_status(), CacheStatus::Miss);
    assert!(!session.search_entities("", 1).is_empty());
}
#[test]
fn build_identity_uses_manifest_and_falls_back_to_archive_metadata() {
    let dir = tempfile::tempdir().unwrap();
    let p4k = dir.path().join("Data.p4k");
    fs::write(&p4k, b"synthetic archive").unwrap();
    let (first, branch) = build_identity(&p4k).unwrap();
    assert!(branch.is_none());
    fs::write(&p4k, b"different synthetic archive size").unwrap();
    assert_ne!(first, build_identity(&p4k).unwrap().0);
    fs::write(
        dir.path().join("build_manifest.id"),
        br#"{"Data":{"BuildId":"synthetic-build","Branch":"test"}}"#,
    )
    .unwrap();
    assert_eq!(
        build_identity(&p4k).unwrap(),
        ("synthetic-build".into(), Some("test".into()))
    );
}
#[test]
fn live_session_reuses_index_and_resolves_geometry_companions() {
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    let dir = tempfile::tempdir().unwrap();
    let first = Session::open(Some(&found.path), Some(dir.path())).unwrap();
    assert_eq!(first.cache_status(), CacheStatus::Miss);
    let hit = first.search_entities("gLaDiUs", 1).remove(0);
    assert!(first.resolve_name("Gladius").is_err());
    assert_eq!(first.resolve_name("aegs_gladius").unwrap(), "AEGS_Gladius");
    assert_eq!(hit.name, "AEGS_Gladius");
    assert!(hit.geometry_path.is_some());
    let paths = first.search_paths("**/gladius/*.cga", 1);
    assert!(!paths.is_empty());
    let bytes = first.geometry_file_glb(&paths[0].path).unwrap();
    assert!(bytes.starts_with(b"glTF"));
    let parent = paths[0].path.rsplit_once('/').unwrap().0;
    assert!(
        first
            .list_dir(parent)
            .iter()
            .any(|e| e.path == paths[0].path)
    );
    drop(first);
    let second = Session::open(Some(&found.path), Some(dir.path())).unwrap();
    assert_eq!(second.cache_status(), CacheStatus::Hit);
    assert!(
        second.loaded.get().is_none(),
        "index hit must avoid archive and DataCore processing"
    );
    assert_eq!(second.search_entities("gladius", 1)[0].guid, hit.guid);
    assert!(second.search_entities("", 0).is_empty());
}

#[test]
fn live_clip_catalogue_matches_scene_and_persists() {
    use std::{collections::BTreeSet, io::Read, time::Instant};
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    let cache_root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../cache");
    fs::create_dir_all(&cache_root).unwrap();
    let cache_dir = tempfile::tempdir_in(cache_root).unwrap();
    let session = Session::open(Some(&found.path), Some(cache_dir.path())).unwrap();
    let zeus_wings = &[
        "RSI_Zeus_Wing_Top_Left", "RSI_Zeus_Wing_Top_Right",
        "RSI_Zeus_Wing_Bottom_Left", "RSI_Zeus_Wing_Bottom_Right",
    ][..];
    let hermes_nacelles = &["RSI_Hermes_Nacelles"][..];
    for (entity, shared_actions) in [
        ("RSI_Zeus_CL", &[("wings_deploy", zeus_wings, 4)][..]),
        ("RSI_Hermes", &[("antenna_deploy", hermes_nacelles, 2), ("antenna_retract", hermes_nacelles, 2)][..]),
        ("AEGS_Gladius", &[][..]),
        ("RSI_Scorpius", &[][..]),
        ("DRAK_Cutlass_Black", &[][..]),
    ] {
        let start = Instant::now();
        let catalogue = session.clip_catalogue_cached(entity).unwrap();
        eprintln!(
            "{entity}: {} clips, cold catalogue {:?}",
            catalogue.value.clips.len(),
            start.elapsed()
        );
        assert_eq!(catalogue.cache_status, CacheStatus::Miss);
        assert!(catalogue.value.clips.len() >= 10);
        for &(name, owners, _) in shared_actions {
            let suffix = format!("__{name}");
            let matches: Vec<_> = catalogue.value.clips.iter()
                .filter(|clip| clip.id == name || clip.id.ends_with(&suffix))
                .collect();
            assert_eq!(matches.len(), 1, "{entity}: one shared clip for {name}");
            assert_eq!(matches[0].id, name);
            for &owner in owners {
                assert!(matches[0].contributors.iter().any(|c| c == owner), "{entity}: {name} is missing {owner}");
            }
        }
        assert!(
            catalogue
                .value
                .clips
                .iter()
                .all(|clip| !clip.id.contains(['*', '?']))
        );
        assert!(
            catalogue
                .value
                .clips
                .iter()
                .filter(|clip| clip.bone_count > 0)
                .all(|clip| !clip.contributors.is_empty())
        );
        if entity == "RSI_Scorpius" {
            assert!(catalogue.value.clips.iter().any(|c| {
                c.fragments
                    .iter()
                    .any(|f| f.fragment.to_lowercase().contains("landing"))
            }));
        }
        let start = Instant::now();
        let warm = session.clip_catalogue_cached(entity).unwrap();
        eprintln!("{entity}: catalogue cache hit {:?}", start.elapsed());
        assert_eq!(warm.cache_status, CacheStatus::Hit);
        assert_eq!(warm.value, catalogue.value);
        if entity == "AEGS_Gladius" {
            let uncached = Session::open(Some(&found.path), None).unwrap();
            let start = Instant::now();
            let fresh = uncached.clip_catalogue(entity).unwrap();
            let elapsed = start.elapsed();
            eprintln!("Gladius warm session, uncached catalogue: {elapsed:?}");
            if std::env::var("SCVIEWER_PERF_TESTS").as_deref() == Ok("1") {
                assert!(elapsed < std::time::Duration::from_millis(500));
            }
            assert_eq!(fresh, catalogue.value);
        }
        {
            let fresh = &catalogue.value;
            let bytes = session
                .export_entity_decomposed_mem(entity, &DecomposedOptions::default(), None)
                .unwrap();
            let mut archive = tar::Archive::new(bytes.as_slice());
            let mut entries = archive.entries().unwrap();
            let mut scene = String::new();
            entries
                .next()
                .unwrap()
                .unwrap()
                .read_to_string(&mut scene)
                .unwrap();
            let scene: serde_json::Value = serde_json::from_str(&scene).unwrap();
            let lights = session.lights(entity).unwrap();
            let exported_lights: Vec<_> = scene["root_entity"]["lights"]
                .as_array()
                .unwrap()
                .iter()
                .chain(
                    scene["children"]
                        .as_array()
                        .unwrap()
                        .iter()
                        .flat_map(|child| child["lights"].as_array().unwrap().iter()),
                )
                .chain(
                    scene["interiors"]
                        .as_array()
                        .unwrap()
                        .iter()
                        .flat_map(|container| container["lights"].as_array().unwrap().iter()),
                )
                .collect();
            assert_eq!(
                exported_lights.len(),
                lights.lights.len(),
                "light catalogue/export parity for {entity}"
            );
            let roundtrip = |value: serde_json::Value| {
                serde_json::from_str::<serde_json::Value>(&value.to_string()).unwrap()
            };
            let mut identities = BTreeSet::new();
            for light in &lights.lights {
                let id = (light.source_container_index, light.source_light_index);
                assert!(identities.insert(id), "duplicate source light");
                let matches: Vec<_> = exported_lights
                    .iter()
                    .filter(|record| {
                        record["source_container_index"] == id.0
                            && record["source_light_index"] == id.1
                    })
                    .collect();
                assert_eq!(matches.len(), 1, "source light must occur exactly once");
                let record = matches[0];
                let authored = roundtrip(serde_json::to_value(&light.light).unwrap());
                for field in [
                    "bulb_radius_m",
                    "plane_width_m",
                    "plane_height_m",
                    "shadow_casting",
                    "max_shadow_cast_distance_m",
                    "affects_this_area_only",
                    "affect_gi",
                    "affects_objects",
                    "affects_fog",
                    "fov_deg",
                    "focused_beam",
                    "attenuation_tweak",
                    "plane_softness",
                    "fade_min_distance_m",
                    "fade_max_distance_m",
                    "importance",
                    "glow_multiplier",
                    "intensity_candela_proxy_model",
                    "importance_name",
                    "affect_gi_mode",
                    "active_state",
                    "intensity_raw",
                ] {
                    assert!(record.get(field).is_some(), "missing {field}");
                    assert_eq!(record[field], authored[field], "{field}");
                }
                if let Some(default) = light.light.states.get("defaultState") {
                    assert_eq!(record["active_state"], "defaultState");
                    assert_eq!(
                        record["intensity_raw"],
                        roundtrip(serde_json::json!(default.intensity_raw))
                    );
                }
                assert_eq!(
                    record["color"],
                    roundtrip(serde_json::json!(light.light.color))
                );
                assert_eq!(
                    record["states"],
                    roundtrip(serde_json::to_value(&light.light.states).unwrap())
                );
                assert_eq!(
                    record["radius_m"],
                    roundtrip(serde_json::json!(light.light.radius_m))
                );
                if light.parent_node_name.is_some() {
                    assert_eq!(
                        record["position"],
                        roundtrip(serde_json::json!(light.light.position))
                    );
                    assert_eq!(
                        record["parent_local_position"],
                        roundtrip(serde_json::json!(light.parent_local_position))
                    );
                }
            }
            eprintln!(
                "{entity}: {} lights; catalogue/export parity verified",
                lights.lights.len()
            );
            let exported = scene["root_entity"]["animations"].as_array().unwrap();
            for &(name, _, sources) in shared_actions {
                let clip = exported.iter().find(|clip| clip["name"] == name).unwrap();
                assert!(clip.get("receiver_port_paths").is_none());
                assert_eq!(clip["sources"].as_array().unwrap().len(), sources, "{entity}: {name}");
            }
            let names: BTreeSet<_> = exported
                .iter()
                .map(|c| c["name"].as_str().unwrap())
                .collect();
            let ids: BTreeSet<_> = fresh.clips.iter().map(|c| c.id.as_str()).collect();
            assert_eq!(
                ids, names,
                "catalogue and scene index must join in both directions"
            );
            for clip in &fresh.clips {
                let index = exported.iter().find(|e| e["name"] == clip.id).unwrap();
                if let Some(label) = index["display_name"].as_str() {
                    assert_eq!(label, clip.display_name);
                }
            }
            if entity == "AEGS_Gladius" {
                for owner in ["POWR_AEGS_S01_Regulus_SCItem", "JDRV_TARS_S01_Explorer_SCItem"] {
                    let item = scene["children"].as_array().unwrap().iter()
                        .find(|child| child["entity_name"] == owner).unwrap();
                    let clip = fresh.clips.iter()
                        .find(|clip| clip.owner_entity == owner && clip.id.ends_with("__open")).unwrap();
                    let entry = exported.iter().find(|entry| entry["name"] == clip.id).unwrap();
                    assert_eq!(entry["owner_entity"], owner);
                    assert_eq!(entry["receiver_port_paths"], serde_json::json!([item["port_path"]]));
                    assert_eq!(entry["sources"].as_array().unwrap().len(), 1);
                }
                assert!(fresh.clips.iter().any(|clip| clip.id == "landing_gear_extend" && clip.contributors.len() > 1));
            }
        }
    }
    let redeemer = session.clip_catalogue("AEGS_Redeemer").unwrap();
    assert!(redeemer.clips.iter().filter(|clip| clip.id.ends_with("__spin") &&
        clip.contributors.iter().any(|owner| owner == "BEHR_BallisticGatling_Barrel_S4")).count() >= 2);
    let no_geometry = session.loaded().unwrap().index.with_dependent(|_, idx| {
        use starbreaker_datacore::{QueryResultExt, query::value::Value};
        let query = idx
            .db
            .compile_rooted::<Value>("EntityClassDefinition.Components[SGeometryResourceParams]")
            .unwrap();
        idx.db
            .records_by_type_name("EntityClassDefinition")
            .filter(|record| idx.db.is_main_record(record))
            .find(|record| {
                match idx
                    .db
                    .query_single::<Value>(&query, record)
                    .optional()
                    .unwrap()
                    .flatten()
                {
                    None | Some(Value::Null) => true,
                    Some(Value::Array(components)) => components.is_empty(),
                    Some(_) => false,
                }
            })
            .map(|record| {
                idx.db
                    .resolve_string2(record.name_offset)
                    .rsplit('.')
                    .next()
                    .unwrap()
                    .to_owned()
            })
            .expect("archive must contain an entity without a geometry component")
    });
    let empty = session.clip_catalogue(&no_geometry).unwrap();
    eprintln!(
        "no-geometry entity {no_geometry}: {} clips",
        empty.clips.len()
    );
    assert!(empty.clips.is_empty() && empty.skeletons.is_empty());
    let lights = session.lights(&no_geometry).unwrap();
    assert!(lights.lights.is_empty());
    eprintln!("no-geometry entity {no_geometry}: 0 lights");
    assert!(session.lights("not_an_entity").is_err());
    assert!(session.clip_catalogue("not_an_entity").is_err());
    drop(session);
    let session = Session::open(Some(&found.path), Some(cache_dir.path())).unwrap();
    let start = Instant::now();
    assert_eq!(
        session
            .clip_catalogue_cached("aegs_gladius")
            .unwrap()
            .cache_status,
        CacheStatus::Hit
    );
    eprintln!("reopened session catalogue hit: {:?}", start.elapsed());
    assert!(
        session.loaded.get().is_none(),
        "catalogue hit must not open archive/DataCore"
    );
}

#[test]
fn live_cache_statistics_missing_and_recovered_manifest() {
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    let dir = tempfile::tempdir().unwrap();
    let session = Session::open(Some(&found.path), Some(dir.path())).unwrap();
    let initial = session.cache_stats().unwrap();
    assert!(initial.enabled && initial.bytes > 0 && initial.entries > 0);
    let layout = cache::layout_dir(dir.path());
    fs::write(layout.join("manifest.json"), b"invalid").unwrap();
    let recovered = session.cache_stats().unwrap();
    assert_eq!(
        (initial.bytes, initial.entries),
        (recovered.bytes, recovered.entries)
    );
    assert_eq!(initial.last_status, session.cache_status());
    fs::remove_file(layout.join("manifest.json")).unwrap();
    let missing = session.cache_stats().unwrap();
    assert_eq!((missing.bytes, missing.entries), (0, 0));
    session.cache_evict(0).unwrap();
    assert_eq!(session.cache_stats().unwrap().bytes, 0);
}

#[test]
fn live_independent_decomposed_exports_are_byte_identical() {
    use std::{collections::BTreeMap, path::PathBuf};
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    fn files(root: &Path, dir: &Path, result: &mut BTreeMap<PathBuf, Vec<u8>>) {
        for entry in fs::read_dir(dir).unwrap() {
            let path = entry.unwrap().path();
            if path.is_dir() {
                files(root, &path, result);
            } else {
                result.insert(
                    path.strip_prefix(root).unwrap().into(),
                    fs::read(&path).unwrap(),
                );
            }
        }
    }
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out");
    fs::create_dir_all(&root).unwrap();
    let first = tempfile::tempdir_in(&root).unwrap();
    let second = tempfile::tempdir_in(&root).unwrap();
    for dir in [&first, &second] {
        // A new session and disabled persistence ensure independent assembly.
        let session = Session::open(Some(&found.path), None).unwrap();
        session
            .export_entity_decomposed(
                "AEGS_Gladius",
                dir.path(),
                &DecomposedOptions::default(),
                None,
            )
            .unwrap();
        assert_eq!(session.cache_status(), CacheStatus::Miss);
    }
    let mut a = BTreeMap::new();
    let mut b = BTreeMap::new();
    files(first.path(), first.path(), &mut a);
    files(second.path(), second.path(), &mut b);
    assert_eq!(a.keys().collect::<Vec<_>>(), b.keys().collect::<Vec<_>>());
    for (path, bytes) in &a {
        assert!(bytes == &b[path], "different bytes: {}", path.display());
    }
    eprintln!(
        "two independent uncached exports: {} files byte-identical",
        a.len()
    );
}

#[test]
fn environment_search_matches_every_term_case_insensitively() {
    let all = vec![
        "Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_lrgtop_001.socpak".to_string(),
        "Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_smlfrnt_003_gm.socpak".to_string(),
        "Data/ObjectContainers/PU/system/stanton/stanton_skybox.socpak".to_string(),
    ];
    let hits = filter_environments(&all, "HANGAR hightech", 10);
    assert_eq!(hits, vec![all[0].clone()]);
    assert_eq!(filter_environments(&all, "hangar", 1).len(), 1);
    assert_eq!(filter_environments(&all, "", 10).len(), 3);
}

#[test]
#[ignore = "exports a hangar from the installed archive"]
fn live_hangar_package_preserves_a_non_unit_fog_multiplier() {
    let path = "Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_lrgtop_001.socpak";
    let session = Session::open(None, None).unwrap();
    let mut options = DecomposedOptions::default();
    options.geometry.materials = Materials::None;
    let bytes = session
        .export_environment_decomposed_mem_cached(path, &options, None)
        .unwrap()
        .value;
    let mut archive = tar::Archive::new(bytes.as_slice());
    let manifest = archive.entries().unwrap().next().unwrap().unwrap();
    assert_eq!(manifest.path().unwrap().file_name().unwrap(), "scene.json");
    let scene: serde_json::Value = serde_json::from_reader(manifest).unwrap();
    let has_non_unit_multiplier = scene["interiors"]
        .as_array()
        .unwrap()
        .iter()
        .flat_map(|interior| interior["lights"].as_array().into_iter().flatten())
        .filter_map(|light| light["fog_multiplier"].as_f64())
        .any(|value| value != 1.0);
    assert!(has_non_unit_multiplier, "{path} has no non-unit fog multiplier");
}

#[test]
fn environment_cache_key_is_separate_from_entities_and_stable() {
    let options = DecomposedOptions::default();
    let path = "Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_lrgtop_001.socpak";
    let env = environment_key("build", path, &options).unwrap();
    assert_eq!(env, environment_key("build", &path.replace('/', "\\"), &options).unwrap());
    assert_ne!(env, cache::package_key("build", path, &options).unwrap());
    assert_ne!(env, environment_key("other-build", path, &options).unwrap());
}
