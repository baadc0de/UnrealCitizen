//! Read V5 planet library records for point and whole-body kits.
use crate::archive::Archive;
use anyhow::{Context, Result, ensure};
use serde::{Deserialize, Serialize, de::DeserializeOwned};
use serde_json::Value;
use starbreaker_p4k::MappedP4k;
use std::collections::{BTreeMap, BTreeSet};

#[path = "body_kit.rs"]
mod body_kit;
use body_kit::BodyKit;

#[derive(Clone, Deserialize, Serialize)]
pub struct Key {
    pub seed: u64,
    pub body: String,
    pub geology: usize,
    pub soil: usize,
    pub region: usize,
    pub height_mm: i32,
    pub temperature_mc: i32,
    pub rain_mm: i32,
    pub soil_mm: i32,
    pub season_ppm: i32,
}

#[derive(Serialize)]
pub(crate) struct Kit {
    pub version: u8,
    archive: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    key: Option<Key>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub body: Option<BodyKit>,
    gravity_um_s2: i64,
    pub meshes: Vec<crate::kit_export::Mesh>,
    species: Vec<Species>,
    rocks: Vec<Rock>,
    pub ground: Vec<Ground>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub ground_tint_srgb: Option<[u8; 3]>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub cover_tint_srgb: Option<[u8; 3]>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub litter_tint_srgb: Option<[u8; 3]>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub bedrock_slope_mdeg: Option<i32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub standing_height_mm: Option<u32>,
    #[serde(skip)]
    pub cover_luts: BTreeSet<String>,
    #[serde(skip)]
    pub litter_luts: BTreeSet<String>,
    pub missing: Vec<Missing>,
    #[serde(skip)]
    pub mesh_sources: BTreeMap<MeshKey, &'static str>,
}

#[derive(Clone, PartialEq, Eq, PartialOrd, Ord)]
pub(crate) struct MeshKey {
    pub path: String,
    pub material: Option<String>,
}

#[derive(Serialize)]
pub(crate) struct Ground {
    pub layer: usize,
    #[serde(rename = "use")]
    pub usage: &'static str,
    pub surface: String,
    pub color: Option<String>,
    pub normal: Option<String>,
    pub smoothness: Option<String>,
    pub height: Option<String>,
    pub tile_mm: Option<i32>,
    #[serde(skip_serializing_if = "Vec::is_empty")]
    texture_sets: Vec<String>,
    #[serde(skip)]
    pub texture: String,
    #[serde(skip)]
    texture_set: String,
}

impl Kit {
    pub(crate) fn cover_meshes(&self) -> impl Iterator<Item = usize> {
        self.species.iter().flat_map(|species| &species.variants)
            .filter(|variant| variant.cover && !variant.litter)
            .map(|variant| variant.mesh)
    }

    fn new(archive: &str, body: &Value) -> Result<Self> {
        let gravity = body
            .pointer("/tSphere/physProperties/fGravity")
            .and_then(Value::as_f64)
            .context("body has no fGravity")?;
        Ok(Self {
            version: 1,
            archive: archive.to_owned(),
            key: None,
            body: None,
            gravity_um_s2: -(gravity.abs() * PPM).round() as i64,
            meshes: Vec::new(),
            species: Vec::new(),
            rocks: Vec::new(),
            ground: Vec::new(),
            ground_tint_srgb: None,
            cover_tint_srgb: None,
            litter_tint_srgb: None,
            bedrock_slope_mdeg: body
                .pointer("/tSphere/fBedrockSlopeCutoff")
                .and_then(Value::as_f64)
                .filter(|&v| (0.0..=1.0).contains(&v))
                .map(|v| scaled((1.0 - v).acos().to_degrees(), MM)),
            standing_height_mm: None,
            cover_luts: BTreeSet::new(),
            litter_luts: BTreeSet::new(),
            missing: Vec::new(),
            mesh_sources: BTreeMap::new(),
        })
    }

    fn index_meshes(&mut self) -> Result<()> {
        let variants = self
            .species
            .iter()
            .flat_map(|s| s.variants.iter().map(|v| (v, "plant")))
            .chain(self.rocks.iter().map(|r| (&r.variants[0], "rock")));
        for (variant, kind) in variants {
            ensure!(
                self.mesh_sources
                    .insert(variant.source.clone(), kind)
                    .is_none_or(|old| old == kind),
                "mesh {} is both a plant and a rock",
                variant.source.path
            );
        }
        if self.version == 1 {
            let mut paths = BTreeSet::new();
            for source in self.mesh_sources.keys() {
                ensure!(
                    paths.insert(&source.path),
                    "mesh {} has conflicting kit materials",
                    source.path
                );
            }
        }
        let indices: BTreeMap<_, _> = self.mesh_sources.keys().zip(0..).collect();
        for variant in self
            .species
            .iter_mut()
            .flat_map(|s| &mut s.variants)
            .chain(self.rocks.iter_mut().flat_map(|r| &mut r.variants))
        {
            variant.mesh = indices[&variant.source];
        }
        self.cover_luts = self
            .species
            .iter()
            .filter_map(|s| s.cover_lut.clone())
            .collect();
        self.litter_luts = self
            .species
            .iter()
            .filter_map(|s| s.litter_lut.clone())
            .collect();
        Ok(())
    }

