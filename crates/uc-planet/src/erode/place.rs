//! One square before any water runs: its rock, its rise, its open sides, its rivers and volcanoes, all from the seed.
use std::f64::consts::{PI, TAU};

use super::{
    grid::Grid,
    landscape::{Dials, Landscape},
    noise::{chance, greatest, limit, noise, octaves, seed_of},
    volcano,
};

/// What is exclusive-ored into the seed, one for each field of noise.
mod salt {
    pub const FIRST_SURFACE: u64 = 1;
    pub const RISE: u64 = 11;
    pub const BLOCK_BEND: u64 = 12;
    pub const WEAR: u64 = 13;
    pub const WEAR_FINE: u64 = 14;
    pub const FOLD_BEND: u64 = 15;
    pub const FOLD_HEIGHT: u64 = 16;
    pub const LAYER_BUMPS: u64 = 17;
    pub const BLOCK_ENDS: u64 = 18;
    pub const REST: u64 = 19;
    pub const LAYERS: u64 = 21;
    pub const LAYERS_FINE: u64 = 22;
}

pub(super) struct Place {
    pub seed: u64,
    pub dials: Dials,
    side_m: f64,
    /// Sine and cosine of the direction across the layers, folds and blocks.
    strike: (f64, f64),
    /// Low, right, high and left side: water leaves here, at height 0.
    open: [bool; 4],
    outlet: Option<(usize, f64)>,
    rivers_in: Vec<RiverIn>,
    pub cones: Vec<Cone>,
    pub cinder_cones: Vec<Cone>,
}

struct RiverIn {
    side: usize,
    /// Share of the side's length.
    along: f64,
    area_m2: f64,
}

pub(super) struct Cone {
    pub seed: u64,
    pub x: f64,
    pub y: f64,
    pub height_m: f64,
    /// Of a cinder cone, its foot; of a large one, where its height has fallen to about half.
    pub radius_m: f64,
}

impl Place {
    pub(super) fn new(landscape: Landscape, number: u64, side_m: f64) -> Self {
        let seed = seed_of(landscape.name(), number);
        let dials = Dials::new(landscape, number, seed);
        let draw = |k: usize| chance(seed, k as i64, 0);

        let first = (draw(20) * 4.0) as usize;
        // Two open sides lie opposite each other, three or four beside each other.
        let stride = if dials.open_sides == 2 { 2 } else { 1 };
        let mut open = [false; 4];
        for q in 0..dials.open_sides {
            open[(first + stride * q) % 4] = true;
        }
        let closed: Vec<usize> = (0..4).filter(|&side| !open[side]).collect();
        let rivers_in = (0..dials.rivers_in)
            .map(|q| RiverIn {
                side: closed[q % closed.len()],
                along: 0.25 + 0.5 * draw(30 + q),
                area_m2: dials.river_in_m2 * (0.5 + draw(40 + q)),
            })
            .collect();

        let volcanoes = &dials.volcanoes;
        let cone_seed = |k: usize| seed ^ (1000 + k as u64);
        let cones = (0..volcanoes.large)
            .map(|q| Cone {
                seed: cone_seed(q),
                x: side_m * (0.3 + 0.4 * draw(50 + q)),
                y: side_m * (0.3 + 0.4 * draw(60 + q)),
                height_m: (1500.0 + 1300.0 * draw(70 + q)) * volcanoes.height,
                radius_m: (3800.0 + 1800.0 * draw(80 + q)) * volcanoes.width,
            })
            .collect();
        let cinder_cones = (0..volcanoes.cinder)
            .map(|q| {
                let size = draw(130 + q);
                let height_m = 60.0 + 200.0 * (size * size);
                Cone {
                    seed: cone_seed(volcanoes.large + q),
                    x: side_m * (0.12 + 0.76 * draw(90 + q)),
                    y: side_m * (0.12 + 0.76 * draw(110 + q)),
                    height_m,
                    radius_m: height_m / volcano::CINDER_SLOPE,
                }
            })
            .collect();
        let strike = draw(21) * PI;
        Self {
            seed,
            dials,
            side_m,
            strike: (libm::sin(strike), libm::cos(strike)),
            open,
            outlet: None,
            rivers_in,
            cones,
            cinder_cones,
        }
    }

