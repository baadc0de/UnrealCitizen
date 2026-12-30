//! One round of the solver: the ground rises, water finds its ways, rivers and ice cut, slopes slide, soil creeps.
use std::{cmp::Reverse, collections::BinaryHeap};

use super::{
    grid::Grid,
    landscape::Ice,
    noise::{chance, greatest, least, limit},
    place::Place,
};

/// How far chance bends the ways of the water: a slope counts as up to this share more or less than it is.
const WANDER: f64 = 0.3;
/// Exclusive-ored into the seed for the ways down a slope and for those over a flat.
const DOWN_SALT: u64 = 55;
const FLAT_SALT: u64 = 56;
/// A flood climbs about this slope over a flat: enough to give water a way, too little to see.
const FLOOD_SLOPE: f64 = 1e-5;
/// The whole snowfall comes this far above the snow line, m; ice melts away over this distance below it, m.
const FULL_SNOW_M: f64 = 300.0;
const MELT_M: f64 = 9_000.0;
/// Rivers of a larger catchment, m2, lay their sediment flatter, down to a share of the slope.
const FLAT_INFILL_M2: f64 = 3e7;
const LEAST_INFILL: f64 = 0.05;
/// Catchment from which the angle of rest falls, m2, and the share that is left of it at least.
const HOLLOW_M2: f64 = 1024.0;
const LEAST_REST: f64 = 0.3;
/// Greatest half widths of a river's floor and of a trough of ice, m.
const WIDEST_FLOOR_M: f64 = 700.0;
const WIDEST_TROUGH_M: f64 = 1_400.0;
/// Valley floors are made on cells smaller than this, m: no floor is wider than a few larger ones.
const FLOOR_CELL_M: f64 = 200.0;
/// Creep is stable up to this share of a cell a round.
const STABLE_CREEP: f64 = 0.2;

/// Where the water of each cell goes.
struct Flow {
    /// Every cell after the one that its water goes to.
    order: Vec<u32>,
    /// The neighbour that takes a cell's water; the cell itself at an open side.
    to: Vec<u32>,
    /// Catchment, m2.
    area: Vec<f64>,
    /// The part of it that carries ice, m2; empty where a landscape has none.
    ice: Vec<f64>,
}

pub(super) fn step(place: &Place, grid: &mut Grid) {
    let flow = Flow::new(place, grid);
    let before = (place.dials.settling > 0.0).then(|| grid.height.clone());
    cut(place, grid, &flow);
    if let Some(before) = before {
        settle(place, grid, &flow, &before);
    }
    widen(place, grid, &flow);
    creep(place, grid);
}

impl Flow {
    fn new(place: &Place, grid: &Grid) -> Self {
        let (order, filled) = flood(place, grid);
        let to = ways(place, grid, &filled);
        let mut flow = Self {
            order,
            to,
            area: vec![grid.cell_m * grid.cell_m; grid.height.len()],
            ice: Vec::new(),
        };
        flow.gather(place.dials.ice.as_ref(), grid);
        flow
    }

    /// Adds up the catchments, from the crests down.
    fn gather(&mut self, ice: Option<&Ice>, grid: &Grid) {
        let cell_m2 = grid.cell_m * grid.cell_m;
        for &(cell, area_m2) in &grid.rivers_in {
            self.area[cell] = cell_m2 + area_m2;
        }
        for (cell, to) in down(&self.order, &self.to) {
            self.area[to] += self.area[cell];
        }
        let Some(ice) = ice else { return };
        let snow =
            |height: &f64| cell_m2 * limit((height - ice.snow_line_m) / FULL_SNOW_M, 0.0, 1.0);
        self.ice = grid.height.iter().map(snow).collect();
        for (cell, to) in down(&self.order, &self.to) {
            let left = if grid.height[cell] > ice.snow_line_m {
                1.0
            } else {
                libm::exp(-grid.apart(cell, to) / MELT_M)
            };
            self.ice[to] += self.ice[cell] * left;
        }
    }
}

/// Every cell and the one that takes its water, from the crests down.
fn down<'a>(order: &'a [u32], to: &'a [u32]) -> impl Iterator<Item = (usize, usize)> + 'a {
    let pair = |&cell: &u32| (cell as usize, to[cell as usize] as usize);
    order.iter().rev().map(pair).filter(|(cell, to)| cell != to)
}