    /// The viewer's static plant materials cannot draw an authored far-distance impostor.
    pub(crate) fn omit_billboard_plants(&mut self) {
        self.species.retain_mut(|plant| {
            plant.variants.retain(|variant| variant.cover || self.meshes[variant.mesh].render_triangles > 2);
            !plant.variants.is_empty()
        });
    }

    /// Add a resolved sand layer for planet prep, outside the valley's climate selection.
    pub(crate) fn add_sand(&mut self, body: &Value) -> Result<()> {
        let sand = |surface: &str| {
            let surface = surface.to_ascii_lowercase();
            surface == "sand" || surface.starts_with("sand_")
        };
        if self.ground.iter().any(|layer| sand(&layer.surface)) {
            return Ok(());
        }
        let layers = body
            .pointer("/textureLayers/groundLayers")
            .and_then(Value::as_array)
            .context("the body has no resolved ground layers")?;
        let (layer, surface, texture, tile_mm) = layers
            .iter()
            .enumerate()
            .find_map(|(i, layer)| {
                let surface = layer["surfaceTypeName"].as_str().filter(|s| sand(s))?;
                let texture = layer["textureName"].as_str().filter(|s| !s.is_empty())?;
                Some((
                    i,
                    surface,
                    texture,
                    layer["tileSize"].as_f64().map(|v| scaled(v, MM)),
                ))
            })
            .context("the body's resolved ground layers name no sand surface")?;
        self.ground.push(Ground {
            layer,
            usage: "sand",
            surface: surface.to_owned(),
            texture: texture.to_owned(),
            texture_set: String::new(),
            color: None,
            normal: None,
            smoothness: None,
            height: None,
            tile_mm,
            texture_sets: Vec::new(),
        });
        Ok(())
    }
}

#[derive(Serialize)]
pub(crate) struct Missing {
    pub source: String,
    pub field: String,
}

#[derive(Serialize)]
struct Species {
    guid: String,
    #[serde(skip_serializing_if = "std::ops::Not::not")]
    shared_dry: bool,
    limits: SpeciesLimits,
    no_soils: u64,
    no_regions: u64,
    dominance_ppm: i32,
    sparsity_ppm: i32,
    season_ppm: i32,
    shade_ppm: Vec<i32>,
    growth: Growth,
    variants: Vec<Variant>,
    #[serde(skip)]
    cover_lut: Option<String>,
    #[serde(skip)]
    litter_lut: Option<String>,
}

#[derive(Serialize)]
struct Growth {
    weight_ppm: [[i32; 3]; 3],
    mode: [&'static str; 3],
}

#[derive(Serialize)]
struct Rock {
    guid: String,
    limits: RockLimits,
    #[serde(skip_serializing_if = "Option::is_none")]
    chance_ppm: Option<i32>,
    variants: [Variant; 1],
}

#[derive(Serialize)]
struct Variant {
    mesh: usize,
    #[serde(skip)]
    source: MeshKey,
    size_mm: i32,
    weight: u32,
    stages: [u32; 2],
    cover: bool,
    #[serde(skip_serializing_if = "std::ops::Not::not")]
    harvestable: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    spawn_on_water: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    biome_tag: Option<u64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    canopy_mm: Option<i32>,
    #[serde(skip_serializing_if = "std::ops::Not::not")]
    litter: bool,
    scale_ppm: [i32; 2],
    z_mm: [i32; 2],
    turn_min_mdeg: [i32; 3],
    turn_max_mdeg: [i32; 3],
    turn_step_mdeg: [i32; 3],
    slope_align_ppm: i32,
}

#[derive(Serialize)]
struct SpeciesLimits {
    height_mm: Limit,
    temperature_mc: Limit,
    rain_mm: Limit,
    soil_mm: Limit,
    rock_ppm: Limit,
    slope_mdeg: Limit,
    light_ppm: Limit,
}

#[derive(Serialize)]
struct RockLimits {
    soil_mm: Limit,
    rock_ppm: Limit,
    slope_mdeg: Limit,
}

#[derive(Serialize)]
struct Limit {
    min: i32,
    max: i32,
    low_ppm: Option<i32>,
    high_ppm: Option<i32>,
}

const PPM: f64 = 1_000_000.;
const MM: f64 = 1_000.;

fn scaled(value: f64, scale: f64) -> i32 {
    (value * scale).round() as i32
}

pub(crate) fn asset_path(value: &str) -> String {
    let path = value
        .replace('\\', "/")
        .trim_start_matches('/')
        .to_ascii_lowercase();
    if path.starts_with("data/") {
        path
    } else {
        format!("data/{path}")
    }
}

impl Limit {
    fn new([min, max]: [f64; 2], scale: f64, low: Option<f64>, high: Option<f64>) -> Self {
        Self {
            min: scaled(min, scale),
            max: scaled(max, scale),
            low_ppm: low.map(|v| scaled(v, PPM)),
            high_ppm: high.map(|v| scaled(v, PPM)),
        }
    }

