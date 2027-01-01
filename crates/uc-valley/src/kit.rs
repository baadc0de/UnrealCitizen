//! The parts of the climate kit used by the generator.

use anyhow::{Context, Result, ensure};
use serde::Deserialize;
use uc_pack::{Point, interior::bounds::ENVIRONMENT_EXTENT_MM};

use crate::integer::ONE;

#[derive(Clone, Debug, Deserialize, PartialEq, Eq)]
pub(crate) struct Key {
    pub seed: u64,
    pub body: String,
    pub geology: u32,
    pub soil: u32,
    pub region: u32,
    pub height_mm: i32,
    pub temperature_mc: i32,
    pub rain_mm: i32,
    pub soil_mm: i32,
    pub season_ppm: i32,
}

#[derive(Deserialize)]
pub(crate) struct Kit {
    pub version: u32,
    pub archive: String,
    pub key: Key,
    pub gravity_um_s2: i64,
    pub meshes: Vec<Mesh>,
    pub species: Vec<Species>,
    pub rocks: Vec<Rock>,
    pub ground: Vec<Ground>,
    pub bedrock_slope_mdeg: Option<i32>,
}

#[derive(Deserialize)]
pub(crate) struct Mesh {
    pub id: String,
    pub stem_mm: i32,
    pub crown_mm: i32,
    #[serde(default)]
    pub min_mm: Point,
    #[serde(default)]
    pub max_mm: Point,
    pub points_mm: Vec<Point>,
    pub triangles: Vec<[usize; 3]>,
}

#[derive(Deserialize)]
pub(crate) struct Ground {
    #[serde(rename = "use")]
    pub usage: GroundUse,
}

#[derive(Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "lowercase")]
pub(crate) enum GroundUse {
    Soil,
    Scree,
    Bedrock,
}

#[derive(Deserialize)]
pub(crate) struct Species {
    pub limits: Limits,
    pub no_soils: u64,
    pub no_regions: u64,
    pub dominance_ppm: i32,
    pub sparsity_ppm: i32,
    pub season_ppm: i32,
    pub shade_ppm: Vec<i32>,
    pub growth: Growth,
    pub variants: Vec<Variant>,
}

#[derive(Deserialize)]
pub(crate) struct Growth {
    pub weight_ppm: [[i32; 3]; 3],
    pub mode: [Mode; 3],
}

#[derive(Clone, Copy, Deserialize)]
#[serde(rename_all = "lowercase")]
pub(crate) enum Mode {
    Dependency,
    Exclude,
    Midgrey,
}

#[derive(Deserialize)]
pub(crate) struct Rock {
    pub limits: Limits,
    pub chance_ppm: i32,
    pub variants: [Variant; 1],
}

#[derive(Deserialize)]
pub(crate) struct Variant {
    pub mesh: usize,
    pub size_mm: i32,
    pub weight: u32,
    pub stages: [u32; 2],
    pub cover: bool,
    pub canopy_mm: Option<i32>,
    pub biome_tag: Option<u64>,
    #[serde(default)]
    pub litter: bool,
    pub scale_ppm: [i32; 2],
    pub z_mm: [i32; 2],
    pub turn_min_mdeg: Point,
    pub turn_max_mdeg: Point,
    pub turn_step_mdeg: Point,
    pub slope_align_ppm: i32,
}

#[derive(Deserialize)]
pub(crate) struct Limits {
    pub height_mm: Option<Limit>,
    pub temperature_mc: Option<Limit>,
    pub rain_mm: Option<Limit>,
    pub soil_mm: Option<Limit>,
    pub rock_ppm: Option<Limit>,
    pub slope_mdeg: Option<Limit>,
    pub light_ppm: Option<Limit>,
}

#[derive(Deserialize)]
pub(crate) struct Limit {
    pub min: i32,
    pub max: i32,
    pub low_ppm: Option<i32>,
    pub high_ppm: Option<i32>,
}

pub(crate) fn read(key: &[u8], kit: &[u8]) -> Result<(Key, Kit)> {
    let key: Key = serde_json::from_slice(key).context("reading the valley key")?;
    let kit: Kit = serde_json::from_slice(kit).context("reading the climate kit")?;
    ensure!(matches!(kit.version, 1 | 2), "unsupported kit version {}", kit.version);
    ensure!(kit.key == key, "kit key differs from the valley key");
    ensure!(
        key.soil < 64 && key.region < 64,
        "soil or region outside the climate masks"
    );
    ensure!(
        (0..=ONE as i32).contains(&key.season_ppm),
        "season outside 0–1"
    );
    ensure!(!kit.ground.is_empty(), "kit has no ground layers");
    ensure!(
        kit.meshes.len() <= usize::from(u16::MAX) + 1,
        "too many kit meshes"
    );
    for mesh in &kit.meshes {
        let bound = ENVIRONMENT_EXTENT_MM;
        ensure!(
            [mesh.stem_mm, mesh.crown_mm]
                .into_iter()
                .all(|r| (0..=bound).contains(&i64::from(r))),
            "{}: radius outside the environment's extent",
            mesh.id
        );
        ensure!(
            mesh.triangles
                .iter()
                .flatten()
                .all(|&index| index < mesh.points_mm.len()),
            "{}: contact triangle index outside the mesh",
            mesh.id,
        );
    }
    for variant in kit
        .species
        .iter()
        .flat_map(|s| &s.variants)
        .chain(kit.rocks.iter().flat_map(|r| &r.variants))
    {
        let [first, last] = variant.stages;
        let [min, max] = variant.scale_ppm;
        ensure!(
            variant.mesh < kit.meshes.len(),
            "variant mesh {} outside the kit",
            variant.mesh
        );
        ensure!(
            variant.size_mm > 0
                && variant
                    .canopy_mm
                    .is_none_or(|r| { (0..=ENVIRONMENT_EXTENT_MM).contains(&i64::from(r)) })
                && last >= first
                && min >= 50
                && max >= min
                && max < 6_553_550
                && variant.z_mm[0] <= variant.z_mm[1]
                && (0..=ONE as i32).contains(&variant.slope_align_ppm)
                && (0..3).all(
                    |axis| variant.turn_min_mdeg[axis] <= variant.turn_max_mdeg[axis]
                        && variant.turn_step_mdeg[axis] >= 0
                ),
            "{}: invalid placement range",
            kit.meshes[variant.mesh].id,
        );
    }
    Ok((key, kit))
}
