//! The world-pack extractor (WP-F3 §4): reads the route file's frames, bodies, landing areas and quantum
//! destinations from the archive and writes one `world` section (`uc_pack::world`).
//!
//! **Basis `K`.** Every quantity is written in the environment pack's basis, the one `sim_pack` gives authored
//! transforms: `K = canonical() · cry()` (`sim_pack.rs`), whose matrix is
//!
//! ```text
//!     | 0 1 0 |
//! K = | 1 0 0 |      Cry (x, y, z)  →  pack (y, x, z),   det K = −1 (a reflection: handedness changes).
//!     | 0 0 1 |
//! ```
//!
//! - **Translations** are parsed exactly from the authored text (`Raw::parse_decimal`, half away from zero to the
//!   micrometre, `i64`), then permuted by `K`. They never pass through `f32` or `f64`.
//! - **Rotations** become `K R K⁻¹`. For a quaternion that is the rotation about `K u` by `−θ`: Cry `(w, x, y, z)`
//!   becomes pack `(w, −y, −x, −z)`, i.e. F4's layout `[−y, −x, −z, w]`, parsed in `f64` and canonicalised by
//!   `uc_rules::flight::Quat::normalise` (F4's rounding).
//! - **Composed links** (an instanced interior reached through containers that are not kept) compose exactly in
//!   integers: `t = t₁ + round_half_away(M₁ · t₂ ÷ 2³⁰)` with F4's quantised matrix, `q = q₁ ⊗ q₂`.
//!
//! **Selection** is by data identity only: the route file (`game/Config/World/*.json`) names each kept frame by a
//! structured path (container segments by `@entityName`, entity segments by `EntityCryGUID`) and pins its GUIDs and
//! kind; the extractor never branches on an asset name. A path that does not resolve exactly once is an error.
//!
//! Client functions are cited as `StarCitizen.exe 4.10.201.48085 sub_<addr>`; no client code is reproduced.
use crate::Session;
use crate::archive::{Element, xml_text};
use anyhow::{Context, Result, bail, ensure};
use serde::Deserialize;
use serde_json::Value as J;
use serde_json::value::RawValue;
use std::cell::RefCell;
use std::collections::BTreeMap;
use std::rc::Rc;
use uc_pack::world::{
    Body, Destination, Extent, Field, Frame, FrameKind, Grid, Interpreted, LandingArea, Link, Model, Provenance, Raw,
    Recorded, Segment, SegmentKind, World, path_id,
};
use uc_rules::flight::Quat;

/// The client build the notes cite.
const CLIENT: &str = "StarCitizen.exe 4.10.201.48085";

/// The route file (WP-F3 §4): what to extract, by identity.
#[derive(Clone, Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Route {
    /// The world section's id.
    pub name: String,
    /// The system container's P4k path (the root frame).
    pub system: String,
    /// `StarMapObjectType` record GUID → the frame kind it identifies.
    pub kind_types: BTreeMap<String, FrameKind>,
    /// The kept frames below the system root, each with its full path from the root.
    pub frames: Vec<RouteFrame>,
    #[serde(default)]
    pub landing_areas: Vec<RouteLanding>,
    #[serde(default)]
    pub destinations: Vec<RouteDestination>,
    /// Free text for readers of the file; not extracted.
    #[serde(default)]
    pub comment: Option<String>,
}
#[derive(Clone, Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct RouteFrame {
    /// Segments from the system root (the root itself is not a segment).
    pub path: Vec<Segment>,
    /// The placement's authored GUID (`@guid`, or an entity's `EntityCryGUID`), checked.
    pub guid: String,
    pub kind: FrameKind,
    /// The placement's `@starMapRecord`, checked when given.
    #[serde(default)]
    pub star_map_record: Option<String>,
    /// The environment section id this frame binds (a `.socpak` path, as the environment writer names sections).
    #[serde(default)]
    pub environment: Option<String>,
    /// For an interior: the interior's `EntityClassDefinition` GUID, which the gateway's class must join to.
    #[serde(default)]
    pub interior: Option<String>,
    /// Appended to the frame's link note (for example, why a gateway was pinned).
    #[serde(default)]
    pub note: Option<String>,
}
#[derive(Clone, Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct RouteLanding {
    /// The kept frame that binds the environment.
    pub frame: Vec<Segment>,
    pub environment: String,
    /// The environment frame id (mount occurrence) the environment writer gives the pad's SOC.
    pub mount: String,
    pub guid: String,
}
#[derive(Clone, Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct RouteDestination {
    pub frame: Vec<Segment>,
    /// The `StarMapObject` record GUID; it must be the frame placement's own `@starMapRecord`.
    pub record: String,
    pub marker_provenance: Provenance,
    pub note: String,
}
impl Route {
    pub fn parse(text: &str) -> Result<Route> {
        let route: Route = serde_json::from_str(text).context("parsing the route file")?;
        ensure!(!route.name.is_empty(), "the route has no name");
        for f in &route.frames {
            ensure!(!f.path.is_empty(), "a route frame without a path");
            let last = f.path.last().unwrap();
            match f.kind {
                FrameKind::System => bail!("the system frame is the route's root, not a listed frame"),
                FrameKind::Interior => {
                    ensure!(last.kind == SegmentKind::Entity, "interior {} must end at its gateway entity", path_id(&f.path));
                    ensure!(f.interior.is_some(), "interior {} names no interior class", path_id(&f.path));
                }
                _ => ensure!(f.interior.is_none(), "{} is not an interior", path_id(&f.path)),
            }
            for (i, s) in f.path.iter().enumerate() {
                ensure!(
                    s.kind == SegmentKind::Container || i + 1 == f.path.len(),
                    "{}: an entity segment ends a path",
                    path_id(&f.path)
                );
            }
        }
        Ok(route)
    }
}

