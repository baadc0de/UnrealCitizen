//! A synthetic V5 library exercises the kit writer without an installed game.
use super::*;
use serde_json::json;

fn standing() -> Result<uc_pack::actor::Stance> {
    let actor: uc_pack::actor::Actor =
        serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json"))?;
    Ok(actor.stances[uc_pack::actor::STAND].clone())
}

#[test]
fn null_limit_sides_do_not_gate_or_fall_off() {
    let soil = Limit::new([0., 2.], MM, Some(0.), None);
    assert_eq!(soil.factor(3000), 1.);
    assert_eq!(soil.factor(-1), 0.);
    let rock = Limit::new([0., 2.], MM, None, Some(0.));
    assert_eq!(rock.factor(-1), 1.);
    assert_eq!(rock.factor(2001), 0.);
}

#[test]
fn kit_ground_tint_samples_the_body_lut_in_temperature_rows() -> Result<()> {
    let (mut key, _) = synthetic_kit(false)?;
    key.temperature_mc = 20_000;
    key.rain_mm = 250;
    let body = json!({
        "General": {"vTemperatureRange": [0, 20], "vAnnualRainfallRange": [0, 1000]},
        "nearColorGlossLUT": {"mip0": [
            [[10, 20, 30, 40], [50, 60, 70, 80]],
            [[90, 100, 110, 120], [130, 140, 150, 160]]
        ]}
    });
    assert_eq!(ground_tint(&body, &key), Some([90, 100, 110]));
    assert_eq!(ground_tint(&json!({}), &key), None);
    Ok(())
}

fn synthetic_library(with_peers: bool) -> Result<(Key, Value, Library)> {
    let key: Key = serde_json::from_value(json!({
        "seed": 2, "body": "sample.socpak", "geology": 0, "soil": 0, "region": 0,
        "height_mm": 5000, "temperature_mc": 10000, "rain_mm": 100,
        "soil_mm": 1000, "season_ppm": 0
    }))?;
    let body = json!({
        "tSphere": {"physProperties": {"fGravity": -1.25}},
        "uniqueClimateAssetsGUIDs": ["b", "a", "z"],
        "uniqueGeologySetGUIDs": ["g"], "uniqueSoilSetGUIDs": ["s"], "uniqueSeedSetGUIDs": ["p"],
        "textureLayers": {"groundLayers": [
            {"textureName": "demo_diff.tif", "surfaceTypeName": "soil", "tileSize": 2.5}
        ]}
    });
    let plant = json!({
        "geomPath": "Objects/Example.CGF", "matPath": "", "assetSize": 1.1255, "VariantProportion": 3,
        "nGrowthStageBucket": [0, 0], "bGroundCover": false, "vRandomScale": [0.5, 1.5],
        "biomeTag": 128, "vWidthFromBaseToTopMultiplier": [0.8, 1.2],
        "fRandomZOffsetMin": -0.1255, "fRandomZOffsetMax": 0.1255, "fSlopeAlignmentAmount": 0.5,
        "vRandomRotationMin": [-5, -10, -20], "vRandomRotationMax": [6, 11, 21],
        "vRandomRotationQuantization": [1, 2, 3], "ePromotionType": "eNone"
    });
    let mut harvestable = plant.clone();
    harvestable["geomPath"] = json!("objects/rejected.cgf");
    harvestable["ePromotionType"] = json!("eHarvestable");
    let mut sub_assets = vec![plant.clone(), harvestable];
    if with_peers {
        for mesh in ["objects/low.cgf", "objects/tall.cgf"] {
            let mut peer = plant.clone();
            peer["geomPath"] = json!(mesh);
            sub_assets.push(peer);
        }
    }
    let species = json!({
        "minElevation": 0, "maxElevation": 10, "elevationCurveImpact": 1, "elevationHighCurveImpact": 1,
        "minTemperature": 0, "maxTemperature": 20, "temperatureCurveImpact": 1,
        "minAnnualRainfall": 0, "maxAnnualRainfall": 200, "humidityCurveImpact": 1,
        "soilDepthMin": 0, "soilDepthMax": 2, "soilDepthCurve": 1,
        "optimalAggregateSize": 0, "aggregateSizeRange": 0.5, "bedrockCurveImpact": 1,
        "vSlopeRangeDeg": [0, 90], "optimalLuminosity": 100, "luminosityRange": 20,
        "luminosityCurveImpact": 1, "soilExclusionMask": 0, "seedExclusionMask": 0,
        "dominance": 2, "sparsity": 0.5, "fSeasonOffsetRange": 0.25,
        "historicGrowthFactorsSize0": [0, 0.1, 0.2], "historicGrowthFactorsSize1": [0.3, 0.4, 0.5],
        "historicGrowthModeA": "eDependency",
        "historicGrowthModeB": "eExclude", "historicGrowthModeC": "eMidGrey",
        "growthStageBuckets": [{"shadeDensity": 0.3}], "subAssets": sub_assets
    });
    let mut masked = species.clone();
    masked["seedExclusionMask"] = json!(1);
    let mut rock = plant.clone();
    for (field, value) in [
        ("geomPath", json!("objects/a.cgf")),
        ("size", json!([4, 1])),
        ("fAggregateSize", json!(0.25)),
        ("fAggregateSizeMax", json!(0.8)),
        ("fMaxSoilDepth", json!(2)),
        ("vSlopeRangeDeg", json!([0, 45])),
    ] {
        rock[field] = value;
    }
    rock["bGroundCover"] = json!(with_peers);
    let geology = json!({"scatteredAssets": ["r"], "sizeProbabilities": [0, 0.1, 0.2, 0.3],
        "geologyTextureSetGUID": "gt"});
    let layer = json!({"groundLayers": [{"textureName": "demo_diff.tif", "bIsBedrock": false}]});
    let mut library = Library::default();
    for (extension, guid, value) in [
        ("climasset", "a", species),
        ("climasset", "b", masked),
        ("geoasset", "r", rock),
        ("geology", "g", geology),
        ("soil", "s", json!({"soilTextureSetGUID": "st"})),
        ("soiltextureset", "st", layer),
        ("geotextureset", "gt", json!({"groundLayers": []})),
    ] {
        let path = format!("{guid}.{extension}");
        let mut value = value;
        value["GUID"] = json!(guid);
        library.insert(&path, value)?;
    }
    Ok((key, body, library))
}

