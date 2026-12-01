//! WP-F10 §6 step 7: an environment's expected pad set and the structural pad check, `scviewer pad-set <socpak>`.
//!
//! **Expected set** ([`expected`]): the environment's own mount hierarchy (`starbreaker_3d::inspect_socpak_hierarchy`,
//! walked depth first as the environment writer walks it: node `i` is the writer's frame `interior/<i>:<name>`), and in
//! every SOC of every mount every `LandingArea` entity, as `(mount, EntityCryGUID)`. A pad is **attached** when its entity
//! names `ParentEntityCryGUID` and `AttachmentTarget` (it rides a platform helper; its pose is F7's, so it is checked
//! structurally only). For a **fixed** pad the authored pose is computed here independently of the writer: the entity's
//! `Pos` / `Rotate` text, parsed exactly (`uc_rules::placement`: decimal micrometres, then the basis `K`), in its mount's
//! frame (printed as `local=`), and composed with the mount's own placement where the hierarchy gives it (the root
//! mount is the environment's own frame; a child mount's `Child` element in its parent's manifest when the parent's
//! top-level children are exactly the hierarchy's children, in order; printed as `mount=`).
//!
//! **Check** ([`check`], archive-free): the environment pack carries exactly one `Pad` pose `<mount>/<guid>` per
//! expected pair and no other `Pad` pose; each fixed pad's pack pose agrees with its authored pose within 2 cm in
//! position, 0.1° in full orientation, and 2 cm at each of the three unit-axis endpoints (origin plus 1 m along each
//! pack basis column, so a scaled column shows). A fixed pad on a mount whose placement the hierarchy does not give is
//! **not witnessed**, a failure: the pack's own `Frame` pose for that mount is what is checked, never a reference.
//! This check compares in pack coordinates; the observed witness (the pad's own pose, `local=`, composed with the
//! environment actor or the imported sub-container in the saved level) is the Unreal side's
//! (`UnrealCitizen.Prepare.Witnesses`).
//!
//! **The floor under each fixed pad** ([`from_archive_with_floors`]) and the floor witness's verdict are `pad_floor`'s
//! (owner decision 2026-12-01: an authored recess under a pad is allowed); a pad's `dimensions` are kept here for its
//! fallback rule.
use crate::world_pack::same_container;
use anyhow::{Context, Result, ensure};
use uc_pack::{Bundle, Kind, PoseKind, Transform};
use uc_rules::placement::Rigid;
use uc_world_walk::{Element, Tree, children, descendants};

/// Tolerances of the fixed-pad witness (WP-F10 §6, step 1 "Pads").
pub const POSITION_M: f64 = 0.02;
pub const ORIENTATION_DEG: f64 = 0.1;

/// One mount of the environment writer's hierarchy (a socpak node), with its children in the writer's order.
#[derive(Clone, Debug)]
pub struct MountNode {
    pub name: String,
    pub path: String,
    pub children: Vec<MountNode>,
}
impl From<starbreaker_3d::SocpakHierarchyNode> for MountNode {
    fn from(n: starbreaker_3d::SocpakHierarchyNode) -> Self {
        MountNode { name: n.name, path: n.path, children: n.children.into_iter().map(Into::into).collect() }
    }
}

