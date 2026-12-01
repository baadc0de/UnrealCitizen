//! WP-F10 §6 step 1, the floor under each fixed pad and the floor witness's verdict. **Owner decision (2026-12-01):** an
//! authored recess is allowed: the witness measures each fixed pad against the authored height of the floor under it,
//! not the pad plane; the 2 cm tolerance is kept.
//!
//! **The floor under a pad** ([`under_pads`], archive side): from the environment's SOCs, parsed independently of the
//! writer, in the pack basis and the mount composition [`crate::pad_set::expected`] uses (only mounts whose placement the
//! hierarchy gives). The placed geometry of every such mount is its SOCs' IncludedObjects brushes (chunk 0x10,
//! `starbreaker_3d::IncludedObjects`: a geometry path and a 3×4 transform in the container's Cry frame) and its CryXML
//! entities with a geometry resource (`Geometry@path`, at the entity's `Pos` / `Rotate` parsed exactly, and `Scale`).
//! A placement **qualifies** for a fixed pad when
//! - its **origin** lies at most [`LEVEL_M`] above the pad plane and at most [`DEPTH_M`] below it, along the pad's up
//!   axis (a decal or a marker above the plane never qualifies), and
//! - its **footprint** contains the pad origin's horizontal position: rule `bounds`, the line through the pad origin
//!   along its up axis meets the geometry's model-space bounding box (the IVO mesh's model bounds read from the archive,
//!   the `.cgfm` / `.cgam` companion or the file itself, `starbreaker_3d::parse_skin`) placed by the placement's
//!   transform; when the archive does not give those bounds, rule `pad-extent`: the placement's origin lies within the
//!   pad's own `dimensions` x / y extent about the pad origin (the reason is reported).
//!
//! A qualifying placement's `drop_mm` is the pad plane's height above the placement's authored origin (0 when level).
//! The pad's floor is the highest qualifying placement; every qualifying placement within [`LEVEL_M`] of that height is
//! a **named** floor (tiles meeting under the origin); every candidate is reported.
//!
//! **The verdict** ([`witness`], archive-free): each expected fixed pad has exactly one PIE trace (from 1 m above its
//! mapped origin down its up axis, `UCContactGateTests.cpp`); it hit; the hit lies within [`crate::pad_set::POSITION_M`] of
//! `pad plane − drop`; and the primitive it hit is a named floor as the importer keeps it: one of its component tags
//! names the same geometry (the importer tags each part with its mesh asset, the source path with another extension and
//! a `_LOD<n>` stem suffix) and the hit instance's origin (an instanced component's instance, else the component's) lies
//! within [`crate::pad_set::POSITION_M`] of that placement's origin. A pad with no authored floor fails; so does a trace of a pad
//! that is no expected fixed pad.
use crate::pad_set::{Affine, AuthoredPad, MountNode, POSITION_M, walk};
use anyhow::{Context, Result};
use glam::{DMat3, DVec3};
use std::collections::BTreeMap;
use uc_rules::placement::{Rigid, k};
use uc_world_walk::{Element, Tree};

/// How far below the pad plane a placement's origin may lie and still be the pad's floor.
pub const DEPTH_M: f64 = 1.0;
/// How far above the pad plane a placement's origin may lie and still count as level (authoring noise is micrometres):
/// also the band of heights, below the highest, whose placements are named floors.
pub const LEVEL_M: f64 = 0.001;

/// One IncludedObjects brush of a SOC: its identity in the socpak (`<member>#<object index>`), its geometry path and
/// its transform in the container's Cry frame (metres; three basis columns, then the translation).
#[derive(Clone, Debug)]
pub(crate) struct Brush {
    pub id: String,
    pub geometry: String,
    pub cry: [[f64; 3]; 4],
}

/// What the floor rule reads from the archive beyond the walk's manifests and CryXML texts.
pub(crate) trait Floors {
    /// Every IncludedObjects brush of every `.soc` member of the socpak.
    fn brushes(&self, socpak: &str) -> Result<Vec<Brush>>;
    /// The geometry's model-space bounds (min, max; Cry basis, metres), or why the archive does not give them.
    fn bounds(&self, geometry: &str) -> Result<std::result::Result<([f64; 3], [f64; 3]), String>>;
}