/// Raises the water from the open sides until it stands in every hollow and spills. Gives the cells in the order in
/// which it reached them, and its height: from every cell a way leads down to an open side.
fn flood(place: &Place, grid: &Grid) -> (Vec<u32>, Vec<f64>) {
    let count = grid.height.len();
    // The bits of positive numbers sort like the numbers; no ground lies 30 km under the open sides.
    let key = |height: f64| (height + 30_000.0).to_bits();
    let mut order = Vec::with_capacity(count);
    let mut filled = vec![f64::NAN; count];
    let mut shore = BinaryHeap::new();
    for cell in (0..count).filter(|&cell| grid.open[cell]) {
        filled[cell] = grid.height[cell];
        shore.push(Reverse((key(filled[cell]), cell as u32)));
    }
    while let Some(Reverse((_, cell))) = shore.pop() {
        order.push(cell);
        let cell = cell as usize;
        for (next, _, _) in grid.around(cell) {
            if !filled[next].is_nan() {
                continue;
            }
            // Over a flat it climbs by a length that chance gives each pair of cells: rivers wander there.
            let chance = chance(place.seed ^ FLAT_SALT, cell as i64, next as i64);
            let rise = FLOOD_SLOPE * grid.apart(cell, next) * (0.3 + 1.4 * chance);
            filled[next] = greatest(grid.height[next], filled[cell] + rise);
            shore.push(Reverse((key(filled[next]), next as u32)));
        }
    }
    (order, filled)
}

/// The steepest way down the filled ground from each cell.
fn ways(place: &Place, grid: &Grid, filled: &[f64]) -> Vec<u32> {
    let seed = place.seed ^ DOWN_SALT ^ ((grid.cells as u64) << 20);
    let [jitter_x, jitter_y] = &grid.jitter;
    let way = |cell: usize| {
        let mut to = cell;
        if grid.open[cell] {
            return to as u32;
        }
        let mut steepest = 0.0;
        for (next, dx, dy) in grid.around(cell) {
            let fall = filled[cell] - filled[next];
            if fall <= 0.0 {
                continue;
            }
            let x = dx as f64 + jitter_x[next] - jitter_x[cell];
            let y = dy as f64 + jitter_y[next] - jitter_y[cell];
            let far = grid.cell_m * libm::sqrt(x * x + y * y);
            let chance = chance(seed, cell as i64, next as i64);
            let slope = fall / far * (1.0 - WANDER + 2.0 * WANDER * chance);
            if slope > steepest {
                (steepest, to) = (slope, next);
            }
        }
        to as u32
    };
    (0..grid.height.len()).map(way).collect()
}

/// Raises the ground and lets rivers and ice cut, from the open sides up. Each cell is solved against the new height
/// of the one below it, so that no step is too long to be stable.
fn cut(place: &Place, grid: &mut Grid, flow: &Flow) {
    let dials = &place.dials;
    let strength = dials.cutting_m.unwrap_or(dials.uplift_m) / dials.river_slope;
    for &cell in &flow.order {
        let cell = cell as usize;
        let to = flow.to[cell] as usize;
        if to == cell {
            continue;
        }
        // The jitter chose the way; the length is the grid's, or every slope at rest would show the jitter.
        let far = grid.apart(cell, to);
        let (below, area) = (grid.height[to], flow.area[cell]);
        let (wear, rest) = place.rock(grid.layers[cell], grid.height[cell]);
        let risen = grid.height[cell] + dials.uplift_m * grid.rise[cell];
        let stream = match &dials.ice {
            Some(ice) => area + ice.wear * flow.ice[cell],
            None => area,
        };
        let channel = limit(stream / dials.channel_m2 - 0.5, 0.0, 1.0);
        let power = libm::pow(stream, dials.river_power);
        let cutting = channel * strength * wear * grid.wear[cell] * power / far;
        let height = (risen + cutting * below) / (1.0 + cutting);

        // Sediment fills a hollow up to a slope that its water can still leave by.
        let flatter = greatest(1.0 / (1.0 + area / FLAT_INFILL_M2), LEAST_INFILL);
        let height = greatest(height, below + dials.infill_slope * far * flatter);
        // Steeper than its angle of rest no rock stands.
        let hollow = libm::pow(greatest(area / HOLLOW_M2, 1.0), -dials.hollow_ease);
        let rest = rest * far * grid.rest[cell] * greatest(hollow, LEAST_REST);
        grid.height[cell] = least(height, below + rest);
    }
}

