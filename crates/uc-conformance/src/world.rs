//! WP-F3 cross-target witness (`docs/work-packages/WP-F3-world-pack.md` §7): the world extractor's archive-independent
//! code over synthetic inputs, hashed into one line that `scripts/check_determinism.ps1` compares between Windows and
//! Linux. It runs the production traversal (`uc_world_walk::Walker`, which `scviewer-core::world_pack` uses) over a
//! synthetic container tree written as archive XML, and the shared seam (`uc_rules::placement`): exact decimals, the
//! basis change `K`, F4's quaternion rounding, XML parsing, segment matching over inline and manifest children, the
//! traversal order with a container and an entity at one index, nearest kept ancestors, and integer composition
//! through a rotated unkept container; and WP-F5's schema-2 atmosphere fields through the production extraction
//! (`uc_world_walk::atmosphere`: the falloff's override or class, the `F32` and decimal conversions). Extraction
//! itself reads the archive and runs at prep, on Windows; its pack is compared across targets by `uc-bot --pack`
//! (decode and re-encode to the same section digests). The unit test checks the walker against an independent walk of
//! the same tree.
#[cfg(test)]
use uc_pack::world::SegmentKind;
use uc_pack::world::{Field, Interpreted, Model, Provenance, Raw, Segment, path_id};
use std::collections::BTreeMap;
use uc_rules::placement::{self, Rigid, Step};
use uc_world_walk::{Tree, Walker};

/// Float text as object containers write it: long fractions, exponents, signs, integers.
const DECIMALS: &[&str] = &[
    "-3998772.2463429999",
    "12850457093",
    "-0.00077375167529680766",
    "-1.110223e-16",
    "1.6653345e-16",
    "572120.27385300002",
    "0.5",
    "-0.5000005",
    "41000000",
    "9.81000042",
];
/// Rotations as written, `(w, x, y, z)` text.
const QUATS: &[&str] = &[
    "0.96340883,0.12298997,-0.15411597,-0.18156298",
    "0.63022727,0.17366207,-0.43397915,0.61993325",
    "1,0,0,-1.110223e-16",
    "0,0,0,1",
    "0.9961946,0,0,-0.087156631",
    "0.38268343,0.5,-0.5,0.59238",
];

