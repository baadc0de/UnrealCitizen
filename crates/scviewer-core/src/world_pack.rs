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
use crate::archive::xml_text;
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
use uc_pack::terrain::{Projection, Terrain};
use uc_rules::flight::Quat;
use uc_rules::placement::{self, Step};
use uc_world_walk::{
    Element, Placement, Tree, Walker, attr, child, children, soc_all_entities, soc_entities, stem,
};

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
    /// Body frames (paths below the system root) whose elevation map `world-pack --terrain` adds (WP-F3 §3, PR 2).
    #[serde(default)]
    pub terrain: Vec<Vec<Segment>>,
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
    /// Free text appended to the destination's note. The marker and its provenance are the extractor's, from the
    /// evidence (a record placed on the frame itself, its map type not on its parent's surface); the route cannot claim
    /// them.
    #[serde(default)]
    pub note: Option<String>,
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
        for t in &route.terrain {
            ensure!(
                !t.is_empty() && t.iter().all(|s| s.kind == SegmentKind::Container),
                "terrain {}: a body is a container path",
                path_id(t)
            );
        }
        Ok(route)
    }
}

/// What the extractor reads: socpak members, the environment writer's mount hierarchy and DataCore records. A session
/// in production, maps in tests.
pub(crate) trait Source: Tree {
    /// The member `<stem><suffix>` of the socpak at `socpak` (`<stem>` is the socpak's file stem), any case.
    fn member(&self, socpak: &str, suffix: &str) -> Result<Vec<u8>>;
    /// Whether the socpak has exactly one member `<stem><suffix>` (several is an error).
    fn has_member(&self, socpak: &str, suffix: &str) -> Result<bool>;
    /// The socpak's mounts as the environment writer walks them (`starbreaker_3d::inspect_socpak_hierarchy`, depth
    /// first): each node's name and socpak path. Node `i` is the writer's frame `interior/<i>:<name>`.
    fn hierarchy(&self, socpak: &str) -> Result<Vec<(String, String)>>;
    fn record(&self, id: &str) -> Result<J>;
    /// An archive file by its path (`Data/…`, either slash style, any case).
    fn file(&self, path: &str) -> Result<Vec<u8>>;
}
struct Archive<'s> {
    session: &'s Session,
    last: RefCell<Option<(String, Rc<Vec<u8>>)>>,
}
impl Archive<'_> {
    fn bytes(&self, socpak: &str) -> Result<Rc<Vec<u8>>> {
        let key = socpak.to_ascii_lowercase();
        if let Some((k, b)) = &*self.last.borrow()
            && *k == key
        {
            return Ok(b.clone());
        }
        let b = Rc::new(self.session.p4k_read(socpak)?);
        *self.last.borrow_mut() = Some((key, b.clone()));
        Ok(b)
    }
}
impl Source for Archive<'_> {
    fn member(&self, socpak: &str, suffix: &str) -> Result<Vec<u8>> {
        let bytes = self.bytes(socpak)?;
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
    fn has_member(&self, socpak: &str, suffix: &str) -> Result<bool> {
        let bytes = self.bytes(socpak)?;
        let zip = starbreaker_p4k::P4kArchive::from_bytes(&bytes)?;
        let want = format!("{}{suffix}", stem(socpak)?);
        match zip.entries().iter().filter(|e| e.name.replace('\\', "/").eq_ignore_ascii_case(&want)).count() {
            0 => Ok(false),
            1 => Ok(true),
            _ => bail!("{socpak} has several members {want}"),
        }
    }
    fn hierarchy(&self, socpak: &str) -> Result<Vec<(String, String)>> {
        let tree = starbreaker_3d::inspect_socpak_hierarchy(&self.session.loaded()?.p4k, socpak)?;
        // The writer's order (`sim_pack::metadata::pads`): a stack, children pushed in reverse, so depth first.
        let mut stack = vec![tree];
        let mut out = Vec::new();
        while let Some(node) = stack.pop() {
            out.push((node.name, node.path));
            stack.extend(node.children.into_iter().rev());
        }
        Ok(out)
    }
    fn record(&self, id: &str) -> Result<J> {
        self.session.datacore_record(id)
    }
    fn file(&self, path: &str) -> Result<Vec<u8>> {
        self.session.p4k_read(path)
    }
}
impl Tree for Archive<'_> {
    fn manifest_text(&self, socpak: &str) -> Result<String> {
        xml_text(self.member(socpak, ".xml")?, &format!("{socpak}::{}.xml", stem(socpak)?))
    }
    fn socs(&self, socpak: &str) -> Result<Vec<(String, Vec<String>)>> {
        let bytes = self.bytes(socpak)?;
        let zip = starbreaker_p4k::P4kArchive::from_bytes(&bytes)?;
        let mut out = Vec::new();
        for e in zip.entries().iter().filter(|e| e.name.to_ascii_lowercase().ends_with(".soc")) {
            let raw = zip.read(e)?;
            let starbreaker_chunks::ChunkFile::CrCh(chunks) = starbreaker_chunks::ChunkFile::from_bytes(&raw)? else {
                continue;
            };
            let mut texts = Vec::new();
            for chunk in chunks.chunks() {
                let payload = chunks.chunk_data(chunk);
                if starbreaker_cryxml::is_cryxmlb(payload) {
                    texts.push(starbreaker_cryxml::from_bytes(payload)?.to_string());
                }
            }
            out.push((e.name.replace('\\', "/"), texts));
        }
        Ok(out)
    }
}

