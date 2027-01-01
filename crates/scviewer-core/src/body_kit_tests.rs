//! Record-level fixtures and the whole-body archive witness.
use super::*;

#[test]
fn whole_body_keeps_large_rocks_and_species_outside_the_point() -> Result<()> {
    let (key, mut body, mut library) = synthetic_library(false)?;
    whole_body_fields(&mut body);
    body["uniqueClimateAssetsGUIDs"] = json!(["b", "A", "a", "z"]);
    body["uniqueGeologySetGUIDs"] = json!(["g", "other"]);
    library.insert(
        "other.geology",
        json!({
            "GUID": "other", "scatteredAssets": ["R"], "sizeProbabilities": [0.2, 0.4],
            "geologyTextureSetGUID": "gt",
        }),
    )?;
    let plant = value_mut(&mut library, "climasset", "a");
    plant["optimalAggregateSize"] = json!(1.);
    plant["vSlopeRangeDeg"] = json!([15, 50]);
    plant["subAssets"][0]["bSpawnOceanSurface"] = json!(true);
    let rock = value_mut(&mut library, "geoasset", "r");
    rock["fAggregateSize"] = json!(0.8);
    rock["size"] = json!([16, 9]);
    let point = library.select(key.clone(), "synthetic", &body)?;
    assert!(point.rocks.is_empty() && point.species.is_empty());
    let kit = serde_json::to_value(library.select_body(&key.body, "synthetic", &body)?)?;
    assert_eq!(kit["species"].as_array().unwrap().len(), 2);
    assert_eq!(kit["species"][0]["limits"]["slope_mdeg"]["min"], 15_000);
    assert_eq!(kit["species"][0]["limits"]["rock_ppm"]["min"], 500_000);
    assert_eq!(kit["species"][0]["variants"][0]["spawn_on_water"], true);
    assert_eq!(kit["rocks"][0]["variants"][0]["size_mm"], 16_000);
    assert_eq!(kit["rocks"].as_array().unwrap().len(), 1);
    assert_eq!(
        kit["body"]["geologies"][0]["rock_chances_ppm"]["r"],
        300_000
    );
    assert_eq!(
        kit["body"]["geologies"][1]["rock_chances_ppm"]["r"],
        400_000
    );
    assert!(
        kit["missing"]
            .as_array()
            .unwrap()
            .iter()
            .any(|m| { m["source"] == "z" && m["field"] == "uniqueClimateAssetsGUIDs" })
    );
    Ok(())
}

#[test]
fn whole_body_keeps_harvestable_species_and_marks_their_variants() -> Result<()> {
    let (key, mut body, mut library) = synthetic_library(false)?;
    whole_body_fields(&mut body);
    body["uniqueClimateAssetsGUIDs"] = json!(["a"]);
    let record = value_mut(&mut library, "climasset", "a");
    let variants = record["subAssets"].as_array_mut().unwrap();
    for variant in variants.iter_mut() {
        variant["ePromotionType"] = json!("eHarvestable");
        variant["bSpawnOceanSurface"] = json!(false);
    }
    let count = variants.len();
    let point = serde_json::to_value(library.select(key.clone(), "synthetic", &body)?)?;
    assert_eq!(point["species"], json!([]));
    let kit = serde_json::to_value(library.select_body(&key.body, "synthetic", &body)?)?;
    assert_eq!(kit["species"][0]["guid"], "a");
    let variants = kit["species"][0]["variants"].as_array().unwrap();
    assert_eq!(variants.len(), count);
    assert!(
        variants
            .iter()
            .all(|variant| variant["harvestable"] == true)
    );
    Ok(())
}

