//! The world-pack extractor's unit tests: exact decimals and the basis `K`, segment matching by `@entityName`,
//! integer link composition, kinds, grids, landing pad ids and the route file.
use super::*;
use uc_pack::world::SegmentKind;
use uc_rules::placement::{Rigid, orientation, pack_quat_f64, position_um};

/// An in-memory archive: `(socpak, suffix)` members, SOC chunk texts, mount hierarchies and records by GUID.
#[derive(Default)]
struct Mem {
    members: BTreeMap<(String, String), Vec<u8>>,
    socs: BTreeMap<String, Vec<(String, Vec<String>)>>,
    hierarchies: BTreeMap<String, Vec<(String, String)>>,
    records: BTreeMap<String, J>,
    files: BTreeMap<String, Vec<u8>>,
}
impl Mem {
    fn manifest(self, socpak: &str, xml: &str) -> Self {
        self.member(socpak, ".xml", xml)
    }
    fn member(mut self, socpak: &str, suffix: &str, text: &str) -> Self {
        self.members.insert((socpak.to_ascii_lowercase(), suffix.into()), text.as_bytes().to_vec());
        self
    }
    fn soc(mut self, socpak: &str, member: &str, xml: &str) -> Self {
        self.socs.entry(socpak.to_ascii_lowercase()).or_default().push((member.into(), vec![xml.into()]));
        self
    }
    fn hierarchy(mut self, socpak: &str, nodes: &[(&str, &str)]) -> Self {
        self.hierarchies
            .insert(socpak.to_ascii_lowercase(), nodes.iter().map(|(n, p)| (n.to_string(), p.to_string())).collect());
        self
    }
    fn file(mut self, path: &str, bytes: Vec<u8>) -> Self {
        self.files.insert(path.to_ascii_lowercase(), bytes);
        self
    }
    fn record(mut self, id: &str, j: J) -> Self {
        self.records.insert(id.into(), j);
        self
    }
}
impl Tree for Mem {
    fn manifest_text(&self, socpak: &str) -> Result<String> {
        Ok(String::from_utf8(self.member(socpak, ".xml")?)?)
    }
    fn socs(&self, socpak: &str) -> Result<Vec<(String, Vec<String>)>> {
        Ok(self.socs.get(&socpak.to_ascii_lowercase()).cloned().unwrap_or_default())
    }
}
impl Source for Mem {
    fn member(&self, socpak: &str, suffix: &str) -> Result<Vec<u8>> {
        self.members
            .get(&(socpak.to_ascii_lowercase(), suffix.into()))
            .cloned()
            .with_context(|| format!("no {socpak} {suffix}"))
    }
    fn has_member(&self, socpak: &str, suffix: &str) -> Result<bool> {
        Ok(self.members.contains_key(&(socpak.to_ascii_lowercase(), suffix.into())))
    }
    fn hierarchy(&self, socpak: &str) -> Result<Vec<(String, String)>> {
        self.hierarchies.get(&socpak.to_ascii_lowercase()).cloned().with_context(|| format!("no hierarchy {socpak}"))
    }
    fn record(&self, id: &str) -> Result<J> {
        self.records.get(id).cloned().with_context(|| format!("no record {id}"))
    }
    fn file(&self, path: &str) -> Result<Vec<u8>> {
        self.files.get(&path.to_ascii_lowercase()).cloned().with_context(|| format!("no file {path}"))
    }
}
fn c(name: &str) -> Segment {
    Segment::container(name)
}

#[test]
fn positions_are_exact_micrometres_in_the_pack_basis() {
    // M2, Green Glade in L1: 17 significant digits, each rounded once half away from zero, then (x, y, z) → (y, x, z).
    let p = position_um("-3998772.2463429999,-262923.20306999999,-484614.27223299997").unwrap();
    assert_eq!(p, [-262_923_203_070, -3_998_772_246_343, -484_614_272_233]);
    // M1, Hurston 1.285 × 10¹⁰ m out: beyond i32 millimetres, exact in i64 micrometres.
    assert_eq!(position_um("12850457093,0,0").unwrap(), [0, 12_850_457_093_000_000, 0]);
}

#[test]
fn half_micrometres_and_exponents() {
    // Exponents fold into the scale; a half micrometre rounds away from zero on both signs.
    assert_eq!(position_um("0.0000005,-0.0000005,-1.110223e-16").unwrap(), [-1, 1, 0]);
    assert_eq!(position_um("1e3,2.5E-6,0").unwrap(), [3, 1_000_000_000, 0]);
    assert!(position_um("1,2").is_err());
    assert!(position_um("1,2,x").is_err());
}

/// Rotate `v` by the unit quaternion `(x, y, z, w)` in `f64`.
fn rotate(q: [f64; 4], v: [f64; 3]) -> [f64; 3] {
    let n = (q.iter().map(|c| c * c).sum::<f64>()).sqrt();
    let [x, y, z, w] = q.map(|c| c / n);
    let m = [
        [1. - 2. * (y * y + z * z), 2. * (x * y - w * z), 2. * (x * z + w * y)],
        [2. * (x * y + w * z), 1. - 2. * (x * x + z * z), 2. * (y * z - w * x)],
        [2. * (x * z - w * y), 2. * (y * z + w * x), 1. - 2. * (x * x + y * y)],
    ];
    m.map(|r| r[0] * v[0] + r[1] * v[1] + r[2] * v[2])
}

#[test]
fn green_glades_rotation_is_conjugated_by_k() {
    // The non-identity witness (WP-F3 §1, out/f3/evidence/basis_check.txt): Green Glade's R applied to Cry eₓ is
    // (0.886566299, −0.387748211, 0.252292533); in the pack that is K R K⁻¹ applied to K eₓ = e_y.
    let rot = "0.96340883,0.12298997,-0.15411597,-0.18156298";
    let q = pack_quat_f64(rot).unwrap();
    let got = rotate(q, [0., 1., 0.]);
    let want = [-0.387748211, 0.886566299, 0.252292533];
    for i in 0..3 {
        assert!((got[i] - want[i]).abs() < 5e-9, "{got:?} vs {want:?}");
    }
    // Copying the components through (or only swapping them) misplaces the station.
    let [w, x, y, z] = [0.96340883, 0.12298997, -0.15411597, -0.18156298];
    for wrong in [[x, y, z, w], [y, x, z, w]] {
        let g = rotate(wrong, [0., 1., 0.]);
        assert!((0..3).any(|i| (g[i] - want[i]).abs() > 1e-3), "{wrong:?}");
    }
    // The stored quaternion is F4's canonical rounding of the conjugated components.
    let stored = orientation(rot).unwrap();
    assert!(stored.is_canonical());
    assert_eq!(stored, Quat::normalise(q).unwrap());
    // A negative w is canonicalised to the same rotation.
    assert_eq!(orientation("-1,0,0,0").unwrap(), Quat::IDENTITY);
    // 180° about Cry z stays 180° about pack z, in canonical sign.
    assert_eq!(orientation("0,0,0,1").unwrap(), Quat([0, 0, 1 << 30, 0]));
}

