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
const MAX_COVER_CELL_MM: i32 = 4_000;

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
    pub canopy_ppm: i64,
    pub regrowth_ppm: i64,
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

impl Variant {
    pub fn crown_mm(&self, mesh: &crate::kit::Mesh) -> i32 {
        if self.cover || self.litter {
            0
        } else {
            self.canopy_mm.unwrap_or(mesh.crown_mm)
        }
    }
}

impl crate::kit::Limit {
    fn factor(&self, value: i64) -> i64 {
        let (lo, hi) = (i64::from(self.min), i64::from(self.max));
        let side = |distance: i64, impact: Option<i32>| match impact {
            Some(_) if distance < 0 => 0,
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
    has_litter: bool,
}

pub(crate) struct Scatter<'a> {
    plants: Vec<Plant<'a>>,
    rocks: [Vec<(&'a Limits, i64, &'a Variant)>; 2],
    seed: u64,
    season: i64,
    has_litter: bool,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Pass {
    Combined,
    Living,
    Litter,
}

#[derive(Clone, Copy)]
pub(crate) struct Pick<'a> {
    pub variant: &'a Variant,
    pub health: i64,
    pub shade: i64,
    pub season: i64,
    pub rock: bool,
    pub cover: bool,
    pub canopy: bool,
}

impl<'a> Scatter<'a> {
    pub fn new(kit: &'a Kit, edge: i32, size_range: [i32; 2]) -> Self {
        let key = &kit.key;
        let plants: Vec<_> = kit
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
                    if share > 0
                        && variant.weight > 0
                        && (!variant.cover || edge <= MAX_COVER_CELL_MM)
                    {
                        variants[usize::from(variant.cover)].push(RatedVariant { variant, share });
                    }
                }
                (!variants.iter().all(Vec::is_empty)).then_some(Plant {
                    species,
                    variants,
                    has_litter: species.variants.iter().any(|variant| variant.litter),
                })
            })
            .collect();
        let mut rocks = [Vec::new(), Vec::new()];
        for rock in &kit.rocks {
            let variant = &rock.variants[0];
            let chance = mul(
                share(variant.size_mm, edge, size_range),
                i64::from(rock.chance_ppm).clamp(0, ONE),
            );
            if chance > 0 && (!variant.cover || edge <= MAX_COVER_CELL_MM) {
                rocks[usize::from(variant.cover)].push((&rock.limits, chance, variant));
            }
        }
        let has_litter = plants
            .iter()
            .any(|plant| plant.variants.iter().flatten().any(|r| r.variant.litter));
        Self {
            plants,
            rocks,
            seed: key.seed,
            season: i64::from(key.season_ppm),
            has_litter,
        }
    }

    pub fn empty(&self) -> bool {
        self.plants.is_empty() && self.rocks.iter().all(Vec::is_empty)
    }

    pub fn has_litter(&self) -> bool {
        self.has_litter
    }

    pub fn radii(&self, kit: &Kit) -> [i64; 2] {
        let variants = self
            .plants
            .iter()
            .flat_map(|p| p.variants.iter().flatten().map(|r| r.variant))
            .filter(|v| !v.litter)
            .chain(self.rocks.iter().flatten().map(|&(_, _, v)| v));
        variants.fold([0, 0], |[stem, crown], variant| {
            let mesh = &kit.meshes[variant.mesh];
            let scale = round(i64::from(variant.scale_ppm[1]), 100);
            let radius = |v| round(i64::from(v) * scale, 10_000);
            let blocking = if mesh.triangles.is_empty() {
                0
            } else {
                radius(mesh.stem_mm)
            };
            let shading = radius(variant.crown_mm(mesh));
            [stem.max(blocking), crown.max(shading)]
        })
    }

    pub fn pick(&self, cell: Cell, point: [i32; 2], fields: Fields) -> [Option<Pick<'a>>; 2] {
        self.pick_pass(cell, point, fields, Pass::Combined)
    }

    pub fn living(&self, cell: Cell, point: [i32; 2], fields: Fields) -> [Option<Pick<'a>>; 2] {
        self.pick_pass(cell, point, fields, Pass::Living)
    }

    pub fn standing_rock(&self, cell: Cell, fields: Fields) -> Option<Pick<'a>> {
        self.rock(cell, fields, false, draw(cell.bits(self.seed, 2), ONE))
    }

    pub fn litter(&self, cell: Cell, point: [i32; 2], fields: Fields) -> [Option<Pick<'a>>; 2] {
        self.pick_pass(cell, point, fields, Pass::Litter)
    }

    fn pick_pass(
        &self,
        cell: Cell,
        point: [i32; 2],
        fields: Fields,
        pass: Pass,
    ) -> [Option<Pick<'a>>; 2] {
        let litter = pass == Pass::Litter;
        let salt = if litter { 64 } else { 0 };
        let acceptance = draw(cell.bits(self.seed, 2 + salt), ONE);
        let cover_acceptance = draw(cell.bits(self.seed, 8 + salt), ONE);
        let rocks = if litter {
            [None; 2]
        } else {
            [
                self.rock(cell, fields, false, acceptance),
                self.rock(cell, fields, true, cover_acceptance),
            ]
        };
        let allowed = |v: &Variant| match pass {
            Pass::Combined => true,
            Pass::Living => !v.litter,
            Pass::Litter => v.litter,
        };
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
            if plant.variants.iter().zip(&rocks).all(|(variants, rock)| {
                rock.is_some() || !variants.iter().any(|r| allowed(r.variant))
            }) {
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
            let regrowth = mul(
                fields.regrowth_ppm,
                ramp(150_000, 600_000, fields.light_ppm),
            ) > draw(cell.bits(self.seed, 22), ONE)
                && species.shade_ppm.iter().any(|&shade| shade > 0);
            let young_stage = stage / 3 + draw(cell.bits(self.seed, 23), stage / 3);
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
                if rocks[slot].is_some() {
                    continue;
                }
                let growth_stage = |variant: &Variant| {
                    if regrowth && !cover && !variant.litter {
                        young_stage
                    } else {
                        stage
                    }
                };
                let effect = |rated: &RatedVariant| {
                    let stage = growth_stage(rated.variant);
                    let [first, last] = rated.variant.stages.map(|s| i64::from(s) * ONE);
                    mul(
                        ramp(first - ONE, first, stage),
                        ramp(last + 2 * ONE, last + ONE, stage),
                    )
                };
                let value = |rated: &RatedVariant| {
                    if !allowed(rated.variant) {
                        return 0;
                    }
                    let exposure = if litter && !cover {
                        ramp(0, ONE / 2, fields.canopy_ppm)
                    } else if rated.variant.litter {
                        fields.canopy_ppm
                    } else {
                        light
                    };
                    let potential = mul(health, effect(rated));
                    let vitality = mul(potential, exposure);
                    let chance = if cover && litter {
                        mul(ramp(0, 10_000, potential), ramp(0, 400_000, exposure))
                    } else if cover {
                        ramp(0, 10_000, vitality)
                    } else {
                        mul(i64::from(species.sparsity_ppm).clamp(0, ONE), vitality)
                    };
                    mul(rated.share, chance)
                };
                let mut best = 0;
                let weight = |rated: &RatedVariant, chance: i64| {
                    u128::from(rated.variant.weight) * chance as u128
                };
                let total: u128 = variants
                    .iter()
                    .map(|rated| {
                        let chance = value(rated);
                        best = best.max(chance);
                        weight(rated, chance)
                    })
                    .sum();
                if total == 0 {
                    continue;
                }
                if litter && !cover {
                    // A separate attempt still uses the log fraction of the authored variants.
                    let authored: u128 = variants
                        .iter()
                        .map(|r| weight(r, mul(r.share, effect(r))))
                        .sum();
                    best =
                        ((total * ONE as u128 + authored / 2) / authored).min(ONE as u128) as i64;
                }
                let mut ticket =
                    (u128::from(cell.bits(self.seed, 5 + slot as u32 + salt)) * total) >> 32;
                for rated in variants {
                    let weight = weight(rated, value(rated));
                    if ticket < weight {
                        list.push(
                            best,
                            i64::from(species.dominance_ppm).max(0),
                            Pick {
                                variant: rated.variant,
                                health,
                                season,
                                canopy: plant.has_litter,
                                shade: if cover || rated.variant.litter {
                                    0
                                } else {
                                    shade_at(&species.shade_ppm, growth_stage(rated.variant))
                                },
                                rock: false,
                                cover,
                            },
                        );
                        break;
                    }
                    ticket -= weight;
                }
            }
        }
        [
            rocks[0].or_else(|| primary.choose(acceptance, cell.bits(self.seed, 3 + salt))),
            rocks[1].or_else(|| covers.choose(cover_acceptance, cell.bits(self.seed, 4 + salt))),
        ]
    }

    fn rock(&self, cell: Cell, fields: Fields, cover: bool, acceptance: i64) -> Option<Pick<'a>> {
        let mut list = List::default();
        for &(limits, chance, variant) in &self.rocks[usize::from(cover)] {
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
                        cover,
                        canopy: false,
                    },
                );
            }
        }
        list.choose(acceptance, cell.bits(self.seed, if cover { 19 } else { 9 }))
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