/// What the extractor reads: socpak members and DataCore records. A session in production, maps in tests.
pub(crate) trait Source {
    /// The member `<base><suffix>` of the socpak at `socpak` (`<base>` is the socpak's file stem), any case.
    fn member(&self, socpak: &str, suffix: &str) -> Result<Vec<u8>>;
    fn record(&self, id: &str) -> Result<J>;
}
/// The socpak's file stem: members are `<stem>.xml`, `<stem>.soc`, `<stem>/…`.
fn stem(socpak: &str) -> Result<&str> {
    let file = socpak.rsplit(['/', '\\']).next().unwrap_or(socpak);
    let n = file.len().checked_sub(".socpak".len()).context("not a socpak")?;
    ensure!(file[n..].eq_ignore_ascii_case(".socpak"), "not a socpak: {socpak}");
    Ok(&file[..n])
}
struct Archive<'s> {
    session: &'s Session,
    last: RefCell<Option<(String, Rc<Vec<u8>>)>>,
}
impl Source for Archive<'_> {
    fn member(&self, socpak: &str, suffix: &str) -> Result<Vec<u8>> {
        let key = socpak.to_ascii_lowercase();
        let bytes = match &*self.last.borrow() {
            Some((k, b)) if *k == key => Some(b.clone()),
            _ => None,
        };
        let bytes = match bytes {
            Some(b) => b,
            None => {
                let b = Rc::new(self.session.p4k_read(socpak)?);
                *self.last.borrow_mut() = Some((key, b.clone()));
                b
            }
        };
        let zip = starbreaker_p4k::P4kArchive::from_bytes(&bytes)?;
        let want = format!("{}{suffix}", stem(socpak)?);
        let found: Vec<_> = zip
            .entries()
            .iter()
            .filter(|e| e.name.replace('\\', "/").eq_ignore_ascii_case(&want))
            .collect();
        match found.as_slice() {
            [e] => Ok(zip.read(e)?),
            [] => bail!("{socpak} has no member {want}"),
            _ => bail!("{socpak} has several members {want}"),
        }
    }
    fn record(&self, id: &str) -> Result<J> {
        self.session.datacore_record(id)
    }
}

/// Parse a manifest or metadata member as an XML tree.
fn xml(src: &dyn Source, socpak: &str, suffix: &str) -> Result<Element> {
    let what = format!("{socpak}::{}{suffix}", stem(socpak)?);
    Element::parse(&xml_text(src.member(socpak, suffix)?, &what)?).with_context(|| what)
}
fn child<'a>(e: &'a Element, tag: &'a str) -> Option<&'a Element> {
    e.children_named(tag).next()
}
fn attr<'a>(e: &'a Element, name: &str) -> Result<&'a str> {
    e.attr(name).with_context(|| format!("<{}> without @{name}", e.tag))
}
/// A container element's `ChildObjectContainers/Child` elements, in source order.
fn children(e: &Element) -> Vec<Element> {
    e.children_named("ChildObjectContainers").flat_map(|c| c.children_named("Child")).cloned().collect()
}
fn descendants<'a>(e: &'a Element, out: &mut Vec<&'a Element>) {
    for c in &e.children {
        out.push(c);
        descendants(c, out);
    }
}

// ---- Exact conversions -------------------------------------------------------------------------------------------

/// `Cry (x, y, z) → pack (y, x, z)`.
pub(crate) fn k<T: Copy>(v: [T; 3]) -> [T; 3] {
    [v[1], v[0], v[2]]
}
fn split3(text: &str) -> Result<[&str; 3]> {
    let parts: Vec<&str> = text.split(',').map(str::trim).collect();
    parts.try_into().map_err(|_| anyhow::anyhow!("expected three components: {text:?}"))
}
/// Each component of a decimal triple times `factor`, rounded once, in the Cry basis.
fn scaled3(text: &str, factor: i64) -> Result<[i64; 3]> {
    let mut out = [0; 3];
    for (o, s) in out.iter_mut().zip(split3(text)?) {
        *o = Raw::parse_decimal(s)?.scaled(factor).with_context(|| format!("{s} out of range"))?;
    }
    Ok(out)
}
/// An authored `@pos` as pack micrometres: exact decimal, half away from zero, then `K`.
pub(crate) fn position_um(text: &str) -> Result<[i64; 3]> {
    Ok(k(scaled3(text, 1_000_000)?))
}
/// An authored `(w, x, y, z)` quaternion as F4's `(x, y, z, w)` in the pack basis, before normalisation:
/// `[−y, −x, −z, w]` (`K R K⁻¹`).
pub(crate) fn pack_quat_f64(text: &str) -> Result<[f64; 4]> {
    let c: Vec<f64> = text.split(',').map(|v| v.trim().parse::<f64>()).collect::<Result<_, _>>()?;
    let [w, x, y, z]: [f64; 4] = c.try_into().map_err(|_| anyhow::anyhow!("expected four components: {text:?}"))?;
    Ok([-y, -x, -z, w])
}
/// An authored rotation as F4's canonical quaternion in the pack basis.
pub(crate) fn orientation(text: &str) -> Result<Quat> {
    Quat::normalise(pack_quat_f64(text)?).with_context(|| format!("degenerate rotation {text:?}"))
}
/// A rigid transform in its parent: pack micrometres and F4's quaternion.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) struct Rigid {
    pub t: [i64; 3],
    pub q: Quat,
}
impl Rigid {
    pub const IDENTITY: Rigid = Rigid { t: [0; 3], q: Quat::IDENTITY };
    /// `self ∘ other`: `other` maps C into B, `self` maps B into A; the result maps C into A.
    pub fn then(self, other: Rigid) -> Result<Rigid> {
        let r = self.q.matrix().rotate(other.t.map(i128::from));
        let mut t = [0; 3];
        for i in 0..3 {
            t[i] = i64::try_from(i128::from(self.t[i]) + r[i]).context("composed translation overflows")?;
        }
        Ok(Rigid { t, q: self.q.compose(other.q) })
    }
}
fn f32_raw(v: &J, what: &str) -> Result<Raw> {
    let x = v.as_f64().with_context(|| format!("{what}: not a number"))?;
    let f = x as f32;
    ensure!(f.is_finite() && f64::from(f) == x, "{what}: {x} is not a DataCore f32");
    Ok(Raw::F32 { bits: f.to_bits() })
}
fn raw_text(v: &RawValue) -> Result<Raw> {
    Raw::parse_decimal(v.get())
}