/// One expected pad.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AuthoredPad {
    /// The writer's frame id, `interior/<i>:<name>`.
    pub mount: String,
    pub guid: String,
    pub attached: bool,
    /// A fixed pad's authored pose in its mount's frame (pack basis); `None` when attached.
    pub local: Option<Rigid>,
    /// The mount's placement in the environment where the hierarchy gives it (identity for the root mount).
    pub mount_pose: Option<Rigid>,
    /// The `LandingArea`'s `dimensions` (pack basis, micrometres) where authored: the floor rule's fallback extent
    /// (`pad_floor`).
    pub dimensions_um: Option<[i64; 3]>,
}
impl AuthoredPad {
    /// `<mount>/<guid>`: the pack's `Pad` pose id.
    pub fn id(&self) -> String {
        format!("{}/{}", self.mount, self.guid)
    }
    /// The pad in the environment's frame, when both its own pose and its mount's are known.
    pub fn in_environment(&self) -> Option<Result<Rigid>> {
        Some(self.mount_pose?.then(self.local?).map_err(anyhow::Error::msg))
    }
    /// One output line: `<mount> <guid> <attached 0|1>`, and for a fixed pad its own authored pose in its mount's frame,
    /// `local=<tx>,<ty>,<tz>;<qx>,<qy>,<qz>,<qw>` (what a witness composes with the **observed** mount), then the
    /// mount's placement in the environment where the hierarchy gives it, `mount=…` (the same form). Translations in
    /// pack micrometres (pack basis), quaternions F4's (2³⁰).
    pub fn line(&self) -> Result<String> {
        let head = format!("{} {} {}", self.mount, self.guid, u8::from(self.attached));
        let Some(local) = self.local else { return Ok(head) };
        let form = |r: &Rigid| {
            let [x, y, z] = r.t;
            let [qx, qy, qz, qw] = r.q.0;
            format!("{x},{y},{z};{qx},{qy},{qz},{qw}")
        };
        Ok(match &self.mount_pose {
            Some(m) => format!("{head} local={} mount={}", form(&local), form(m)),
            None => format!("{head} local={}", form(&local)),
        })
    }
}

/// The hierarchy as the writer walks it: depth first, children in order; node `i` is `interior/<i>:<name>`. Each node
/// with its placement in the environment where the hierarchy gives it.
pub(crate) fn walk<'a>(src: &dyn Tree, root: &'a MountNode) -> Result<Vec<(String, &'a MountNode, Option<Rigid>)>> {
    let mut out = Vec::new();
    let mut stack: Vec<(&MountNode, Option<Rigid>)> = vec![(root, Some(Rigid::IDENTITY))];
    while let Some((node, pose)) = stack.pop() {
        out.push((format!("interior/{}:{}", out.len(), node.name), node, pose));
        let placements = child_placements(src, node, pose)?;
        for (child, p) in node.children.iter().zip(placements).rev() {
            stack.push((child, p));
        }
    }
    Ok(out)
}
/// Each child's placement in the environment: its `Child` element's `pos` / `rot` in the parent's own manifest,
/// composed with the parent's, when the parent's top-level `Child` elements are exactly the hierarchy's children in
/// order (same container); otherwise none (the hierarchy does not give it unambiguously).
fn child_placements(src: &dyn Tree, node: &MountNode, pose: Option<Rigid>) -> Result<Vec<Option<Rigid>>> {
    let none = vec![None; node.children.len()];
    let (Some(parent), false) = (pose, node.children.is_empty()) else { return Ok(none) };
    let Ok(text) = src.manifest_text(&node.path) else { return Ok(none) };
    let manifest = Element::parse(&text).with_context(|| format!("{}: manifest", node.path))?;
    let elements = children(&manifest);
    let matches = elements.len() == node.children.len()
        && elements.iter().zip(&node.children).all(|(e, c)| e.attr("name").is_some_and(|n| same_container(n, &c.path)));
    if !matches {
        return Ok(none);
    }
    elements
        .iter()
        .map(|e| {
            let (pos, rot) = (e.attr("pos").unwrap_or("0,0,0"), e.attr("rot").unwrap_or("1,0,0,0"));
            let local = Rigid::authored(pos, rot).map_err(anyhow::Error::msg)?;
            Ok(Some(parent.then(local).map_err(anyhow::Error::msg)?))
        })
        .collect()
}