#[cfg(test)]
mod tests {
    use super::*;
    use crate::kit::Limit;

    fn kit() -> Kit {
        serde_json::from_slice(include_bytes!("../tests/fixtures/kit_min/kit.json")).unwrap()
    }

    fn fields(kit: &Kit) -> Fields {
        Fields {
            height_mm: i64::from(kit.key.height_mm),
            temperature_mc: i64::from(kit.key.temperature_mc),
            rain_mm: i64::from(kit.key.rain_mm),
            soil_mm: i64::from(kit.key.soil_mm),
            rock_ppm: 0,
            slope_mdeg: 0,
            light_ppm: ONE,
            canopy_ppm: 0,
            regrowth_ppm: 0,
        }
    }

    #[test]
    fn litter_follows_canopy_even_in_full_shade() {
        let mut kit = kit();
        kit.species.retain(|species| species.variants[0].cover);
        kit.rocks.clear();
        let species = &mut kit.species[0];
        species.limits.light_ppm = Some(Limit {
            min: 500_000,
            max: 1_000_000,
            low_ppm: Some(0),
            high_ppm: Some(0),
        });
        species.variants[0].size_mm = 1_000;
        species.variants[0].litter = true;
        let scatter = Scatter::new(&kit, 1_000, [1_000, 16_000]);
        let cell = Cell {
            level: 0,
            ix: 0,
            iy: 0,
        };
        let mut site = fields(&kit);
        assert!(scatter.pick(cell, [0; 2], site)[1].is_none());
        site.light_ppm = 0;
        site.canopy_ppm = ONE;
        assert!(scatter.pick(cell, [0; 2], site)[1].is_some());
        let counts = [ONE, 100_000, 0].map(|canopy| {
            site.canopy_ppm = canopy;
            (0..64)
                .filter(|&ix| scatter.litter(Cell { ix, ..cell }, [0; 2], site)[1].is_some())
                .count()
        });
        assert!(counts[0] > counts[1] && counts[1] > counts[2]);
        site.canopy_ppm = ONE;
        kit.species[0].variants[0].litter = false;
        assert!(Scatter::new(&kit, 1_000, [1_000, 16_000]).pick(cell, [0; 2], site)[1].is_none());
    }