#[test]
fn body_lists_layer_slots_soils_and_shared_dry_plants() -> Result<()> {
    let (key, mut body, mut library) = synthetic_library(false)?;
    whole_body_fields(&mut body);
    body["iSnowTextureSets"] = json!(1);
    body["iVegTextureSets"] = json!(1);
    body["textureLayers"]["groundLayers"]
        .as_array_mut()
        .unwrap()
        .extend([
            json!({"textureName": "snow_diff.dds", "surfaceTypeName": "snow"}),
            json!({"textureName": "cover_diff.dds", "surfaceTypeName": "cover"}),
        ]);
    body["textureLayers"]["projectionLayers"] = json!([
        {"textureName": ""}, {"textureName": "cliff_diff.tif"},
    ]);
    body["textureLayers"]["mediumLayers"] = json!([
        {"textureName": "MEDIUM_ddn.tif"}, {"textureName": ""}, {"textureName": "medium_ddn.tif"},
    ]);
    let soil = value_mut(&mut library, "soil", "s");
    soil["bBeach"] = json!(true);
    soil["bStagnantWater"] = json!(false);
    soil["bTrash"] = json!(false);
    soil["bAcid"] = json!(true);
    value_mut(&mut library, "soiltextureset", "st")["bSand"] = json!(true);
    let mut shared = value_mut(&mut library, "climasset", "a").clone();
    shared["subAssets"][0]["bSpawnOceanSurface"] = json!(false);
    let mut wet = shared.clone();
    wet["minAnnualRainfall"] = json!(80);
    let mut floating = shared.clone();
    floating["subAssets"][0]["bSpawnOceanSurface"] = json!(true);
    for (guid, mut record) in [("dry", shared), ("wet", wet), ("floating", floating)] {
        record["GUID"] = json!(guid);
        library.insert(
            &format!("Data/Libs/Planets/climate_assets/{guid}.climasset"),
            record,
        )?;
    }
    let kit = serde_json::to_value(library.select_body(&key.body, "synthetic", &body)?)?;
    assert_eq!(kit["ground"][1]["use"], "snow");
    assert_eq!(kit["ground"][2]["use"], "shading");
    assert_eq!(kit["body"]["projection"][0]["layer"], 1);
    assert_eq!(kit["body"]["medium"][0]["slots"], json!([0, 2]));
    assert_eq!(kit["body"]["soils"][0]["beach"], true);
    assert_eq!(kit["body"]["soils"][0]["stagnant_water"], false);
    assert_eq!(kit["body"]["soils"][0]["trash"], false);
    assert_eq!(kit["body"]["soils"][0]["acid"], true);
    let shared: Vec<_> = kit["species"]
        .as_array()
        .unwrap()
        .iter()
        .filter(|s| s["shared_dry"] == true)
        .map(|s| s["guid"].as_str().unwrap())
        .collect();
    assert_eq!(shared, ["dry"]);
    Ok(())
}

pub(super) fn whole_body_fields(body: &mut Value) {
    body["vTemperatureRange"] = json!([0, 20]);
    body["vAnnualRainfallRange"] = json!([0, 200]);
    body["fMaxSoilDepth"] = json!(2);
    body["iSnowTextureSets"] = json!(0);
    body["iVegTextureSets"] = json!(0);
}

fn value_mut<'a>(library: &'a mut Library, extension: &str, guid: &str) -> &'a mut Value {
    &mut library
        .0
        .get_mut(&(extension.into(), guid.into()))
        .unwrap()
        .1
}

