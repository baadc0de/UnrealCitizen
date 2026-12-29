//! Climate limits and one scatter attempt in a cell, independent of terrain and tiling.

use crate::{
    integer::{NOISE_SIZES, ONE, draw, hash, lerp, mul, noise, ramp, round, smooth},
    kit::{Kit, Limits, Mode, Species, Variant},
};

#[derive(Clone, Copy, Debug, Eq, Hash, Ord, PartialEq, PartialOrd)]
pub(crate) struct Cell {
    pub level: u32,
    pub ix: i32,
    pub iy: i32,
}

impl Cell {
    pub fn bits(self, seed: u64, salt: u32) -> u32 {
        hash(seed, self.level, self.ix, self.iy, salt)
    }

    pub fn offset(self, seed: u64, edge_mm: i32) -> [i32; 2] {
        [0, 1].map(|salt| draw(self.bits(seed, salt), i64::from(edge_mm)) as i32)
    }
}

pub(crate) const STEM_GAP_MM: i64 = 150;

pub(crate) fn within(displacement_mm: [i64; 2], radius_mm: i64) -> bool {
    let [x, y] = displacement_mm;
    x * x + y * y < radius_mm * radius_mm
}

#[derive(Clone, Copy)]
pub(crate) struct Fields {
    pub height_mm: i64,
    pub temperature_mc: i64,
    pub rain_mm: i64,
    pub soil_mm: i64,
    pub rock_ppm: i64,
    pub slope_mdeg: i64,
    pub light_ppm: i64,
}

impl Limits {
    fn vitality(&self, f: Fields) -> i64 {
        [
            (&self.height_mm, f.height_mm),
            (&self.temperature_mc, f.temperature_mc),
            (&self.rain_mm, f.rain_mm),
            (&self.soil_mm, f.soil_mm),
            (&self.rock_ppm, f.rock_ppm),
            (&self.slope_mdeg, f.slope_mdeg),
        ]
        .into_iter()
        .fold(ONE, |v, (limit, value)| {
            if v == 0 {
                0
            } else {
                mul(v, limit.as_ref().map_or(ONE, |l| l.factor(value)))
            }
        })
    }
}

impl crate::kit::Limit {
    fn factor(&self, value: i64) -> i64 {
        let (lo, hi) = (i64::from(self.min), i64::from(self.max));
        if value < lo || value > hi {
            return 0;
        }
        if lo == hi {
            return ONE;
        }
        let side = |distance: i64, impact: Option<i32>| match impact {
            Some(impact) if impact > 0 && distance * 2 < hi - lo => {
                let curve = smooth(round(distance * 2 * ONE, hi - lo));
                (libm::pow(curve as f64 / ONE as f64, f64::from(impact) / ONE as f64) * ONE as f64
                    + 0.5) as i64
            }
            _ => ONE,
        };
        mul(
            side(value - lo, self.low_ppm),
            side(hi - value, self.high_ppm),
        )
    }
}

fn share(size: i32, edge: i32, [min, max]: [i32; 2]) -> i64 {
    if size <= min {
        return if edge == min { ONE } else { 0 };
    }
    if size >= max {
        return if edge == max { ONE } else { 0 };
    }
    let (size, edge) = (i64::from(size), i64::from(edge));
    if (edge..2 * edge).contains(&size) {
        ONE - round((size - edge) * ONE, edge)
    } else if (edge / 2..edge).contains(&size) {
        round((size - edge / 2) * ONE, edge / 2)
    } else {
        0
    }
}

struct RatedVariant<'a> {
    variant: &'a Variant,
    share: i64,
}

struct Plant<'a> {
    species: &'a Species,
    variants: [Vec<RatedVariant<'a>>; 2],
}

pub(crate) struct Scatter<'a> {
    plants: Vec<Plant<'a>>,
    rocks: Vec<(&'a Limits, i64, &'a Variant)>,
    seed: u64,
    season: i64,
}