/// How a candidate's footprint was established.
#[derive(Clone, Debug, PartialEq)]
pub enum Rule {
    /// The vertical line through the pad origin meets the geometry's placed model bounds.
    Bounds,
    /// The bounds were not given (the reason): the placement's origin lies within the pad's `dimensions` x / y extent.
    PadExtent(String),
}

/// One placement under a pad.
#[derive(Clone, Debug)]
pub struct Floor {
    /// `<mount>/<member>#<index>` for a brush, `<mount>/<EntityCryGUID or Name>` for an entity.
    pub id: String,
    pub geometry: String,
    /// The placement's origin in the environment's frame (pack basis, micrometres).
    pub origin_um: [f64; 3],
    /// The pad plane's height above the placement's origin, along the pad's up axis (millimetres; 0 when level).
    pub drop_mm: f64,
    pub rule: Rule,
    /// At the pad's floor height (the highest candidate, within [`LEVEL_M`]).
    pub named: bool,
}

/// The authored floor under one fixed pad.
#[derive(Clone, Debug)]
pub struct PadFloor {
    /// `<mount>/<guid>`.
    pub pad: String,
    /// The floor's drop (the highest candidate's); `None` when no placement qualifies.
    pub drop_mm: Option<f64>,
    pub floors: Vec<Floor>,
}
impl PadFloor {
    /// The `floor_drop_mm=` token of the pad's own `pad-set` line.
    pub fn token(&self) -> String {
        match self.drop_mm {
            Some(d) => format!("floor_drop_mm={d:.3}"),
            None => "floor_drop_mm=none".into(),
        }
    }
    /// One line per candidate: `floor <pad> drop_mm=<d> named=<0|1> rule=<bounds|pad-extent> origin_um=<x,y,z>
    /// geometry=<path> id=<identity>` (the identity last; a pad-extent rule's reason in brackets before it).
    pub fn lines(&self) -> Vec<String> {
        self.floors
            .iter()
            .map(|f| {
                let [x, y, z] = f.origin_um.map(|c| c.round() as i64);
                let rule = match &f.rule {
                    Rule::Bounds => "bounds".to_owned(),
                    Rule::PadExtent(why) => format!("pad-extent [{why}]"),
                };
                format!(
                    "floor {} drop_mm={:.3} named={} rule={rule} origin_um={x},{y},{z} geometry={} id={}",
                    self.pad,
                    f.drop_mm,
                    u8::from(f.named),
                    f.geometry,
                    f.id
                )
            })
            .collect()
    }
}

/// A placement in the environment's frame.
struct Placed {
    id: String,
    geometry: String,
    frame: Affine,
}

/// A brush's Cry-frame transform in the pack basis: `K A K` (K swaps x and y, its own inverse) and `K t`.
fn from_cry(m: &[[f64; 3]; 4]) -> Affine {
    Affine { origin: k(m[3]), axes: [k(m[1]), k(m[0]), k(m[2])] }
}
/// `outer ∘ inner`.
fn compose(outer: &Affine, inner: &Affine) -> Affine {
    let linear = |v: [f64; 3]| std::array::from_fn(|i| (0..3).map(|j| outer.axes[j][i] * v[j]).sum::<f64>());
    Affine { origin: outer.point(inner.origin), axes: inner.axes.map(linear) }
}
fn v(a: [f64; 3]) -> DVec3 {
    DVec3::from_array(a)
}

