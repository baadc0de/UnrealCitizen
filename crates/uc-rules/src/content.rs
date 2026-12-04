//! The session's content view (WP-F1 §1 "Content"): the simulation pack bundle under its digest, its vehicle assets
//! in bundle order (a ship's content is the zero-based ordinal among them), the content frames, and the ruleset's
//! required sections, checked when the session is created. WP-F6 PR 1: every ship's quantum section and every quantum
//! destination admitted (WP-F6 §9, `crate::quantum`). WP-F7 PR 1: every ship's `landing` section (kind 9), the content
//! resources (pads and frame apertures) and §3.3's bounds (`crate::landing`).
use crate::{
    environment::{BodyRule, EXIT_MARGIN_UM, GRAVITY_MAX_UM_S2},
    flight::Quat,
    position::Exact,
    registry::limits,
};
use std::collections::BTreeSet;
use uc_pack::{Bundle, Kind as SectionKind};

/// The `(kind, schema)` section pairs a ruleset requires.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Requirements {
    /// Companions every ship asset needs beside its `vehicle` section (same section id).
    pub ship: Vec<(SectionKind, u32)>,
    /// Companions every environment section needs (same section id; WP-F8 §3.4: its `interior`).
    pub environment: Vec<(SectionKind, u32)>,
    /// Sections every session needs.
    pub session: Vec<(SectionKind, u32)>,
}
/// The quantum section's schema every ship needs (WP-F6 §3): the ruleset's, beside the flight model's pairs.
pub const QUANTUM_SCHEMA: u32 = 1;
/// The interior section's schema every ship and every environment needs (WP-F8 §3.4).
pub const INTERIOR_SCHEMA: u32 = 1;
impl Requirements {
    /// The production rules' requirements: the reference flight model's (a ship needs its `flight` section, schema 2)
    /// and the ruleset's (its `quantum` section, schema 1, its `interior`, schema 1, and its `landing`, schema 1); an
    /// environment needs its `interior` (WP-F8 §3.4); a session needs nothing (a world it has must be schema 3).
    pub fn rules() -> Self {
        Self::of::<crate::flight::Reference>()
    }
    /// The requirements under flight model `M` (WP-F4 §1 "Required sections"): the model's ship pairs, then the
    /// ruleset's own `(quantum, 1)` (WP-F6 §3), `(interior, 1)` (WP-F8 §3.4) and `(landing, 1)` (WP-F7 §2), required
    /// of every ship whatever the model, and `(interior, 1)` of every environment.
    pub fn of<M: crate::flight::FlightModel>() -> Self {
        let mut ship = M::required().to_vec();
        ship.push((SectionKind::Quantum, QUANTUM_SCHEMA));
        ship.push((SectionKind::Interior, INTERIOR_SCHEMA));
        ship.push((SectionKind::Landing, crate::landing::LANDING_SCHEMA));
        Self {
            ship,
            environment: vec![(SectionKind::Interior, INTERIOR_SCHEMA)],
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
    /// A body frame's parameters (WP-F5 §4.5), admitted at session creation; `orientation` is its `q_epoch`.
    pub body: Option<BodyRule>,
    /// The world section's frame kind (WP-F6 §4.4: refusal 8 reads `Interior`); `None` for environment-only bundles.
    pub kind: Option<uc_pack::world::FrameKind>,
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
            body: None,
            kind: None,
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
    derive(bundle).map(|d| d.frames)
}

/// What a bundle's admission derives besides refusing (holistic review CORE-7): its content frames, the landing
/// resources and the quantum destinations, each computed once. [`bundle_frames`] keeps the frames; `Content::new` keeps
/// all three, so session creation runs each derivation once.
struct Derived {
    frames: Vec<ContentFrame>,
    landing: crate::landing::Resources,
    destinations: Vec<crate::quantum::Destination>,
}

// Test only: how many times the content's admission ran the landing admission, the body layout and the quantum
// destinations on this thread (CORE-7's "once per session").
#[cfg(test)]
thread_local! {
    pub(crate) static DERIVATIONS: std::cell::Cell<[u32; 3]> = const { std::cell::Cell::new([0; 3]) };
}
/// The landing admission (0), the body layout (1) or the quantum destinations (2) is about to run.
fn derivation(_which: usize) {
    #[cfg(test)]
    DERIVATIONS.with(|c| {
        let mut n = c.get();
        n[_which] += 1;
        c.set(n);
    });
}

fn derive(bundle: &Bundle) -> Result<Derived, String> {
    // The codec's section checks, for every kind, before anything reads a section (code review r6, r7): a bundle built
    // in memory meets the rules the wire decoder applies (one section per (kind, id), a known schema, one world), so
    // admission never checks one section and runs another.
    bundle.check_sections().map_err(|e| format!("{e:#}"))?;
    // WP-F8 §3.5: the contact, `interior` and `actor` sections' cross-section checks, here so that every bundle check
    // (sim-pack-merge, scenario-verify) refuses what session creation refuses.
    crate::interior::admit(bundle)?;
    let world = bundle.sections.iter().find_map(|s| match &s.body {
        uc_pack::Body::World(w) => Some((s, w)),
        _ => None,
    });
    // WP-F5 §4.5: a session does not require a world section, but one it has must be the rules' schema (3 from WP-F6
    // §3.1), checked against the section's decoded schema (never the writer's current one).
    let world = match world {
        Some((s, _)) if s.schema != WORLD_SCHEMA => {
            return Err(format!(
                "world section {}: schema {} is refused; the rules require world schema {WORLD_SCHEMA}",
                s.id, s.schema
            ));
        }
        Some((_, w)) => Some(w),
        None => None,
    };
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
    let (frames, destinations) = match world {
        Some(w) => {
            let derived = world_frames(bundle, w)?;
            terrain_bodies(w, &terrains)?;
            derived
        }
        None if !terrains.is_empty() => return Err("a terrain section needs the world section that holds its body".into()),
        None => (environment_frames(bundle), Vec::new()),
    };
    // WP-F7 §2, §3, §15: the landing sections against their vehicles, the content resources and the cluster bounds, here
    // too so that every bundle check refuses what session creation refuses (`Content::new` keeps the result).
    derivation(0);
    let landing = crate::landing::admit(bundle, &frames)?;
    Ok(Derived { frames, landing, destinations })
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
/// WP-F4's derivation for a bundle without a world section: environment section i is content frame i + 1, a child of
/// the root at its origin, with the `GridRule` of its `interior` section's grid (WP-F8 §3.4, amending WP-F4 §6's
/// fallback, which had none), converted by the world grids' own function ([`crate::interior::grid_rule`]).
pub fn environment_frames(bundle: &Bundle) -> Vec<ContentFrame> {
    // One pass over the sections for every environment's interior (a scan per environment was quadratic: 65,536
    // environments took minutes; holistic review CORE-2, WP-F7 note f16).
    let interiors = crate::interior::interiors(bundle);
    bundle
        .sections
        .iter()
        .filter(|s| s.body.kind() == SectionKind::Environment)
        .enumerate()
        .map(|(i, s)| ContentFrame {
            id: i as u32 + 1,
            environment: Some(i as u32),
            grid: interiors
                .get(s.id.as_str())
                .and_then(|interior| interior.grid.as_ref())
                .map(crate::interior::interior_grid_rule),
            ..ContentFrame::default()
        })
        .collect()
}
/// WP-F3 §6: world frame k is content frame k + 1, the system frame a child of the root; environments resolved to
/// their section ordinal; every cross-section reference checked. With the frames, the world's admitted quantum
/// destinations (WP-F6 §9).
fn world_frames(
    bundle: &Bundle,
    w: &uc_pack::World,
) -> Result<(Vec<ContentFrame>, Vec<crate::quantum::Destination>), String> {
    use uc_pack::world::FrameKind as K;
    // A bundle need not come from the decoder: the section's own contract first, so every index below is in range.
    w.validate(WORLD_SCHEMA).map_err(|e| format!("world section: {e:#}"))?;
    let envs: Vec<(&str, &uc_pack::Pack)> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            uc_pack::Body::Environment(p) => Some((s.id.as_str(), p)),
            _ => None,
        })
        .collect();
    // Each environment id's ordinal (the first section of that id) and each id's interior, found once: a world frame
    // or a landing area names its environment by id (holistic review CORE-2).
    let mut ordinals = std::collections::BTreeMap::new();
    for (i, (id, _)) in envs.iter().enumerate() {
        ordinals.entry(*id).or_insert(i as u32);
    }
    let interiors = crate::interior::interiors(bundle);
    let ordinal = |id: &str| -> Result<u32, String> {
        ordinals.get(id).copied().ok_or_else(|| format!("world names environment {id}, which the bundle lacks"))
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
                // WP-F8 §3.4 (finding r10-5): the frame keeps the world section's grid; the environment's `interior`
                // grid, one extraction of the same container, must equal it field by field.
                if let Some(interior) = interiors.get(id.as_str())
                    && !crate::interior::same_grid(f.grid.as_ref(), interior.grid.as_ref())
                {
                    return Err(format!(
                        "environment {id}: its interior grid differs from world frame {}'s grid (WP-F8 §3.4)",
                        uc_pack::world::path_id(&f.path)
                    ));
                }
                Some(o)
            }
        };
        let body = w.bodies.iter().find(|b| b.frame as usize == k);
        if let Some(g) = &f.grid
            && g.gravity_um_s2.iter().any(|c| c.unsigned_abs() > GRAVITY_MAX_UM_S2 as u64)
        {
            return Err(format!(
                "world frame {}: an authored grid gravity component exceeds 2³⁰ µm/s² (WP-F5 §3.1)",
                uc_pack::world::path_id(&f.path)
            ));
        }
        let body_rule = match (f.kind, body, &f.grid) {
            (K::Body, Some(b), Some(g)) => Some(BodyRule::admit(b, g, orientation).map_err(|e| {
                format!("body {}: {e} (WP-F5 admission)", uc_pack::world::path_id(&f.path))
            })?),
            _ => None,
        };
        let grid = f.grid.as_ref().map(|g| {
            crate::interior::grid_rule(
                g.gravity_um_s2,
                g.inherit_gravity,
                &g.extent,
                (f.kind == K::Body).then(|| body.map(|b| b.surface_gravity.si)).flatten(),
            )
        });
        frames.push(ContentFrame {
            id: k as u32 + 1,
            parent: f.parent.map_or(crate::registry::ROOT, |p| p + 1),
            translation_um: f.translation_um,
            orientation,
            environment,
            grid,
            body: body_rule,
            kind: Some(f.kind),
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
    // The layout across bodies, here in the shared derivation, so every bundle check (sim-pack-merge,
    // scenario-verify) refuses what session creation refuses (WP-F5 §2.4; code review r4).
    derivation(1);
    body_layout(&frames).map_err(|e| format!("world section: {e} (WP-F5 §2.4)"))?;
    // The quantum destinations (WP-F6 §9), here too for the same reason.
    derivation(2);
    let destinations = crate::quantum::destinations(w, &frames).map_err(|e| format!("world section: {e} (WP-F6 §9)"))?;
    Ok((frames, destinations))
}

/// The world schema the rules require of a bundle's world section (WP-F5 §4.3; WP-F6 §3.1: schema 3, whose
/// destinations carry `on_parent_surface`).
pub const WORLD_SCHEMA: u32 = 3;

/// WP-F5 §2.4's admission across bodies, on frames whose parents come first:
/// - sibling body grids in one parent are disjoint with their exit bands: `|c₁ − c₂| > r₁ + r₂ + 2h`;
/// - a body grid with its exit band lies inside its nearest body ancestor's grid: `|c| + r + h ≤ r_P`, with `c` its
///   centre carried up the static content links into the ancestor's frame.
///
/// Both exactly: per axis first, then `i128` squares.
fn body_layout(frames: &[ContentFrame]) -> Result<(), String> {
    let by_id: std::collections::BTreeMap<u32, &ContentFrame> = frames.iter().map(|f| (f.id, f)).collect();
    let h = i128::from(EXIT_MARGIN_UM);
    let bodies: Vec<&ContentFrame> = frames.iter().filter(|f| f.body.is_some()).collect();
    for (i, a) in bodies.iter().enumerate() {
        let ra = i128::from(a.body.unwrap().grid_radius_um);
        for b in bodies[i + 1..].iter().filter(|b| b.parent == a.parent) {
            let rb = i128::from(b.body.unwrap().grid_radius_um);
            let gap = ra + rb + 2 * h;
            let d: [i128; 3] = std::array::from_fn(|k| i128::from(a.translation_um[k]) - i128::from(b.translation_um[k]));
            let apart = d.iter().any(|c| c.abs() > gap) || d.iter().map(|c| c * c).sum::<i128>() > gap * gap;
            if !apart {
                return Err(format!("sibling body frames {} and {} have overlapping exit bands", a.id, b.id));
            }
        }
        // The nearest body ancestor, carrying the centre up through the static frames between.
        let mut c = a.translation();
        let mut f = a.parent;
        while let Some(p) = by_id.get(&f) {
            if let Some(rule) = p.body {
                let room = 3_600 * (i128::from(rule.grid_radius_um) - ra - h);
                let inside = room >= 0
                    && c.iter().all(|v| v.abs() <= room)
                    && c.iter().map(|v| v * v).sum::<i128>() <= room * room;
                if !inside {
                    return Err(format!("body frame {}'s grid and exit band leave its parent body {}'s grid", a.id, p.id));
                }
                break;
            }
            let r = p.orientation.matrix().rotate(c);
            c = crate::position::add(p.translation(), r).ok_or("a body centre leaves the admitted range")?;
            f = p.parent;
        }
    }
    Ok(())
}

#[derive(Clone, Debug)]
pub struct Content {
    bundle: Bundle,
    digest: [u8; 32],
    vehicles: Vec<String>,
    environments: Vec<String>,
    frames: Vec<ContentFrame>,
    index: std::collections::BTreeMap<u32, usize>,
    child_bodies: std::collections::BTreeMap<u32, Vec<u32>>,
    /// Each ship asset's admitted quantum section, by content ordinal (`None` without one).
    drives: Vec<Option<crate::quantum::Drive>>,
    destinations: Vec<crate::quantum::Destination>,
    /// The bundle's `actor` sections' positions, in bundle order (a walker's content is its ordinal among them).
    actors: Vec<usize>,
    /// WP-F7 §3: the content resources and what §3.3 and §15 admitted.
    landing: crate::landing::Resources,
    /// Where each asset's sections sit in the bundle.
    sections: Sections,
}

/// Where each asset's sections sit in the bundle, recorded once at admission (holistic review CORE-2), so that the
/// accessors the tick calls are lookups and never scans of the sections by id. Each entry is what a scan in bundle
/// order finds: the first section of that kind and id.
#[derive(Clone, Debug, Default)]
struct Sections {
    /// By ship content ordinal: its `vehicle`, `flight`, `quantum`, `interior` and `landing` sections.
    vehicle: Vec<Option<usize>>,
    flight: Vec<Option<usize>>,
    quantum: Vec<Option<usize>>,
    interior: Vec<Option<usize>>,
    landing: Vec<Option<usize>>,
    /// By environment ordinal: its `environment` section.
    environment: Vec<Option<usize>>,
    /// By content frame: the first `terrain` section whose body path resolves to that frame's world frame.
    terrain: std::collections::BTreeMap<u32, usize>,
}
impl Sections {
    fn of(bundle: &Bundle, vehicles: &[String], environments: &[String]) -> Self {
        let mut first = std::collections::BTreeMap::<(SectionKind, &str), usize>::new();
        for (k, s) in bundle.sections.iter().enumerate() {
            first.entry((s.body.kind(), s.id.as_str())).or_insert(k);
        }
        let by = |kind: SectionKind, ids: &[String]| -> Vec<Option<usize>> {
            ids.iter().map(|id| first.get(&(kind, id.as_str())).copied()).collect()
        };
        let world = bundle.sections.iter().find_map(|s| match &s.body {
            uc_pack::Body::World(w) => Some(w),
            _ => None,
        });
        let mut terrain = std::collections::BTreeMap::new();
        if let Some(w) = world {
            for (k, s) in bundle.sections.iter().enumerate() {
                if let uc_pack::Body::Terrain(t) = &s.body
                    && let Some(frame) = w.resolve(&t.body).and_then(|f| f.checked_add(1))
                {
                    terrain.entry(frame).or_insert(k);
                }
            }
        }
        Self {
            vehicle: by(SectionKind::Vehicle, vehicles),
            flight: by(SectionKind::Flight, vehicles),
            quantum: by(SectionKind::Quantum, vehicles),
            interior: by(SectionKind::Interior, vehicles),
            landing: by(SectionKind::Landing, vehicles),
            environment: by(SectionKind::Environment, environments),
            terrain,
        }
    }
}

impl Content {
    /// A session's content (WP-F1 §1, WP-F3 §6): the bundle checked against the requirements, with its content frames
    /// derived from the bundle itself (`bundle_frames`, which also runs the cross-section checks). The frames are
    /// never the caller's, so one pack digest always gives one set of frames.
    pub fn new(bundle: Bundle, digest: [u8; 32], requirements: &Requirements) -> Result<Self, String> {
        let Derived { frames, landing, destinations } = derive(&bundle)?;
        Self::checked(bundle, digest, requirements, frames, Some((landing, destinations)))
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
        Self::checked(bundle, digest, requirements, frames, None)
    }
    /// `derived`: the landing resources and quantum destinations [`derive`] computed from this bundle with these
    /// frames (`Content::new`), which then are not computed again, nor is the body layout `derive` already admitted;
    /// `None` for frames the caller gives (the unit tests' `with_frames`), computed and checked here.
    fn checked(
        bundle: Bundle,
        digest: [u8; 32],
        requirements: &Requirements,
        frames: Vec<ContentFrame>,
        derived: Option<(crate::landing::Resources, Vec<crate::quantum::Destination>)>,
    ) -> Result<Self, String> {
        let present: BTreeSet<(SectionKind, u32, &str)> = bundle
            .sections
            .iter()
            .map(|s| (s.body.kind(), s.schema, s.id.as_str()))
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
        // WP-F8 §3.4: every environment's required companions (its `interior`).
        for s in bundle.sections.iter().filter(|s| s.body.kind() == SectionKind::Environment) {
            for &(kind, schema) in &requirements.environment {
                if !present.contains(&(kind, schema, s.id.as_str())) {
                    return Err(format!("environment {} lacks its {} section (schema {schema})", s.id, kind.name()));
                }
            }
        }
        for s in &bundle.sections {
            let kind = s.body.kind();
            // An `interior` belongs to a vehicle or an environment; `crate::interior::admit` resolved its owner.
            if kind == SectionKind::Interior {
                continue;
            }
            // A ship companion: a required kind, or a flight, quantum or landing section whatever the requirements.
            let companion = matches!(kind, SectionKind::Flight | SectionKind::Quantum | SectionKind::Landing);
            if companion || requirements.ship.iter().any(|&(k, _)| k == kind) {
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
        // Derived frames passed the layout in `world_frames` (frames without a world section hold no body).
        if derived.is_none() {
            derivation(1);
            body_layout(&frames).map_err(|e| format!("content frames: {e} (WP-F5 §2.4)"))?;
        }
        let sections = Sections::of(&bundle, &vehicles, &environments);
        // WP-F6 §9: every ship's quantum section, both profiles, the ship, profile and field named on a refusal.
        let drives = vehicles
            .iter()
            .zip(&sections.quantum)
            .map(|(id, at)| {
                at.and_then(|k| match &bundle.sections[k].body {
                    uc_pack::Body::Quantum(q) => Some(q),
                    _ => None,
                })
                .map(|q| crate::quantum::Drive::admit(q).map_err(|e| format!("ship asset {id}: quantum section: {e}")))
                .transpose()
            })
            .collect::<Result<Vec<_>, _>>()?;
        let (landing, destinations) = match derived {
            Some(derived) => derived,
            None => {
                let destinations = match bundle.sections.iter().find_map(|s| match &s.body {
                    uc_pack::Body::World(w) => Some(w),
                    _ => None,
                }) {
                    Some(w) => {
                        derivation(2);
                        crate::quantum::destinations(w, &frames).map_err(|e| format!("world section: {e} (WP-F6 §9)"))?
                    }
                    None => Vec::new(),
                };
                // WP-F7 §3, §15: the landing sections, the content resources and the cluster bounds, over the admitted
                // frames.
                derivation(0);
                (crate::landing::admit(&bundle, &frames)?, destinations)
            }
        };
        let index = frames.iter().enumerate().map(|(i, f)| (f.id, i)).collect();
        let mut child_bodies = std::collections::BTreeMap::<u32, Vec<u32>>::new();
        for f in frames.iter().filter(|f| f.body.is_some()) {
            child_bodies.entry(f.parent).or_default().push(f.id);
        }
        let actors = bundle.sections.iter().enumerate().filter(|(_, s)| s.body.kind() == SectionKind::Actor).map(|(k, _)| k).collect();
        Ok(Self {
            actors,
            landing,
            bundle,
            digest,
            vehicles,
            environments,
            frames,
            index,
            child_bodies,
            drives,
            destinations,
            sections,
        })
    }
    /// The section at a recorded position.
    fn section(&self, at: Option<&Option<usize>>) -> Option<&uc_pack::Body> {
        Some(&self.bundle.sections[(*at?)?].body)
    }
    /// A ship asset's admitted quantum section (WP-F6 §9), if the bundle has one.
    pub fn quantum(&self, ordinal: u32) -> Option<&crate::quantum::Drive> {
        self.drives.get(ordinal as usize)?.as_ref()
    }
    /// The world section's admitted quantum destinations, in its order (WP-F6 §9).
    pub fn destinations(&self) -> &[crate::quantum::Destination] {
        &self.destinations
    }
    /// WP-F7 §3: the bundle's pads and frame apertures (§3.1's order) and what §3.3 and §15 admitted.
    pub fn landing(&self) -> &crate::landing::Resources {
        &self.landing
    }
    /// A ship asset's `landing` section (WP-F7 §2), if the bundle has one.
    pub fn vehicle_landing(&self, ordinal: u32) -> Option<&uc_pack::Landing> {
        match self.section(self.sections.landing.get(ordinal as usize))? {
            uc_pack::Body::Landing(l) => Some(l),
            _ => None,
        }
    }
    /// A content frame by id.
    pub fn frame(&self, id: u32) -> Option<&ContentFrame> {
        self.index.get(&id).map(|&i| &self.frames[i])
    }
    /// A body frame's rule.
    pub fn body(&self, id: u32) -> Option<&BodyRule> {
        self.frame(id)?.body.as_ref()
    }
    /// The body frames whose parent is `frame`, in id order (WP-F5 §2.5's entries).
    pub fn child_bodies(&self, frame: u32) -> &[u32] {
        self.child_bodies.get(&frame).map_or(&[], Vec::as_slice)
    }
    /// Whether any content frame spins.
    pub fn spinning(&self) -> impl Iterator<Item = &ContentFrame> {
        self.frames.iter().filter(|f| f.body.is_some_and(|b| b.period_ms != 0))
    }
    /// The terrain section of a body's content frame (world frame k is content frame k + 1), if the bundle has one.
    pub fn terrain(&self, frame: u32) -> Option<&uc_pack::Terrain> {
        match &self.bundle.sections[*self.sections.terrain.get(&frame)?].body {
            uc_pack::Body::Terrain(t) => Some(t),
            _ => None,
        }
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
    /// The environment sections' contact packs, in bundle order (a content frame's `environment` ordinal). A list
    /// built on each call: [`Self::environment`] is the lookup.
    pub fn environments(&self) -> Vec<&uc_pack::Pack> {
        (0..self.environments.len() as u32).filter_map(|e| self.environment(e)).collect()
    }
    /// An environment section's contact pack by ordinal.
    pub fn environment(&self, ordinal: u32) -> Option<&uc_pack::Pack> {
        match self.section(self.sections.environment.get(ordinal as usize))? {
            uc_pack::Body::Environment(p) => Some(p),
            _ => None,
        }
    }
    /// A ship asset's vehicle (contact) section.
    pub fn vehicle(&self, ordinal: u32) -> Option<&uc_pack::Pack> {
        match self.section(self.sections.vehicle.get(ordinal as usize))? {
            uc_pack::Body::Vehicle(p) => Some(p),
            _ => None,
        }
    }
    /// A ship asset's flight section, if the bundle has one.
    pub fn flight(&self, ordinal: u32) -> Option<&uc_pack::flight::Flight> {
        match self.section(self.sections.flight.get(ordinal as usize))? {
            uc_pack::Body::Flight(f) => Some(f),
            _ => None,
        }
    }
    pub fn frames(&self) -> &[ContentFrame] {
        &self.frames
    }
    /// The number of `actor` sections; a walker's content ordinal lies below it (WP-F8 §2.1).
    pub fn actors(&self) -> usize {
        self.actors.len()
    }
    /// An `actor` section by ordinal.
    pub fn actor(&self, ordinal: u32) -> Option<&uc_pack::Actor> {
        match &self.bundle.sections[*self.actors.get(ordinal as usize)?].body {
            uc_pack::Body::Actor(a) => Some(a),
            _ => None,
        }
    }
    /// A ship asset's `interior` section (WP-F8 §3.2), if the bundle has one.
    pub fn vehicle_interior(&self, ordinal: u32) -> Option<&uc_pack::Interior> {
        match self.section(self.sections.interior.get(ordinal as usize))? {
            uc_pack::Body::Interior(i) => Some(i),
            _ => None,
        }
    }
    /// An environment section's id by ordinal.
    pub fn environment_id(&self, ordinal: u32) -> Option<&str> {
        self.environments.get(ordinal as usize).map(String::as_str)
    }
}

#[cfg(test)]
#[path = "content_tests.rs"]
mod tests;