    /// The inland watershed drains through a single valley mouth.
    pub(super) fn open_inland_outlet(&mut self) {
        let side = self.open.iter().position(|&open| open).unwrap();
        let fraction = 0.09 + 0.09 * chance(self.seed, 47, 0);
        let along = if chance(self.seed, 48, 0) < 0.5 { fraction } else { 1.0 - fraction };
        self.outlet = Some((side, along));
        self.rivers_in.clear();
    }

    /// Low bumps, from which the first rivers find their ways.
    pub(super) fn first_surface(&self, cells: usize) -> Vec<f64> {
        let at = |k: usize| (k as f64 + 0.5) * self.side_m / cells as f64 / 9000.0;
        let bumps = |x, y| octaves(self.seed ^ salt::FIRST_SURFACE, x, y, 5) + 1.0;
        (0..cells * cells)
            .map(|c| {
                let bumps = bumps(at(c % cells), at(c / cells));
                self.dials.first_m + self.dials.first_bumps_m * bumps
            })
            .collect()
    }

    /// The square on a grid: `height` as given, everything else from the seed.
    pub(super) fn grid(&self, cells: usize, height: Vec<f64>) -> Grid {
        self.grid_at(cells, self.side_m / cells as f64, [0.0; 2], height)
    }

    pub(super) fn grid_at(&self, cells: usize, cell_m: f64, origin: [f64; 2], height: Vec<f64>) -> Grid {
        let field = |value: &dyn Fn(f64, f64) -> f64| -> Vec<f64> {
            (0..cells * cells)
                .map(|c| {
                    let (x, y) = (c % cells, c / cells);
                    value(origin[0] + (x as f64 + 0.5) * cell_m, origin[1] + (y as f64 + 0.5) * cell_m)
                })
                .collect()
        };
        let jitter = |shift: u32| -> Vec<f64> {
            let seed = self.seed ^ ((cells as u64) << shift);
            (0..cells * cells)
                .map(|c| 0.7 * (chance(seed, (c % cells) as i64, (c / cells) as i64) - 0.5))
                .collect()
        };
        let last = cells - 1;
        let side = |c: usize| match (c % cells, c / cells) {
            (_, 0) => Some(0),
            (x, _) if x == last => Some(1),
            (_, y) if y == last => Some(2),
            (0, _) => Some(3),
            _ => None,
        };
        let river = |river: &RiverIn| {
            let along = ((river.along * cells as f64) as usize).clamp(1, cells - 2);
            let cell = match river.side {
                0 => along,
                1 => along * cells + last,
                2 => last * cells + along,
                _ => along * cells,
            };
            (cell, river.area_m2)
        };
        let open = |c: usize| {
            let Some(edge) = side(c) else { return false };
            if let Some((outlet, along)) = self.outlet {
                let at = if edge % 2 == 0 { c % cells } else { c / cells };
                let mouth = (along * cells as f64) as usize;
                return edge == outlet && at.abs_diff(mouth) <= (cells / 18).max(1);
            }
            self.open[edge]
        };
        Grid {
            cells,
            cell_m,
            height,
            jitter: [jitter(8), jitter(9)],
            rise: field(&|x, y| self.rise(x, y)),
            wear: field(&|x, y| self.wear(x, y)),
            layers: field(&|x, y| self.layers(x, y)),
            rest: field(&|x, y| self.rest(x, y)),
            open: (0..cells * cells).map(open).collect(),
            rivers_in: self.rivers_in.iter().map(river).collect(),
        }
    }