    fn symmetric([min, max]: [f64; 2], scale: f64, impact: f64) -> Self {
        Self::new([min, max], scale, Some(impact), Some(impact))
    }

    fn factor(&self, x: i32) -> f64 {
        if (self.low_ppm.is_some() && x < self.min) || (self.high_ppm.is_some() && x > self.max) {
            return 0.;
        }
        let middle = (f64::from(self.min) + f64::from(self.max)) * 0.5;
        let side = |edge: i32, impact: Option<i32>| match impact {
            None | Some(0) => 1.,
            Some(p) => {
                let edge = f64::from(edge);
                let t = if edge == middle {
                    1.
                } else {
                    ((f64::from(x) - edge) / (middle - edge)).clamp(0., 1.)
                };
                (t * t * (3. - 2. * t)).powf(f64::from(p) / PPM)
            }
        };
        side(self.min, self.low_ppm) * side(self.max, self.high_ppm)
    }
}

impl Kit {
    /// Mesh contact is shared by its variants, so cover use rules out a proxy.
    pub(crate) fn proxy_scale_ppm(&self, mesh: usize) -> Option<i32> {
        let variants = self
            .species
            .iter()
            .flat_map(|s| &s.variants)
            .chain(self.rocks.iter().flat_map(|r| &r.variants));
        let mut largest = None;
        for variant in variants.filter(|v| v.mesh == mesh) {
            if variant.cover {
                return None;
            }
            largest = largest.max(Some(variant.scale_ppm[1]));
        }
        largest
    }

    /// The client's shader bends such a mesh to the ground below it. The valley's instances are rigid:
    /// lay them along the slope, whatever alignment the record gives.
    pub(crate) fn lay_on_slope(&mut self, mesh: usize) {
        self.species
            .iter_mut()
            .flat_map(|s| &mut s.variants)
            .chain(self.rocks.iter_mut().flat_map(|r| &mut r.variants))
            .filter(|v| v.mesh == mesh)
            .for_each(|v| v.slope_align_ppm = scaled(1., PPM));
    }

    /// Non-cover variants of the same species can describe the stem of a card mesh.
    pub(crate) fn stem_peers(&self, mesh: usize) -> impl Iterator<Item = usize> + '_ {
        self.species
            .iter()
            .filter(move |s| s.variants.iter().any(|v| v.mesh == mesh && !v.cover))
            .flat_map(|s| s.variants.iter())
            .filter(move |v| v.mesh != mesh && !v.cover)
            .map(|v| v.mesh)
    }
}

struct Fields<'a> {
    source: &'a str,
    value: &'a Value,
    missing: &'a mut Vec<Missing>,
}

impl Fields<'_> {
    fn get<T: DeserializeOwned>(&mut self, field: &str) -> Option<T> {
        let value = self
            .value
            .get(field)
            .and_then(|v| serde_json::from_value(v.clone()).ok());
        if value.is_none() {
            missing(self.missing, self.source, field);
        }
        value
    }

    fn range(&mut self, min: &str, max: &str) -> Option<[f64; 2]> {
        Some([self.get(min)?, self.get(max)?])
    }

    fn around(&mut self, optimum: &str, range: &str) -> Option<[f64; 2]> {
        let [v, r] = self.range(optimum, range)?;
        Some([v - r, v + r])
    }
}

pub(crate) fn missing(list: &mut Vec<Missing>, source: &str, field: &str) {
    list.push(Missing {
        source: source.to_owned(),
        field: field.to_owned(),
    });
}