    #[test]
    fn clearing_edge_selects_both_younger_and_mature_stages() {
        let mut kit = kit();
        kit.species.retain(|species| !species.variants[0].cover);
        kit.rocks.clear();
        let species = &mut kit.species[0];
        species.shade_ppm = vec![0, 0, 0, 0, 100_000, 200_000, 400_000, 800_000];
        species.sparsity_ppm = ONE as i32;
        species.variants[0].stages = [6, 7];
        let mature = species.variants[0].mesh;
        let mut young = self::kit().species.remove(1).variants.remove(0);
        young.stages = [2, 5];
        young.mesh = 0;
        species.variants.push(young);
        let edge = species.variants[0].size_mm;
        species.variants[1].size_mm = edge;
        let scatter = Scatter::new(&kit, edge, [1_000, 16_000]);
        let mut site = fields(&kit);
        let mut cells = (0..64).map(|ix| Cell {
            level: 2,
            ix,
            iy: 0,
        });
        assert!(cells.clone().all(|cell| {
            scatter.pick(cell, [0; 2], site)[0].is_some_and(|p| p.variant.mesh == mature)
        }));
        site.regrowth_ppm = ONE / 2;
        let seen: Vec<_> = cells
            .clone()
            .filter_map(|cell| scatter.pick(cell, [0; 2], site)[0].map(|p| p.variant.mesh))
            .collect();
        assert!(seen.contains(&mature) && seen.contains(&0));
        site.light_ppm = 150_000;
        assert!(cells.all(|cell| scatter.pick(cell, [0; 2], site)[0].is_none_or(|p| p.variant.mesh != 0)));
    }