/// Parse a manifest or metadata member as an XML tree.
fn xml(src: &dyn Source, socpak: &str, suffix: &str) -> Result<Element> {
    let what = format!("{socpak}::{}{suffix}", stem(socpak)?);
    Element::parse(&xml_text(src.member(socpak, suffix)?, &what)?).with_context(|| what)
}
/// An entity element and its descendants, not descending into nested `Entity` elements.
fn own_elements(e: &Element) -> Vec<&Element> {
    let mut out = vec![e];
    let mut i = 0;
    while i < out.len() {
        let n = out[i];
        out.extend(n.children.iter().filter(|c| c.tag != "Entity"));
        i += 1;
    }
    out
}
// ---- Exact conversions: the shared seam (`uc_rules::placement`) ---------------------------------------------------

fn seam<T>(r: std::result::Result<T, String>) -> Result<T> {
    r.map_err(anyhow::Error::msg)
}
pub(crate) use placement::k;
fn scaled3(text: &str, factor: i64) -> Result<[i64; 3]> {
    seam(placement::scaled3(text, factor))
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
/// The pad id the environment writer gives a landing area: `<mount>/<EntityCryGUID>`, from the writer's own mount id
/// and the GUID as authored (never the route's spelling).
pub(crate) fn landing_area(frame: u32, environment: &str, mount: &str, guid: &str, docking: Vec<Recorded>) -> LandingArea {
    LandingArea {
        frame,
        environment: environment.to_owned(),
        mount: mount.to_owned(),
        guid: guid.to_owned(),
        pad: format!("{mount}/{guid}"),
        docking,
    }
}
pub(crate) fn same_container(a: &str, b: &str) -> bool {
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
    // Terrain-only fields (review r1): a world export never needs them; `extract_terrain` requires them.
    #[serde(rename = "fNegativeOffsetWorld", default)]
    negative_offset: Option<Box<RawValue>>,
    #[serde(rename = "fScaleH", default)]
    scale_h: Option<Box<RawValue>>,
    /// The terrain material's archive path, without `Data/`.
    #[serde(rename = "sMaterialTerrainPlanet", default)]
    material: Option<String>,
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
        // WP-F5 §3.2: the client's body law combines the terrain radius, the decay altitude and AtmoHeight × 1,000 as
        // metres and returns fGravity as an acceleration, which settles these units.
        let law = format!(
            "{CLIENT} sub_142713e00, sub_14667f2f0, sub_14665de20, class_148c4ab80__vf5 (the body gravity law, WP-F5 §3.2)"
        );
        let gravity_note = self.notes.add(format!(
            "{}: m/s², sourced: the client's body gravity law returns it as an acceleration ({law})",
            ale_note("tSphere.physProperties.fGravity")
        ));
        let surface_gravity = Interpreted::new(
            Field::SurfaceGravity,
            raw_text(&phys.gravity)?,
            Model::MetresPerSecondSquared,
            Provenance::Sourced,
            gravity_note,
        )?;
        let decay_note = self.notes.add(format!(
            "{}: metres, sourced: full gravity to R + this altitude, then the squared falloff to R_out ({law})",
            ale_note("tSphere.physProperties.fGravityDecayAltitude")
        ));
        let gravity_decay_altitude = Interpreted::new(
            Field::GravityDecayAltitude,
            raw_text(&phys.decay)?,
            Model::Metres,
            Provenance::Sourced,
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
            "{state_name} state.pressure (f32): Atmospheres (101,325 Pa), sourced: the client converts the template's \
             pressure as atmospheres ({CLIENT} sub_143e71390; WP-F5 §4.2)"
        ));
        let surface_pressure = Interpreted::new(
            Field::SurfacePressure,
            f32_raw(&state["state"]["pressure"], "pressure")?,
            Model::Atmospheres,
            Provenance::Sourced,
            pressure_note,
        )?;
        let temperature_note = self.notes.add(format!(
            "{state_name} state.temperature (f32): Kelvin, sourced: the client's density divides by it as the base \
             temperature ({CLIENT} sub_143e71390; WP-F5 §4.2)"
        ));
        let base_temperature = Interpreted::new(
            Field::BaseTemperature,
            f32_raw(&state["state"]["temperature"], "temperature")?,
            Model::Kelvin,
            Provenance::Sourced,
            temperature_note,
        )?;
        let (falloff_raw, falloff_source) = pressure_falloff(self.src, &pivot, &format!("{st}/pivot.entxml"))?;
        let falloff_note = self.notes.add(format!(
            "{falloff_source}: the value is DataCore's; that the client's pressure factor reads this field is inferred \
             from its offset in the planet's parameters ({CLIENT} sub_142674580, class_1483bd990__vf254), declared \
             (WP-F5 §4.2–4.3)"
        ));
        let pressure_linear_falloff = Interpreted::new(
            Field::PressureLinearFalloff,
            falloff_raw,
            Model::Fraction,
            Provenance::Sourced,
            falloff_note,
        )?;
        let mut atmosphere = Vec::new();
        atmosphere.push(Recorded {
            path: format!("{state_name} state.humidity"),
            raw: f32_raw(&state["state"]["humidity"], "humidity")?,
        });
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
        let height_note = self.notes.add(format!(
            "{ale_path} data.atmoParams.General.AtmoHeight: kilometres, sourced: R_out = R + 1,000 · AtmoHeight m ends \
             the client's gravity ({CLIENT} sub_142713e00) and its pressure profile's top ({CLIENT} sub_142674580)"
        ));
        let atmosphere_height = Interpreted::new(
            Field::AtmosphereHeight,
            raw_text(&atmo.general.height)?,
            Model::Kilometres,
            Provenance::Sourced,
            height_note,
        )?;
        for (path, v) in [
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
                atmosphere_height: Some(atmosphere_height),
                base_temperature: Some(base_temperature),
                pressure_linear_falloff: Some(pressure_linear_falloff),
            },
            grid,
        ))
    }
}

