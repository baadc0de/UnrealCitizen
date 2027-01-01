//! Bake a generated valley and its contact into the files used by prep.
#![forbid(unsafe_code)]

mod integer;
mod kit;
mod land_shape;
mod patch;
mod placement;
mod rotation;
mod scatter;
mod terrain;

use std::collections::BTreeMap;

use anyhow::{Result, ensure};
use serde::Serialize;
use uc_pack::{
    Body, Bundle, Layer, Object, Pack, Section, Triangle,
    interior::{Grid as PhysicsGrid, Interior, Owner},
};

use kit::{Key, Kit};
use placement::{Instance, Placement};
use terrain::{FULL, SMALL, Spec, Terrain};

pub use terrain::Grid;
pub use patch::PatchTerrain;
pub use uc_planet::erode::Landscape;

pub struct Valley {
    key: Key,
    kit: Kit,
    kit_digest: blake3::Hash,
}

pub struct Output {
    pub pack: Vec<u8>,
    pub pack_digest: blake3::Hash,
    pub files: BTreeMap<&'static str, Vec<u8>>,
}

#[derive(Serialize)]
struct Manifest {
    version: u32,
    kit: String,
    core: Spec,
    ring: Spec,
    far: Spec,
    ground: Vec<usize>,
    tiles: Vec<TileRow>,
    files: BTreeMap<&'static str, String>,
}

impl Manifest {
    fn write(mut self, files: &mut BTreeMap<&'static str, Vec<u8>>) -> Result<()> {
        self.files.extend(files.iter().map(|(&name, bytes)| (name, blake3::hash(bytes).to_hex().to_string())));
        files.insert("valley.json", serde_json::to_vec_pretty(&self)?);
        Ok(())
    }
}

#[derive(Serialize)]
struct TileRow {
    grid: Grid,
    ix: i32,
    iy: i32,
    first: usize,
    count: usize,
}

pub struct Tile {
    instances: Vec<Instance>,
    deck: Vec<Triangle>,
    /// Instance ordinal, its kit mesh and the triangles from its rounded placement.
    solids: Vec<(usize, u16, Vec<Triangle>)>,
}

impl Tile {
    pub fn instances_bytes(&self) -> Vec<u8> {
        let mut bytes = Vec::with_capacity(self.instances.len() * 32);
        self.append_instances(&mut bytes);
        bytes
    }

    pub fn contact_bytes(&self) -> Vec<u8> {
        let mut bytes = Vec::new();
        self.append_contact(&mut bytes);
        bytes
    }

    fn append_instances(&self, bytes: &mut Vec<u8>) {
        for &instance in &self.instances {
            instance.append(bytes);
        }
    }

    fn append_contact(&self, bytes: &mut Vec<u8>) {
        let total = self.deck.len()
            + self
                .solids
                .iter()
                .map(|(_, _, faces)| faces.len())
                .sum::<usize>();
        bytes.extend((total as u32).to_le_bytes());
        let mut append = |faces: &[Triangle], tag: u32| {
            for triangle in faces {
                bytes.extend(triangle.iter().flatten().flat_map(|x| x.to_le_bytes()));
                bytes.extend(tag.to_le_bytes());
            }
        };
        append(&self.deck, 0);
        for (_, mesh, faces) in &self.solids {
            append(faces, u32::from(*mesh) + 1);
        }
    }

    fn into_objects(self, row: &TileRow, objects: &mut Vec<Object>) {
        let id = format!("{}/{}/{}", row.grid.name(), row.ix, row.iy);
        let object = |id, layer, triangles| Object {
            id,
            layer,
            triangles,
            aperture: None,
            open_triangles: None,
        };
        objects.push(object(id.clone(), Layer::Deck, self.deck));
        objects.extend(
            self.solids
                .into_iter()
                .map(|(i, _, triangles)| object(format!("{id}/{i}"), Layer::Hull, triangles)),
        );
    }
}