/// A synthetic container: its `@entityName`, placement text, the children nested under it in its parent's manifest
/// (inline), its own manifest's children and its SOC's entities (`EntityCryGUID`, `Pos`, `Rotate`).
struct Node {
    name: Option<&'static str>,
    pos: &'static str,
    rot: &'static str,
    inline: Vec<Node>,
    manifest: Vec<Node>,
    entities: Vec<(&'static str, &'static str, &'static str)>,
}
fn node(name: Option<&'static str>, pos: &'static str, rot: &'static str) -> Node {
    Node { name, pos, rot, inline: vec![], manifest: vec![], entities: vec![] }
}
/// A system with an orbital tree inline, a body's own manifest children, a rotated unkept wrapper and a SOC whose
/// first entity sits at the same index as the first container child.
fn system() -> Node {
    let mut star = node(Some("Star"), "0,0,0", "1,0,0,0");
    star.inline = vec![
        node(Some("Body"), "12850457093,0,0", "1,0,0,0"),
        node(Some("Lagrange"), "11565411328,0,0", "1,0,0,0"),
    ];
    let mut wrap = node(Some("Wrap"), "-7167.4588388972334,704.47257491329219,192.00058927270584", "0.70710678,0.70710678,0,0");
    wrap.manifest = vec![node(Some("Inner"), "-3998772.2463429999,-262923.20306999999,-484614.27223299997", "0.96340883,0.12298997,-0.15411597,-0.18156298")];
    wrap.entities = vec![("44f4f4af-5187-b4e5-1803-d07493c99cbe", "1714.8656193061088,2054.9585196432181,-105", "0.92387897,0,0,0.38268477")];
    star.manifest = vec![node(None, "1,1,1", "1,0,0,0"), wrap];
    star.entities = vec![
        ("4b02b14a-dfae-b58f-c25f-701fde9b74b1", "-808.00863416554512,-823.99837670644422,-4.313102352200076", "0,0,0,1"),
        ("492cc41b-0a65-15cc-29d6-4af9fcf195bb", "-520.00861916554516,-823.99837670644422,-4.313102352200076", "0,0,0,1"),
    ];
    let mut root = node(Some("sys"), "0,0,0", "1,0,0,0");
    root.manifest = vec![star, node(Some("Skybox"), "0,0,0", "1,0,0,0")];
    root
}
/// The kept frames, listed out of order (paths below the root; `e:` marks an entity segment).
const KEPT: &[&[&str]] = &[
    &["Star", "Wrap", "Inner"],
    &["Star", "e:4b02b14a-dfae-b58f-c25f-701fde9b74b1"],
    &["Star"],
    &["Star", "Lagrange"],
    &["Star", "Body"],
    &["Star", "Wrap", "e:44f4f4af-5187-b4e5-1803-d07493c99cbe"],
];
/// A container's socpak in the synthetic archive.
fn socpak(n: &Node) -> String {
    format!("{}.socpak", n.name.unwrap_or("anon").to_ascii_lowercase())
}
/// A `ChildObjectContainers/Child` element, with its inline children nested in it.
fn child_xml(n: &Node, out: &mut String) {
    out.push_str(&format!("<Child name=\"{}\" guid=\"g-{}\" pos=\"{}\" rot=\"{}\"", socpak(n), n.name.unwrap_or("anon"), n.pos, n.rot));
    if let Some(name) = n.name {
        out.push_str(&format!(" entityName=\"{name}\""));
    }
    out.push('>');
    if !n.inline.is_empty() {
        out.push_str("<ChildObjectContainers>");
        for c in &n.inline {
            child_xml(c, out);
        }
        out.push_str("</ChildObjectContainers>");
    }
    out.push_str("</Child>");
}
fn archive_of(n: &Node, manifests: &mut Vec<(String, String)>, socs: &mut Vec<(String, String, String)>) {
    let mut xml = format!("<ObjectContainer name=\"{}\"><ChildObjectContainers>", n.name.unwrap_or("anon"));
    for c in &n.manifest {
        child_xml(c, &mut xml);
    }
    xml.push_str("</ChildObjectContainers></ObjectContainer>");
    manifests.push((socpak(n), xml));
    if !n.entities.is_empty() {
        let mut soc = String::from("<Entities>");
        for (guid, pos, rot) in &n.entities {
            soc.push_str(&format!("<Entity EntityClass=\"X\" EntityCryGUID=\"{guid}\" Pos=\"{pos}\" Rotate=\"{rot}\"/>"));
        }
        soc.push_str("</Entities>");
        let stem = socpak(n).trim_end_matches(".socpak").to_owned();
        socs.push((socpak(n), format!("{stem}.soc"), soc));
    }
    for c in n.inline.iter().chain(&n.manifest) {
        archive_of(c, manifests, socs);
    }
}
/// The synthetic tree as archive text: manifests and SOCs by socpak.
struct Synthetic {
    manifests: BTreeMap<String, String>,
    socs: BTreeMap<String, Vec<(String, Vec<String>)>>,
}
impl Synthetic {
    fn new(root: &Node) -> Self {
        let (mut manifests, mut socs) = (vec![], vec![]);
        archive_of(root, &mut manifests, &mut socs);
        let mut s = Synthetic { manifests: manifests.into_iter().collect(), socs: BTreeMap::new() };
        for (socpak, member, xml) in socs {
            s.socs.entry(socpak).or_default().push((member, vec![xml]));
        }
        s
    }
}
impl Tree for Synthetic {
    fn manifest_text(&self, socpak: &str) -> anyhow::Result<String> {
        self.manifests.get(socpak).cloned().ok_or_else(|| anyhow::anyhow!("no manifest {socpak}"))
    }
    fn socs(&self, socpak: &str) -> anyhow::Result<Vec<(String, Vec<String>)>> {
        Ok(self.socs.get(socpak).cloned().unwrap_or_default())
    }
}
/// The production walk of each kept path: its steps and placements.
fn walked(root: &Node, paths: &[Vec<Segment>]) -> Vec<(Vec<Step>, Vec<Rigid>)> {
    let tree = Synthetic::new(root);
    let walker = Walker::new(&tree, &socpak(root));
    paths
        .iter()
        .map(|p| {
            let placed = walker.walk(p).expect("synthetic walk");
            (placed.iter().map(|x| x.step).collect(), placed.iter().map(|x| x.rigid().expect("synthetic")).collect())
        })
        .collect()
}
fn path(names: &[&str]) -> Vec<Segment> {
    names
        .iter()
        .map(|n| match n.strip_prefix("e:") {
            Some(g) => Segment::entity(g),
            None => Segment::container(*n),
        })
        .collect()
}
/// An independent walk over the `Node` tree, for the unit test: each segment's step and its placement.
#[cfg(test)]
fn walk(root: &Node, path: &[Segment]) -> (Vec<Step>, Vec<Rigid>) {
    let (mut steps, mut rigids) = (vec![], vec![]);
    let mut at = root;
    for seg in path {
        match seg.kind {
            SegmentKind::Container => {
                let names = |v: &[Node]| v.iter().map(|n| n.name).collect::<Vec<_>>();
                let step = placement::select_container(seg, &names(&at.inline), &names(&at.manifest)).expect("synthetic");
                at = at.inline.iter().chain(&at.manifest).nth(step.index as usize).unwrap();
                rigids.push(Rigid::authored(at.pos, at.rot).expect("synthetic"));
                steps.push(step);
            }
            SegmentKind::Entity => {
                let guids: Vec<&str> = at.entities.iter().map(|e| e.0).collect();
                let step = placement::select_entity(seg, &guids).expect("synthetic");
                let (_, pos, rot) = at.entities[step.index as usize];
                rigids.push(Rigid::authored(pos, rot).expect("synthetic"));
                steps.push(step);
            }
        }
    }
    (steps, rigids)
}

/// The synthetic atmosphere inputs (WP-F5 §4.2–4.3) through `uc_world_walk::atmosphere`, as the extractor runs it: a
/// state template (pressure 0.9 atm and 323.15 K as DataCore `f32`s), an `AtmoHeight` of 80 km, and a class whose
/// `ProceduralEntityParams` falloff is 0, read by a pivot without an override (the class) and by one whose component
/// overrides it with 0.25. Several temperatures through the Kelvin model. One part per field: `raw/si`, raw as the
/// `F32` bits in hex or the decimal's digits and scale.
fn atmosphere() -> String {
    use uc_world_walk::Element;
    use uc_world_walk::atmosphere::{AtmosphereNotes, atmosphere_fields, pressure_falloff};
    let class = serde_json::json!({"__record_name": "EntityClassDefinition.Synthetic", "Components": [
        {"__type": "SEntityComponentRoomParams"},
        {"__type": "ProceduralEntityParams", "Atmosphere": {"PressureLinearFalloffInterpolation": 0.0, "__type": "PlanetAtmosphereParams"}}
    ]});
    let record = |id: &str| -> anyhow::Result<serde_json::Value> {
        anyhow::ensure!(id == "c-proc", "no record {id}");
        Ok(class.clone())
    };
    let pivot = |inner: &str| {
        Element::parse(&format!(
            r#"<Entity EntityClassGUID="c-proc"><PropertiesDataCore>{inner}</PropertiesDataCore></Entity>"#
        ))
        .expect("synthetic pivot")
    };
    let state = serde_json::json!({"state": {"pressure": f64::from(0.9f32), "temperature": f64::from(323.15f32)}});
    let notes = AtmosphereNotes { pressure: 0, temperature: 1, falloff: 2, height: 3 };
    let raw = |r: &Option<Raw>| match r {
        Some(Raw::F32 { bits }) => format!("{bits:08x}"),
        Some(Raw::Decimal { digits, scale }) => format!("{digits}e-{scale}"),
        other => format!("{other:?}"),
    };
    let part = |i: &Interpreted| format!("{}/{}", raw(&i.raw), i.si);
    let mut out = vec![];
    for (inner, label) in [
        (r#"<Weather __type="PlanetWeatherParams"/>"#, "plain"),
        (
            r#"<ProceduralEntity __type="ProceduralEntityParams"><Atmosphere __type="PlanetAtmosphereParams" PressureLinearFalloffInterpolation="0.25"/></ProceduralEntity>"#,
            "overridden",
        ),
    ] {
        let f = pressure_falloff(&pivot(inner), label, &record).expect("synthetic falloff");
        let fields = atmosphere_fields(&state, "80", f.raw, notes).expect("synthetic fields");
        out.push(format!("{label}={}:{}", f.source.name(), part(&fields.pressure_linear_falloff)));
        if label == "plain" {
            out.push(format!("pressure={}", part(&fields.surface_pressure)));
            out.push(format!("temperature={}", part(&fields.base_temperature)));
            out.push(format!("height={}", part(&fields.atmosphere_height)));
        }
    }
    let kelvin: Vec<String> = [1.0f32, 1.0000001, 273.15, 10_000.0]
        .iter()
        .map(|t| {
            let i = Interpreted::new(Field::BaseTemperature, Raw::F32 { bits: t.to_bits() }, Model::Kelvin, Provenance::Sourced, 0)
                .expect("synthetic temperature");
            part(&i)
        })
        .collect();
    out.push(format!("kelvin={}", kelvin.join(",")));
    out.join(" ")
}

/// One line: `world <digest> decimals=<n> quats=<n> frames=<n> <atmosphere parts>` (see [`atmosphere`]).
pub fn witness() -> String {
    let mut h = blake3::Hasher::new();
    for s in DECIMALS {
        let raw = Raw::parse_decimal(s).expect("synthetic decimal");
        h.update(format!("{raw:?}").as_bytes());
        // WP-F5 adds the Kilometres factor (10⁹) of world schema 2; its Kelvin factor applies to `F32` temperatures only,
        // which the atmosphere fields below carry (code review r6).
        for factor in [1_000_000, 3_600_000, 101_325, 1_000_000_000] {
            h.update(&raw.scaled(factor).unwrap_or(i64::MIN).to_le_bytes());
        }
    }
    let mut chain = uc_rules::flight::Quat::IDENTITY;
    for q in QUATS {
        let p = placement::orientation(q).expect("synthetic rotation");
        chain = chain.compose(p);
        for word in p.0.iter().chain(chain.0.iter()) {
            h.update(&word.to_le_bytes());
        }
        for row in p.matrix().0 {
            for m in row {
                h.update(&m.to_le_bytes());
            }
        }
    }
    // The production traversal and the placement seam: paths, the traversal order, nearest kept ancestors and the
    // composed links.
    let root = system();
    let paths: Vec<Vec<Segment>> = KEPT.iter().map(|p| path(p)).collect();
    let walked = walked(&root, &paths);
    let input: Vec<(&[Segment], &[Step])> = paths.iter().zip(&walked).map(|(p, w)| (p.as_slice(), w.0.as_slice())).collect();
    let order = placement::order(&input).expect("synthetic order");
    for &(i, parent) in &order {
        let from = parent.map_or(0, |p| paths[order[p].0].len());
        let link = placement::compose(&walked[i].1[from..]).expect("synthetic link");
        h.update(path_id(&paths[i]).as_bytes());
        h.update(&(parent.map_or(u64::MAX, |p| p as u64)).to_le_bytes());
        for s in &walked[i].0 {
            h.update(&[s.kind as u8]);
            h.update(&s.index.to_le_bytes());
        }
        for v in link.t {
            h.update(&v.to_le_bytes());
        }
        for w in link.q.0 {
            h.update(&w.to_le_bytes());
        }
    }
    // A DataCore float through one exact rounding.
    let pressure = Interpreted::new(
        Field::SurfacePressure,
        Raw::F32 { bits: 0.9f32.to_bits() },
        Model::Atmospheres,
        Provenance::Declared,
        0,
    )
    .expect("pressure");
    h.update(&pressure.si.to_le_bytes());
    // WP-F5 §4.2–4.3 through the production field extraction (code review r6): the falloff selected from a pivot's
    // override and from its class, and the four schema-2 fields, each with its raw bits, `si` and source in the line.
    let atmosphere = atmosphere();
    h.update(atmosphere.as_bytes());
    format!(
        "world {} decimals={} quats={} frames={} {atmosphere}",
        h.finalize(),
        DECIMALS.len(),
        QUATS.len(),
        order.len()
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_synthetic_route_orders_and_composes() {
        let root = system();
        let paths: Vec<Vec<Segment>> = KEPT.iter().map(|p| path(p)).collect();
        // The production walker agrees with an independent walk of the same tree (review r2, r3).
        let hand: Vec<_> = paths.iter().map(|p| walk(&root, p)).collect();
        let walked = walked(&root, &paths);
        assert_eq!(walked, hand);
        let input: Vec<(&[Segment], &[Step])> =
            paths.iter().zip(&walked).map(|(p, w)| (p.as_slice(), w.0.as_slice())).collect();
        let order = placement::order(&input).unwrap();
        let names: Vec<String> = order.iter().map(|(i, _)| path_id(&paths[*i])).collect();
        // Star; its inline children (Body, Lagrange) before its manifest's (Wrap's subtree); then its entity at index 0.
        assert_eq!(
            names,
            [
                "c4:Star@0;",
                "c4:Star@0;c4:Body@0;",
                "c4:Star@0;c8:Lagrange@0;",
                "c4:Star@0;c4:Wrap@0;c5:Inner@0;",
                "c4:Star@0;c4:Wrap@0;e36:44f4f4af-5187-b4e5-1803-d07493c99cbe@0;",
                "c4:Star@0;e36:4b02b14a-dfae-b58f-c25f-701fde9b74b1@0;",
            ]
        );
        assert!(order[1..].iter().all(|(_, p)| *p == Some(0)));
        // Inner composes Wrap (rotated, unkept) and its own placement: two factors.
        let inner = order.iter().position(|(i, _)| *i == 0).unwrap();
        assert_eq!(walked[order[inner].0].1[1..].len(), 2);
        assert!(witness().starts_with("world ") && witness().contains(" frames=6 "));
        // The atmosphere parts: the class without an override, the override when set (code review r6).
        let a = atmosphere();
        assert!(a.starts_with("plain=class:00000000/0 pressure=3f666666/91192 "), "{a}");
        assert!(a.contains(" overridden=override:3e800000/250000 "), "{a}");
        assert!(a.contains(" height=80e-0/80000000000 "), "{a}");
    }
}