/// The entity elements of a SOC text with their own elements (not descending into nested entities).
fn own<'a>(e: &'a Element, out: &mut Vec<&'a Element>) {
    for c in &e.children {
        if c.tag != "Entity" {
            out.push(c);
            own(c, out);
        }
    }
}
/// Each entity with a geometry resource: one placement per distinct `Geometry@path`, at the entity's authored pose.
fn entity_placements(mount: &str, texts: &[String]) -> Result<Vec<(String, String, Affine)>> {
    let mut out = Vec::new();
    for entity in uc_world_walk::soc_all_entities(texts)? {
        let mut parts = Vec::new();
        own(&entity, &mut parts);
        let mut paths: Vec<&str> =
            parts.iter().filter(|e| e.tag == "Geometry").filter_map(|e| e.attr("path")).filter(|p| !p.trim().is_empty()).collect();
        paths.sort_unstable();
        paths.dedup();
        if paths.is_empty() {
            continue;
        }
        let name = entity.attr("EntityCryGUID").or(entity.attr("Name")).unwrap_or("?");
        let (pos, rot) = (entity.attr("Pos").unwrap_or("0,0,0"), entity.attr("Rotate").unwrap_or("1,0,0,0"));
        let rigid = Rigid::authored(pos, rot).map_err(anyhow::Error::msg).with_context(|| format!("entity {name}"))?;
        let mut frame = Affine::rigid(&rigid);
        if let Some(s) = entity.attr("Scale") {
            let s: Vec<f64> = s.split(',').map(|c| c.trim().parse::<f64>()).collect::<Result<_, _>>().with_context(|| format!("entity {name}: Scale {s}"))?;
            let [sx, sy, sz] = <[f64; 3]>::try_from(s).map_err(|_| anyhow::anyhow!("entity {name}: Scale is not a triple"))?;
            let ks = k([sx, sy, sz]);
            for (j, axis) in frame.axes.iter_mut().enumerate() {
                *axis = axis.map(|c| c * ks[j]);
            }
        }
        for p in paths {
            out.push((format!("{mount}/{name}"), p.to_owned(), frame));
        }
    }
    Ok(out)
}

/// Where the line `o + s·u` meets the placed box `[lo, hi]` (pack-basis local bounds): whether it does.
fn line_meets(frame: &Affine, lo: [f64; 3], hi: [f64; 3], o: DVec3, u: DVec3) -> bool {
    let a = DMat3::from_cols(v(frame.axes[0]), v(frame.axes[1]), v(frame.axes[2]));
    if a.determinant().abs() < 1e-12 {
        return false;
    }
    let inv = a.inverse();
    let (p0, d) = (inv * (o - v(frame.origin)), inv * u);
    let (mut s_lo, mut s_hi) = (f64::NEG_INFINITY, f64::INFINITY);
    for i in 0..3 {
        if d[i].abs() < 1e-12 {
            if p0[i] < lo[i] || p0[i] > hi[i] {
                return false;
            }
        } else {
            let (s1, s2) = ((lo[i] - p0[i]) / d[i], (hi[i] - p0[i]) / d[i]);
            s_lo = s_lo.max(s1.min(s2));
            s_hi = s_hi.min(s1.max(s2));
        }
    }
    s_lo <= s_hi
}

