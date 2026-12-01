//! The session's content view (WP-F1 §1 "Content"): the simulation pack bundle under its digest, its vehicle assets
//! in bundle order (a ship's content is the zero-based ordinal among them), the content frames, and the ruleset's
//! required sections, checked when the session is created.
use crate::{flight::Quat, position::{Exact, PER_UM}, registry::limits};
use std::collections::BTreeSet;
use uc_pack::{Bundle, Kind as SectionKind};

/// The `(kind, schema)` section pairs a ruleset requires.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Requirements {
    /// Companions every ship asset needs beside its `vehicle` section (same section id).
    pub ship: Vec<(SectionKind, u32)>,
    /// Sections every session needs.
    pub session: Vec<(SectionKind, u32)>,
}
impl Requirements {
    /// The production rules' requirements: the reference flight model's (a ship needs its `flight` section, schema 1);
    /// a session needs nothing (F3 adds its world).
    pub fn rules() -> Self {
        Self::of::<crate::flight::Reference>()
    }
    /// The requirements under flight model `M` (WP-F4 §1 "Required sections").
    pub fn of<M: crate::flight::FlightModel>() -> Self {
        Self {
            ship: M::required().to_vec(),
            session: Vec::new(),
        }
    }
}

/// A content frame: a fixed rigid transform in its parent (micrometres and F4's quaternion), optionally the environment
/// whose pack millimetres are its coordinates (WP-F4 §6: ships in it have contact), and the physics grid that decides
/// its gravity source (WP-F3 §5.3). A session derives them from its bundle ([`bundle_frames`]), so the pack digest
/// identifies them. Tests give them directly.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ContentFrame {
    pub id: u32,
    pub parent: u32,
    pub translation_um: [i64; 3],
    /// Canonical (`Quat::is_canonical`), else `Content::new` refuses.
    pub orientation: Quat,
    /// The ordinal among the bundle's environment sections.
    pub environment: Option<u32>,
    pub grid: Option<GridRule>,
}
impl Default for ContentFrame {
    fn default() -> Self {
        Self {
            id: 0,
            parent: crate::registry::ROOT,
            translation_um: [0; 3],
            orientation: Quat::IDENTITY,
            environment: None,
            grid: None,
        }
    }
}
impl ContentFrame {
    pub fn translation(&self) -> Exact {
        crate::position::from_um(self.translation_um)
    }
}
/// Whole millimetres as micrometres (a test and fixture convenience).
pub fn um(mm: [i64; 3]) -> [i64; 3] {
    mm.map(|v| v * 1000)
}
/// A grid's extent in its frame, s-units (WP-F3 §2).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Extent {
    Sphere(i128),
    Box(Exact, Exact),
    WholeFrame,
}
/// What decides a frame's gravity source (WP-F3 §5.3): its grid, and for a body its surface gravity.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct GridRule {
    pub gravity_um_s2: [i64; 3],
    pub inherit: bool,
    pub extent: Extent,
    /// A body frame's surface gravity (µm/s²): row 1 of the decision table.
    pub body_gravity_um_s2: Option<i64>,
}