// ---- Placement navigation ----------------------------------------------------------------------------------------

/// One placement on a walk: a container child or a placed SOC entity, with its authored text.
#[derive(Clone, Debug)]
pub(crate) struct Placement {
    pub kind: SegmentKind,
    /// The source order among the parent's candidates (inline children first, then the child manifest's).
    pub index: usize,
    /// A container's `@name` (its socpak path); empty for an entity.
    pub socpak: String,
    pub guid: String,
    pub pos: String,
    pub rot: String,
    pub star_map_record: Option<String>,
    /// An entity's `EntityClassGUID`.
    pub class: Option<String>,
    /// Where it was read, for notes.
    pub source: String,
    /// A container's inline children (nested under it in the parent manifest).
    inline: Vec<Element>,
}
impl Placement {
    pub fn rigid(&self) -> Result<Rigid> {
        Ok(Rigid { t: position_um(&self.pos)?, q: orientation(&self.rot)? })
    }
}

struct Walker<'a> {
    src: &'a dyn Source,
    system: String,
    manifests: RefCell<BTreeMap<String, Rc<Element>>>,
    socs: RefCell<BTreeMap<String, Rc<Vec<Element>>>>,
}
impl<'a> Walker<'a> {
    fn new(src: &'a dyn Source, system: &str) -> Self {
        Walker { src, system: system.into(), manifests: Default::default(), socs: Default::default() }
    }
    /// The container's own manifest root (`<stem>.xml`).
    fn manifest(&self, socpak: &str) -> Result<Rc<Element>> {
        let key = socpak.to_ascii_lowercase();
        if let Some(m) = self.manifests.borrow().get(&key) {
            return Ok(m.clone());
        }
        let m = Rc::new(xml(self.src, socpak, ".xml")?);
        self.manifests.borrow_mut().insert(key, m.clone());
        Ok(m)
    }
    /// Every placed entity of the container's SOC (`<stem>.soc`, all CryXmlB chunks), in document order.
    fn entities(&self, socpak: &str) -> Result<Rc<Vec<Element>>> {
        let key = socpak.to_ascii_lowercase();
        if let Some(m) = self.socs.borrow().get(&key) {
            return Ok(m.clone());
        }
        let raw = self.src.member(socpak, ".soc")?;
        let starbreaker_chunks::ChunkFile::CrCh(chunks) = starbreaker_chunks::ChunkFile::from_bytes(&raw)? else {
            bail!("{socpak}: the SOC is not a CrCh chunk file");
        };
        let mut out = Vec::new();
        for chunk in chunks.chunks() {
            let payload = chunks.chunk_data(chunk);
            if !starbreaker_cryxml::is_cryxmlb(payload) {
                continue;
            }
            let doc = Element::parse(&starbreaker_cryxml::from_bytes(payload)?.to_string())?;
            let mut all = vec![&doc];
            descendants(&doc, &mut all);
            out.extend(all.into_iter().filter(|e| e.tag == "Entity" && e.attr("EntityCryGUID").is_some()).cloned());
        }
        let out = Rc::new(out);
        self.socs.borrow_mut().insert(key, out.clone());
        Ok(out)
    }
    /// The system root's segment: the root manifest's own `@name`.
    fn root_segment(&self) -> Result<Segment> {
        let root = self.manifest(&self.system)?;
        Ok(Segment::container(attr(&root, "name")?))
    }
    /// Follow `path` from the system root; one placement per segment.
    fn walk(&self, path: &[Segment]) -> Result<Vec<Placement>> {
        let mut socpak = self.system.clone();
        let mut inline: Vec<Element> = Vec::new();
        let mut out: Vec<Placement> = Vec::new();
        for (depth, seg) in path.iter().enumerate() {
            let at = || path_id(&path[..=depth]);
            match seg.kind {
                SegmentKind::Container => {
                    let manifest = self.manifest(&socpak)?;
                    let own = children(&manifest);
                    let candidates: Vec<&Element> = inline.iter().chain(own.iter()).collect();
                    let matches: Vec<(usize, &Element)> = candidates
                        .iter()
                        .enumerate()
                        .filter(|(_, c)| c.attr("entityName") == Some(seg.name.as_str()))
                        .map(|(i, c)| (i, *c))
                        .collect();
                    let [(index, c)] = matches.as_slice() else {
                        bail!("{}: {} children named {:?} under {socpak}, expected exactly one", at(), matches.len(), seg.name);
                    };
                    ensure!(seg.occurrence == 0, "{}: occurrence {} of a unique entityName", at(), seg.occurrence);
                    let name = attr(c, "name")?.to_owned();
                    let p = Placement {
                        kind: SegmentKind::Container,
                        index: *index,
                        guid: attr(c, "guid")?.to_owned(),
                        pos: attr(c, "pos")?.to_owned(),
                        rot: attr(c, "rot")?.to_owned(),
                        star_map_record: c.attr("starMapRecord").map(str::to_owned),
                        class: None,
                        source: format!(
                            "{}.xml ChildObjectContainers/Child[@entityName={}]",
                            stem(&socpak)?,
                            seg.name
                        ),
                        inline: children(c),
                        socpak: name.clone(),
                    };
                    inline = p.inline.clone();
                    socpak = name;
                    out.push(p);
                }
                SegmentKind::Entity => {
                    ensure!(depth + 1 == path.len(), "{}: an entity segment ends a path", at());
                    let entities = self.entities(&socpak)?;
                    let matches: Vec<(usize, &Element)> = entities
                        .iter()
                        .enumerate()
                        .filter(|(_, e)| e.attr("EntityCryGUID").is_some_and(|g| g.eq_ignore_ascii_case(&seg.name)))
                        .collect();
                    let [(index, e)] = matches.as_slice() else {
                        bail!("{}: {} entities {} in {socpak}, expected exactly one", at(), matches.len(), seg.name);
                    };
                    ensure!(seg.occurrence == 0, "{}: occurrence {} of a unique entity GUID", at(), seg.occurrence);
                    out.push(Placement {
                        kind: SegmentKind::Entity,
                        index: *index,
                        socpak: String::new(),
                        guid: attr(e, "EntityCryGUID")?.to_owned(),
                        pos: e.attr("Pos").unwrap_or("0,0,0").to_owned(),
                        rot: e.attr("Rotate").unwrap_or("1,0,0,0").to_owned(),
                        star_map_record: None,
                        class: e.attr("EntityClassGUID").map(str::to_owned),
                        source: format!("{}.soc Entity[@EntityCryGUID={}]", stem(&socpak)?, seg.name),
                        inline: Vec::new(),
                    });
                }
            }
        }
        Ok(out)
    }
}