fn synthetic_kit(with_peers: bool) -> Result<(Key, Kit)> {
    let (key, body, library) = synthetic_library(with_peers)?;
    Ok((key.clone(), library.select(key, "synthetic", &body)?))
}

fn synthetic_material_conflict() -> Result<(Key, Value, Library)> {
    let (key, body, mut library) = synthetic_library(false)?;
    let plant = &mut library
        .0
        .get_mut(&("climasset".into(), "a".into()))
        .unwrap()
        .1;
    let mut variant = plant["subAssets"][0].clone();
    variant["matPath"] = json!("objects/second");
    let variants = plant["subAssets"].as_array_mut().unwrap();
    variants.truncate(1);
    variants.push(variant);
    Ok((key, body, library))
}

#[test]
fn point_kit_refuses_distinct_materials_on_the_same_mesh() -> Result<()> {
    let (key, body, library) = synthetic_material_conflict()?;
    let Err(error) = library.select(key, "synthetic", &body) else {
        anyhow::bail!("point kit accepted conflicting mesh materials");
    };
    assert!(error.to_string().contains("conflicting kit materials"));
    Ok(())
}

#[test]
fn whole_body_kit_keeps_distinct_materials_on_the_same_mesh() -> Result<()> {
    let (key, mut body, library) = synthetic_material_conflict()?;
    body::whole_body_fields(&mut body);
    body["uniqueClimateAssetsGUIDs"] = json!(["a"]);
    let mut kit = library.select_body(&key.body, "synthetic", &body)?;
    let variants = &kit.species[0].variants;
    assert_eq!(kit.mesh_sources.len(), 3);
    assert_ne!(variants[0].mesh, variants[1].mesh);
    let scene = serde_json::to_vec(&json!({"interiors": [{"placements": [
        {"cgf_path": "data/objects/a.cgf", "mesh_asset": "rock.glb"},
        {"cgf_path": "data/objects/example.cgf", "mesh_asset": "tree.glb", "material_sidecar": "first.json"},
        {"cgf_path": "data/objects/example.cgf", "mesh_asset": "tree.glb", "material_sidecar": "second.json",
         "material_path": "Data/Objects/Second.mtl"}
    ]}]}))?;
    let glb = synthetic_glb(true, 3.)?;
    crate::kit_export::complete_meshes(
        &mut kit,
        &BTreeMap::from([
            ("packages/kit/scene.json".into(), scene.as_slice()),
            ("rock.glb".into(), glb.as_slice()),
            ("tree.glb".into(), glb.as_slice()),
            ("first.json".into(), br#"{}"#.as_slice()),
            ("second.json".into(), br#"{}"#.as_slice()),
        ]),
        &standing()?,
    )?;
    let result = serde_json::to_value(&kit)?;
    assert_eq!(result["meshes"][1]["material_sidecar"], "first.json");
    assert_eq!(result["meshes"][2]["material_sidecar"], "second.json");
    Ok(())
}

#[test]
fn kit_from_library() -> Result<()> {
    let (key, mut kit) = synthetic_kit(false)?;
    let scene = serde_json::to_vec(&json!({"interiors": [{"placements": [
        {"cgf_path": "Data/Objects/Example.cgf", "mesh_asset": "Data/Objects/example.glb", "material_sidecar": "tree.materials.json"},
        {"cgf_path": "Data/Objects/a.cgf", "mesh_asset": "Data/Objects/a.glb", "material_sidecar": "rock.materials.json"}
    ]}]}))?;
    let tree = synthetic_glb(true, 3.)?;
    let rock = synthetic_glb(false, 3.)?;
    crate::kit_export::complete_meshes(
        &mut kit,
        &BTreeMap::from([
            ("packages/kit_lod0_tex0/scene.json".into(), scene.as_slice()),
            ("data/objects/example.glb".into(), tree.as_slice()),
            ("data/objects/a.glb".into(), rock.as_slice()),
            (
                "tree.materials.json".into(),
                br#"{"collision_surfaces":"wood"}"#.as_slice(),
            ),
            (
                "rock.materials.json".into(),
                br#"{"submaterials":[{"surface_type":"stone",
                    "decoded_feature_flags":{"tokens":["CONFORM_TO_TERRAIN"]}}]}"#
                    .as_slice(),
            ),
        ]),
        &standing()?,
    )?;
    let result: Value = serde_json::from_slice(&serde_json::to_vec(&kit)?)?;
    assert_eq!(result["version"], 1);
    assert_eq!(result["archive"], "synthetic");
    assert_eq!(result["key"], serde_json::to_value(key)?);
    assert_eq!(result["gravity_um_s2"], -1_250_000);
    assert_eq!(result["species"].as_array().unwrap().len(), 1);
    assert_eq!(
        result["species"][0],
        json!({
            "guid": "a",
            "limits": {
                "height_mm": {"min": 0, "max": 10000, "low_ppm": 1000000, "high_ppm": 1000000},
                "temperature_mc": {"min": 0, "max": 20000, "low_ppm": 1000000, "high_ppm": 1000000},
                "rain_mm": {"min": 0, "max": 200, "low_ppm": 1000000, "high_ppm": 1000000},
                "soil_mm": {"min": 0, "max": 2000, "low_ppm": 1000000, "high_ppm": null},
                "rock_ppm": {"min": -500000, "max": 500000, "low_ppm": 1000000, "high_ppm": 1000000},
                "slope_mdeg": {"min": 0, "max": 90000, "low_ppm": 0, "high_ppm": 0},
                "light_ppm": {"min": 800000, "max": 1200000, "low_ppm": 1000000, "high_ppm": 1000000}
            },
            "no_soils": 0, "no_regions": 0, "dominance_ppm": 2000000, "sparsity_ppm": 500000, "season_ppm": 250000,
            "shade_ppm": [300000], "growth": {"weight_ppm": [[0,100000,200000],[300000,400000,500000],[0,0,0]],
                "mode": ["dependency", "exclude", "midgrey"]},
            "variants": [{"mesh": 1, "size_mm": 1126, "weight": 3, "stages": [0,0],
                "cover": false, "biome_tag": 128, "canopy_mm": 675, "scale_ppm": [500000,1500000], "z_mm": [-126,126],
                "turn_min_mdeg": [-11000,-6000,-21000], "turn_max_mdeg": [10000,5000,20000],
                "turn_step_mdeg": [2000,1000,3000], "slope_align_ppm": 500000}]
        })
    );
    assert_eq!(
        result["ground"][0],
        json!({
            "layer": 0, "use": "soil", "surface": "soil", "tile_mm": 2500,
            "color": null, "normal": null, "smoothness": null, "height": null
        })
    );
    // The record says 0.5; the material bends the mesh to the ground.
    assert_eq!(
        result["rocks"][0]["variants"][0]["slope_align_ppm"],
        1_000_000
    );
    let rock = &result["meshes"][0];
    assert_eq!(rock["id"], "data/objects/a.cgf");
    assert_eq!(rock["surface"], "stone");
    assert_eq!(rock["min_mm"], json!([0, 0, 0]));
    assert_eq!(rock["max_mm"], json!([0, 1000, 3000]));
    assert_eq!(rock["triangles"].as_array().unwrap().len(), 2);
    let mesh = &result["meshes"][1];
    assert_eq!(mesh["surface"], "wood");
    assert_eq!(mesh["stem_mm"], 500);
    assert_eq!(mesh["crown_mm"], 1000);
    let points: Vec<[i32; 3]> = serde_json::from_value(mesh["points_mm"].clone())?;
    assert_eq!(points.iter().map(|p| p[2]).min(), Some(-500));
    assert_eq!(points.iter().map(|p| p[2]).max(), Some(2500));
    let faces: Vec<[usize; 3]> = serde_json::from_value(mesh["triangles"].clone())?;
    assert_eq!((points.len(), faces.len()), (16, 16));
    for face in faces {
        let [a, b, c] = face.map(|i| glam::DVec3::from_array(points[i].map(f64::from)));
        let outward = glam::DVec3::new(a.x, a.y, 0.);
        assert!((b - a).cross(c - a).dot(outward) > 0.);
    }
    assert_eq!(result["rocks"][0]["chance_ppm"], 100000);
    assert_eq!(result["rocks"][0]["variants"][0]["size_mm"], 4000);
    assert_eq!(
        result["missing"],
        json!([
            {"source": "a.climasset", "field": "historicGrowthFactorsSize2"},
            {"source": "z", "field": "uniqueClimateAssetsGUIDs"},
            {"source": "data/objects/a.cgf", "field": "collision"}
        ])
    );
    assert_eq!(
        kit.mesh_sources
            .keys()
            .map(|source| source.path.as_str())
            .collect::<Vec<_>>(),
        ["data/objects/a.cgf", "data/objects/example.cgf"]
    );
    Ok(())
}

