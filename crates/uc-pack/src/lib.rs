//! UC simulation pack v2: a bundle of typed sections, each versioned on its own (`docs/pu/simulation-pack.md`). The
//! contact sections (`vehicle`, `environment`) carry geometry baked into one local X-forward, Y-right, Z-up frame.
//! WP-F8 PR 1 adds kinds 7 `actor` ([`actor`]) and 8 `interior` ([`interior`]); WP-F7 PR 1 kind 9 `landing` ([`landing`]).
#![forbid(unsafe_code)]
use anyhow::{Context, Result, bail, ensure};
use bincode::Options;
use serde::{Deserialize, Serialize, de::DeserializeOwned};
pub mod actor;
pub mod flight;
pub mod interior;
pub mod landing;
pub mod quantum;
pub mod terrain;
pub mod world;
pub use actor::Actor;
pub use flight::Flight;
pub use interior::Interior;
pub use landing::Landing;
pub use quantum::Quantum;
pub use terrain::Terrain;
pub use world::World;

pub type Point = [i32; 3];
pub type Triangle = [Point; 3];
pub type Digest = blake3::Hash;
/// The container's version is the magic's last byte; a section's layout is versioned by its own `(kind, schema)`.
const MAGIC: &[u8; 8] = b"UCPACK\0\x02";
const MAGIC_V1: &[u8; 8] = b"UCPACK\0\x01";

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
/// One contact frame: the payload of a `vehicle` or `environment` section (schema 1, v1's pack unchanged).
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