// ---- Extraction --------------------------------------------------------------------------------------------------

/// The provenance-note table, deduplicated.
#[derive(Default)]
struct Notes(Vec<String>);
impl Notes {
    fn add(&mut self, text: impl Into<String>) -> u16 {
        let text = text.into();
        if let Some(i) = self.0.iter().position(|n| *n == text) {
            return i as u16;
        }
        self.0.push(text);
        (self.0.len() - 1) as u16
    }
}

/// A frame's kind and its provenance (WP-F3 §2): the route states it; the `StarMapObjectType` the placement's map
/// record references confirms it (Sourced), is absent from the table (Declared), or contradicts it (an error).
pub(crate) fn resolve_kind(
    stated: FrameKind,
    type_guid: Option<&str>,
    table: &BTreeMap<String, FrameKind>,
) -> Result<Provenance> {
    let mapped = type_guid.and_then(|t| table.iter().find(|(g, _)| g.eq_ignore_ascii_case(t)).map(|(_, k)| *k));
    match mapped {
        Some(k) if k == stated => Ok(Provenance::Sourced),
        Some(k) => bail!("the map type {} identifies {k:?}, but the route states {stated:?}", type_guid.unwrap()),
        None => Ok(Provenance::Declared),
    }
}
/// The pad id the environment writer gives a landing area: `<mount>/<EntityCryGUID>`.
pub(crate) fn landing_area(frame: u32, route: &RouteLanding, docking: Vec<Recorded>) -> LandingArea {
    LandingArea {
        frame,
        environment: route.environment.clone(),
        mount: route.mount.clone(),
        guid: route.guid.clone(),
        pad: format!("{}/{}", route.mount, route.guid),
        docking,
    }
}
fn same_container(a: &str, b: &str) -> bool {
    let norm = |s: &str| {
        let s = s.trim().replace('\\', "/").to_ascii_lowercase();
        s.strip_prefix("data/").map(str::to_owned).unwrap_or(s)
    };
    norm(a) == norm(b)
}
/// A container manifest's authored physics grid (`PhysicsGrid` and its `PhysicsGridPart`), if it has one.
fn manifest_grid(root: &Element, id: &str, what: &str, notes: &mut Notes) -> Result<Option<Grid>> {
    let Some(grid) = child(root, "PhysicsGrid") else {
        ensure!(child(root, "PhysicsGridPart").is_none(), "{what}: a grid part without a PhysicsGrid");
        return Ok(None);
    };
    let part = child(root, "PhysicsGridPart").with_context(|| format!("{what}: PhysicsGrid without a part"))?;
    let shape = attr(part, "shape")?;
    let aabb = child(part, "AABB").with_context(|| format!("{what}: grid part without an AABB"));
    let (extent, provenance, note) = match shape {
        "sphere" => {
            let max = scaled3(attr(aabb?, "max")?, 1_000_000)?;
            ensure!(max[0] == max[1] && max[1] == max[2], "{what}: a sphere part with an unequal AABB max");
            (
                Extent::Sphere { radius_um: max[0] },
                Provenance::Sourced,
                format!(
                    "{what} PhysicsGridPart shape=sphere: radius = the AABB max about the origin ({CLIENT} sub_1429002e0)"
                ),
            )
        }
        "box" => {
            let a = aabb?;
            let (min, max) = (k(scaled3(attr(a, "min")?, 1_000_000)?), k(scaled3(attr(a, "max")?, 1_000_000)?));
            (
                Extent::Box { min_um: min, max_um: max },
                Provenance::Sourced,
                format!("{what} PhysicsGridPart shape=box: the AABB ({CLIENT} sub_1429002e0)"),
            )
        }
        "visarea" => (
            Extent::WholeFrame,
            Provenance::Declared,
            format!(
                "{what} PhysicsGridPart shape=visarea: declared WholeFrame; an instanced interior is its own frame, so \
                 frame membership approximates its vis-area; the AABB, minBounds/maxBounds and gridRadius are not used \
                 (WP-F3 §2)"
            ),
        ),
        other => bail!("{what}: grid part shape {other:?} has no extent rule"),
    };
    let inherit = match attr(grid, "inheritGravity")? {
        "1" => true,
        "0" => false,
        v => bail!("{what}: inheritGravity {v:?}"),
    };
    Ok(Some(Grid {
        id: id.to_owned(),
        gravity_um_s2: k(scaled3(attr(grid, "gravity")?, 1_000_000)?),
        inherit_gravity: inherit,
        extent,
        extent_provenance: provenance,
        note: notes.add(note),
    }))
}

