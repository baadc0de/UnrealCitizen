//! Adapt cell scatter to the valley and bake stable instance transforms.

use std::collections::HashMap;

use anyhow::{Context, Result, ensure};
use uc_pack::{Point, Triangle, interior::bounds::ENVIRONMENT_EXTENT_MM};

use crate::{
    integer::{ONE, draw, lerp, mul, noise, ramp, round},
    kit::{Kit, Mesh},
    rotation::{Rotation, quaternion, slope_mdeg},
    scatter::{Cell, Fields, Pick, STEM_GAP_MM, Scatter, within},
    terrain::{CLEARANCE_MM, Grid, Terrain, clearing_regrowth},
};

const EDGES: [i32; 5] = [1_000, 2_000, 4_000, 8_000, 16_000];
const WOOD_LEVEL: u32 = 2;
const RING_LEVEL: u32 = 3;
const FAR_LEVEL: u32 = 4;

#[derive(Clone, Copy)]
pub(crate) struct Instance {
    pub mesh: u16,
    pub flags: u16,
    pub position: Point,
    pub quaternion: [i16; 4],
    pub scale: u16,
    pub health: u8,
    pub season: u8,
    pub wind: [u16; 2],
}

impl Instance {
    fn new(
        cell: Cell,
        seed: u64,
        p: Point,
        gradient: [i64; 2],
        slope: i64,
        mesh: &Mesh,
        pick: Pick,
    ) -> Result<Self> {
        let salt_offset = if pick.cover { 32 } else { 0 };
        let choice = |salt, [lo, hi]: [i32; 2]| {
            i64::from(lo)
                + draw(
                    cell.bits(seed, salt + salt_offset),
                    i64::from(hi) - i64::from(lo) + 1,
                )
        };
        let variant = pick.variant;
        let angles = std::array::from_fn(|axis| {
            let lo = variant.turn_min_mdeg[axis];
            let hi = variant.turn_max_mdeg[axis];
            let step = variant.turn_step_mdeg[axis];
            if step == 0 {
                return choice(12 + axis as u32, [lo, hi]);
            }
            let bins = (i64::from(hi) - i64::from(lo)) / i64::from(step) + 1;
            i64::from(lo)
                + i64::from(step) * draw(cell.bits(seed, 12 + axis as u32 + salt_offset), bins)
        });
        let quaternion = quaternion(
            angles,
            gradient,
            mul(slope, i64::from(variant.slope_align_ppm)),
        );
        let z = i32::try_from(i64::from(p[2]) + choice(11, variant.z_mm))
            .context("instance Z outside i32 mm")?;
        Ok(Self {
            mesh: variant.mesh as u16,
            flags: u16::from(!mesh.triangles.is_empty())
                | u16::from(pick.cover) << 1
                | u16::from(pick.rock) << 2,
            position: [p[0], p[1], z],
            quaternion,
            scale: round(choice(10, variant.scale_ppm), 100) as u16,
            health: round(pick.health * 255, ONE) as u8,
            season: round(pick.season * 255, ONE) as u8,
            wind: [20, 21].map(|salt| (cell.bits(seed, salt) >> 16) as u16),
        })
    }

    pub fn append(self, bytes: &mut Vec<u8>) {
        bytes.extend(self.mesh.to_le_bytes());
        bytes.extend(self.flags.to_le_bytes());
        bytes.extend(self.position.into_iter().flat_map(i32::to_le_bytes));
        bytes.extend(self.quaternion.into_iter().flat_map(i16::to_le_bytes));
        bytes.extend(self.scale.to_le_bytes());
        bytes.extend([self.health, self.season]);
        bytes.extend(self.wind.into_iter().flat_map(u16::to_le_bytes));
    }

    fn blocks(self) -> bool {
        self.flags & 1 != 0
    }

    pub fn contact(self, mesh: &Mesh) -> Result<Vec<Triangle>> {
        if !self.blocks() {
            return Ok(Vec::new());
        }
        let rotation = Rotation::from_quaternion(self.quaternion);
        let mut points = Vec::with_capacity(mesh.points_mm.len());
        for &p in &mesh.points_mm {
            let p = rotation.place(p, self.scale, self.position)?;
            ensure!(
                p.iter()
                    .all(|&v| i64::from(v).abs() <= ENVIRONMENT_EXTENT_MM),
                "{}: collision outside the environment's extent",
                mesh.id
            );
            points.push(p);
        }
        Ok(mesh
            .triangles
            .iter()
            .map(|[a, b, c]| [points[*a], points[*b], points[*c]])
            .collect())
    }
}

#[derive(Clone, Copy)]
struct Candidate {
    cell: Cell,
    rank: (u32, bool, u32, Cell, bool),
    instance: Instance,
    stem: i64,
    crown: i64,
    shade: i64,
    canopy: bool,
    extra_rock: bool,
    distant_tree: bool,
}

impl Candidate {
    fn horizontal(self) -> [i32; 2] {
        [self.instance.position[0], self.instance.position[1]]
    }
}

type Candidates = [Option<Candidate>; 2];

struct Site {
    point: [i32; 2],
    z: i32,
    gradient: [i64; 2],
    fields: Fields,
    scatter_slot: usize,
}

