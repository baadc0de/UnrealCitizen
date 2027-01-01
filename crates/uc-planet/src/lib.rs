//! Deterministic ground of a seeded round body.
#![forbid(unsafe_code)]

pub mod cache;
pub mod climate;
pub mod cut;
pub mod erode;
mod r#gen;
mod hash;
mod ice;
pub mod lattice;
mod noise;
mod pieces;
mod planet;
pub mod progress;
pub mod sky;

pub use ice::Surface;
pub use lattice::{Node, PatchFrame, PostAddr, owner, step};
pub use pieces::Pieces;
pub use planet::paint;
pub use planet::{
    Body, CORPUS_SEED, Chunk, ClimateSample, GENERATOR_VERSION, Planet, Post, SurfaceFields,
    TILE_SIDE, Tile, WaterLevel, witness,
};
pub use progress::{BakeError, BakeProgress, Progress};

#[cfg(test)]
mod tests {
    //! Shared input for the independent fixed-point vectors.
    pub(crate) const P0: [i64; 3] = [123456789, -987654321, 555555555];
}