impl Valley {
    pub fn parse(key_bytes: &[u8], kit_bytes: &[u8]) -> Result<Self> {
        let (key, kit) = kit::read(key_bytes, kit_bytes)?;
        Ok(Self {
            key,
            kit,
            kit_digest: blake3::hash(kit_bytes),
        })
    }

    pub fn archive(&self) -> &str {
        &self.kit.archive
    }

    pub fn bake(&self, scenario_id: &str) -> Result<Output> {
        self.bake_layout(scenario_id, FULL)
    }

    /// Render inputs for the viewer. It needs no rules pack or contact proxies.
    pub fn bake_patch(
        &self,
        patch: &PatchTerrain,
        progress: impl FnMut(f32, &str) -> Result<()>,
    ) -> Result<BTreeMap<&'static str, Vec<u8>>> {
        let (manifest, mut files, _) = self.bake_files(FULL, Some(patch), progress)?;
        manifest.write(&mut files)?;
        Ok(files)
    }

    /// A tile can be baked independently, including shade and blocker checks on its neighbours.
    pub fn bake_tile(&self, grid: Grid, ix: i32, iy: i32) -> Result<Tile> {
        let terrain = Terrain::new(&self.key, &self.kit, FULL);
        ensure!(
            terrain.has_tile(grid, ix, iy),
            "no {} tile ({ix}, {iy})",
            grid.name()
        );
        let mut placement = Placement::new(terrain, &self.kit);
        let instances = placement.tile(grid, ix, iy)?;
        self.contact_tile(&placement.terrain, grid, ix, iy, instances)
    }

    fn contact_tile(&self, terrain: &Terrain<'_>, grid: Grid, ix: i32, iy: i32, instances: Vec<Instance>) -> Result<Tile> {
        let deck = deck(terrain, grid, ix, iy);
        let mut solids = Vec::new();
        for (i, &instance) in instances.iter().enumerate() {
            let triangles = instance.contact(&self.kit.meshes[usize::from(instance.mesh)])?;
            if !triangles.is_empty() {
                solids.push((i, instance.mesh, triangles));
            }
        }
        Ok(Tile {
            instances,
            deck,
            solids,
        })
    }

    fn bake_layout(&self, scenario_id: &str, specs: [Spec; 2]) -> Result<Output> {
        ensure!(
            !scenario_id.trim().is_empty(),
            "the valley needs a scenario id"
        );
        let (mut manifest, mut files, objects) = self.bake_files(specs, None, |_, _| Ok(()))?;
        let bundle = bundle(format!("{scenario_id}.valley"), self.kit.gravity_um_s2, objects);
        let pack = bundle.encode()?;
        let pack_digest = blake3::Hash::from_bytes(pack[pack.len() - 32..].try_into()?);
        manifest.files.insert("env.ucpack", blake3::hash(&pack).to_hex().to_string());
        manifest.write(&mut files)?;
        Ok(Output { pack, pack_digest, files })
    }

    fn bake_files(
        &self,
        specs: [Spec; 2],
        patch: Option<&PatchTerrain>,
        mut progress: impl FnMut(f32, &str) -> Result<()>,
    ) -> Result<(Manifest, BTreeMap<&'static str, Vec<u8>>, Vec<Object>)> {
        progress(0.0, "Baking terrain")?;
        let with_contact = patch.is_none();
        let mut terrain = match patch {
            Some(patch) => Terrain::viewer_patch(&self.key, &self.kit, patch),
            None => Terrain::new(&self.key, &self.kit, specs),
        };
        let grids = [Grid::Core, Grid::Ring, Grid::Far];
        for (index, grid) in grids.into_iter().enumerate() {
            let posts = terrain.spec(grid).posts;
            terrain.cache_heights(grid, |row| {
                let phase = format!("Baking {} heights {}/{posts}", grid.name(), row + 1);
                progress(0.1 * (index as f32 + row as f32 / posts as f32) / 3.0, &phase)
            })?;
        }
        let mut files = BTreeMap::new();
        for (index, (grid, height_name, ground_name)) in [
            (Grid::Core, "height_core.bin", "ground_core.bin"),
            (Grid::Ring, "height_ring.bin", "ground_ring.bin"),
            (Grid::Far, "height_far.bin", "ground_far.bin"),
        ].into_iter().enumerate() {
            let posts = terrain.spec(grid).posts;
            let mut height = Vec::with_capacity((4 * posts * posts) as usize);
            let mut ground = Vec::with_capacity(height.capacity());
            for iy in 0..posts {
                if iy % 16 == 0 {
                    let phase = format!("Painting {} ground {}/{posts}", grid.name(), iy + 1);
                    progress(0.1 + 0.1 * (index as f32 + iy as f32 / posts as f32) / 3.0, &phase)?;
                }
                for ix in 0..posts {
                    height.extend(terrain.height(grid, ix, iy).to_le_bytes());
                    ground.extend(terrain.weights(grid, ix, iy));
                }
            }
            files.insert(height_name, height);
            files.insert(ground_name, ground);
        }
        let ground = terrain.ground.iter().map(|&(i, _)| i).collect();
        let mut placement = Placement::new(terrain, &self.kit);
        let mut objects = Vec::new();
        let mut contact = Vec::new();
        let mut instances = Vec::new();
        let mut crown_templates = Vec::new();
        let mut tiles = Vec::new();
        let mut triangles = 0;
        let grids = placement.terrain.grids();
        let rows: i32 = grids.iter().map(|&grid| placement.terrain.spec(grid).tile_count()).sum();
        let mut row_number = 0;
        for &grid in grids {
            let n = placement.terrain.spec(grid).tile_count();
            for iy in 0..n {
                row_number += 1;
                let phase = format!("Scattering plants and rocks {row_number}/{rows}");
                progress(0.2 + 0.6 * (row_number - 1) as f32 / rows as f32, &phase)?;
                for ix in 0..n {
                    if !placement.terrain.has_tile(grid, ix, iy) {
                        continue;
                    }
                    let placed = placement.tile(grid, ix, iy)?;
                    let row = TileRow { grid, ix, iy, first: instances.len() / 32, count: placed.len() };
                    for &item in &placed {
                        item.append(&mut instances);
                    }
                    if !with_contact && grid != Grid::Core {
                        crown_templates.extend(placed.iter().filter_map(|&item| placement.crown_template(item)));
                    }
                    if with_contact {
                        let tile = self.contact_tile(&placement.terrain, grid, ix, iy, placed)?;
                        triangles += tile.deck.len()
                            + tile.solids.iter().map(|(_, _, faces)| faces.len()).sum::<usize>();
                        ensure!(triangles <= 1 << 24, "valley exceeds the environment contact triangle limit");
                        tile.append_contact(&mut contact);
                        tile.into_objects(&row, &mut objects);
                    }
                    tiles.push(row);
                }
            }
        }
        for (name, bytes) in ["cover_core.bin", "cover_ring.bin", "cover_far.bin"]
            .into_iter()
            .zip(placement.bake_cover(with_contact, |fraction| progress(0.8 + 0.2 * fraction, "Baking ground cover"))?)
        {
            files.insert(name, bytes);
        }
        if with_contact {
            files.insert("contact.bin", contact);
        } else {
            let [ring, far] = placement::bake_canopy(&placement.terrain, || progress(1.0, "Painting distant canopy"))?;
            files.insert("canopy_ring.bin", ring);
            files.insert("canopy_far.bin", far);
            let crowns = placement.bake_crowns(&crown_templates, || progress(1.0, "Scattering distant crowns"))?;
            if !crowns.is_empty() {
                files.insert("crowns.bin", crowns);
            }
        }
        files.insert("instances.bin", instances);
        let manifest = Manifest {
            version: 1,
            kit: self.kit_digest.to_hex().to_string(),
            core: placement.terrain.spec(Grid::Core),
            ring: placement.terrain.spec(Grid::Ring),
            far: placement.terrain.spec(Grid::Far),
            ground,
            tiles,
            files: BTreeMap::new(),
        };
        progress(1.0, "Baking ground cover")?;
        Ok((manifest, files, objects))
    }
}