/// The record type whose `Atmosphere.PressureLinearFalloffInterpolation` WP-F5 §4.2 reads: a component type, matched by
/// the component's declared `__type`, never by an asset name.
const PROCEDURAL_PARAMS: &str = "ProceduralEntityParams";

/// A body's `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` (WP-F5 §4.3) as a raw `F32`, and
/// where it came from: the pivot's own component override when it sets the field (its `.entxml` path and component),
/// else the pivot's entity class, found through the pivot's own `EntityClassGUID`.
pub(crate) fn pressure_falloff(src: &dyn Source, pivot: &Element, what: &str) -> Result<(Raw, String)> {
    let components: Vec<&Element> = pivot
        .children_named("PropertiesDataCore")
        .flat_map(|p| p.children.iter())
        .filter(|c| c.attr("__type") == Some(PROCEDURAL_PARAMS))
        .collect();
    ensure!(components.len() <= 1, "{what}: several {PROCEDURAL_PARAMS} components");
    let field = "PressureLinearFalloffInterpolation";
    if let Some(c) = components.first()
        && let Some(atmosphere) = child(c, "Atmosphere")
        && let Some(text) = atmosphere.attr(field)
    {
        let v: f32 = text.trim().parse().with_context(|| format!("{what}: {field} {text:?} is not a float"))?;
        ensure!(v.is_finite(), "{what}: {field} is not finite");
        return Ok((
            Raw::F32 { bits: v.to_bits() },
            format!("{what} PropertiesDataCore/{} ({PROCEDURAL_PARAMS}) Atmosphere@{field}: the pivot's override", c.tag),
        ));
    }
    let class = attr(pivot, "EntityClassGUID")?;
    let record = src.record(class)?;
    let name = record["__record_name"].as_str().unwrap_or_default().to_owned();
    let found: Vec<&J> = record["Components"]
        .as_array()
        .with_context(|| format!("{name} ({class}): no Components"))?
        .iter()
        .filter(|c| c["__type"] == PROCEDURAL_PARAMS)
        .collect();
    let [params] = found.as_slice() else { bail!("{name} ({class}): not exactly one {PROCEDURAL_PARAMS} component") };
    let raw = f32_raw(&params["Atmosphere"][field], field).with_context(|| format!("{name} ({class})"))?;
    Ok((
        raw,
        format!("{name} ({class}) Components[{PROCEDURAL_PARAMS}].Atmosphere.{field}: the pivot's entity class ({what} sets no override)"),
    ))
}