#[derive(Clone, Copy)]
pub(crate) struct Pick<'a> {
    pub variant: &'a Variant,
    pub health: i64,
    pub shade: i64,
    pub season: i64,
    pub rock: bool,
    pub cover: bool,
}

impl<'a> Scatter<'a> {
    pub fn new(kit: &'a Kit, edge: i32, size_range: [i32; 2]) -> Self {
        let key = &kit.key;
        let plants = kit
            .species
            .iter()
            .filter_map(|species| {
                if species.no_soils & (1 << key.soil) != 0
                    || species.no_regions & (1 << key.region) != 0
                {
                    return None;
                }
                let mut variants = [Vec::new(), Vec::new()];
                for variant in &species.variants {
                    let share = share(variant.size_mm, edge, size_range);
                    if share > 0 && variant.weight > 0 && (!variant.cover || edge <= 4_000) {
                        variants[usize::from(variant.cover)].push(RatedVariant { variant, share });
                    }
                }
                (!variants.iter().all(Vec::is_empty)).then_some(Plant { species, variants })
            })
            .collect();
        let rocks = kit
            .rocks
            .iter()
            .filter_map(|rock| {
                let variant = &rock.variants[0];
                let chance = mul(
                    share(variant.size_mm, edge, size_range),
                    i64::from(rock.chance_ppm).clamp(0, ONE),
                );
                (chance > 0).then_some((&rock.limits, chance, variant))
            })
            .collect();
        Self {
            plants,
            rocks,
            seed: key.seed,
            season: i64::from(key.season_ppm),
        }
    }

    pub fn empty(&self) -> bool {
        self.plants.is_empty() && self.rocks.is_empty()
    }

    pub fn radii(&self, kit: &Kit) -> [i64; 2] {
        let variants = self
            .plants
            .iter()
            .flat_map(|p| p.variants.iter().flatten().map(|r| r.variant))
            .chain(self.rocks.iter().map(|&(_, _, v)| v));
        variants.fold([0, 0], |[stem, crown], variant| {
            let mesh = &kit.meshes[variant.mesh];
            let scale = round(i64::from(variant.scale_ppm[1]), 100);
            let radius = |v| round(i64::from(v) * scale, 10_000);
            let blocking = if mesh.triangles.is_empty() {
                0
            } else {
                radius(mesh.stem_mm)
            };
            let shading = if variant.cover {
                0
            } else {
                radius(mesh.crown_mm)
            };
            [stem.max(blocking), crown.max(shading)]
        })
    }