/// The authored floor under every fixed pad of `pads` (see the module header). Attached pads have none; a fixed pad on
/// a mount whose placement the hierarchy does not give has no floor (it is not witnessed).
pub(crate) fn under_pads(src: &dyn Tree, floors: &dyn Floors, root: &MountNode, pads: &[AuthoredPad]) -> Result<Vec<PadFloor>> {
    let fixed: Vec<&AuthoredPad> = pads.iter().filter(|p| !p.attached).collect();
    let mut placed = Vec::new();
    if fixed.iter().any(|p| p.mount_pose.is_some()) {
        for (mount, node, pose) in walk(src, root)? {
            let Some(pose) = pose else { continue };
            let mount_frame = Affine::rigid(&pose);
            for b in floors.brushes(&node.path)? {
                placed.push(Placed {
                    id: format!("{mount}/{}", b.id),
                    geometry: b.geometry,
                    frame: compose(&mount_frame, &from_cry(&b.cry)),
                });
            }
            for (member, texts) in src.socs(&node.path)? {
                for (id, geometry, frame) in entity_placements(&mount, &texts).with_context(|| format!("{}::{member}", node.path))? {
                    placed.push(Placed { id, geometry, frame: compose(&mount_frame, &frame) });
                }
            }
        }
    }
    let mut bounds: BTreeMap<String, std::result::Result<([f64; 3], [f64; 3]), String>> = BTreeMap::new();
    let mut out = Vec::new();
    for pad in fixed {
        let mut found = Vec::new();
        if let Some(env) = pad.in_environment() {
            let frame = Affine::rigid(&env?);
            let (o, [x, y, u]) = (v(frame.origin), frame.axes.map(|a| v(a).normalize()));
            for p in &placed {
                let h = (v(p.frame.origin) - o).dot(u);
                if h > LEVEL_M || h < -DEPTH_M {
                    continue;
                }
                if !bounds.contains_key(&p.geometry) {
                    bounds.insert(p.geometry.clone(), floors.bounds(&p.geometry)?);
                }
                let rule = match &bounds[&p.geometry] {
                    Ok((lo, hi)) => {
                        // Pack-basis local bounds: K swaps x and y of both corners.
                        if !line_meets(&p.frame, k(*lo), k(*hi), o, u) {
                            continue;
                        }
                        Rule::Bounds
                    }
                    Err(why) => {
                        let Some(d) = pad.dimensions_um else { continue };
                        let q = v(p.frame.origin) - o;
                        if q.dot(x).abs() * 1e6 > d[0] as f64 / 2.0 || q.dot(y).abs() * 1e6 > d[1] as f64 / 2.0 {
                            continue;
                        }
                        Rule::PadExtent(why.clone())
                    }
                };
                found.push(Floor {
                    id: p.id.clone(),
                    geometry: p.geometry.clone(),
                    origin_um: p.frame.origin.map(|c| c * 1e6),
                    drop_mm: -h * 1e3 + 0.0, // + 0.0: a level placement prints 0, not −0
                    rule,
                    named: false,
                });
            }
        }
        let drop_mm = found.iter().map(|f| f.drop_mm).min_by(f64::total_cmp);
        if let Some(top) = drop_mm {
            for f in &mut found {
                f.named = f.drop_mm - top <= LEVEL_M * 1e3;
            }
        }
        found.sort_by(|a, b| a.drop_mm.total_cmp(&b.drop_mm).then_with(|| a.id.cmp(&b.id)));
        out.push(PadFloor { pad: pad.id(), drop_mm, floors: found });
    }
    Ok(out)
}

/// One PIE floor trace (the contact gate's `pad_floor` entries).
#[derive(Clone, Debug, Default)]
pub struct Trace {
    pub id: String,
    pub hit: bool,
    /// The first hit's distance below the pad plane, along the pad's down axis (centimetres).
    pub below_plane_cm: f64,
    pub component: String,
    pub tags: Vec<String>,
    /// The hit primitive's placement origin in the environment's frame (pack basis, millimetres): an instanced
    /// component's hit instance, else the component's own.
    pub placement_mm: Option<[f64; 3]>,
}
/// The `pad_floor` traces of the contact gate's Unreal outcomes.
pub fn traces(unreal: &serde_json::Value) -> Result<Vec<Trace>> {
    let Some(list) = unreal["pad_floor"].as_array() else { return Ok(Vec::new()) };
    list.iter()
        .map(|t| {
            let id = t["id"].as_str().context("a pad_floor trace without id")?.to_owned();
            // A coordinate that is not a finite number is refused (review r2): it could not be matched to a placement.
            let placement_mm = match &t["placement_mm"] {
                serde_json::Value::Null => None,
                serde_json::Value::Array(a) if a.len() == 3 => {
                    let mut o = [0.0; 3];
                    for (i, v) in a.iter().enumerate() {
                        o[i] = v
                            .as_f64()
                            .filter(|x| x.is_finite())
                            .with_context(|| format!("trace {id}: placement_mm[{i}] is not a finite number"))?;
                    }
                    Some(o)
                }
                other => anyhow::bail!("trace {id}: placement_mm is not three numbers: {other}"),
            };
            Ok(Trace {
                hit: t["hit"].as_bool().with_context(|| format!("trace {id} without hit"))?,
                below_plane_cm: t["below_plane_cm"].as_f64().with_context(|| format!("trace {id} without below_plane_cm"))?,
                component: t["component"].as_str().unwrap_or_default().to_owned(),
                tags: t["tags"].as_array().map(|a| a.iter().filter_map(|s| s.as_str().map(str::to_owned)).collect()).unwrap_or_default(),
                placement_mm,
                id,
            })
        })
        .collect()
}