/// The session's archive as the walk reads it (manifests and SOC chunk texts), for other archive-reading checks
/// (`pad_set`).
pub(crate) fn archive_tree(session: &Session) -> impl Tree + '_ {
    Archive { session, last: RefCell::new(None) }
}

/// Extract the route's world from a session's archive; with `terrain`, also each route terrain body's elevation map.
pub fn export_world(session: &Session, route: &Route, terrain: bool) -> Result<uc_pack::Bundle> {
    let src = Archive { session, last: RefCell::new(None) };
    let world = extract(&src, route)?;
    let terrains = if terrain { extract_terrain(&src, route, &world)? } else { vec![] };
    let mut sections = vec![uc_pack::Section::new(route.name.clone(), uc_pack::Body::World(world))];
    sections.extend(
        terrains.into_iter().map(|t| uc_pack::Section::new(path_id(&t.body), uc_pack::Body::Terrain(t))),
    );
    Ok(uc_pack::Bundle { sections })
}

/// The material slot that names a `PlanetTerrain` material's global elevation map (WP-F3 §3; N7 found that the file it
/// names is the 16-bit elevation map, `docs/pu/planet-data.md`). A shader binding, not an asset name.
const ELEVATION_SLOT: &str = "TexSlot8";

/// An archive path under `Data/` for a path written with or without that prefix.
pub(crate) fn data_path(p: &str) -> String {
    let p = p.trim().replace('\\', "/");
    match p.get(..5) {
        Some(head) if head.eq_ignore_ascii_case("data/") => format!("Data/{}", &p[5..]),
        _ => format!("Data/{p}"),
    }
}