    /// Rise of the ground as a share of the fastest; negative where a block sinks.
    fn rise(&self, x: f64, y: f64) -> f64 {
        let dials = &self.dials;
        let field = |salt, length: f64| octaves(self.seed ^ salt, x / length, y / length, 3);
        let w = limit(0.5 + 1.1 * field(salt::RISE, dials.range_m), 0.0, 1.0);
        let low = dials.least_uplift;
        let rise = low + (1.0 - low) * w * w * (3.0 - 2.0 * w);
        let Some(blocks) = &dials.blocks else {
            return rise;
        };
        let (sin, cos) = self.strike;
        let bend = 0.5 * blocks.period_m * field(salt::BLOCK_BEND, 0.8 * blocks.period_m);
        let across = (x * cos + y * sin + bend) / blocks.period_m;
        let across = across - libm::floor(across);
        // The power makes one side of a range steeper than the other.
        let wave = libm::cos(libm::pow(across, 1.5) * TAU);
        let block = wave - blocks.sinking + 0.35 * field(salt::BLOCK_ENDS, 5000.0);
        if block > 0.0 {
            block * rise * 1.6
        } else {
            greatest(0.6 * block, -0.3)
        }
    }

    /// Factor on the wear of the rock.
    fn wear(&self, x: f64, y: f64) -> f64 {
        let field = |salt, length: f64, n| octaves(self.seed ^ salt, x / length, y / length, n);
        let coarse = field(salt::WEAR, 2500.0, 5);
        let fine = field(salt::WEAR_FINE, 400.0, 4);
        libm::exp(self.dials.wear_spread * (0.7 * coarse + 0.6 * fine))
    }

    /// Factor on the angle of rest.
    fn rest(&self, x: f64, y: f64) -> f64 {
        let field = octaves(self.seed ^ salt::REST, x / 1800.0, y / 1800.0, 4);
        libm::exp(self.dials.rest_spread * (field * 1.3 - 0.1))
    }

    /// How far the layers lie below their place at the square's corner, m.
    fn layers(&self, x: f64, y: f64) -> f64 {
        let dials = &self.dials;
        let (sin, cos) = self.strike;
        let (across, along) = (x * cos + y * sin, -x * sin + y * cos);
        let length = dials.fold_length_m;
        let bend_at = 2.0 * length;
        let bend = octaves(self.seed ^ salt::FOLD_BEND, x / bend_at, y / bend_at, 3);
        let bend = 0.25 * length * bend;
        // Folds end along the strike: they are higher here and lower there.
        let height = octaves(
            self.seed ^ salt::FOLD_HEIGHT,
            along / (4.0 * length),
            0.3,
            2,
        );
        let height = dials.fold_m * (0.6 + 0.6 * height);
        let bumps = octaves(self.seed ^ salt::LAYER_BUMPS, x / 2500.0, y / 2500.0, 4);
        dials.dip * across
            + height * libm::sin((across + bend) / length * TAU)
            + 0.4 * dials.layers_m * bumps
    }

    /// The rock at a height where the layers lie `layers` lower: factor on its wear, steepest slope that it stands at.
    pub(super) fn rock(&self, layers: f64, height: f64) -> (f64, f64) {
        let dials = &self.dials;
        let layer = (height + layers) / dials.layers_m;
        let thick = noise(self.seed ^ salt::LAYERS, layer, 0.5);
        let thin = noise(self.seed ^ salt::LAYERS_FINE, layer * 3.1, 0.5);
        let hard = 0.5 + 0.5 * (0.75 * thick + 0.25 * thin) * 1.6;
        // From weak to strong within a few metres.
        let strong = (hard - (1.0 - dials.strong_share)) / 0.06 + 0.5;
        let strong = limit(strong, 0.0, 1.0);
        (
            1.0 + (dials.strong_wear - 1.0) * strong,
            dials.weak_rest + (dials.strong_rest - dials.weak_rest) * strong,
        )
    }
}