#[test]
fn composition_runs_right_to_left() {
    // A gateway rotated 90° about pack z and translated, with a child translated along x: the child lands at
    // t₁ + R t₂ = (1000, 2000 + 5,000,000, 3000) µm, computed independently.
    let s = std::f64::consts::FRAC_1_SQRT_2;
    let gateway = Rigid { t: [1000, 2000, 3000], q: Quat::normalise([0., 0., s, s]).unwrap() };
    let child = Rigid { t: [5_000_000, 0, 0], q: Quat::IDENTITY };
    let placed = gateway.then(child).unwrap();
    assert_eq!(placed.t, [1000, 5_002_000, 3000]);
    assert_eq!(placed.q, gateway.q);
    // The reverse order would give (5,001,000, 2000, 3000): the direction matters.
    assert_ne!(child.then(gateway).unwrap().t, placed.t);
    // A general rotation agrees with an f64 computation within the quantised matrix bound per component
    // (WP-F3 §6: √3 · 2⁻³¹ · ‖c‖ + ½), and orientations compose.
    let q1 = orientation("0.96340883,0.12298997,-0.15411597,-0.18156298").unwrap();
    let q2 = orientation("0.92387897,0,0,0.38268477").unwrap();
    let a = Rigid { t: [-262_923_203_070, -3_998_772_246_343, -484_614_272_233], q: q1 };
    let b = Rigid { t: position_um("1714.8656193061088,2054.9585196432181,-105").unwrap(), q: q2 };
    let ab = a.then(b).unwrap();
    let r = rotate(q1.0.map(f64::from), b.t.map(|v| v as f64));
    let norm = b.t.iter().map(|&v| (v as f64).powi(2)).sum::<f64>().sqrt();
    for i in 0..3 {
        let bound = 3f64.sqrt() * (2f64).powi(-31) * norm + 0.5;
        assert!((ab.t[i] as f64 - (a.t[i] as f64 + r[i])).abs() <= bound, "{i}: {:?} vs {r:?}", ab.t);
    }
    assert_eq!(ab.q, q1.compose(q2));
}