/// A material's elevation map: the slot's source name, the shipped `.dds` and its samples, row-major, row 0 first.
#[derive(Debug)]
pub(crate) struct ElevationMap {
    pub source: String,
    pub dds: String,
    pub width: u32,
    pub height: u32,
    pub samples: Vec<u16>,
}
/// The elevation map a terrain material names in [`ELEVATION_SLOT`]: exactly one such texture; its file's stem with
/// `.dds`; one tightly packed 16-bit red plane.
pub(crate) fn elevation_map(src: &dyn Source, material: &str) -> Result<ElevationMap> {
    let mtl = Element::parse(&xml_text(src.file(material)?, material)?).with_context(|| material.to_owned())?;
    let mut all = vec![&mtl];
    uc_world_walk::descendants(&mtl, &mut all);
    // Every texture in the slot counts, with or without a file (review r1); exactly one, then its file.
    let slots: Vec<&&Element> = all.iter().filter(|e| e.tag == "Texture" && e.attr("Map") == Some(ELEVATION_SLOT)).collect();
    let [slot] = slots.as_slice() else {
        bail!("{material} has {} {ELEVATION_SLOT} textures, expected one", slots.len())
    };
    let source = slot.attr("File").filter(|f| !f.trim().is_empty()).with_context(|| format!("{material}: the {ELEVATION_SLOT} texture has no File"))?;
    let file = source.rsplit(['/', '\\']).next().unwrap_or(source);
    let stem_len = source.len() - file.len() + file.rfind('.').unwrap_or(file.len());
    let dds = data_path(&format!("{}.dds", &source[..stem_len]));
    let bytes = src.file(&dds)?;
    let map = starbreaker_3d::planet::GlobalElevation::from_dds(&bytes).map_err(|e| anyhow::anyhow!("{dds}: {e}"))?;
    let (width, height) = map.dimensions();
    let mut samples = Vec::with_capacity(width as usize * height as usize);
    for row in 0..height {
        for col in 0..width {
            samples.push(map.sample(col, row).context("a sample inside the map")?);
        }
    }
    Ok(ElevationMap { source: source.to_owned(), dds, width, height, samples })
}