impl SpeciesLimits {
    fn read(r: &mut Fields<'_>) -> Option<Self> {
        Some(Self {
            height_mm: Limit::new(
                r.range("minElevation", "maxElevation")?,
                MM,
                Some(r.get("elevationCurveImpact")?),
                Some(r.get("elevationHighCurveImpact")?),
            ),
            temperature_mc: Limit::symmetric(
                r.range("minTemperature", "maxTemperature")?,
                MM,
                r.get("temperatureCurveImpact")?,
            ),
            rain_mm: Limit::symmetric(
                r.range("minAnnualRainfall", "maxAnnualRainfall")?,
                1.,
                r.get("humidityCurveImpact")?,
            ),
            soil_mm: Limit::new(
                r.range("soilDepthMin", "soilDepthMax")?,
                MM,
                Some(r.get("soilDepthCurve")?),
                None,
            ),
            rock_ppm: Limit::symmetric(
                r.around("optimalAggregateSize", "aggregateSizeRange")?,
                PPM,
                r.get("bedrockCurveImpact")?,
            ),
            slope_mdeg: Limit::symmetric(r.get("vSlopeRangeDeg")?, MM, 0.),
            light_ppm: Limit::symmetric(
                r.around("optimalLuminosity", "luminosityRange")?,
                PPM / 100.,
                r.get("luminosityCurveImpact")?,
            ),
        })
    }

    fn vitality(&self, key: &Key) -> f64 {
        self.height_mm.factor(key.height_mm)
            * self.temperature_mc.factor(key.temperature_mc)
            * self.rain_mm.factor(key.rain_mm)
            * self.soil_mm.factor(key.soil_mm)
            * self.rock_ppm.factor(0)
            * self.slope_mdeg.factor(0)
    }
}

impl Variant {
    fn read(r: &mut Fields<'_>, plant: bool) -> Option<Self> {
        let geom: String = r.get("geomPath")?;
        if geom.is_empty() {
            missing(r.missing, r.source, "geomPath");
            return None;
        }
        let material: Option<String> = r.get("matPath");
        let turn = |[x, y, z]: [f64; 3]| [y, x, z];
        let (min, max) = (
            turn(r.get("vRandomRotationMin")?),
            turn(r.get("vRandomRotationMax")?),
        );
        let size = if plant {
            r.get("assetSize")?
        } else {
            let [x, y]: [f64; 2] = r.get("size")?;
            x.max(y)
        };
        let cover = r.get("bGroundCover")?;
        let biome_tag = plant.then(|| r.value["biomeTag"].as_u64()).flatten();
        // Untagged cover and untagged fallen sub-assets supply litter in this valley.
        let litter = plant
            && biome_tag == Some(0)
            && (cover || r.value["bGravityAligned"].as_bool() == Some(false));
        // StarCitizen.exe 5.0.205.51942 sub_1406f00f0 reads the two shade width multipliers.
        let canopy_mm = (plant && !cover && !litter)
            .then(|| r.get::<[f64; 2]>("vWidthFromBaseToTopMultiplier"))
            .flatten()
            .map(|[_, top]| scaled(size * top / 2., MM));
        Some(Self {
            mesh: 0,
            source: MeshKey {
                path: asset_path(&geom),
                material: material.filter(|m| !m.is_empty()).map(|m| {
                    let mut path = asset_path(&m);
                    if !path.ends_with(".mtl") {
                        path.push_str(".mtl");
                    }
                    path
                }),
            },
            size_mm: scaled(size, MM),
            weight: if plant {
                r.get("VariantProportion")?
            } else {
                1
            },
            stages: if plant {
                r.get("nGrowthStageBucket")?
            } else {
                [0, 0]
            },
            cover,
            harvestable: false,
            spawn_on_water: None,
            biome_tag,
            canopy_mm,
            litter,
            scale_ppm: r.get::<[f64; 2]>("vRandomScale")?.map(|v| scaled(v, PPM)),
            z_mm: r
                .range("fRandomZOffsetMin", "fRandomZOffsetMax")?
                .map(|v| scaled(v, MM)),
            turn_min_mdeg: max.map(|v| scaled(-v, MM)),
            turn_max_mdeg: min.map(|v| scaled(-v, MM)),
            turn_step_mdeg: turn(r.get("vRandomRotationQuantization")?).map(|v| scaled(v, MM)),
            slope_align_ppm: scaled(r.get("fSlopeAlignmentAmount")?, PPM),
        })
    }
}

