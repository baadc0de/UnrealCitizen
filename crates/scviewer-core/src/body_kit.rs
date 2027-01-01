//! Select a body's authored geology, soils, ground and flora without sampling a climate point.
use super::*;

#[derive(Serialize)]
pub(crate) struct BodyKit {
    socpak: String,
    temperature_mc: [i32; 2],
    rain_mm: [i32; 2],
    max_soil_mm: i32,
    regions: Vec<String>,
    geologies: Vec<Geology>,
    soils: Vec<Soil>,
    pub projection: Vec<Ground>,
    pub medium: Vec<MediumNormal>,
}

#[derive(Serialize)]
struct Geology {
    guid: String,
    texture_set: Option<String>,
    rock_chances_ppm: BTreeMap<String, i32>,
}

#[derive(Serialize)]
struct Soil {
    guid: String,
    texture_set: Option<String>,
    beach: Option<bool>,
    stagnant_water: Option<bool>,
    trash: Option<bool>,
    acid: Option<bool>,
    sand: Option<bool>,
}

#[derive(Serialize)]
pub(crate) struct MediumNormal {
    slots: Vec<usize>,
    pub normal: Option<String>,
    #[serde(skip)]
    pub texture: String,
}

impl Library {
    pub(crate) fn select_body(&self, socpak: &str, archive: &str, body: &Value) -> Result<Kit> {
        let mut kit = Kit::new(archive, body)?;
        kit.version = 2;
        let mut fields = Fields {
            source: socpak,
            value: body,
            missing: &mut kit.missing,
        };
        let mut info = BodyKit {
            socpak: socpak.to_owned(),
            temperature_mc: fields
                .get::<[f64; 2]>("vTemperatureRange")
                .context("body temperature range")?
                .map(|v| scaled(v, MM)),
            rain_mm: fields
                .get::<[f64; 2]>("vAnnualRainfallRange")
                .context("body rainfall range")?
                .map(|v| scaled(v, 1.)),
            max_soil_mm: scaled(fields.get("fMaxSoilDepth").context("body soil depth")?, MM),
            regions: guids(&mut fields, "uniqueSeedSetGUIDs")?,
            soils: guids(&mut fields, "uniqueSoilSetGUIDs")?
                .into_iter()
                .map(|guid| self.body_soil(guid, fields.missing))
                .collect(),
            geologies: Vec::new(),
            projection: Vec::new(),
            medium: Vec::new(),
        };
        ensure!(
            info.regions.len() <= 64 && info.soils.len() <= 64,
            "body exclusion masks have at most 64 slots"
        );
        let geology = guids(&mut fields, "uniqueGeologySetGUIDs")?;
        let native: BTreeSet<_> = guids(&mut fields, "uniqueClimateAssetsGUIDs")?
            .into_iter()
            .collect();
        let mut rocks = BTreeMap::new();
        for guid in geology {
            info.geologies
                .push(self.body_geology(guid, fields.missing, &mut rocks)?);
        }
        kit.rocks = rocks.into_values().map(|(rock, _)| rock).collect();
        let mut sets = BTreeSet::new();
        sets.extend(
            info.geologies
                .iter()
                .filter_map(|g| g.texture_set.as_deref())
                .map(|guid| ("geotextureset", "geologyTextureSetGUID", guid)),
        );
        sets.extend(
            info.soils
                .iter()
                .filter_map(|s| s.texture_set.as_deref())
                .map(|guid| ("soiltextureset", "soilTextureSetGUID", guid)),
        );
        for (kind, field, guid) in sets {
            self.ground(body, kind, guid, field, fields.missing, &mut kit.ground);
        }
        let mut close: BTreeMap<usize, Ground> = BTreeMap::new();
        for layer in kit.ground.drain(..) {
            let set = layer.texture_set.clone();
            close
                .entry(layer.layer)
                .or_insert(layer)
                .texture_sets
                .push(set);
        }
        kit.ground = close.into_values().collect();
        info.extra_layers(body, &mut kit.ground)?;

        for guid in &native {
            if let Some(mut record) = self.record(
                "climasset",
                guid,
                "uniqueClimateAssetsGUIDs",
                &mut kit.missing,
            ) && let Some(species) = species(guid.clone(), &mut record, None, false)
            {
                kit.species.push(species);
            }
        }
        for ((extension, guid), (source, value)) in &self.0 {
            if extension != "climasset" || native.contains(guid) || !shared_climate_asset(source) {
                continue;
            }
            let mut missing = Vec::new();
            let mut record = Fields {
                source,
                value,
                missing: &mut missing,
            };
            if let Some(mut plant) = species(guid.clone(), &mut record, None, false)
                && info.fits_dry_ground(&plant)
            {
                plant.variants.retain(|v| v.spawn_on_water == Some(false));
                plant.shared_dry = true;
                kit.species.push(plant);
                kit.missing.extend(missing);
            }
        }
        kit.species.sort_by(|a, b| a.guid.cmp(&b.guid));
        kit.body = Some(info);
        kit.index_meshes()?;
        Ok(kit)
    }