/// Hurston-like body records: the ALE's general and atmosphere blocks, read by path as exact number text.
#[derive(Deserialize)]
struct Ale {
    #[serde(rename = "GUID")]
    guid: String,
    data: AleData,
}
#[derive(Deserialize)]
struct AleData {
    #[serde(rename = "General")]
    general: AleGeneral,
    #[serde(rename = "atmoParams")]
    atmo: AleAtmo,
}
#[derive(Deserialize)]
struct AleGeneral {
    #[serde(rename = "fRotationSpeed")]
    rotation: Box<RawValue>,
    #[serde(rename = "tSphere")]
    sphere: AleSphere,
}
#[derive(Deserialize)]
struct AleSphere {
    #[serde(rename = "fPlanetTerrainRadius")]
    radius: Box<RawValue>,
    #[serde(rename = "physProperties")]
    phys: AlePhys,
}
#[derive(Deserialize)]
struct AlePhys {
    #[serde(rename = "fGravity")]
    gravity: Box<RawValue>,
    #[serde(rename = "fGravityDecayAltitude")]
    decay: Box<RawValue>,
    #[serde(rename = "fInteriorGridRadius")]
    grid_radius: Box<RawValue>,
}
#[derive(Deserialize)]
struct AleAtmo {
    #[serde(rename = "General")]
    general: AleAtmoGeneral,
    #[serde(rename = "Rayleigh")]
    rayleigh: AleScale,
    #[serde(rename = "Mie")]
    mie: AleScale,
}
#[derive(Deserialize)]
struct AleAtmoGeneral {
    #[serde(rename = "AtmoHeight")]
    height: Box<RawValue>,
}
#[derive(Deserialize)]
struct AleScale {
    #[serde(rename = "HeightScale")]
    height_scale: Box<RawValue>,
}
/// The ALE's JSON chunk, found by content (a CrCh chunk whose payload is a JSON object).
fn ale(bytes: &[u8], what: &str) -> Result<Ale> {
    let starbreaker_chunks::ChunkFile::CrCh(chunks) = starbreaker_chunks::ChunkFile::from_bytes(bytes)? else {
        bail!("{what}: not a CrCh chunk file");
    };
    let mut found = None;
    for chunk in chunks.chunks() {
        let payload = chunks.chunk_data(chunk);
        let text = std::str::from_utf8(payload).ok().map(|t| t.trim_start_matches('\u{feff}').trim_end_matches('\0'));
        let Some(text) = text.filter(|t| t.trim_start().starts_with('{')) else { continue };
        ensure!(found.is_none(), "{what}: several JSON chunks");
        found = Some(serde_json::from_str::<Ale>(text).with_context(|| format!("{what}: the JSON chunk"))?);
    }
    found.with_context(|| format!("{what}: no JSON chunk"))
}

struct Extractor<'a> {
    src: &'a dyn Source,
    walker: Walker<'a>,
    notes: Notes,
}
/// A kept frame while it is built: its route entry, its placements and its sort key.
struct Kept<'r> {
    route: Option<&'r RouteFrame>,
    path: Vec<Segment>,
    steps: Vec<Placement>,
    key: Vec<usize>,
}