fn growth_mode(r: &mut Fields<'_>, field: &str) -> Option<&'static str> {
    match r.get::<String>(field)?.as_str() {
        "eDependency" => Some("dependency"),
        "eExclude" => Some("exclude"),
        "eMidGrey" => Some("midgrey"),
        _ => {
            missing(r.missing, r.source, field);
            None
        }
    }
}

fn species(guid: String, r: &mut Fields<'_>, key: Option<&Key>, land_only: bool) -> Option<Species> {
    let limits = SpeciesLimits::read(r)?;
    let no_soils: u64 = r.get("soilExclusionMask")?;
    let no_regions: u64 = r.get("seedExclusionMask")?;
    if key.is_some_and(|key| {
        (no_soils >> key.soil) & 1 != 0
            || (no_regions >> key.region) & 1 != 0
            || limits.vitality(key) < 0.4
    }) {
        return None;
    }
    let variants: Vec<_> = r
        .get::<Vec<Value>>("subAssets")?
        .iter()
        .enumerate()
        .filter_map(|(i, value)| {
            let source = format!("{}:subAssets[{i}]", r.source);
            let mut v = Fields {
                source: &source,
                value,
                missing: r.missing,
            };
            let harvestable = v.get::<String>("ePromotionType")? == "eHarvestable";
            if (harvestable && key.is_some()) || (land_only && v.value["bSpawnOceanSurface"] == true) {
                return None;
            }
            let mut variant = Variant::read(&mut v, true)?;
            if key.is_none() {
                variant.harvestable = harvestable;
                variant.spawn_on_water = v.get("bSpawnOceanSurface");
            }
            Some(variant)
        })
        .collect();
    if variants.is_empty() {
        return None;
    }
    // Absent growth weights have no effect (StarCitizen.exe 5.0.205.51942 sub_1406e4270).
    let weights = |r: &mut Fields<'_>, name| {
        r.get::<[f64; 3]>(name)
            .unwrap_or_default()
            .map(|v| scaled(v, PPM))
    };
    Some(Species {
        guid,
        shared_dry: false,
        limits,
        no_soils,
        no_regions,
        dominance_ppm: scaled(r.get("dominance")?, PPM),
        sparsity_ppm: scaled(r.get("sparsity")?, PPM),
        season_ppm: scaled(r.get("fSeasonOffsetRange")?, PPM),
        shade_ppm: r
            .get::<Vec<Value>>("growthStageBuckets")?
            .iter()
            .enumerate()
            .map(|(i, value)| {
                let source = format!("{}:growthStageBuckets[{i}]", r.source);
                let mut stage = Fields {
                    source: &source,
                    value,
                    missing: r.missing,
                };
                stage.get("shadeDensity").map(|v| scaled(v, PPM))
            })
            .collect::<Option<_>>()?,
        growth: Growth {
            weight_ppm: [
                weights(r, "historicGrowthFactorsSize0"),
                weights(r, "historicGrowthFactorsSize1"),
                weights(r, "historicGrowthFactorsSize2"),
            ],
            mode: [
                growth_mode(r, "historicGrowthModeA")?,
                growth_mode(r, "historicGrowthModeB")?,
                growth_mode(r, "historicGrowthModeC")?,
            ],
        },
        cover_lut: variants
            .iter()
            .any(|v| v.cover && !v.litter)
            .then(|| r.value["farLUTPath"].as_str())
            .flatten()
            .filter(|path| !path.is_empty())
            .map(asset_path),
        variants,
        litter_lut: r.value["farLUTPathGroundCover"]
            .as_str()
            .filter(|path| !path.is_empty())
            .map(asset_path),
    })
}

fn rock(guid: String, r: &mut Fields<'_>, point_bins: Option<&[f64]>) -> Option<Rock> {
    let [min, max] = r.range("fAggregateSize", "fAggregateSizeMax")?;
    if (point_bins.is_some() && min > 0.5) || r.get::<String>("ePromotionType")? == "eHarvestable" {
        return None;
    }
    let variant = Variant::read(r, false)?;
    Some(Rock {
        guid,
        limits: RockLimits {
            soil_mm: Limit::new([0., r.get("fMaxSoilDepth")?], MM, None, Some(0.5)),
            rock_ppm: Limit::symmetric([min, max], PPM, 0.5),
            slope_mdeg: Limit::symmetric(r.get("vSlopeRangeDeg")?, MM, 0.),
        },
        chance_ppm: point_bins.map(|bins| rock_chance(min, variant.cover, bins)),
        variants: [variant],
    })
}

fn rock_chance(min: f64, cover: bool, bins: &[f64]) -> i32 {
    if cover {
        return PPM as i32;
    }
    // The geology probabilities divide the normalized aggregate size into equal bins.
    let bin = ((min * bins.len() as f64) as usize).min(bins.len() - 1);
    scaled(bins[bin], PPM)
}

#[derive(Default)]
pub(crate) struct Library(BTreeMap<(String, String), (String, Value)>);