    pub fn pick(&self, cell: Cell, point: [i32; 2], fields: Fields) -> [Option<Pick<'a>>; 2] {
        let acceptance = draw(cell.bits(self.seed, 2), ONE);
        let rock = self.rock(cell, fields, acceptance);
        let mut growth_noise = [[None; 3]; 3];
        let mut primary = List::default();
        let mut covers = List::default();
        for plant in &self.plants {
            let species = plant.species;
            let light = species
                .limits
                .light_ppm
                .as_ref()
                .map_or(ONE, |l| l.factor(fields.light_ppm));
            if light == 0 || (rock.is_some() && plant.variants[1].is_empty()) {
                continue;
            }
            let mut health = species.limits.vitality(fields);
            for (size, (edge, noises)) in NOISE_SIZES.into_iter().zip(&mut growth_noise).enumerate()
            {
                for (band, cached) in noises.iter_mut().enumerate() {
                    let weight = i64::from(species.growth.weight_ppm[size][band]);
                    if health == 0 || weight == 0 {
                        continue;
                    }
                    let n = *cached.get_or_insert_with(|| {
                        noise(self.seed, size as u32, point, edge, 100 + band as u32)
                    });
                    let effect = match species.growth.mode[band] {
                        Mode::Dependency => lerp(ONE, n, weight),
                        Mode::Exclude => lerp(ONE, ONE - n, weight),
                        Mode::Midgrey => ONE + mul(2 * n - ONE, weight),
                    };
                    health = mul(health, effect).clamp(0, ONE);
                }
            }
            if health == 0 {
                continue;
            }
            let stages = species.shade_ppm.len().max(1) as i64;
            let stage = health * stages;
            let season_span = i64::from(species.season_ppm);
            let season = (self.season
                + mul(
                    draw(cell.bits(self.seed, 7), ONE + 1) - ONE / 2,
                    season_span,
                ))
            .clamp(0, ONE);
            for (slot, (variants, list)) in plant
                .variants
                .iter()
                .zip([&mut primary, &mut covers])
                .enumerate()
            {
                let cover = slot == 1;
                if !cover && rock.is_some() {
                    continue;
                }
                let value = |rated: &RatedVariant| {
                    let [first, last] = rated.variant.stages.map(|s| i64::from(s) * ONE);
                    let effect = mul(
                        ramp(first - ONE, first, stage),
                        ramp(last + 2 * ONE, last + ONE, stage),
                    );
                    let vitality = mul(mul(health, effect), light);
                    let chance = if cover {
                        ramp(0, 10_000, vitality)
                    } else {
                        mul(i64::from(species.sparsity_ppm).clamp(0, ONE), vitality)
                    };
                    mul(rated.share, chance)
                };
                let mut best = 0;
                let mut weights = 0;
                for rated in variants {
                    let chance = value(rated);
                    best = best.max(chance);
                    if chance > 0 {
                        weights += i64::from(rated.variant.weight);
                    }
                }
                if weights == 0 {
                    continue;
                }
                let mut ticket = draw(cell.bits(self.seed, 5 + slot as u32), weights);
                for rated in variants.iter().filter(|v| value(v) > 0) {
                    ticket -= i64::from(rated.variant.weight);
                    if ticket < 0 {
                        list.push(
                            best,
                            i64::from(species.dominance_ppm).max(0),
                            Pick {
                                variant: rated.variant,
                                health,
                                season,
                                shade: if cover {
                                    0
                                } else {
                                    shade_at(&species.shade_ppm, stage)
                                },
                                rock: false,
                                cover,
                            },
                        );
                        break;
                    }
                }
            }
        }
        [
            rock.or_else(|| primary.choose(acceptance, cell.bits(self.seed, 3))),
            covers.choose(draw(cell.bits(self.seed, 8), ONE), cell.bits(self.seed, 4)),
        ]
    }

    fn rock(&self, cell: Cell, fields: Fields, acceptance: i64) -> Option<Pick<'a>> {
        let mut list = List::default();
        for &(limits, chance, variant) in &self.rocks {
            let chance = mul(chance, limits.vitality(fields));
            if chance > 0 {
                list.push(
                    chance,
                    ONE,
                    Pick {
                        variant,
                        health: ONE,
                        shade: 0,
                        season: self.season,
                        rock: true,
                        cover: variant.cover,
                    },
                );
            }
        }
        list.choose(acceptance, cell.bits(self.seed, 9))
    }
}

fn shade_at(shades: &[i32], stage: i64) -> i64 {
    if shades.is_empty() {
        return 0;
    }
    let i = (stage / ONE) as usize;
    let cap = |index: usize| i64::from(shades[index.min(shades.len() - 1)]).clamp(0, ONE);
    lerp(cap(i), cap(i + 1), stage % ONE)
}

#[derive(Default)]
struct List<'a> {
    best: i64,
    total: i64,
    picks: Vec<(i64, Pick<'a>)>,
}

impl<'a> List<'a> {
    fn push(&mut self, chance: i64, dominance: i64, pick: Pick<'a>) {
        self.best = self.best.max(chance);
        let weight = chance * dominance;
        if weight > 0 {
            self.picks.push((weight, pick));
            self.total += weight;
        }
    }

    fn choose(self, acceptance: i64, bits: u32) -> Option<Pick<'a>> {
        if acceptance >= self.best {
            return None;
        }
        let mut ticket = draw(bits, self.total);
        self.picks.into_iter().find_map(|(weight, pick)| {
            ticket -= weight;
            (ticket < 0).then_some(pick)
        })
    }
}