/// The content frames a bundle defines: its world section's, if it has one (WP-F3 §6), else one per environment
/// section (WP-F4 §6: environment section i is content frame i + 1, a child of the root at its origin). Either way
/// they follow from the authenticated bundle alone, so two sessions under one pack digest bind their frames alike.
pub fn bundle_frames(bundle: &Bundle) -> Result<Vec<ContentFrame>, String> {
    let world = bundle.sections.iter().find_map(|s| match &s.body {
        uc_pack::Body::World(w) => Some(w),
        _ => None,
    });
    let terrains: Vec<&uc_pack::Terrain> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            uc_pack::Body::Terrain(t) => Some(t),
            _ => None,
        })
        .collect();
    // A bundle need not come from the decoder (review r1): each terrain's own contract, with its section id, first.
    for s in &bundle.sections {
        if let uc_pack::Body::Terrain(t) = &s.body {
            t.validate(&s.id).map_err(|e| format!("terrain section {}: {e:#}", s.id))?;
        }
    }
    match world {
        Some(w) => {
            let frames = world_frames(bundle, w)?;
            terrain_bodies(w, &terrains)?;
            Ok(frames)
        }
        None if !terrains.is_empty() => Err("a terrain section needs the world section that holds its body".into()),
        None => Ok(environment_frames(bundle)),
    }
}
/// WP-F3 §6: each terrain section's body path names a body frame of the world section, one terrain per body. Returns
/// each terrain's world frame index.
fn terrain_bodies(w: &uc_pack::World, terrains: &[&uc_pack::Terrain]) -> Result<Vec<u32>, String> {
    let mut seen = BTreeSet::new();
    let mut out = Vec::with_capacity(terrains.len());
    for t in terrains {
        let what = uc_pack::world::path_id(&t.body);
        let k = w.resolve(&t.body).ok_or_else(|| format!("terrain {what}: no such world frame"))?;
        if w.frames[k as usize].kind != uc_pack::world::FrameKind::Body {
            return Err(format!("terrain {what}: its frame is not a body"));
        }
        if !seen.insert(k) {
            return Err(format!("terrain {what}: a second terrain for one body"));
        }
        out.push(k);
    }
    Ok(out)
}
/// WP-F4's derivation for a bundle without a world section.
pub fn environment_frames(bundle: &Bundle) -> Vec<ContentFrame> {
    bundle
        .sections
        .iter()
        .filter(|s| s.body.kind() == SectionKind::Environment)
        .enumerate()
        .map(|(i, _)| ContentFrame {
            id: i as u32 + 1,
            environment: Some(i as u32),
            ..ContentFrame::default()
        })
        .collect()
}
/// WP-F3 §6: world frame k is content frame k + 1, the system frame a child of the root; environments resolved to
/// their section ordinal; every cross-section reference checked.
fn world_frames(bundle: &Bundle, w: &uc_pack::World) -> Result<Vec<ContentFrame>, String> {
    use uc_pack::world::{Extent as E, FrameKind as K};
    // A bundle need not come from the decoder: the section's own contract first, so every index below is in range.
    w.validate().map_err(|e| format!("world section: {e:#}"))?;
    let envs: Vec<(&str, &uc_pack::Pack)> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            uc_pack::Body::Environment(p) => Some((s.id.as_str(), p)),
            _ => None,
        })
        .collect();
    let ordinal = |id: &str| -> Result<u32, String> {
        envs.iter()
            .position(|(e, _)| *e == id)
            .map(|i| i as u32)
            .ok_or_else(|| format!("world names environment {id}, which the bundle lacks"))
    };
    let mut bound = BTreeSet::new();
    let mut frames = Vec::with_capacity(w.frames.len());
    for (k, f) in w.frames.iter().enumerate() {
        let orientation = Quat(f.orientation);
        if !orientation.is_canonical() {
            return Err(format!("world frame {k}: orientation is not canonical"));
        }
        let environment = match &f.environment {
            None => None,
            Some(id) => {
                let o = ordinal(id)?;
                if !bound.insert(o) {
                    return Err(format!("environment {id} is bound by two frames"));
                }
                Some(o)
            }
        };
        let body = w.bodies.iter().find(|b| b.frame as usize == k);
        let grid = f.grid.as_ref().map(|g| GridRule {
            gravity_um_s2: g.gravity_um_s2,
            inherit: g.inherit_gravity,
            extent: match g.extent {
                E::Sphere { radius_um } => Extent::Sphere(i128::from(radius_um) * PER_UM),
                E::Box { min_um, max_um } => Extent::Box(crate::position::from_um(min_um), crate::position::from_um(max_um)),
                E::WholeFrame => Extent::WholeFrame,
            },
            body_gravity_um_s2: (f.kind == K::Body).then(|| body.map(|b| b.surface_gravity.si)).flatten(),
        });
        frames.push(ContentFrame {
            id: k as u32 + 1,
            parent: f.parent.map_or(crate::registry::ROOT, |p| p + 1),
            translation_um: f.translation_um,
            orientation,
            environment,
            grid,
        });
    }
    for l in &w.landing_areas {
        let frame = frames.get(l.frame as usize).ok_or_else(|| format!("landing area {}: no frame {}", l.guid, l.frame))?;
        let o = ordinal(&l.environment)?;
        if frame.environment != Some(o) {
            return Err(format!("landing area {}: its frame does not bind {}", l.guid, l.environment));
        }
        let pads = envs[o as usize].1.poses.iter().filter(|p| p.id == l.pad).collect::<Vec<_>>();
        match pads.as_slice() {
            [p] if p.kind == uc_pack::PoseKind::Pad => {}
            [_] => return Err(format!("landing area {}: {} is not a pad", l.guid, l.pad)),
            [] => return Err(format!("landing area {}: no pad {} in {}", l.guid, l.pad, l.environment)),
            _ => return Err(format!("landing area {}: pad {} is not unique", l.guid, l.pad)),
        }
    }
    Ok(frames)
}