/// A geometry path compared as the importer's mesh-asset tags spell it: forward slashes, any case, no `Data/` prefix,
/// no extension, and no `_LOD<n>` stem suffix.
fn geometry_key(path: &str) -> String {
    let p = path.trim().replace('\\', "/").to_ascii_lowercase();
    let p = p.strip_prefix("data/").unwrap_or(&p);
    let file_start = p.rfind('/').map_or(0, |i| i + 1);
    let stem = match p[file_start..].rfind('.') {
        Some(dot) => &p[..file_start + dot],
        None => p,
    };
    match stem.rfind("_lod") {
        Some(i) if i >= file_start && stem.len() > i + 4 && stem[i + 4..].bytes().all(|b| b.is_ascii_digit()) => stem[..i].to_owned(),
        _ => stem.to_owned(),
    }
}
/// Whether a component tag names the geometry.
pub fn same_geometry(tag: &str, geometry: &str) -> bool {
    geometry_key(tag) == geometry_key(geometry)
}

/// The floor witness's verdict: one report line per expected fixed pad (and per stray trace), and one message per
/// failure (none is a pass).
pub fn witness(pads: &[AuthoredPad], floors: &[PadFloor], traces: &[Trace]) -> (Vec<String>, Vec<String>) {
    let (mut lines, mut failures) = (Vec::new(), Vec::new());
    let limit_mm = POSITION_M * 1e3;
    for pad in pads.iter().filter(|p| !p.attached) {
        let id = pad.id();
        let mine: Vec<&Trace> = traces.iter().filter(|t| t.id == id).collect();
        let floor = floors.iter().find(|f| f.pad == id);
        let drop = floor.and_then(|f| f.drop_mm);
        let mut why = Vec::new();
        let [t] = mine.as_slice() else {
            failures.push(format!("pad {id}: {} floor traces, expected exactly one", mine.len()));
            lines.push(format!("floor-witness pad={id} traces={} pass=false", mine.len()));
            continue;
        };
        let below_mm = t.below_plane_cm * 10.0;
        if !t.hit {
            why.push("the trace hit nothing".to_owned());
        }
        let Some(drop) = drop else {
            failures.push(format!("pad {id}: no authored floor found under it"));
            lines.push(format!("floor-witness pad={id} traces=1 hit={} below_plane_mm={below_mm:.3} expected_drop_mm=none pass=false", t.hit));
            continue;
        };
        let discrepancy = below_mm - drop;
        if t.hit && discrepancy.abs() > limit_mm {
            why.push(format!("hit {below_mm:.3} mm below the plane, the authored floor is {drop:.3} mm below it ({discrepancy:+.3} mm, limit {limit_mm} mm)"));
        }
        // The named floor the hit primitive is: same geometry, nearest origin.
        let named = floor.into_iter().flat_map(|f| &f.floors).filter(|f| f.named);
        let mut best: Option<(&Floor, Option<f64>)> = None;
        for f in named.filter(|f| t.tags.iter().any(|tag| same_geometry(tag, &f.geometry))) {
            let off = t.placement_mm.map(|o| (0..3).map(|i| (o[i] - f.origin_um[i] / 1e3).powi(2)).sum::<f64>().sqrt());
            if best.is_none_or(|(_, b)| off.unwrap_or(f64::INFINITY) < b.unwrap_or(f64::INFINITY)) {
                best = Some((f, off));
            }
        }
        match best {
            None if t.hit => why.push(format!("the hit component {} ({}) is none of the named floor placements", t.component, t.tags.join(", "))),
            Some((f, None)) => why.push(format!("the hit component {} has no placement origin to match {}", t.component, f.id)),
            // Not "off > limit": a non-finite distance must fail, not pass.
            Some((f, Some(off))) if !(off <= limit_mm) => {
                why.push(format!("the hit instance of {} lies {off:.3} mm from the named placement {} (limit {limit_mm} mm)", t.component, f.id))
            }
            _ => {}
        }
        let pass = why.is_empty();
        let (placement, off) = match best {
            Some((f, off)) => (f.id.as_str(), off.map_or("none".to_owned(), |o| format!("{o:.3}"))),
            None => ("none", "none".to_owned()),
        };
        lines.push(format!(
            "floor-witness pad={id} traces=1 hit={} below_plane_mm={below_mm:.3} expected_drop_mm={drop:.3} discrepancy_mm={discrepancy:+.3} component={} placement={placement} placement_offset_mm={off} pass={pass}",
            t.hit, t.component
        ));
        failures.extend(why.into_iter().map(|w| format!("pad {id}: {w}")));
    }
    for t in traces.iter().filter(|t| !pads.iter().any(|p| !p.attached && p.id() == t.id)) {
        failures.push(format!("pad {}: traced, but no expected fixed pad", t.id));
        lines.push(format!("floor-witness pad={} traced but is no expected fixed pad pass=false", t.id));
    }
    (lines, failures)
}

