//! The world-pack extractor's unit tests: exact decimals and the basis `K`, segment matching by `@entityName`,
//! integer link composition, kinds, grids, landing pad ids and the route file.
use super::*;
use uc_pack::world::SegmentKind;

/// An in-memory archive: `(socpak, suffix)` members and records by GUID.
#[derive(Default)]
struct Mem {
    members: BTreeMap<(String, String), Vec<u8>>,
    records: BTreeMap<String, J>,
}
impl Mem {
    fn manifest(mut self, socpak: &str, xml: &str) -> Self {
        self.members.insert((socpak.to_ascii_lowercase(), ".xml".into()), xml.as_bytes().to_vec());
        self
    }
    fn record(mut self, id: &str, j: J) -> Self {
        self.records.insert(id.into(), j);
        self
    }
}
impl Source for Mem {
    fn member(&self, socpak: &str, suffix: &str) -> Result<Vec<u8>> {
        self.members
            .get(&(socpak.to_ascii_lowercase(), suffix.into()))
            .cloned()
            .with_context(|| format!("no {socpak} {suffix}"))
    }
    fn record(&self, id: &str) -> Result<J> {
        self.records.get(id).cloned().with_context(|| format!("no record {id}"))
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
               </ChildObjectContainers></ObjectContainer>"#,
        )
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
        .record("r-star", serde_json::json!({"__record_name": "StarMapObject.Star", "type": "t-star"}))
        .record("r-planet", serde_json::json!({"__record_name": "StarMapObject.Planet", "type": "t-city"}))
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
    assert_eq!((l1[1].index, l1[1].guid.as_str(), l1[1].socpak.as_str()), (1, "g-l1", "dup.socpak"));
    let outer = w.walk(&[c("Star"), c("Outer")]).unwrap();
    assert_eq!((outer[1].index, outer[1].guid.as_str()), (2, "g-outer"));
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
        rf(&["Star", "L1", "Station"], "g-station", "Station"),
    ]));
    let w = extract(&mem, &r).unwrap();
    let s = &w.frames[2];
    assert_eq!(s.parent, Some(1));
    assert_eq!(s.link.factors, [Provenance::Sourced, Provenance::Sourced]);
    // L1 (identity rotation) at (0, 50, 0) m plus the station at (2, 1, 3) m, exactly.
    assert_eq!(s.translation_um, [2_000_000, 51_000_000, 3_000_000]);
    assert_eq!(s.orientation, orientation("0.70710678,0,0,0.70710678").unwrap().0);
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
    let mut l = RouteLanding {
        frame: vec![c("Station")],
        environment: "env.socpak".into(),
        mount: "interior/0:env".into(),
        guid: "46d590e9-f0bf-7437-7d9d-5db8525235b6".into(),
    };
    let a = landing_area(3, &l, vec![]);
    assert_eq!(a.pad, "interior/0:env/46d590e9-f0bf-7437-7d9d-5db8525235b6");
    l.mount = "interior/7:env".into();
    let b = landing_area(3, &l, vec![]);
    assert_eq!(b.pad, "interior/7:env/46d590e9-f0bf-7437-7d9d-5db8525235b6");
    assert_eq!((b.mount.as_str(), b.guid.as_str(), b.frame), ("interior/7:env", a.guid.as_str(), 3));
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
    assert_eq!(r.landing_areas[0].mount, "interior/0:rs_ext_hur-l1");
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