#[test]
#[ignore = "reads the installed game archive and exports the whole body"]
fn whole_body_kit_archive_counts() -> Result<()> {
    let path = "Data/ObjectContainers/PU/system/nyx/nyx1.socpak";
    let mut session = crate::Session::open(None, None)?;
    let p4k = &session.loaded()?.p4k;
    let (body, _) = read_body(p4k, path, None)?;
    let library = Library::from_archive(p4k)?;
    let ids = |field: &str| -> Result<Vec<String>> {
        Ok(serde_json::from_value::<Vec<String>>(body[field].clone())?
            .into_iter()
            .map(|s| s.to_ascii_lowercase())
            .collect())
    };
    let mut native = BTreeSet::new();
    let mut absent = BTreeSet::new();
    for guid in ids("uniqueClimateAssetsGUIDs")? {
        if library.0.contains_key(&("climasset".into(), guid.clone())) {
            native.insert(guid);
        } else {
            absent.insert(guid);
        }
    }
    let indexed = library
        .0
        .keys()
        .filter(|(kind, _)| kind == "climasset")
        .count();
    println!(
        "P4K climasset census: {indexed} records, {} native matches, absent GUIDs {absent:?}",
        native.len()
    );
    let records = |kind: &str, ids: Vec<String>| -> Result<Vec<&Value>> {
        ids.into_iter()
            .map(|guid| {
                library
                    .0
                    .get(&(kind.to_owned(), guid.clone()))
                    .map(|(_, v)| v)
                    .with_context(|| format!("missing {kind} {guid}"))
            })
            .collect()
    };
    let geologies = records("geology", ids("uniqueGeologySetGUIDs")?)?;
    let soils = records("soil", ids("uniqueSoilSetGUIDs")?)?;
    let mut rock_ids = BTreeSet::new();
    for geo in &geologies {
        for id in geo["scatteredAssets"]
            .as_array()
            .context("geology has no rock list")?
        {
            let id = id.as_str().context("rock GUID")?.to_ascii_lowercase();
            if records("geoasset", vec![id.clone()])?[0]["ePromotionType"] != "eHarvestable" {
                rock_ids.insert(id);
            }
        }
    }
    let entries = |name: &str| -> Result<&Vec<Value>> {
        body["textureLayers"][name]
            .as_array()
            .with_context(|| format!("no {name} slots"))
    };
    let resolved = entries("groundLayers")?;
    let mut textures = BTreeSet::new();
    for (parents, id_field, kind) in [
        (&geologies, "geologyTextureSetGUID", "geotextureset"),
        (&soils, "soilTextureSetGUID", "soiltextureset"),
    ] {
        for parent in parents {
            let id = parent[id_field]
                .as_str()
                .context("texture set GUID")?
                .to_ascii_lowercase();
            for entry in records(kind, vec![id])?[0]["groundLayers"]
                .as_array()
                .context("no ground layers")?
            {
                textures.insert(
                    entry["textureName"]
                        .as_str()
                        .context("ground texture name")?,
                );
            }
        }
    }
    let snow = body["snowTextures"]
        .as_array()
        .context("no snow textures")?;
    let shading = usize::try_from(
        body["iVegTextureSets"]
            .as_u64()
            .context("no shading slot count")?,
    )?;
    let expected_close = textures.len() + snow.len() + shading;
    let medium: BTreeSet<_> = entries("mediumLayers")?
        .iter()
        .filter_map(|v| v["textureName"].as_str().filter(|s| !s.is_empty()))
        .collect();
    let projection = entries("projectionLayers")?
        .iter()
        .filter(|v| v["textureName"].as_str().is_some_and(|s| !s.is_empty()))
        .count();
    assert!(expected_close <= resolved.len());

    // Cancel at the mesh phase before doing the one full body export.
    let token = crate::CancelToken::default();
    let observer = token.clone();
    session.set_progress_callback(Some(std::sync::Arc::new(move |_, phase| {
        if phase == "Resolving interior placements" {
            observer.cancel();
        }
    })));
    let error = session.export_body_kit_mem(path, Some(&token)).unwrap_err();
    assert_eq!(
        error.downcast_ref::<crate::Error>(),
        Some(&crate::Error::Cancelled)
    );
    session.set_progress_callback(None);
    let bytes = session.export_body_kit_mem(path, None)?;
    let mut tar = tar::Archive::new(bytes.as_slice());
    let mut files = BTreeSet::new();
    let mut kit = Value::Null;
    for entry in tar.entries()? {
        let entry = entry?;
        let name = entry.path()?.to_string_lossy().replace('\\', "/");
        if name == "kit.json" {
            kit = serde_json::from_reader(entry)?;
        }
        assert!(files.insert(name.to_ascii_lowercase()));
    }
    let species = kit["species"].as_array().context("no species")?;
    let actual_native: BTreeSet<String> = species
        .iter()
        .filter(|s| s["shared_dry"] != true)
        .map(|s| Ok(s["guid"].as_str().context("species GUID")?.to_owned()))
        .collect::<Result<_>>()?;
    let actual_absent: BTreeSet<String> = kit["missing"]
        .as_array()
        .context("no missing list")?
        .iter()
        .filter(|m| m["field"] == "uniqueClimateAssetsGUIDs")
        .map(|m| {
            Ok(m["source"]
                .as_str()
                .context("missing species GUID")?
                .to_owned())
        })
        .collect::<Result<_>>()?;
    assert_eq!(actual_native, native);
    assert_eq!(actual_absent, absent);
    let shared: Vec<_> = species.iter().filter(|s| s["shared_dry"] == true).collect();
    assert!(!shared.is_empty());
    assert_eq!(species.len(), native.len() + shared.len());
    let actual_rocks: BTreeSet<String> = kit["rocks"]
        .as_array()
        .context("no rocks")?
        .iter()
        .map(|r| Ok(r["guid"].as_str().context("export rock GUID")?.to_owned()))
        .collect::<Result<_>>()?;
    assert_eq!(actual_rocks, rock_ids);
    let ground = kit["ground"].as_array().context("no ground layers")?;
    assert_eq!(ground.len(), expected_close);
    assert_eq!(
        ground.iter().filter(|g| g["use"] == "snow").count(),
        snow.len()
    );
    assert_eq!(
        ground.iter().filter(|g| g["use"] == "shading").count(),
        shading
    );
    let normals = kit["body"]["medium"]
        .as_array()
        .context("no medium normals")?;
    let cliff = kit["body"]["projection"]
        .as_array()
        .context("no biplanar layers")?;
    assert_eq!(normals.len(), medium.len());
    assert_eq!(cliff.len(), projection);
    let package_has = |v: &Value| {
        v.as_str()
            .is_some_and(|s| files.contains(&s.to_ascii_lowercase()))
    };
    assert!(normals.iter().all(|l| package_has(&l["normal"])));
    for layer in ground.iter().chain(cliff) {
        assert!(
            package_has(&layer["color"]),
            "missing color for {} slot {}",
            layer["use"],
            layer["layer"]
        );
    }
    for layer in cliff {
        assert!(
            package_has(&layer["normal"]) && package_has(&layer["height"]),
            "missing normal or height for projection slot {}",
            layer["layer"]
        );
    }
    let meshes = kit["meshes"].as_array().context("no meshes")?;
    assert!(meshes.iter().all(|m| package_has(&m["glb"])));
    for plant in &shared {
        let mesh = plant["variants"][0]["mesh"]
            .as_u64()
            .context("shared mesh index")?;
        println!(
            "shared dry {} {}",
            plant["guid"], meshes[mesh as usize]["id"]
        );
    }
    println!(
        "body kit: {} shared dry, {} rocks, {} ground, {} biplanar, {} medium, {} meshes",
        shared.len(),
        actual_rocks.len(),
        ground.len(),
        cliff.len(),
        normals.len(),
        meshes.len()
    );
    Ok(())
}