fn tree() -> Mem {
    Mem::default()
        .manifest(
            "sys.socpak",
            r#"<ObjectContainer name="sys"><ChildObjectContainers>
                 <Child name="star.socpak" entityName="Star" guid="g-star" pos="0,0,0" rot="1,0,0,0" starMapRecord="r-star">
                   <ChildObjectContainers>
                     <Child name="dup.socpak" entityName="Planet" guid="g-planet" pos="100,0,0" rot="1,0,0,0" starMapRecord="r-planet"/>
                     <Child name="dup.socpak" entityName="L1" guid="g-l1" pos="50,0,0" rot="1,0,0,0" starMapRecord="r-l1"/>
                   </ChildObjectContainers>
                 </Child>
               </ChildObjectContainers></ObjectContainer>"#,
        )
        .manifest(
            "star.socpak",
            r#"<ObjectContainer name="star"><ChildObjectContainers>
                 <Child name="L1" entityName="Outer" guid="g-outer" pos="7,0,0" rot="1,0,0,0"/>
                 <Child name="wrap.socpak" entityName="Wrap" guid="g-wrap" pos="10,0,0" rot="0.70710678,0.70710678,0,0"/>
                 <Child name="wrap.socpak" entityName="Wrap2" guid="g-wrap2" pos="20,0,0" rot="1,0,0,0"/>
                 <Child name="body.socpak" entityName="Moon" guid="g-moon" pos="30,0,0" rot="1,0,0,0"/>
               </ChildObjectContainers></ObjectContainer>"#,
        )
        // An unkept body would lose its ALE's grid: no PhysicsGrid in its manifest, only the ALE.
        .manifest(
            "body.socpak",
            r#"<ObjectContainer name="body"><ChildObjectContainers>
                 <Child name="inner.socpak" entityName="Base" guid="g-base" pos="0,0,1" rot="1,0,0,0"/>
               </ChildObjectContainers></ObjectContainer>"#,
        )
        .member("body.socpak", ".ale", "ale")
        // A rotated container with nothing to lose (no grid, map record or binding), holding one child.
        .manifest(
            "wrap.socpak",
            r#"<ObjectContainer name="wrap"><ChildObjectContainers>
                 <Child name="inner.socpak" entityName="Inner" guid="g-inner" pos="0,1,0" rot="1,0,0,0"/>
               </ChildObjectContainers></ObjectContainer>"#,
        )
        .manifest("inner.socpak", r#"<ObjectContainer name="inner"/>"#)
        // Star's SOC: a gateway entity at SOC index 0 (Planet is the container at index 0 under Star).
        .soc(
            "star.socpak",
            "star.soc",
            r#"<Entities><Entity Name="gw" EntityClass="Gw" EntityClassGUID="c-gw" EntityCryGUID="e-gw" Pos="0,3,0" Rotate="0,0,0,1"/></Entities>"#,
        )
        .record(
            "c-gw",
            serde_json::json!({"__record_name": "EntityClassDefinition.Gw",
                "Components": [{"__type": "SInstancedInteriorGatewayParams", "gatewaySize": 5, "instance": "i-hab"}]}),
        )
        .record(
            "i-hab",
            serde_json::json!({"__record_name": "EntityClassDefinition.Hab",
                "Components": [{"__type": "SObjectContainerComponentParams", "objectContainer": "ObjectContainers/hab.socpak"}]}),
        )
        .manifest(
            "Data/ObjectContainers/hab.socpak",
            r#"<ObjectContainer name="hab">
                 <PhysicsGridPart shape="visarea"><AABB min="-1,-1,-1" max="1,1,1"/></PhysicsGridPart>
                 <PhysicsGrid inheritGravity="0" gravity="0,0,-9.8100004"/>
               </ObjectContainer>"#,
        )
        .record("t-star", serde_json::json!({"onParentSurface": false}))
        .record("t-city", serde_json::json!({"onParentSurface": true}))
        .manifest(
            "dup.socpak",
            r#"<ObjectContainer name="dup">
                 <PhysicsGridPart shape="sphere"><AABB min="-4,-4,-4" max="4,4,4"/></PhysicsGridPart>
                 <PhysicsGrid inheritGravity="1" gravity="0,0,0" gridType="large"/>
                 <ChildObjectContainers>
                   <Child name="s.socpak" entityName="Station" guid="g-station" pos="1,2,3" rot="0.70710678,0,0,0.70710678" starMapRecord="r-station"/>
                 </ChildObjectContainers></ObjectContainer>"#,
        )
        .manifest(
            "s.socpak",
            r#"<ObjectContainer name="s">
                 <PhysicsGridPart shape="box"><AABB min="-1,-2,-3" max="4,5,6"/></PhysicsGridPart>
                 <PhysicsGrid inheritGravity="0" gravity="0.5,0,-9.8100004"/>
               </ObjectContainer>"#,
        )
        .record("r-star", serde_json::json!({"__record_name": "StarMapObject.Star", "type": "t-star", "quantumTravelData": qt()}))
        .record("r-planet", serde_json::json!({"__record_name": "StarMapObject.Planet", "type": "t-city", "quantumTravelData": qt()}))
        .record("r-l1", serde_json::json!({"__record_name": "StarMapObject.L1", "type": "t-asteroid"}))
        .record("r-station", serde_json::json!({"__record_name": "StarMapObject.Station", "type": "t-manmade"}))
}

#[test]
fn container_segments_match_entity_names_inline_and_in_the_child_manifest() {
    let mem = tree();
    let w = Walker::new(&mem, "sys.socpak");
    assert_eq!(w.root_segment().unwrap(), c("sys"));
    // Inline children (nested under Star in the system manifest) come first, then Star's own manifest's.
    let l1 = w.walk(&[c("Star"), c("L1")]).unwrap();
    assert_eq!((l1[1].step.index, l1[1].guid.as_str(), l1[1].socpak.as_str()), (1, "g-l1", "dup.socpak"));
    let outer = w.walk(&[c("Star"), c("Outer")]).unwrap();
    assert_eq!((outer[1].step.index, outer[1].guid.as_str()), (2, "g-outer"));
    // @name is never matched: two siblings share "dup.socpak", and "L1" is only Outer's @name.
    assert!(w.walk(&[c("Star"), c("dup.socpak")]).is_err());
    let l1_by_name = w.walk(&[c("Star"), c("L1")]).unwrap();
    assert_ne!(l1_by_name[1].guid, "g-outer");
    // A child's manifest children follow it: Station is in dup.socpak's own manifest.
    let station = w.walk(&[c("Star"), c("L1"), c("Station")]).unwrap();
    assert_eq!(station[2].guid, "g-station");
    // A missing name, and an occurrence beyond the unique one, are errors.
    assert!(w.walk(&[c("Star"), c("Nowhere")]).is_err());
    assert!(w.walk(&[c("Star"), Segment { kind: SegmentKind::Container, name: "L1".into(), occurrence: 1 }]).is_err());
}

#[test]
fn an_entity_name_in_both_inline_and_manifest_children_is_refused() {
    let mem = tree().manifest(
        "star.socpak",
        r#"<ObjectContainer name="star"><ChildObjectContainers>
             <Child name="other.socpak" entityName="L1" guid="g-other" pos="0,0,0" rot="1,0,0,0"/>
           </ChildObjectContainers></ObjectContainer>"#,
    );
    let w = Walker::new(&mem, "sys.socpak");
    let e = w.walk(&[c("Star"), c("L1")]).unwrap_err();
    assert!(format!("{e:#}").contains("2 children"), "{e:#}");
}

fn route(frames: serde_json::Value) -> Route {
    Route::parse(
        &serde_json::json!({
            "name": "t",
            "system": "sys.socpak",
            "kind_types": {"t-star": "Star", "t-city": "City"},
            "frames": frames,
        })
        .to_string(),
    )
    .unwrap()
}
/// A route with frames plus other top-level fields (landing areas, destinations).
fn route_with(frames: serde_json::Value, extra: serde_json::Value) -> Result<Route> {
    let mut r = serde_json::json!({
        "name": "t",
        "system": "sys.socpak",
        "kind_types": {"t-star": "Star", "t-city": "City"},
        "frames": frames,
    });
    for (k, v) in extra.as_object().unwrap() {
        r[k] = v.clone();
    }
    Route::parse(&r.to_string())
}
/// Quantum travel radii as DataCore f32 values.
fn qt() -> serde_json::Value {
    serde_json::json!({"adoptionRadius": 25000.0, "arrivalRadius": 24000.0, "obstructionRadius": 8000.0,
        "arrivalPointDetectionOffset": 10000.0})
}
fn segs(path: &[&str]) -> serde_json::Value {
    path.iter()
        .map(|n| match n.strip_prefix("e:") {
            Some(g) => serde_json::json!({"kind": "Entity", "name": g, "occurrence": 0}),
            None => serde_json::json!({"kind": "Container", "name": n, "occurrence": 0}),
        })
        .collect()
}
/// The gateway under Star as a kept interior.
fn gateway() -> serde_json::Value {
    serde_json::json!({"path": segs(&["Star", "e:e-gw"]), "guid": "e-gw", "kind": "Interior", "interior": "i-hab",
        "environment": "Data/ObjectContainers/hab.socpak"})
}
fn rf(path: &[&str], guid: &str, kind: &str) -> serde_json::Value {
    serde_json::json!({
        "path": path.iter().map(|n| serde_json::json!({"kind": "Container", "name": n, "occurrence": 0})).collect::<Vec<_>>(),
        "guid": guid,
        "kind": kind,
    })
}

#[test]
fn frames_follow_source_order_with_kinds_grids_and_links() {
    let mem = tree();
    // Listed out of order; written depth first, children in source order.
    let r = route(serde_json::json!([
        rf(&["Star", "L1", "Station"], "g-station", "Station"),
        rf(&["Star"], "g-star", "Star"),
        rf(&["Star", "L1"], "g-l1", "LagrangePoint"),
        rf(&["Star", "Planet"], "g-planet", "City"),
    ]));
    let w = extract(&mem, &r).unwrap();
    let names: Vec<&str> = w.frames.iter().map(|f| f.path.last().unwrap().name.as_str()).collect();
    assert_eq!(names, ["sys", "Star", "Planet", "L1", "Station"]);
    assert_eq!(w.frames.iter().map(|f| f.parent).collect::<Vec<_>>(), [None, Some(0), Some(1), Some(1), Some(3)]);
    let kinds: Vec<_> = w.frames.iter().map(|f| (f.kind, f.kind_provenance)).collect();
    use Provenance::*;
    assert_eq!(
        kinds,
        [
            (FrameKind::System, Sourced),
            (FrameKind::Star, Sourced),
            (FrameKind::City, Sourced),
            (FrameKind::LagrangePoint, Declared),
            (FrameKind::Station, Declared)
        ]
    );
    // L1 at Cry (50, 0, 0) m is pack (0, 50, 0); its sphere grid is 4 m, inheriting a zero vector.
    assert_eq!(w.frames[3].translation_um, [0, 50_000_000, 0]);
    let g = w.frames[3].grid.as_ref().unwrap();
    assert_eq!((&g.extent, g.inherit_gravity, g.gravity_um_s2), (&Extent::Sphere { radius_um: 4_000_000 }, true, [0; 3]));
    // The station's box and gravity are permuted by K; its link is one sourced placement.
    let s = &w.frames[4];
    assert_eq!(s.translation_um, [2_000_000, 1_000_000, 3_000_000]);
    let g = s.grid.as_ref().unwrap();
    assert_eq!(g.extent, Extent::Box { min_um: [-2_000_000, -1_000_000, -3_000_000], max_um: [5_000_000, 4_000_000, 6_000_000] });
    assert_eq!(g.gravity_um_s2, [0, 500_000, -9_810_000]);
    assert_eq!(s.link.factors, [Sourced]);
    assert!(Quat(s.orientation).is_canonical());
    // The section encodes: structural validation passes.
    uc_pack::Bundle::single("t", uc_pack::Body::World(w)).encode().unwrap();
}

#[test]
fn an_unkept_container_is_composed_into_the_link() {
    let mem = tree();
    let r = route(serde_json::json!([
        rf(&["Star"], "g-star", "Star"),
        rf(&["Star", "Wrap", "Inner"], "g-inner", "Station"),
    ]));
    let w = extract(&mem, &r).unwrap();
    let s = &w.frames[2];
    assert_eq!(s.parent, Some(1));
    assert_eq!(s.link.factors, [Provenance::Sourced, Provenance::Sourced]);
    // Wrap: 90° about Cry x at Cry (10, 0, 0) m; Inner at Cry (0, 1, 0) m in it, so Cry (10, 0, 1) m: pack (0, 10, 1).
    assert_eq!(s.translation_um, [0, 10_000_000, 1_000_000]);
    assert_eq!(s.orientation, orientation("0.70710678,0.70710678,0,0").unwrap().0);
}

#[test]
fn an_unkept_container_with_semantics_is_refused() {
    let mem = tree();
    // L1 has a physics grid and a map record: composing it away would drop both.
    let r = route(serde_json::json!([
        rf(&["Star"], "g-star", "Star"),
        rf(&["Star", "L1", "Station"], "g-station", "Station"),
    ]));
    let e = format!("{:#}", extract(&mem, &r).unwrap_err());
    assert!(e.contains("c2:L1@0;") && e.contains("starMapRecord r-l1") && e.contains("a physics grid"), "{e}");
    assert!(e.contains("must keep it as a frame"), "{e}");
    // A body known only by its ALE (its grid is the ALE's interior grid radius) is not composed away either.
    let moon = route(serde_json::json!([rf(&["Star"], "g-star", "Star"), rf(&["Star", "Moon", "Base"], "g-base", "Station")]));
    let e = format!("{:#}", extract(&mem, &moon).unwrap_err());
    assert!(e.contains("c4:Moon@0;") && e.contains("body evidence"), "{e}");
    // A binding belongs to its placement (review r2): Wrap2 binds wrap.socpak, and the unbound placement of the same
    // socpak (Wrap) is still composed into Inner's link.
    let mut wrap2 = rf(&["Star", "Wrap2"], "g-wrap2", "Station");
    wrap2["environment"] = "wrap.socpak".into();
    let both = route(serde_json::json!([
        rf(&["Star"], "g-star", "Star"),
        wrap2,
        rf(&["Star", "Wrap", "Inner"], "g-inner", "Station"),
    ]));
    let w = extract(&mem, &both).unwrap();
    let inner = w.frames.iter().find(|f| f.guid == "g-inner").unwrap();
    assert_eq!((inner.parent, inner.link.factors.len()), (Some(1), 2));
    assert_eq!(w.frames.iter().find(|f| f.guid == "g-wrap2").unwrap().environment.as_deref(), Some("wrap.socpak"));
    // Kept, L1 is a frame of its own and the station's link is one placement.
    let kept = route(serde_json::json!([
        rf(&["Star"], "g-star", "Star"),
        rf(&["Star", "L1"], "g-l1", "LagrangePoint"),
        rf(&["Star", "L1", "Station"], "g-station", "Station"),
    ]));
    let w = extract(&mem, &kept).unwrap();
    assert_eq!(w.frames[3].link.factors, [Provenance::Sourced]);
}

#[test]
fn a_kept_container_and_a_kept_entity_at_index_zero_under_one_parent() {
    let mem = tree();
    // Planet is Star's container child at index 0; the gateway is the entity at index 0 of Star's SOC.
    let r = route(serde_json::json!([gateway(), rf(&["Star", "Planet"], "g-planet", "City"), rf(&["Star"], "g-star", "Star")]));
    let w = extract(&mem, &r).unwrap();
    let names: Vec<&str> = w.frames.iter().map(|f| f.path.last().unwrap().name.as_str()).collect();
    assert_eq!(names, ["sys", "Star", "Planet", "e-gw"]);
    assert_eq!(w.frames.iter().map(|f| f.parent).collect::<Vec<_>>(), [None, Some(0), Some(1), Some(1)]);
    let g = &w.frames[3];
    assert_eq!((g.kind, g.kind_provenance), (FrameKind::Interior, Provenance::Sourced));
    assert_eq!(g.link.factors, [Provenance::Sourced, Provenance::Declared]);
    // Cry (0, 3, 0) m → pack (3, 0, 0); 180° about z.
    assert_eq!((g.translation_um, g.orientation), ([3_000_000, 0, 0], [0, 0, 1 << 30, 0]));
    assert_eq!(g.grid.as_ref().unwrap().extent, Extent::WholeFrame);
}

#[test]
fn landing_areas_resolve_their_mount_through_the_writers_hierarchy() {
    let pad = r#"<Entities><Entity Name="pad" EntityClass="LandingArea" EntityCryGUID="p-1" Pos="1,2,3"/></Entities>"#;
    let meta = r#"<LandingArea><Entity Name="pad" shipDockingClass="6" AutoRegister="1" CryGUID="p-1"/></LandingArea>"#;
    let mem = tree()
        .hierarchy("Data/ObjectContainers/hab.socpak", &[("hab", "Data/ObjectContainers/hab.socpak"), ("base", "base.socpak")])
        .soc("base.socpak", "base.soc", pad)
        .member("base.socpak", "/metadata/landingarea.xml", meta);
    let landing = |mount: &str| {
        serde_json::json!({"landing_areas": [{"frame": segs(&["Star", "e:e-gw"]),
            "environment": "Data/ObjectContainers/hab.socpak", "mount": mount, "guid": "p-1"}]})
    };
    let frames = serde_json::json!([rf(&["Star"], "g-star", "Star"), gateway()]);
    let w = extract(&mem, &route_with(frames.clone(), landing("interior/1:base")).unwrap()).unwrap();
    let l = &w.landing_areas[0];
    assert_eq!((l.frame, l.pad.as_str()), (2, "interior/1:base/p-1"));
    let class = l.docking.iter().find(|d| d.path.ends_with("/@shipDockingClass")).unwrap();
    assert!(class.path.starts_with("base/metadata/landingarea.xml"), "{}", class.path);
    assert_eq!(class.raw, Raw::Decimal { digits: 6, scale: 0 });
    // The GUID is stored as authored, whatever the route's case.
    let upper = serde_json::json!({"landing_areas": [{"frame": segs(&["Star", "e:e-gw"]),
        "environment": "Data/ObjectContainers/hab.socpak", "mount": "interior/1:base", "guid": "P-1"}]});
    let u = extract(&mem, &route_with(frames.clone(), upper).unwrap()).unwrap();
    assert_eq!((u.landing_areas[0].guid.as_str(), u.landing_areas[0].pad.as_str()), ("p-1", "interior/1:base/p-1"));
    assert_eq!(u.landing_areas[0].docking, w.landing_areas[0].docking);
    // The root mount has no such pad; a mount whose name disagrees with the writer's node, or that the writer would
    // spell otherwise, is refused (review r2).
    for bad in ["interior/0:hab", "interior/1:other", "interior/2:base", "child/1:base", "interior/01:base", "interior/1:BASE"] {
        assert!(extract(&mem, &route_with(frames.clone(), landing(bad)).unwrap()).is_err(), "{bad}");
    }
    // A frame that does not bind the landing area's environment is refused.
    let star_only = serde_json::json!({"landing_areas": [{"frame": segs(&["Star"]),
        "environment": "Data/ObjectContainers/hab.socpak", "mount": "interior/1:base", "guid": "p-1"}]});
    assert!(extract(&mem, &route_with(frames, star_only).unwrap()).is_err());
}

#[test]
fn the_extractor_decides_marker_provenance() {
    let mem = tree();
    let frames = serde_json::json!([rf(&["Star"], "g-star", "Star"), rf(&["Star", "Planet"], "g-planet", "City")]);
    let dest = serde_json::json!({"destinations": [
        {"frame": segs(&["Star"]), "record": "r-star"},
        {"frame": segs(&["Star", "Planet"]), "record": "r-planet", "note": "extra"}
    ]});
    let w = extract(&mem, &route_with(frames.clone(), dest).unwrap()).unwrap();
    // The star's record is placed on the star frame and its type is not on a parent's surface: Sourced.
    let (s, p) = (&w.destinations[0], &w.destinations[1]);
    assert_eq!((s.frame, s.marker_um, s.marker_provenance), (1, [0; 3], Provenance::Sourced));
    assert_eq!(s.arrival_radius_um, 24_000_000_000);
    // The planet's type is on its parent's surface: the pivot is only the declared fallback, with its reason.
    assert_eq!((p.frame, p.marker_provenance), (2, Provenance::Declared));
    let note = &w.notes[p.note as usize];
    assert!(note.contains("declared") && note.contains("onParentSurface") && note.ends_with("; extra"), "{note}");
    // The route cannot claim a provenance, and a record that is not the frame's own is refused.
    let claim = serde_json::json!({"destinations": [{"frame": segs(&["Star"]), "record": "r-star", "marker_provenance": "Sourced"}]});
    assert!(route_with(frames.clone(), claim).is_err());
    let other = serde_json::json!({"destinations": [{"frame": segs(&["Star"]), "record": "r-planet"}]});
    assert!(extract(&mem, &route_with(frames, other).unwrap()).is_err());
}

#[test]
fn pinned_guids_and_kinds_are_checked() {
    let mem = tree();
    let wrong_guid = route(serde_json::json!([rf(&["Star"], "g-other", "Star")]));
    assert!(extract(&mem, &wrong_guid).is_err());
    // The star's map type identifies a star; a route stating a city is refused.
    let wrong_kind = route(serde_json::json!([rf(&["Star"], "g-star", "City")]));
    assert!(extract(&mem, &wrong_kind).is_err());
    let mut pinned = rf(&["Star"], "g-star", "Star");
    pinned["star_map_record"] = "r-other".into();
    assert!(extract(&mem, &route(serde_json::json!([pinned]))).is_err());
    let twice = route(serde_json::json!([rf(&["Star"], "g-star", "Star"), rf(&["Star"], "g-star", "Star")]));
    assert!(extract(&mem, &twice).is_err());
}

#[test]
fn kinds_from_map_types() {
    let table = BTreeMap::from([("T-STAR".to_string(), FrameKind::Star), ("t-planet".into(), FrameKind::Body)]);
    // Two placements of one class, told apart by their map types.
    assert_eq!(resolve_kind(FrameKind::Star, Some("t-star"), &table).unwrap(), Provenance::Sourced);
    assert_eq!(resolve_kind(FrameKind::Body, Some("t-planet"), &table).unwrap(), Provenance::Sourced);
    assert_eq!(resolve_kind(FrameKind::LagrangePoint, Some("t-asteroid"), &table).unwrap(), Provenance::Declared);
    assert_eq!(resolve_kind(FrameKind::Station, None, &table).unwrap(), Provenance::Declared);
    assert!(resolve_kind(FrameKind::Body, Some("t-star"), &table).is_err());
}

#[test]
fn the_pad_id_follows_the_pinned_mount() {
    let guid = "46d590e9-f0bf-7437-7d9d-5db8525235b6";
    let a = landing_area(3, "env.socpak", "interior/0:env", guid, vec![]);
    assert_eq!(a.pad, "interior/0:env/46d590e9-f0bf-7437-7d9d-5db8525235b6");
    let b = landing_area(3, "env.socpak", "interior/7:env", guid, vec![]);
    assert_eq!(b.pad, "interior/7:env/46d590e9-f0bf-7437-7d9d-5db8525235b6");
    assert_eq!((b.mount.as_str(), b.guid.as_str(), b.frame), ("interior/7:env", a.guid.as_str(), 3));
}

/// Review r2: an entity segment is spelled as the archive spells the GUID, so one placement has one path.
#[test]
fn an_entity_segment_keeps_the_archives_spelling() {
    let mem = tree();
    let mut gw = gateway();
    gw["path"] = segs(&["Star", "e:E-GW"]);
    let e = format!("{:#}", extract(&mem, &route(serde_json::json!([rf(&["Star"], "g-star", "Star"), gw]))).unwrap_err());
    assert!(e.contains("spells this GUID e-gw"), "{e}");
}

/// Review r2: a marker entity in the destination's own SOCs is the marker, at its position; two are refused.
#[test]
fn a_marker_entity_is_the_marker() {
    let marker = r#"<Entities>
        <Entity Name="gw" EntityClass="Gw" EntityClassGUID="c-gw" EntityCryGUID="e-gw" Pos="0,3,0" Rotate="0,0,0,1"/>
        <Entity Name="qt" EntityClass="QuantumTravelMarker" EntityCryGUID="e-qt" Pos="1,2,3"/></Entities>"#;
    let frames = serde_json::json!([rf(&["Star"], "g-star", "Star")]);
    let dest = serde_json::json!({"destinations": [{"frame": segs(&["Star"]), "record": "r-star"}]});
    let mut mem = tree();
    mem.socs.clear();
    let mem = mem.soc("star.socpak", "star.soc", marker);
    let w = extract(&mem, &route_with(frames.clone(), dest.clone()).unwrap()).unwrap();
    let d = &w.destinations[0];
    // Cry (1, 2, 3) m in the star's frame: pack (2, 1, 3) m.
    assert_eq!((d.marker_um, d.marker_provenance), ([2_000_000, 1_000_000, 3_000_000], Provenance::Sourced));
    assert!(w.notes[d.note as usize].contains("e-qt"));
    // A marker entity with no EntityCryGUID is still the marker (review r3).
    let anonymous = r#"<Entities><Entity EntityClass="QuantumTravelMarker" Pos="1,2,3"/></Entities>"#;
    let mut mem = tree();
    mem.socs.clear();
    let mem = mem.soc("star.socpak", "star.soc", anonymous);
    let w = extract(&mem, &route_with(frames.clone(), dest.clone()).unwrap()).unwrap();
    assert_eq!((w.destinations[0].marker_um, w.destinations[0].marker_provenance), ([2_000_000, 1_000_000, 3_000_000], Provenance::Sourced));
    assert!(w.notes[w.destinations[0].note as usize].contains("no EntityCryGUID"));
    // An entity that references the record counts as well; with the marker, that is two.
    let two = r#"<Entities>
        <Entity Name="qt" EntityClass="QuantumTravelMarker" EntityCryGUID="e-qt" Pos="1,2,3"/>
        <Entity Name="ref" EntityClass="Other" EntityCryGUID="e-ref" Pos="0,0,0"><Props record="R-STAR"/></Entity></Entities>"#;
    let mut mem = tree();
    mem.socs.clear();
    let mem = mem.soc("star.socpak", "star.soc", two);
    let e = format!("{:#}", extract(&mem, &route_with(frames.clone(), dest.clone()).unwrap()).unwrap_err());
    assert!(e.contains("2 marker entities"), "{e}");
    // A reference inside a nested Entity is that entity's alone: one marker, at the nested entity's position.
    let nested = r#"<Entities><Entity EntityClass="Group" Pos="9,9,9">
        <Entity EntityClass="Other" EntityCryGUID="e-in" Pos="1,2,3"><Props record="r-star"/></Entity></Entity></Entities>"#;
    let mut mem = tree();
    mem.socs.clear();
    let mem = mem.soc("star.socpak", "star.soc", nested);
    let w = extract(&mem, &route_with(frames.clone(), dest.clone()).unwrap()).unwrap();
    assert_eq!(w.destinations[0].marker_um, [2_000_000, 1_000_000, 3_000_000]);
    assert!(w.notes[w.destinations[0].note as usize].contains("e-in"));
}

#[test]
fn a_visarea_grid_is_a_declared_whole_frame() {
    let root = Element::parse(
        r#"<ObjectContainer name="h">
             <PhysicsGridPart shape="visarea"><AABB min="-128,-24,-227" max="128,344,0.5"/></PhysicsGridPart>
             <PhysicsGrid inheritGravity="0" gravity="0,0,-9.8100004"/>
           </ObjectContainer>"#,
    )
    .unwrap();
    let mut notes = Notes::default();
    let g = manifest_grid(&root, "id", "h.xml", &mut notes).unwrap().unwrap();
    assert_eq!((g.extent, g.extent_provenance, g.inherit_gravity), (Extent::WholeFrame, Provenance::Declared, false));
    assert_eq!(g.gravity_um_s2, [0, 0, -9_810_000]);
    assert!(notes.0[g.note as usize].contains("declared WholeFrame"));
    let none = Element::parse(r#"<ObjectContainer name="e"/>"#).unwrap();
    assert!(manifest_grid(&none, "id", "e.xml", &mut notes).unwrap().is_none());
}

#[test]
fn the_phase1_route_parses() {
    let r = Route::parse(include_str!("../../../game/Config/World/phase1-route.json")).unwrap();
    assert_eq!(r.name, "phase1");
    assert_eq!(r.frames.len(), 7);
    let interiors: Vec<_> = r.frames.iter().filter(|f| f.kind == FrameKind::Interior).collect();
    assert_eq!(interiors.len(), 2);
    for i in interiors {
        assert_eq!(i.path.last().unwrap().kind, SegmentKind::Entity);
        assert_eq!(i.path.last().unwrap().name, i.guid);
        assert!(i.note.as_deref().unwrap().contains("pending the owner's choice"));
    }
    let mounts: Vec<&str> = r.landing_areas.iter().map(|l| l.mount.as_str()).collect();
    assert_eq!(mounts, ["interior/0:rs_ext_hur-l1", "interior/1:hangar_xltop_001", "interior/3:hangar_lrgfrnt_001"]);
    assert_eq!(r.destinations.len(), 3);
    assert_eq!(r.kind_types.len(), 3);
    // Unknown fields, interiors without a gateway entity and entity segments mid-path are refused.
    assert!(Route::parse(r#"{"name":"x","system":"s","kind_types":{},"frames":[],"extra":1}"#).is_err());
    let bad = serde_json::json!({"name": "x", "system": "s", "kind_types": {}, "frames": [
        {"path": [{"kind": "Container", "name": "A", "occurrence": 0}], "guid": "g", "kind": "Interior", "interior": "i"}
    ]});
    assert!(Route::parse(&bad.to_string()).is_err());
    let mid = serde_json::json!({"name": "x", "system": "s", "kind_types": {}, "frames": [
        {"path": [{"kind": "Entity", "name": "g", "occurrence": 0}, {"kind": "Container", "name": "A", "occurrence": 0}],
         "guid": "g", "kind": "Station"}
    ]});
    assert!(Route::parse(&mid.to_string()).is_err());
}

/// A legacy DDS of one tightly packed 16-bit red plane, `w × h`, the given samples (little endian).
fn r16_dds(w: u32, h: u32, samples: &[u16]) -> Vec<u8> {
    let mut b = b"DDS ".to_vec();
    let mut header = [0u32; 31];
    header[0] = 124; // size
    header[1] = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000; // caps, height, width, pitch, pixel format
    header[2] = h;
    header[3] = w;
    header[4] = 2 * w; // pitch
    header[18] = 32; // pixel format size
    header[19] = 0x40; // RGB
    header[21] = 16; // bits
    header[22] = 0xffff; // red mask
    header[26] = 0x1000; // caps: texture
    for v in header {
        b.extend(v.to_le_bytes());
    }
    for s in samples {
        b.extend(s.to_le_bytes());
    }
    b
}

/// WP-F3 PR 2: the material's elevation slot names the map; its source's stem with `.dds` is read as one 16-bit plane,
/// row-major from row 0.
#[test]
fn the_elevation_map_follows_the_material_slot() {
    let mtl = r#"<Material Shader="PlanetTerrain"><Textures>
        <Texture Map="TexSlot3" File="textures/planets/p/p_splat.tif"/>
        <Texture Map="TexSlot8" File="textures/planets/p.v2/p_global_elev.tif"/></Textures></Material>"#;
    let mem = Mem::default()
        .file("Data/Textures/planets/p/p.mtl", mtl.as_bytes().to_vec())
        .file("Data/textures/planets/p.v2/p_global_elev.dds", r16_dds(3, 2, &[0, 1, 2, 65_535, 30_245, 7]));
    let m = elevation_map(&mem, "Data/Textures/planets/p/p.mtl").unwrap();
    assert_eq!((m.width, m.height, m.samples.as_slice()), (3, 2, &[0, 1, 2, 65_535, 30_245, 7][..]));
    assert_eq!(m.dds, "Data/textures/planets/p.v2/p_global_elev.dds");
    assert_eq!(data_path("data\\Textures/x.mtl"), "Data/Textures/x.mtl");
    // A payload that disagrees with the header, a second slot, or none, are refused.
    let short = Mem::default()
        .file("m.mtl", mtl.as_bytes().to_vec())
        .file("Data/textures/planets/p.v2/p_global_elev.dds", r16_dds(3, 2, &[0, 1, 2]));
    assert!(elevation_map(&short, "m.mtl").is_err());
    let two = r#"<Material><Texture Map="TexSlot8" File="a.tif"/><Texture Map="TexSlot8" File="b.tif"/></Material>"#;
    assert!(elevation_map(&Mem::default().file("m.mtl", two.as_bytes().to_vec()), "m.mtl").is_err());
    let none = r#"<Material><Texture Map="TexSlot3" File="a.tif"/></Material>"#;
    assert!(elevation_map(&Mem::default().file("m.mtl", none.as_bytes().to_vec()), "m.mtl").is_err());
    // A second slot without a file still makes two (review r1); a lone slot without a file is refused too.
    let fileless = r#"<Material><Texture Map="TexSlot8" File="textures/planets/p.v2/p_global_elev.tif"/><Texture Map="TexSlot8"/></Material>"#;
    let mem2 = Mem::default()
        .file("m.mtl", fileless.as_bytes().to_vec())
        .file("Data/textures/planets/p.v2/p_global_elev.dds", r16_dds(3, 2, &[0, 1, 2, 65_535, 30_245, 7]));
    let e = format!("{:#}", elevation_map(&mem2, "m.mtl").unwrap_err());
    assert!(e.contains("2 TexSlot8 textures"), "{e}");
    let lone = r#"<Material><Texture Map="TexSlot8" File=""/></Material>"#;
    assert!(elevation_map(&Mem::default().file("m.mtl", lone.as_bytes().to_vec()), "m.mtl").is_err());
}

/// Review r1: a body ALE without the terrain-only fields still serves a world export.
#[test]
fn the_world_does_not_need_terrain_fields() {
    let sphere: AleSphere = serde_json::from_str(
        r#"{"fPlanetTerrainRadius": 1000000, "physProperties": {"fGravity": -9.81000042,
            "fGravityDecayAltitude": 10000, "fInteriorGridRadius": 2000000}}"#,
    )
    .unwrap();
    assert!(sphere.negative_offset.is_none() && sphere.scale_h.is_none() && sphere.material.is_none());
    let full: AleSphere = serde_json::from_str(
        r#"{"fPlanetTerrainRadius": 1000000, "physProperties": {"fGravity": -9.81000042,
            "fGravityDecayAltitude": 10000, "fInteriorGridRadius": 2000000},
            "fNegativeOffsetWorld": 0.25, "fScaleH": 4096, "sMaterialTerrainPlanet": "Textures/p.mtl"}"#,
    )
    .unwrap();
    assert_eq!(raw_text(full.scale_h.as_deref().unwrap()).unwrap(), Raw::Decimal { digits: 4096, scale: 0 });
}

