//! The `terrain` section, schema 1 (WP-F3 §3): one body's elevation map as raw `u16` samples, row-major with row 0 at
//! the north pole, with the two values that turn a sample into a height (`negative_offset`, `scale_h`) as
//! [`Interpreted`] values and the projection as a declared model. The section id is the body path's canonical text
//! form ([`path_id`]), so a bundle holds at most one terrain per body. Sampling and the height formula are
//! `uc_rules::terrain`'s.
use crate::world::{Field, Interpreted, Path, Provenance, path_id};
use anyhow::{Result, ensure};
use serde::{Deserialize, Serialize};

/// The largest raster side the schema admits, and the largest sample count (2²⁶, 128 MiB of samples).
pub const MAX_SIDE: u32 = 1 << 16;
pub const MAX_SAMPLES: usize = 1 << 26;

/// How a direction selects a sample (§3).
#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum Projection {
    /// N7's model (`docs/pu/planet-data.md`): in the body's Cry axes (Z north, seam at +X),
    /// `u = (atan2(y, x)/2π + 1) mod 1`, `v = 0.5 − atan2(z, hypot(x, y))/π`; the containing texel, column wrapped,
    /// row clamped to the last; no interpolation.
    N7ContainingTexel,
}

#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Terrain {
    /// The body frame's structured path in the world section.
    pub body: Path,
    pub width: u32,
    pub height: u32,
    /// Raw samples, row-major, row 0 at the north pole.
    pub samples: Vec<u16>,
    /// The fraction of full scale that is the reference sphere (ppm, 0 ≤ si ≤ 10⁶).
    pub negative_offset: Interpreted,
    /// The height of full scale (µm, > 0).
    pub scale_h: Interpreted,
    pub projection: Projection,
    /// Always Declared in schema 1: N7 inferred the projection.
    pub projection_provenance: Provenance,
    pub projection_note: u16,
    /// Provenance notes: the source members and records.
    pub notes: Vec<String>,
}
impl Terrain {
    /// The section's contract: its id is the body path's canonical form; the dimensions agree with the samples;
    /// both interpreted values pass their field checks; the projection's note exists.
    pub fn validate(&self, id: &str) -> Result<()> {
        ensure!(!self.body.is_empty(), "a terrain without a body path");
        ensure!(id == path_id(&self.body), "terrain id {id:?} is not its body path's canonical form {:?}", path_id(&self.body));
        ensure!(
            (1..=MAX_SIDE).contains(&self.width) && (1..=MAX_SIDE).contains(&self.height),
            "terrain dimensions {}×{} out of range",
            self.width,
            self.height
        );
        let n = self.width as usize * self.height as usize;
        ensure!(n <= MAX_SAMPLES, "terrain of {n} samples exceeds {MAX_SAMPLES}");
        ensure!(self.samples.len() == n, "{}×{} terrain holds {} samples", self.width, self.height, self.samples.len());
        let notes = self.notes.len();
        Field::TerrainOffset.check(&self.negative_offset, notes)?;
        Field::TerrainScale.check(&self.scale_h, notes)?;
        ensure!(self.projection_provenance == Provenance::Declared, "schema 1's projection is declared");
        ensure!(usize::from(self.projection_note) < notes, "projection note {} out of range", self.projection_note);
        Ok(())
    }
    pub fn summary(&self) -> String {
        let (lo, hi) = self.samples.iter().fold((u16::MAX, 0), |(lo, hi), &s| (lo.min(s), hi.max(s)));
        format!(
            "body={} size={}x{} samples={}..{} negative_offset_ppm={} scale_h_um={} projection={:?}",
            path_id(&self.body),
            self.width,
            self.height,
            lo,
            hi,
            self.negative_offset.si,
            self.scale_h.si,
            self.projection
        )
    }
}