impl Library {
    pub fn from_archive(p4k: &MappedP4k) -> Result<Self> {
        let mut library = Self::default();
        for entry in p4k.entries() {
            if entry.name.rsplit_once('.').is_some_and(|(_, ext)| {
                ext.eq_ignore_ascii_case("climasset")
                    || (entry
                        .name
                        .get(.."data/libs/planets/".len())
                        .is_some_and(|prefix| {
                            prefix
                                .replace('\\', "/")
                                .eq_ignore_ascii_case("data/libs/planets/")
                        })
                        && matches!(
                            ext.to_ascii_lowercase().as_str(),
                            "geoasset" | "geology" | "soil" | "geotextureset" | "soiltextureset"
                        ))
            }) {
                let path = entry.name.replace('\\', "/");
                library.insert(&path, parse_json(&p4k.read(entry)?, &path)?)?;
            }
        }
        Ok(library)
    }

    fn insert(&mut self, path: &str, value: Value) -> Result<()> {
        let extension = path
            .rsplit_once('.')
            .context("planet record extension")?
            .1
            .to_ascii_lowercase();
        let guid = value
            .get("GUID")
            .or_else(|| value.get("guid"))
            .and_then(Value::as_str)
            .with_context(|| format!("{path} has no GUID"))?
            .to_ascii_lowercase();
        ensure!(
            self.0
                .insert((extension, guid.clone()), (path.to_owned(), value))
                .is_none(),
            "{path}: duplicate planet record {guid}"
        );
        Ok(())
    }