/// Each route terrain body's elevation map (WP-F3 §3): the body's ALE gives the terrain material and the two height
/// values; the material's elevation slot names the map (its `.tif` source is shipped as the `.dds` at the same stem);
/// the map must be one tightly packed 16-bit red plane (StarBreaker's `GlobalElevation`). The projection is N7's,
/// declared.
pub(crate) fn extract_terrain(src: &dyn Source, route: &Route, world: &World) -> Result<Vec<Terrain>> {
    let walker = Walker::new(src, &route.system);
    let root = walker.root_segment()?;
    let mut out = Vec::new();
    for body in &route.terrain {
        let mut path = vec![root.clone()];
        path.extend(body.iter().cloned());
        let what = path_id(&path);
        let frame =
            world.frames.iter().find(|f| f.path == path).with_context(|| format!("terrain {what}: not a kept frame"))?;
        ensure!(frame.kind == FrameKind::Body, "terrain {what}: the frame is not a body");
        let socpak = walker.walk(body)?.last().context("a terrain body below the root")?.socpak.clone();
        let st = stem(&socpak)?.to_owned();
        let ale_path = format!("{st}.ale");
        let a = ale(&src.member(&socpak, ".ale")?, &ale_path)?;
        let sphere = &a.data.general.sphere;
        let need = |f: &str| format!("terrain {what}: {ale_path} has no data.General.tSphere.{f}");
        let material = data_path(sphere.material.as_deref().with_context(|| need("sMaterialTerrainPlanet"))?);
        let negative_offset = sphere.negative_offset.as_deref().with_context(|| need("fNegativeOffsetWorld"))?;
        let scale_h = sphere.scale_h.as_deref().with_context(|| need("fScaleH"))?;
        let ElevationMap { source, dds, width, height, samples } =
            elevation_map(src, &material).with_context(|| format!("terrain {what}"))?;
        let mut notes = Notes::default();
        let height_note = notes.add(format!(
            "{ale_path} data.General.tSphere.fNegativeOffsetWorld and .fScaleH: N7's trial conversion              (sample/65535 − fNegativeOffsetWorld) × fScaleH metres above the reference sphere, inferred              (docs/pu/planet-data.md), so declared"
        ));
        let projection_note = notes.add(format!(
            "N7's containing-texel projection, inferred (docs/pu/planet-data.md), so declared: in the body's Cry axes              (Z north, the seam at +X) u = atan2(y, x)/2π mod 1, v = 0.5 − atan2(z, hypot(x, y))/π; column wrapped,              row clamped. The map: {material} Texture[@Map={ELEVATION_SLOT}]/@File {source}, shipped as {dds}              ({width}×{height}, 16-bit unsigned red)"
        ));
        out.push(Terrain {
            body: path,
            width,
            height,
            samples,
            negative_offset: Interpreted::new(
                Field::TerrainOffset,
                raw_text(negative_offset)?,
                Model::Fraction,
                Provenance::Declared,
                height_note,
            )?,
            scale_h: Interpreted::new(
                Field::TerrainScale,
                raw_text(scale_h)?,
                Model::Metres,
                Provenance::Declared,
                height_note,
            )?,
            projection: Projection::N7ContainingTexel,
            projection_provenance: Provenance::Declared,
            projection_note,
            notes: notes.0,
        });
    }
    Ok(out)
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

    // Walk every kept frame; the seam orders them (kind and index per step) and finds each one's nearest kept
    // ancestor by structured path.
    let mut walked: Vec<(&RouteFrame, Vec<Placement>)> = Vec::new();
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
        walked.push((rf, steps));
    }
    let keys: Vec<Vec<Step>> = walked.iter().map(|(_, s)| s.iter().map(|p| p.step).collect()).collect();
    let input: Vec<(&[Segment], &[Step])> =
        walked.iter().zip(&keys).map(|((rf, _), k)| (rf.path.as_slice(), k.as_slice())).collect();
    let order = seam(placement::order(&input))?;
    let mut kept = vec![Kept { route: None, path: vec![root.clone()], steps: vec![] }];
    let mut parents: Vec<usize> = vec![0];
    for (i, parent) in order {
        let (rf, steps) = &walked[i];
        let mut path = vec![root.clone()];
        path.extend(rf.path.iter().cloned());
        kept.push(Kept { route: Some(rf), path, steps: steps.clone() });
        parents.push(parent.map_or(0, |p| p + 1));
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
        let parent = parents[i];
        let from = kept[parent].steps.len();
        // An unkept container between the parent and this frame is composed into the link. It may carry nothing the
        // composition would drop (WP-F3 §2 "Collapsed links"): no authored grid, no body evidence (an ALE, whose
        // interior grid radius is a body grid), no map record. An environment binding belongs to a kept frame (the
        // route binds it there, and that frame's own container must be the environment), so an unkept placement never
        // carries one, even where another placement of the same socpak is bound (review r2).
        for (n, s) in f.steps[from..f.steps.len() - 1].iter().enumerate() {
            let at = path_id(&f.path[..from + n + 2]);
            let mut why = Vec::new();
            if let Some(r) = &s.star_map_record {
                why.push(format!("starMapRecord {r}"));
            }
            let m = x.walker.manifest(&s.socpak)?;
            if child(&m, "PhysicsGrid").is_some() || child(&m, "PhysicsGridPart").is_some() {
                why.push("a physics grid".to_string());
            }
            if x.src.has_member(&s.socpak, ".ale")? {
                why.push("body evidence (an ALE with an interior grid radius)".to_string());
            }
            ensure!(
                why.is_empty(),
                "{what}: the unkept container {at} ({}) has {}; the route must keep it as a frame",
                s.socpak,
                why.join(" and ")
            );
        }
        let mut factors = Vec::new();
        let mut sources = Vec::new();
        let mut rigids = Vec::new();
        for s in &f.steps[from..] {
            rigids.push(s.rigid().with_context(|| format!("{what}: {}", s.source))?);
            factors.push(Provenance::Sourced);
            sources.push(match s.step.kind {
                SegmentKind::Container => format!("{} @pos/@rot", s.source),
                SegmentKind::Entity => format!("{} @Pos/@Rotate", s.source),
            });
        }
        let link = seam(placement::compose(&rigids))?;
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
        // The pinned mount through the environment writer's own hierarchy: node `i` is its frame `interior/<i>:<name>`.
        let (index, name) = l
            .mount
            .strip_prefix("interior/")
            .and_then(|m| m.split_once(':'))
            .and_then(|(i, n)| Some((i.parse::<usize>().ok()?, n)))
            .with_context(|| format!("landing area {}: mount {} is not an environment frame id", l.guid, l.mount))?;
        let nodes = x.src.hierarchy(&l.environment)?;
        let (node, socpak) = nodes
            .get(index)
            .with_context(|| format!("landing area {}: {} has no mount {index}", l.guid, l.environment))?;
        ensure!(
            node.eq_ignore_ascii_case(name),
            "landing area {}: mount {} names {name}, but the environment writer's node {index} is {node}",
            l.guid,
            l.mount
        );
        // The writer's own frame id (`sim_pack`: `interior/<i>:<name>`); the route must spell it so (review r2).
        let mount = format!("interior/{index}:{node}");
        ensure!(l.mount == mount, "landing area {}: mount {} is the environment writer's {mount}", l.guid, l.mount);
        // The writer places a pad for every LandingArea in every SOC of the mount's socpak.
        let mut found = Vec::new();
        for (_, texts) in x.src.socs(socpak)? {
            for e in soc_entities(&texts)? {
                if e.attr("EntityClass") == Some("LandingArea")
                    && let Some(g) = e.attr("EntityCryGUID").filter(|g| g.eq_ignore_ascii_case(&l.guid))
                {
                    found.push(g.to_owned());
                }
            }
        }
        let [guid] = found.as_slice() else {
            bail!("landing area {}: {} LandingArea entities in mount {} ({socpak})", l.guid, found.len(), l.mount);
        };
        let meta = xml(x.src, socpak, "/metadata/landingarea.xml")?;
        let entries: Vec<&Element> = meta
            .children_named("Entity")
            .filter(|e| e.attr("CryGUID").is_some_and(|g| g.eq_ignore_ascii_case(&l.guid)))
            .collect();
        let [entry] = entries.as_slice() else { bail!("landing area {}: not once in landingarea.xml", l.guid) };
        // The evidence path as the archive spells it (review r3), never the route's spelling.
        let base = format!("{}/metadata/landingarea.xml Entity[@CryGUID={}]", stem(socpak)?, attr(entry, "CryGUID")?);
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
        landing_areas.push(landing_area(frame, &l.environment, &mount, guid, docking));
    }

    let mut destinations = Vec::new();
    for d in &route.destinations {
        let frame = frame_of(&d.frame)?;
        let k = &kept[frame as usize];
        let last = k.steps.last().context("the system root is not a destination")?;
        let own = last.star_map_record.as_deref();
        ensure!(
            own.is_some_and(|o| o.eq_ignore_ascii_case(&d.record)),
            "destination {}: not the frame's own map record {own:?}",
            d.record
        );
        // A child placement that references the record would be the marker's evidence: the route must select it.
        if last.step.kind == SegmentKind::Container {
            let manifest = x.walker.manifest(&last.socpak)?;
            let nested = last
                .inline
                .iter()
                .chain(children(&manifest).iter())
                .any(|c| c.attr("starMapRecord").is_some_and(|r| r.eq_ignore_ascii_case(&d.record)));
            ensure!(!nested, "destination {}: a child of {} references it; select that placement", d.record, path_id(&k.path));
        }
        let r = x.src.record(&d.record)?;
        let name = x.record_name(&r);
        let type_guid = r["type"].as_str().with_context(|| format!("{name} has no map type"))?;
        let on_surface = x.src.record(type_guid)?["onParentSurface"]
            .as_bool()
            .with_context(|| format!("map type {type_guid} has no onParentSurface"))?;
        // Marker evidence in the container's own SOCs (WP-F3 §5.4, review r2): a QuantumTravelMarker entity, or an
        // entity that references the record. One is the marker, at its authored position in this frame; several are
        // an extraction error, for the route's owner to settle.
        let mut markers: Vec<(String, String)> = Vec::new();
        if last.step.kind == SegmentKind::Container {
            for (member, texts) in x.src.socs(&last.socpak)? {
                // Every Entity element, with or without an identity (review r3): evidence is matched first.
                for (i, e) in soc_all_entities(&texts)?.iter().enumerate() {
                    // The entity's own elements only: a nested Entity is scanned as itself (review r4).
                    let refers = own_elements(e).iter().any(|n| n.attrs.iter().any(|(_, v)| v.eq_ignore_ascii_case(&d.record)));
                    if refers || e.attr("EntityClass").is_some_and(|c| c.eq_ignore_ascii_case("QuantumTravelMarker")) {
                        let which = match e.attr("EntityCryGUID") {
                            Some(g) => format!("[@EntityCryGUID={g}]"),
                            None => format!("[{i}] (no EntityCryGUID)"),
                        };
                        markers.push((format!("{member} Entity{which}"), e.attr("Pos").unwrap_or("0,0,0").to_owned()));
                    }
                }
            }
        }
        ensure!(
            markers.len() <= 1,
            "destination {}: {} marker entities in {} ({}); the route's owner must settle which",
            d.record,
            markers.len(),
            last.socpak,
            markers.iter().map(|m| m.0.as_str()).collect::<Vec<_>>().join(", ")
        );
        // The extractor decides the marker's provenance from the evidence; the route only selects destinations.
        let (marker_um, marker_provenance, why) = if let Some((source, pos)) = markers.first() {
            (
                seam(placement::position_um(pos)).with_context(|| format!("destination {}: {source}", d.record))?,
                Provenance::Sourced,
                format!("the marker entity {source} @Pos, in the frame's container"),
            )
        } else if on_surface {
            (
                [0; 3],
                Provenance::Declared,
                format!(
                    "declared: the frame origin (the container pivot); the record's map type {type_guid} is on its \
                     parent's surface (onParentSurface), so its placement's pivot is not evidently the arrival marker, \
                     and neither a child placement of {} nor a marker entity in its SOCs references the record (WP-F3 \
                     §5.4)",
                    last.source
                ),
            )
        } else {
            (
                [0; 3],
                Provenance::Sourced,
                format!(
                    "the frame origin: the record's own placement is this frame ({}), its map type {type_guid} is \
                     not on its parent's surface, and no marker entity is in its SOCs",
                    last.source
                ),
            )
        };
        let q = &r["quantumTravelData"];
        let um = |field: &str| -> Result<i64> {
            f32_raw(&q[field], field)?.scaled(1_000_000).with_context(|| format!("{name} {field} out of range"))
        };
        let mut text = format!(
            "{name} quantumTravelData (f32 metres): adoption, arrival and obstruction radii and the arrival point \
             detection offset; marker at {why}"
        );
        if let Some(n) = &d.note {
            text.push_str("; ");
            text.push_str(n);
        }
        let note = x.notes.add(text);
        destinations.push(Destination {
            frame,
            marker_um,
            marker_provenance,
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