/// Every `LandingArea` entity in every SOC of every mount of the hierarchy rooted at `root`, in walk order, then SOC
/// and document order.
pub fn expected(src: &dyn Tree, root: &MountNode) -> Result<Vec<AuthoredPad>> {
    let mut pads = Vec::new();
    for (mount, node, mount_pose) in walk(src, root)? {
        for (member, texts) in src.socs(&node.path)? {
            for text in &texts {
                let doc = Element::parse(text).with_context(|| format!("{}::{member}", node.path))?;
                let mut all = vec![&doc];
                descendants(&doc, &mut all);
                for e in all.into_iter().filter(|e| e.attr("EntityClass") == Some("LandingArea")) {
                    let guid = e.attr("EntityCryGUID").with_context(|| format!("{}::{member}: a LandingArea without id", node.path))?;
                    let attached = e.attr("ParentEntityCryGUID").is_some() && e.attr("AttachmentTarget").is_some();
                    let local = if attached {
                        None
                    } else {
                        let (pos, rot) = (e.attr("Pos").unwrap_or("0,0,0"), e.attr("Rotate").unwrap_or("1,0,0,0"));
                        Some(Rigid::authored(pos, rot).map_err(anyhow::Error::msg).with_context(|| format!("landing area {guid}"))?)
                    };
                    let mut own = vec![e];
                    descendants(e, &mut own);
                    let dimensions_um = match own.iter().find(|d| d.tag == "dimensions") {
                        Some(d) => {
                            let (x, y, z) = (d.attr("x").unwrap_or("0"), d.attr("y").unwrap_or("0"), d.attr("z").unwrap_or("0"));
                            let cry = uc_rules::placement::scaled3(&format!("{x},{y},{z}"), 1_000_000)
                                .map_err(anyhow::Error::msg)
                                .with_context(|| format!("landing area {guid}: dimensions"))?;
                            Some(uc_rules::placement::k(cry))
                        }
                        None => None,
                    };
                    pads.push(AuthoredPad { mount: mount.clone(), guid: guid.to_owned(), attached, local, mount_pose, dimensions_um });
                }
            }
        }
    }
    Ok(pads)
}

/// A pack transform as a column-major affine map in metres: origin (mm) and the three basis columns (parts per
/// million of a metre, scale included).
#[derive(Clone, Copy, Debug)]
pub(crate) struct Affine {
    pub(crate) origin: [f64; 3],
    pub(crate) axes: [[f64; 3]; 3],
}
impl Affine {
    pub(crate) fn pack(t: &Transform) -> Self {
        Affine { origin: t.origin.map(|c| f64::from(c) / 1e3), axes: t.axes.map(|a| a.map(|c| f64::from(c) / 1e6)) }
    }
    pub(crate) fn rigid(r: &Rigid) -> Self {
        let m = r.q.matrix().0.map(|row| row.map(|v| v as f64 / (1u64 << 30) as f64));
        Affine { origin: r.t.map(|c| c as f64 / 1e6), axes: [0, 1, 2].map(|j| [m[0][j], m[1][j], m[2][j]]) }
    }
    pub(crate) fn point(&self, p: [f64; 3]) -> [f64; 3] {
        std::array::from_fn(|i| self.origin[i] + (0..3).map(|j| self.axes[j][i] * p[j]).sum::<f64>())
    }
}
fn distance(a: [f64; 3], b: [f64; 3]) -> f64 {
    (0..3).map(|i| (a[i] - b[i]).powi(2)).sum::<f64>().sqrt()
}
/// The angle (degrees) of the rotation between two bases, each column normalised (scale is the endpoints' to find).
fn angle_deg(a: &Affine, b: &Affine) -> f64 {
    let unit = |v: [f64; 3]| {
        let n = v.iter().map(|c| c * c).sum::<f64>().sqrt();
        v.map(|c| c / n)
    };
    let (ua, ub) = (a.axes.map(unit), b.axes.map(unit));
    // trace(Aᵀ B) = Σ columns' dot products.
    let trace: f64 = (0..3).map(|j| (0..3).map(|i| ua[j][i] * ub[j][i]).sum::<f64>()).sum();
    ((trace - 1.0) / 2.0).clamp(-1.0, 1.0).acos().to_degrees()
}

/// Compare a fixed pad's pack pose with its authored pose (both in the environment's frame); one message per excess.
pub fn compare(id: &str, pack: &Transform, authored: &Rigid) -> Vec<String> {
    let (p, a) = (Affine::pack(pack), Affine::rigid(authored));
    compare_affine(id, &p, &a)
}
fn compare_affine(id: &str, p: &Affine, a: &Affine) -> Vec<String> {
    let mut out = Vec::new();
    let d = distance(p.origin, a.origin);
    if d > POSITION_M {
        out.push(format!("pad {id}: position {:.4} m from its authored pose (limit {POSITION_M} m)", d));
    }
    let angle = angle_deg(p, a);
    if !(angle <= ORIENTATION_DEG) {
        out.push(format!("pad {id}: orientation {angle:.4}° from its authored pose (limit {ORIENTATION_DEG}°)"));
    }
    for (axis, name) in ["x", "y", "z"].iter().enumerate() {
        let mut e = [0.0; 3];
        e[axis] = 1.0;
        let d = distance(p.point(e), a.point(e));
        if d > POSITION_M {
            out.push(format!("pad {id}: its +{name} unit-axis endpoint {d:.4} m from the authored one (limit {POSITION_M} m)"));
        }
    }
    out
}