    fn body_soil(&self, guid: String, missing: &mut Vec<Missing>) -> Soil {
        let mut record = self.record("soil", &guid, "uniqueSoilSetGUIDs", missing);
        let mut soil = Soil {
            guid,
            texture_set: None,
            beach: None,
            stagnant_water: None,
            trash: None,
            acid: None,
            sand: None,
        };
        if let Some(r) = record.as_mut() {
            soil.texture_set = r
                .get::<String>("soilTextureSetGUID")
                .map(|s| s.to_ascii_lowercase());
            soil.beach = r.get("bBeach");
            soil.stagnant_water = r.get("bStagnantWater");
            soil.trash = r.get("bTrash");
            soil.acid = r.get("bAcid");
        }
        if let Some(set) = &soil.texture_set
            && let Some(mut r) = self.record("soiltextureset", set, "soilTextureSetGUID", missing)
        {
            soil.sand = r.get("bSand");
        }
        soil
    }

    fn body_geology(
        &self,
        guid: String,
        missing: &mut Vec<Missing>,
        rocks: &mut BTreeMap<String, (Rock, f64)>,
    ) -> Result<Geology> {
        let mut geology = Geology {
            guid,
            texture_set: None,
            rock_chances_ppm: BTreeMap::new(),
        };
        if let Some(mut r) = self.record("geology", &geology.guid, "uniqueGeologySetGUIDs", missing)
        {
            geology.texture_set = r
                .get::<String>("geologyTextureSetGUID")
                .map(|s| s.to_ascii_lowercase());
            if let (Some(bins), Some(assets)) = (
                r.get::<Vec<f64>>("sizeProbabilities"),
                r.get::<Vec<String>>("scatteredAssets"),
            ) {
                ensure!(
                    !bins.is_empty(),
                    "{} has no rock probability bins",
                    r.source
                );
                for id in assets.into_iter().map(|s| s.to_ascii_lowercase()) {
                    if !rocks.contains_key(&id)
                        && let Some(mut asset) =
                            self.record("geoasset", &id, "scatteredAssets", r.missing)
                        && let Some(rock) = rock(id.clone(), &mut asset, None)
                    {
                        let min = asset.value["fAggregateSize"]
                            .as_f64()
                            .context("rock aggregate size")?;
                        rocks.insert(id.clone(), (rock, min));
                    }
                    if let Some((rock, min)) = rocks.get(&id) {
                        geology
                            .rock_chances_ppm
                            .insert(id, rock_chance(*min, rock.variants[0].cover, &bins));
                    }
                }
            }
        }
        Ok(geology)
    }
}