#[derive(Clone, Debug)]
pub struct Content {
    bundle: Bundle,
    digest: [u8; 32],
    vehicles: Vec<String>,
    environments: Vec<String>,
    frames: Vec<ContentFrame>,
}

impl Content {
    /// A session's content (WP-F1 §1, WP-F3 §6): the bundle checked against the requirements, with its content frames
    /// derived from the bundle itself (`bundle_frames`, which also runs the cross-section checks). The frames are
    /// never the caller's, so one pack digest always gives one set of frames.
    pub fn new(bundle: Bundle, digest: [u8; 32], requirements: &Requirements) -> Result<Self, String> {
        let frames = bundle_frames(&bundle)?;
        Self::checked(bundle, digest, requirements, frames)
    }
    /// **uc-rules' unit tests only** (review r3): content with frames the caller gives, checked for shape (ids,
    /// parents, depth, canonical orientation, environment ordinals) but not derived from the bundle. No build of the
    /// crate exposes it; integration tests give their frames as a world section.
    #[cfg(test)]
    pub(crate) fn with_frames(
        bundle: Bundle,
        digest: [u8; 32],
        requirements: &Requirements,
        frames: Vec<ContentFrame>,
    ) -> Result<Self, String> {
        Self::checked(bundle, digest, requirements, frames)
    }
    fn checked(
        bundle: Bundle,
        digest: [u8; 32],
        requirements: &Requirements,
        frames: Vec<ContentFrame>,
    ) -> Result<Self, String> {
        let present: BTreeSet<(SectionKind, u32, &str)> = bundle
            .sections
            .iter()
            .map(|s| (s.body.kind(), s.body.kind().schema(), s.id.as_str()))
            .collect();
        let vehicles: Vec<String> = bundle
            .sections
            .iter()
            .filter(|s| s.body.kind() == SectionKind::Vehicle)
            .map(|s| s.id.clone())
            .collect();
        for id in &vehicles {
            for &(kind, schema) in &requirements.ship {
                if !present.contains(&(kind, schema, id.as_str())) {
                    return Err(format!(
                        "ship asset {id} lacks its {} section (schema {schema})",
                        kind.name()
                    ));
                }
            }
        }
        let assets: BTreeSet<&str> = vehicles.iter().map(String::as_str).collect();
        for s in &bundle.sections {
            let kind = s.body.kind();
            if requirements.ship.iter().any(|&(k, _)| k == kind) || kind == SectionKind::Flight {
                if !assets.contains(s.id.as_str()) {
                    return Err(format!(
                        "{} section {} has no vehicle section",
                        kind.name(),
                        s.id
                    ));
                }
            }
        }
        for &(kind, schema) in &requirements.session {
            if !present.iter().any(|&(k, sc, _)| k == kind && sc == schema) {
                return Err(format!(
                    "the session requires a {} section (schema {schema})",
                    kind.name()
                ));
            }
        }
        let environments: Vec<String> = bundle
            .sections
            .iter()
            .filter(|s| s.body.kind() == SectionKind::Environment)
            .map(|s| s.id.clone())
            .collect();
        if let Some(f) = frames.iter().find(|f| f.environment.is_some_and(|e| e as usize >= environments.len())) {
            return Err(format!("content frame {} names an environment the bundle lacks", f.id));
        }
        if let Some(f) = frames.iter().find(|f| !f.orientation.is_canonical()) {
            return Err(format!("content frame {} has a non-canonical orientation", f.id));
        }
        if frames.len() > limits::CONTENT_FRAMES {
            return Err("too many content frames".into());
        }
        // Parents come first, so each depth is its parent's plus one.
        let mut depths = std::collections::BTreeMap::from([(crate::registry::ROOT, 0usize)]);
        for f in &frames {
            let Some(&depth) = depths.get(&f.parent) else {
                return Err(format!("content frame {} must name an earlier frame as parent", f.id));
            };
            if f.id == crate::registry::ROOT
                || f.id == u32::MAX
                || depth + 1 > limits::DEPTH
                || depths.insert(f.id, depth + 1).is_some()
            {
                return Err(format!("content frame {} is repeated, reserved or too deep", f.id));
            }
        }
        Ok(Self {
            bundle,
            digest,
            vehicles,
            environments,
            frames,
        })
    }
    /// The terrain section of a body's content frame (world frame k is content frame k + 1), if the bundle has one.
    pub fn terrain(&self, frame: u32) -> Option<&uc_pack::Terrain> {
        let w = self.bundle.sections.iter().find_map(|s| match &s.body {
            uc_pack::Body::World(w) => Some(w),
            _ => None,
        })?;
        let k = frame.checked_sub(1)?;
        self.bundle.sections.iter().find_map(|s| match &s.body {
            uc_pack::Body::Terrain(t) if w.resolve(&t.body) == Some(k) => Some(t),
            _ => None,
        })
    }
    pub fn bundle(&self) -> &Bundle {
        &self.bundle
    }
    pub fn digest(&self) -> [u8; 32] {
        self.digest
    }
    /// The number of ship assets; a ship's content ordinal lies below it.
    pub fn vehicles(&self) -> usize {
        self.vehicles.len()
    }
    pub fn vehicle_id(&self, ordinal: u32) -> Option<&str> {
        self.vehicles.get(ordinal as usize).map(String::as_str)
    }
    /// The environment sections' contact packs, in bundle order (a content frame's `environment` ordinal).
    pub fn environments(&self) -> Vec<&uc_pack::Pack> {
        self.environments
            .iter()
            .filter_map(|id| {
                self.bundle.sections.iter().find_map(|s| match &s.body {
                    uc_pack::Body::Environment(p) if &s.id == id => Some(p),
                    _ => None,
                })
            })
            .collect()
    }
    /// A ship asset's vehicle (contact) section.
    pub fn vehicle(&self, ordinal: u32) -> Option<&uc_pack::Pack> {
        let id = self.vehicle_id(ordinal)?;
        self.bundle.sections.iter().find_map(|s| match &s.body {
            uc_pack::Body::Vehicle(p) if s.id == id => Some(p),
            _ => None,
        })
    }
    /// A ship asset's flight section, if the bundle has one.
    pub fn flight(&self, ordinal: u32) -> Option<&uc_pack::flight::Flight> {
        let id = self.vehicle_id(ordinal)?;
        self.bundle.sections.iter().find_map(|s| match &s.body {
            uc_pack::Body::Flight(f) if s.id == id => Some(f),
            _ => None,
        })
    }
    pub fn frames(&self) -> &[ContentFrame] {
        &self.frames
    }
}