/// Lays down what the rivers carry where they lose their power: fans and valley fills.
fn settle(place: &Place, grid: &mut Grid, flow: &Flow, before: &[f64]) {
    let dials = &place.dials;
    let cell_m2 = grid.cell_m * grid.cell_m;
    let mut lowest_above = vec![f64::INFINITY; before.len()];
    for (cell, to) in down(&flow.order, &flow.to) {
        lowest_above[to] = least(lowest_above[to], grid.height[cell]);
    }
    // Metres of ground on one cell that arrive from above.
    let mut load = vec![0.0; before.len()];
    for (cell, to) in down(&flow.order, &flow.to) {
        let risen = before[cell] + dials.uplift_m * greatest(grid.rise[cell], 0.0);
        let worn = greatest(risen - grid.height[cell], 0.0);
        let settles = least(
            dials.settling * load[cell] / (flow.area[cell] / cell_m2),
            load[cell],
        );
        // Not above the cells that drain into this one, and nothing on a crest.
        let room = if lowest_above[cell] < f64::INFINITY {
            greatest(0.5 * (lowest_above[cell] - grid.height[cell]), 0.0)
        } else {
            0.0
        };
        let settles = least(settles, room);
        grid.height[cell] += settles;
        load[to] += load[cell] + worn - settles;
    }
}

/// Lowers the ground beside large rivers and under ice halfway to a valley floor, which grows steeper outwards.
fn widen(place: &Place, grid: &mut Grid, flow: &Flow) {
    let dials = &place.dials;
    let cell_m = grid.cell_m;
    if (dials.floor_width == 0.0 && dials.ice.is_none()) || cell_m >= FLOOR_CELL_M {
        return;
    }
    let cells = grid.cells;
    let mut ceiling = vec![f64::INFINITY; grid.height.len()];
    for cell in 0..grid.height.len() {
        let floor = dials.floor_width * libm::sqrt(flow.area[cell]);
        let floor = least(floor, WIDEST_FLOOR_M);
        let trough = dials.ice.as_ref().map_or(0.0, |ice| {
            least(ice.width * libm::pow(flow.ice[cell], 0.4), WIDEST_TROUGH_M)
        });
        let half = greatest(floor, trough);
        if half < 1.2 * cell_m {
            continue;
        }
        let ice = dials.ice.as_ref().filter(|_| trough > floor);
        let reach = libm::ceil(half / cell_m) as usize;
        let (x, y, bed) = (cell % cells, cell / cells, grid.height[cell]);
        for v in y.saturating_sub(reach)..=(y + reach).min(cells - 1) {
            for u in x.saturating_sub(reach)..=(x + reach).min(cells - 1) {
                let (dx, dy) = (u.abs_diff(x), v.abs_diff(y));
                let far = cell_m * libm::sqrt((dx * dx + dy * dy) as f64);
                if far > half {
                    continue;
                }
                let t = far / half;
                let side = match ice {
                    Some(ice) => bed + 0.03 * far + ice.depth * half * t * t * t,
                    None => bed + 0.02 * far + 0.5 * half * t * t * t * t,
                };
                let over = &mut ceiling[v * cells + u];
                *over = least(*over, side);
            }
        }
    }
    for (cell, ceiling) in ceiling.into_iter().enumerate() {
        let height = &mut grid.height[cell];
        if ceiling < *height && !grid.open[cell] {
            *height -= 0.5 * (*height - ceiling);
        }
    }
}

/// Soil creeps from crests into hollows; strong rock creeps little, so that cliffs stay.
fn creep(place: &Place, grid: &mut Grid) {
    let share = place.dials.creep_m2 / (grid.cell_m * grid.cell_m);
    let rounds = limit(libm::ceil(share / STABLE_CREEP), 1.0, 10.0);
    let share = least(share / rounds, STABLE_CREEP);
    for _ in 0..rounds as usize {
        let before = grid.height.clone();
        for cell in grid.inner() {
            if grid.open[cell] {
                continue;
            }
            let (wear, _) = place.rock(grid.layers[cell], before[cell]);
            grid.height[cell] += share / 1.5 * grid.bend(&before, cell) * wear;
        }
    }
}