fn deck(terrain: &Terrain<'_>, grid: Grid, ix: i32, iy: i32) -> Vec<Triangle> {
    let quads = terrain.spec(grid).tile_quads;
    (iy * quads..(iy + 1) * quads)
        .flat_map(|y| {
            (ix * quads..(ix + 1) * quads).flat_map(move |x| terrain.triangles(grid, x, y))
        })
        .collect()
}

fn bundle(id: String, gravity: i64, objects: Vec<Object>) -> Bundle {
    let pack = Pack {
        frame: id.clone(),
        objects,
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    };
    let mut interior = Interior::inert(Owner::Environment, 0);
    interior.grid = Some(PhysicsGrid {
        gravity_um_s2: [0, 0, gravity],
        inherit: false,
        extent: None,
    });
    interior.provenance.push("valley:kit.gravity_um_s2".into());
    Bundle {
        sections: vec![
            Section::new(&id, Body::Environment(pack)),
            Section::new(id, Body::Interior(interior)),
        ],
    }
}

fn bake_witness() -> Result<Output> {
    let mut kit: serde_json::Value =
        serde_json::from_slice(include_bytes!("../tests/fixtures/kit_min/kit.json"))?;
    // Grass exercises the limit exponent, growth noise and a quantized turn.
    let grass = &mut kit["species"][0];
    grass["limits"]["temperature_mc"]["high_ppm"] = 500_000.into();
    grass["growth"]["weight_ppm"][0][0] = 400_000.into();
    grass["variants"][0]["turn_min_mdeg"] = serde_json::json!([0, 0, 45_000]);
    grass["variants"][0]["turn_max_mdeg"] = grass["variants"][0]["turn_min_mdeg"].clone();
    let valley = Valley::parse(
        include_bytes!("../tests/fixtures/key.json"),
        &serde_json::to_vec(&kit)?,
    )?;
    valley.bake_layout("valley_witness", SMALL)
}

