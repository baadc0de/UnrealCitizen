//! The square as cells, and the ways from one grid to another.
use std::f64::consts::SQRT_2;

use super::{
    noise::{chance, limit},
    place::Place,
};

/// One value a cell, row by row.
pub(super) struct Grid {
    /// Cells a side.
    pub cells: usize,
    pub cell_m: f64,
    pub height: Vec<f64>,
    /// Where in its cell the ground is taken to lie, in cells from its middle, along x and along y. It only
    /// chooses the way that water takes: without it valleys follow the eight directions of the grid.
    pub jitter: [Vec<f64>; 2],
    /// See the functions of the same names in `place.rs`.
    pub rise: Vec<f64>,
    pub wear: Vec<f64>,
    pub layers: Vec<f64>,
    pub rest: Vec<f64>,
    /// Water leaves the square here.
    pub open: Vec<bool>,
    /// Cells where a river enters, and its catchment, m2.
    pub rivers_in: Vec<(usize, f64)>,
}

/// Neighbours of a cell: `(dx, dy)`, in the order in which equal ways are preferred.
const AROUND: [(isize, isize); 8] = [
    (1, 0),
    (1, 1),
    (0, 1),
    (-1, 1),
    (-1, 0),
    (-1, -1),
    (0, -1),
    (1, -1),
];

impl Grid {
    /// The cells beside `cell` that lie in the square, each with its `(dx, dy)`.
    pub(super) fn around(&self, cell: usize) -> impl Iterator<Item = (usize, isize, isize)> {
        let cells = self.cells;
        let (x, y) = (cell % cells, cell / cells);
        AROUND.into_iter().filter_map(move |(dx, dy)| {
            let (x, y) = (x.checked_add_signed(dx)?, y.checked_add_signed(dy)?);
            (x < cells && y < cells).then_some((y * cells + x, dx, dy))
        })
    }

    /// Distance between two neighbours, m.
    pub(super) fn apart(&self, a: usize, b: usize) -> f64 {
        let straight = [1, self.cells].contains(&a.abs_diff(b));
        self.cell_m * if straight { 1.0 } else { SQRT_2 }
    }

    /// Water leaves at the height that all of the ground is measured from.
    pub(super) fn open_to_zero(&mut self) {
        for (height, open) in self.height.iter_mut().zip(&self.open) {
            if *open {
                *height = 0.0;
            }
        }
    }

    /// The same square on cells half as wide.
    pub(super) fn finer(&self, place: &Place) -> Grid {
        let cell_m = self.cell_m / 2.0;
        place.grid(2 * self.cells, self.finer_heights(place, [0; 2], self.cells, cell_m))
    }

    pub(super) fn finer_heights(&self, place: &Place, start: [usize; 2], width: usize, cell_m: f64) -> Vec<f64> {
        let (cells, fine) = (self.cells, 2 * width);
        // The two cells beside a fine cell's middle, and the share of the second.
        let between = |k: usize| {
            let at = (k as f64 + 0.5) / 2.0 - 0.5;
            let low = k.saturating_sub(1) / 2;
            let share = limit(at - low as f64, 0.0, 1.0);
            (low, (low + 1).min(cells - 1), share)
        };
        let mut height = Vec::with_capacity(fine * fine);
        for y in 0..fine {
            let (y0, y1, v) = between(y + 2 * start[1]);
            for x in 0..fine {
                let (x0, x1, u) = between(x + 2 * start[0]);
                let row = |y: usize| {
                    self.height[y * cells + x0] * (1.0 - u) + self.height[y * cells + x1] * u
                };
                // A little chance: the children of a cell lie in one plane, and their rivers would run side by side.
                let bump = chance(place.seed ^ fine as u64, x as i64, y as i64) - 0.5;
                height.push(row(y0) * (1.0 - v) + row(y1) * v + 0.02 * cell_m * bump);
            }
        }
        height
    }

    /// Lets the ground creep alike in all rock: each round every inner cell moves by `amount` of its `bend`.
    pub(super) fn smooth(&mut self, rounds: usize, amount: f64) {
        for _ in 0..rounds {
            let before = self.height.clone();
            for cell in self.inner() {
                self.height[cell] += amount * self.bend(&before, cell);
            }
        }
    }

    /// Every cell that has eight neighbours.
    pub(super) fn inner(&self) -> impl Iterator<Item = usize> + use<> {
        let cells = self.cells;
        (1..cells - 1).flat_map(move |y| (1..cells - 1).map(move |x| y * cells + x))
    }

    /// Six times how far a cell's surroundings lie above it: straight neighbours count once, diagonal ones half.
    pub(super) fn bend(&self, height: &[f64], cell: usize) -> f64 {
        let n = self.cells;
        let straight = height[cell - 1] + height[cell + 1] + height[cell - n] + height[cell + n];
        let diagonal = height[cell - n - 1]
            + height[cell - n + 1]
            + height[cell + n - 1]
            + height[cell + n + 1];
        straight + 0.5 * diagonal - 6.0 * height[cell]
    }

    /// The means of two by two cells, row by row.
    pub(super) fn halved(&self) -> Vec<f64> {
        let (n, h) = (self.cells, &self.height);
        (0..n / 2)
            .flat_map(|y| (0..n / 2).map(move |x| 2 * y * n + 2 * x))
            .map(|c| 0.25 * (h[c] + h[c + 1] + h[c + n] + h[c + n + 1]))
            .collect()
    }
}
