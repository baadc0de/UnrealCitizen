//! Adapt cell scatter to the valley and bake stable instance transforms.

use std::collections::HashMap;

use anyhow::{Context, Result, ensure};
use uc_pack::{Point, Triangle, interior::bounds::ENVIRONMENT_EXTENT_MM};

use crate::{
    integer::{ONE, draw, mul, noise, ramp, round},
    kit::{Kit, Mesh},
    rotation::{Rotation, quaternion},
    scatter::{Cell, Pick, STEM_GAP_MM, Scatter, within},
    terrain::{CLEARANCE_MM, Grid, Terrain, clearing_regrowth},
};

const EDGES: [i32; 5] = [1_000, 2_000, 4_000, 8_000, 16_000];
const RING_LEVEL: u32 = 3;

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
}

impl Candidate {
    fn horizontal(self) -> [i32; 2] {
        [self.instance.position[0], self.instance.position[1]]
    }
}

type Candidates = [Option<Candidate>; 2];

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
        let scatter = std::array::from_fn(|grid| {
            let min = if grid == 0 {
                EDGES[0]
            } else {
                EDGES[RING_LEVEL as usize]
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

    pub fn tile(&mut self, grid: Grid, ix: i32, iy: i32) -> Result<Vec<Instance>> {
        let spec = self.terrain.spec(grid);
        let [x, y] = [ix, iy].map(|n| spec.coord(n * spec.tile_quads));
        let mut instances = Vec::new();
        let min_level = if grid == Grid::Ring { RING_LEVEL } else { 0 };
        for level in (min_level..EDGES.len() as u32).rev() {
            let edge = EDGES[level as usize];
            for iy in y / edge..(y + spec.tile_edge()) / edge {
                for ix in x / edge..(x + spec.tile_edge()) / edge {
                    instances.extend(
                        self.kept(Cell { level, ix, iy })?
                            .into_iter()
                            .flatten()
                            .map(|c| c.instance),
                    );
                }
            }
        }
        Ok(instances)
    }

    fn raw(&mut self, cell: Cell) -> Result<Candidates> {
        if let Some(&known) = self.raw.get(&cell) {
            return Ok(known);
        }
        let edge = EDGES[cell.level as usize];
        let xy = [cell.ix * edge, cell.iy * edge];
        let Some(grid) = self.terrain.grid_at(xy).or_else(|| {
            (self.forecast
                && xy
                    .iter()
                    .all(|v| v.abs() < self.terrain.spec(Grid::Far).half()))
            .then_some(Grid::Far)
        }) else {
            return Ok([None; 2]);
        };
        if grid != Grid::Core && cell.level < RING_LEVEL {
            return Ok([None; 2]);
        }
        let slot = usize::from(grid != Grid::Core);
        if self.scatter[slot][cell.level as usize].empty() {
            return Ok([None; 2]);
        }
        let seed = self.terrain.key.seed;
        let [ox, oy] = cell.offset(seed, edge);
        let point = [xy[0] + ox, xy[1] + oy];
        if cell.level < RING_LEVEL
            && draw(cell.bits(seed, 24), ONE)
                >= edge_density(seed, point, self.terrain.spec(Grid::Core).half())
        {
            self.raw.insert(cell, [None; 2]);
            return Ok([None; 2]);
        }
        let (height, gradient) = self.terrain.sample(grid, point);
        let mut fields = self.terrain.fields(point, height, gradient);
        (fields.light_ppm, fields.canopy_ppm) = self.canopy(cell.level, point)?;
        fields.regrowth_ppm = clearing_regrowth(point);
        let mut picked = [None; 2];
        for (i, pick) in self.scatter[slot][cell.level as usize]
            .pick(cell, point, fields)
            .into_iter()
            .enumerate()
        {
            let Some(pick) = pick else {
                continue;
            };
            let mesh = &self.kit.meshes[pick.variant.mesh];
            let instance = Instance::new(
                cell,
                seed,
                [point[0], point[1], height],
                gradient,
                fields.slope_mdeg,
                mesh,
                pick,
            )?;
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
        let half = i64::from(
            self.terrain
                .spec(if self.forecast { Grid::Far } else { Grid::Ring })
                .half(),
        );
        let [x, y] = p.map(|a| {
            let lo = (i64::from(a) - reach).max(-half) as i32;
            let hi = (i64::from(a) + reach).min(half - 1) as i32;
            lo.div_euclid(edge)..=hi.div_euclid(edge)
        });
        y.flat_map(move |iy| x.clone().map(move |ix| Cell { level, ix, iy }))
    }

    fn canopy(&mut self, level: u32, point: [i32; 2]) -> Result<(i64, i64)> {
        let mut light = ONE;
        let mut canopy = 0;
        for higher in (level + 1..EDGES.len() as u32).rev() {
            let reach = self.radii[higher as usize][1];
            if reach == 0 {
                continue;
            }
            for other in self.neighbours(higher, point, reach) {
                for c in self.kept(other)?.into_iter().flatten() {
                    if c.crown > 0 {
                        let cover = crown_cover(delta(point, c.horizontal()), c.crown);
                        light = mul(light, ONE - mul(c.shade, cover));
                        if c.canopy {
                            canopy = canopy.max(cover);
                        }
                    }
                }
            }
        }
        Ok((light, canopy))
    }

    /// Colour of virtual ground cover, sampled on the same lattice on either side of the grid seams.
    pub fn bake_cover(&mut self) -> Result<[Vec<u8>; 3]> {
        self.forecast = true;
        let mut samples = HashMap::new();
        let mut files = [Vec::new(), Vec::new(), Vec::new()];
        for (grid, bytes) in [Grid::Core, Grid::Ring, Grid::Far]
            .into_iter()
            .zip(&mut files)
        {
            let spec = self.terrain.spec(grid);
            for iy in 0..spec.posts {
                for ix in 0..spec.posts {
                    let [x, y] = [spec.coord(ix), spec.coord(iy)];
                    let base = [x, y].map(|v| v.div_euclid(8_000) * 8_000);
                    let mut sample = |dx, dy| {
                        let xy = [base[0] + dx, base[1] + dy];
                        if let Some(&known) = samples.get(&xy) {
                            return Ok::<_, anyhow::Error>(known);
                        }
                        let value = self.cover_at(xy)?;
                        samples.insert(xy, value);
                        Ok(value)
                    };
                    let [dx, dy] = [x, y].map(|v| i64::from(v.rem_euclid(8_000)));
                    let a = sample(0, 0)?;
                    if dx == 0 && dy == 0 {
                        bytes.extend(a);
                        continue;
                    }
                    let b = sample(8_000, 0)?;
                    let c = sample(0, 8_000)?;
                    let d = sample(8_000, 8_000)?;
                    bytes.extend(std::array::from_fn::<u8, 2, _>(|i| {
                        let top = i64::from(a[i]) * (8_000 - dx) + i64::from(b[i]) * dx;
                        let bottom = i64::from(c[i]) * (8_000 - dx) + i64::from(d[i]) * dx;
                        round(top * (8_000 - dy) + bottom * dy, 64_000_000) as u8
                    }));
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
                (fields.light_ppm, fields.canopy_ppm) = self.canopy(level as u32, point)?;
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
        for level in c.cell.level..EDGES.len() as u32 {
            let reach = c.stem + self.radii[level as usize][0] + STEM_GAP_MM;
            for cell in self.neighbours(level, p, reach) {
                if self.raw(cell)?.into_iter().flatten().any(|other| {
                    other.instance.blocks()
                        && other.rank > c.rank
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

fn edge_density(seed: u64, point: [i32; 2], half: i32) -> i64 {
    let remaining = i64::from(half - point[0].abs().max(point[1].abs()));
    if remaining >= 150_000 {
        return ONE;
    }
    let width = 100_000 + mul(50_000, noise(seed, 0, point, 32_000, 36));
    ramp(0, width, remaining)
}

#[cfg(test)]
mod tests {
    use super::*;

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
}