impl Extractor<'_> {
    fn record_name(&self, j: &J) -> String {
        j["__record_name"].as_str().unwrap_or_default().to_owned()
    }
    /// The body a body frame carries, from its socpak's ALE, pivot and manifest.
    fn body(&mut self, frame: u32, socpak: &str) -> Result<(Body, Grid)> {
        let st = stem(socpak)?.to_owned();
        let ale_path = format!("{st}.ale");
        let a = ale(&self.src.member(socpak, ".ale")?, &ale_path)?;
        let pivot = xml(self.src, socpak, "/pivot.entxml")?;
        ensure!(
            attr(&pivot, "EntityCryGUID")?.eq_ignore_ascii_case(&a.guid),
            "{st}: the pivot entity is not the ALE's {}",
            a.guid
        );
        let manifest = self.walker.manifest(socpak)?;
        let exposed: Vec<&Element> = manifest
            .children_named("ExposedEntities")
            .flat_map(|e| e.children_named("Entity"))
            .filter(|e| e.attr("guid").is_some_and(|g| g.eq_ignore_ascii_case(&a.guid)))
            .collect();
        let [exposed] = exposed.as_slice() else { bail!("{st}.xml: the body entity {} is not exposed once", a.guid) };
        // planetAxis in the body's Cry frame, ppm, mapped by K like any direction (WP-F3 §5.1).
        let axis = k(scaled3(attr(exposed, "planetAxis")?, 1_000_000)?);
        let spin_axis = {
            let mut s = [0i32; 3];
            for i in 0..3 {
                s[i] = i32::try_from(axis[i]).context("spin axis out of range")?;
            }
            s
        };

        let general = &a.data.general;
        let phys = &general.sphere.phys;
        let ale_note = |field: &str| format!("{ale_path} data.General.{field}");
        let rotation_note = self.notes.add(format!(
            "{}: hours per revolution, the client's own field description (time for a full planet rotation in hours; \
             {CLIENT} sub_1406878d0, the ALE General serializer); degrees per second (a 145 s period at 2.48) rejected",
            ale_note("fRotationSpeed")
        ));
        let rotation_period = Interpreted::new(
            Field::RotationPeriod,
            raw_text(&general.rotation)?,
            Model::HoursPerRevolution,
            Provenance::Sourced,
            rotation_note,
        )?;
        let phase_note = self.notes.add(
            "declared: rotation phase 0 µdeg about spin_axis at universe tick 0; the client's runtime consumer of the \
             rotation (its epoch) was not traced"
                .to_string(),
        );
        let rotation_phase_at_epoch = Interpreted {
            raw: None,
            model: Model::DeclaredConstant,
            si: 0,
            provenance: Provenance::Declared,
            note: phase_note,
        };
        let gravity_note = self.notes.add(format!(
            "{}: declared m/s² (unit inferred by N7; the client labels the field gravity, {CLIENT} sub_140639170)",
            ale_note("tSphere.physProperties.fGravity")
        ));
        let surface_gravity = Interpreted::new(
            Field::SurfaceGravity,
            raw_text(&phys.gravity)?,
            Model::MetresPerSecondSquared,
            Provenance::Declared,
            gravity_note,
        )?;
        let decay_note = self.notes.add(format!(
            "{}: declared metres; gravity is constant up to this altitude, then decays (Gravity Decay Start, {CLIENT} \
             sub_140639170); the decay law is F5's",
            ale_note("tSphere.physProperties.fGravityDecayAltitude")
        ));
        let gravity_decay_altitude = Interpreted::new(
            Field::GravityDecayAltitude,
            raw_text(&phys.decay)?,
            Model::Metres,
            Provenance::Declared,
            decay_note,
        )?;
        let terrain_radius_um = raw_text(&general.sphere.radius)?.scaled(1_000_000).context("terrain radius out of range")?;

        // The atmosphere: the pivot's state and composition records.
        let container = pivot
            .children_named("PropertiesDataCore")
            .flat_map(|p| p.children_named("EntityComponentAtmosphereContainer"))
            .next()
            .with_context(|| format!("{st}: the pivot has no atmosphere container"))?;
        let template = attr(child(container, "state").context("atmosphere without state")?, "stateTemplate")?;
        let state = self.src.record(template)?;
        let state_name = self.record_name(&state);
        let pressure_note = self.notes.add(format!(
            "{state_name} state.pressure (f32): declared Atmospheres (101,325 Pa); room states use 1.0 for habitable, \
             ruling out Pa and kPa; bar is 1.3 % away and the data cannot tell them apart; the client registers the \
             field without a unit ({CLIENT} sub_141defd00)"
        ));
        let surface_pressure = Interpreted::new(
            Field::SurfacePressure,
            f32_raw(&state["state"]["pressure"], "pressure")?,
            Model::Atmospheres,
            Provenance::Declared,
            pressure_note,
        )?;
        let mut atmosphere = Vec::new();
        for field in ["temperature", "humidity"] {
            atmosphere.push(Recorded {
                path: format!("{state_name} state.{field}"),
                raw: f32_raw(&state["state"][field], field)?,
            });
        }
        let composition_id = attr(
            child(container, "atmosphericComposition").context("atmosphere without composition")?,
            "compositionRecord",
        )?;
        let composition = self.src.record(composition_id)?;
        let composition_name = self.record_name(&composition);
        let gases = composition["composition"]["gases"].as_array().context("composition without gases")?;
        for (i, g) in gases.iter().enumerate() {
            let gas = g["gasParams"].as_str().context("gas without gasParams")?;
            let gas_name = self.record_name(&self.src.record(gas)?);
            atmosphere.push(Recorded {
                path: format!("{composition_name} composition.gases[{i}].parts ({gas_name})"),
                raw: f32_raw(&g["parts"], "gas parts")?,
            });
        }
        let atmo = &a.data.atmo;
        for (path, v) in [
            ("data.atmoParams.General.AtmoHeight", &atmo.general.height),
            ("data.atmoParams.Rayleigh.HeightScale", &atmo.rayleigh.height_scale),
            ("data.atmoParams.Mie.HeightScale", &atmo.mie.height_scale),
        ] {
            atmosphere.push(Recorded { path: format!("{ale_path} {path} (km, {CLIENT} sub_1406863d0)"), raw: raw_text(v)? });
        }

        // The body grid: no PhysicsGrid element is authored; the ALE's interior grid radius, as a sphere.
        let grid_note = self.notes.add(format!(
            "{}: the body's interior grid radius; no PhysicsGrid is authored, so its extent is a declared sphere about \
             the body origin",
            ale_note("tSphere.physProperties.fInteriorGridRadius")
        ));
        let grid = Grid {
            id: a.guid.clone(),
            gravity_um_s2: [0; 3],
            inherit_gravity: false,
            extent: Extent::Sphere {
                radius_um: raw_text(&phys.grid_radius)?.scaled(1_000_000).context("grid radius out of range")?,
            },
            extent_provenance: Provenance::Declared,
            note: grid_note,
        };
        Ok((
            Body {
                frame,
                terrain_radius_um,
                surface_gravity,
                gravity_decay_altitude,
                surface_pressure,
                atmosphere,
                spin_axis,
                rotation_period,
                rotation_phase_at_epoch,
            },
            grid,
        ))
    }
}

/// Extract the route's world from a session's archive.
pub fn export_world(session: &Session, route: &Route) -> Result<uc_pack::Bundle> {
    let src = Archive { session, last: RefCell::new(None) };
    let world = extract(&src, route)?;
    Ok(uc_pack::Bundle { sections: vec![uc_pack::Section { id: route.name.clone(), body: uc_pack::Body::World(world) }] })
}