/// One archive-free, cross-target witness for the height, scatter and contact writers.
pub fn witness() -> Result<String> {
    let out = bake_witness()?;
    let digest = |file| blake3::hash(&out.files[file]).to_hex();
    Ok(format!(
        "valley core={} ring={} far={} instances={} pack={}",
        digest("height_core.bin"),
        digest("height_ring.bin"),
        digest("height_far.bin"),
        digest("instances.bin"),
        out.pack_digest
    ))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn viewer_tile_repeats_height_paint_and_instances() {
        let valley = Valley::parse(
            include_bytes!("../tests/fixtures/key.json"),
            include_bytes!("../tests/fixtures/kit_min/kit.json"),
        ).unwrap();
        let bake = || {
            let patch = PatchTerrain::small(Landscape::Fluvial, valley.key.seed);
            let terrain = Terrain::viewer_patch(&valley.key, &valley.kit, &patch);
            let grid = Grid::Ring;
            let spec = terrain.spec(grid);
            let [ix, iy] = [4, 5];
            let mut out = Vec::new();
            for y in iy * spec.tile_quads..=(iy + 1) * spec.tile_quads {
                for x in ix * spec.tile_quads..=(ix + 1) * spec.tile_quads {
                    out.extend(terrain.height(grid, x, y).to_le_bytes());
                    out.extend(terrain.weights(grid, x, y));
                }
            }
            let mut placement = Placement::new(terrain, &valley.kit);
            for instance in placement.tile(grid, ix, iy).unwrap() {
                instance.append(&mut out);
            }
            out
        };
        let first = bake();
        assert!(first.len() > 65 * 65 * 8, "the tile should contain instances");
        assert_eq!(first, bake());
        assert_eq!(
            blake3::hash(&first).to_hex().as_str(),
            "c7a7d1c2b1d912cf4f346dfd7d8ed7ffa847635b119d93cc133b2749f14922f2",
        );
    }

    #[test]
    fn same_level_crowns_drop_both_blocking_logs() {
        let key = include_bytes!("../tests/fixtures/key.json");
        let mut kit: serde_json::Value =
            serde_json::from_slice(include_bytes!("../tests/fixtures/kit_min/kit.json")).unwrap();
        kit["rocks"] = serde_json::json!([]);
        let tree = kit["species"][1]["variants"][0].clone();
        let tree_index = tree["mesh"].as_u64().unwrap() as usize;
        kit["species"][1]["variants"][0]["canopy_mm"] = 9_000.into();
        kit["species"][1]["sparsity_ppm"] = 1_000_000.into();
        let mut logs = Vec::new();
        for id in ["fixture/log_a", "fixture/log_b"] {
            let mut mesh = kit["meshes"][tree_index].clone();
            mesh["id"] = id.into();
            mesh["stem_mm"] = 4_000.into();
            for p in mesh["points_mm"].as_array_mut().unwrap() {
                p[0] = (p[0].as_i64().unwrap() * 6).into();
                p[2] = (p[2].as_i64().unwrap() / 4).into();
            }
            let meshes = kit["meshes"].as_array_mut().unwrap();
            let index = meshes.len();
            meshes.push(mesh);
            let mut variant = tree.clone();
            variant["mesh"] = index.into();
            variant["litter"] = true.into();
            kit["species"][1]["variants"]
                .as_array_mut()
                .unwrap()
                .push(variant);
            logs.push(index as u16);
        }
        let valley = Valley::parse(key, &serde_json::to_vec(&kit).unwrap()).unwrap();
        let tile = valley.bake_tile(Grid::Ring, 1, 1).unwrap();
        for mesh in logs {
            assert!(
                tile.solids
                    .iter()
                    .any(|(_, id, faces)| *id == mesh && !faces.is_empty()),
                "missing contact for kit log {mesh}"
            );
        }
    }

    #[test]
    fn small_bake_has_a_clear_pad_and_turns_its_grass() {
        let out = bake_witness().unwrap();
        let posts = &out.files["height_core.bin"];
        let spec = SMALL[0];
        for (i, z) in posts.chunks_exact(4).enumerate() {
            let ix = i as i32 % spec.posts;
            let iy = i as i32 / spec.posts;
            let [x, y] = [ix, iy].map(|i| i64::from(spec.coord(i)));
            if x * x + y * y <= 72_000_i64.pow(2) {
                assert_eq!(i32::from_le_bytes(z.try_into().unwrap()), 0);
            }
        }
        let instances = &out.files["instances.bin"];
        let mut blockers = 0;
        let mut grass_health = std::collections::BTreeSet::new();
        for record in instances.chunks_exact(32) {
            let mesh = u16::from_le_bytes(record[..2].try_into().unwrap());
            if mesh == 0 {
                assert_ne!(record[20..22], [0, 0], "grass yaw");
                assert!((1..255).contains(&record[26]), "grass health");
                grass_health.insert(record[26]);
            }
            if record[2] & 1 != 0 {
                let [x, y] = [4, 8].map(|offset| {
                    i64::from(i32::from_le_bytes(
                        record[offset..offset + 4].try_into().unwrap(),
                    ))
                });
                assert!(x * x + y * y >= 60_000_i64.pow(2));
                blockers += 1;
            }
        }
        assert!(grass_health.len() > 1);
        assert!(blockers > 0);
    }
}
