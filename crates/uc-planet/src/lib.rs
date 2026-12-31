//! Deterministic ground of a seeded round body.
#![forbid(unsafe_code)]

pub mod climate;
pub mod cut;
mod erode;
mod r#gen;
mod hash;
pub mod lattice;
mod noise;
mod pieces;
mod planet;
pub mod sky;

pub use lattice::{Node, PatchFrame, PostAddr, owner, step};
pub use pieces::Pieces;
pub use planet::paint;
pub use planet::{
    Body, Chunk, ClimateSample, CORPUS_SEED, GENERATOR_VERSION, Planet, Post, SurfaceFields, TILE_SIDE, Tile,
    witness,
};

#[cfg(test)]
mod tests {
    //! Shared input for the independent fixed-point vectors.
    pub(crate) const P0: [i64; 3] = [123456789, -987654321, 555555555];
}