#[test]
fn ale_numbers_keep_their_text() {
    // serde_json's raw values give the exact authored text, so 2.48000002 is not widened through f64.
    let v: Box<RawValue> = serde_json::from_str("2.48000002").unwrap();
    let raw = raw_text(&v).unwrap();
    assert_eq!(raw, Raw::Decimal { digits: 248_000_002, scale: 8 });
    assert_eq!(raw.scaled(3_600_000), Some(8_928_000));
    // A DataCore f32 keeps its bits: Hurston's pressure, 91,192 Pa as atmospheres.
    let p = f32_raw(&serde_json::json!(0.8999999761581421), "p").unwrap();
    assert_eq!(p, Raw::F32 { bits: 0x3F66_6666 });
    assert_eq!(p.scaled(101_325), Some(91_192));
    assert!(f32_raw(&serde_json::json!(0.9), "p").is_err());
}

// ---- WP-F5 §4.3: the pressure falloff's source ----

/// A pivot of entity class `c-proc` with `override_xml` inside its `ProceduralEntityParams` component.
fn pivot(override_xml: &str) -> Element {
    Element::parse(&format!(
        r#"<Entity Name="planet" EntityClass="ProceduralEntity" EntityClassGUID="c-proc" EntityCryGUID="e-planet">
             <PropertiesDataCore>
               <EntityComponentAtmosphereContainer __type="SEntityComponentAtmosphereContainerParams"/>
               <ProceduralEntity __type="ProceduralEntityParams">{override_xml}</ProceduralEntity>
             </PropertiesDataCore>
           </Entity>"#
    ))
    .unwrap()
}
fn class_source(t: f64) -> Mem {
    Mem::default().record(
        "c-proc",
        serde_json::json!({"__record_name": "EntityClassDefinition.ProceduralEntity", "Components": [
            {"__type": "SEntityComponentRoomParams"},
            {"__type": "ProceduralEntityParams", "Atmosphere": {"PressureLinearFalloffInterpolation": t, "__type": "PlanetAtmosphereParams"}}
        ]}),
    )
}

