//! The world extractor's archive-independent traversal (WP-F3 §4, review r3): the small XML tree, the container
//! manifests' `ChildObjectContainers/Child` elements, the SOCs' placed entities, and the walk that follows a
//! structured path from the system root, one placement per segment. It reads text only, through [`Tree`]:
//! `scviewer-core::world_pack` gives it the archive's members (CryXmlB already converted), and `uc-conformance`'s world
//! witness gives it a synthetic tree on Windows and Linux, so both targets run the production traversal. Matching,
//! ordering and the exact conversions are `uc_rules::placement`'s.
pub mod atmosphere;

use anyhow::{Context, Result, bail, ensure};
use std::cell::RefCell;
use std::collections::BTreeMap;
use std::rc::Rc;
use uc_pack::world::{Segment, SegmentKind, path_id};
use uc_rules::placement::{self, Rigid, Step};

/// One XML element: tag, attributes in document order, own text (trimmed) and child elements.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Element {
    pub tag: String,
    pub attrs: Vec<(String, String)>,
    pub text: String,
    pub children: Vec<Element>,
}
impl Element {
    /// Parse text XML (a leading byte-order mark is ignored).
    pub fn parse(text: &str) -> Result<Self> {
        let doc = roxmltree::Document::parse(text.trim_start_matches('\u{feff}')).context("parsing XML")?;
        Ok(Self::from_node(doc.root_element()))
    }
    fn from_node(node: roxmltree::Node) -> Self {
        Self {
            tag: node.tag_name().name().to_owned(),
            attrs: node.attributes().map(|a| (a.name().to_owned(), a.value().to_owned())).collect(),
            text: node
                .children()
                .filter(|c| c.is_text())
                .filter_map(|c| c.text())
                .collect::<String>()
                .trim()
                .to_owned(),
            children: node.children().filter(|c| c.is_element()).map(Self::from_node).collect(),
        }
    }
    /// An attribute's value by exact name.
    pub fn attr(&self, name: &str) -> Option<&str> {
        self.attrs.iter().find(|(k, _)| k == name).map(|(_, v)| v.as_str())
    }
    /// Child elements with this tag.
    pub fn children_named<'a>(&'a self, tag: &'a str) -> impl Iterator<Item = &'a Element> + 'a {
        self.children.iter().filter(move |c| c.tag == tag)
    }
}

/// What the walk reads: each container's manifest text and its SOCs.
pub trait Tree {
    /// The socpak's own manifest, `<stem>.xml`, as text XML.
    fn manifest_text(&self, socpak: &str) -> Result<String>;
    /// Every `.soc` member of the socpak, as its name (forward slashes) and the text XML of each CryXmlB chunk.
    fn socs(&self, socpak: &str) -> Result<Vec<(String, Vec<String>)>>;
}

/// The socpak's file stem: members are `<stem>.xml`, `<stem>.soc`, `<stem>/…`.
pub fn stem(socpak: &str) -> Result<&str> {
    let file = socpak.rsplit(['/', '\\']).next().unwrap_or(socpak);
    let n = file.len().checked_sub(".socpak".len()).context("not a socpak")?;
    ensure!(file[n..].eq_ignore_ascii_case(".socpak"), "not a socpak: {socpak}");
    Ok(&file[..n])
}
pub fn child<'a>(e: &'a Element, tag: &'a str) -> Option<&'a Element> {
    e.children_named(tag).next()
}
pub fn attr<'a>(e: &'a Element, name: &str) -> Result<&'a str> {
    e.attr(name).with_context(|| format!("<{}> without @{name}", e.tag))
}
/// A container element's `ChildObjectContainers/Child` elements, in source order.
pub fn children(e: &Element) -> Vec<Element> {
    e.children_named("ChildObjectContainers").flat_map(|c| c.children_named("Child")).cloned().collect()
}
pub fn descendants<'a>(e: &'a Element, out: &mut Vec<&'a Element>) {
    for c in &e.children {
        out.push(c);
        descendants(c, out);
    }
}
/// Every `Entity` element of SOC chunk texts, in document order, with or without an identity.
pub fn soc_all_entities(texts: &[String]) -> Result<Vec<Element>> {
    let mut out = Vec::new();
    for text in texts {
        let doc = Element::parse(text)?;
        let mut all = vec![&doc];
        descendants(&doc, &mut all);
        out.extend(all.into_iter().filter(|e| e.tag == "Entity").cloned());
    }
    Ok(out)
}
/// The placed entities (elements with an `EntityCryGUID`) of SOC chunk texts, in document order.
pub fn soc_entities(texts: &[String]) -> Result<Vec<Element>> {
    Ok(soc_all_entities(texts)?.into_iter().filter(|e| e.attr("EntityCryGUID").is_some()).collect())
}
fn seam<T>(r: std::result::Result<T, String>) -> Result<T> {
    r.map_err(anyhow::Error::msg)
}