struct Canopy {
    light: i64,
    litter: i64,
    shade_sum: i64,
}

pub(crate) struct Placement<'a> {
    pub terrain: Terrain<'a>,
    kit: &'a Kit,
    scatter: [[Scatter<'a>; EDGES.len()]; 2],
    radii: [[i64; 2]; EDGES.len()],
    raw: HashMap<Cell, Candidates>,
    kept: HashMap<Cell, Candidates>,
    forecast: bool,
}

impl<'a> Placement<'a> {
    pub fn new(terrain: Terrain<'a>, kit: &'a Kit) -> Self {
        let ring_level = if terrain.is_viewer_patch() { WOOD_LEVEL } else { RING_LEVEL };
        let scatter = std::array::from_fn(|grid| {
            let min = if grid == 0 {
                EDGES[0]
            } else {
                EDGES[ring_level as usize]
            };
            EDGES.map(|size| Scatter::new(kit, size, [min, EDGES[4]]))
        });
        let radii = std::array::from_fn(|level| {
            let a = scatter[0][level].radii(kit);
            let b = scatter[1][level].radii(kit);
            [a[0].max(b[0]), a[1].max(b[1])]
        });
        Self {
            terrain,
            kit,
            scatter,
            radii,
            raw: HashMap::new(),
            kept: HashMap::new(),
            forecast: false,
        }
    }

    pub fn tile(
        &mut self, grid: Grid, ix: i32, iy: i32, mut crowns: Option<&mut Vec<(Instance, i64)>>,
    ) -> Result<Vec<Instance>> {
        let spec = self.terrain.spec(grid);
        let [x, y] = [ix, iy].map(|n| spec.coord(n * spec.tile_quads));
        let mut instances = Vec::new();
        let min_level = match grid {
            Grid::Core => 0,
            Grid::Ring if self.terrain.is_viewer_patch() => WOOD_LEVEL,
            Grid::Ring => RING_LEVEL,
            Grid::Far => FAR_LEVEL,
        };
        for level in (min_level..EDGES.len() as u32).rev() {
            let edge = EDGES[level as usize];
            for iy in y / edge..(y + spec.tile_edge()) / edge {
                for ix in x / edge..(x + spec.tile_edge()) / edge {
                    let cell = Cell { level, ix, iy };
                    let [living, cover] = self.kept(cell)?;
                    if let Some(templates) = crowns.as_deref_mut()
                        && let Some(tree) = living.filter(|c| c.distant_tree)
                        && let Some(template) = self.crown_template(tree.instance)
                    {
                        templates.push(template);
                    }
                    let [living, cover] = [living, cover].map(|c| c.map(|c| c.instance));
                    if grid == Grid::Far {
                        instances.extend(living.map(|mut plant| {
                            plant.flags &= !1;
                            plant
                        }));
                        continue;
                    }
                    if grid == Grid::Ring && level == WOOD_LEVEL {
                        instances.extend(living);
                        continue;
                    }
                    let [log, litter] = self.fallen(cell)?;
                    let cover = if cover.is_some_and(|c| c.flags & 4 != 0) {
                        cover
                    } else {
                        litter.or(cover)
                    };
                    instances.extend([living, log, cover].into_iter().flatten());
                }
            }
        }
        Ok(instances)
    }

    fn crown_template(&self, item: Instance) -> Option<(Instance, i64)> {
        let mesh = &self.kit.meshes[item.mesh as usize];
        let scale = i64::from(item.scale);
        let height = i64::from(mesh.max_mm[2]) - i64::from(mesh.min_mm[2]);
        (height >= 6_000 && height * scale >= 6_000 * 10_000)
            .then(|| (item, (2 * i64::from(mesh.crown_mm)).max(height / 2).min(height) * scale / 10_000))
    }

    /// Scatter the distant draw instances on one lattice across both grids.
    pub fn bake_crowns(
        &self,
        templates: &[(Instance, i64)],
        mut progress: impl FnMut() -> Result<()>,
    ) -> Result<Vec<u8>> {
        const EDGE: i32 = 18_000;
        const RADIUS: i32 = 3_460_000;
        let mut bytes = Vec::new();
        if templates.is_empty() {
            return Ok(bytes);
        }
        let seed = self.terrain.key.seed;
        let extent = (RADIUS + EDGE - 1) / EDGE;
        for iy in -extent..extent {
            if iy % 16 == 0 { progress()?; }
            for ix in -extent..extent {
                let cell = Cell { level: 5, ix, iy };
                let [ox, oy] = cell.offset(seed, EDGE);
                let point = [ix * EDGE + ox, iy * EDGE + oy];
                let radius = distance_from_clearing(point);
                if !(650_000..i64::from(RADIUS)).contains(&radius) { continue; }
                let Some(grid) = self.terrain.grid_at(point) else { continue };
                let (z, gradient) = self.terrain.sample(grid, point);
                let field = ForestSite::at(&self.terrain, point, z, gradient, slope_mdeg(gradient)).paint(radius);
                let index = draw(cell.bits(seed, 2), templates.len() as i64) as usize;
                let (mut tree, crown_mm) = templates[index];
                let growth = ONE + mul(220_000, ramp(800_000, 2_800_000, radius));
                if draw(cell.bits(seed, 3), ONE) >= crown_density(field, radius, mul(crown_mm, growth)) { continue; }
                tree.position = [point[0], point[1], z];
                tree.scale = mul(i64::from(tree.scale), growth).min(i64::from(u16::MAX)) as u16;
                tree.flags = 0;
                tree.wind = [0; 2];
                tree.append(&mut bytes);
            }
        }
        Ok(bytes)
    }

    fn site(&self, cell: Cell, offset_salt: u32) -> Option<Site> {
        let edge = EDGES[cell.level as usize];
        let xy = [cell.ix * edge, cell.iy * edge];
        let grid = self.terrain.grid_at(xy).or_else(|| {
            (self.forecast
                && xy
                    .iter()
                    .all(|v| v.abs() < self.terrain.spec(Grid::Far).half()))
            .then_some(Grid::Far)
        })?;
        let viewer = self.terrain.is_viewer_patch();
        let min_level = if viewer { WOOD_LEVEL } else { RING_LEVEL };
        if grid != Grid::Core && cell.level < min_level {
            return None;
        }
        let slot = usize::from(grid != Grid::Core);
        if self.scatter[slot][cell.level as usize].empty() {
            return None;
        }
        let seed = self.terrain.key.seed;
        let [ox, oy] = if offset_salt == 0 {
            cell.offset(seed, edge)
        } else {
            [offset_salt, offset_salt + 1]
                .map(|salt| draw(cell.bits(seed, salt), i64::from(edge)) as i32)
        };
        let point = [xy[0] + ox, xy[1] + oy];
        let distance = i64::from(point[0].abs().max(point[1].abs()));
        if viewer {
            let join = i64::from(self.terrain.spec(Grid::Ring).half());
            if grid == Grid::Far
                && (cell.level < FAR_LEVEL
                    || draw(cell.bits(seed, 25), ONE)
                        >= ramp(join + 1_024_000, join + 55_000, distance))
            {
                return None;
            }
            if grid == Grid::Ring && cell.level < FAR_LEVEL
                && draw(cell.bits(seed, 25), ONE) >= ramp(join, join - 230_000, distance)
            {
                return None;
            }
        }
        if cell.level < min_level
            && draw(cell.bits(seed, 24), ONE)
                >= edge_density(seed, point, self.terrain.spec(Grid::Core).half())
        {
            return None;
        }
        let (z, gradient) = self.terrain.sample(grid, point);
        let fields = self.terrain.fields(point, z, gradient);
        Some(Site {
            point,
            z,
            gradient,
            fields,
            scatter_slot: slot,
        })
    }

    fn raw(&mut self, cell: Cell) -> Result<Candidates> {
        if let Some(&known) = self.raw.get(&cell) {
            return Ok(known);
        }
        let Some(Site {
            point,
            z,
            gradient,
            mut fields,
            scatter_slot,
        }) = self.site(cell, 0)
        else {
            return Ok([None; 2]);
        };
        let seed = self.terrain.key.seed;
        let mut uphill = 0;
        let mut density = ONE;
        let fine_ring = scatter_slot != 0 && cell.level == WOOD_LEVEL;
        let apply_forest = self.terrain.is_viewer_patch() && cell.level >= WOOD_LEVEL;
        if apply_forest {
            let radius = distance_from_clearing(point);
            let forest = ForestSite::at(&self.terrain, point, z, gradient, fields.slope_mdeg);
            let change = ramp(115_000, 245_000, radius);
            density = lerp(ONE, mul(forest.habitat, forest.instances(radius, cell.level)), change);
            uphill = mul(change, ramp(70_000, 270_000, forest.rise).max(ramp(16_000, 38_000, fields.slope_mdeg)));
        }
        let extra_rock = fine_ring && draw(cell.bits(seed, 26), ONE) >= density;
        let picks = if extra_rock {
            let Some(rock) = self.scatter[scatter_slot][cell.level as usize].standing_rock(cell, fields) else {
                return Ok([None; 2]);
            };
            [Some(rock), None]
        } else {
            fields.light_ppm = self.canopy(cell.level + 1, point)?.light;
            fields.regrowth_ppm = clearing_regrowth(seed, point).max(mul(600_000, uphill));
            self.scatter[scatter_slot][cell.level as usize].living(cell, point, fields)
        };
        let mut picked = [None; 2];
        for (i, pick) in picks.into_iter().enumerate() {
            let Some(pick) = pick else {
                continue;
            };
            if (fine_ring && pick.cover) || (!pick.rock && draw(cell.bits(seed, 26), ONE) >= density) {
                continue;
            }
            let mesh = &self.kit.meshes[pick.variant.mesh];
            let mut instance = Instance::new(
                cell,
                seed,
                [point[0], point[1], z],
                gradient,
                fields.slope_mdeg,
                mesh,
                pick,
            )?;
            if !pick.rock && uphill > 0 {
                let minimum = round(i64::from(pick.variant.scale_ppm[0]), 100);
                instance.scale = lerp(i64::from(instance.scale), minimum, uphill) as u16;
            }
            let radius = |r| round(i64::from(r) * i64::from(instance.scale), 10_000);
            let stem = radius(mesh.stem_mm);
            if instance.blocks() && within(point.map(i64::from), CLEARANCE_MM + stem) {
                continue;
            }
            picked[i] = Some(Candidate {
                cell,
                rank: (
                    cell.level,
                    pick.rock,
                    cell.bits(seed, 16),
                    cell,
                    !pick.cover,
                ),
                instance,
                stem,
                crown: if pick.canopy || pick.shade > 0 {
                    radius(pick.variant.crown_mm(mesh))
                } else {
                    0
                },
                shade: pick.shade,
                canopy: pick.canopy,
                extra_rock,
                distant_tree: !pick.rock && !pick.cover && pick.variant.biome_tag != Some(0),
            });
        }
        self.raw.insert(cell, picked);
        Ok(picked)
    }

    fn neighbours(
        &self,
        level: u32,
        p: [i32; 2],
        reach: i64,
    ) -> impl Iterator<Item = Cell> + use<> {
        let edge = EDGES[level as usize];
        let grid = if self.forecast || self.terrain.is_viewer_patch() {
            Grid::Far
        } else {
            Grid::Ring
        };
        let half = i64::from(self.terrain.spec(grid).half());
        let [x, y] = p.map(|a| {
            let lo = (i64::from(a) - reach).max(-half) as i32;
            let hi = (i64::from(a) + reach).min(half - 1) as i32;
            lo.div_euclid(edge)..=hi.div_euclid(edge)
        });
        y.flat_map(move |iy| x.clone().map(move |ix| Cell { level, ix, iy }))
    }

    fn canopy(&mut self, first_level: u32, point: [i32; 2]) -> Result<Canopy> {
        let mut canopy = Canopy {
            light: ONE,
            litter: 0,
            shade_sum: 0,
        };
        for higher in (first_level..EDGES.len() as u32).rev() {
            let reach = self.radii[higher as usize][1];
            if reach == 0 {
                continue;
            }
            for other in self.neighbours(higher, point, reach) {
                for c in self.kept(other)?.into_iter().flatten() {
                    if c.crown > 0 {
                        let cover = crown_cover(delta(point, c.horizontal()), c.crown);
                        let shade = mul(c.shade, cover);
                        canopy.light = mul(canopy.light, ONE - shade);
                        canopy.shade_sum += shade;
                        if c.canopy {
                            canopy.litter = canopy.litter.max(cover);
                        }
                    }
                }
            }
        }
        Ok(canopy)
    }

    // The second pass reads settled living plants, including neighbours at the same scale.
    fn fallen(&mut self, cell: Cell) -> Result<[Option<Instance>; 2]> {
        let level = cell.level as usize;
        if !self.scatter[0][level].has_litter() && !self.scatter[1][level].has_litter() {
            return Ok([None; 2]);
        }
        let Some(Site {
            point,
            z,
            gradient,
            mut fields,
            scatter_slot,
        }) = self.site(cell, 26)
        else {
            return Ok([None; 2]);
        };
        fields.canopy_ppm = self.canopy(cell.level, point)?.litter;
        if fields.canopy_ppm == 0 {
            return Ok([None; 2]);
        }
        let mut fallen = [None; 2];
        for (i, pick) in self.scatter[scatter_slot][level]
            .litter(cell, point, fields)
            .into_iter()
            .enumerate()
        {
            let Some(pick) = pick else { continue };
            let mesh = &self.kit.meshes[pick.variant.mesh];
            let mut instance = Instance::new(
                cell,
                self.terrain.key.seed,
                [point[0], point[1], z],
                gradient,
                fields.slope_mdeg,
                mesh,
                pick,
            )?;
            if pick.cover {
                instance.flags &= !1;
            } else if instance.blocks() && !self.log_clear(instance, mesh)? {
                continue;
            }
            fallen[i] = Some(instance);
        }
        Ok(fallen)
    }

    fn log_clear(&mut self, log: Instance, mesh: &Mesh) -> Result<bool> {
        let origin = [log.position[0], log.position[1]];
        let faces = log
            .contact(mesh)?
            .into_iter()
            .map(|t| t.map(|[x, y, _]| [x, y]))
            .collect::<Vec<_>>();
        let reach = faces
            .iter()
            .flatten()
            .map(|&v| {
                let [x, y] = delta(v, origin);
                x.abs().max(y.abs())
            })
            .max()
            .unwrap_or(0);
        let touches = |point, radius| faces.iter().any(|&face| near_triangle(face, point, radius));
        if touches([0, 0], CLEARANCE_MM) {
            return Ok(false);
        }
        for level in 0..EDGES.len() as u32 {
            for other in self.neighbours(
                level,
                origin,
                reach + self.radii[level as usize][0] + STEM_GAP_MM,
            ) {
                for stem in self.kept(other)?.into_iter().flatten() {
                    if !stem.extra_rock && stem.instance.blocks() && touches(stem.horizontal(), stem.stem + STEM_GAP_MM)
                    {
                        return Ok(false);
                    }
                }
            }
        }
        Ok(true)
    }

    /// Colour of virtual ground cover, sampled on the same lattice on either side of the grid seams.
    pub fn bake_cover(&mut self, full_far_detail: bool, mut progress: impl FnMut(f32) -> Result<()>) -> Result<[Vec<u8>; 3]> {
        self.forecast = true;
        let core_half = self.terrain.spec(Grid::Core).half();
        let ring_half = self.terrain.spec(Grid::Ring).half();
        let mut samples = HashMap::new();
        let mut files = [Vec::new(), Vec::new(), Vec::new()];
        for (index, (grid, bytes)) in [Grid::Core, Grid::Ring, Grid::Far]
            .into_iter()
            .zip(&mut files)
            .enumerate()
        {
            let spec = self.terrain.spec(grid);
            for iy in 0..spec.posts {
                if iy % 16 == 0 {
                    progress((index as f32 + iy as f32 / spec.posts as f32) / 3.0)?;
                }
                for ix in 0..spec.posts {
                    let [x, y] = [spec.coord(ix), spec.coord(iy)];
                    // Outlying ground uses the slope and runoff at each post, with canopy cover forecast more broadly.
                    let edge = x.abs().max(y.abs());
                    let step = if full_far_detail || edge <= core_half {
                        8_000
                    } else if edge <= ring_half {
                        16_000
                    } else {
                        spec.step_mm * 4
                    };
                    let base = [x, y].map(|v| v.div_euclid(step) * step);
                    let mut sample = |dx, dy| {
                        let xy = [base[0] + dx, base[1] + dy];
                        if let Some(&known) = samples.get(&xy) {
                            return Ok::<_, anyhow::Error>(known);
                        }
                        let value = self.cover_at(xy)?;
                        samples.insert(xy, value);
                        Ok(value)
                    };
                    let [dx, dy] = [x, y].map(|v| i64::from(v.rem_euclid(step)));
                    let a = sample(0, 0)?;
                    let mut value = if dx == 0 && dy == 0 {
                        a
                    } else {
                        let b = sample(step, 0)?;
                        let c = sample(0, step)?;
                        let d = sample(step, step)?;
                        let step = i64::from(step);
                        std::array::from_fn(|i| {
                            let top = i64::from(a[i]) * (step - dx) + i64::from(b[i]) * dx;
                            let bottom = i64::from(c[i]) * (step - dx) + i64::from(d[i]) * dx;
                            round(top * (step - dy) + bottom * dy, step * step) as u8
                        })
                    };
                    if grid == Grid::Core {
                        let p = [x, y];
                        let seed = self.terrain.key.seed;
                        let shade = self.canopy(0, p)?.shade_sum;
                        let patch = 350_000 + mul(650_000, noise(seed, 0, p, 2_900, 38));
                        let bed = mul(
                            mul(ramp(40_000, 700_000, shade), patch),
                            edge_density(seed, p, spec.half()),
                        );
                        value[1] = value[1].max(round(bed * 255, ONE) as u8);
                    }
                    if self.terrain.is_viewer_patch() {
                        let patches = noise(self.terrain.key.seed, 0, [x, y], 155_000, 47);
                        value[0] = mul(i64::from(value[0]), 480_000 + mul(520_000, patches)) as u8;
                        let shape = self.terrain.landform([x, y]);
                        let grass = if shape.wet == 0 { 0 } else {
                            let (_, gradient) = self.terrain.sample(grid, [x, y]);
                            let slope = crate::rotation::slope_mdeg(gradient);
                            mul(shape.wet, ramp(30_000, 12_000, slope))
                        };
                        value[0] = value[0].max(mul(224, grass) as u8);
                    }
                    bytes.extend(value);
                }
            }
        }
        Ok(files)
    }

    fn cover_at(&mut self, at: [i32; 2]) -> Result<[u8; 2]> {
        let mut total = [0; 2];
        for [dx, dy] in [
            [-2_000, -2_000],
            [2_000, -2_000],
            [-2_000, 2_000],
            [2_000, 2_000],
        ] {
            let half = self.terrain.spec(Grid::Far).half();
            let point = [at[0] + dx, at[1] + dy].map(|v| v.clamp(-half, half - 1));
            let grid = self.terrain.grid_at(point).unwrap_or(Grid::Far);
            let (z, grad) = self.terrain.sample(grid, point);
            let mut fields = self.terrain.fields(point, z, grad);
            let mut exposed = [ONE; 2];
            for (level, edge) in EDGES[..RING_LEVEL as usize].iter().copied().enumerate() {
                let canopy = self.canopy(level as u32 + 1, point)?;
                fields.light_ppm = canopy.light;
                fields.canopy_ppm = canopy.litter;
                let [ix, iy] = point.map(|v| v.div_euclid(edge));
                let cell = Cell {
                    level: level as u32,
                    ix,
                    iy,
                };
                if let Some(pick) = self.scatter[0][level].pick(cell, point, fields)[1]
                    && !pick.rock
                {
                    let slot = usize::from(pick.variant.litter);
                    let ratio = (i64::from(pick.variant.size_mm) * ONE / i64::from(edge)).min(ONE);
                    exposed[slot] = mul(exposed[slot], ONE - mul(ratio, ratio));
                }
            }
            for (sum, bare) in total.iter_mut().zip(exposed) {
                *sum += ONE - bare;
            }
        }
        Ok(total.map(|v| round(v * 255, 4 * ONE) as u8))
    }

    fn kept(&mut self, cell: Cell) -> Result<Candidates> {
        if let Some(&known) = self.kept.get(&cell) {
            return Ok(known);
        }
        let mut candidates = self.raw(cell)?;
        for slot in &mut candidates {
            if let Some(c) = slot
                && c.instance.blocks()
                && self.displaced(*c)?
            {
                *slot = None;
            }
        }
        self.kept.insert(cell, candidates);
        Ok(candidates)
    }

    fn displaced(&mut self, c: Candidate) -> Result<bool> {
        let p = c.horizontal();
        let first = if c.extra_rock { 0 } else { c.cell.level };
        for level in first..EDGES.len() as u32 {
            let reach = c.stem + self.radii[level as usize][0] + STEM_GAP_MM;
            for cell in self.neighbours(level, p, reach) {
                if self.raw(cell)?.into_iter().flatten().any(|other| {
                    other.instance.blocks()
                        // Fill gaps with new stones without displacing an existing plant or stone.
                        && (!other.extra_rock && c.extra_rock
                            || other.extra_rock == c.extra_rock && other.rank > c.rank)
                        && within(
                            delta(p, other.horizontal()),
                            c.stem + other.stem + STEM_GAP_MM,
                        )
                }) {
                    return Ok(true);
                }
            }
        }
        Ok(false)
    }
}

fn delta(a: [i32; 2], b: [i32; 2]) -> [i64; 2] {
    [
        i64::from(a[0]) - i64::from(b[0]),
        i64::from(a[1]) - i64::from(b[1]),
    ]
}

fn crown_cover([x, y]: [i64; 2], radius: i64) -> i64 {
    let distance = x * x + y * y;
    let edge = radius * radius;
    if distance >= edge {
        return 0;
    }
    let remaining = i128::from(edge - distance) * i128::from(ONE);
    ((remaining + i128::from(edge / 2)) / i128::from(edge)) as i64
}

// Does the projected contact triangle touch the stem's clearance circle?
fn near_triangle(face: [[i32; 2]; 3], point: [i32; 2], radius: i64) -> bool {
    let cross = |[ax, ay]: [i64; 2], [bx, by]: [i64; 2]| {
        i128::from(ax) * i128::from(by) - i128::from(ay) * i128::from(bx)
    };
    let dot = |[ax, ay]: [i64; 2], [bx, by]: [i64; 2]| {
        i128::from(ax) * i128::from(bx) + i128::from(ay) * i128::from(by)
    };
    let rel = face.map(|v| delta(v, point));
    let turns = [
        cross(rel[0], rel[1]),
        cross(rel[1], rel[2]),
        cross(rel[2], rel[0]),
    ];
    if turns.iter().any(|&v| v != 0)
        && (turns.iter().all(|&v| v >= 0) || turns.iter().all(|&v| v <= 0))
    {
        return true;
    }
    let radius_sq = i128::from(radius).pow(2);
    for (a, b) in rel.into_iter().zip(rel.into_iter().cycle().skip(1)) {
        if dot(a, a) < radius_sq {
            return true;
        }
        let edge = [b[0] - a[0], b[1] - a[1]];
        let projection = -dot(a, edge);
        let length_sq = dot(edge, edge);
        if projection > 0 && projection < length_sq && cross(a, b).pow(2) < radius_sq * length_sq {
            return true;
        }
    }
    false
}

fn edge_density(seed: u64, point: [i32; 2], half: i32) -> i64 {
    let remaining = i64::from(half - point[0].abs().max(point[1].abs()));
    if remaining >= 150_000 {
        return ONE;
    }
    let width = 100_000 + mul(50_000, noise(seed, 0, point, 32_000, 36));
    ramp(0, width, remaining)
}

fn distance_from_clearing(point: [i32; 2]) -> i64 {
    let [x, y] = point.map(i64::from);
    (x * x + y * y).isqrt()
}

#[derive(Clone, Copy)]
struct ForestSite {
    habitat: i64,
    grove: i64,
    rise: i64,
    shelter: i64,
    crest: i64,
}

impl ForestSite {
    fn at(terrain: &Terrain<'_>, point: [i32; 2], z: i32, gradient: [i64; 2], slope: i64) -> Self {
        let shape = terrain.landform(point);
        let rock = terrain.exposed_rock(slope, shape);
        let rise = i64::from(z) - mul(65_000, shape.wet);
        // An uphill gradient towards the sun leaves the slope facing away from it.
        let shade = ramp(0, 360_000, gradient[1]);
        let grove = noise(terrain.key.seed, 0, point, 170_000, 45);
        let gap = ramp(145_000, 390_000, grove).max(mul(850_000, shape.wet));
        let habitat = mul(forest_density(slope, rise, rock, shape.wet, shade), gap);
        Self { habitat, grove, rise, shelter: shape.wet.max(shade), crest: shape.crest }
    }

    fn instances(self, radius: i64, level: u32) -> i64 {
        let limit = if level == WOOD_LEVEL { 910_000 } else { 1_180_000 };
        let limit = limit + mul(140_000, 2 * self.grove - ONE);
        ramp(limit, limit - 390_000, radius)
    }

    fn paint(self, radius: i64) -> i64 {
        let rim = 3_120_000 + mul(220_000, self.shelter) + mul(120_000, 2 * self.grove - ONE);
        let fade = mul(ONE - self.instances(radius, FAR_LEVEL), ramp(rim, rim - 580_000, radius));
        let sheltered = mul(520_000 + mul(480_000, self.shelter), ONE - self.crest);
        mul(mul(ramp(75_000, 520_000, self.habitat), sheltered), fade)
    }
}

fn crown_density(field: i64, radius: i64, crown_mm: i64) -> i64 {
    // At 1080p and a 90 degree horizontal field of view, 960 pixels span one focal length.
    let limit = crown_mm * 320;
    mul(field, ramp(limit, limit - 650_000, radius))
}

/// Bake one canopy field on the far lattice. Both grids sample it at their join.
pub(crate) fn bake_canopy(terrain: &Terrain<'_>, mut progress: impl FnMut() -> Result<()>) -> Result<[Vec<u8>; 2]> {
    let far = terrain.spec(Grid::Far);
    let mut field = Vec::with_capacity((far.posts * far.posts) as usize);
    for iy in 0..far.posts {
        if iy % 16 == 0 { progress()?; }
        for ix in 0..far.posts {
            let point = [far.coord(ix), far.coord(iy)];
            let radius = distance_from_clearing(point);
            let mask = if (650_000..3_460_000).contains(&radius) {
                let grid = terrain.grid_at(point).unwrap_or(Grid::Far);
                let (z, gradient) = terrain.sample(grid, point);
                ForestSite::at(terrain, point, z, gradient, slope_mdeg(gradient)).paint(radius)
            } else { 0 };
            field.push(round(mask * 255, ONE) as u8);
        }
    }
    let ring = terrain.spec(Grid::Ring);
    let mut fine = Vec::with_capacity((ring.posts * ring.posts) as usize);
    for iy in 0..ring.posts {
        for ix in 0..ring.posts {
            let [x, y] = [ring.coord(ix), ring.coord(iy)].map(|v| v + far.half());
            let a = (y / far.step_mm * far.posts + x / far.step_mm) as usize;
            let [u, v] = [x, y].map(|p| i64::from(p % far.step_mm) * ONE / i64::from(far.step_mm));
            let row = |i| lerp(i64::from(field[i]) * ONE, i64::from(field[i + 1]) * ONE, u);
            fine.push(round(lerp(row(a), row(a + far.posts as usize), v), ONE) as u8);
        }
    }
    Ok([fine, field])
}

fn forest_density(slope: i64, rise: i64, rock: i64, wet: i64, shade: i64) -> i64 {
    let slope = ramp(39_000, 12_000, slope);
    let height = 120_000 + mul(880_000, ramp(280_000, 85_000, rise));
    let soil = ramp(680_000, 100_000, rock);
    let shelter = 690_000 + mul(310_000, wet.max(shade));
    mul(mul(slope, height), mul(soil, shelter))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn viewer_neighbours_cover_the_far_ring_before_forecast() {
        assert_eq!(
            crate::witness().unwrap(),
            concat!(
                "valley core=cee5d674e07192f4705d4e68d740ef3baa9afc440ffbc8b590c94bcf14fd4901 ",
                "ring=d20a5d5636a602545e0a0b739f22f79d43f02ab666edfdbbd0019386f9968aa7 ",
                "far=6c2846df6f82fb3385022359b70381f2a349fa8ed91b340ce9e06fe089ba719f ",
                "instances=9e683b0970505c7c8f45616146cc95bae4d8afe8340a1cc6a5cc75663f40cd1d ",
                "pack=20f1a03779eafe209c00107d9cca5f56662049e668d4dd25ed24b447eb4a8116",
            ),
        );
        let (key, kit) = crate::kit::read(
            include_bytes!("../tests/fixtures/key.json"),
            include_bytes!("../tests/fixtures/kit_min/kit.json"),
        )
        .unwrap();
        let prepared = Placement::new(Terrain::new(&key, &kit, crate::terrain::FULL), &kit);
        let patch = crate::PatchTerrain::small(crate::Landscape::Fluvial, key.seed);
        let viewer = Placement::new(Terrain::viewer_patch(&key, &kit, &patch), &kit);
        let level = 4;
        let edge = EDGES[level as usize];
        let seam = viewer.terrain.spec(Grid::Ring).half();
        let at = [seam - 1_000, 0];
        let across_seam = |placement: &Placement| {
            placement
                .neighbours(level, at, 4_000)
                .any(|cell| cell.ix == seam / edge)
        };
        assert!(!across_seam(&prepared));
        assert!(across_seam(&viewer), "scatter checks across the ring seam");
        assert_eq!(viewer.neighbours(level, [1_500_000, 0], 4_000).count(), 4);
    }

    #[test]
    fn log_clearance_uses_projected_width_and_length() {
        let face = [[-4_000, -150], [4_000, -150], [4_000, 150]];
        assert!(near_triangle(face, [3_800, 0], 350));
        assert!(near_triangle(face, [0, -460], 350));
        assert!(!near_triangle(face, [0, -600], 350));
        assert!(!near_triangle(face, [4_500, 0], 350));
    }

    #[test]
    fn forecast_cover_beyond_the_core_uses_the_same_soil_limits() {
        let (key, mut kit) = crate::kit::read(
            include_bytes!("../tests/fixtures/key.json"),
            include_bytes!("../tests/fixtures/kit_min/kit.json"),
        )
        .unwrap();
        let at = [320_000, 0];
        let mut placement = Placement::new(Terrain::new(&key, &kit, crate::terrain::FULL), &kit);
        assert_eq!(placement.terrain.grid_at(at), Some(Grid::Ring));
        assert!(placement.cover_at(at).unwrap()[0] > 0);
        kit.species[0].limits.soil_mm = Some(crate::kit::Limit {
            min: 50_000,
            max: 100_000,
            low_ppm: Some(0),
            high_ppm: None,
        });
        let mut placement = Placement::new(Terrain::new(&key, &kit, crate::terrain::FULL), &kit);
        assert_eq!(placement.cover_at(at).unwrap(), [0; 2]);
    }
    #[test]
    fn ring_stones_can_spawn_beyond_the_tree_density_limit() {
        let (key, mut kit) = crate::kit::read(
            include_bytes!("../tests/fixtures/key.json"),
            include_bytes!("../tests/fixtures/kit_min/kit.json"),
        ).unwrap();
        kit.rocks[0].chance_ppm = ONE as i32;
        let patch = crate::PatchTerrain::small(crate::Landscape::Fluvial, key.seed);
        let mut placement = Placement::new(Terrain::viewer_patch(&key, &kit, &patch), &kit);
        let found = (175..191).any(|iy| {
            let cell = Cell { level: WOOD_LEVEL, ix: 212, iy };
            placement.kept(cell).unwrap().into_iter().flatten().any(|c| c.instance.flags & 4 != 0)
        });
        assert!(found, "standing stones use the rock rules beyond the tree line");
    }

    #[test]
    fn shade_tapers_from_the_authored_density_to_the_crown_edge() {
        let density = 800_000;
        assert_eq!(mul(density, crown_cover([0, 0], 5_000)), density);
        assert_eq!(mul(density, crown_cover([3_000, 0], 5_000)), 512_000);
        assert_eq!(crown_cover([3_000, 4_000], 5_000), 0);
    }

    #[test]
    fn small_cell_density_fades_to_zero_at_the_core_edge() {
        let half = 256_000;
        assert_eq!(edge_density(1, [half, 0], half), 0);
        assert_eq!(edge_density(1, [-half, half], half), 0);
        assert_eq!(edge_density(1, [half - 150_000, 0], half), ONE);
        let samples = [-128_000, 0, 128_000].map(|y| edge_density(1, [half - 60_000, y], half));
        assert!(samples.iter().all(|&chance| (1..ONE).contains(&chance)));
        assert_ne!(samples[0], samples[1]);
    }

    #[test]
    fn forest_is_densest_on_low_gentle_ground() {
        let sites = [(6_000, 20_000, 0), (26_000, 20_000, 0), (6_000, 220_000, 0), (6_000, 20_000, ONE)];
        let count = |(slope, rise, rock)| {
            let density = forest_density(slope, rise, rock, 350_000, 300_000);
            (0..256).filter(|&ix| {
                let cell = Cell { level: WOOD_LEVEL, ix, iy: 0 };
                draw(cell.bits(1, 26), ONE) < density
            }).count()
        };
        let [low, steep, high, bare] = sites.map(count);
        assert!(low > 128 && steep < low && high < low);
        assert_eq!(bare, 0);
    }

    #[test]
    fn painted_canopy_takes_over_where_instances_thin() {
        let floor = ForestSite { habitat: ONE, grove: ONE / 2, rise: 0, shelter: ONE, crest: 0 };
        assert_eq!(floor.paint(300_000), 0);
        assert!(floor.paint(1_050_000) > floor.paint(850_000));
        assert!(floor.paint(2_000_000) > ONE / 2);
        assert_eq!(floor.paint(3_500_000), 0);
        assert_eq!(ForestSite { crest: ONE, ..floor }.paint(2_000_000), 0);
        assert_eq!(ForestSite { habitat: 0, ..floor }.paint(2_000_000), 0);
    }

    #[test]
    fn distant_tree_band_keeps_tall_trees_in_the_woodland_field() {
        let floor = ForestSite { habitat: ONE, grove: ONE / 2, rise: 0, shelter: ONE, crest: 0 };
        let coverage = |radius| crown_density(floor.paint(radius), radius, 10_000);
        assert_eq!(coverage(450_000), 0);
        assert!(coverage(1_100_000) > coverage(850_000));
        assert!(coverage(2_000_000) > coverage(3_100_000));
        assert_eq!(crown_density(ONE, 2_000_000, 6_000), 0);
        assert_eq!(coverage(3_500_000), 0);
    }
}