/// The structural check of an environment pack against its expected pads: one line per failure, none is a pass.
pub fn check(pads: &[AuthoredPad], pack: &Bundle) -> Vec<String> {
    let mut failures = Vec::new();
    let env: Vec<_> = pack.sections.iter().filter(|s| s.body.kind() == Kind::Environment).collect();
    let [section] = env.as_slice() else {
        return vec![format!("the pack has {} environment sections, not one", env.len())];
    };
    let contact = section.body.contact().expect("an environment section is a contact pack");
    let pack_pads: Vec<_> = contact.poses.iter().filter(|p| p.kind == PoseKind::Pad).collect();
    for pad in pads {
        let id = pad.id();
        let found: Vec<_> = pack_pads.iter().filter(|p| p.id == id).collect();
        let [pose] = found.as_slice() else {
            failures.push(format!("pad {id}: {} Pad poses in the pack, expected exactly one", found.len()));
            continue;
        };
        if pad.local.is_none() {
            continue; // attached: structural only (F7's pose)
        }
        let authored = match pad.in_environment() {
            Some(Ok(r)) => Affine::rigid(&r),
            Some(Err(e)) => {
                failures.push(format!("pad {id}: {e:#}"));
                continue;
            }
            None => {
                // The pack's own frame for that mount is what is being checked, never a reference.
                failures.push(format!(
                    "pad {id}: not witnessed: the hierarchy does not give the placement of its mount {} (the pack's own frame is no reference)",
                    pad.mount
                ));
                continue;
            }
        };
        failures.extend(compare_affine(&id, &Affine::pack(&pose.initial), &authored));
    }
    for p in &pack_pads {
        if !pads.iter().any(|a| a.id() == p.id) {
            failures.push(format!("pad {}: a Pad pose no LandingArea of the hierarchy authors", p.id));
        }
    }
    failures
}

/// The expected pads of an environment in the session's archive.
pub fn from_archive(session: &crate::Session, socpak: &str) -> Result<Vec<AuthoredPad>> {
    let tree = starbreaker_3d::inspect_socpak_hierarchy(&session.loaded()?.p4k, socpak)?;
    let src = crate::world_pack::archive_tree(session);
    expected(&src, &tree.into())
}

/// The expected pads of an environment in the session's archive and the authored floor under each fixed pad
/// (`pad_floor`, owner decision 2026-12-01).
pub fn from_archive_with_floors(session: &crate::Session, socpak: &str) -> Result<(Vec<AuthoredPad>, Vec<crate::pad_floor::PadFloor>)> {
    let tree: MountNode = starbreaker_3d::inspect_socpak_hierarchy(&session.loaded()?.p4k, socpak)?.into();
    let src = crate::world_pack::archive_tree(session);
    let pads = expected(&src, &tree)?;
    let floors = crate::pad_floor::under_pads(&src, &crate::pad_floor::ArchiveFloors { session }, &tree, &pads)?;
    Ok((pads, floors))
}

/// Read an environment pack and check it (archive-free).
pub fn check_file(pads: &[AuthoredPad], pack: &std::path::Path) -> Result<Vec<String>> {
    let bytes = std::fs::read(pack).with_context(|| format!("reading {}", pack.display()))?;
    let (bundle, _) = Bundle::decode(&bytes).with_context(|| format!("{} does not decode", pack.display()))?;
    ensure!(!bundle.sections.is_empty(), "{} is empty", pack.display());
    Ok(check(pads, &bundle))
}

#[cfg(test)]
#[path = "pad_set_tests.rs"]
mod tests;