/// One placement on a walk: a container child or a placed SOC entity, with its authored text.
#[derive(Clone, Debug)]
pub struct Placement {
    /// Its kind and source index in its parent (the ordering key's step).
    pub step: Step,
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
    pub inline: Vec<Element>,
}
impl Placement {
    pub fn rigid(&self) -> Result<Rigid> {
        seam(Rigid::authored(&self.pos, &self.rot))
    }
}

/// Follows structured paths from the system container, caching manifests and SOC entities.
pub struct Walker<'a> {
    src: &'a dyn Tree,
    system: String,
    manifests: RefCell<BTreeMap<String, Rc<Element>>>,
    socs: RefCell<BTreeMap<String, Rc<Vec<Element>>>>,
}
impl<'a> Walker<'a> {
    pub fn new(src: &'a dyn Tree, system: &str) -> Self {
        Walker { src, system: system.into(), manifests: Default::default(), socs: Default::default() }
    }
    /// The container's own manifest root (`<stem>.xml`).
    pub fn manifest(&self, socpak: &str) -> Result<Rc<Element>> {
        let key = socpak.to_ascii_lowercase();
        if let Some(m) = self.manifests.borrow().get(&key) {
            return Ok(m.clone());
        }
        let what = format!("{socpak}::{}.xml", stem(socpak)?);
        let m = Rc::new(Element::parse(&self.src.manifest_text(socpak)?).with_context(|| what)?);
        self.manifests.borrow_mut().insert(key, m.clone());
        Ok(m)
    }
    /// Every placed entity of the container's own SOC (`<stem>.soc`, all CryXmlB chunks), in document order.
    pub fn entities(&self, socpak: &str) -> Result<Rc<Vec<Element>>> {
        let key = socpak.to_ascii_lowercase();
        if let Some(m) = self.socs.borrow().get(&key) {
            return Ok(m.clone());
        }
        let want = format!("{}.soc", stem(socpak)?);
        let socs = self.src.socs(socpak)?;
        let own: Vec<&(String, Vec<String>)> = socs.iter().filter(|(n, _)| n.eq_ignore_ascii_case(&want)).collect();
        let [(_, texts)] = own.as_slice() else { bail!("{socpak}: {} members {want}", own.len()) };
        let out = Rc::new(soc_entities(texts)?);
        self.socs.borrow_mut().insert(key, out.clone());
        Ok(out)
    }
    /// The system root's segment: the root manifest's own `@name`.
    pub fn root_segment(&self) -> Result<Segment> {
        let root = self.manifest(&self.system)?;
        Ok(Segment::container(attr(&root, "name")?))
    }
    /// Follow `path` from the system root; one placement per segment. Matching is the seam's
    /// (`uc_rules::placement::select_container`, `select_entity`). An entity segment must be spelled as the archive
    /// spells its GUID, so one placement has one path.
    pub fn walk(&self, path: &[Segment]) -> Result<Vec<Placement>> {
        let mut socpak = self.system.clone();
        let mut inline: Vec<Element> = Vec::new();
        let mut out: Vec<Placement> = Vec::new();
        for (depth, seg) in path.iter().enumerate() {
            let at = || path_id(&path[..=depth]);
            match seg.kind {
                SegmentKind::Container => {
                    let manifest = self.manifest(&socpak)?;
                    let own = children(&manifest);
                    fn names(v: &[Element]) -> Vec<Option<&str>> {
                        v.iter().map(|c| c.attr("entityName")).collect()
                    }
                    let step = seam(placement::select_container(seg, &names(&inline), &names(&own)))
                        .with_context(|| format!("{} under {socpak}", at()))?;
                    let c = inline.iter().chain(own.iter()).nth(step.index as usize).unwrap();
                    let name = attr(c, "name")?.to_owned();
                    let p = Placement {
                        step,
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
                    let guids: Vec<&str> = entities.iter().filter_map(|e| e.attr("EntityCryGUID")).collect();
                    let step = seam(placement::select_entity(seg, &guids))
                        .with_context(|| format!("{} in {socpak}", at()))?;
                    let e = &entities[step.index as usize];
                    let authored = attr(e, "EntityCryGUID")?;
                    ensure!(authored == seg.name, "{}: the archive spells this GUID {authored}", at());
                    out.push(Placement {
                        step,
                        socpak: String::new(),
                        guid: authored.to_owned(),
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