#[test]
fn the_falloff_comes_from_the_class_without_an_override() {
    let (raw, source) = pressure_falloff(&class_source(0.0), &pivot(r#"<Weather __type="PlanetWeatherParams"/>"#), "p/pivot.entxml")
        .unwrap();
    assert_eq!(raw, Raw::F32 { bits: 0 });
    // The note names the class, found through the pivot's own EntityClassGUID.
    assert!(source.starts_with("EntityClassDefinition.ProceduralEntity (c-proc) Components[ProceduralEntityParams]"), "{source}");
    assert!(source.contains("no override"), "{source}");
}

#[test]
fn a_pivot_override_wins_and_is_named() {
    let src = class_source(0.0);
    let p = pivot(r#"<Atmosphere __type="PlanetAtmosphereParams" PressureLinearFalloffInterpolation="0.25"/>"#);
    let (raw, source) = pressure_falloff(&src, &p, "p/pivot.entxml").unwrap();
    assert_eq!(raw, Raw::F32 { bits: 0.25f32.to_bits() });
    assert!(source.starts_with("p/pivot.entxml PropertiesDataCore/ProceduralEntity (ProceduralEntityParams)"), "{source}");
    // Written by the extractor as an Interpreted ppm value, then refused by the rules with the body's path: only t = 0
    // is admitted (WP-F5 §4.2).
    let t = Interpreted::new(Field::PressureLinearFalloff, raw, Model::Fraction, Provenance::Sourced, 0).unwrap();
    assert_eq!(t.si, 250_000);
    let mut w: World = serde_json::from_str(include_str!("../../uc-pack/fixtures/world.json")).unwrap();
    w.bodies[0].pressure_linear_falloff = Some(t);
    let mut hangar: uc_pack::Pack = serde_json::from_str(include_str!("../../uc-pack/fixtures/platform.json")).unwrap();
    hangar.poses.push(uc_pack::Pose {
        id: "interior/0:a1/pad-guid".into(),
        kind: uc_pack::PoseKind::Pad,
        initial: uc_pack::Transform { origin: [0; 3], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] },
        motion: None,
        dimensions_mm: Some([30_000, 30_000, 10_000]),
    });
    let platform: uc_pack::Pack = serde_json::from_str(include_str!("../../uc-pack/fixtures/platform.json")).unwrap();
    let bundle = uc_pack::Bundle {
        sections: vec![
            uc_pack::Section::new("env/station.socpak", uc_pack::Body::Environment(platform)),
            uc_pack::Section::new("env/hangar.socpak", uc_pack::Body::Environment(hangar)),
            uc_pack::Section::new("route", uc_pack::Body::World(w)),
        ],
    };
    let none = uc_rules::Requirements { ship: vec![], environment: vec![], session: vec![] };
    let e = uc_rules::Content::new(bundle, [0; 32], &none).unwrap_err();
    assert!(e.contains("body c6:system@0;c4:star@0;c6:planet@0;") && e.contains("t = 0"), "{e}");
    // Two ProceduralEntityParams components are an error; a malformed override value too.
    let two = Element::parse(
        r#"<Entity EntityClassGUID="c-proc"><PropertiesDataCore>
             <A __type="ProceduralEntityParams"/><B __type="ProceduralEntityParams"/>
           </PropertiesDataCore></Entity>"#,
    )
    .unwrap();
    assert!(pressure_falloff(&src, &two, "p").is_err());
    let bad = pivot(r#"<Atmosphere PressureLinearFalloffInterpolation="x"/>"#);
    assert!(pressure_falloff(&src, &bad, "p").is_err());
}

#[test]
fn bundle_checks_refuse_the_body_layouts_sessions_refuse() {
    // WP-F5 §2.4 (code review r4): sim-pack-merge and scenario-verify run `check_bundle`, which must refuse what
    // `Content::new` refuses: sibling bodies whose exit bands meet, and a nested body that leaves its parent's grid.
    let base: World = serde_json::from_str(include_str!("../../uc-pack/fixtures/body.json")).unwrap();
    let body = base.frames[2].clone();
    let record = base.bodies[0].clone();
    let with_second = |parent: u32, t: [i64; 3], grid_um: i64| {
        let mut w = base.clone();
        let mut f = body.clone();
        f.path.push(Segment::container("second"));
        f.parent = Some(parent);
        f.translation_um = t;
        if let Some(Extent::Sphere { radius_um }) = f.grid.as_mut().map(|g| &mut g.extent) {
            *radius_um = grid_um;
        }
        w.frames.push(f);
        let mut b = record.clone();
        b.frame = w.frames.len() as u32 - 1;
        b.terrain_radius_um = 10_000_000_000;
        b.atmosphere_height = Some(Interpreted { si: 10_000_000_000, raw: Some(Raw::Decimal { digits: 10, scale: 0 }), ..b.atmosphere_height.unwrap() });
        b.gravity_decay_altitude = Interpreted { si: 0, raw: Some(Raw::Decimal { digits: 0, scale: 0 }), ..b.gravity_decay_altitude };
        w.bodies.push(b);
        uc_pack::Bundle::single("body-route", uc_pack::Body::World(w))
    };
    // Siblings at one centre: each body is valid alone, together they overlap.
    let siblings = with_second(1, body.translation_um, 50_000_000_000);
    let e = check_bundle(&siblings).unwrap_err();
    assert!(format!("{e}").contains("overlapping exit bands"), "{e}");
    // A moon whose grid leaves its planet's (|c| + r + h > r_P), and one well inside.
    let outside = with_second(2, [1_990_000_000_000, 0, 0], 50_000_000_000);
    assert!(format!("{}", check_bundle(&outside).unwrap_err()).contains("leave its parent body"));
    let inside = with_second(2, [1_000_000_000_000, 0, 0], 50_000_000_000);
    assert_eq!(check_bundle(&inside).unwrap(), 6);
}