#[test]
fn a_tall_card_borrows_a_stem_but_a_low_card_and_cover_do_not() -> Result<()> {
    let (_, mut kit) = synthetic_kit(true)?;
    let scene = serde_json::to_vec(&json!({"interiors": [{"placements": [
        {"cgf_path": "data/objects/a.cgf", "mesh_asset": "rock.glb"},
        {"cgf_path": "data/objects/example.cgf", "mesh_asset": "tree.glb"},
        {"cgf_path": "data/objects/low.cgf", "mesh_asset": "low.glb"},
        {"cgf_path": "data/objects/tall.cgf", "mesh_asset": "tall.glb"}
    ]}]}))?;
    let tree = synthetic_glb(true, 3.)?;
    let low = synthetic_glb(false, 0.4)?;
    let tall = synthetic_glb(false, 0.7)?;
    crate::kit_export::complete_meshes(
        &mut kit,
        &BTreeMap::from([
            ("packages/kit/scene.json".into(), scene.as_slice()),
            ("rock.glb".into(), tall.as_slice()),
            ("tree.glb".into(), tree.as_slice()),
            ("low.glb".into(), low.as_slice()),
            ("tall.glb".into(), tall.as_slice()),
        ]),
        &standing()?,
    )?;
    let json = serde_json::to_value(&kit)?;
    let meshes = json["meshes"].as_array().unwrap();
    assert_eq!(meshes[3]["triangles"].as_array().unwrap().len(), 16);
    for i in [0, 2] {
        assert_eq!(meshes[i]["stem_mm"], 0);
        assert_eq!(meshes[i]["triangles"], json!([]));
    }
    assert_eq!(
        kit.missing
            .iter()
            .filter(|m| m.field == "collision")
            .map(|m| m.source.as_str())
            .collect::<Vec<_>>(),
        ["data/objects/tall.cgf"]
    );
    Ok(())
}

