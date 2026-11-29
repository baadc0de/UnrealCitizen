//! UC contact pack v1. Geometry is baked into a single local X-forward, Y-right, Z-up frame.
#![forbid(unsafe_code)]
use anyhow::{Context, Result, ensure};
use bincode::Options;
use serde::{Deserialize, Serialize};

pub type Point = [i32; 3];
pub type Triangle = [Point; 3];
pub type Digest = blake3::Hash;
const MAGIC: &[u8; 8] = b"UCPACK\0\x01";

#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum Layer {
    Hull,
    Deck,
    Grid,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Object {
    pub id: String,
    pub layer: Layer,
    pub triangles: Vec<Triangle>,
    pub aperture: Option<u32>,
    /// Geometry at the authored open endpoint. None means unresolved.
    pub open_triangles: Option<Vec<Triangle>>,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Aperture {
    pub id: String,
    pub initial_open: Option<bool>,
    pub open_tag: Option<String>,
    pub close_tag: Option<String>,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum PoseKind {
    Frame,
    Seat,
    Pad,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Transform {
    pub origin: Point,
    /// Transform columns in parts per million, including authored scale.
    pub axes: [Point; 3],
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct PoseMotion {
    pub aperture: u32,
    pub closed: Transform,
    pub open: Transform,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Pose {
    pub id: String,
    pub kind: PoseKind,
    pub initial: Transform,
    pub motion: Option<PoseMotion>,
    pub dimensions_mm: Option<Point>,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Support {
    pub id: String,
    pub point: Point,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Pack {
    pub frame: String,
    pub objects: Vec<Object>,
    pub apertures: Vec<Aperture>,
    pub poses: Vec<Pose>,
    pub supports: Vec<Support>,
}
impl Transform {
    /// Map a local millimetre point into the containing frame, rounding halves away from zero.
    pub fn point(&self, local: [i64; 3]) -> Option<Point> {
        let mut out = [0; 3];
        for (row, value) in out.iter_mut().enumerate() {
            let mut q = i128::from(self.origin[row]) * 1_000_000;
            for (axis, coord) in self.axes.iter().zip(local) {
                q += i128::from(axis[row]) * i128::from(coord);
            }
            *value = i32::try_from((q + q.signum() * 500_000) / 1_000_000).ok()?;
        }
        Some(out)
    }
}
impl Pack {
    fn validate(&self) -> Result<()> {
        ensure!(!self.frame.is_empty(), "missing frame");
        for pose in &self.poses {
            ensure!(
                pose.motion
                    .as_ref()
                    .is_none_or(|m| (m.aperture as usize) < self.apertures.len()),
                "invalid pose aperture"
            );
        }
        for obj in &self.objects {
            ensure!(
                !obj.id.is_empty()
                    && obj
                        .aperture
                        .is_none_or(|i| (i as usize) < self.apertures.len()),
                "invalid object or aperture index"
            );
            ensure!(
                obj.open_triangles.is_none() || obj.aperture.is_some(),
                "open geometry without aperture"
            );
        }
        Ok(())
    }
    /// Fixed-width little-endian v1 schema. Digest covers both version and payload.
    pub fn encode(&self) -> Result<Vec<u8>> {
        self.validate()?;
        let mut bytes = MAGIC.to_vec();
        bincode::DefaultOptions::new()
            .with_fixint_encoding()
            .with_little_endian()
            .serialize_into(&mut bytes, self)?;
        let digest = blake3::hash(&bytes);
        bytes.extend(digest.as_bytes());
        Ok(bytes)
    }
    pub fn decode(bytes: &[u8]) -> Result<(Self, Digest)> {
        ensure!(bytes.starts_with(MAGIC), "unknown simulation pack version");
        let (body, trailer) = bytes
            .split_at_checked(bytes.len().checked_sub(32).context("truncated digest")?)
            .context("truncated pack")?;
        let digest = blake3::hash(body);
        ensure!(
            digest.as_bytes() == trailer,
            "simulation pack checksum mismatch"
        );
        let payload = body.get(MAGIC.len()..).context("truncated pack")?;
        let pack: Self = bincode::DefaultOptions::new()
            .with_fixint_encoding()
            .with_little_endian()
            .with_limit(payload.len() as u64)
            .reject_trailing_bytes()
            .deserialize(payload)?;
        pack.validate()?;
        Ok((pack, digest))
    }
    pub fn summary(&self) -> String {
        let count = |layer| {
            self.objects
                .iter()
                .filter(|o| o.layer == layer)
                .map(|o| o.triangles.len())
                .sum::<usize>()
        };
        let poses = |kind| self.poses.iter().filter(|p| p.kind == kind).count();
        format!(
            "frame={} objects={} hull/deck/grid_triangles={}/{}/{} apertures={} open_objects={} gear_points={} frames={} seats={} pads={}",
            self.frame,
            self.objects.len(),
            count(Layer::Hull),
            count(Layer::Deck),
            count(Layer::Grid),
            self.apertures.len(),
            self.objects
                .iter()
                .filter(|o| o.open_triangles.is_some())
                .count(),
            self.supports.len(),
            poses(PoseKind::Frame),
            poses(PoseKind::Seat),
            poses(PoseKind::Pad)
        )
    }
}