    fn record<'a>(
        &'a self,
        kind: &str,
        guid: &str,
        field: &str,
        missing_fields: &'a mut Vec<Missing>,
    ) -> Option<Fields<'a>> {
        match self.0.get(&(kind.to_owned(), guid.to_ascii_lowercase())) {
            Some((source, value)) => Some(Fields {
                source,
                value,
                missing: missing_fields,
            }),
            None => {
                missing(missing_fields, guid, field);
                None
            }
        }
    }

    pub fn select(&self, key: Key, archive: &str, body: &Value) -> Result<Kit> {
        self.select_point(key, archive, body, false)
    }

    pub(crate) fn select_point(&self, key: Key, archive: &str, body: &Value, patch: bool) -> Result<Kit> {
        ensure!(
            key.soil < 64 && key.region < 64,
            "soil and region must index the exclusion masks"
        );
        let mut missing_fields = Vec::new();
        let mut source = Fields {
            source: &key.body,
            value: body,
            missing: &mut missing_fields,
        };
        let geology = indexed_guid(&mut source, "uniqueGeologySetGUIDs", key.geology)?;
        let soil = indexed_guid(&mut source, "uniqueSoilSetGUIDs", key.soil)?;
        indexed_guid(&mut source, "uniqueSeedSetGUIDs", key.region)?;
        let climate = source
            .get::<BTreeSet<String>>("uniqueClimateAssetsGUIDs")
            .context("body has no climate assets")?;
        let mut species_list = Vec::new();
        for guid in climate
            .into_iter()
            .map(|s| s.to_ascii_lowercase())
            .collect::<BTreeSet<_>>()
        {
            if let Some(mut r) = self.record(
                "climasset",
                &guid,
                "uniqueClimateAssetsGUIDs",
                &mut missing_fields,
            ) && let Some(s) = species(guid, &mut r, Some(&key), patch)
            {
                species_list.push(s);
            }
        }
        let mut rocks = Vec::new();
        let mut ground = Vec::new();
        if let Some(mut g) = self.record(
            "geology",
            &geology,
            "uniqueGeologySetGUIDs",
            &mut missing_fields,
        ) {
            let bins = g.get::<Vec<f64>>("sizeProbabilities");
            let assets = g.get::<BTreeSet<String>>("scatteredAssets");
            let texture_set = g.get::<String>("geologyTextureSetGUID");
            if let (Some(bins), Some(assets)) = (bins, assets) {
                ensure!(
                    !bins.is_empty(),
                    "{} has no rock probability bins",
                    g.source
                );
                for guid in assets
                    .into_iter()
                    .map(|s| s.to_ascii_lowercase())
                    .collect::<BTreeSet<_>>()
                {
                    if let Some(mut r) =
                        self.record("geoasset", &guid, "scatteredAssets", &mut missing_fields)
                        && let Some(rock) = rock(guid, &mut r, Some(&bins))
                    {
                        rocks.push(rock);
                    }
                }
            }
            if let Some(guid) = texture_set {
                self.ground(
                    body,
                    "geotextureset",
                    &guid,
                    "geologyTextureSetGUID",
                    &mut missing_fields,
                    &mut ground,
                );
            }
        }
        if let Some(mut s) = self.record("soil", &soil, "uniqueSoilSetGUIDs", &mut missing_fields)
            && let Some(guid) = s.get::<String>("soilTextureSetGUID")
        {
            self.ground(
                body,
                "soiltextureset",
                &guid,
                "soilTextureSetGUID",
                &mut missing_fields,
                &mut ground,
            );
        }
        ground.sort_by(|a, b| a.texture_set.cmp(&b.texture_set));
        let mut seen_layers = BTreeSet::new();
        ground.retain(|layer| seen_layers.insert(layer.layer));
        let mut kit = Kit::new(archive, body)?;
        if patch {
            kit.version = 2;
        }
        kit.key = Some(key);
        kit.species = species_list;
        kit.rocks = rocks;
        kit.ground = ground;
        kit.missing = missing_fields;
        kit.index_meshes()?;
        Ok(kit)
    }

    /// Sample a climate in the authored overlap of land plants with living canopies.
    pub(crate) fn forest_key(&self, path: &str, body: &Value, seed: u64) -> Option<Key> {
        let guids = |field: &str| body[field].as_array();
        let geology = guids("uniqueGeologySetGUIDs")?.iter().position(|guid| {
            guid.as_str().is_some_and(|guid| self.0.contains_key(&("geology".into(), guid.to_ascii_lowercase())))
        })?;
        let soils: Vec<usize> = guids("uniqueSoilSetGUIDs")?.iter().take(64).enumerate().filter_map(|(i, guid)| {
            let (_, soil) = self.0.get(&("soil".into(), guid.as_str()?.to_ascii_lowercase()))?;
            let texture = soil["soilTextureSetGUID"].as_str()?.to_ascii_lowercase();
            let (_, texture) = self.0.get(&("soiltextureset".into(), texture))?;
            (soil["bStagnantWater"] != true && soil["bAcid"] != true && soil["bTrash"] != true && texture["bSand"] != true)
                .then_some(i)
        }).collect();
        let regions = guids("uniqueSeedSetGUIDs")?.len().min(64);
        let max_soil = scaled(body["fMaxSoilDepth"].as_f64()?, MM);
        let mut missing = Vec::new();
        let mut plants = Vec::new();
        for guid in guids("uniqueClimateAssetsGUIDs")?.iter().filter_map(Value::as_str) {
            let Some(mut record) = self.record("climasset", guid, "uniqueClimateAssetsGUIDs", &mut missing) else { continue };
            let Some(plant) = species(guid.to_owned(), &mut record, None, true) else { continue };
            let crown = plant.variants.iter().filter(|v| !v.harvestable && v.biome_tag != Some(0)).filter_map(|v| v.canopy_mm).max();
            if let Some(crown) = crown.filter(|crown| *crown > 0) {
                plants.push((plant, crown));
            }
        }
        let middle = |limit: &Limit| limit.min.midpoint(limit.max);
        let mut best = None;
        let mut best_score = 0;
        for (plant, _) in &plants {
            for &soil in soils.iter().rev() {
                for region in 0..regions {
                    let limits = &plant.limits;
                    let mut key = Key {
                        seed, body: path.to_owned(), geology, soil, region,
                        height_mm: middle(&limits.height_mm),
                        temperature_mc: middle(&limits.temperature_mc),
                        rain_mm: middle(&limits.rain_mm),
                        soil_mm: middle(&limits.soil_mm).min(max_soil),
                        season_ppm: scaled(0.5, PPM),
                    };
                    // At each other plant's best elevation, count the canopy that can share this climate.
                    for (other, _) in &plants {
                        key.height_mm = middle(&other.limits.height_mm);
                        let score = plants.iter().filter(|(plant, _)| {
                            (plant.no_soils >> soil) & 1 == 0 && (plant.no_regions >> region) & 1 == 0
                                && plant.limits.vitality(&key) >= 0.4
                        }).map(|(_, crown)| i64::from(*crown)).sum();
                        if score > best_score {
                            best_score = score;
                            best = Some(key.clone());
                        }
                    }
                }
            }
        }
        best
    }

    fn ground(
        &self,
        body: &Value,
        kind: &str,
        guid: &str,
        field: &str,
        missing_fields: &mut Vec<Missing>,
        ground: &mut Vec<Ground>,
    ) {
        let Some(mut set) = self.record(kind, guid, field, missing_fields) else {
            return;
        };
        let Some(layers) = set.get::<Vec<Value>>("groundLayers") else {
            return;
        };
        let Some(resolved) = body
            .pointer("/textureLayers/groundLayers")
            .and_then(Value::as_array)
        else {
            missing(set.missing, set.source, "textureLayers.groundLayers");
            return;
        };
        // The geology set authors one scree-content entry for each scree layer, followed by exposed rock.
        let scree_count = if kind == "geotextureset" && !layers.is_empty() {
            set.get::<Vec<f64>>("fScreeContentPerLayer")
                .map(|v| v.len())
        } else {
            None
        };
        for (i, layer) in layers.iter().enumerate() {
            let source = format!("{}:groundLayers[{i}]", set.source);
            let mut r = Fields {
                source: &source,
                value: layer,
                missing: set.missing,
            };
            let Some(texture) = r.get::<String>("textureName") else {
                continue;
            };
            let Some((index, live)) = resolved.iter().enumerate().find(|(_, v)| {
                v["textureName"] == texture
                    && (layer["surfaceTypeName"].is_null()
                        || v["surfaceTypeName"] == layer["surfaceTypeName"])
            }) else {
                missing(set.missing, &source, "textureLayers.groundLayers");
                continue;
            };
            let usage = if kind == "soiltextureset" {
                "soil"
            } else if layer["bIsBedrock"] == true || scree_count.is_some_and(|count| i >= count) {
                "bedrock"
            } else {
                "scree"
            };
            let mut r = Fields {
                source: &source,
                value: live,
                missing: set.missing,
            };
            let Some(surface) = r.get("surfaceTypeName") else {
                continue;
            };
            ground.push(Ground {
                layer: index,
                usage,
                surface,
                texture,
                texture_set: guid.to_ascii_lowercase(),
                color: None,
                normal: None,
                smoothness: None,
                height: None,
                tile_mm: r.get("tileSize").map(|v| scaled(v, MM)),
                texture_sets: Vec::new(),
            });
        }
    }
}