fn synthetic_glb(collider: bool, height: f32) -> Result<Vec<u8>> {
    use gltf::binary::{Glb, Header};
    let mut document = json!({
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes":[0]}],
        "nodes": [{"mesh": 0}], "meshes": [{"primitives": [{"attributes":{"POSITION":0},"material":0}]}],
        "materials": [{}], "buffers": [{"byteLength":36}],
        "bufferViews": [{"buffer":0, "byteLength":36}],
        "accessors": [{"bufferView":0, "componentType":5126, "count":3, "type":"VEC3"}]
    });
    if collider {
        document["nodes"][0]["extras"] = json!({"sc_physics": [{
            "kind":"capsule", "axis":[0,1,0], "center":[0,1,0], "radius":0.5, "half_height":1
        }]});
    }
    let bin = [[0f32, 0., 0.], [1., 0., 0.], [0., height, 0.]]
        .into_iter()
        .flatten()
        .flat_map(f32::to_le_bytes)
        .collect::<Vec<_>>();
    let glb = Glb {
        header: Header {
            magic: *b"glTF",
            version: 2,
            length: 0,
        },
        json: serde_json::to_vec(&document)?.into(),
        bin: Some(bin.into()),
    };
    Ok(glb.to_vec()?)
}

// This key is the single live archive witness for W6.
#[test]
#[ignore = "reads the installed game archive and exports the climate kit"]
fn kit_archive_counts() -> Result<()> {
    let key = Key {
        seed: 1,
        body: "Data/ObjectContainers/PU/system/nyx/nyx1.socpak".into(),
        geology: 2,
        soil: 3,
        region: 1,
        height_mm: 1_899_000,
        temperature_mc: 10_400,
        rain_mm: 1_187,
        soil_mm: 2_000,
        season_ppm: 500_000,
    };
    let scratch = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/codex");
    std::fs::create_dir_all(&scratch)?;
    let dir = tempfile::tempdir_in(scratch)?;
    let session = crate::Session::open(None, None)?;
    let output = session.export_kit(key, dir.path())?;
    let kit: Value = serde_json::from_slice(&output.manifest)?;
    let meshes = kit["meshes"].as_array().context("missing meshes")?;
    let species = kit["species"].as_array().context("missing species")?.len();
    let plants = meshes.iter().filter(|mesh| mesh["kind"] == "plant").count();
    let rocks = meshes.iter().filter(|mesh| mesh["kind"] == "rock").count();
    assert_eq!((species, plants, rocks), (6, 75, 11));
    assert!(
        meshes
            .iter()
            .any(|mesh| mesh["kind"] == "plant" && mesh["stem_mm"].as_i64().is_some_and(|r| r > 0))
    );
    assert!(meshes.iter().all(|mesh| {
        mesh["glb"]
            .as_str()
            .is_some_and(|path| dir.path().join(path).is_file())
    }));
    Ok(())
}

#[path = "body_kit_tests.rs"]
mod body;
