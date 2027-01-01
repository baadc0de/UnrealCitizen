//! The ground of one terrain piece, from nothing but a landscape and a seed.
//!
//! A square of land is worn on five grids, from cells of 256 m down to 16 m, each starting from the ground of the one
//! before. In every step the ground rises; water is routed down it; rivers and ice cut, little in strong layers of rock
//! and much in weak ones; slopes slide to the angle at which their rock rests; sediment fills hollows; soil creeps.
//!
//! **The same bits on every machine.** The way that water takes can depend on the last bit of a height, and another way
//! makes another valley. So: binary64 only, operations in the order written, `libm` for everything beyond `+ - * /`, no
//! `mul_add`, one thread a square, no clock, nothing from the order of a hash table.
mod grid;
mod landscape;
mod noise;
mod place;
mod step;
mod volcano;

pub use landscape::Landscape;
use place::Place;

/// Width of the ground of a piece, posts of 32 m.
pub(crate) const POSTS: usize = 1104;
/// Cells a side of the first grid, for a piece.
const FIRST_CELLS: usize = 160;
const FIRST_CELL_M: f64 = 256.0;

/// The ground that a piece is cut from: `POSTS` x `POSTS` heights in m, row by row. The outer 2.8 km of the square are
/// left out: the sides by which water leaves are held at height 0.
pub(crate) fn ground(landscape: Landscape, seed: u64) -> Vec<f64> {
    let side = 8 * FIRST_CELLS;
    let margin = (side - POSTS) / 2;
    let square = square(landscape, seed, FIRST_CELLS);
    square[margin * side..][..POSTS * side]
        .chunks(side)
        .flat_map(|row| &row[margin..][..POSTS])
        .copied()
        .collect()
}

/// A square `first_cells` cells of 256 m wide: heights in m at eight times as many posts of 32 m a side, row by row.
pub(crate) fn square(landscape: Landscape, seed: u64, first_cells: usize) -> Vec<f64> {
    let grid = wear(landscape, seed, first_cells, false, || Ok::<_, std::convert::Infallible>(())).unwrap();
    grid.halved()
}

/// Row-major heights at the centres of the cells of each square.
pub struct LocalSquare {
    pub height: Vec<f64>,
    pub detail: Vec<f64>,
    pub detail_side: usize,
    /// Refinement centre in 16 m cells, measured from the centre of the full square.
    pub detail_centre: [i32; 2],
}

/// A square of `first_cells * 256` metres at 16 m and a local refinement at 8 m. `centre` chooses
/// the refinement centre in 16 m cells after seeing the larger ground. The outer sides
/// are drainage boundaries. Use at least three first cells and crop inside the boundaries for a terrain patch.
pub fn local_square<E>(
    landscape: Landscape,
    seed: u64,
    first_cells: usize,
    centre: impl FnOnce(&[f64]) -> [i32; 2],
    mut check: impl FnMut() -> Result<(), E>,
) -> Result<LocalSquare, E> {
    let grid = wear(landscape, seed, first_cells, landscape == Landscape::Fluvial, &mut check)?;
    let width = (grid.cells / 2).min(160);
    let mid = (grid.cells - width) as i32 / 2;
    let start = centre(&grid.height).map(|p| (p + mid).clamp(0, 2 * mid) as usize);
    let cell_m = grid.cell_m / 2.0;
    let mut place = Place::new(landscape, seed, first_cells as f64 * FIRST_CELL_M);
    let mut detail = place.grid_at(2 * width, cell_m, start.map(|p| p as f64 * grid.cell_m),
        grid.finer_heights(&place, start, width, cell_m));
    // Keep the larger valleys in place. The final passes cut tributaries into their slopes.
    let n = detail.cells;
    for (i, open) in detail.open.iter_mut().enumerate() {
        *open = i / n == 0 || i / n == n - 1 || i % n == 0 || i % n == n - 1;
    }
    detail.rivers_in.clear();
    place.dials.uplift_m *= 0.25;
    for _ in 0..2 {
        check()?;
        step::step(&place, &mut detail);
    }
    detail.smooth(4, 0.2 / 1.5);
    Ok(LocalSquare {
        height: grid.height, detail: detail.height, detail_side: n,
        detail_centre: start.map(|p| p as i32 - mid),
    })
}

fn wear<E>(
    landscape: Landscape,
    seed: u64,
    first_cells: usize,
    inland: bool,
    mut check: impl FnMut() -> Result<(), E>,
) -> Result<grid::Grid, E> {
    let mut place = Place::new(landscape, seed, first_cells as f64 * FIRST_CELL_M);
    if inland {
        place.open_inland_outlet();
    }
    let mut grid = place.grid(first_cells, place.first_surface(first_cells));
    volcano::raise_cones(&place, &mut grid);
    for (level, steps) in place.dials.steps.into_iter().enumerate() {
        check()?;
        if level > 0 {
            grid = grid.finer(&place);
        }
        grid.open_to_zero();
        // On cells of 32 m: coarser ones do not hold a cone of a few hundred metres.
        if level == 3 {
            volcano::raise_cinder_cones(&place, &mut grid);
        }
        for _ in 0..steps {
            check()?;
            step::step(&place, &mut grid);
        }
    }
    // Takes the crinkles of one cell off the slopes, which the choice of the water's ways leaves there.
    grid.smooth(16, 0.2 / 1.5);
    Ok(grid)
}

#[cfg(test)]
mod tests {
    //! Squares of 2 to 3 km through all five grids: other bits in the solver show here first.
    use super::*;

    #[test]
    fn small_squares_are_pinned() {
        let digest = |(landscape, seed, first_cells)| {
            let mut hasher = blake3::Hasher::new();
            for height in square(landscape, seed, first_cells) {
                hasher.update(&height.to_bits().to_le_bytes());
            }
            hasher.finalize().to_hex()[..16].to_owned()
        };
        // Seeds whose small squares hold strong and weak rock and what else their landscape has: ice; folds; blocks
        // that rise beside ones that sink, and sediment; rivers from outside; a caldera; a shield with cinder cones.
        let squares = [
            (Landscape::Glacial, 10, 12),
            (Landscape::Old, 0, 8),
            (Landscape::Arid, 319, 8),
            (Landscape::Canyon, 6, 8),
            (Landscape::Volcanic, 1, 8),
            (Landscape::Volcanic, 2, 8),
        ];
        let pinned = [
            "4c17ca52d6e8c0db",
            "f66042b52e965c09",
            "41c726e8a1c2d06a",
            "93626db1ee2f0316",
            "a619ae0980a1b496",
            "8121f170aa81a28c",
        ];
        assert_eq!(squares.map(digest), pinned);
    }
}