fn indexed_guid(r: &mut Fields<'_>, field: &str, index: usize) -> Result<String> {
    r.get::<Vec<String>>(field)
        .and_then(|v| v.into_iter().nth(index))
        .with_context(|| format!("{}: {field} has no index {index}", r.source))
}

fn parse_json(bytes: &[u8], source: &str) -> Result<Value> {
    let bytes = bytes.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(bytes);
    serde_json::from_slice(bytes).with_context(|| format!("reading JSON from {source}"))
}

fn ground_tint(data: &Value, key: &Key) -> Option<[u8; 3]> {
    let index = |field: &str, value: f64, cells: usize| {
        let [lo, hi]: [f64; 2] = serde_json::from_value(data["General"][field].clone()).ok()?;
        (hi > lo && cells > 0).then(|| {
            (((value - lo) / (hi - lo)).clamp(0., 1.) * (cells - 1) as f64).round() as usize
        })
    };
    let table = data.pointer("/nearColorGlossLUT/mip0")?.as_array()?;
    let t = index(
        "vTemperatureRange",
        f64::from(key.temperature_mc) / MM,
        table.len(),
    )?;
    let row = table.get(t)?.as_array()?;
    let h = index("vAnnualRainfallRange", f64::from(key.rain_mm), row.len())?;
    let [r, g, b, _]: [u8; 4] = serde_json::from_value(row.get(h)?.clone()).ok()?;
    Some([r, g, b])
}

pub(crate) fn read_body(
    p4k: &MappedP4k,
    body: &str,
    key: Option<&Key>,
) -> Result<(Value, Option<[u8; 3]>)> {
    let bytes = Archive::read(p4k, body)?;
    let zip = starbreaker_p4k::P4kArchive::from_bytes(&bytes)?;
    let body_path = body.replace('\\', "/");
    let stem = std::path::Path::new(&body_path)
        .file_stem()
        .and_then(|s| s.to_str())
        .context("body file name")?;
    let wanted = format!("{stem}.ale");
    let entry = zip
        .entries()
        .iter()
        .find(|e| e.name.eq_ignore_ascii_case(&wanted))
        .with_context(|| format!("{body} has no {wanted} member"))?;
    let bytes = zip.read(entry)?;
    let starbreaker_chunks::ChunkFile::CrCh(chunks) =
        starbreaker_chunks::ChunkFile::from_bytes(&bytes)?
    else {
        anyhow::bail!("{wanted} is not a CrCh chunk file");
    };
    let mut general = None;
    let mut tint = None;
    for chunk in chunks.chunks() {
        let data = chunks.chunk_data(chunk);
        let data = data.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(data);
        let data = data.trim_ascii();
        if data.first() == Some(&b'{') {
            let end = data.iter().rposition(|b| *b != 0).unwrap_or(0);
            let value = parse_json(&data[..=end], &wanted)?;
            ensure!(general.is_none(), "{wanted} has several JSON chunks");
            if let Some(data) = value.get("data") {
                tint = key.and_then(|key| ground_tint(data, key));
                general = data.get("General").cloned();
            }
        }
    }
    Ok((
        general.with_context(|| format!("{wanted} has no data.General"))?,
        tint,
    ))
}

#[cfg(test)]
#[path = "climate_library_tests.rs"]
mod tests;