/// The archive's brushes and geometry bounds.
pub(crate) struct ArchiveFloors<'s> {
    pub session: &'s crate::Session,
}
impl Floors for ArchiveFloors<'_> {
    fn brushes(&self, socpak: &str) -> Result<Vec<Brush>> {
        let bytes = self.session.p4k_read(socpak)?;
        let zip = starbreaker_p4k::P4kArchive::from_bytes(&bytes)?;
        let mut out = Vec::new();
        for e in zip.entries().iter().filter(|e| e.name.to_ascii_lowercase().ends_with(".soc")) {
            let member = e.name.replace('\\', "/");
            let raw = zip.read(e)?;
            let starbreaker_chunks::ChunkFile::CrCh(chunks) = starbreaker_chunks::ChunkFile::from_bytes(&raw)? else { continue };
            for chunk in chunks.chunks().iter().filter(|c| c.chunk_type == starbreaker_chunks::known_types::crch::INCLUDED_OBJECTS) {
                let io = starbreaker_3d::IncludedObjects::from_bytes(chunks.chunk_data(chunk))
                    .map_err(|e| anyhow::anyhow!("{socpak}::{member}: IncludedObjects: {e}"))?;
                for (i, o) in io.objects.iter().enumerate() {
                    let geometry = io
                        .cgf_paths
                        .get(usize::from(o.cgf_index))
                        .with_context(|| format!("{socpak}::{member}: object {i} names geometry {} of {}", o.cgf_index, io.cgf_paths.len()))?;
                    out.push(Brush { id: format!("{member}#{i}"), geometry: geometry.clone(), cry: o.transform });
                }
            }
        }
        Ok(out)
    }
    fn bounds(&self, geometry: &str) -> Result<std::result::Result<([f64; 3], [f64; 3]), String>> {
        use crate::archive::Archive;
        let p4k = &self.session.loaded()?.p4k;
        let path = crate::world_pack::data_path(geometry);
        // The vertex streams (and the mesh info) live in the companion (`.cgfm`, `.cgam`) when there is one.
        let file = match p4k.find(&format!("{path}m")) {
            Some(companion) => companion,
            None => match p4k.find(&path) {
                Some(f) => f,
                None => return Ok(Err(format!("{path} is not in the archive"))),
            },
        };
        let bytes = crate::archive::Archive::read(p4k, &file)?;
        Ok(match starbreaker_3d::parse_skin(&bytes) {
            Ok(mesh) => {
                let (lo, hi) = (mesh.model_min.map(f64::from), mesh.model_max.map(f64::from));
                if (0..3).all(|i| lo[i] <= hi[i]) { Ok((lo, hi)) } else { Err(format!("{file}: empty model bounds")) }
            }
            Err(e) => Err(format!("{file}: {e}")),
        })
    }
}

#[cfg(test)]
#[path = "pad_floor_tests.rs"]
mod tests;