impl BodyKit {
    fn fits_dry_ground(&self, plant: &Species) -> bool {
        let limits = &plant.limits;
        let dry = self.rain_mm[0];
        limits.rain_mm.min <= dry
            && limits.rain_mm.max > dry
            && limits.temperature_mc.min < self.temperature_mc[1]
            && limits.temperature_mc.max > self.temperature_mc[0]
            && limits.soil_mm.min <= self.max_soil_mm
            && self.soils.iter().enumerate().any(|(i, soil)| {
                soil.sand == Some(true)
                    && soil.stagnant_water == Some(false)
                    && (plant.no_soils >> i) & 1 == 0
            })
            && self
                .regions
                .iter()
                .enumerate()
                .any(|(i, _)| (plant.no_regions >> i) & 1 == 0)
            && plant
                .variants
                .iter()
                .any(|v| v.spawn_on_water == Some(false))
    }

    fn extra_layers(&mut self, body: &Value, ground: &mut Vec<Ground>) -> Result<()> {
        let resolved = body
            .pointer("/textureLayers/groundLayers")
            .and_then(Value::as_array)
            .context("body has no resolved ground layers")?;
        let count =
            |field: &str| -> Result<usize> { Ok(serde_json::from_value(body[field].clone())?) };
        // The resolved table ends with the snow slots followed by the distant shading classes.
        let shading_start = resolved
            .len()
            .checked_sub(count("iVegTextureSets")?)
            .context("body shading layer count")?;
        let snow_start = shading_start
            .checked_sub(count("iSnowTextureSets")?)
            .context("body snow layer count")?;
        ground.extend(
            resolved
                .iter()
                .enumerate()
                .skip(snow_start)
                .filter_map(|(i, value)| {
                    layer(i, if i < shading_start { "snow" } else { "shading" }, value)
                }),
        );
        ground.sort_by_key(|layer| layer.layer);
        self.projection = body
            .pointer("/textureLayers/projectionLayers")
            .and_then(Value::as_array)
            .into_iter()
            .flatten()
            .enumerate()
            .filter_map(|(i, value)| layer(i, "biplanar", value))
            .collect();
        let mut normals = BTreeMap::<_, Vec<_>>::new();
        for (i, item) in body
            .pointer("/textureLayers/mediumLayers")
            .and_then(Value::as_array)
            .into_iter()
            .flatten()
            .enumerate()
        {
            if let Some(texture) = texture_name(item) {
                normals
                    .entry(texture.to_ascii_lowercase())
                    .or_default()
                    .push(i);
            }
        }
        self.medium = normals
            .into_iter()
            .map(|(texture, slots)| MediumNormal {
                slots,
                normal: None,
                texture,
            })
            .collect();
        Ok(())
    }
}

fn guids(r: &mut Fields<'_>, field: &str) -> Result<Vec<String>> {
    Ok(r.get::<Vec<String>>(field)
        .with_context(|| format!("{} has no {field}", r.source))?
        .into_iter()
        .map(|s| s.to_ascii_lowercase())
        .collect())
}

fn shared_climate_asset(path: &str) -> bool {
    let prefix = "data/libs/planets/climate_assets/";
    path.get(..prefix.len())
        .is_some_and(|start| start.eq_ignore_ascii_case(prefix))
}

fn texture_name(value: &Value) -> Option<&str> {
    value["textureName"].as_str().filter(|s| !s.is_empty())
}

fn layer(index: usize, usage: &'static str, value: &Value) -> Option<Ground> {
    Some(Ground {
        layer: index,
        usage,
        surface: value["surfaceTypeName"]
            .as_str()
            .unwrap_or_default()
            .to_owned(),
        texture: texture_name(value)?.to_owned(),
        texture_set: String::new(),
        texture_sets: Vec::new(),
        color: None,
        normal: None,
        smoothness: None,
        height: None,
        tile_mm: value["tileSize"].as_f64().map(|v| scaled(v, MM)),
    })
}