/// The rules' cross-section validation of a merged bundle (WP-F3 §6, run by `sim-pack-merge`): with a `world`
/// section, every environment it names is present and bound once, and every landing area's pad exists once as a
/// `Pad` pose of its frame's environment. Returns the number of content frames the bundle defines.
pub fn check_bundle(bundle: &uc_pack::Bundle) -> Result<usize> {
    let frames = uc_rules::content::bundle_frames(bundle).map_err(|e| anyhow::anyhow!(e))?;
    Ok(frames.len())
}

pub(crate) fn extract(src: &dyn Source, route: &Route) -> Result<World> {
    let mut x = Extractor { src, walker: Walker::new(src, &route.system), notes: Notes::default() };
    let root = x.walker.root_segment()?;

    // Walk every kept frame, then order them depth first, children in source order.
    let mut kept = vec![Kept { route: None, path: vec![root.clone()], steps: vec![], key: vec![] }];
    for rf in &route.frames {
        let steps = x.walker.walk(&rf.path).with_context(|| path_id(&rf.path))?;
        let last = steps.last().unwrap();
        ensure!(
            last.guid.eq_ignore_ascii_case(&rf.guid),
            "{}: GUID {} is not the pinned {}",
            path_id(&rf.path),
            last.guid,
            rf.guid
        );
        if let Some(r) = &rf.star_map_record {
            ensure!(
                last.star_map_record.as_deref().is_some_and(|s| s.eq_ignore_ascii_case(r)),
                "{}: starMapRecord {:?} is not the pinned {r}",
                path_id(&rf.path),
                last.star_map_record
            );
        }
        let mut path = vec![root.clone()];
        path.extend(rf.path.iter().cloned());
        let key = steps.iter().map(|s| s.index).collect();
        kept.push(Kept { route: Some(rf), path, steps, key });
    }
    kept.sort_by(|a, b| a.key.cmp(&b.key));
    for w in kept.windows(2) {
        ensure!(w[0].key != w[1].key, "the route lists {} twice", path_id(&w[1].path));
    }

    let mut frames: Vec<Frame> = Vec::new();
    let mut bodies = Vec::new();
    let root_note = x.notes.add(format!("the route's root container {} (identity)", route.system));
    let root_manifest = x.walker.manifest(&route.system)?;
    let root_grid = manifest_grid(&root_manifest, "", &format!("{}.xml", stem(&route.system)?), &mut x.notes)?;
    frames.push(Frame {
        path: kept[0].path.clone(),
        guid: String::new(),
        parent: None,
        translation_um: [0; 3],
        orientation: Quat::IDENTITY.0,
        kind: FrameKind::System,
        kind_provenance: Provenance::Sourced,
        environment: None,
        link: Link { factors: vec![Provenance::Sourced], note: root_note },
        grid: root_grid,
    });
    for (i, f) in kept.iter().enumerate().skip(1) {
        let rf = f.route.unwrap();
        let what = path_id(&f.path);
        // The nearest kept ancestor (a proper prefix of the key).
        let parent = (0..i)
            .rev()
            .find(|&j| kept[j].key.len() < f.key.len() && f.key.starts_with(&kept[j].key))
            .context("no parent")?;
        let from = kept[parent].steps.len();
        let mut link = Rigid::IDENTITY;
        let mut factors = Vec::new();
        let mut sources = Vec::new();
        for (n, s) in f.steps[from..].iter().enumerate() {
            let r = s.rigid().with_context(|| format!("{what}: {}", s.source))?;
            link = if n == 0 { r } else { link.then(r)? };
            factors.push(Provenance::Sourced);
            sources.push(match s.kind {
                SegmentKind::Container => format!("{} @pos/@rot", s.source),
                SegmentKind::Entity => format!("{} @Pos/@Rotate", s.source),
            });
        }
        let last = f.steps.last().unwrap();
        let star_map = match &last.star_map_record {
            Some(id) => Some(x.src.record(id)?),
            None => None,
        };
        let mut grid;
        let (kind_provenance, environment) = match rf.kind {
            FrameKind::Interior => {
                // The join: the gateway class's instanced-interior component names the interior class.
                let class = last.class.as_deref().with_context(|| format!("{what}: the gateway has no class"))?;
                let gateway = x.src.record(class)?;
                let joins: Vec<&J> = gateway["Components"]
                    .as_array()
                    .map(|c| c.iter().filter(|c| c["__type"] == "SInstancedInteriorGatewayParams").collect())
                    .unwrap_or_default();
                let [join] = joins.as_slice() else {
                    bail!("{what}: the gateway class has {} instanced-interior joins, expected one", joins.len());
                };
                let instance = join["instance"].as_str().context("join without instance")?;
                let wanted = rf.interior.as_deref().unwrap();
                ensure!(
                    instance.eq_ignore_ascii_case(wanted),
                    "{what}: the gateway joins {instance}, not the route's interior {wanted}"
                );
                let interior = x.src.record(instance)?;
                let containers: Vec<&str> = interior["Components"]
                    .as_array()
                    .map(|c| {
                        c.iter()
                            .filter(|c| c["__type"] == "SObjectContainerComponentParams")
                            .filter_map(|c| c["objectContainer"].as_str())
                            .collect()
                    })
                    .unwrap_or_default();
                let [container] = containers.as_slice() else {
                    bail!("{what}: the interior record has {} object containers", containers.len());
                };
                let env = rf.environment.as_deref().with_context(|| format!("{what}: an interior binds its environment"))?;
                ensure!(
                    same_container(container, env),
                    "{what}: the interior's container {container} is not the route's environment {env}"
                );
                factors.push(Provenance::Declared);
                sources.push(format!(
                    "T(gateway←interior) {} ({}): the declared identity, the interior's origin at the gateway entity's \
                     pose; no join transform exists in the gateway class, the interior record or the instance manifests",
                    x.record_name(&interior),
                    instance
                ));
                let manifest = x.walker.manifest(env)?;
                grid = manifest_grid(&manifest, instance, &format!("{}.xml", stem(env)?), &mut x.notes)?;
                (Provenance::Sourced, Some(env.to_owned()))
            }
            kind => {
                let type_guid = star_map.as_ref().and_then(|r| r["type"].as_str());
                let p = resolve_kind(kind, type_guid, &route.kind_types).with_context(|| what.clone())?;
                if let Some(env) = &rf.environment {
                    ensure!(
                        same_container(&last.socpak, env),
                        "{what}: the placement's container {} is not the route's environment {env}",
                        last.socpak
                    );
                }
                let manifest = x.walker.manifest(&last.socpak)?;
                grid = manifest_grid(&manifest, &last.guid, &format!("{}.xml", stem(&last.socpak)?), &mut x.notes)?;
                (p, rf.environment.clone())
            }
        };
        if rf.kind == FrameKind::Body {
            let (body, body_grid) = x.body(frames.len() as u32, &last.socpak).with_context(|| what.clone())?;
            ensure!(grid.is_none(), "{what}: a body with an authored PhysicsGrid has no extent rule yet");
            grid = Some(body_grid);
            bodies.push(body);
        }
        if let Some(n) = &rf.note {
            sources.push(n.clone());
        }
        let note = x.notes.add(sources.join("; "));
        frames.push(Frame {
            path: f.path.clone(),
            guid: last.guid.clone(),
            parent: Some(parent as u32),
            translation_um: link.t,
            orientation: link.q.0,
            kind: rf.kind,
            kind_provenance,
            environment,
            link: Link { factors, note },
            grid,
        });
    }

    let frame_of = |path: &[Segment]| -> Result<u32> {
        let mut full = vec![root.clone()];
        full.extend(path.iter().cloned());
        frames
            .iter()
            .position(|f| f.path == full)
            .map(|i| i as u32)
            .with_context(|| format!("{} is not a kept frame", path_id(path)))
    };

    let mut landing_areas = Vec::new();
    for l in &route.landing_areas {
        let frame = frame_of(&l.frame)?;
        let f = &frames[frame as usize];
        ensure!(
            f.environment.as_deref() == Some(l.environment.as_str()),
            "landing area {}: its frame does not bind {}",
            l.guid,
            l.environment
        );
        ensure!(
            l.mount.starts_with("interior/") && !l.mount.contains("//"),
            "landing area {}: mount {} is not an environment frame id",
            l.guid,
            l.mount
        );
        let entities = x.walker.entities(&l.environment)?;
        let found = entities
            .iter()
            .filter(|e| {
                e.attr("EntityClass") == Some("LandingArea")
                    && e.attr("EntityCryGUID").is_some_and(|g| g.eq_ignore_ascii_case(&l.guid))
            })
            .count();
        ensure!(found == 1, "landing area {}: {found} LandingArea entities in {}", l.guid, l.environment);
        let meta = xml(x.src, &l.environment, "/metadata/landingarea.xml")?;
        let entries: Vec<&Element> = meta
            .children_named("Entity")
            .filter(|e| e.attr("CryGUID").is_some_and(|g| g.eq_ignore_ascii_case(&l.guid)))
            .collect();
        let [entry] = entries.as_slice() else { bail!("landing area {}: not once in landingarea.xml", l.guid) };
        let base = format!("{}/metadata/landingarea.xml Entity[@CryGUID={}]", stem(&l.environment)?, l.guid);
        let mut docking = Vec::new();
        for (name, value) in &entry.attrs {
            if name == "Name" || name == "CryGUID" {
                continue;
            }
            docking.push(Recorded {
                path: format!("{base}/@{name}"),
                raw: Raw::parse_decimal(value).with_context(|| format!("{base}/@{name}: {value:?}"))?,
            });
        }
        landing_areas.push(landing_area(frame, l, docking));
    }

    let mut destinations = Vec::new();
    for d in &route.destinations {
        let frame = frame_of(&d.frame)?;
        let k = &kept[frame as usize];
        let own = k.steps.last().and_then(|s| s.star_map_record.as_deref());
        ensure!(
            own.is_some_and(|o| o.eq_ignore_ascii_case(&d.record)),
            "destination {}: not the frame's own map record {own:?}",
            d.record
        );
        let r = x.src.record(&d.record)?;
        let name = x.record_name(&r);
        let q = &r["quantumTravelData"];
        let um = |field: &str| -> Result<i64> {
            f32_raw(&q[field], field)?.scaled(1_000_000).with_context(|| format!("{name} {field} out of range"))
        };
        let note = x.notes.add(format!(
            "{name} quantumTravelData (f32 metres): adoption, arrival and obstruction radii and the arrival point \
             detection offset; marker at the frame origin: {}",
            d.note
        ));
        destinations.push(Destination {
            frame,
            marker_um: [0; 3],
            marker_provenance: d.marker_provenance,
            record: name.clone(),
            record_guid: d.record.clone(),
            adoption_radius_um: um("adoptionRadius")?,
            arrival_radius_um: um("arrivalRadius")?,
            obstruction_radius_um: um("obstructionRadius")?,
            detection_offset_um: um("arrivalPointDetectionOffset")?,
            note,
        });
    }

    Ok(World { frames, collapsed: vec![], bodies, landing_areas, destinations, notes: x.notes.0 })
}

#[cfg(test)]
#[path = "world_pack_tests.rs"]
mod tests;