    #[test]
    fn null_removes_only_its_side_of_a_limit() {
        let mut limit = Limit {
            min: 0,
            max: 100,
            low_ppm: Some(1_000_000),
            high_ppm: None,
        };
        assert_eq!(limit.factor(125), ONE);
        assert_eq!(limit.factor(25), ONE / 2);
        assert_eq!(limit.factor(-1), 0);
        limit.high_ppm = Some(0);
        assert_eq!(limit.factor(125), 0);
        limit.low_ppm = None;
        limit.high_ppm = Some(1_000_000);
        assert_eq!(limit.factor(-25), ONE);
        assert_eq!(limit.factor(75), ONE / 2);
        assert_eq!(limit.factor(101), 0);
        limit.low_ppm = Some(0);
        assert_eq!(limit.factor(-25), 0);
    }

    #[test]
    fn cover_rocks_fit_only_the_cover_slot_of_small_cells() {
        let mut kit = kit();
        kit.species.retain(|species| !species.variants[0].cover);
        kit.species[0].variants[0].size_mm = 4_000;
        kit.species[0].sparsity_ppm = ONE as i32;
        kit.rocks[0].chance_ppm = ONE as i32;
        kit.rocks[0].variants[0].cover = true;
        let point = [0, 0];
        for (level, edge) in [(2, 4_000), (3, 8_000), (4, 16_000)] {
            kit.rocks[0].variants[0].size_mm = edge;
            let cell = Cell {
                level,
                ix: 0,
                iy: 0,
            };
            let [main, cover] =
                Scatter::new(&kit, edge, [1_000, 16_000]).pick(cell, point, fields(&kit));
            if level == 2 {
                assert!(main.is_some_and(|p| !p.cover && !p.rock));
                assert!(cover.is_some_and(|p| p.cover && p.rock));
            } else {
                assert!(main.is_none_or(|p| !p.rock));
                assert!(cover.is_none());
            }
        }
    }

    #[test]
    fn variant_weight_includes_its_own_chance() {
        let mut kit = kit();
        kit.species.retain(|species| !species.variants[0].cover);
        kit.rocks.clear();
        let mut other = self::kit().species.remove(1).variants.remove(0);
        other.size_mm = 7_000;
        other.mesh = 0;
        kit.species[0].sparsity_ppm = ONE as i32;
        kit.species[0].variants[0].size_mm = 7_500;
        kit.species[0].variants.push(other);
        let cell = (0..1000)
            .map(|ix| Cell {
                level: 2,
                ix,
                iy: 0,
            })
            .find(|&cell| {
                draw(cell.bits(kit.key.seed, 2), ONE) < ONE / 4
                    && (350_000..450_000).contains(&draw(cell.bits(kit.key.seed, 5), ONE))
            })
            .expect("a ticket between the weighted and unweighted boundaries");
        let [main, _] = Scatter::new(&kit, 4_000, [1_000, 16_000]).pick(cell, [0, 0], fields(&kit));
        assert_eq!(main.unwrap().variant.mesh, 0);
    }
}