/// A section's kind. Its wire code and current schema are fixed per kind; a new layout is a new `(kind, schema)`
/// pair, and a loader refuses any pair it does not know.
#[derive(Copy, Clone, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub enum Kind {
    /// A ship's contact frame ([`Pack`]).
    Vehicle,
    /// An environment's contact frame ([`Pack`]).
    Environment,
    /// A ship's typed flight, aerodynamic and quantum records ([`Flight`], WP-F2).
    Flight,
    /// The route's frames, bodies, landing areas and destinations ([`World`], WP-F3); at most one per bundle.
    World,
    /// One body's elevation map ([`Terrain`], WP-F3 PR 2); its id is the body path's canonical form.
    Terrain,
    /// A ship's fitted quantum drive ([`Quantum`], WP-F6 §3), under the ship's asset id.
    Quantum,
    /// A walking actor's stances, speeds, inertia, slopes and jump ([`Actor`], WP-F8 §3.1), under its entity class.
    Actor,
    /// A ship's or an environment's walkable interior ([`Interior`], WP-F8 §3.2), under its contact section's id.
    Interior,
    /// A ship's landing-gear system ([`Landing`], WP-F7 §2), under the ship's asset id.
    Landing,
}
impl Kind {
    const ALL: [Kind; 9] = [
        Kind::Vehicle,
        Kind::Environment,
        Kind::Flight,
        Kind::World,
        Kind::Terrain,
        Kind::Quantum,
        Kind::Actor,
        Kind::Interior,
        Kind::Landing,
    ];
    pub fn code(self) -> u32 {
        match self {
            Kind::Vehicle => 1,
            Kind::Environment => 2,
            Kind::Flight => 3,
            Kind::World => 4,
            Kind::Terrain => 5,
            Kind::Quantum => 6,
            Kind::Actor => 7,
            Kind::Interior => 8,
            Kind::Landing => 9,
        }
    }
    /// The schema this build **writes** for the kind (its current version). A reader checks a decoded section's own
    /// [`Section::schema`], never this (WP-F5 §4.3).
    pub fn schema(self) -> u32 {
        match self {
            Kind::Vehicle | Kind::Environment | Kind::Terrain | Kind::Quantum | Kind::Actor | Kind::Interior | Kind::Landing => 1,
            // WP-F5 PR 2: flight schema 2 adds every other flight-model leaf of the ship records (WP-F5 §5.2).
            Kind::Flight => 2,
            // WP-F5 PR 1: world schema 2 adds the bodies' atmosphere height, base temperature and pressure falloff.
            // WP-F6 PR 1: world schema 3 adds each destination's `on_parent_surface` (WP-F6 §3.1).
            Kind::World => 3,
        }
    }
    /// Every schema this build decodes for the kind: the `(kind, schema)` pairs it knows.
    pub fn schemas(self) -> &'static [u32] {
        match self {
            Kind::Vehicle | Kind::Environment | Kind::Terrain | Kind::Quantum | Kind::Actor | Kind::Interior | Kind::Landing => &[1],
            Kind::Flight => &[1, 2],
            Kind::World => &[1, 2, 3],
        }
    }
    pub fn name(self) -> &'static str {
        match self {
            Kind::Vehicle => "vehicle",
            Kind::Environment => "environment",
            Kind::Flight => "flight",
            Kind::World => "world",
            Kind::Terrain => "terrain",
            Kind::Quantum => "quantum",
            Kind::Actor => "actor",
            Kind::Interior => "interior",
            Kind::Landing => "landing",
        }
    }
}
/// A section's decoded content.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Body {
    Vehicle(Pack),
    Environment(Pack),
    Flight(Flight),
    World(World),
    Terrain(Terrain),
    Quantum(Quantum),
    Actor(Actor),
    Interior(Interior),
    Landing(Landing),
}
impl Body {
    pub fn kind(&self) -> Kind {
        match self {
            Body::Vehicle(_) => Kind::Vehicle,
            Body::Environment(_) => Kind::Environment,
            Body::Flight(_) => Kind::Flight,
            Body::World(_) => Kind::World,
            Body::Terrain(_) => Kind::Terrain,
            Body::Quantum(_) => Kind::Quantum,
            Body::Actor(_) => Kind::Actor,
            Body::Interior(_) => Kind::Interior,
            Body::Landing(_) => Kind::Landing,
        }
    }
    /// The contact frame of a `vehicle` or `environment` section.
    pub fn contact(&self) -> Option<&Pack> {
        match self {
            Body::Vehicle(p) | Body::Environment(p) => Some(p),
            Body::Flight(_)
            | Body::World(_)
            | Body::Terrain(_)
            | Body::Quantum(_)
            | Body::Actor(_)
            | Body::Interior(_)
            | Body::Landing(_) => None,
        }
    }
}
/// One section: the writer's source as its id (the entity class for a ship, the `.socpak` path for an environment),
/// and its schema. A decoded section keeps the schema its wire form named (WP-F5 §4.3), so a reader that accepts two
/// schemas of one kind never labels an old section as the new one; requirements are checked against this field.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Section {
    pub id: String,
    pub schema: u32,
    pub body: Body,
}
/// The pack file: one or more sections, unique by `(kind, id)`, in the writer's order.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Bundle {
    pub sections: Vec<Section>,
}
#[derive(Deserialize, Serialize)]
struct WireSection {
    kind: u32,
    schema: u32,
    id: String,
    payload: Vec<u8>,
}
#[derive(Deserialize, Serialize)]
struct WireBundle {
    sections: Vec<WireSection>,
}
pub(crate) fn options() -> impl Options {
    bincode::DefaultOptions::new()
        .with_fixint_encoding()
        .with_little_endian()
}
pub(crate) fn exact<T: DeserializeOwned>(bytes: &[u8]) -> Result<T> {
    Ok(options()
        .with_limit(bytes.len() as u64)
        .reject_trailing_bytes()
        .deserialize(bytes)?)
}
impl Section {
    /// A section of `body` at its kind's current schema (the writer's).
    pub fn new(id: impl Into<String>, body: Body) -> Self {
        Section { id: id.into(), schema: body.kind().schema(), body }
    }
    /// The codec's rules for one section, shared by `encode`, `decode` and in-memory admission
    /// ([`Bundle::check_sections`]; code review r8): a non-empty id, a schema this build knows for the kind, and the
    /// kind's own payload rules (a contact frame's, a flight section's, a world's at its schema, a terrain's).
    pub fn validate(&self) -> Result<()> {
        ensure!(!self.id.is_empty(), "section without id");
        let kind = self.body.kind();
        ensure!(
            kind.schemas().contains(&self.schema),
            "{} section {}: schema {} is not one this build knows",
            kind.name(),
            self.id,
            self.schema
        );
        let context = || format!("{} section {}", kind.name(), self.id);
        match &self.body {
            Body::Vehicle(p) | Body::Environment(p) => p.validate().with_context(context),
            Body::Flight(f) => f.validate(self.schema).with_context(context),
            Body::World(w) => w.validate(self.schema).with_context(context),
            Body::Terrain(t) => t.validate(&self.id).with_context(context),
            Body::Quantum(q) => q.validate().with_context(context),
            Body::Actor(a) => a.validate().with_context(context),
            Body::Interior(i) => i.validate().with_context(context),
            Body::Landing(l) => l.validate().with_context(context),
        }
    }
    fn wire(&self) -> Result<WireSection> {
        self.validate()?;
        let kind = self.body.kind();
        let payload = match &self.body {
            Body::Vehicle(p) | Body::Environment(p) => options().serialize(p)?,
            Body::Flight(f) => f.wire(self.schema)?,
            Body::World(w) => w.wire(self.schema)?,
            Body::Terrain(t) => options().serialize(t)?,
            Body::Quantum(q) => options().serialize(q)?,
            Body::Actor(a) => options().serialize(a)?,
            Body::Interior(i) => options().serialize(i)?,
            Body::Landing(l) => options().serialize(l)?,
        };
        Ok(WireSection {
            kind: kind.code(),
            schema: self.schema,
            id: self.id.clone(),
            payload,
        })
    }
    fn from_wire(w: WireSection) -> Result<Self> {
        let kind = Kind::ALL
            .into_iter()
            .find(|k| k.code() == w.kind)
            .with_context(|| format!("unknown section kind {} ({})", w.kind, w.id))?;
        ensure!(
            kind.schemas().contains(&w.schema),
            "unknown {} section schema {} ({}); this build reads schemas {:?}",
            kind.name(),
            w.schema,
            w.id,
            kind.schemas()
        );
        ensure!(!w.id.is_empty(), "section without id");
        let body = match kind {
            Kind::Vehicle | Kind::Environment => {
                let pack: Pack = exact(&w.payload)
                    .with_context(|| format!("{} section {}", kind.name(), w.id))?;
                if kind == Kind::Vehicle {
                    Body::Vehicle(pack)
                } else {
                    Body::Environment(pack)
                }
            }
            Kind::Flight => {
                let flight = Flight::from_wire(&w.payload, w.schema)
                    .with_context(|| format!("flight section {}", w.id))?;
                Body::Flight(flight)
            }
            Kind::World => {
                let world = World::from_wire(&w.payload, w.schema)
                    .with_context(|| format!("world section {}", w.id))?;
                Body::World(world)
            }
            Kind::Terrain => {
                let terrain: Terrain =
                    exact(&w.payload).with_context(|| format!("terrain section {}", w.id))?;
                Body::Terrain(terrain)
            }
            Kind::Quantum => {
                let quantum: Quantum =
                    exact(&w.payload).with_context(|| format!("quantum section {}", w.id))?;
                Body::Quantum(quantum)
            }
            Kind::Actor => Body::Actor(exact(&w.payload).with_context(|| format!("actor section {}", w.id))?),
            Kind::Interior => {
                Body::Interior(exact(&w.payload).with_context(|| format!("interior section {}", w.id))?)
            }
            Kind::Landing => Body::Landing(exact(&w.payload).with_context(|| format!("landing section {}", w.id))?),
        };
        let section = Section { id: w.id, schema: w.schema, body };
        section.validate()?;
        Ok(section)
    }
    /// BLAKE3 of the section's encoding (kind, schema, id, payload): its identity across targets.
    pub fn digest(&self) -> Result<Digest> {
        Ok(blake3::hash(&options().serialize(&self.wire()?)?))
    }
}
impl Bundle {
    pub fn single(id: impl Into<String>, body: Body) -> Self {
        Bundle {
            sections: vec![Section::new(id, body)],
        }
    }
    /// The codec's section checks for a bundle built in memory (WP-F5; code review r7, r8): every section's
    /// [`Section::validate`] (its id, a schema this build knows, its kind's payload rules); one section per
    /// `(kind, id)`; at most one world section. `decode` and `encode` apply the same rules, so an admitted bundle is
    /// one the wire could carry.
    pub fn check_sections(&self) -> Result<()> {
        for s in &self.sections {
            s.validate()?;
        }
        self.validate_ids()
    }
    fn validate_ids(&self) -> Result<()> {
        ensure!(!self.sections.is_empty(), "a pack has at least one section");
        let mut seen = std::collections::BTreeSet::new();
        for s in &self.sections {
            ensure!(
                seen.insert((s.body.kind(), s.id.as_str())),
                "duplicate {} section {}",
                s.body.kind().name(),
                s.id
            );
        }
        ensure!(
            self.sections.iter().filter(|s| s.body.kind() == Kind::World).count() <= 1,
            "a pack has at most one world section"
        );
        Ok(())
    }
    /// The v2 wire form: magic, the sections, BLAKE3 over all preceding bytes.
    pub fn encode(&self) -> Result<Vec<u8>> {
        self.validate_ids()?;
        let wire = WireBundle {
            sections: self
                .sections
                .iter()
                .map(Section::wire)
                .collect::<Result<_>>()?,
        };
        let mut bytes = MAGIC.to_vec();
        options().serialize_into(&mut bytes, &wire)?;
        let digest = blake3::hash(&bytes);
        bytes.extend(digest.as_bytes());
        Ok(bytes)
    }
    /// Decode and verify a pack: version, checksum, complete payload, every section's kind and schema, references.
    pub fn decode(bytes: &[u8]) -> Result<(Self, Digest)> {
        if bytes.starts_with(MAGIC_V1) {
            bail!("simulation pack v1: write it again with this writer (v2)");
        }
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
        let wire: WireBundle = exact(payload)?;
        let bundle = Bundle {
            sections: wire
                .sections
                .into_iter()
                .map(Section::from_wire)
                .collect::<Result<_>>()?,
        };
        bundle.validate_ids()?;
        Ok((bundle, digest))
    }
    /// Concatenate bundles in order; a `(kind, id)` present twice is refused.
    pub fn merge(parts: impl IntoIterator<Item = Bundle>) -> Result<Self> {
        let merged = Bundle {
            sections: parts.into_iter().flat_map(|b| b.sections).collect(),
        };
        merged.validate_ids()?;
        Ok(merged)
    }
    /// The one section of `kind`'s contact frame, with its id; none or several is an error.
    pub fn contact(&self, kind: Kind) -> Result<(&str, &Pack)> {
        let mut found = self
            .sections
            .iter()
            .filter(|s| s.body.kind() == kind)
            .filter_map(|s| s.body.contact().map(|p| (s.id.as_str(), p)));
        let first = found
            .next()
            .with_context(|| format!("no {} section", kind.name()))?;
        ensure!(
            found.next().is_none(),
            "several {} sections: name the one wanted",
            kind.name()
        );
        Ok(first)
    }
    /// One line per section: kind, schema, id, section digest and the content's summary.
    pub fn summary(&self) -> Result<String> {
        let mut lines = Vec::new();
        for s in &self.sections {
            let kind = s.body.kind();
            let content = match &s.body {
                Body::Vehicle(p) | Body::Environment(p) => p.summary(),
                Body::Flight(f) => f.summary(),
                Body::World(w) => w.summary(),
                Body::Terrain(t) => t.summary(),
                Body::Quantum(q) => q.summary(),
                Body::Actor(a) => a.summary(),
                Body::Interior(i) => i.summary(),
                Body::Landing(l) => l.summary(),
            };
            lines.push(format!(
                "section={} schema={} id={} section_digest={} {content}",
                kind.name(),
                s.schema,
                s.id,
                s.digest()?
            ));
        }
        Ok(lines.join("\n"))
    }
}
